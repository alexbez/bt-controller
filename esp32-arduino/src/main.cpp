// Arduino + Bluepad32. Original ESP32 only (DS4 uses Bluetooth Classic).
#include <Arduino.h>
#include <Bluepad32.h>

extern "C" {
#include <btstack_run_loop.h>
#include <uni.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
}
#include "../../esp32/main/ds4_reports.hpp"
#include "tft_monitor.hpp"

#if !defined(CONFIG_IDF_TARGET_ESP32)
#error "DualShock 4 requires Bluetooth Classic: use the original ESP32."
#endif

namespace {
constexpr unsigned kRefreshMs = 50;
constexpr float kDeadzone = 0.05f;
constexpr bool kAnsiDisplay = false;
// Set true for ONE flash/boot to reset pairing, then restore false.
constexpr bool kForgetBondsOnBoot = false;

struct Snapshot {
    bool connected{}, has_report{};
    ds4::State state{};
};
QueueHandle_t snapshots;
uni_hid_device_t* controller;
report_parse_input_report_fn_t original_parser;
uni_error_t (*original_ready)(uni_hid_device_t*);
void (*original_disconnected)(uni_hid_device_t*);
Snapshot latest;
TftMonitor screen;
btstack_context_callback_registration_t install_callback{};

// These functions and all device/parser pointers run only on the BTstack task.
void observe_report(uni_hid_device_t* d, const uint8_t* report, uint16_t size) {
    if (original_parser)
        original_parser(d, report, size);
    if (d == controller && ds4::parse_report(report, size, latest.state)) {
        latest.has_report = true;
        xQueueOverwrite(snapshots, &latest);
    }
}

bool supported(uni_hid_device_t* d) {
    return d && !d->parent && d->vendor_id == 0x054c &&
           (d->product_id == 0x05c4 || d->product_id == 0x09cc) &&
           d->report_parser.parse_input_report;
}

void attach(uni_hid_device_t* d) {
    controller = d;
    latest = {};
    latest.connected = true;
    original_parser = d->report_parser.parse_input_report;
    d->report_parser.parse_input_report = observe_report;
    xQueueOverwrite(snapshots, &latest);
}

uni_error_t ready(uni_hid_device_t* d) {
    if (controller || !supported(d))
        return UNI_ERROR_IGNORE_DEVICE;
    // Keep the bundled Arduino platform's controller bookkeeping intact.
    const auto result = original_ready(d);
    if (result == UNI_ERROR_SUCCESS)
        attach(d);
    return result;
}

void disconnected(uni_hid_device_t* d) {
    if (d == controller) {
        controller = nullptr;
        original_parser = nullptr;
        latest = {};
        xQueueOverwrite(snapshots, &latest);
    }
    if (original_disconnected)
        original_disconnected(d);
}

void install_observer(void*) {
    auto* platform = uni_get_platform();
    // This project pins a core with the Arduino platform and these callbacks.
    configASSERT(platform && platform->on_device_ready);
    original_ready = platform->on_device_ready;
    original_disconnected = platform->on_device_disconnected;
    platform->on_device_ready = ready;
    platform->on_device_disconnected = disconnected;
    // Use the BT thread, rather than modifying device state from setup()/loop().
    uni_virtual_device_set_enabled(false);
    if (kForgetBondsOnBoot)
        uni_bt_del_keys_unsafe();
    // The bundled core starts Bluetooth before setup(). Handle a controller
    // that became ready before this callback without registering it twice.
    for (int i = 0; i < CONFIG_BLUEPAD32_MAX_DEVICES; ++i) {
        auto* d = uni_hid_device_get_instance_for_idx(i);
        if (supported(d) && d->conn.state == UNI_BT_CONN_STATE_DEVICE_READY) {
            attach(d);
            break;
        }
    }
    uni_bt_enable_new_connections_unsafe(true);
}

void display(const Snapshot& snapshot) {
    if (kAnsiDisplay)
        Serial.print("\033[H\033[2J");
    if (!snapshot.connected) {
        Serial.println("Waiting for DS4. Hold SHARE + PS to pair; press PS to reconnect.");
        return;
    }
    if (!snapshot.has_report) {
        Serial.println("DS4 connected; waiting for input reports...");
        return;
    }
    const auto& s = snapshot.state;
    Serial.printf("\nConnected: Sony DUALSHOCK 4 | Bluetooth/%s report\n",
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
        Serial.printf("%s: %s%s", b.name, s.buttons[b.byte] & b.mask ? "DOWN" : "--",
                      i % 4 == 3 || i == 13 ? "\n" : "  ");
    }
    constexpr const char* directions[] = {
        "Up", "Up+Right", "Right", "Down+Right", "Down", "Down+Left", "Left", "Up+Left"};
    Serial.printf("D-pad: %s\n", s.hat < 8 ? directions[s.hat] : "center");
    for (int i = 0; i < 2; ++i)
        Serial.printf("%s stick: X %+.3f Y %+.3f (up is negative)\n",
                      i ? "Right" : "Left",
                      ds4::normalize_axis(s.sticks[i * 2], kDeadzone),
                      ds4::normalize_axis(s.sticks[i * 2 + 1], kDeadzone));
    Serial.printf("L2: %.1f%%  R2: %.1f%%\nRaw sticks: %u %u %u %u | triggers: %u %u\n",
                  s.triggers[0] * 100.0 / 255, s.triggers[1] * 100.0 / 255,
                  s.sticks[0], s.sticks[1], s.sticks[2], s.sticks[3],
                  s.triggers[0], s.triggers[1]);
    if (!s.extended) {
        Serial.println("Battery / motion / touch unavailable in basic report mode. Reconnect.");
        return;
    }
    const int percent = ds4::battery_percent(s.battery);
    if (percent < 0)
        Serial.print("Battery: unknown");
    else
        Serial.printf("Battery: ~%d%%", percent);
    Serial.printf(" | %s | USB power: %s\n", ds4::battery_status(s.battery),
                  s.battery & 16 ? "connected" : "disconnected");
    Serial.printf("Gyroscope XYZ: %+.3f %+.3f %+.3f deg/s | raw: %d %d %d\n",
                  s.gyro[0] / 16.0, s.gyro[1] / 16.0, s.gyro[2] / 16.0,
                  s.gyro[0], s.gyro[1], s.gyro[2]);
    Serial.printf("Accelerometer XYZ: %+.3f %+.3f %+.3f g | raw: %d %d %d\n",
                  s.accel[0] / 8192.0, s.accel[1] / 8192.0, s.accel[2] / 8192.0,
                  s.accel[0], s.accel[1], s.accel[2]);
    Serial.println("Motion uses nominal scaling; uncalibrated.");
    Serial.println("Touchpad: 1920 x 942; origin top-left; X right, Y down");
    if (!s.touches_known)
        Serial.println("  Waiting for the first touch frame.");
    else
        for (int i = 0; i < 2; ++i) {
            const auto& t = s.touches[i];
            if (t.active)
                Serial.printf("  Finger %d: DOWN | ID %u | X %u Y %u\n",
                              i + 1, t.id, t.x, t.y);
            else
                Serial.printf("  Finger %d: --\n", i + 1);
        }
}
}  // namespace

void setup() {
    Serial.begin(921600);
    screen.begin();
    snapshots = xQueueCreate(1, sizeof(Snapshot));
    if (!snapshots) {
        Serial.println("Cannot allocate DS4 snapshot queue.");
        abort();
    }
    BP32.setup([](ControllerPtr) {}, [](ControllerPtr) {});
    display(Snapshot{});
    screen.render(false, false, ds4::State{}, kDeadzone);
    // The core owns Bluetooth startup. Never call btstack_init()/uni_init()
    // again from Arduino setup(), or run the Bluetooth loop on this task.
    install_callback.callback = install_observer;
    btstack_run_loop_execute_on_main_thread(&install_callback);
}

void loop() {
    BP32.update();
    // Keep the last snapshot so pages can change even without a new report.
    static Snapshot snapshot{};
    const bool page_changed = screen.poll_buttons();
    if (xQueueReceive(snapshots, &snapshot, 0) == pdTRUE) {
        display(snapshot);
        screen.render(snapshot.connected, snapshot.has_report, snapshot.state, kDeadzone);
        delay(kRefreshMs);
    } else {
        if (page_changed)
            screen.render(snapshot.connected, snapshot.has_report, snapshot.state, kDeadzone);
        delay(1);
    }
}
