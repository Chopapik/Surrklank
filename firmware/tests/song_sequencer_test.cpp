#include "song_sequencer.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {
using song::Instrument;
using song::Note;
using song::Problem;
using song::State;
using song::Voice;

// Records every call as text, e.g. "fdd_note 1 100000"; failures are switchable.
struct Recorder final : song::Output {
    std::vector<std::string> calls;
    song::Homing homing = song::Homing::homing;
    bool failed = false, refuse_hits = false, refuse_prepare = false;
    void log(const std::string &line) { calls.push_back(line); }
    bool fdd_prepare(fdd::DriveMask drives) override {
        log("fdd_prepare " + std::to_string(drives));
        return !refuse_prepare;
    }
    song::Homing fdd_homing() override { return homing; }
    bool fdd_hold() override { log("fdd_hold"); return true; }
    song::DriveFault fdd_failed() override {
        return failed ? song::DriveFault{1, fdd::Error::track0_missing} : song::DriveFault{};
    }
    bool fdd_note(int d, uint32_t rate) override { log("fdd_note " + std::to_string(d) + " " + std::to_string(rate)); return true; }
    void fdd_rest(int d, bool keep) override { log("fdd_rest " + std::to_string(d) + (keep ? " keep" : "")); }
    void fdd_park(fdd::DriveMask drives) override { log("fdd_park " + std::to_string(drives)); }
    bool lsm_note(int m, uint32_t rate, uint32_t length) override {
        log("lsm_note " + std::to_string(m) + " " + std::to_string(rate) + " " + std::to_string(length));
        return true;
    }
    void lsm_rest(int m) override { log("lsm_rest " + std::to_string(m)); }
    bool hdd_tone(int d, uint32_t rate, uint32_t length) override {
        log("hdd_tone " + std::to_string(d) + " " + std::to_string(rate) + " " + std::to_string(length));
        return true;
    }
    bool hdd_hit(int d, unsigned strength) override {
        log("hdd_hit " + std::to_string(d) + " " + std::to_string(strength));
        return !refuse_hits;
    }
    void hdd_rest(int d) override { log("hdd_rest " + std::to_string(d)); }
    bool has(const std::string &line) const {
        for (const auto &call : calls)
            if (call == line)
                return true;
        return false;
    }
    std::vector<std::string> take() {
        auto out = calls;
        calls.clear();
        return out;
    }
};

Note tone(Instrument instrument, int device, uint32_t start, uint32_t length, uint32_t mhz) {
    Note n;
    n.instrument = instrument;
    n.device = uint8_t(device);
    n.start_ms = start;
    n.length_ms = length;
    n.value = mhz;
    return n;
}
Note hit(int device, uint32_t start, uint32_t strength) {
    Note n;
    n.instrument = Instrument::hdd;
    n.voice = Voice::hit;
    n.device = uint8_t(device);
    n.start_ms = start;
    n.value = strength;
    return n;
}
// Advances to every due event up to `until` (absolute µs), like the motion task.
void run(song::Sequencer &seq, Recorder &out, int64_t &now, int64_t until) {
    while (seq.next_event() <= until) {
        now = seq.next_event();
        seq.tick(out, now);
    }
    now = until;
    seq.tick(out, now);
}

void validation() {
    song::Sequencer seq;
    assert(seq.load(nullptr, 0) == Problem::empty);
    Note unordered[] = {tone(Instrument::fdd, 1, 100, 50, 100000), tone(Instrument::fdd, 2, 50, 50, 100000)};
    assert(seq.load(unordered, 2) == Problem::order);
    Note device[] = {tone(Instrument::lsm, 5, 0, 50, 100000)};
    assert(seq.load(device, 1) == Problem::device);
    Note fdd_hit[] = {hit(1, 0, 5)};
    fdd_hit[0].instrument = Instrument::fdd;
    assert(seq.load(fdd_hit, 1) == Problem::voice);
    // LSM stops at 300 Hz in the engine, HDD at 500 Hz; hits are 1-10.
    Note lsm_high[] = {tone(Instrument::lsm, 1, 0, 50, 300001)};
    assert(seq.load(lsm_high, 1) == Problem::value);
    Note hdd_high[] = {tone(Instrument::hdd, 4, 0, 50, 500000)};
    assert(seq.load(hdd_high, 1) == Problem::none);
    Note strength[] = {hit(1, 0, 11)};
    assert(seq.load(strength, 1) == Problem::value);
    Note no_length[] = {tone(Instrument::fdd, 1, 0, 0, 100000)};
    assert(seq.load(no_length, 1) == Problem::length);
    Note overlap[] = {tone(Instrument::fdd, 1, 0, 100, 100000), tone(Instrument::fdd, 1, 99, 10, 100000)};
    assert(seq.load(overlap, 2) == Problem::overlap);
    Note two_hits[] = {hit(2, 10, 5), hit(2, 10, 9)};
    assert(seq.load(two_hits, 2) == Problem::overlap);
    Note legato[] = {tone(Instrument::fdd, 1, 0, 100, 100000), tone(Instrument::fdd, 2, 50, 200, 100000),
                     tone(Instrument::fdd, 1, 100, 10, 100000)};
    assert(seq.load(legato, 3) == Problem::none);
    assert(seq.state == State::loaded && seq.length_ms == 250 && seq.fdd_mask == 3 && seq.count == 3);
}

void fdd_song() {
    song::Sequencer seq;
    Recorder out;
    // FDD 1: two legato notes then a rest and a third; FDD 2 overlaps in time.
    Note notes[] = {tone(Instrument::fdd, 1, 0, 100, 110000), tone(Instrument::fdd, 2, 50, 100, 220000),
                    tone(Instrument::fdd, 1, 100, 100, 130000), tone(Instrument::fdd, 1, 300, 50, 98000)};
    assert(seq.load(notes, 4) == Problem::none);
    int64_t now = 1000000;
    assert(seq.play(out, now));
    assert(seq.state == State::preparing && seq.busy() && out.take() == std::vector<std::string>{"fdd_prepare 3"});
    seq.tick(out, now += 500000);
    assert(seq.state == State::preparing && out.calls.empty()); // still homing
    out.homing = song::Homing::ready;
    seq.tick(out, now += 1000);
    assert(seq.state == State::playing && out.take() == (std::vector<std::string>{"fdd_hold", "fdd_note 1 110000"}));
    const int64_t origin = now;
    run(seq, out, now, origin + 50000);
    assert(out.take() == std::vector<std::string>{"fdd_note 2 220000"});
    // At 100 ms the next note on FDD 1 retunes it without a rest in between.
    run(seq, out, now, origin + 100000);
    assert(out.take() == std::vector<std::string>{"fdd_note 1 130000"});
    run(seq, out, now, origin + 299000);
    assert(out.take() == (std::vector<std::string>{"fdd_rest 2", "fdd_rest 1"}));
    assert(seq.position_ms(now) == 299);
    run(seq, out, now, origin + 400000);
    assert(out.take() == (std::vector<std::string>{"fdd_note 1 98000", "fdd_rest 1", "fdd_park 3"}));
    assert(seq.state == State::done && !seq.busy() && seq.started == 4 && seq.refused == 0);
    // Done songs play again, homing first.
    assert(seq.play(out, now) && seq.state == State::preparing);
}

void pause_resume_restart() {
    song::Sequencer seq;
    Recorder out;
    Note notes[] = {tone(Instrument::fdd, 3, 0, 1000, 100000), tone(Instrument::lsm, 1, 0, 1000, 220000),
                    tone(Instrument::hdd, 4, 0, 1000, 220000), hit(1, 500, 7), hit(2, 1500, 3)};
    assert(seq.load(notes, 5) == Problem::none);
    int64_t now = 0;
    out.homing = song::Homing::ready;
    assert(seq.play(out, now));
    seq.tick(out, now);
    assert(out.has("fdd_note 3 100000") && out.has("lsm_note 1 220000 1000") && out.has("hdd_tone 4 220000 1000"));
    out.take();
    run(seq, out, now, 600000);
    assert(out.take() == std::vector<std::string>{"hdd_hit 1 7"});
    // Pause at 600 ms: FDD keeps SELECT, LSM and HDD stop; the clock stops.
    assert(seq.pause(out, now));
    assert(out.take() == (std::vector<std::string>{"fdd_rest 3 keep", "lsm_rest 1", "hdd_rest 4"}));
    assert(seq.next_event() == INT64_MAX && seq.busy());
    now += 5000000;
    seq.tick(out, now);
    assert(out.calls.empty() && seq.position_ms(now) == 600);
    // Resume: the three tones go on for their remaining 400 ms.
    assert(seq.resume(out, now));
    assert(out.take() == (std::vector<std::string>{"fdd_note 3 100000", "lsm_note 1 220000 400", "hdd_tone 4 220000 400"}));
    const int64_t resumed = now;
    run(seq, out, now, resumed + 400000);
    assert(out.take() == (std::vector<std::string>{"fdd_rest 3", "lsm_rest 1", "hdd_rest 4"}));
    // PREV: back to the start without parking.
    assert(seq.restart(out, now));
    assert(!out.has("fdd_park 4") && seq.position_ms(now) == 0);
    seq.tick(out, now);
    assert(out.has("fdd_note 3 100000"));
    out.take();
    // STOP: silence and park.
    seq.stop(out, now);
    assert(out.take() == (std::vector<std::string>{"fdd_rest 3", "lsm_rest 1", "hdd_rest 4", "fdd_park 4"}));
    assert(seq.state == State::done);
}

void failures() {
    // Homing fails: nothing plays, the drives park.
    song::Sequencer seq;
    Recorder out;
    Note notes[] = {tone(Instrument::fdd, 1, 0, 100, 100000), hit(1, 10, 5), hit(1, 20, 5)};
    assert(seq.load(notes, 3) == Problem::none);
    assert(seq.play(out, 0));
    assert(seq.load(notes, 3) == Problem::busy);
    out.homing = song::Homing::failed;
    out.failed = true;
    seq.tick(out, 1000);
    assert(seq.state == State::error && out.has("fdd_park 1") && !out.has("fdd_note 1 100000"));
    // The reason and the drive are kept for PLR INFO, read before parking.
    assert(seq.fault == song::Fault::homing && seq.fault_drive.drive == 1 &&
           seq.fault_drive.error == fdd::Error::track0_missing);

    // An FDD fault while playing stops the song.
    out = Recorder{};
    out.homing = song::Homing::ready;
    assert(seq.play(out, 0));
    seq.tick(out, 0);
    assert(seq.fault == song::Fault::none); // play clears the last reason
    out.failed = true;
    seq.tick(out, 5000);
    assert(seq.state == State::error && out.has("fdd_rest 1") && out.has("fdd_park 1"));
    assert(seq.fault == song::Fault::drive && seq.fault_drive.drive == 1);

    // A refused hit is counted and the song goes on.
    out = Recorder{};
    out.homing = song::Homing::ready;
    out.refuse_hits = true;
    assert(seq.play(out, 0));
    int64_t now = 0;
    seq.tick(out, now);
    run(seq, out, now, 200000);
    assert(seq.state == State::done && seq.started == 1 && seq.refused == 2);

    // Bus power lost: the song ends in error without parking calls.
    out = Recorder{};
    out.homing = song::Homing::ready;
    assert(seq.play(out, 0));
    seq.tick(out, 0);
    seq.power_lost();
    assert(seq.state == State::error && !seq.busy() && seq.fault == song::Fault::power);

    // A song without FDD plays at once; a refused prepare does not start.
    song::Sequencer lsm_only;
    Note lsm_notes[] = {tone(Instrument::lsm, 2, 0, 50, 100000)};
    assert(lsm_only.load(lsm_notes, 1) == Problem::none);
    Recorder direct;
    assert(lsm_only.play(direct, 0) && lsm_only.state == State::playing);
    song::Sequencer refused;
    Note fdd_notes[] = {tone(Instrument::fdd, 1, 0, 50, 100000)};
    assert(refused.load(fdd_notes, 1) == Problem::none);
    Recorder no;
    no.refuse_prepare = true;
    assert(!refused.play(no, 0) && refused.state == State::loaded);

    // Late work: a note that has fully passed is not played.
    song::Sequencer late;
    Note short_notes[] = {tone(Instrument::lsm, 1, 0, 10, 100000), tone(Instrument::lsm, 1, 10, 10, 120000)};
    assert(late.load(short_notes, 2) == Problem::none);
    Recorder slow;
    assert(late.play(slow, 0));
    late.tick(slow, 15000); // 15 ms late: the first note is over, the second has 5 ms left
    assert(late.refused == 1 && late.started == 1 && slow.has("lsm_note 1 120000 5"));
}
} // namespace

int main() {
    validation();
    fdd_song();
    pause_resume_restart();
    failures();
    std::puts("song sequencer: validation, FDD legato and rests, pause/resume/restart/stop, failures passed");
}
