"""Puts mended meshes in the place of the ones in the game and changes nothing but their shape.

  import_mended.py LIST        LIST: json rows {"asset": "/Game/.../SM_x", "glb": file below the project, "triangles": n, "taken": m}
                               taken: how many doubled triangles the mending took out (none if it is not there)

Paints (by the name of their slot), collision, Nanite's settings, shadows and tags come from the mesh that is there, so no kit's rules are
asked again. A mesh whose slots are not the same, or that comes in with another number of triangles, stays as it was. (The mending:
Tools/blender/ships_v7/apart.py.)
"""
from __future__ import annotations

import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import import_modular_kits as imk  # noqa: E402

unreal = imk.unreal
PLAIN = ("complex_collision_mesh", "light_map_resolution", "light_map_coordinate_index", "lod_group", "lod_for_collision", "support_ray_tracing",
         "allow_cpu_access")
WIDER = ("positive_bounds_extension", "negative_bounds_extension")


def rows(book: Path) -> list[dict]:
    out = json.loads(book.read_text(encoding="utf-8"))
    for row in out:
        glb = imk.PROJECT/row["glb"]
        flat = imk.prepare_multimat_glb(glb, "mended_"+row["asset"].rsplit("/", 1)[1], None)
        count = triangles(flat)
        if count != row["triangles"]:
            raise ValueError(f"{glb.name}: {count} triangles, {row['triangles']} are listed")
        row["flat"], row["slots"] = flat, imk.read_glb_material_slots(flat)
    if len({r["asset"] for r in out}) != len(out):
        raise ValueError("A mesh is listed twice")
    return out


def triangles(path: Path) -> int:
    import struct
    raw = path.read_bytes()
    doc = json.loads(raw[20:20+struct.unpack_from("<I", raw, 12)[0]])
    return sum(doc["accessors"][p["indices"]]["count"] for m in doc["meshes"] for p in m["primitives"])//3


def corners(path: Path) -> list[tuple[float, float]] | None:
    """Where the model begins and ends in the game's x, y and z, in cm (y may be mirrored); nothing if its nodes are turned or scaled."""
    import struct
    raw = path.read_bytes()
    doc = json.loads(raw[20:20+struct.unpack_from("<I", raw, 12)[0]])
    nodes = doc.get("nodes", [])
    if any(k in n for n in nodes for k in ("rotation", "matrix", "scale")) or any("translation" in n and n.get("children") for n in nodes):
        return None
    low, high = [float("inf")]*3, [float("-inf")]*3
    for node in nodes:
        if "mesh" not in node:
            continue
        at = node.get("translation", (0., 0., 0.))
        for part in doc["meshes"][node["mesh"]]["primitives"]:
            box = doc["accessors"][part["attributes"]["POSITION"]]
            low = [min(a, b+c) for a, b, c in zip(low, box["min"], at)]
            high = [max(a, b+c) for a, b, c in zip(high, box["max"], at)]
    return [(low[i]*100., high[i]*100.) for i in (0, 2, 1)] if low[0] < high[0] else None


def misplaced(model: list[tuple[float, float]], before, after) -> str:
    """The box of a Nanite mesh goes round the spheres of its clusters: up to metres wider than the mesh, and different after every cut. So the
    model's own corners must lie in the old box and in the new one, and the new one must not be out of all proportion."""
    room = .5*sum((b-a)**2 for a, b in model)**.5+10.
    worst = []
    for mirror in (1., -1.):
        y = sorted(mirror*v for v in model[1])
        out = 0.
        for low, high in (before, after):
            for (a, b), p, q in zip((model[0], y, model[2]), low, high):
                out = max(out, p-a, b-q)
        for (a, b), p, q in zip((model[0], y, model[2]), *after):
            if (q-p)-(b-a) > room:
                return f"its box is {(q-p)-(b-a):.0f} cm wider than the model"
        worst.append(out)
    return f"the model stands {min(worst):.1f} cm out of its place" if min(worst) > 2. else ""


def plain(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).lower()


def poorer(row: dict, tags: dict[str, str], slots: int) -> str:
    """A model mended from a coarser file than the one the game was made of would make the picture worse. The game's own count is in its tags:
    that of Nanite, which leaves out a few slivers, or of the plain mesh."""
    game = next((int(tags[k]) for k in ("NaniteTriangles", "Triangles") if tags.get(k, "").isdigit() and int(tags[k])), 0)
    # (The cities' importer gives the model without its count.)
    here = (row["triangles"] if "triangles" in row else triangles(row["flat"]))+row.get("taken", 0)
    if here < .97*game-4:
        return f"is made from a coarser file: {here:,} triangles, {game:,} in the game"
    if len(row["slots"]) < slots:
        return f"has fewer paints: {len(row['slots'])}, {slots} in the game"
    return ""


def edges(mesh) -> tuple[tuple[float, ...], tuple[float, ...]]:
    box = mesh.get_bounding_box()
    return (box.min.x, box.min.y, box.min.z), (box.max.x, box.max.y, box.max.z)


def swap(row: dict) -> str:
    """Returns what is wrong, or nothing."""
    assets = unreal.EditorAssetLibrary
    tools = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    where = row["asset"]
    old = assets.load_asset(where) if assets.does_asset_exist(where) else None
    if not isinstance(old, unreal.StaticMesh):
        return "is not in the game"
    paint = {plain(str(s.get_editor_property("material_slot_name"))): s.get_editor_property("material_interface") for s in old.get_editor_property("static_materials")}
    order = [s.get_editor_property("material_interface") for s in old.get_editor_property("static_materials")]
    if {plain(s) for s in row["slots"]} != set(paint) and len(row["slots"]) != len(order):
        return f"has other slots: {sorted(paint)} there, {sorted(row['slots'])} new"
    book = assets.find_asset_data(where)
    if fault := poorer(row, {k: str(book.get_tag_value(k) or "") for k in ("NaniteTriangles", "Triangles")}, len(order)):
        return fault
    if old.get_sockets_by_tag(""):
        return "has sockets, which would be lost"
    nanite = old.get_editor_property("nanite_settings").copy()
    kept = {}
    for name in PLAIN:
        try:
            kept[name] = old.get_editor_property(name)
        except Exception:
            pass
    # (Vectors come as a view into the old mesh, whose memory is gone by the time they are written: numbers only.)
    wider = {name: (v.x, v.y, v.z) for name in WIDER for v in [old.get_editor_property(name)]}
    body = old.get_editor_property("body_setup")
    trace = body.get_editor_property("collision_trace_flag") if body else None
    solid = body.get_editor_property("default_instance").copy() if body else None
    shapes = tools.get_simple_collision_count(old) + tools.get_convex_collision_count(old)
    build = tools.get_lod_build_settings(old, 0)
    build = build.copy() if build else None
    tags = {str(k): str(v) for k, v in assets.get_metadata_tag_values(old).items()}
    before = edges(old)
    old = body = None

    folder = where.rsplit("/", 1)[0]+"/_StagingMended"
    new = imk._import_glb_static_mesh(row["flat"], folder, where)
    slots = new.get_editor_property("static_materials")
    for i, slot in enumerate(slots):
        look = paint.get(plain(str(slot.get_editor_property("material_slot_name"))))
        if look is None and len(slots) == len(order):
            look = order[i]
        if look is None:
            raise RuntimeError(f"no paint for {slot.get_editor_property('material_slot_name')}")
        new.set_material(i, look)
    for name, value in kept.items():
        try:
            new.set_editor_property(name, value)
        except Exception:
            pass
    for name, value in wider.items():
        new.set_editor_property(name, unreal.Vector(*value))
    if build:
        # (The import works out normals and tangents by itself; the rest is the old mesh's.)
        tools.set_lod_build_settings(new, 0, build)
    body = new.get_editor_property("body_setup")
    if body:
        if not shapes:
            tools.remove_collisions(new)
            body = new.get_editor_property("body_setup")
        if shapes and trace != unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE and shapes != tools.get_simple_collision_count(new) + tools.get_convex_collision_count(new):
            raise RuntimeError(f"it had {shapes} solids of its own, the new one has others")
        body.set_editor_property("collision_trace_flag", trace)
        body.set_editor_property("default_instance", solid)
    tools.set_nanite_settings(new, nanite, True)
    if where.endswith("_glass"):
        imk._configure_glass_overlay_mesh(new)
    for name, value in wider.items():
        v = new.get_editor_property(name)
        if not all(abs(a-b) <= .001 for a, b in zip(value, (v.x, v.y, v.z))):      # (so that "not a number" fails too)
            raise RuntimeError(f"its {name} is {v}, it was {value}")
    after = edges(new)
    far = max(abs(a-b) for p, q in zip(before, after) for a, b in zip(p, q))
    model = corners(row["flat"]) if nanite.get_editor_property("enabled") else None
    fault = f"it is {far:.1f} cm off" if not far <= 2. else ""
    if not all(map(math.isfinite, (*after[0], *after[1]))):
        raise RuntimeError(f"its box is {after}")
    if fault and model:
        fault = misplaced(model, before, after)
    if fault:
        raise RuntimeError(fault)
    for key, value in tags.items():
        assets.set_metadata_tag(new, key, value)
    if not assets.save_asset(where, only_if_is_dirty=False):
        raise RuntimeError("could not be saved")
    imk._cleanup_staging_folder(folder)
    unreal.log(f"[mended] {where}: {len(slots)} paints, box moved {far*10.:.2f} mm, shapes {shapes}, trace {trace}, nanite {nanite.get_editor_property('enabled')}")
    return ""


def main() -> None:
    listed = rows(Path(sys.argv[1]))
    if unreal is None:
        print(f"{len(listed)} mended meshes, {sum(r['triangles'] for r in listed):,} triangles: all there")
        return
    wrong = []
    for row in listed:
        try:
            fault = swap(row)
        except Exception as problem:
            fault = f"FAILED: {problem}"
        if fault:
            wrong.append(row["asset"])
            unreal.log_error(f"[mended] {row['asset']} {fault}")
        imk.gc.collect()
        unreal.SystemLibrary.collect_garbage()
    unreal.log(f"[mended] {len(listed)-len(wrong)} of {len(listed)} changed")
    if wrong:
        raise RuntimeError(f"stayed as they were: {wrong}")


if __name__ == "__main__":
    main()
