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

void tones() {
    hdd::Engine engine;
    assert(engine.play(0, 100000, 1000, 0, 0) == Result::invalid);
    assert(engine.play(1, 999, 1000, 0, 0) == Result::invalid);
    assert(engine.play(1, 500001, 1000, 0, 0) == Result::invalid);
    assert(engine.play(1, 100000, 0, 0, 0) == Result::invalid);
    assert(engine.play(1, 100000, 60001, 0, 0) == Result::invalid);
    assert(engine.play(1, 100000, 1000, -1, 0) == Result::fault);
    assert(engine.play(2, 100000, 1000, 1, 0) == Result::fault); // HDD 2 shares slot 1 with HDD 1
    assert(hdd::faulted(0x10) == 0x30 && hdd::faulted(0xf00) == 0);
    assert(!engine.active() && engine.next_step() == hdd::never && !engine.frame());

    // HDD 1 at 100 Hz for 1 s: awake first, then one push per 10 ms period.
    const int64_t start = 1000000;
    assert(engine.play(1, 100000, 1000, 0, start) == Result::ok);
    assert(engine.frame() == bit(0, 4));
    engine.tick(start + hdd::wake_us, 0);
    assert(engine.frame() == (bit(0, 4) | bit(0, 0)));
    assert(engine.next_step() == start + hdd::wake_us + 5000);
    const Run steady = run(engine, 1, start + 780000);
    assert(steady.longest == 5000 && steady.shortest == 5000 && steady.pushes == 77);
    // The last 200 ms fade, then the bridge brakes and the slot sleeps.
    const Run fade = run(engine, 1, start + 999999);
    assert(fade.longest <= 5000 && fade.shortest < 1000 && fade.shortest >= hdd::min_tone_push_us);
    engine.tick(start + 1000000, 0);
    assert(engine.drives[0].phase == Phase::landing && engine.drives[0].elapsed == 1000);
    assert(engine.frame() == (bit(0, 4) | bit(0, 0) | bit(0, 1)));
    engine.tick(start + 1000000 + hdd::brake_us, 0);
    assert(engine.drives[0].phase == Phase::stopped && !engine.frame() && !engine.active());

    // Every rate keeps the coil limits, also with late work.
    for (uint32_t rate : {20000u, 50000u, 110000u, 300000u, 500000u})
        for (int64_t late : {0, 90}) {
            hdd::Engine e;
            assert(e.play(0x80, rate, 1000, 0, 0) == Result::ok); // HDD 8: module 2 M2, bridge B
            const Run r = run(e, 8, 2000000, late);
            assert(r.longest <= hdd::max_tone_push_us + late);
            assert(r.longest <= 500000000 / int64_t(rate) + late);
            assert(r.pushes >= int(rate / 1000) - 1 && r.pushes <= int(rate / 1000) + 1);
            assert(e.drives[7].phase == Phase::stopped);
        }
    // Work late by several periods resumes without a burst.
    assert(engine.play(1, 100000, 1000, 0, 0) == Result::ok);
    engine.tick(55000, 0);
    assert(engine.drives[0].coil == Coil::push && engine.next_step() == 60000);
    engine.tick(60000, 0);
    assert(engine.drives[0].coil == Coil::coast && engine.next_step() == 65000);

    // STOP lands softly: fade, brake, sleep. A second STOP does not prolong it.
    engine.stop(1, 100000);
    assert(engine.drives[0].phase == Phase::landing && engine.drives[0].end == 300000);
    engine.stop(1, 200000);
    assert(engine.drives[0].end == 300000);
    assert(engine.hit(1, 0, 200000) == Result::busy);
    run(engine, 1, 2000000);
    assert(engine.drives[0].phase == Phase::stopped);

    // Drives started together count once; independent notes add up.
    hdd::Engine load;
    assert(load.play(0x0f, 300000, 1000, 0, 0) == Result::ok);
    assert(load.play(0x10, 200001, 1000, 0, 10) == Result::load);
    assert(load.play(0x10, 200000, 1000, 0, 10) == Result::ok);
    assert(load.play(0x20, 20000, 1000, 0, 20) == Result::load);
    assert(load.play(0x10, 100000, 1000, 0, 30) == Result::ok); // a restarted drive frees its own note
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
    // HDD 2 is bridge B of slot 1: wake, push for its strength, let go without braking.
    assert(engine.hit(3, 0, 0) == Result::ok && engine.frame() == bit(0, 4));
    assert(engine.hit(1, 0, 10) == Result::busy); // still waking
    engine.tick(1000, 0);
    assert(engine.frame() == (bit(0, 4) | bit(0, 0) | bit(0, 2)));
    engine.tick(11000, 0);
    assert(engine.drives[0].phase == Phase::stopped);
    assert(engine.frame() == (bit(0, 4) | bit(0, 2))); // HDD 2 keeps the shared slot awake
    assert(engine.play(2, 100000, 1000, 0, 12000) == Result::busy);
    engine.tick(31000, 0);
    assert(!engine.frame() && !engine.active());
    // A coil rests as long as it was pushed.
    assert(engine.hit(2, 0, 60999) == Result::busy && engine.hit(2, 0, 61000) == Result::ok);
    engine.stop(2, 61500);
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
    // Braking shorts the coil the same way in both directions.
    engine = hdd::Engine{};
    engine.reversed = 0x02;
    assert(engine.play(2, 100000, 100, 0, 0) == Result::ok);
    engine.tick(100000, 0);
    assert(engine.frame() == (bit(0, 4) | bit(0, 2) | bit(0, 3)));
}

// A free arm (no rubber) modelled as a mass with no friction: a push accelerates
// it by +1, a pull by -1, in arbitrary units per microsecond.
struct Motion {
    double speed = 0, place = 0, lowest = 0, highest = 0, landing_speed = 0;
    int pushes = 0, pulls = 0;
    int64_t first_push = 0, later_push = 0;
};
Motion shake(hdd::Engine &engine, int drive, int64_t until) {
    Motion m;
    int64_t at = 0, since = 0;
    Coil coil = engine.drives[drive - 1].coil;
    while (engine.next_step() <= until) {
        const int64_t now = engine.next_step();
        const double dt = double(now - at), force = coil == Coil::push ? 1 : coil == Coil::pull ? -1 : 0;
        m.place += m.speed * dt + force * dt * dt / 2;
        m.speed += force * dt;
        if (m.place < m.lowest) m.lowest = m.place;
        if (m.place > m.highest) m.highest = m.place;
        engine.tick(now, 0);
        const Coil next = engine.drives[drive - 1].coil;
        // The brake shorts the coil; the model takes it as stopping the arm.
        if (next == Coil::brake && coil != Coil::brake) {
            m.landing_speed = m.speed;
            m.speed = 0;
        }
        if ((coil == Coil::push || coil == Coil::pull) && next == Coil::coast) {
            if (m.pushes + m.pulls == 1)
                m.first_push = now - since;
            else if (!m.later_push)
                m.later_push = now - since;
        }
        if (next != coil && (next == Coil::push || next == Coil::pull)) {
            ++(next == Coil::push ? m.pushes : m.pulls);
            since = now;
            // Pushes and pulls take turns.
            assert(next == Coil::push ? m.pushes == m.pulls + 1 : m.pushes == m.pulls);
        }
        coil = next;
        at = now;
    }
    return m;
}

void free_arms() {
    hdd::Engine engine;
    engine.free = 0x08; // HDD 4 (slot 1, bridge B) has no rubber
    const uint16_t pattern[hdd::count] = {0, 0, 0, 0x8000};
    assert(engine.hit(0x08, 0, 0) == Result::free && engine.hit(0x09, 0, 0) == Result::free);
    assert(engine.start_beat(120, 1, pattern, 0, 0) == Result::free);
    assert(engine.hit(0x01, 0, 0) == Result::ok); // a rubber drive still hits
    engine = hdd::Engine{};
    engine.free = 0x08;

    // 100 Hz: a push or pull every 5 ms, each at most a quarter period (2.5 ms),
    // the first one half as long.
    assert(engine.play(0x08, 100000, 1000, 0, 0) == Result::ok);
    engine.tick(hdd::wake_us, 0);
    assert(engine.frame() == (bit(1, 4) | bit(1, 2)));
    engine.tick(hdd::wake_us + 1250, 0);
    assert(engine.frame() == bit(1, 4));
    engine.tick(hdd::wake_us + 5000, 0);
    assert(engine.frame() == (bit(1, 4) | bit(1, 3))); // pull: the bridge in reverse
    engine = hdd::Engine{};
    engine.free = 0x08;
    assert(engine.play(0x08, 100000, 1000, 0, 0) == Result::ok);
    Motion m = shake(engine, 4, 2000000);
    assert(m.first_push == 1250 && m.later_push == 2500);
    assert(m.pushes + m.pulls > 150 && engine.drives[3].phase == Phase::stopped);
    // The arm keeps swinging between where it started and one side instead of
    // creeping towards an end: its speed swings between +1250 and -1250, so it
    // never gets further than 1250 x 5000, however long the tone lasts. Without
    // the half first push it would move 2500 x 5000 further every period.
    const double one_swing = 1250.0 * 5000;
    assert(m.lowest > -0.01 * one_swing && m.highest < 1.01 * one_swing && m.highest > 0.9 * one_swing);
    // The fade leaves little speed for the brake: about half the shortest push.
    assert(m.landing_speed > -250 && m.landing_speed < 250);

    // HDD TONE shortens the pushes; a running tone keeps its value.
    engine = hdd::Engine{};
    engine.free = 0x08;
    const unsigned tone[hdd::count] = {5000, 5000, 5000, 1000, 5000, 5000, 5000, 5000};
    assert(engine.set_tone(tone) == Result::ok);
    const unsigned low[hdd::count] = {399, 5000, 5000, 1000, 5000, 5000, 5000, 5000};
    assert(engine.set_tone(low) == Result::invalid && engine.tone_us[0] == 5000);
    assert(engine.play(0x08, 100000, 1000, 0, 0) == Result::ok);
    m = shake(engine, 4, 2000000);
    assert(m.first_push == 500 && m.later_push == 1000);
    // The first push never drops below 400 us.
    engine = hdd::Engine{};
    engine.free = 0x08;
    const unsigned least[hdd::count] = {400, 400, 400, 400, 400, 400, 400, 400};
    assert(engine.set_tone(least) == Result::ok && engine.play(0x08, 100000, 1000, 0, 0) == Result::ok);
    m = shake(engine, 4, 2000000);
    assert(m.first_push == 400 && m.later_push == 400);

    // A free tone switches twice per period, so it counts twice in the load.
    engine = hdd::Engine{};
    engine.free = 0x08;
    assert(engine.play(0x08, 200000, 1000, 0, 0) == Result::ok);
    assert(engine.play(0x01, 150000, 1000, 0, 0) == Result::load);
    assert(engine.play(0x01, 100000, 1000, 0, 0) == Result::ok);
    engine = hdd::Engine{};
    engine.free = 0x08;
    assert(engine.play(0x08, 250001, 1000, 0, 0) == Result::load);
    assert(engine.play(0x09, 150000, 1000, 0, 0) == Result::ok); // 150 + 2 x 150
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
    // A tone on a beat drive is refused, on a free drive it plays along.
    assert(engine.play(1, 100000, 1000, 0, 0) == Result::busy);
    assert(engine.play(4, 100000, 1000, 0, 0) == Result::ok);
    uint16_t third[hdd::count] = {0, 0, 1};
    assert(engine.start_beat(120, 1, third, 0, 0) == Result::busy && engine.beat.bpm == 240);
    // Stopping every beat drive ends the beat; late steps are skipped, not burst.
    engine.stop(1, 0);
    assert(engine.beat.active);
    engine.tick(1000 + 4 * 62500 + 100, 0);
    assert(engine.beat.step == 5 && engine.drives[1].coil == Coil::push);
    engine.stop(2, 300000);
    assert(!engine.beat.active && engine.active()); // the tone still plays
    // A fault ends both drives of the slot; power loss ends the rest.
    engine.tick(300000, 2);
    assert(engine.drives[2].phase == Phase::fault && !engine.active());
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
    assert(engine.play(1, 100000, 1000, 0, 2000000) == Result::ok);
    assert(engine.hit(2, 0, 2000000 + actuator::ult_blank_us) == Result::ok);
    engine.tick(2000000 + actuator::ult_blank_us + 100, 1);
    assert(engine.drives[0].phase == Phase::fault && engine.drives[1].phase == Phase::hit);
}
} // namespace

int main() {
    tones();
    hits();
    directions();
    free_arms();
    beats();
    wake_blanking();
    std::puts("hdd engine ok");
    return 0;
}
