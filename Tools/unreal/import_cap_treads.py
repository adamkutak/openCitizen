"""Treads for the high steps beside the slabs that close the openings in Port Meridian's floor. Seven lengths, 50 cm to 4 m, and four fitted kerb stones that close a slot.

    Check without an editor: python3 Tools/unreal/import_cap_treads.py
    In the editor:           -ExecutePythonScript=.../Tools/unreal/import_cap_treads.py

Solid: people walk over them. meridian_next_holecaps_v1.json places them with the slabs; -PriorHoleCaps leaves out both.
"""
from __future__ import annotations

from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from import_orbital_decks import import_kit, validate_kit  # noqa: E402

SOURCE = HERE.parents[1] / "SourceAssets/generated/loc_kit/meridian_captreads"
FOLDER = "/Game/Art/Modular/EdgeYards"


def validate():
    return validate_kit(SOURCE, "meridian_captreads.json", "meridian_quayjoints_v1", FOLDER, r"ew12_(tread_[0-9]{3}|stone_[0-9])", {"ew12_tread_050", "ew12_stone_1"})


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        print("cap treads ok", len(validate()), "meshes")
    else:
        import import_meridian_works as works
        import_kit(unreal, validate(), SOURCE, FOLDER, "mn-captreads-1", "CapTreads", structure=works.structure)
