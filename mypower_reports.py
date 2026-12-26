"""Decode the observed MY-POWER 2In1 USB Joystick (0e8f:0003) reports.

The connected device's HID descriptor declares no report ID and eight input
bytes: Z, Rz, X, Y, an undefined axis, a four-bit hat, 12 buttons, and eight
vendor-defined bits. Physical button labels and stick assignments can vary.
"""

VENDOR_ID = 0x0E8F
PRODUCT_ID = 0x0003
DPAD = ("up", "up-right", "right", "down-right",
        "down", "down-left", "left", "up-left")


def normalize_axis(value, deadzone=0.0):
    """Convert an unsigned eight-bit axis to [-1, 1], centered at 128."""
    result = (value - 128) / (128 if value < 128 else 127)
    return 0.0 if abs(result) < deadzone else result


def parse_report(report):
    """Decode this device's eight-byte report, rejecting other layouts."""
    if len(report) != 8:
        return None
    raw = bytes(report)
    hat = raw[5] & 0x0F
    buttons = (raw[5] >> 4) | (raw[6] << 4)
    return {
        "axes": dict(zip(("Z", "Rz", "X", "Y"), raw[:4])),
        "dpad": DPAD[hat] if hat < len(DPAD) else "center",
        "buttons": {number: bool(buttons & (1 << (number - 1)))
                    for number in range(1, 13)},
        "undefined_axis": raw[4],
        "vendor": raw[7],
        "raw": raw,
    }
