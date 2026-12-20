#include "hdd_engine.h"

namespace hdd {
namespace {
int64_t step_time(const Beat &beat, uint32_t step) {
    // Absolute sixteenth-note grid, so rounding never accumulates.
    return beat.started + int64_t(step) * 15000000 / beat.bpm;
}
// A free drive pushes every half period, so its pushes are half as long.
int64_t tone_step(const Drive &drive) {
    return drive.free ? drive.period / 2 : drive.period;
}
int64_t tone_push(const Drive &drive, int64_t now) {
    const int64_t step = tone_step(drive);
    int64_t push = step / 2 < drive.tone_us ? step / 2 : drive.tone_us;
    const int64_t left = drive.end - now;
    if (left < drive.fade)
        push = push * left / drive.fade;
    return push < min_tone_push_us ? min_tone_push_us : push;
}
bool in_tone(const Drive &drive) {
    return drive.phase == Phase::playing || drive.phase == Phase::landing;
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
Result Engine::set_tone(const unsigned (&us)[count]) {
    for (int i = 0; i < count; ++i)
        if (us[i] < min_tone_push_us || us[i] > max_tone_push_us)
            return Result::invalid;
    for (int i = 0; i < count; ++i)
        tone_us[i] = uint16_t(us[i]);
    return Result::ok;
}
Result Engine::play(Mask selected, uint32_t rate_mhz, uint32_t duration_ms, int faults, int64_t now) {
    if (!selected || rate_mhz < min_rate_mhz || rate_mhz > max_rate_mhz || duration_ms < 1 ||
        duration_ms > max_tone_ms)
        return Result::invalid;
    if (faults < 0 || (faulted(faults) & selected))
        return Result::fault;
    // A free drive changes its coil twice per period, so it counts twice; drives
    // started together with the same kind of tone share their edges.
    uint32_t load = 0;
    bool rubber_new = false, free_new = false;
    for (int i = 0; i < count; ++i) {
        const auto &drive = drives[i];
        if (selected & (1u << i)) {
            if (drive.phase == Phase::beat || drive.phase == Phase::hit)
                return Result::busy;
            (free & (1u << i) ? free_new : rubber_new) = true;
            continue;
        }
        if (!in_tone(drive))
            continue;
        bool counted = false;
        for (int k = 0; k < i; ++k)
            counted |= !(selected & (1u << k)) && in_tone(drives[k]) && drives[k].started == drive.started &&
                       drives[k].rate == drive.rate && drives[k].free == drive.free;
        if (!counted)
            load += drive.free ? 2 * drive.rate : drive.rate;
    }
    load += (rubber_new ? rate_mhz : 0) + (free_new ? 2 * rate_mhz : 0);
    if (load > max_load_mhz)
        return Result::load;
    for (int i = 0; i < count; ++i) {
        if (!(selected & (1u << i)))
            continue;
        Drive drive;
        drive.phase = Phase::playing;
        drive.coil = Coil::coast;
        drive.rate = rate_mhz;
        drive.duration = duration_ms;
        drive.started = now;
        drive.woke = drives[i].coil == Coil::off ? now : drives[i].woke;
        drive.period = 1000000000LL / rate_mhz;
        drive.free = free >> i & 1;
        drive.tone_us = tone_us[i];
        drive.due = now + wake_us;
        drive.end = now + int64_t(duration_ms) * 1000;
        const int64_t half = int64_t(duration_ms) * 500;
        drive.fade = half < fade_us ? half : fade_us;
        drives[i] = drive;
    }
    return Result::ok;
}
Result Engine::hit(Mask selected, int faults, int64_t now, unsigned tenths) {
    if (!selected || tenths < min_strength || tenths > max_strength)
        return Result::invalid;
    if (faults < 0 || (faulted(faults) & selected))
        return Result::fault;
    if (free & selected)
        return Result::free;
    for (int i = 0; i < count; ++i) {
        const auto &drive = drives[i];
        if ((selected & (1u << i)) &&
            (in_tone(drive) || drive.pending || drive.coil == Coil::push || now < drive.rest_until))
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
    if (free & selected)
        return Result::free;
    for (int i = 0; i < count; ++i)
        if ((selected & (1u << i)) && (in_tone(drives[i]) || drives[i].phase == Phase::hit))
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
    drive.due = drive.end = never;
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
void Engine::stop(int number, int64_t now) {
    if (number < 1 || number > count)
        return;
    auto &drive = drives[number - 1];
    if (drive.phase == Phase::playing) {
        drive.phase = Phase::landing;
        if (drive.end - now > drive.fade)
            drive.end = now + drive.fade;
    } else if (drive.phase == Phase::beat || drive.phase == Phase::hit)
        release(number - 1, Phase::stopped);
}
void Engine::stop_all(int64_t now) {
    for (int i = 1; i <= count; ++i)
        stop(i, now);
}
void Engine::power_lost() {
    for (int i = 0; i < count; ++i)
        if (drives[i].coil != Coil::off)
            release(i, Phase::power_lost);
}
int64_t Engine::next_step() const {
    int64_t next = beat.due;
    for (const auto &drive : drives) {
        if (drive.due < next)
            next = drive.due;
        if (drive.end < next)
            next = drive.end;
    }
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
void Engine::tick_tone(Drive &drive, int64_t now) {
    if (drive.phase == Phase::playing) {
        const int64_t elapsed = (now - drive.started) / 1000;
        drive.elapsed = elapsed < int64_t(drive.duration) ? uint32_t(elapsed) : drive.duration;
    }
    if (drive.coil == Coil::brake) {
        if (now >= drive.due) {
            drive.phase = Phase::stopped;
            drive.coil = Coil::off;
            drive.due = never;
        }
    } else if (now >= drive.end) {
        drive.phase = Phase::landing;
        drive.coil = Coil::brake;
        drive.due = now + brake_us;
        drive.end = never;
    } else if (now >= drive.due) {
        if (drive.coil == Coil::push || drive.coil == Coil::pull) {
            drive.coil = Coil::coast;
            drive.due = drive.cycle;
        } else {
            // Late work starts a fresh period instead of a catch-up burst.
            const int64_t step = tone_step(drive);
            drive.cycle = drive.due + step;
            int64_t push = tone_push(drive, now);
            // A free arm gets half a first push, so its speed swings evenly around
            // zero and it shakes in place instead of creeping towards one end.
            if (drive.free && drive.pushes == 0)
                push = push / 2 < min_tone_push_us ? min_tone_push_us : push / 2;
            if (drive.cycle <= now + push)
                drive.cycle = now + step;
            drive.coil = drive.free && drive.pushes % 2 ? Coil::pull : Coil::push;
            ++drive.pushes;
            drive.due = now + push;
        }
    }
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
    for (int i = 0; i < count; ++i) {
        if (in_tone(drives[i]))
            tick_tone(drives[i], now);
        else if (drives[i].phase == Phase::beat || drives[i].phase == Phase::hit)
            tick_hit(i, now);
    }
    tick_beat(now);
}
actuator::Frame Engine::frame() const {
    actuator::Frame bits;
    for (int i = 0; i < count; ++i) {
        if (drives[i].coil == Coil::off)
            continue;
        const int slot = actuator::hdd_slot[i], in = (i % 2) * 2, back = reversed >> i & 1;
        bits |= actuator::Frame::bit(actuator::bit(slot, 4));
        const Coil coil = drives[i].coil;
        if (coil == Coil::push || coil == Coil::brake)
            bits |= actuator::Frame::bit(actuator::bit(slot, in + back));
        if (coil == Coil::pull || coil == Coil::brake)
            bits |= actuator::Frame::bit(actuator::bit(slot, in + 1 - back));
    }
    return bits;
}
const char *name(Phase phase) {
    switch (phase) {
    case Phase::playing: return "playing";
    case Phase::landing: return "landing";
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
    case Result::load: return "ERR HDD LOAD";
    case Result::fault: return "ERR HDD FAULT";
    case Result::free: return "ERR HDD FREE";
    default: return "ERR HDD INVALID";
    }
}
} // namespace hdd
