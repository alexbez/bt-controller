#include <Arduino.h>
#include <esp_log.h>
#include <ps4Controller.h>
#include <TFT_eSPI.h>
#include <mutex>
#include <string.h>
#include "bluetooth_timing.h"
#include "bluetooth_discovery.h"
#include "config.h"
#include "monitor.hpp"

namespace {
constexpr uint8_t kPreviousPin = 0;
constexpr uint8_t kNextPin = 35;
TFT_eSPI tft;
TFT_eSprite frame(&tft);
std::mutex snapshotMutex;
ps4_t latest{};
monitor::Session session;
monitor::ReconnectTimer reconnectTimer;
monitor::Button previousButton, nextButton;
bool started = false;
bool firstConnectionPending = true;
uint8_t address[6]{};
bool screenReady = false;
unsigned page = 0;
constexpr const char* target = config::kDs4Address;
uint32_t lastDraw = 0;
uint32_t lastSerial = 0;
bool dirty = true;

// Library callbacks execute on the Bluetooth task. Never retain LatestPacket():
// its buffer is freed by the library immediately after the callback returns.
void onReport(ps4_t data, ps4_event_t) {
    data.latestPacket = nullptr;
    std::lock_guard<std::mutex> lock(snapshotMutex);
    latest = data;
    session.report(millis());
}

void onConnect() {
    std::lock_guard<std::mutex> lock(snapshotMutex);
    latest = {};
    session.connect();
}

void help() {
    Serial.println(
        "\nDS4 monitor / original LilyGO T-Display V1.1\n"
        "help                   Show this help\n"
        "Controller address is defined in include/config.h; rebuild to change it.\n"
        "Classic discovery runs before connecting; reset the board to scan again.\n"
        "Unplug controller USB, hold SHARE+PS until flashing.\n"
        "GPIO0: previous page; GPIO35: next page. Release GPIO0 before reset.\n"
        "Pages: buttons, sticks, gyro, accel, touchpad, link.\n"
        "Serial telemetry is sampled at 5 Hz; TFT at 20 Hz.");
    Serial.printf("Configured DS4: %s\n", target);
}

void command(const char* line) {
    if (!strcmp(line, "help")) {
        help();
        return;
    }
    Serial.println("Unknown command. Type help. Change the DS4 address in include/config.h.");
}

void pollSerial() {
    static char line[64];
    static size_t used = 0;
    static bool overflow = false;
    // Bound work per iteration, even if a host continuously sends bytes.
    for (unsigned i = 0; i < 64 && Serial.available(); ++i) {
        const char c = static_cast<char>(Serial.read());
        if (c == '\r' || c == '\n') {
            if (overflow) Serial.println("Command too long; discarded.");
            else if (used) {
                line[used] = '\0';
                command(line);
            }
            used = 0;
            overflow = false;
        } else if (!overflow) {
            if (c == '\0') overflow = true;
            else if (used < sizeof(line) - 1) line[used++] = c;
            else overflow = true;
        }
    }
}

const char* direction(const ps4_button_t& b) {
    if (b.upright) return "Up+Right";
    if (b.downright) return "Down+Right";
    if (b.downleft) return "Down+Left";
    if (b.upleft) return "Up+Left";
    if (b.up) return "Up";
    if (b.right) return "Right";
    if (b.down) return "Down";
    if (b.left) return "Left";
    return "center";
}

void touchLine(unsigned finger, bool down, int x, int y) {
    if (down) frame.printf("F%u: %4d,%3d DOWN\n", finger, x, y);
    else frame.printf("F%u: --\n", finger);
}

void render(const ps4_t& s, const monitor::Session& link, uint32_t now) {
    if (!screenReady) return;
    constexpr const char* titles[] = {"BUTTONS", "STICKS", "GYRO", "ACCEL", "TOUCHPAD", "LINK"};
    static_assert(sizeof(titles) / sizeof(titles[0]) == monitor::kPageCount,
                  "Each display page needs a title");
    frame.fillSprite(TFT_BLACK);
    frame.setTextFont(1);
    frame.setTextSize(2);
    frame.setTextWrap(false, false);
    frame.setTextColor(TFT_CYAN, TFT_BLACK);
    frame.setCursor(0, 0);
    frame.printf("DS4 %s %u/%u\n", titles[page], page + 1, monitor::kPageCount);
    frame.setTextColor(TFT_WHITE, TFT_BLACK);
    // Font 1 at 2x uses 12x16 cells: 20 columns and six body rows.
    frame.setCursor(0, 20);
    if (!started) {
        frame.println("Startup failed");
        frame.println(target);
        frame.println("Check serial:115200");
    } else if (!link.connected) {
        frame.println(bluetooth::discoveryBusy() ? "Scanning Bluetooth" : "Waiting for DS4");
        frame.println(target);
        frame.println("Unplug DS4 USB");
        frame.println("Hold SHARE+PS");
        frame.println("PS: reconnect");
    } else if (!link.hasReport) {
        frame.println("Connected");
        frame.println("Awaiting input...");
    } else if (page == 0) {
        const auto& b = s.button;
        frame.printf("Dpad:%s\n", direction(b));
        frame.printf("SQ:%u X:%u O:%u TRI:%u\n", b.square, b.cross, b.circle, b.triangle);
        frame.printf("L1:%u R1:%u\n", b.l1, b.r1);
        frame.printf("L2:%u R2:%u\n", b.l2, b.r2);
        frame.printf("SH:%u OPT:%u PS:%u\n", b.share, b.options, b.ps);
        frame.printf("L3:%u R3:%u TP:%u\n", b.l3, b.r3, b.touchpad);
    } else if (page == 1) {
        const auto& a = s.analog;
        frame.printf("LX:%+.2f LY:%+.2f\n", monitor::axis(a.stick.lx), monitor::axis(a.stick.ly));
        frame.printf("RX:%+.2f RY:%+.2f\n", monitor::axis(a.stick.rx), monitor::axis(a.stick.ry));
        frame.printf("L2:%3u/255\n", a.button.l2);
        frame.printf("R2:%3u/255\n", a.button.r2);
        frame.println("Up is negative Y");
        frame.println("Deadzone: 5%");
    } else if (page == 2) {
        const auto& g = s.sensor.gyroscope;
        frame.println("deg/s        raw");
        frame.printf("X:%+7.1f %6d\n", g.x / 16.0, g.x);
        frame.printf("Y:%+7.1f %6d\n", g.y / 16.0, g.y);
        frame.printf("Z:%+7.1f %6d\n", g.z / 16.0, g.z);
        frame.println("Nominal scale");
        frame.println("Uncalibrated");
    } else if (page == 3) {
        const auto& a = s.sensor.accelerometer;
        frame.println("g            raw");
        frame.printf("X:%+5.2f %6d\n", a.x / 8192.0, a.x);
        frame.printf("Y:%+5.2f %6d\n", a.y / 8192.0, a.y);
        frame.printf("Z:%+5.2f %6d\n", a.z / 8192.0, a.z);
        frame.println("Nominal scale");
        frame.println("Uncalibrated");
    } else if (page == 4) {
        const auto& t = s.touchpad;
        frame.println("1920 x 942");
        frame.println("X right; Y down");
        touchLine(1, t.finger_1_touching, t.finger_1_x, t.finger_1_y);
        touchLine(2, t.finger_2_touching, t.finger_2_x, t.finger_2_y);
        frame.printf("Touch click:%u\n", s.button.touchpad);
        frame.println("First-frame sample");
    } else {
        const bool cable = s.status.charging;
        const int percent = monitor::batteryPercent(s.status.battery, cable);
        frame.println(target);
        if (percent < 0) frame.println("Battery: unknown");
        else frame.printf("Battery: ~%d%% (%u)\n", percent, s.status.battery);
        frame.printf("%s USB:%s\n", monitor::batteryStatus(s.status.battery, cable), cable ? "yes" : "no");
        frame.printf("Reports: %lu\n", static_cast<unsigned long>(link.sequence));
        frame.printf("Age:%lums\n", static_cast<unsigned long>(now - link.lastReportAt));
        frame.println("Bluetooth Classic");
    }
    frame.setTextColor(TFT_DARKGREY, TFT_BLACK);
    frame.setCursor(0, 119);
    frame.print("GPIO0 <  > GPIO35");
    frame.pushSprite(0, 0);
}

void telemetry(const ps4_t& s, const monitor::Session& link) {
    if (!started) return;
    if (!link.connected) {
        if (bluetooth::discoveryBusy()) {
            Serial.printf("Scanning Bluetooth Classic for DS4 %s; hold SHARE+PS.\n", target);
            return;
        }
        Serial.printf("Waiting for DS4 %s; hold SHARE+PS to pair.\n", target);
        return;
    }
    if (!link.hasReport) {
        Serial.println("Connected; waiting for fresh input.");
        return;
    }
    const auto& b = s.button;
    const auto& a = s.analog;
    Serial.printf(
        "DS4 #%lu | Dpad:%s | Square:%u Cross:%u Circle:%u Triangle:%u "
        "L1:%u R1:%u L2:%u R2:%u Share:%u Options:%u L3:%u R3:%u PS:%u Touch:%u\n",
        static_cast<unsigned long>(link.sequence), direction(b),
        b.square, b.cross, b.circle, b.triangle, b.l1, b.r1, b.l2, b.r2,
        b.share, b.options, b.l3, b.r3, b.ps, b.touchpad);
    Serial.printf("Sticks (up negative): L %+.3f %+.3f R %+.3f %+.3f | "
                  "raw centered: %d %d %d %d | L2:%u R2:%u /255\n",
                  monitor::axis(a.stick.lx), monitor::axis(a.stick.ly),
                  monitor::axis(a.stick.rx), monitor::axis(a.stick.ry),
                  a.stick.lx, a.stick.ly, a.stick.rx, a.stick.ry, a.button.l2, a.button.r2);
    const auto& g = s.sensor.gyroscope;
    const auto& accel = s.sensor.accelerometer;
    Serial.printf("Gyro raw: %d %d %d | Accel raw: %d %d %d (uncalibrated)\n",
                  g.x, g.y, g.z, accel.x, accel.y, accel.z);
    Serial.printf("Gyro deg/s: %+.3f %+.3f %+.3f | Accel g: %+.3f %+.3f %+.3f\n",
                  g.x / 16.0, g.y / 16.0, g.z / 16.0,
                  accel.x / 8192.0, accel.y / 8192.0, accel.z / 8192.0);
    const auto& t = s.touchpad;
    Serial.printf("Touch: 1 %s (%d,%d) 2 %s (%d,%d) | battery: ",
                  t.finger_1_touching ? "DOWN" : "--", t.finger_1_x, t.finger_1_y,
                  t.finger_2_touching ? "DOWN" : "--", t.finger_2_x, t.finger_2_y);
    const int percent = monitor::batteryPercent(s.status.battery, s.status.charging);
    if (percent < 0) Serial.print("unknown");
    else Serial.printf("~%d%%", percent);
    Serial.printf(" (%s) USB:%u\n",
                  monitor::batteryStatus(s.status.battery, s.status.charging),
                  s.status.charging);
}
}  // namespace

void setup() {
    Serial.begin(115200);
    // The precompiled SDK retains its original runtime defaults.
    // Enable the source-built DS4 library's diagnostic tags explicitly.
    esp_log_level_set("ps4_L2CAP", ESP_LOG_DEBUG);
    esp_log_level_set("ps4_SPP", ESP_LOG_DEBUG);
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);
    pinMode(kPreviousPin, INPUT_PULLUP);
    // GPIO35 has no internal pull-up; the board provides the resistor.
    pinMode(kNextPin, INPUT);
    tft.init();
    tft.setRotation(1);
    tft.fillScreen(TFT_BLACK);
    frame.setColorDepth(16);
    screenReady = frame.createSprite(240, 135) != nullptr;
    if (!screenReady) {
        tft.setTextSize(2);
        tft.setTextColor(TFT_RED, TFT_BLACK);
        tft.println("Display failed");
        Serial.println("Display allocation failed; serial monitor remains available.");
    }
    help();
    if (!monitor::parseAddress(target, address)) {
        Serial.println("Invalid DS4 address in include/config.h; correct it and rebuild.");
        return;
    }
    ps4.attachOnConnect(onConnect);
    if (!ps4.begin()) {
        Serial.println("Bluetooth startup failed. Reset the board to retry.");
        return;
    }
    if (!bluetooth::requestPageTimeout(config::kPageTimeoutSlots)) {
        Serial.println("Could not queue Bluetooth page timeout; reset the board to retry.");
        return;
    }
    Serial.printf("Page timeout request queued: %lu ms; reconnect interval: %lu ms.\n",
                  static_cast<unsigned long>(config::kPageTimeoutMs),
                  static_cast<unsigned long>(config::kReconnectIntervalMs));
    // Register after begin(), which installs the library's object callbacks.
    // The C API supplies a value copy; loop() never reads ps4.data directly.
    ps4SetEventCallback(onReport);
    if (!bluetooth::beginDiscovery(address)) {
        Serial.println("Discovery unavailable; controller detection was not verified.");
    }
    started = true;
    reconnectTimer.reset(millis());
}

void loop() {
    pollSerial();
    const uint32_t now = millis();
    if (previousButton.pressed(digitalRead(kPreviousPin) == LOW, now)) {
        page = (page + monitor::kPageCount - 1) % monitor::kPageCount;
        dirty = true;
    }
    if (nextButton.pressed(digitalRead(kNextPin) == LOW, now)) {
        page = (page + 1) % monitor::kPageCount;
        dirty = true;
    }
    // Poll because DS4-32 does not dispatch all disconnects to the callbacks.
    if (started) {
        bluetooth::pollDiscovery();
        // isConnected() also retries every 5 s in DS4-32. Use the side-effect-free
        // C API so that it cannot overlap our longer paging window.
        const bool connected = ps4IsConnected();
        if (!bluetooth::discoveryBusy() && firstConnectionPending && !connected) {
            // Initialize the library's REMOTE address only after discovery ends.
            ps4_l2cap_connect(address);
            reconnectTimer.reset(now);
            firstConnectionPending = false;
        } else if (!bluetooth::discoveryBusy() && !firstConnectionPending &&
                   reconnectTimer.due(connected, now, config::kReconnectIntervalMs)) {
            Serial.printf("Retrying DS4 connection after %lu ms.\n",
                          static_cast<unsigned long>(config::kReconnectIntervalMs));
            ps4_l2cap_reconnect();
        }
        std::lock_guard<std::mutex> lock(snapshotMutex);
        if (!connected && session.connected) {
            session.disconnect();
            latest = {};
            dirty = true;
        }
    }
    if (dirty || static_cast<uint32_t>(now - lastDraw) >= monitor::kRefreshMs) {
        ps4_t snapshot;
        monitor::Session link;
        {
            std::lock_guard<std::mutex> lock(snapshotMutex);
            snapshot = latest;
            link = session;
        }
        render(snapshot, link, now);
        lastDraw = now;
        dirty = false;
        const uint32_t interval = link.connected ? 200 : 2000;
        if (static_cast<uint32_t>(now - lastSerial) >= interval) {
            telemetry(snapshot, link);
            lastSerial = now;
        }
    }
    delay(1);
}
