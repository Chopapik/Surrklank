#include "lsm_engine.h"
#include <cassert>
#include <cstring>

namespace {
actuator::Frame bit(int slot, int pin) { return actuator::Frame::bit(actuator::bit(slot, pin)); }
} // namespace

int main() {
    using lsm::Phase;
    lsm::Engine engine;
    // Refused as a whole: empty or too wide mask, rate, duration, unknown or faulted slots.
    assert(!engine.start(0, 100000, 1000, 0, 0));
    assert(!engine.start(16, 100000, 1000, 0, 0));
    assert(!engine.start(1, 999, 1000, 0, 0));
    assert(!engine.start(1, 300001, 1000, 0, 0));
    assert(!engine.start(1, 100000, 0, 0, 0));
    assert(!engine.start(1, 100000, 60001, 0, 0));
    assert(!engine.start(1, 100000, 1000, -1, 0)); // bus not live
    assert(!engine.start(3, 100000, 1000, 0x200, 0)); // LSM 2 (module 3 M2 = slot 10) reports ULT LOW
    assert(!engine.start(4, 100000, 1000, 0x400, 0)); // LSM 3 is module 3 M3 = slot 11
    assert(lsm::faulted(0xc00) == 0xc && lsm::faulted(0x0ff) == 0); // reserved and HDD slots are no LSM
    assert(!engine.active() && !engine.tick(0, 0) && !engine.frame());

    // LSM 1 at 100 Hz = 200 steps/s: EEP alone, bridge A forward after the wake
    // time, first step one period later.
    int64_t now = 1000000;
    assert(engine.start(1, 100000, 1000, 0, now));
    assert(engine.active() && engine.tick(now, 0)); // reports the start
    assert(engine.frame() == bit(8, 4));
    assert(engine.next_step() == now + lsm::wake_us);
    assert(!engine.tick(now + lsm::wake_us - 1, 0) && engine.frame() == bit(8, 4));
    assert(engine.tick(now + lsm::wake_us, 0));
    assert(engine.frame() == (bit(8, 4) | bit(8, 0)) && engine.motors[0].steps == 0);
    assert(engine.next_step() == now + lsm::wake_us + 5000);
    assert(!engine.tick(now + lsm::wake_us + 4999, 0));
    // Wave drive A+, B+, A-, B-, A+ on absolute 5 ms deadlines.
    const int pins[] = {2, 1, 3, 0};
    int64_t due = now + lsm::wake_us + 5000;
    for (int pin : pins) {
        assert(engine.tick(due, 0));
        assert(engine.frame() == (bit(8, 4) | bit(8, pin)));
        due += 5000;
        assert(engine.next_step() == due);
    }
    assert(engine.motors[0].steps == 4);
    // Late work starts a fresh period instead of a catch-up burst.
    assert(engine.tick(due + 12500, 0) && engine.motors[0].steps == 5);
    assert(engine.next_step() == due + 17500);
    // Duration expiry: asleep and coasting, elapsed reports the duration.
    assert(engine.tick(now + 1000000, 0));
    assert(engine.motors[0].phase == Phase::stopped && engine.motors[0].elapsed == 1000);
    assert(!engine.frame() && !engine.active() && engine.next_step() == INT64_MAX);
    assert(!engine.tick(now + 1000100, 0));

    // LSM 3 and 4 start together on module 3 slots M3 and M4; stop one, then all.
    assert(engine.start(12, 300000, 60000, 0x101, now)); // faults on unselected slots are fine
    assert(engine.tick(now, 0x101) && engine.frame() == (bit(10, 4) | bit(11, 4)));
    assert(engine.tick(now + lsm::wake_us, 0x101) &&
           engine.frame() == (bit(10, 4) | bit(10, 0) | bit(11, 4) | bit(11, 0)));
    assert(actuator::bit(11, 4) == 48 + 19); // module 3 M4 EEP = U4 QD
    engine.stop(3);
    assert(engine.tick(now + 10, 0) && engine.frame() == (bit(11, 4) | bit(11, 0)));
    engine.stop_all();
    assert(engine.tick(now + 20, 0) && !engine.frame());
    assert(engine.motors[2].phase == Phase::stopped && engine.motors[3].phase == Phase::stopped);

    // ULT LOW right after nSLEEP rises is ignored for actuator::ult_blank_us;
    // after that a ULT fault puts the slot to sleep with an error.
    assert(engine.start(2, 100000, 5000, 0, now));
    engine.tick(now + 100, 0x200);
    assert(engine.motors[1].phase == Phase::playing);
    assert(engine.tick(now + lsm::wake_us, 0x200) && engine.motors[1].phase == Phase::playing);
    assert(!engine.tick(now + actuator::ult_blank_us - 1, 0x200) && engine.motors[1].phase == Phase::playing);
    assert(engine.tick(now + actuator::ult_blank_us, 0x200) && !engine.frame());
    assert(engine.motors[1].phase == Phase::error && engine.motors[1].error == lsm::Error::fault);
    // A new start clears the error; power loss ends it again.
    assert(engine.start(2, 100000, 5000, 0, now));
    assert(engine.motors[1].error == lsm::Error::none);
    engine.power_lost();
    assert(engine.motors[1].phase == Phase::error && engine.motors[1].error == lsm::Error::power_lost);
    assert(!engine.frame() && !engine.active());

    // Full drive (two-coil experiment): both bridges after the wake, A+B+, then
    // A-B+, A-B-, A+B-, A+B+ on the same cadence as wave drive.
    engine = lsm::Engine{};
    assert(engine.start(1, 100000, 1000, 0, now, lsm::Drive::full));
    assert(engine.motors[0].drive == lsm::Drive::full && !strcmp(lsm::name(engine.motors[0].drive), "full"));
    assert(engine.tick(now, 0) && engine.frame() == bit(8, 4));
    assert(engine.tick(now + lsm::wake_us, 0));
    assert(engine.frame() == (bit(8, 4) | bit(8, 0) | bit(8, 2)));
    const int full[][2] = {{1, 2}, {1, 3}, {0, 3}, {0, 2}};
    due = now + lsm::wake_us + 5000;
    for (const auto &pair : full) {
        assert(engine.tick(due, 0));
        assert(engine.frame() == (bit(8, 4) | bit(8, pair[0]) | bit(8, pair[1])));
        due += 5000;
    }
    // A later start without a drive is wave again.
    assert(engine.start(1, 100000, 1000, 0, due));
    assert(engine.motors[0].drive == lsm::Drive::wave);
    return 0;
}
