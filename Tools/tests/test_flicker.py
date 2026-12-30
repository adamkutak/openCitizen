"""Two surfaces of different paint in one plane flicker in the game. The reader finds what is planted for it, the mending step pulls it apart,
and the three ships have none left: hull inside and out, and her moving parts both out and stowed."""
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "Tools/blender/ships_v7")]
READY = all(importlib.util.find_spec(m) for m in ("numba", "scipy"))
SHIPS = ROOT / "SourceAssets/generated/ships_v7"
LIMIT = .05         # m2 a whole ship may keep (slivers in corners; the ships had 4 to 22)
ALIKE = 1.5         # and of one paint over itself (dark seal on dark seal; the ships had 5 to 35)
MOVING = {
    "wyvern": ("wyvern_mk3/hull_static.glb", {"ramp_main": ["wyvern_mk3/ramp_main.glb"]}),
    "kestrel": ("kestrel_mk3/kestrel_mk3.glb", {n: [f"kestrel_mk3/parts/kestrel_v7_{n}.glb"]
                                                for n in ("gear_nose_port", "gear_main_port", "gear_main_stbd", "gear_fore_stbd")}),
    "shrike": ("shrike_mk3/shrike_refit.glb", {"canopy_glass": ["shrike_mk3/shrike_canopy_frame.glb", "shrike_mk3/shrike_canopy_glass.glb"],
                                               "service_hatch_port": ["shrike_mk3/shrike_service_hatch_port.glb"],
                                               **{n: [f"shrike_mk3/parts/shrike_v7_{n}.glb"] for n in (
                                                   "gear_nose", "gear_port", "gear_stbd", "gear_nose_door", "gear_port_door", "gear_stbd_door")}}),
}


def quad(x0, y0, x1, y1, z, up=True):
    a, b, c, d = (x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)
    return [[a, b, c], [a, c, d]] if up else [[a, c, b], [a, d, c]]


def pieces(path):
    """(name, paint, triangles) of a file, in the game's axes: ahead, starboard, up."""
    import apart
    from wyvern_refit_mesh import Glb
    doc = Glb(path)
    out = []
    for node, prim, m in apart._placed(doc):
        at = np.array(doc.read(prim["attributes"]["POSITION"]), float) @ m[:3, :3].T + m[:3, 3]
        tri = at[np.array(doc.read(prim["indices"]), int).reshape(-1, 3)]
        out.append((doc.doc["nodes"][node].get("name", "?"), doc.doc["materials"][prim["material"]]["name"], tri[:, :, (0, 2, 1)]))
    return out


def turned(tri, spec, pose):
    """A moving part's triangles, 0 out to 1 stowed, as ASpaceShip::PlaceParts sets it."""
    if "stow_scale" in spec:
        c = np.array(spec["turns"][0]["pivot"])
        tri = (tri-c)*(1+(np.array(spec["stow_scale"])-1)*pose)+c
    for r in spec.get("turns", ()):
        a = np.array(r["axis"], float)
        x, y, z = a/np.linalg.norm(a)
        t, k, p = np.radians(r["deg"]*pose), np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]]), np.array(r["pivot"])
        tri = (tri-p) @ (np.eye(3)+np.sin(t)*k+(1-np.cos(t))*k @ k).T+p
    return tri+np.array(spec.get("slide", (0, 0, 0)))*pose


def turn(axis, angle):
    x, y, z = axis
    k = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3)+np.sin(angle)*k+(1-np.cos(angle))*k @ k


def towards(way):
    """The shortest turn that takes straight ahead to that direction."""
    way = way/np.linalg.norm(way)
    axis = np.cross((1., 0., 0.), way)
    size = np.linalg.norm(axis)
    return turn(axis/size, np.arctan2(size, way[0])) if size > 1.e-9 else np.diag([1., 1., 1.]) if way[0] > 0 else np.diag([-1., -1., 1.])


def landing(gear):
    """The Wyvern's three legs and six doors, put together as FSpaceWyvernLanding does it: (name, paint, triangles)."""
    compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
    with tempfile.TemporaryDirectory() as where:
        tool = Path(where)/"legs"
        subprocess.run([compiler, "-std=c++20", "-O1", "-I", str(ROOT/"Source/PlanetCore/Public"), "-I", str(ROOT/"Source/SpaceGame/Public"),
                        str(ROOT/"Tests/Flight/LegPlaces.cpp"), "-o", str(tool)], check=True)
        lines = subprocess.run([str(tool), str(gear)], check=True, capture_output=True, text=True).stdout.splitlines()
    part = {n: pieces(SHIPS/f"wyvern_mk3/landing_{n}.glb") for n in ("yoke", "piston", "shoe", "shoe_main", "seal", "link", "door")}
    out, up, ankle, seal = [], np.array((0., 0., 1.)), .222, .366

    def put(name, tag, place):
        out.extend((f"{tag} {n}", m, place(t)) for n, m, t in part[name] if len(t))
    for leg, line in enumerate(lines[1:]):
        v = np.array(line.split(), float)
        origin, pitch, yaw, scale, stroke, squeeze, top, base, knee = v[:3], v[3], v[4], v[5], v[6], v[7], v[8:11], v[11:14], v[14:17]
        fold = turn((0., 1., 0.), pitch) @ turn(up, yaw)

        def stand(t):
            return (t*scale) @ fold.T+origin
        put("yoke", leg, stand)
        put("piston", leg, lambda t: stand(t+up*stroke))
        put("shoe" if leg == 0 else "shoe_main", leg, lambda t: stand((t-up*ankle) @ fold+up*(ankle+stroke)))        # (the sole stays level: fold.T.T)
        put("seal", leg, lambda t: stand(t*(1., 1., squeeze)+up*(seal+stroke)))
        put("link", f"{leg} upper", lambda t: stand(t @ towards(knee-top).T+top))
        put("link", f"{leg} lower", lambda t: stand(t @ towards(base-knee).T+knee))
    opening = float(lines[0])
    report = json.loads((ROOT/"Content/Ships/V7/wyvern_v7_report.json").read_text())["parts"]
    for spec in report:
        if spec["category"] == "gear_door":
            hinge, deg = np.array(spec["turns"][0]["pivot"]), spec["turns"][0]["deg"]
            nose = hinge[0] > 0.
            swing = turn((1., 0., 0.), np.radians(-np.sign(deg)*(128. if nose else 135.)*opening))
            swing = swing if deg > 0. else swing @ turn(up, np.pi)
            size = np.ones(3) if nose else np.array((1.418, 1.11111, 1.))
            at = hinge-up*(.078 if nose else .110)*(1.-opening)
            put("door", spec["name"], lambda t: (t*size) @ swing.T+at)
    return out


@unittest.skipUnless(READY, "needs numba and scipy")
class Flicker(unittest.TestCase):
    def scene(self):
        """Two faults (four square decimetres in one plane, one half a millimetre over it) among four that are none."""
        tri, part, paint = [], [], []

        def add(faces, p, m):
            tri.extend(faces), part.extend([p]*len(faces)), paint.extend([m]*len(faces))
        add(quad(0, 0, 1, 1, 0), 0, 0)
        add(quad(.2, .2, .4, .4, 0), 1, 1)
        add(quad(.5, .5, .6, .6, .0005), 2, 1)
        add(quad(.7, .7, .8, .8, .003), 3, 1)                       # three millimetres above
        add(quad(.1, .7, .2, .8, 0, False), 4, 1)                   # faces away
        add(quad(.7, .1, .9, .3, 0), 5, 1)                          # lies under a lid
        add(quad(.6, 0, 1, .4, .01)+quad(.6, 0, 1, .4, .01, False), 6, 0)
        return np.array(tri, float), np.array(part), np.array(paint)

    def test_the_planted_faults_are_found_and_nothing_else(self):
        from Tools.qa.flicker import find
        tri, part, paint = self.scene()
        hits = find(tri, part, paint)
        at = {}
        for a, b, s in zip(part[hits["a"]], part[hits["b"]], hits["area"]):
            at[max(a, b)] = at.get(max(a, b), 0.)+s
        self.assertEqual(set(at), {1, 2})
        self.assertAlmostEqual(at[1], .04, 3)
        self.assertAlmostEqual(at[2], .01, 3)

    def test_a_panel_before_the_middle_does_not_hide_the_edge(self):
        """Anchorage's pillars: a plate in the plane of a larger one, and a panel an inch before the middle of both. The plate's rim is open."""
        from Tools.qa.flicker import find
        panel = quad(.3, .3, .7, .7, .025)+quad(.3, .3, .7, .7, .025, False)
        faces, part, paint = quad(0, 0, 1, 1, 0)+quad(.2, .2, .8, .8, 0)+panel, [0, 0, 1, 1, 2, 2, 2, 2], [0, 0, 1, 1, 2, 2, 2, 2]
        self.assertAlmostEqual(find(np.array(faces, float), part, paint)["area"].sum(), .36, 3)
        faces[4:] = quad(0, 0, 1, 1, .025)+quad(0, 0, 1, 1, .025, False)              # (one that covers all of the plate, from the side as well)
        self.assertEqual(len(find(np.array(faces, float), part, paint)["area"]), 0)

    def count(self, groups, turn=slice(None, None, -1)):
        from Tools.qa.flicker import find
        names = sorted({m for _, m, _ in groups})
        part = np.concatenate([np.full(len(t), i) for i, (_, _, t) in enumerate(groups)])
        paint = np.concatenate([np.full(len(t), names.index(m)) for _, m, t in groups])
        return find(np.concatenate([t for _, _, t in groups])[:, turn], part, paint), part         # (mirrored axes turn the faces round)

    def test_the_mending_step(self):
        """One sheet in the plane of a larger one comes 1.5 mm out of it, and one that lies there twice goes."""
        import apart
        from wyvern_refit_mesh import Glb
        with tempfile.TemporaryDirectory() as where:
            path = Path(where)/"two.glb"
            self.write(path, [("floor", 0, quad(0, 0, 1, 1, 0)), ("again", 0, [[a, b, d] for a, b, c, d in [((0, 0, 0), (1, 0, 0), None, (0, 1, 0))]]
                              + [[(1, 0, 0), (1, 1, 0), (0, 1, 0)]]), ("mat", 1, quad(.2, .2, .4, .4, 0)), ("back", 0, quad(0, 0, 1, 1, 0, False))])
            twice, (was, left) = apart.single(Glb(path)), apart.file(path)
            self.assertAlmostEqual(twice, 1., 4)                    # (cut along the other diagonal; the back of the floor stays)
            self.assertAlmostEqual(was, .04, 4)
            self.assertEqual(left, 0.)
            after = {n: t for n, _, t in pieces(path)}
            self.assertAlmostEqual(np.abs(after["mat"][:, :, 1]).max(), .0015, 4)
            self.assertEqual({n: len(t) for n, t in after.items()}.get("back"), 2)

    def test_a_wall_that_stands_still_pushes_the_fitting(self):
        """What hangs on a wall of another model is parted from it, and only the fitting moves."""
        import apart
        from wyvern_refit_mesh import Glb
        with tempfile.TemporaryDirectory() as where:
            path = Path(where)/"fitting.glb"
            self.write(path, [("box", 0, quad(.2, .2, .4, .4, 0)), ("lid", 0, quad(.6, .6, .7, .7, .1))])
            doc = Glb(path)
            was, left = apart.settle(doc, still=np.array(quad(0, 0, 1, 1, 0), float)[:, :, (0, 1, 2)])
            self.assertAlmostEqual(was, .04, 4)
            self.assertEqual(left, 0.)

    def test_small_things_move_less(self):
        """A dial of 3 cm: the mark in its plane comes out by a third of a millimetre, the one that stands out by 0.4 mm already stays where it was drawn."""
        import apart
        with tempfile.TemporaryDirectory() as where:
            path = Path(where)/"dial.glb"
            self.write(path, [("dial", 0, quad(0, 0, .03, .03, 0)), ("mark", 1, quad(.004, .004, .008, .02, 0)), ("raised", 1, quad(.02, .004, .024, .02, .0004))])
            was, left = apart.held(path)
            self.assertAlmostEqual(was*1.e4, .64, 2)
            self.assertEqual(left, 0.)
            after = {n: np.abs(t[:, :, 1]).max() for n, _, t in pieces(path)}
            self.assertAlmostEqual(after["mark"], .00025*1.25, 5)
            self.assertAlmostEqual(after["raised"], .0004, 6)

    def test_a_mirrored_part_shows_its_other_side(self):
        """Bastion's starboard portal is her port one with a negative scale: its triangles run the other way round and still face the same way. What it backs on to must stay, what lies in one plane with it must part."""
        import apart
        from wyvern_refit_mesh import Glb
        with tempfile.TemporaryDirectory() as where:
            path = Path(where)/"mirrored.glb"
            self.write(path, [("floor", 0, quad(0, 0, 1, 1, 0)), ("under", 0, quad(-1, 0, 0, 1, 0, False)), ("mat", 1, quad(-.4, .2, -.2, .4, 0))])
            doc = Glb(path)
            for node in doc.doc["nodes"][1:]:
                node["scale"] = [-1., 1., 1.]
            doc.write(path)
            self.assertEqual(apart.single(Glb(path)), 0.)
            was, left = apart.file(path)
            self.assertAlmostEqual(was, .04, 4)
            self.assertEqual(left, 0.)

    def write(self, path, sheets):
        from wyvern_refit_mesh import Glb
        blank = Glb()
        for name, paint, tri in sheets:
            slot = blank.material(f"paint{paint}")
            at = np.array(tri, np.float32).reshape(-1, 3)
            prim = {"attributes": {"POSITION": blank.add(at, "POSITION")}, "indices": blank.add(np.arange(len(at), dtype=np.uint32), "indices"), "material": slot}
            blank.doc["meshes"].append({"name": name, "primitives": [prim]})
            blank.doc["nodes"].append({"name": name, "mesh": len(blank.doc["meshes"])-1})
            blank.doc["scenes"][0]["nodes"].append(len(blank.doc["nodes"])-1)
        blank.write(path)

    def test_the_ships_have_none(self):
        import apart
        from wyvern_refit_mesh import Glb
        if not any((SHIPS/hull).exists() for hull, _ in MOVING.values()):
            self.skipTest("the ships' meshes are not part of the repository")
        for ship, (hull, parts) in MOVING.items():
            path = SHIPS/hull
            if not path.exists():
                continue
            report = {p["name"]: p for p in json.loads((ROOT/f"Content/Ships/V7/{ship}_v7_report.json").read_text())["parts"]}
            body = [g for g in pieces(path) if len(g[2])]
            with self.subTest(ship=ship, what="hull"):
                own = [(n, m, t[:, :, (0, 2, 1)]) for n, m, t in body]            # (in the file's axes, as the mending step saw her)
                self.assertLess(self.count(own, slice(None))[0]["area"].sum(), LIMIT)
            with self.subTest(ship=ship, what="hull, one paint over itself"):
                self.assertLess(apart.settle(Glb(path), passes=0)[0], ALIKE)
            for file in (path, *(SHIPS/f for files in parts.values() for f in files)):
                with self.subTest(ship=ship, what="lies there twice", file=file.name):
                    self.assertLess(apart.single(Glb(file)), LIMIT)
            for pose in (0., 1.):
                moving = [(n, m, turned(t, {**report[name], **report[name].get("fitted", {})}, pose))
                          for name, files in parts.items() for f in files for n, m, t in pieces(SHIPS/f) if len(t)]
                if ship == "wyvern":
                    moving += landing(1.-pose)
                hits, part = self.count(body+moving)
                own = (part[hits["a"]] >= len(body)) | (part[hits["b"]] >= len(body))
                with self.subTest(ship=ship, what="moving parts", stowed=bool(pose)):
                    self.assertLess(hits["area"][own].sum(), LIMIT)


if __name__ == "__main__":
    unittest.main()
