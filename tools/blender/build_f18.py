"""build_f18.py - builds the F/A-18E Super Hornet from scratch in Blender and saves models/f18/f18.blend.

Every shape here is made by this script (no one else's model is used).
    python -I tools/blender/build_f18.py            (with the "bpy" Python module)
    blender --background --python tools/blender/build_f18.py
Environment: F18_DETAIL=vita (low-poly, for the PS Vita) or pc (smoother, the default).
             F18_OUT=path.blend to save somewhere else.

Blender is X right, Y forward, Z up; metres. The ground under the wheels is at z = GROUND.
Parts (by object name, like the A-10's): F18_Body, F18_Wing, F18_Flap_L/R, F18_Aileron_L/R,
F18_Stab_L/R, F18_Rudder_L/R, F18_Canopy, F18_Glass, F18_Gear, F18_Pylons, F18_Hook, F18_Pilot.
Hinge_* empties: points the moving parts turn about. HP_01..HP_11 empties: hardpoints
(1 = left wing tip .. 11 = right wing tip), with a "store" property. Weapons collection: one
master of each store, hanging from its origin.
"""
import math
import os

import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
DETAIL = os.environ.get("F18_DETAIL", "pc")
HI = DETAIL != "vita"
GROUND = -2.0

# ring corners round the fuselage, steps between sections, corners of an airfoil
RING = 28 if HI else 12
SUB = 3 if HI else 1
FOIL = 12 if HI else 4


# --------------------------------------------------------------------------------------------
# materials (colours are given as sRGB 0..1, the way a paint chart shows them)
def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}


def mat(name, rgb, rough=0.55, metal=0.0, glass=False):
    if name in MATS:
        return MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    col = tuple(lin(x) for x in rgb) + (1.0,)
    m.diffuse_color = col
    m["game_colour"] = [int(round(x * 255)) for x in rgb]
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = col
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metal
    if glass:
        bsdf.inputs["Alpha"].default_value = 0.35
        bsdf.inputs["Roughness"].default_value = 0.05
        try:
            m.surface_render_method = "BLENDED"
        except Exception:
            pass
    MATS[name] = m
    return m


def setup_mats():
    mat("F18_Top", (0.43, 0.46, 0.49))        # dark ghost grey, upper surfaces
    mat("F18_Under", (0.60, 0.63, 0.66))      # light ghost grey, sides and belly
    mat("F18_Radome", (0.50, 0.52, 0.54))
    mat("F18_Dark", (0.08, 0.08, 0.09), rough=0.9)       # intake mouths, nozzle insides
    mat("F18_Metal", (0.30, 0.30, 0.31), rough=0.45, metal=0.6)  # nozzles
    mat("F18_Frame", (0.20, 0.21, 0.22))
    mat("F18_Glass", (0.62, 0.62, 0.52), glass=True)    # gold-tinted canopy
    mat("F18_Tyre", (0.05, 0.05, 0.05), rough=0.95)
    mat("F18_GearWhite", (0.86, 0.86, 0.84))
    mat("F18_Hook", (0.85, 0.75, 0.15))
    mat("F18_Helmet", (0.75, 0.76, 0.72))
    mat("F18_Seat", (0.15, 0.15, 0.13))
    mat("F18_Light_Red", (0.9, 0.1, 0.1))
    mat("F18_Light_Green", (0.1, 0.85, 0.2))
    # stores
    mat("ST_White", (0.88, 0.88, 0.86))
    mat("ST_Olive", (0.36, 0.38, 0.28))
    mat("ST_Grey", (0.62, 0.64, 0.66))
    mat("ST_Band_Yellow", (0.92, 0.78, 0.15))
    mat("ST_Band_Brown", (0.45, 0.30, 0.15))
    mat("ST_Seeker", (0.15, 0.17, 0.2), rough=0.2)


# --------------------------------------------------------------------------------------------
class MB:
    """A small mesh builder: corners and faces (with a material name and smooth flag)."""

    def __init__(self):
        self.v = []
        self.f = []

    def add(self, p):
        self.v.append(Vector(p))
        return len(self.v) - 1

    def face(self, idx, m, smooth=False):
        self.f.append((list(idx), m, smooth))

    def extend(self, other):
        off = len(self.v)
        self.v += [p.copy() for p in other.v]
        self.f += [([i + off for i in idx], m, s) for idx, m, s in other.f]

    def mirrored(self):
        o = MB()
        o.v = [Vector((-p.x, p.y, p.z)) for p in self.v]
        o.f = [(list(reversed(idx)), m, s) for idx, m, s in self.f]
        return o

    def transformed(self, mtx):
        o = MB()
        o.v = [mtx @ p for p in self.v]
        o.f = [(list(idx), m, s) for idx, m, s in self.f]
        if mtx.determinant() < 0:
            o.f = [(list(reversed(idx)), m, s) for idx, m, s in o.f]
        return o

    def obj(self, name, coll, two_tone=False, recalc=True):
        names = []
        for _, m, _ in self.f:
            if m not in names:
                names.append(m)
        if two_tone:
            for extra in ("F18_Top", "F18_Under"):
                if extra not in names:
                    names.append(extra)
        me = bpy.data.meshes.new(name)
        me.from_pydata([tuple(p) for p in self.v], [], [idx for idx, _, _ in self.f])
        for n in names:
            me.materials.append(MATS[n])
        for poly, (_, m, s) in zip(me.polygons, self.f):
            poly.material_index = names.index(m)
            poly.use_smooth = s
        me.validate()
        me.update()
        ob = bpy.data.objects.new(name, me)
        coll.objects.link(ob)
        import bmesh
        bm = bmesh.new()
        bm.from_mesh(me)
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
        if recalc:
            bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bmesh.ops.triangulate(bm, faces=bm.faces)
        for e in bm.edges:
            if len(e.link_faces) == 2 and e.calc_face_angle(0.0) > math.radians(55):
                e.smooth = False
        if two_tone:
            top = names.index("F18_Top")
            under = names.index("F18_Under")
            for f in bm.faces:
                if f.material_index in (top, under):
                    c = f.calc_center_median()
                    if two_tone == "panel":
                        # wings, fins and tails: the dark grey everywhere but the undersides
                        f.material_index = top if f.normal.z > -0.5 else under
                    else:
                        f.material_index = top if (f.normal.z > -0.2 and c.z > -0.3) else under
        bm.to_mesh(me)
        bm.free()
        me.update()
        return ob


def lerp(a, b, t):
    return a + (b - a) * t


def catmull(p0, p1, p2, p3, t):
    t2, t3 = t * t, t * t * t
    return 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3)


def refine(sections, sub, smooth_keys=True):
    """More sections between the given ones (each a tuple of numbers), along a smooth curve."""
    if sub <= 1:
        return list(sections)
    out = []
    n = len(sections)
    for i in range(n - 1):
        for k in range(sub):
            t = k / sub
            row = []
            for j in range(len(sections[0])):
                p0 = sections[max(i - 1, 0)][j]
                p1 = sections[i][j]
                p2 = sections[i + 1][j]
                p3 = sections[min(i + 2, n - 1)][j]
                v = catmull(p0, p1, p2, p3, t) if smooth_keys else lerp(p1, p2, t)
                lo, hi = min(p1, p2), max(p1, p2)
                row.append(min(max(v, lo - 0.02 * abs(hi - lo) - 1e-6), hi + 0.02 * abs(hi - lo) + 1e-6))
            out.append(tuple(row))
    out.append(tuple(sections[-1]))
    return out


def ring_pts(y, w, zt, zb, zc, n, N, upper_only=False):
    pts = []
    steps = N if not upper_only else N // 2
    for i in range(steps + (1 if upper_only else 0)):
        t = (math.pi * i / steps) if upper_only else (2 * math.pi * i / N)
        c, s = math.cos(t), math.sin(t)
        if abs(c) < 1e-9:
            c = 0.0
        if abs(s) < 1e-9:
            s = 0.0
        x = w * math.copysign(abs(c) ** (2.0 / n), c)
        h = zt if s >= 0 else zb
        z = zc + h * math.copysign(abs(s) ** (2.0 / n), s)
        pts.append(Vector((x, y, z)))
    return pts


def loft(mb, rings, m, smooth=True, cap_front=True, cap_back=True, closed=True, front_mat=None, back_mat=None):
    """Join rings of the same size with quads; rings go from the front to the back."""
    idx = [[mb.add(p) for p in r] for r in rings]
    N = len(rings[0])
    span = N if closed else N - 1
    for a, b in zip(idx[:-1], idx[1:]):
        for i in range(span):
            j = (i + 1) % N
            mb.face([a[i], a[j], b[j], b[i]], m, smooth)
    if cap_front:
        mb.face(list(reversed(idx[0])), front_mat or m)
    if cap_back:
        mb.face(idx[-1], back_mat or m)
    return idx


# --------------------------------------------------------------------------------------------
# airfoils and flat panels
def foil(nc):
    """(chord fraction, thickness fraction) round an airfoil, starting at the leading edge going
    over the top. Thickness is half the full thickness at that point (-1..1 times)."""
    if nc <= 4:
        return [(0.0, 0.0), (0.35, 1.0), (1.0, 0.0), (0.35, -1.0)]
    half = nc // 2
    top = []
    for i in range(half):
        u = (1 - math.cos(math.pi * i / half)) / 2
        t = 2.0 * (1.4845 * math.sqrt(max(u, 0)) - 0.63 * u - 1.758 * u * u + 1.4215 * u ** 3 - 0.5075 * u ** 4)
        top.append((u, max(t, 0.0)))
    pts = top + [(1.0, 0.0)]
    pts += [(u, -t) for (u, t) in reversed(top[1:])]
    return pts


def section(le, te, up, thick, prof):
    return [le.lerp(te, u) + up * (t * thick / 2) for (u, t) in prof]


def panel(mb, root_le, root_te, tip_le, tip_te, up, tr, tt, m, prof=None, cap_root=True, cap_tip=True, smooth=False):
    """A wing-like slab between a root and a tip section (points as Vectors). up: the way its
    thickness points; tr/tt: full thickness at the root and the tip, in metres."""
    prof = prof or foil(FOIL)
    smooth = smooth or HI
    r = section(root_le, root_te, up, tr, prof)
    t = section(tip_le, tip_te, up, tt, prof)
    loft(mb, [r, t], m, smooth=smooth, cap_front=cap_root, cap_back=cap_tip)


def plan_at(x, root_x, tip_x, rle, rte, tle, tte):
    t = (x - root_x) / (tip_x - root_x)
    return lerp(rle, tle, t), lerp(rte, tte, t)


def cyl(mb, a, b, ra, rb, n, m, caps=True, smooth=True, cap_mat=None):
    """A tube from point a to point b, radius ra at a and rb at b."""
    a, b = Vector(a), Vector(b)
    ax = (b - a).normalized()
    ref = Vector((0, 0, 1)) if abs(ax.z) < 0.9 else Vector((1, 0, 0))
    u = ax.cross(ref).normalized()
    v = ax.cross(u).normalized()
    ra_ = [a + (u * math.cos(2 * math.pi * i / n) + v * math.sin(2 * math.pi * i / n)) * ra for i in range(n)]
    rb_ = [b + (u * math.cos(2 * math.pi * i / n) + v * math.sin(2 * math.pi * i / n)) * rb for i in range(n)]
    loft(mb, [ra_, rb_], m, smooth=smooth, cap_front=caps, cap_back=caps, front_mat=cap_mat, back_mat=cap_mat)


def box(mb, c, s, m, rot=None):
    c = Vector(c)
    hx, hy, hz = s[0] / 2, s[1] / 2, s[2] / 2
    pts = [Vector((x, y, z)) for x in (-hx, hx) for y in (-hy, hy) for z in (-hz, hz)]
    if rot is not None:
        pts = [rot @ p for p in pts]
    i = [mb.add(c + p) for p in pts]
    for f in ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)):
        mb.face([i[k] for k in f], m)


def prism(mb, outline, z0, z1, m, side_m=None):
    """A flat slab: outline (x, y) points (counter-clockwise seen from above) from z0 up to z1."""
    lo = [mb.add((x, y, z0)) for x, y in outline]
    hi = [mb.add((x, y, z1)) for x, y in outline]
    mb.face(list(reversed(lo)), m)
    mb.face(hi, m)
    n = len(outline)
    for k in range(n):
        j = (k + 1) % n
        mb.face([lo[k], lo[j], hi[j], hi[k]], side_m or m)


# --------------------------------------------------------------------------------------------
# the airframe
# fuselage sections: y, half width, height above, depth below, centre height, squareness
FUSE = [
    (9.00, 0.02, 0.02, 0.02, -0.14, 2.0),
    (8.60, 0.17, 0.17, 0.17, -0.13, 2.0),
    (7.90, 0.33, 0.33, 0.35, -0.10, 2.1),
    (6.90, 0.48, 0.47, 0.53, -0.05, 2.3),
    (5.90, 0.58, 0.55, 0.64, -0.01, 2.5),
    (4.90, 0.64, 0.57, 0.71, 0.00, 2.7),
    (3.70, 0.70, 0.58, 0.75, 0.00, 2.9),
    (2.70, 0.78, 0.60, 0.77, 0.00, 3.0),
    (1.90, 0.88, 0.90, 0.79, 0.00, 3.0),
    (1.00, 1.00, 0.88, 0.79, 0.00, 3.2),
    (0.00, 1.10, 0.84, 0.78, 0.00, 3.4),
    (-1.50, 1.16, 0.78, 0.75, 0.00, 3.6),
    (-3.00, 1.16, 0.72, 0.70, 0.00, 3.6),
    (-4.50, 1.12, 0.65, 0.62, 0.00, 3.4),
    (-6.00, 1.06, 0.57, 0.55, 0.00, 3.2),
    (-7.10, 1.00, 0.50, 0.50, 0.00, 3.0),
    (-7.60, 0.96, 0.46, 0.46, 0.00, 3.0),
]
NOZ_X, NOZ_Y0, NOZ_Y1 = 0.54, -7.55, -8.75

WING_RX, WING_TX = 0.9, 6.30          # root (inside the body) and tip, along x
WING_RLE, WING_RTE = 0.30, -3.95
WING_TLE = WING_RLE - (WING_TX - WING_RX) * math.tan(math.radians(20))
WING_TTE = WING_TLE - 1.65
WING_Z = 0.02
FLAP_X0, FLAP_X1, AIL_X1 = 1.25, 3.90, 5.95
HINGE_U = 0.74                        # flaps and ailerons hinge at 74% of the chord

TAIL_X, TAIL_Z, TAIL_CANT, TAIL_SPAN = 1.02, 0.32, 20.0, 2.55
TAIL_RLE, TAIL_RTE = -3.75, -6.95
TAIL_TLE = TAIL_RLE - TAIL_SPAN * math.tan(math.radians(36))
TAIL_TTE = TAIL_TLE - 1.05
RUD_U, RUD_S0, RUD_S1 = 0.66, 0.12, 0.62

STAB_RX, STAB_TX, STAB_Z = 1.05, 3.45, -0.08
STAB_RLE, STAB_RTE, STAB_TLE, STAB_TTE = -5.95, -8.45, -7.85, -8.72
STAB_PIVOT_Y = -7.25


def body():
    mb = MB()
    secs = refine(FUSE, SUB)
    rings = [ring_pts(y, w, zt, zb, zc, n, RING) for (y, w, zt, zb, zc, n) in secs]
    loft(mb, rings, "F18_Under", smooth=HI, cap_front=True, cap_back=True, back_mat="F18_Dark")
    # radome: repaint the first faces
    nr = RING * max(1, int(len(rings) * 0.13))
    for k in range(min(nr, len(mb.f))):
        idx, _, s = mb.f[k]
        if all(mb.v[i].y > 7.0 for i in idx):
            mb.f[k] = (idx, "F18_Radome", s)

    # leading-edge extensions (LEX): the big flat strakes from the cockpit to the wing
    lex_out = [(0.42, 5.55), (0.62, 4.9), (0.86, 4.1), (1.12, 3.2), (1.40, 2.25), (1.70, 1.30), (2.02, 0.35),
               (2.25, -0.35)]
    if not HI:
        lex_out = lex_out[::2] + [lex_out[-1]]
    outline = [(0.30, -0.6)] + [(0.30, lex_out[0][1])] + lex_out  # clockwise from above on the right side
    outline = list(reversed(outline))
    lex = MB()
    prism(lex, outline, 0.06, 0.15, "F18_Top", side_m="F18_Under")
    mb.extend(lex)
    mb.extend(lex.mirrored())

    # intakes: raked rectangular mouths under the LEX, ducts running back into the body
    it = MB()
    x0, x1, zt, zb = 0.74, 1.36, 0.02, -0.82
    front = [(x0, 2.55, zt), (x1, 2.80, zt), (x1, 2.40, zb), (x0, 2.20, zb)]
    back = [(x0 - 0.15, -1.6, zt), (x1 - 0.05, -1.6, zt + 0.05), (x1 - 0.05, -1.6, zb + 0.15), (x0 - 0.15, -1.6, zb + 0.1)]
    lip = 0.06
    inner = [(x0 + lip, front[0][1] - 0.08, zt - lip), (x1 - lip, front[1][1] - 0.08, zt - lip),
             (x1 - lip, front[2][1] - 0.08, zb + lip), (x0 + lip, front[3][1] - 0.08, zb + lip)]
    f = [it.add(p) for p in front]
    b = [it.add(p) for p in back]
    n_ = [it.add(p) for p in inner]
    for k in range(4):
        j = (k + 1) % 4
        it.face([f[k], b[k], b[j], f[j]], "F18_Under")
        it.face([f[j], n_[j], n_[k], f[k]], "F18_Under")   # the lip
    it.face(list(reversed(n_)), "F18_Dark")
    it.face(b, "F18_Under")
    # splitter plate gap (dark strip between intake and body)
    box(it, (x0 - 0.02, 1.6, (zt + zb) / 2), (0.04, 1.6, 0.7), "F18_Dark")
    mb.extend(it)
    mb.extend(it.mirrored())

    # dorsal hump fairing behind the canopy, gun ports, aerials
    box(mb, (0.0, 7.05, 0.38), (0.10, 0.18, 0.06), "F18_Dark")    # M61 gun muzzle
    box(mb, (0.0, 6.70, 0.42), (0.14, 0.30, 0.05), "F18_Dark")    # gun gas vents
    box(mb, (0.0, -1.2, 0.86), (0.03, 0.35, 0.18), "F18_Under")   # blade aerial
    box(mb, (0.0, -0.5, -0.80), (0.03, 0.30, 0.14), "F18_Under")  # belly aerial

    # engine nozzles
    nz = MB()
    n = 16 if HI else 8
    for side in (-1, 1):
        cx = side * NOZ_X
        outer0 = [Vector((cx + 0.47 * math.cos(2 * math.pi * i / n), NOZ_Y0, 0.47 * math.sin(2 * math.pi * i / n))) for i in range(n)]
        outer1 = []
        for i in range(n):
            r = 0.42 if (i % 2 == 0 or not HI) else 0.40   # nozzle petals
            outer1.append(Vector((cx + r * math.cos(2 * math.pi * i / n), NOZ_Y1, r * math.sin(2 * math.pi * i / n))))
        inner1 = [Vector((cx + (p.x - cx) * 0.86, NOZ_Y1, p.z * 0.86)) for p in outer1]
        deep = [Vector((cx + (p.x - cx) * 0.80, NOZ_Y1 + 0.55, p.z * 0.80)) for p in outer1]
        idx = loft(nz, [outer0, outer1, inner1, deep], "F18_Metal", smooth=HI, cap_front=True, cap_back=True,
                   back_mat="F18_Dark")
        # paint the inside dark
        for k, (fi, m, s) in enumerate(nz.f):
            if all(nz.v[q].y < NOZ_Y1 + 0.6 and (Vector((nz.v[q].x - cx, 0, nz.v[q].z)).length < 0.375) for q in fi):
                nz.f[k] = (fi, "F18_Dark", s)
    mb.extend(nz)
    # boat-tail fairing between the nozzles ("stinger")
    box(mb, (0.0, -8.0, 0.05), (0.32, 0.9, 0.22), "F18_Under")
    return mb


def wing():
    """Fixed wing (without the flaps and ailerons), right side; mirrored by the caller."""
    mb = MB()
    up = Vector((0, 0, 1))
    pts = [WING_RX, FLAP_X0, FLAP_X1, AIL_X1, WING_TX]
    if HI:
        pts = sorted(set(pts + [2.6, 4.9]))
    rle, rte, tle, tte = WING_RLE, WING_RTE, WING_TLE, WING_TTE

    def thick(x):
        return lerp(0.24, 0.10, (x - WING_RX) / (WING_TX - WING_RX))

    for xa, xb in zip(pts[:-1], pts[1:]):
        la, ta = plan_at(xa, WING_RX, WING_TX, rle, rte, tle, tte)
        lb, tb = plan_at(xb, WING_RX, WING_TX, rle, rte, tle, tte)
        has_surface = FLAP_X0 <= xa < AIL_X1
        ua = HINGE_U if has_surface else 1.0
        # dog-tooth: the leading edge steps forward a little outboard of the fold
        dog_a = 0.12 if xa >= 4.05 else 0.0
        dog_b = 0.12 if xb >= 4.05 else 0.0
        A_le = Vector((xa, la + dog_a, WING_Z))
        A_te = Vector((xa, la + (ta - la) * ua, WING_Z))
        B_le = Vector((xb, lb + dog_b, WING_Z))
        B_te = Vector((xb, lb + (tb - lb) * ua, WING_Z))
        prof = foil(FOIL)
        if ua < 1.0:
            # cut the airfoil at the hinge: keep only points in front of it, ending in a flat back
            prof = [(u / ua, t) for (u, t) in prof if u <= ua + 1e-6]
            prof = [(0.0, 0.0)] + [(u, t) for (u, t) in prof if u > 0] if prof[0][0] != 0.0 else prof
            tops = [(u, t) for (u, t) in prof if t >= 0]
            bots = [(u, t) for (u, t) in prof if t < 0]
            tops.sort()
            bots.sort(reverse=True)
            prof = tops + [(1.0, 0.25), (1.0, -0.25)] + bots
            prof = [p for k, p in enumerate(prof) if k == 0 or p != prof[k - 1]]
        panel(mb, A_le, A_te, B_le, B_te, up, thick(xa) * (1 if ua == 1 else 1), thick(xb), "F18_Top", prof=prof)
    # wing-tip missile rail
    tl, tt = plan_at(WING_TX, WING_RX, WING_TX, rle, rte, tle, tte)
    box(mb, (WING_TX + 0.05, (tl + tt) / 2 + 0.1, WING_Z), (0.10, (tl - tt) * 0.95, 0.10), "F18_Under")
    return mb


def surface(x0, x1, mname="F18_Top"):
    """A trailing-edge flap or aileron from x0 to x1 (right side)."""
    mb = MB()
    la, ta = plan_at(x0, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)
    lb, tb = plan_at(x1, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)

    def thick(x):
        return lerp(0.24, 0.10, (x - WING_RX) / (WING_TX - WING_RX)) * 0.25

    up = Vector((0, 0, 1))
    A_le = Vector((x0 + 0.02, la + (ta - la) * HINGE_U - 0.01, WING_Z))
    A_te = Vector((x0 + 0.02, ta, WING_Z))
    B_le = Vector((x1 - 0.02, lb + (tb - lb) * HINGE_U - 0.01, WING_Z))
    B_te = Vector((x1 - 0.02, tb, WING_Z))
    prof = [(0.0, 1.0), (1.0, 0.0), (0.0, -1.0)] if not HI else [(0.0, 1.0), (0.45, 0.6), (1.0, 0.0), (0.45, -0.6), (0.0, -1.0)]
    panel(mb, A_le, A_te, B_le, B_te, up, thick(x0), thick(x1), mname, prof=prof)
    hinge = Vector(((x0 + x1) / 2, (A_le.y + B_le.y) / 2, WING_Z))
    return mb, hinge, (A_le, B_le)


def tail_frame(side):
    cant = math.radians(TAIL_CANT) * side
    span = Vector((math.sin(cant), 0, math.cos(cant)))
    up = Vector((math.cos(cant), 0, -math.sin(cant)))
    base = Vector((TAIL_X * side, 0, TAIL_Z))
    return base, span, up


def tail(side):
    """Fixed fin, without the rudder."""
    mb = MB()
    base, span, up = tail_frame(side)

    def at(s, u_from, u_to):
        le = lerp(TAIL_RLE, TAIL_TLE, s)
        te = lerp(TAIL_RTE, TAIL_TTE, s)
        p = base + span * (s * TAIL_SPAN)
        return (Vector((p.x, lerp(le, te, u_from), p.z)), Vector((p.x, lerp(le, te, u_to), p.z)))

    def th(s):
        return lerp(0.20, 0.08, s)

    cuts = [0.0, RUD_S0, RUD_S1, 1.0]
    for sa, sb in zip(cuts[:-1], cuts[1:]):
        has_rud = RUD_S0 <= sa < RUD_S1
        u1 = RUD_U if has_rud else 1.0
        a = at(sa, 0, u1)
        b = at(sb, 0, u1)
        prof = foil(FOIL)
        if has_rud:
            tops = sorted([(u / u1, t) for (u, t) in prof if t >= 0 and u <= u1])
            bots = sorted([(u / u1, t) for (u, t) in prof if t < 0 and u <= u1], reverse=True)
            prof = tops + [(1.0, 0.25), (1.0, -0.25)] + bots
        panel(mb, a[0], a[1], b[0], b[1], up, th(sa), th(sb), "F18_Top", prof=prof)
    # anti-collision light on top
    return mb


def rudder(side):
    mb = MB()
    base, span, up = tail_frame(side)

    def at(s):
        le = lerp(TAIL_RLE, TAIL_TLE, s)
        te = lerp(TAIL_RTE, TAIL_TTE, s)
        p = base + span * (s * TAIL_SPAN)
        return Vector((p.x, lerp(le, te, RUD_U) - 0.01, p.z)), Vector((p.x, te, p.z))

    a0, a1 = at(RUD_S0 + 0.01)
    b0, b1 = at(RUD_S1 - 0.01)
    prof = [(0.0, 1.0), (1.0, 0.0), (0.0, -1.0)]
    panel(mb, a0, a1, b0, b1, up, 0.05, 0.035, "F18_Top", prof=prof)
    hinge = (a0 + b0) / 2
    return mb, hinge, (a0, b0)


def stab(side):
    mb = MB()
    dz = math.tan(math.radians(-2.5)) * (STAB_TX - STAB_RX)
    r_le = Vector((STAB_RX, STAB_RLE, STAB_Z))
    r_te = Vector((STAB_RX, STAB_RTE, STAB_Z))
    # dog-tooth near the root, like the real one
    t_le = Vector((STAB_TX, STAB_TLE, STAB_Z + dz))
    t_te = Vector((STAB_TX, STAB_TTE, STAB_Z + dz))
    mid_x = STAB_RX + 0.75
    ml, mt = plan_at(mid_x, STAB_RX, STAB_TX, STAB_RLE, STAB_RTE, STAB_TLE, STAB_TTE)
    m_le = Vector((mid_x, ml + 0.18, STAB_Z + dz * 0.31))
    m_le2 = Vector((mid_x, ml, STAB_Z + dz * 0.31))
    m_te = Vector((mid_x, mt, STAB_Z + dz * 0.31))
    up = Vector((0, 0, 1))
    panel(mb, r_le, r_te, m_le2, m_te, up, 0.16, 0.12, "F18_Top")
    panel(mb, m_le, m_te, t_le, t_te, up, 0.12, 0.06, "F18_Top")
    o = mb if side > 0 else mb.mirrored()
    hinge = Vector((side * STAB_RX, STAB_PIVOT_Y, STAB_Z))
    return o, hinge


def canopy_parts():
    """Windscreen (fixed glass), canopy bubble (moves, hinged at the back) and their frames."""
    sill = 0.50
    # y, half width, height above the sill
    ws = [(5.55, 0.06, 0.02), (5.20, 0.40, 0.22), (4.85, 0.52, 0.42), (4.55, 0.56, 0.55)]
    cp = [(4.55, 0.56, 0.55), (4.10, 0.58, 0.64), (3.60, 0.58, 0.66), (3.00, 0.55, 0.60), (2.50, 0.50, 0.50),
          (2.10, 0.44, 0.42), (1.80, 0.36, 0.38)]
    n = 16 if HI else 6
    sub = 3 if HI else 1

    def rings(secs, scale=1.0):
        out = []
        for (y, w, h) in refine(secs, sub):
            r = ring_pts(y, w * scale, h * scale, 0.0, sill, 2.4, 2 * n, upper_only=True)
            out.append(r)
        return out

    glass = MB()
    loft(glass, rings(ws), "F18_Glass", smooth=HI, cap_front=False, cap_back=False, closed=False)
    can = MB()
    loft(can, rings(cp), "F18_Glass", smooth=HI, cap_front=False, cap_back=False, closed=False)
    # canopy floor so the bubble is a closed shell for the normals; dark sill rails
    for side in (-1, 1):
        box(can, (side * 0.56, 3.2, sill + 0.02), (0.05, 2.8, 0.06), "F18_Frame")
    # frames: the bow between windscreen and canopy, and the canopy's aft frame
    fr = MB()
    for y, w, h in ((4.55, 0.565, 0.555),):
        r0 = ring_pts(y + 0.035, w * 1.015, h * 1.015, 0.0, sill, 2.4, 2 * n, upper_only=True)
        r1 = ring_pts(y - 0.035, w * 1.015, h * 1.015, 0.0, sill, 2.4, 2 * n, upper_only=True)
        loft(fr, [r0, r1], "F18_Frame", smooth=False, cap_front=True, cap_back=True, closed=False)
    hinge = Vector((0.0, 1.9, sill + 0.15))
    return glass, fr, can, hinge


def pilot():
    mb = MB()
    # ejection seat (headbox and back) and a helmeted pilot
    box(mb, (0, 3.02, 0.62), (0.46, 0.28, 0.50), "F18_Seat")
    box(mb, (0, 3.04, 0.94), (0.34, 0.20, 0.18), "F18_Seat")
    cyl(mb, (0, 3.35, 0.55), (0, 3.30, 0.82), 0.20, 0.17, 8, "F18_Frame")  # torso
    n = 12 if HI else 6
    # helmet: a squashed sphere from rings
    rings = []
    for k in range(1, 6):
        a = math.pi * k / 6
        rings.append([Vector((0.13 * math.sin(a) * math.cos(2 * math.pi * i / n), 3.36 + 0.14 * math.sin(a) * math.sin(2 * math.pi * i / n), 0.98 + 0.15 * math.cos(a))) for i in range(n)])
    top = mb.add((0, 3.36, 1.13))
    bot = mb.add((0, 3.36, 0.83))
    idx = loft(mb, rings, "F18_Helmet", smooth=True, cap_front=False, cap_back=False)
    for i in range(n):
        j = (i + 1) % n
        mb.face([top, idx[0][j], idx[0][i]], "F18_Helmet", True)
        mb.face([bot, idx[-1][i], idx[-1][j]], "F18_Helmet", True)
    box(mb, (0, 3.49, 0.97), (0.20, 0.04, 0.08), "ST_Seeker")  # visor
    return mb


def gear():
    mb = MB()
    nw = 14 if HI else 8
    # nose gear: twin wheels, strut, catapult launch bar
    box(mb, (0, 5.55, -0.95), (0.10, 0.10, 0.75), "F18_GearWhite")
    cyl(mb, (0, 5.62, -1.30), (0, 5.70, -1.62), 0.06, 0.06, 8, "F18_Metal")
    for sx in (-0.17, 0.17):
        cyl(mb, (sx - 0.08, 5.72, -1.72), (sx + 0.08, 5.72, -1.72), 0.28, 0.28, nw, "F18_Tyre", cap_mat="F18_GearWhite")
    cyl(mb, (0, 5.65, -1.55), (0, 6.35, -1.80), 0.035, 0.03, 6, "F18_GearWhite")   # launch bar
    box(mb, (0, 5.45, -0.60), (0.30, 0.9, 0.02), "F18_GearWhite")                 # nose door
    # main gear: legs from the body sides, single big wheels
    for side in (-1, 1):
        top = Vector((side * 1.05, -0.55, -0.55))
        mid = Vector((side * 1.45, -0.85, -1.25))
        axle = Vector((side * 1.56, -0.95, -1.60))
        cyl(mb, top, mid, 0.09, 0.08, 8, "F18_GearWhite")
        cyl(mb, mid, axle, 0.07, 0.07, 8, "F18_Metal")
        cyl(mb, (side * 1.20, 0.1, -0.70), mid, 0.04, 0.04, 6, "F18_GearWhite")   # drag brace
        cyl(mb, axle + Vector((-0.13, 0, 0)), axle + Vector((0.13, 0, 0)), 0.40, 0.40, nw, "F18_Tyre", cap_mat="F18_GearWhite")
        box(mb, (side * 1.20, -0.7, -0.95), (0.02, 1.1, 0.6), "F18_GearWhite")     # gear door
    return mb


def hook():
    mb = MB()
    a = Vector((0, -6.35, -0.50))
    b = Vector((0, -7.95, -0.58))
    cyl(mb, a, b, 0.06, 0.05, 8 if HI else 6, "F18_Hook")
    box(mb, (0, -8.05, -0.60), (0.14, 0.22, 0.10), "F18_Dark")
    return mb, a


def pylons():
    mb = MB()
    for x, length in ((2.55, 1.9), (3.85, 1.7), (5.05, 1.5)):
        l, t = plan_at(x, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)
        cy = l - (l - t) * 0.42
        for side in (-1, 1):
            # the Super Hornet's pylons are toed out a few degrees
            rot = Matrix.Rotation(math.radians(-4 * side), 3, "Z")
            box(mb, (side * x, cy, WING_Z - 0.26), (0.10, length, 0.42), "F18_Under", rot=rot)
    box(mb, (0, -1.0, -0.88), (0.12, 2.0, 0.22), "F18_Under")   # centreline
    return mb


# --------------------------------------------------------------------------------------------
# weapons and tanks: each hangs from its origin (top centre), pointing +y
def fins(mb, y, r, span, chord, m, n=4, rot0=45):
    for k in range(n):
        a = math.radians(rot0 + 360 * k / n)
        d = Vector((math.cos(a), 0, math.sin(a)))
        u = Vector((-math.sin(a), 0, math.cos(a)))
        root = Vector((0, y, -r)) - Vector((0, 0, -r)) + Vector((0, 0, -r)) + d * r
        le0 = Vector((0, y, -r)) + d * r
        te0 = le0 + Vector((0, -chord, 0))
        le1 = Vector((0, y, -r)) + d * (r + span) + Vector((0, -chord * 0.6, 0))
        te1 = Vector((0, y - chord, -r)) + d * (r + span)
        panel(mb, le0, te0, le1, te1, u, 0.02, 0.01, m, prof=[(0.0, 0.0), (0.5, 1.0), (1.0, 0.0), (0.5, -1.0)])


def store_aim9():
    mb = MB()
    r, L = 0.064, 2.9
    n = 10 if HI else 6
    cyl(mb, (0, 1.45, -r), (0, -1.45, -r), r, r, n, "ST_White")
    cyl(mb, (0, 1.45, -r), (0, 1.58, -r), r, 0.02, n, "ST_Seeker", caps=False)
    box(mb, (0, 0.2, 0.0), (0.04, 1.4, 0.06), "ST_White")
    fins(mb, -1.0, r, 0.16, 0.38, "ST_White")
    fins(mb, 0.95, r, 0.05, 0.25, "ST_White")
    cyl(mb, (0, 1.05, -r), (0, 0.95, -r), r * 1.01, r * 1.01, n, "ST_Band_Yellow", caps=False)
    return mb


def store_aim120():
    mb = MB()
    r = 0.09
    n = 10 if HI else 6
    cyl(mb, (0, 1.6, -r), (0, -2.05, -r), r, r, n, "ST_White")
    cyl(mb, (0, 1.6, -r), (0, 1.95, -r), r, 0.02, n, "ST_White", caps=False)
    fins(mb, 0.1, r, 0.14, 0.40, "ST_White")
    fins(mb, -1.7, r, 0.17, 0.33, "ST_White")
    cyl(mb, (0, 1.25, -r), (0, 1.15, -r), r * 1.01, r * 1.01, n, "ST_Band_Yellow", caps=False)
    cyl(mb, (0, 0.6, -r), (0, 0.5, -r), r * 1.01, r * 1.01, n, "ST_Band_Brown", caps=False)
    return mb


def store_gbu12():
    mb = MB()
    r = 0.14
    n = 10 if HI else 6
    cyl(mb, (0, 0.9, -r - 0.05), (0, -1.0, -r - 0.05), r, r * 0.8, n, "ST_Olive")
    cyl(mb, (0, 0.9, -r - 0.05), (0, 1.35, -r - 0.05), r, 0.06, n, "ST_Olive", caps=False)
    cyl(mb, (0, 1.35, -r - 0.05), (0, 1.75, -r - 0.05), 0.06, 0.06, n, "ST_Olive")   # guidance kit
    cyl(mb, (0, 1.75, -r - 0.05), (0, 1.85, -r - 0.05), 0.06, 0.07, n, "ST_Seeker")
    fins(mb, -0.6, r * 0.8, 0.22, 0.55, "ST_Olive")
    fins(mb, 1.6, 0.06, 0.07, 0.15, "ST_Olive", rot0=0)
    cyl(mb, (0, 0.75, -r - 0.05), (0, 0.65, -r - 0.05), r * 1.01, r * 1.01, n, "ST_Band_Yellow", caps=False)
    box(mb, (0, 0.0, -0.02), (0.05, 0.7, 0.08), "ST_Olive")
    return mb


def store_tank():
    mb = MB()
    r = 0.34
    n = 14 if HI else 8
    secs = [(2.4, 0.03), (2.0, 0.20), (1.3, 0.33), (0.0, r), (-1.2, 0.32), (-1.9, 0.20), (-2.3, 0.05)]
    rings = [[Vector((r_ * math.cos(2 * math.pi * i / n), y, -r - 0.04 + r_ * math.sin(2 * math.pi * i / n))) for i in range(n)] for (y, r_) in refine(secs, 2 if HI else 1)]
    loft(mb, rings, "ST_Grey", smooth=HI)
    box(mb, (0, 0.0, -0.02), (0.08, 1.2, 0.08), "ST_Grey")
    return mb


STORES = [
    # key, builder, short name, full name, mass kg
    ("AIM9", store_aim9, "AIM-9X", "AIM-9X Sidewinder", 85),
    ("AIM120", store_aim120, "AIM-120", "AIM-120C AMRAAM", 157),
    ("GBU12", store_gbu12, "GBU-12", "GBU-12 Paveway II", 230),
    ("TANK", store_tank, "TANK", "480 gal fuel tank", 1600),
]
# station: (x, y, z of the hook point on the pylon or rail), loaded store
STATIONS = {}


def stations():
    tl, tt = plan_at(WING_TX, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)
    st = {}
    st[11] = ((WING_TX + 0.05, (tl + tt) / 2 + 0.05, WING_Z - 0.05), "AIM9")
    for num, (x, store) in zip((10, 9, 8), ((5.05, "AIM120"), (3.85, "GBU12"), (2.55, "TANK"))):
        l, t = plan_at(x, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)
        st[num] = ((x, l - (l - t) * 0.42 + 0.1, WING_Z - 0.47), store)
    st[7] = ((1.30, -1.4, -0.80), "AIM120")     # fuselage cheek (by the intake)
    st[6] = ((0.0, -1.0, -0.99), "TANK")
    for num in (1, 2, 3, 4, 5):
        p, s = st[12 - num]
        st[num] = ((-p[0], p[1], p[2]), s)
    return st


# --------------------------------------------------------------------------------------------
def coll(name):
    c = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(c)
    return c


def empty(name, loc, c, size=0.2, kind="PLAIN_AXES"):
    e = bpy.data.objects.new(name, None)
    e.empty_display_type = kind
    e.empty_display_size = size
    e.location = loc
    c.objects.link(e)
    return e


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    setup_mats()
    c_plane = coll("F18")
    c_help = coll("Hinges")
    c_hp = coll("Hardpoints")
    c_weap = coll("Weapons")
    c_load = coll("Loadout")

    b = body()
    b.obj("F18_Body", c_plane, two_tone=True)

    w = wing()
    wm = MB()
    wm.extend(w)
    wm.extend(w.mirrored())
    wm.obj("F18_Wing", c_plane, two_tone="panel")

    for nm, x0, x1 in (("Flap", FLAP_X0, FLAP_X1), ("Aileron", FLAP_X1, AIL_X1)):
        s, hinge, axis = surface(x0, x1)
        s.obj("F18_%s_R" % nm, c_plane, two_tone="panel")
        s.mirrored().obj("F18_%s_L" % nm, c_plane, two_tone="panel")
        e = empty("Hinge_%s_R" % nm, hinge, c_help)
        e["axis_a"], e["axis_b"] = list(axis[0]), list(axis[1])
        e = empty("Hinge_%s_L" % nm, (-hinge.x, hinge.y, hinge.z), c_help)
        e["axis_a"], e["axis_b"] = [-axis[1].x, axis[1].y, axis[1].z], [-axis[0].x, axis[0].y, axis[0].z]

    fins_mb = MB()
    for side in (-1, 1):
        fins_mb.extend(tail(side))
    fins_mb.obj("F18_Fins", c_plane, two_tone="panel")
    for side, sn in ((-1, "L"), (1, "R")):
        r, hinge, axis = rudder(side)
        r.obj("F18_Rudder_%s" % sn, c_plane, two_tone="panel")
        e = empty("Hinge_Rudder_%s" % sn, hinge, c_help)
        e["axis_a"], e["axis_b"] = list(axis[0]), list(axis[1])
        s, sh = stab(side)
        s.obj("F18_Stab_%s" % sn, c_plane, two_tone="panel")
        empty("Hinge_Stab_%s" % sn, sh, c_help)

    glass, frame, can, ch = canopy_parts()
    glass.obj("F18_Glass", c_plane)
    frame.obj("F18_Frame", c_plane)
    can.obj("F18_Canopy", c_plane)
    empty("Hinge_Canopy", ch, c_help)
    pilot().obj("F18_Pilot", c_plane)
    gear().obj("F18_Gear", c_plane)
    hk, ha = hook()
    hk.obj("F18_Hook", c_plane)
    empty("Hinge_Hook", ha, c_help)
    pylons().obj("F18_Pylons", c_plane, two_tone=False)

    # lights
    tl, tt = plan_at(WING_TX, WING_RX, WING_TX, WING_RLE, WING_RTE, WING_TLE, WING_TTE)
    empty("Light_Tip_L", (-WING_TX, tl - 0.2, WING_Z), c_help)
    empty("Light_Tip_R", (WING_TX, tl - 0.2, WING_Z), c_help)
    empty("Light_Tail", (0, -8.1, 0.2), c_help)
    empty("Light_Top", (0, -2.0, 0.9), c_help)
    empty("Light_Bottom", (0, -2.5, -0.8), c_help)
    empty("Light_Landing", (0, 5.6, -1.2), c_help)
    empty("Eye", (0, 3.36, 0.98), c_help)

    # weapons: masters (hidden from renders, at the origin) and the loaded copies
    masters = {}
    for key, fn, short, full, kg in STORES:
        o = fn().obj("Store_" + key, c_weap, recalc=True)
        o["store_id"], o["short_name"], o["full_name"], o["mass_kg"] = key, short, full, kg
        o.hide_render = True
        o.location = (0, 0, -50)
        masters[key] = o
    for num, (p, store) in sorted(stations().items()):
        e = empty("HP_%02d" % num, p, c_hp, size=0.25, kind="SINGLE_ARROW")
        e["store"] = store
        src = masters[store]
        cp = bpy.data.objects.new("Load_%02d_%s" % (num, store), src.data)
        cp.location = p
        if num in (1, 11):
            # wing-tip Sidewinders hang from the rail's outer face
            cp.rotation_euler = (0, math.radians(-90 if num == 11 else 90), 0)
        c_load.objects.link(cp)

    tris = 0
    for ob in c_plane.objects:
        if ob.type == "MESH":
            tris += len(ob.data.polygons)
    print("F/A-18E (%s): %d triangles without stores" % (DETAIL, tris))
    out = os.environ.get("F18_OUT") or os.path.join(REPO, "models", "f18", "f18.blend" if HI else "f18_vita.blend")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=out)
    print("saved", out)


if __name__ == "__main__":
    main()
