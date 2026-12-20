#include "laboratory_mode.h"
#include "instruments.h"
#include "esp_timer.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using instruments::Mode;
using instruments::Result;

namespace {
const char *hdd_reply(Result result) {
    switch (result) {
    case Result::ok: return "HDD OK";
    case Result::bus: return "ERR HDD BUS";
    case Result::busy: return "ERR HDD BUSY";
    case Result::load: return "ERR HDD LOAD";
    case Result::fault: return "ERR HDD FAULT";
    case Result::active: return "ERR HDD ACTIVE";
    case Result::storage: return "ERR HDD STORAGE";
    case Result::free: return "ERR HDD FREE";
    default: return "ERR HDD INVALID";
    }
}
const char *lsm_reply(Result result) {
    switch (result) {
    case Result::ok: return "LSM OK";
    case Result::bus: return "ERR LSM BUSY";
    case Result::fault: return "ERR LSM FAULT";
    case Result::active: return "ERR LSM ACTIVE";
    case Result::storage: return "ERR LSM STORAGE";
    default: return "ERR LSM INVALID";
    }
}
} // namespace

void laboratory::command(const char *text, char *reply, size_t capacity) {
    const int64_t received = esp_timer_get_time();
    if (!strcmp(text, "LAB CLOCK")) {
        const uint32_t cursor = instruments::fdd_event_latest();
        snprintf(reply, capacity, "{\"timing_version\":1,\"event_cursor\":%lu,\"esp_boot_id\":%lu,\"esp_receive_time_us\":%lld,\"esp_send_time_us\":%lld}",
                 (unsigned long)cursor, (unsigned long)instruments::boot_id(), (long long)received,
                 (long long)esp_timer_get_time());
        return;
    }
    unsigned cursor = 0;
    char trailing = 0;
    if (sscanf(text, "LAB EVENT %u %c", &cursor, &trailing) == 1) {
        laboratory::TimedEvent e;
        uint32_t latest = 0;
        if (instruments::fdd_event_after(cursor, e, latest))
            snprintf(reply, capacity, "{\"esp_boot_id\":%lu,\"latest\":%lu,\"event\":{\"event_sequence\":%lu,\"batch\":%lu,\"device\":%u,\"state\":\"%s\",\"toward_zero\":%s,\"esp_event_time_us\":%lld}}",
                     (unsigned long)instruments::boot_id(), (unsigned long)latest, (unsigned long)e.sequence,
                     (unsigned long)e.batch, e.device, fdd::name(e.phase), e.toward_zero ? "true" : "false", (long long)e.time_us);
        else
            snprintf(reply, capacity, "{\"esp_boot_id\":%lu,\"latest\":%lu,\"event\":null}",
                     (unsigned long)instruments::boot_id(), (unsigned long)latest);
        return;
    }
    unsigned batch = 0, mask = 0, device = 0, rate = 0, duration = 0;
    char end = 0;
    if (sscanf(text, "LAB INFO %u %c", &device, &end) == 1 && device >= 1 && device <= unsigned(fdd::count)) {
        const fdd::State s = instruments::fdd_state(int(device));
        snprintf(reply, capacity,
                 "{\"device\":%u,\"sequence\":%lu,\"batch\":%lu,\"state\":\"%s\",\"frequency_hz\":%.3f,\"duration_ms\":"
                 "%lu,\"elapsed_ms\":%lu,\"track0\":%s,\"left_track0\":%s,\"toward_zero\":%s,\"steps_issued\":%u,"
                 "\"return_steps\":%u,\"position_estimate\":%d,\"error_code\":%u}",
                 device, (unsigned long)s.sequence, (unsigned long)s.batch, fdd::name(s.phase), s.rate / 1000.0,
                 (unsigned long)s.duration, (unsigned long)s.elapsed,
                 s.track_valid ? (s.track0 ? "true" : "false") : "null", s.left ? "true" : "false",
                 s.toward_zero ? "true" : "false", s.steps, s.return_steps, s.position, (unsigned)s.error);
        return;
    }
    bool ok = false;
    if (sscanf(text, "LAB BEGIN %u %u %c", &batch, &mask, &end) == 2 && mask > 0 && mask < (1u << fdd::count))
        ok = instruments::fdd_begin(Mode::laboratory, batch, fdd::DriveMask(mask)) == Result::ok;
    else if (sscanf(text, "LAB SET %u %u %u %u %c", &batch, &device, &rate, &duration, &end) == 4)
        ok = instruments::fdd_configure(batch, int(device), rate, duration);
    else if (sscanf(text, "LAB PREPARE %u %c", &batch, &end) == 1)
        ok = instruments::fdd_prepare(batch);
    else if (sscanf(text, "LAB COMMIT %u %c", &batch, &end) == 1)
        ok = instruments::fdd_commit(batch);
    else if (sscanf(text, "LAB ABORT %u %c", &batch, &end) == 1) {
        instruments::fdd_abort(batch);
        ok = true;
    } else if (sscanf(text, "LAB STOP %u %c", &device, &end) == 1 && device >= 1 && device <= unsigned(fdd::count)) {
        instruments::fdd_stop(int(device));
        ok = true;
    } else if (!strcmp(text, "LAB STOPALL")) {
        instruments::fdd_stop_all();
        ok = true;
    }
    snprintf(reply, capacity, "%s", ok ? "LAB OK" : "ERR LAB BUSY OR INVALID");
}

void laboratory::lsm_command(const char *text, char *reply, size_t capacity) {
    unsigned mask = 0, rate = 0, duration = 0, motor = 0;
    char end = 0;
    if (!strcmp(text, "LSM INFO")) {
        const instruments::LsmSnapshot lsm = instruments::lsm_snapshot();
        size_t used = snprintf(reply, capacity, "{\"lsm\":[");
        for (int i = 0; i < lsm::count && used < capacity; ++i) {
            const auto &m = lsm.motors[i];
            used += snprintf(reply + used, capacity - used,
                             "%s{\"state\":\"%s\",\"error\":\"%s\",\"frequency_hz\":%.3f,\"duration_ms\":%lu,"
                             "\"elapsed_ms\":%lu,\"steps\":%lu}",
                             i ? "," : "", lsm::name(m.phase), lsm::name(m.error), m.rate / 1000.0,
                             (unsigned long)m.duration, (unsigned long)m.elapsed, (unsigned long)m.steps);
        }
        if (used < capacity)
            snprintf(reply + used, capacity - used, "]}");
        return;
    }
    if (!strcmp(text, "LSM DRIVE")) {
        snprintf(reply, capacity, "LSM DRIVE %s", instruments::lsm_drive() == lsm::Drive::full ? "FULL" : "WAVE");
        return;
    }
    char drive_name[5] = {};
    Result result = Result::invalid;
    if (sscanf(text, "LSM DRIVE %4s %c", drive_name, &end) == 1 &&
        (!strcmp(drive_name, "WAVE") || !strcmp(drive_name, "FULL")))
        result = instruments::set_lsm_drive(drive_name[0] == 'F' ? lsm::Drive::full : lsm::Drive::wave);
    else if (sscanf(text, "LSM PLAY %u %u %u %c", &mask, &rate, &duration, &end) == 3 && mask >= 1 &&
             mask < (1u << lsm::count))
        result = instruments::lsm_play(Mode::laboratory, lsm::Mask(mask), rate, duration);
    else if (sscanf(text, "LSM STOP %u %c", &motor, &end) == 1 && motor >= 1 && motor <= unsigned(lsm::count)) {
        instruments::lsm_stop(int(motor));
        result = Result::ok;
    } else if (!strcmp(text, "LSM STOPALL")) {
        instruments::lsm_stop_all();
        result = Result::ok;
    }
    snprintf(reply, capacity, "%s", lsm_reply(result));
}

void laboratory::hdd_command(const char *text, char *reply, size_t capacity) {
    unsigned mask = 0, rate = 0, duration = 0, drive = 0, bpm = 0, bars = 0;
    unsigned push[hdd::count] = {};
    char end = 0, digits[hdd::count * 4 + 1] = {}, direction[4] = {}, arm[7] = {};
    static_assert(hdd::count == 8, "HDD PUSH, HDD TONE and HDD BEAT carry eight drives");
    if (!strcmp(text, "HDD INFO")) {
        const instruments::HddSnapshot hdd = instruments::hdd_snapshot();
        // One array per field: eight objects would not fit the 512-byte reply.
        size_t used = 0;
        const auto list = [&](const char *key, auto &&item) {
            used += snprintf(reply + used, used < capacity ? capacity - used : 0, "%s\"%s\":[", used ? "," : "{", key);
            for (int i = 0; i < hdd::count && used < capacity; ++i) {
                if (i)
                    used += snprintf(reply + used, capacity - used, ",");
                if (used < capacity)
                    used += item(i, reply + used, capacity - used);
            }
            if (used < capacity)
                used += snprintf(reply + used, capacity - used, "]");
        };
        const auto &d = hdd.drives;
        list("state", [&](int i, char *at, size_t room) { return snprintf(at, room, "\"%s\"", hdd::name(d[i].phase)); });
        list("frequency_hz", [&](int i, char *at, size_t room) { return snprintf(at, room, "%.3f", d[i].rate / 1000.0); });
        list("duration_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%lu", (unsigned long)d[i].duration); });
        list("elapsed_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%lu", (unsigned long)d[i].elapsed); });
        list("push_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%u", hdd.push_ms[i]); });
        const auto &beat = hdd.beat;
        if (used < capacity)
            snprintf(reply + used, capacity - used,
                     ",\"reversed\":%u,\"free\":%u,\"beat\":{\"active\":%s,\"bpm\":%lu,\"bars\":%lu,\"step\":%lu}}",
                     hdd.reversed, hdd.free, beat.active ? "true" : "false", (unsigned long)beat.bpm, (unsigned long)beat.bars,
                     (unsigned long)beat.step);
        return;
    }
    Result result = Result::invalid;
    if (sscanf(text, "HDD PUSH %u,%u,%u,%u,%u,%u,%u,%u %c", &push[0], &push[1], &push[2], &push[3], &push[4], &push[5],
               &push[6], &push[7], &end) == 8)
        result = instruments::set_hdd_push(push);
    else if (sscanf(text, "HDD TONE %u,%u,%u,%u,%u,%u,%u,%u %c", &push[0], &push[1], &push[2], &push[3], &push[4],
                    &push[5], &push[6], &push[7], &end) == 8)
        result = instruments::set_hdd_tone(push);
    else if (sscanf(text, "HDD PLAY %u %u %u %c", &mask, &rate, &duration, &end) == 3 && mask < (1u << hdd::count))
        result = instruments::hdd_play(Mode::laboratory, hdd::Mask(mask), rate, duration);
    else if (sscanf(text, "HDD HIT %u %c", &mask, &end) == 1 && mask < (1u << hdd::count))
        result = instruments::hdd_hit(Mode::laboratory, hdd::Mask(mask));
    else if (sscanf(text, "HDD BEAT %u %u %32[0-9A-F] %c", &bpm, &bars, digits, &end) == 3 &&
             strlen(digits) == sizeof(digits) - 1) {
        // Four hex digits per drive, HDD 1 first; the highest bit is step 1.
        uint16_t pattern[hdd::count];
        for (int i = 0; i < hdd::count; ++i) {
            char part[5] = {};
            memcpy(part, digits + i * 4, 4);
            pattern[i] = uint16_t(strtoul(part, nullptr, 16));
        }
        result = instruments::hdd_beat(Mode::laboratory, bpm, bars, pattern);
    } else if (sscanf(text, "HDD DIR %u %3s %c", &drive, direction, &end) == 2 && drive >= 1 &&
               drive <= unsigned(hdd::count) && (!strcmp(direction, "FWD") || !strcmp(direction, "REV")))
        result = instruments::set_hdd_direction(int(drive), direction[0] == 'R');
    else if (sscanf(text, "HDD ARM %u %6s %c", &drive, arm, &end) == 2 && drive >= 1 &&
             drive <= unsigned(hdd::count) && (!strcmp(arm, "RUBBER") || !strcmp(arm, "FREE")))
        result = instruments::set_hdd_free(int(drive), arm[0] == 'F');
    else if (sscanf(text, "HDD STOP %u %c", &drive, &end) == 1 && drive >= 1 && drive <= unsigned(hdd::count)) {
        instruments::hdd_stop(int(drive));
        result = Result::ok;
    } else if (!strcmp(text, "HDD STOPALL")) {
        instruments::hdd_stop_all();
        result = Result::ok;
    }
    snprintf(reply, capacity, "%s", hdd_reply(result));
}
