#include "led_boards.h"
#include <cassert>
#include <cstdio>

namespace {
actuator::Frame bit(int slot, int pin) { return actuator::Frame::bit(actuator::bit(slot, pin)); }
const actuator::Frame none;
} // namespace

int main() {
    leds::Boards boards;
    // Idle frame: every LED dark.
    assert(boards.update(none, 1000) == 0);
    // LSM1 (module 3 M1) bridge A forward (EEP + IN1): LSM1 lights, bit 8.
    const actuator::Frame a_forward = bit(8, 4) | bit(8, 0);
    assert(boards.update(a_forward, 2000) == 1u << 8);
    // Bridge B reverse on LSM3 (module 3 M3, IN4 only): LSM3 lights too; brake (IN1 and IN2) does not.
    const actuator::Frame b_reverse = bit(10, 3);
    const actuator::Frame brake = bit(9, 0) | bit(9, 1);
    assert(boards.update(b_reverse | brake, 3000) == ((1u << 10) | (1u << 8)));
    // Holds: LSM1 last drove at 2000, LSM3 at 3000.
    assert(boards.update(none, 2000 + leds::hold_us - 1) == ((1u << 10) | (1u << 8)));
    assert(boards.update(none, 2000 + leds::hold_us) == 1u << 10);
    assert(boards.update(none, 3000 + leds::hold_us) == 0);
    // A reserved slot (module 1 M3) lights nothing. Each HDD bridge has its own
    // LED: HDD1 (slot 1 A), HDD4 (slot 2 B), HDD5 (slot 5 A), HDD8 (slot 6 B);
    // a braking bridge (HDD2) stays dark.
    assert(boards.update(bit(2, 0) | bit(0, 0) | bit(0, 2) | bit(0, 3) | bit(1, 3) | bit(4, 0) | bit(5, 2), 100000) == 0x99);
    assert(boards.update(none, 100000 + leds::hold_us) == 0);
    // The LED bits follow the 72 module bits: HDD1 at bit 72, LSM4 at bit 83.
    assert(leds::with_leds(none, 1u | (1u << 11)) == (actuator::Frame::bit(72) | actuator::Frame::bit(83)));
    // Test: one LED at a time, HDD1-8 then LSM1-4, then around again.
    boards.start_test(200000);
    for (int i = 0; i < 2 * leds::count; ++i)
        assert(boards.update(a_forward, 200000 + i * leds::test_step_us) == 1u << (i % leds::count));
    // All on, then blink: on for blink_us, off for blink_us.
    boards.start_test(1000000, leds::all_on);
    assert(boards.mode == leds::all_on && boards.update(none, 5000000) == leds::all);
    boards.start_test(1000000, leds::blink);
    assert(boards.update(none, 1000000) == leds::all);
    assert(boards.update(none, 1000000 + leds::blink_us - 1) == leds::all);
    assert(boards.update(none, 1000000 + leds::blink_us) == 0);
    assert(boards.update(none, 1000000 + 2 * leds::blink_us) == leds::all);
    // Fixed bits replace the running light until reset; bits past LSM4 are dropped.
    boards.hold(0xF0FF);
    assert(boards.test && boards.update(a_forward, 10000000) == 0x00FF);
    boards.start_test(300000);
    assert(boards.update(none, 300000) == 1u);
    boards.hold(0x0F00);
    boards.reset();
    assert(boards.update(none, 900000) == 0);
    // Reset ends the test and forgets holds.
    boards.reset();
    assert(!boards.test && boards.update(none, 900000) == 0);
    std::puts("led boards ok");
    return 0;
}
