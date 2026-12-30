#!/usr/bin/env python3
"""Build the Shrike in fitted plates: python3 Tools/blender/ships_v7/build_shrike3.py. Writes SourceAssets/generated/ships_v7/shrike_mk3.

Cockpit, bays and guns of the rebuilt one (build_shrike_refit.py) inside the plates of shrike3_hull.py, on the legs of shrike3_gear.py. Her outer paints read
the wear in the vertex colours, as those of the armoured Wyvern and Kestrel do.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apart      # noqa: E402
import build_shrike_refit as yard      # noqa: E402
import fighter3_dash as dash      # noqa: E402
import shrike_cockpit as cockpit      # noqa: E402
import shrike3_gear as gear      # noqa: E402
import shrike3_hull as hull      # noqa: E402
import wyvern3_backs as backs      # noqa: E402
from shrike_skin import Skin      # noqa: E402
from wyvern_refit_mesh import Glb      # noqa: E402

OUTPUT = yard.YARD/"shrike_mk3"
# A warm graphite over the whole ship; front edges, flaps, spine and covers in a second one, near black. The metal at her edges is all the ornament.
PALETTE = {**yard.PALETTE, "Ash": ("47403b", .55, .16), "Slate": ("232225", .50, .22), "Graphite": ("2c2827", .62, .10), "Stone": ("5d5a5c", .40, .70), "Gun": ("333538", .36, .90), "Carbon": ("222426", .55, .30),
           "Wine": ("6a222b", .46, .12), "Worn": ("85888a", .34, .90), "Steel": ("979c9f", .28, 1.), "Fastener": ("565b5e", .42, .80), "Straw": ("66594a", .40, .75), "Blued": ("3b4250", .38, .78), "Scorched": ("463f3b", .50, .65),
           "Hood": ("222324", .94, .0), "Thread": ("6a6456", .90, .0), "Mark": ("b4ae9e", .75, .0), "Faint": ("b98f5e", .50, .0)}
SEEN = Path(__file__).resolve().parent/"shrike3_backs.json"


NEST = "moulded"          # (the round interior of fighter3_nest.py; "" the one before)


def build(output=OUTPUT):
    # (The yard's builder asks its module for the hull. Hers has the engines and the bow in it, so there are no separate ends.)
    kept = yard.hull, yard.ends, yard.PALETTE, cockpit.DRESS, cockpit.NEST
    yard.hull, yard.ends, yard.PALETTE, cockpit.DRESS, cockpit.NEST = hull, Skin, PALETTE, dash.shrike, NEST
    try:
        made = yard.build(output)
    finally:
        yard.hull, yard.ends, yard.PALETTE, cockpit.DRESS, cockpit.NEST = kept
    (output/"parts").mkdir(exist_ok=True)
    for name in gear.LEGS:
        for piece, part in ((name, gear.placed(name)), (name+"_door", gear.door(name))):
            doc = Glb()
            part.add_to(doc, "shrike_mk3_"+piece, PALETTE)
            doc.write(output/f"parts/shrike_v7_{piece}.glb")
    # What can be seen from behind gets a second side (see wyvern3_backs.py; the points are her own).
    if SEEN.exists():
        path = output/"shrike_refit.glb"
        doc = Glb(path)
        more, lost = backs.line(doc, json.loads(SEEN.read_text(encoding="utf-8")))
        doc.write(path)
        print(f"{more:,} faces seen from behind have a second side; {len(lost)} points found nothing")
    apart.folder(output)
    return made


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    print(json.dumps(build(parser.parse_args().output)["meshes"], indent=1))
