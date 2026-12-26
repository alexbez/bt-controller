#include "mock_platform.hpp"
#include "../src/main.cpp"

namespace {
int ready_calls{}, disconnect_calls{}, parser_calls{};
uni_error_t ready_result = UNI_ERROR_SUCCESS;

uni_error_t core_ready(uni_hid_device_t*) {
    assert(on_bt_thread);
    ++ready_calls;
    return ready_result;
}

void core_disconnect(uni_hid_device_t*) {
    assert(on_bt_thread);
    ++disconnect_calls;
}

void core_parse(uni_hid_device_t*, const uint8_t*, uint16_t) {
    assert(on_bt_thread);
    ++parser_calls;
}

uni_hid_device_t make_device(uint16_t product = 0x05c4) {
    uni_hid_device_t device{};
    device.vendor_id = 0x054c;
    device.product_id = product;
    device.report_parser.parse_input_report = core_parse;
    return device;
}

void set_button(unsigned pin, int level, uint32_t elapsed = 0) {
    (pin == 0 ? gpio0 : gpio35) = level;
    mock_millis += elapsed;
    loop();
}

void press_button(unsigned pin) {
    set_button(pin, LOW);
    set_button(pin, LOW, 30);
    set_button(pin, HIGH);
    set_button(pin, HIGH, 30);
}
}  // namespace

int main() {
    mock_platform = {core_ready, core_disconnect};
    setup();
    assert(Serial.baud == 921600);
    assert(Serial.output.find("Waiting for DS4") != std::string::npos);
    assert(screen_output.find("Waiting for DS4") != std::string::npos);
    assert(backlight == HIGH && gpio35_mode == INPUT);
    assert(mock_platform.on_device_ready == core_ready);
    assert(pending_callback);
    on_bt_thread = true;
    pending_callback->callback(pending_callback->context);
    assert(!virtual_enabled && scanning && !keys_deleted);

    auto ds4 = make_device();
    auto other = make_device(0x1234);
    assert(mock_platform.on_device_ready(&other) == UNI_ERROR_IGNORE_DEVICE);
    other = make_device();
    other.parent = &ds4;
    assert(mock_platform.on_device_ready(&other) == UNI_ERROR_IGNORE_DEVICE);
    assert(ready_calls == 0);
    ready_result = UNI_ERROR_NO_SLOTS;
    assert(mock_platform.on_device_ready(&ds4) == UNI_ERROR_NO_SLOTS);
    assert(!controller && ds4.report_parser.parse_input_report == core_parse);
    ready_result = UNI_ERROR_SUCCESS;
    assert(mock_platform.on_device_ready(&ds4) == UNI_ERROR_SUCCESS);
    assert(controller == &ds4 && latest.connected && !latest.has_report);
    other = make_device(0x09cc);
    assert(mock_platform.on_device_ready(&other) == UNI_ERROR_IGNORE_DEVICE);
    assert(ready_calls == 2);

    uint8_t report[78]{};
    report[0] = 0x11;
    report[1] = 0x80;
    report[3] = 255;
    report[7] = 0x28;  // Cross + centered D-pad.
    report[32] = 0x1b;  // Full battery, USB power.
    report[35] = 1;  // One touch frame.
    report[37] = 7;  // Active first finger, tracking ID 7.
    report[38] = 123;
    report[41] = 0x80;  // Second finger released.
    ds4.report_parser.parse_input_report(&ds4, report, sizeof(report));
    assert(parser_calls == 1 && latest.has_report && latest.state.extended);
    assert(latest.state.touches[0].id == 7 && latest.state.touches[0].x == 123);
    // Serial output is not emitted on the Bluetooth task.
    assert(Serial.output.find("Battery:") == std::string::npos);
    report[35] = 0;
    report[3] = 128;
    ds4.report_parser.parse_input_report(&ds4, report, sizeof(report));
    assert(latest.state.touches_known && latest.state.touches[0].id == 7);
    assert(latest.state.sticks[0] == 128);
    // Invalid reports still reach the original parser without replacing state.
    report[1] = 0;
    ds4.report_parser.parse_input_report(&ds4, report, sizeof(report));
    assert(parser_calls == 3 && latest.state.sticks[0] == 128);

    on_bt_thread = false;
    loop();
    assert(BP32.updates == 1 && last_delay == 50);
    assert(Serial.output.find("Battery: ~100% | full | USB power: connected")
           != std::string::npos);
    assert(Serial.output.find("Finger 1: DOWN | ID 7 | X 123 Y 0")
           != std::string::npos);
    assert(!queue_storage.pending);
    assert(screen_output.find("Cross:1") != std::string::npos);
    assert(screen_output.find("Battery: ~100% | USB:on") != std::string::npos);
    const auto serial_before_pages = Serial.output;
    const auto frames_before = screen_frames;
    loop();
    assert(last_delay == 1);
    assert(screen_frames == frames_before);  // No idle redraw.

    // Bounces do not change the page; a held button generates just one press.
    set_button(0, LOW);
    set_button(0, HIGH, 10);
    set_button(0, LOW, 10);
    assert(screen_frames == frames_before);
    set_button(0, LOW, 30);
    assert(screen_output.find("Motion | 2/3") != std::string::npos);
    assert(screen_output.find("Gyro XYZ (deg/s)") != std::string::npos);
    assert(screen_output.find("Charge: full") != std::string::npos);
    const auto held_frames = screen_frames;
    set_button(0, LOW, 500);
    assert(screen_frames == held_frames);
    set_button(0, HIGH);
    set_button(0, HIGH, 30);
    press_button(0);
    assert(screen_output.find("Touch / raw | 3/3") != std::string::npos);
    assert(screen_output.find("F1 DOWN ID:7 X:123 Y:0") != std::string::npos);
    assert(screen_output.find("F2 --") != std::string::npos);
    press_button(0);
    assert(screen_output.find("Controls | 1/3") != std::string::npos);
    press_button(35);  // Previous wraps from page 1 to page 3.
    assert(screen_output.find("Touch / raw | 3/3") != std::string::npos);
    assert(Serial.output == serial_before_pages);  // Screen navigation is independent.

    on_bt_thread = true;
    mock_platform.on_device_disconnected(&other);
    assert(controller == &ds4);
    mock_platform.on_device_disconnected(&ds4);
    assert(!controller && !original_parser && !latest.connected);
    assert(disconnect_calls == 2);
    on_bt_thread = false;
    Serial.output.clear();
    loop();
    assert(Serial.output.find("Waiting for DS4") != std::string::npos);
    assert(screen_output.find("Waiting for DS4") != std::string::npos);
    assert(screen_output.find("F1 DOWN") == std::string::npos);

    on_bt_thread = true;
    assert(mock_platform.on_device_ready(&other) == UNI_ERROR_SUCCESS);
    assert(!latest.has_report && !latest.state.touches_known);
    mock_platform.on_device_disconnected(&other);
    // Recover a connection that became ready before Arduino setup installed
    // the hooks, without calling the core's on_device_ready() a second time.
    mock_platform = {core_ready, core_disconnect};
    auto early = make_device();
    early.conn.state = UNI_BT_CONN_STATE_DEVICE_READY;
    devices[0] = &early;
    const int calls_before = ready_calls;
    install_observer(nullptr);
    assert(controller == &early && ready_calls == calls_before);
    assert(early.report_parser.parse_input_report == observe_report);
    mock_platform.on_device_disconnected(&early);
    on_bt_thread = false;

    // Exercise all page states and extreme values, including layout bounds.
    ds4::State state{};
    screen.render(true, false, state, kDeadzone);
    assert(screen_output.find("Waiting for input reports") != std::string::npos);
    screen.render(true, true, state, kDeadzone);
    assert(screen_output.find("Touch unavailable in basic reports") != std::string::npos);
    press_button(35);  // Motion.
    screen.render(true, true, state, kDeadzone);
    assert(screen_output.find("Motion / charging unavailable") != std::string::npos);
    state.extended = true;
    state.battery = 0xff;
    state.gyro[0] = state.accel[0] = -32768;
    state.gyro[1] = state.accel[1] = 32767;
    state.gyro[2] = state.accel[2] = -32768;
    screen.render(true, true, state, kDeadzone);
    assert(screen_output.find("Battery: unknown") != std::string::npos);
    press_button(0);  // Touch/raw.
    screen.render(true, true, state, kDeadzone);
    assert(screen_output.find("Waiting for first touch frame") != std::string::npos);
    state.touches_known = true;
    for (auto& touch : state.touches) {
        touch.active = true;
        touch.id = 127;
        touch.x = touch.y = 4095;
    }
    screen.render(true, true, state, kDeadzone);
    assert(screen_output.find("F2 DOWN ID:127 X:4095 Y:4095") != std::string::npos);

    // Allocation failure still provides direct TFT output and working Serial.
    sprite_available = false;
    TftMonitor fallback;
    fallback.begin();
    fallback.render(false, false, state, kDeadzone);
    assert(screen_output.find("Waiting for DS4") != std::string::npos);
    assert(Serial.output.find("using direct drawing") != std::string::npos);
    return 0;
}
