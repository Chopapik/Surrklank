#pragma once
#include "fdd_engine.h"
#include "hdd_engine.h"
#include "lsm_engine.h"
#include <cstddef>
#include <cstdint>

// Music player sequencer (docs/FIRMWARE.md#music-player-sequencer): plays a note
// list on its own clock. Platform independent: the instruments layer implements
// Output with the engines, host tests record the calls.
namespace song {
enum class Instrument : uint8_t { fdd, lsm, hdd };
enum class Voice : uint8_t { tone, hit };

// One plan record, sorted by start. value: mHz for a tone (FDD: STEP pulses/s),
// strength 1-10 for an HDD hit. A hit has no length.
struct Note {
    uint32_t start_ms = 0, length_ms = 0, value = 0;
    Instrument instrument = Instrument::fdd;
    Voice voice = Voice::tone;
    uint8_t device = 0;
};

// Why a plan is refused as a whole before it can play.
// busy: a song is playing, so its notes cannot be replaced.
enum class Problem : uint8_t { none, empty, order, device, voice, value, length, overlap, busy };

enum class State : uint8_t { empty, loaded, preparing, playing, paused, done, error };

enum class Homing : uint8_t { homing, ready, failed };

// Why a song ended in error, so the UI can say what happened. prepare: the FDD
// homing batch did not start or its lease ran out; homing: a drive failed while
// homing; hold: the homed drives did not take song mode; drive: a song drive
// failed while playing; power: bus power ended.
enum class Fault : uint8_t { none, homing, hold, drive, power };
// The first song drive in error (1-12, 0 = none) and its engine error.
struct DriveFault {
    int drive = 0;
    fdd::Error error = fdd::Error::none;
};

// What the sequencer asks of the instruments. FDD drives are homed once per song,
// then each note plays or retunes a drive and a rest silences it.
class Output {
  public:
    virtual ~Output() = default;
    virtual bool fdd_prepare(fdd::DriveMask drives) = 0;
    virtual Homing fdd_homing() = 0;
    virtual bool fdd_hold() = 0;
    // The first song drive that failed (TRACK0, timing, power), drive 0 if none.
    virtual DriveFault fdd_failed() = 0;
    virtual bool fdd_note(int drive, uint32_t rate_mhz) = 0;
    virtual void fdd_rest(int drive, bool keep_select) = 0;
    virtual void fdd_park(fdd::DriveMask drives) = 0;
    virtual bool lsm_note(int motor, uint32_t rate_mhz, uint32_t length_ms) = 0;
    virtual void lsm_rest(int motor) = 0;
    virtual bool hdd_tone(int drive, uint32_t rate_mhz, uint32_t length_ms) = 0;
    virtual bool hdd_hit(int drive, unsigned strength) = 0;
    virtual void hdd_rest(int drive) = 0;
};

// The engines' own counts, so a plan is checked against the drives that exist.
constexpr int fdd_slots = fdd::count, lsm_slots = lsm::count, hdd_slots = hdd::count;
constexpr int slots = fdd_slots + lsm_slots + hdd_slots;

class Sequencer {
  public:
    // The notes stay owned by the caller and must outlive the song.
    Problem load(const Note *notes, size_t count);
    void unload();
    // From loaded or done: homes the song's FDDs, then plays from the start.
    bool play(Output &out, int64_t now);
    // Every sounding note falls silent; FDD keep SELECT and their heads stay.
    bool pause(Output &out, int64_t now);
    // Notes sounding at the pause point restart for their remaining length.
    bool resume(Output &out, int64_t now);
    // PREV: back to the start without parking.
    bool restart(Output &out, int64_t now);
    // Silences everything and parks the song's FDDs.
    void stop(Output &out, int64_t now);
    // Bus power ended: the engines already stopped, nothing to park.
    void power_lost();
    void tick(Output &out, int64_t now);
    // Absolute time of the next note start or end, or INT64_MAX.
    int64_t next_event() const;
    // True while the song holds the instruments (preparing, playing, paused).
    bool busy() const;
    uint32_t position_ms(int64_t now) const;

    State state = State::empty;
    // started: notes begun since play; refused: notes an engine did not accept
    // (for example an HDD hit inside its rest time).
    uint32_t started = 0, refused = 0;
    // Set when the song ends in error; cleared by load and play.
    Fault fault = Fault::none;
    DriveFault fault_drive;
    size_t count = 0;
    uint32_t length_ms = 0;
    fdd::DriveMask fdd_mask = 0;

  private:
    struct Active {
        bool on = false;
        size_t note = 0;
        uint32_t end_ms = 0;
    };
    const Note *notes_ = nullptr;
    size_t next_ = 0;
    int64_t origin_ = 0, paused_at_ = 0;
    Active active_[slots];

    void begin_playing(int64_t now);
    void start(Output &out, size_t index, uint32_t at_ms);
    void silence(Output &out, int slot, bool keep_select);
    void silence_all(Output &out, bool keep_select);
    void finish(Output &out, State end);
    void fail(Output &out, Fault why);
};

int slot_of(const Note &note);
const char *name(State state);
const char *name(Problem problem);
const char *name(Fault fault);
} // namespace song
