#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace discovery {
struct Device {
    uint8_t address[6]{};
    char name[64]{};
    uint8_t namePriority = 0;
    int8_t rssi = 0;
    bool hasRssi = false;
    bool targetMatch = false;
};

inline void setName(Device& device, const uint8_t* name, size_t length, uint8_t priority) {
    if (!name || !length || !name[0] || priority < device.namePriority) return;
    size_t used = 0;
    while (used < length && used < sizeof(device.name) - 1 && name[used]) {
        const uint8_t c = name[used];
        device.name[used++] = c < 0x20 || c == 0x7f ? '?' : static_cast<char>(c);
    }
    device.name[used] = '\0';
    device.namePriority = priority;
}

inline void readEirName(Device& device, const uint8_t* data, size_t length) {
    if (!data) return;
    for (size_t offset = 0; offset < length;) {
        const size_t fieldLength = data[offset];
        if (!fieldLength || fieldLength > length - offset - 1) break;
        const uint8_t type = data[offset + 1];
        if (type == 0x09 || type == 0x08) {
            setName(device, data + offset + 2, fieldLength - 1, type == 0x09 ? 2 : 1);
        }
        offset += fieldLength + 1;
    }
}

struct Summary {
    uint32_t responses = 0;
    uint32_t dropped = 0;
    bool targetSeen = false;
};

// Caller serializes access between the GAP callback and loop().
struct Scan {
    static constexpr size_t kCapacity = 16;
    Device devices[kCapacity]{};
    uint8_t target[6]{};
    size_t head = 0;
    size_t count = 0;
    bool active = false;
    bool stopped = false;
    Summary summary;

    void start(const uint8_t (&address)[6]) {
        memcpy(target, address, sizeof(target));
        head = count = 0;
        active = true;
        stopped = false;
        summary = {};
    }

    void push(Device device) {
        if (!active || stopped) return;
        ++summary.responses;
        device.targetMatch = memcmp(device.address, target, sizeof(target)) == 0;
        summary.targetSeen = summary.targetSeen || device.targetMatch;
        if (count == kCapacity) {
            ++summary.dropped;
            return;
        }
        devices[(head + count) % kCapacity] = device;
        ++count;
    }

    void stop() {
        if (active) stopped = true;
    }

    bool pop(Device& device) {
        if (!count) return false;
        device = devices[head];
        head = (head + 1) % kCapacity;
        --count;
        return true;
    }

    bool takeSummary(Summary& result) {
        if (!active || !stopped || count) return false;
        result = summary;
        active = false;
        return true;
    }
};
}  // namespace discovery
