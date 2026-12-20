#include "player_mode.h"
#include "instruments.h"
#include "song_plan.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using instruments::Result;

// FFF1 and FFF3 callbacks both run in the BLE host task, so the upload needs
// no lock of its own; the sequencer reads the notes only after song_load.
namespace {
song::Note *notes = nullptr;
uint32_t capacity = 0, count = 0;
plan::Upload receiver;

void error_reply(char *reply, size_t size, const char *reason) {
    int length = snprintf(reply, size, "ERR PLR %s", reason);
    for (int i = 8; i < length && size_t(i) < size; ++i)
        reply[i] = char(toupper((unsigned char)reply[i]));
}

void begin(uint32_t total, char *reply, size_t size) {
    if (total == 0 || total > plan::max_notes)
        return error_reply(reply, size, "invalid");
    // The old notes may still be playing; they are replaced only when the song is over.
    if (!instruments::song_unload())
        return error_reply(reply, size, "busy");
    if (total > capacity) {
        free(notes);
        notes = static_cast<song::Note *>(malloc(sizeof(song::Note) * total));
        capacity = notes ? total : 0;
        if (!notes)
            return error_reply(reply, size, "memory");
    }
    count = total;
    receiver.begin(notes, total);
    snprintf(reply, size, "PLR OK");
}

void end(uint32_t crc, char *reply, size_t size) {
    const plan::Error error = receiver.finish(crc);
    if (error != plan::Error::none)
        return error_reply(reply, size, plan::name(error));
    const song::Problem problem = instruments::song_load(notes, count);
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
