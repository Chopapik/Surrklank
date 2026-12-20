#include "instruments.h"
#include "atx_power.h"
#include "drive_settings.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "motion_bus.h"
#include <atomic>
#include <cstdio>
#include <initializer_list>

using instruments::Mode;
using instruments::Result;

namespace {
fdd::Engine fdd_engine;
lsm::Engine lsm_engine;
hdd::Engine hdd_engine;
service::Bench bench_outputs;
// Stored LSM DRIVE setting, applied to every LSM tone that starts.
lsm::Drive lsm_coil_drive = lsm::Drive::wave;
std::atomic<Mode> owner_mode{Mode::idle};
// Last latched FDD frame; STEP edges are found by comparing against it.
fdd::Frame fdd_written;
laboratory::EventHistory history;
uint32_t boot_number;
TaskHandle_t reporting_task;
fdd::State pending_reports[fdd::count];
fdd::DriveMask pending_report_mask = 0;
uint32_t report_sequences[fdd::count] = {};
int64_t report_published[fdd::count] = {};
using Listener = void (*)(int, fdd::State);
std::atomic<Listener> listener{nullptr};
// Temporary bench instrumentation. Captures software latch timestamps only;
// printing happens in the report task after a drive reaches a terminal state.
struct CadenceProbe {
    uint32_t batch = 0, intervals = 0, outside_100us = 0, widths = 0;
    int64_t last = 0, sum = 0, squares = 0;
    int minimum = 1000000000, maximum = 0, low_minimum = 1000000000, low_maximum = 0;
    bool plateau = false, toward_zero = false, reported = false;
};
CadenceProbe probes[fdd::count];
void probe_edges(const fdd::Frame &before, const fdd::Frame &after, int64_t edge) {
    for (int i = 0; i < fdd::count; ++i) {
        const auto &drive = fdd_engine.drives[i];
        const auto &s = drive.state;
        const fdd::Frame bit = fdd::output_mask(i, fdd::Line::step);
        auto &p = probes[i];
        if ((before & bit) && !(after & bit) && s.phase == fdd::Phase::playing) {
            if (p.batch != s.batch) {
                p = CadenceProbe{};
                p.batch = s.batch;
            }
            const bool plateau = s.rate < 200000 ||
                (drive.startup_steps >= 8 && drive.seek > 2);
            if (p.last && plateau && p.plateau && p.toward_zero == s.toward_zero) {
                const int gap = int(edge - p.last);
                const int64_t error = gap - 1000000000LL / s.rate;
                ++p.intervals;
                p.sum += gap;
                p.squares += int64_t(gap) * gap;
                if (gap < p.minimum) p.minimum = gap;
                if (gap > p.maximum) p.maximum = gap;
                if (error < -100 || error > 100) ++p.outside_100us;
            }
            p.last = edge;
            p.plateau = plateau;
            p.toward_zero = s.toward_zero;
        } else if (!(before & bit) && (after & bit) && s.phase == fdd::Phase::playing && p.last) {
            const int width = int(edge - p.last);
            ++p.widths;
            if (width < p.low_minimum) p.low_minimum = width;
            if (width > p.low_maximum) p.low_maximum = width;
        }
    }
}
void report_worker(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        fdd::State reports[fdd::count];
        CadenceProbe completed[fdd::count];
        fdd::DriveMask complete = 0;
        fdd::DriveMask changed;
        {
            motion::Guard guard;
            changed = pending_report_mask;
            pending_report_mask = 0;
            for (int i = 0; i < fdd::count; ++i)
                if (changed & (1 << i)) {
                    reports[i] = pending_reports[i];
                    if ((reports[i].phase == fdd::Phase::stopped || reports[i].phase == fdd::Phase::error) &&
                        probes[i].intervals && !probes[i].reported && probes[i].batch == reports[i].batch) {
                        completed[i] = probes[i];
                        probes[i].reported = true;
                        complete |= fdd::DriveMask(1u << i);
                    }
                }
        }
        auto callback = listener.load();
        for (int i = 0; i < fdd::count; ++i)
            if ((changed & (1 << i)) && callback)
                callback(i + 1, reports[i]);
        for (int i = 0; i < fdd::count; ++i)
            if (complete & (1 << i)) {
                const auto &p = completed[i];
                printf("FDD_CADENCE device=%d batch=%lu target_mhz=%lu n=%lu sum_us=%lld sum_sq_us=%lld min_us=%d max_us=%d outside_100us=%lu widths=%lu low_min_us=%d low_max_us=%d\n",
                    i + 1, (unsigned long)p.batch, (unsigned long)reports[i].rate, (unsigned long)p.intervals,
                    (long long)p.sum, (long long)p.squares, p.minimum, p.maximum,
                    (unsigned long)p.outside_100us, (unsigned long)p.widths, p.low_minimum, p.low_maximum);
                fflush(stdout);
            }
    }
}
// Music player: the sequencer drives the engines directly; every call already
// runs under motion::Guard (motion task or a song_* call).
song::Sequencer sequencer;
uint32_t song_batch_counter = 0;
class SongOutput final : public song::Output {
  public:
    int64_t now = 0;
    uint32_t batch = 0;
    fdd::DriveMask mask = 0;
    bool fdd_prepare(fdd::DriveMask drives) override {
        // High numbers keep song batches apart from the backend's Laboratory batches.
        batch = 0xF0000000u | (++song_batch_counter & 0x0FFFFFFFu);
        mask = drives;
        return fdd_engine.prepare_song(batch, drives, now);
    }
    song::Homing fdd_homing() override {
        bool ready = true;
        for (int i = 0; i < fdd::count; ++i)
            if (mask & (1 << i)) {
                const fdd::Phase phase = fdd_engine.drives[i].state.phase;
                if (phase == fdd::Phase::error)
                    return song::Homing::failed;
                ready &= phase == fdd::Phase::ready;
            }
        // The engine drops a batch whose member failed or whose lease ran out.
        if (fdd_engine.pending != batch)
            return song::Homing::failed;
        return ready ? song::Homing::ready : song::Homing::homing;
    }
    bool fdd_hold() override { return fdd_engine.hold(batch, now); }
    song::DriveFault fdd_failed() override {
        for (int i = 0; i < fdd::count; ++i)
            if ((mask & (1 << i)) && fdd_engine.drives[i].state.phase == fdd::Phase::error)
                return {i + 1, fdd_engine.drives[i].state.error};
        return {};
    }
    bool fdd_note(int drive, uint32_t rate_mhz) override { return fdd_engine.note(drive, rate_mhz, now); }
    void fdd_rest(int drive, bool keep_select) override { fdd_engine.rest(drive, keep_select, now); }
    void fdd_park(fdd::DriveMask drives) override {
        for (int i = 0; i < fdd::count; ++i)
            if (drives & (1 << i))
                fdd_engine.stop(i + 1, now);
    }
    bool lsm_note(int motor, uint32_t rate_mhz, uint32_t length_ms) override {
        return lsm_engine.start(lsm::Mask(1u << (motor - 1)), rate_mhz, length_ms, motion::faults(), now,
                                lsm_coil_drive);
    }
    void lsm_rest(int motor) override { lsm_engine.stop(motor); }
    bool hdd_tone(int drive, uint32_t rate_mhz, uint32_t length_ms) override {
        return hdd_engine.play(hdd::Mask(1u << (drive - 1)), rate_mhz, length_ms, motion::faults(), now) ==
               hdd::Result::ok;
    }
    bool hdd_hit(int drive, unsigned strength) override {
        return hdd_engine.hit(hdd::Mask(1u << (drive - 1)), motion::faults(), now, strength) == hdd::Result::ok;
    }
    void hdd_rest(int drive) override { hdd_engine.stop(drive, now); }
};
SongOutput song_output;
song::Output &song_out(int64_t now) {
    song_output.now = now;
    return song_output;
}
bool instruments_idle() {
    return !fdd_engine.busy() && !lsm_engine.active() && !hdd_engine.active() && !sequencer.busy();
}
// Settings writes and SVC ON wait for this: the flash write holds the guard
// and would stall motion.
bool any_active() {
    return fdd_engine.busy() || fdd_engine.pending || lsm_engine.active() || hdd_engine.active() ||
           sequencer.busy();
}
// Records FDD phase changes, then ends the ATX lock and a playing mode's
// ownership once every instrument is idle.
void settle() {
    for (int i = 0; i < fdd::count; ++i)
        history.observe(i + 1, fdd_engine.drives[i].state, esp_timer_get_time());
    if (!instruments_idle())
        return;
    atx::release_instruments();
    const Mode mode = owner_mode;
    if ((mode == Mode::laboratory || mode == Mode::player) && !fdd_engine.pending)
        owner_mode = Mode::idle;
}
// The start gate before any claim: a live bus, no bring-up test and no other
// mode owning the instruments (an idle owner is released first).
bool may_start(Mode mode) {
    settle();
    const Mode current = owner_mode;
    return mode != Mode::idle && mode != Mode::service && motion::powered() && !motion::bus_test_active() &&
           (current == Mode::idle || current == mode);
}
// Takes the ATX instruments lock and the ownership; call after may_start().
bool claim(Mode mode) {
    if (!atx::claim_instruments())
        return false;
    owner_mode = mode;
    return true;
}
Result from(hdd::Result result) {
    switch (result) {
    case hdd::Result::ok: return Result::ok;
    case hdd::Result::busy: return Result::busy;
    case hdd::Result::load: return Result::load;
    case hdd::Result::fault: return Result::fault;
    case hdd::Result::free: return Result::free;
    default: return Result::invalid;
    }
}
} // namespace

esp_err_t instruments::init() {
    boot_number = esp_random();
    drive_settings::load(fdd_engine.select);
    hdd_engine.reversed = drive_settings::load_hdd_reversed();
    hdd_engine.free = drive_settings::load_hdd_free();
    lsm_coil_drive = drive_settings::load_lsm_drive();
    if (xTaskCreate(report_worker, "fdd_reports", 4096, nullptr, 5, &reporting_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}
Mode instruments::owner() {
    return owner_mode;
}

Result instruments::lsm_play(Mode mode, lsm::Mask motors, uint32_t rate_mhz, uint32_t duration_ms) {
    motion::Guard guard;
    if (!may_start(mode))
        return Result::bus;
    const int faults = motion::faults();
    if (faults < 0 || (lsm::faulted(faults) & motors))
        return Result::fault; // ULT LOW: driver fault, or no actuator module answering
    if (!claim(mode))
        return Result::bus;
    const bool started = lsm_engine.start(motors, rate_mhz, duration_ms, faults, esp_timer_get_time(), lsm_coil_drive);
    settle();
    return started ? Result::ok : Result::invalid;
}
void instruments::lsm_stop(int motor) {
    motion::Guard guard;
    lsm_engine.stop(motor);
    settle();
}
void instruments::lsm_stop_all() {
    motion::Guard guard;
    lsm_engine.stop_all();
    settle();
}
lsm::Drive instruments::lsm_drive() {
    motion::Guard guard;
    return lsm_coil_drive;
}
Result instruments::set_lsm_drive(lsm::Drive drive) {
    motion::Guard guard;
    if (any_active())
        return Result::active;
    if (drive_settings::store_lsm_drive(drive) != ESP_OK)
        return Result::storage;
    lsm_coil_drive = drive;
    return Result::ok;
}

Result instruments::hdd_play(Mode mode, hdd::Mask drives, uint32_t rate_mhz, uint32_t duration_ms) {
    motion::Guard guard;
    if (!may_start(mode) || !claim(mode))
        return Result::bus;
    const Result result = from(hdd_engine.play(drives, rate_mhz, duration_ms, motion::faults(), esp_timer_get_time()));
    settle();
    return result;
}
Result instruments::hdd_hit(Mode mode, hdd::Mask drives) {
    motion::Guard guard;
    if (!may_start(mode) || !claim(mode))
        return Result::bus;
    const Result result = from(hdd_engine.hit(drives, motion::faults(), esp_timer_get_time()));
    settle();
    return result;
}
Result instruments::hdd_beat(Mode mode, uint32_t bpm, uint32_t bars, const uint16_t (&pattern)[hdd::count]) {
    motion::Guard guard;
    if (!may_start(mode) || !claim(mode))
        return Result::bus;
    const Result result = from(hdd_engine.start_beat(bpm, bars, pattern, motion::faults(), esp_timer_get_time()));
    settle();
    return result;
}
Result instruments::set_hdd_push(const unsigned (&ms)[hdd::count]) {
    motion::Guard guard;
    return from(hdd_engine.set_push(ms));
}
Result instruments::set_hdd_direction(int drive, bool reversed) {
    if (drive < 1 || drive > hdd::count)
        return Result::invalid;
    motion::Guard guard;
    const hdd::Mask bit = hdd::Mask(1u << (drive - 1));
    const hdd::Mask mask = hdd::Mask(reversed ? hdd_engine.reversed | bit : hdd_engine.reversed & ~bit);
    if (any_active())
        return Result::active;
    if (drive_settings::store_hdd_reversed(mask) != ESP_OK)
        return Result::storage;
    hdd_engine.reversed = mask;
    return Result::ok;
}
Result instruments::set_hdd_free(int drive, bool free) {
    if (drive < 1 || drive > hdd::count)
        return Result::invalid;
    motion::Guard guard;
    const hdd::Mask bit = hdd::Mask(1u << (drive - 1));
    const hdd::Mask mask = hdd::Mask(free ? hdd_engine.free | bit : hdd_engine.free & ~bit);
    if (any_active())
        return Result::active;
    if (drive_settings::store_hdd_free(mask) != ESP_OK)
        return Result::storage;
    hdd_engine.free = mask;
    return Result::ok;
}
Result instruments::set_hdd_tone(const unsigned (&us)[hdd::count]) {
    motion::Guard guard;
    return from(hdd_engine.set_tone(us));
}
void instruments::hdd_stop(int drive) {
    motion::Guard guard;
    hdd_engine.stop(drive, esp_timer_get_time());
    settle();
}
void instruments::hdd_stop_all() {
    motion::Guard guard;
    hdd_engine.stop_all(esp_timer_get_time());
    settle();
}

Result instruments::fdd_begin(Mode mode, uint32_t batch, fdd::DriveMask devices) {
    motion::Guard guard;
    Result result = Result::bus;
    if (may_start(mode) && claim(mode))
        result = fdd_engine.begin(batch, devices, esp_timer_get_time()) ? Result::ok : Result::invalid;
    settle();
    return result;
}
bool instruments::fdd_configure(uint32_t batch, int device, uint32_t rate, uint32_t duration) {
    motion::Guard guard;
    const bool ok = fdd_engine.configure(batch, device, rate, duration);
    settle();
    return ok;
}
bool instruments::fdd_prepare(uint32_t batch) {
    motion::Guard guard;
    const bool ok = fdd_engine.prepare(batch, esp_timer_get_time());
    settle();
    return ok;
}
bool instruments::fdd_commit(uint32_t batch) {
    motion::Guard guard;
    const bool ok = fdd_engine.commit(batch, esp_timer_get_time());
    settle();
    return ok;
}
void instruments::fdd_abort(uint32_t batch) {
    motion::Guard guard;
    fdd_engine.abort(batch, esp_timer_get_time());
    settle();
}
void instruments::fdd_stop(int device) {
    motion::Guard guard;
    fdd_engine.stop(device, esp_timer_get_time());
    settle();
}
void instruments::fdd_stop_all() {
    motion::Guard guard;
    fdd_engine.stop_all(esp_timer_get_time());
    settle();
}
Result instruments::set_fdd_select(int device, fdd::Line line) {
    if (device < 1 || device > fdd::count || !fdd::is_select(line))
        return Result::invalid;
    motion::Guard guard;
    if (fdd_engine.busy() || fdd_engine.pending)
        return Result::busy;
    fdd::Line lines[fdd::count];
    for (int i = 0; i < fdd::count; ++i)
        lines[i] = fdd_engine.select[i];
    lines[device - 1] = line;
    // No drive moves while idle, so the NVS write may hold the guard.
    return drive_settings::store(lines) == ESP_OK && fdd_engine.set_select(device, line) ? Result::ok
                                                                                         : Result::storage;
}
void instruments::fdd_select_lines(fdd::Line (&lines)[fdd::count]) {
    motion::Guard guard;
    for (int i = 0; i < fdd::count; ++i)
        lines[i] = fdd_engine.select[i];
}
void instruments::stop_all() {
    motion::Guard guard;
    const int64_t now = esp_timer_get_time();
    sequencer.stop(song_out(now), now);
    fdd_engine.stop_all(now);
    lsm_engine.stop_all();
    hdd_engine.stop_all(now);
    settle();
}

song::Problem instruments::song_load(const song::Note *notes, size_t count) {
    motion::Guard guard;
    return sequencer.load(notes, count);
}
bool instruments::song_unload() {
    motion::Guard guard;
    if (sequencer.busy())
        return false;
    sequencer.unload();
    return true;
}
Result instruments::song_play() {
    motion::Guard guard;
    Result result = Result::bus;
    if (sequencer.state == song::State::empty)
        result = Result::invalid;
    else if (sequencer.busy())
        result = Result::busy;
    else if (may_start(Mode::player) && claim(Mode::player)) {
        const int64_t now = esp_timer_get_time();
        result = sequencer.play(song_out(now), now) ? Result::ok : Result::busy;
    }
    settle();
    return result;
}
bool instruments::song_pause() {
    motion::Guard guard;
    const int64_t now = esp_timer_get_time();
    return sequencer.pause(song_out(now), now);
}
bool instruments::song_resume() {
    motion::Guard guard;
    const int64_t now = esp_timer_get_time();
    return sequencer.resume(song_out(now), now);
}
bool instruments::song_restart() {
    motion::Guard guard;
    const int64_t now = esp_timer_get_time();
    return sequencer.restart(song_out(now), now);
}
void instruments::song_stop() {
    motion::Guard guard;
    const int64_t now = esp_timer_get_time();
    sequencer.stop(song_out(now), now);
    settle();
}
instruments::SongStatus instruments::song_status() {
    motion::Guard guard;
    SongStatus status;
    status.state = sequencer.state;
    status.position_ms = sequencer.position_ms(esp_timer_get_time());
    status.length_ms = sequencer.length_ms;
    status.started = sequencer.started;
    status.refused = sequencer.refused;
    status.count = sequencer.count;
    status.fault = sequencer.fault;
    status.fault_drive = sequencer.fault_drive;
    return status;
}

fdd::State instruments::fdd_state(int device) {
    motion::Guard guard;
    return fdd_engine.drives[device - 1].state;
}
instruments::LsmSnapshot instruments::lsm_snapshot() {
    motion::Guard guard;
    LsmSnapshot snapshot;
    for (int i = 0; i < lsm::count; ++i)
        snapshot.motors[i] = lsm_engine.motors[i];
    return snapshot;
}
instruments::HddSnapshot instruments::hdd_snapshot() {
    motion::Guard guard;
    HddSnapshot snapshot;
    for (int i = 0; i < hdd::count; ++i) {
        snapshot.drives[i] = hdd_engine.drives[i];
        snapshot.push_ms[i] = hdd_engine.push_ms[i];
    }
    snapshot.reversed = hdd_engine.reversed;
    snapshot.free = hdd_engine.free;
    snapshot.beat = hdd_engine.beat;
    return snapshot;
}

uint32_t instruments::boot_id() {
    return boot_number;
}
uint32_t instruments::fdd_event_latest() {
    motion::Guard guard;
    return history.latest;
}
bool instruments::fdd_event_after(uint32_t cursor, laboratory::TimedEvent &event, uint32_t &latest) {
    motion::Guard guard;
    latest = history.latest;
    const laboratory::TimedEvent *found = history.after(cursor);
    if (found)
        event = *found;
    return found != nullptr;
}
void instruments::set_fdd_listener(void (*callback)(int, fdd::State)) {
    listener = callback;
}

Result instruments::enter_service() {
    if (!motion::powered())
        return Result::bus;
    settle();
    const Mode current = owner_mode;
    if (any_active() || (current != Mode::idle && current != Mode::service))
        return Result::busy;
    if (!bench_outputs.active)
        bench_outputs.enter();
    owner_mode = Mode::service;
    return Result::ok;
}
void instruments::leave_service() {
    bench_outputs.leave();
    if (owner_mode == Mode::service)
        owner_mode = Mode::idle;
}
service::Bench &instruments::bench() {
    return bench_outputs;
}

fdd::Frame instruments::bus_up() {
    fdd_written = fdd_engine.outputs();
    return fdd_written;
}
void instruments::bus_lost(int64_t now) {
    leave_service();
    bench_outputs.take_actuator_change();
    sequencer.power_lost();
    fdd_engine.power_lost(now);
    lsm_engine.power_lost();
    hdd_engine.power_lost();
    lsm_engine.dirty = false; // the next live bus starts from the cleared frame
}
int64_t instruments::next_deadline() {
    int64_t target = fdd_engine.next_step();
    for (int64_t other : {lsm_engine.next_step(), hdd_engine.next_step(), sequencer.next_event()})
        if (other < target)
            target = other;
    return target;
}
void instruments::tick_bench(int64_t now, int faults) {
    bench_outputs.tick(now, faults);
    bench_outputs.take_actuator_change();
}
void instruments::tick_song(int64_t now) {
    sequencer.tick(song_out(now), now);
}
void instruments::tick_fdd(int64_t now, fdd::DriveMask track0) {
    fdd_engine.tick(now, track0);
    if (bench_outputs.active) {
        // Service mode owns the FDD lines; Laboratory is idle (LAB BEGIN is refused).
        const fdd::Frame image = bench_outputs.fdd_frame();
        if (image != fdd_written) {
            motion::write_fdd(image);
            fdd_written = image;
        }
    } else if (const fdd::Frame image = fdd_engine.outputs(); image != fdd_written) {
        const int64_t edge = motion::write_fdd(image);
        probe_edges(fdd_written, image, edge);
        fdd_engine.steps_latched(fdd_written, image, now, edge);
        fdd_written = image;
        // Complete STEP before yielding or publishing.
        bool pulsing = false;
        for (const auto &drive : fdd_engine.drives)
            pulsing |= drive.step_low;
        if (pulsing) {
            esp_rom_delay_us(fdd::step_low_us);
            fdd_engine.finish_pulses();
            const fdd::Frame low = fdd_written;
            fdd_written = fdd_engine.outputs();
            const int64_t high = motion::write_fdd(fdd_written);
            probe_edges(low, fdd_written, high);
        }
    }
}
actuator::Frame instruments::tick_actuators(int64_t now, int faults) {
    // Service mode excludes LSM and HDD (SVC ON and their starts refuse).
    lsm_engine.tick(now, faults);
    hdd_engine.tick(now, faults);
    return bench_outputs.active ? bench_outputs.actuator_frame() : lsm_engine.frame() | hdd_engine.frame();
}
bool instruments::after_pass(int64_t now) {
    settle();
    bool report_ready = false;
    for (int i = 0; i < fdd::count; ++i) {
        auto &state = fdd_engine.drives[i].state;
        if (state.sequence != report_sequences[i] ||
            (now - report_published[i] >= (fdd_engine.busy() ? 250000 : 1000000))) {
            if (state.sequence == report_sequences[i])
                ++state.sequence;
            report_sequences[i] = state.sequence;
            report_published[i] = now;
            pending_reports[i] = state;
            pending_report_mask |= fdd::DriveMask(1u << i);
            report_ready = true;
        }
    }
    return report_ready;
}
void instruments::wake_reporter() {
    xTaskNotifyGive(reporting_task);
}
