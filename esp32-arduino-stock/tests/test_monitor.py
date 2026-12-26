"""Portable logic and dependency policy tests; no board or downloads needed."""
import configparser
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class StockArduinoMonitorTests(unittest.TestCase):
    def test_portable_logic(self):
        compiler = shutil.which("c++")
        if not compiler:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / "monitor_tests"
            compiled = subprocess.run(
                [compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(ROOT / "include"),
                 str(ROOT / "tests/monitor_runner.cpp"), "-o", str(executable)],
                capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_registry_only_configuration(self):
        config = configparser.ConfigParser()
        config.read(ROOT / "platformio.ini")
        env = config["env:lilygo-t-display"]
        self.assertEqual(env["framework"], "arduino")
        self.assertEqual(env["platform"], "espressif32")
        self.assertEqual(env["board"], "lilygo-t-display")
        self.assertEqual(set(env["lib_deps"].split()),
                         {"satyaand/DS4-32", "bodmer/TFT_eSPI"})
        self.assertNotIn("platform_packages", env)
        self.assertNotIn("extra_scripts", env)

    def test_no_cross_project_or_low_level_includes(self):
        for directory in ("src", "include"):
            for path in (ROOT / directory).iterdir():
                text = path.read_text()
                self.assertNotIn("../esp32", text)
                self.assertNotIn("Bluepad32", text)
                self.assertNotIn('#include "esp_', text)
                self.assertNotIn("#include <esp_", text)
                self.assertNotIn("freertos/", text)


if __name__ == "__main__":
    unittest.main()
