"""Static guards for dense street crowd performance.

These checks protect the profiling and instancing seams that a frame
capture relies on. They do not replace a capture on target hardware.
"""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
FAR_CROWD = ROOT / "Source/SpaceGame/Private/SpaceFarCrowd.cpp"


class DenseStreetPerfTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = FAR_CROWD.read_text(encoding="utf-8")

    def test_far_crowd_keeps_profiler_scopes(self):
        self.assertIn("TRACE_CPUPROFILER_EVENT_SCOPE", self.source)
        self.assertIn("FarCrowd_Tick", self.source)
        self.assertIn("FarCrowd_Rebuild", self.source)

    def test_far_crowd_keeps_parallel_transform_work(self):
        self.assertIn("ParallelFor", self.source)
        self.assertIn("InstancedSkinnedMeshComponent", self.source)

    def test_far_crowd_count_stays_bounded(self):
        self.assertIn("2000", self.source)


if __name__ == "__main__":
    unittest.main()
