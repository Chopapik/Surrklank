#include "panel.h"
#include "atx_power.h"
#include "ble_connection.h"
#include "fdd_control.h"
#include "panel_display.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cstdio>

namespace {
constexpr gpio_num_t sda = GPIO_NUM_25, scl = GPIO_NUM_26, interrupt_pin = GPIO_NUM_27;
constexpr uint16_t expander_address = 0x20;
constexpr int timeout_ms = 20;
// MCP23017 registers with IOCON.BANK = 0.
constexpr uint8_t iodira = 0x00, iodirb = 0x01, gpintena = 0x04, intcona = 0x08, iocon = 0x0a,
                  gppua = 0x0c, gppub = 0x0d, gpioa = 0x12, olatb = 0x15;
// IOCON: MIRROR joins INTA/INTB on the INT line, ODR makes it open-drain
// against the mainboard pull-up.
constexpr uint8_t iocon_value = 0x44;
constexpr uint8_t button_inputs = 0x7f; // GPA0-GPA6 (GPA7 is output only)
constexpr uint8_t led_outputs = 0x03;   // GPB0 ATX ON, GPB1 ESP
constexpr uint8_t atx_led = 0x01, esp_led = 0x02;
constexpr TickType_t tick = pdMS_TO_TICKS(100);
constexpr unsigned heartbeat_ticks = 5; // LED byte rewritten every 0.5 s
constexpr unsigned flash_ticks = 20;    // ESP LED: 0.1 s flash every 2 s
constexpr TickType_t settle = pdMS_TO_TICKS(20);
constexpr int max_settle_reads = 5;

i2c_master_bus_handle_t i2c_bus{};
i2c_master_dev_handle_t expander;
// Idle levels sampled before the I2C driver starts separate a missing cable
// from a missing pull-up: the mainboard fits 2.2 kOhm, the ESP32 board only a
// weak internal one, which is too slow for 100 kHz.
enum class Idle { unknown, external, internal, low, shorted };
Idle idle = Idle::unknown;
uint32_t bus_speed = 100000;
TaskHandle_t task = nullptr;
std::atomic<bool> available{false};
using Listener = void (*)(uint8_t, uint32_t);
std::atomic<Listener> listener{nullptr};
uint8_t pressed = 0; // debounced, bit set = pressed
uint32_t sequence = 0;
unsigned ticks = 0, beat = 0;
int written = -1; // last OLATB value

bool write(uint8_t reg, uint8_t value) {
    const uint8_t bytes[2] = {reg, value};
    return i2c_master_transmit(expander, bytes, sizeof(bytes), timeout_ms) == ESP_OK;
}
bool read(uint8_t reg, uint8_t &value) {
    return i2c_master_transmit_receive(expander, &reg, 1, &value, 1, timeout_ms) == ESP_OK;
}
// A failed transfer ends panel I/O until restart; playing and ATX continue.
void lose() { available = false; }

void press(uint8_t button) {
    // STOP is local so it works without the app; it stops every drive and LSM.
    if (button == panel::stop) {
        char reply[32];
        laboratory::command("LAB STOPALL", reply, sizeof(reply));
        laboratory::lsm_command("LSM STOPALL", reply, sizeof(reply));
        laboratory::hdd_command("HDD STOPALL", reply, sizeof(reply));
        panel_display::show_stop(esp_timer_get_time());
    } else if (button == panel::prev || button == panel::play || button == panel::next) {
        panel_display::show_notice(esp_timer_get_time()); // no MIDI player yet
    }
    ++sequence;
    if (auto callback = listener.load())
        callback(button, sequence);
}

// Reading GPIOA clears the expander interrupt. A level counts only when two
// reads 20 ms apart agree; a change inside that window is read again, because
// its interrupt was already cleared and no further edge would arrive.
void read_buttons() {
    uint8_t first = 0, second = 0;
    if (!read(gpioa, first))
        return lose();
    for (int attempt = 0; attempt < max_settle_reads; ++attempt) {
        vTaskDelay(settle);
        if (!read(gpioa, second))
            return lose();
        if (((first ^ second) & button_inputs) == 0)
            break;
        first = second;
    }
    const uint8_t stable = ~(first ^ second) & button_inputs;
    const uint8_t level = ~second & button_inputs; // active LOW
    const uint8_t next = (pressed & ~stable) | (level & stable);
    const uint8_t presses = next & ~pressed;
    pressed = next;
    for (int bit = 0; bit < 7; ++bit)
        if (presses & (1u << bit))
            press(bit + 1);
}

// The ESP LED only shows that the firmware runs: a short flash every 2 s
// stops when it hangs. The heartbeat write doubles as the only check that the
// panel still answers.
void update_leds(bool heartbeat) {
    const uint8_t value = (atx::is_on() ? atx_led : 0) | (beat == 0 ? esp_led : 0);
    if (value == written && !heartbeat)
        return;
    if (!write(olatb, value))
        return lose();
    written = value;
}

void service(bool interrupted) {
    if (!available)
        return;
    if (interrupted)
        read_buttons();
    if (!available)
        return;
    const bool heartbeat = ++ticks >= heartbeat_ticks;
    if (heartbeat)
        ticks = 0;
    beat = (beat + 1) % flash_ticks;
    update_leds(heartbeat);
    if (!available)
        return;
    panel_display::Status status;
    status.link = static_cast<panel_display::Link>(ble::link());
    status.rssi = ble::rssi();
    panel_display::update(status, esp_timer_get_time());
}

void run(void *) {
    for (;;)
        service(ulTaskNotifyTake(pdTRUE, tick) > 0);
}

void on_interrupt(void *) {
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(task, &wake);
    portYIELD_FROM_ISR(wake);
}

// Drive one line low and read the other: a solder bridge between SDA and SCL
// still shows both high at idle, and every transfer then times out.
bool drive_low_read(gpio_num_t low, gpio_num_t read) {
    gpio_config_t output = {};
    output.pin_bit_mask = 1ULL << low;
    output.mode = GPIO_MODE_OUTPUT;
    gpio_config(&output);
    gpio_set_level(low, 0);
    gpio_config_t input = {};
    input.pin_bit_mask = 1ULL << read;
    input.mode = GPIO_MODE_INPUT;
    input.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&input);
    vTaskDelay(1);
    return gpio_get_level(read) == 0;
}

// Sample the two lines as plain inputs: with the mainboard pull-ups they read
// high, with only the internal one they read low first and high after enabling
// it, and a short or an unpowered panel holds them both low.
void sample_idle() {
    gpio_config_t input = {};
    input.pin_bit_mask = (1ULL << sda) | (1ULL << scl);
    input.mode = GPIO_MODE_INPUT;
    input.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&input);
    vTaskDelay(1);
    const int external = (gpio_get_level(sda) << 1) | gpio_get_level(scl);
    input.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&input);
    vTaskDelay(1);
    const int internal = (gpio_get_level(sda) << 1) | gpio_get_level(scl);
    if (external == 3)
        idle = Idle::external;
    else if (internal == 3) {
        idle = Idle::internal;
        bus_speed = 10000;
    } else
        idle = Idle::low;
    if (idle != Idle::low && (drive_low_read(sda, scl) || drive_low_read(scl, sda))) {
        idle = Idle::shorted;
        printf("panel: SDA and SCL shorted\n");
    }
    gpio_config_t release = {};
    release.pin_bit_mask = (1ULL << sda) | (1ULL << scl);
    release.mode = GPIO_MODE_INPUT;
    release.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&release);
    printf("panel: I2C idle %d/%d\n", external, internal);
}

bool configure() {
    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port = -1;
    bus_config.sda_io_num = sda;
    bus_config.scl_io_num = scl;
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    // The mainboard has 2.2 kOhm pull-ups for the 2 m cable. Without them the
    // internal pull-up is the only one left, so the bus drops to 10 kHz.
    bus_config.flags.enable_internal_pullup = idle == Idle::internal;
    if (i2c_new_master_bus(&bus_config, &i2c_bus) != ESP_OK) {
        printf("panel: no I2C bus\n");
        return false;
    }
    // A slave left mid-transfer by an earlier reset can hold the bus; the
    // driver's reset clocks it free before the first address.
    i2c_master_bus_reset(i2c_bus);
    i2c_device_config_t device = {};
    device.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    device.device_address = expander_address;
    device.scl_speed_hz = bus_speed;
    if (i2c_master_bus_add_device(i2c_bus, &device, &expander) != ESP_OK) {
        printf("panel: no I2C device handle\n");
        return false;
    }
    const bool written_all = write(iocon, iocon_value) && write(iodira, button_inputs) &&
                             write(gppua, button_inputs) && write(intcona, 0) && write(gpintena, button_inputs) &&
                             write(olatb, 0) && write(iodirb, static_cast<uint8_t>(~led_outputs)) &&
                             write(gppub, static_cast<uint8_t>(~led_outputs));
    uint8_t check = 0, buttons = 0;
    // Reading back a register proves an MCP23017 answers, not only an ACK.
    const bool read_back = read(iodira, check);
    const bool read_buttons = read(gpioa, buttons);
    if (!written_all || !read_back || check != button_inputs || !read_buttons) {
        printf("panel: MCP23017 config failed (writes %d, iodira %02x/%02x, buttons %d)\n",
               written_all, check, button_inputs, read_buttons);
        return false;
    }
    pressed = ~buttons & button_inputs; // held at start: not a press
    return true;
}

// A missing panel still has to say whether the cable reached anything: 0x20 is
// the MCP23017 and 0x3c the OLED, both on the same bus. One scan at startup,
// because the panel is not a hot-plug part of this design.
void scan() {
    if (!i2c_bus) {
        printf("panel: no bus to scan\n");
        return;
    }
    printf("panel: I2C scan");
    bool found = false;
    for (int address = 0x08; address < 0x78; ++address) {
        if (i2c_master_probe(i2c_bus, static_cast<uint16_t>(address), 5) != ESP_OK)
            continue;
        printf(" %02x", address);
        found = true;
    }
    printf("%s", found ? "\n" : " none\n");
}
} // namespace

esp_err_t panel::init() {
    sample_idle();
    if (idle == Idle::low) {
        printf("panel: I2C lines held low\n");
        atx::set_panel(false); // a shorted or unpowered panel cannot answer
        return ESP_OK;
    }
    if (idle == Idle::shorted) {
        atx::set_panel(false);
        return ESP_OK;
    }
    if (!configure()) {
        scan();
        atx::set_panel(false);
        return ESP_OK; // absence is a state, not an init error
    }
    written = 0;
    available = true;
    // The OLED is optional: without it only drawing is skipped.
    if (!panel_display::init(i2c_bus, esp_app_get_description()->version, esp_timer_get_time()))
        printf("panel: no OLED at 0x3c\n");
    if (xTaskCreatePinnedToCore(run, "panel", 3072, nullptr, 3, &task, 0) != pdPASS) {
        available = false;
        atx::set_panel(false);
        return ESP_ERR_NO_MEM;
    }
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << interrupt_pin;
    config.mode = GPIO_MODE_INPUT;
    config.intr_type = GPIO_INTR_NEGEDGE;
    ESP_ERROR_CHECK(gpio_config(&config));
    const esp_err_t service_error = gpio_install_isr_service(0);
    if (service_error != ESP_OK && service_error != ESP_ERR_INVALID_STATE)
        return service_error;
    ESP_ERROR_CHECK(gpio_isr_handler_add(interrupt_pin, on_interrupt, nullptr));
    atx::set_panel(true);
    return ESP_OK;
}

bool panel::present() { return available; }

const char* panel::bus() {
    switch (idle) {
        case Idle::external: return "ext";
        case Idle::internal: return "int";
        case Idle::low: return "low";
        case Idle::shorted: return "short";
        default: return "unknown";
    }
}

void panel::set_listener(void (*callback)(uint8_t, uint32_t)) { listener = callback; }
