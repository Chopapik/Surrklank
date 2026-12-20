#pragma once
#include "actuator_map.h"
#include <cstdint>

// HDD Laboratory (docs/FIRMWARE.md#hdd-laboratory): voice coils of hard drives,
// one DRV8833 bridge each (actuator::hdd_slot, side (n - 1) % 2). On a rubber
// drive the coil only pushes the arm away from its parking stop and a rubber band
// pulls it back; a tone must land softly, a hit must slam into the stop. A free
// drive has no rubber: its tone pushes and pulls in turn around wherever the arm
// rests, and it takes no hits. Platform independent so host tests exercise the
// same code as the ESP32.
namespace hdd {
constexpr int count = actuator::hdd_count;
constexpr uint32_t min_rate_mhz = 1000, max_rate_mhz = 500000;
constexpr uint32_t max_tone_ms = 60000;
// Hit strength: tenths of the drive's push time.
constexpr unsigned min_strength = 1, max_strength = 10;
// Coil heat limits: the DRV8833 modules have no current limit and the coil
// resistance is not measured. A tone pushes for at most half a period and 5 ms.
constexpr int64_t max_tone_push_us = 5000;
// Tone push per drive (HDD TONE): shorter pushes swing the arm less and play
// quieter. Shorter than 400 us would be lost in the frame write time.
constexpr int64_t min_tone_push_us = 400;
// Pushes are wide open for bench tests (user decision); the longest equals the
// service-mode bridge limit, so one command cannot leave a coil on for good.
constexpr uint32_t min_push_ms = 1, max_push_ms = 2000, default_push_ms = 10;
constexpr uint32_t min_bpm = 1, max_bpm = 999, max_bars = 999;
constexpr int steps_per_bar = 16;
// Sum of the frequencies of independent tones. Every edge rewrites the actuator
// frame (about 0.3 ms), so 500 Hz already takes about 30 % of the motion core.
// Drives started together share their edges and count once.
constexpr uint32_t max_load_mhz = 500000;
// The DRV8833 needs up to 1 ms after nSLEEP rises before its bridges follow IN.
constexpr int64_t wake_us = 1000;
// Soft landing of a tone: pushes shrink over fade_us, then the bridge brakes
// (shorted coil, no supply current) for brake_us while the rubber parks the arm.
constexpr int64_t fade_us = 200000, brake_us = 300000;
constexpr int64_t never = INT64_MAX;
// Bit set of drives: bit i = HDD i + 1.
using Mask = uint8_t;

enum class Phase : uint8_t { idle, playing, landing, beat, hit, stopped, fault, power_lost };
enum class Result : uint8_t { ok, invalid, busy, load, fault, free };
// pull: a free drive's tone drives the bridge the other way round.
enum class Coil : uint8_t { off, coast, push, pull, brake };

struct Drive {
    Phase phase = Phase::idle;
    Coil coil = Coil::off;
    uint32_t rate = 0, duration = 0, elapsed = 0;
    // due: next coil change; cycle: start of the next tone period.
    int64_t started = 0, due = never, cycle = 0, period = 0, end = never, fade = 0;
    // A hit waits for the DRV8833 to wake; after a push the coil rests as long.
    bool pending = false;
    int64_t rest_until = 0;
    // When this drive last woke its slot (coil off -> on); ULT is ignored for
    // actuator::ult_blank_us after it.
    int64_t woke = 0;
    // Push of the current hit when hit() was given a strength; 0 = push_ms.
    int64_t push_us = 0;
    // Tone settings taken at the start: no rubber, longest push, pushes so far.
    bool free = false;
    int64_t tone_us = max_tone_push_us;
    uint32_t pushes = 0;
};
struct Beat {
    bool active = false;
    uint32_t bpm = 0, bars = 0, step = 0; // step: steps already started
    uint16_t pattern[count] = {};         // bit 15 = first of 16 steps
    int64_t started = 0, due = never;
};

class Engine {
  public:
    Drive drives[count];
    Beat beat;
    uint16_t push_ms[count] = {default_push_ms, default_push_ms, default_push_ms, default_push_ms,
                               default_push_ms, default_push_ms, default_push_ms, default_push_ms};
    // Bit i: HDD i + 1 pushes with the bridge in reverse, for a coil wired the
    // other way round. Change it only while no drive is active.
    Mask reversed = 0;
    // Bit i: HDD i + 1 has no rubber (two-way tone, no hits). Change it only
    // while no drive is active.
    Mask free = 0;
    uint16_t tone_us[count] = {max_tone_push_us, max_tone_push_us, max_tone_push_us, max_tone_push_us,
                               max_tone_push_us, max_tone_push_us, max_tone_push_us, max_tone_push_us};
    bool active() const;
    // Hit strength per drive: push time, not a measured distance.
    Result set_push(const unsigned (&ms)[count]);
    // Longest tone push per drive, min_tone_push_us-max_tone_push_us; a running
    // tone keeps the value it started with.
    Result set_tone(const unsigned (&us)[count]);
    // Every start is accepted or refused as a whole. `faults`: bit k = slot k.
    Result play(Mask drives, uint32_t rate_mhz, uint32_t duration_ms, int faults, int64_t now);
    // tenths: strength 1-10 of the drive's push time (music player velocity); a
    // push never gets shorter than 1 ms.
    Result hit(Mask drives, int faults, int64_t now, unsigned tenths = 10);
    Result start_beat(uint32_t bpm, uint32_t bars, const uint16_t (&pattern)[count], int faults, int64_t now);
    // A tone lands softly; a hit or beat drive lets go at once.
    void stop(int drive, int64_t now);
    void stop_all(int64_t now);
    void power_lost();
    // Earliest coil change or beat step, or `never`.
    int64_t next_step() const;
    void tick(int64_t now, int faults);
    // Actuator branch module bits (actuator::bit order).
    actuator::Frame frame() const;

  private:
    void release(int index, Phase phase);
    void trigger(int index, int64_t now);
    void tick_beat(int64_t now);
    void tick_tone(Drive &drive, int64_t now);
    void tick_hit(int index, int64_t now);
    int64_t push_time(int index) const;
};
// Drives whose slot reports a ULT fault; one fault covers both drives of a slot.
Mask faulted(int faults);
const char *name(Phase phase);
const char *reply(Result result);
} // namespace hdd
