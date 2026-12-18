#include "lsm_engine.h"

namespace lsm {
namespace {
// Wave drive: one bridge energized at a time, A+, B+, A-, B-. It halves the
// coil dissipation of two-phase drive, because DRV8833 modules have no current
// limit and a bare motor needs no torque. Values are DRV8833 IN pins (0 IN1 ...
// 3 IN4): IN1 HIGH drives bridge A forward, IN2 HIGH reverse.
constexpr int coil_pins[4] = {0, 2, 1, 3};
// Full step: both bridges on, one reverses per step, A+B+, A-B+, A-B-, A+B-,
// turning the same way as the wave sequence.
constexpr int full_pins[4][2] = {{0, 2}, {1, 2}, {1, 3}, {0, 3}};
} // namespace

Mask faulted(int faults) {
    Mask mask = 0;
    for (int i = 0; i < count; ++i)
        if (faults >> actuator::lsm_slot[i] & 1)
            mask |= Mask(1u << i);
    return mask;
}

bool Engine::active() const {
    for (const auto &motor : motors)
        if (motor.phase == Phase::playing)
            return true;
    return false;
}
bool Engine::start(Mask selected, uint32_t rate_mhz, uint32_t duration_ms, int faults, int64_t now, Drive drive) {
    if (!selected || selected >= (1u << count) || rate_mhz < min_rate_mhz || rate_mhz > max_rate_mhz ||
        duration_ms < 1 || duration_ms > max_duration_ms || faults < 0 || (faulted(faults) & selected))
        return false;
    // Step period in us: the requested frequency is the heard pitch.
    const int64_t period = 1000000000LL / (int64_t(rate_mhz) * steps_per_period);
    for (int i = 0; i < count; ++i) {
        if (!(selected & (1u << i)))
            continue;
        auto &motor = motors[i];
        const uint32_t sequence = motor.sequence + 1;
        motor = Motor{};
        motor.sequence = sequence;
        motor.phase = Phase::playing;
        motor.rate = rate_mhz;
        motor.duration = duration_ms;
        motor.started = now;
        motor.period = period;
        motor.drive = drive;
        // nSLEEP first; the first coil follows the wake time and the first step one period later.
        motor.due = now + wake_us;
    }
    dirty = true;
    return true;
}
void Engine::finish(Motor &motor, Phase phase, Error error) {
    motor.phase = phase;
    motor.error = error;
    ++motor.sequence;
    dirty = true;
}
void Engine::stop(int motor) {
    if (motor >= 1 && motor <= count && motors[motor - 1].phase == Phase::playing)
        finish(motors[motor - 1], Phase::stopped, Error::none);
}
void Engine::stop_all() {
    for (int i = 1; i <= count; ++i)
        stop(i);
}
void Engine::power_lost() {
    for (auto &motor : motors)
        if (motor.phase == Phase::playing)
            finish(motor, Phase::error, Error::power_lost);
}
int64_t Engine::next_step() const {
    int64_t next = INT64_MAX;
    for (const auto &motor : motors)
        if (motor.phase == Phase::playing && motor.due < next)
            next = motor.due;
    return next;
}
bool Engine::tick(int64_t now, int faults) {
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        auto &motor = motors[i];
        if (motor.phase != Phase::playing)
            continue;
        if (faults >= 0 && (faulted(faults) & (1u << i)) && !actuator::ult_blanked(motor.started, now)) {
            finish(motor, Phase::error, Error::fault);
            continue;
        }
        const int64_t elapsed = now - motor.started;
        motor.elapsed = uint32_t(elapsed / 1000);
        if (elapsed >= int64_t(motor.duration) * 1000) {
            motor.elapsed = motor.duration;
            finish(motor, Phase::stopped, Error::none);
            continue;
        }
        if (now < motor.due)
            continue;
        if (!motor.energized) {
            motor.energized = true;
            motor.due += motor.period;
            changed = true;
            continue;
        }
        motor.coil = uint8_t((motor.coil + 1) % 4);
        ++motor.steps;
        changed = true;
        // Late work starts a fresh period instead of a catch-up burst.
        motor.due += motor.period;
        if (motor.due <= now)
            motor.due = now + motor.period;
    }
    changed |= dirty;
    dirty = false;
    return changed;
}
actuator::Frame Engine::frame() const {
    actuator::Frame bits;
    for (int i = 0; i < count; ++i) {
        if (motors[i].phase != Phase::playing)
            continue; // asleep and coasting
        const int slot = actuator::lsm_slot[i];
        bits |= actuator::Frame::bit(actuator::bit(slot, 4));
        if (!motors[i].energized)
            continue;
        if (motors[i].drive == Drive::full) {
            bits |= actuator::Frame::bit(actuator::bit(slot, full_pins[motors[i].coil][0]));
            bits |= actuator::Frame::bit(actuator::bit(slot, full_pins[motors[i].coil][1]));
        } else {
            bits |= actuator::Frame::bit(actuator::bit(slot, coil_pins[motors[i].coil]));
        }
    }
    return bits;
}
const char *name(Phase phase) {
    switch (phase) {
    case Phase::playing: return "playing";
    case Phase::stopped: return "stopped";
    case Phase::error: return "error";
    default: return "idle";
    }
}
const char *name(Drive drive) { return drive == Drive::full ? "full" : "wave"; }
const char *name(Error error) {
    switch (error) {
    case Error::fault: return "fault";
    case Error::power_lost: return "power_lost";
    default: return "none";
    }
}
} // namespace lsm
