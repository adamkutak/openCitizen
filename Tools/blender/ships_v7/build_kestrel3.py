#!/usr/bin/env python3
"""Build the Kestrel in layered armour: python3 Tools/blender/ships_v7/build_kestrel3.py. Writes SourceAssets/generated/ships_v7/kestrel_mk3.

Rooms, seats, cockpits and glass of the square one (build_kestrel_square.py) inside the plates of kestrel3_hull.py, on the legs of kestrel3_gear.py. Her outer
paints read the wear in the vertex colours, as the armoured Wyvern's do.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apart      # noqa: E402
import build_kestrel_square as square      # noqa: E402
import fighter3_dash as dash      # noqa: E402
import shrike_cockpit as cockpit      # noqa: E402
import kestrel3_gear as gear      # noqa: E402
import kestrel3_hull as hull      # noqa: E402
import wyvern3_backs as backs      # noqa: E402
from wyvern_refit_mesh import Glb      # noqa: E402

SEEN = Path(__file__).resolve().parent/"kestrel3_backs.json"
OUTPUT = square.yard.YARD/"kestrel_mk3"
# Chalk grey plates on blue-black, dark metal between them, and a dry mustard yellow where a hand's breadth of colour is enough.
PALETTE = {**square.PALETTE, "Pad": ("45352a", .80, .0), "Ash": ("85877f", .54, .08), "Slate": ("343a3c", .60, .12), "Stone": ("505655", .50, .45), "Graphite": ("2a2e31", .60, .15), "Carbon": ("242729", .55, .35), "Gun": ("303234", .34, .90),
           "Worn": ("8b8d8d", .34, .92), "Steel": ("9ba0a3", .28, 1.), "Fastener": ("565b5e", .42, .80), "Ochre": ("8e7430", .50, .15), "Skid": ("4c5250", .50, .35), "Straw": ("63584a", .40, .75), "Blued": ("3a4150", .38, .78),
           "Hood": ("222324", .94, .0), "Thread": ("6a6456", .90, .0), "Mark": ("b4ae9e", .75, .0), "Faint": ("b98f5e", .50, .0)}

# A few triangles each, and hardly to be told apart: as one they leave the hull under the 64 materials that Nanite takes.
SAME = {"TYK_Fastener": "TYK_Steel", "TYK_Grip": "TYK_Pad", "KES7_va_chrome_rod": "KES7_va_titanium_bare", "KES7_va_copper_coil": "KES7_va_pipe_power_gold", "KES7_va_alcantara_stitch": "TYK_Dark", "KES7_va_alcantara_dark": "TYK_Dark"}


def merge(doc):
    names = [m["name"] for m in doc.doc["materials"]]
    for part in (p for mesh in doc.doc["meshes"] for p in mesh["primitives"]):
        if names[part["material"]] in SAME:
            part["material"] = names.index(SAME[names[part["material"]]])


NEST = "folded"          # (the square interior of fighter3_nest.py; "" the one before)


def build(output=OUTPUT):
    kept, cockpit.DRESS, cockpit.NEST = (cockpit.DRESS, cockpit.NEST), dash.kestrel, NEST
    try:
        made = square.yard.build(output, hull, "kestrel_mk3", PALETTE, live=True, moves=square.ENDS)
    finally:
        cockpit.DRESS, cockpit.NEST = kept
    for name in gear.LEGS:
        leg = hull.Outside().add(gear.placed(name))
        doc = Glb()
        leg.add_to(doc, "kestrel_mk3_"+name, PALETTE)
        doc.write(output/f"parts/kestrel_v7_{name}.glb")
    path = output/"kestrel_mk3.glb"
    doc = Glb(path)
    merge(doc)
    # What can be seen from behind gets a second side (see wyvern3_backs.py; the points are her own).
    if SEEN.exists():
        more, lost = backs.line(doc, json.loads(SEEN.read_text(encoding="utf-8")))
        print(f"{more:,} faces seen from behind have a second side; {len(lost)} points found nothing")
    doc.write(path)
    apart.folder(output)
    return made


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    print(json.dumps(build(parser.parse_args().output)["meshes"], indent=1))
