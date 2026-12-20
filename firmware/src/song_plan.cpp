#include "song_plan.h"

namespace plan {
namespace {
uint16_t read16(const uint8_t *b) { return uint16_t(b[0] | b[1] << 8); }
uint32_t read32(const uint8_t *b) { return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24; }
} // namespace

uint32_t crc32(uint32_t crc, const uint8_t *data, size_t size) {
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void Upload::begin(Sink &sink, uint32_t count) {
    active_ = true;
    error_ = Error::none;
    sink_ = &sink;
    count_ = count;
    decoded_ = received_ = crc_ = 0;
    expected_ = uint32_t(header_size + record_size * count);
    pending_size_ = 0;
    header_done_ = false;
}

bool Upload::write(uint32_t offset, const uint8_t *data, size_t size) {
    if (!active_ || error_ != Error::none)
        return false;
    if (offset != received_) {
        error_ = Error::offset;
        return false;
    }
    if (size > expected_ - received_) {
        error_ = Error::size;
        return false;
    }
    crc_ = crc32(crc_, data, size);
    received_ += uint32_t(size);
    for (size_t i = 0; i < size && error_ == Error::none; ++i)
        take(data[i]);
    return error_ == Error::none;
}

void Upload::take(uint8_t byte) {
    pending_[pending_size_++] = byte;
    if (!header_done_) {
        if (pending_size_ < header_size)
            return;
        if (read16(pending_) != format || read16(pending_ + 2) != record_size || read32(pending_ + 4) != count_)
            error_ = Error::format;
        header_done_ = true;
        pending_size_ = 0;
        return;
    }
    if (pending_size_ < record_size)
        return;
    pending_size_ = 0;
    const uint8_t kind = pending_[10];
    const uint8_t instrument = kind & 0x03;
    if (instrument > 2 || (kind & ~0x13) != 0) {
        error_ = Error::format;
        return;
    }
    if (decoded_ >= count_) { // the header's count is checked, but stay inside the sink
        error_ = Error::size;
        return;
    }
    const uint32_t slot = decoded_ % block_notes;
    song::Note &note = block_[slot];
    note = song::Note{};
    note.start_ms = read32(pending_);
    note.value = read32(pending_ + 4);
    note.length_ms = read16(pending_ + 8);
    note.instrument = song::Instrument(instrument);
    note.voice = kind & 0x10 ? song::Voice::hit : song::Voice::tone;
    note.device = pending_[11];
    ++decoded_;
    // A full block, or the song's last note, goes to the sink.
    if ((slot + 1 == block_notes || decoded_ == count_) && !sink_->store(decoded_ - slot - 1, block_, slot + 1))
        error_ = Error::storage;
}

Error Upload::finish(uint32_t crc) {
    if (!active_)
        return Error::idle;
    active_ = false;
    if (error_ != Error::none)
        return error_;
    if (received_ != expected_)
        return Error::size;
    if (crc != crc_)
        return Error::checksum;
    return Error::none;
}

const char *name(Error error) {
    switch (error) {
    case Error::none: return "none";
    case Error::idle: return "idle";
    case Error::offset: return "offset";
    case Error::size: return "size";
    case Error::checksum: return "checksum";
    case Error::storage: return "storage";
    default: return "format";
    }
}
} // namespace plan
