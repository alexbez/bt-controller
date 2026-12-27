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

    def test_header_configured_address(self):
        source = (ROOT / "src/main.cpp").read_text()
        self.assertIn('#include "config.h"', source)
        self.assertIn("constexpr const char* target = config::kDs4Address;", source)
        self.assertIn("monitor::parseAddress(target, address)", source)
        self.assertIn("ps4_l2cap_connect(address)", source)
        self.assertNotIn("Preferences", source)
        self.assertNotIn("settings.", source)

    def test_no_cross_project_or_low_level_includes(self):
        for directory in ("src", "include"):
            for path in (ROOT / directory).iterdir():
                text = path.read_text()
                self.assertNotIn("../esp32", text)
                self.assertNotIn("Bluepad32", text)
                self.assertNotIn('#include "esp_', text)
                # Public SDK APIs are used for logging and Classic discovery.
                for allowed in ("esp_log.h", "esp_gap_bt_api.h"):
                    text = text.replace(f"#include <{allowed}>", "")
                self.assertNotIn("#include <esp_", text)
                self.assertNotIn("freertos/", text)

    def test_ds4_logging_enabled_before_bluetooth(self):
        source = (ROOT / "src/main.cpp").read_text()
        for tag in ("ps4_L2CAP", "ps4_SPP"):
            statement = f'esp_log_level_set("{tag}", ESP_LOG_DEBUG);'
            self.assertIn(statement, source)
            self.assertLess(source.index(statement), source.index("ps4.begin()"))

    def test_page_timeout_and_reconnect_setup(self):
        source = (ROOT / "src/main.cpp").read_text()
        timeout = source.index("bluetooth::requestPageTimeout(config::kPageTimeoutSlots)")
        self.assertLess(source.index("ps4.begin()"), timeout)
        self.assertLess(timeout, source.index("ps4_l2cap_connect(address)"))
        self.assertIn("if (!bluetooth::requestPageTimeout", source)
        self.assertIn("reconnectTimer.reset(millis())", source)
        self.assertIn("reconnectTimer.due(connected, now, config::kReconnectIntervalMs)", source)
        self.assertIn("ps4IsConnected()", source)
        self.assertNotIn("ps4.isConnected()", source)


    def test_discovery_before_connecting(self):
        source = (ROOT / "src/main.cpp").read_text()
        self.assertLess(source.index("ps4.begin()"),
                        source.index("bluetooth::beginDiscovery(address)"))
        setup = source[source.index("void setup()"):source.index("void loop()")]
        self.assertNotIn("ps4_l2cap_connect(", setup)
        self.assertIn("!bluetooth::discoveryBusy() && firstConnectionPending && !connected",
                      source)
        self.assertIn("!bluetooth::discoveryBusy() && !firstConnectionPending", source)
        discovery = (ROOT / "src/bluetooth_discovery.cpp").read_text()
        self.assertIn("ESP_BT_INQ_MODE_GENERAL_INQUIRY", discovery)
        self.assertIn("ESP_BT_GAP_DISCOVERY_STOPPED", discovery)
        self.assertIn("CONFIGURED DS4 MATCH", discovery)
        self.assertIn("esp_err_to_name(result)", discovery)
        callback = discovery[discovery.index("void gapCallback"):discovery.index("bool beginDiscovery")]
        self.assertNotIn("Serial.", callback)


if __name__ == "__main__":
    unittest.main()
