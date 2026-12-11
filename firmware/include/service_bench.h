#pragma once
#include "actuator_map.h"
#include "fdd_engine.h"
#include <cstdint>

// Service mode (docs/FIRMWARE.md#service-mode): manual FDD and DRV8833 outputs
// for hardware bring-up, without the Laboratory TRACK0 checks. Platform
// independent so host tests exercise the same code as the ESP32.
namespace service {
constexpr int slots = actuator::slots;
constexpr unsigned max_steps = 200;
constexpr unsigned max_rate_hz = 300;
// A forward or reverse bridge returns to coast after this time, because a
// constant current heats an LSM or VCM coil and a forgotten switch would burn it.
constexpr int64_t bridge_limit_us = 2000000;

enum class Bridge : uint8_t { coast, forward, reverse, brake };

struct StepTrain {
    unsigned remaining = 0;
    uint32_t period_us = 0;
    int64_t due = 0, low_since = 0;
    bool low = false;
};

class Bench {
  public:
    bool active = false;
    // Asserted (electrically LOW) lines per drive, bit = fdd::Line (ds0..dir).
    uint8_t asserted[fdd::count] = {};
    StepTrain trains[fdd::count];
    bool eep[slots] = {};
    Bridge bridge[slots][2] = {};
    int64_t driven_since[slots][2] = {};

    void enter();
    // Releases every FDD line, cancels STEP trains, coasts and sleeps every slot.
    void release();
    // Coasts and sleeps every actuator slot; FDD lines keep their state.
    void release_actuators();
    void leave();
    bool set_line(int device, fdd::Line line, bool on);
    bool step(int device, unsigned count, unsigned rate_hz, int64_t now);
    // Slots are 1-based over the whole chain; a reserved slot is refused.
    bool set_eep(int slot, bool on);
    bool set_bridge(int slot, int side, Bridge state, int64_t now);
    // Advances STEP trains, applies the bridge time limit and puts a slot with a
    // ULT fault (bit k = slot k) to sleep.
    void tick(int64_t now, int faults);
    // True once after any change of the actuator outputs.
    bool take_actuator_change();
    fdd::Frame fdd_frame() const;
    actuator::Frame actuator_frame() const;
    bool stepping() const;

  private:
    bool actuator_changed = false;
};
const char *name(Bridge state);
bool parse_bridge(const char *text, Bridge &state);
} // namespace service
