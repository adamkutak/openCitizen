"""Nobody wades through a flight of steps: 15, 18 and 21 cm risers, up and down, walking and running, straight and at a slant, nor sinks before the lowest step of the real ones."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class TestStairTreads(unittest.TestCase):
    @unittest.skipUnless(shutil.which("c++"), "C++20 compiler unavailable")
    def test_flights(self):
        source = Path(__file__).with_name("stair_treads.cpp")
        private = source.resolve().parents[2] / "Source/SpaceGame/Private"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "treads"
            subprocess.run(["c++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", private, source, "-o", exe], check=True)
            done = subprocess.run([exe, source.with_name("stair_foot.txt")], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout+done.stderr)
            print(done.stdout.strip())


if __name__ == "__main__":
    unittest.main()
