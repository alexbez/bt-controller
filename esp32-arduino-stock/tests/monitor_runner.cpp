#include "monitor.hpp"
#include "config.h"
#include "bluetooth_timing.h"
#include "discovery.hpp"
#include <assert.h>
#include <math.h>
#include <string.h>

static uint16_t requestedTimeout = 0;
static uint8_t timeoutStatus = 0;

extern "C" uint8_t BTM_WritePageTimeout(uint16_t timeout) {
    requestedTimeout = timeout;
    return timeoutStatus;
}

void testDiscovery() {
    discovery::Device device;
    const uint8_t eir[] = {
        3, 0x08, 'D', 'S',
        5, 0x09, 'D', 'S', '4', '!',
        2, 0x08, 'X', 0,
    };
    discovery::readEirName(device, eir, sizeof(eir));
    assert(!strcmp(device.name, "DS4!"));
    const uint8_t explicitName[] = {'P', 'a', 'd', '\n', 0x1b};
    discovery::setName(device, explicitName, sizeof(explicitName), 3);
    assert(!strcmp(device.name, "Pad??"));
    discovery::readEirName(device, eir, sizeof(eir));
    assert(!strcmp(device.name, "Pad??"));
    const uint8_t truncated[] = {10, 0x09, 'B', 'a', 'd'};
    discovery::readEirName(device, truncated, sizeof(truncated));
    assert(!strcmp(device.name, "Pad??"));
    discovery::readEirName(device, nullptr, 20);
    discovery::setName(device, nullptr, 20, 3);
    uint8_t longName[100];
    memset(longName, 'a', sizeof(longName));
    discovery::setName(device, longName, sizeof(longName), 3);
    assert(strlen(device.name) == sizeof(device.name) - 1);
    discovery::Device emptyName;
    const uint8_t noName[] = {1, 0x09, 0};
    discovery::readEirName(emptyName, noName, sizeof(noName));
    assert(!emptyName.name[0]);
    const uint8_t zero[] = {0};
    discovery::readEirName(emptyName, zero, sizeof(zero));
    const uint8_t invalid[] = {255};
    discovery::readEirName(emptyName, invalid, sizeof(invalid));

    uint8_t target[6]{};
    assert(monitor::parseAddress(config::kDs4Address, target));
    discovery::Scan scan;
    discovery::Summary summary;
    assert(!scan.active && !scan.takeSummary(summary));
    scan.start(target);
    assert(scan.active && !scan.takeSummary(summary));
    discovery::Device other;
    other.address[0] = 2;
    for (size_t i = 0; i < discovery::Scan::kCapacity; ++i) scan.push(other);
    discovery::Device matched;
    memcpy(matched.address, target, sizeof(target));
    // Target detection must survive a full logging queue.
    scan.push(matched);
    assert(scan.summary.targetSeen && scan.summary.dropped == 1);
    scan.stop();
    assert(scan.active && !scan.takeSummary(summary));
    for (size_t i = 0; i < discovery::Scan::kCapacity; ++i) {
        assert(scan.pop(device));
        assert(!device.targetMatch && device.address[0] == 2);
    }
    assert(!scan.pop(device));
    assert(scan.takeSummary(summary));
    assert(!scan.active && summary.targetSeen && summary.dropped == 1);
    assert(summary.responses == discovery::Scan::kCapacity + 1);
    assert(!scan.takeSummary(summary));
    scan.push(matched);
    assert(!scan.pop(device));

    scan.start(target);
    scan.push(matched);
    assert(scan.pop(device) && device.targetMatch);
    // Draining results alone must not allow a connection before STOPPED.
    assert(scan.active && !scan.takeSummary(summary));
    scan.stop();
    scan.push(other);
    assert(scan.takeSummary(summary) && summary.responses == 1);
    scan.start(target);
    scan.stop();
    assert(scan.takeSummary(summary) && !summary.targetSeen && !summary.responses);

    // Exercise queue wrap-around while results are drained during a scan.
    scan.start(target);
    for (unsigned i = 0; i < 50; ++i) {
        other.address[5] = static_cast<uint8_t>(i);
        scan.push(other);
        assert(scan.pop(device) && device.address[5] == i);
    }
    scan.stop();
    assert(scan.takeSummary(summary) && summary.responses == 50 && !summary.dropped);
}

int main() {
    testDiscovery();
    assert(config::kPageTimeoutMs == 10240);
    assert(config::kReconnectIntervalMs > config::kPageTimeoutMs + 2000);
    assert(bluetooth::requestPageTimeout(config::kPageTimeoutSlots));
    assert(requestedTimeout == 0x4000);
    timeoutStatus = 3;  // BTM_NO_RESOURCES: command could not be queued.
    assert(!bluetooth::requestPageTimeout(config::kPageTimeoutSlots));

    monitor::ReconnectTimer retry;
    retry.reset(1000);
    assert(!retry.due(false, 15999, 15000));
    assert(retry.due(false, 16000, 15000));
    assert(!retry.due(false, 16000, 15000));
    assert(!retry.due(false, 30999, 15000));
    assert(retry.due(false, 31000, 15000));
    assert(!retry.due(true, 100000, 15000));
    assert(!retry.due(false, 114999, 15000));
    assert(retry.due(false, 115000, 15000));
    retry.reset(UINT32_MAX - 1000);
    assert(!retry.due(false, 13998, 15000));
    assert(retry.due(false, 13999, 15000));

    uint8_t address[6]{};
    assert(monitor::parseAddress(config::kDs4Address, address));
    assert(monitor::parseAddress("a4:5E:60:01:02:03", address));
    assert(address[0] == 0xa4 && address[1] == 0x5e && address[5] == 3);
    const char* invalid[] = {
        "", "a4", "a4:5e:60:01:02", "a4:5e:60:01:02:03:04",
        "a4-5e-60-01-02-03", "gg:5e:60:01:02:03", "00:00:00:00:00:00",
        "ff:ff:ff:ff:ff:ff", "a5:5e:60:01:02:03", "a4:5e:60:01:02:03 ",
    };
    assert(!monitor::parseAddress(nullptr, address));
    for (const char* text : invalid) {
        assert(!monitor::parseAddress(text, address));
        assert(address[0] == 0xa4 && address[5] == 3);
    }

    assert(monitor::axis(-127) == -1.0f);
    assert(monitor::axis(127) == 1.0f);
    assert(monitor::axis(0) == 0.0f);
    assert(monitor::axis(-6) == 0.0f && monitor::axis(6) == 0.0f);
    assert(monitor::axis(-7) < 0 && monitor::axis(7) > 0);
    assert(fabs(monitor::axis(64) - 64.0f / 127) < 0.0001f);
    assert(monitor::batteryPercent(0, false) == 5);
    assert(monitor::batteryPercent(9, false) == 95);
    assert(monitor::batteryPercent(10, false) == 100);
    assert(monitor::batteryPercent(11, true) == 100);
    assert(monitor::batteryPercent(11, false) == -1);
    assert(monitor::batteryPercent(15, true) == -1);
    assert(!strcmp(monitor::batteryStatus(11, true), "full"));
    assert(!strcmp(monitor::batteryStatus(8, true), "charging"));
    assert(!strcmp(monitor::batteryStatus(8, false), "discharging"));
    assert(!strcmp(monitor::batteryStatus(15, true), "unknown"));

    monitor::Button button;
    assert(!button.pressed(false, 0));
    assert(!button.pressed(true, 10));
    assert(!button.pressed(false, 15));
    assert(!button.pressed(true, 20));
    assert(!button.pressed(true, 49));
    assert(button.pressed(true, 50));
    assert(!button.pressed(true, 1000));
    assert(!button.pressed(false, 1001));
    assert(!button.pressed(false, 1031));
    assert(!button.pressed(true, 1040));
    assert(button.pressed(true, 1070));
    monitor::Button wrap;
    assert(!wrap.pressed(true, UINT32_MAX - 10));
    assert(!wrap.pressed(true, 18));
    assert(wrap.pressed(true, 19));

    monitor::Session session;
    assert(!session.connected && !session.hasReport);
    session.connect();
    assert(session.connected && !session.hasReport);
    session.report(100);
    assert(session.connected && session.hasReport && session.sequence == 1);
    assert(session.lastReportAt == 100);
    session.disconnect();
    assert(!session.connected && !session.hasReport);
    session.connect();
    assert(session.connected && !session.hasReport);
    session.report(300);
    assert(session.hasReport && session.sequence == 2 && session.lastReportAt == 300);
}
