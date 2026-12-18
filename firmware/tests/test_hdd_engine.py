"""Exercise the HDD Laboratory engine (tones, hits and beats) on the host."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class HddEngineTest(unittest.TestCase):
    def test_engine(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-hdd-") as directory:
            binary = Path(directory) / "hdd-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/hdd_engine.cpp"),
                            str(ROOT / "tests/hdd_engine_test.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
