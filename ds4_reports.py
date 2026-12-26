"""DS4 report layout verified against SDL's PS4 and Linux's hid-playstation drivers.

Only input data is decoded; motion conversions use nominal sensitivity, not
the controller's factory calibration. Touch coordinates have a top-left origin.
"""

import struct


SONY_VENDOR_ID = 0x054C
DS4_PRODUCT_IDS = (0x05C4, 0x09CC)


def battery_status(status):
    level = status & 0x0F
    cable = bool(status & 0x10)
    if cable and level == 11:
        return {"percent": 100, "status": "full", "cable": True}
    if level > 10:
        return {"percent": None, "status": "unknown", "cable": cable}
    return {
        # DS4 reports coarse intervals: display their approximate midpoints.
        "percent": min(100, level * 10 + 5),
        "status": "charging" if cable else "discharging",
        "cable": cable,
    }


def parse_report(report):
    """Return decoded state, or None for unknown, truncated, or invalid reports.

    A short 0x01 Bluetooth report contains controls only. USB uses a full
    64-byte 0x01 report; extended Bluetooth uses a 78-byte 0x11..0x19 report.
    `touches=None` means no new touch frame, not that all fingers were lifted.
    """
    data = bytes(report)
    if not data:
        return None
    if data[0] == 0x01:
        if len(data) != 10 and len(data) < 64:
            return None
        offset = 1
        extended = len(data) >= 64
        # Some DS4 v2 firmware also emits this full layout over Bluetooth.
        transport = "USB-compatible/full report" if extended else "Bluetooth/basic report"
        max_touch_frames = 3
    elif 0x11 <= data[0] <= 0x19:
        if len(data) < 78 or not data[1] & 0x80:
            return None
        offset = 3
        extended = True
        transport = "Bluetooth/extended report"
        max_touch_frames = 4
    else:
        return None

    payload = data[offset:]
    buttons = {}
    for label, byte, mask in (
        ("Square", 4, 0x10), ("Cross", 4, 0x20),
        ("Circle", 4, 0x40), ("Triangle", 4, 0x80),
        ("L1", 5, 0x01), ("R1", 5, 0x02),
        ("L2", 5, 0x04), ("R2", 5, 0x08),
        ("Share", 5, 0x10), ("Options", 5, 0x20),
        ("L3", 5, 0x40), ("R3", 5, 0x80),
        ("PS", 6, 0x01), ("Touchpad click", 6, 0x02),
    ):
        buttons[label] = bool(payload[byte] & mask)
    directions = ("Up", "Up+Right", "Right", "Down+Right", "Down",
                  "Down+Left", "Left", "Up+Left")
    hat = payload[4] & 0x0F
    state = {
        "transport": transport,
        "sticks": tuple(payload[:4]),
        "triggers": tuple(payload[7:9]),
        "buttons": buttons,
        "dpad": directions[hat] if hat < 8 else "center",
        "battery": None,
        "gyro": None,
        "accel": None,
        "touches": None,
    }
    if not extended:
        return state

    state["battery"] = battery_status(payload[29])
    state["gyro"] = struct.unpack_from("<hhh", payload, 12)
    state["accel"] = struct.unpack_from("<hhh", payload, 18)
    count = payload[32]
    if count > max_touch_frames:
        return None
    if count:
        # Each frame is a timestamp followed by two packed 4-byte contacts.
        # Frames are chronological, so the last one is the most recent.
        frame = 33 + (count - 1) * 9
        trailer = 4 if offset == 3 else 0
        if frame + 9 > len(payload) - trailer:
            return None
        touches = []
        for slot in range(2):
            contact, x_low, xy, y_high = payload[frame + 1 + slot * 4:
                                               frame + 5 + slot * 4]
            touches.append({
                "active": not bool(contact & 0x80),
                "id": contact & 0x7F,
                "x": x_low | ((xy & 0x0F) << 8),
                "y": (xy >> 4) | (y_high << 4),
            })
        state["touches"] = touches
    return state
