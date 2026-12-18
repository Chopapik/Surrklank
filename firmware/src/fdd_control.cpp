#include "fdd_control.h"
#include "atx_power.h"
#include "drive_settings.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "hdd_engine.h"
#include "laboratory_timing.h"
#include "led_boards.h"
#include "lsm_engine.h"
#include "service_bench.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <atomic>

namespace {
fdd::Engine engine;
service::Bench bench;
lsm::Engine lsm_engine;
// Stored LSM DRIVE setting, applied to every LSM tone that starts.
lsm::Drive lsm_drive = lsm::Drive::wave;
hdd::Engine hdd_engine;
leds::Boards led_boards;
std::atomic<uint32_t> last_fdd_inputs{0};
laboratory::EventHistory history;
uint32_t boot_id;
SemaphoreHandle_t mutex;
TaskHandle_t task;
TaskHandle_t reporting_task;
fdd::State pending_reports[fdd::count];
fdd::DriveMask pending_report_mask = 0;
using Listener = void (*)(int, fdd::State);
std::atomic<Listener> listener{nullptr};
constexpr gpio_num_t data = GPIO_NUM_23, clock595 = GPIO_NUM_18, latch = GPIO_NUM_22, oe = GPIO_NUM_21,
                     dvd_data = GPIO_NUM_17, dvd_latch = GPIO_NUM_16;
constexpr gpio_num_t load = GPIO_NUM_33, clock165 = GPIO_NUM_32, input = GPIO_NUM_34,
                     actuator_input = GPIO_NUM_35;
// Zero clocks for the actuator branch: the whole Frame, longer than the chain
// of actuator modules and both LED boards. Extra zeros only pass out of the chain end.
constexpr int actuator_clear_bits = actuator::Frame::capacity;
constexpr int actuator_modules = actuator::modules; // read for ULT (nFAULT)
constexpr int input_modules = fdd::modules > actuator_modules ? fdd::modules : actuator_modules;
// Actuator branch frame: module bits, then the two LED boards at the chain end.
constexpr int actuator_frame_bits = actuator::module_frame_bits + leds::bits;
static_assert(actuator_frame_bits <= actuator::Frame::capacity, "the actuator frame must fit actuator::Frame");
// Bring-up wave: 8 ones then 8 zeros, one CLK every 125 ms. Each 595 QH' LED
// blinks at 0.5 Hz in the opposite phase of its neighbour.
constexpr int64_t bus_test_step_us = 125000;
bool powered = false;
fdd::Frame previous;
std::atomic<bool> bus_test{false};
// Last latched actuator branch frame; a new one is shifted only when it differs.
actuator::Frame actuator_written;
// Forces the next worker pass to rewrite the actuator frame.
bool actuator_stale = false;
// SVC LINE: one actuator-branch line held HIGH (0 none, 1 CLK, 2 LATCH) so a
// meter can find it on a LED board pin; only during the LED test, whose frame
// keeps every module slot asleep.
int line_hold = 0;
std::atomic<int> actuator_fault_mask{-1};
unsigned bus_test_step = 0;
int64_t bus_test_due = 0;
// The periodic alarm only wakes the motion task. A STEP due before the next
// wake is reached by waiting out the remainder, keeping the 1 us deadline grid
// instead of rounding each STEP up to the next 100 us alarm.
constexpr unsigned motion_tick_us = 100;
constexpr int64_t precise_window_us = 150;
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
        const auto &drive = engine.drives[i];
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
// Idle bus while ATX is off (docs/WIRING.md): DATA, CLK, LATCH and CLK165 LOW,
// /OE and /PL HIGH, so nothing back-powers or enables an unpowered module.
void idle_bus() {
    gpio_set_level(oe, 1);
    gpio_set_level(load, 1);
    for (auto pin : {data, clock595, latch, clock165, dvd_data, dvd_latch})
        gpio_set_level(pin, 0);
}
void configure_bus() {
    idle_bus();
    gpio_config_t config = {};
    config.pin_bit_mask = (1ULL << data) | (1ULL << clock595) | (1ULL << latch) | (1ULL << oe) | (1ULL << load) |
                          (1ULL << clock165) | (1ULL << dvd_data) | (1ULL << dvd_latch);
    config.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&config));
    config.pin_bit_mask = (1ULL << input) | (1ULL << actuator_input);
    config.mode = GPIO_MODE_INPUT;
    ESP_ERROR_CHECK(gpio_config(&config));
}
// All-zero IN and EEP keep every DRV8833 asleep and coasting, and LED board
// outputs dark, until service mode, an LSM or an HDD writes its own frame.
void clear_actuators() {
    gpio_set_level(dvd_data, 0);
    for (int i = 0; i < actuator_clear_bits; ++i) {
        gpio_set_level(clock595, 1);
        esp_rom_delay_us(1);
        gpio_set_level(clock595, 0);
        esp_rom_delay_us(1);
    }
    gpio_set_level(dvd_latch, 1);
    esp_rom_delay_us(1);
    gpio_set_level(dvd_latch, 0);
}
// Actuator branch frame: leading zeros flush anything past the LED boards, then
// the LED and module bits, highest first. The FDD branch shifts zeros on the same CLK
// but its LATCH is not pulsed, so drive lines keep their latched frame; the next
// FDD write shifts its full frame again.
void write_actuators(const actuator::Frame &bits) {
    gpio_set_level(data, 0);
    for (int bit = actuator_clear_bits - 1; bit >= 0; --bit) {
        gpio_set_level(dvd_data, bit < actuator_frame_bits && bits.test(bit));
        esp_rom_delay_us(1);
        gpio_set_level(clock595, 1);
        esp_rom_delay_us(1);
        gpio_set_level(clock595, 0);
    }
    gpio_set_level(dvd_data, 0);
    gpio_set_level(dvd_latch, 1);
    esp_rom_delay_us(1);
    gpio_set_level(dvd_latch, 0);
}
// Ends the LED test and any held line; the next worker pass rewrites the frame.
void end_led_test() {
    led_boards.reset();
    if (line_hold) {
        gpio_set_level(clock595, 0);
        gpio_set_level(dvd_latch, 0);
        line_hold = 0;
        actuator_stale = true;
    }
}
// Shares CLK with the actuator branch; its DATA stays LOW and its LATCH is not
// pulsed, so actuator outputs keep the cleared frame.
int64_t write(const fdd::Frame &image) {
    gpio_set_level(latch, 0);
    for (int bit = fdd::frame_bits - 1; bit >= 0; --bit) {
        gpio_set_level(data, image.test(bit));
        esp_rom_delay_us(1);
        gpio_set_level(clock595, 1);
        esp_rom_delay_us(1);
        gpio_set_level(clock595, 0);
    }
    gpio_set_level(latch, 1);
    int64_t edge = esp_timer_get_time();
    esp_rom_delay_us(1);
    gpio_set_level(latch, 0);
    return edge;
}
struct Inputs {
    uint32_t fdd = 0, actuator = 0; // 8 bits per module, module 1 lowest
};
// Both branches share /PL and CLK165, so one pass reads both chains. Module 1
// is read first, D7 to D0, then module 2. Active LOW inputs become set bits.
Inputs read() {
    gpio_set_level(load, 0);
    esp_rom_delay_us(1);
    gpio_set_level(load, 1);
    esp_rom_delay_us(1);
    Inputs bits;
    for (int module = 0; module < input_modules; ++module)
        for (int bit = 7; bit >= 0; --bit) {
            if (!gpio_get_level(input))
                bits.fdd |= 1u << (module * 8 + bit);
            if (!gpio_get_level(actuator_input))
                bits.actuator |= 1u << (module * 8 + bit);
            gpio_set_level(clock165, 1);
            esp_rom_delay_us(1);
            gpio_set_level(clock165, 0);
            esp_rom_delay_us(1);
        }
    return bits;
}
// ULT of slots M1-M4 sits on D0-D3; D4-D7 are tied to GND and ignored.
// Result bit k is module k / 4, slot k % 4. Reserved slots stay in the raw mask
// (no DRV8833: the pull-up reads no fault), because a module that does not answer
// shows on all four bits; LSM and service mode never drive them.
int actuator_faults(uint32_t inputs) {
    int faults = 0;
    for (int module = 0; module < actuator_modules; ++module)
        faults |= ((inputs >> (module * 8)) & 0x0f) << (module * 4);
    return faults;
}
// Clocks one wave bit into both branches without LATCH: only the shift
// registers and their QH' outputs change, never the drive or DRV8833 lines.
void step_bus_test() {
    const int level = (bus_test_step / 8) % 2 == 0;
    gpio_set_level(data, level);
    gpio_set_level(dvd_data, level);
    esp_rom_delay_us(1);
    gpio_set_level(clock595, 1);
    esp_rom_delay_us(1);
    gpio_set_level(clock595, 0);
    ++bus_test_step;
}
void stop_bus_test() {
    bus_test = false;
    gpio_set_level(data, 0);
    gpio_set_level(dvd_data, 0);
}
bool timer_alarm(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *context) {
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(static_cast<TaskHandle_t>(context), &wake);
    return wake == pdTRUE;
}
void start_motion_timer() {
    gptimer_config_t config = {};
    config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    config.direction = GPTIMER_COUNT_UP;
    config.resolution_hz = 1000000;
    gptimer_handle_t handle;
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &handle));
    gptimer_event_callbacks_t callbacks = {};
    callbacks.on_alarm = timer_alarm;
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(handle, &callbacks, xTaskGetCurrentTaskHandle()));
    gptimer_alarm_config_t alarm = {};
    alarm.alarm_count = motion_tick_us;
    alarm.flags.auto_reload_on_alarm = true;
    ESP_ERROR_CHECK(gptimer_set_alarm_action(handle, &alarm));
    // Enable on the motion core so the interrupt is allocated there.
    ESP_ERROR_CHECK(gptimer_enable(handle));
    ESP_ERROR_CHECK(gptimer_start(handle));
}
void worker(void *) {
    start_motion_timer();
    uint32_t sequences[fdd::count] = {};
    int64_t published[fdd::count] = {};
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bool report_ready = false;
        xSemaphoreTake(mutex, portMAX_DELAY);
        int64_t now = esp_timer_get_time();
        // The bus is live only with the ATX request ON and PWR_OK HIGH, so the
        // modules are powered before the safe frame and after every PWR_OK return.
        const bool live = atx::is_on() && atx::rails_ok();
        if (live && !powered) {
            clear_actuators();
            actuator_written = actuator::Frame{};
            actuator_stale = false;
            previous = engine.outputs();
            write(previous);
            gpio_set_level(oe, 0);
            powered = true;
        }
        if (!live && powered) {
            bus_test = false;
            // Bus power ends service mode; it never resumes with old settings.
            bench.leave();
            bench.take_actuator_change();
            idle_bus();
            powered = false;
            actuator_fault_mask = -1;
            engine.power_lost(now);
            lsm_engine.power_lost();
            hdd_engine.power_lost();
            lsm_engine.dirty = false; // the next live bus starts from the cleared frame
            end_led_test();
        }
        if (powered) {
            int64_t target = engine.next_step();
            for (int64_t other : {lsm_engine.next_step(), hdd_engine.next_step()})
                if (other < target)
                    target = other;
            if (target - esp_timer_get_time() <= precise_window_us)
                for (int64_t wait; (wait = target - esp_timer_get_time()) > 0;)
                    esp_rom_delay_us(static_cast<uint32_t>(wait));
            const Inputs inputs = read();
            const fdd::DriveMask track0 = fdd::track0_inputs(inputs.fdd);
            last_fdd_inputs = inputs.fdd;
            actuator_fault_mask = actuator_faults(inputs.actuator);
            bench.tick(now, actuator_fault_mask);
            bench.take_actuator_change();
            if (bus_test && now >= bus_test_due) {
                step_bus_test();
                bus_test_due += bus_test_step_us;
            }
            now = esp_timer_get_time();
            engine.tick(now, track0);
            if (bench.active) {
                // Service mode owns the FDD lines; Laboratory is idle (LAB BEGIN is refused).
                const fdd::Frame image = bench.fdd_frame();
                if (image != previous) {
                    write(image);
                    previous = image;
                }
            } else if (const fdd::Frame image = engine.outputs(); image != previous) {
                const int64_t edge = write(image);
                probe_edges(previous, image, edge);
                engine.steps_latched(previous, image, now, edge);
                previous = image;
                // Complete STEP before yielding or publishing.
                bool pulsing = false;
                for (const auto &drive : engine.drives)
                    pulsing |= drive.step_low;
                if (pulsing) {
                    esp_rom_delay_us(fdd::step_low_us);
                    engine.finish_pulses();
                    const fdd::Frame low = previous;
                    previous = engine.outputs();
                    const int64_t high = write(previous);
                    probe_edges(low, previous, high);
                }
            }
            // After the FDD frames, so LSM and HDD leave FDD timing unchanged. Service
            // mode excludes both (SVC ON, LSM PLAY and the HDD starts refuse);
            // the LED test keeps every slot asleep.
            const int64_t lsm_now = esp_timer_get_time();
            lsm_engine.tick(lsm_now, actuator_fault_mask);
            hdd_engine.tick(lsm_now, actuator_fault_mask);
            const actuator::Frame modules =
                led_boards.test ? actuator::Frame{}
                : bench.active  ? bench.actuator_frame()
                                : lsm_engine.frame() | hdd_engine.frame();
            const actuator::Frame frame = leds::with_leds(modules, led_boards.update(modules, lsm_now));
            if (!line_hold && (actuator_stale || frame != actuator_written)) {
                write_actuators(frame);
                actuator_written = frame;
                actuator_stale = false;
            }
        }
        for (int i = 0; i < fdd::count; ++i)
            history.observe(i + 1, engine.drives[i].state, esp_timer_get_time());
        if (!engine.busy())
            atx::release_instruments();
        for (int i = 0; i < fdd::count; ++i) {
            auto &state = engine.drives[i].state;
            if (state.sequence != sequences[i] || (now - published[i] >= (engine.busy() ? 250000 : 1000000))) {
                if (state.sequence == sequences[i])
                    ++state.sequence;
                sequences[i] = state.sequence;
                published[i] = now;
                pending_reports[i] = state;
                pending_report_mask |= fdd::DriveMask(1u << i);
                report_ready = true;
            }
        }
        xSemaphoreGive(mutex);
        if (report_ready)
            xTaskNotifyGive(reporting_task);
    }
}
void report_worker(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        fdd::State reports[fdd::count];
        CadenceProbe completed[fdd::count];
        fdd::DriveMask complete = 0;
        xSemaphoreTake(mutex, portMAX_DELAY);
        const fdd::DriveMask changed = pending_report_mask;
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
        xSemaphoreGive(mutex);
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
} // namespace
esp_err_t laboratory::init() {
    boot_id = esp_random();
    drive_settings::load(engine.select);
    hdd_engine.reversed = drive_settings::load_hdd_reversed();
    lsm_drive = drive_settings::load_lsm_drive();
    configure_bus();
    mutex = xSemaphoreCreateMutex();
    if (!mutex)
        return ESP_ERR_NO_MEM;
    if (xTaskCreate(report_worker, "fdd_reports", 4096, nullptr, 5, &reporting_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCore(worker, "fdd", 4096, nullptr, 10, &task, 1) != pdPASS) {
        vTaskDelete(reporting_task);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
void laboratory::set_listener(void (*callback)(int, fdd::State)) {
    listener = callback;
}
void laboratory::command(const char *text, char *reply, size_t capacity) {
    int64_t received = esp_timer_get_time();
    if (!strcmp(text, "LAB CLOCK")) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        uint32_t cursor = history.latest;
        xSemaphoreGive(mutex);
        snprintf(reply, capacity, "{\"timing_version\":1,\"event_cursor\":%lu,\"esp_boot_id\":%lu,\"esp_receive_time_us\":%lld,\"esp_send_time_us\":%lld}",
                 (unsigned long)cursor, (unsigned long)boot_id, (long long)received, (long long)esp_timer_get_time());
        return;
    }
    unsigned cursor = 0;
    char trailing = 0;
    if (sscanf(text, "LAB EVENT %u %c", &cursor, &trailing) == 1) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        auto e = history.after(cursor);
        if (e) {
            snprintf(reply, capacity, "{\"esp_boot_id\":%lu,\"latest\":%lu,\"event\":{\"event_sequence\":%lu,\"batch\":%lu,\"device\":%u,\"state\":\"%s\",\"toward_zero\":%s,\"esp_event_time_us\":%lld}}",
                     (unsigned long)boot_id, (unsigned long)history.latest, (unsigned long)e->sequence,
                     (unsigned long)e->batch, e->device, fdd::name(e->phase), e->toward_zero ? "true" : "false", (long long)e->time_us);
        } else snprintf(reply, capacity, "{\"esp_boot_id\":%lu,\"latest\":%lu,\"event\":null}", (unsigned long)boot_id, (unsigned long)history.latest);
        xSemaphoreGive(mutex);
        return;
    }
    unsigned batch = 0, mask = 0, device = 0, rate = 0, duration = 0;
    char end = 0;
    xSemaphoreTake(mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool ok = false;
    if (sscanf(text, "LAB INFO %u %c", &device, &end) == 1 && device >= 1 && device <= unsigned(fdd::count)) {
        auto s = engine.drives[device - 1].state;
        snprintf(reply, capacity,
                 "{\"device\":%u,\"sequence\":%lu,\"batch\":%lu,\"state\":\"%s\",\"frequency_hz\":%.3f,\"duration_ms\":"
                 "%lu,\"elapsed_ms\":%lu,\"track0\":%s,\"left_track0\":%s,\"toward_zero\":%s,\"steps_issued\":%u,"
                 "\"return_steps\":%u,\"position_estimate\":%d,\"error_code\":%u}",
                 device, (unsigned long)s.sequence, (unsigned long)s.batch, fdd::name(s.phase), s.rate / 1000.0,
                 (unsigned long)s.duration, (unsigned long)s.elapsed,
                 s.track_valid ? (s.track0 ? "true" : "false") : "null", s.left ? "true" : "false",
                 s.toward_zero ? "true" : "false", s.steps, s.return_steps, s.position, (unsigned)s.error);
        xSemaphoreGive(mutex);
        return;
    }
    if (sscanf(text, "LAB BEGIN %u %u %c", &batch, &mask, &end) == 2 && mask > 0 && mask < (1u << fdd::count)) {
        if (!bus_test && !bench.active && powered && atx::claim_instruments())
            ok = engine.begin(batch, fdd::DriveMask(mask), now);
    } else if (sscanf(text, "LAB SET %u %u %u %u %c", &batch, &device, &rate, &duration, &end) == 4)
        ok = engine.configure(batch, device, rate, duration);
    else if (sscanf(text, "LAB PREPARE %u %c", &batch, &end) == 1)
        ok = engine.prepare(batch, now);
    else if (sscanf(text, "LAB COMMIT %u %c", &batch, &end) == 1)
        ok = engine.commit(batch, now);
    else if (sscanf(text, "LAB ABORT %u %c", &batch, &end) == 1) {
        engine.abort(batch, now);
        ok = true;
    } else if (sscanf(text, "LAB STOP %u %c", &device, &end) == 1 && device >= 1 && device <= unsigned(fdd::count)) {
        engine.stop(device, now);
        ok = true;
    } else if (!strcmp(text, "LAB STOPALL")) {
        engine.stop_all(now);
        ok = true;
    }
    for (int i = 0; i < fdd::count; ++i)
        history.observe(i + 1, engine.drives[i].state, esp_timer_get_time());
    if (!engine.busy())
        atx::release_instruments();
    snprintf(reply, capacity, "%s", ok ? "LAB OK" : "ERR LAB BUSY OR INVALID");
    xSemaphoreGive(mutex);
}
bool laboratory::set_bus_test(bool enabled) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    // The test runs only in service mode (powered modules, no Laboratory motion),
    // so it is never left running unseen.
    const bool accepted = !enabled || (powered && bench.active && !engine.busy() && !led_boards.test);
    if (accepted && enabled && !bus_test) {
        bus_test_step = 0;
        bus_test_due = esp_timer_get_time();
        bus_test = true;
    } else if (accepted && !enabled && bus_test)
        stop_bus_test();
    xSemaphoreGive(mutex);
    return accepted;
}
void laboratory::service_command(const char *text, char *reply, size_t capacity) {
    unsigned device = 0, count = 0, rate = 0, slot = 0, level = 0;
    char name[8] = {}, side = 0, state[8] = {}, end = 0;
    const char *refusal = "ERR SVC INVALID";
    bool ok = false;
    xSemaphoreTake(mutex, portMAX_DELAY);
    const int64_t now = esp_timer_get_time();
    if (!strcmp(text, "SVC ON")) {
        // Entering never stops motion silently: it is refused while a drive is active.
        if (!powered)
            refusal = "ERR SVC BUS OFF";
        else if (engine.busy() || engine.pending || lsm_engine.active() || hdd_engine.active())
            refusal = "ERR SVC BUSY";
        else {
            if (!bench.active)
                bench.enter();
            ok = true;
        }
    } else if (!strcmp(text, "SVC OFF")) {
        if (bus_test)
            stop_bus_test();
        end_led_test();
        bench.leave();
        ok = true;
    } else if (!strcmp(text, "SVC STOP")) {
        if (bench.active)
            bench.release();
        ok = bench.active;
        refusal = "ERR SVC OFF";
    } else if (!strcmp(text, "SVC INFO")) {
        const uint32_t inputs = last_fdd_inputs;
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
                 bench.active ? "true" : "false", powered ? "true" : "false", asserted, steps, track0, protect, eep,
                 installed, bridges, int(actuator_fault_mask), bus_test ? "true" : "false",
                 led_boards.test ? "true" : "false", int(led_boards.mode));
        xSemaphoreGive(mutex);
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
        if (level && bus_test)
            refusal = "ERR SVC BUSY";
        else {
            if (!level)
                end_led_test();
            else if (led_boards.mode != leds::Mode(level)) {
                if (!led_boards.test)
                    bench.release_actuators();
                led_boards.start_test(now, leds::Mode(level));
            }
            ok = true;
        }
    } else if (sscanf(text, "SVC LEDSET %x %c", &level, &end) == 1 && level <= 0xFFF) {
        // Fixed LED bits for measuring each 595 output with a meter.
        if (bus_test)
            refusal = "ERR SVC BUSY";
        else {
            if (!led_boards.test)
                bench.release_actuators();
            led_boards.hold(uint16_t(level));
            ok = true;
        }
    } else if (sscanf(text, "SVC LINE %7s %c", name, &end) == 1) {
        // Hold CLK or LATCH HIGH for a meter. Only during the LED test, so the
        // module bits are zero: the frame is shifted back in and latched first,
        // and one extra CLK edge or a repeated latch leaves every slot asleep.
        const int line = !strcmp(name, "NONE") ? 0 : !strcmp(name, "CLK") ? 1 : !strcmp(name, "LATCH") ? 2 : -1;
        if (line < 0)
            refusal = "ERR SVC INVALID";
        else if (!led_boards.test || !powered)
            refusal = "ERR SVC LED TEST";
        else {
            gpio_set_level(clock595, 0);
            gpio_set_level(dvd_latch, 0);
            write_actuators(actuator_written);
            line_hold = line;
            if (line == 1)
                gpio_set_level(clock595, 1);
            if (line == 2)
                gpio_set_level(dvd_latch, 1);
            ok = true;
        }
    } else if (led_boards.test && !strncmp(text, "SVC ACT ", 8)) {
        refusal = "ERR SVC LED TEST";
    } else if (sscanf(text, "SVC ACT %u EEP %u %c", &slot, &level, &end) == 2 && level <= 1) {
        ok = bench.set_eep(int(slot), level == 1);
    } else if (sscanf(text, "SVC ACT %u %c %7s %c", &slot, &side, state, &end) == 3 && (side == 'A' || side == 'B')) {
        service::Bridge bridge;
        ok = service::parse_bridge(state, bridge) && bench.set_bridge(int(slot), side - 'A', bridge, now);
    }
    snprintf(reply, capacity, "%s", ok ? "SVC OK" : refusal);
    xSemaphoreGive(mutex);
}
void laboratory::lsm_command(const char *text, char *reply, size_t capacity) {
    unsigned mask = 0, rate = 0, duration = 0, motor = 0;
    char end = 0;
    const char *refusal = "ERR LSM INVALID";
    bool ok = false;
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (!strcmp(text, "LSM INFO")) {
        size_t used = snprintf(reply, capacity, "{\"lsm\":[");
        for (int i = 0; i < lsm::count && used < capacity; ++i) {
            const auto &m = lsm_engine.motors[i];
            used += snprintf(reply + used, capacity - used,
                             "%s{\"state\":\"%s\",\"error\":\"%s\",\"frequency_hz\":%.3f,\"duration_ms\":%lu,"
                             "\"elapsed_ms\":%lu,\"steps\":%lu}",
                             i ? "," : "", lsm::name(m.phase), lsm::name(m.error), m.rate / 1000.0,
                             (unsigned long)m.duration, (unsigned long)m.elapsed, (unsigned long)m.steps);
        }
        if (used < capacity)
            snprintf(reply + used, capacity - used, "]}");
        xSemaphoreGive(mutex);
        return;
    }
    char drive_name[5] = {};
    if (!strcmp(text, "LSM DRIVE")) {
        snprintf(reply, capacity, "LSM DRIVE %s", lsm_drive == lsm::Drive::full ? "FULL" : "WAVE");
        xSemaphoreGive(mutex);
        return;
    }
    if (sscanf(text, "LSM DRIVE %4s %c", drive_name, &end) == 1 &&
        (!strcmp(drive_name, "WAVE") || !strcmp(drive_name, "FULL"))) {
        const lsm::Drive drive = drive_name[0] == 'F' ? lsm::Drive::full : lsm::Drive::wave;
        // Nothing may move: the flash write holds the mutex and stalls motion.
        if (engine.busy() || engine.pending || lsm_engine.active() || hdd_engine.active())
            refusal = "ERR LSM ACTIVE";
        else if (drive_settings::store_lsm_drive(drive) != ESP_OK)
            refusal = "ERR LSM STORAGE";
        else {
            lsm_drive = drive;
            ok = true;
        }
    } else if (sscanf(text, "LSM PLAY %u %u %u %c", &mask, &rate, &duration, &end) == 3 && mask >= 1 &&
        mask < (1u << lsm::count)) {
        if (!powered || bench.active || bus_test)
            refusal = "ERR LSM BUSY";
        else if (actuator_fault_mask < 0 || (lsm::faulted(actuator_fault_mask) & mask))
            refusal = "ERR LSM FAULT"; // ULT LOW: driver fault, or no actuator module answering
        else
            ok = lsm_engine.start(lsm::Mask(mask), rate, duration, actuator_fault_mask, esp_timer_get_time(), lsm_drive);
    } else if (sscanf(text, "LSM STOP %u %c", &motor, &end) == 1 && motor >= 1 && motor <= unsigned(lsm::count)) {
        lsm_engine.stop(int(motor));
        ok = true;
    } else if (!strcmp(text, "LSM STOPALL")) {
        lsm_engine.stop_all();
        ok = true;
    }
    snprintf(reply, capacity, "%s", ok ? "LSM OK" : refusal);
    xSemaphoreGive(mutex);
}
void laboratory::hdd_command(const char *text, char *reply, size_t capacity) {
    unsigned mask = 0, rate = 0, duration = 0, drive = 0, bpm = 0, bars = 0;
    unsigned push[hdd::count] = {};
    char end = 0, digits[hdd::count * 4 + 1] = {}, direction[4] = {};
    static_assert(hdd::count == 8, "HDD PUSH and HDD BEAT carry eight drives");
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (!strcmp(text, "HDD INFO")) {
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
        const auto &d = hdd_engine.drives;
        list("state", [&](int i, char *at, size_t room) { return snprintf(at, room, "\"%s\"", hdd::name(d[i].phase)); });
        list("frequency_hz", [&](int i, char *at, size_t room) { return snprintf(at, room, "%.3f", d[i].rate / 1000.0); });
        list("duration_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%lu", (unsigned long)d[i].duration); });
        list("elapsed_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%lu", (unsigned long)d[i].elapsed); });
        list("push_ms", [&](int i, char *at, size_t room) { return snprintf(at, room, "%u", hdd_engine.push_ms[i]); });
        const auto &beat = hdd_engine.beat;
        if (used < capacity)
            snprintf(reply + used, capacity - used, ",\"reversed\":%u,\"beat\":{\"active\":%s,\"bpm\":%lu,\"bars\":%lu,\"step\":%lu}}",
                     hdd_engine.reversed,
                     beat.active ? "true" : "false", (unsigned long)beat.bpm, (unsigned long)beat.bars,
                     (unsigned long)beat.step);
        xSemaphoreGive(mutex);
        return;
    }
    const int64_t now = esp_timer_get_time();
    const bool ready = powered && !bench.active && !bus_test;
    const int faults = actuator_fault_mask;
    const char *answer = hdd::reply(hdd::Result::invalid);
    if (sscanf(text, "HDD PUSH %u,%u,%u,%u,%u,%u,%u,%u %c", &push[0], &push[1], &push[2], &push[3], &push[4], &push[5],
               &push[6], &push[7], &end) == 8)
        answer = hdd::reply(hdd_engine.set_push(push));
    else if (sscanf(text, "HDD PLAY %u %u %u %c", &mask, &rate, &duration, &end) == 3 && mask < (1u << hdd::count))
        answer = ready ? hdd::reply(hdd_engine.play(hdd::Mask(mask), rate, duration, faults, now)) : "ERR HDD BUS";
    else if (sscanf(text, "HDD HIT %u %c", &mask, &end) == 1 && mask < (1u << hdd::count))
        answer = ready ? hdd::reply(hdd_engine.hit(hdd::Mask(mask), faults, now)) : "ERR HDD BUS";
    else if (sscanf(text, "HDD BEAT %u %u %32[0-9A-F] %c", &bpm, &bars, digits, &end) == 3 &&
             strlen(digits) == sizeof(digits) - 1) {
        // Four hex digits per drive, HDD 1 first; the highest bit is step 1.
        uint16_t pattern[hdd::count];
        for (int i = 0; i < hdd::count; ++i) {
            char part[5] = {};
            memcpy(part, digits + i * 4, 4);
            pattern[i] = uint16_t(strtoul(part, nullptr, 16));
        }
        answer = ready ? hdd::reply(hdd_engine.start_beat(bpm, bars, pattern, faults, now)) : "ERR HDD BUS";
    } else if (sscanf(text, "HDD DIR %u %3s %c", &drive, direction, &end) == 2 && drive >= 1 &&
               drive <= unsigned(hdd::count) && (!strcmp(direction, "FWD") || !strcmp(direction, "REV"))) {
        const hdd::Mask bit = hdd::Mask(1u << (drive - 1));
        const hdd::Mask reversed = hdd::Mask(direction[0] == 'R' ? hdd_engine.reversed | bit : hdd_engine.reversed & ~bit);
        // Nothing may move: the flash write holds the mutex and stalls motion.
        if (engine.busy() || engine.pending || lsm_engine.active() || hdd_engine.active())
            answer = "ERR HDD ACTIVE";
        else if (drive_settings::store_hdd_reversed(reversed) != ESP_OK)
            answer = "ERR HDD STORAGE";
        else {
            hdd_engine.reversed = reversed;
            answer = "HDD OK";
        }
    } else if (sscanf(text, "HDD STOP %u %c", &drive, &end) == 1 && drive >= 1 && drive <= unsigned(hdd::count)) {
        hdd_engine.stop(int(drive), now);
        answer = "HDD OK";
    } else if (!strcmp(text, "HDD STOPALL")) {
        hdd_engine.stop_all(now);
        answer = "HDD OK";
    }
    snprintf(reply, capacity, "%s", answer);
    xSemaphoreGive(mutex);
}
bool laboratory::service_active() {
    return bench.active;
}
void laboratory::end_service() {
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (bench.active) {
        if (bus_test)
            stop_bus_test();
        end_led_test();
        bench.leave();
    }
    xSemaphoreGive(mutex);
}
bool laboratory::bus_test_active() {
    return bus_test;
}
int laboratory::actuator_faults() {
    return actuator_fault_mask;
}
laboratory::SelectResult laboratory::set_select(int device, fdd::Line line) {
    if (device < 1 || device > fdd::count || !fdd::is_select(line))
        return SelectResult::invalid;
    xSemaphoreTake(mutex, portMAX_DELAY);
    SelectResult result = SelectResult::busy;
    if (!engine.busy() && !engine.pending) {
        fdd::Line lines[fdd::count];
        for (int i = 0; i < fdd::count; ++i)
            lines[i] = engine.select[i];
        lines[device - 1] = line;
        // No drive moves while idle, so the NVS write may hold the mutex.
        result = drive_settings::store(lines) == ESP_OK && engine.set_select(device, line)
            ? SelectResult::ok : SelectResult::storage;
    }
    xSemaphoreGive(mutex);
    return result;
}
void laboratory::select_lines(fdd::Line (&lines)[fdd::count]) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    for (int i = 0; i < fdd::count; ++i)
        lines[i] = engine.select[i];
    xSemaphoreGive(mutex);
}
