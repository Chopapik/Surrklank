"""Decode FFF3 song plan uploads on the host, as the ESP32 does."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class SongPlanTest(unittest.TestCase):
    def test_plan(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-plan-") as directory:
            binary = Path(directory) / "plan-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/song_plan.cpp"), str(ROOT / "src/song_sequencer.cpp"),
                            str(ROOT / "tests/song_plan_test.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
