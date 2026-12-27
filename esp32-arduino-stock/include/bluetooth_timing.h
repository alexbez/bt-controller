#pragma once

#include <stdint.h>

// ESP-IDF 4.4 Bluedroid internal API, exported by the stock Arduino 2.x libbt.a.
// This SDK has no public GAP page-timeout setter. Keep the ABI declaration
// isolated here; a framework update must revalidate this dependency.
extern "C" uint8_t BTM_WritePageTimeout(uint16_t timeout);

namespace bluetooth {
inline bool requestPageTimeout(uint16_t slots) {
    // BTM_SUCCESS (0) means queued, not controller acknowledgement.
    return BTM_WritePageTimeout(slots) == 0;
}
}  // namespace bluetooth
