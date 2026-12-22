#include "hdd_engine.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
using hdd::Coil;
using hdd::Phase;
using hdd::Result;
actuator::Frame bit(int slot, int pin) { return actuator::Frame::bit(actuator::bit(slot, pin)); }

// Runs every deadline up to `until`; returns pushes of `drive`, checks their length.
struct Run {
    int pushes = 0;
    int64_t longest = 0, shortest = INT64_MAX, first = -1, last = -1;
};
Run run(hdd::Engine &engine, int drive, int64_t until, int64_t late = 0) {
    Run result;
    Coil before = engine.drives[drive - 1].coil;
    int64_t since = -1; // a push already running at the start is not measured
    while (engine.next_step() <= until) {
        const int64_t now = engine.next_step() + late;
        engine.tick(now, 0);
        assert(engine.next_step() > now - late); // every tick makes progress
        const Coil coil = engine.drives[drive - 1].coil;
        if (coil == Coil::push && before != Coil::push) {
            ++result.pushes;
            since = now;
            if (result.first < 0)
                result.first = now;
            result.last = now;
        } else if (coil != Coil::push && before == Coil::push && since >= 0) {
            const int64_t width = now - since;
            if (width > result.longest) result.longest = width;
            if (width < result.shortest) result.shortest = width;
        }
        before = coil;
    }
    return result;
}

void hits() {
    hdd::Engine engine;
    unsigned push[hdd::count] = {10, 30, 10, 10, 10, 10, 10, 1};
    assert(engine.set_push(push) == Result::ok);
    push[0] = 2001;
    assert(engine.set_push(push) == Result::invalid && engine.push_ms[0] == 10);
    push[0] = 0;
    assert(engine.set_push(push) == Result::invalid);
    assert(engine.hit(0, 0, 0) == Result::invalid && engine.hit(1, 1, 0) == Result::fault);
    assert(engine.hit(1, -1, 0) == Result::fault);
    assert(engine.hit(2, 1, 0) == Result::fault); // HDD 2 shares slot 1 with HDD 1
    assert(hdd::faulted(0x10) == 0x30 && hdd::faulted(0xf00) == 0);
    assert(!engine.active() && engine.next_step() == hdd::never && !engine.frame());
    // HDD 2 is bridge B of slot 1: wake, push for its strength, let go without braking.
    assert(engine.hit(3, 0, 0) == Result::ok && engine.frame() == bit(0, 4));
    assert(engine.hit(1, 0, 10) == Result::busy); // still waking
    engine.tick(1000, 0);
    assert(engine.frame() == (bit(0, 4) | bit(0, 0) | bit(0, 2)));
    engine.tick(11000, 0);
    assert(engine.drives[0].phase == Phase::stopped);
    assert(engine.frame() == (bit(0, 4) | bit(0, 2))); // HDD 2 keeps the shared slot awake
    engine.tick(31000, 0);
    assert(!engine.frame() && !engine.active());
    // A coil rests as long as it was pushed.
    assert(engine.hit(2, 0, 60999) == Result::busy && engine.hit(2, 0, 61000) == Result::ok);
    engine.stop(2);
    assert(!engine.active() && !engine.frame());

    // Music player strength: tenths of the drive's push, never under 1 ms.
    hdd::Engine strong;
    assert(strong.hit(1, 0, 0, 0) == Result::invalid && strong.hit(1, 0, 0, 11) == Result::invalid);
    assert(strong.hit(1, 0, 0, 5) == Result::ok);
    strong.tick(1000, 0);
    assert(strong.drives[0].coil == Coil::push && strong.next_step() == 6000); // 5 of 10 ms
    strong.tick(6000, 0);
    assert(strong.drives[0].phase == Phase::stopped && strong.drives[0].rest_until == 11000);
    assert(strong.hit(1, 0, 11000, 1) == Result::ok);
    strong.tick(12000, 0);
    assert(strong.next_step() == 13000); // 1 ms floor
}

void directions() {
    hdd::Engine engine;
    engine.reversed = 0x02; // HDD 2 (slot 1, bridge B) is wired the other way round
    assert(engine.hit(3, 0, 0) == Result::ok);
    engine.tick(1000, 0);
    assert(engine.frame() == (bit(0, 4) | bit(0, 0) | bit(0, 3)));
}

void beats() {
    hdd::Engine engine;
    uint16_t pattern[hdd::count] = {0x8888, 0x0808};
    uint16_t none[hdd::count] = {};
    assert(engine.start_beat(120, 2, none, 0, 0) == Result::invalid);
    assert(engine.start_beat(0, 2, pattern, 0, 0) == Result::invalid);
    assert(engine.start_beat(1000, 2, pattern, 0, 0) == Result::invalid);
    assert(engine.start_beat(120, 0, pattern, 0, 0) == Result::invalid);
    assert(engine.start_beat(120, 1000, pattern, 0, 0) == Result::invalid);
    assert(engine.start_beat(120, 2, pattern, 1, 0) == Result::fault);
    // 120 BPM: a step is 125 ms, two bars of four hits are 4 s.
    assert(engine.start_beat(120, 2, pattern, 0, 0) == Result::ok);
    const Run beat = run(engine, 1, 5000000);
    assert(beat.pushes == 8 && beat.first == 1000 && beat.last == 1000 + 28 * 125000);
    assert(beat.longest == 10000 && beat.shortest == 10000);
    assert(!engine.beat.active && engine.drives[0].phase == Phase::stopped && !engine.frame());
    // 70 BPM does not divide evenly: the absolute grid keeps the last step exact.
    uint16_t last[hdd::count] = {0x0001};
    assert(engine.start_beat(70, 64, last, 0, 9000000) == Result::ok);
    const Run slow = run(engine, 1, 300000000);
    assert(slow.pushes == 64 && slow.last == 9001000 + 1023LL * 15000000 / 70);

    // A 100 ms push is longer than a 62.5 ms step: hits that come before the coil
    // has rested as long as it was pushed are skipped, so it is on half the time.
    engine = hdd::Engine{};
    unsigned strong[hdd::count] = {100, 10, 10, 10, 10, 10, 10, 10};
    uint16_t every[hdd::count] = {0xffff};
    assert(engine.set_push(strong) == Result::ok && engine.start_beat(240, 1, every, 0, 0) == Result::ok);
    const Run dense = run(engine, 1, 5000000);
    assert(dense.pushes == 4 && dense.longest == 100000 && dense.shortest == 100000);
    assert(!engine.active());

    engine = hdd::Engine{};
    assert(engine.start_beat(240, 1, pattern, 0, 0) == Result::ok);
    unsigned push[hdd::count] = {15, 10, 10, 10, 10, 10, 10, 10};
    assert(engine.set_push(push) == Result::ok); // also while the beat plays
    // A hit on a drive outside the beat plays along.
    assert(engine.hit(0x08, 0, 0) == Result::ok);
    uint16_t fourth[hdd::count] = {0, 0, 0, 1};
    assert(engine.start_beat(120, 1, fourth, 0, 0) == Result::busy && engine.beat.bpm == 240);
    // Stopping every beat drive ends the beat; late steps are skipped, not burst.
    engine.stop(1);
    assert(engine.beat.active);
    engine.tick(1000 + 4 * 62500 + 100, 0);
    assert(engine.beat.step == 5 && engine.drives[1].coil == Coil::push);
    engine.stop(2);
    assert(!engine.beat.active && engine.drives[3].coil == Coil::push); // HDD 4 still hits
    // A fault ends both drives of the slot; power loss ends the rest.
    engine.tick(255000, 2);
    assert(engine.drives[3].phase == Phase::fault && !engine.active());
    assert(engine.start_beat(120, 1, pattern, 0, 0) == Result::ok);
    engine.power_lost();
    assert(engine.drives[1].phase == Phase::power_lost && !engine.beat.active && !engine.frame());
    assert(engine.next_step() == hdd::never);
}
void wake_blanking() {
    // ULT LOW right after a drive wakes its slot is ignored for
    // actuator::ult_blank_us; a drive already awake keeps reacting to it.
    hdd::Engine engine;
    const int64_t woke = 1000000;
    assert(engine.hit(1, 0, woke) == Result::ok);
    engine.tick(woke + 100, 1);
    assert(engine.drives[0].phase == Phase::hit && engine.drives[0].pending);
    engine.tick(woke + hdd::wake_us, 1);
    assert(engine.drives[0].coil == Coil::push);
    engine.tick(woke + actuator::ult_blank_us - 1, 1);
    assert(engine.drives[0].phase == Phase::hit);
    engine.tick(woke + actuator::ult_blank_us, 1);
    assert(engine.drives[0].phase == Phase::fault && !engine.frame());
    // HDD 2 wakes later on the same slot: its blanking window does not protect
    // HDD 1, which has been awake for longer.
    assert(engine.hit(1, 0, 2000000) == Result::ok);
    assert(engine.hit(2, 0, 2000000 + actuator::ult_blank_us) == Result::ok);
    engine.tick(2000000 + actuator::ult_blank_us + 100, 1);
    assert(engine.drives[0].phase == Phase::fault && engine.drives[1].phase == Phase::hit);
}
} // namespace

int main() {
    hits();
    directions();
    beats();
    wake_blanking();
    std::puts("hdd engine ok");
    return 0;
}
