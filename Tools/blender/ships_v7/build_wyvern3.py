"""Builds the third Wyvern: python3 Tools/blender/ships_v7/build_wyvern3.py. Writes SourceAssets/generated/ships_v7/wyvern_mk3.

The second one's rooms and glass, a dash of her own (wyvern3_dash.py), and a new outside of layered armour (wyvern3_hull.py), with gear, ramp, struts, service door and
turret made in the same way. Its paints are "TYA_...": M_ShipArmour reads the wear in the vertex colours.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apart
import build_wyvern2 as second
import wyvern2_dash as was

was.LARGE = True      # (her displays; the second ship's stay as they are)
import wyvern2_hull
import wyvern3_backs as backs
import wyvern3_dash as dash
import wyvern3_gear as gear
import wyvern3_cabin as cabin
import wyvern3_hold as hold
import wyvern3_footwell as footwell
import wyvern3_machines as machines
import wyvern3_stow as stow
import wyvern3_hull as hull
import wyvern3_lines as lines
import wyvern3_ramp as ramp
import wyvern3_turret as turret
from armour_kit import Plating
from wyvern_refit_mesh import Glb

OUT = second.ROOT/"SourceAssets/generated/ships_v7/wyvern_mk3"
# Darker and more metal than the second ship's: in full daylight nothing on her is lighter than a dusty road.
PALETTE = {**second.PALETTE, "Power": ("dfeeff", .40, .0), "Shield": ("ffe9cf", .40, .0), "Coolant": ("b9d4dc", .40, .0), "Burn": ("5fb4ff", .50, .0),
           "Ash": ("837d71", .42, .30), "Stone": ("605d57", .36, .85), "Slate": ("434241", .45, .45), "Dusk": ("5d5a54", .44, .35), "Graphite": ("2e2e2e", .47, .35), "Carbon": ("29292a", .55, .35), "Gun": ("2f2f30", .34, .90),
           "Worn": ("8a8a87", .34, .92), "Steel": ("9da1a3", .28, 1.), "Fastener": ("55585a", .42, .80), "Ember": ("8c3f1d", .48, .15),
           "Guard": ("6e1a17", .52, .10), "Hood": ("222324", .94, .0), "Thread": ("6a6456", .90, .0), "Mark": ("d8d3c6", .75, .0), "Flank": ("524f4b", .47, .28), "Keel": ("3b3a38", .50, .22), "Pale": ("8f9193", .46, .10), "Mid": ("696c6f", .46, .20), "Deck": ("262b30", .52, .25), "Night": ("1f242a", .94, .0), "Dim": ("3b4147", .45, .40), "Cloth": ("5c5d58", .93, .0), "Cord": ("45443f", .90, .0), "Faint": ("d9cbb4", .50, .0)}

# The consoles of stick and throttles take the tones of the dash above them.
SEAT = (("hull_slate", "TYA_Slate"), ("hull_gunmetal", "TYA_Graphite"), ("trim_carbon", "TYA_Carbon"))

# The later fittings and the second ship's lining in the same tones. (So the hull stays under the 64 slots that Nanite takes.)
SAME = {"TYW_Faint": "TYA_Faint", "TYR_Cool": "TYA_Cool", "TYR_Lamp": "TYA_Lamp", "TYW_Lamp": "TYA_Lamp", "TYA_Drive": "WYV7_ty_emi_ion_blue", "TYR_Seal": "TYA_Seal", "TYR_Slate": "TYA_Slate", "TYR_Keel": "TYA_Graphite", "TYR_Ceramic": "TYA_Dusk",
        "TYR_Bronze": "TYA_Fastener", "TYR_Copper": "TYA_Fastener", "TYR_Carbon": "TYA_Carbon", "TYR_Steel": "TYA_Steel", "TYW_Carbon": "TYA_Deck", "TYW_Graphite": "TYA_Dim", "TYW_Seal": "TYA_Seal", "TYW_Slate": "TYA_Dim", "TYW_Pad": "TYA_Night",
        "TYW_Straw": "TYA_Fastener"}


def merge(doc):
    names = [m["name"] for m in doc.doc["materials"]]
    for mesh in doc.doc["meshes"]:
        for part in mesh["primitives"]:
            name = names[part["material"]]
            if name in SAME:
                part["material"] = names.index(SAME[name])


def seat(doc):
    with lines.laid():
        dash.build().add_to(doc, "wyvern3_dash", PALETTE, prefix="TYA_")


# Inside she has no colours: what the first ship's machines, doors and boxes wear, in the tones of the dash. Screens, beds and hoses stay.
INSIDE = {"ty_hull_slate": "Mid", "ty_hull_gunmetal": "Dim", "ty_hull_ceramic_white": "Pale", "ty_int_wall_light": "Pale", "ty_int_wall_mid": "Mid", "ty_int_frame_dark": "Deck", "greeble_trim_carbon": "Carbon",
          "ty_floor_deck_tile": "Deck", "ty_floor_grate": "Gun", "ty_hull_accent_amber": "Fastener", "ty_hull_accent_crimson": "Fastener", "ty_hazard_yellow": "Mid", "ty_brass_fitting": "Fastener", "ty_copper_coil": "Gun", "ty_chrome_rod": "Steel",
          "ty_titanium_bare": "Steel", "ty_titanium_heatblued": "Gun", "ty_pipe_power_amber": "Seal", "ty_pipe_coolant_cyan": "Gun", "ty_pipe_fuel_red": "Gun", "ty_emi_cyan": "Faint", "ty_emi_amber": "Faint", "ty_emi_green": "Faint", "ty_emi_red": "Faint", "ty_emi_warm": "Lamp"}

DOORS = {"ty_hull_gunmetal": "Pale", "ty_int_wall_light": "Mid"}          # (Door frames are the lightest thing in a room, so one finds the way at night.)


def plain(doc):
    materials = doc.doc["materials"]
    names = [m["name"] for m in materials]
    for node in doc.doc["nodes"]:
        if "mesh" not in node or not node.get("name", "").startswith("wyv7_"):
            continue
        for part in doc.doc["meshes"][node["mesh"]]["primitives"]:
            tones = {**INSIDE, **DOORS} if node["name"].startswith("wyv7_bulkhead_") else INSIDE
            new = next((tone for old, tone in tones.items() if names[part["material"]].endswith(old)), None)
            if node["name"].startswith("wyv7_bay_") and names[part["material"]].endswith("ty_emi_ion_blue"):
                new = "Faint"       # (the jump drive's core; the engines keep their blue)
            if new:
                if "TYA_"+new not in names:
                    raise ValueError(f"No paint TYA_{new} for {names[part['material']]}")
                part["material"] = names.index("TYA_"+new)


def rooms():
    kept = second.cabin.GLOW, second.PALETTE, second.cabin.WHOLE
    second.cabin.WHOLE = False
    second.cabin.GLOW, second.PALETTE = ("Faint", .0022), {**second.PALETTE, "Faint": PALETTE["Faint"]}
    try:
        doc = second.rooms(seat, SEAT)
    finally:
        second.cabin.GLOW, second.PALETTE, second.cabin.WHOLE = kept
    hold.clear(doc)
    hold.build().add_to(doc, "wyvern3_hold", PALETTE, prefix="TYA_")
    cabin.build().add_to(doc, "wyvern3_cabin", PALETTE, prefix="TYA_")
    stow.build().add_to(doc, "wyvern3_stow", PALETTE, prefix="TYA_")
    machines.clear(doc)
    machines.build().add_to(doc, "wyvern3_machines", PALETTE, prefix="TYA_")
    footwell.build().add_to(doc, "wyvern3_footwell", PALETTE, prefix="TYA_")
    return doc


def live(make, name=""):
    """A moving part of the dash as the second ship has it, in these paints."""
    part = Plating().add(make())
    for d in (part.p, part.n, part.c):
        for old, new in (("Cover", "Hood"), ("Ember", "Fastener"), ("Amber", "Cool"), ("Stone", "Faint")):       # (no orange inside; the live switches' names are lit from behind)
            if old == "Amber" and name in ("brow", "bridge"):
                continue        # (the game lights this lamp by the name of its paint; without power or need it is dark)
            if old in d:
                d.setdefault(new, []).extend(d.pop(old))
    return part


def weathered(doc, node):
    """The two dark tones as the outside wears them: a step lighter and less metal than on the dash, or her lower half is a black shape
    against the sky. (Only after backs.line, whose points name the paint they lie on.)"""
    names = [m["name"] for m in doc.doc["materials"]]
    for old, new in (("TYA_Slate", "TYA_Flank"), ("TYA_Graphite", "TYA_Keel")):
        if old not in names:
            continue
        mine = [p for n in doc.doc["nodes"] if n.get("name") == node and "mesh" in n for p in doc.doc["meshes"][n["mesh"]]["primitives"] if p["material"] == names.index(old)]
        if mine:
            text, rough, metal = PALETTE[new[4:]]
            paint = json.loads(json.dumps(doc.doc["materials"][names.index(old)]))
            paint["name"] = new
            paint["pbrMetallicRoughness"].update(baseColorFactor=[*(((int(text[k:k+2], 16)/255.+.055)/1.055)**2.4 for k in (0, 2, 4)), 1.], roughnessFactor=rough, metallicFactor=metal)
            doc.doc["materials"].append(paint)
            for p in mine:
                p["material"] = len(doc.doc["materials"])-1


def burning(part):
    """The fire at the end of each drive's throat: a shallow bowl in rings, hottest in the middle. How hot is written where the other
    paints have their wear (ship_core_material.py, M_ShipDrive); the program sets how bright (SpaceWyvernCores.h)."""
    fans = part.p.pop("Drive"), part.n.pop("Drive"), part.c.pop("Drive")
    for fan in fans[0]:
        rim = np.unique(fan.reshape(-1, 3).round(5), axis=0)
        mid = (rim.max(0)+rim.min(0))/2.
        rim = rim[np.argsort(np.arctan2(rim[:, 2]-mid[2], rim[:, 1]-mid[1]))]
        rim = np.concatenate((rim, rim[:1]))
        size = np.linalg.norm(rim[:, 1:]-mid[1:], axis=1).mean()
        rings = [(mid+(rim-mid)*k+np.array((.22*size*(1.-k*k), 0., 0.)), h) for k, h in ((1., 0.), (.84, .06), (.68, .17), (.53, .34), (.39, .56), (.26, .78), (.14, .94), (.0, 1.))]
        for (a, ha), (b, hb) in zip(rings, rings[1:]):
            quads = ((a[:-1], ha), (a[1:], ha), (b[1:], hb)), ((a[:-1], ha), (b[1:], hb), (b[:-1], hb))
            for tri in quads:
                p = np.stack([q for q, _ in tri], 1)
                heat = np.stack([np.full(len(p), h) for _, h in tri], 1)
                part.tris("Burn", p, np.tile((-1., 0., 0.), (*p.shape[:2], 1)), np.stack((heat, np.zeros_like(heat)), 2))
    return part


def pieces():
    with lines.laid():
        solid = wyvern2_hull.solid()
    return {"hull_static": burning(Plating().add(hull.outside())), "spoiler_port": hull.airbrake(), "spoiler_stbd": hull.airbrake().mirrored(), "ramp_main": ramp.ramp(), "ramp_strut": ramp.strut(),
            "service_cover": ramp.cover(), **{"stow_"+name: stow.sundries(k) for k, name in enumerate(("case", "roll", "cans"))}, "turret_base": turret.base(), "turret_guns": turret.guns(), **{name: make() for name, make in gear.PARTS.items()},
            **{name: live(make, name) for name, make in was.LIVE.items()}, "wyvern3_c": solid}


def build(output=OUT):
    output.mkdir(parents=True, exist_ok=True)
    report = {"palette": PALETTE, "meshes": {}}
    for name, piece in pieces().items():
        doc = rooms() if name == "hull_static" else Glb()
        piece.add_to(doc, "wyvern3_"+name, PALETTE, prefix="TYA_")
        if name == "hull_static":
            merge(doc)
            plain(doc)
        if backs.SEEN.exists():
            more, lost = backs.line(doc, part=name)
            if more or lost:
                print(f"{name}: {more:,} faces seen from behind have a second side{f', {len(lost)} points found nothing: {lost[:3]}' if lost else ''}")
        if name not in was.LIVE and not name.startswith("stow_"):
            weathered(doc, "wyvern3_"+name)
        doc.write(output/f"{name}.glb")
        report["meshes"][name] = {"filename": f"{name}.glb", "triangles": piece.count(), "paints": sorted(piece.p)}
    (output/"manifest.json").write_text(json.dumps(report, indent=1))
    apart.folder(output)
    return report


if __name__ == "__main__":
    for name, rec in build()["meshes"].items():
        print(f"{name}: {rec['triangles']:,} triangles, {len(rec['paints'])} paints")
