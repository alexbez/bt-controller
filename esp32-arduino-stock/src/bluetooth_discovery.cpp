#include "bluetooth_discovery.h"

#include <Arduino.h>
#include <esp_gap_bt_api.h>
#include <mutex>
#include "config.h"
#include "discovery.hpp"

namespace {
std::mutex scanMutex;
discovery::Scan scan;

void gapCallback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param) {
    if (!param) return;
    if (event == ESP_BT_GAP_DISC_STATE_CHANGED_EVT) {
        if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
            std::lock_guard<std::mutex> lock(scanMutex);
            scan.stop();
        }
        return;
    }
    if (event != ESP_BT_GAP_DISC_RES_EVT) return;
    discovery::Device device;
    memcpy(device.address, param->disc_res.bda, sizeof(device.address));
    for (int i = 0; param->disc_res.prop && i < param->disc_res.num_prop; ++i) {
        const auto& property = param->disc_res.prop[i];
        if (!property.val || property.len <= 0) continue;
        const auto* bytes = static_cast<const uint8_t*>(property.val);
        switch (property.type) {
            case ESP_BT_GAP_DEV_PROP_BDNAME:
                discovery::setName(device, bytes, property.len, 3);
                break;
            case ESP_BT_GAP_DEV_PROP_EIR:
                discovery::readEirName(device, bytes, property.len);
                break;
            case ESP_BT_GAP_DEV_PROP_RSSI:
                memcpy(&device.rssi, bytes, sizeof(device.rssi));
                device.hasRssi = true;
                break;
            default:
                break;
        }
    }
    // Copy all data before returning: the SDK owns the callback buffers.
    // Serial output is deferred to loop() so it cannot block this callback.
    std::lock_guard<std::mutex> lock(scanMutex);
    scan.push(device);
}
}  // namespace

namespace bluetooth {
bool beginDiscovery(const uint8_t (&target)[6]) {
    const esp_err_t registered = esp_bt_gap_register_callback(gapCallback);
    if (registered != ESP_OK) {
        Serial.printf("GAP callback registration failed: %s\n", esp_err_to_name(registered));
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(scanMutex);
        scan.start(target);
    }
    Serial.printf("Starting Bluetooth Classic discovery (%lu ms inquiry); hold SHARE+PS now.\n",
                  static_cast<unsigned long>(config::kDiscoveryInquiryLength) * 1280);
    const esp_err_t result = esp_bt_gap_start_discovery(
        ESP_BT_INQ_MODE_GENERAL_INQUIRY, config::kDiscoveryInquiryLength, 0);
    if (result != ESP_OK) {
        {
            std::lock_guard<std::mutex> lock(scanMutex);
            scan.active = false;
        }
        Serial.printf("Bluetooth discovery could not start: %s\n", esp_err_to_name(result));
        return false;
    }
    return true;
}

void pollDiscovery() {
    // Bound printing per iteration even if callback results keep arriving.
    for (size_t i = 0; i < discovery::Scan::kCapacity; ++i) {
        discovery::Device device;
        {
            std::lock_guard<std::mutex> lock(scanMutex);
            if (!scan.pop(device)) break;
        }
        Serial.printf("BT found %02X:%02X:%02X:%02X:%02X:%02X | name: %s | RSSI: ",
                      device.address[0], device.address[1], device.address[2],
                      device.address[3], device.address[4], device.address[5],
                      device.name[0] ? device.name : "<unknown>");
        if (device.hasRssi) Serial.printf("%d dBm", device.rssi);
        else Serial.print("unknown");
        Serial.println(device.targetMatch ? " | CONFIGURED DS4 MATCH" : "");
    }
    discovery::Summary summary;
    {
        std::lock_guard<std::mutex> lock(scanMutex);
        if (!scan.takeSummary(summary)) return;
    }
    Serial.printf("Discovery complete: %lu responses, %lu log entries dropped; configured DS4 %s.\n",
                  static_cast<unsigned long>(summary.responses),
                  static_cast<unsigned long>(summary.dropped),
                  summary.targetSeen ? "DETECTED" : "NOT OBSERVED");
    Serial.println("Discovery is not pairing. Reset to scan again; continuing with configured address.");
}

bool discoveryBusy() {
    std::lock_guard<std::mutex> lock(scanMutex);
    return scan.active;
}
}  // namespace bluetooth
