#pragma once
#include "actuator_map.h"
#include "esp_err.h"
#include "fdd_engine.h"
#include "hdd_engine.h"
#include "laboratory_timing.h"
#include "lsm_engine.h"
#include "service_bench.h"
#include "song_sequencer.h"
#include <cstddef>
#include <cstdint>

// Instruments layer (docs/FIRMWARE.md#firmware-layers): the FDD, LSM and HDD
// engines and the service bench, shared by every mode. The start gate (live
// bus, mode owner, ULT faults, ATX lock) exists only here, so a mode turns its
// input into these calls and never touches an engine, because a second copy of
// the gate in another mode would drift from the first.
namespace instruments {
// Only the owning mode may start instruments. Laboratory and Player own them
// while something plays; Service owns them from SVC ON to SVC OFF.
enum class Mode : uint8_t { idle, laboratory, player, service };
// bus: the bus is not live, another mode owns the instruments, the bring-up
// test runs or ATX refused the instruments lock. busy: the engine refused.
// active: a stored setting cannot change while anything moves.
enum class Result : uint8_t { ok, invalid, bus, busy, fault, load, active, storage, free };

// Call after nvs_flash_init() and before motion::init().
esp_err_t init();
Mode owner();

// Mode calls. Each takes motion::Guard itself. Every start claims the ATX
// instruments lock; it is released when every instrument is idle, so ATX OFF
// and maintenance preparation (ATX PREPARE) wait for the last tone. Stops work in any mode.
Result lsm_play(Mode mode, lsm::Mask motors, uint32_t rate_mhz, uint32_t duration_ms);
void lsm_stop(int motor);
void lsm_stop_all();
lsm::Drive lsm_drive();
Result set_lsm_drive(lsm::Drive drive);

Result hdd_play(Mode mode, hdd::Mask drives, uint32_t rate_mhz, uint32_t duration_ms);
Result hdd_hit(Mode mode, hdd::Mask drives);
Result hdd_beat(Mode mode, uint32_t bpm, uint32_t bars, const uint16_t (&pattern)[hdd::count]);
Result set_hdd_push(const unsigned (&ms)[hdd::count]);
// Stored before it takes effect: drive 1-8 pushes with the bridge in reverse.
Result set_hdd_direction(int drive, bool reversed);
// Stored before it takes effect: drive 1-8 has no rubber (two-way tone, no hits).
Result set_hdd_free(int drive, bool free);
Result set_hdd_tone(const unsigned (&us)[hdd::count]);
void hdd_stop(int drive);
void hdd_stop_all();

// FDD batch (docs/FIRMWARE.md#fdd-laboratory): only BEGIN passes the gate.
Result fdd_begin(Mode mode, uint32_t batch, fdd::DriveMask devices);
bool fdd_configure(uint32_t batch, int device, uint32_t rate, uint32_t duration);
bool fdd_prepare(uint32_t batch);
bool fdd_commit(uint32_t batch);
void fdd_abort(uint32_t batch);
void fdd_stop(int device);
void fdd_stop_all();
// FDD SELECT: device 1-12; refused while any drive is active or a batch is
// pending; stored in NVS before it takes effect.
Result set_fdd_select(int device, fdd::Line line);
void fdd_select_lines(fdd::Line (&lines)[fdd::count]);

// Every FDD, LSM and HDD stops (panel STOP), a song included.
void stop_all();

// Music player (docs/FIRMWARE.md#music-player-sequencer). The notes stay owned by
// the caller until the next load. song_play passes the start gate as Mode::player
// and holds the instruments and the ATX lock until the song is over and parked.
song::Problem song_load(const song::Note *notes, size_t count);
// Forgets the notes so their memory can be reused; false while the song plays or pauses.
bool song_unload();
Result song_play();
bool song_pause();
bool song_resume();
// PREV: back to the start without a stop.
bool song_restart();
void song_stop();
struct SongStatus {
    song::State state = song::State::empty;
    uint32_t position_ms = 0, length_ms = 0, started = 0, refused = 0;
    size_t count = 0;
    // Why the song ended in error (song::Fault) and the FDD that failed, if any.
    song::Fault fault = song::Fault::none;
    song::DriveFault fault_drive;
};
SongStatus song_status();

// Copies for status replies.
fdd::State fdd_state(int device);
struct LsmSnapshot {
    lsm::Motor motors[lsm::count];
};
LsmSnapshot lsm_snapshot();
struct HddSnapshot {
    hdd::Drive drives[hdd::count];
    uint16_t push_ms[hdd::count];
    hdd::Mask reversed, free;
    hdd::Beat beat;
};
HddSnapshot hdd_snapshot();

// Timestamped FDD history (docs/FIRMWARE.md#timestamped-fdd-history).
uint32_t boot_id();
uint32_t fdd_event_latest();
// False when no event follows `cursor`; `latest` is filled either way.
bool fdd_event_after(uint32_t cursor, laboratory::TimedEvent &event, uint32_t &latest);
// FDD state reports, called from the report task outside the guard.
void set_fdd_listener(void (*callback)(int, fdd::State));

// Service mode, under motion::Guard. enter_service: bus (bus not live) or busy
// (anything plays or another mode owns); entering never stops motion silently.
Result enter_service();
void leave_service();
// The manual outputs; use only while owner() is Mode::service.
service::Bench &bench();

// Motion task hooks (motion_bus.cpp), under motion::Guard.
// The bus became live: returns the FDD frame to latch first.
fdd::Frame bus_up();
// Bus power ended: service mode ends, playing instruments fail with power_lost.
void bus_lost(int64_t now);
// Earliest deadline of any instrument, or INT64_MAX.
int64_t next_deadline();
void tick_bench(int64_t now, int faults);
// Starts and ends song notes due now; before tick_fdd, so a note's first STEP
// goes out in the same pass.
void tick_song(int64_t now);
// Advances FDD drives and latches their frames, completing every STEP pulse.
void tick_fdd(int64_t now, fdd::DriveMask track0);
// Advances LSM and HDD; returns the actuator module frame (bench frame in service).
actuator::Frame tick_actuators(int64_t now, int faults);
// Records FDD history, ends the ATX lock and the owner when nothing plays and
// queues FDD reports. True when the report task should wake (after the guard).
bool after_pass(int64_t now);
void wake_reporter();
} // namespace instruments
