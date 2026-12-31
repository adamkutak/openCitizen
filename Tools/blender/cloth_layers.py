"""Keeps two layers of cloth from lying in one plane, where they would flicker: the last step before a garment becomes a mesh.

A cuff, belt or hem that lies closer than a millimetre over another dye is lifted off it; what lay a little under the other goes down
instead. The smaller piece moves, along its own cloth, and only where the two meet."""
from collections import Counter

from mathutils import Vector
from mathutils.bvhtree import BVHTree

GAP = .10           # cm between two layers afterwards
TIE = .012          # cm: closer than this neither lies over the other


def _pieces(count, faces):
    """The sewn piece each point belongs to."""
    up = list(range(count))

    def root(i):
        while up[i] != i:
            up[i] = up[up[i]]
            i = up[i]
        return i
    for f in faces:
        a = root(f[0])
        for k in f[1:]:
            up[root(k)] = a
    return [root(i) for i in range(count)]


def spread(g, passes=4):
    """g: the garment under construction (points p, faces f, dyes mat, scale s = one centimetre). Returns how many points moved."""
    s, gap, tie = g.s, GAP*g.s, TIE*g.s
    piece = _pieces(len(g.p), g.f)
    # (The bare skin of the hands is a dye of its own.)
    dye = ["skin" if i in g.hands else m for i, m in enumerate(g.mat)]
    size, moved = Counter(), set()
    for f in g.f:
        for a, b in zip(f[1:-1], f[2:]):
            size[piece[f[0]]] += (g.p[a]-g.p[f[0]]).cross(g.p[b]-g.p[f[0]]).length/2.
    for _ in range(passes):
        normal, face_normal = [Vector() for _ in g.p], []
        for f in g.f:
            n = Vector()
            for a, b in zip(f[1:-1], f[2:]):
                n += (g.p[a]-g.p[f[0]]).cross(g.p[b]-g.p[f[0]])
            face_normal.append(n.normalized() if n.length > 1.e-12 else None)
            for k in f:
                normal[k] += n
        tree = BVHTree.FromPolygons(g.p, g.f)
        want = {}
        for i, f in enumerate(g.f):
            n = face_normal[i]
            if n is None:
                continue
            own = piece[f[0]]
            middle = sum((g.p[k] for k in f), Vector())/len(f)
            for at in (middle, *((g.p[k]+middle)/2. for k in f)):
                # Down through everything from a gap above to a gap below.
                start, left = at+n*gap, 2.*gap
                while left > 0.:
                    hit, m, k, d = tree.ray_cast(start, -n, left)
                    if hit is None:
                        break
                    other = piece[g.f[k][0]]
                    if other != own and dye[k] != dye[i] and m.dot(n) > .97 and (size[own], own) < (size[other], other):
                        lies = (at-hit).dot(n)
                        go = gap-lies if lies > -tie else -gap-lies
                        for v in f:
                            if abs(go) > abs(want.get(v, 0.)):
                                want[v] = go
                        break
                    step = d+.002*s
                    start, left = start-n*step, left-step
        want = {v: go for v, go in want.items() if abs(go) > .04*gap}
        if not want:
            break
        for v, go in want.items():
            if normal[v].length > 1.e-12:
                g.p[v] = g.p[v]+normal[v].normalized()*go
                moved.add(v)
    return len(moved)
