#include "led_boards.h"

namespace leds {
namespace {
bool driving(const actuator::Frame &frame, int slot, int side) {
    const int in = actuator::bit(slot, side * 2);
    return frame.test(in) != frame.test(in + 1);
}
bool lsm_driving(const actuator::Frame &frame, int index) {
    const int slot = actuator::lsm_slot[index];
    return driving(frame, slot, 0) || driving(frame, slot, 1);
}
} // namespace

void Boards::start_test(int64_t now, Mode test_mode) {
    test = true;
    mode = test_mode;
    test_started = now;
    held = -1;
}
void Boards::hold(uint16_t bits) {
    test = true;
    mode = fixed;
    held = bits & all;
}
void Boards::reset() {
    test = false;
    mode = off;
    held = -1;
    for (auto &until : lit_until)
        until = 0;
}
uint16_t Boards::update(const actuator::Frame &module_frame, int64_t now) {
    if (test && held >= 0)
        return uint16_t(held);
    if (test && mode == all_on)
        return all;
    if (test && mode == blink)
        return (now - test_started) / blink_us % 2 ? 0 : all;
    if (test)
        return uint16_t(1u << ((now - test_started) / test_step_us % count));
    uint16_t lit = 0;
    for (int i = 0; i < count; ++i) {
        if (i < hdd_count ? driving(module_frame, actuator::hdd_slot[i], i % 2)
                          : lsm_driving(module_frame, i - hdd_count))
            lit_until[i] = now + hold_us;
        if (now < lit_until[i])
            lit |= uint16_t(1u << i);
    }
    return lit;
}
actuator::Frame with_leds(actuator::Frame module_frame, uint16_t lit) {
    for (int i = 0; i < bits; ++i)
        if (lit >> i & 1)
            module_frame |= actuator::Frame::bit(actuator::module_frame_bits + i);
    return module_frame;
}
} // namespace leds
