#include "player_mode.h"
#include "instruments.h"
#include "song_plan.h"
#include "esp_log.h"
#include "esp_partition.h"
#include <cctype>
#include <cstdio>
#include <cstring>

using instruments::Result;

// FFF1 and FFF3 callbacks both run in the BLE host task, so the upload needs
// no lock of its own. The notes live in the `song` flash partition: the upload
// erases and writes it one 4 KiB sector at a time, and after PLR END the
// partition is mapped into the data address space, so the sequencer reads the
// notes through the flash cache as an ordinary array.
namespace {
constexpr const char *tag = "player";
constexpr esp_partition_subtype_t song_subtype = esp_partition_subtype_t(0x40);
uint32_t count = 0;
plan::Upload receiver;
esp_partition_mmap_handle_t mapping = 0;
bool mapped = false;

const esp_partition_t *partition() {
    static const esp_partition_t *found =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, song_subtype, "song");
    return found;
}

// Writing flash while the old song is mapped would let the cache serve stale
// notes, so the mapping goes before an upload and comes back after it.
void unmap() {
    if (mapped)
        esp_partition_munmap(mapping);
    mapped = false;
}

// Erases the block's sector, then writes it. A block is one sector (static_assert below).
struct Flash : plan::Sink {
    bool store(uint32_t first, const song::Note *notes, uint32_t n) override {
        const esp_partition_t *part = partition();
        const size_t offset = size_t(first) * sizeof(song::Note);
        esp_err_t err = esp_partition_erase_range(part, offset, part->erase_size);
        if (err == ESP_OK)
            err = esp_partition_write(part, offset, notes, n * sizeof(song::Note));
        if (err != ESP_OK)
            ESP_LOGE(tag, "song flash at %u: %s", unsigned(offset), esp_err_to_name(err));
        return err == ESP_OK;
    }
} flash;
static_assert(plan::block_notes * sizeof(song::Note) == 4096, "one block is one flash sector");

void error_reply(char *reply, size_t size, const char *reason) {
    int length = snprintf(reply, size, "ERR PLR %s", reason);
    for (int i = 8; i < length && size_t(i) < size; ++i)
        reply[i] = char(toupper((unsigned char)reply[i]));
}

void begin(uint32_t total, char *reply, size_t size) {
    if (total == 0 || total > plan::max_notes)
        return error_reply(reply, size, "invalid");
    // An image flashed with an older partition table has no song partition.
    const esp_partition_t *part = partition();
    if (!part || part->erase_size != 4096 || size_t(total) * sizeof(song::Note) > part->size)
        return error_reply(reply, size, "memory");
    // The old notes may still be playing, and every sector erase would stall a
    // Laboratory tone, so an upload starts only when nothing is active.
    if (!instruments::song_unload())
        return error_reply(reply, size, "busy");
    unmap();
    count = total;
    receiver.begin(flash, total);
    snprintf(reply, size, "PLR OK");
}

void end(uint32_t crc, char *reply, size_t size) {
    const plan::Error error = receiver.finish(crc);
    if (error != plan::Error::none)
        return error_reply(reply, size, plan::name(error));
    const void *notes = nullptr;
    if (esp_partition_mmap(partition(), 0, size_t(count) * sizeof(song::Note), ESP_PARTITION_MMAP_DATA, &notes,
                           &mapping) != ESP_OK)
        return error_reply(reply, size, "memory");
    mapped = true;
    const song::Problem problem = instruments::song_load(static_cast<const song::Note *>(notes), count);
    if (problem != song::Problem::none)
        return error_reply(reply, size, song::name(problem));
    snprintf(reply, size, "PLR LOADED %lu %lu", (unsigned long)count,
             (unsigned long)instruments::song_status().length_ms);
}

// PLAY starts a loaded or finished song and resumes a paused one.
void play(char *reply, size_t size) {
    if (instruments::song_status().state == song::State::paused) {
        if (instruments::song_resume())
            snprintf(reply, size, "PLR OK");
        else
            error_reply(reply, size, "state");
        return;
    }
    switch (instruments::song_play()) {
    case Result::ok: snprintf(reply, size, "PLR OK"); break;
    case Result::invalid: error_reply(reply, size, "empty"); break;
    case Result::busy: error_reply(reply, size, "state"); break;
    default: error_reply(reply, size, "bus"); break;
    }
}

void info(char *reply, size_t size) {
    const auto status = instruments::song_status();
    snprintf(reply, size,
             "{\"player_version\":1,\"state\":\"%s\",\"position_ms\":%lu,\"length_ms\":%lu,\"count\":%lu,"
             "\"started\":%lu,\"refused\":%lu,\"received\":%lu,\"expected\":%lu,\"uploading\":%s,"
             "\"fault\":\"%s\",\"fault_device\":%d,\"fault_error\":\"%s\"}",
             song::name(status.state), (unsigned long)status.position_ms, (unsigned long)status.length_ms,
             (unsigned long)status.count, (unsigned long)status.started, (unsigned long)status.refused,
             (unsigned long)receiver.received(), (unsigned long)receiver.expected(),
             receiver.active() ? "true" : "false", song::name(status.fault), status.fault_drive.drive,
             fdd::name(status.fault_drive.error));
}
} // namespace

void player::command(const char *text, char *reply, size_t size) {
    unsigned long value = 0;
    char end_char = 0;
    if (sscanf(text, "PLR BEGIN %lu %c", &value, &end_char) == 1)
        begin(uint32_t(value), reply, size);
    else if (sscanf(text, "PLR END %lx %c", &value, &end_char) == 1)
        end(uint32_t(value), reply, size);
    else if (!strcmp(text, "PLR PLAY"))
        play(reply, size);
    else if (!strcmp(text, "PLR PAUSE"))
        instruments::song_pause() ? (void)snprintf(reply, size, "PLR OK") : error_reply(reply, size, "state");
    else if (!strcmp(text, "PLR RESTART"))
        instruments::song_restart() ? (void)snprintf(reply, size, "PLR OK") : error_reply(reply, size, "state");
    else if (!strcmp(text, "PLR STOP")) {
        instruments::song_stop();
        snprintf(reply, size, "PLR OK");
    } else if (!strcmp(text, "PLR INFO"))
        info(reply, size);
    else
        error_reply(reply, size, "invalid");
}

void player::upload(const uint8_t *data, size_t size) {
    if (size < 4)
        return;
    const uint32_t offset = uint32_t(data[0]) | uint32_t(data[1]) << 8 | uint32_t(data[2]) << 16 | uint32_t(data[3]) << 24;
    receiver.write(offset, data + 4, size - 4);
}
