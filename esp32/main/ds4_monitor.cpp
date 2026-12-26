// ESP-IDF 5.5 + Bluepad32. Original ESP32 only (DS4 uses Bluetooth Classic).
#include <cstdio>
#include <cstdlib>

extern "C" {
#include <btstack_port_esp32.h>
#include <btstack_run_loop.h>
#include <uni.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
}
#include "ds4_reports.hpp"

namespace {
constexpr unsigned kRefreshMs = 50;  // 20 Hz maximum, like the Python monitor.
constexpr float kDeadzone = 0.05f;
constexpr bool kAnsiDisplay = false;  // Enable for an ANSI-capable terminal.
// Set true for ONE flash/boot to reset pairing, then restore false.
constexpr bool kForgetBondsOnBoot = false;

struct Snapshot {
    bool connected{}, has_report{};
    ds4::State state{};
};
QueueHandle_t snapshots;
uni_hid_device_t* controller;
report_parse_input_report_fn_t original_parser;
Snapshot latest;

void observe_report(uni_hid_device_t* d, const uint8_t* report, uint16_t size) {
    // Preserve Bluepad32's parser and initialization behavior.
    if (original_parser)
        original_parser(d, report, size);
    if (d == controller && ds4::parse_report(report, size, latest.state)) {
        latest.has_report = true;
        xQueueOverwrite(snapshots, &latest);
    }
}

void init(int, const char**) {}
void connected(uni_hid_device_t*) {}
void oob_event(uni_platform_oob_event_t, void*) {}

void initialized() {
    if (kForgetBondsOnBoot)
        uni_bt_del_keys_unsafe();
    uni_bt_start_scanning_and_autoconnect_unsafe();
    uni_bt_allow_incoming_connections(true);
}

uni_error_t ready(uni_hid_device_t* d) {
    if (d->parent || controller || d->vendor_id != 0x054c ||
        (d->product_id != 0x05c4 && d->product_id != 0x09cc) ||
        !d->report_parser.parse_input_report)
        return UNI_ERROR_IGNORE_DEVICE;
    controller = d;
    latest = {};
    latest.connected = true;
    original_parser = d->report_parser.parse_input_report;
    d->report_parser.parse_input_report = observe_report;
    xQueueOverwrite(snapshots, &latest);
    return UNI_ERROR_SUCCESS;
}

void disconnected(uni_hid_device_t* d) {
    if (d != controller)
        return;
    // The device is about to be destroyed; do not retain any state or pointer.
    controller = nullptr;
    original_parser = nullptr;
    latest = {};
    xQueueOverwrite(snapshots, &latest);
}

void display(const Snapshot& snapshot) {
    if (kAnsiDisplay)
        std::printf("\033[H\033[2J");
    if (!snapshot.connected) {
        std::puts("Waiting for DS4. Hold SHARE + PS to pair; press PS to reconnect.");
        return;
    }
    if (!snapshot.has_report) {
        std::puts("DS4 connected; waiting for input reports...");
        return;
    }
    const auto& s = snapshot.state;
    std::printf("\nConnected: Sony DUALSHOCK 4 | Bluetooth/%s report\n",
                s.extended ? "full" : "basic");
    struct Button { const char* name; unsigned byte, mask; };
    constexpr Button buttons[] = {
        {"Square", 0, 0x10}, {"Cross", 0, 0x20}, {"Circle", 0, 0x40},
        {"Triangle", 0, 0x80}, {"L1", 1, 1}, {"R1", 1, 2},
        {"L2", 1, 4}, {"R2", 1, 8}, {"Share", 1, 0x10},
        {"Options", 1, 0x20}, {"L3", 1, 0x40}, {"R3", 1, 0x80},
        {"PS", 2, 1}, {"Touchpad click", 2, 2},
    };
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        const auto& b = buttons[i];
        std::printf("%s: %s%s", b.name, s.buttons[b.byte] & b.mask ? "DOWN" : "--",
                    i % 4 == 3 || i == 13 ? "\n" : "  ");
    }
    constexpr const char* directions[] = {
        "Up", "Up+Right", "Right", "Down+Right", "Down", "Down+Left", "Left", "Up+Left"};
    std::printf("D-pad: %s\n", s.hat < 8 ? directions[s.hat] : "center");
    for (int i = 0; i < 2; ++i)
        std::printf("%s stick: X %+.3f Y %+.3f (up is negative)\n",
                    i ? "Right" : "Left",
                    ds4::normalize_axis(s.sticks[i * 2], kDeadzone),
                    ds4::normalize_axis(s.sticks[i * 2 + 1], kDeadzone));
    std::printf("L2: %.1f%%  R2: %.1f%%\nRaw sticks: %u %u %u %u | triggers: %u %u\n",
                s.triggers[0] * 100.0 / 255, s.triggers[1] * 100.0 / 255,
                s.sticks[0], s.sticks[1], s.sticks[2], s.sticks[3],
                s.triggers[0], s.triggers[1]);
    if (!s.extended) {
        std::puts("Battery / motion / touch unavailable in basic report mode. Reconnect.");
        return;
    }
    const int percent = ds4::battery_percent(s.battery);
    if (percent < 0)
        std::printf("Battery: unknown");
    else
        std::printf("Battery: ~%d%%", percent);
    std::printf(" | %s | USB power: %s\n", ds4::battery_status(s.battery),
                s.battery & 16 ? "connected" : "disconnected");
    std::printf("Gyroscope XYZ: %+.3f %+.3f %+.3f deg/s | raw: %d %d %d\n",
                s.gyro[0] / 16.0, s.gyro[1] / 16.0, s.gyro[2] / 16.0,
                s.gyro[0], s.gyro[1], s.gyro[2]);
    std::printf("Accelerometer XYZ: %+.3f %+.3f %+.3f g | raw: %d %d %d\n",
                s.accel[0] / 8192.0, s.accel[1] / 8192.0, s.accel[2] / 8192.0,
                s.accel[0], s.accel[1], s.accel[2]);
    std::puts("Motion uses nominal scaling; uncalibrated.");
    std::puts("Touchpad: 1920 x 942; origin top-left; X right, Y down");
    if (!s.touches_known)
        std::puts("  Waiting for the first touch frame.");
    else
        for (int i = 0; i < 2; ++i) {
            const auto& t = s.touches[i];
            if (t.active)
                std::printf("  Finger %d: DOWN | ID %u | X %u Y %u\n",
                            i + 1, t.id, t.x, t.y);
            else
                std::printf("  Finger %d: --\n", i + 1);
        }
}

void output_task(void*) {
    Snapshot snapshot{};
    display(snapshot);
    for (;;) {
        if (xQueueReceive(snapshots, &snapshot, portMAX_DELAY) == pdTRUE) {
            display(snapshot);
            std::fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(kRefreshMs));
        }
    }
}
}  // namespace

extern "C" void app_main() {
    snapshots = xQueueCreate(1, sizeof(Snapshot));
    if (!snapshots || xTaskCreate(output_task, "ds4_serial", 4096, nullptr, 1, nullptr) != pdPASS)
        std::abort();
    static uni_platform platform{};
    platform.name = "ds4_monitor";
    platform.init = init;
    platform.on_init_complete = initialized;
    platform.on_device_connected = connected;
    platform.on_device_ready = ready;
    platform.on_device_disconnected = disconnected;
    platform.on_oob_event = oob_event;
    btstack_init();
    uni_platform_set_custom(&platform);
    uni_init(0, nullptr);
    btstack_run_loop_execute();
}
