#include <Arduino.h>
#include <Preferences.h>
#include <ps4Controller.h>
#include <TFT_eSPI.h>
#include <mutex>
#include <string.h>
#include "monitor.hpp"

namespace {
constexpr uint8_t kPreviousPin = 0;
constexpr uint8_t kNextPin = 35;
TFT_eSPI tft;
TFT_eSprite frame(&tft);
Preferences settings;
std::mutex snapshotMutex;
ps4_t latest{};
monitor::Session session;
monitor::Button previousButton, nextButton;
bool started = false;
bool screenReady = false;
unsigned page = 0;
char target[18]{};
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
        "pair AA:BB:CC:DD:EE:FF  Save CONTROLLER Bluetooth address and restart\n"
        "forget                 Remove saved address and restart\n"
        "help                   Show these commands\n"
        "Use a Bluetooth address, not the USB address or the paired host address.\n"
        "After configuring: unplug controller USB, hold SHARE+PS until flashing.\n"
        "GPIO0: previous page; GPIO35: next page. Release GPIO0 before reset.\n"
        "Pages: controls, motion (uncalibrated), touchpad, link.\n"
        "Serial telemetry is sampled at 5 Hz; TFT at 20 Hz.");
}

void command(const char* line) {
    if (!strcmp(line, "help")) {
        help();
        return;
    }
    if (!strcmp(line, "forget")) {
        if (!settings.remove("controller")) {
            Serial.println("No saved address, or removal failed.");
            return;
        }
        Serial.println("Address removed. Restarting (Bluetooth bonds are not erased).");
    } else if (!strncmp(line, "pair ", 5)) {
        uint8_t address[6];
        if (!monitor::parseAddress(line + 5, address)) {
            Serial.println("Invalid address; use six colon-separated unicast hex octets.");
            return;
        }
        if (settings.putString("controller", line + 5) != 17) {
            Serial.println("Could not save controller address.");
            return;
        }
        Serial.println("Controller address saved. Restarting...");
    } else {
        Serial.println("Unknown command. Type help.");
        return;
    }
    Serial.flush();
    ESP.restart();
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
    if (down) frame.printf("Finger %u: %4d %3d\n", finger, x, y);
    else frame.printf("Finger %u: --\n", finger);
}

void render(const ps4_t& s, const monitor::Session& link, uint32_t now) {
    if (!screenReady) return;
    constexpr const char* titles[] = {"CONTROLS", "MOTION", "TOUCHPAD", "LINK"};
    frame.fillSprite(TFT_BLACK);
    frame.setTextSize(1);
    frame.setTextColor(TFT_CYAN, TFT_BLACK);
    frame.setCursor(0, 0);
    frame.printf("DS4  %s  %u/4\n", titles[page], page + 1);
    frame.setTextColor(TFT_WHITE, TFT_BLACK);
    if (!started) {
        frame.println(target[0] ? "Bluetooth start failed" : "Configure using serial:");
        frame.println("115200 baud, newline");
        frame.println("pair AA:BB:CC:DD:EE:FF");
        frame.println("Use CONTROLLER BT address");
    } else if (!link.connected) {
        frame.println("Waiting for controller");
        frame.println(target);
        frame.println("Unplug controller USB");
        frame.println("Hold SHARE + PS to pair");
        frame.println("Press PS to reconnect");
    } else if (!link.hasReport) {
        frame.println("Connected; awaiting input");
    } else if (page == 0) {
        const auto& b = s.button;
        const auto& a = s.analog;
        frame.printf("D-pad: %s\n", direction(b));
        frame.printf("SQ:%u X:%u O:%u TRI:%u\n", b.square, b.cross, b.circle, b.triangle);
        frame.printf("L1:%u R1:%u L2:%u R2:%u\n", b.l1, b.r1, b.l2, b.r2);
        frame.printf("SH:%u OPT:%u L3:%u R3:%u\n", b.share, b.options, b.l3, b.r3);
        frame.printf("PS:%u Touch click:%u\n", b.ps, b.touchpad);
        frame.printf("L: %+.2f %+.2f\n", monitor::axis(a.stick.lx), monitor::axis(a.stick.ly));
        frame.printf("R: %+.2f %+.2f\n", monitor::axis(a.stick.rx), monitor::axis(a.stick.ry));
        frame.printf("L2:%3u/255  R2:%3u/255\n", a.button.l2, a.button.r2);
    } else if (page == 1) {
        const auto& g = s.sensor.gyroscope;
        const auto& a = s.sensor.accelerometer;
        frame.println("Gyro XYZ (deg/s)");
        frame.printf("%+.1f %+.1f %+.1f\n", g.x / 16.0, g.y / 16.0, g.z / 16.0);
        frame.printf("raw %d %d %d\n", g.x, g.y, g.z);
        frame.println("Accel XYZ (g)");
        frame.printf("%+.2f %+.2f %+.2f\n", a.x / 8192.0, a.y / 8192.0, a.z / 8192.0);
        frame.printf("raw %d %d %d\n", a.x, a.y, a.z);
        frame.println("Nominal / uncalibrated");
    } else if (page == 2) {
        const auto& t = s.touchpad;
        frame.println("1920 x 942; top-left origin");
        frame.println("X right; Y down");
        touchLine(1, t.finger_1_touching, t.finger_1_x, t.finger_1_y);
        touchLine(2, t.finger_2_touching, t.finger_2_x, t.finger_2_y);
        frame.printf("Touchpad click: %u\n", s.button.touchpad);
        frame.println("Library first-frame sample");
        frame.println("Contact IDs not exposed");
    } else {
        const bool cable = s.status.charging;
        const int percent = monitor::batteryPercent(s.status.battery, cable);
        frame.println(target);
        if (percent < 0) frame.println("Battery: unknown");
        else frame.printf("Battery: ~%d%% (%u)\n", percent, s.status.battery);
        frame.println(monitor::batteryStatus(s.status.battery, cable));
        frame.printf("USB power: %s\n", cable ? "yes" : "no");
        frame.printf("Reports: %lu\n", static_cast<unsigned long>(link.sequence));
        frame.printf("Last report: %lu ms ago\n", static_cast<unsigned long>(now - link.lastReportAt));
        frame.println("Transport: Bluetooth Classic");
    }
    frame.setTextColor(TFT_DARKGREY, TFT_BLACK);
    frame.setCursor(0, 127);
    frame.print("GPIO0 <   page   > GPIO35");
    frame.pushSprite(0, 0);
}

void telemetry(const ps4_t& s, const monitor::Session& link) {
    if (!started) return;
    if (!link.connected) {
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
        tft.setTextColor(TFT_RED, TFT_BLACK);
        tft.println("Display allocation failed");
        Serial.println("Display allocation failed; serial monitor remains available.");
    }
    help();
    if (!settings.begin("ds4-monitor", false)) {
        Serial.println("Cannot open persistent settings.");
        return;
    }
    const String saved = settings.getString("controller", "");
    uint8_t address[6];
    if (!monitor::parseAddress(saved.c_str(), address)) return;
    saved.toCharArray(target, sizeof(target));
    ps4.attachOnConnect(onConnect);
    if (!ps4.begin()) {
        Serial.println("Bluetooth startup failed. Reset the board to retry.");
        return;
    }
    // Register after begin(), which installs the library's object callbacks.
    // The C API supplies a value copy; loop() never reads ps4.data directly.
    ps4SetEventCallback(onReport);
    started = true;
    // DS4-32's begin(mac) attempts to connect before Bluetooth is initialized.
    // Start first, then supply the REMOTE controller address through its API.
    ps4_l2cap_connect(address);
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
        const bool connected = ps4.isConnected();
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
