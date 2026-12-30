"""Pulls apart what lies in one plane and would flicker (Tools/qa/flicker.py finds it): the last step of a ship's builder.

Of two surfaces that share a plane the smaller one moves, a millimetre and a half, along its own faces: outwards, or inwards if it had been a
little under the other before. Only the flat of it that is at fault moves, and what hangs on its corners stretches along. Shading, UVs
and wear stay as they are."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from Tools.qa import flicker  # noqa: E402

STEP = .0015        # metres between the two afterwards (the engine rounds to a grid of at most .0006)
TIE = .0001         # closer than this neither lies over the other
FLAT = 3.           # degrees between neighbours of one flat
MOST = .012         # no sheet goes further than this from where it was drawn,
ALIKE = .012


def _placed(doc):
    """Every primitive with a mesh node: (node, primitive, 4x4)."""
    d = doc.doc
    out = []

    def go(i, m):
        n = d["nodes"][i]
        if "matrix" in n:
            m = m @ np.array(n["matrix"], float).reshape(4, 4).T
        else:
            x, y, z, w = n.get("rotation", (0, 0, 0, 1))
            t = np.eye(4)
            t[:3, :3] = np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                                  [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]) * np.array(n.get("scale", (1, 1, 1)), float)
            t[:3, 3] = n.get("translation", (0, 0, 0))
            m = m @ t
        if "mesh" in n:
            out.extend((i, p, m) for p in d["meshes"][n["mesh"]]["primitives"])
        for c in n.get("children", ()):
            go(c, m)
    for i in d["scenes"][d.get("scene", 0)]["nodes"]:
        go(i, np.eye(4))
    return out


def faces_of(doc, p, m):
    """Its triangles, as they turn where they stand: a mirrored node (a negative scale) shows the other side of each."""
    f = np.array(doc.read(p["indices"]), np.int64).reshape(-1, 3)
    return f[:, ::-1] if np.linalg.det(m[:3, :3]) < 0. else f


def _own(doc):
    """Meshes that several nodes share get a copy each (of the places alone): what is mended on one must not move the others."""
    d, seen = doc.doc, set()
    for n in d["nodes"]:
        if "mesh" not in n:
            continue
        if n["mesh"] in seen:
            mesh = d["meshes"][n["mesh"]]
            d["meshes"].append({**mesh, "primitives": [{**p, "attributes": dict(p["attributes"])} for p in mesh["primitives"]]})
            n["mesh"] = len(d["meshes"])-1
        seen.add(n["mesh"])
    used = set()
    for mesh in d["meshes"]:
        for p in mesh["primitives"]:
            k = p["attributes"]["POSITION"]
            if k in used:
                p["attributes"]["POSITION"] = k = doc.add(np.array(doc.read(k), np.float32), "POSITION")
            used.add(k)


def _sheets(faces, nor, weld):
    """Two numbers for each triangle: the flat (or gently bending) sheet it belongs to, and the body. Two faces hang together where they
    share an edge that no third one has, or the very same points: what only stands against something else is not part of it."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    n = len(faces)
    raw = np.concatenate([faces[:, (0, 1)], faces[:, (1, 2)], faces[:, (2, 0)]])
    who = np.tile(np.arange(n), 3)

    def pairs(edges, most):
        e = np.sort(edges, 1)
        order = np.lexsort((e[:, 1], e[:, 0]))
        e, w = e[order], who[order]
        new = np.r_[True, (e[1:] != e[:-1]).any(1)]
        size = np.diff(np.r_[np.flatnonzero(new), len(e)])[np.cumsum(new)-1]
        k = np.flatnonzero(~new[1:] & (size[1:] <= most))
        return w[k], w[k+1]
    a, b = (np.concatenate(x) for x in zip(pairs(weld[raw], 2), pairs(raw, 1 << 30)))
    flat = (nor[a]*nor[b]).sum(1) > np.cos(np.radians(FLAT))
    return tuple(connected_components(coo_matrix((np.ones(k.sum()), (a[k], b[k])), (n, n)), False)[1] for k in (flat, np.ones(len(a), bool)))


def single(doc):
    """Takes out what lies twice in one place, in one paint and facing one way: a triangle that another sheet covers whole. What stands back to
    back stays: those are the two sides of one sheet, and each is hidden from the other. Returns the square metres taken out."""
    _own(doc)
    prims, tri, part, mat, flat, off = _placed(doc), [], [], [], [], 0
    for k, (_, p, m) in enumerate(prims):
        world = np.array(doc.read(p["attributes"]["POSITION"]), float) @ m[:3, :3].T + m[:3, 3]
        faces = faces_of(doc, p, m)
        t = world[faces]
        nor = np.cross(t[:, 1]-t[:, 0], t[:, 2]-t[:, 0])
        weld = np.unique(np.round(world*1.e5).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
        flat.append(_sheets(faces, nor/np.maximum(np.linalg.norm(nor, axis=1), 1.e-12)[:, None], weld)[0]+off)
        tri.append(t), part.append(np.full(len(t), k)), mat.append(np.full(len(t), p.get("material", 0)))
        off += len(t)
    tri, part, mat, flat = map(np.concatenate, (tri, part, mat, flat))
    n = np.cross(tri[:, 1]-tri[:, 0], tri[:, 2]-tri[:, 0])
    size = np.linalg.norm(n, axis=1)*.5
    gone = np.zeros(len(tri), bool)
    # The very same triangle again: the first one stays.
    q = np.round(tri*1.e4).astype(np.int64)
    q = np.take_along_axis(q, np.lexsort((q[:, :, 2], q[:, :, 1], q[:, :, 0]), axis=1)[:, :, None], 1).reshape(len(tri), 9)
    way = np.take_along_axis(np.sign(np.round(n/np.maximum(size, 1.e-12)[:, None], 3)), np.abs(n).argmax(1)[:, None], 1)
    _, first, again = np.unique(np.c_[mat, way, q].astype(np.int64), axis=0, return_index=True, return_inverse=True)
    gone |= (first[again.reshape(-1)] != np.arange(len(tri))) & (size > 1.e-9)
    # And one cut up differently: a triangle goes if a single larger sheet (or an earlier one of its size) covers all of it.
    left = np.flatnonzero(~gone)
    h = flicker.find(tri[left], part[left], mat[left], gap=.00005, area=1.e-9, seen=0, same=True)
    a, b, w = left[h["a"]], left[h["b"]], h["area"]
    k = mat[a] == mat[b]
    a, b, w = np.r_[a[k], b[k]], np.r_[b[k], a[k]], np.r_[w[k], w[k]]
    sheet = np.bincount(flat[left], size[left], off)
    big = np.round(sheet, 6)
    k = (flat[a] != flat[b]) & ((big[flat[b]] > big[flat[a]]) | ((big[flat[b]] == big[flat[a]]) & (flat[b] < flat[a])))
    pair, i = np.unique(np.stack((a[k], flat[b[k]]), 1), axis=0, return_inverse=True)
    if len(pair):
        whole = np.bincount(i.reshape(-1), w[k]) > .995*size[pair[:, 0]]
        gone[pair[whole, 0]] = True
    start = 0
    for _, p, _ in prims:
        faces = np.array(doc.read(p["indices"])).reshape(-1, 3)
        k = gone[start:start+len(faces)]
        start += len(faces)
        if k.all():
            for node in doc.doc["nodes"]:
                mesh = doc.doc["meshes"][node["mesh"]] if "mesh" in node else {"primitives": ()}
                if any(x is p for x in mesh["primitives"]):
                    mesh["primitives"] = [x for x in mesh["primitives"] if x is not p]
                    if not mesh["primitives"]:
                        del node["mesh"]
        elif k.any():
            p["indices"] = doc.add(faces[~k].reshape(-1), "indices")
    if gone.any():
        full = [i for i, m in enumerate(doc.doc["meshes"]) if m["primitives"]]
        for node in doc.doc["nodes"]:
            if "mesh" in node:
                node["mesh"] = full.index(node["mesh"])
        doc.doc["meshes"] = [doc.doc["meshes"][i] for i in full]
        doc.compact()
    return float(size[gone].sum())


def rounding(doc):
    """Metres between two steps of the grid the engine rounds this mesh to: 2^-(7-log2 of half a cluster's diagonal in cm) cm, at most 1/16 cm
    (NaniteEncode.cpp, CalculateQuantizedPositionsUniformGrid). The clusters of 128 triangles are made here by halving the longest side."""
    tri = np.concatenate([(np.array(doc.read(p["attributes"]["POSITION"]), float) @ m[:3, :3].T+m[:3, 3])[faces_of(doc, p, m)] for _, p, m in _placed(doc)])
    middle, todo, sizes = tri.mean(1), [np.arange(len(tri))], []
    while todo:
        i = todo.pop()
        if len(i) <= 128:
            p = tri[i].reshape(-1, 3)
            sizes.append(np.log2(max(np.linalg.norm(np.ptp(p, axis=0))*50., 1.e-3)))
            continue
        i = i[np.argsort(middle[i, np.argmax(np.ptp(middle[i], axis=0))])]
        todo += [i[:len(i)//2], i[len(i)//2:]]
    return .01*2.**-max(7-round(float(np.mean(sizes))), 4)


def settle(doc, passes=24, over=(), still=None, step=STEP, area=flicker.AREA, seen=flicker.SEEN, wait=False, gap=flicker.GAP, most=None):
    """Mends the open document. over: names of paints that lie on top when two sheets are of one size. still: (N,3,3) of others that do not move.
    step, area, seen, gap: smaller for what is held in a hand (held() below). most: how far a sheet may go at all.
    wait: of three in one plane the smallest stays till the others have parted.
    Returns the square metres of flickering surface before and after."""
    _own(doc)
    doc.source = bytearray(doc.source)
    names = [m["name"] for m in doc.doc["materials"]]
    prims, tri, part, mat, flat, off = _placed(doc), [], [], [], [], 0
    data = []
    for k, (node, p, m) in enumerate(prims):
        at = np.array(doc.read(p["attributes"]["POSITION"]), float)
        world = at @ m[:3, :3].T + m[:3, 3]
        faces = faces_of(doc, p, m)
        weld = np.unique(np.round(world*1.e5).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
        t = world[faces]
        nor = np.cross(t[:, 1]-t[:, 0], t[:, 2]-t[:, 0])
        size = np.linalg.norm(nor, axis=1)
        nor = nor/np.maximum(size, 1.e-12)[:, None]
        label, body = _sheets(faces, nor, weld)
        owner = np.zeros(len(at), np.int64)
        owner[faces] = body[:, None]
        weld = np.unique(np.stack((weld, owner), 1), axis=0, return_inverse=True)[1].reshape(-1)       # (points move together within one body only)
        data.append([world, faces, weld, nor, off, m])
        tri.append(t), part.append(np.full(len(t), node)), mat.append(np.full(len(t), p.get("material", 0))), flat.append(label+off)
        off += len(t)
    count = off
    part, mat, flat = map(np.concatenate, (part, mat, flat))
    first = last = None
    gone = np.zeros(count)                                        # how far each sheet has moved so far
    best = kept = None
    since = 0                                                 # turns without anything better
    for turn in range(passes+1):
        T = np.concatenate([d[0][d[1]] for d in data])
        size = np.linalg.norm(np.cross(T[:, 1]-T[:, 0], T[:, 2]-T[:, 0]), axis=1)*.5
        sheet = np.bincount(flat, size, count)
        if still is not None and len(still):
            n = len(still)
            h = flicker.find(np.concatenate([T, still]), np.r_[part, np.full(n, part.max()+1)], np.r_[mat, np.full(n, mat.max()+1)], gap=gap, area=area, seen=seen, same=True)
        else:
            h = flicker.find(T, part, mat, gap=gap, area=area, seen=seen, same=True)
        # (One paint over itself flickers too: its wear and its light differ from sheet to sheet. Only within one sheet they are the same,
        # where its triangles were cut across each other.)
        a, b, g, w = h["a"], h["b"], h["gap"], h["area"]
        k = np.array([x >= count or y >= count or flat[x] != flat[y] or mat[x] != mat[y] for x, y in zip(a, b)], bool)
        a, b, g, w = a[k], b[k], g[k], w[k]
        last = float(w.sum())
        first = last if first is None else first
        # Two paints in one plane come first, for they flicker plainly; one paint over itself only when none of those is left. A step can
        # undo another, so the best state on the way is the one that stays.
        other = (a >= count) | (b >= count) | (mat[np.minimum(a, count-1)] != mat[np.minimum(b, count-1)])
        worth = float(w[other].sum()), last
        if best is None or worth < best:
            best, kept, since = worth, [d[0] for d in data], 0
        else:
            since += 1
        if turn == passes or not len(a):
            break
        if other.any() and (since < 7 or other.all()):            # (what cannot be parted must not keep the rest waiting)
            a, b, g, w = a[other], b[other], g[other], w[other]
        fixed_a, fixed_b = a >= count, b >= count
        sa, sb = np.where(fixed_a, 1.e9, sheet[flat[np.minimum(a, count-1)]]), np.where(fixed_b, 1.e9, sheet[flat[np.minimum(b, count-1)]])
        rank = np.array([names[int(x)] in over if x < len(names) else False for x in range(int(mat.max())+2)])
        ra, rb = rank[np.where(fixed_a, len(rank)-1, mat[np.minimum(a, count-1)])], rank[np.where(fixed_b, len(rank)-1, mat[np.minimum(b, count-1)])]
        alike = np.abs(sa-sb) < .05*np.maximum(sa, sb)
        pick_b = np.where(alike & (ra != rb), rb, sb < sa)       # which of the two moves
        # (What has moved twice and still meets the other took it along by a corner they share: then the other goes, the opposite way.)
        ga, gb = (np.where(x >= count, 1.e9, np.abs(gone[flat[np.minimum(x, count-1)]])) for x in (a, b))
        fair = np.maximum(sa, sb) < 8.*np.minimum(sa, sb)        # (never a hull for a lamp on it)
        pick_b = np.where(fair & (np.where(pick_b, gb-ga, ga-gb) > 1.9*step), ~pick_b, pick_b) & ~fixed_b | fixed_a
        who = np.where(pick_b, b, a)
        lies = np.where(pick_b, g, -g)                            # how far it stands out over the other
        far = step*(1+turn//3)                                    # (what is caught between two others needs a longer step to come out)
        # (Whatever has set out one way goes on that way: between two planes it would go to and fro.)
        way = np.sign(np.round(gone[flat[np.minimum(who, count-1)]], 5))*(who < count)
        move = np.where(np.where(way == 0, lies > -TIE, way > 0), far-lies, -far-lies)
        ok = who < count
        limit = np.where(mat[np.minimum(a, count-1)] == mat[np.minimum(b, count-1)], most or ALIKE, most or MOST)
        ok[ok] = np.abs(gone[flat[who[ok]]]+move[ok]) <= limit[ok]
        if not ok.any():
            break
        rest = np.where(pick_b, a, b)[ok]
        rest = np.where(rest < count, flat[np.minimum(rest, count-1)], -1)
        who, move, w = flat[who[ok]], move[ok], w[ok]
        out, into = np.bincount(who, w*(move > 0), count), np.bincount(who, w*(move < 0), count)
        far = np.zeros(count)
        np.maximum.at(far, who, np.abs(move))
        go = np.where(out >= into, far, -far)*((out+into) > 0)
        go[np.abs(gone+go) > (most or MOST)] = 0.
        # (Three in one plane: if the one it meets sets out the same way itself, both would walk on side by side for ever. The smaller waits.)
        for i in np.argsort(-sheet[who], kind="stable") if wait else ():
            if rest[i] >= 0 and go[rest[i]]*go[who[i]] > 0 and (sheet[rest[i]], rest[i]) > (sheet[who[i]], who[i]):
                go[who[i]] = 0.
        gone += go
        for d in data:
            world, faces, weld, nor, start, _ = d
            mine = go[flat[start:start+len(faces)]]
            s = np.flatnonzero(mine)
            if not len(s):
                continue
            n = int(weld.max())+1
            A, B = np.zeros((n, 3, 3)), np.zeros((n, 3))
            for c in range(3):
                v = weld[faces[s, c]]
                np.add.at(A, v, nor[s][:, :, None]*nor[s][:, None, :])
                np.add.at(B, v, nor[s]*mine[s][:, None])
            hit = np.flatnonzero(np.trace(A, axis1=1, axis2=2) > 0)
            scale = np.trace(A[hit], axis1=1, axis2=2)[:, None, None]
            shift = np.zeros((n, 3))
            shift[hit] = np.linalg.solve(A[hit]/scale+np.eye(3)*1.e-4, (B[hit]/scale[:, 0])[:, :, None])[:, :, 0]
            long = np.linalg.norm(shift, axis=1)
            shift *= np.minimum(1., 2.*np.abs(mine[s]).max()/np.maximum(long, 1.e-12))[:, None]
            d[0] = world+shift[weld]
    last = best[1]
    for (node, p, m), d, at in zip(prims, data, kept):
        d[0] = at
        k = p["attributes"]["POSITION"]
        old = doc.read(k)
        new = ((d[0]-m[:3, 3]) @ np.linalg.inv(m[:3, :3]).T).astype(old.dtype)
        was = np.array(old, float) @ m[:3, :3].T + m[:3, 3]
        moved = np.linalg.norm(d[0]-was, axis=1) > 1.e-6
        old[moved] = new[moved]
        a = doc.doc["accessors"][k]
        if "min" in a:
            a.update(min=old.min(0).tolist(), max=old.max(0).tolist())
        del old
    doc.source = bytes(doc.source)
    return first, last


def file(path, target=None, over=("TYA_Pale",), **how):
    """The same for a finished file, in place."""
    try:
        from .wyvern_refit_mesh import Glb
    except ImportError:
        from wyvern_refit_mesh import Glb
    doc = Glb(Path(path))
    twice = single(doc)
    was, left = settle(doc, over=over, **how)
    if left > 1.e-3:                                          # what the first go left, once more the other way; a worse state is never kept
        left = settle(doc, over=over, wait=True, **how)[1]
    doc.write(Path(target or path))
    if twice > 1.e-4:
        print(f"{Path(path).name}: {twice*1.e4:,.0f} cm2 lay there twice and went out")
    if was > 1.e-4:
        print(f"{Path(path).name}: {was*1.e4:,.0f} cm2 lay in one plane with something else, {left*1.e4:,.0f} still do")
    return was, left


def held(path, target=None, over=()):
    """For what one holds or works with, cups to throttles. Seen from half a metre a smaller gap is enough, and a larger one pulls screws of three
    millimetres and engraved figures out of shape: only what the engine's own rounding could bring together is parted."""
    try:
        from .wyvern_refit_mesh import Glb
    except ImportError:
        from wyvern_refit_mesh import Glb
    gap = min(max(rounding(Glb(Path(path))), .00025), flicker.GAP)
    return file(path, target, over, gap=gap, step=1.25*gap, most=2.5*1.25*gap+1.e-6, area=1.e-6, seen=.05)


def folder(output, over=("TYA_Pale",)):
    """All that a builder has written, but for the collision (what lies in one plane there nobody sees)."""
    for path in sorted(Path(output).glob("**/*.glb")):
        if not path.stem.endswith("_c"):
            file(path, over=over)
    # The importers want no fewer triangles than the builder counted.
    book = Path(output)/"manifest.json"
    if book.exists():
        text = book.read_text(encoding="utf-8")
        manifest = json.loads(text)
        for row in manifest.get("meshes", {}).values():
            if "triangles" in row:
                row["triangles"] = min(row["triangles"], _count(Path(output)/row["filename"]))      # (the builder leaves the backs out of it)
        if manifest != json.loads(text):
            book.write_text(json.dumps(manifest, indent=1)+"\n", encoding="utf-8")


def _count(path):
    from wyvern_refit_mesh import Glb
    return Glb(path).triangles()


if __name__ == "__main__":
    file(*sys.argv[1:3])
