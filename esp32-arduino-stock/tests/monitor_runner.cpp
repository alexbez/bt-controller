#include "monitor.hpp"
#include <assert.h>
#include <math.h>
#include <string.h>

int main() {
    uint8_t address[6]{};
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
