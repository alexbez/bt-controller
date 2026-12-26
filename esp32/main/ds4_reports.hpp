#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ds4 {
struct Touch {
    bool active{};
    uint8_t id{};
    uint16_t x{}, y{};
};

struct State {
    uint8_t sticks[4]{};
    uint8_t triggers[2]{};
    uint8_t buttons[3]{};
    uint8_t hat{};
    bool extended{}, bluetooth{}, touches_known{};
    uint8_t battery{};
    int16_t gyro[3]{}, accel[3]{};
    Touch touches[2]{};
};

inline float normalize_axis(uint8_t value, float deadzone = 0.05f) {
    const float result = (static_cast<int>(value) - 128) /
                         (value < 128 ? 128.0f : 127.0f);
    return std::fabs(result) < deadzone ? 0.0f : result;
}

inline int battery_percent(uint8_t status) {
    const int level = status & 15;
    if ((status & 16) && level == 11)
        return 100;
    return level > 10 ? -1 : (level == 10 ? 100 : level * 10 + 5);
}

inline const char* battery_status(uint8_t status) {
    if (battery_percent(status) < 0)
        return "unknown";
    if ((status & 16) && (status & 15) == 11)
        return "full";
    return status & 16 ? "charging" : "discharging";
}

inline int16_t signed_le(const uint8_t* p) {
    const int value = p[0] | (static_cast<int>(p[1]) << 8);
    return static_cast<int16_t>(value < 32768 ? value : value - 65536);
}

// No mutation on invalid input. Zero touch frames preserve previous contacts.
inline bool parse_report(const uint8_t* data, size_t size, State& state) {
    if (!data || !size)
        return false;
    size_t offset;
    bool extended, bluetooth;
    if (data[0] == 1) {
        if (size != 10 && size < 64)
            return false;
        offset = 1;
        extended = size >= 64;
        bluetooth = false;
    } else if (data[0] >= 0x11 && data[0] <= 0x19) {
        if (size < 78 || !(data[1] & 0x80))
            return false;
        offset = 3;
        extended = bluetooth = true;
    } else {
        return false;
    }
    const uint8_t* p = data + offset;
    State next{};
    next.extended = extended;
    next.bluetooth = bluetooth;
    for (int i = 0; i < 4; ++i)
        next.sticks[i] = p[i];
    for (int i = 0; i < 3; ++i)
        next.buttons[i] = p[4 + i];
    next.hat = p[4] & 15;
    next.triggers[0] = p[7];
    next.triggers[1] = p[8];
    if (extended) {
        next.battery = p[29];
        for (int i = 0; i < 3; ++i) {
            next.gyro[i] = signed_le(p + 12 + i * 2);
            next.accel[i] = signed_le(p + 18 + i * 2);
        }
        const unsigned count = p[32];
        if (count > (bluetooth ? 4u : 3u))
            return false;
        next.touches_known = state.touches_known;
        for (int i = 0; i < 2; ++i)
            next.touches[i] = state.touches[i];
        if (count) {
            const size_t frame = 33 + (count - 1) * 9;
            if (frame + 9 > size - offset - (bluetooth ? 4 : 0))
                return false;
            next.touches_known = true;
            for (int i = 0; i < 2; ++i) {
                const uint8_t* t = p + frame + 1 + i * 4;
                next.touches[i] = {!(t[0] & 0x80), static_cast<uint8_t>(t[0] & 127),
                                  static_cast<uint16_t>(t[1] | ((t[2] & 15) << 8)),
                                  static_cast<uint16_t>((t[2] >> 4) | (t[3] << 4))};
            }
        }
    }
    state = next;
    return true;
}
}  // namespace ds4
