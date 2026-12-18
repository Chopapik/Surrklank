#pragma once
#include "fdd_engine.h"
#include "esp_err.h"
#include <cstddef>
namespace laboratory {
esp_err_t init();
void command(const char *text, char *reply, size_t capacity);
void set_listener(void (*callback)(int, fdd::State));
enum class SelectResult { ok, busy, invalid, storage };
// FDD SELECT: device 1-8; refused while any drive is active or a batch is
// pending; stored in NVS before it takes effect.
SelectResult set_select(int device, fdd::Line line);
void select_lines(fdd::Line (&lines)[fdd::count]);
// Bring-up chain test (docs/FIRMWARE.md): ON needs service mode and no active drive.
bool set_bus_test(bool enabled);
bool bus_test_active();
// Service mode (docs/FIRMWARE.md#service-mode): FFF1 "SVC ..." commands. ON
// needs a live bus and no active drive; ATX OFF, PWR_OK loss and BLE disconnect
// end it. BUS TEST ON and LAB BEGIN depend on it.
void service_command(const char *text, char *reply, size_t capacity);
bool service_active();
void end_service();
// LSM Laboratory (docs/FIRMWARE.md#lsm-laboratory): FFF1 "LSM ..." commands.
// PLAY needs a live bus, no service mode and no ULT fault on the chosen slots.
void lsm_command(const char *text, char *reply, size_t capacity);
// HDD Laboratory (docs/FIRMWARE.md#hdd-laboratory): FFF1 "HDD ..." commands.
void hdd_command(const char *text, char *reply, size_t capacity);
// DRV8833 ULT faults, bit k = actuator module k / 4, slot k % 4; -1 while the
// bus is not live.
int actuator_faults();
} // namespace laboratory
