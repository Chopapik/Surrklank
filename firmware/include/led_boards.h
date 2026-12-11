#pragma once
#include "actuator_map.h"
#include <cstdint>

// Running-LED boards (docs/WIRING.md#running-led-boards-proposed): two 74HC595
// at the end of the actuator branch, after the last actuator module. The LSM
// board's four green LEDs show LSM1-4 (actuator::lsm_slot). The HDD board's
// eight red LEDs (HDD1-8, one per future HDD bridge) light only in the LED
// test and SVC LEDSET, because no slot has an HDD role yet and a spare bridge
// may end up driving a stepper or a solenoid instead. Platform
// independent so host tests exercise the same code as the ESP32.
namespace leds {
constexpr int hdd_count = 8, lsm_count = 4;
constexpr int count = hdd_count + lsm_count;
// Frame bits after the module bits: HDD board QA-QH (bits 0-7 = HDD1-8), then
// LSM board QA-QH (bits 8-11 = LSM1-4; QE-QH unused).
constexpr int bits = 16;
// A LED stays lit this long after its bridge stops driving, so short pulses are visible.
constexpr int64_t hold_us = 50000;
// LED test: one LED at a time, HDD1-8 then LSM1-4.
constexpr int64_t test_step_us = 250000;
// Blink test: every LED on for this long, then off for as long.
constexpr int64_t blink_us = 1000000;
constexpr uint16_t all = (1u << count) - 1;
// Test modes (SVC LEDTEST <mode>); fixed is SVC LEDSET.
enum Mode : int { off = 0, running = 1, all_on = 2, blink = 3, fixed = 4 };

class Boards {
  public:
    bool test = false;
    Mode mode = off;
    void start_test(int64_t now, Mode test_mode = running);
    // Holds the LED bits at `bits` (bit 0 = HDD1 … bit 11 = LSM4) instead of the
    // running light, so a multimeter can read each 595 output; ends like the test.
    void hold(uint16_t bits);
    // Ends the test and forgets every hold (power loss or a new bus).
    void reset();
    // LED bits for the actuator module frame (actuator::bit order) at
    // `now`. An LSM LED is lit while either bridge of its slot drives (IN1 XOR
    // IN2 or IN3 XOR IN4), because wave drive alternates them, and for hold_us
    // after. HDD LEDs stay off outside the test.
    uint16_t update(const actuator::Frame &module_frame, int64_t now);

  private:
    int64_t lit_until[count] = {};
    int64_t test_started = 0;
    int32_t held = -1; // -1: running light; otherwise the fixed bits
};
// The module frame with the LED bits after the module bits, at the chain end.
actuator::Frame with_leds(actuator::Frame module_frame, uint16_t lit);
} // namespace leds
