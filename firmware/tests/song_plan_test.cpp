#include "song_plan.h"
#include <cassert>
#include <cstdio>
#include <cstring>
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

const std::vector<Record> song = {
    {0, 110000, 500, 0, 1},    // FDD 1, 110 Hz
    {0, 7, 0, 0x12, 2},        // HDD 2 hit, strength 7
    {250, 220000, 1000, 1, 4}, // LSM 4, 220 Hz
    {500, 440000, 60000, 2, 8} // HDD 8 tone
};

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
        song::Note notes[4];
        plan::Upload upload;
        upload.begin(notes, 4);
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
        assert(sequencer.load(notes, 4) == song::Problem::none);
    }
}

void refusals() {
    const auto bytes = stream(song);
    song::Note notes[4];
    plan::Upload upload;

    assert(upload.finish(0) == Error::idle);

    // A lost chunk: the next one does not continue where the last ended.
    upload.begin(notes, 4);
    assert(upload.write(0, bytes.data(), 10));
    assert(!upload.write(20, bytes.data() + 20, 10));
    assert(!upload.write(10, bytes.data() + 10, 10)); // ignored after the first error
    assert(upload.finish(crc(bytes)) == Error::offset);

    // Fewer bytes than announced.
    upload.begin(notes, 4);
    assert(upload.write(0, bytes.data(), bytes.size() - 1));
    assert(upload.finish(crc(bytes)) == Error::size);

    // More bytes than announced.
    auto longer = bytes;
    longer.push_back(0);
    upload.begin(notes, 4);
    assert(!send(upload, longer, 20));
    assert(upload.finish(crc(longer)) == Error::size);

    // A header that announces another note count than PLR BEGIN.
    upload.begin(notes, 3);
    assert(!send(upload, bytes, 20));
    assert(upload.finish(crc(bytes)) == Error::format);

    // Wrong checksum.
    upload.begin(notes, 4);
    assert(send(upload, bytes, 20));
    assert(upload.finish(crc(bytes) ^ 1) == Error::checksum);

    // A format the firmware does not know.
    const auto future = stream(song, 2);
    upload.begin(notes, 4);
    assert(!send(upload, future, 20));
    assert(upload.finish(crc(future)) == Error::format);

    // An unknown instrument.
    auto bad = stream({{0, 110000, 500, 3, 1}});
    upload.begin(notes, 1);
    assert(!send(upload, bad, 20));
    assert(upload.finish(crc(bad)) == Error::format);

    // begin() starts over after an error.
    upload.begin(notes, 4);
    assert(send(upload, bytes, 64));
    assert(upload.finish(crc(bytes)) == Error::none);
}
// The exact bytes PlanEncoderTests.WritesTheHeaderAndRecordsTheFirmwareReads expects from
// the backend, so encoder and decoder cannot drift apart.
void backend_bytes() {
    const std::vector<uint8_t> bytes = {1, 0, 12, 0, 2, 0, 0, 0,
                                        0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0x12, 2,
                                        250, 0, 0, 0, 0xB0, 0xAD, 0x01, 0x00, 0xF4, 0x01, 0x00, 1};
    song::Note notes[2];
    plan::Upload upload;
    upload.begin(notes, 2);
    assert(send(upload, bytes, 491));
    assert(upload.finish(crc(bytes)) == Error::none);
    assert(notes[0].instrument == song::Instrument::hdd && notes[0].voice == song::Voice::hit &&
           notes[0].device == 2 && notes[0].value == 7);
    assert(notes[1].instrument == song::Instrument::fdd && notes[1].start_ms == 250 && notes[1].value == 110000 &&
           notes[1].length_ms == 500 && notes[1].device == 1);
}
} // namespace

int main() {
    backend_bytes();
    crc_vector();
    decodes_in_any_chunk_size();
    refusals();
    std::puts("song plan: CRC-32, decoding in any chunk size, lost chunk, size, checksum and format refusals passed");
}
