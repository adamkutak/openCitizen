"""Slabs that close the openings in Port Meridian's floor with nothing below them, one model for each 400 m square.

    Check without an editor: python3 Tools/unreal/import_hole_caps.py
    In the editor:           -ExecutePythonScript=.../Tools/unreal/import_hole_caps.py

Solid: people walk over them. meridian_next_holecaps_v1.json places them; -PriorHoleCaps leaves the holes.
"""
from __future__ import annotations

from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from import_orbital_decks import import_kit, validate_kit  # noqa: E402

SOURCE = HERE.parents[1] / "SourceAssets/generated/loc_kit/meridian_holecaps"
FOLDER = "/Game/Art/Modular/EdgeYards"


def validate():
    return validate_kit(SOURCE, "meridian_holecaps.json", "meridian_quayjoints_v1", FOLDER, r"ew09_holecap_[0-9]{2}", {"ew09_holecap_00"})


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        print("hole caps ok", len(validate()), "meshes")
    else:
        import import_meridian_works as works
        import_kit(unreal, validate(), SOURCE, FOLDER, "mn-holecaps-2", "HoleCaps", structure=works.structure)
