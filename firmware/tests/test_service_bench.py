"""Exercise the service-mode bench (manual FDD and DRV8833 outputs) on the host."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class ServiceBenchTest(unittest.TestCase):
    def test_bench(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-service-") as directory:
            binary = Path(directory) / "service-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/service_bench.cpp"), str(ROOT / "tests/service_bench_test.cpp"),
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
