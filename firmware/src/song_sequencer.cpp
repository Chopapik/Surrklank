#include "song_sequencer.h"

namespace song {
namespace {
bool valid_device(const Note &n) {
    switch (n.instrument) {
    case Instrument::fdd: return n.device >= 1 && n.device <= fdd_slots;
    case Instrument::lsm: return n.device >= 1 && n.device <= lsm_slots;
    case Instrument::hdd: return n.device >= 1 && n.device <= hdd_slots;
    }
    return false;
}
// The engines' own limits, read from their headers, because a copy here would
// drift when an engine limit changes and refuse songs the engine could play.
bool valid_value(const Note &n) {
    if (n.voice == Voice::hit)
        return n.value >= hdd::min_strength && n.value <= hdd::max_strength;
    switch (n.instrument) {
    case Instrument::fdd: return n.value >= fdd::min_rate_mhz && n.value <= fdd::max_rate_mhz;
    case Instrument::lsm: return n.value >= lsm::min_rate_mhz && n.value <= lsm::max_rate_mhz;
    case Instrument::hdd: return n.value >= hdd::min_rate_mhz && n.value <= hdd::max_rate_mhz;
    }
    return false;
}
uint32_t max_tone_ms(const Note &n) {
    switch (n.instrument) {
    case Instrument::fdd: return fdd::max_duration_ms;
    case Instrument::lsm: return lsm::max_duration_ms;
    case Instrument::hdd: return hdd::max_tone_ms;
    }
    return 0;
}
} // namespace

int slot_of(const Note &n) {
    switch (n.instrument) {
    case Instrument::fdd: return n.device - 1;
    case Instrument::lsm: return fdd_slots + n.device - 1;
    case Instrument::hdd: return fdd_slots + lsm_slots + n.device - 1;
    }
    return 0;
}

Problem Sequencer::load(const Note *notes, size_t total) {
    if (busy())
        return Problem::busy;
    if (!notes || total == 0)
        return Problem::empty;
    uint32_t last_end[slots] = {};
    int64_t last_hit[slots];
    for (auto &hit : last_hit)
        hit = -1;
    uint32_t end = 0;
    fdd::DriveMask mask = 0;
    for (size_t i = 0; i < total; ++i) {
        const Note &n = notes[i];
        if (i > 0 && n.start_ms < notes[i - 1].start_ms)
            return Problem::order;
        if (!valid_device(n))
            return Problem::device;
        if (n.voice == Voice::hit && n.instrument != Instrument::hdd)
            return Problem::voice;
        if (!valid_value(n))
            return Problem::value;
        if (n.voice == Voice::tone && (n.length_ms < 1 || n.length_ms > max_tone_ms(n)))
            return Problem::length;
        // One note at a time per device; a note may start exactly when the last ends.
        const int slot = slot_of(n);
        if (n.start_ms < last_end[slot] || (n.voice == Voice::hit && last_hit[slot] == int64_t(n.start_ms)))
            return Problem::overlap;
        if (n.voice == Voice::tone)
            last_end[slot] = n.start_ms + n.length_ms;
        else
            last_hit[slot] = n.start_ms;
        const uint32_t note_end = n.start_ms + (n.voice == Voice::tone ? n.length_ms : 0);
        if (note_end > end)
            end = note_end;
        if (n.instrument == Instrument::fdd)
            mask |= fdd::DriveMask(1u << (n.device - 1));
    }
    notes_ = notes;
    count = total;
    length_ms = end;
    fdd_mask = mask;
    next_ = 0;
    started = refused = 0;
    fault = Fault::none;
    fault_drive = DriveFault{};
    for (auto &a : active_)
        a = Active{};
    state = State::loaded;
    return Problem::none;
}

void Sequencer::unload() {
    if (busy())
        return;
    notes_ = nullptr;
    count = 0;
    length_ms = 0;
    fdd_mask = 0;
    state = State::empty;
}

bool Sequencer::play(Output &out, int64_t now) {
    if (state != State::loaded && state != State::done && state != State::error)
        return false;
    if (!notes_)
        return false;
    started = refused = 0;
    fault = Fault::none;
    fault_drive = DriveFault{};
    if (fdd_mask) {
        if (!out.fdd_prepare(fdd_mask))
            return false;
        state = State::preparing;
        return true;
    }
    begin_playing(now);
    return true;
}

void Sequencer::begin_playing(int64_t now) {
    origin_ = now;
    next_ = 0;
    for (auto &a : active_)
        a = Active{};
    state = State::playing;
}

bool Sequencer::pause(Output &out, int64_t now) {
    if (state != State::playing)
        return false;
    // The active list stays, so resume knows what was sounding.
    for (int slot = 0; slot < slots; ++slot)
        if (active_[slot].on) {
            const Note &n = notes_[active_[slot].note];
            if (n.instrument == Instrument::fdd)
                out.fdd_rest(n.device, true);
            else if (n.instrument == Instrument::lsm)
                out.lsm_rest(n.device);
            else
                out.hdd_rest(n.device);
        }
    paused_at_ = now;
    state = State::paused;
    return true;
}

bool Sequencer::resume(Output &out, int64_t now) {
    if (state != State::paused)
        return false;
    origin_ += now - paused_at_;
    state = State::playing;
    const uint32_t at = position_ms(now);
    for (int slot = 0; slot < slots; ++slot) {
        Active &a = active_[slot];
        if (!a.on)
            continue;
        const Note &n = notes_[a.note];
        if (a.end_ms <= at) {
            silence(out, slot, false);
            continue;
        }
        const uint32_t left = a.end_ms - at;
        bool ok = true;
        if (n.instrument == Instrument::fdd)
            ok = out.fdd_note(n.device, n.value);
        else if (n.instrument == Instrument::lsm)
            ok = out.lsm_note(n.device, n.value, left);
        else
            ok = out.hdd_tone(n.device, n.value, left);
        if (!ok) {
            ++refused;
            silence(out, slot, false);
        }
    }
    return true;
}

bool Sequencer::restart(Output &out, int64_t now) {
    if (state != State::playing && state != State::paused)
        return false;
    silence_all(out, false);
    started = refused = 0;
    begin_playing(now);
    return true;
}

void Sequencer::stop(Output &out, int64_t now) {
    (void)now;
    if (busy())
        finish(out, State::done);
}

void Sequencer::power_lost() {
    if (!busy())
        return;
    for (auto &a : active_)
        a = Active{};
    next_ = 0;
    state = State::error;
    fault = Fault::power;
}

void Sequencer::tick(Output &out, int64_t now) {
    if (state == State::preparing) {
        const Homing homing = out.fdd_homing();
        if (homing == Homing::failed)
            fail(out, Fault::homing);
        else if (homing == Homing::ready) {
            // Notes due at the start go out in this same pass.
            if (out.fdd_hold())
                begin_playing(now);
            else
                fail(out, Fault::hold);
        }
        if (state != State::playing)
            return;
    }
    if (state != State::playing)
        return;
    if (fdd_mask && out.fdd_failed().drive) {
        fail(out, Fault::drive);
        return;
    }
    const uint32_t at = position_ms(now);
    // Starts before ends: a note that begins as the last one ends retunes the
    // device instead of releasing it in between (legato keeps FDD SELECT).
    while (next_ < count && notes_[next_].start_ms <= at)
        start(out, next_++, at);
    for (int slot = 0; slot < slots; ++slot)
        if (active_[slot].on && active_[slot].end_ms <= at)
            silence(out, slot, false);
    if (next_ < count)
        return;
    for (const auto &a : active_)
        if (a.on)
            return;
    finish(out, State::done);
}

void Sequencer::start(Output &out, size_t index, uint32_t at) {
    const Note &n = notes_[index];
    if (n.voice == Voice::hit) {
        if (out.hdd_hit(n.device, n.value))
            ++started;
        else
            ++refused;
        return;
    }
    const uint32_t end = n.start_ms + n.length_ms;
    if (end <= at) {
        ++refused; // late work: the whole note has passed
        return;
    }
    const uint32_t left = end - at;
    bool ok = false;
    switch (n.instrument) {
    case Instrument::fdd: ok = out.fdd_note(n.device, n.value); break;
    case Instrument::lsm: ok = out.lsm_note(n.device, n.value, left); break;
    case Instrument::hdd: ok = out.hdd_tone(n.device, n.value, left); break;
    }
    Active &a = active_[slot_of(n)];
    if (!ok) {
        ++refused;
        return;
    }
    ++started;
    a.on = true;
    a.note = index;
    a.end_ms = end;
}

void Sequencer::silence(Output &out, int slot, bool keep_select) {
    Active &a = active_[slot];
    if (!a.on)
        return;
    const Note &n = notes_[a.note];
    if (n.instrument == Instrument::fdd)
        out.fdd_rest(n.device, keep_select);
    else if (n.instrument == Instrument::lsm)
        out.lsm_rest(n.device);
    else
        out.hdd_rest(n.device);
    a.on = false;
}

void Sequencer::silence_all(Output &out, bool keep_select) {
    for (int slot = 0; slot < slots; ++slot)
        silence(out, slot, keep_select);
}

// The drive is read before parking, because parking replaces the drive's error.
void Sequencer::fail(Output &out, Fault why) {
    fault = why;
    fault_drive = out.fdd_failed();
    finish(out, State::error);
}

void Sequencer::finish(Output &out, State end) {
    silence_all(out, false);
    if (fdd_mask)
        out.fdd_park(fdd_mask);
    next_ = 0;
    state = end;
}

int64_t Sequencer::next_event() const {
    if (state != State::playing)
        return INT64_MAX;
    uint32_t at = next_ < count ? notes_[next_].start_ms : UINT32_MAX;
    for (const auto &a : active_)
        if (a.on && a.end_ms < at)
            at = a.end_ms;
    return at == UINT32_MAX ? INT64_MAX : origin_ + int64_t(at) * 1000;
}

bool Sequencer::busy() const {
    return state == State::preparing || state == State::playing || state == State::paused;
}

uint32_t Sequencer::position_ms(int64_t now) const {
    if (state == State::playing)
        return now > origin_ ? uint32_t((now - origin_) / 1000) : 0;
    if (state == State::paused)
        return uint32_t((paused_at_ - origin_) / 1000);
    return 0;
}

const char *name(State state) {
    switch (state) {
    case State::loaded: return "loaded";
    case State::preparing: return "preparing";
    case State::playing: return "playing";
    case State::paused: return "paused";
    case State::done: return "done";
    case State::error: return "error";
    default: return "empty";
    }
}

const char *name(Problem problem) {
    switch (problem) {
    case Problem::none: return "none";
    case Problem::empty: return "empty";
    case Problem::order: return "order";
    case Problem::device: return "device";
    case Problem::voice: return "voice";
    case Problem::value: return "value";
    case Problem::length: return "length";
    case Problem::busy: return "busy";
    default: return "overlap";
    }
}
const char *name(Fault fault) {
    switch (fault) {
    case Fault::homing: return "homing";
    case Fault::hold: return "hold";
    case Fault::drive: return "drive";
    case Fault::power: return "power";
    default: return "none";
    }
}
} // namespace song
