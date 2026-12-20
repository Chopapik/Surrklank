#include "hdd_engine.h"

namespace hdd {
namespace {
int64_t step_time(const Beat &beat, uint32_t step) {
    // Absolute sixteenth-note grid, so rounding never accumulates.
    return beat.started + int64_t(step) * 15000000 / beat.bpm;
}
} // namespace

Mask faulted(int faults) {
    Mask mask = 0;
    for (int i = 0; i < count; ++i)
        if (faults >> actuator::hdd_slot[i] & 1)
            mask |= Mask(1u << i);
    return mask;
}
bool Engine::active() const {
    if (beat.active)
        return true;
    for (const auto &drive : drives)
        if (drive.coil != Coil::off)
            return true;
    return false;
}
Result Engine::set_push(const unsigned (&ms)[count]) {
    for (int i = 0; i < count; ++i)
        if (ms[i] < min_push_ms || ms[i] > max_push_ms)
            return Result::invalid;
    for (int i = 0; i < count; ++i)
        push_ms[i] = uint16_t(ms[i]);
    return Result::ok;
}
Result Engine::hit(Mask selected, int faults, int64_t now, unsigned tenths) {
    if (!selected || tenths < min_strength || tenths > max_strength)
        return Result::invalid;
    if (faults < 0 || (faulted(faults) & selected))
        return Result::fault;
    for (int i = 0; i < count; ++i) {
        const auto &drive = drives[i];
        if ((selected & (1u << i)) && (drive.pending || drive.coil == Coil::push || now < drive.rest_until))
            return Result::busy;
    }
    for (int i = 0; i < count; ++i)
        if (selected & (1u << i)) {
            if (drives[i].phase != Phase::beat)
                drives[i].phase = Phase::hit;
            const int64_t push = int64_t(push_ms[i]) * 100 * tenths;
            drives[i].push_us = tenths == max_strength ? 0 : push < 1000 ? 1000 : push;
            trigger(i, now);
        }
    return Result::ok;
}
Result Engine::start_beat(uint32_t bpm, uint32_t bars, const uint16_t (&pattern)[count], int faults, int64_t now) {
    if (bpm < min_bpm || bpm > max_bpm || bars < 1 || bars > max_bars)
        return Result::invalid;
    Mask selected = 0;
    for (int i = 0; i < count; ++i)
        if (pattern[i])
            selected |= Mask(1u << i);
    if (!selected)
        return Result::invalid;
    if (faults < 0 || (faulted(faults) & selected))
        return Result::fault;
    for (int i = 0; i < count; ++i)
        if ((selected & (1u << i)) && drives[i].phase == Phase::hit)
            return Result::busy;
    // A new beat replaces the running one.
    for (int i = 0; i < count; ++i)
        if (drives[i].phase == Phase::beat)
            release(i, Phase::stopped);
    beat = Beat{};
    beat.active = true;
    beat.bpm = bpm;
    beat.bars = bars;
    beat.started = now + wake_us;
    beat.due = beat.started;
    for (int i = 0; i < count; ++i) {
        beat.pattern[i] = pattern[i];
        if (!pattern[i])
            continue;
        const int64_t rest = drives[i].rest_until;
        drives[i] = Drive{};
        drives[i].phase = Phase::beat;
        drives[i].coil = Coil::coast; // awake for the whole beat
        drives[i].rest_until = rest;
        drives[i].woke = now;
    }
    return Result::ok;
}
void Engine::release(int index, Phase phase) {
    auto &drive = drives[index];
    drive.phase = phase;
    drive.coil = Coil::off;
    drive.pending = false;
    drive.due = never;
    // A beat without drives has nothing left to do.
    if (beat.active && beat.pattern[index]) {
        beat.pattern[index] = 0;
        bool any = false;
        for (auto steps : beat.pattern)
            any |= steps != 0;
        if (!any) {
            beat.active = false;
            beat.due = never;
        }
    }
}
void Engine::stop(int number) {
    if (number < 1 || number > count)
        return;
    const auto &drive = drives[number - 1];
    if (drive.phase == Phase::beat || drive.phase == Phase::hit)
        release(number - 1, Phase::stopped);
}
void Engine::stop_all() {
    for (int i = 1; i <= count; ++i)
        stop(i);
}
void Engine::power_lost() {
    for (int i = 0; i < count; ++i)
        if (drives[i].coil != Coil::off)
            release(i, Phase::power_lost);
}
int64_t Engine::next_step() const {
    int64_t next = beat.due;
    for (const auto &drive : drives)
        if (drive.due < next)
            next = drive.due;
    return next;
}
void Engine::trigger(int index, int64_t now) {
    auto &drive = drives[index];
    if (drive.pending || drive.coil == Coil::push || now < drive.rest_until)
        return;
    if (drive.coil == Coil::off) {
        drive.coil = Coil::coast;
        drive.woke = now;
        drive.pending = true;
        drive.due = now + wake_us;
    } else {
        drive.coil = Coil::push;
        drive.due = now + push_time(index);
    }
}
int64_t Engine::push_time(int index) const {
    return drives[index].push_us ? drives[index].push_us : int64_t(push_ms[index]) * 1000;
}
void Engine::tick_beat(int64_t now) {
    if (!beat.active || now < beat.due)
        return;
    const uint32_t total = beat.bars * steps_per_bar;
    // Late work skips missed steps instead of playing them as a burst.
    while (beat.step < total && step_time(beat, beat.step + 1) <= now)
        ++beat.step;
    if (beat.step >= total) {
        beat.active = false;
        beat.due = never;
        for (int i = 0; i < count; ++i)
            if (drives[i].phase == Phase::beat)
                release(i, Phase::stopped);
        return;
    }
    const uint16_t bit = uint16_t(0x8000u >> (beat.step % steps_per_bar));
    for (int i = 0; i < count; ++i)
        if (beat.pattern[i] & bit) {
            drives[i].push_us = 0;
            trigger(i, now);
        }
    ++beat.step;
    beat.due = step_time(beat, beat.step);
}
void Engine::tick_hit(int index, int64_t now) {
    auto &drive = drives[index];
    if (now < drive.due)
        return;
    if (drive.pending) {
        drive.pending = false;
        drive.coil = Coil::push;
        drive.due = now + push_time(index);
    } else if (drive.coil == Coil::push) {
        drive.rest_until = now + push_time(index);
        drive.due = never;
        // Letting go without braking: the rubber slams the arm into its stop.
        if (drive.phase == Phase::beat)
            drive.coil = Coil::coast;
        else
            release(index, Phase::stopped);
    }
}
void Engine::tick(int64_t now, int faults) {
    if (faults > 0)
        for (int i = 0; i < count; ++i)
            if ((faulted(faults) & (1u << i)) && drives[i].coil != Coil::off &&
                !actuator::ult_blanked(drives[i].woke, now))
                release(i, Phase::fault);
    // Coils let go before a beat step may push them again.
    for (int i = 0; i < count; ++i)
        if (drives[i].phase == Phase::beat || drives[i].phase == Phase::hit)
            tick_hit(i, now);
    tick_beat(now);
}
actuator::Frame Engine::frame() const {
    actuator::Frame bits;
    for (int i = 0; i < count; ++i) {
        if (drives[i].coil == Coil::off)
            continue;
        const int slot = actuator::hdd_slot[i], in = (i % 2) * 2, back = reversed >> i & 1;
        bits |= actuator::Frame::bit(actuator::bit(slot, 4));
        if (drives[i].coil == Coil::push)
            bits |= actuator::Frame::bit(actuator::bit(slot, in + back));
    }
    return bits;
}
const char *name(Phase phase) {
    switch (phase) {
    case Phase::beat: return "beat";
    case Phase::hit: return "hit";
    case Phase::stopped: return "stopped";
    case Phase::fault: return "fault";
    case Phase::power_lost: return "power_lost";
    default: return "idle";
    }
}
const char *reply(Result result) {
    switch (result) {
    case Result::ok: return "HDD OK";
    case Result::busy: return "ERR HDD BUSY";
    case Result::fault: return "ERR HDD FAULT";
    default: return "ERR HDD INVALID";
    }
}
} // namespace hdd
