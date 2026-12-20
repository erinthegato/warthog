"""build_a10.py - the first, all-made-by-script A-10 with its 11 hardpoints and the starter weapons.
Run on its own it saves models/a10_scripted.blend (not used by the game any more).

The game's A-10 now comes from bohmerang's model (see models/a10/LICENSE.md and
convert_bohmerang_a10.py). That script still uses this one's weapons, materials and helpers.

Run it from the repository folder:
    blender --background --python tools/blender/build_a10.py
(or with the "bpy" Python module:  python tools/blender/build_a10.py)

Blender space here: X = right, Y = forward (nose points to +Y), Z = up, metres.
Everything is low-poly and coloured by materials, because the game draws it on a PS Vita
with a PS1-style software renderer. The exporter turns each material colour into a vertex colour.
"""
import math
import os
import sys

import bpy
import bmesh

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT_BLEND = os.path.join(REPO, "models", "a10_scripted.blend")  # the old all-made-by-script A-10

# ---------------------------------------------------------------- colours (sRGB 0-255)
COLOURS = {
    "Body":      (128, 134, 138),   # light grey camouflage
    "Belly":     (140, 146, 150),
    "Dark":      (88, 94, 100),     # darker grey panels
    "AntiGlare": (52, 56, 60),
    "Glass":     (60, 88, 112),
    "Metal":     (110, 114, 118),
    "Black":     (28, 28, 30),
    "Tyre":      (30, 30, 32),
    "Hub":       (170, 170, 175),
    "Exhaust":   (60, 58, 56),
    # weapons
    "Olive":     (86, 94, 62),
    "Yellow":    (205, 172, 40),
    "White":     (214, 214, 208),
    "LightGrey": (176, 180, 182),
    "PodGrey":   (118, 124, 128),
    "Radome":    (84, 88, 90),
    "Lens":      (40, 50, 70),
    "Brown":     (120, 96, 60),
    # shark mouth paint
    "Red":       (176, 34, 34),
    "Teeth":     (232, 232, 226),
}

def srgb_to_lin(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

MATS = {}

def mat(name):
    if name in MATS:
        return MATS[name]
    m = bpy.data.materials.new(name)
    r, g, b = COLOURS[name]
    m.diffuse_color = (srgb_to_lin(r), srgb_to_lin(g), srgb_to_lin(b), 1.0)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = m.diffuse_color
        bsdf.inputs["Roughness"].default_value = 0.2 if name in ("Glass", "Lens") else 0.6
        if name in ("Glass", "Lens"):
            bsdf.inputs["Metallic"].default_value = 0.3
    m["game_colour"] = list(COLOURS[name])
    MATS[name] = m
    return m

# ---------------------------------------------------------------- a small mesh builder
class Part:
    """Collects faces for one Blender object. Each face has a material name."""

    def __init__(self):
        self.bm = bmesh.new()
        self.mat_names = []
        self.side = self.bm.faces.layers.int.new("decal_side")  # painted decals: +1 faces +x, -1 faces -x

    def _mi(self, name):
        if name not in self.mat_names:
            self.mat_names.append(name)
        return self.mat_names.index(name)

    def vert(self, p):
        return self.bm.verts.new(p)

    def decal(self, pts, m, side):
        """A flat painted patch on the body's side; it faces +x (side 1) or -x (side -1)."""
        f = self.face([self.vert(p) for p in pts], m)
        if f is not None:
            f[self.side] = side
        return f

    def face(self, verts, m, smooth=False):
        try:
            f = self.bm.faces.new(verts)
        except ValueError:
            return None
        f.material_index = self._mi(m)
        f.smooth = smooth
        return f

    def poly(self, pts, m, smooth=False):
        return self.face([self.vert(p) for p in pts], m, smooth)

    def loft(self, rings, sides, m, x=0.0, cap0=True, cap1=True, smooth=True, mat_fn=None,
             half=False, start=0.0):
        """A tube through rings. Each ring: (y, zc, half_width, half_height, squareness).
        squareness 2 = ellipse, bigger = boxier. half=True makes only the top half (for canopies).
        mat_fn(ring_index, side_index) can colour single faces."""
        loops = []
        n = sides + 1 if half else sides
        for (y, zc, hw, hh, e) in rings:
            ring = []
            for k in range(n):
                if half:
                    a = math.pi * k / sides
                else:
                    a = 2 * math.pi * (k + 0.5) / sides + start
                c, s = math.cos(a), math.sin(a)
                px = hw * math.copysign(abs(c) ** (2.0 / e), c)
                pz = hh * math.copysign(abs(s) ** (2.0 / e), s)
                ring.append(self.vert((x + px, y, zc + pz)))
            loops.append(ring)
        for i in range(len(loops) - 1):
            a, b = loops[i], loops[i + 1]
            segs = sides if not half else sides
            for k in range(segs):
                k1 = (k + 1) % n
                fm = mat_fn(i, k) if mat_fn else m
                self.face([a[k], a[k1], b[k1], b[k]], fm, smooth)
        if cap0 and not half:
            self.face(list(reversed(loops[0])), m)
        if cap1 and not half:
            self.face(loops[-1], m)
        if half:
            # flat bottom edges are left open; canopy sits on the body
            pass
        return loops

    def box_loft(self, rings, m, x=0.0, cap0=True, cap1=True, mat_fn=None, smooth=False):
        """A boxy tube: each ring is a rectangle with its corners cut off (8 sides).
        Ring: (y, zc, half_width, half_height, top_chamfer, bottom_chamfer).
        mat_fn(ring_index, side_index): sides 0 right, 1-2-3 top, 4 left, 5-6-7 bottom."""
        loops = []
        for (y, zc, hw, hh, ct, cb) in rings:
            lim = 0.95 * min(hw, hh)
            ct, cb = min(ct, lim), min(cb, lim)
            pts = [(hw, zc - hh + cb), (hw, zc + hh - ct), (hw - ct, zc + hh), (-hw + ct, zc + hh),
                   (-hw, zc + hh - ct), (-hw, zc - hh + cb), (-hw + cb, zc - hh), (hw - cb, zc - hh)]
            loops.append([self.vert((x + px, y, pz)) for px, pz in pts])
        for i in range(len(loops) - 1):
            a, b = loops[i], loops[i + 1]
            for k in range(8):
                k1 = (k + 1) % 8
                self.face([a[k], a[k1], b[k1], b[k]], mat_fn(i, k) if mat_fn else m, smooth)
        if cap0:
            self.face(list(reversed(loops[0])), m)
        if cap1:
            self.face(loops[-1], m)
        return loops

    def box(self, c, h, m):
        cx, cy, cz = c
        hx, hy, hz = h
        v = [self.vert((cx + sx * hx, cy + sy * hy, cz + sz * hz))
             for sz in (-1, 1) for sy in (-1, 1) for sx in (-1, 1)]
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
        for f in faces:
            self.face([v[i] for i in f], m)

    def prism(self, outline, offset, m):
        """A solid between an outline (list of points) and the same outline moved by offset."""
        a = [self.vert(p) for p in outline]
        b = [self.vert((p[0] + offset[0], p[1] + offset[1], p[2] + offset[2])) for p in outline]
        n = len(outline)
        self.face(a, m)
        self.face(list(reversed(b)), m)
        for k in range(n):
            k1 = (k + 1) % n
            self.face([a[k], b[k], b[k1], a[k1]], m)

    def cyl_x(self, c, r, w, sides, m, cap_m=None):
        """A cylinder lying along X (wheels)."""
        cx, cy, cz = c
        a, b = [], []
        for k in range(sides):
            t = 2 * math.pi * (k + 0.5) / sides
            y, z = cy + math.cos(t) * r, cz + math.sin(t) * r
            a.append(self.vert((cx - w / 2, y, z)))
            b.append(self.vert((cx + w / 2, y, z)))
        for k in range(sides):
            k1 = (k + 1) % sides
            self.face([a[k], a[k1], b[k1], b[k]], m, True)
        self.face(a, cap_m or m)
        self.face(list(reversed(b)), cap_m or m)

    def disc_y(self, c, r, sides, m, facing=1, rz=None):
        """A flat disc facing +Y (facing=1) or -Y."""
        cx, cy, cz = c
        rz = rz or r
        pts = []
        for k in range(sides):
            t = 2 * math.pi * (k + 0.5) / sides
            pts.append((cx + math.cos(t) * r, cy, cz + math.sin(t) * rz))
        if facing < 0:
            pts.reverse()
        return self.poly(pts, m)

    def to_object(self, name, collection, location=(0, 0, 0)):
        me = bpy.data.meshes.new(name)
        bmesh.ops.remove_doubles(self.bm, verts=self.bm.verts, dist=0.0005)
        bmesh.ops.recalc_face_normals(self.bm, faces=[f for f in self.bm.faces if f[self.side] == 0])
        for f in self.bm.faces:
            if f[self.side] != 0:
                f.normal_update()
                if f.normal.x * f[self.side] < 0:
                    f.normal_flip()
        self.bm.to_mesh(me)
        self.bm.free()
        for n in self.mat_names:
            me.materials.append(mat(n))
        ob = bpy.data.objects.new(name, me)
        ob.location = location
        collection.objects.link(ob)
        # smooth faces stay smooth, but sharp corners (over 45 degrees) stay crisp
        try:
            me.set_sharpness_by_angle(angle=math.radians(45), keep_sharp_edges=True)
        except Exception:
            pass
        return ob


def empty(name, loc, collection, size=0.15, kind="PLAIN_AXES", **props):
    e = bpy.data.objects.new(name, None)
    e.empty_display_type = kind
    e.empty_display_size = size
    e.location = loc
    for k, v in props.items():
        e[k] = v
    collection.objects.link(e)
    return e

# ---------------------------------------------------------------- airfoil wing panels
# an airfoil outline: (chord fraction, height as a share of thickness) top then bottom
# a blocky airfoil: a flat-faced front edge, flat top and bottom, a thin back edge
AF_TOP = [(0.0, 0.3), (0.05, 0.85), (0.6, 0.85), (1.0, 0.08)]
AF_BOT = [(1.0, -0.08), (0.6, -0.55), (0.05, -0.55), (0.0, -0.3)]


def section(x, le_y, chord, z, t, c0=0.0, c1=1.0):
    """Points round an airfoil at span position x, from chord fraction c0 to c1."""
    def interp(pts, c):
        for (a, ha), (b, hb) in zip(pts, pts[1:]):
            lo, hi = min(a, b), max(a, b)
            if lo <= c <= hi:
                f = 0 if hi == lo else (c - a) / (b - a)
                return ha + (hb - ha) * f
        return pts[-1][1]
    top = [p for p in AF_TOP if c0 < p[0] < c1]
    bot = [p for p in AF_BOT if c0 < p[0] < c1]
    top = [(c0, interp(AF_TOP, c0))] + top + [(c1, interp(AF_TOP, c1))]
    bot = [(c1, interp(list(reversed(AF_BOT)) and AF_BOT, c1))] + bot + [(c0, interp(AF_BOT, c0))]
    # bottom interp needs increasing order
    def bint(c):
        b = list(reversed(AF_BOT))
        b = [(0.0, 0.0)] + b if b[0][0] > 0 else b
        return interp(b, c)
    bot = [(c1, bint(c1))] + [p for p in AF_BOT if c0 < p[0] < c1] + [(c0, bint(c0))]
    pts = []
    for c, h in top:
        pts.append((x, le_y - c * chord, z + h * t))
    for c, h in bot:
        pts.append((x, le_y - c * chord, z + h * t))
    # drop repeated corners at the chord ends
    out = []
    for p in pts:
        if not out or max(abs(p[i] - out[-1][i]) for i in range(3)) > 1e-5:
            out.append(p)
    if max(abs(out[0][i] - out[-1][i]) for i in range(3)) < 1e-5:
        out.pop()
    return out


def wing_panel(part, s0, s1, m, cap0=False, cap1=False):
    """Joins two sections with the same number of points."""
    a = [part.vert(p) for p in s0]
    b = [part.vert(p) for p in s1]
    n = len(a)
    for k in range(n):
        k1 = (k + 1) % n
        part.face([a[k], a[k1], b[k1], b[k]], m)
    if cap0:
        part.face(list(reversed(a)), m)
    if cap1:
        part.face(b, m)

# ---------------------------------------------------------------- the A-10's numbers
L = 16.26
NOSE_Y = L / 2
TAIL_Y = -L / 2
HALF_SPAN = 17.53 / 2
WING_Z = -0.5
CENTRE_X = 2.75       # end of the flat centre wing section
FLAP_END_X = 5.35     # flaps inboard of this, ailerons outboard
AIL_END_X = 8.25
TIP_X = 8.42
DIHEDRAL = math.radians(4.0)
HINGE_C = 0.72        # control surfaces are the back 28% of the chord
GUN_X, GUN_Z = -0.06, -0.56   # the GAU-8 muzzle, under the nose


def wing_le(x):
    return 2.05 - 0.012 * abs(x)


def wing_chord(x):
    x = abs(x)
    if x <= CENTRE_X:
        return 3.05
    return 3.05 + (1.95 - 3.05) * (x - CENTRE_X) / (TIP_X - CENTRE_X)


def wing_z(x):
    x = abs(x)
    return WING_Z + (math.tan(DIHEDRAL) * (x - CENTRE_X) if x > CENTRE_X else 0.0)


def wing_t(x):
    return wing_chord(x) * (0.16 - 0.03 * min(1.0, abs(x) / TIP_X))


def wing_bottom(x, c=0.35):
    """Height of the wing's lower surface at span x, chord fraction c (roughly)."""
    return wing_z(x) - 0.52 * wing_t(x)


STATION_X = [-7.25, -6.2, -5.05, -3.45, -1.2, 0.0, 1.2, 3.45, 5.05, 6.2, 7.25]
DEFAULT_LOADOUT = ["AIM9X2", "LAU68", "AGM65", "GBU12", "MK82", "", "MK82", "GBU12", "AGM65", "TGP", "ECM"]

# ---------------------------------------------------------------- build the plane


def lerp_pts(pts, y):
    """Height of a line through (y, z) points (y going down) at y."""
    for (ya, za), (yb, zb) in zip(pts, pts[1:]):
        if yb <= y <= ya:
            return za + (zb - za) * (ya - y) / (ya - yb)
    return pts[0][1] if y > pts[0][0] else pts[-1][1]


def body_side_x(rings, y, z):
    """How far out the body's side is at (y, z), from the box_loft rings."""
    for a, b in zip(rings, rings[1:]):
        if b[0] <= y <= a[0]:
            f = (a[0] - y) / (a[0] - b[0])
            zc, hw, hh, ct, cb = (a[i] + (b[i] - a[i]) * f for i in range(1, 6))
            break
    else:
        _, zc, hw, hh, ct, cb = rings[0]
    top, bot = zc + hh, zc - hh
    if z > top - ct:
        return hw - (z - (top - ct))
    if z < bot + cb:
        return hw - ((bot + cb) - z)
    return hw


def shark_mouth(p, rings):
    """Paints the shark mouth and eyes on both sides of the nose, as flat patches just off the skin."""
    upper = [(8.10, -0.06), (7.8, -0.04), (7.4, -0.09), (6.9, -0.20), (6.3, -0.37), (5.95, -0.47)]
    lower = [(8.10, -0.40), (7.8, -0.52), (7.4, -0.59), (6.9, -0.61), (6.3, -0.57), (5.95, -0.47)]

    for side in (1, -1):
        def pt(y, z, off):
            return (side * (body_side_x(rings, y, z) + off), y, z)

        def band(y0, y1, zlo, zhi, m, off, cols=8):
            # fills between two height lines (functions of y) from y0 back to y1
            for i in range(cols):
                ya = y0 + (y1 - y0) * i / cols
                yb = y0 + (y1 - y0) * (i + 1) / cols
                quad = [pt(ya, zlo(ya), off), pt(ya, zhi(ya), off), pt(yb, zhi(yb), off), pt(yb, zlo(yb), off)]
                p.decal(quad, m, side)

        up = lambda y: lerp_pts(upper, y)
        lo = lambda y: lerp_pts(lower, y)
        # the dark inside of the mouth, with a red stripe along the bottom
        band(8.10, 5.95, lo, up, "Black", 0.025, cols=12)
        band(8.0, 6.3, lambda y: lo(y) + 0.07, lambda y: lo(y) + 0.15, "Red", 0.033, cols=7)
        # white lips
        band(8.10, 6.0, lambda y: up(y) - 0.04, up, "Teeth", 0.034, cols=10)
        band(8.10, 6.0, lo, lambda y: lo(y) + 0.04, "Teeth", 0.034, cols=10)
        # teeth: upper ones point down, lower ones point up, offset half a tooth
        n = 8
        y_front, y_back = 8.06, 6.15
        w = (y_front - y_back) / n
        for k in range(n):
            ya, yb = y_front - k * w, y_front - (k + 1) * w
            ym = (ya + yb) / 2
            h = up(ym) - lo(ym)
            p.decal([pt(ya, up(ya) - 0.02, 0.042), pt(ym, up(ym) - 0.62 * h, 0.042), pt(yb, up(yb) - 0.02, 0.042)], "Teeth", side)
            yc, yd = ya - w / 2, yb - w / 2
            if yd < y_back - 0.05:
                continue
            ym = (yc + yd) / 2
            h = up(ym) - lo(ym)
            p.decal([pt(yc, lo(yc) + 0.02, 0.042), pt(yd, lo(yd) + 0.02, 0.042), pt(ym, lo(ym) + 0.55 * h, 0.042)], "Teeth", side)
        # the eye: a black outline, the white, a black pupil
        # an almond with its point toward the cockpit and a slanted upper lid
        outline = [(7.36, 0.24), (7.18, 0.35), (6.86, 0.39), (6.42, 0.36), (6.84, 0.19), (7.16, 0.165)]
        white = [(7.31, 0.245), (7.16, 0.335), (6.86, 0.37), (6.52, 0.35), (6.85, 0.21), (7.15, 0.185)]
        pupil = [(7.22, 0.27), (7.12, 0.33), (7.0, 0.345), (6.95, 0.28), (7.04, 0.215), (7.16, 0.215)]
        for shape, m, off in ((outline, "Black", 0.025), (white, "Teeth", 0.033), (pupil, "Black", 0.041)):
            p.decal([pt(y, z, off) for y, z in shape], m, side)


def build_body(col):
    p = Part()
    # fuselage: a box with cut-off corners and flat sides, like the real one.
    # (y, centre height, half width, half height, top corner cut, bottom corner cut)
    def R(y, bot, top, hw, ct, cb):
        return (y, (top + bot) / 2, hw, (top - bot) / 2, ct, cb)
    rings = [
        # the nose: a blunt front and a flat underside that slopes up a little to the tip
        R(NOSE_Y + 0.02, -0.44, 0.04, 0.30, 0.12, 0.04),
        R(NOSE_Y - 0.30, -0.56, 0.30, 0.50, 0.22, 0.05),
        R(NOSE_Y - 0.90, -0.66, 0.56, 0.66, 0.26, 0.06),
        R(NOSE_Y - 1.75, -0.76, 0.76, 0.74, 0.26, 0.07),
        R(NOSE_Y - 2.8, -0.84, 0.76, 0.77, 0.26, 0.08),
        R(NOSE_Y - 4.3, -0.87, 0.77, 0.79, 0.26, 0.08),
        (NOSE_Y - 5.8, 0.00, 0.80, 0.86, 0.26, 0.10),
        (0.8, 0.02, 0.80, 0.84, 0.26, 0.10),
        (-1.0, 0.05, 0.74, 0.78, 0.24, 0.10),
        (-2.8, 0.10, 0.62, 0.66, 0.20, 0.10),
        (-4.6, 0.18, 0.47, 0.50, 0.15, 0.10),
        (-6.2, 0.25, 0.33, 0.36, 0.10, 0.08),
        (-7.5, 0.30, 0.20, 0.22, 0.06, 0.06),
        (TAIL_Y, 0.32, 0.08, 0.10, 0.02, 0.02),
    ]

    def body_mat(i, k):
        return "Belly" if k in (5, 6, 7) else "Body"
    p.box_loft(rings, "Body", mat_fn=body_mat)
    shark_mouth(p, rings)

    # anti-glare panel on top of the nose in front of the windscreen
    p.prism([(-0.30, NOSE_Y - 1.95, 0.70), (0.30, NOSE_Y - 1.95, 0.70), (0.22, NOSE_Y - 0.95, 0.55), (-0.22, NOSE_Y - 0.95, 0.55)],
            (0, 0, 0.045), "AntiGlare")
    # windscreen: a flat front panel and two side panels, leaning back up to the bubble canopy
    sill = 0.76
    fb, ft = (6.18, sill), (5.80, 1.25)          # (y, z) at the bottom and top of the windscreen
    p.poly([(-0.26, fb[0], fb[1]), (0.26, fb[0], fb[1]), (0.20, ft[0], ft[1]), (-0.20, ft[0], ft[1])], "Glass")
    for sg in (-1, 1):
        p.poly([(sg * 0.26, fb[0], fb[1]), (sg * 0.50, 5.80, sill), (sg * 0.40, ft[0] + 0.02, 1.08), (sg * 0.20, ft[0], ft[1])], "Glass")
    # the windscreen frame at the top, where the canopy starts
    p.prism([(-0.42, 5.82, 1.08), (-0.20, 5.80, 1.25), (0.20, 5.80, 1.25), (0.42, 5.82, 1.08), (0.50, 5.80, sill), (-0.50, 5.80, sill)],
            (0, -0.06, 0), "Dark")
    # frame behind the pilot's head
    p.prism([(-0.40, 3.74, sill), (0.40, 3.74, sill), (0.30, 3.74, 1.08), (-0.30, 3.74, 1.08)], (0, -0.10, 0), "Dark")
    p.box_loft([(3.7, 0.80, 0.44, 0.36, 0.16, 0.05), (3.1, 0.84, 0.44, 0.34, 0.16, 0.05), (1.0, 0.82, 0.38, 0.30, 0.14, 0.05),
                (-1.4, 0.76, 0.26, 0.20, 0.09, 0.04), (-2.3, 0.70, 0.10, 0.08, 0.03, 0.02)], "Body")
    # gun housing under the nose (the gun drum sits in the body; this is the fairing round the barrels)
    p.box_loft([(NOSE_Y + 0.08, GUN_Z, 0.17, 0.15, 0.05, 0.04), (NOSE_Y - 0.5, GUN_Z - 0.05, 0.22, 0.20, 0.06, 0.04),
                (NOSE_Y - 1.6, GUN_Z - 0.12, 0.22, 0.18, 0.06, 0.04), (NOSE_Y - 2.4, -0.72, 0.16, 0.10, 0.04, 0.03)],
               "Body", x=GUN_X)
    # nose gear doors (a dark strip, off to the right like the real nose wheel)
    p.prism([(0.2, 6.0, -0.81), (0.46, 6.0, -0.81), (0.46, 4.8, -0.865), (0.2, 4.8, -0.865)], (0, 0, -0.03), "Dark")

    # main wheel pods under the centre wing
    for sg in (-1, 1):
        x = sg * 2.25
        p.box_loft([(3.25, -0.62, 0.12, 0.08, 0.03, 0.03), (2.75, -0.68, 0.34, 0.32, 0.10, 0.10), (1.4, -0.74, 0.40, 0.40, 0.12, 0.12),
                    (0.2, -0.70, 0.38, 0.36, 0.11, 0.11), (-0.95, -0.60, 0.20, 0.16, 0.05, 0.05)], "Body", x=x)
        p.prism([(x - 0.22, 1.9, -1.08), (x + 0.22, 1.9, -1.08), (x + 0.22, 0.55, -1.08), (x - 0.22, 0.55, -1.08)],
                (0, 0, -0.02), "Dark")

    # engines: two big round pods high on the back, on short pylons
    for sg in (-1, 1):
        ex, ez = sg * 1.45, 0.98
        p.loft([(-0.95, ez, 0.60, 0.60, 2.0), (-1.25, ez, 0.66, 0.66, 2.0), (-2.6, ez, 0.66, 0.66, 2.0),
                (-3.9, ez, 0.58, 0.58, 2.0), (-4.75, ez, 0.48, 0.48, 2.0), (-4.95, ez, 0.42, 0.42, 2.0)],
               10, "Metal", x=ex, cap0=False, cap1=False)
        # intake lip, fan face pushed in a little, exhaust
        p.loft([(-0.95, ez, 0.60, 0.60, 2.0), (-1.05, ez, 0.52, 0.52, 2.0)], 10, "Metal", x=ex, cap0=False, cap1=False)
        p.disc_y((ex, -1.05, ez), 0.52, 10, "Black", facing=1)
        p.disc_y((ex, -1.06, ez), 0.14, 6, "Dark", facing=1)
        p.loft([(-4.95, ez, 0.42, 0.42, 2.0), (-4.85, ez, 0.34, 0.34, 2.0)], 10, "Exhaust", x=ex, cap0=False, cap1=False)
        p.disc_y((ex, -4.85, ez), 0.34, 10, "Black", facing=-1)
        # pylon from the body to the engine
        px = sg * 0.62 - 0.12
        p.prism([(px, -1.45, 0.60), (px, -1.85, 1.02), (px, -3.75, 1.02), (px, -4.2, 0.52)], (0.24, 0, 0), "Body")

    # horizontal tail (fixed front part) and the two fins
    hz, hle, hc, hs = 0.35, -5.95, 1.95, 2.95
    for sg in (-1, 1):
        s0 = section(0.0, hle, hc, hz, 0.11, 0.0, 0.62)
        s1 = section(sg * hs, hle - 0.08, hc * 0.95, hz, 0.10, 0.0, 0.62)
        wing_panel(p, s0, s1, "Body", cap1=True)
    fin_lo, fin_hi = -0.55, 2.77
    for sg in (-1, 1):
        x = sg * hs
        # fin: a thick slab with a rounded top, front 64% fixed (the rudder is its own part)
        outline = [(x, -5.72, fin_lo), (x, -6.02, fin_hi), (x, -6.88, fin_hi),
                   (x, -6.88, fin_lo + 0.02), (x, -6.6, fin_lo - 0.12)]
        p.prism([(o[0] - 0.07, o[1], o[2]) for o in outline], (0.14, 0, 0), "Body")
        # a dark stripe near the top of each fin (generic marking)
        p.prism([(x + sg * 0.075, -6.05, 2.25), (x + sg * 0.075, -6.85, 2.25), (x + sg * 0.075, -6.85, 2.38), (x + sg * 0.075, -6.1, 2.38)],
                (sg * 0.005, 0, 0), "Dark")
    return p.to_object("A10_Body", col)


def build_canopy(col):
    p = Part()
    # a tall bubble: a half dome sitting on the cockpit sill, from the windscreen frame back to the hump
    sill = 0.76
    rings = [(5.76, sill, 0.50, 0.50, 2.0), (5.50, sill, 0.57, 0.64, 2.0), (5.05, sill, 0.60, 0.71, 2.0),
             (4.50, sill, 0.59, 0.70, 2.0), (4.05, sill, 0.53, 0.60, 2.0), (3.74, sill, 0.40, 0.36, 2.0)]
    p.loft(rings, 12, "Glass", half=True, smooth=True)
    return p.to_object("A10_Canopy", col)


def build_gun(col):
    """The GAU-8's seven barrels, coming out under the nose. Its own part so it can spin later."""
    p = Part()
    cx, cz = GUN_X, GUN_Z
    for k in range(7):
        a = 2 * math.pi * k / 7
        bx, bz = cx + math.cos(a) * 0.085, cz + math.sin(a) * 0.085
        p.loft([(NOSE_Y + 0.72, bz, 0.035, 0.035, 2.0), (NOSE_Y - 0.1, bz, 0.035, 0.035, 2.0)], 4, "Black", x=bx, smooth=False)
    # the clamp ring holding the barrels together near the muzzle
    p.loft([(NOSE_Y + 0.52, cz, 0.14, 0.14, 2.0), (NOSE_Y + 0.42, cz, 0.14, 0.14, 2.0)], 8, "Metal", x=cx)
    return p.to_object("A10_Gun", col)


def build_wing(col):
    p = Part()
    xs = [0.0, 0.85, CENTRE_X, FLAP_END_X, AIL_END_X, TIP_X]
    for sg in (-1, 1):
        def sec(x, c0=0.0, c1=1.0):
            return section(sg * x, wing_le(x), wing_chord(x), wing_z(x), wing_t(x), c0, c1)
        # centre (full chord: the flap starts at 0.85 m)
        wing_panel(p, sec(0.0), sec(0.85), "Body")
        # flap and aileron spans: front 72% only
        wing_panel(p, sec(0.85, 0, HINGE_C), sec(CENTRE_X, 0, HINGE_C), "Body")
        wing_panel(p, sec(CENTRE_X, 0, HINGE_C), sec(FLAP_END_X, 0, HINGE_C), "Body")
        wing_panel(p, sec(FLAP_END_X, 0, HINGE_C), sec(AIL_END_X, 0, HINGE_C), "Body")
        # the bit past the aileron
        wing_panel(p, sec(AIL_END_X), sec(TIP_X), "Body")
        # drooped wing tip: it bends down at the end, as on the real A-10
        tip = section(sg * HALF_SPAN, wing_le(TIP_X) - 0.12, wing_chord(TIP_X) * 0.86, wing_z(TIP_X) - 0.24, wing_t(TIP_X) * 0.45)
        wing_panel(p, sec(TIP_X), tip, "Body", cap1=True)
    return p.to_object("A10_Wing", col)


def build_surfaces(col):
    obs = []
    hinges = {}
    for sg, side in ((-1, "L"), (1, "R")):
        def sec(x, c0, c1, z_drop=0.0):
            return section(sg * x, wing_le(x), wing_chord(x), wing_z(x) - z_drop, wing_t(x) * 0.9, c0, c1)
        # flap (two panels: centre section and outer panel)
        p = Part()
        wing_panel(p, sec(0.85, HINGE_C, 1.0), sec(CENTRE_X, HINGE_C, 1.0), "Body", cap0=True)
        wing_panel(p, sec(CENTRE_X, HINGE_C, 1.0), sec(FLAP_END_X, HINGE_C, 1.0), "Body", cap1=True)
        obs.append(p.to_object("A10_Flap_" + side, col))
        xm = (0.85 + FLAP_END_X) / 2
        hinges["Flap_" + side] = (sg * xm, wing_le(xm) - HINGE_C * wing_chord(xm), wing_z(xm))
        # aileron (on the real A-10 it also splits open as an air brake)
        p = Part()
        wing_panel(p, sec(FLAP_END_X, HINGE_C, 1.0), sec(AIL_END_X, HINGE_C, 1.0), "Body", cap0=True, cap1=True)
        obs.append(p.to_object("A10_Aileron_" + side, col))
        xm = (FLAP_END_X + AIL_END_X) / 2
        hinges["Aileron_" + side] = (sg * xm, wing_le(xm) - HINGE_C * wing_chord(xm), wing_z(xm))
    # elevator: one part for both sides
    hz, hle, hc, hs = 0.35, -5.95, 1.95, 2.95
    p = Part()
    for sg in (-1, 1):
        s0 = section(0.0, hle, hc, hz, 0.10, 0.62, 1.0)
        s1 = section(sg * hs, hle - 0.08, hc * 0.95, hz, 0.09, 0.62, 1.0)
        wing_panel(p, s0, s1, "Body", cap1=True)
    obs.append(p.to_object("A10_Elevator", col))
    hinges["Elevator"] = (0.0, hle - 0.62 * hc, hz)
    # rudders
    fin_lo, fin_hi = -0.55, 2.77
    for sg, side in ((-1, "L"), (1, "R")):
        x = sg * hs
        p = Part()
        outline = [(x, -6.9, fin_lo + 0.02), (x, -6.9, fin_hi), (x, -7.55, fin_hi), (x, -7.62, fin_lo + 0.12)]
        p.prism([(o[0] - 0.05, o[1], o[2]) for o in outline], (0.10, 0, 0), "Body")
        obs.append(p.to_object("A10_Rudder_" + side, col))
        hinges["Rudder_" + side] = (x, -6.9, (fin_lo + fin_hi) / 2)
    return obs, hinges


def build_gear(col):
    p = Part()
    gear_h = 1.7
    # main wheels fold forward into the pods; the legs and wheels move up as one piece in the game
    for sg in (-1, 1):
        x, y = sg * 2.25, 1.2
        wr = 0.42
        wz = -gear_h + wr
        p.prism([(x - 0.07, y - 0.1, -0.85), (x + 0.07, y - 0.1, -0.85), (x + 0.07, y - 0.05, wz), (x - 0.07, y - 0.05, wz)],
                (0, 0.16, 0), "Metal")
        p.prism([(x - 0.05, y + 0.6, -0.9), (x + 0.05, y + 0.6, -0.9), (x + 0.05, y + 0.08, wz + 0.3), (x - 0.05, y + 0.08, wz + 0.3)],
                (0, 0.08, 0), "Metal")
        p.cyl_x((x, y, wz), wr, 0.30, 10, "Tyre", cap_m="Tyre")
        p.cyl_x((x, y, wz), wr * 0.48, 0.32, 6, "Hub")
    # nose wheel, off to the right
    x, y, nwr = 0.32, NOSE_Y - 2.6, 0.34
    wz = -gear_h + nwr
    p.prism([(x - 0.05, y + 0.05, -0.8), (x + 0.05, y + 0.05, -0.8), (x + 0.05, y + 0.05, wz), (x - 0.05, y + 0.05, wz)],
            (0, 0.12, 0), "Metal")
    p.cyl_x((x, y + 0.05, wz), nwr, 0.24, 10, "Tyre")
    p.cyl_x((x, y + 0.05, wz), nwr * 0.45, 0.26, 6, "Hub")
    return p.to_object("A10_Gear", col)


def build_pylons(col, hp_col):
    """The 11 weapon pylons and an empty at the bottom of each, where a weapon hangs."""
    p = Part()
    for i, x in enumerate(STATION_X):
        st = i + 1
        ax = abs(x)
        if st == 6:
            top, length, depth = -0.80, 1.7, 0.18      # centreline, under the body
            y0 = 1.65
        elif st in (5, 7):
            top, length, depth = wing_bottom(x) + 0.02, 1.6, 0.20  # next to the body, under the wing root
            y0 = wing_le(x) - 0.15
        else:
            top, length, depth = wing_bottom(x) + 0.04, 1.75, 0.30 if st in (4, 8) else 0.26
            y0 = wing_le(x) - 0.12
        y1 = y0 - length
        bot = top - depth
        # a tapered blade: rounded nose, square back
        outline = [(x, y0, top), (x, y1, top), (x, y1 + 0.12, bot), (x, y0 - 0.25, bot), (x, y0 - 0.05, top - depth * 0.5)]
        p.prism([(o[0] - 0.06, o[1], o[2]) for o in outline], (0.12, 0, 0), "Body")
        # sway braces: a darker strip at the bottom
        p.prism([(x - 0.065, y1 + 0.25, bot + 0.04), (x - 0.065, y0 - 0.4, bot + 0.04), (x - 0.065, y0 - 0.4, bot), (x - 0.065, y1 + 0.25, bot)],
                (0.13, 0, 0), "Dark")
        mid_y = (y0 + y1) / 2 + 0.05
        empty("HP_%02d" % st, (x, mid_y, bot), hp_col, size=0.25, kind="SINGLE_ARROW",
              station=st, store=DEFAULT_LOADOUT[i])
    return p.to_object("A10_Pylons", col)

# ---------------------------------------------------------------- weapons
# Each weapon is made with its hanging point (the lugs on top) at the object's origin,
# pointing forward (+Y) and hanging down (-Z). The game puts that point on a hardpoint.


def fins_x(p, y_front, y_back, z, r_in, span, t, m, n=4, start=math.pi / 4, sweep=0.0):
    for k in range(n):
        a = start + 2 * math.pi * k / n
        c, s = math.cos(a), math.sin(a)
        ro = r_in + span
        # a flat fin in the plane through the body axis
        pts = [(c * r_in, y_front, z + s * r_in), (c * ro, y_front - sweep, z + s * ro), (c * ro, y_back, z + s * ro), (c * r_in, y_back, z + s * r_in)]
        nx, nz = -s * t / 2, c * t / 2
        p.prism([(q[0] - nx, q[1], q[2] - nz) for q in pts], (2 * nx, 0, 2 * nz), m)


def mk82_body(p, y_nose, r=0.137, z=None, colour="Olive", band=True):
    z = -r - 0.03 if z is None else z
    rings = [(y_nose, z, 0.04, 0.04, 2), (y_nose - 0.18, z, r * 0.55, r * 0.55, 2), (y_nose - 0.45, z, r * 0.9, r * 0.9, 2),
             (y_nose - 0.75, z, r, r, 2), (y_nose - 1.55, z, r, r, 2), (y_nose - 2.0, z, r * 0.55, r * 0.55, 2)]
    def bm(i, k):
        return "Yellow" if band and i == 2 else colour
    p.loft(rings, 8, colour, mat_fn=bm)
    return z


def build_weapons(col):
    stores = {}

    # Mk-82: 500 lb general purpose bomb with a conical tail and four fins
    p = Part()
    z = mk82_body(p, 1.02)
    p.loft([(-0.98, z, 0.075, 0.075, 2), (-1.22, z, 0.11, 0.11, 2)], 8, "Olive")
    fins_x(p, -0.9, -1.22, z, 0.07, 0.13, 0.012, "Olive")
    p.box((0, 0.36, -0.02), (0.03, 0.03, 0.02), "Metal")
    p.box((0, -0.0, -0.02), (0.03, 0.03, 0.02), "Metal")
    stores["MK82"] = (p, "Mk-82", "Mk-82 500 lb bomb", 241)

    # GBU-12: a Mk-82 with a laser seeker in front and big folding wings at the back
    p = Part()
    z = mk82_body(p, 0.95, band=False)
    p.loft([(1.62, z, 0.07, 0.07, 2), (1.55, z, 0.085, 0.085, 2), (1.0, z, 0.09, 0.09, 2), (0.9, z, 0.11, 0.11, 2)], 8, "Olive")
    p.disc_y((0, 1.625, z), 0.065, 8, "Lens", facing=1)
    fins_x(p, 1.45, 1.2, z, 0.08, 0.09, 0.01, "Olive")           # canards on the seeker
    p.loft([(-1.05, z, 0.075, 0.075, 2), (-1.45, z, 0.075, 0.075, 2)], 8, "Olive")
    fins_x(p, -1.0, -1.45, z, 0.07, 0.30, 0.012, "Olive", sweep=0.22)
    p.box((0, 0.36, -0.02), (0.03, 0.03, 0.02), "Metal")
    p.box((0, -0.0, -0.02), (0.03, 0.03, 0.02), "Metal")
    p.loft([(0.65, z, 0.142, 0.142, 2), (0.6, z, 0.142, 0.142, 2)], 8, "Yellow", cap0=False, cap1=False)
    stores["GBU12"] = (p, "GBU-12", "GBU-12 laser-guided bomb", 277)

    # AGM-65 Maverick on its launch rail
    p = Part()
    p.prism([(-0.07, 0.75, 0.0), (0.07, 0.75, 0.0), (0.07, -0.95, 0.0), (-0.07, -0.95, 0.0)], (0, 0, -0.14), "LightGrey")
    p.prism([(-0.05, 0.62, -0.14), (0.05, 0.62, -0.14), (0.05, -0.85, -0.14), (-0.05, -0.85, -0.14)], (0, 0, -0.04), "Metal")
    z, r = -0.34, 0.152
    p.loft([(1.32, z, 0.06, 0.06, 2), (1.25, z, r * 0.8, r * 0.8, 2), (1.1, z, r, r, 2), (-1.12, z, r, r, 2), (-1.17, z, r * 0.7, r * 0.7, 2)],
           8, "White")
    p.disc_y((0, 1.325, z), 0.06, 8, "Lens", facing=1)
    fins_x(p, 0.35, -0.75, z, r - 0.01, 0.2, 0.012, "White", sweep=0.45)     # long wings
    fins_x(p, -0.85, -1.12, z, r - 0.01, 0.17, 0.012, "White", sweep=0.1)    # tail fins
    p.loft([(0.95, z, r + 0.004, r + 0.004, 2), (0.88, z, r + 0.004, r + 0.004, 2)], 8, "Brown", cap0=False, cap1=False)
    stores["AGM65"] = (p, "AGM-65", "AGM-65 Maverick missile", 290)

    # LAU-68: pod of seven 2.75 inch rockets
    p = Part()
    z, r = -0.16, 0.135
    p.loft([(0.95, z, r * 0.85, r * 0.85, 2), (0.85, z, r, r, 2), (-0.75, z, r, r, 2), (-0.9, z, r * 0.85, r * 0.85, 2)], 10, "Olive")
    p.disc_y((0, 0.952, z), 0.03, 6, "Black", facing=1)
    for k in range(6):
        a = 2 * math.pi * k / 6
        p.disc_y((math.cos(a) * 0.075, 0.951, z + math.sin(a) * 0.075), 0.03, 6, "Black", facing=1)
    p.loft([(0.6, z, r + 0.003, r + 0.003, 2), (0.5, z, r + 0.003, r + 0.003, 2)], 10, "White", cap0=False, cap1=False)
    p.box((0, 0.25, -0.02), (0.03, 0.03, 0.02), "Metal")
    p.box((0, -0.11, -0.02), (0.03, 0.03, 0.02), "Metal")
    stores["LAU68"] = (p, "LAU-68", "LAU-68 rocket pod (7 rockets)", 250)

    # two AIM-9 Sidewinders on a twin rail
    p = Part()
    p.prism([(-0.08, 0.55, 0.0), (0.08, 0.55, 0.0), (0.08, -0.6, 0.0), (-0.08, -0.6, 0.0)], (0, 0, -0.2), "LightGrey")
    for sg in (-1, 1):
        # rail arm out to each side
        p.prism([(sg * 0.07, 0.45, -0.08), (sg * 0.07, -0.5, -0.08), (sg * 0.3, -0.5, -0.2), (sg * 0.3, 0.45, -0.2)], (0, 0, -0.05), "LightGrey")
        rx, rz, r = sg * 0.32, -0.33, 0.064
        p.loft([(1.55, rz, 0.02, 0.02, 2), (1.42, rz, r * 0.9, r * 0.9, 2), (-1.4, rz, r, r, 2)], 6, "LightGrey", x=rx)
        p.disc_y((rx, 1.551, rz), 0.02, 6, "Lens", facing=1)
        for k in range(4):
            a = math.pi / 4 + k * math.pi / 2
            c, s = math.cos(a), math.sin(a)
            for (yf, yb, span) in ((1.2, 1.0, 0.1), (-1.05, -1.38, 0.15)):
                pts = [(rx + c * r, yf, rz + s * r), (rx + c * (r + span), yf - 0.05, rz + s * (r + span)),
                       (rx + c * (r + span), yb, rz + s * (r + span)), (rx + c * r, yb, rz + s * r)]
                nx, nz = -s * 0.005, c * 0.005
                p.prism([(q[0] - nx, q[1], q[2] - nz) for q in pts], (2 * nx, 0, 2 * nz), "LightGrey")
    stores["AIM9X2"] = (p, "AIM-9 x2", "Two AIM-9 Sidewinder missiles", 240)

    # ALQ-131 electronic jamming pod: boxy with dark radomes at each end
    p = Part()
    z = -0.22
    p.loft([(1.4, z, 0.06, 0.06, 2), (1.25, z, 0.15, 0.16, 2.6), (1.05, z, 0.18, 0.19, 3), (-1.05, z, 0.18, 0.19, 3),
            (-1.25, z, 0.15, 0.16, 2.6), (-1.4, z, 0.06, 0.06, 2)], 10, "PodGrey",
           mat_fn=lambda i, k: "Radome" if i in (0, 4) else "PodGrey")
    p.box((0, 0.0, -0.02), (0.05, 0.6, 0.02), "Dark")
    stores["ECM"] = (p, "ALQ-131", "ALQ-131 jamming pod", 270)

    # targeting pod: a long round pod with a turning sensor ball at the front
    p = Part()
    z, r = -0.2, 0.155
    p.loft([(0.95, z, r, r, 2), (-0.95, z, r, r, 2), (-1.2, z, 0.06, 0.06, 2)], 10, "PodGrey")
    p.loft([(1.32, z, 0.04, 0.04, 2), (1.25, z, 0.11, 0.11, 2), (1.1, z, 0.15, 0.15, 2), (0.95, z, r, r, 2)], 10, "Dark",
           cap0=True, cap1=False)
    p.poly([(-0.07, 1.25, z - 0.03), (0.07, 1.25, z - 0.03), (0.06, 1.2, z - 0.12), (-0.06, 1.2, z - 0.12)], "Lens")
    p.prism([(-0.06, 0.5, 0.0), (0.06, 0.5, 0.0), (0.06, -0.4, 0.0), (-0.06, -0.4, 0.0)], (0, 0, -0.06), "Metal")
    stores["TGP"] = (p, "Target pod", "Targeting pod", 200)

    obs = {}
    for i, (key, (part, short, full, mass)) in enumerate(stores.items()):
        ob = part.to_object("W_" + key, col, location=(11.0 + i * 0.9, 0.0, 0.0))
        ob["store_id"] = key
        ob["short_name"] = short
        ob["full_name"] = full
        ob["mass_kg"] = mass
        obs[key] = ob
    return obs


def place_loadout(weapons, hp_col, preview_col):
    """Copies of the weapons hung on the hardpoints, so the .blend shows the default loadout.
    (The game builds its own loadout from the HP_xx "store" property; these copies are only a preview.)"""
    for hp in hp_col.objects:
        key = hp.get("store", "")
        if key and key in weapons:
            src = weapons[key]
            ob = bpy.data.objects.new("Loadout_%02d_%s" % (hp["station"], key), src.data)
            ob.location = hp.location
            preview_col.objects.link(ob)


def build_lights(col):
    for name, loc in [("Light_Tip_L", (-HALF_SPAN - 0.02, wing_le(TIP_X) - 0.6, wing_z(TIP_X) - 0.25)),
                      ("Light_Tip_R", (HALF_SPAN + 0.02, wing_le(TIP_X) - 0.6, wing_z(TIP_X) - 0.25)),
                      ("Light_Tail", (0.0, TAIL_Y - 0.05, 0.32)),
                      ("Light_Top", (0.0, -2.0, 1.08)),
                      ("Light_Bottom", (0.0, -1.0, -0.92)),
                      ("Light_Landing", (0.3, NOSE_Y - 2.4, -0.75))]:
        empty(name, loc, col, size=0.2, kind="SPHERE")


def main():
    # start from an empty file
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"

    def coll(name):
        c = bpy.data.collections.new(name)
        scene.collection.children.link(c)
        return c
    c_plane = coll("A10")
    c_hp = coll("Hardpoints")
    c_weap = coll("Weapons")
    c_load = coll("Loadout preview")
    c_misc = coll("Hinges and lights")

    build_body(c_plane)
    build_canopy(c_plane)
    build_gun(c_plane)
    build_wing(c_plane)
    surf, hinges = build_surfaces(c_plane)
    build_gear(c_plane)
    build_pylons(c_plane, c_hp)
    hinges["Canopy"] = (0.0, 3.68, 0.92)
    hinges["Gun"] = (GUN_X, NOSE_Y, GUN_Z)
    for k, v in hinges.items():
        empty("Hinge_" + k, v, c_misc, size=0.2)
    build_lights(c_misc)
    weapons = build_weapons(c_weap)
    place_loadout(weapons, c_hp, c_load)

    os.makedirs(os.path.dirname(OUT_BLEND), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=OUT_BLEND, compress=True)
    print("saved", OUT_BLEND)


if __name__ == "__main__":
    main()
