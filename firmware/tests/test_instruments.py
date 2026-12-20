"""Run the production motion task with a fake clock, GPIO and FreeRTOS, offline."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class InstrumentsTest(unittest.TestCase):
    def test_layers_bus_pulse_and_slow_telemetry(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-instruments-") as directory:
            root = Path(directory)
            headers = {
                "esp_err.h": """#pragma once
#include <cassert>
using esp_err_t = int;
constexpr int ESP_OK=0, ESP_ERR_NO_MEM=1;
#define ESP_ERROR_CHECK(value) assert((value)==ESP_OK)
""",
                "esp_timer.h": """#pragma once
#include <cstdint>
inline int64_t fake_now=300000;
inline int64_t esp_timer_get_time() { return fake_now; }
struct esp_timer_create_args_t { void (*callback)(void*); const char* name; };
using esp_timer_handle_t = int;
inline int esp_timer_create(const esp_timer_create_args_t*, esp_timer_handle_t*) { return 0; }
inline int esp_timer_start_periodic(esp_timer_handle_t, int) { return 0; }
""",
                "esp_rom_sys.h": """#pragma once
#include "esp_timer.h"
inline void esp_rom_delay_us(unsigned us) { fake_now+=us; }
""",
                "esp_random.h": "#pragma once\ninline unsigned esp_random() { return 123; }\n",
                "freertos/FreeRTOS.h": """#pragma once
using BaseType_t=int;
constexpr int pdFALSE=0, pdTRUE=1, pdPASS=1, portMAX_DELAY=-1;
""",
                "freertos/task.h": """#pragma once
#include <string>
#include <map>
using TaskHandle_t = void*;
inline std::map<std::string, void (*)(void*)> tasks;
inline std::map<std::string, int> task_cores;
inline unsigned wakes=0;
struct EndIteration {};
inline int ulTaskNotifyTake(int,int) { if(wakes++) throw EndIteration{}; return 1; }
inline void xTaskNotifyGive(TaskHandle_t) {}
inline TaskHandle_t xTaskGetCurrentTaskHandle() { return reinterpret_cast<void*>(1); }
inline void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t* wake) { *wake=pdTRUE; }
inline int xTaskCreate(void (*f)(void*), const char* name, int, void*, int, TaskHandle_t* handle) {
    tasks[name]=f; *handle=reinterpret_cast<void*>(tasks.size()); return pdPASS;
}
inline int xTaskCreatePinnedToCore(void (*f)(void*), const char* name, int stack, void* arg, int priority,
                                 TaskHandle_t* handle, int core) {
    task_cores[name]=core;
    return xTaskCreate(f,name,stack,arg,priority,handle);
}
inline void vTaskDelete(TaskHandle_t) {}
""",
                "freertos/semphr.h": """#pragma once
using SemaphoreHandle_t = int;
// Recursive mutex: `locked` counts nested takes.
inline int locked=0;
inline int xSemaphoreCreateRecursiveMutex() { return 1; }
inline void xSemaphoreTakeRecursive(int,int) { ++locked; }
inline void xSemaphoreGiveRecursive(int) { assert(locked>0); --locked; }
""",
                "driver/gptimer.h": """#pragma once
using gptimer_handle_t=int;
struct gptimer_alarm_event_data_t {};
constexpr int GPTIMER_CLK_SRC_DEFAULT=0, GPTIMER_COUNT_UP=0;
struct gptimer_config_t { int clk_src, direction, resolution_hz; };
struct gptimer_event_callbacks_t { bool (*on_alarm)(gptimer_handle_t,const gptimer_alarm_event_data_t*,void*); };
struct gptimer_alarm_config_t { unsigned alarm_count=0; struct { bool auto_reload_on_alarm=false; } flags; };
inline int gptimer_new_timer(const gptimer_config_t* c,gptimer_handle_t* h) { assert(c->resolution_hz==1000000); *h=1; return 0; }
inline int gptimer_register_event_callbacks(int,const gptimer_event_callbacks_t* c,void* ctx) { assert(c->on_alarm(1,nullptr,ctx)); return 0; }
inline int gptimer_set_alarm_action(int,const gptimer_alarm_config_t* a) { assert(a->alarm_count==100 && a->flags.auto_reload_on_alarm); return 0; }
inline int gptimer_enable(int) { return 0; }
inline int gptimer_start(int) { return 0; }
""",
                "driver/gpio.h": """#pragma once
#include "esp_timer.h"
#include "actuator_map.h"
#include <vector>
using gpio_num_t = int;
constexpr int GPIO_NUM_23=23, GPIO_NUM_18=18, GPIO_NUM_22=22, GPIO_NUM_21=21,
    GPIO_NUM_17=17, GPIO_NUM_16=16, GPIO_NUM_33=33, GPIO_NUM_32=32, GPIO_NUM_34=34, GPIO_NUM_35=35;
constexpr int GPIO_MODE_INPUT=1, GPIO_MODE_OUTPUT=2;
struct gpio_config_t { uint64_t pin_bit_mask; int mode; };
struct GpioEvent { int pin, level; int64_t at; };
inline std::vector<GpioEvent> gpio_events;
inline int levels[40]={};
inline fdd::Frame shifted, latched;
// Every actuator register set: the state before the first clear.
inline actuator::Frame actuator_ones() { actuator::Frame f; f.word[0]=f.word[1]=~0ULL; return f; }
inline actuator::Frame actuator_shifted=actuator_ones(), actuator_latched=actuator_ones();
// One CLK edge moves every FDD bit one stage further; the newest bit is bit 0.
inline void shift_in(fdd::Frame& frame, int level) {
    for (int bit=fdd::frame_bits-1; bit>0; --bit) {
        const fdd::Frame one=fdd::Frame::bit(bit);
        frame = frame.test(bit-1) ? (frame | one) : (frame & ~one);
    }
    frame = level ? (frame | fdd::Frame::bit(0)) : (frame & ~fdd::Frame::bit(0));
}
// Three FDD and three actuator 165s: module 1 QH is read first; past the end
// the OUT pull-up reads HIGH. Actuator D4-D7 are tied to GND.
inline uint8_t module_inputs[3]={255,255,255};
inline uint8_t actuator_inputs[3]={0x0f,0x0f,0x0f};
inline unsigned clock_edges=0;
inline int input_index=0;
inline int gpio_set_level(int pin, int value) {
    gpio_events.push_back({pin,value,fake_now});
    if(pin==18 && value && !levels[pin]) {
        shift_in(shifted, levels[23]);
        actuator_shifted.word[1]=(actuator_shifted.word[1]<<1)|(actuator_shifted.word[0]>>63);
        actuator_shifted.word[0]=(actuator_shifted.word[0]<<1)|uint64_t(levels[17]);
        ++clock_edges;
    }
    if(pin==22 && value && !levels[pin]) latched=shifted;
    if(pin==16 && value && !levels[pin]) actuator_latched=actuator_shifted;
    if(pin==33 && !value) input_index=0;
    if(pin==32 && value && !levels[pin]) ++input_index;
    levels[pin]=value; return 0;
}
inline int gpio_get_level(int pin) {
    const int module=input_index/8;
    const uint8_t* inputs = pin==35 ? actuator_inputs : module_inputs;
    return module >= 3 ? 1 : (inputs[module] >> (7-input_index%8))&1;
}
inline int gpio_config(const gpio_config_t*) { return 0; }
inline int gpio_set_direction(int,int) { return 0; }
""",
            }
            for name, text in headers.items():
                target = root / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(text)
            binary = root / "instruments-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(root), "-I", str(ROOT / "include"), "-I", str(ROOT / "src"),
                            str(ROOT / "tests/instruments_test.cpp"), str(ROOT / "src/fdd_engine.cpp"), str(ROOT / "src/service_bench.cpp"),
                            str(ROOT / "src/lsm_engine.cpp"), str(ROOT / "src/hdd_engine.cpp"), str(ROOT / "src/song_sequencer.cpp"), str(ROOT / "src/led_boards.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
