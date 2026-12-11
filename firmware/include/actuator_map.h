#pragma once
#include <cstdint>

// Actuator branch map (docs/WIRING.md#actuator-chain-map): the installed
// modules, which DRV8833 slot drives which instrument, and the frame type.
// Platform independent so host tests exercise the same code as the ESP32.
namespace actuator {
// Every module in the chain counts, populated or not, because its 595s are
// always fitted and shift 24 bits; a module left out here would shift its bits
// into the next module or the LED boards behind it.
constexpr int modules = 3;
constexpr int slots_per_module = 4;
constexpr int slots = modules * slots_per_module;
constexpr int module_bits = 24;
constexpr int module_frame_bits = modules * module_bits;

// Slot k (0-based) is module k / 4 + 1, M(k % 4 + 1).
enum class Use : uint8_t { reserved, spare, lsm };
// A reserved slot has no DRV8833 fitted: firmware keeps it asleep and coasting,
// refuses commands to it, and no instrument uses its ULT input. A spare slot has
// a DRV8833 but no instrument yet, because it is not decided whether it will
// drive an HDD, a stepper or a solenoid: only service mode drives it.
constexpr Use slot_use[slots] = {
    Use::spare, Use::spare, Use::reserved, Use::reserved, // module 1
    Use::spare, Use::spare, Use::reserved, Use::reserved, // module 2
    Use::lsm, Use::lsm, Use::lsm, Use::lsm,               // module 3
};
// LSM n (1-based) uses both bridges of slot lsm_slot[n - 1].
constexpr int lsm_slot[4] = {8, 9, 10, 11};

constexpr bool installed(int slot) {
    return slot >= 0 && slot < slots && slot_use[slot] != Use::reserved;
}
// Bit k = slot k, as the ULT fault mask.
constexpr int installed_mask() {
    int mask = 0;
    for (int k = 0; k < slots; ++k)
        if (installed(k))
            mask |= 1 << k;
    return mask;
}
// Frame bit of slot `slot`, pin 0-3 IN1-IN4, 4 EEP (docs/WIRING.md register table).
// Bit 0 is module 1 U2 QA; it is shifted last.
constexpr int bit(int slot, int pin) {
    return (slot / slots_per_module) * module_bits + (slot % slots_per_module) * 5 + pin;
}

// Bit set of the actuator branch: three modules and two LED boards need 88
// bits, more than one uint64_t.
struct Frame {
    static constexpr int capacity = 128;
    uint64_t word[2] = {};
    static constexpr Frame bit(int index) {
        Frame f;
        f.word[index / 64] = uint64_t{1} << (index % 64);
        return f;
    }
    constexpr bool test(int index) const { return (word[index / 64] >> (index % 64)) & 1; }
    constexpr Frame &operator|=(const Frame &o) {
        word[0] |= o.word[0];
        word[1] |= o.word[1];
        return *this;
    }
    constexpr Frame operator|(Frame o) const { return o |= *this; }
    constexpr bool operator==(const Frame &o) const { return word[0] == o.word[0] && word[1] == o.word[1]; }
    constexpr bool operator!=(const Frame &o) const { return !(*this == o); }
    constexpr explicit operator bool() const { return word[0] || word[1]; }
};
} // namespace actuator
