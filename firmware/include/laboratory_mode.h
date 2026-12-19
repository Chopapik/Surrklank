#pragma once
#include <cstddef>

// Laboratory mode (docs/FIRMWARE.md#firmware-layers): one FFF1 command is one
// action. These parsers only turn text into instruments:: calls and results
// into the reply text; the gate and the engines live in instruments.h.
namespace laboratory {
// FDD Laboratory (docs/FIRMWARE.md#fdd-laboratory): FFF1 "LAB ..." commands.
void command(const char *text, char *reply, size_t capacity);
// LSM Laboratory (docs/FIRMWARE.md#lsm-laboratory): FFF1 "LSM ..." commands.
void lsm_command(const char *text, char *reply, size_t capacity);
// HDD Laboratory (docs/FIRMWARE.md#hdd-laboratory): FFF1 "HDD ..." commands.
void hdd_command(const char *text, char *reply, size_t capacity);
} // namespace laboratory
