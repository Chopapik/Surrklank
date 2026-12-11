// Host test of the service-mode bench (docs/FIRMWARE.md#service-mode).
#include "service_bench.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using service::Bench;
using service::Bridge;

static bool low(const fdd::Frame &f, int drive, fdd::Line line) { return !f.test(fdd::output_bit(drive, line)); }

int main() {
    Bench bench;
    // Nothing is accepted before entering, and the idle frame keeps every line HIGH.
    assert(!bench.set_line(1, fdd::Line::ds1, true));
    assert(!bench.step(1, 5, 100, 0));
    bench.enter();
    for (auto line : {fdd::Line::ds0, fdd::Line::ds1, fdd::Line::ds2, fdd::Line::motor, fdd::Line::dir, fdd::Line::step})
        assert(!low(bench.fdd_frame(), 0, line));

    // Latched levels: asserted means LOW, on the right drive only.
    assert(bench.set_line(2, fdd::Line::ds1, true));
    assert(bench.set_line(2, fdd::Line::dir, true));
    assert(low(bench.fdd_frame(), 1, fdd::Line::ds1) && low(bench.fdd_frame(), 1, fdd::Line::dir));
    assert(!low(bench.fdd_frame(), 0, fdd::Line::ds1) && !low(bench.fdd_frame(), 1, fdd::Line::motor));
    assert(!bench.set_line(2, fdd::Line::step, true)); // STEP only as a train
    assert(!bench.set_line(13, fdd::Line::ds1, true));

    // STEP train: limits, then N falling edges at the requested period.
    assert(!bench.step(1, 0, 100, 0) && !bench.step(1, 201, 100, 0) && !bench.step(1, 5, 301, 0));
    assert(bench.step(1, 3, 100, 0));
    int edges = 0;
    bool was_low = false;
    for (int64_t t = 0; t <= 100000; t += 100) {
        bench.tick(t, 0);
        const bool is_low = low(bench.fdd_frame(), 0, fdd::Line::step);
        if (is_low && !was_low) {
            ++edges;
            assert(t % 10000 == 0); // 100 Hz = every 10 ms
        }
        was_low = is_low;
    }
    assert(edges == 3 && !bench.stepping());

    // Actuators: EEP plus bridge levels in the documented bit order.
    assert(bench.take_actuator_change());
    assert(bench.set_eep(1, true));
    assert(bench.set_bridge(1, 0, Bridge::forward, 0));
    assert(bench.set_bridge(2, 1, Bridge::brake, 0)); // slot 2 asleep: IN stay LOW
    assert(!bench.set_eep(service::slots + 1, true)); // past the chain
    // Reserved slots (no DRV8833 fitted) are refused: module 1 M3/M4, module 2 M3/M4.
    for (int slot : {3, 4, 7, 8}) {
        assert(!bench.set_eep(slot, true));
        assert(!bench.set_bridge(slot, 0, Bridge::forward, 0));
    }
    assert(actuator::installed_mask() == 0xf33);
    // Spare slots (modules 1-2 M1-M2) and LSM slots are driven by hand. Module 3
    // M4 (slot 12, LSM 4) EEP is the last module bit used.
    assert(bench.set_eep(12, true));
    actuator::Frame bits = bench.actuator_frame();
    assert(bits == (actuator::Frame::bit(actuator::bit(0, 4)) | actuator::Frame::bit(actuator::bit(0, 0)) |
                    actuator::Frame::bit(actuator::bit(11, 4))));
    assert(actuator::bit(11, 4) == 48 + 19); // module 3 M4 EEP = U4 QD
    assert(bench.set_eep(12, false));
    assert(bench.take_actuator_change() && !bench.take_actuator_change());

    // Forward returns to coast after 2 s; brake is not time-limited.
    assert(bench.set_bridge(1, 1, Bridge::brake, 0));
    bench.tick(1999999, 0);
    assert(bench.bridge[0][0] == Bridge::forward);
    bench.tick(2000000, 0);
    assert(bench.bridge[0][0] == Bridge::coast && bench.bridge[0][1] == Bridge::brake);
    assert(bench.take_actuator_change());

    // A ULT fault on an awake slot sleeps it; -1 (bus not live) is ignored.
    bench.tick(2000100, -1);
    assert(bench.eep[0]);
    bench.tick(2000200, 1);
    assert(!bench.eep[0] && bench.bridge[0][1] == Bridge::coast && !bench.actuator_frame());

    // Leaving releases everything and refuses further commands.
    bench.set_line(3, fdd::Line::motor, true);
    bench.set_eep(2, true);
    bench.leave();
    assert(!bench.active && !low(bench.fdd_frame(), 2, fdd::Line::motor) && !bench.actuator_frame());
    assert(!bench.set_eep(2, true));

    Bridge parsed;
    assert(service::parse_bridge("REV", parsed) && parsed == Bridge::reverse && !service::parse_bridge("rev", parsed));
    std::puts("service bench ok");
    return 0;
}
