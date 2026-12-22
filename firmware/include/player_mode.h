#pragma once
#include <cstddef>
#include <cstdint>

// Player mode (docs/FIRMWARE.md#firmware-layers): FFF1 "PLR ..." commands and the
// FFF3 song upload turned into instruments::song_* calls. The song plan lives in
// the `song` flash partition until the next upload; the sequencer and the gate
// live in instruments.
namespace player {
// FFF1 "PLR ..." commands (docs/BLE-PROTOCOL.md#fff1-commands-and-replies).
void command(const char *text, char *reply, size_t capacity);
// One FFF3 write: byte offset u32 LE, then the stream bytes.
void upload(const uint8_t *data, size_t size);
} // namespace player
