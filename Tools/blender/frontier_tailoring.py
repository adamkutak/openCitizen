"""Lived-in clothes for the ports, the outposts and the working decks.

Four cuts over the artist-made shirt, trousers and boots, whose own folds stay visible:

    rigger    open waistcoat, rolled sleeves and a tool belt (ship work, yards)
    drifter   crossed sleeveless tunic with a sash, a cowl and bound forearms (outposts, streets)
    broker    long open coat over a plain shirt (city people)
    hand      shirt, braces, neckerchief and knee pads (cargo, kitchens, stalls)

Every layer is a sheet over a smoothed measurement of what is already worn below it. Bind-pose
centimetres, front -Y, left +X, as in build_orbital_workwear.py.
"""
from __future__ import annotations

from math import atan2, cos, exp, hypot, pi, sin, sqrt, tau
import os

import numpy as np

from orbital_fabrics import SWATCH_INDEX
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree

from citizen_tailoring import Street, mix, smooth

X, Y, Z = V((1., 0., 0.)), V((0., 1., 0.)), V((0., 0., 1.))
CUTS = ("rigger", "drifter", "broker", "hand", "tunic", "fitter", "tabard")


def curve(v, *knots):
    """Smooth line through (v, value) knots."""
    if v <= knots[0][0]:
        return knots[0][1]
    for (a, p), (b, q) in zip(knots, knots[1:]):
        if v <= b:
            return p+(q-p)*smooth(v, a, b)
    return knots[-1][1]


def taut(radius, angles):
    """Radii of the convex outline around one section."""
    pts = [(r*sin(a), -r*cos(a)) for r, a in zip(radius, angles)]
    order = sorted(set(pts))

    def side(seq):
        out = []
        for p in seq:
            while len(out) > 1 and ((out[-1][0]-out[-2][0])*(p[1]-out[-2][1])
                                    - (out[-1][1]-out[-2][1])*(p[0]-out[-2][0])) <= 0.:
                out.pop()
            out.append(p)
        return out[:-1]
    ring = side(order)+side(order[::-1])
    result = np.array(radius, dtype=float)
    for i, a in enumerate(angles):
        dx, dy = sin(a), -cos(a)
        for (ax, ay), (bx, by) in zip(ring, ring[1:]+ring[:1]):
            ex, ey = bx-ax, by-ay
            det = ex*dy-ey*dx
            if abs(det) < 1.e-9:
                continue
            t, u = (ex*ay-ey*ax)/det, (dx*ay-dy*ax)/det
            if t > 0. and -1.e-6 <= u <= 1.+1.e-6:
                result[i] = max(result[i], t)
    return result


class Hull:
    """How far the clothes reach from the axis of the trunk, by height and angle.

    v runs from below the knees (-1) over the hips (0) to the base of the neck (1). Above the chest
    the rays turn upwards, so one sheet can run from the hem over the shoulder to the collar.
    """
    LOW, HIGH, ROWS, COLS, BEND = -.80, 1., 91, 96, .60

    def __init__(self, g, trees, close=0., flare=.17):
        """close: 0 spans the hollows of the body as a coat does, 1 lies in them. flare: how much wider the hem is than the hip."""
        self.g, s = g, g.s
        table = np.full((self.ROWS, self.COLS), np.nan)
        for j in range(self.ROWS):
            v = self.LOW+(self.HIGH-self.LOW)*j/(self.ROWS-1)
            for i in range(self.COLS):
                a = tau*i/self.COLS-pi
                o, d = self.ray(v, a)
                limit = 1./sqrt((sin(a)/(21.*g.width))**2+(cos(a)/(17.5*s))**2)*(1.+.34*smooth(v, .62, .88))
                reach = None
                for tree in trees:
                    # (From outside where no arm is in the way: from within one meets the inner layer of a crease first.)
                    if v < .14 or (v < .5 and abs(sin(a)) < .6):
                        far = 27.*s
                        hit = tree.ray_cast(o+d*far, -d, far)[3]
                        r = None if hit is None else far-hit
                    else:
                        r = tree.ray_cast(o, d, 36.*s)[3]
                    if r is not None:
                        reach = max(reach or 0., r)
                if reach is not None:
                    table[j, i] = min(reach, limit if v > .14 else 27.*s)
        for j in range(self.ROWS):
            row = table[j]
            good = ~np.isnan(row)
            if good.sum() < 8:
                table[j] = table[j-1] if j else 12.*s
            elif not good.all():
                at = np.arange(self.COLS)
                table[j] = np.interp(at, at[good], row[good], period=self.COLS)

        def wide(t, f):
            pads = [np.roll(t, k, 1) for k in (-1, 0, 1)]
            pads += [np.vstack((t[:1], t[:-1])), np.vstack((t[1:], t[-1:]))]
            return f(pads, axis=0)
        table = wide(table, np.max)
        # Cloth spans the hollows of a body instead of following them, and hangs from the widest point.
        angles = np.arange(self.COLS)*tau/self.COLS-pi
        for j in range(self.ROWS):
            v = self.LOW+(self.HIGH-self.LOW)*j/(self.ROWS-1)
            k = .92*(1.-smooth(v, .52, .80))+.30*smooth(v, .52, .80)
            table[j] += k*(1.-close)*(taut(table[j], angles)-table[j])
        hip = int((.06-self.LOW)/(self.HIGH-self.LOW)*(self.ROWS-1))
        for j in range(hip, -1, -1):
            # In front it falls back towards the legs, so that it lies on them when they come up.
            hang = np.array([.25+.75*smooth(abs(a), .5, 1.4) for a in angles])
            table[j] += hang*np.maximum(table[j+1]*.997-table[j], 0.)
        raw = table.copy()
        for _ in range(5):
            table = wide(table, np.mean)
        # Averaging pulls the steep slope up to the neck inwards. Stay on top of it there.
        v = np.linspace(self.LOW, self.HIGH, self.ROWS)[:, None]
        table = np.where(v > .70, np.maximum(table, raw), table)
        for _ in range(2):
            table = wide(table, np.mean)
        # Flare: a skirt is cut wider at the hem than at the hip.
        table *= 1.+flare*np.clip((.02-v)/.6, 0., 1.)*np.array([.2+.8*smooth(abs(a), .5, 1.4) for a in angles])
        self.table = table
        self.hung = None        # (how the coat over it hangs, from cloth_drape.hang)
        self.rim = self.collar_line()

    def collar_line(self):
        """Top edge of the shirt around the neck, by angle."""
        g, s, n = self.g, self.g.s, self.COLS
        best = [None]*n
        for p in g.fabric["chest"].p:
            dx, dy = p.x-g.neck.x, p.y-(g.neck.y-.5*s)
            if p.z < g.neck.z-7.*s or dx*dx+dy*dy > (11.5*s)**2:
                continue
            i = int(((atan2(dx, -dy)+pi)/tau*n)) % n
            # The highest point, and of those the innermost.
            score = p.z-.25*sqrt(dx*dx+dy*dy)
            if best[i] is None or score > best[i][0]:
                best[i] = (score, p)
        at = [i for i in range(n) if best[i]]
        if len(at) < 20:
            raise ValueError("No collar on the shirt")
        rim = np.column_stack([np.interp(np.arange(n), at, [best[i][1][k] for i in at], period=n) for k in range(3)])
        for _ in range(6):
            rim = (np.roll(rim, 1, 0)+rim+np.roll(rim, -1, 0))/3.
        return rim

    def ray(self, v, a, soft=0.):
        k = max(0., (v-self.BEND)/(1.-self.BEND))
        e = 1.33*k**1.15
        level = Z*sin(e)
        o = self.g.org+Z*((min(v, self.BEND)+.10*min(k, 1.))*self.g.span)
        return o, (X*sin(a)-Y*cos(a))*cos(e)+level

    def reach(self, v, a):
        y = (v-self.LOW)/(self.HIGH-self.LOW)*(self.ROWS-1)
        x = ((a+pi)/tau*self.COLS) % self.COLS
        y = min(max(y, 0.), self.ROWS-1.001)
        j, i = int(y), int(x)
        p, q = y-j, x-i
        t = self.table
        return ((t[j, i]*(1-q)+t[j, (i+1) % self.COLS]*q)*(1-p)
                + (t[j+1, i]*(1-q)+t[j+1, (i+1) % self.COLS]*q)*p)

    def at(self, v, a, off=0.):
        o, d = self.ray(min(v, .93), a)
        p = o+d*(self.reach(min(v, .93), a)+off*self.g.s)
        k = smooth(v, .80, .985)
        if k > 0.:
            x = ((a+pi)/tau*self.COLS) % self.COLS
            i, q = int(x), x-int(x)
            edge = V(self.rim[i]*(1.-q)+self.rim[(i+1) % self.COLS]*q)
            p = p.lerp(edge+((X*sin(a)-Y*cos(a))*.62+Z*.5)*(off*self.g.s), k)
        if self.hung and off > .5:
            low, top, d = self.hung
            y = min(max((v-low)/(top-low)*(len(d)-1), 0.), len(d)-1.001)
            n = d.shape[1]
            x = ((a+pi)/tau*n) % n
            j, i = int(y), int(x)
            q, w = y-j, x-i
            m = (d[j, i]*(1.-w)+d[j, (i+1) % n]*w)*(1.-q)+(d[j+1, i]*(1.-w)+d[j+1, (i+1) % n]*w)*q
            p = p+V(m)*smooth(off, .5, 1.)
        return p

    def drape(self, name, off, low, half, hole, belt, fabric):
        """Let the cloth that lies off (cm) over the clothes hang and crease by itself."""
        from cloth_drape import hang
        g = self.g
        self.hung = hang(name, lambda v, a: self.at(v, a, off+1.4*smooth(-v, .02, .5)), lambda v, a: self.ray(v, a)[1], low, .985, half, hole, belt, .45*off, g.s, fabric)
        self.hung = (*self.hung[:2], tame(self.hung[2], *self.hung[:2], g.s))


def tame(field, low, top, s, free=1., most=2.4):
    """Between belt and armpit loose cloth stood out by up to 8 cm: a slim figure looked stout, and the vest had wings. Skirts swing as they like."""
    rows, cols = field.shape[:2]
    a = np.arange(cols)*2.*pi/cols-pi
    way = np.stack((np.sin(a), -np.cos(a), np.zeros(cols)), -1)
    out = (field*way).sum(-1)/s
    held = np.where(out > free, free+(most-free)*np.tanh((out-free)/(most-free)), out)
    k = np.array([smooth(low+(top-low)*j/(rows-1.), -.06, .06) for j in range(rows)])[:, None]
    return field+way*((held-out)*k*s)[..., None]


class Frontier:
    def __init__(self, g, face):
        self.g, self.s = g, g.s
        self.cut = g.role.partition("_")[0]
        if self.cut == "aid": self.cut = "broker"      # the infirmary's tunic is the broker's in other dyes
        self.street = Street(g, face)
        self.seed = sum(map(ord, g.role))
        self.variant = self.seed % 3
        self.face = face
        # Linings and stitches, which the figures for a distance leave out (build_street_wear.py).
        self.fine = g.fine = set()
        # Neighbours in a crowd should not all carry their bag on the same side.
        self.side = 1. if self.seed % 2 else -1.
        self.hung = False
        self.shirt = None

    # --- cloth ---------------------------------------------------------------------------------

    def bind(self, p):
        """Trunk weights. Only the yoke moves with the sleeve under it. Skirts go with the legs."""
        g, s = self.g, self.s
        t = (p.z-g.org.z)/g.span
        side = smooth(p.x, -6.*s, 6.*s)
        spine = mix({"spine_01": 1.}, {"spine_03": 1.}, smooth(t, .10, .36))
        spine = mix(spine, {"spine_04": 1.}, smooth(t, .36, .60))
        spine = mix(spine, {"spine_05": 1.}, smooth(t, .60, .82))
        spine = mix({"pelvis": 1.}, spine, smooth(t, -.02, .16))
        shoulder = smooth(abs(p.x), 5.*g.width, 15.*g.width)*smooth(t, .62, .92)
        spine = mix(spine, {"clavicle_l" if p.x > 0. else "clavicle_r": 1.}, .82*shoulder)
        spine = mix(spine, {"neck_01": 1.}, .5*smooth(p.z, g.neck.z-1.*s, g.neck.z+4.*s))
        # An arm brought forward takes the shoulder of the shirt with it. What lies on it has to come along,
        # or the shirt climbs over the edge of the armhole. (Only on top: under the arm the sleeve's own weights
        # change so fast that the edge of the vest was crumpled by them.)
        yoke = smooth(abs(p.x), 7.*g.width, 12.*g.width)*smooth(t, .74, .90)
        if yoke > 0.:
            spine = mix(spine, g.fabric["chest"].skin(p), yoke)
        if self.cut == "broker":
            # This coat has the shirt's sleeves for its own: with an arm across the body its armhole stayed behind and stood open, one saw
            # into the coat. Its rim goes with what lies under it, evened out over a hand's breadth or it would crumple under the arm.
            rim = 1.-smooth((p-g.j["upperarm_l" if p.x > 0. else "upperarm_r"]).length, 9.5*s, 20.*s)
            if rim > 0.:
                near = {}
                for d in (Z*0., X, -X, Y, -Y, Z, -Z):
                    for bone, k in g.fabric["chest"].skin(p+d*4.5*s).items():
                        near[bone] = near.get(bone, 0.)+k/7.
                spine = mix(spine, near, .92*rim)
        if t < .06:
            front = smooth(g.org.y-p.y, -7.*s, 3.5*s)
            # (A thin skirt lies on the leg that is behind as well: in a stride the calf came through its hem.)
            if self.cut in ("tunic", "tabard"): front = max(front, smooth(-t, .15, .42))
            leg = smooth(-t, -.05, .15)*(.74+.25*front)
            # Cloth between the legs hangs from both, cloth over one follows that one.
            spine = mix(spine, {"thigh_l": side, "thigh_r": 1.-side}, leg)
        return spine

    def sheet(self, point, material, skin=None, nu=24, nv=24, thick=.55, trim=None, lift=0., rim=.35):
        """A cloth panel with turned edges. point(u, v) is its outer face, u and v in 0..1."""
        g, s = self.g, self.s
        skin = skin or self.bind
        step = .02
        us = [0., .30/nu]+[i/nu for i in range(1, nu)]+[1.-.30/nu, 1.]
        vs = [0., .30/nv]+[i/nv for i in range(1, nv)]+[1.-.30/nv, 1.]
        outer, normal = [], []
        for v in vs:
            row, nrow = [], []
            for u in us:
                p = self.clear(point(u, v), thick-lift)
                du = point(min(u+step, 1.), v)-point(max(u-step, 0.), v)
                dv = point(u, min(v+step, 1.))-point(u, max(v-step, 0.))
                n = du.cross(dv)
                row.append(p)
                nrow.append(n.normalized() if n.length > 1.e-9 else Z)
            outer.append(row)
            normal.append(nrow)
        # Outwards is away from the axis of the part it lies on.
        mid = outer[len(vs)//2][len(us)//2]
        flip = 1. if normal[len(vs)//2][len(us)//2].dot(mid-self.inside(mid)) > 0. else -1.
        top, under = [], []
        for j, row in enumerate(outer):
            t, w = [], []
            for i, p in enumerate(row):
                n = normal[j][i]*flip
                edge = i in (0, len(us)-1) or j in (0, len(vs)-1)
                t.append(g.vert(p+n*((lift-(rim*thick if edge else 0.))*s), skin))
                w.append(g.vert(p+n*((lift-thick)*s), skin))
            top.append(t)
            under.append(w)

        def quad(a, b, c, d):
            g.face((a, b, c, d) if flip > 0. else (d, c, b, a), material)
        for j in range(len(vs)-1):
            for i in range(len(us)-1):
                quad(top[j][i], top[j][i+1], top[j+1][i+1], top[j+1][i])
                self.fine.add(len(g.f))
                quad(under[j+1][i], under[j+1][i+1], under[j][i+1], under[j][i])
        for i in range(len(us)-1):
            quad(under[0][i], under[0][i+1], top[0][i+1], top[0][i])
            quad(top[-1][i], top[-1][i+1], under[-1][i+1], under[-1][i])
        for j in range(len(vs)-1):
            quad(top[j][0], top[j+1][0], under[j+1][0], under[j][0])
            quad(under[j][-1], under[j+1][-1], top[j+1][-1], top[j][-1])
        if trim:
            colour, radius, sides = trim
            k = 3*max(nu, nv)
            for side in sides:
                line = {"l": lambda q: point(.012, q), "r": lambda q: point(.988, q),
                        "b": lambda q: point(q, .012), "t": lambda q: point(q, .988)}[side]
                pts = []
                for i in range(k+1):
                    p = line(.01+.98*i/k)
                    out = (p-self.inside(p)).normalized()
                    pts.append(p+out*((lift+.02)*s))
                g.duct(pts, radius*s, colour, skin, 6)

    def clear(self, p, deep):
        """Over the shoulders the slope is steep and a panel laid by its angle can end up below the shirt. Lift it out."""
        g, s = self.g, self.s
        if self.shirt is None or p.z < g.neck.z-24.*s or abs(p.x) > 22.*s:
            return p
        q, n, _, d = self.shirt.find_nearest(p, 3.*s)
        if q is None:
            return p
        high = (p-q).dot(n)
        need = (max(deep, 0.)+.12+.42*smooth(p.z, g.neck.z-11.*s, g.neck.z-6.*s))*s   # (more on top, where a crouch presses the two together)
        return p if high >= need or d > abs(high)+.4*s else p+n*(need-high)

    def lay_neckline(self):
        """Under a scarf the shirt slopes evenly from its collar to the shoulder.

        On some bodies the shirt keeps a sharp ridge there, a hand's breadth from the neck. It stood out beside the roll.
        """
        g, s = self.g, self.s
        tree = BVHTree.FromPolygons(g.p, g.f[:g.shirt_faces])
        near, far, n = 8.4, 14.6, 72

        def top(a, r):
            hit = tree.ray_cast(g.neck+(X*sin(a)-Y*cos(a))*r*s+Z*12.*s, -Z, 26.*s)[0]
            return None if hit is None else hit.z
        ends = [(top(tau*i/n, near), top(tau*i/n, far)) for i in range(n)]
        moved = 0.
        for i in {i for face in g.f[:g.shirt_faces] for i in face}:
            p = g.p[i]
            x, y = p.x-g.neck.x, p.y-g.neck.y
            r = hypot(x, y)/s
            if not near < r < far or p.z < g.neck.z-9.*s:
                continue
            at = (atan2(x, -y)/tau*n) % n
            a, b, q = ends[int(at) % n], ends[(int(at)+1) % n], at-int(at)
            # (On top of the shoulders only: the chest and the back are round there and have to stay so.)
            side = abs(x)/(r*s)
            if None in a or None in b or side < .80:
                continue
            t = (r-near)/(far-near)
            most = (a[0]*(1.-q)+b[0]*q)*(1.-t)+(a[1]*(1.-q)+b[1]*q)*t+(.25+2.5*(1.-smooth(side, .80, .93)))*s
            if p.z > most:
                moved = max(moved, p.z-most)
                g.p[i] = V((p.x, p.y, most))
        print(f"[Frontier] a ridge of {moved/s:.1f} cm beside the collar laid down", flush=True)
        self.shirt = BVHTree.FromPolygons(g.p, g.f)

    def over(self, p, off):
        """On broad shoulders the muscle beside the neck stands far above what the hull knows. Lift p on top of it."""
        s = self.s
        if self.shirt is None or p.z < self.g.neck.z-16.*s:
            return p
        top = self.shirt.ray_cast(p+Z*9.*s, -Z, 9.*s)[0]
        return p if top is None or top.z+off*s <= p.z else V((p.x, p.y, top.z+off*s))

    def inside(self, p):
        """A point of the body axis level with p, for telling outside from inside."""
        g = self.g
        if abs(p.x) > 30.*self.s and p.z > g.org.z:
            side = "l" if p.x > 0. else "r"
            a, b = g.j["upperarm_"+side], g.j["hand_"+side]
            t = max(0., min(1., (p-a).dot(b-a)/(b-a).length_squared))
            return a.lerp(b, t)
        return V((0., g.org.y, min(p.z, g.org.z+.72*g.span)))

    def folds(self, v, a, strength=1., phase=0.):
        """Drape: rolls above the belt, pull from the armpits, flutes in the skirt. Round crests, tight valleys."""
        q = phase*1.3+self.seed*.37

        def crest(x):
            return abs(sin(x))**.72-.68
        drift = .55*sin(2.*a+q)+.35*sin(5.*a-1.7*q)
        waist = smooth(v, .07, .15)*(1.-smooth(v, .24, .46))
        roll = waist*crest(21.*v+drift+.9*sin(3.*a+2.*q))*(.75+.45*sin(3.*a+q))
        # The cloth hangs from the shoulders and is caught at the arm.
        pit = abs(abs(a)-pi/2.)
        pull = exp(-(pit*1.25)**2)*smooth(v, .22, .50)*(1.-smooth(v, .72, .90))
        drag = pull*crest(15.*v+5.2*pit+.8*sin(2.*a+q))*.95
        side = (1.-smooth(pit, .0, .9)*.55)*smooth(v, .30, .55)*(1.-smooth(v, .78, .92))
        long = side*crest(4.6*a+3.4*v+q+.5*sin(9.*v+q))*.50
        skirt = smooth(-v, .0, .42)
        flute = skirt*(crest(5.*a+1.1*sin(2.*a+q)+.7*v+q)*2.1+.5*sin(11.*a-3.*v+q))
        nap = .10*sin(23.*v+7.*a+q)*sin(9.*a-11.*v)
        if self.hung:
            return .06*nap*strength
        # A layer may billow out but not sink into the one below it.
        return max(strength*(roll+drag+long+flute+nap), -.34)

    def seam(self, line, colour, radius=.055, dash=0., skin=None):
        """Stitching. line(q) for q in 0..1."""
        skin = skin or self.bind
        first = len(self.g.f)
        if not dash:
            # (A piece to each centimetre: round a whole shoulder forty of them cut the corners and dived under the leather.)
            rough = [line(i/40.) for i in range(41)]
            n = min(200, max(40, int(sum((b-a).length for a, b in zip(rough, rough[1:]))/(1.1*self.s))))
            self.g.duct([line(i/n) for i in range(n+1)], radius*self.s, colour, skin, 4)
        else:
            n = int(1./dash)
            for i in range(n):
                self.g.duct([line((i+.12)/n), line((i+.72)/n)], radius*self.s, colour, skin, 4)
        self.fine.update(range(first, len(self.g.f)))

    def stud(self, p, n, r=.55, colour="Metal", skin=None):
        g, s = self.g, self.s
        w = skin or self.bind(p)
        g.drum(p, n, .42*s, r*s, r*s, colour, w, n=14)
        g.drum(p+n*(.22*s), n, .10*s, r*.55*s, r*.55*s, "Insert", w, n=10)

    # --- shared parts --------------------------------------------------------------------------

    def prepare(self, bare):
        """Turn up the sleeves and paint the shirt before anything goes over it."""
        g, s = self.g, self.s
        # The head comes with its own upper chest. Keep the shirt outside of it.
        bust = BVHTree.FromPolygons(self.face.points, self.face.faces)
        # Seams have double vertices: work on welded points, and let the push fade into the cloth around it.
        weld, first = {}, []
        for p in g.p:
            first.append(weld.setdefault((round(p.x, 3), round(p.y, 3), round(p.z, 3)), len(weld)))
        spots, normals = [V()]*len(weld), [V() for _ in weld]
        for p, k in zip(g.p, first):
            spots[k] = p
        near = [set() for _ in weld]
        for face in g.f:
            ring = [first[k] for k in face]
            n = (spots[ring[1]]-spots[ring[0]]).cross(spots[ring[2]]-spots[ring[0]])
            for a, b in zip(ring, ring[1:]+ring[:1]):
                near[a].add(b)
                near[b].add(a)
                normals[a] += n
        push = np.zeros(len(weld))
        high = [k for k, p in enumerate(spots) if p.z > g.neck.z-30.*s and abs(p.x) < 30.*s]
        for k in high:
            q, n, _, d = bust.find_nearest(spots[k], 2.5*s)
            if q is None:
                continue
            gap = spots[k]-q
            depth = gap.dot(n)
            if (gap-n*depth).length < .12*s:
                push[k] = max(0., .45*s-depth)
        need = push.copy()
        for _ in range(26):
            last = push.copy()
            for k in high:
                if near[k]:
                    push[k] = max(need[k], sum(last[m] for m in near[k])/len(near[k]))
        for i, k in enumerate(first):
            if push[k] > .01*s and normals[k].length > 0.:
                g.p[i] = g.p[i]+normals[k].normalized()*push[k]
        drop = set()
        for i, face in enumerate(g.f):
            c = sum((g.p[k] for k in face), V())/len(face)
            for side in "lr":
                elbow, wrist = g.j["lowerarm_"+side], g.j["hand_"+side]
                if c.x*elbow.x <= 0. or abs(c.x) < abs(elbow.x)-4.*s:
                    continue
                t = (c-elbow).dot(wrist-elbow)/(wrist-elbow).length_squared
                if bare and t > .16:
                    drop.add(i)
            if self.cut == "broker" and g.mat[i] == 0 and c.y < g.org.y:
                # The coat opens wider at the neck: the shirt's own colour has to reach under its edge there too.
                a = atan2(c.x, g.org.y-c.y)
                if abs(a) < .74+.46*smooth((c.z-g.org.z)/g.span, .58, .92) and c.z > g.org.z-4.*s:
                    g.mat[i] = 12
        if drop:
            g.shirt_faces -= sum(i < g.shirt_faces for i in drop)
            g.f, g.mat, g.smooth = ([x for i, x in enumerate(data) if i not in drop] for data in (g.f, g.mat, g.smooth))
        keep = sorted({i for face in g.f for i in face})
        remap = {j: i for i, j in enumerate(keep)}
        g.p, g.w = [g.p[i] for i in keep], [g.w[i] for i in keep]
        g.f = [tuple(remap[i] for i in face) for face in g.f]
        g.cloth, g.cloth_faces = len(g.p), len(g.f)
        self.shirt = BVHTree.FromPolygons(g.p, g.f)

    def arms(self, bare):
        """Hands, or hands and forearms, with the skin's own texture coordinates."""
        g, s = self.g, self.s
        shirt = g.fabric["chest"]
        for sign, side in ((1., "l"), (-1., "r")):
            wrist, elbow = g.j["hand_"+side], g.j["lowerarm_"+side]
            axis = (wrist-elbow).normalized()
            fore = (wrist-elbow).length
            back = fore*.97 if bare else 5.7*s
            # (Wide hips come as near to the wrist as the elbow does: they are not part of the arm.)
            hip = [sum(k for bone, k in w.items() if bone.startswith(("pelvis", "thigh", "spine"))) for w in g.body.skin]
            region = {i for i, p in enumerate(g.body.points)
                      if p.x*sign > 18.*s and hip[i] < .3 and (p-wrist).dot(axis) > -back and (p-wrist).length < fore+6.*s}
            if len(region) < 300 or not g.body.uv:
                raise ValueError(f"Missing skin on {side} hand")
            keep = {i: g.vert(g.body.points[i], g.body.skin[i]) for i in sorted(region)}
            for j, poly in enumerate(g.body.faces):
                if all(k in keep for k in poly):
                    g.hands[len(g.f)] = g.body.uv[j]
                    g.face([keep[k] for k in poly], "Knit")
            u = axis.cross(-Y).normalized()
            w = axis.cross(u)

            def ring(t, a, off, tree=shirt.bvh):
                c = elbow.lerp(wrist, t)
                d = u*cos(a)+w*sin(a)
                r = tree.ray_cast(c, d, 13.*s)[3]
                r = min(max(r or 4.6*s, 3.4*s), 7.6*s)
                return c, d, r+off*s
            if bare:
                # Three turns of cloth, each a little askew, above a bare forearm.
                for i, (lo, hi, off) in enumerate(((-.02, .19, .75), (.03, .225, 1.18), (.075, .215, 1.55))):
                    def roll(q, v, lo=lo, hi=hi, off=off, i=i):
                        a = tau*q
                        t = lo+(hi-lo)*v+.014*sin(a+i*1.9+self.seed)
                        c, d, r = ring(.02 if t < .02 else t, a, off)
                        c = elbow.lerp(wrist, t)
                        puff = .42*sin(pi*v)+.12*sin(5.*a+i+7.*v)+.08*sin(9.*a-3.*v)
                        return c+d*(r+puff*s)
                    self.tube(roll, "Drill", shirt.skin, 28, 7, .5)
            else:
                cuff = shirt.skin(wrist-axis*3.4*s)
                if self.cut == "tunic":      # (a turned edge, no cuff)
                    g.drum(wrist-axis*2.2*s, axis, 2.4*s, 4.40*s, 4.30*s, "Drill", cuff, u, 28)
                    yield sign, side, ring, axis, u, w
                    continue
                g.drum(wrist-axis*3.3*s, axis, 5.2*s, 4.62*s, 4.44*s, "Drill", cuff, u, 28)
                g.drum(wrist-axis*1.3*s, axis, 1.2*s, 4.78*s, 4.60*s, "Trouser", cuff, u, 28)
            yield sign, side, ring, axis, u, w

    def tube(self, point, material, skin, nu, nv, thick, turns=True):
        """A closed sleeve. point(u, v) with u around."""
        g, s = self.g, self.s
        rows = [[point(i/nu, j/nv) for i in range(nu)] for j in range(nv+1)]
        mids = [sum(r, V())/nu for r in rows]
        lower = [[p-(p-c).normalized()*thick*s for p in r] for r, c in zip(rows, mids)]
        rows[0] = [p-(p-mids[0]).normalized()*thick*.4*s for p in rows[0]]
        rows[-1] = [p-(p-mids[-1]).normalized()*thick*.4*s for p in rows[-1]]
        loop = [lower[0]]+rows+[lower[-1]]
        flat = (rows[0][1]-rows[0][0]).cross(rows[-1][0]-rows[0][0])
        if flat.dot(rows[0][0]-mids[0]) < 0.:
            loop = [list(reversed(r)) for r in loop]
        g.loft(loop, skin, material)

    def bracers(self, parts, bound):
        """Leather forearm guards, or strips of cloth wound around the arm."""
        g, s = self.g, self.s
        shirt = g.fabric["chest"].skin
        for sign, side, ring, axis, u, w in parts:
            if bound:
                turns = 7.
                for start in (0., pi):
                    def strip(q, v, start=start):
                        a = tau*turns*.5*q+start
                        t = .30+.60*q+.052*(v-.5)
                        c, d, r = ring(t, a, .42+.18*sin(pi*v)+.08*sin(5.*a))
                        return c+d*r
                    self.sheet(strip, "Second" if start else "Hide", shirt, nu=88, nv=3, thick=.30)
                continue

            def guard(q, v):
                a = tau*q
                t = .26+.62*v+.035*cos(a)*(1.-v)
                c, d, r = ring(t, a, .55+.10*sin(3.*a+4.*v))
                return c+d*r
            self.tube(guard, "Hide", shirt, 30, 10, .55)
            for t in (.36, .57, .79):
                def strap(q, v, t=t):
                    a = tau*q
                    c, d, r = ring(t+.040*(v-.5), a, .95)
                    return c+d*r
                self.tube(strap, "Leather", shirt, 30, 2, .42)
                a = .4 if sign > 0. else pi-.4
                c, d, r = ring(t, a, 1.25)
                p = c+d*r
                g.plate(p, 1.9*s, 1.7*s, .42*s, "Metal", shirt(p), d, axis, .25*s)
                g.plate(p+d*.2*s, 1.1*s, .9*s, .18*s, "Leather", shirt(p), d, axis, .12*s)

    # How the legs end, by cut: tall boots, trousers that fall over ankle boots, soft shoes with wrapped calves, straight
    # trousers with a turn-up over low shoes. The bodies take turns.
    # What a cut ends in, body by body. Over the crowd: a third loose, a third low shoes, a sixth each wraps and tall boots,
    # those for dock, ship and field.
    ENDINGS = {"rigger": "boots loose shoes loose boots shoes", "fitter": "loose boots loose shoes boots loose", "hand": "shoes loose shoes loose loose shoes",
               "broker": "loose shoes shoes loose shoes shoes", "drifter": "wraps loose boots wraps shoes wraps", "tunic": "shoes wraps loose shoes wraps loose", "tabard": "wraps shoes wraps boots loose wraps",
               "aid": "shoes loose shoes shoes loose shoes"}
    BODIES = ("averagefemale averagemale shortfemale shortmale tallfemale tallmale "
              "pilot guard dock_master engineer mechanic colonist medbay_medic trader merchant meridian_citizen_a senate_aide").split()

    def ending(self):
        cut, _, body = self.g.role.partition("_")
        forced = [k[5:] for k in os.environ.get("WEAR", "").split(",") if k.startswith("feet=")]
        if forced or cut not in self.ENDINGS:
            return forced[0] if forced else "boots"
        kinds = self.ENDINGS[cut].split()
        return kinds[(self.BODIES.index(body) if body in self.BODIES else len(body)) % len(kinds)]

    def legs_down(self, kind, side, ring, axis, ankle, length):
        """Trousers that hang over the shoe, or strips of cloth wound around the calf."""
        g = self.g
        cloth = g.fabric["legs"].skin
        foot, calf = {"foot_"+side: 1.}, {"calf_"+side: 1.}

        def skin(p):
            t = (p-ankle).dot(axis)/length
            return mix(mix(mix(foot, calf, .55), calf, smooth(t, -.04, .16)), cloth(p), smooth(t, .60, .90))
        turn = 0. if side == "l" else pi
        if kind == "wraps":
            # One long strip, laid on flat and by hand: no two turns lie at the same distance, and each covers the edge of the one below.
            turns, lay, high = 5.6, .160, .70
            slack = lambda a: .013*sin(.83*a+self.seed)+.009*sin(2.21*a+1.3*self.seed)

            def strip(q, v):
                a = tau*turns*q+turn
                t = .10+high*q+lay*(v-.5)+slack(a)*smooth(q, .0, .1)
                soft = .42*exp(-((t-.13)/.055)**2)*(.55+.45*sin(2.*a+self.seed))      # (it gives at the ankle)
                pulled = .07*sin(3.*a+self.seed)+.05*sin(7.*t*9.+2.*a)
                return ring(t, a, .16+.24*v+soft+pulled*(1.-abs(2.*v-1.)))[0]
            self.sheet(strip, "Web", skin, nu=150, nv=5, thick=.13)
            # Its end goes under the last turn on the outside, and a hand's width of it hangs out.
            out = (0. if side == "l" else pi)+.35

            def tail(u, v):
                t = .10+high+.045-.19*v
                return ring(t, out+(.36-.05*v)*(u-.5)+.16*v, .40+.16*sin(pi*min(v*1.4, 1.))+.05*sin(6.*v+3.*u))[0]
            self.sheet(tail, "Web", skin, nu=6, nv=10, thick=.12)
            self.tube(lambda q, v: ring(.10+high+.052*(v-.5)+.014*sin(tau*q+turn), tau*q, .46+.04*sin(3.*tau*q))[0], "Web", skin, 40, 3, .13)
            return
        wide = 1.15 if kind == "loose" else .70
        front = lambda a: .5-.5*sin(a)
        # In front the hem lies on the instep, behind it hangs to the heel.
        hem = lambda a: (-.055 if kind == "loose" else .015)+(.055 if kind == "loose" else .035)*front(a)

        def leg(q, v):
            a = tau*q
            t = hem(a)+(.955-hem(a))*v
            low = 1.-smooth(t, .05, .45)
            # Slack cloth: it stacks above the shoe, and a long fold runs down on either side of the shin.
            stack = low*(.42 if kind == "loose" else .16)*sin(38.*t+1.7*sin(a+self.seed)+.9*sin(2.*a))
            fold = .30*sin(3.*a+self.seed+2.*t)*(1.-smooth(t, .75, .95))
            # Two creases behind the knee and one across the shin, as cloth bends that has been walked in.
            crease = sum(d*exp(-((t-at-.03*sin(a+k))/.018)**2)*(.35+.65*max(0., sin(a+turn_))) for k, (at, d, turn_) in enumerate(((.80, -.38, 0.), (.72, -.30, .5), (.40, -.34, 2.6))))
            return ring(t, a, -.42+(.62+wide*(1.-smooth(t, .10, .80))+stack+fold+crease)*(1.-smooth(t, .74, .955)))[0]
        self.tube(leg, "Trouser", skin, 48, 34, .42)
        if kind == "shoes":
            self.tube(lambda q, v: ring(hem(tau*q)-.006+.085*v, tau*q, 1.58+.16*sin(3.*tau*q+self.seed)*.5+.10*sin(pi*v))[0], "Trouser", skin, 48, 4, .34)

    def boots(self, tall):
        """Leather shafts over the shins, or a turned-down top; or what ending() says instead."""
        g, s = self.g, self.s
        kind = self.ending()
        if kind == "wraps":      # (soft shoes: the same pair in suede)
            g.mat[:g.cloth_faces] = [SWATCH_INDEX["Hide"] if m == SWATCH_INDEX["Leather"] else m for m in g.mat[:g.cloth_faces]]
        trees = [g.fabric["legs"].bvh, g.fabric["boots"].bvh]
        for sign, side in ((1., "l"), (-1., "r")):
            ankle, knee = g.j["foot_"+side], g.j["calf_"+side]
            axis = (knee-ankle).normalized()
            u = (X-axis*axis.x).normalized()
            f = axis.cross(u)
            length = (knee-ankle).length
            table = np.zeros((25, 40))
            for j in range(25):
                for i in range(40):
                    a, c = tau*i/40, ankle.lerp(knee, .02+.96*j/24)
                    d = u*cos(a)+f*sin(a)
                    hits = [tree.ray_cast(c+d*13.*s, -d, 13.*s)[3] for tree in trees]
                    table[j, i] = min(max([13.*s-h for h in hits if h is not None] or [5.4*s]), 9.4*s)
            for _ in range(3):
                pads = [np.roll(table, k, 1) for k in (-1, 0, 1)]+[np.vstack((table[:1], table[:-1])), np.vstack((table[1:], table[-1:]))]
                table = np.mean(pads, axis=0) if _ else np.max(pads, axis=0)

            def ring(t, a, off):
                y, x = min(max((t-.02)/.96*24, 0.), 23.99), (a/tau*40) % 40
                j, i = int(y), int(x)
                r = ((table[j, i]*(1-x+i)+table[j, (i+1) % 40]*(x-i))*(1-y+j)
                     + (table[j+1, i]*(1-x+i)+table[j+1, (i+1) % 40]*(x-i))*(y-j))
                d = u*cos(a)+f*sin(a)
                return ankle.lerp(knee, t)+d*(r+off*s), d

            if kind != "boots":
                self.legs_down(kind, side, ring, axis, ankle, length)
                continue

            def skin(p):
                t = (p-ankle).dot(axis)/length
                return mix({"foot_"+side: 1.}, {"calf_"+side: 1.}, smooth(t, .04, .20))
            top = .80 if tall else .50

            def shaft(q, v):
                a = tau*q
                t = .13+(top-.13)*v+(.030*sin(a) if tall else .0)*v
                crease = .17*sin(23.*v+1.5*sin(2.*a))*(1.-smooth(v, .30, .62))
                return ring(t, a, .55+crease+.35*smooth(v, .8, 1.))[0]
            self.tube(shaft, "Leather", skin, 40, 18, .6)

            def lip(q, v):
                a = tau*q
                t = top-.065+.085*v+(.030*sin(a) if tall else 0.)
                return ring(t, a, .98+.10*sin(pi*v))[0]
            self.tube(lip, "Hide" if self.variant == 0 else "Leather", skin, 40, 3, .45)
            spots = ((.27, .62), (.25,), (.24, .33))[self.variant] if tall else (.24,)
            for k, t in enumerate(spots):
                def strap(q, v, t=t):
                    a = tau*q
                    return ring(t+.062*(v-.5)+.026*sin(a+1.3+k), a, .92)[0]
                self.tube(strap, "Leather" if self.variant else "Hide", skin, 40, 2, .34)
                a = 0. if sign > 0. else pi
                p, d = ring(t+.026*sin(a+1.3+k), a, 1.12)
                g.plate(p, 2.6*s, 3.0*s, .5*s, "Metal", skin(p), d, axis, .3*s)
                g.plate(p+d*.25*s, 1.4*s, 1.3*s, .2*s, "Leather", skin(p), d, axis, .15*s)

    def belt(self, hull, off, low=.018, high=.094, tools=True, second=False):
        """Wide belt, a cast buckle and what a person needs on them."""
        g, s = self.g, self.s
        tilt = .016

        def band(lo, hi, d, colour, thick, drop=0.):
            def loop(q, v):
                a = tau*q
                return hull.at(lo+(hi-lo)*v+tilt*sin(a+.7*self.side)-drop*(.5+.5*cos(a-self.side)), a, off+d+.05*sin(5.*a))
            self.tube(loop, colour, self.bind, 72, 3, thick)
        band(low, high, .55, "Leather", .9)
        for k in (low+.006, high-.006):
            self.seam(lambda q, k=k: hull.at(k+tilt*sin(tau*q+.7*self.side), tau*q, off+.60), "Hide", .06)
        if second:
            band(low-.085, low-.022, .80, "Hide", .34, .12)

        def spot(a, v, d):
            v += tilt*sin(a+.7*self.side)
            p = hull.at(v, a, off+d)
            n = X*sin(a)-Y*cos(a)
            return p, n, X*cos(a)+Y*sin(a)
        mid = .5*(low+high)
        p, n, r = spot(.06, mid, .85)
        w = self.bind(p)
        g.plate(p, 6.2*s, 5.0*s, .8*s, "Metal", w, n, r, .9*s, 4)
        g.plate(p+n*.42*s, 4.5*s, 3.3*s, .3*s, "Insert", w, n, r, .6*s, 4)
        g.plate(p+n*.62*s, 1.2*s, 3.9*s, .26*s, "Metal", w, n, r, .3*s)
        if not tools:
            return
        load = ((.72, 5.6, 6.6, 3.0), (1.22, 6.6, 7.8, 3.6), (-.78, 4.6, 6.0, 2.6), (-1.95, 7.2, 7.4, 3.8), (2.25, 5.2, 6.4, 3.0))
        for k, (a, width, tall, deep) in enumerate(load[:3+self.variant]):
            a *= self.side
            p, n, r = spot(a, mid-.022, 1.0+deep*.5)
            w = self.bind(p)
            cover = "Hide" if (k+self.seed) % 2 else "Second"
            g.plate(p, width*s, tall*s, deep*s, cover, w, n, r, 1.0*s, 4)
            g.plate(p+n*.20*deep*s+Z*tall*.27*s, (width+.5)*s, tall*.52*s, (deep*.72)*s, "Leather" if cover == "Hide" else "Hide", w, n, r, .8*s, 4)
            g.plate(p+n*(.60*deep)*s+Z*.02*tall*s, 1.3*s, 2.2*s, .34*s, "Metal", w, n, r, .25*s)
            for h in (-.36*width, .36*width):
                g.plate(p+r*h*s+Z*(tall*.5+1.0)*s-n*(deep*.42)*s, 1.2*s, 4.2*s, .5*s, "Leather", w, n, r, .2*s)
        # A rolled cloth, a torch and a ring of keys hang from the other hip.
        a = -1.42*self.side
        p, n, r = spot(a, mid-.05, 1.9)
        w = self.bind(p)
        g.drum(p-r*1.7*s, Z, 10.*s, 1.15*s, 1.15*s, "Insert", w, r, 18)
        g.drum(p-r*1.7*s-Z*5.2*s, Z, 1.4*s, 1.42*s, 1.42*s, "Metal", w, r, 18)
        g.drum(p-r*1.7*s-Z*5.95*s, Z, .2*s, 1.1*s, 1.1*s, "Label", w, r, 18)
        g.plate(p-r*1.7*s+Z*1.6*s+n*.2*s, 3.1*s, 1.3*s, 2.5*s, "Leather", w, n, r, .3*s)
        c = p+r*2.6*s-Z*1.0*s
        g.duct([c+(r*cos(i*tau/20)+Z*sin(i*tau/20))*1.6*s for i in range(21)], .16*s, "Metal", w, 6, False)
        for i in range(3):
            g.plate(c+r*(i-1)*.8*s-Z*(3.1+.4*i)*s+n*.12*i*s, .62*s, 3.6*s, .16*s, "Metal" if i % 2 else "Accent", w, n, r, .1*s)

    def gird(self, hull, off, low, high, ways, tools=False, second=False, cloth="Second"):
        """What holds the waist: one of the given ways, by person. Everybody wore the same cast buckle before."""
        way = ways[self.seed//7 % len(ways)]
        if way == "belt":
            self.belt(hull, off, low, high, tools=tools, second=second)
        elif way == "strap":
            self.strap(hull, off, low+.35*(high-low), low+.35*(high-low)+.030)
        elif way == "sash":
            self.wrap(hull, off, low-.010, high+.050, cloth)

    def strap(self, hull, off, low, high):
        """A narrow strap through a ring, its long end tucked under and hanging."""
        g, s = self.g, self.s
        side = self.side
        at = lambda a: .014*sin(a+.6*side)

        def loop(q, v):
            a = tau*q
            return hull.at(low+(high-low)*v+at(a), a, off+.42+.04*sin(6.*a))
        self.tube(loop, "Leather", self.bind, 72, 3, .55)
        a = .30*side
        p = hull.at(.5*(low+high)+at(a), a, off+.95)
        n = X*sin(a)-Y*cos(a)
        r = X*cos(a)+Y*sin(a)
        w = self.bind(p)
        g.duct([p+(r*cos(i*tau/20)*1.5+Z*sin(i*tau/20)*2.0)*s for i in range(21)], .24*s, "Metal", w, 8, False)

        def end(u, q):
            # Down from the ring, a little aside, lying on what is under it.
            v = low+at(a)-.215+.235*q
            return hull.at(v, a+side*(.035+.05*(1.-q))+(u-.5)*.105, off+.75+.55*sin(pi*q)+.25*(1.-q))
        self.sheet(end, "Leather", nu=4, nv=14, thick=.34, trim=("Leather", .05, "lbr"))

    def wrap(self, hull, off, low, high, cloth):
        """A length of cloth wound twice and knotted over one hip: two soft rolls that cross, two ends of different length."""
        side = self.side
        for k, (lo, hi, lean, lift) in enumerate(((low, low+.62*(high-low), .012, 0.), (low+.36*(high-low), high, -.014, .55))):
            def turn(q, v, lo=lo, hi=hi, lean=lean, lift=lift, k=k):
                a = tau*q
                roll = .5*abs(sin(8.5*v+1.4*sin(a+k)+.6*sin(3.*a)))+.22*abs(sin(17.*v-2.*a+k))
                return hull.at(lo+(hi-lo)*v+lean*sin(a+.5*side), a, off+.45+lift+roll+.75*sin(pi*v)-(off+.5)*(smooth(v, .84, 1.) if k else 0.))      # (its upper edge lies against the shirt)
            self.tube(turn, cloth, self.bind, 96, 18, .6)
        a = .92*side
        for wide, long, aside, out in ((.30, .30, .05, .0), (.25, .20, -.13, .45)):
            def end(u, q, wide=wide, long=long, aside=aside, out=out):
                b = a+side*aside*(1.-.7*q)+(u-.5)*wide*(1.-.62*smooth(q, .55, 1.))
                return hull.at(low+.03-long+(long+.02)*q, b, off+1.5+out+.42*sin(11.*u+3.*q)*(1.-.4*q)+.9*sin(pi*q))
            self.sheet(end, cloth, nu=12, nv=20, thick=.4, trim=(cloth, .10, "b"))
        c = hull.at(.5*(low+high)-.012, a, off+2.3)
        n = X*sin(a)-Y*cos(a)
        r = X*cos(a)+Y*sin(a)

        def knot(q, v):
            b, h = tau*q, pi*v
            swell = 1.+.13*sin(2.*b+5.*v)+.10*sin(5.*b-3.*v)
            return c+(r*cos(b)*sin(h)*2.5+n*sin(b)*sin(h)*1.7-Z*cos(h)*3.0)*swell*self.s
        self.tube(knot, cloth, self.bind, 24, 14, .3)

    def scarfed(self):
        """Fewer than half of those who could wear the wound scarf do."""
        return self.seed//5 % 5 < 2

    def cowl(self, hull, rest):
        """A long scarf wound twice around the neck, with one end left hanging. rest: how high that end lies, over lapels and facings."""
        g, s = self.g, self.s

        def skin(p):
            up = smooth(p.z, g.neck.z-4.*s, g.neck.z+5.*s)
            return mix(self.bind(p), {"neck_01": 1.}, .55*up)
        for turn, (wide, lift, fat, lean, colour) in enumerate(((9.0, .4, 2.5, 1.0, "Second"), (8.1, 3.2, 2.1, -.7, "Second"))):
            def wind(q, v, wide=wide, lift=lift, fat=fat, lean=lean, turn=turn):
                a, b = tau*q, tau*v
                front = .5+.5*cos(a)
                d = X*sin(a)-Y*cos(a)
                r = fat*(1.+.20*front+.10*sin(2.*a+turn*2.+self.seed))
                r *= 1.+.085*sin(3.*b+2.*a+turn)+.055*sin(7.*b-3.*a)+.035*sin(11.*b+5.*a)
                c = g.neck+V((0., -.6*s, 0.))+d*((wide+.9*front)*s*(.75+.25*g.width/s))
                c.z += (lift-2.9*front+lean*sin(a)*self.side)*s
                return c+(d*cos(b)*1.12+Z*sin(b))*r*s
            rows = [[wind(i/60., j/30.) for j in range(30)] for i in range(61)]
            inner = (rows[0][1]-rows[0][0]).cross(rows[1][0]-rows[0][0])
            middle = sum(rows[0], V())/30.
            if inner.dot(rows[0][0]-middle) < 0.:
                rows = [list(reversed(r)) for r in rows]
            g.loft(rows, skin, colour)
        side = self.side

        def tail(q, v):
            a = side*(.50+.32*(q-.5)*(1.+.25*(1.-v)))
            h = .40+.54*v+.02*sin(5.*q)
            return hull.at(h, a, rest+.34*sin(q*11.+4.*v)+.5*smooth(v, .7, 1.))
        self.sheet(tail, "Second", nu=14, nv=22, thick=.45)
        for k in (.03, .07, .12):
            self.seam(lambda q, k=k: hull.at(.40+.54*k+.02*sin(5.*q), side*(.50+.32*(q-.5)*1.19), rest+.10+.34*sin(q*11.+4.*k)), "Accent", .11)
        for i in range(9):
            q = (i+.5)/9.
            p = tail(q, 0.)
            g.duct([p, p-Z*1.2*s+X*.12*sin(i)*s, p-Z*2.3*s], .13*s, "Accent", self.bind, 5)

    # --- outer layers --------------------------------------------------------------------------

    def body(self, hull, off, hem, colour, edge, hole, folds=1., back=True, low=None):
        """Two fronts and a back that meet at the side and over the shoulder, open at the arms.

        edge(v) is the angle of the front opening, hole(v) how far the armhole cuts in from the side."""
        half = pi/2.
        top = .985

        def height(q, a):
            dip = hem if low is None else low(a)
            return dip+(top-dip)*q
        for side in (-1., 1.):
            def front(u, q, side=side):
                rough = hem+(top-hem)*q
                # (The side seam laps over the back: edge to edge it opened into a dark slit with every step.)
                lap = 1.-smooth(rough, .40, .49)
                a = edge(rough, side)+(half-hole(rough)+.13*lap-edge(rough, side))*u
                v = height(q, a)
                return hull.at(v, side*a, off+.62*lap*smooth(a, half-.16, half-.02)+self.folds(v, side*a, folds)+(1.1*smooth(-v, .02, .5)))
            self.sheet(front, colour, nu=30, nv=58, thick=.75, trim=(colour, .17, "lbr"))

            def rear(u, q, side=side):
                rough = hem+(top-hem)*q
                a = half+hole(rough)*.92+(half-hole(rough)*.92+.03)*u      # (the two halves lap at the spine)
                v = height(q, a)
                return hull.at(v, side*a, off+self.folds(v, side*a, folds, 2.)+(1.1*smooth(-v, .02, .5)))
            if back:
                self.sheet(rear, colour, nu=28, nv=58, thick=.75, trim=(colour, .17, "lb"))
            # Double row of stitching beside the opening and the armhole.
            for d in (.045, .085):
                self.seam(lambda q, d=d, side=side: hull.at(height(q, 0.), side*(edge(hem+(top-hem)*q, side)+d), off+.05+self.folds(height(q, 0.), side*edge(hem+(top-hem)*q, side), folds)),
                          colour, .05, .014)

    def pocket(self, hull, off, a, v, wide, tall, colour, flap, deep=.9):
        g, s = self.g, self.s

        def face(d0, lo, hi, grow, ripple):
            def f(u, q):
                k = lo+(hi-lo)*q
                belly = sin(pi*u)*sin(pi*min(1., q*1.05))
                return hull.at(v+tall*(k-.5), a+wide*(1.+grow)*(u-.5), off+d0+deep*belly+ripple*sin(9.*u+5.*q))
            return f
        self.sheet(face(.35, 0., .9, 0., .06), colour, nu=9, nv=9, thick=.5)
        self.sheet(face(.80, .66, 1.05, .08, .03), flap, nu=9, nv=4, thick=.45, trim=(flap, .09, "lbr"))
        p = hull.at(v+tall*.24, a, off+1.45+deep*.6)
        self.stud(p, (X*sin(a)-Y*cos(a)), .62)

    def waistband(self, hull, off=.45):
        """High waist of the trousers over the tucked shirt."""
        g = self.g
        for i in {i for f in g.f[:g.shirt_faces] for i in f}:
            # The shirt is held there: with its own weights it came out over the band in shreds when its owner sat down.
            k = 1.-smooth((g.p[i].z-g.org.z)/g.span, .18, .32)
            if k > 0. and sum(f for b, f in g.w[i].items() if b.startswith(("upperarm", "lowerarm", "hand"))) < .1:
                g.w[i] = mix(g.w[i], self.bind(g.p[i]), k)
        self.g.waist_top = min(hull.at(.09, tau*i/24., 0.).z for i in range(24))
        self.tube(lambda q, v: hull.at(-.03+.185*v+.010*sin(tau*q), tau*q, off+.12*sin(pi*v)), "Trouser", self.bind, 72, 5, .8)
        for k in (.010, .024):
            self.seam(lambda q, k=k: hull.at(.155-k+.010*sin(tau*q), tau*q, off+.03), "Trouser", .045, .012)

    def rigger(self):
        g, s = self.g, self.s
        hull = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])
        off = 1.05
        # (Without a band the shirt ended in a torn edge over the buckle.)
        self.waistband(hull, .30)

        def edge(v, side):
            return curve(v, (-.05, .30), (.12, .20), (.48, .19), (.78, .34), (.985, .78))

        def hole(v):
            return curve(v, (.50, 0.), (.66, .62), (.80, .64), (.93, .0))
        self.hung = True
        hull.drape(g.role, off, -.10, lambda v: edge(v, 1.), hole, (.010, .100), "vest")
        # The point of each front hangs a little lower than the back.
        self.body(hull, off, -.055, "Second", edge, hole, low=lambda a: -.075+.045*smooth(a, .2, 1.6))
        for side in (-1., 1.):
            # Quilted shoulder pads take the strap of whatever is carried.
            def pad(u, q, side=side):
                a = side*(.92+1.32*u)
                v = .905+.072*q
                return hull.at(v, a, off+.95+.24*abs(sin(pi*4.*u))**.6)
            self.sheet(pad, "Hide", nu=24, nv=6, thick=.8)
            self.pocket(hull, off, side*.66, .60, .46, .150, "Second", "Hide")
            self.pocket(hull, off, side*.78, .205, .66, .205, "Second", "Second", 1.5)

            def collar(u, q, side=side):
                a = side*(.70+(pi-.70)*u)
                p = hull.at(.972, a, off+.5)
                d = X*sin(a)-Y*cos(a)
                rise = 3.6*q*(1.-.35*smooth(1.-u, .72, 1.))
                return p+Z*rise*s+d*(.75*sin(pi*q)-.9*q)*s
            self.sheet(collar, "Hide", nu=20, nv=6, thick=.6, trim=("Hide", .10, "t"))
        # Worn name strip and two pens.
        a = .62*-1.
        p = hull.at(.715, a, off+.75)
        n, r = X*sin(a)-Y*cos(a), X*cos(a)+Y*sin(a)
        g.plate(p, 7.*s, 1.9*s, .36*s, "Label", self.bind(p), (n+Z*.18).normalized(), r, .2*s)
        g.plate(p+n*.2*s, 5.4*s, .5*s, .12*s, "Insert", self.bind(p), (n+Z*.18).normalized(), r, .1*s)
        belt = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])
        self.belt(belt, 1.55, tools=True)
        list(self.arms(True))
        self.boots(self.variant != 1)
        self.neck(hull, "Knit")
        if self.variant:
            self.goggles(hull, .9)

    def drifter(self):
        g, s = self.g, self.s
        hull = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])
        low = (-.62, -.50, -.72)[self.variant]
        self.calm(low)

        def hole(v):
            return curve(v, (.52, 0.), (.68, .46), (.80, .46), (.93, 0.))

        # Under front, then the back, then the front that crosses over it.
        def over(v):
            return curve(v, (low, -.78), (.05, -.70), (.30, -.52), (.62, .02), (.985, .66))
        s0 = self.side

        def sway(v, a):
            return smooth(-v, -.02, .45)*1.5
        self.hung = True
        hull.drape(g.role, 1.45, low, None, hole, (-.02, .15), "wrap")

        def wrap(side, off, grow):
            def f(u, q):
                v = low+(.985-low)*q
                a0 = over(v)-grow
                # (Under the arm it laps over the back: edge to edge, one saw into the coat at every step.)
                a = a0+(pi/2.-hole(v)+.22*(1.-smooth(v, .44, .54))-a0)*u
                if side != s0:
                    return hull.at(v, side*a, off+.5*self.folds(v, side*a))
                return hull.at(v, side*a, off+self.folds(v, side*a, 1.25)+sway(v, a))
            return f
        self.sheet(wrap(-s0, .75, .0), "Hide" if self.variant == 2 else "Second", nu=30, nv=58, thick=.55, trim=("Hide" if self.variant == 2 else "Second", .13, "lb"))
        for side in (-1., 1.):
            def rear(u, q, side=side):
                v = low+(.985-low)*q
                a = pi/2.+hole(v)*.92+(pi/2.-hole(v)*.92+.03)*u      # (the two halves lap at the spine)
                return hull.at(v, side*a, 1.45+self.folds(v, side*a, 1.1, 3.)+1.4*smooth(-v, -.02, .45))
            self.sheet(rear, "Second", nu=28, nv=64, thick=.6, trim=("Second", .13, "lb"))
        self.sheet(wrap(s0, 1.75, 0.), "Second", nu=40, nv=64, thick=.6, trim=("Second", .14, "lb"))

        # Broad facing down the crossing edge.
        def band(u, q):
            v = low+(.985-low)*q
            a = over(v)+.20*u
            return hull.at(v, s0*a, 2.02+self.folds(v, s0*a, 1.25)+sway(v, a))
        self.sheet(band, "Hide", nu=5, nv=64, thick=.4)

        def sash(q, v):
            a = tau*q
            k = -.012+.152*v+.014*sin(a+1.)
            return hull.at(k, a, 2.15+.34*sin(27.*v+3.*sin(a))+.16*sin(47.*v-2.*a)+.5*sin(pi*v))
        self.tube(sash, "Trouser", self.bind, 72, 22, .9)
        # Loose end of the sash over one hip.
        def end(u, q):
            a = -s0*(.95+.26*(u-.5)*(1.3-.3*q))
            v = -.33+.36*q
            return hull.at(v, a, 4.0+.3*sin(13.*u+5.*q)+1.0*(1.-q))
        self.sheet(end, "Trouser", nu=10, nv=16, thick=.45, trim=("Trouser", .12, "b"))
        self.gird(hull, 2.35, .030, .086, ("belt", "strap", None), tools=self.variant != 1, second=self.variant == 0)
        parts = list(self.arms(False))
        self.bracers(parts, self.variant != 1)
        self.boots(True)
        if self.scarfed():
            self.cowl(hull, 3.25)
        else:
            self.neck(hull, "Drill")

    def broker(self):
        g, s = self.g, self.s
        hull = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])
        low = -.70
        self.calm(low)

        def edge(v, side):
            return curve(v, (low, .60), (-.10, .42), (.20, .30), (.55, .30), (.985, .86))
        # Sleeves are the shirt's, dyed to match: the coat closes around the arm.
        def hole(v):
            return curve(v, (.60, 0.), (.71, .30), (.80, .30), (.92, 0.))
        self.hung = True
        hull.drape(g.role, 1.75, low, lambda v: edge(v, 1.), hole, None, "leather" if self.cut == "broker" and g.role[:3] != "aid" else "canvas")
        self.body(hull, 1.75, low, "Second", edge, hole, folds=1.35)
        for side in (-1., 1.):
            # A turned lapel into a collar that stands at the back.
            def lapel(u, q, side=side):
                v = .34+.62*q
                a = edge(v, side)+(.02+.34*sin(pi*min(1., q*1.15+.06))*(1.-.30*q))*u
                return hull.at(v, side*a, 2.35+.75*sin(pi*u*.8)+.14*sin(6.*q+4.*u))
            self.sheet(lapel, "Hide", nu=8, nv=26, thick=.55, trim=("Hide", .09, "r"))

            def collar(u, q, side=side):
                a = side*(.84+(pi-.84)*u)
                p = hull.at(.972, a, 2.0)
                d = X*sin(a)-Y*cos(a)
                h = q*2.
                up = (3.9*smooth(h, 0., 1.)-2.9*smooth(h, 1., 2.))*(1.-.25*smooth(1.-u, .75, 1.))
                out = -.7*smooth(h, 0., 1.)+2.7*smooth(h, .95, 1.9)
                return p+(Z*up+d*out)*s
            if self.variant != 1:      # (turned down it is wider than the scarf that lies over it, and came through in jags)
                self.sheet(collar, "Hide", nu=20, nv=12, thick=.42)
            self.pocket(hull, 2.45, side*.98, -.115, .58, .19, "Second", "Second", .7)

            def tab(u, q, side=side):
                return hull.at(.915+.05*(q-.5), side*(1.12+.95*u), 2.6+.12*sin(pi*q))
            self.sheet(tab, "Hide", nu=14, nv=3, thick=.5)
            p = hull.at(.915, side*2.0, 3.0)
            self.stud(p, (p-self.inside(p)).normalized(), .7)
        # Buttons run down one edge only; nobody closes this coat.
        for v in (.10, .22, .34):
            a = edge(v, 1.)+.10
            self.stud(hull.at(v, a, 2.3), X*sin(a)-Y*cos(a), .72)
        self.waistband(hull, .38)
        self.gird(hull, .50, .018, .080, ("belt", "strap", "strap"))
        for sign, side, ring, axis, u, w in self.arms(False):
            def turned(q, v):
                a = tau*q
                c, d, r = ring(.66+.24*v, a, .95+.14*sin(4.*a))
                return c+d*r
            self.tube(turned, "Hide", g.fabric["chest"].skin, 28, 5, .6)
        self.boots(self.variant == 0)
        self.neck(hull, "Piping")
        if self.variant == 1:
            self.cowl(hull, 3.75)
        # Satchel strap across the chest.
        if self.variant != 1:
            self.satchel(hull, 3.1)

    def satchel(self, hull, off):
        g, s, k = self.g, self.s, self.side
        for back in (False, True):
            def strap(u, q, back=back):
                # From one hip over the opposite shoulder.
                x = -1.25+2.75*q
                a = k*x if not back else k*(pi+1.25-(pi*2.-(pi+1.5+1.25)+pi-1.6)*q)
                v = .02+.93*sin(.5*pi*q)**1.0
                return hull.at(v+.030*(u-.5), a, off+.10*sin(pi*u))
            self.sheet(strap, "Leather", nu=4, nv=40, thick=.55, trim=("Hide", .07, "lr"))
        a = -1.40*k
        p = hull.at(-.09, a, off+3.0)
        n, r = X*sin(a)-Y*cos(a), X*cos(a)+Y*sin(a)
        w = mix(self.bind(p), {"pelvis": 1.}, .75)
        g.plate(p, 19.*s, 15.*s, 5.0*s, "Leather", w, n, r, 1.8*s, 5)
        g.plate(p+n*1.1*s+Z*2.6*s, 19.6*s, 10.6*s, 4.2*s, "Hide", w, n, r, 1.6*s, 5)
        for h in (-5.4, 5.4):
            g.plate(p+n*3.3*s+r*h*s-Z*.6*s, 1.9*s, 9.4*s, .45*s, "Leather", w, n, r, .3*s)
            g.plate(p+n*3.6*s+r*h*s-Z*2.0*s, 2.5*s, 2.2*s, .4*s, "Metal", w, n, r, .3*s)

    def hand(self):
        g, s = self.g, self.s
        if self.variant:
            self.lay_neckline()
        hull = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])

        def lies(p):
            # A strap bends with the shirt it lies on: with the weights of the trunk it sank in when its owner sat down.
            return mix(self.bind(p), g.fabric["chest"].skin(p), smooth((p.z-g.org.z)/g.span, .12, .24))
        for side in (-1., 1.):
            # Braces, crossed at the back.
            def brace(u, q, side=side):
                v = .06+.925*q
                a = side*(.62-.05*smooth(v, .3, .9)+.20*smooth(v, .80, .985))+(u-.5)*.155*(1.+.9*smooth(v, .75, 1.))
                return self.over(hull.at(v, a, 1.15), .8)

            def cross(u, q, side=side):
                v = .06+.925*q
                a = pi+side*(-.42+1.18*q)+(u-.5)*.155*(1.+.9*smooth(v, .75, 1.))
                return self.over(hull.at(v, a, 1.15+(.35 if side > 0. else 0.)), .8)
            for part in (brace, cross):
                self.sheet(part, "Hide", lies, nu=4, nv=36, thick=.5, trim=("Hide", .06, "lr"))
            p = brace(.5, .07)
            n = (p-self.inside(p)).normalized()
            g.plate(p+n*.3*s, 3.3*s, 3.8*s, .5*s, "Metal", self.bind(p), n, X, .4*s)
            g.plate(p+n*.6*s, 1.9*s, 2.1*s, .2*s, "Leather", self.bind(p), n, X, .3*s)
        # Short buttoned opening at the throat.
        def placket(u, q):
            return hull.at(.60+.36*q, (u-.5)*(.16+.12*q), .42)
        self.sheet(placket, "Drill", nu=4, nv=14, thick=.35, trim=("Drill", .05, "lbr"))
        for v in (.66, .75, .84):
            self.stud(hull.at(v, 0., .55), (-Y+Z*.25).normalized(), .5, "Hide")
        self.waistband(hull)
        self.gird(hull, .75, .018, .094, ("belt", "strap", "sash"), tools=True, second=self.variant == 2)
        if self.variant == 0:
            # Short canvas apron from the belt, split for walking.
            for side in (-1., 1.):
                def apron(u, q, side=side):
                    v = -.60+.63*q
                    a = side*(.02+.98*u)
                    # Close to the thighs: a gap here becomes a board floating over the lap of someone seated.
                    return hull.at(v, a, .95+self.folds(v, a, .5)+.35*(1.-q)*(1.+.5*sin(6.*u)))
                self.sheet(apron, "Second", nu=18, nv=26, thick=.5, trim=("Second", .14, "lbr"))
        list(self.arms(True))
        self.knees()
        self.boots(self.variant == 1)
        # Knotted neckerchief.
        self.neck(hull, "Drill", .6, 2.2, True)
        if self.variant:
            self.kerchief(hull, "Second")      # ("Accent" is the lacquer of buckles and plates: a scarf of it looked like wet plastic)
        else:
            self.goggles(hull, .7)

    def kerchief(self, hull, colour):
        """A square of cotton rolled around the neck and knotted off to one side."""
        g, s, k = self.g, self.s, self.side

        def skin(p):
            return mix(self.bind(p), {"neck_01": 1.}, .5*smooth(p.z, g.neck.z-3.*s, g.neck.z+4.*s))

        # How much higher the shoulder lies than the hull says, evened out along the ring.
        lift = []
        for i in range(72):
            a = tau*i/72.
            d = X*sin(a)-Y*cos(a)
            p = hull.at(.955, a)
            lift.append(max((self.over(p+d*o*s, 0.)-p).z for o in (-1.2, 0., 1.2)) if self.shirt else 0.)
        lift = [max(lift[(i+j) % 72] for j in range(-3, 4)) for i in range(72)]
        for _ in range(3):
            lift = [sum(lift[(i+j) % 72] for j in range(-4, 5))/9. for i in range(72)]
        print(f"[Frontier] the scarf rises {max(lift)/s:.1f} cm at most to lie on the shoulders", flush=True)

        def raised(a):
            x = (a/tau*72.) % 72.
            i = int(x)
            return lift[i]+(lift[(i+1) % 72]-lift[i])*(x-i)

        def roll(q, v):
            a, b = tau*q, tau*v
            front = .5+.5*cos(a)
            d = X*sin(a)-Y*cos(a)
            # Pleats run along the roll and twist slowly about it, as in any cloth wrung into a band.
            # (Whole turns about it: with 1.1 of them the ring did not close, and a step ran down the front.)
            pleat = abs(sin(2.5*b+a+self.seed))**.7-.6
            fine = abs(sin(5.5*b+2.*a+.6*sin(3.*a)+2.*self.seed))**.6-.65
            r = (1.15+.75*front)*(1.+.26*pleat+.13*fine+.10*sin(3.*b+4.*a)+.06*sin(5.*b-9.*a))
            c = g.neck+V((0., -.5*s, .7*s))+d*((8.1+.7*front)*s*(.7+.3*g.width/s))
            c.z -= (3.0*front-.7*sin(a)*k)*s
            # It lies on the collar, wherever that is on this figure.
            rest = hull.at(.955, a)
            out = (rest-c).dot(d)+.35*s
            if out > 0.:
                c += d*out
            c.z = max(c.z, rest.z+(.5-.4*front)*s+raised(a))
            return c+(d*cos(b)*.95+Z*sin(b)*1.25)*r*s
        rows = [[roll(i/80., j/48.) for j in range(48)] for i in range(81)]
        middle = sum(rows[0], V())/48.
        if (rows[0][1]-rows[0][0]).cross(rows[1][0]-rows[0][0]).dot(rows[0][0]-middle) < 0.:
            rows = [list(reversed(r)) for r in rows]
        g.loft(rows, skin, colour)

        a = 1.15*k
        d = X*sin(a)-Y*cos(a)
        c = g.neck+d*9.6*s-Z*1.4*s
        rest = hull.at(.955, a)
        c += d*max(0., (rest-c).dot(d)+1.2*s)
        c.z = max(c.z, rest.z+raised(a))
        g.drum(c, (X*cos(a)+Y*sin(a)), 2.3*s, 1.45*s, 1.3*s, colour, skin(c), Z, n=14)
        for i, lean in enumerate((-.35, .55)):
            def hangs(u, q, lean=lean):
                return c+(d*(.9+.5*sin(pi*q))+(X*cos(a)+Y*sin(a))*(lean*3.*q+(u-.5)*(1.3+2.5*q**.8))-Z*(5.2+.9*sin(pi*u))*q)*s
            # Lifted off the shirt row by row. Point by point the edge came out ragged where the shoulder is steep.
            off = [0.]
            for j in range(1, 11):
                need = off[-1]
                for u in (0., .25, .5, .75, 1.):
                    e = hangs(u, j/10.)
                    hit = self.shirt.ray_cast(e+d*9.*s, -d, 12.*s)[0] if self.shirt else None
                    need = max(need, (hit-e).dot(d)+.75*s) if hit else need
                off.append(need)
            off = [max(off[min(j+1, 10)]*j/(j+1.) if j < 10 else 0., x) for j, x in enumerate(off)]

            def tip(u, q, hangs=hangs, off=off, lean=lean):
                j = min(int(q*10.), 9)
                e = hangs(u, q)+d*(off[j]+(off[j+1]-off[j])*(q*10.-j))
                return e+d*.24*sin(pi*2.*u+lean)*(.4+.6*q)*s
            self.sheet(tip, colour, skin, nu=13, nv=14, thick=.34)

    def goggles(self, hull, off):
        """Riding goggles pulled down around the neck: one wide lens in a padded frame, on a broad strap."""
        g, s = self.g, self.s
        wide, tall = .67, 2.8*s/g.span

        def lie(a):
            return .955-.062*max(0., cos(a))**1.6

        def strap(q, v):
            a = -pi+tau*q
            return hull.at(lie(a)+(3.0*s/g.span)*(v-.5), a, off+.45+.14*sin(pi*v))
        self.tube(strap, "Leather", self.bind, 72, 6, .45)

        def rim(b, grow=1.):
            # A rounded oblong, pinched a little over the nose.
            c, d = cos(b), sin(b)
            x = abs(c)**.62*(1. if c > 0. else -1.)*grow
            y = abs(d)**.72*(1. if d > 0. else -1.)*grow
            pinch = 1.-(.26 if d < 0. else .10)*(1.-smooth(abs(x), 0., .42))
            return wide*x, tall*y*pinch

        def out(b, grow, deep):
            a, h = rim(b, grow)
            return hull.at(lie(a)+h, a, off+deep)
        # Soft pad against the body, then the hard frame that holds the lens.
        for colour, mid, fat, deep, high in (("Leather", 1.02, .13, 1.15, .95), ("Metal", .93, .085, 2.25, .55)):
            rows = [[out(tau*k/64., mid+fat*cos(tau*n/10.), deep+high*sin(tau*n/10.)) for n in range(10)] for k in range(65)]
            middle = sum(rows[0], V())/10.
            if (rows[0][1]-rows[0][0]).cross(rows[1][0]-rows[0][0]).dot(rows[0][0]-middle) < 0.:
                rows = [list(reversed(r)) for r in rows]
            g.loft(rows, self.bind, colour)

        def lens(u, q):
            x = 2.*u-1.
            y = 2.*q-1.
            b = atan2(y, x) if x or y else 0.
            r = max(abs(x), abs(y))
            a, h = rim(b, .90*r)
            return hull.at(lie(a)+h, a, off+2.35+.55*(1.-r*r))
        self.sheet(lens, "Panel", nu=28, nv=10, thick=.25)
        for side in (-1., 1.):
            # Buckle where the strap meets the frame.
            a = side*(wide+.10)
            p = hull.at(lie(a), a, off+1.2)
            n = X*sin(a)-Y*cos(a)
            g.plate(p, 1.7*s, 3.6*s, .7*s, "Metal", self.bind(p), n, X*cos(a)+Y*sin(a), .3*s)

    def neck(self, hull, colour, off=.5, rise=2.6, under=False):
        """Soft band that closes the shirt against the throat."""
        g, s = self.g, self.s

        def skin(p):
            return mix(self.bind(p), {"neck_01": 1.}, .45*smooth(p.z, g.neck.z-1.*s, g.neck.z+4.*s))

        collar = BVHTree.FromPolygons(g.p, g.f[:g.shirt_faces])
        # How high that collar stands all around: the band covers it, or it is a white crescent beside the throat.
        tall = [0.]*48
        for i in {i for f in g.f[:g.shirt_faces] for i in f}:
            e = g.p[i]-g.neck
            if hypot(e.x, e.y) < 11.*s and e.z > 0.:
                k = round(atan2(e.x, -e.y)/tau*48) % 48
                tall[k] = max(tall[k], min(e.z, (rise+1.6)*s))
        tall = [max(tall[k-1], tall[k], tall[(k+1) % 48]) for k in range(48)]
        for _ in range(3):
            tall = [(tall[k-1]+2.*tall[k]+tall[(k+1) % 48])/4. for k in range(48)]

        def band(q, v):
            a = tau*q
            d = X*sin(a)-Y*cos(a)
            low = hull.at(.965, a, off)
            front = .5+.5*cos(a)
            at = (q % 1.)*48
            over = tall[int(at) % 48]*(1.-at % 1.)+tall[(int(at)+1) % 48]*(at % 1.)
            high = g.neck+d*(7.5*(.6*s+.4*g.width))+Z*max((rise-1.9*front)*s, over+.35*s if over > 0. else 0.)
            if under:
                # What lies under a scarf ends under it: on broad shoulders the lower edge stood out beyond the roll.
                far = 7.5*(.6*s+.4*g.width)+1.6*s
                for step in range(8):
                    if (low-g.neck).dot(d) <= far:
                        break
                    low = hull.at(.970+.004*step, a, off)
                low -= d*max(0., (low-g.neck).dot(d)-far)
            k = smooth(v, 0., 1.)
            p = low.lerp(high, k)
            # The shirt has a collar of its own, and where that stood further out it showed through the band in white patches.
            out = 0.
            if v > .1:
                for da, dz in ((-.08, 0.), (0., 0.), (.08, 0.), (0., -.6), (0., .6)):
                    e = X*sin(a+da)-Y*cos(a+da)
                    axis = V((g.neck.x, g.neck.y, p.z+dz*s))
                    hit = collar.ray_cast(axis+e*22.*s, -e, 22.*s)[0]
                    more = (hit-axis).dot(e)-(p-axis).dot(d)+.32*s if hit is not None else 0.
                    if out < more < 2.2*s:
                        out = more
            return p+d*max((.45*sin(pi*v)+.10*sin(7.*a+6.*v))*s, out*smooth(v, .1, .3))
        self.tube(band, colour, skin, 60, 8, .55)

    def lay(self, tree, hull, v, a, off):
        """On the folds of the cloth itself, not on the smoothed form over them. For the front, the back and the hips, where no arm is in the way."""
        o, d = hull.ray(v, a)
        far = 34.*self.s
        hit = tree.ray_cast(o+d*far, -d, far)[0]
        return (hit if hit is not None else hull.at(v, a, 0.))+d*off*self.s

    def trim_shirt(self, low):
        """The shirt ends at this height: what hangs below it is another piece."""
        g = self.g
        z = g.org.z+low*g.span
        g.leave_out({i for i in range(g.shirt_faces) if max(g.p[k].z for k in g.f[i]) < z and not self.sleeved(g.f[i])})

    def sleeved(self, face):
        """Whether a face of the shirt belongs to a sleeve. (With the arms down the sleeves end lower than the shirt.)"""
        w = self.g.w
        return sum(k for i in face for bone, k in w[i].items() if bone.startswith(("upperarm", "lowerarm", "hand", "wrist"))) > .4*len(face)

    def trunk(self):
        """The shirt without its sleeves, to measure on: at the hips a ray from outside meets the sleeve first."""
        g = self.g
        return BVHTree.FromPolygons(g.p, [g.f[i] for i in range(g.shirt_faces) if not self.sleeved(g.f[i])])

    def tunic(self):
        """A pull-over to the knee: the shirt with its own folds and sleeves, a thin skirt from the belt down, slit at the sides."""
        g, s = self.g, self.s
        chest = g.fabric["chest"].bvh
        hull = Hull(g, [chest, g.fabric["legs"].bvh], close=.8, flare=.05)
        low = (-.66, -.56, -.72)[self.variant]
        self.trim_shirt(.035)
        # The waistband of the trousers came through the shirt above belt and sash: they end where the shirt is already whole.
        z = g.org.z+.045*g.span
        g.leave_out({i for i in range(g.shirt_faces, g.cloth_faces) if g.mat[i] == SWATCH_INDEX["Trouser"] and min(g.p[k].z for k in g.f[i]) > z})

        self.slim(low)

        def pleat(v, a, phase):
            # Gathered under the belt, running down straight and opening a little.
            k = 9.*a+.8*sin(2.*a+self.seed+phase)+.15*sin(5.*v+3.*a)
            deep = .22+.85*smooth(-v, -.02, .45)
            return deep*(abs(sin(k*.5+phase))**.8-.45)+.35*smooth(-v, .1, .6)*sin(2.3*a+self.seed+phase)
        for back in (0., pi):
            def skirt(u, q, back=back):
                v = low+(.085-low)*q
                a = back+(pi/2.+.10-.16*smooth(-v, .16, .50))*(2.*u-1.)
                tuck = -.25*smooth(v, .045, .085)
                return hull.at(v, a, .42+tuck+pleat(v, a, back)+.5*smooth(-v, .02, .5))
            self.sheet(skirt, "Drill", nu=54, nv=40, thick=.26, trim=("Drill", .05, "lbr"))
            for k, tone in ((.018, "Accent"), (.060, "Hide")):
                self.seam(lambda q, back=back, k=k: skirt(.02+.96*q, k)+(X*sin(back+(2.*q-1.)*1.5)-Y*cos(back+(2.*q-1.)*1.5))*.06*s, tone, .055)
        # The throat is slit, with a narrow border that lies in the folds of the shirt, and two loops across.
        for side in (-1., 1.):
            def facing(u, q, side=side):
                v = .63+.335*q
                return self.lay(chest, hull, v, side*(.012+.055*smooth(v, .70, .97)+.062*u), .26+.08*sin(pi*u))
            self.sheet(facing, "Hide", g.fabric["chest"].skin, nu=4, nv=26, thick=.22, trim=("Accent", .045, "r"))

        def inner(u, q):
            v = .66+.30*q
            return self.lay(chest, hull, v, (2.*u-1.)*(.014+.055*smooth(v, .70, .97)), .12)
        self.sheet(inner, "Knit", g.fabric["chest"].skin, nu=4, nv=20, thick=.10)
        for v in (.70, .76):
            w = .020+.055*smooth(v, .70, .97)
            g.duct([self.lay(chest, hull, v+.004*sin(pi*q), (2.*q-1.)*w, .50+.12*sin(pi*q)) for q in (0., .25, .5, .75, 1.)], .13*s, "Leather", g.fabric["chest"].skin, 6)
        self.gird(hull, .75, .008, .076, ("sash", "belt"), tools=self.variant == 0, second=self.variant == 2, cloth="Hide" if self.variant else "Trouser")
        parts = list(self.arms(False))
        if self.variant != 0:
            self.bracers(parts, self.variant == 2)
        self.boots(self.variant != 1)
        self.neck(hull, "Knit", .4, 3.2)

    def slim(self, low):
        """The trousers are drawn in under a skirt: with every step the seat came through the thin cloth in dark patches. Not left out, for from below one looks in."""
        g, s = self.g, self.s
        cloth = [f for f, m in zip(g.f[g.shirt_faces:g.cloth_faces], g.mat[g.shirt_faces:g.cloth_faces]) if m == SWATCH_INDEX["Trouser"]]
        for i in {k for f in cloth for k in f}:
            v, d = (g.p[i].z-g.org.z)/g.span, g.p[i]-g.org
            # (from under the belt to a hand above the hem, and less at the slits, where the leg is seen)
            deep = smooth(v, low+.06, low+.22)
            k = deep*(1.-smooth(v, .0, .05))*(1.-.7*smooth(abs(sin(atan2(d.x, -d.y))), .86, .98))
            if k > 0.:
                g.p[i] = g.p[i]+(Y if d.y < 0. else -Y)*(min(1.5*s, .22*abs(d.y))*k)
        self.calm(low)

    def calm(self, low):
        """The joints that round out a bent hip in the game push seat and groin through a skirt, which knows only the thigh: what it hides goes with the thigh too."""
        g = self.g
        cloth = [f for f, m in zip(g.f[g.shirt_faces:g.cloth_faces], g.mat[g.shirt_faces:g.cloth_faces]) if m == SWATCH_INDEX["Trouser"]]
        for i in {k for f in cloth for k in f}:
            v = (g.p[i].z-g.org.z)/g.span
            k = min(1.5*smooth(v, low+.06, low+.22), 1.)*(1.-smooth(v, .06, .10))
            if k > 0.:
                w = dict(g.w[i])
                for bone in [b for b in w if b.startswith(("thigh_fwd", "thigh_bck", "thigh_out", "thigh_in", "thigh_corr"))]:
                    w["thigh_"+bone[-1]] = w.get("thigh_"+bone[-1], 0.)+w[bone]*k
                    w[bone] *= 1.-k
                g.w[i] = w

    def fill_seat(self, hull):
        """Trousers made for a belt fall in below it. In one piece with the top they hang from the back: the hollows on both sides of the seat are filled. Returns them to measure on."""
        g, s = self.g, self.s
        tree = g.fabric["legs"].bvh
        lo, hi, rows, cols = -.40, -.04, 25, 72
        r = np.array([[(self.lay(tree, hull, lo+(hi-lo)*j/(rows-1), tau*i/cols, 0.)-hull.ray(lo+(hi-lo)*j/(rows-1), tau*i/cols)[0]).length for i in range(cols)] for j in range(rows)])
        hung = r
        for _ in range(40):
            pad = np.vstack((r[:1], hung, r[-1:]))
            hung = np.maximum(r, (pad[:-2]+2.*pad[1:-1]+pad[2:])/4.)
        more = np.minimum(hung-r, 3.2*s)
        for _ in range(3):
            pad = np.vstack((more[:1], more, more[-1:]))
            more = (pad[:-2]+2.*pad[1:-1]+pad[2:])/4.
            more = (np.roll(more, 1, 1)+2.*more+np.roll(more, -1, 1))/4.
        cloth = [f for f, m in zip(g.f[g.shirt_faces:g.cloth_faces], g.mat[g.shirt_faces:g.cloth_faces]) if m == SWATCH_INDEX["Trouser"]]
        for i in {k for f in cloth for k in f}:
            v, d = (g.p[i].z-g.org.z)/g.span, g.p[i]-g.org
            if not lo < v < hi:
                continue
            a = atan2(d.x, -d.y) % tau
            back = smooth(-cos(a), -.05, .45)*(1.-smooth(-cos(a), .93, .995))      # (not in the seam between the two sides)
            y, x = (v-lo)/(hi-lo)*(rows-1), a/tau*cols
            j, c = min(int(y), rows-2), int(x) % cols
            q, h = x-int(x), y-j
            push = (more[j, c]*(1.-q)+more[j, (c+1) % cols]*q)*(1.-h)+(more[j+1, c]*(1.-q)+more[j+1, (c+1) % cols]*q)*h
            g.p[i] = g.p[i]+(X*sin(a)-Y*cos(a))*(push*back*smooth(v, lo, lo+.08))
        return BVHTree.FromPolygons(g.p, cloth)

    def fitter(self):
        """An overall: shirt and trousers of one cloth, with a slack length between them, and one closure from the throat to the crotch."""
        g, s = self.g, self.s
        chest = self.trunk()
        hull = Hull(g, [chest, g.fabric["legs"].bvh], close=.55)
        legs = self.fill_seat(hull)
        cloth = SWATCH_INDEX["Trouser"]
        g.mat[:g.shirt_faces] = [cloth if m == SWATCH_INDEX["Drill"] else m for m in g.mat[:g.shirt_faces]]
        v0, v1 = -.150, .305
        self.trim_shirt(v1-.05)
        g.waist_top = g.org.z+(v0+.045)*g.span

        def lies(p):
            v = (p.z-g.org.z)/g.span
            # (at its lower edge it goes with the seat of the trousers, thigh by thigh)
            return mix(mix(g.fabric["legs"].skin(p), self.bind(p), smooth(v, v0+.02, v0+.12)), g.fabric["chest"].skin(p), smooth(v, .14, .30))
        # Between them: it leaves the trousers and meets the shirt in their own surface, so no edge shows, and is slack in the middle.
        n = 96

        # Behind it reaches down over the seat: cloth hangs from the back and bridges the hollows there.
        foot = lambda a: v0-.070*smooth(-cos(a), .0, .55)*(1.-.6*smooth(-cos(a), .84, .99))

        def soft(tree, t):
            r = np.array([(self.lay(tree, hull, h, b, 0.)-hull.ray(h, b)[0]).length for b in (tau*i/n for i in range(n)) for h in (foot(b)+(v1-foot(b))*t, )])
            for _ in range(2):
                r = (np.roll(r, 1)+2.*r+np.roll(r, -1))/4.
            return r
        rows = 32
        a, ts = np.arange(n)*tau/n, np.arange(rows+1)/rows
        seat = np.array([soft(legs, t) for t in ts])
        # Cloth hangs over the hollow under the waistband and does not follow it in.
        hung = seat
        for _ in range(26):
            pad = np.vstack((hung[:1], hung, hung[-1:]))
            hung = (pad[:-2]+2.*pad[1:-1]+pad[2:])/4.
        table = []
        for k, t in enumerate(ts):
            up, own = smooth(t, .16, .66), smooth(t, .02, .20)
            fold = .30*np.sin(2.*a+self.seed)*sin(11.*t+1.)+.24*np.sin(5.*a+8.*t+self.seed)+.17*np.sin(9.*a-13.*t)
            # (a soft waist: drawn in once, mostly by elastic in the back)
            drawn = -.38*exp(-((t-.55)/.10)**2)*(.35+.65*np.clip(-np.cos(a), 0., 1.))
            low = seat[k]*(1.-own)+np.maximum(seat[k], hung[k])*own
            slack = sin(pi*t)*smooth(t, .0, .42)*(.62+fold)
            table.append(low*(1.-up)+soft(chest, t)*up+s*(-.16-.38*(1.-smooth(t, .0, .07))+.20*smooth(t, .0, .10)*(1.-smooth(t, .90, 1.))+slack+drawn))
        table = np.array(table)

        def middle(q, v):
            x, y = (q % 1.)*n, min(v*rows, rows-1.e-6)
            i, j = int(x) % n, int(y)
            f, h = x-int(x), y-j
            r = (table[j, i]*(1.-f)+table[j, (i+1) % n]*f)*(1.-h)+(table[j+1, i]*(1.-f)+table[j+1, (i+1) % n]*f)*h
            o, d = hull.ray(foot(tau*q)+(v1-foot(tau*q))*v, tau*q)
            return o+d*r
        self.tube(middle, "Trouser", lies, n, rows, .24)

        def flap(u, q):
            v = -.190+1.150*q
            a = (u-.36)*.19*self.side
            _, d = hull.ray(v, a)
            p = middle((a % tau)/tau, (v-v0)/(v1-v0)) if v0+.02 < v < v1-.02 else self.lay(legs if v < .1 else chest, hull, v, a, 0.)
            return p+d*(.42+.08*sin(pi*u))*s
        self.sheet(flap, "Trouser", lies, nu=5, nv=64, thick=.30, trim=("Trouser", .05, "lrb"))
        self.seam(lambda q: flap(.12, .03+.94*q)-Y*.05*s, "Accent", .045, .012, lies)
        for side in (-1., 1.):
            self.pocket(hull, .25, side*.60, .62, .44, .145, "Trouser", "Trouser", .5)

            def yoke(u, q, side=side):
                return hull.at(.875+.095*q, side*(.62+1.60*u), .60+.08*sin(pi*q))
            self.sheet(yoke, "Trouser", nu=22, nv=6, thick=.35, trim=("Accent", .05, "b"))
        parts = list(self.arms(self.variant != 1))
        if self.variant == 1:
            self.bracers(parts, False)
        self.knees()
        self.boots(True)
        self.neck(hull, "Trouser", .5, 3.4)
        if self.variant == 2:
            self.goggles(hull, .7)

    def tabard(self):
        """A long panel before and behind, open at the sides, under a shoulder piece and a wound scarf."""
        g, s = self.g, self.s
        hull = Hull(g, [g.fabric["chest"].bvh, g.fabric["legs"].bvh])
        low = (-.66, -.54, -.74)[self.variant]
        self.slim(low)
        # Front and back meet under the sash and part towards the arm: with one width all the way up, one saw into them from the side.
        broad = lambda v: curve(v, (low, .92), (-.05, .98), (.02, 1.46), (.20, 1.42), (.44, 1.16), (.70, .76), (.985, .76))
        close = lambda v, u: .28*smooth(abs(2.*u-1.), .72, 1.)*smooth(v, .0, .06)      # (its edges lie against the shirt)
        hang = lambda v: .5*smooth(-v, .02, .5)      # (close to the thighs, or it floats over the lap of someone seated)

        def falls(v, a, back):
            """A heavy narrow panel hangs plain from the shoulders: a little loose over the sash, gathered in short creases just above it. The folds of a
            shirt pressed a breastbone and ribs into it. Below the sash it swings like any skirt."""
            free = smooth(v, -.10, .06)
            loose = .34*exp(-((v-.16)/.05)**2)
            gather = (.42*sin(11.*a+1.7*sin(3.*a+self.seed)+3.*v)+.20*sin(19.*a-5.*v+self.seed))*smooth(v, .09, .15)*(1.-smooth(v, .17, .46))
            sway = .34*sin(5.2*(a-back)+1.9*v+self.seed+back)*smooth(v, .22, .55)*(1.-smooth(v, .74, .92))
            return (1.-free)*self.folds(v, a, 1.2, back)+free*(self.folds(v, a, .16, back)+loose+gather+sway)
        for back in (0., pi):
            def panel(u, q, back=back):
                v = low+(.975-low)*q
                a = back+broad(v)*(2.*u-1.)
                return hull.at(v, a, 1.35+falls(v, a, back)+hang(v)-close(v, u))
            self.sheet(panel, "Second", nu=36, nv=64, thick=.6, trim=("Second", .14, "lbr"))
            for k in (-1., 1.):
                def line(q, k=k, back=back):
                    v = low+.02+(.60-low)*q
                    a = back+k*(broad(v)-.10)
                    return hull.at(v, a, 1.47+falls(v, a, back)+hang(v)-close(v, 1.-.05/broad(v)))
                self.seam(line, "Accent", .09)

        def laid(q, v):
            # It comes to a point before and behind and lies short on the shoulders, clear of the arms.
            a = tau*q
            h = .845-(.150 if self.scarfed() else -.045+.07*(.5-.5*cos(a)))*cos(a)**2      # (without the scarf a long point before the chest is a bib)
            loose = (1.-v)*(.35+.65*abs(cos(a)))
            return hull.at(h+(.985-h)*v, a, 2.15+(.42*sin(5.*a+2.6*v+self.seed)+.26*sin(9.*a-5.*v)+.14*sin(17.*a+3.*v))*loose)
        # On a short neck the panels are lifted out over the shirt (see clear) and came through it in shreds: it is lifted
        # as well, evenly, for point by point its rim was torn.
        n, m = 72, 14
        lift = np.array([[self.clear(p, 1.7)-p for p in (laid(i/n, j/m) for i in range(n))] for j in range(m+1)])
        for _ in range(5):
            lift = (np.roll(lift, 1, 1)+2.*lift+np.roll(lift, -1, 1))/4.
            pad = np.concatenate((lift[:1], lift, lift[-1:]))
            lift = (pad[:-2]+2.*pad[1:-1]+pad[2:])/4.

        def mantle(q, v):
            x, y = (q % 1.)*n, min(max(v, 0.), 1.)*m
            i, j = int(x) % n, min(int(y), m-1)
            f, k = x-int(x), y-j
            up = (lift[j, i]*(1.-f)+lift[j, (i+1) % n]*f)*(1.-k)+(lift[j+1, i]*(1.-f)+lift[j+1, (i+1) % n]*f)*k
            return laid(q, v)+V(up)
        self.tube(mantle, "Hide", self.bind, 120, 22, .42)

        def stitch(q):
            p = mantle(q, .085)
            n = (mantle(q+.004, .085)-p).cross(mantle(q, .13)-p).normalized()
            return p+(n if n.z > 0. else -n)*.03*s
        self.seam(stitch, "Accent", .06, .009)

        def sash(q, v):
            a = tau*q
            return hull.at(-.012+.120*v+.012*sin(a+1.), a, 2.05+.30*sin(25.*v+3.*sin(a))+.45*sin(pi*v))
        self.tube(sash, "Trouser", self.bind, 72, 16, .9)
        self.gird(hull, 2.25, .022, .072, ("strap", None, "belt"), tools=self.variant == 1)
        parts = list(self.arms(False))
        self.bracers(parts, self.variant != 1)
        self.boots(self.variant != 1)
        if self.scarfed():
            self.cowl(hull, 3.4)
        else:
            self.neck(hull, "Knit", .5, 3.0)

    def knees(self):
        g, s = self.g, self.s
        tree = g.fabric["legs"].bvh
        for sign, side in ((1., "l"), (-1., "r")):
            knee, hip, foot = g.j["calf_"+side], g.j["thigh_"+side], g.j["foot_"+side]
            axis = (hip-foot).normalized()
            f = (-Y+axis*axis.y).normalized()
            r = axis.cross(f)

            def cap(u, q):
                a, h = (u-.5)*2.1, (q-.5)*17.*s
                d = f*cos(a)+r*sin(a)
                c = knee+axis*h
                hit = tree.ray_cast(c, d, 13.*s)[3] or 6.6*s
                return c+d*(min(max(hit, 5.2*s), 9.*s)+(.8+.9*sin(pi*u)*sin(pi*q))*s)

            def skin(p):
                # As the trousers right under it: they bend with a dozen helper bones, and a pad on two came apart from them.
                t = (p-knee).dot(axis)
                d = p-knee-axis*t
                d = d.normalized() if d.length > .01 else f
                total = {}
                for up in (-1.6, 0., 1.6):
                    c = knee+axis*(t+up*s)
                    hit = tree.ray_cast(c, d, 13.*s)[0]
                    for bone, w in g.fabric["legs"].skin(hit if hit is not None else p).items():
                        total[bone] = total.get(bone, 0.)+w/3.
                return total
            self.sheet(cap, "Hide", skin, nu=14, nv=12, thick=.9, trim=("Hide", .18, "lbrt"))
            for h in (-5.2, 5.2):
                def strap(q, v, h=h):
                    a = tau*q
                    d = f*cos(a)+r*sin(a)
                    c = knee+axis*(h+2.*(v-.5))*s
                    hit = tree.ray_cast(c, d, 13.*s)[3] or 6.4*s
                    return c+d*(min(max(hit, 4.8*s), 9.*s)+.55*s)
                self.tube(strap, "Leather", skin, 32, 2, .4)

    def make(self):
        self.prepare(self.cut in ("rigger", "hand") or (self.cut == "fitter" and self.variant != 1))
        getattr(self, self.cut)()
