"""Import the rebuilt Shrike (Tools/blender/ships_v7/build_shrike_refit.py) beside the first one.

Everything goes to Shrike/Refit; SpaceShrike.h finds the meshes there by name. --dry-run checks files,
bounds and materials without the editor. import_kestrel_refit.py sets the names below for her sister ship.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import import_v7_articulated_ships as v7
import ship_shell_material as shell
from import_mended import corners, edges, misplaced
from import_wyvern_refit import put_in_place, slots_with_faces

imk = v7.imk
unreal = v7.unreal
SHIP, PREFIX, INSTANCE = "shrike", "TYR_", "MI_Shr_"
SOURCE = v7.SHIPS_V7_SRC_ROOT/"shrike_refit"
FOLDER = "/Game/Art/Ships/V7/Shrike/Refit"
OLD_SOLID = "/Game/Art/Ships/V7/Shrike/SM_shrike_v7_c"
SOLID = FOLDER+"/SM_shrike_refit_c"
PAINT_PARENT, LIGHT_PARENT = imk.MI_ROOT+"/MI_PBR_SCHull_ChalkLight", imk.MI_ROOT+"/MI_Emissive_Cyan"
GLASS = "/Game/Materials/PBR/Instances/MI_Glass_CanopyClear"
# That one is white, and white glass in the sun is milk. The panes of these ships are nearly black: they only take and mirror.
CLEAR = {"Roughness": .03, "Specular": .50, "Metallic": 0., "BaseOpacity": .020, "FresnelOpacity": .07, "RefractionIOR": 1.}, {"GlassTint": (.020, .034, .040, 1.)}
OWN_GLASS = True       # (the Wyvern's is found by its name and given a coat of its own)
PARTS = v7.SHIPS_V7_SRC_ROOT/"shrike_v7/parts"
OLD_PARTS = ("gear_nose_door", "gear_port_door", "gear_stbd_door", "gear_nose", "gear_port", "gear_stbd", "ladder")
# The machinery that stays wears the new paints. (The old ones made the whole ship near black.)
REPAINT = {"armor_dark": "Graphite", "armor_slate": "Slate", "stripe_blue": "Carbon", "recess_iron": "Seal", "truss_steel": "Carbon", "titanium_machined": "Steel", "titanium_heatblued": "Scorched", "titanium_bare": "Steel",
           "chrome": "Steel", "hull_gunmetal": "Graphite", "hull_slate": "Slate", "ceramic_white": "Ash", "accent_amber": "Carbon", "trim_carbon": "Carbon", "int_frame_dark": "Dark", "hose_rubber": "Seal",
           "accent_crimson": "Wine", "hazard_yellow": "Carbon", "decal_stencil": "Carbon", "pipe_power_amber": "Gun", "pipe_coolant_cyan": "Carbon", "blast_soot": "Seal"}
MESHES = {"canopy": "shrike_canopy_frame.glb", "canopy_glass": "shrike_canopy_glass.glb", "service_hatch_port": "shrike_service_hatch_port.glb",
          "service_hatch_piston_aft": "shrike_service_hatch_piston_aft.glb", "service_hatch_piston_fwd": "shrike_service_hatch_piston_fwd.glb", "hull_static": "shrike_refit.glb"}
# Corners of the hull (forward, port, up) within which it has the right size and heading, and how far the solid may reach.
BOX = ((-9., -7.8, -.7), (-8.7, -7.6, -.1)), ((5.98, 7.6, 1.9), (6.1, 7.8, 2.1))
SOLID_BOW = (595., 610.)
SOLID_STERN = 1.      # (how far, in cm, its stern may lie from the old one's)
SOLID_FILE = None      # (when the walked solid is not called <ship>_refit_c.glb)
STAMP = "shrike-refit-v1"
# Emissive colour (linear) and strength. Everything else in the palette is paint.
LIGHTS = {"Lamp": ((1., .783, .495), 9.), "Amber": ((1., .236, .074), 6.), "Rose": ((1., .055, .085), 7.), "Port": ((1., .059, .012), 18.), "Drive": ((.10, .52, 1.), 14.), "Screen": ((.004, .020, .030), 1.), "Line": ((.12, .55, .65), 2.), "Stbd": ((.023, 1., .492), 17.), "Faint": ((1., .66, .34), .7)}
WEAR = {}      # paints that are more rubbed than the others: name and share
PANES = {"canopy_glass", "glass"}
# The outer skin of the panes has the reflections; what is under it is seen from the seat and stays clear.
SEE_THROUGH = {"Glass", "Shell"}
SMOOTH = {"Seal", "Carbon", "Steel", "Gun", "Fastener", "Optic", "Worn", "Key", "Ink", "Dark", "Trim", "Grip", "Straw", "Blued"}
# The chalk scan the paints are tinted from has this mean albedo; the tint is colour over scan.
SCAN = .60


def _log(message):
    (unreal.log if unreal is not None else print)(f"[{SHIP.title()} Refit] {message}")


def _linear(text):
    c = [int(text[i:i+2], 16)/255. for i in (0, 2, 4)]
    return [x/12.92 if x <= .04045 else ((x+.055)/1.055)**2.4 for x in c]


def material_path(slot):
    if slot.lower().startswith(PREFIX.lower()):
        name = next((k for k in PALETTE if k.lower() == slot[4:].lower()), None)
        if name is None:
            raise ValueError(f"Unknown paint {slot}")
        return GLASS if name == "Glass" and not OWN_GLASS else f"{FOLDER}/{INSTANCE}{name}"
    new = next((v for k, v in REPAINT.items() if k in slot.lower()), None)
    return f"{FOLDER}/{INSTANCE}{new}" if new else imk.resolve_material_instance_path(slot, culture=SHIP+"_v7")


def prepare():
    global PALETTE
    manifest = json.loads((SOURCE/"manifest.json").read_text(encoding="utf-8"))
    PALETTE = manifest["palette"]
    items = []
    # (A leg with larger wheels lies in the new ship's own folder.)
    own = SOURCE/"parts"
    files = {**{k: (own if (own/f"{SHIP}_v7_{k}.glb").exists() else PARTS)/f"{SHIP}_v7_{k}.glb" for k in OLD_PARTS}, **{k: SOURCE/v for k, v in MESHES.items()}}
    for suffix, glb in files.items():
        filename = glb.name
        if not glb.is_file() or suffix in MESHES and manifest["meshes"][suffix]["filename"] != filename:
            raise FileNotFoundError(f"Rebuild {glb}")
        flat = imk.prepare_multimat_glb(glb, f"{SHIP}_refit_{suffix}", None)
        slots, count, bounds = slots_with_faces(flat), v7._count_glb_triangles(flat), v7.inspect_glb_zup_bounds(flat)
        if not bounds or bounds["node_count"] != 1 or bounds["mesh_count"] != 1 or count <= 0 or len(slots) > 64 or len(set(slots)) != len(slots):
            raise ValueError(f"{filename}: flattening lost something: {len(slots)} slots, {count} triangles, {bounds}")
        if suffix == "hull_static":
            low, high = bounds["min_m"], bounds["max_m"]
            if not all(a < x < b for corner, limits in zip((low, high), BOX) for x, a, b in zip(corner, *limits)):
                raise ValueError(f"Check the hull's size and heading: {bounds}")
        materials = {slot.lower(): material_path(slot) for slot in slots}
        if suffix not in PANES and {GLASS, *(f"{FOLDER}/{INSTANCE}{k}" for k in SEE_THROUGH)} & set(materials.values()):
            raise ValueError(f"Glass in an opaque mesh: {filename}")
        items.append({"suffix": suffix, "glb": glb, "flat": flat, "slots": slots, "materials": materials, "count": count, "asset": f"{FOLDER}/SM_{SHIP}_refit_{suffix}"})
        _log(f"{suffix}: {count:,} triangles, {len(slots)} materials")
    return items


def _load(path):
    asset = unreal.EditorAssetLibrary.load_asset(path)
    if asset is None:
        raise RuntimeError(f"Missing {path}")
    return asset


def _materials(items):
    unreal.EditorAssetLibrary.make_directory(FOLDER)
    chalk, light, made = _load(PAINT_PARENT), _load(LIGHT_PARENT), {}
    for name, (text, rough, metal) in PALETTE.items():
        if name == "Glass":
            if OWN_GLASS:
                made[material_path(PREFIX+name)] = v7.sc_mats._create_mi(FOLDER, INSTANCE+name, _load(GLASS), CLEAR[0], CLEAR[1], {})
            continue
        if name == "Shell":
            made[material_path(PREFIX+name)] = shell.build()
            continue
        if name in LIGHTS:
            rgb, strength = LIGHTS[name]
            scalars = {"Roughness": rough, "Metallic": metal, "BaseColorScale": .25, "EmissiveStrength": strength}
            made[material_path(PREFIX+name)] = v7.sc_mats._create_mi(FOLDER, INSTANCE+name, light, scalars, {"EmissiveColor": (*rgb, 1.)}, {})
            continue
        trim = name in SMOOTH
        scalars = {"UseTriplanar": 1., "PhysicalSizeM": .84 if trim else 4., "AlbedoCalibration": .695, "RoughMin": max(.2, rough-.09), "RoughMax": rough+.11, "RoughBias": -.05,
                   "MetallicOverride": metal, "Wear": WEAR.get(name, .16 if trim else .34), "Wealth": .80, "NormalStrength": .22 if trim else .90, "DisplacementStrength": 0.}
        made[material_path(PREFIX+name)] = v7.sc_mats._create_mi(FOLDER, INSTANCE+name, chalk, scalars, {"PrimaryTint": (*[c/SCAN for c in _linear(text)], 1.)}, {})
    for path in {p for rec in items for p in rec["materials"].values()}-set(made):
        made[path] = _load(path)
    return made


def _import_solid():
    """What people walk on and bump into. Never drawn, so it keeps the old one's material."""
    old = _load(OLD_SOLID)
    flat = imk.prepare_multimat_glb(SOURCE/(SOLID_FILE or f"{SHIP}_refit_c.glb"), SHIP+"_refit_c", None)
    mesh = imk._import_glb_static_mesh(flat, FOLDER+"/_Staging", FOLDER+f"/_Staging/Ready/SM_{SHIP}_refit_c")
    for i in range(len(mesh.get_editor_property("static_materials"))):
        mesh.set_material(i, old.get_material(0))
    mesh.get_editor_property("body_setup").set_editor_property("collision_trace_flag", old.get_editor_property("body_setup").get_editor_property("collision_trace_flag"))
    # (Its ends were compared with the old one's in the files. Here only: did it come in whole and in place? A Nanite box is wider than the mesh.)
    new, model = edges(mesh), corners(flat)
    fault = misplaced(model, new, new) if model and all(map(math.isfinite, (*new[0], *new[1]))) else f"its box is {new}"
    if fault:
        raise ValueError(f"The solid does not fit the hull: {fault}")
    del mesh
    return put_in_place(FOLDER+f"/_Staging/Ready/SM_{SHIP}_refit_c", SOLID)


def _import_mesh(rec, made, solid):
    staged = FOLDER+"/_Staging/Ready/"+rec["asset"].rsplit("/", 1)[-1]
    mesh = imk._import_glb_static_mesh(rec["flat"], FOLDER+"/_Staging", staged)
    hull = rec["suffix"] == "hull_static"
    if hull:
        imk._attach_walkable_collision(mesh, solid, force_complex=True)
    else:
        v7._strip_all_mesh_collision(mesh)
    # Interchange may reorder the slots: go by name, then by order.
    static, used = list(mesh.get_editor_property("static_materials")), set()
    if len(static) != len(rec["slots"]):
        raise ValueError(f"{rec['suffix']}: {len(static)} of {len(rec['slots'])} slots arrived")
    for i, slot in enumerate(static):
        key = str(slot.get_editor_property("material_slot_name")).lower()
        if key not in rec["materials"]:
            key = rec["slots"][i].lower()
        if key in used:
            raise ValueError(f"Ambiguous material order at {key}")
        used.add(key)
        mesh.set_material(i, made[rec["materials"][key]])
    if rec["suffix"] in PANES:
        v7._configure_non_nanite_translucent_mesh(mesh)
    else:
        v7._configure_opaque_nanite_mesh_fast(mesh, fallback_pct=.2 if hull else .9, opaque_tris=rec["count"], label=f"{SHIP}_refit_{rec['suffix']}")
    v7._tag_imported_mesh(mesh, stamp=imk._compute_stamp([rec["glb"], Path(__file__)], STAMP), collision_mode="walkable_complex" if hull else "none")
    del mesh, static
    put_in_place(staged, rec["asset"])
    _log(f"Saved {rec['asset']}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dry-run", action="store_true")
    args, _ = parser.parse_known_args(argv)
    items = prepare()
    if not (SOURCE/(SOLID_FILE or f"{SHIP}_refit_c.glb")).is_file():
        raise FileNotFoundError(f"{SHIP}_refit_c.glb")
    # What _import_solid() asks for in the editor is asked here already: there a no costs everybody's turn.
    first = OLD_SOLID.rsplit("/SM_", 1)[1]
    new, was = (v7.inspect_glb_zup_bounds(imk.prepare_multimat_glb(k, k.stem, None)) for k in (SOURCE/(SOLID_FILE or f"{SHIP}_refit_c.glb"), v7.SHIPS_V7_SRC_ROOT/first[:-2]/f"{first}.glb"))
    if abs(new["min_m"][0]-was["min_m"][0])*100. > SOLID_STERN or not SOLID_BOW[0] < new["max_m"][0]*100. < SOLID_BOW[1]:
        raise ValueError(f"The solid does not fit the hull: {new}, before: {was}")
    if not args.dry_run:
        v7._require_unreal()
        made, solid = _materials(items), _import_solid()
        for rec in items:
            _import_mesh(rec, made, solid)
    _log("Dry run passed" if args.dry_run else "Import complete")


if __name__ == "__main__":
    main()
