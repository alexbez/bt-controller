"""Compile the actual screen renderer against a bounds-checking mock display."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class DisplayLayoutTests(unittest.TestCase):
    def test_large_text_fits_all_pages(self):
        compiler = shutil.which("c++")
        library = ROOT / ".pio/libdeps/lilygo-t-display/DS4-32/src"
        if not compiler or not (library / "ps4.h").exists():
            self.skipTest("Requires a C++ compiler and installed DS4-32 headers")
        source = (ROOT / "src/main.cpp").read_text()
        renderer = source[source.index("const char* direction("):source.index("void telemetry(")]
        with tempfile.TemporaryDirectory() as directory:
            temporary = Path(directory)
            (temporary / "renderer_under_test.hpp").write_text(renderer)
            binary = temporary / "display_tests"
            compiled = subprocess.run(
                [compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(ROOT / "include"), "-I", str(library), "-I", str(temporary),
                 str(ROOT / "tests/display_runner.cpp"), "-o", str(binary)],
                capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
