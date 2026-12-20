// One translation unit: the test reaches the internals of every layer.
#include "motion_bus.cpp"
#include "instruments.cpp"
#include "laboratory_mode.cpp"
#include "service_mode.cpp"
#include <cassert>
#include <cmath>
#include <vector>

bool atx_on = true, rails_up = true;
// ATX instruments lock as in atx_power.cpp: refused while OFF or during maintenance preparation.
bool maintenance = false, instruments_claimed = false;
namespace atx {
bool is_on() { return atx_on; }
bool rails_ok() { return rails_up; }
bool claim_instruments() {
    if (!atx_on || maintenance)
        return false;
    instruments_claimed = true;
    return true;
}
void release_instruments() { instruments_claimed = false; }
}

// NVS stand-in for drive_settings.cpp.
uint8_t stored_select[fdd::count] = {1, 1, 0, 1, 1, 1, 1, 2};
bool storage_fails = false;
uint8_t stored_reversed = 0x80, stored_free = 0x40;
lsm::Drive stored_lsm_drive = lsm::Drive::wave;
namespace drive_settings {
void load(fdd::Line (&lines)[fdd::count]) {
    for (int i = 0; i < fdd::count; ++i)
        lines[i] = static_cast<fdd::Line>(stored_select[i]);
}
esp_err_t store(const fdd::Line (&lines)[fdd::count]) {
    if (storage_fails)
        return ESP_ERR_NO_MEM;
    for (int i = 0; i < fdd::count; ++i)
        stored_select[i] = static_cast<uint8_t>(lines[i]);
    return ESP_OK;
}
hdd::Mask load_hdd_reversed() { return stored_reversed; }
esp_err_t store_hdd_reversed(hdd::Mask reversed) {
    if (storage_fails)
        return ESP_ERR_NO_MEM;
    stored_reversed = reversed;
    return ESP_OK;
}
hdd::Mask load_hdd_free() { return stored_free; }
esp_err_t store_hdd_free(hdd::Mask free) {
    if (storage_fails)
        return ESP_ERR_NO_MEM;
    stored_free = free;
    return ESP_OK;
}
lsm::Drive load_lsm_drive() { return stored_lsm_drive; }
esp_err_t store_lsm_drive(lsm::Drive drive) {
    if (storage_fails)
        return ESP_ERR_NO_MEM;
    stored_lsm_drive = drive;
    return ESP_OK;
}
}
fdd::Frame step_mask() {
    fdd::Frame mask;
    for (int i = 0; i < fdd::count; ++i)
        mask |= fdd::output_mask(i, fdd::Line::step);
    return mask;
}
unsigned callbacks = 0;
void slow_ble(int, fdd::State) {
    // A slow notification must run outside motion and never hold STEP LOW.
    assert(!locked);
    assert((latched & step_mask()) == step_mask());
    ++callbacks;
    fake_now += 750;
}
void one_iteration(void (*function)(void*)) {
    wakes = 0;
    try { function(nullptr); } catch (const EndIteration&) {}
}
// Drive 1 plays outward under 100 us alarm wakes with 0-19 us dispatch latency.
// Pending alarms coalesce into an immediate wake; idle alarms long before a
// deadline are skipped. Returns software latch times of falling STEP edges.
std::vector<int64_t> cadence(uint32_t rate, unsigned steps) {
    fdd_engine = fdd::Engine{};
    auto &d = fdd_engine.drives[0];
    d.state.phase = fdd::Phase::playing;
    d.state.rate = rate;
    d.state.duration = 60000;
    d.state.left = true;
    d.state.toward_zero = false;
    d.startup_steps = 8; // Measure the constant-rate plateau after the startup ramp.
    d.started = fake_now;
    d.due = fake_now + 1234; // Deliberately off the alarm grid.
    fdd_written = fdd_engine.outputs();
    motion::write_fdd(fdd_written);
    std::vector<int64_t> edges;
    uint32_t random = rate;
    int64_t alarm = fake_now / 100 * 100;
    while (edges.size() < steps) {
        assert(d.state.phase == fdd::Phase::playing && d.state.error == fdd::Error::none);
        random = random * 1103515245u + 12345u;
        const int64_t latency = (random >> 16) % 20;
        int64_t next = alarm + 100;
        if (next <= fake_now) {
            alarm = fake_now / 100 * 100;
        } else {
            if (d.due - next > 300)
                next = (d.due - 200) / 100 * 100;
            alarm = next;
            fake_now = next + latency;
        }
        gpio_events.clear();
        one_iteration(tasks.at("motion"));
        // Rebuild the shifted FDD frame; a latch with drive 1 STEP LOW is an edge.
        fdd::Frame image;
        const fdd::Frame step = fdd::output_mask(0, fdd::Line::step);
        for (const auto &event : gpio_events) {
            if (event.pin == 23) shift_in(image, event.level);
            if (event.pin == 22 && event.level && !(image & step)) edges.push_back(event.at);
        }
    }
    return edges;
}
int main() {
    assert(instruments::init() == ESP_OK && motion::init() == ESP_OK);
    // Settings stored in NVS reach the fdd_engine at init.
    assert(fdd_engine.select[2] == fdd::Line::ds0 && fdd_engine.select[7] == fdd::Line::ds2 &&
           fdd_engine.select[0] == fdd::Line::ds1);
    assert(hdd_engine.reversed == 0x80 && hdd_engine.free == 0x40);
    assert(task_cores.at("motion") == 1);
    instruments::set_fdd_listener(slow_ble);
    // Init drives the idle bus: /OE and /PL HIGH, everything else LOW.
    assert(levels[21] == 1 && levels[33] == 1);
    for (int pin : {23, 18, 22, 32, 17, 16})
        assert(levels[pin] == 0);
    clear_actuators();
    assert(!actuator_latched && !actuator_shifted);
    // H is sampled before the first rising clock edge; module 1 comes first.
    module_inputs[0] = 0xa5;
    module_inputs[1] = 0xfe;
    module_inputs[2] = 0x7f; // module 3 D7: FDD 12 WRITE PROTECT
    // ULT LOW on module 1 M3 (reserved: reported raw, never driven), module 2 M1
    // (slot 5, HDD 5/6) and module 3 M4 (slot 12, LSM 4).
    actuator_inputs[0] = 0x0b;
    actuator_inputs[1] = 0x0e;
    actuator_inputs[2] = 0x07;
    const Inputs inputs = read();
    assert(inputs.fdd == 0x80015a);
    assert(actuator_faults(inputs.actuator) == 0x814);
    module_inputs[0] = module_inputs[1] = module_inputs[2] = 255;
    actuator_inputs[0] = actuator_inputs[1] = actuator_inputs[2] = 0x0f;
    fdd_written = fdd_engine.outputs();
    motion::write_fdd(fdd_written);
    bus_live = true;
    auto &drive = fdd_engine.drives[0];
    drive.state.phase = fdd::Phase::playing;
    drive.state.rate = 100000;
    drive.state.duration = 1000;
    drive.state.left = true;
    drive.state.toward_zero = false;
    drive.started = fake_now;
    drive.due = fake_now;
    gpio_events.clear();
    one_iteration(tasks.at("motion"));
    assert(callbacks == 0); // BLE cannot delay completion of this step.
    assert(!drive.step_low);
    assert(latched & fdd::output_mask(0, fdd::Line::step));
    assert(!actuator_latched);

    // Two complete 595 frames: one falling and one rising STEP edge.
    unsigned clocks = 0, latches = 0;
    int64_t falling = 0, rising = 0, clock_high = -1, data_at = -1, load_low = -1;
    fdd::Frame image;
    for (const auto &event : gpio_events) {
        if(event.pin == 23) data_at = event.at;
        if(event.pin == 18 && event.level) {
            assert(event.at - data_at >= 1);
            clock_high = event.at;
            ++clocks;
        }
        if(event.pin == 18 && !event.level && clock_high >= 0)
            assert(event.at - clock_high >= 1);
        if(event.pin == 33 && !event.level) load_low = event.at;
        if(event.pin == 33 && event.level && load_low >= 0)
            assert(event.at - load_low >= 1);
        // Reconstruct FDD data at the latch from the logged bit stream below.
        if(event.pin == 23) shift_in(image, event.level);
        if(event.pin == 22 && event.level) {
            ++latches;
            if(!(image & fdd::output_mask(0, fdd::Line::step))) falling = event.at;
            else rising = event.at;
        }
    }
    assert(clocks == 2 * fdd::frame_bits && latches == 2);
    assert(falling > 0 && rising - falling >= 30 + 2 * fdd::frame_bits);
    const auto next_step = drive.due;
    // No GPIO may change while the simulated BLE callback stalls.
    const auto edges = gpio_events.size();
    one_iteration(tasks.at("fdd_reports"));
    assert(callbacks > 0 && gpio_events.size() == edges);
    assert(drive.due == next_step);

    // The same pulse completion rule applies to all eight drives at these rates.
    const unsigned before = callbacks;
    for (unsigned rate : {10000u, 100000u, 110000u, 300000u}) {
        fdd_engine = fdd::Engine{};
        for (auto &d : fdd_engine.drives) {
            d.state.phase = fdd::Phase::playing;
            d.state.rate = rate;
            d.state.duration = 1000;
            d.state.left = true;
            d.state.toward_zero = false;
            d.started = fake_now;
            d.due = fake_now;
        }
        fdd_written = fdd_engine.outputs();
        motion::write_fdd(fdd_written);
        // All eight STEP bits fall together and must rise before any report.
        one_iteration(tasks.at("motion"));
        assert((latched & step_mask()) == step_mask());
        for (const auto &d : fdd_engine.drives) {
            assert(d.state.steps == 1 && !d.step_low);
            assert(d.due > fake_now);
        }
        // Publishing is independently scheduled; a second pass cannot emit a burst.
        one_iteration(tasks.at("motion"));
        for (const auto &d : fdd_engine.drives)
            assert(d.state.steps == 1);
    }
    assert(callbacks == before);

    // Bring-up test: only CLK moves, never a LATCH, and never alongside motion.
    fdd_engine = fdd::Engine{};
    fdd_written = fdd_engine.outputs();
    motion::write_fdd(fdd_written);
    one_iteration(tasks.at("motion"));
    assert(motion::faults() == 0);
    // The test runs only in service mode, so it is never left running unseen.
    assert(!service_mode::set_bus_test(true));
    char reply[512];
    service_mode::command("SVC ON", reply, sizeof(reply));
    assert(!strcmp(reply, "SVC OK") && service_mode::active());
    one_iteration(tasks.at("motion")); // entering writes the all-asleep actuator frame once
    const fdd::Frame fdd_frame = latched;
    const actuator::Frame actuator_frame = actuator_latched;
    assert(service_mode::set_bus_test(true) && motion::bus_test_active());
    laboratory::command("LAB BEGIN 9 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR LAB BUSY OR INVALID"));
    uint64_t wave = 0;
    for (int step = 0; step < 32; ++step) {
        clock_edges = 0;
        one_iteration(tasks.at("motion"));
        assert(clock_edges == 1);
        wave = (wave << 1) | levels[23];
        assert(levels[17] == levels[23]);
        fake_now += 125000;
    }
    assert(wave == 0xff00ff00ULL);
    assert(latched == fdd_frame && actuator_latched == actuator_frame);
    clock_edges = 0;
    one_iteration(tasks.at("motion"));
    // The wave keeps its 125 ms cadence; a fresh iteration in the same period is idle.
    one_iteration(tasks.at("motion"));
    assert(clock_edges == 1);
    assert(service_mode::set_bus_test(false) && !motion::bus_test_active());
    assert(levels[23] == 0 && levels[17] == 0);
    laboratory::command("LAB BEGIN 9 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR LAB BUSY OR INVALID")); // service mode excludes Laboratory
    service_mode::command("SVC OFF", reply, sizeof(reply));
    laboratory::command("LAB BEGIN 9 1", reply, sizeof(reply));
    assert(!strcmp(reply, "LAB OK"));
    service_mode::command("SVC ON", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR SVC BUSY")); // entering never stops motion silently
    assert(!service_mode::set_bus_test(true)); // an active batch owns the bus
    laboratory::command("LAB ABORT 9", reply, sizeof(reply));
    fdd_engine = fdd::Engine{};
    service_mode::command("SVC ON", reply, sizeof(reply));
    assert(service_mode::set_bus_test(true));
    // Service lines are latched LOW on the next iteration; STEP needs a train.
    service_mode::command("SVC FDD 2 DS1 1", reply, sizeof(reply));
    assert(!strcmp(reply, "SVC OK"));
    service_mode::command("SVC FDD 2 STEP 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR SVC INVALID"));
    one_iteration(tasks.at("motion"));
    assert(!latched.test(fdd::output_bit(1, fdd::Line::ds1)) && latched.test(fdd::output_bit(0, fdd::Line::ds1)));
    service_mode::command("SVC INFO", reply, sizeof(reply));
    assert(strstr(reply, "\"service\":true") && strstr(reply, "\"asserted\":[0,2,"));
    // LED test: refused beside the bus test, then one LED at a time with every
    // slot asleep; actuator commands wait until it ends.
    service_mode::command("SVC LEDTEST 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR SVC BUSY"));
    assert(service_mode::set_bus_test(false));
    service_mode::command("SVC ACT 3 EEP 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR SVC INVALID")); // module 1 M3 is reserved
    service_mode::command("SVC INFO", reply, sizeof(reply));
    assert(strstr(reply, "\"installed\":3891,\"bridges\":\"cccccccccccccccccccccccc\"")); // 0xf33, 12 slots
    service_mode::command("SVC ACT 1 EEP 1", reply, sizeof(reply));
    assert(!strcmp(reply, "SVC OK"));
    service_mode::command("SVC LEDTEST 1", reply, sizeof(reply));
    assert(!strcmp(reply, "SVC OK"));
    assert(!service_mode::set_bus_test(true));
    service_mode::command("SVC ACT 1 EEP 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR SVC LED TEST"));
    for (int led = 0; led < leds::count; ++led) {
        one_iteration(tasks.at("motion"));
        assert(actuator_latched == actuator::Frame::bit(actuator::module_frame_bits + led));
        fake_now += leds::test_step_us;
    }
    service_mode::command("SVC INFO", reply, sizeof(reply));
    assert(strstr(reply, "\"eep\":0,") && strstr(reply, "\"led_test\":true,\"led_mode\":1}"));
    // Switching to blink restarts the pattern: all twelve LEDs, then none after blink_us.
    service_mode::command("SVC LEDTEST 3", reply, sizeof(reply));
    assert(!strcmp(reply, "SVC OK"));
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == leds::with_leds(actuator::Frame{}, leds::all));
    fake_now += leds::blink_us;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);
    service_mode::command("SVC INFO", reply, sizeof(reply));
    assert(strstr(reply, "\"led_mode\":3}"));
    service_mode::command("SVC LEDTEST 0", reply, sizeof(reply));
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);
    service_mode::command("SVC LEDTEST 1", reply, sizeof(reply));
    assert(service_mode::set_bus_test(false)); // turning it off is always accepted
    // ATX OFF ends the test and service mode, idles the bus and makes faults unknown.
    atx_on = false;
    one_iteration(tasks.at("motion"));
    assert(!motion::bus_test_active() && motion::faults() == -1);
    assert(!service_mode::active() && !led_boards.test);
    assert(levels[21] == 1 && levels[23] == 0);
    assert(!service_mode::set_bus_test(true));

    // FDD SELECT stores in NVS before it takes effect.
    assert(instruments::set_fdd_select(4, fdd::Line::ds2) == instruments::Result::ok);
    assert(stored_select[3] == 2 && fdd_engine.select[3] == fdd::Line::ds2);
    fdd::Line lines[fdd::count];
    instruments::fdd_select_lines(lines);
    assert(lines[3] == fdd::Line::ds2);
    assert(instruments::set_fdd_select(13, fdd::Line::ds0) == instruments::Result::invalid);
    assert(instruments::set_fdd_select(1, fdd::Line::motor) == instruments::Result::invalid);
    storage_fails = true;
    assert(instruments::set_fdd_select(4, fdd::Line::ds0) == instruments::Result::storage);
    assert(fdd_engine.select[3] == fdd::Line::ds2); // unchanged when NVS fails
    storage_fails = false;

    // ATX ON without PWR_OK keeps the idle bus and refuses LAB BEGIN.
    atx_on = true;
    rails_up = false;
    actuator_latched = actuator_shifted = actuator_ones();
    one_iteration(tasks.at("motion"));
    assert(levels[21] == 1 && actuator_latched == actuator_ones() && motion::faults() == -1);
    laboratory::command("LAB BEGIN 10 1", reply, sizeof(reply));
    assert(!strcmp(reply, "ERR LAB BUSY OR INVALID"));
    // PWR_OK HIGH: safe frame latched before /OE goes LOW.
    rails_up = true;
    gpio_events.clear();
    one_iteration(tasks.at("motion"));
    assert(levels[21] == 0 && !actuator_latched);
    int64_t actuator_latch_at = -1, enable_at = -1;
    for (const auto &event : gpio_events) {
        if (event.pin == 16 && event.level && actuator_latch_at < 0) actuator_latch_at = event.at;
        if (event.pin == 21 && !event.level) enable_at = event.at;
    }
    assert(actuator_latch_at >= 0 && enable_at >= actuator_latch_at);
    laboratory::command("LAB BEGIN 10 1", reply, sizeof(reply));
    assert(!strcmp(reply, "LAB OK"));
    assert(instruments::set_fdd_select(1, fdd::Line::ds0) == instruments::Result::busy);
    // PWR_OK lost while ATX stays ON: idle bus, pending batch failed.
    rails_up = false;
    one_iteration(tasks.at("motion"));
    assert(levels[21] == 1 && levels[23] == 0 && levels[17] == 0);
    assert(!fdd_engine.busy() && !fdd_engine.pending);
    assert(fdd_engine.drives[0].state.phase == fdd::Phase::error &&
           fdd_engine.drives[0].state.error == fdd::Error::power_lost);
    // PWR_OK returns: the actuator branch is cleared again before /OE LOW.
    actuator_latched = actuator_shifted = actuator_ones();
    rails_up = true;
    one_iteration(tasks.at("motion"));
    assert(levels[21] == 0 && !actuator_latched);

    // Twelve drives: 12-bit batch masks, devices 1-12 in LAB commands.
    char wide[512];
    laboratory::command("LAB BEGIN 12 4096", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LAB BUSY OR INVALID"));
    laboratory::command("LAB BEGIN 12 2048", wide, sizeof(wide)); // FDD 12 only
    assert(!strcmp(wide, "LAB OK") && fdd_engine.drives[11].state.phase == fdd::Phase::staged);
    laboratory::command("LAB INFO 12", wide, sizeof(wide));
    assert(!strncmp(wide, "{\"device\":12,", 13));
    laboratory::command("LAB INFO 13", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LAB BUSY OR INVALID"));
    laboratory::command("LAB ABORT 12", wide, sizeof(wide));

    // LSM tones: wave drive on actuator::lsm_slot, refused on ULT faults,
    // excluded with service mode and ended by power loss.
    fdd_engine = fdd::Engine{};
    actuator_inputs[2] = 0x0d; // module 3 M2 (LSM 2) ULT LOW
    one_iteration(tasks.at("motion"));
    laboratory::lsm_command("LSM PLAY 2 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM FAULT"));
    actuator_inputs[2] = 0x0f;
    one_iteration(tasks.at("motion"));
    laboratory::lsm_command("LSM PLAY 16 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM INVALID"));
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK"));
    service_mode::command("SVC ON", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR SVC BUSY"));
    one_iteration(tasks.at("motion"));
    // LSM 1 is module 3 M1 (bits 48-52); LED boards follow: HDD board bits 72-79, LSM board bits 80-87.
    const actuator::Frame lsm1_led = actuator::Frame::bit(80);
    const auto module_bits = [](uint64_t low) { actuator::Frame f; f.word[0] = low; return f; };
    assert(actuator_latched == module_bits(0x10ull << 48)); // module 3 M1 EEP alone; the LED follows the coil
    fake_now += lsm::wake_us;
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x11ull << 48) | lsm1_led)); // woken: IN1, bridge A forward
    fake_now += 5000; // 100 Hz = 200 steps/s
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x14ull << 48) | lsm1_led)); // IN3: bridge B forward
    laboratory::lsm_command("LSM INFO", wide, sizeof(wide));
    assert(!strncmp(wide, "{\"lsm\":[{\"state\":\"playing\",", 27) && strstr(wide, "\"steps\":1}"));
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK"));
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == lsm1_led); // motor asleep, LED held
    fake_now += leds::hold_us;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);
    laboratory::lsm_command("LSM PLAY 15 300000 60000", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK"));
    rails_up = false;
    one_iteration(tasks.at("motion"));
    assert(!lsm_engine.active() && lsm_engine.motors[3].error == lsm::Error::power_lost);
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM BUSY"));
    // LSM DRIVE: a stored setting, readable and settable also without a live bus.
    laboratory::lsm_command("LSM DRIVE", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM DRIVE WAVE"));
    for (const char *bad : {"LSM DRIVE SLOW", "LSM DRIVE FULLX", "LSM DRIVE FULL X", "LSM PLAY 1 100000 1000 FULL"}) {
        laboratory::lsm_command(bad, wide, sizeof(wide));
        assert(!strcmp(wide, "ERR LSM INVALID"));
    }
    storage_fails = true;
    laboratory::lsm_command("LSM DRIVE FULL", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM STORAGE") && stored_lsm_drive == lsm::Drive::wave);
    storage_fails = false;
    laboratory::lsm_command("LSM DRIVE FULL", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK") && stored_lsm_drive == lsm::Drive::full);
    laboratory::lsm_command("LSM DRIVE", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM DRIVE FULL"));
    // Worst-case LSM INFO stays within the 512-byte FFF1 reply.
    for (auto &motor : lsm_engine.motors) {
        motor.elapsed = 60000;
        motor.steps = 18000;
    }
    laboratory::lsm_command("LSM INFO", wide, sizeof(wide));
    assert(strlen(wide) < 500 && !strcmp(wide + strlen(wide) - 2, "]}"));
    rails_up = true;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);
    // The stored FULL setting applies to the next tone; changing it while a motor plays is refused.
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK") && lsm_engine.motors[0].drive == lsm::Drive::full);
    laboratory::lsm_command("LSM DRIVE WAVE", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM ACTIVE") && stored_lsm_drive == lsm::Drive::full);
    one_iteration(tasks.at("motion"));
    fake_now += lsm::wake_us;
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x15ull << 48) | lsm1_led)); // EEP, IN1 and IN3: both bridges
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    fake_now += leds::hold_us;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);
    laboratory::lsm_command("LSM DRIVE WAVE", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK") && stored_lsm_drive == lsm::Drive::wave);

    // HDD coils: refused on ULT faults and bad text, excluded with service mode.
    actuator_inputs[0] = 0x0e; // module 1 M1 (HDD 1 and 2) ULT LOW
    one_iteration(tasks.at("motion"));
    laboratory::hdd_command("HDD PLAY 2 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD FAULT"));
    actuator_inputs[0] = 0x0f;
    one_iteration(tasks.at("motion"));
    for (const char *bad : {"HDD PLAY 256 100000 1000", "HDD PLAY 1 100000 1000 1", "HDD PUSH 10,10", "HDD NOPE",
                            "HDD BEAT 120 1 8888", "HDD BEAT 120 1 888800000000000000000000000000000", "HDD STOP 9"}) {
        laboratory::hdd_command(bad, wide, sizeof(wide));
        assert(!strcmp(wide, "ERR HDD INVALID"));
    }
    laboratory::hdd_command("HDD PUSH 10,12,10,10,10,10,10,10", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && hdd_engine.push_ms[1] == 12);
    laboratory::hdd_command("HDD BEAT 120 64 00008000000000000000000000000000", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && hdd_engine.beat.pattern[1] == 0x8000);
    service_mode::command("SVC ON", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR SVC BUSY"));
    fake_now += hdd::wake_us;
    one_iteration(tasks.at("motion"));
    const actuator::Frame hdd2_led = actuator::Frame::bit(73);
    assert(actuator_latched == (module_bits(0x14) | hdd2_led)); // module 1 M1 EEP and IN3
    fake_now += 12000;
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x10) | hdd2_led)); // awake and coasting, LED held
    // An LSM motor plays beside the beat.
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x10 | 0x10ull << 48) | hdd2_led)); // LSM 1 waking
    fake_now += lsm::wake_us;
    one_iteration(tasks.at("motion"));
    assert(actuator_latched == (module_bits(0x10 | 0x11ull << 48) | hdd2_led | lsm1_led));
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    laboratory::hdd_command("HDD STOPALL", wide, sizeof(wide));
    fake_now += leds::hold_us;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched && !hdd_engine.active());
    laboratory::hdd_command("HDD HIT 1", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK"));
    rails_up = false;
    one_iteration(tasks.at("motion"));
    assert(hdd_engine.drives[0].phase == hdd::Phase::power_lost);
    laboratory::hdd_command("HDD HIT 1", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD BUS"));
    // Coil direction: stored before it takes effect, also without a live bus,
    // and refused while any instrument is active.
    laboratory::hdd_command("HDD DIR 2 REV", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && stored_reversed == 0x82 && hdd_engine.reversed == 0x82);
    laboratory::hdd_command("HDD DIR 8 FWD", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && stored_reversed == 0x02 && hdd_engine.reversed == 0x02);
    for (const char *bad : {"HDD DIR 9 REV", "HDD DIR 0 REV", "HDD DIR 1 REVX", "HDD DIR 1 UP", "HDD DIR 1"}) {
        laboratory::hdd_command(bad, wide, sizeof(wide));
        assert(!strcmp(wide, "ERR HDD INVALID"));
    }
    storage_fails = true;
    laboratory::hdd_command("HDD DIR 1 REV", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD STORAGE") && hdd_engine.reversed == 0x02);
    laboratory::hdd_command("HDD ARM 1 FREE", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD STORAGE") && hdd_engine.free == 0x40);
    storage_fails = false;
    // Rubber or free arm: stored the same way; a free drive refuses hits.
    laboratory::hdd_command("HDD ARM 4 FREE", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && stored_free == 0x48 && hdd_engine.free == 0x48);
    laboratory::hdd_command("HDD ARM 7 RUBBER", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && stored_free == 0x08 && hdd_engine.free == 0x08);
    for (const char *bad : {"HDD ARM 9 FREE", "HDD ARM 1 FREEX", "HDD ARM 1 LOOSE", "HDD ARM 1"}) {
        laboratory::hdd_command(bad, wide, sizeof(wide));
        assert(!strcmp(wide, "ERR HDD INVALID"));
    }
    laboratory::hdd_command("HDD TONE 400,5000,1000,1000,1000,1000,1000,1000", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK") && hdd_engine.tone_us[0] == 400 && hdd_engine.tone_us[1] == 5000);
    for (const char *bad : {"HDD TONE 399,1000,1000,1000,1000,1000,1000,1000",
                            "HDD TONE 5001,1000,1000,1000,1000,1000,1000,1000", "HDD TONE 1000,1000"}) {
        laboratory::hdd_command(bad, wide, sizeof(wide));
        assert(!strcmp(wide, "ERR HDD INVALID") && hdd_engine.tone_us[0] == 400);
    }
    rails_up = true;
    one_iteration(tasks.at("motion"));
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    laboratory::hdd_command("HDD DIR 1 REV", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD ACTIVE") && stored_reversed == 0x02);
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    hdd_engine.reversed = 0xff;
    // Worst-case HDD INFO stays within the 512-byte FFF1 reply.
    for (int i = 0; i < hdd::count; ++i) {
        auto &d = hdd_engine.drives[i];
        d.phase = hdd::Phase::power_lost;
        d.rate = 493883;
        d.duration = d.elapsed = 60000;
        hdd_engine.push_ms[i] = 2000;
    }
    hdd_engine.free = 0xff;
    hdd_engine.beat.bpm = 999;
    hdd_engine.beat.bars = 999;
    hdd_engine.beat.step = 15984;
    laboratory::hdd_command("HDD INFO", wide, sizeof(wide));
    assert(strlen(wide) < 500 && !strcmp(wide + strlen(wide) - 2, "}}"));
    assert(strstr(wide, "\"reversed\":255,\"free\":255,"));
    hdd_engine = hdd::Engine{};
    rails_up = true;
    one_iteration(tasks.at("motion"));
    assert(!actuator_latched);

    // The ATX instruments lock covers LSM and HDD as well as FDD, and ends only
    // when every instrument is idle.
    const auto run_until_idle = [] {
        for (int pass = 0; pass < 200 && (lsm_engine.active() || hdd_engine.active() || fdd_engine.busy()); ++pass) {
            fake_now += 10000;
            one_iteration(tasks.at("motion"));
        }
        one_iteration(tasks.at("motion"));
        assert(!lsm_engine.active() && !hdd_engine.active() && !fdd_engine.busy());
    };
    using instruments::Mode;
    assert(!instruments_claimed && instruments::owner() == Mode::idle);
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK") && instruments_claimed && instruments::owner() == Mode::laboratory);
    laboratory::hdd_command("HDD HIT 1", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK"));
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    one_iteration(tasks.at("motion"));
    assert(hdd_engine.active() && instruments_claimed); // the HDD hit still holds it
    run_until_idle();
    assert(!instruments_claimed && instruments::owner() == Mode::idle);
    // Maintenance preparation holds ATX: LSM and HDD starts are refused like LAB BEGIN.
    maintenance = true;
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM BUSY"));
    laboratory::hdd_command("HDD HIT 1", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD BUS"));
    laboratory::command("LAB BEGIN 13 1", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LAB BUSY OR INVALID"));
    assert(!instruments_claimed && instruments::owner() == Mode::idle && !lsm_engine.active());
    maintenance = false;
    // Service owns the instruments: Laboratory starts are refused, stops are not.
    service_mode::command("SVC ON", wide, sizeof(wide));
    assert(!strcmp(wide, "SVC OK") && instruments::owner() == Mode::service);
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM BUSY"));
    laboratory::hdd_command("HDD HIT 1", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR HDD BUS"));
    laboratory::lsm_command("LSM STOPALL", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK"));
    laboratory::hdd_command("HDD STOP 1", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK"));
    laboratory::command("LAB STOPALL", wide, sizeof(wide));
    assert(!strcmp(wide, "LAB OK") && instruments::owner() == Mode::service);
    service_mode::command("SVC OFF", wide, sizeof(wide));
    assert(instruments::owner() == Mode::idle);
    one_iteration(tasks.at("motion"));
    // Panel STOP: one call stops every instrument; an HDD tone lands softly.
    laboratory::lsm_command("LSM PLAY 1 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "LSM OK"));
    laboratory::hdd_command("HDD PLAY 2 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "HDD OK"));
    instruments::stop_all();
    assert(!lsm_engine.active() && hdd_engine.drives[1].phase != hdd::Phase::playing);
    run_until_idle();
    assert(!instruments_claimed && instruments::owner() == Mode::idle && !actuator_latched);

    // Music player: a song owns the instruments as Mode::player and holds the ATX
    // lock through its rests; the Laboratory waits; the song ends by itself.
    song::Note song_notes[2];
    song_notes[0].instrument = song::Instrument::lsm;
    song_notes[0].device = 1;
    song_notes[0].length_ms = 50;
    song_notes[0].value = 100000;
    song_notes[1] = song_notes[0];
    song_notes[1].start_ms = 150; // 100 ms of silence in between
    assert(instruments::song_play() == instruments::Result::invalid); // nothing loaded
    assert(instruments::song_load(song_notes, 2) == song::Problem::none);
    assert(instruments::song_play() == instruments::Result::ok);
    assert(instruments_claimed && instruments::owner() == Mode::player);
    laboratory::lsm_command("LSM PLAY 2 100000 1000", wide, sizeof(wide));
    assert(!strcmp(wide, "ERR LSM BUSY"));
    assert(instruments::song_load(song_notes, 2) == song::Problem::busy);
    assert(!instruments::song_unload()); // the playing song keeps its notes
    one_iteration(tasks.at("motion"));
    assert(lsm_engine.motors[0].phase == lsm::Phase::playing);
    fake_now += 100000; // inside the rest: nothing sounds, the song still owns
    one_iteration(tasks.at("motion"));
    assert(!lsm_engine.active() && instruments_claimed && instruments::owner() == Mode::player);
    assert(instruments::song_status().state == song::State::playing);
    for (int pass = 0; pass < 50 && instruments::song_status().state == song::State::playing; ++pass) {
        fake_now += 10000;
        one_iteration(tasks.at("motion"));
    }
    one_iteration(tasks.at("motion"));
    const auto status = instruments::song_status();
    assert(status.state == song::State::done && status.started == 2 && status.refused == 0);
    assert(!instruments_claimed && instruments::owner() == Mode::idle);
    // Panel STOP ends a song too.
    assert(instruments::song_play() == instruments::Result::ok);
    instruments::stop_all();
    assert(instruments::song_status().state == song::State::done);
    run_until_idle();
    assert(!instruments_claimed && instruments::owner() == Mode::idle);
    // A finished song gives its notes up, so a new upload may reuse their memory.
    assert(instruments::song_unload() && instruments::song_status().state == song::State::empty);
    assert(instruments::song_play() == instruments::Result::invalid);
    // A motor LED stays lit for leds::hold_us after its coil; the cadence checks below
    // need a quiet actuator bus.
    for (int pass = 0; pass < 100 && actuator_latched; ++pass) {
        fake_now += 50000;
        one_iteration(tasks.at("motion"));
    }
    assert(!actuator_latched);

    // Every 1-300 Hz request and every equal-tempered note C1-D4 keeps equal
    // STEP intervals: no alternation between the two neighbouring 100 us values.
    std::vector<uint32_t> rates;
    for (uint32_t hz = 1; hz <= 300; ++hz)
        rates.push_back(hz * 1000);
    for (int note = 24; note <= 62; ++note)
        rates.push_back(uint32_t(std::lround(440000.0 * std::pow(2.0, (note - 69) / 12.0))));
    for (uint32_t rate : rates) {
        const auto edges = cadence(rate, rate < 5000 ? 6 : 40);
        const int64_t period = 1000000000LL / rate;
        for (size_t i = 1; i < edges.size(); ++i)
            assert(edges[i] - edges[i - 1] == period);
    }
}
