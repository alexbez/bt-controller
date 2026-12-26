"""Compile the real Arduino monitor against host mocks and test its lifecycle."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class Esp32ArduinoTests(unittest.TestCase):
    def test_monitor_lifecycle_and_telemetry(self):
        compiler = shutil.which("c++")
        if not compiler:
            self.skipTest("C++ compiler unavailable")
        root = Path(__file__).resolve().parent
        tests = root / "esp32-arduino/tests"
        with tempfile.TemporaryDirectory() as directory:
            include = Path(directory)
            # Arduino.h loads all mocks before the monitor's extern "C" block.
            (include / "Arduino.h").write_text(
                f'#include "{tests / "mock_platform.hpp"}"\n')
            for header in ("Bluepad32.h", "TFT_eSPI.h", "btstack_run_loop.h", "uni.h",
                           "freertos/FreeRTOS.h", "freertos/queue.h"):
                path = include / header
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text("#pragma once\n")
            runner = include / "monitor_runner"
            compiled = subprocess.run(
                [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-I", str(include), str(tests / "monitor_runner.cpp"),
                 "-o", str(runner)], capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            result = subprocess.run([str(runner)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
