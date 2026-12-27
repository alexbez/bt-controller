"""Exercise the installed DS4-32 C source against mocked SDK/L2CAP services."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
LIBRARY = ROOT / ".pio/libdeps/lilygo-t-display/DS4-32/src"


class L2capHandshakeTests(unittest.TestCase):
    def test_real_dependency_handshake(self):
        self.run_handshake()

    def test_handshake_with_sanitizers(self):
        self.run_handshake(("-fsanitize=address,undefined", "-fno-omit-frame-pointer"))

    def test_saved_patch_matches_dependency(self):
        patcher = shutil.which("patch")
        source = LIBRARY / "ps4_l2cap.c"
        if not patcher or not source.exists():
            self.skipTest("Requires patch and installed DS4-32 dependency")
        # Upstream sources use CRLF; text-mode normalization breaks patching.
        patch = (ROOT / "patches/ds4-32-2.2.0-l2cap.patch").read_bytes()
        with tempfile.TemporaryDirectory() as directory:
            temporary = Path(directory)
            (temporary / "src").mkdir()
            copied = temporary / "src/ps4_l2cap.c"
            copied.write_bytes(source.read_bytes())
            for reverse in (True, False):
                args = [patcher, "--batch", "--fuzz=0", "-p1", "-d", str(temporary)]
                if reverse:
                    args.append("-R")
                result = subprocess.run(args, input=patch, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(copied.read_bytes(), source.read_bytes())

    def run_handshake(self, extra_flags=()):
        compiler = shutil.which("cc")
        source = LIBRARY / "ps4_l2cap.c"
        if not compiler or not source.exists():
            self.skipTest("Requires a C compiler and installed DS4-32 dependency")
        with tempfile.TemporaryDirectory() as directory:
            temporary = Path(directory)
            for header in ("sdkconfig.h", "esp_bt.h", "esp_bt_main.h",
                           "esp_gap_bt_api.h", "esp_heap_caps.h"):
                (temporary / header).write_text("#pragma once\n")
            (temporary / "esp_log.h").write_text(
                "#pragma once\n"
                "void host_log(const char*, const char*, ...);\n"
                "#define ESP_LOGE(...) host_log(__VA_ARGS__)\n"
                "#define ESP_LOGW(...) host_log(__VA_ARGS__)\n"
                "#define ESP_LOGI(...) host_log(__VA_ARGS__)\n"
                "#define ESP_LOGD(...) host_log(__VA_ARGS__)\n")
            executable = temporary / "l2cap_tests"
            compiled = subprocess.run(
                [compiler, "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-parameter", "-DARDUINO_ARCH_ESP32",
                 *extra_flags,
                 f'-DDS4_L2CAP_SOURCE="{source}"',
                 "-I", str(temporary), "-I", str(LIBRARY),
                 str(ROOT / "tests/l2cap_runner.c"), "-o", str(executable)],
                capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
