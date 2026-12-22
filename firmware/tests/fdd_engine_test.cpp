#include "laboratory_timing.h"
#include "fdd_engine.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

struct Simulation {
    fdd::Engine engine;
    int position[fdd::count] = {};
    bool absent[fdd::count] = {}, stuck[fdd::count] = {};
    int skip_forward = 0, skip_return = 0;
    int64_t now = 0;
    unsigned played[fdd::count] = {};
    void tick() {
        fdd::DriveMask sensors = 0;
        for (int i = 0; i < fdd::count; ++i)
            if (!absent[i] && (stuck[i] || position[i] <= 0))
                sensors |= fdd::DriveMask(1u << i);
        auto before = engine.outputs();
        engine.tick(now, sensors);
        auto after = engine.outputs();
        for (int i = 0; i < fdd::count; ++i) {
            const fdd::Frame step = fdd::output_mask(i, fdd::Line::step);
            if (!(before & step) && (after & step)) {
                bool back = static_cast<bool>(after & fdd::output_mask(i, fdd::Line::dir));
                auto &state = engine.drives[i].state;
                if (state.phase == fdd::Phase::playing) {
                    ++played[i];
                    if (!back && skip_forward > 0 && position[i] > 0) {
                        --skip_forward;
                        continue;
                    }
                    if (back && skip_return > 0) {
                        --skip_return;
                        continue;
                    }
                }
                position[i] += back ? -1 : 1;
                if (position[i] < 0)
                    position[i] = 0;
            }
        }
        now += 100;
    }
    void run(int64_t us) {
        auto end = now + us;
        while (now < end)
            tick();
    }
    bool ready(fdd::DriveMask mask) {
        for (int i = 0; i < fdd::count; ++i)
            if ((mask & (1 << i)) && engine.drives[i].state.phase != fdd::Phase::ready)
                return false;
        return true;
    }
    void prepare(uint32_t batch, fdd::DriveMask mask) {
        assert(engine.begin(batch, mask, now));
        for (int i = 0; i < fdd::count; ++i)
            if (mask & (1 << i))
                assert(engine.configure(batch, i + 1, 100000, 3000));
        assert(engine.prepare(batch, now));
        for (int i = 0; i < 30000 && !ready(mask); ++i)
            tick();
    }
};

// Music player: home once, then notes play, retune and rest without re-homing;
// SELECT shows only while a note sounds or while paused.
void song_mode() {
    Simulation sim;
    auto &d = sim.engine.drives[0];
    auto &state = d.state;
    const fdd::Frame select = fdd::output_mask(0, fdd::default_select);
    auto selected = [&] { return !(sim.engine.outputs() & select); };
    sim.position[0] = 30;
    assert(sim.engine.prepare_song(0xF0000001u, 1, sim.now));
    assert(!sim.engine.hold(0xF0000001u, sim.now)); // still homing
    for (int i = 0; i < 30000 && !sim.ready(1); ++i)
        sim.tick();
    assert(sim.ready(1) && sim.position[0] == 0);
    assert(sim.engine.hold(0xF0000001u, sim.now));
    assert(state.phase == fdd::Phase::holding && !sim.engine.pending && sim.engine.busy());
    assert(!selected()); // silent between notes: SELECT released
    assert(!sim.engine.note(0, 100000, sim.now) && !sim.engine.note(1, 999, sim.now));
    assert(!sim.engine.note(2, 100000, sim.now)); // not a song drive

    // First note: SELECT now, the first STEP after the select lead, no duration end.
    assert(sim.engine.note(1, 100000, sim.now));
    assert(state.phase == fdd::Phase::playing && selected());
    const unsigned before = sim.played[0];
    sim.run(1500);
    assert(sim.played[0] == before); // select lead (2 ms)
    sim.run(1000000);
    assert(state.phase == fdd::Phase::playing && state.error == fdd::Error::none);
    assert(sim.played[0] - before >= 95 && sim.played[0] - before <= 101); // 100 Hz for 1 s
    const int position = sim.position[0];
    assert(position > 0);

    // Retune while playing: no homing, the head keeps going from where it is.
    assert(sim.engine.note(1, 200000, sim.now));
    const unsigned retuned = sim.played[0];
    sim.run(500000);
    assert(state.phase == fdd::Phase::playing);
    assert(sim.played[0] - retuned >= 90 && sim.played[0] - retuned <= 105); // 200 Hz for 0.5 s
    assert(state.position >= 0 && state.position <= 70);

    // Rest: silent, SELECT released, head stays; the next note continues from there.
    sim.engine.rest(1, false, sim.now);
    sim.run(1000);
    const int resting = sim.position[0];
    const unsigned rested = sim.played[0];
    sim.run(300000);
    assert(state.phase == fdd::Phase::holding && !selected());
    assert(sim.played[0] == rested && sim.position[0] == resting);
    assert(sim.engine.note(1, 150000, sim.now));
    sim.run(100000);
    assert(sim.played[0] > rested && state.phase == fdd::Phase::playing);

    // Pause keeps SELECT; resume starts at once (no select lead).
    sim.engine.rest(1, true, sim.now);
    sim.run(1000);
    assert(state.phase == fdd::Phase::holding && selected());
    const unsigned paused = sim.played[0];
    assert(sim.engine.note(1, 150000, sim.now));
    sim.run(1000);
    assert(sim.played[0] == paused + 1);

    // Stop parks at TRACK0 with SELECT, as in the Laboratory.
    sim.engine.stop(1, sim.now);
    for (int i = 0; i < 30000 && state.phase != fdd::Phase::parked; ++i)
        sim.tick();
    assert(state.phase == fdd::Phase::parked && sim.position[0] == 0 && !sim.engine.busy());
    assert(!sim.engine.note(1, 100000, sim.now)); // a new song homes again

    // A retune right after a DIR change keeps the direction guard.
    Simulation guard;
    assert(guard.engine.prepare_song(7, 1, guard.now));
    for (int i = 0; i < 30000 && !guard.ready(1); ++i)
        guard.tick();
    assert(guard.engine.hold(7, guard.now));
    assert(guard.engine.note(1, 100000, guard.now));
    auto &g = guard.engine.drives[0];
    while (!g.state.toward_zero)
        guard.tick(); // 70 outward pulses, then the turn
    assert(guard.engine.note(1, 300000, guard.now));
    assert(g.due >= g.guard && g.guard > guard.now);
    std::puts("fdd song mode ok");
}
int main() {
    song_mode();
    // High-rate profiles complete repeated sensor-confirmed traverses and still
    // fault at the existing return limit when TRACK0 disappears during playing.
    for (uint32_t rate : {200000u, 300000u}) {
        Simulation sim;
        sim.prepare(1, 1);
        auto &state = sim.engine.drives[0].state;
        state.rate = rate;
        state.duration = 8000;
        assert(sim.engine.commit(1, sim.now));
        sim.run(8100000);
        assert(state.phase == fdd::Phase::stopped && state.error == fdd::Error::none);
        assert(sim.played[0] > 1000 && sim.played[0] < rate / 1000 * 8);
        assert(sim.position[0] >= 0 && sim.position[0] <= 70);

        sim.prepare(2, 1);
        auto &again = sim.engine.drives[0].state;
        again.rate = rate;
        assert(sim.engine.commit(2, sim.now));
        sim.run(50000);
        sim.absent[0] = true;
        sim.run(2000000);
        assert(again.phase == fdd::Phase::error && again.error == fdd::Error::return_timeout);
        assert(again.return_steps == 120);
    }
    // High-rate playback starts gradually and then keeps the requested cadence.
    for (uint32_t rate : {100000u, 120000u, 199999u, 200000u, 300000u}) {
        fdd::Engine engine;
        auto &d = engine.drives[0];
        d.state.phase = fdd::Phase::playing;
        d.state.rate = rate;
        d.state.duration = 3000;
        d.state.left = true;
        d.state.toward_zero = false;
        d.due = 10000;
        int64_t previous_period = 10000;
        for (int step = 0; step < 16; ++step) {
            const int64_t now = d.due;
            engine.tick(now, 0);
            assert(d.step_low);
            const int64_t period = d.due - now;
            if (rate < 200000 || step >= 8)
                assert(period == 1000000000LL / rate);
            else {
                assert(period <= previous_period && period >= 1000000000LL / rate);
                if (step == 0) assert(period == 10000);
            }
            previous_period = period;
            engine.finish_pulses();
        }
        // A reversal retains the plateau; it must not restart the tone ramp.
        d.state.toward_zero = true;
        engine.tick(d.due, 1);
        assert(!d.state.toward_zero);
        auto now = d.due;
        engine.tick(now, 0);
        assert(d.step_low && d.due - now == 1000000000LL / rate);
    }
    // The outward limit retains the plateau, then allows a longer reversal pause.
    {
        fdd::Engine engine;
        auto &d = engine.drives[0];
        d.state.phase = fdd::Phase::playing;
        d.state.rate = 300000;
        d.state.duration = 3000;
        d.state.left = true;
        d.state.toward_zero = false;
        d.state.position = 62;
        d.leg = d.seek = 62;
        d.startup_steps = 8;
        d.due = 10000;

        for (int i = 0; i < 8; ++i) {
            const auto now = d.due;
            engine.tick(now, 0);
            assert(d.step_low && !d.state.toward_zero);
            const auto period = d.due - now;
            assert(period == 1000000000LL / 300000);
            engine.finish_pulses();
        }
        const auto limit = d.due;
        engine.tick(limit, 0);
        assert(!d.step_low && d.state.toward_zero && d.leg == 70);
        assert(d.due >= limit + 15000);
    }
    // Register latency extends the LOW hold but must not move the cadence grid.
    {
        fdd::Engine engine;
        auto &drive = engine.drives[0];
        drive.state.phase = fdd::Phase::playing;
        drive.state.rate = 100000;
        drive.state.duration = 1000;
        drive.state.left = true;
        drive.state.toward_zero = false;
        auto before = engine.outputs();
        drive.due = 10000;
        engine.tick(10000, 0);
        auto after = engine.outputs();
        engine.steps_latched(before, after, 10000, 10350);
        assert(drive.raised == 10350 + fdd::step_low_us);
        assert(drive.due == 20000);
        engine.tick(10350 + fdd::step_low_us - 1, 0);
        assert(drive.step_low);
        engine.tick(10350 + fdd::step_low_us, 0);
        assert(!drive.step_low);
        engine.tick(19999, 0);
        assert(!drive.step_low);
        engine.tick(20000, 0);
        assert(drive.step_low);
    }
    // Varying task and register delays do not accumulate over a 100 Hz run.
    {
        fdd::Engine engine;
        auto &d = engine.drives[0];
        d.state.phase = fdd::Phase::playing;
        d.state.rate = 100000;
        d.state.duration = 1000;
        d.state.left = true;
        d.state.toward_zero = false;
        d.due = 10000;
        for (int i = 0; i < 50; ++i) {
            int64_t now = 10000 + i * 10000 + (i % 3) * 100;
            auto before = engine.outputs();
            engine.tick(now, 0);
            assert(d.step_low);
            engine.steps_latched(before, engine.outputs(), now, now + 70);
            assert(d.due == 10000 + (i + 1) * 10000);
            engine.finish_pulses();
        }
        // A late dispatch must not trigger a burst immediately afterwards.
        engine.tick(d.due + 7500, 0);
        const auto next = d.due;
        engine.finish_pulses();
        engine.tick(next - 1, 0);
        assert(!d.step_low);
        engine.tick(next, 0);
        assert(d.step_low);
    }
    {
        laboratory::EventHistory history;
        fdd::State state;
        history.observe(1, state, 1);
        assert(history.latest == 0);
        state.phase = fdd::Phase::playing; state.batch = 7;
        history.observe(1, state, 100);
        history.observe(1, state, 101);
        assert(history.latest == 1 && history.after(0)->time_us == 100);
        for (unsigned i = 0; i < 140; ++i) {
            state.toward_zero = !state.toward_zero;
            history.observe(1, state, 200 + i);
        }
        assert(history.after(0)->sequence == history.latest - 127);
        assert(history.after(history.latest) == nullptr);
    }

    // Bit positions follow the FDD module tables in docs/WIRING.md.
    {
        assert(fdd::frame_bits == 72 && fdd::sensor_bits == 24);
        assert(fdd::output_bit(0, fdd::Line::ds0) == 0);   // module 1 U2 QA: D1 DS0
        assert(fdd::output_bit(1, fdd::Line::ds0) == 6);   // module 1 U2 QG: D2 DS0
        assert(fdd::output_bit(2, fdd::Line::motor) == 15); // module 1 U3 QH: D3 MOTOR
        assert(fdd::output_bit(3, fdd::Line::step) == 23); // module 1 U4 QH: D4 STEP
        assert(fdd::output_bit(4, fdd::Line::ds0) == 24);  // module 2 U2 QA: D1 DS0
        assert(fdd::output_bit(7, fdd::Line::step) == 47); // module 2 U4 QH: D4 STEP
        assert(fdd::track0_bit(0) == 0 && fdd::track0_bit(3) == 6); // module 1 U5 D0, D6
        assert(fdd::track0_bit(4) == 8 && fdd::track0_bit(7) == 14); // module 2 U5 D0, D6
        assert(fdd::output_bit(8, fdd::Line::ds0) == 48);  // module 3 U2 QA: D1 DS0
        assert(fdd::output_bit(11, fdd::Line::step) == 71); // module 3 U4 QH: D4 STEP
        assert(fdd::track0_bit(8) == 16 && fdd::track0_bit(11) == 22); // module 3 U5 D0, D6
        // A bit of module 3 lives in the third word of the frame.
        const fdd::Frame last = fdd::output_mask(11, fdd::Line::step);
        assert(last.module[2] == (1u << 23) && !last.module[0] && !last.module[1] && last.test(71));
        assert((~fdd::Frame{}).module[2] == 0xffffff && !(~fdd::Frame{} & fdd::Frame{}));
        // WRITE PROTECT (odd inputs) never reads as TRACK0.
        assert(fdd::track0_inputs(0xaaaa) == 0);
        assert(fdd::track0_inputs(0x0041) == 0x09);
        assert(fdd::track0_inputs(0x4100) == 0x90);
        assert(fdd::track0_inputs(0x410000) == 0x900); // module 3: FDD 9 and 12
    }
    // Only the configured SELECT is active LOW; MOTOR and other selects stay HIGH.
    {
        Simulation s;
        fdd::Frame select_mask, idle_mask;
        for (int i = 0; i < fdd::count; ++i) {
            select_mask |= fdd::output_mask(i, s.engine.select[i]);
            for (auto line : {fdd::Line::ds0, fdd::Line::ds1, fdd::Line::ds2, fdd::Line::motor})
                if (line != s.engine.select[i])
                    idle_mask |= fdd::output_mask(i, line);
        }
        for (int m = 0; m < fdd::modules; ++m)
            assert(select_mask.module[m] == 0x082082); // DS1 of every drive
        assert((s.engine.outputs() & select_mask) == select_mask);
        s.prepare(1, 0xfff); // all 12 drives
        assert(s.ready(0xfff));
        assert(!(s.engine.outputs() & select_mask));
        assert((s.engine.outputs() & idle_mask) == idle_mask);
        assert(s.engine.commit(1, s.now));
        s.engine.stop_all(s.now);
        s.run(100000);
        assert((s.engine.outputs() & select_mask) == select_mask);
    }
    // Preparation must confirm sensor transitions, not merely trust a LOW input.
    {
        Simulation s;
        s.stuck[1] = true;
        s.prepare(1, 3);
        assert(!s.engine.commit(1, s.now));
        assert(s.played[0] == 0 && s.played[1] == 0);
        assert(s.engine.drives[1].state.error == fdd::Error::track0_stuck);
    }
    {
        Simulation s;
        s.absent[1] = true;
        s.prepare(1, 3);
        assert(!s.engine.commit(1, s.now));
        assert(s.engine.drives[1].state.error == fdd::Error::track0_missing);
        assert(s.played[0] == 0);
    }
    // Unknown initial positions may be beyond the playing leg's 70 pulses.
    {
        Simulation s;
        s.position[0] = 79;
        s.prepare(1, 1);
        assert(s.ready(1));
        assert(s.position[0] == 0);
    }
    // Fewer real forward movements -> return completes before 70 commands.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.ready(1));
        assert(s.engine.commit(1, s.now));
        s.skip_forward = 7;
        s.run(1450000);
        assert(s.engine.drives[0].state.return_steps == 63);
        assert(!s.engine.drives[0].state.toward_zero);
    }
    // Missed return movements -> the sensor, not a count of 70, ends the return.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.skip_return = 5;
        s.run(1510000);
        assert(s.engine.drives[0].state.return_steps == 75);
        assert(!s.engine.drives[0].state.toward_zero);
    }
    // A second batch can start without stopping the first.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.prepare(2, 2);
        assert(s.ready(2));
        assert(s.engine.commit(2, s.now));
        s.run(200000);
        assert(s.played[0] > 0 && s.played[1] > 0);
        s.engine.stop(1, s.now);
        s.run(400000);
        assert(s.engine.drives[0].state.phase == fdd::Phase::parked);
        assert(s.engine.drives[1].state.phase == fdd::Phase::playing);
        s.engine.stop_all(s.now);
        s.run(1500000);
        assert(!s.engine.busy());
    }
    // Stopping preparation cancels COMMIT and repeated STOP does not restart parking.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        while (!s.engine.drives[0].step_low)
            s.tick();
        s.engine.stop(1, s.now);
        assert(!s.engine.drives[0].state.toward_zero);
        while (s.engine.drives[0].step_low) {
            assert(!s.engine.drives[0].state.toward_zero);
            s.tick();
        }
        s.tick();
        assert(s.engine.drives[0].state.toward_zero);
        s.run(100000);
        assert(!s.engine.busy());
    }
    {
        Simulation s;
        assert(s.engine.begin(1, 1, s.now));
        assert(s.engine.configure(1, 1, 100000, 3000));
        assert(s.engine.prepare(1, s.now));
        s.engine.stop_all(s.now);
        assert(!s.engine.commit(1, s.now));
        s.run(100000);
        assert(!s.engine.busy());
    }
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.run(800000);
        s.absent[0] = true;
        s.run(1300000);
        assert(s.engine.drives[0].state.phase == fdd::Phase::error);
        assert(s.engine.drives[0].state.position == -1);
    }
    // New preparation failures must not affect older active batches.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.absent[1] = true;
        s.prepare(2, 2);
        assert(s.engine.drives[0].state.phase == fdd::Phase::playing);
    }
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.run(3500000);
        assert(s.engine.drives[0].state.phase == fdd::Phase::stopped);
        assert(!s.engine.busy());
        int position = s.position[0];
        auto steps = s.engine.drives[0].state.steps;
        assert(position > 0);
        s.run(1000000);
        assert(s.position[0] == position && s.engine.drives[0].state.steps == steps);
        s.prepare(2, 1);
        assert(s.ready(1) && s.position[0] == 0);
        assert(s.engine.commit(2, s.now));
    }
    // Select line is a runtime setting: refused while a drive is active or a
    // batch is staged, and a change invalidates that drive's position.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(!s.engine.set_select(2, fdd::Line::ds0)); // drive 1 is ready, the bus is owned
        assert(s.engine.commit(1, s.now));
        s.engine.stop_all(s.now);
        s.run(1500000);
        assert(!s.engine.busy() && s.engine.drives[1].state.phase == fdd::Phase::unknown);
        assert(!s.engine.set_select(0, fdd::Line::ds0) && !s.engine.set_select(13, fdd::Line::ds0));
        assert(!s.engine.set_select(1, fdd::Line::step));
        const auto sequence = s.engine.drives[0].state.sequence;
        assert(s.engine.set_select(1, fdd::Line::ds0));
        assert(s.engine.select[0] == fdd::Line::ds0 && s.engine.select[1] == fdd::Line::ds1);
        assert(s.engine.drives[0].state.position == -1 && s.engine.drives[0].state.sequence > sequence);
        // The new line is the one asserted at the next start; DS1 stays HIGH.
        s.prepare(2, 1);
        assert(s.ready(1));
        assert(!(s.engine.outputs() & fdd::output_mask(0, fdd::Line::ds0)));
        assert(s.engine.outputs() & fdd::output_mask(0, fdd::Line::ds1));
        // A begin() that resets the drive keeps the configured select line.
        assert(s.engine.select[0] == fdd::Line::ds0);
    }
    // Losing bus power fails active drives, drops a pending batch and makes
    // every position unknown; idle drives become unknown, not error.
    {
        Simulation s;
        s.prepare(1, 1);
        assert(s.engine.commit(1, s.now));
        s.run(200000);
        assert(s.engine.begin(2, 2, s.now));
        s.engine.power_lost(s.now);
        const auto &playing = s.engine.drives[0].state;
        assert(playing.phase == fdd::Phase::error && playing.error == fdd::Error::power_lost);
        assert(playing.position == -1 && !playing.track_valid);
        assert(s.engine.drives[1].state.phase == fdd::Phase::error);
        assert(s.engine.drives[2].state.phase == fdd::Phase::unknown && s.engine.drives[2].state.position == -1);
        assert(!s.engine.busy() && !s.engine.pending);
        assert((s.engine.outputs() & fdd::output_mask(0, fdd::Line::ds1)) && !s.engine.drives[0].step_low);
        // The next start homes again before playing.
        s.prepare(3, 1);
        assert(s.ready(1));
    }
    puts("FDD engine: sensor faults, atomic preparation, 63/75-step returns, concurrent batches, stop, duration and "
         "bounded faults, select setting and power loss passed");
}
