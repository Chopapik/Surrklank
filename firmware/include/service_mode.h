#pragma once
#include <cstddef>

// Service mode (docs/FIRMWARE.md#service-mode): FFF1 "SVC ..." commands for
// hardware bring-up. SVC ON makes service the instruments owner; it needs a
// live bus and nothing playing. ATX OFF, PWR_OK loss and BLE disconnect end it.
// The parser holds motion::Guard for the whole command, so bench, LED test and
// bus state change together.
namespace service_mode {
void command(const char *text, char *reply, size_t capacity);
// Bring-up chain test (docs/FIRMWARE.md#bring-up-chain-test): ON needs service
// mode, a live bus and no LED test; OFF is always accepted.
bool set_bus_test(bool enabled);
bool active();
// Ends service mode (BLE disconnect).
void end();
} // namespace service_mode
