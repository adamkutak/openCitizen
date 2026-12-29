"""A mended model never comes from a coarser file than the one in the game (Tools/unreal/import_mended.py)."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"unreal"))


class MendedGuard(unittest.TestCase):
    def test_a_coarser_file_is_refused(self):
        from import_mended import poorer
        row = dict(triangles=17944, slots=["a"]*11)
        self.assertIn("coarser", poorer(row, dict(NaniteTriangles="30288", Triangles="4543"), 11))
        self.assertIn("coarser", poorer(row, dict(NaniteTriangles="0", Triangles="30288"), 11))
        self.assertIn("fewer paints", poorer(row, dict(NaniteTriangles="17950"), 12))
        self.assertEqual("", poorer(row, dict(NaniteTriangles="17950"), 11))
        self.assertEqual("", poorer({**row, "taken": 1466}, dict(NaniteTriangles="19410"), 11))      # what the mending took out counts as there

    def test_a_row_without_its_count_is_counted(self):
        from import_mended import poorer
        doc = json.dumps(dict(accessors=[dict(count=300)], meshes=[dict(primitives=[dict(indices=0)])])).encode()
        with tempfile.TemporaryDirectory() as where:
            flat = Path(where)/"a.glb"
            flat.write_bytes(b"glTF"+struct.pack("<II", 2, 20+len(doc))+struct.pack("<II", len(doc), 0x4E4F534A)+doc)
            row = dict(asset="/Game/A", flat=flat, slots=["a"])                  # as import_city_mends.py calls swap()
            self.assertEqual("", poorer(row, dict(Triangles="100"), 1))
            self.assertIn("coarser", poorer(row, dict(Triangles="200"), 1))


if __name__ == "__main__":
    unittest.main()
