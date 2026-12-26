import contextlib
import io
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import mypower_monitor as monitor
from mypower_reports import DPAD, normalize_axis, parse_report


NEUTRAL = bytes.fromhex("80 80 80 80 00 0f 00 00")


class ReportTests(unittest.TestCase):
    def test_observed_neutral_report(self):
        state = parse_report(NEUTRAL)
        self.assertEqual(state["axes"], {"Z": 128, "Rz": 128, "X": 128, "Y": 128})
        self.assertEqual(state["dpad"], "center")
        self.assertFalse(any(state["buttons"].values()))
        self.assertEqual(state["raw"], NEUTRAL)

    def test_axis_order_and_vendor_fields(self):
        state = parse_report(bytes.fromhex("00 ff 40 c0 ab 0f 00 cd"))
        self.assertEqual(state["axes"], {"Z": 0, "Rz": 255, "X": 64, "Y": 192})
        self.assertEqual(state["undefined_axis"], 0xAB)
        self.assertEqual(state["vendor"], 0xCD)

    def test_hat_values(self):
        for hat in range(16):
            report = bytearray(NEUTRAL)
            report[5] = hat
            self.assertEqual(parse_report(report)["dpad"],
                             DPAD[hat] if hat < 8 else "center")

    def test_each_button_and_packed_hat(self):
        for button in range(1, 13):
            with self.subTest(button=button):
                report = bytearray(NEUTRAL)
                bits = 1 << (button - 1)
                report[5] = ((bits & 15) << 4) | 2
                report[6] = bits >> 4
                state = parse_report(report)
                self.assertEqual(state["dpad"], "right")
                self.assertEqual([n for n, down in state["buttons"].items() if down],
                                 [button])

    def test_all_buttons(self):
        self.assertTrue(all(parse_report(bytes.fromhex(
            "80 80 80 80 00 ff ff 00"))["buttons"].values()))

    def test_reject_other_layouts(self):
        for report in (b"", NEUTRAL[:-1], b"\x01" + NEUTRAL, bytes(64)):
            self.assertIsNone(parse_report(report))

    def test_normalization(self):
        for raw, expected in ((0, -1), (128, 0), (255, 1)):
            self.assertEqual(normalize_axis(raw), expected)
        self.assertEqual(normalize_axis(130, 0.05), 0)


class MonitorTests(unittest.TestCase):
    def test_invalid_arguments(self):
        for args in (["--index", "-1"], ["--rate", "0"], ["--rate", "121"],
                     ["--rate", "nan"], ["--deadzone", "1"],
                     ["--deadzone", "-1"], ["--deadzone", "nan"],
                     ["--duration", "0"], ["--duration", "inf"]):
            with self.subTest(args=args), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit):
                    monitor.parse_args(args)

    def test_device_filter(self):
        joystick = {"usage_page": 1, "usage": 4}
        hid = Mock()
        hid.enumerate.return_value = [joystick, {"usage_page": 0xFF00, "usage": 1}]
        self.assertEqual(monitor.list_devices(hid), [joystick])
        hid.enumerate.assert_called_once_with(0x0E8F, 0x0003)

    def test_open_failure_closes_handle(self):
        device = Mock()
        device.open_path.side_effect = OSError("denied")
        with self.assertRaises(OSError):
            monitor.open_device(SimpleNamespace(device=lambda: device), {"path": b"usb"})
        device.close.assert_called_once()

    def test_open_is_input_only(self):
        device = Mock()
        monitor.open_device(SimpleNamespace(device=lambda: device), {"path": b"usb"})
        device.set_nonblocking.assert_called_once_with(1)
        device.write.assert_not_called()
        device.get_feature_report.assert_not_called()
        device.send_feature_report.assert_not_called()

    def test_idle_preserves_state(self):
        device = Mock()
        device.read.return_value = []
        previous = parse_report(NEUTRAL)
        state, unexpected = monitor.read_state(device, previous)
        self.assertIs(state, previous)
        self.assertIsNone(unexpected)

    def test_drain_keeps_latest_and_reports_unknown_layout(self):
        device = Mock()
        pressed = bytes.fromhex("80 80 80 80 00 1f 00 00")
        device.read.side_effect = [NEUTRAL, pressed, [1, 2], []]
        state, unexpected = monitor.read_state(device, None)
        self.assertTrue(state["buttons"][1])
        self.assertEqual(unexpected, b"\x01\x02")

    def test_drain_is_bounded(self):
        device = Mock()
        device.read.return_value = NEUTRAL
        monitor.read_state(device, None)
        self.assertEqual(device.read.call_count, 256)

    def test_snapshot(self):
        text = monitor.snapshot("2In1 USB Joystick", parse_report(NEUTRAL), 0.05)
        for label in ("0E8F:0003", "D-pad: center", "B12:", "Raw report (8 bytes)",
                      "80 80 80 80 00 0f 00 00", "Vendor byte: 00"):
            self.assertIn(label, text)

    def test_disconnect_clears_state(self):
        device = Mock()
        info = {"path": b"usb"}
        with patch.object(monitor, "list_devices", return_value=[info]), \
                patch.object(monitor, "open_device", return_value=device), \
                patch.object(monitor, "read_state", side_effect=OSError("unplugged")), \
                patch.object(monitor, "Terminal") as terminal, \
                patch.object(monitor.time, "sleep", side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):
                monitor.run(monitor.parse_args([]), Mock())
        device.close.assert_called_once()
        text = terminal.return_value.show.call_args.args[0]
        self.assertIn("Waiting to reconnect", text)
        self.assertNotIn("Raw report", text)

    def test_enumeration_detects_silent_unplug(self):
        device = Mock()
        info = {"path": b"usb"}
        with patch.object(monitor, "list_devices", side_effect=[[info], []]), \
                patch.object(monitor, "open_device", return_value=device), \
                patch.object(monitor, "read_state", return_value=(parse_report(NEUTRAL), None)), \
                patch.object(monitor, "Terminal") as terminal, \
                patch.object(monitor.time, "monotonic", side_effect=[0, 2, 2]), \
                patch.object(monitor.time, "sleep", side_effect=[None, KeyboardInterrupt]):
            with self.assertRaises(KeyboardInterrupt):
                monitor.run(monitor.parse_args([]), Mock())
        device.close.assert_called_once()
        self.assertIn("disconnected", terminal.return_value.show.call_args.args[0])

    def test_interrupt_closes_handle(self):
        device = Mock()
        with patch.object(monitor, "list_devices", return_value=[{"path": b"usb"}]), \
                patch.object(monitor, "open_device", return_value=device), \
                patch.object(monitor, "read_state", side_effect=KeyboardInterrupt), \
                patch.object(monitor, "Terminal") as terminal:
            with self.assertRaises(KeyboardInterrupt):
                monitor.run(monitor.parse_args([]), Mock())
        device.close.assert_called_once()
        terminal.return_value.close.assert_called_once()

    def test_duration_expires_without_waiting(self):
        with patch.object(monitor.time, "monotonic", side_effect=[0, 2]), \
                patch.object(monitor, "list_devices") as scan:
            self.assertEqual(monitor.run(monitor.parse_args(["--duration", "1"]), Mock()), 0)
        scan.assert_not_called()


if __name__ == "__main__":
    unittest.main()
