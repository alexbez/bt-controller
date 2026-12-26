#!/usr/bin/env python3
"""Monitor a wired MY-POWER 2In1 USB Joystick (0E8F:0003) on macOS.

Run with the project's environment: .venv/bin/python mypower_monitor.py
Plug in the controller; no Bluetooth pairing is needed. Press Ctrl+C to stop.
Only input reports are read; no output or feature reports are sent.
"""

import argparse
import math
import sys
import time

from ds4_monitor import Terminal
from mypower_reports import PRODUCT_ID, VENDOR_ID, normalize_axis, parse_report


def parse_args(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--list", action="store_true", help="List matching devices and exit")
    parser.add_argument("--index", type=int, default=0, help="Device index from --list")
    parser.add_argument("--rate", type=float, default=20, help="Display Hz (default: 20)")
    parser.add_argument("--deadzone", type=float, default=0.05,
                        help="Axis center deadzone, 0..1 (default: 0.05)")
    parser.add_argument("--duration", type=float,
                        help="Stop after this many seconds (default: until Ctrl+C)")
    args = parser.parse_args(argv)
    if args.index < 0:
        parser.error("--index must be nonnegative")
    if not math.isfinite(args.rate) or not 0 < args.rate <= 120:
        parser.error("--rate must be greater than 0 and at most 120")
    if not math.isfinite(args.deadzone) or not 0 <= args.deadzone < 1:
        parser.error("--deadzone must be at least 0 and less than 1")
    if args.duration is not None and (
            not math.isfinite(args.duration) or args.duration <= 0):
        parser.error("--duration must be finite and greater than 0")
    return args


def list_devices(hid):
    return [info for info in hid.enumerate(VENDOR_ID, PRODUCT_ID)
            if info.get("usage_page", 1) in (0, 1)
            and info.get("usage", 4) in (0, 4, 5)]


def open_device(hid, info):
    device = hid.device()
    try:
        device.open_path(info["path"])
        device.set_nonblocking(1)
        return device
    except BaseException:
        device.close()
        raise


def read_state(device, previous):
    """Drain a bounded batch; an idle joystick may send no new reports."""
    state = previous
    unexpected = None
    for _ in range(256):
        report = device.read(128)
        if not report:
            break
        decoded = parse_report(report)
        if decoded is None:
            unexpected = bytes(report)
        else:
            state = decoded
    return state, unexpected


def snapshot(name, state, deadzone):
    lines = [
        f"Connected: {name} | USB | {VENDOR_ID:04X}:{PRODUCT_ID:04X}",
        "Ctrl+C to stop | Button numbers and axis names follow the HID descriptor.",
        "",
        f"D-pad: {state['dpad']}",
    ]
    for start in (1, 5, 9):
        lines.append("  ".join(
            f"B{number:02d}: {'DOWN' if state['buttons'][number] else '--':4s}"
            for number in range(start, start + 4)))
    lines.append("")
    for axis in ("X", "Y", "Z", "Rz"):
        value = state["axes"][axis]
        lines.append(f"{axis:>2}: {normalize_axis(value, deadzone):+.3f}"
                     f"  (raw {value:3d})")
    lines.extend((
        "Axes: -1..+1, center 0. Physical stick assignments depend on controller mode.",
        f"Undefined axis byte: {state['undefined_axis']:02X}"
        f" | Vendor byte: {state['vendor']:02X}",
        f"Raw report ({len(state['raw'])} bytes): {state['raw'].hex(' ')}",
    ))
    return "\n".join(lines)


def run(args, hid):
    if args.list:
        devices = list_devices(hid)
        for index, info in enumerate(devices):
            print(f"{index}: {info.get('product_string') or 'MY-POWER joystick'}"
                  f" ({VENDOR_ID:04X}:{PRODUCT_ID:04X})"
                  f" interface={info.get('interface_number', '?')}"
                  f" path={info['path']!r}")
        if not devices:
            print("No MY-POWER 0E8F:0003 joystick found. Check the USB connection.")
        return 0

    terminal = Terminal()
    device = None
    state = None
    unexpected = None
    path = None
    name = ""
    next_scan = 0
    deadline = None if args.duration is None else time.monotonic() + args.duration
    message = "Waiting for MY-POWER 0E8F:0003. Plug in the USB controller."
    try:
        while deadline is None or time.monotonic() < deadline:
            try:
                now = time.monotonic()
                if now >= next_scan:
                    next_scan = now + 1
                    devices = list_devices(hid)
                    if device is not None and not any(
                            info["path"] == path for info in devices):
                        raise OSError("Controller disconnected.")
                    if device is None and args.index < len(devices):
                        info = devices[args.index]
                        device = open_device(hid, info)
                        path = info["path"]
                        name = info.get("product_string") or "MY-POWER joystick"
                        state = None
                        unexpected = None
                        message = "Connected; move a stick or press a button."
                if device is not None:
                    state, unknown = read_state(device, state)
                    if unknown is not None:
                        unexpected = unknown
            except OSError as error:
                if device is not None:
                    device.close()
                device = None
                state = None
                unexpected = None
                next_scan = time.monotonic() + 1
                message = (f"HID: {error}\nWaiting to reconnect. Check USB; close other "
                           "controller apps.\nIf access is denied, check your terminal's "
                           "macOS Input Monitoring permission.")
            text = (snapshot(name, state, args.deadzone) if state is not None
                    else message + "\nCtrl+C to stop.")
            if unexpected is not None:
                text += (f"\nUnsupported report ({len(unexpected)} bytes): "
                         f"{unexpected.hex(' ')}\nExpected 8 bytes; this may be a "
                         "different firmware layout.")
            terminal.show(text)
            delay = 1 / args.rate
            if deadline is not None:
                delay = min(delay, max(0, deadline - time.monotonic()))
            time.sleep(delay)
    finally:
        try:
            if device is not None:
                device.close()
        finally:
            terminal.close()
    return 0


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
