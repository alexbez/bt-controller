"""Compile the actual firmware decoder on the host and compare it with Python."""
import json
from pathlib import Path
import random
import shutil
import subprocess
import tempfile
import unittest

from ds4_monitor import normalize_axis
from ds4_reports import parse_report
from test_ds4_monitor import make_report


class Esp32ReportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which("c++")
        if not compiler:
            raise unittest.SkipTest("C++ compiler unavailable")
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.runner = str(Path(cls.temp.name) / "report_runner")
        source = Path(__file__).parent / "esp32/tests/report_runner.cpp"
        result = subprocess.run(
            [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
             str(source), "-o", cls.runner], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f"C++ decoder compilation failed:\n{result.stderr}")

    def compare_reports(self, reports):
        result = subprocess.run(
            [self.runner], input="\n".join(bytes(r).hex() for r in reports) + "\n",
            text=True, capture_output=True, check=True)
        decoded = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual(len(decoded), len(reports))
        previous = None
        for report, actual in zip(reports, decoded):
            expected = parse_report(report)
            if expected is None:
                self.assertIsNone(actual)
                continue
            self.assertIsNotNone(actual)
            for key in ("sticks", "triggers"):
                self.assertEqual(actual[key], list(expected[key]))
            offset = 3 if 0x11 <= report[0] <= 0x19 else 1
            self.assertEqual(actual["buttons"], list(report[offset + 4:offset + 7]))
            self.assertEqual(actual["hat"], report[offset + 4] & 15)
            for axis, raw in zip(actual["axes"], expected["sticks"]):
                self.assertAlmostEqual(axis, normalize_axis(raw, 0.05), places=5)
            battery = expected["battery"]
            self.assertEqual(bool(actual["extended"]), battery is not None)
            if battery is not None:
                self.assertEqual(actual["percent"], battery["percent"]
                                 if battery["percent"] is not None else -1)
                self.assertEqual(actual["status"], battery["status"])
                self.assertEqual(actual["cable"], battery["cable"])
                for key in ("gyro", "accel"):
                    self.assertEqual(actual[key], list(expected[key]))
                if expected["touches"] is None and previous:
                    expected["touches"] = previous["touches"]
            self.assertEqual(actual["touches"], expected["touches"])
            previous = expected

    def test_report_modes_and_touch_retention(self):
        reports = [make_report(True, 0), make_report(True, 4),
                   make_report(True, 0), make_report(False, 3)]
        release = make_report(True)
        release[37] |= 0x80
        reports.extend([release, bytes(make_report()[:10]), make_report(True, 0)])
        self.compare_reports(reports)

    def test_invalid_reports_and_state_retention(self):
        invalid_count = make_report(True)
        invalid_count[35] = 5
        missing_flag = make_report(True)
        missing_flag[1] = 0
        self.compare_reports([make_report(True), b"", b"\x99" * 78,
                              invalid_count, missing_flag,
                              make_report(True, 0)])
        self.compare_reports([bytes(make_report(True)[:n]) for n in range(78)])

    def test_randomized_reports_match_python(self):
        rng = random.Random(42)
        reports = []
        for _ in range(500):
            bluetooth = bool(rng.randrange(2))
            report = bytearray(rng.randbytes(78 if bluetooth else 64))
            report[0] = rng.randrange(0x11, 0x1A) if bluetooth else 1
            offset = 3 if bluetooth else 1
            if bluetooth:
                report[1] |= 0x80
            report[offset + 32] = rng.randrange(5 if bluetooth else 4)
            reports.append(report)
        self.compare_reports(reports)

    def test_all_battery_codes_and_axis_endpoints(self):
        reports = []
        for code in range(32):
            report = make_report(True)
            report[32] = code
            report[3:7] = bytes((0, 128, 255, 130))
            reports.append(report)
        self.compare_reports(reports)


if __name__ == "__main__":
    unittest.main()
