#pragma once

#include <stdint.h>

namespace bluetooth {
// Call once after Bluetooth startup, before any outgoing connection attempt.
bool beginDiscovery(const uint8_t (&target)[6]);
void pollDiscovery();
bool discoveryBusy();
}  // namespace bluetooth
