#!/usr/bin/env python3
"""Surfaces that flicker: two of them in (nearly) one plane, facing the same way, one lying in the other (z-fighting).

    from Tools.qa.flicker import find, rows
    hits = find(tri, part, mat)              # tri (N,3,3) in metres, part and mat a number for each triangle
    for r in rows(hits, part_names, mat_names): print(r)

For single things built of many small and round parts: ships, props, clothes. Towns of placed parts are coplanar.py's, which cuts each part
once into flat patches and borrows seen() from here. Two triangles are a hit when they differ in part or material, face
the same way within ANGLE, lie closer than GAP where they overlap, and overlap by more than AREA. What something else covers is left
out (SEEN). Needs numpy and numba (Tools/tests/requirements.txt); a test without them is skipped, not failed."""
import math
import numpy as np
from numba import njit, prange

GAP = .0008      # metres. The engine rounds a mesh's positions to a grid of at most 1/16 cm, so below this they can meet at any distance
ANGLE = 2.       # degrees between the two faces
AREA = 2.e-5     # square metres of one pair of triangles (a fifth of a square centimetre)
IN = .015        # metres inside a corner of what two faces share: there too it is looked whether something covers them
SEEN = .2        # metres: a face with something this close before it in every direction is not seen

@njit(cache=True)
def _build(lo, hi, mid, leaf):
    """A tree of boxes over the triangles: order, and for each node its box, first, count, and right child (left is the next one)."""
    n = len(mid); order = np.arange(n); size = 2*max(1, 2*n//leaf+2)
    nlo = np.empty((size, 3)); nhi = np.empty((size, 3)); first = np.zeros(size, np.int64); count = np.zeros(size, np.int64); right = np.zeros(size, np.int64)
    stack = [(0, n, -1)]; used = 0
    while stack:
        a, b, parent = stack.pop(); me = used; used += 1
        if parent >= 0: right[parent] = me
        l = np.full(3, 1e30); h = np.full(3, -1e30); cl = np.full(3, 1e30); ch = np.full(3, -1e30)
        for k in range(a, b):
            t = order[k]
            for c in range(3):
                l[c] = min(l[c], lo[t, c]); h[c] = max(h[c], hi[t, c]); cl[c] = min(cl[c], mid[t, c]); ch[c] = max(ch[c], mid[t, c])
        nlo[me] = l; nhi[me] = h; first[me] = a; count[me] = 0
        if b-a <= leaf: count[me] = b-a; continue
        ax = 0
        for c in range(1, 3):
            if ch[c]-cl[c] > ch[ax]-cl[ax]: ax = c
        part = order[a:b].copy(); key = np.empty(b-a)
        for k in range(b-a): key[k] = mid[part[k], ax]
        order[a:b] = part[np.argsort(key)]; m = (a+b)//2
        stack.append((m, b, me)); stack.append((a, m, -1))
    return order, nlo[:used], nhi[:used], first[:used], count[:used], right[:used]

@njit(cache=True)
def _shared(p, q, n):
    """What two triangles share seen along n: its corners in the two axes that lie flattest, how many, and the three axes."""
    ax = 0
    for c in range(1, 3):
        if abs(n[c]) > abs(n[ax]): ax = c
    u = (ax+1) % 3; v = (ax+2) % 3
    P = np.zeros((12, 2)); Q = np.zeros((12, 2)); m = 3
    for k in range(3): P[k, 0] = p[k, u]; P[k, 1] = p[k, v]
    turn = (q[1, u]-q[0, u])*(q[2, v]-q[0, v])-(q[1, v]-q[0, v])*(q[2, u]-q[0, u]); s = 1. if turn > 0 else -1.
    for e in range(3):
        a0 = q[e, u]; a1 = q[e, v]; b0 = q[(e+1) % 3, u]; b1 = q[(e+1) % 3, v]; k2 = 0
        for k in range(m):
            x0 = P[k, 0]; y0 = P[k, 1]; x1 = P[(k+1) % m, 0]; y1 = P[(k+1) % m, 1]
            d0 = s*((b0-a0)*(y0-a1)-(b1-a1)*(x0-a0)); d1 = s*((b0-a0)*(y1-a1)-(b1-a1)*(x1-a0))
            if d0 >= 0: Q[k2, 0] = x0; Q[k2, 1] = y0; k2 += 1
            if (d0 > 0 and d1 < 0) or (d0 < 0 and d1 > 0):
                t = d0/(d0-d1); Q[k2, 0] = x0+t*(x1-x0); Q[k2, 1] = y0+t*(y1-y0); k2 += 1
        m = k2
        if m < 3: break
        for k in range(m): P[k, 0] = Q[k, 0]; P[k, 1] = Q[k, 1]
    return P, m, ax, u, v

@njit(cache=True)
def _overlap(p, q, n):
    """The area two triangles share seen along n, the middle of it, and how far apart they are there."""
    P, m, ax, u, v = _shared(p, q, n)
    if m < 3: return 0., 0., 0., 0., 9.
    area = 0.; cx = 0.; cy = 0.
    for k in range(m):
        x0 = P[k, 0]; y0 = P[k, 1]; x1 = P[(k+1) % m, 0]; y1 = P[(k+1) % m, 1]
        area += x0*y1-x1*y0; cx += x0; cy += y0
    cx /= m; cy /= m; area = abs(area)*.5/abs(n[ax])
    # heights along the axis at that middle, on either plane
    def_n = np.cross(q[1]-q[0], q[2]-q[0]); own = np.cross(p[1]-p[0], p[2]-p[0])
    zp = p[0, ax]-(own[u]*(cx-p[0, u])+own[v]*(cy-p[0, v]))/own[ax]
    zq = q[0, ax]-(def_n[u]*(cx-q[0, u])+def_n[v]*(cy-q[0, v]))/def_n[ax]
    out = np.zeros(3); out[u] = cx; out[v] = cy; out[ax] = zp
    return area, out[0], out[1], out[2], (zq-zp)*abs(n[ax])*(1. if n[ax] > 0 else -1.)

@njit(cache=True, parallel=True)
def _pairs(tri, lo, hi, nor, group, same, gap, cosine, least, order, nlo, nhi, first, count, right, most):
    n = len(tri); out = np.zeros((most, 7)); ids = np.zeros((most, 2), np.int64); lanes = 64; got = np.zeros(lanes, np.int64); room = most//lanes
    for lane in prange(lanes):
        stack = np.zeros(96, np.int64)
        for i in range(lane, n, lanes):
            if nor[i, 0] == 0 and nor[i, 1] == 0 and nor[i, 2] == 0: continue
            top = 1; stack[0] = 0
            while top:
                top -= 1; k = stack[top]
                if nlo[k, 0] > hi[i, 0]+gap or nhi[k, 0] < lo[i, 0]-gap or nlo[k, 1] > hi[i, 1]+gap or nhi[k, 1] < lo[i, 1]-gap or nlo[k, 2] > hi[i, 2]+gap or nhi[k, 2] < lo[i, 2]-gap: continue
                if count[k] == 0: stack[top] = k+1; stack[top+1] = right[k]; top += 2; continue
                for s in range(first[k], first[k]+count[k]):
                    j = order[s]
                    if j <= i or (group[i] == group[j] and not same): continue
                    if nor[i, 0]*nor[j, 0]+nor[i, 1]*nor[j, 1]+nor[i, 2]*nor[j, 2] < cosine: continue
                    if lo[j, 0] > hi[i, 0]+gap or hi[j, 0] < lo[i, 0]-gap or lo[j, 1] > hi[i, 1]+gap or hi[j, 1] < lo[i, 1]-gap or lo[j, 2] > hi[i, 2]+gap or hi[j, 2] < lo[i, 2]-gap: continue
                    a, x, y, z, g = _overlap(tri[i], tri[j], nor[i])
                    if a < least or abs(g) > gap or got[lane] >= room: continue
                    w = lane*room+got[lane]; got[lane] += 1; ids[w, 0] = i; ids[w, 1] = j
                    out[w, 0] = a; out[w, 1] = x; out[w, 2] = y; out[w, 3] = z; out[w, 4] = g
    return ids, out, got, room

@njit(cache=True, parallel=True)
def _spots(tri, ids, nor):
    """Twelve places over what each pair shares: just inside its corners (IN), and spread between them and the middle. A panel that stands
    before the middle of a plate leaves the plate's edge in sight."""
    out = np.zeros((len(ids), 12, 3))
    for i in prange(len(ids)):
        p = tri[ids[i, 0]]; P, m, ax, u, v = _shared(p, tri[ids[i, 1]], nor[ids[i, 0]]); own = np.cross(p[1]-p[0], p[2]-p[0])
        cx = P[:m, 0].mean(); cy = P[:m, 1].mean()
        for k in range(12):
            a = k % m; b = (a+1) % m; h = 0. if k < m else ((k//m)*.37) % 1.; x = P[a, 0]+(P[b, 0]-P[a, 0])*h; y = P[a, 1]+(P[b, 1]-P[a, 1])*h
            far = math.sqrt((x-cx)**2+(y-cy)**2); pull = min(IN/far, .4) if far > 1e-9 else 0.
            if k >= 2*m: pull = max(pull, .45)
            x += (cx-x)*pull; y += (cy-y)*pull
            out[i, k, u] = x; out[i, k, v] = y; out[i, k, ax] = p[0, ax]-(own[u]*(x-p[0, u])+own[v]*(y-p[0, v]))/own[ax]
    return out

@njit(cache=True, parallel=True)
def _covered(tri, nlo, nhi, first, count, right, order, at, nor, ways, reach):
    """For each place: does everything looking out of it meet something within reach?"""
    res = np.zeros(len(at), np.bool_)
    for i in prange(len(at)):
        n = nor[i]; t = np.array([1., 0., 0.]) if abs(n[0]) < .8 else np.array([0., 1., 0.]); a = np.cross(n, t); a /= np.sqrt((a*a).sum()); b = np.cross(n, a); stack = np.zeros(96, np.int64)
        free = False
        for w in range(len(ways)):
            d = a*ways[w, 0]+b*ways[w, 1]+n*ways[w, 2]; o = at[i]; hit = False; top = 1; stack[0] = 0
            while top and not hit:
                top -= 1; k = stack[top]; t0 = 0.; t1 = reach
                for c in range(3):
                    if abs(d[c]) < 1e-12:
                        if o[c] < nlo[k, c] or o[c] > nhi[k, c]: t1 = -1.
                        continue
                    u = (nlo[k, c]-o[c])/d[c]; v = (nhi[k, c]-o[c])/d[c]
                    t0 = max(t0, min(u, v)); t1 = min(t1, max(u, v))
                if t0 > t1: continue
                if count[k] == 0: stack[top] = k+1; stack[top+1] = right[k]; top += 2; continue
                for s in range(first[k], first[k]+count[k]):
                    p = tri[order[s]]; e1 = p[1]-p[0]; e2 = p[2]-p[0]; h = np.cross(d, e2); det = (e1*h).sum()
                    if abs(det) < 1e-14: continue
                    r = o-p[0]; u = (r*h).sum()/det
                    if u < 0 or u > 1: continue
                    q = np.cross(r, e1); v = (d*q).sum()/det
                    if v < 0 or u+v > 1: continue
                    if 0 < (e2*q).sum()/det < reach: hit = True; break
            if not hit: free = True; break
        res[i] = not free
    return res

def _ways():
    """Straight out, and three rings round it down to 12 degrees over the surface."""
    w = [(0., 0., 1.)]
    for up, n in ((60, 6), (32, 10), (12, 12)):
        u = math.radians(up); w += [(math.cos(u)*math.cos(2*math.pi*(k+.3)/n), math.cos(u)*math.sin(2*math.pi*(k+.3)/n), math.sin(u)) for k in range(n)]
    return np.array(w)

def seen(points, normals, triangles, reach=SEEN, off=5.e-5):
    """For each point on a surface: is there open air before it, or something within reach that covers it in every direction?"""
    tri = np.ascontiguousarray(np.asarray(triangles, np.float64)); lo, hi = tri.min(1), tri.max(1); order, *rest = _build(lo, hi, (lo+hi)*.5, 8)
    nor = np.asarray(normals, np.float64); nor = nor/np.maximum(np.linalg.norm(nor, axis=1), 1e-12)[:, None]
    return ~_covered(tri, *rest, order, np.ascontiguousarray(np.asarray(points, np.float64)+nor*off), np.ascontiguousarray(nor), _ways(), reach)

def find(tri, part, mat, gap=GAP, angle=ANGLE, area=AREA, seen=SEEN, same=False, most=6400000):
    """Hits as a dict of arrays: a, b (triangles), area, at (N,3), gap (how far b stands before a). same=True: also within one part and material."""
    tri = np.ascontiguousarray(np.asarray(tri, np.float64)); part = np.asarray(part, np.int64); mat = np.asarray(mat, np.int64)
    n = np.cross(tri[:, 1]-tri[:, 0], tri[:, 2]-tri[:, 0]); l = np.linalg.norm(n, axis=1); nor = np.where(l[:, None] > 1e-10, n/np.maximum(l, 1e-10)[:, None], 0.)
    lo, hi = tri.min(1), tri.max(1); tree = _build(lo, hi, (lo+hi)*.5, 8); order, rest = tree[0], tree[1:]
    group = part*(int(mat.max())+1 if len(mat) else 1)+mat
    ids, out, got, room = _pairs(tri, lo, hi, nor, group, same, gap, math.cos(math.radians(angle)), area, order, *rest, most)
    keep = np.concatenate([np.arange(k*room, k*room+got[k]) for k in range(len(got))]).astype(np.int64)
    if (got >= room).any(): print(f"flicker: more than {most} pairs, the rest is not counted")
    ids, out = ids[keep], out[keep]; at = out[:, 1:4]
    if len(ids) and seen > 0:
        # from just before the outer one of the two, or it would cover the other
        off = nor[ids[:, 0]]*(np.maximum(out[:, 4], 0.)+gap*.5+2e-5)[:, None]
        open_ = ~_covered(tri, *rest, order, at+off, nor[ids[:, 0]], _ways(), seen)
        hid = np.flatnonzero(~open_)
        if len(hid):
            more = (_spots(tri, ids[hid], nor)+off[hid, None]).reshape(-1, 3)
            open_[hid] = (~_covered(tri, *rest, order, more, np.repeat(nor[ids[hid, 0]], 12, 0), _ways(), seen)).reshape(-1, 12).any(1)
        ids, out, at = ids[open_], out[open_], at[open_]
    return dict(a=ids[:, 0], b=ids[:, 1], area=out[:, 0], at=at, gap=out[:, 4], nor=nor[ids[:, 0]] if len(ids) else np.zeros((0, 3)), part=part, mat=mat)

def rows(hits, parts, mats, least=1.e-4):
    """One row for every pair of parts and paints, the largest first: (area m2, gap mm, part a, paint a, part b, paint b, place, how many)."""
    G = {}
    for k in range(len(hits['a'])):
        a, b = hits['a'][k], hits['b'][k]; x = (int(hits['part'][a]), int(hits['mat'][a])); y = (int(hits['part'][b]), int(hits['mat'][b]))
        G.setdefault((min(x, y), max(x, y)), []).append(k)
    out = []
    for (x, y), ks in G.items():
        w = hits['area'][ks]; s = float(w.sum())
        if s < least: continue
        big = ks[int(np.argmax(w))]
        out.append((s, float((np.abs(hits['gap'][ks])*w).sum()/s*1000), parts[x[0]], mats[x[1]], parts[y[0]], mats[y[1]], tuple(np.round(hits['at'][big], 3)), len(ks)))
    return sorted(out, key=lambda r: -r[0])
