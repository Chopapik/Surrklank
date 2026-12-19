#include "service_mode.h"
#include "actuator_map.h"
#include "instruments.h"
#include "motion_bus.h"
#include "esp_timer.h"
#include <cstdio>
#include <cstring>

namespace {
// Under motion::Guard: bring-up wave and LED test end with service mode.
void leave() {
    motion::stop_bus_test();
    motion::end_led_test();
    instruments::leave_service();
}
} // namespace

void service_mode::command(const char *text, char *reply, size_t capacity) {
    unsigned device = 0, count = 0, rate = 0, slot = 0, level = 0;
    char name[8] = {}, side = 0, state[8] = {}, end = 0;
    const char *refusal = "ERR SVC INVALID";
    bool ok = false;
    motion::Guard guard;
    service::Bench &bench = instruments::bench();
    const int64_t now = esp_timer_get_time();
    if (!strcmp(text, "SVC ON")) {
        // Entering never stops motion silently: it is refused while anything plays.
        const instruments::Result result = instruments::enter_service();
        ok = result == instruments::Result::ok;
        refusal = result == instruments::Result::bus ? "ERR SVC BUS OFF" : "ERR SVC BUSY";
    } else if (!strcmp(text, "SVC OFF")) {
        leave();
        ok = true;
    } else if (!strcmp(text, "SVC STOP")) {
        if (bench.active)
            bench.release();
        ok = bench.active;
        refusal = "ERR SVC OFF";
    } else if (!strcmp(text, "SVC INFO")) {
        const uint32_t inputs = motion::fdd_inputs();
        unsigned track0 = 0, protect = 0, eep = 0;
        const unsigned installed = unsigned(actuator::installed_mask());
        for (int i = 0; i < fdd::count; ++i) {
            if (inputs >> fdd::track0_bit(i) & 1) track0 |= 1u << i;
            if (inputs >> (fdd::track0_bit(i) + 1) & 1) protect |= 1u << i;
        }
        char asserted[fdd::count * 3 + 1] = {}, steps[fdd::count * 4 + 1] = {}, bridges[service::slots * 2 + 1] = {};
        size_t a = 0, st = 0;
        for (int i = 0; i < fdd::count; ++i) {
            a += snprintf(asserted + a, sizeof(asserted) - a, "%s%u", i ? "," : "", bench.asserted[i]);
            st += snprintf(steps + st, sizeof(steps) - st, "%s%u", i ? "," : "", bench.trains[i].remaining);
        }
        for (int k = 0; k < service::slots; ++k) {
            eep |= bench.eep[k] ? 1u << k : 0;
            for (int b = 0; b < 2; ++b)
                bridges[k * 2 + b] = "cfrb"[static_cast<int>(bench.bridge[k][b])];
        }
        // Asserted bits per drive follow fdd::Line (1 DS0, 2 DS1, 4 DS2, 8 MOTOR, 16 DIR);
        // bridges: two letters per slot (A, B), c coast, f forward, r reverse, b brake;
        // installed: slot mask without the reserved slots (docs/WIRING.md#actuator-chain-map).
        snprintf(reply, capacity,
                 "{\"service\":%s,\"bus\":%s,\"asserted\":[%s],\"steps\":[%s],\"track0\":%u,\"write_protect\":%u,"
                 "\"eep\":%u,\"installed\":%u,\"bridges\":\"%s\",\"faults\":%d,\"bus_test\":%s,\"led_test\":%s,\"led_mode\":%d}",
                 bench.active ? "true" : "false", motion::powered() ? "true" : "false", asserted, steps, track0, protect,
                 eep, installed, bridges, motion::faults(), motion::bus_test_active() ? "true" : "false",
                 motion::led_test_active() ? "true" : "false", int(motion::led_mode()));
        return;
    } else if (!bench.active) {
        refusal = "ERR SVC OFF";
    } else if (sscanf(text, "SVC FDD %u %7s %u %c", &device, name, &level, &end) == 3 && level <= 1) {
        const char *names[] = {"DS0", "DS1", "DS2", "MOTOR", "DIR"};
        for (int line = 0; line < 5; ++line)
            if (!strcmp(name, names[line]))
                ok = bench.set_line(int(device), static_cast<fdd::Line>(line), level == 1);
    } else if (sscanf(text, "SVC STEP %u %u %u %c", &device, &count, &rate, &end) == 3) {
        ok = bench.step(int(device), count, rate, now);
    } else if (sscanf(text, "SVC LEDTEST %u %c", &level, &end) == 1 && level <= 3) {
        // The LED test owns the actuator frame with every slot asleep; it cannot
        // share the unlatched bring-up wave.
        if (level && motion::bus_test_active())
            refusal = "ERR SVC BUSY";
        else {
            if (!level)
                motion::end_led_test();
            else if (motion::led_mode() != leds::Mode(level)) {
                if (!motion::led_test_active())
                    bench.release_actuators();
                motion::start_led_test(now, leds::Mode(level));
            }
            ok = true;
        }
    } else if (sscanf(text, "SVC LEDSET %x %c", &level, &end) == 1 && level <= 0xFFF) {
        // Fixed LED bits for measuring each 595 output with a meter.
        if (motion::bus_test_active())
            refusal = "ERR SVC BUSY";
        else {
            if (!motion::led_test_active())
                bench.release_actuators();
            motion::hold_leds(uint16_t(level));
            ok = true;
        }
    } else if (sscanf(text, "SVC LINE %7s %c", name, &end) == 1) {
        // Hold CLK or LATCH HIGH for a meter, only during the LED test.
        const int line = !strcmp(name, "NONE") ? 0 : !strcmp(name, "CLK") ? 1 : !strcmp(name, "LATCH") ? 2 : -1;
        if (line < 0)
            refusal = "ERR SVC INVALID";
        else if (!motion::hold_line(line))
            refusal = "ERR SVC LED TEST";
        else
            ok = true;
    } else if (motion::led_test_active() && !strncmp(text, "SVC ACT ", 8)) {
        refusal = "ERR SVC LED TEST";
    } else if (sscanf(text, "SVC ACT %u EEP %u %c", &slot, &level, &end) == 2 && level <= 1) {
        ok = bench.set_eep(int(slot), level == 1);
    } else if (sscanf(text, "SVC ACT %u %c %7s %c", &slot, &side, state, &end) == 3 && (side == 'A' || side == 'B')) {
        service::Bridge bridge;
        ok = service::parse_bridge(state, bridge) && bench.set_bridge(int(slot), side - 'A', bridge, now);
    }
    snprintf(reply, capacity, "%s", ok ? "SVC OK" : refusal);
}
bool service_mode::set_bus_test(bool enabled) {
    motion::Guard guard;
    // The test runs only in service mode (powered modules, no Laboratory
    // motion), so it is never left running unseen.
    if (!enabled) {
        motion::stop_bus_test();
        return true;
    }
    return instruments::owner() == instruments::Mode::service && motion::start_bus_test();
}
bool service_mode::active() {
    return instruments::owner() == instruments::Mode::service;
}
void service_mode::end() {
    motion::Guard guard;
    if (active())
        leave();
}
