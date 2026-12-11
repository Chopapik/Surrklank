"""Exercise the running-LED board indicators (hold and LED test) on the host."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class LedBoardsTest(unittest.TestCase):
    def test_boards(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-leds-") as directory:
            binary = Path(directory) / "leds-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/led_boards.cpp"), str(ROOT / "src/service_bench.cpp"),
                            str(ROOT / "tests/led_boards_test.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
