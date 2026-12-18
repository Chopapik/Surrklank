#pragma once
#include "actuator_map.h"
#include <cstdint>

// LSM Laboratory (docs/FIRMWARE.md#lsm-laboratory): optical-drive stepper motors
// on the slots of actuator::lsm_slot (LSM 1-4 = actuator module 3 M1-M4),
// mounted without a carriage
// or end stop, so a tone turns the shaft one way for its whole duration.
// Platform independent so host tests exercise the same code as the ESP32.
namespace lsm {
constexpr int count = 4;
constexpr uint32_t min_rate_mhz = 1000, max_rate_mhz = 300000;
constexpr uint32_t max_duration_ms = 60000;
// Steps per audible period: a 300 steps/s train tuned to 150 Hz on the first
// motor (guitar tuner, 2026-12-06), because wave drive alternates the A and B
// coils and the two are never identical, so the sound repeats every second step.
constexpr int steps_per_period = 2;
// The DRV8833 needs up to 1 ms after nSLEEP rises before its bridges follow IN.
constexpr int64_t wake_us = 1000;
// Bit set of LSM motors: bit i = LSM i + 1.
using Mask = uint8_t;

enum class Phase : uint8_t { idle, playing, stopped, error };
// Coil drive of a tone, from the stored LSM DRIVE setting: wave (one bridge at
// a time) or full (both bridges, two-phase full step, as the archived
// electromechanical-midi Sled did). Full doubles coil dissipation and DRV8833
// modules have no current limit, so wave is the default.
enum class Drive : uint8_t { wave, full };
enum class Error : uint8_t { none, fault, power_lost };

struct Motor {
    Phase phase = Phase::idle;
    Error error = Error::none;
    uint32_t sequence = 0, rate = 0, duration = 0, elapsed = 0, steps = 0;
    uint8_t coil = 0;
    Drive drive = Drive::wave;
    // Bridges stay off until the DRV8833 has woken; `started` is when nSLEEP rose.
    bool energized = false;
    int64_t started = 0, due = 0, period = 0;
};

class Engine {
  public:
    Motor motors[count];
    // Set by every change of the actuator outputs; tick() reports and clears it.
    bool dirty = false;
    bool active() const;
    // Starts every motor in `motors` together; a playing one restarts. Refused
    // as a whole when the mask, rate or duration is invalid, or when the slot of
    // a selected motor reports a ULT fault (`faults`: bit k = actuator slot k).
    bool start(Mask motors, uint32_t rate_mhz, uint32_t duration_ms, int faults, int64_t now,
               Drive drive = Drive::wave);
    void stop(int motor);
    void stop_all();
    // Bus power ended (ATX OFF or PWR_OK lost): playing motors end in error.
    void power_lost();
    // Earliest step deadline of a playing motor, or INT64_MAX.
    int64_t next_step() const;
    // Advances due steps, ends expired tones and puts a faulted slot to sleep
    // (ULT is ignored for actuator::ult_blank_us after the start).
    // True when the actuator frame changed.
    bool tick(int64_t now, int faults);
    // Actuator branch module bits (actuator::bit order).
    actuator::Frame frame() const;

  private:
    void finish(Motor &motor, Phase phase, Error error);
};
// LSM motors whose slot reports a ULT fault (`faults`: bit k = actuator slot k).
Mask faulted(int faults);
const char *name(Phase phase);
const char *name(Error error);
const char *name(Drive drive);
} // namespace lsm
