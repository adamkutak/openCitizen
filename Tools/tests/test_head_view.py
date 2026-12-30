"""Nobody looks into the open collar of their own body: changing the view, and bending over a crate."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class TestHeadView(unittest.TestCase):
    @unittest.skipUnless(shutil.which("c++"), "C++20 compiler unavailable")
    def test_view(self):
        source = Path(__file__).with_name("head_view.cpp")
        private = source.resolve().parents[2] / "Source/SpaceGame/Private"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "view"
            subprocess.run(["c++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", private, "-I", private.parent / "Public", source, "-o", exe], check=True)
            done = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout+done.stderr)
            print(done.stdout.strip())


if __name__ == "__main__":
    unittest.main()
