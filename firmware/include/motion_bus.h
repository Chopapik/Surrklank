#pragma once
#include "esp_err.h"
#include "fdd_engine.h"
#include "led_boards.h"
#include <cstdint>

// Platform layer (docs/FIRMWARE.md#firmware-layers): the 595/165 bus, the
// motion task and bus power. It knows no mode and no protocol; every pass calls
// the motion hooks in instruments.h.
namespace motion {
// Call after instruments::init(): configures the bus and starts the motion task.
esp_err_t init();

// The one lock over everything the motion task touches: engines, bench, bus
// and LED state. Recursive, because a mode composes several instrument calls
// under one guard (service mode holds it for a whole command).
class Guard {
  public:
    Guard();
    ~Guard();
    Guard(const Guard &) = delete;
    Guard &operator=(const Guard &) = delete;
};

// Under Guard. True while ATX is ON, PWR_OK HIGH and the safe frame is latched.
bool powered();
// Motion task only, under Guard: shifts and latches one FDD frame and returns
// the software time of its LATCH edge.
int64_t write_fdd(const fdd::Frame &image);

// Readable without the guard (status replies).
// DRV8833 ULT faults, bit k = actuator module k / 4, slot k % 4; -1 while the
// bus is not live.
int faults();
// Raw FDD 165 inputs of the last pass (fdd::track0_bit order).
uint32_t fdd_inputs();
bool bus_test_active();

// Bring-up chain test, LED test and line hold: service mode only, under Guard.
// The bring-up wave needs a live bus and no LED test.
bool start_bus_test();
void stop_bus_test();
bool led_test_active();
leds::Mode led_mode();
void start_led_test(int64_t now, leds::Mode mode);
void hold_leds(uint16_t bits);
// Ends the LED test and any held line; the next pass rewrites the frame.
void end_led_test();
// Holds CLK (1) or LATCH (2) of the actuator branch HIGH, or releases it (0).
// Needs the LED test and a live bus.
bool hold_line(int line);
} // namespace motion
