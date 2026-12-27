#pragma once

#include <stdint.h>
#include <stddef.h>

namespace monitor {
constexpr uint32_t kRefreshMs = 50;
constexpr unsigned kPageCount = 6;

inline int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline bool parseAddress(const char* text, uint8_t (&address)[6]) {
    if (!text) return false;
    // Validate the length before indexing any of the six octets.
    size_t length = 0;
    while (text[length] && length < 18) ++length;
    if (length != 17) return false;
    uint8_t parsed[6]{};
    bool nonzero = false;
    for (unsigned i = 0; i < 6; ++i) {
        const int hi = hexDigit(text[3 * i]);
        const int lo = hexDigit(text[3 * i + 1]);
        if (hi < 0 || lo < 0 || (i < 5 && text[3 * i + 2] != ':'))
            return false;
        parsed[i] = static_cast<uint8_t>((hi << 4) | lo);
        nonzero = nonzero || parsed[i] != 0;
    }
    if (!nonzero || (parsed[0] & 1)) return false;
    for (unsigned i = 0; i < 6; ++i) address[i] = parsed[i];
    return true;
}

inline float axis(int value) {
    const float normalized = value / 127.0f;
    return normalized > -0.05f && normalized < 0.05f ? 0.0f : normalized;
}

// DS4-32 calls the cable-present bit "charging". It is not proof of charging.
inline int batteryPercent(uint8_t level, bool cable) {
    if (cable && level == 11) return 100;
    if (level > 10) return -1;
    const int percent = level * 10 + 5;
    return percent > 100 ? 100 : percent;
}

inline const char* batteryStatus(uint8_t level, bool cable) {
    if (cable && level == 11) return "full";
    if (level > 10) return "unknown";
    return cable ? "charging" : "discharging";
}

struct Button {
    bool raw = false;
    bool stable = false;
    uint32_t changedAt = 0;

    bool pressed(bool down, uint32_t now) {
        if (down != raw) {
            raw = down;
            changedAt = now;
        }
        if (raw != stable && static_cast<uint32_t>(now - changedAt) >= 30) {
            stable = raw;
            return stable;
        }
        return false;
    }
};

struct ReconnectTimer {
    uint32_t lastAttemptAt = 0;

    void reset(uint32_t now) {
        lastAttemptAt = now;
    }

    bool due(bool connected, uint32_t now, uint32_t interval) {
        // Start a fresh delay after a connection drops, rather than reconnecting
        // immediately because the previous attempt was a long time ago.
        if (connected) {
            reset(now);
            return false;
        }
        if (static_cast<uint32_t>(now - lastAttemptAt) < interval) return false;
        reset(now);
        return true;
    }
};

// A reconnect must receive a fresh report before old values can be displayed.
struct Session {
    bool connected = false;
    bool hasReport = false;
    uint32_t sequence = 0;
    uint32_t lastReportAt = 0;

    void connect() {
        connected = true;
        hasReport = false;
    }
    void report(uint32_t now) {
        connected = true;
        hasReport = true;
        ++sequence;
        lastReportAt = now;
    }
    void disconnect() {
        connected = false;
        hasReport = false;
    }
};
}  // namespace monitor
