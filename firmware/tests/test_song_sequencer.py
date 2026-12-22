"""Exercise the music player sequencer on the host with a recording output."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class SongSequencerTest(unittest.TestCase):
    def test_sequencer(self):
        with tempfile.TemporaryDirectory(prefix="surrklank-song-") as directory:
            binary = Path(directory) / "song-test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"),
                            str(ROOT / "src/song_sequencer.cpp"),
                            str(ROOT / "tests/song_sequencer_test.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    unittest.main()
