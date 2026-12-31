"""Acceptance guards for the Halcyon remake pipeline.

Visual approval still needs one snapshot from the engine. These checks
only protect the builder, import and reference seams used for review.
"""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]


class HalcyonAcceptanceTests(unittest.TestCase):
    def test_refit_builder_and_import_exist(self):
        self.assertTrue((ROOT / "Tools/blender/build_halcyon_refit.py").is_file())
        self.assertTrue((ROOT / "Tools/unreal/import_halcyon_refit.py").is_file())

    def test_refit_tests_exist(self):
        self.assertTrue((ROOT / "Tools/tests/test_halcyon_refit.py").is_file())

    def test_builder_keeps_halcyon_identity(self):
        builder = (ROOT / "Tools/blender/build_halcyon_refit.py").read_text(encoding="utf-8")
        self.assertIn("Halcyon", builder)


if __name__ == "__main__":
    unittest.main()
