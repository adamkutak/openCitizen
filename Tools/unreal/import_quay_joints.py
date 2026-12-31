"""Floor, parapet and pier that close the open joints of Port Meridian's quay wall. Two joints' floors to a model (under 128 triangles), the piers by 400 m squares:
one large, scattered model was thinned out in the shadow maps and threw false shadows across the promenade.

    Check without an editor: python3 Tools/unreal/import_quay_joints.py
    In the editor:           -ExecutePythonScript=.../Tools/unreal/import_quay_joints.py

Solid: people walk over them. meridian_next_quayjoints_v1.json places them; -PriorQuayJoints leaves the holes.
"""
from __future__ import annotations

from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from import_orbital_decks import import_kit, validate_kit  # noqa: E402

SOURCE = HERE.parents[1] / "SourceAssets/generated/loc_kit/meridian_quaybends"
FOLDER = "/Game/Art/Modular/EdgeYards"


def validate():
    return validate_kit(SOURCE, "meridian_quayjoints.json", "meridian_quayjoints_v1", FOLDER, r"ew07_quay(floor|pier)_[0-9]{2}", {"ew07_quayfloor_00", "ew07_quaypier_00"})


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        print("quay joints ok", len(validate()), "meshes")
    else:
        import import_meridian_works as works
        import_kit(unreal, validate(), SOURCE, FOLDER, "mn-quayjoints-2", "QuayJoints", structure=works.structure)
