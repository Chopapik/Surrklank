"""Exercise the LSM Laboratory engine (wave-drive steppers) on the host."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class LsmEngineTest(unittest.TestCase):
    def test_engine(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-lsm-") as directory:
            binary = Path(directory) / "lsm-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/lsm_engine.cpp"), str(ROOT / "src/service_bench.cpp"),
                            str(ROOT / "tests/lsm_engine_test.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
