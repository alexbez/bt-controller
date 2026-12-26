#pragma once

#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CONFIG_IDF_TARGET_ESP32 1
#define CONFIG_BLUEPAD32_MAX_DEVICES 4
#define configASSERT(condition) assert(condition)
constexpr int pdTRUE = 1;
inline bool on_bt_thread{};
inline unsigned last_delay{};
constexpr int LOW = 0, HIGH = 1, INPUT = 1, OUTPUT = 3, INPUT_PULLUP = 5;
constexpr int TFT_BLACK = 0, TFT_CYAN = 1, TFT_WHITE = 2, TFT_YELLOW = 3;
inline uint32_t mock_millis{};
inline int gpio0 = HIGH, gpio35 = HIGH;
inline int backlight{}, gpio35_mode{};
inline uint32_t millis() { return mock_millis; }
inline void pinMode(unsigned pin, int mode) {
    assert(!on_bt_thread);
    if (pin == 35)
        gpio35_mode = mode;
}
inline void digitalWrite(unsigned pin, int value) {
    assert(!on_bt_thread && pin == 4);
    backlight = value;
}
inline int digitalRead(unsigned pin) {
    assert(!on_bt_thread && (pin == 0 || pin == 35));
    return pin == 0 ? gpio0 : gpio35;
}

inline std::string screen_output;
inline unsigned screen_frames{};
inline bool sprite_available = true;
struct MockCanvas {
    int x{}, y{};
    void fillScreen(int) {
        assert(!on_bt_thread);
        screen_output.clear();
        x = y = 0;
    }
    void setTextFont(int font) { assert(font == 1); }
    void setTextSize(int size) { assert(size == 1); }
    void setTextWrap(bool wrap) { assert(!wrap); }
    void setTextColor(int, int) {}
    void setCursor(int px, int py) { x = px; y = py; }
    void printf(const char* format, ...) {
        assert(!on_bt_thread);
        char buffer[1024];
        va_list args;
        va_start(args, format);
        vsnprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        screen_output += buffer;
        for (const char* p = buffer; *p; ++p) {
            if (*p == '\n') {
                x = 0;
                y += 8;
            } else {
                // All text must fit the physical 240 x 135 display.
                assert(x + 6 <= 240 && y + 8 <= 135);
                x += 6;
            }
        }
    }
};
struct TFT_eSPI : MockCanvas {
    void init() { assert(!on_bt_thread); }
    void setRotation(int rotation) { assert(rotation == 1); }
};
struct TFT_eSprite : MockCanvas {
    explicit TFT_eSprite(TFT_eSPI*) {}
    void setColorDepth(int depth) { assert(depth == 8); }
    void* createSprite(int width, int height) {
        assert(width == 240 && height == 135);
        return sprite_available ? this : nullptr;
    }
    void pushSprite(int x, int y) {
        assert(!on_bt_thread && x == 0 && y == 0);
        ++screen_frames;
    }
};

struct MockSerial {
    unsigned baud{};
    std::string output;
    void begin(unsigned value) { baud = value; }
    void print(const char* text) {
        assert(!on_bt_thread);
        output += text;
    }
    void println(const char* text) {
        print(text);
        output += '\n';
    }
    void printf(const char* format, ...) {
        assert(!on_bt_thread);
        char buffer[1024];
        va_list args;
        va_start(args, format);
        vsnprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        output += buffer;
    }
};
inline MockSerial Serial;
inline void delay(unsigned value) { last_delay = value; }

using ControllerPtr = void*;
struct MockBluepad32 {
    int updates{};
    void setup(void (*)(ControllerPtr), void (*)(ControllerPtr)) {}
    void update() { ++updates; }
};
inline MockBluepad32 BP32;

struct MockQueue {
    std::vector<uint8_t> bytes;
    bool pending{};
};
using QueueHandle_t = MockQueue*;
inline MockQueue queue_storage;
inline QueueHandle_t xQueueCreate(unsigned count, size_t size) {
    assert(count == 1);
    queue_storage = {std::vector<uint8_t>(size), false};
    return &queue_storage;
}
inline int xQueueOverwrite(QueueHandle_t queue, const void* value) {
    memcpy(queue->bytes.data(), value, queue->bytes.size());
    queue->pending = true;
    return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t queue, void* value, unsigned) {
    if (!queue->pending)
        return 0;
    memcpy(value, queue->bytes.data(), queue->bytes.size());
    queue->pending = false;
    return pdTRUE;
}

enum uni_error_t { UNI_ERROR_SUCCESS, UNI_ERROR_IGNORE_DEVICE, UNI_ERROR_NO_SLOTS };
enum { UNI_BT_CONN_STATE_DEVICE_NONE, UNI_BT_CONN_STATE_DEVICE_READY };
struct uni_hid_device_t;
using report_parse_input_report_fn_t =
    void (*)(uni_hid_device_t*, const uint8_t*, uint16_t);
struct uni_hid_device_t {
    uni_hid_device_t* parent{};
    uint16_t vendor_id{}, product_id{};
    struct { report_parse_input_report_fn_t parse_input_report{}; } report_parser;
    struct { int state{}; } conn;
};
struct uni_platform {
    uni_error_t (*on_device_ready)(uni_hid_device_t*);
    void (*on_device_disconnected)(uni_hid_device_t*);
};
inline uni_platform mock_platform{};
inline uni_hid_device_t* devices[CONFIG_BLUEPAD32_MAX_DEVICES]{};
inline bool virtual_enabled{true}, scanning{}, keys_deleted{};
inline uni_platform* uni_get_platform() {
    assert(on_bt_thread);
    return &mock_platform;
}
inline uni_hid_device_t* uni_hid_device_get_instance_for_idx(int index) {
    assert(on_bt_thread);
    return devices[index];
}
inline void uni_virtual_device_set_enabled(bool enabled) {
    assert(on_bt_thread);
    virtual_enabled = enabled;
}
inline void uni_bt_del_keys_unsafe() {
    assert(on_bt_thread);
    keys_deleted = true;
}
inline void uni_bt_enable_new_connections_unsafe(bool enabled) {
    assert(on_bt_thread);
    scanning = enabled;
}
struct btstack_context_callback_registration_t {
    void (*callback)(void*){};
    void* context{};
};
inline btstack_context_callback_registration_t* pending_callback;
inline void btstack_run_loop_execute_on_main_thread(
    btstack_context_callback_registration_t* callback) {
    assert(!on_bt_thread);
    pending_callback = callback;
}
