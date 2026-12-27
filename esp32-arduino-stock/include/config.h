#pragma once

#include <stdint.h>

namespace config {
// Controller Bluetooth address, not the ESP32 or a previously paired host.
// Rebuild and upload the firmware after changing this value.
constexpr char kDs4Address[] = "8C:41:F2:AE:E2:B9";

// One Classic inquiry at boot. Units: 1.28 s; name lookups may add time.
constexpr uint8_t kDiscoveryInquiryLength = 10;
static_assert(kDiscoveryInquiryLength >= 1 && kDiscoveryInquiryLength <= 0x30,
              "Classic inquiry length must be between 1 and 48");

// HCI Page Timeout uses 0.625 ms slots. 0x4000 = 10.24 s (default: 5.12 s).
constexpr uint16_t kPageTimeoutSlots = 0x4000;
constexpr uint32_t kPageTimeoutMs = static_cast<uint32_t>(kPageTimeoutSlots) * 5 / 8;
// Leave time for the page timeout and stack cleanup before another request.
constexpr uint32_t kReconnectIntervalMs = 15000;
static_assert(kPageTimeoutSlots > 0, "Page timeout must be nonzero");
static_assert(kReconnectIntervalMs > kPageTimeoutMs + 2000,
              "Reconnect interval must exceed page timeout plus cleanup time");
}  // namespace config
