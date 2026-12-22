#include "song_plan.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

namespace {
using plan::Error;

void put16(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(v & 0xff);
    b.push_back(v >> 8);
}
void put32(std::vector<uint8_t> &b, uint32_t v) {
    for (int i = 0; i < 4; ++i)
        b.push_back((v >> (8 * i)) & 0xff);
}
struct Record {
    uint32_t start, value;
    uint16_t length;
    uint8_t kind, device;
};
std::vector<uint8_t> stream(const std::vector<Record> &records, uint16_t format = plan::format) {
    std::vector<uint8_t> b;
    put16(b, format);
    put16(b, plan::record_size);
    put32(b, uint32_t(records.size()));
    for (const auto &r : records) {
        put32(b, r.start);
        put32(b, r.value);
        put16(b, r.length);
        b.push_back(r.kind);
        b.push_back(r.device);
    }
    return b;
}
// Writes the stream in chunks of `chunk` bytes, as FFF3 does.
bool send(plan::Upload &upload, const std::vector<uint8_t> &bytes, size_t chunk) {
    for (size_t offset = 0; offset < bytes.size(); offset += chunk) {
        const size_t size = std::min(chunk, bytes.size() - offset);
        if (!upload.write(uint32_t(offset), bytes.data() + offset, size))
            return false;
    }
    return true;
}
uint32_t crc(const std::vector<uint8_t> &bytes) { return plan::crc32(0, bytes.data(), bytes.size()); }

// Keeps the stored blocks in RAM, as the flash partition does on the ESP32,
// and checks that blocks arrive in order and whole.
struct Memory : plan::Sink {
    std::vector<song::Note> notes;
    std::vector<uint32_t> blocks; // the size of every store call
    bool fail = false;
    explicit Memory(size_t count = 0) : notes(count) {}
    bool store(uint32_t first, const song::Note *block, uint32_t count) override {
        assert(first == uint32_t(blocks.size()) * plan::block_notes);
        assert(first + count <= notes.size());
        blocks.push_back(count);
        if (fail)
            return false;
        std::copy(block, block + count, notes.begin() + first);
        return true;
    }
};

const std::vector<Record> song = {
    {0, 110000, 500, 0, 1},    // FDD 1, 110 Hz
    {0, 7, 0, 0x12, 2},        // HDD 2 hit, strength 7
    {250, 220000, 1000, 1, 4}, // LSM 4, 220 Hz
    {500, 110000, 60000, 0, 8} // FDD 8, 110 Hz
};

// A new sink for each upload; a deque keeps earlier references valid.
std::deque<Memory> sinks;
Memory &fresh(size_t count) { return sinks.emplace_back(count); }

void crc_vector() {
    const char *text = "123456789";
    assert(plan::crc32(0, reinterpret_cast<const uint8_t *>(text), 9) == 0xCBF43926u);
    // Chained in two parts gives the same value.
    uint32_t part = plan::crc32(0, reinterpret_cast<const uint8_t *>(text), 4);
    assert(plan::crc32(part, reinterpret_cast<const uint8_t *>(text) + 4, 5) == 0xCBF43926u);
}

void decodes_in_any_chunk_size() {
    const auto bytes = stream(song);
    for (size_t chunk : {1u, 5u, 12u, 13u, 20u, 491u}) {
        Memory memory(4);
        auto &notes = memory.notes;
        plan::Upload upload;
        upload.begin(memory, 4);
        assert(upload.expected() == 8 + 12 * 4);
        assert(send(upload, bytes, chunk));
        assert(upload.received() == bytes.size());
        assert(upload.finish(crc(bytes)) == Error::none);
        assert(!upload.active());
        assert(notes[0].instrument == song::Instrument::fdd && notes[0].device == 1 && notes[0].value == 110000 &&
               notes[0].length_ms == 500 && notes[0].voice == song::Voice::tone);
        assert(notes[1].instrument == song::Instrument::hdd && notes[1].voice == song::Voice::hit && notes[1].value == 7);
        assert(notes[2].instrument == song::Instrument::lsm && notes[2].start_ms == 250 && notes[2].device == 4);
        assert(notes[3].length_ms == 60000 && notes[3].device == 8);
        // The decoded plan is what the sequencer accepts.
        song::Sequencer sequencer;
        assert(sequencer.load(notes.data(), 4) == song::Problem::none);
        assert(memory.blocks == std::vector<uint32_t>{4});
    }
}

void refusals() {
    const auto bytes = stream(song);
    plan::Upload upload;

    assert(upload.finish(0) == Error::idle);

    // A lost chunk: the next one does not continue where the last ended.
    upload.begin(fresh(4), 4);
    assert(upload.write(0, bytes.data(), 10));
    assert(!upload.write(20, bytes.data() + 20, 10));
    assert(!upload.write(10, bytes.data() + 10, 10)); // ignored after the first error
    assert(upload.finish(crc(bytes)) == Error::offset);

    // Fewer bytes than announced.
    upload.begin(fresh(4), 4);
    assert(upload.write(0, bytes.data(), bytes.size() - 1));
    assert(upload.finish(crc(bytes)) == Error::size);

    // More bytes than announced.
    auto longer = bytes;
    longer.push_back(0);
    upload.begin(fresh(4), 4);
    assert(!send(upload, longer, 20));
    assert(upload.finish(crc(longer)) == Error::size);

    // A header that announces another note count than PLR BEGIN.
    upload.begin(fresh(3), 3);
    assert(!send(upload, bytes, 20));
    assert(upload.finish(crc(bytes)) == Error::format);

    // Wrong checksum.
    upload.begin(fresh(4), 4);
    assert(send(upload, bytes, 20));
    assert(upload.finish(crc(bytes) ^ 1) == Error::checksum);

    // A format the firmware does not know.
    const auto future = stream(song, 2);
    upload.begin(fresh(4), 4);
    assert(!send(upload, future, 20));
    assert(upload.finish(crc(future)) == Error::format);

    // An unknown instrument.
    auto bad = stream({{0, 110000, 500, 3, 1}});
    upload.begin(fresh(1), 1);
    assert(!send(upload, bad, 20));
    assert(upload.finish(crc(bad)) == Error::format);

    // begin() starts over after an error.
    upload.begin(fresh(4), 4);
    assert(send(upload, bytes, 64));
    assert(upload.finish(crc(bytes)) == Error::none);
}
// The exact bytes PlanEncoderTests.WritesTheHeaderAndRecordsTheFirmwareReads expects from
// the backend, so encoder and decoder cannot drift apart.
void backend_bytes() {
    const std::vector<uint8_t> bytes = {1, 0, 12, 0, 2, 0, 0, 0,
                                        0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0x12, 2,
                                        250, 0, 0, 0, 0xB0, 0xAD, 0x01, 0x00, 0xF4, 0x01, 0x00, 1};
    Memory memory(2);
    auto &notes = memory.notes;
    plan::Upload upload;
    upload.begin(memory, 2);
    assert(send(upload, bytes, 491));
    assert(upload.finish(crc(bytes)) == Error::none);
    assert(notes[0].instrument == song::Instrument::hdd && notes[0].voice == song::Voice::hit &&
           notes[0].device == 2 && notes[0].value == 7);
    assert(notes[1].instrument == song::Instrument::fdd && notes[1].start_ms == 250 && notes[1].value == 110000 &&
           notes[1].length_ms == 500 && notes[1].device == 1);
}
// A song longer than one block arrives as full blocks plus the remainder, and
// a failed store stops the upload with a storage error.
void blocks_and_storage() {
    const uint32_t count = plan::block_notes * 2 + 3;
    std::vector<Record> records;
    for (uint32_t i = 0; i < count; ++i)
        records.push_back({i * 10, 110000 + i, 5, 0, uint8_t(1 + i % 4)});
    const auto bytes = stream(records);

    Memory memory(count);
    plan::Upload upload;
    upload.begin(memory, count);
    assert(send(upload, bytes, 244));
    assert(upload.finish(crc(bytes)) == Error::none);
    assert((memory.blocks == std::vector<uint32_t>{plan::block_notes, plan::block_notes, 3}));
    for (uint32_t i = 0; i < count; ++i)
        assert(memory.notes[i].start_ms == i * 10 && memory.notes[i].value == 110000 + i);

    Memory broken(count);
    broken.fail = true;
    upload.begin(broken, count);
    assert(!send(upload, bytes, 244));
    assert(broken.blocks.size() == 1); // nothing more is decoded after the error
    assert(upload.finish(crc(bytes)) == Error::storage);
}
} // namespace

int main() {
    backend_bytes();
    crc_vector();
    decodes_in_any_chunk_size();
    refusals();
    blocks_and_storage();
    std::puts("song plan: CRC-32, decoding in any chunk size, blocks, lost chunk, size, checksum, format and storage refusals passed");
}
