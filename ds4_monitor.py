#!/usr/bin/env python3
"""Display live controls from a Sony DUALSHOCK 4 CUH-ZCT1U.

Setup (Python 3.12 recommended):
    python3.12 -m venv .venv
    source .venv/bin/activate
    python -m pip install -r requirements.txt

Bluetooth pairing on macOS:
    Disconnect USB. Hold SHARE + PS until the light bar flashes, then connect
    "DUALSHOCK 4 Wireless Controller" (or "Wireless Controller") in System
    Settings > Bluetooth. After pairing, PS normally reconnects the controller.

Usage:
    python ds4_monitor.py
    python ds4_monitor.py --list
    python ds4_monitor.py --index 0 --rate 20 --deadzone 0.08

The OS owns Bluetooth pairing/connection; this script reads the HID interface.
USB-connected controllers work too; unplug USB to use Bluetooth. Battery
percentages are estimates. Motion units use nominal, uncalibrated sensitivity.
Touch coordinates use a 1920 x 942 surface, with (0, 0) at the top left.
Reading feature report 0x02 enables extended reports until disconnection.
If HID access fails, close other controller apps and check macOS Input
Monitoring permission for your terminal. macOS may intercept the PS button.
"""

import argparse
import math
import os
import sys
import time

from ds4_reports import DS4_PRODUCT_IDS, SONY_VENDOR_ID, parse_report


def normalize_axis(value, deadzone=0.0):
    """Convert an unsigned DS4 stick byte to [-1, 1]."""
    result = (value - 128) / (128 if value < 128 else 127)
    return 0.0 if abs(result) < deadzone else result


def parse_args(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--list", action="store_true", help="List devices and exit")
    parser.add_argument("--index", type=int, help="Device index from --list")
    parser.add_argument("--rate", type=float, default=20, help="Refresh Hz (default: 20)")
    parser.add_argument("--deadzone", type=float, default=0.05,
                        help="Stick center deadzone, 0..1 (default: 0.05)")
    args = parser.parse_args(argv)
    if not math.isfinite(args.rate) or not 0 < args.rate <= 120:
        parser.error("--rate must be greater than 0 and at most 120")
    if not math.isfinite(args.deadzone) or not 0 <= args.deadzone < 1:
        parser.error("--deadzone must be at least 0 and less than 1")
    if args.index is not None and args.index < 0:
        parser.error("--index must be nonnegative")
    return args


def snapshot(name, state, deadzone):
    lines = [
        f"Connected: {name} | {state['transport']}",
        "Ctrl+C to stop",
        "",
    ]
    buttons = [f"{label}: {'DOWN' if down else '--':4}"
               for label, down in state["buttons"].items()]
    for offset in range(0, len(buttons), 4):
        lines.append("  ".join(buttons[offset:offset + 4]))
    lines.append(f"D-pad: {state['dpad']}")
    for offset, label in ((0, "Left stick "), (2, "Right stick")):
        x, y = (normalize_axis(value, deadzone)
                for value in state["sticks"][offset:offset + 2])
        lines.append(f"{label}: X {x:+.3f}  Y {y:+.3f} (up is negative)")
    for label, value in zip(("L2", "R2"), state["triggers"]):
        lines.append(f"{label}: {value / 255:6.1%}")
    lines.append(f"Raw sticks: {state['sticks']} | triggers: {state['triggers']}")
    lines.append("")
    battery = state["battery"]
    if battery is None:
        lines.append("Battery / motion / touch: unavailable in basic report mode.")
        lines.append("Reconnect the controller; close other controller apps if needed.")
        return "\n".join(lines)
    percent = (f"~{battery['percent']}%" if battery["percent"] is not None
               else "unknown")
    cable = "connected" if battery["cable"] else "disconnected"
    lines.append(f"Battery: {percent} | {battery['status']} | USB power: {cable}")
    for label, values, scale, unit in (
        ("Gyroscope    ", state["gyro"], 16, "deg/s"),
        ("Accelerometer", state["accel"], 8192, "g"),
    ):
        axes = "  ".join(f"{axis} {value / scale:+9.3f}"
                         for axis, value in zip("XYZ", values))
        lines.append(f"{label}: {axes} {unit}")
        lines.append(f"  Raw XYZ: {values} (nominal scaling; uncalibrated)")
    lines.append("Touchpad: 1920 x 942; origin top-left; X right, Y down")
    if state["touches"] is None:
        lines.append("  Waiting for the first touch frame.")
    else:
        for slot, touch in enumerate(state["touches"], 1):
            if touch["active"]:
                lines.append(f"  Finger {slot}: DOWN | ID {touch['id']} | "
                             f"X {touch['x']:4d}  Y {touch['y']:3d}")
            else:
                lines.append(f"  Finger {slot}: --")
    return "\n".join(lines)


class Terminal:
    def __init__(self):
        self.interactive = sys.stdout.isatty() and os.environ.get("TERM") != "dumb"
        self.previous = None

    def show(self, text):
        if text == self.previous:
            return
        if self.interactive:
            prefix = "\033[?25l\033[2J\033[H" if self.previous is None else "\033[H"
            cleared_text = "\n".join("\033[2K" + line for line in text.split("\n"))
            print(prefix + cleared_text + "\033[J", end="", flush=True)
        else:
            print(text + "\n", flush=True)
        self.previous = text

    def close(self):
        if self.interactive:
            print("\033[?25h", flush=True)


def list_devices(hid):
    """Only return Sony DS4 gamepad interfaces, not other Sony HID devices."""
    return [
        device for device in hid.enumerate(SONY_VENDOR_ID, 0)
        if device["product_id"] in DS4_PRODUCT_IDS
        and device.get("usage_page", 1) in (0, 1)
        and device.get("usage", 5) in (0, 4, 5)
    ]


def open_device(hid, info):
    device = hid.device()
    try:
        device.open_path(info["path"])
        device.set_nonblocking(1)
        warning = None
        try:
            # A read, not a calibration write. On Bluetooth this requests full
            # reports with IMU, battery, and touch data (also used by SDL).
            device.get_feature_report(0x02, 64)
        except OSError:
            warning = "Extended-report request failed; telemetry may be unavailable."
        return device, warning
    except BaseException:
        device.close()
        raise


def read_state(device, previous):
    """Drain a bounded batch, preserving touch state when no new frame arrives."""
    state = previous
    received = False
    for _ in range(256):
        report = device.read(128)
        if not report:
            break
        decoded = parse_report(report)
        if decoded is not None:
            received = True
            if decoded["touches"] is None and decoded["battery"] is not None and state:
                decoded["touches"] = state["touches"]
            state = decoded
    return state, received


def run(args, hid):
    terminal = Terminal()
    device = None
    state = None
    name = ""
    warning = None
    next_scan = 0
    last_received = 0
    message = "Waiting for a connected DUALSHOCK 4. Pair with SHARE + PS."
    try:
        if args.list:
            devices = list_devices(hid)
            for index, info in enumerate(devices):
                print(f"{index}: {info.get('product_string') or 'Sony DS4'} "
                      f"({SONY_VENDOR_ID:04x}:{info['product_id']:04x})")
            if not devices:
                print("No controllers found. Pair and connect in Bluetooth settings.")
            return 0

        while True:
            now = time.monotonic()
            try:
                if device is None and now >= next_scan:
                    next_scan = now + 1
                    devices = list_devices(hid)
                    index = args.index if args.index is not None else 0
                    if index < len(devices):
                        info = devices[index]
                        device, warning = open_device(hid, info)
                        name = info.get("product_string") or "Sony DUALSHOCK 4"
                        state = None
                        last_received = time.monotonic()
                        message = "Connected; waiting for input reports..."
                if device is not None:
                    state, received = read_state(device, state)
                    if received:
                        last_received = time.monotonic()
                    elif time.monotonic() - last_received > 3:
                        raise OSError("No valid input for 3 seconds; reconnecting.")
            except OSError as error:
                if device is not None:
                    device.close()
                device = None
                state = None
                next_scan = time.monotonic() + 1
                message = (f"HID: {error}\nWaiting to reconnect. Close other controller "
                           "apps; check macOS Input Monitoring permission.")
            if state is None:
                terminal.show(message + "\nPress PS to reconnect. Ctrl+C to stop.")
            else:
                text = snapshot(name, state, args.deadzone)
                if warning and state["battery"] is None:
                    text += "\n" + warning
                terminal.show(text)
            time.sleep(1 / args.rate)
    finally:
        try:
            if device is not None:
                device.close()
        finally:
            terminal.close()


def main(argv=None):
    args = parse_args(argv)
    try:
        import hid
    except ImportError:
        print("Missing hidapi. Run: python -m pip install -r requirements.txt",
              file=sys.stderr)
        return 1
    try:
        return run(args, hid)
    except KeyboardInterrupt:
        return 0
    except OSError as error:
        print(f"HID controller error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
