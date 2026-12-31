#!/usr/bin/env python3
"""Make fitted orbital work clothes from our exported MetaHuman bind poses.

Blender 5.2 --background --python-exit-code 1 -P Tools/blender/build_orbital_workwear.py -- --roles pilot --preview
Run export_tailoring_forms.py and the mannequin exporter in Unreal before this step.
All construction uses bind-pose centimetres, front -Y and left +X.
"""
from __future__ import annotations

import argparse
from collections import Counter
from heapq import heapify, heappop, heappush
from dataclasses import dataclass
import json
from math import atan2, cos, hypot, pi, sin, sqrt, tau
import os
from pathlib import Path
import sys

HERE = Path(__file__).resolve()
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "Tools"))
sys.path.insert(0, str(HERE.parent))

import bpy
from mathutils import Vector as V, Matrix
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform
import numpy as np

from orbital_fabrics import CIVILIAN, form_name, PROFILES, SWATCH_INDEX, palette, linear, local_wear

REF = ROOT / "SourceAssets/reference"
SHAPES = REF / "tailoring"
MANNEQUIN = REF / "metahuman_mannequin"
OUT = ROOT / "SourceAssets/generated/orbital_workwear"
REVIEW = ROOT / "Saved/Review/wardrobe"
X, Y, Z = V((1., 0., 0.)), V((0., 1., 0.)), V((0., 0., 1.))
FRONT = -Y


def clamp(p, a=0., b=1.):
    return min(b, max(a, p))


def ramp(p, a, b):
    t = clamp((p - a) / (b - a))
    return t * t * (3 - 2 * t)


def unit(q, fallback=Z):
    return q.normalized() if q.length_squared > 1.e-8 else fallback


def normalize(weights):
    strongest = sorted(((k, v) for k, v in weights.items() if v > .002), key=lambda i: -i[1])[:8]
    if not strongest:
        raise ValueError(f"Unweighted vertex {weights}")
    total = sum(w for _, w in strongest)
    return {k: w / total for k, w in strongest}


def blend(*pairs):
    w = Counter()
    for d, t in pairs:
        for k, a in d.items():
            w[k] += a * t
    return normalize(w)


def scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.unit_settings.system = "METRIC"
    sc.unit_settings.scale_length = .01
    sc.unit_settings.length_unit = "CENTIMETERS"
    return sc


@dataclass
class Form:
    points: list
    normals: list
    faces: list
    skin: list
    joints: dict
    # Per-corner UVs preserve the hand material across the seams in the
    # MetaHuman body atlas when gloves are not part of the costume.
    uv: list

    @classmethod
    def load(cls, path, keep=False, flight=False):
        previous = set(bpy.data.objects)
        bpy.ops.import_scene.fbx(filepath=str(path.resolve()), use_anim=False, use_custom_normals=True)
        added = set(bpy.data.objects) - previous
        ob = max((x for x in added if x.type == "MESH"), key=lambda x: len(x.data.vertices))
        arm = next(x for x in added if x.type == "ARMATURE")
        loc = ob.matrix_world
        normal = loc.to_3x3().inverted().transposed()
        joints = {b.name: arm.matrix_world @ b.head_local for b in arm.data.bones}
        points = [loc @ v.co for v in ob.data.vertices]
        normals = [unit(normal @ v.normal) for v in ob.data.vertices]
        faces = [tuple(p.vertices) for p in ob.data.polygons]
        if flight:
            layers = ob.data.uv_layers
            if len(layers) != 3:
                raise ValueError(f"{path.name} expected grain, surface and fatigue UVs")
            field = np.empty(len(ob.data.loops)*2, dtype=np.float32)
            layers[2].data.foreach_get("uv",field)
            dust,wear = field.reshape((-1,2)).T
            if (not np.all(np.isfinite(field)) or min(field)<-.001 or max(field)>1.001 or
                    np.ptp(dust)<.72 or np.ptp(wear)<.44):
                raise ValueError(f"{path.name} lost the wear field")
        uv_layer = ob.data.uv_layers.active
        uv = [tuple(tuple(uv_layer.data[i].uv) for i in poly.loop_indices)
              for poly in ob.data.polygons] if keep and uv_layer else []
        names = [i.name for i in ob.vertex_groups]
        skin = [{names[i.group]: i.weight for i in v.groups} for v in ob.data.vertices]
        for x in added:
            if x != arm or not keep:
                bpy.data.objects.remove(x, do_unlink=True)
        if not 60. < joints["pelvis"].z < 135.:
            raise ValueError(f"Bad units for {path}")
        result = cls(points, normals, faces, skin, joints, uv)
        return (result, arm) if keep else result


def fit_to_figure(cloth, body):
    """Interpolate skeletal landmarks with a 3D biharmonic radial basis.

    Mapping only joint matrices can pinch the elbows and pull the two halves of
    a waistband apart. The smooth volume map also preserves the seam duplicates
    and the original cloth weights, including the authored twist correctives.
    """
    anchors = ["pelvis", "spine_03", "spine_05", "neck_01", "head"]
    for name in ("upperarm", "lowerarm", "hand", "index_01", "thigh", "calf", "foot", "ball"):
        anchors.extend(f"{name}_{s}" for s in "lr")
    old = np.array([tuple(cloth.joints[k]) for k in anchors], dtype=np.float64)
    new = np.array([tuple(body.joints[k]) for k in anchors], dtype=np.float64)
    # Two front-back constraints keep the depth of the rib cage independent
    # of small differences in arm spread and lumbar arch.
    ratio = clamp(new[3, 2] / old[3, 2], .87, 1.12)
    girth = .64 * ratio + .36 * clamp(body.joints["upperarm_l"].x / cloth.joints["upperarm_l"].x, .77, 1.24)
    for key in ("pelvis", "spine_03", "spine_05", "neck_01"):
        for sign in (-1., 1.):
            old = np.vstack((old, tuple(cloth.joints[key] + Y * 14. * sign)))
            new = np.vstack((new, tuple(body.joints[key] + Y * 14. * girth * sign)))

    def basis(a):
        return np.column_stack((np.linalg.norm(a[:, None] - old[None], axis=-1), np.ones(len(a)), a))
    coeff = basis(old)
    aug = np.vstack((coeff, np.column_stack((coeff[:, -4:].T, np.zeros((4, 4))))))
    solution = np.linalg.solve(aug, np.vstack((new - old, np.zeros((4, 3)))))
    p = np.array([tuple(v) for v in cloth.points], dtype=np.float64)
    q = p + basis(p) @ solution
    if not np.isfinite(q).all() or np.max(abs(q)) > 220:
        raise ValueError("Invalid fit")
    return [V(v) for v in q]


class Surface:
    """Nearest triangle interpolation keeps raised details in step with cloth."""

    def __init__(self, points, faces, weights):
        self.p, self.f, self.w = points, faces, weights
        self.bvh = BVHTree.FromPolygons(points, faces, all_triangles=all(len(f) == 3 for f in faces))

    def skin(self, pt):
        q, _, i, _ = self.bvh.find_nearest(pt)
        a, b, c = self.f[i][:3]
        l = barycentric_transform(q, self.p[a], self.p[b], self.p[c], X, Y, Z)
        if not all(-.001 <= w <= 1.001 for w in l):
            return self.w[min((a, b, c), key=lambda k: (self.p[k] - q).length_squared)]
        return blend((self.w[a], l.x), (self.w[b], l.y), (self.w[c], l.z))


def weight_at(skin, v):
    if callable(skin):
        return skin(v)
    if isinstance(skin, str):
        return {skin: 1.}
    return skin


class Atelier:
    def __init__(self, role, body):
        self.role, self.body, self.j = role, body, body.joints
        self.line = PROFILES[role][0]
        self.p = []
        self.w = []
        self.f = []
        self.mat = []
        self.smooth = []
        self.s = self.j["neck_01"].z / 146.
        self.org = self.j["pelvis"]
        self.neck = self.j["neck_01"]
        self.span = self.neck.z - self.org.z
        self.width = clamp(self.j["upperarm_l"].x / 17.5, self.s * .82, self.s * 1.16)
        self.fabric = {}
        self.hands = {}
        self.pack = range(0)
        self.cloth = 0
        self.heavy = form_name(self.role).lower().startswith("heavyset")
        self.civic = self.line in CIVILIAN
        self.thread = set()
        self.seams = []
        self.waist_top = None

    def vert(self, p, skin):
        w = weight_at(skin, p)
        self.w.append(normalize({k: f for k, f in w.items() if k in self.j}))
        self.p.append(p.copy())
        return len(self.p) - 1

    def face(self, idx, mat, smooth=True):
        self.f.append(tuple(idx))
        self.mat.append(SWATCH_INDEX[mat])
        self.smooth.append(smooth)

    def loft(self, rings, skin, material, closed=True, caps=False, smooth=True):
        a = None
        for n, ring in enumerate(rings):
            b = [self.vert(v, skin) for v in ring]
            if n == 0:
                if caps:
                    self.face(reversed(b), material, False)
            else:
                if len(a) != len(b):
                    raise ValueError("Unequal loft sections")
                for i in range(len(b) if closed else len(b) - 1):
                    j = (i + 1) % len(b)
                    self.face((a[i], a[j], b[j], b[i]), material, smooth)
            a = b
        if caps:
            self.face(a, material, False)

    def duct(self, path, r, surface, skin, count=8, capped=True):
        # Parallel transport keeps the braid normal stable through bends.
        rings = []
        u = X
        for i, p in enumerate(path):
            axis = unit(path[min(i + 1, len(path) - 1)] - path[max(0, i - 1)])
            if abs(u.dot(axis)) > .995:
                u = Y if abs(axis.y) < .70 else Z
            u = unit(u - axis * axis.dot(u))
            v = axis.cross(u)
            rings.append([p + (u * cos(j * tau/count) + v * sin(j * tau/count)) * r for j in range(count)])
        first = len(self.f)
        self.loft(rings, skin, surface, caps=capped)
        if r < .3*self.s:
            self.thread.update(range(first, len(self.f)))
            if surface in ("Piping", "Accent", "Web", "Shell") and sum((b-a).length for a, b in zip(path, path[1:])) > 11.*self.s:
                self.seams.append(range(first, len(self.f)))

    def drum(self, point, axis, length, ru, rv, mat, skin, tangent=X, n=32, chamfer=.17):
        axis = unit(axis)
        u = unit(tangent - axis * axis.dot(tangent), X if abs(axis.x) < .85 else Y)
        v = axis.cross(u)
        edge = min(ru * .24, rv * .24, length * chamfer, .36 * self.s)
        profile = [(-length/2, edge), (-length/2 + edge, 0.), (length/2 - edge, 0.), (length/2, edge)]
        self.loft([[point + axis * t + u * ((ru-shrink) * cos(i*tau/n)) + v * ((rv-shrink) * sin(i*tau/n))
                    for i in range(n)] for t, shrink in profile], skin, mat, caps=True)

    def plate(self, center, w, h, depth, mat, skin, normal=FRONT, right=X, bevel=.16, corners=2):
        axis = unit(normal)
        u = unit(right - axis * right.dot(axis))
        v = unit(axis.cross(u))
        # Elliptically rounded, stamped edges. Heights are layer thicknesses,
        # independent from the radius of the four plan-view corners.
        bevel = min(bevel, w * .46, h * .46)
        edge = min(bevel * .65, depth * .39)
        rings = []
        for t, fillet in ((-.5*depth, edge), (-.5*depth + edge, 0.), (.5*depth-edge, 0.), (.5*depth, edge)):
            ring = []
            for i, (a, b) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
                for j in range(corners+1):
                    angle = (i + j/corners) * pi/2
                    dx = a * (w/2 - bevel) + (bevel-fillet) * cos(angle)
                    dy = b * (h/2 - bevel) + (bevel-fillet) * sin(angle)
                    ring.append(center + u * dx + v * dy + axis * t)
            rings.append(ring)
        self.loft(rings, skin, mat, caps=True)

    def base(self):
        pants = {"street":"Jeans", "wrap":"JeansSlim", "court":"JeansSlim"}.get(self.line, "Cargopants")
        if self.role.startswith(("drifter_", "broker_")):
            pants = "Jeans"
        shirt = "TshirtLngSlv" if self.line in ("court", "wrap", "frontier") else "Sweater"
        for area, file in (("chest", "MH_Top_"+shirt), ("legs", "MH_Bottom_"+pants), ("boots", "MH_Shoes_Boots")):
            source = Form.load(MANNEQUIN / f"{file}.fbx")
            fitted = fit_to_figure(source, self.body)
            min_z = min(v.z for v in fitted)
            if self.heavy and area != "boots":
                # RBF maps joint positions. A fuller build also changes
                # the waist and front drape without moving the joints.
                for pt in fitted:
                    t = (pt.z-self.org.z)/self.span
                    k = (1.-ramp(abs(pt.x), 16.*self.s, 29.*self.s))
                    k *= ramp(t,-.84,-.13)*(1.-ramp(t,.41,.965))
                    pt.x *= 1. + .225*k
                    pt.y += ((pt.y-self.org.y)*.35 - 2.2*self.s)*k
            # Centre-taper the tuck, then shield it under the trouser belt.
            for p in fitted:
                if area == "boots":
                    p.z -= min_z * (1 - ramp(p.z, .2, 19.))
                elif area == "legs" and self.heavy and self.role.startswith(("exchange_", "shop_", "folio_")):
                    # Set the high waistband under the raised waist darts.
                    # The heavier bind shape needs its ease on the sides,
                    # but doubling it on the hidden waistband projects
                    # the fly through the jacket at a 90 degree hip bend.
                    h = (p.z-self.org.z)/self.span
                    inset = ramp(h,-.24,.081)*ramp(self.org.y-p.y,1.*self.s,13.*self.s)
                    p.y += (self.org.y-p.y)*inset*.363
                    p.x *= 1.-.13*inset
                elif area == "chest":
                    tuck = ramp((p.z-self.org.z)/self.span, .235, .025) * (1.-ramp(abs(p.x), 17., 26.))
                    p.x *= 1. - .125*tuck
                    p.y -= (p.y-self.org.y)*.13*tuck
            if self.role == "flight_pilot" and area in ("chest", "legs"):
                from flight_tailoring import ease
                fitted, source.faces, source.skin = ease(self, area, fitted, source.faces, source.skin)
            elif self.civic and area in ("chest", "legs") and not self.heavy:
                from cloth_drape import Bridge, drape
                if area == "chest" and "flat" not in os.environ.get("WEAR", ""):
                    fitted = [V(p) for p in Bridge(self.body, self.s, cloth=fitted).over(np.array([tuple(p) for p in fitted]))]
                hung = drape(f"{form_name(self.role)}_{file}", area, fitted, source.faces, source.skin, self.body, self.s)
                if area == "chest" and not self.role.startswith(("hand_", "broker_", "aid_")):
                    # A vest, a wrap or a jacket presses the shirt flat. Its sleeves are free.
                    out = 15. if self.line == "frontier" else 18.
                    for i, (p, q) in enumerate(zip(fitted, hung)):
                        hung[i] = p.lerp(q, .12+.88*ramp(abs(p.x), out*self.s, (out+7.)*self.s))
                fitted = hung
            offset = len(self.p)
            for p, w in zip(fitted, source.skin):
                self.vert(p, w)
            for face in source.faces:
                c = sum((fitted[i] for i in face), V()) / len(face)
                if area == "boots":
                    surface = "Seal" if c.z < self.s * 3.3 else "Leather"
                elif area == "chest":
                    # A fitted bib covers the whole front of the shirt.
                    # Retain the full surface for sampling and skin transfer,
                    # but omit the hidden knit from the rendered mesh. Its
                    # independent tucked waist would emerge above the lap.
                    bib = 22. if self.heavy else 17.
                    if self.role.startswith(("host_", "exchange_", "quay_", "shop_", "folio_")) and abs(c.x) < bib*self.s and c.y < self.org.y:
                        if c.z < self.org.z + (.50 if self.role.startswith("host_") else .64)*self.span:
                            continue
                    surface = "Drill"
                else:
                    surface = "Drill" if c.z > self.s * 27. else "Knit"
                    if self.civic:
                        surface = "Knit" if self.line in ("court", "carrier", "street") else "Web"
                    if self.line == "frontier":
                        surface = "Trouser"
                self.face((i + offset for i in face), surface)
            if area == "chest":
                self.shirt_faces = len(self.f)
            self.fabric[area] = Surface(fitted, source.faces, source.skin)

        if self.role.startswith(("host_", "exchange_", "quay_", "shop_", "folio_")):
            # Compact before adding any hand UVs. The surface samplers above
            # have their own original topology and retain the inside layer.
            keep = sorted({i for face in self.f for i in face})
            remap = {j:i for i,j in enumerate(keep)}
            self.p = [self.p[i] for i in keep]
            self.w = [self.w[i] for i in keep]
            self.f = [tuple(remap[i] for i in face) for face in self.f]


    def gloves(self):
        # The assembly contains the artist-authored finger weights and all 30
        # knuckles. Use that exact silhouette, seal the seam beneath the cuff.
        for sign, side in ((1, "l"), (-1, "r")):
            wrist = self.j["hand_" + side]
            elbow = self.j["lowerarm_" + side]
            axis = unit(wrist - elbow)
            u = unit(axis.cross(FRONT))
            v = axis.cross(u)
            s = self.s
            pick = {i for i, p in enumerate(self.body.points)
                    if p.x * sign > 25. * s and (p - wrist).dot(axis) >= -5. * s and (p - wrist).length < 25.*s}
            ids = {i: self.vert(self.body.points[i] + self.body.normals[i] * (.23*s), self.body.skin[i]) for i in sorted(pick)}
            if len(ids) < 300:
                raise ValueError(f"Incomplete {side} glove ({len(ids)})")
            for poly in self.body.faces:
                if all(i in ids for i in poly):
                    p = self.body.points[poly[0]] - wrist
                    mat = "Leather" if p.dot(axis) > .2*s else "Knit"
                    self.face([ids[i] for i in poly], mat)
            # The sleeve ends inside the cuff. Past it, it cut through the back of the hand.
            for i in range(self.cloth):
                d = self.p[i]-wrist
                along = d.dot(axis)
                if d.length < 14.*s and along > -4.2*s:
                    radial = d-axis*along
                    self.p[i] = wrist+axis*min(along, -2.*s)+radial*(1.-.30*ramp(along, -4.2*s, -1.5*s))
            cuff = self.fabric["chest"].skin(wrist - axis * 4.*s)
            self.drum(wrist - axis*2.4*s, axis, 6.7*s, 5.25*s, 4.72*s, "Seal", cuff, u)
            for t, radius, surface in ((-5., 5.58, "Web"), (-4., 5.6, "Web"), (-2., 5.47, "Accent"), (.20, 5.03, "Insert")):
                self.drum(wrist + axis*t*s, axis, .9*s, radius*s, (radius-.38)*s, surface, cuff, u, 24)
            if sign == 1:
                normal = unit(sign*X + Z - axis * (sign*X + Z).dot(axis))
                c = wrist - axis*4.2*s + normal*5.24*s
                self.plate(c, 7.5*s, 6.6*s, 1.5*s, "Insert", cuff, normal, axis, .8, 3)
                self.plate(c+normal*.82*s, 6.7*s, 5.75*s, .45*s, "Metal", cuff, normal, axis, .65)
                self.plate(c+normal*1.08*s, 5.95*s, 5.*s, .26*s, "Panel", cuff, normal, axis, .45)
                vert = normal.cross(axis)
                for k in range(5):
                    tick = c + normal*1.24*s + axis*(-2.+.78*k)*s + vert*(-1.66+.27*k)*s
                    self.plate(tick, .43*s, (.82+.54*k)*s, .08*s, "Signal" if k < 4 else "Second", cuff, normal, axis, .06, 1)

    def segment(self, ring, t0, t1, offset, mat, skin, thick=.45, u0=-pi, u1=pi, cols=40, rows=3, bias=None):
        """Turn a cut section of a fitted surface into a sealed, bevelled panel."""
        full = abs(u1-u0-tau) < .0001
        d = .12 if rows > 1 else .23
        grid = [0.] + [d/rows + (1-2*d/rows)*j/rows for j in range(rows+1)] + [1.]
        cuts = [i/cols for i in range(cols+1)]
        if not full:
            cuts = [0., .26/cols] + cuts[1:-1] + [1.-.26/cols, 1.]
        edge = min(.16, thick*.39)
        top, lower = [], []
        for j, v in enumerate(grid):
            line, inner = [], []
            for i, u in enumerate(cuts):
                theta = u0+(u1-u0)*u
                t = t0+(t1-t0)*v
                if bias:
                    t, theta = bias(t, theta, u, v)
                rim = (j == 0 or j == len(grid)-1 or (not full and (i == 0 or i==len(cuts)-1)))
                line.append(ring(t, theta, offset-(edge if rim else 0.)))
                if rim:
                    inner.append(ring(t, theta, offset-thick))
            top.append(line)
            if j == 0 or j == len(grid)-1:
                lower.append(inner)
        self.loft(top, skin, mat, closed=False)
        self.loft((lower[0], top[0]), skin, mat, closed=False)
        self.loft((top[-1], lower[1]), skin, mat, closed=False)
        if not full:
            for i in (0, -1):
                a = [line[i] for line in top]
                b = [ring(t0+(t1-t0)*v, u0 if i == 0 else u1, offset-thick) for v in grid]
                if bias:
                    b = [ring(*bias(t0+(t1-t0)*v, u0 if i==0 else u1, 0. if i==0 else 1., v), offset-thick)
                         for v in grid]
                self.loft((b, a) if i == -1 else (a, b), skin, mat, closed=False)

    def girth(self, center, d, floor):
        """Outermost cloth along d. Shirt and trousers overlap at the waist of a fuller figure.

        Start inside the hanging hands, which reach hip height in the bind pose.
        """
        far = 31.*self.s
        reach = floor
        for part in ("chest", "legs"):
            _, _, _, left = self.fabric[part].bvh.ray_cast(center+d*far, -d, far)
            if left is not None:
                reach = max(reach, far-left)
        return reach

    def thorax(self):
        s = self.s
        chest = self.fabric["chest"]
        pressure = self.line in ("pressure", "watch")
        wide = self.line == "watch"
        depth = .68*s + .32*self.width
        # Radius at each height and angle. Inside-out casting avoids picking
        # up a sleeve or the far side of a loose pocket under the arm.
        def contour(z, angle, offset):
            o = self.org.lerp(self.neck, z)
            d = X*sin(angle) - Y*cos(angle)
            zt = ramp(z, .72, 1.)
            w = (17.6+1.2*ramp(z,.39,.74) - 6.65*zt) * (.57*s+.43*self.width)
            deep = (15.65 if cos(angle)>0 else 12.)*depth*(1.-.45*zt)
            r = 1. / sqrt((d.x/w)**2 + (d.y/deep)**2)
            _, _, _, measured = chest.bvh.ray_cast(o, d, 30.*s)
            if self.heavy:
                # Follow the drape over the stomach, ease off beneath the arms.
                r = clamp(measured or r, r*.83, r*(1.12+.55*max(abs(cos(angle)),1.-ramp(z,.42,.62))))
                if z < .42:
                    r += (self.girth(o, d, r)-r)*(1.-ramp(z,.30,.42))
            elif measured and z > .105:
                r = clamp(measured, r*.83, r*1.06)
            return o + d*(r+offset*s)
        self.contour = contour
        def skin(v):
            # Keep the sleeve weights out of the underarm gussets.
            z = (v.z - self.org.z) / self.span
            if abs(v.x) > 10.*self.width and z < .90:
                k = .20+.68*ramp(z, .35, .80)
                return blend((chest.skin(v), 1.-k),
                             ({"spine_04": 1.}, k*ramp(z,.40,.675)), ({"spine_03": 1.}, k*(1.-ramp(z,.40,.675))))
            return chest.skin(v)
        self.torso_skin = skin
        # A flexible ribbed vest beneath the breastplate. Leave the sleeves
        # and underarms free. Fluted ribs compress with torso flexion.
        bottom = .23 if pressure else .245
        for i in range(4 if pressure else 3):
            t = bottom + .064*i
            self.segment(contour, t, t+.063, .89, "Knit" if i != 0 else "Web", skin, thick=1.05, cols=48)
            self.segment(contour, t+.006, t+.021, 1.20, "Insert" if pressure else "Web", skin, thick=.46, cols=48, rows=1)
        for side in (-1., 1.):
            a, b = sorted((.032*side, (1.10 if wide else .93)*side))
            def breast(t, angle, u, v):
                q = abs(angle)
                bottom = (.075 if wide else .045)*ramp(q,.34,.98)
                return (t + bottom*(1.-v) - .059*ramp(q,.64,1.1)*v, angle*(.93+.08*sin(v*pi)))
            shell = "Insert" if pressure else "Second"
            self.segment(contour, .442, .841, 1.36, shell, skin, thick=1.48, u0=a, u1=b, cols=15, rows=13, bias=breast)
            a, b = sorted((.055*side, .746*side))
            self.segment(contour, .648, .837, 1.96, "Shell" if pressure or self.line=="aid" else "Drill", skin,
                         thick=.94, u0=a, u1=b, cols=10, rows=7,
                         bias=lambda t,q,u,v: (t - .034*ramp(abs(q), .32,.68)*(1.-v), q))
            for q in (.276, .385, .494, .603):
                a, b = sorted(((q-.025)*side, (q+.025)*side))
                self.segment(contour, .513, .608, 1.57, "Seal", skin, thick=.62, u0=a, u1=b, cols=2, rows=2,
                             bias=lambda t,w,u,v: (t, w+.076*(v-.5)*side))
            # Continuous over-shoulder webbing with woven edge binding.
            a,b = sorted((.72*side,.96*side))
            def strap(t, q, u, v):
                return t, q*(.90+.14*v) + side*.035*sin(v*pi)
            self.segment(contour,.192,.893,2.07,"Web",skin,thick=1.66,u0=a,u1=b,cols=7,rows=23,bias=strap)
            for edge in (.746, .938):
                pts = [contour(*strap(.218 + i*.022, edge*side, .5, i/30), 2.17) for i in range(31)]
                self.duct(pts, .088*s, "Piping", skin, 5)
            center = contour(*strap(.565,.84*side,.5,.53),2.29)
            normal = unit(V((side*.62, -.79,.06)))
            along = unit(Z.cross(normal))
            for offset, w,h,d,mat in ((.00,5.05,6.4,1.03,"Seal"),(.52,4.62,5.74,.71,"Metal"),
                                      (.91,3.87,4.84,.36,"Insert"),(1.16,3.,2.74,.27,"Accent")):
                self.plate(center+normal*offset*s,w*s,h*s,d*s,mat,skin,normal,along,.48*s)
            for up in (-1., 1.):
                self.plate(center+normal*1.3*s+Z*(1.84*up*s),3.2*s,.23*s,.16*s,"Seal",skin,normal,along,.07)
            for i in range(3):
                self.plate(center+normal*1.39*s+Z*(i-1)*.56*s,1.77*s,.11*s,.15*s,"Seal",skin,normal,along,.06,1)
        # Central closure. A graphite zipper well and stepped tooth rail.
        self.segment(contour,.16,.858,1.98,"Seal",skin,thick=1.75,u0=-.059,u1=.059,cols=4,rows=16)
        for sign in (-1.,1.):
            line = [contour(.188+i*.021,sign*.048,2.12) for i in range(32)]
            self.duct(line,.112*s,"Metal" if pressure else "Piping",skin,6)
        if self.role == "flight_pilot":
            from flight_tailoring import closure
            closure(self,contour,skin)
        for i in range(0 if self.role == "flight_pilot" else 22):
            p = contour(.33+i*.022,0.,2.07)
            self.plate(p,.84*s,.19*s,.16*s,"Insert",skin,bevel=.05,corners=1)
        # Detachable insignia, a split orbital chevron on the left and a
        # small stack of service stripes or a medical cross on the right.
        for side in (-1.,1.):
            p = contour(.711 if self.role == 'flight_pilot' else .734, side*.368, 2.52)
            n = unit(V((side*.32, -.94, .29)))
            right = unit(Z.cross(n))
            v = n.cross(right)
            self.plate(p,7.25*s,4.2*s,.51*s,"Seal",skin,n,right,.61)
            self.plate(p+n*.29*s,6.82*s,3.78*s,.22*s,"Insert",skin,n,right,.48)
            if side == 1.:
                for i,slant in enumerate((1.,-1.)):
                    direction = unit(right + v*.61*slant)
                    self.plate(p+n*.48*s-right*1.07*s*slant+v*.34*s,3.1*s,.70*s,.16*s,"Accent",skin,n,direction,.11)
                    self.plate(p+n*.49*s-right*.68*s*slant-v*.68*s,1.55*s,.34*s,.16*s,"Label",skin,n,direction,.08)
            elif self.line == "aid":
                for width,height in ((2.83,.9),(.9,2.83)):
                    self.plate(p+n*.46*s,width*s,height*s,.21*s,"Signal",skin,n,right,.1)
            else:
                for k in range(3):
                    self.plate(p+n*.48*s-right*1.08*s+v*(.84-k*.82)*s,(3.7-.4*k)*s,.325*s,.18*s,
                               "Label" if k else "Accent",skin,n,right,.09)
                for k in range(3):
                    self.plate(p+n*.49*s+right*(1.26+.62*k)*s,.38*s,2.06*s,.22*s,"Signal" if k==0 else "Seal",
                               skin,n,right,.13)

    def mantle(self):
        """A continuous storm flap across the neckline and both clavicles.

        The base of the face mesh extends well over the top of the shoulders,
        particularly on broader characters. Drape the flap over both surfaces.
        """
        s, w, neck = self.s, self.width, self.neck
        front = self.line in ("pressure", "watch", "aid")
        head = Form.load(SHAPES / f"{form_name(self.role)}_Face.fbx")
        body = self.fabric["chest"]
        # Only the neck and clavicles. Exclude jaw, ears and the rest of the face.
        target = [f for f in head.faces if max(head.points[i].z for i in f) < neck.z + (5.5 if self.heavy and min(head.points[i].y for i in f) > neck.y else 1.2)*s]
        neck_mesh = BVHTree.FromPolygons(head.points, target)
        depth = (.52*w+.48*s)
        def radius(t, angle):
            outward = abs(sin(angle))
            width = (19.85+2.48*outward) * (.54*w+.46*s)
            back = (15.27 if cos(angle) > 0 else 14.) * depth
            dx = (width*(1.-t)+8.45*t*depth)*sin(angle)
            dy = -(back*(1.-t)+8.25*t*depth)*cos(angle)
            return V((dx, dy, 0.))
        def under(t, a):
            """Height of whatever the flap lies on, or nothing beyond its edge."""
            xy = neck + radius(t, a) + V((0.,0.,1.1*s))
            tops = [tree.ray_cast(xy + Z*(7.*s), -Z, 25.*s)[0] for tree in (body.bvh, neck_mesh)]
            return max((q.z for q in tops if q), default=None)
        # Every layer of the flap rides on one surface over a fuller figure:
        # the highest point nearby, smoothed. Sampled one by one they would
        # each find another fold and come up through the layer above.
        ROWS, COLS = 25, 72
        ease = None
        if self.heavy:
            ease = np.array([[(lambda q: neck.z-30.*s if q is None else q)(under(i/(ROWS-1), j*tau/COLS))
                              for j in range(COLS)] for i in range(ROWS)])
            def near(grid, op):
                rows = np.pad(grid, ((1,1),(0,0)), mode="edge")
                rows = op([rows[:-2], rows[1:-1], rows[2:]])
                return op([np.roll(rows,1,1), rows, np.roll(rows,-1,1)])
            ease = near(ease, lambda g: np.max(g,axis=0))
            for _ in range(3):
                ease = near(ease, lambda g: .25*g[0]+.5*g[1]+.25*g[2])
        def eased(t, a):
            y, x = clamp(t)*(ROWS-1), (a % tau)/tau*COLS
            i, j = min(int(y), ROWS-2), int(x) % COLS
            y, x, k = y-i, x-int(x), (j+1) % COLS
            return ((ease[i,j]*(1.-x)+ease[i,k]*x)*(1.-y) + (ease[i+1,j]*(1.-x)+ease[i+1,k]*x)*y)
        def cut(t, a, thick):
            xy = neck + radius(t, a)
            drape = (1.-t)**2.10 * (13.74 - 3.4*sin(a)**2)*s
            z = neck.z + 1.1*s - drape
            if ease is not None:
                z = max(z, float(eased(t, a))+(.9+1.8*ramp(-cos(a),.2,.8))*s)
            for tree in () if self.heavy else (body.bvh, neck_mesh):
                p, _, _, _ = tree.ray_cast(xy + Z * (5.*s), -Z, 23.*s)
                if p:
                    z = max(z, min(p.z+1.06*s, neck.z+1.25*s))
            if self.role == "flight_pilot":
                # A dropped bib laps the front closure. It needs enough
                # room for the shell, including the thickness of the rail.
                xy.y -= 1.23*s*ramp(cos(a),.69,.98)*ramp(t,.31,0.)
            xy.z = z + thick*s
            return xy
        def bind(p):
            sleeve = ramp(abs(p.x), 6.8*w, 16.*w)
            collar = .64+(.36*ramp(p.z,neck.z-7.*s,neck.z))
            clavicle = "clavicle_l" if p.x > 0 else "clavicle_r"
            return blend(({"spine_05":1.}, (1.-sleeve)*collar),
                         ({clavicle:1.}, sleeve*collar),
                         (body.skin(p),1.-collar))
        # The layers follow the shoulders of a fuller figure closely. Cut
        # with few rows, one would come up through the other between them.
        fine, gap = (3, .35) if self.heavy else (1, 0.)
        self.segment(cut, .023, 1., .0, "Knit", bind, thick=2.1, cols=72, rows=9*fine)
        self.segment(cut, .114, .645, .44+gap, "Second" if front else "Web", bind, thick=.9, cols=72, rows=6*fine)
        for side in (1.,-1.):
            a,b = sorted((side*.668, side*1.24))
            self.segment(cut, .015, .728, .86+gap, "Web", bind, thick=1.4, u0=a,u1=b,cols=9,rows=6*fine,
                         bias=lambda t,a,u,v:(t, a + side*(.41*v-.18)))
            for i in range(3):
                self.segment(cut,.31+.092*i,.354+.092*i,1.03+gap,"Accent" if i==0 else "Piping", bind,
                             thick=.5,u0=a+.09,u1=b-.09,cols=6,rows=1,
                             bias=lambda t,a,u,v:(t,a+side*(.56*t-.18)))
        self.segment(cut,.655,.829,.49+gap,"Insert" if front else "Web",bind,thick=1.1,cols=60,rows=2*fine)
        self.segment(cut,.73,.782,.68+gap,"Accent",bind,thick=.52,cols=60,rows=fine)
        # The latching ring occupies the small ledge above the deck of the yoke.
        pad = .5*(s+w)
        throat = BVHTree.FromPolygons(head.points, head.faces)
        around = [0.]*72
        if self.heavy:
            for i in range(72):
                d = V((sin(i*tau/72), -cos(i*tau/72), 0.))
                for h in (4.6, 5.6):
                    _, _, _, there = throat.ray_cast(neck+Z*h*s, d, 20.*s)
                    around[i] = max(around[i], (there or 0.)/pad + .85 - 8.7)
            for _ in range(6):
                around = [max(around[i], .25*around[i-1]+.5*around[i]+.25*around[(i+1)%72]) for i in range(72)]
        def lip(t, a, offset):
            at = (a % tau)/tau*72
            i, f = int(at) % 72, at-int(at)
            offset += around[i]*(1.-f) + around[(i+1)%72]*f
            # The ring stands on the flap, which climbs the neck behind.
            stand = 0. if ease is None else clamp(float(eased(.80,a))+.4*s-neck.z, 0., 2.2*s)
            return neck + V((sin(a)*(8.72+offset)*pad, -cos(a)*(8.68+offset)*pad, s*t - .42*max(0.,cos(a)) + stand))
        collar_skin = {"spine_05":.86,"neck_01":.14}
        self.segment(lip, .90, 3.23, .45, "Seal", collar_skin, thick=1.74, cols=48, rows=2)
        self.segment(lip, 1.06, 1.61, .92, "Metal", collar_skin, thick=.90, cols=48, rows=1)
        self.segment(lip, 1.69, 2.66, .63, "Web", collar_skin, thick=.6, cols=48, rows=1)
        # A softly rolled gasket overlaps the hard rim. A planar annulus
        # exactly at 3.23 z-fights with the end cap in the portrait camera.
        self.loft([[lip(height, i*tau/48, r) for i in range(48)] for height, r in
                   ((3.1, -.03), (3.39, -.22), (3.51, -.58), (3.62, -1.65),
                    (3.87, -2.35), (4.42, -3.41))], collar_skin, "Knit")
        for k, (height, bead_radius) in enumerate(((3.46,-.40),(3.62,-1.25),(3.83,-2.04))):
            pts = [lip(height, i*tau/72, bead_radius) for i in range(73)]
            self.duct(pts, .074*s, "Insert" if k == 0 else "Seal", collar_skin, 5, capped=False)
        for a in (0., -1.08, 1.08, pi):
            n = unit(V((sin(a), -cos(a), .24)))
            u = unit(Z.cross(n))
            p = lip(1.48,a,1.01)
            self.plate(p,3.93*s,2.3*s,.97*s,"Insert",collar_skin,n,u,.46)
            self.plate(p+n*.56*s,2.77*s,1.09*s,.45*s,"Accent",collar_skin,n,u,.34)
            for i in (-1., 1.):
                self.drum(p+n*.89*s+u*.81*i*s,n,.22*s,.26*s,.26*s,"Seal",collar_skin,u,8)
        if self.role == "flight_pilot":
            from flight_tailoring import yoke
            yoke(self,cut,bind,collar_skin)
            return
        # A protocol tag and an asymmetric shoulder link on the sternum.
        p = cut(.20,.08,.71)
        normal = unit(V((.03,-1.,.38)))
        across = unit(Z.cross(normal))
        up = normal.cross(across)
        self.plate(p,9.65*s,3.17*s,.57*s,"Insert",collar_skin,normal,across,.49)
        self.plate(p+normal*.38*s,8.88*s,2.62*s,.47*s,"Panel",collar_skin,normal,across,.29)
        for i in range(13):
            q = p+normal*.69*s+across*(-3.72+i*.435)*s
            self.plate(q,.21*s,(.44+.18*(i*5%7))*s,.12*s,"Piping",collar_skin,normal,across,.031,1)
        for i in range(2):
            self.drum(p+normal*.72*s+across*(2.43+i*1.04)*s, normal,.29*s,.3*s,.3*s,
                      "Signal" if i else "Accent", collar_skin,across,10)

    def waist(self):
        s, w = self.s, self.width
        at = self.org
        # Smooth belt outline spans the tuck of the jacket and the waistband.
        def band(t, a, padding):
            center = at.lerp(self.neck,t)
            rx = 18.52*(.60*s+.40*w) + padding*s
            ry = (15.02 if cos(a)>0 else 12.51)*(.58*s+.42*w) + padding*s
            d = V((rx*sin(a),-ry*cos(a),0.))
            if self.heavy:
                n = unit(d)
                d = n*self.girth(center, n, d.length-padding*s) + n*padding*s
            return center + d + Z*(.62*s*sin(a)**2)
        skin = {"pelvis":.36,"spine_01":.64}
        self.segment(band,.065,.203,.40,"Web",skin,thick=2.3,cols=60,rows=4)
        for t in (.076,.185):
            self.segment(band,t,t+.01,.59,"Insert",skin,thick=.43,cols=56,rows=1)
        for a in (-2.74,-2.31,-1.29,-.54,.54,1.18,2.3,2.75):
            self.segment(band,.056,.214,.78,"Leather",skin,thick=.69,u0=a-.077,u1=a+.077,cols=3,rows=4)
        buckle = band(.14,0.,.78)
        self.plate(buckle,11.*s,6.8*s,1.63*s,"Seal",skin,bevel=1.2)
        self.plate(buckle-Y*.82*s,10.3*s,6.2*s,1.04*s,"Metal",skin,bevel=1.)
        self.plate(buckle-Y*1.43*s,8.89*s,5.39*s,.32*s,"Insert",skin,bevel=.88)
        self.plate(buckle-Y*1.82*s,5.1*s,3.94*s,.76*s,"Seal",skin,bevel=.69)
        for i in range(-1,2):
            self.plate(buckle-Y*2.22*s+X*i*1.1*s,.51*s,2.3*s,.28*s,"Accent",skin,FRONT,unit(X+Z*.37),.09)
        for a in (1.60,1.99,-.97,-1.60,-2.05):
            n = V((sin(a), -cos(a), 0.))
            u = Z.cross(n)
            p = band(.118,a,1.78)
            shell = "Leather" if self.line in ("field","service") else "Web"
            self.plate(p,6.42*s,10.4*s,4.32*s,shell,skin,n,u,1.26)
            self.plate(p+n*2.*s+Z*2.36*s,6.19*s,4.82*s,1.38*s,"Second",skin,n,u,.79)
            self.plate(p+n*2.78*s+Z*.87*s,1.9*s,4.15*s,.62*s,"Seal",skin,n,u,.48)
            self.drum(p+n*3.16*s, n,.42*s,.59*s,.59*s,"Metal",skin,n.cross(Z),12)
            if a > 1.5:
                self.plate(p+n*2.19*s-Z*3.29*s,4.05*s,.62*s,.23*s,"Piping",skin,n,u,.16)

    def shoulder(self):
        s = self.s
        role = self.line
        for sign, side in ((1, "l"), (-1, "r")):
            root = self.j["upperarm_"+side]
            elbow = self.j["lowerarm_"+side]
            axis = unit(elbow-root)
            length = (elbow-root).length
            normal = unit(X*sign-axis*(X*sign).dot(axis))
            v = axis.cross(normal)
            # Local elliptical coordinates run along the sleeve, maintaining
            # a single continuous radius even when the arm is close to the ribs.
            def sleeve(t, a, extra):
                o = root.lerp(elbow,t)
                radius = (8.68 - 1.78*t)*s
                d = normal*cos(a)+v*sin(a)
                pt, _, _, dist = self.fabric["chest"].bvh.ray_cast(o,d,radius*1.52)
                if dist:
                    radius = clamp(dist,radius*.73,radius*1.31)
                return o + (radius+extra*s)*d
            upper = "upperarm_"+side
            warm = "Accent" if sign < 0 and role in ("pressure","service","quay") else "Shell"
            if role == "field":
                warm = "Second"
            def curve(t,a,u,vv):
                return t - .098*cos(a)*(1.-vv) + .025*abs(sin(a))*vv, a
            self.segment(sleeve,.026,.512,1.44,"Knit",upper,thick=2.21,u0=-1.60,u1=1.60,cols=21,rows=8,bias=curve)
            self.segment(sleeve,.022,.442,1.89,warm,upper,thick=.97,u0=-1.43,u1=1.43,cols=21,rows=8,bias=curve)
            self.segment(sleeve,.085,.293,2.29,"Web" if role == "field" else "Insert",upper,
                         thick=.62,u0=-.58,u1=.58,cols=9,rows=4,bias=curve)
            for i in range(3):
                self.segment(sleeve,.128+i*.044,.148+i*.044,2.5,"Label" if i < 2 else "Accent",upper,
                             thick=.48,u0=-.39,u1=.39,cols=6,rows=1,bias=lambda t,a,u,v:(t-.044*cos(a),a))
            # Double woven band beneath the badge.
            for t, material, thick in ((.517,"Web",.87),(.59,"Accent" if sign>0 else "Piping",.81)):
                self.segment(sleeve,t,t+.067,thick,material,upper,thick=1.31,cols=28,rows=2)
            p = sleeve(.587, -sign*1.08,1.21)
            out = unit(p - root.lerp(elbow,.587))
            right = unit(out.cross(axis))
            self.plate(p,6.*s,3.98*s,1.1*s,"Seal",upper,out,right,.66)
            self.plate(p+out*.64*s,5.31*s,2.29*s,.47*s,"Insert",upper,out,right,.44)
            for i in range(3):
                self.plate(p+out*.99*s+right*(i-1)*1.41*s,.73*s,1.55*s,.32*s,"Signal" if i==0 else "Metal",
                           upper,out,right,.13)

    def loadout(self):
        s = self.s
        slim = self.line in ("field", "quay")
        service = self.line in ("service", "aid")
        back = self.org.lerp(self.neck,.65)
        gauge = .54*s+.46*self.width
        # The spine unit sits high enough for the wearer's belt to flex.
        # The flatter version is worn under the pilot seat's upper padding.
        base = back + Y*(13.64*gauge)
        rig = {"spine_04": .73,"spine_05": .27}
        length = (21.4 if slim else 28.)*s
        width = (19.4 if slim else 25.)*gauge
        depth = (3.1 if slim else 6.2 if service else 4.3)*s
        c = base + Y * depth * .27
        self.plate(c, width+2.8*s, length+2.*s, depth+1.5*s, "Web" if slim else "Seal",rig,Y,X,3.72,4)
        self.plate(c+Y*.93*s,width,length,depth+1.4*s,"Second" if slim else "Insert",rig,Y,X,3.34,4)
        panel = c+Y*(depth*.50+1.75*s)
        self.plate(panel,width*.62,length*.93,1.8*s,"Drill" if slim else "Shell",rig,Y,X,2.6,3)
        # Two reinforced cross bindings hug a central heat exchanger.
        for sign in (-1.,1.):
            p = panel+X*(sign*width*.36)
            self.plate(p, 3.58*s, length*.94, 2.8*s,"Seal",rig,Y,X,1.74,3)
            self.plate(p+Y*1.29*s, 2.83*s, length*.86,1.25*s,"Web",rig,Y,X,.99)
            for k in (-1.,1.):
                latch = p+Z*(k*length*.34)+Y*1.84*s
                self.plate(latch,3.84*s,3.88*s,1.47*s,"Metal",rig,Y,X,.55)
                self.plate(latch+Y*.83*s,3.15*s,2.93*s,.69*s,"Insert",rig,Y,X,.44)
                self.plate(latch+Y*1.28*s,2.12*s,1.22*s,.34*s,"Accent",rig,Y,X,.32)
            if slim:
                continue
            pod = c+X*(sign*width*.517)+Y*1.69*s
            self.drum(pod,Z,length*.695,3.34*s,3.51*s,"Insert",rig,X,20)
            for k in (-1.,1.):
                self.drum(pod+Z*k*length*.252,Z,2.29*s,3.66*s,3.85*s,"Seal",rig,X,16)
                self.drum(pod+Z*k*length*.323,Z,.91*s,3.41*s,3.61*s,"Accent",rig,X,16)
            self.plate(pod+Y*3.37*s,3.61*s,length*.40,1.05*s,"Shell",rig,Y,X,1.)
            self.plate(pod+Y*3.78*s,1.53*s,length*.31,.67*s,"Seal",rig,Y,X,.63)
            for k in range(4):
                self.plate(pod+Y*4.18*s+Z*(-2.54+k*1.61)*s,.88*s,1.03*s,.21*s,
                           "Signal" if k!=3 or sign>0 else "Panel",rig,Y,X,.2)
        for i in range(6):
            p = panel + Y*1.03*s + Z*(.046*i-.333)*length
            self.plate(p,width*.405,length*.040,.97*s,"Seal",rig,Y,X,.37)
            self.plate(p+Y*.56*s+Z*.29*s,width*.353,.38*s,.42*s,"Metal",rig,Y,X,.17)
        display = panel+Y*.87*s+Z*.089*length
        self.plate(display, width*.52, length*.21,1.07*s,"Insert",rig,Y,X,.99)
        self.plate(display+Y*.63*s,width*.44,length*.145,.49*s,"Panel",rig,Y,X,.52)
        for i in range(9):
            self.plate(display+Y*.92*s+X*((i-4)*width*.041),width*.021,length*(.06+(i%4)*.012),.23*s,
                       "Signal" if i<7 else "Second",rig,Y,X,.07,1)
        # Fleet glyph, repeated so it reads at third-person camera distance.
        glyph = panel+Y*1.21*s+Z*.324*length
        if self.line == "aid":
            for a,b in ((6.,2.),(2.,6.)):
                self.plate(glyph,a*s,b*s,.62*s,"Signal",rig,Y,X,.29)
        else:
            for k in (-1., 1.):
                self.plate(glyph+X*width*.085*k,width*.226,length*.053,.75*s,"Accent",rig,Y,unit(X-Z*k*.56),.31)
                self.plate(glyph+X*width*.056*k-Z*.069*length,width*.132,length*.031,.52*s,"Insert",rig,Y,unit(X-Z*k*.56),.24)
        if not slim:
            # Cast sockets and flexible conduits. No rigid links across joints.
            for sign in (-1.,1.):
                p = c+X*(sign*width*.517)+Y*1.69*s+Z*length*.352
                self.drum(p, Z, 2.51*s, 2.35*s,2.35*s, "Metal",rig,n=16)
                self.drum(p+Z*1.55*s,Z,1.19*s,1.92*s,1.92*s,"Seal",rig,n=16)
                path = [p + Z*1.67*s, p+Z*4.3*s, p+Z*5.37*s-Y*1.06*s,
                        p+Z*5.72*s-Y*3.12*s, p+Z*5.5*s-Y*6.86*s, p+Z*4.3*s-Y*10.34*s]
                self.duct(path,.88*s,"Seal",rig,12)
                for t in (.07,.36,.66,.94):
                    self.drum(path[3].lerp(path[4],t),Y,.31*s,.94*s,.94*s,"Metal",rig,n=12)

    def harness(self):
        """The back of the deck suit: braces from yoke to belt and a slim spine plate.

        Everything lies within 3.5 cm of the cloth, so that a wearer can sit
        back in a flight seat or lie in a berth without it entering the padding.
        """
        s = self.s
        skin = self.torso_skin
        for side in (-1.,1.):
            a,b = sorted((side*(pi-.60),side*(pi-.38)))
            def brace(t, q, u, v):
                return t, q + side*(.17*(1.-v) - .03)
            self.segment(self.contour,.185,.775,1.98,"Web",skin,thick=1.2,u0=a,u1=b,cols=5,rows=20,bias=brace)
            for edge in (.12,.88):
                pts = [self.contour(*brace(.20+i*.0195, a+(b-a)*edge, .5, i/29), 2.08) for i in range(30)]
                self.duct(pts,.085*s,"Piping",skin,5)
            for v, w, h in ((.18,3.9,2.5),(.82,3.9,2.1)):
                p = self.contour(*brace(.185+.59*v,(a+b)/2,.5,v),2.15)
                n = unit(p-self.contour(*brace(.185+.59*v,(a+b)/2,.5,v),0.))
                across = unit(Z.cross(n))
                self.plate(p,w*s,h*s,.9*s,"Metal",skin,n,across,.42)
                self.plate(p+n*.42*s,(w-.9)*s,(h-.8)*s,.4*s,"Insert",skin,n,across,.3)
        def spine(z, lift):
            p = self.contour(z,pi,0.)
            n = unit(p-self.contour(z,pi,-1.))
            return p+n*lift*s, n
        for z, w, h, mat in ((.618,11.2,6.9,"Shell"),(.476,8.9,4.7,"Second"),(.366,7.9,4.1,"Second")):
            p, n = spine(z,1.35)
            across = unit(Z.cross(n))
            up = n.cross(across)
            self.plate(p,(w+1.1)*s,(h+1.)*s,1.5*s,"Seal",skin,n,across,1.1,3)
            self.plate(p+n*.62*s,w*s,h*s,.95*s,mat,skin,n,across,.95,3)
            if mat == "Shell":
                self.plate(p+n*1.05*s,8.9*s,4.7*s,.4*s,"Insert",skin,n,across,.6)
                for k in (-1.,1.):
                    for drop, long, key in ((.55,3.7,"Accent"),(-.75,2.5,"Label")):
                        # Swept wings, open at the middle like the ship's own mark.
                        self.plate(p+n*1.32*s+across*(k*(.42*long))*s+up*(drop)*s,long*s,.62*s,.2*s,key,skin,
                                   n,unit(across+up*.52*k),.12)
            else:
                for k in range(3):
                    self.plate(p+n*1.1*s+up*(k-1)*1.05*s,(w-3.6)*s,.34*s,.2*s,"Insert",skin,n,across,.12,1)
                self.plate(p+n*1.1*s+across*(w*.5-1.1)*s,.5*s,1.6*s,.24*s,"Signal" if z > .4 else "Accent",skin,n,across,.14,1)

    def legs(self):
        s = self.s
        technical = self.line in ("pressure", "watch","service")
        stride = self.fabric["legs"]
        for sign, side in ((1, "l"), (-1, "r")):
            thigh = self.j["thigh_"+side]
            knee = self.j["calf_"+side]
            ankle = self.j["foot_"+side]
            n = unit(ankle-knee)
            along = unit(Z.cross(FRONT))
            foot_axis = self.j["ball_"+side]-ankle
            front = unit(V((foot_axis.x,foot_axis.y,0.)))
            # Work from foot to knee so the surface winding faces outwards.
            def shin(t,a,extra):
                center = ankle.lerp(knee,t)
                direction = unit(front*cos(a)+unit((-n).cross(front))*sin(a))
                radius = (6.04+1.19*sin(t*pi))*s
                _, _, _, hit = stride.bvh.ray_cast(center,direction,1.38*radius)
                if hit and self.role == 'flight_pilot':
                    radius += ramp(t,.217,.356)*(clamp(hit,.915*radius,1.135*radius)-radius)
                elif hit and t>.25:
                    radius = clamp(hit,.84*radius,1.31*radius)
                return center+direction*(radius+s*extra)
            bone = "calf_"+side
            self.segment(shin,.07,.432,.89,"Leather",bone,thick=1.33,cols=30,rows=8)
            for i in range(3):
                self.segment(shin,.117+.091*i,.183+.091*i,1.02,"Knit",bone,thick=.63,cols=26,rows=2)
            self.segment(shin,.338,.445,1.42,"Insert",bone,thick=1.,cols=32,rows=3)
            self.segment(shin,.365,.398,1.64,"Piping",bone,thick=.48,cols=30,rows=1)
            if self.role=="flight_pilot":
                from flight_tailoring import gaiter
                gaiter(self,shin,bone,side)
            self.segment(shin,.081,.39,1.67,"Insert" if not technical else "Second",bone,thick=1.2,u0=-.71,u1=.71,cols=9,rows=6)
            for a in (-.43, .43):
                self.segment(shin,.127,.337,1.88,"Seal",bone,thick=.59,u0=a-.081,u1=a+.081,cols=3,rows=3)
            for i in (0,1):
                p = shin(.184+.102*i,sign*1.32,1.16)
                outward = unit(p-ankle.lerp(knee,.184+.102*i))
                self.plate(p,5.1*s,1.95*s,1.34*s,"Metal",bone,outward,Z.cross(outward),.61)
                if self.role == "flight_pilot":
                    from flight_tailoring import clasp
                    clasp(self, p, outward, bone, sign)
                self.plate(p+outward*.73*s,3.91*s,1.04*s,.38*s,"Seal",bone,outward,Z.cross(outward),.37)
            t = knee.lerp(ankle,.042)
            # A strap above and below the knee avoids squeezing the kneecap.
            self.segment(shin,.72,.817,1.01,"Web",bone,thick=1.13,cols=28,rows=3)
            center = t + front*7.32*s
            across = unit(Z.cross(front))
            # Overlapping impact plates. The knee pad bends with the shin.
            def pad(point, span, rise, d, mat, bevel):
                self.plate(point, span*s,rise*s,d*s,mat,bone,front,across,bevel*s,4)
            pad(center,14.25,16.07,4.02,"Knit",4.8)
            pad(center+front*1.05*s,13.16,15.28,2.89,"Insert" if technical else "Web",4.28)
            if self.role=="flight_pilot":
                from flight_tailoring import kneecap
                kneecap(self,center,front,across,bone,sign)
            else:
                pad(center+front*2.51*s+Z*1.26*s,11.55,10.44,2.23,"Shell" if technical else "Second",3.4)
            for d in (-1.,1.):
                self.drum(center+across*5.49*d*s+front*2.37*s,front,.73*s,.55*s,.55*s,"Metal",bone,n=12)
            if technical and self.role != "flight_pilot":
                for i in range(3):
                    p = center + Z*(2.56-i*1.64)*s+front*3.67*s
                    self.plate(p,(6.78-.75*i)*s,.67*s,.27*s,"Insert",bone,front,across,.25)
                pad(center-Z*5.05*s+front*2.65*s,7.87,1.86,1.08,"Accent",.63)
            # Gusseted outer thigh pocket with two catches, a stitched flap
            # and an asymmetric emergency pull. Leave the front hip crease clear.
            hub = knee.lerp(thigh,.575)
            outward = unit(V((sign*.785,-.622,.05)))
            right = unit(Z.cross(outward))
            _, _, _, gap = stride.bvh.ray_cast(hub,outward,16.*s)
            base = hub+outward*((gap if gap else 9.5*s)+1.48*s)
            base.z += 1.06*s*sign
            base -= outward*.67*s
            upper = "thigh_"+side
            if sign == 1. or technical:
                self.plate(base,13.66*s,15.8*s,4.7*s,"Knit",upper,outward,right,2.6,3)
                self.plate(base+outward*1.45*s,12.87*s,15.4*s,3.74*s,"Second",upper,outward,right,2.,3)
                self.plate(base+outward*3.44*s+Z*4.21*s,13.38*s,6.85*s,1.12*s,"Drill",upper,outward,right,1.31)
                for i in (-1.,1.):
                    p = base+right*i*3.57*s+outward*3.97*s
                    self.plate(p,2.34*s,11.85*s,1.16*s,"Web",upper,outward,right,.55)
                    self.plate(p+outward*.68*s,3.17*s,3.54*s,.82*s,"Metal",upper,outward,right,.43)
                    self.plate(p+outward*1.16*s,2.58*s,2.07*s,.48*s,"Insert",upper,outward,right,.34)
                    self.plate(p+outward*1.51*s,1.85*s,.86*s,.39*s,"Accent",upper,outward,right,.17)
            else:
                self.plate(base,7.52*s,15.2*s,2.17*s,"Web",upper,outward,right,1.6)
                self.plate(base+outward*1.22*s,5.31*s,11.39*s,1.55*s,"Insert",upper,outward,right,1.)
                self.plate(base+outward*2.18*s,2.28*s,10.54*s,1.17*s,"Accent",upper,outward,right,.72)

    def build(self):
        self.sew()
        from cloth_layers import spread
        print(f"[Atelier] {self.role}: {spread(self)} points lifted off another layer", flush=True)
        return self

    def sew(self):
        self.base()
        self.cloth = len(self.p)
        self.cloth_faces = len(self.f)
        if self.civic:
            from citizen_tailoring import sew
            sew(self, Form.load(SHAPES / f"{form_name(self.role)}_Face.fbx"))
            if self.line != "frontier":
                self.match_seams()
            self.lose_waist()
            if self.role.startswith(("rigger_", "drifter_", "broker_", "aid_", "tabard_")):
                self.lose_lining()      # (the other old coats have open seams with the shirt behind them)
            elif "female" in self.role and self.role.startswith(("transit_", "caravan_", "packet_", "folio_", "quay_", "shop_", "host_", "exchange_")):
                self.lose_lining(sink=True)
            return self
        self.thorax()
        self.mantle()
        first = len(self.f)
        if self.line == "deck":
            self.harness()
        else:
            self.loadout()
        # The back unit has a slot of its own: it stays on the chair while someone sits.
        # (A deck harness is worn, sitting or standing, so it is part of the suit.)
        self.pack = range(0) if self.line == "deck" else range(first, len(self.f))
        self.legs()
        self.waist()
        self.shoulder()
        self.gloves()
        if self.role == "flight_pilot":
            from flight_tailoring import finish
            finish(self)
        return self

    def match_seams(self):
        """Dye long seams like the cloth they are sewn into. Pale and dark piping on every edge looked drawn, not made."""
        solid = [i for i in range(len(self.f)) if i not in self.thread]
        tree = BVHTree.FromPolygons(self.p, [self.f[i] for i in solid])
        for run in self.seams:
            for i in run:
                near = tree.find_nearest(sum((self.p[k] for k in self.f[i]), V())/len(self.f[i]))[2]
                if near is not None:
                    self.mat[i] = self.mat[solid[near]]

    def lose_lining(self, sink=False):
        """Leave out the shirt where a coat or vest lies over it.

        The two are skinned alike but not identically, and folds move them by more
        than the gap between them: in a crouch the shirt came through the back of the
        coat, and with the hips to one side the top of the trousers came through its front. A margin stays at every opening, so nobody can look into an empty coat.
        """
        reach, margin = 4.5*self.s, 2.6*self.s
        tree = BVHTree.FromPolygons(self.p, self.f)
        waist = [i for i in range(self.shirt_faces, self.cloth_faces) if self.mat[i] == SWATCH_INDEX["Trouser"]
                 and min(self.p[v].z for v in self.f[i]) > self.org.z]
        shirt = [*range(self.shirt_faces), *waist]
        normal, around = {}, {}
        for i in shirt:
            face = self.f[i]
            n = (self.p[face[1]]-self.p[face[0]]).cross(self.p[face[2]]-self.p[face[0]])
            for a, b in zip(face, face[1:]+face[:1]):
                normal[a] = normal.get(a, V())+n
                around.setdefault(a, set()).add(b)
                around.setdefault(b, set()).add(a)
        open_at, through = {}, set()
        for i, n in normal.items():
            n = unit(n)
            at, under = self.p[i]+n*.05*self.s, False
            left = reach
            # A crease of the shirt may even stand out through the coat. It is covered all the same.
            hit, m, k, d = tree.ray_cast(self.p[i]-n*.02*self.s, -n, 2.*self.s)
            # (Not at an armhole, where the sleeve comes out over its edge.)
            if hit is not None and k >= self.cloth_faces and k not in self.hands and k not in self.thread and m.dot(n) > .5 \
                    and sum(f for b, f in self.w[i].items() if b.startswith("upperarm")) < .02:
                under, left = True, 0.
                through.add(i)
            while left > 0.:
                hit, _, k, d = tree.ray_cast(at, n, left)
                if hit is None:
                    break
                if k >= self.cloth_faces and k not in self.hands:
                    # (An arm that hangs beside the body covers nothing once it is raised.)
                    cover = Counter()
                    for j in self.f[k]:
                        for bone, weight in self.w[j].items():
                            cover[bone] += weight/len(self.f[k])
                    # Over the shoulders and round the waist the two follow different bones of the same trunk, and
                    # that is just where the shirt comes through: there it is enough that neither is on an arm.
                    limb = ("upperarm", "lowerarm", "hand", "thigh", "calf")
                    loose = max(sum(f for b, f in w.items() if b.startswith(limb)) for w in (self.w[i], cover))
                    under = loose < .45 or sum(min(f, cover[b]) for b, f in self.w[i].items()) > .5
                    break
                at, left = hit+n*.05*self.s, left-d-.05*self.s
            if not under:
                # (An armhole opens wide when the arm goes forward, so more of the shirt stays behind its edge.)
                sleeve = sum(f for b, f in self.w[i].items() if b.startswith("upperarm")) > .04
                open_at[i] = -5.5*self.s if sleeve else 0.
        # A single bare point in the middle of a back is a crease that fooled the rays, not an opening.
        seen = set()
        for i in list(open_at):
            if i in seen:
                continue
            patch, stack = [], [i]
            seen.add(i)
            while stack:
                k = stack.pop()
                patch.append(k)
                for j in around[k]:
                    if j in open_at and j not in seen:
                        seen.add(j)
                        stack.append(j)
            if len(patch) < 90:
                for k in patch:
                    del open_at[k]
        bare = set(open_at)
        # How far each covered point is from the nearest bare one, along the cloth.
        queue = [(d, i) for i, d in open_at.items()]
        heapify(queue)
        while queue:
            d, i = heappop(queue)
            if d > open_at[i] or d > margin:
                continue
            for j in around[i]:
                e = d+(self.p[i]-self.p[j]).length
                if e < open_at.get(j, 1.e9):
                    open_at[j] = e
                    heappush(queue, (e, j))
        gone = {i for i in shirt if all(open_at.get(j, 1.e9) > (.8*self.s if j in through else margin) for j in self.f[i])}
        # What the arm carries stays, or a raised arm opens a black hole in the armhole. So does the rim at the neck: a vest
        # ends below it, and bare skin showed in the gap.
        def stays(i):
            if max(sum(f for b, f in self.w[v].items() if b.startswith("upperarm")) for v in self.f[i]) > .12:
                return True
            # (And the flank to a hand below the armhole: under a lifted arm one saw the cut edge and black behind it.)
            arm = self.j["upperarm_l"]
            if all(abs(self.p[v].x) > .62*abs(arm.x) and arm.z-25.*self.s < self.p[v].z < arm.z for v in self.f[i]):
                return True
            return max(self.p[v].z for v in self.f[i]) > self.neck.z-3.4*self.s and max(abs(self.p[v].x) for v in self.f[i]) < 11.*self.s
        gone = {i for i in gone if not stays(i)}
        # What is left behind an armhole goes with the arm when it reaches forward and then lay as a scrap on the back of the
        # coat. Under the coat it can lie deeper; the depth grows over three points from the edge.
        ring, deep = set(bare), {}
        for step in (.35, .7, 1.):
            ring = {j for i in ring for j in around[i] if j not in bare and j not in deep}
            deep.update((i, step) for i in ring)
        if sink:
            for i, n in normal.items():
                arm = sum(f for b, f in self.w[i].items() if b.startswith("upperarm"))
                if i not in bare and self.p[i].y > self.org.y:
                    self.p[i] = self.p[i]-unit(n)*1.5*self.s*deep.get(i, 1.)*max(0., 1.-max(0., arm-.08)/.26)
        self.leave_out(gone)
        self.follow()
        print(f"[Atelier] {self.role}: {len(gone)} of {len(shirt)} shirt and trouser faces lie under a coat", flush=True)

    def follow(self):
        """What is left of the shirt beside and under a vest goes with the vest. In a deep bend its rim at the neck stood out over it."""
        if "nofollow" in os.environ.get("WEAR", ""):
            return
        from citizen_tailoring import smooth
        s = self.s
        over = [i for i in range(self.cloth_faces, len(self.f)) if i not in self.hands and i not in self.thread
                and max(sum(f for b, f in self.w[v].items() if b.startswith(("lowerarm", "hand"))) for v in self.f[i]) < .1]
        tree = BVHTree.FromPolygons(self.p, [self.f[i] for i in over])
        for v in {v for f in self.f[:self.shirt_faces] for v in f}:
            arm = sum(f for b, f in self.w[v].items() if b.startswith(("upperarm", "lowerarm", "hand")))
            hit, _, k, d = tree.find_nearest(self.p[v], 4.5*s) if arm < .45 else (None,)*4
            if hit is None:
                continue
            part = (1.-smooth(d/s, 2.2, 4.5))*(1.-smooth(arm, .15, .45))
            face, mixed = self.f[over[k]], {b: f*(1.-part) for b, f in self.w[v].items()}
            for j in face:
                for b, f in self.w[j].items():
                    mixed[b] = mixed.get(b, 0.)+part*f/len(face)
            self.w[v] = mixed

    def showing(self, arm):
        """cm2 of the shirt outside the vest that covers it at rest, in the pose of this moment."""
        move = {b.name: arm.matrix_world @ b.matrix @ b.bone.matrix_local.inverted() @ arm.matrix_world.inverted() for b in arm.pose.bones}
        now = [sum((f*(move[b] @ p) for b, f in w.items()), V()) for p, w in zip(self.p, self.w)]
        over = [f for i, f in enumerate(self.f) if i >= self.cloth_faces and i not in self.hands and i not in self.thread]
        rest, bent = BVHTree.FromPolygons(self.p, over), BVHTree.FromPolygons(now, over)
        area = 0.
        for f in self.f[:self.shirt_faces]:
            if max(sum(k for b, k in self.w[v].items() if b.startswith("upperarm")) for v in f) > .12:
                continue
            def side(p):
                n = (p[f[1]]-p[f[0]]).cross(p[f[2]]-p[f[0]])
                return sum((p[v] for v in f), V())/len(f), unit(n), .5*n.length
            c, n, _ = side(self.p)
            if rest.ray_cast(c+n*.02, n, 5.*self.s)[0] is None:
                continue
            c, n, a = side(now)
            if bent.ray_cast(c+n*.02, n, 6.*self.s)[0] is None:
                area += a*(len(f)-2)
        return area

    def lose_waist(self):
        """A high waistband is laid over the garment's own. The top of the old one stood out above it in shreds."""
        if self.waist_top is not None:
            self.leave_out({i for i in range(self.shirt_faces, self.cloth_faces)
                            if self.mat[i] == SWATCH_INDEX["Trouser"] and min(self.p[v].z for v in self.f[i]) > self.waist_top})

    def leave_out(self, gone):
        if not gone:
            return
        faces = [i for i in range(len(self.f)) if i not in gone]
        at = {j: i for i, j in enumerate(faces)}
        verts = sorted({v for i in faces for v in self.f[i]})
        to = {j: i for i, j in enumerate(verts)}
        self.cloth = sum(v < self.cloth for v in verts)
        self.cloth_faces -= sum(i < self.cloth_faces for i in gone)
        self.shirt_faces -= sum(i < self.shirt_faces for i in gone)
        self.p, self.w = [self.p[i] for i in verts], [self.w[i] for i in verts]
        self.f = [tuple(to[v] for v in self.f[i]) for i in faces]
        self.mat, self.smooth = [self.mat[i] for i in faces], [self.smooth[i] for i in faces]
        self.hands = {at[i]: uv for i, uv in self.hands.items()}
        self.thread = {at[i] for i in self.thread if i in at}
        if hasattr(self, "fine"):
            self.fine = {at[i] for i in self.fine if i in at}

    def cavities(self, mesh):
        """Short-range, cosine-weighted self occlusion in the neutral pose.

        Restrict to centimetre scales to avoid baking bent knees, arms near
        hips, or a pack casting light onto clothing that will move separately.
        For the same reason a neighbour only counts as far as it is skinned to
        the same bones: the shadow under a shoulder plate must not be left
        behind on the back of the jacket when the arm comes up.
        """
        distance = 4.5*self.s
        # Threads and piping are finer than the cloth's own vertices: their shadow came out as a row of smudges along
        # every seam. They cast none.
        solid = [i for i in range(len(self.f)) if i not in self.thread]
        tree = BVHTree.FromPolygons(self.p, [self.f[i] for i in solid])
        samples = 20
        carried = []
        for face in (self.f[i] for i in solid):
            shared = Counter()
            for i in face:
                for bone, weight in self.w[i].items():
                    shared[bone] += weight/len(face)
            carried.append(shared)
        disc = []
        for i in range(samples):
            u = (i + .5) / samples
            phase = i*2.3999632297
            disc.append((cos(phase)*sqrt(u), sin(phase)*sqrt(u), sqrt(1.-u)))
        result = []
        for vert in mesh.vertices:
            normal = vert.normal
            if normal.length < .01:
                result.append(0.)
                continue
            tangent = unit(normal.cross(Z if abs(normal.z) < .9 else X))
            side = normal.cross(tangent)
            point = vert.co + normal*(.052 * self.s)
            total = 0.
            for u, v, w in disc:
                _, _, hit, d = tree.ray_cast(point, tangent*u + side*v + normal*w, distance)
                if d is not None:
                    with_it = sum(min(f, carried[hit][b]) for b, f in self.w[vert.index].items())
                    total += (1.-d / distance)**1.5 * with_it
            result.append(min(total/samples, 1.))
        # Two passes along the weave take out the steps from thread to thread.
        # Hard parts do not share vertices with it and keep their crisp lines.
        around = [[] for _ in result]
        for edge in mesh.edges:
            a, b = edge.vertices
            around[a].append(b)
            around[b].append(a)
        cloth = range(self.cloth)
        for _ in range(2):
            last = list(result)
            for i in cloth:
                if around[i]:
                    result[i] = .5*last[i] + .5*sum(last[k] for k in around[i])/len(around[i])
        print(f"[Atelier] {self.role} cavity median/max {np.median(result):.3f}/{max(result):.3f}", flush=True)
        return result

    def edge_rub(self, mesh):
        """Convex vertices burnish first. Store the result within each UV1 strip."""
        total, count = np.zeros((2, len(self.p)))
        for edge in mesh.edges:
            a, b = edge.vertices
            u, v = mesh.vertices[a], mesh.vertices[b]
            sep = u.co - v.co
            if sep.length < .0001:
                continue
            sep.normalize()
            d = max(0., (u.normal - v.normal).dot(sep))
            for i in (a,b):
                total[i] += d*d
                count[i] += 1.
        return np.minimum(1., 1.87*np.sqrt(total/np.maximum(1.,count)))

    def mesh(self, arm, preview):
        name = "SKM_Orbital_" + self.role
        data = bpy.data.meshes.new(name)
        data.from_pydata(self.p, [], self.f)
        if data.validate(verbose=True):
            raise RuntimeError("Invalid faces")
        data.update()
        obj = bpy.data.objects.new(name, data)
        bpy.context.collection.objects.link(obj)
        if preview:
            for name, (c, rough, metal, weave, light) in palette(self.role).items():
                data.materials.append(material(name, linear(c), rough, metal, light))
        else:
            data.materials.append(bpy.data.materials.new("OrbitalFabric"))
        if self.hands:
            index = len(data.materials)
            skin = material("CivilianHands", (.35,.31,.28), .65) if preview else bpy.data.materials.new("CivilianHands")
            data.materials.append(skin)
        pack = len(data.materials)
        if self.pack and not preview:
            data.materials.append(bpy.data.materials.new("OrbitalPack"))
        cavities = None if preview else self.cavities(data)
        burnish = None if preview else self.edge_rub(data)
        layer = data.uv_layers.new(name="Grain")
        trim = data.uv_layers.new(name="Surface")
        flight = local_wear(self.role)
        if flight:
            data.uv_layers.new(name="Fatigue")
            from flight_tailoring import fatigue_map
            wear = [fatigue_map(self, v) for v in self.p]
            fatigue = data.uv_layers[2]
            trim = data.uv_layers[1]
        layer = data.uv_layers[0]
        for poly, slot, smooth in zip(data.polygons, self.mat, self.smooth):
            poly.use_smooth = smooth
            if poly.index in self.hands:
                poly.material_index = index
                for i, uv in zip(poly.loop_indices, self.hands[poly.index]):
                    layer.data[i].uv = uv
                continue
            poly.material_index = slot if preview else pack if poly.index in self.pack else 0
            # Planar projection at a consistent physical scale. The shader
            # filters the weave using screen derivatives to avoid moire.
            n = poly.normal
            axis = max(range(3), key=lambda j: abs(n[j]))
            horiz, vert = ((1, 2), (0, 2), (0, 1))[axis]
            for i in poly.loop_indices:
                p = self.p[data.loops[i].vertex_index]
                layer.data[i].uv = (p[horiz]/18., p[vert]/18.)
                if flight:
                    fatigue.data[i].uv = wear[data.loops[i].vertex_index]
                # Encode distance from centre so DirectX V flips are harmless.
                occlusion = cavities[data.loops[i].vertex_index] if cavities is not None else 0.
                edge = burnish[data.loops[i].vertex_index] if burnish is not None else 0.
                # [id + .50, id + .86] leaves room for half precision UVs
                # at either edge. Old .50 keys have no additional scuffing.
                trim.data[i].uv = ((slot + .5 + .36*edge) / 16., .5 + .5*occlusion)
        if arm is not None:
            used = {k for weights in self.w for k in weights}
            groups = {name: obj.vertex_groups.new(name=name) for name in sorted(used)}
            for i, weights in enumerate(self.w):
                for bone, weight in weights.items():
                    groups[bone].add([i], weight, "REPLACE")
            obj.parent = arm
            obj.modifiers.new("Skin", "ARMATURE").object = arm
            if len(arm.data.bones) != 341 or len(used) < 74 or not {"hand_l","hand_r","pelvis"}.issubset(used):
                raise ValueError(f"Unexpected rig with {len(arm.data.bones)} bones and {len(used)} deformers")
        return obj


def material(name, rgb, rough=.50, metal=0., light=0.):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*rgb, 1.)
    mat.use_nodes = True
    node = mat.node_tree.nodes.get("Principled BSDF")
    node.inputs["Base Color"].default_value = (*rgb, 1.)
    node.inputs["Roughness"].default_value = rough
    node.inputs["Metallic"].default_value = metal
    if light > 0.:
        node.inputs["Emission Color"].default_value = (*rgb, 1.)
        node.inputs["Emission Strength"].default_value = light
    return mat


def pose_rig(arm, seated):
    """Stress the armour clearances in a chair and at rest before import."""
    def orient(name, child, direction):
        bpy.context.view_layer.update()
        joint = arm.pose.bones[name]
        delta = arm.pose.bones[child].head - joint.head
        delta = arm.matrix_world.to_3x3() @ delta
        change = delta.rotation_difference(unit(direction))
        basis = arm.matrix_world @ joint.matrix
        rot = change.to_matrix().to_4x4() @ basis
        rot.translation = basis.translation
        joint.matrix = arm.matrix_world.inverted() @ rot
    for sign, side in ((1, "l"), (-1, "r")):
        if seated:
            orient("thigh_"+side, "calf_"+side, V((.18*sign,-1.,-.14)))
            orient("calf_"+side, "foot_"+side, V((-.08*sign,-.36,-1.)))
            orient("upperarm_"+side, "lowerarm_"+side, V((.24*sign,-.37,-1.)))
            orient("lowerarm_"+side, "hand_"+side, V((-.22*sign,-1.,.29)))
        else:
            orient("upperarm_"+side, "lowerarm_"+side,V((.176*sign,.15,-1.)))
            orient("lowerarm_"+side, "hand_"+side,V((.020*sign,-.205,-1.)))
    bpy.context.view_layer.update()


def pose_walk(arm):
    """In the middle of a stride, arms swinging against the legs: what a skirt or a panel has to follow most often."""
    pose_rig(arm, False)
    for name, child, way in (("thigh_l", "calf_l", (.05, -.46, -1.)), ("calf_l", "foot_l", (.02, -.22, -1.)), ("thigh_r", "calf_r", (-.05, .26, -1.)), ("calf_r", "foot_r", (-.02, .72, -1.)),
                             ("upperarm_l", "lowerarm_l", (.20, .42, -1.)), ("lowerarm_l", "hand_l", (.04, .10, -1.)), ("upperarm_r", "lowerarm_r", (-.20, -.26, -1.)), ("lowerarm_r", "hand_r", (.02, -.70, -1.))):
        bpy.context.view_layer.update()
        joint = arm.pose.bones[name]
        delta = arm.matrix_world.to_3x3() @ (arm.pose.bones[child].head-joint.head)
        basis = arm.matrix_world @ joint.matrix
        rot = delta.rotation_difference(unit(V(way))).to_matrix().to_4x4() @ basis
        rot.translation = basis.translation
        joint.matrix = arm.matrix_world.inverted() @ rot
    bpy.context.view_layer.update()


def pose_kneel(arm):
    """Down on one knee: the left leg stands, the right one is folded under."""
    pose_rig(arm, True)
    for name, child, way in (("thigh_l", "calf_l", (.20, -1., -.05)), ("calf_l", "foot_l", (0., .18, -1.)),
                             ("thigh_r", "calf_r", (-.12, -.35, -1.)), ("calf_r", "foot_r", (0., 1., -.12))):
        bpy.context.view_layer.update()
        joint = arm.pose.bones[name]
        delta = arm.matrix_world.to_3x3() @ (arm.pose.bones[child].head-joint.head)
        basis = arm.matrix_world @ joint.matrix
        rot = delta.rotation_difference(unit(V(way))).to_matrix().to_4x4() @ basis
        rot.translation = basis.translation
        joint.matrix = arm.matrix_world.inverted() @ rot
    bpy.context.view_layer.update()


def pose_stoop(arm):
    """Bent over a rifle behind low cover: what pulls the layers of a coat apart most."""
    for name, turn in (("spine_01", 14.), ("spine_02", 13.), ("spine_03", 11.), ("spine_04", 9.), ("spine_05", 7.)):
        bpy.context.view_layer.update()
        joint = arm.pose.bones[name]
        basis = arm.matrix_world @ joint.matrix
        rot = Matrix.Rotation(turn*pi/180., 4, "X") @ basis
        rot.translation = basis.translation
        joint.matrix = arm.matrix_world.inverted() @ rot
    pose_rig(arm, True)


def pose_work(arm):
    """Bent forward with both arms at work: what drags a shirt over the shoulder of a vest."""
    pose_stoop(arm)
    def turn(name, child, way):
        bpy.context.view_layer.update()
        joint = arm.pose.bones[name]
        delta = arm.matrix_world.to_3x3() @ (arm.pose.bones[child].head-joint.head)
        basis = arm.matrix_world @ joint.matrix
        rot = delta.rotation_difference(unit(V(way(delta.normalized())))).to_matrix().to_4x4() @ basis
        rot.translation = basis.translation
        joint.matrix = arm.matrix_world.inverted() @ rot
    for sign, side in ((1, "l"), (-1, "r")):
        turn("clavicle_"+side, "upperarm_"+side, lambda d: (d.x, d.y-.34, d.z+.12))
        turn("upperarm_"+side, "lowerarm_"+side, lambda d: (.16*sign, -1., -.55 if side == "l" else -.10))
        turn("lowerarm_"+side, "hand_"+side, lambda d: (-.30*sign, -1., .10))
    bpy.context.view_layer.update()


def pose_taped(arm, name):
    """A pose recorded in the game (taped_poses.json), turns only."""
    turns = json.loads((Path(__file__).resolve().parent/"taped_poses.json").read_text())[name]
    world = arm.matrix_world.to_3x3().normalized()
    for joint in [b for b in arm.pose.bones if b.name in turns]:      # (parents come first)
        bpy.context.view_layer.update()
        rot = (world.inverted() @ Matrix(turns[joint.name]) @ world @ joint.bone.matrix_local.to_3x3()).to_4x4()
        rot.translation = joint.matrix.translation
        joint.matrix = rot
    bpy.context.view_layer.update()


def preview(sc, role, views, samples, scale, arm, work=None):
    head = Form.load(SHAPES / f"{form_name(role)}_Face.fbx")
    # Neutral clay bust for fitting only. The final game supplies hair, expression and eyes.
    data = bpy.data.meshes.new("Fitting bust")
    data.from_pydata(head.points, [], head.faces)
    data.update()
    for poly in data.polygons:
        poly.use_smooth = True
    data.materials.append(material("Clay", (.35, .31, .28), .65))
    obj = bpy.data.objects.new("Fitting bust", data)
    bpy.context.collection.objects.link(obj)
    height = max(p.z for p in head.points)
    bpy.ops.mesh.primitive_plane_add(size=800, location=(0, 0, -.18))
    bpy.context.object.data.materials.append(material("Slate", (.07, .084, .099)))
    sc.world = bpy.data.worlds.new("Studio")
    sc.world.color = (.20, .235, .27)
    for pos, colour, power, size in (
        ((-135, -180, 230), (1., .90, .80), 1.6e6, 128.),
        ((115, -100, 157), (.65, .83, 1.), .72e6, 115.),
        ((-12, 125, 230), (1., .94, .82), 2.2e6, 88.),
    ):
        bpy.ops.object.light_add(type="AREA", location=pos)
        ob = bpy.context.object
        ob.rotation_euler = (V((0., 0., 105.))-ob.location).to_track_quat("-Z", "Y").to_euler()
        ob.data.color, ob.data.energy, ob.data.size = colour, power, size
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = samples
    sc.cycles.use_denoising = True
    sc.cycles.max_bounces = 3
    sc.render.resolution_percentage = scale
    sc.view_settings.view_transform = "AgX"
    sc.view_settings.look = "AgX - Medium High Contrast"
    sc.render.image_settings.file_format = "PNG"
    REVIEW.mkdir(exist_ok=True, parents=True)
    bpy.ops.object.camera_add()
    camera = sc.camera = bpy.context.object
    camera.data.type = "ORTHO"
    camera.data.clip_end = 1600.
    for angle in views:
        for b in arm.pose.bones:
            b.matrix_basis = Matrix.Identity(4)
        if angle in ("idle","seat","lap","visor","suit","reach"):
            pose_rig(arm,angle!="idle")
        elif angle in ("stoop", "back"):
            pose_stoop(arm)
        elif angle in ("walk", "stride"):
            pose_walk(arm)
        elif angle == "kneel":
            pose_kneel(arm)
        elif angle in ("work", "blades"):
            pose_work(arm)
        elif angle in ("knelt", "crept"):
            pose_taped(arm, angle)
        obj.hide_render = angle in ("knelt", "crept")       # (the bust does not bend)
        if work is not None and angle in ("knelt", "crept", "blades"):
            print(f"[Atelier] {role} {angle}: {work.showing(arm):.0f} cm2 of the shirt outside its vest", flush=True)
        yaw, pitch, focus, coverage, width, size = {
            "knelt": (2.6, .75, .76, .46, 900, 900),
            "crept": (2.3, .55, .76, .46, 900, 900),
            "lap": (.23, .17, .584, .446, 920, 710),
            "seat": (.86, .29, .66, .79, 880, 928),
            "idle": (.31, .045, .5, 1.06, 820, 1180),
            "front": (0., .00, .50, 1.06, 800, 1120),
            "stoop": (.80, .20, .62, .62, 900, 900),
            "kneel": (.75, .12, .36, .60, 900, 900),
            "work": (1.0, .42, .72, .44, 900, 900),
            "blades": (2.30, .55, .72, .44, 900, 900),
            "back": (2.30, .25, .62, .62, 900, 900),
            "rear": (2.75, .035, .50, 1.06, 800, 1120),
            "side": (1.55, .02, .50, 1.06, 800, 1120),
            "walk": (.95, .06, .50, 1.06, 900, 1120),
            "stride": (2.40, .06, .50, 1.06, 900, 1120),
            "bust": (.48, .095, .745, .524, 1000, 850),
            "pack": (-2.76, .16, .73, .53, 1000, 850),
            "visor": (.21, .32, .79, .29, 1060, 820),
            "suit": (-.76, .22, .682, .429, 1024, 890),
            "reach": (1.16, .53, .679, .365, 960, 800),
            "boot": (.62, .26, .17, .38, 800, 830)
        }[angle]
        target = Z*(focus*height)
        if angle == "reach":
            target = arm.matrix_world @ arm.pose.bones["hand_l"].head
        camera.location = target + V((sin(yaw), -cos(yaw), pitch)) * 385.
        camera.rotation_euler = (target-camera.location).to_track_quat("-Z", "Y").to_euler()
        camera.data.ortho_scale = coverage*height
        sc.render.resolution_x, sc.render.resolution_y = width, size
        sc.render.filepath = str(REVIEW / f"{role}_{angle}.png")
        bpy.ops.render.render(write_still=True)


def export(obj, arm, path):
    bpy.ops.object.select_all(action="DESELECT")
    arm.select_set(True)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.export_scene.fbx(
        filepath=str(path), use_selection=True, object_types={"ARMATURE", "MESH"},
        global_scale=1., apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
        axis_forward="-Y", axis_up="Z", primary_bone_axis="Y", secondary_bone_axis="X",
        use_armature_deform_only=False, armature_nodetype="NULL", add_leaf_bones=False,
        bake_anim=False, mesh_smooth_type="FACE", use_mesh_modifiers=False,
    )


def check_export(path, work):
    # Re-import into a clean centimetre scene. A valid FBX header alone
    # is insufficient because a unit conversion can live on its root node.
    scene()
    form, rig = Form.load(path, keep=True, flight=local_wear(work.role))
    if len(rig.data.bones) != len(work.j):
        raise ValueError("Rig hierarchy changed in export")
    for name in ("pelvis", "neck_01", "hand_r", "hand_l", "foot_l", "foot_r", "thigh_l", "upperarm_r"):
        error_cm = (work.j[name] - form.joints[name]).length
        if error_cm > .035:
            raise ValueError(f"{path.name} bind pose mismatch at {name}, {error_cm:.4f} cm")
    for axis in range(3):
        lo = min(p[axis] for p in work.p)
        hi = max(p[axis] for p in work.p)
        lo_export = min(p[axis] for p in form.points)
        hi_export = max(p[axis] for p in form.points)
        if abs(lo-lo_export) > .035 or abs(hi-hi_export) > .035:
            raise ValueError(f"{path.name} invalid axis {axis} bounds ({lo_export:.3f}, {hi_export:.3f})")
    print(f"[Atelier] {path.name} round trip, height {hi_export-lo_export:.2f} cm", flush=True)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--roles", default="pilot")
    parser.add_argument("--preview", action="store_true")
    parser.add_argument("--views", default="front,bust,rear")
    parser.add_argument("--samples", type=int, default=8)
    parser.add_argument("--scale", type=int, default=80)
    args = parser.parse_args(argv)
    OUT.mkdir(exist_ok=True, parents=True)
    roles = list(PROFILES) if args.roles == "all" else args.roles.split(",")
    for role in roles:
        sc = scene()
        figure, arm = Form.load(SHAPES / f"{form_name(role)}_Body.fbx", keep=True)
        work = Atelier(role, figure).build()
        mesh = work.mesh(arm, args.preview)
        tris = sum(len(f)-2 for f in work.f)
        print(f"[Atelier] {role} {len(work.p)} vertices, {tris} triangles.", flush=True)
        if args.preview:
            preview(sc, role, args.views.split(","), args.samples, args.scale, arm, work)
        else:
            # An import may be reading the folder: only a finished, checked file takes the old one's place.
            fresh = OUT / "fresh"
            fresh.mkdir(exist_ok=True)
            made = fresh / f"SKM_Orbital_{role}.fbx"
            export(mesh, arm, made)
            stats = dict(role=role, vertices=len(work.p), triangles=tris, bones=len(arm.data.bones),
                         profile=work.line, hand_triangles=len(work.hands), surfaces=sorted(set(work.mat)))
            if local_wear(role):
                stats["uv_sets"] = len(mesh.data.uv_layers)
            if hasattr(work, "shoulder_samples"):
                stats["shoulder_samples"] = work.shoulder_samples
            check_export(made, work)
            made.replace(OUT / made.name)
            (OUT / f"{role}.json").write_text(json.dumps(stats, indent=2) + "\n")


if __name__ == "__main__":
    main(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])

