#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "config.h"
#include "monitor.hpp"
#include "ps4.h"

constexpr int TFT_BLACK = 0, TFT_WHITE = 1, TFT_CYAN = 2, TFT_DARKGREY = 3;

struct MockSprite {
    int x = 0, y = 0, size = 1;
    unsigned pushes = 0;
    std::string output;

    void fillSprite(int) {
        x = y = 0;
        pushes = 0;
        output.clear();
    }
    void setTextFont(int font) { assert(font == 1); }
    void setTextSize(int value) { size = value; }
    void setTextWrap(bool horizontal, bool vertical) {
        assert(!horizontal && !vertical);
    }
    void setTextColor(int, int) {}
    void setCursor(int column, int row) { x = column; y = row; }
    void print(const char* text) {
        for (; *text; ++text) {
            output += *text;
            if (*text == '\n') {
                x = 0;
                y += 8 * size;
                continue;
            }
            assert(size == 2);
            assert(x >= 0 && x + 6 * size <= 240);
            assert(y >= 0 && y + 8 * size <= 135);
            // Body glyphs cannot overlap the footer, even if still on-screen.
            if (y >= 20 && y < 119) assert(y + 8 * size <= 119);
            x += 6 * size;
        }
    }
    void println(const char* text) { print(text); print("\n"); }
    void printf(const char* format, ...) {
        char text[256];
        va_list args;
        va_start(args, format);
        const int length = vsnprintf(text, sizeof(text), format, args);
        va_end(args);
        assert(length >= 0 && static_cast<size_t>(length) < sizeof(text));
        print(text);
    }
    void pushSprite(int, int) { ++pushes; }
};

MockSprite frame;
bool screenReady = true;
bool started = true;
unsigned page = 0;
constexpr const char* target = config::kDs4Address;
namespace bluetooth {
bool scanning = false;
bool discoveryBusy() { return scanning; }
}

// Generated directly from main.cpp by test_display.py, not a duplicate renderer.
#include "renderer_under_test.hpp"

static void check(const ps4_t& sample, const monitor::Session& link) {
    render(sample, link, UINT32_MAX);
    assert(frame.pushes == 1);
    assert(frame.output.find("GPIO0 <  > GPIO35") != std::string::npos);
}

int main() {
    assert(monitor::kPageCount == 6);
    ps4_t sample{};
    sample.analog.stick = {-128, 127, 127, -128};
    sample.analog.button = {255, 255};
    memset(&sample.button, 0xff, sizeof(sample.button));
    sample.button.upright = 0;  // Longest directional label: Down+Right.
    sample.sensor.gyroscope = {INT16_MIN, INT16_MAX, INT16_MIN};
    sample.sensor.accelerometer = {INT16_MAX, INT16_MIN, INT16_MAX};
    sample.touchpad.finger_1_touching = sample.touchpad.finger_2_touching = true;
    // Coordinates are decoded from unsigned 12-bit fields.
    sample.touchpad.finger_1_x = sample.touchpad.finger_1_y = 4095;
    sample.touchpad.finger_2_x = sample.touchpad.finger_2_y = 4095;
    monitor::Session link;
    link.connect();
    link.report(0);
    link.sequence = UINT32_MAX;
    for (page = 0; page < monitor::kPageCount; ++page) {
        for (bool cable : {false, true}) {
            for (uint8_t battery : {0, 10, 11, 15}) {
                sample.status.charging = cable;
                sample.status.battery = battery;
                check(sample, link);
            }
        }
    }
    page = 4;
    sample.touchpad.finger_1_touching = sample.touchpad.finger_2_touching = false;
    check(sample, link);
    assert(frame.output.find("F1: --") != std::string::npos);
    link.hasReport = false;
    check(sample, link);
    assert(frame.output.find("Awaiting input") != std::string::npos);
    link.disconnect();
    for (bluetooth::scanning = false; ; bluetooth::scanning = true) {
        check(sample, link);
        if (bluetooth::scanning) break;
    }
    started = false;
    check(sample, link);
    assert(frame.output.find("Startup failed") != std::string::npos);
    frame.pushes = 0;
    screenReady = false;
    render(sample, link, 0);
    assert(!frame.pushes);
}
