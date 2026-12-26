import contextlib
import io
import struct
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import ds4_monitor as monitor
from ds4_reports import battery_status, parse_report


def make_report(bluetooth=False, touch_count=1):
    report = bytearray(78 if bluetooth else 64)
    offset = 3 if bluetooth else 1
    report[0] = 0x11 if bluetooth else 0x01
    if bluetooth:
        report[1] = 0x80
    report[offset:offset + 4] = bytes((128, 128, 0, 255))
    report[offset + 4] = 0x28  # Cross, centered D-pad.
    report[offset + 6] = 0x02  # Touchpad click.
    report[offset + 7] = 255
    struct.pack_into("<hhh", report, offset + 12, -32768, 16, 32767)
    struct.pack_into("<hhh", report, offset + 18, 8192, -8192, 0)
    report[offset + 29] = 7
    report[offset + 32] = touch_count
    for frame in range(touch_count):
        start = offset + 33 + frame * 9
        for slot, (x, y, contact) in enumerate(
            ((1919 - frame, 941, frame + 3), (900, 450, 0x84))
        ):
            pos = start + 1 + slot * 4
            report[pos:pos + 4] = bytes(
                (contact, x & 255, (x >> 8) | ((y & 15) << 4), y >> 4))
    return report


class MonitorTests(unittest.TestCase):
    def test_terminal_clears_each_line_when_direction_shrinks(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            terminal = monitor.Terminal()
            terminal.interactive = True
            terminal.show("D-pad: center\nL2: 100.0%")
            output.seek(0)
            output.truncate(0)
            terminal.show("D-pad: up\nL2:   0.0%")
        self.assertEqual(
            output.getvalue(),
            "\033[H\033[2KD-pad: up\n\033[2KL2:   0.0%\033[J")

    def test_terminal_skips_unchanged_text(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            terminal = monitor.Terminal()
            terminal.interactive = True
            terminal.show("D-pad: center")
            first_frame = output.getvalue()
            terminal.show("D-pad: center")
        self.assertEqual(output.getvalue(), first_frame)

    def test_noninteractive_terminal_has_no_escape_sequences(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            terminal = monitor.Terminal()
            terminal.interactive = False
            terminal.show("D-pad: center")
            terminal.show("D-pad: up")
        self.assertEqual(output.getvalue(), "D-pad: center\n\nD-pad: up\n\n")

    def test_signed_axis_endpoints(self):
        self.assertEqual(monitor.normalize_axis(0), -1)
        self.assertEqual(monitor.normalize_axis(255), 1)
        self.assertEqual(monitor.normalize_axis(128), 0)

    def test_deadzone(self):
        self.assertEqual(monitor.normalize_axis(130, 0.05), 0)
        self.assertGreater(monitor.normalize_axis(192, 0.05), 0.4)

    def test_invalid_arguments(self):
        for args in (["--rate", "0"], ["--rate", "nan"], ["--rate", "inf"],
                     ["--deadzone", "1"], ["--deadzone", "nan"],
                     ["--index", "-1"]):
            with self.subTest(args=args), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit):
                    monitor.parse_args(args)

    def test_usb_and_bluetooth_offsets(self):
        usb = parse_report(make_report())
        bt = parse_report(make_report(bluetooth=True))
        self.assertIn("Bluetooth", bt.pop("transport"))
        usb.pop("transport")
        self.assertEqual(usb, bt)
        self.assertEqual(usb["gyro"], (-32768, 16, 32767))
        self.assertEqual(usb["accel"], (8192, -8192, 0))
        self.assertTrue(usb["buttons"]["Cross"])
        self.assertFalse(usb["buttons"]["Square"])
        self.assertTrue(usb["buttons"]["Touchpad click"])
        self.assertEqual(usb["dpad"], "center")

    def test_battery_states(self):
        for status, percent, label in (
            (0, 5, "discharging"), (7, 75, "discharging"),
            (10, 100, "discharging"), (0x13, 35, "charging"),
            (0x1A, 100, "charging"), (0x1B, 100, "full"),
            (0x1E, None, "unknown"), (0x1F, None, "unknown"),
        ):
            with self.subTest(status=status):
                result = battery_status(status)
                self.assertEqual(result["percent"], percent)
                self.assertEqual(result["status"], label)
                self.assertEqual(result["cable"], bool(status & 0x10))

    def test_touch_coordinates_and_release(self):
        touches = parse_report(make_report())["touches"]
        self.assertEqual(touches[0], {"active": True, "id": 3, "x": 1919, "y": 941})
        self.assertEqual(touches[1], {"active": False, "id": 4, "x": 900, "y": 450})

    def test_latest_touch_frame(self):
        for bluetooth, count in ((False, 3), (True, 4)):
            with self.subTest(bluetooth=bluetooth):
                report = make_report(bluetooth, count)
                self.assertEqual(parse_report(report)["touches"][0]["id"], count + 2)

    def test_both_fingers(self):
        report = make_report()
        report[39] &= 0x7F  # Second contact's active-low presence bit.
        self.assertTrue(all(t["active"] for t in parse_report(report)["touches"]))

    def test_no_touch_update(self):
        self.assertIsNone(parse_report(make_report(touch_count=0))["touches"])

    def test_preserve_touch_between_frames(self):
        device = Mock()
        device.read.side_effect = [make_report(), make_report(touch_count=0), []]
        state, received = monitor.read_state(device, None)
        self.assertTrue(received)
        self.assertEqual(state["touches"][0]["x"], 1919)

    def test_basic_report(self):
        report = bytes(make_report()[:10])
        state = parse_report(report)
        self.assertTrue(state["buttons"]["Cross"])
        self.assertIsNone(state["battery"])
        self.assertIsNone(state["gyro"])
        self.assertIsNone(state["touches"])
        self.assertIn("unavailable", monitor.snapshot("DS4", state, 0.05))

    def test_invalid_reports(self):
        invalid_count = make_report()
        invalid_count[33] = 4
        no_hid_data = make_report(True)
        no_hid_data[1] = 0
        for report in (b"", b"\x99" * 78, make_report()[:20],
                       make_report(True)[:77], invalid_count, no_hid_data):
            with self.subTest(report=bytes(report[:4])):
                self.assertIsNone(parse_report(report))

    def test_list_filters_interfaces(self):
        hid = SimpleNamespace(enumerate=lambda *args: [
            {"product_id": 0x05C4, "usage_page": 1, "usage": 5},
            {"product_id": 0x09CC, "usage_page": 1, "usage": 5},
            {"product_id": 0x05C4, "usage_page": 0xFF00, "usage": 1},
            {"product_id": 0x0CE6, "usage_page": 1, "usage": 5},
        ])
        self.assertEqual(len(monitor.list_devices(hid)), 2)

    def test_named_snapshot(self):
        text = monitor.snapshot("DS4", parse_report(make_report()), 0.05)
        self.assertIn("Cross: DOWN", text)
        self.assertIn("Circle: --", text)
        self.assertIn("L2: 100.0%", text)
        self.assertIn("R2:   0.0%", text)
        self.assertIn("~75%", text)
        self.assertIn("deg/s", text)
        self.assertIn("uncalibrated", text)
        self.assertIn("Finger 1: DOWN", text)
        self.assertIn("Finger 2: --", text)

    def test_button_labels_stay_fixed_when_pressed_and_released(self):
        state = parse_report(make_report())
        state["buttons"] = dict.fromkeys(state["buttons"], False)
        released = monitor.snapshot("DS4", state, 0.05).splitlines()
        positions = {}
        for label in state["buttons"]:
            marker = f"{label}: "
            row = next(i for i, line in enumerate(released) if marker in line)
            positions[label] = (row, released[row].index(marker))
        for pressed in state["buttons"]:
            with self.subTest(button=pressed):
                state["buttons"][pressed] = True
                lines = monitor.snapshot("DS4", state, 0.05).splitlines()
                for label, (row, column) in positions.items():
                    self.assertEqual(lines[row].index(f"{label}: "), column)
                    self.assertEqual(len(lines[row]), len(released[row]))
                state["buttons"][pressed] = False
                self.assertEqual(
                    monitor.snapshot("DS4", state, 0.05).splitlines(), released)

    def test_extended_request_failure_keeps_device_open(self):
        device = Mock()
        device.get_feature_report.side_effect = OSError("unsupported")
        hid = SimpleNamespace(device=lambda: device)
        opened, warning = monitor.open_device(hid, {"path": b"ds4"})
        self.assertIs(opened, device)
        self.assertIsNotNone(warning)
        device.close.assert_not_called()

    def test_open_failure_closes_handle(self):
        device = Mock()
        device.open_path.side_effect = OSError("permission")
        with self.assertRaises(OSError):
            monitor.open_device(SimpleNamespace(device=lambda: device), {"path": b"ds4"})
        device.close.assert_called_once()

    def test_disconnect_closes_handle_and_clears_display(self):
        device = Mock()
        info = {"path": b"ds4", "product_id": 0x05C4}
        with patch.object(monitor, "list_devices", return_value=[info]), \
                patch.object(monitor, "open_device", return_value=(device, None)), \
                patch.object(monitor, "read_state", side_effect=OSError("disconnected")), \
                patch.object(monitor, "Terminal") as terminal, \
                patch.object(monitor.time, "sleep", side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):
                monitor.run(monitor.parse_args([]), Mock())
        device.close.assert_called_once()
        text = terminal.return_value.show.call_args.args[0]
        self.assertIn("disconnected", text)
        self.assertIn("Waiting to reconnect", text)
        self.assertNotIn("Battery:", text)

    def test_interrupt_closes_device(self):
        device = Mock()
        hid = Mock()
        info = {"path": b"ds4", "product_id": 0x05C4}
        with patch.object(monitor, "list_devices", return_value=[info]), \
                patch.object(monitor, "open_device", return_value=(device, None)), \
                patch.object(monitor, "read_state", side_effect=KeyboardInterrupt), \
                patch.object(monitor, "Terminal"):
            with self.assertRaises(KeyboardInterrupt):
                monitor.run(monitor.parse_args([]), hid)
        device.close.assert_called_once()


if __name__ == "__main__":
    unittest.main()
