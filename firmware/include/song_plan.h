#pragma once
#include "song_sequencer.h"
#include <cstddef>
#include <cstdint>

// Song plan upload (docs/BLE-PROTOCOL.md#fff3-song-plan-upload): the bytes the
// backend writes to FFF3, decoded into song::Note records while they arrive, so
// the ESP32 never keeps a second, raw copy of the song. Platform independent so
// host tests exercise the same decoder as the ESP32.
//
// Stream: an 8-byte header (format u16 = 1, record size u16 = 12, note count
// u32), then one 12-byte record per note: start_ms u32, value u32 (mHz, or hit
// strength), length_ms u16, kind u8 (bits 0-1 instrument 0 FDD, 1 LSM, 2 HDD;
// bit 4 hit), device u8. Little-endian. CRC-32 (IEEE) over the whole stream.
namespace plan {
constexpr uint16_t format = 1;
constexpr size_t header_size = 8, record_size = 12;
// The 1 MiB `song` partition (firmware/partitions.csv) holds 16-byte notes; about
// 3000 notes is a long song, the arranger keeps over 10000 for a dense MIDI file.
constexpr uint32_t max_notes = 65536;
// Notes per Sink::store call: one 4 KiB flash sector, so every block erases one sector.
constexpr uint32_t block_notes = 256;
static_assert(sizeof(song::Note) == 16, "the song partition and max_notes assume 16-byte notes");

// idle: no upload was begun. offset: a chunk did not continue where the last
// ended (a lost write). size: more or fewer bytes than the header announced.
// storage: the Sink could not keep a block (a flash erase or write failed).
enum class Error : uint8_t { none, idle, offset, size, checksum, format, storage };

// Where decoded notes go. `first` is the index of notes[0] in the song; blocks
// arrive in order, each full (block_notes) except the last.
class Sink {
  public:
    virtual ~Sink() = default;
    virtual bool store(uint32_t first, const song::Note *notes, uint32_t count) = 0;
};

class Upload {
  public:
    // `sink` takes `count` notes and must outlive the upload.
    void begin(Sink &sink, uint32_t count);
    // One chunk at byte `offset` of the stream. Chunks must arrive in order;
    // after the first error every later chunk is ignored until begin().
    bool write(uint32_t offset, const uint8_t *data, size_t size);
    // Every byte arrived, the header matches and the CRC is right. Ends the upload.
    Error finish(uint32_t crc);
    bool active() const { return active_; }
    uint32_t received() const { return received_; }
    uint32_t expected() const { return expected_; }

  private:
    bool active_ = false;
    Error error_ = Error::idle;
    Sink *sink_ = nullptr;
    song::Note block_[block_notes];
    uint32_t count_ = 0, decoded_ = 0, received_ = 0, expected_ = 0, crc_ = 0;
    uint8_t pending_[record_size] = {};
    size_t pending_size_ = 0;
    bool header_done_ = false;

    void take(uint8_t byte);
};

// Standard CRC-32 (zlib, .NET System.IO.Hashing.Crc32); chain with the previous value, start with 0.
uint32_t crc32(uint32_t crc, const uint8_t *data, size_t size);
const char *name(Error error);
} // namespace plan
