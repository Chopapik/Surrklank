#include "motion_bus.h"
#include "actuator_map.h"
#include "atx_power.h"
#include "instruments.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <atomic>
#include <initializer_list>

namespace {
SemaphoreHandle_t mutex;
TaskHandle_t motion_task;
leds::Boards led_boards;
std::atomic<uint32_t> last_fdd_inputs{0};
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
// ATX ON, PWR_OK HIGH and the safe frame latched.
bool bus_live = false;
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
void reset_led_test() {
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
int64_t shift_fdd(const fdd::Frame &image) {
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
void stop_wave() {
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
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bool report_ready = false;
        {
            motion::Guard guard;
            int64_t now = esp_timer_get_time();
            // The bus is live only with the ATX request ON and PWR_OK HIGH, so the
            // modules are powered before the safe frame and after every PWR_OK return.
            const bool live = atx::is_on() && atx::rails_ok();
            if (live && !bus_live) {
                clear_actuators();
                actuator_written = actuator::Frame{};
                actuator_stale = false;
                shift_fdd(instruments::bus_up());
                gpio_set_level(oe, 0);
                bus_live = true;
            }
            if (!live && bus_live) {
                bus_test = false;
                idle_bus();
                bus_live = false;
                actuator_fault_mask = -1;
                // Bus power ends service mode; it never resumes with old settings.
                instruments::bus_lost(now);
                reset_led_test();
            }
            if (bus_live) {
                const int64_t target = instruments::next_deadline();
                if (target - esp_timer_get_time() <= precise_window_us)
                    for (int64_t wait; (wait = target - esp_timer_get_time()) > 0;)
                        esp_rom_delay_us(static_cast<uint32_t>(wait));
                const Inputs inputs = read();
                last_fdd_inputs = inputs.fdd;
                actuator_fault_mask = actuator_faults(inputs.actuator);
                instruments::tick_bench(now, actuator_fault_mask);
                if (bus_test && now >= bus_test_due) {
                    step_bus_test();
                    bus_test_due += bus_test_step_us;
                }
                now = esp_timer_get_time();
                instruments::tick_song(now);
                instruments::tick_fdd(now, fdd::track0_inputs(inputs.fdd));
                // After the FDD frames, so LSM and HDD leave FDD timing unchanged.
                // The LED test keeps every slot asleep.
                const int64_t actuator_now = esp_timer_get_time();
                const actuator::Frame instruments_frame = instruments::tick_actuators(actuator_now, actuator_fault_mask);
                const actuator::Frame modules = led_boards.test ? actuator::Frame{} : instruments_frame;
                const actuator::Frame frame = leds::with_leds(modules, led_boards.update(modules, actuator_now));
                if (!line_hold && (actuator_stale || frame != actuator_written)) {
                    write_actuators(frame);
                    actuator_written = frame;
                    actuator_stale = false;
                }
            }
            report_ready = instruments::after_pass(now);
        }
        if (report_ready)
            instruments::wake_reporter();
    }
}
} // namespace

esp_err_t motion::init() {
    configure_bus();
    mutex = xSemaphoreCreateRecursiveMutex();
    if (!mutex)
        return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCore(worker, "motion", 4096, nullptr, 10, &motion_task, 1) != pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}
motion::Guard::Guard() {
    xSemaphoreTakeRecursive(mutex, portMAX_DELAY);
}
motion::Guard::~Guard() {
    xSemaphoreGiveRecursive(mutex);
}
bool motion::powered() {
    return bus_live;
}
int64_t motion::write_fdd(const fdd::Frame &image) {
    return shift_fdd(image);
}
int motion::faults() {
    return actuator_fault_mask;
}
uint32_t motion::fdd_inputs() {
    return last_fdd_inputs;
}
bool motion::bus_test_active() {
    return bus_test;
}
bool motion::start_bus_test() {
    if (!bus_live || led_boards.test)
        return false;
    if (!bus_test) {
        bus_test_step = 0;
        bus_test_due = esp_timer_get_time();
        bus_test = true;
    }
    return true;
}
void motion::stop_bus_test() {
    if (bus_test)
        stop_wave();
}
bool motion::led_test_active() {
    return led_boards.test;
}
leds::Mode motion::led_mode() {
    return led_boards.mode;
}
void motion::start_led_test(int64_t now, leds::Mode mode) {
    led_boards.start_test(now, mode);
}
void motion::hold_leds(uint16_t bits) {
    led_boards.hold(bits);
}
void motion::end_led_test() {
    reset_led_test();
}
bool motion::hold_line(int line) {
    // The frame is shifted back in and latched first; during the LED test the
    // module bits are zero, so one extra CLK edge or a repeated latch leaves
    // every slot asleep.
    if (!led_boards.test || !bus_live)
        return false;
    gpio_set_level(clock595, 0);
    gpio_set_level(dvd_latch, 0);
    write_actuators(actuator_written);
    line_hold = line;
    if (line == 1)
        gpio_set_level(clock595, 1);
    if (line == 2)
        gpio_set_level(dvd_latch, 1);
    return true;
}
