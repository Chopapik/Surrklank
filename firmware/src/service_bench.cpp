#include "service_bench.h"
#include <cstring>
#include <initializer_list>

namespace service {
namespace {
bool valid_line(fdd::Line line) {
    return fdd::is_select(line) || line == fdd::Line::motor || line == fdd::Line::dir;
}
} // namespace

void Bench::enter() {
    release();
    active = true;
}
void Bench::release() {
    for (int i = 0; i < fdd::count; ++i) {
        asserted[i] = 0;
        trains[i] = StepTrain{};
    }
    release_actuators();
}
void Bench::release_actuators() {
    for (int s = 0; s < slots; ++s) {
        eep[s] = false;
        bridge[s][0] = bridge[s][1] = Bridge::coast;
        driven_since[s][0] = driven_since[s][1] = 0;
    }
    actuator_changed = true;
}
void Bench::leave() {
    release();
    active = false;
}
bool Bench::set_line(int device, fdd::Line line, bool on) {
    if (!active || device < 1 || device > fdd::count || !valid_line(line))
        return false;
    const uint8_t bit = uint8_t(1u << static_cast<int>(line));
    if (on)
        asserted[device - 1] |= bit;
    else
        asserted[device - 1] &= uint8_t(~bit);
    return true;
}
bool Bench::step(int device, unsigned count, unsigned rate_hz, int64_t now) {
    if (!active || device < 1 || device > fdd::count || count < 1 || count > max_steps || rate_hz < 1 ||
        rate_hz > max_rate_hz)
        return false;
    auto &train = trains[device - 1];
    train = StepTrain{};
    train.remaining = count;
    train.period_us = 1000000u / rate_hz;
    train.due = now;
    return true;
}
bool Bench::set_eep(int slot, bool on) {
    if (!active || !actuator::installed(slot - 1))
        return false;
    eep[slot - 1] = on;
    if (!on)
        bridge[slot - 1][0] = bridge[slot - 1][1] = Bridge::coast;
    actuator_changed = true;
    return true;
}
bool Bench::set_bridge(int slot, int side, Bridge state, int64_t now) {
    if (!active || !actuator::installed(slot - 1) || side < 0 || side > 1)
        return false;
    bridge[slot - 1][side] = state;
    driven_since[slot - 1][side] = now;
    actuator_changed = true;
    return true;
}
void Bench::tick(int64_t now, int faults) {
    if (!active)
        return;
    for (auto &train : trains) {
        if (!train.remaining)
            continue;
        if (!train.low && now >= train.due) {
            train.low = true;
            train.low_since = now;
        } else if (train.low && now - train.low_since >= int64_t(fdd::step_low_us)) {
            train.low = false;
            --train.remaining;
            train.due += train.period_us;
        }
    }
    for (int s = 0; s < slots; ++s) {
        if (faults > 0 && (faults >> s & 1) && eep[s]) {
            eep[s] = false;
            bridge[s][0] = bridge[s][1] = Bridge::coast;
            actuator_changed = true;
        }
        for (int side = 0; side < 2; ++side) {
            const Bridge b = bridge[s][side];
            if ((b == Bridge::forward || b == Bridge::reverse) && now - driven_since[s][side] >= bridge_limit_us) {
                bridge[s][side] = Bridge::coast;
                actuator_changed = true;
            }
        }
    }
}
bool Bench::take_actuator_change() {
    const bool changed = actuator_changed;
    actuator_changed = false;
    return changed;
}
fdd::Frame Bench::fdd_frame() const {
    fdd::Frame image;
    for (int i = 0; i < fdd::count; ++i) {
        // Idle levels as in Engine::outputs(): every line HIGH (inactive).
        for (auto line : {fdd::Line::ds0, fdd::Line::ds1, fdd::Line::ds2, fdd::Line::motor, fdd::Line::dir,
                          fdd::Line::step})
            image |= fdd::output_mask(i, line);
        for (auto line : {fdd::Line::ds0, fdd::Line::ds1, fdd::Line::ds2, fdd::Line::motor, fdd::Line::dir})
            if (asserted[i] & (1u << static_cast<int>(line)))
                image &= ~fdd::output_mask(i, line);
        if (trains[i].low)
            image &= ~fdd::output_mask(i, fdd::Line::step);
    }
    return image;
}
actuator::Frame Bench::actuator_frame() const {
    actuator::Frame bits;
    for (int s = 0; s < slots; ++s) {
        if (!eep[s])
            continue; // a sleeping slot keeps IN LOW as well
        bits |= actuator::Frame::bit(actuator::bit(s, 4));
        for (int side = 0; side < 2; ++side) {
            const Bridge b = bridge[s][side];
            if (b == Bridge::forward || b == Bridge::brake)
                bits |= actuator::Frame::bit(actuator::bit(s, side * 2));
            if (b == Bridge::reverse || b == Bridge::brake)
                bits |= actuator::Frame::bit(actuator::bit(s, side * 2 + 1));
        }
    }
    return bits;
}
bool Bench::stepping() const {
    for (const auto &train : trains)
        if (train.remaining)
            return true;
    return false;
}
const char *name(Bridge state) {
    switch (state) {
    case Bridge::forward: return "FWD";
    case Bridge::reverse: return "REV";
    case Bridge::brake: return "BRAKE";
    default: return "COAST";
    }
}
bool parse_bridge(const char *text, Bridge &state) {
    for (auto candidate : {Bridge::coast, Bridge::forward, Bridge::reverse, Bridge::brake})
        if (!strcmp(text, name(candidate))) {
            state = candidate;
            return true;
        }
    return false;
}
} // namespace service
