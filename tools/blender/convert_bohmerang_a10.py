"""convert_bohmerang_a10.py - makes the game's A-10 (models/a10/a10.blend) from bohmerang's
"A-10 Thunderbolt II - Free" model (https://skfb.ly/oLXBn, CC BY-NC-SA 4.0; see models/a10/LICENSE.md).

The original is far too detailed for the PS Vita (about 48,000 triangles and 4096 x 4096 textures).
The game draws it in a flat, low-poly style (one uniform grey, each face one shade), so this script:
  - turns it to the game's axes and size (metres, X right, Y forward, Z up, wheels 1.7 m below the origin)
  - drops the tiny parts nobody can see on a 480 x 272 screen
  - splits off the parts that move (ailerons, flaps, elevators, rudders, canopy, gun barrels, gear)
  - paints the plane one plain grey, with clear glass, black wheels, cockpit and intakes (KINDS)
  - gives the wings more triangles and smooth shading (SMOOTH below)
  - cuts each part down to a few dozen or a few hundred triangles, with flat faces
  - adds our weapons, the 11 hardpoints (on the model's own pylons), hinges and lights
The shapes all come from bohmerang's model; only the wheels are rebuilt (as plain 8-sided tyres).

Run it from the repository folder with the original .blend (with its textures packed) at
models/a10/source/A-10.blend, or give its path in A10_SOURCE:
    blender --background --python tools/blender/convert_bohmerang_a10.py
(or with the "bpy" Python module:  python tools/blender/convert_bohmerang_a10.py)
Then run export_a10.py and render_previews.py.
"""
import math
import os
import sys

import bpy
import bmesh
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_a10 as B  # noqa: E402  (our weapons, materials and helpers)

REPO = B.REPO
OUT_DIR = os.path.join(REPO, "models", "a10")
OUT_BLEND = os.path.join(OUT_DIR, "a10.blend")
SRC = os.environ.get("A10_SOURCE", os.path.join(OUT_DIR, "source", "A-10.blend"))

GEAR_H = 1.7          # the game's wheels are this far below the plane's origin
TINY = 0.15           # parts smaller than this (metres, corner to corner) are dropped

# how many triangles each game part may keep
BUDGET = {
    "A10_Body": 300, "A10_Wing": 800, "A10_Pylons": 120, "A10_Gun": 30,
    "A10_Aileron_L": 60, "A10_Aileron_R": 60, "A10_Flap_L": 40, "A10_Flap_R": 40,
    "A10_Elevator": 60, "A10_Rudder_L": 26, "A10_Rudder_R": 26,
    "A10_Canopy": 100, "A10_Glass": 30, "A10_Gear": 160,
}
# the plain colours (sRGB), picked from the reference pictures
# Odie wants the plane one uniform grey, except: the canopy and windscreen are clear glass (the
# cockpit under them is black, so it reads as a dark inside), and the engine intakes are black.
# (The script still sorts the pieces by kind, so a part can get its own colour again here.)
PAINT = {"LP Grey": (122, 124, 128), "LP Black": (22, 22, 24), "LP Glass": (170, 200, 220)}
# clear glass: almost fully see-through in Blender; in the game it is drawn by adding this faint
# colour to what is behind it, a small shine with the cockpit showing through
GLASS = {"LP Glass": {"alpha": 0.3, "game_colour": (44, 56, 68)}}
KINDS = {"olive": "LP Grey",   # fuselage, wings and moving surfaces
         "grey": "LP Grey",    # engines, fins and rudders, pylons, gear legs
         "dark": "LP Grey",    # gun and engine exhausts
         "tyre": "LP Black",   # the wheels
         "glass": "LP Glass",  # canopy and windscreen
         "black": "LP Black"}  # the cockpit under the canopy, the engine intakes
# Odie asked for smooth wings: these parts keep more triangles and get smooth shading, with
# sharp corners (leading and trailing edges, wing tips) kept where faces meet at more than SHARP
SMOOTH = {"A10_Wing", "A10_Flap_L", "A10_Flap_R", "A10_Aileron_L", "A10_Aileron_R"}
SHARP = math.radians(35)
# Odie asked for a smoother front: forward of NOSE_Y the fuselage is smooth shaded, and the small
# loose pieces there (doors, panels, frames) are left out or, for the nose gear, rebuilt plainly
NOSE_Y = 2.4
# fewest triangles a loose piece keeps (struts, doors and pylon blades are many small pieces)
FLOOR = {"A10_Gear": 4, "A10_Pylons": 4}
SYMMETRIC = {"A10_Body", "A10_Wing", "A10_Pylons", "A10_Elevator", "A10_Canopy", "A10_Glass"}

# the outer flaps: between the gear pod and the aileron, the back of the wing
FLAP_X0, FLAP_X1 = 2.95, 5.02
FLAP_CHORD = 0.95


def to_game_matrix():
    # the original is Y up, nose along +X, 10 units per metre; its object turns it to Z up
    return Matrix.Scale(0.1, 4) @ Matrix.Rotation(math.radians(90), 4, "Z")


def load_source():
    if not os.path.exists(SRC):
        raise SystemExit("put the original A-10.blend at %s (or set A10_SOURCE)" % SRC)
    names = ["A-10-airframe", "A-10-canopy", "A-10-landingOn"]
    with bpy.data.libraries.load(SRC, link=False) as (src, dst):
        dst.objects = [n for n in src.objects if n in names]
    obs = {}
    M = to_game_matrix()
    for ob in dst.objects:
        bpy.context.scene.collection.objects.link(ob)
        for m in list(ob.modifiers):
            ob.modifiers.remove(m)
        ob.data = ob.data.copy()
        ob.data.transform(M @ ob.matrix_basis)
        ob.location, ob.rotation_euler, ob.scale = (0, 0, 0), (0, 0, 0), (1, 1, 1)
        obs[ob.name] = ob
    # the wheels must be GEAR_H below the origin: everything is lifted by dz at the end
    zmin = min(v.co.z for v in obs["A-10-landingOn"].data.vertices)
    dz = -GEAR_H - zmin
    print("lift by %.3f m" % dz)
    return obs, dz


def islands(bm):
    """Groups of faces joined by edges: [(faces, min corner, max corner)]."""
    bm.faces.ensure_lookup_table()
    seen = set()
    out = []
    for f in bm.faces:
        if f.index in seen:
            continue
        stack, group = [f], []
        seen.add(f.index)
        while stack:
            g = stack.pop()
            group.append(g)
            for e in g.edges:
                for h in e.link_faces:
                    if h.index not in seen:
                        seen.add(h.index)
                        stack.append(h)
        vs = {v for g in group for v in g.verts}
        mn = Vector([min(v.co[k] for v in vs) for k in range(3)])
        mx = Vector([max(v.co[k] for v in vs) for k in range(3)])
        out.append((group, mn, mx))
    return out


def tri_count(group):
    return sum(len(f.verts) - 2 for f in group)


def new_object_from_faces(name, src_ob, faces, col):
    """A new object holding copies of the given faces of src_ob."""
    bm = bmesh.new()
    bm.from_mesh(src_ob.data)
    bm.faces.ensure_lookup_table()
    keep = {f.index for f in faces}
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index not in keep], context="FACES")
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for m in src_ob.data.materials:
        me.materials.append(m)
    ob = bpy.data.objects.new(name, me)
    col.objects.link(ob)
    return ob


def bbox(ob):
    vs = [v.co for v in ob.data.vertices]
    return (Vector([min(v[k] for v in vs) for k in range(3)]), Vector([max(v[k] for v in vs) for k in range(3)]))


def split_airframe(src, col):
    """Sorts the airframe's pieces into game parts. Returns {part name: object} and the hardpoints."""
    bm = bmesh.new()
    bm.from_mesh(src.data)
    isl = islands(bm)
    parts = {k: [] for k in ("A10_Body", "A10_Wing", "A10_Pylons", "A10_Gun", "A10_Aileron_L", "A10_Aileron_R",
                             "A10_Elevator", "A10_Rudder_L", "A10_Rudder_R")}
    dropped = 0

    # the pylons: long thin blades under the wing, one per station
    pylon_blades = []
    for group, mn, mx in isl:
        d = mx - mn
        if 30 <= tri_count(group) <= 90 and d.x < 0.2 and d.y > 1.7 and mn.y > -0.2 and mx.y < 2.3 and mn.z < 0.4:
            pylon_blades.append(((mn.x + mx.x) / 2, mn, mx))
    pylon_blades.sort(key=lambda t: t[0])
    if len(pylon_blades) != 11:
        raise SystemExit("found %d pylons, expected 11: %s" % (len(pylon_blades), [round(p[0], 2) for p in pylon_blades]))

    # the gun: the barrels in front of the nose, under the centre line
    gun_rings = [(mn, mx) for group, mn, mx in isl if mn.y > 8.85 and abs((mn.x + mx.x) / 2 + 0.06) < 0.12 and (mx - mn).length < 0.1]
    gun_x = sum((a.x + b.x) / 2 for a, b in gun_rings) / len(gun_rings)
    gun_z = sum((a.z + b.z) / 2 for a, b in gun_rings) / len(gun_rings)

    def near_pylon(mn, mx):
        c = (mn + mx) / 2
        for px, pmn, pmx in pylon_blades:
            if abs(c.x - px) < 0.35 and mn.y > pmn.y - 0.3 and mx.y < pmx.y + 1.6 and mx.z < pmx.z + 0.12 and (mx - mn).x < 0.5:
                return True
        return False

    for group, mn, mx in isl:
        c = (mn + mx) / 2
        d = mx - mn
        n = tri_count(group)
        if mn.y > 7.9 and abs(c.x - gun_x) < 0.2 and abs(c.z - gun_z) < 0.2 and d.x < 0.35:
            parts["A10_Gun"].append(group)          # barrels (even the small muzzle rings)
        elif d.length < TINY:
            dropped += n
        elif near_pylon(mn, mx) and n < 300:
            parts["A10_Pylons"].append(group)
        elif mn.y > -1.0 and mx.y < 0.4 and abs(c.x) > 5.0 and d.x > 2.5 and n > 200:
            parts["A10_Aileron_L" if c.x < 0 else "A10_Aileron_R"].append(group)
        elif mx.y < -6.3 and mn.y > -7.15 and abs(c.x) < 2.85 and d.z < 0.2:
            parts["A10_Elevator"].append(group)     # both halves and their trim tabs
        elif mx.y < -6.2 and mn.y > -7.2 and abs(c.x) > 2.8 and d.z > 2.0:
            parts["A10_Rudder_L" if c.x < 0 else "A10_Rudder_R"].append(group)
        elif abs(c.x) > 0.85 and mn.y > -4.8:
            parts["A10_Wing"].append(group)         # wings, engines and gear pods: seen from the cockpit too
        else:
            parts["A10_Body"].append(group)
    print("dropped %d triangles of tiny pieces" % dropped)
    obs = {}
    for name, groups in parts.items():
        faces = [f for g in groups for f in g]
        obs[name] = new_object_from_faces(name, src, faces, col)
        print("%-14s %6d triangles before cutting down" % (name, tri_count(faces)))
    bm.free()
    hp = [(px, (pmn.y + pmx.y) / 2, pmn.z) for px, pmn, pmx in pylon_blades]
    return obs, hp, (gun_x, gun_z)


def cut_flaps(wing, col):
    """Cuts the outer flaps out of the wing: the back FLAP_CHORD metres between FLAP_X0 and FLAP_X1."""
    bm = bmesh.new()
    bm.from_mesh(wing.data)
    # where the back edge of the wing is, in the flap's span
    te = min(v.co.y for v in bm.verts if FLAP_X0 < abs(v.co.x) < FLAP_X1 and abs(v.co.z - 0.3) < 0.7)
    hinge_y = te + FLAP_CHORD
    planes = [((0, hinge_y, 0), (0, 1, 0))]
    for sg in (-1, 1):
        planes.append(((sg * FLAP_X0, 0, 0), (1, 0, 0)))
        planes.append(((sg * FLAP_X1, 0, 0), (1, 0, 0)))
    for co, no in planes:
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        bmesh.ops.bisect_plane(bm, geom=geom, plane_co=co, plane_no=no)
    bm.faces.ensure_lookup_table()
    flap_faces = {-1: [], 1: []}
    zs = []
    for f in bm.faces:
        c = f.calc_center_median()
        if c.y < hinge_y and FLAP_X0 < abs(c.x) < FLAP_X1 and c.z < 1.0:
            flap_faces[-1 if c.x < 0 else 1].append(f.index)
            zs.append(c.z)
    me = bpy.data.meshes.new("cut")
    bm.to_mesh(me)
    bm.free()
    wing.data = me
    out = {}
    for sg, name in ((-1, "A10_Flap_L"), (1, "A10_Flap_R")):
        out[name] = new_object_from_faces(name, wing, [wing.data.polygons[i] for i in flap_faces[sg]], col)
    # take the flaps out of the wing
    bm = bmesh.new()
    bm.from_mesh(wing.data)
    bm.faces.ensure_lookup_table()
    gone = set(flap_faces[-1] + flap_faces[1])
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index in gone], context="FACES")
    bm.to_mesh(wing.data)
    bm.free()
    hinge_z = sum(zs) / len(zs) if zs else 1.0
    return out, hinge_y, hinge_z


def drop_tiny(ob, size=TINY):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    gone = [f for group, mn, mx in islands(bm) if (mx - mn).length < size for f in group]
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    bm.to_mesh(ob.data)
    bm.free()


def simple_tyres(ob, sides=8):
    """Takes each big wheel (a round piece turning about X) out of the gear and returns plain
    8-sided ones in an object of their own, the same size and place. Cutting down a detailed tyre
    leaves a diamond, so the new tyres skip the cut-down."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    wheels, gone = [], []
    for group, mn, mx in islands(bm):
        d = mx - mn
        if tri_count(group) >= 500 and d.x < d.y * 0.7 and abs(d.y - d.z) < 0.2 * d.y:
            wheels.append(((mn + mx) / 2, d))
            gone += group
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    bm.to_mesh(ob.data)
    bm.free()

    bm = bmesh.new()
    for c, d in wheels:
        r = (d.y + d.z) / 4
        w = d.x / 2
        rings = []
        for sx in (-1, 1):
            ring = []
            for k in range(sides):
                a = 2 * math.pi * (k + 0.5) / sides
                ring.append(bm.verts.new((c.x + sx * w, c.y + r * math.cos(a), c.z + r * math.sin(a))))
            rings.append(ring)
        for k in range(sides):
            k1 = (k + 1) % sides
            bm.faces.new((rings[0][k], rings[0][k1], rings[1][k1], rings[1][k]))
        bm.faces.new(list(reversed(rings[0])))
        bm.faces.new(rings[1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    me = bpy.data.meshes.new("A10_Tyres")
    bm.to_mesh(me)
    bm.free()
    tyres = bpy.data.objects.new("A10_Tyres", me)
    bpy.context.scene.collection.objects.link(tyres)
    return tyres, len(me.polygons)


def hull_2d(pts):
    """The convex outline of some (x, z) points, counter-clockwise."""
    pts = sorted(set(pts))
    if len(pts) < 3:
        return pts

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lower, upper = [], []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def ray_to_outline(o, d, outline):
    """How far from o, along d, the ray leaves the outline (the farthest crossing)."""
    best = 0.0
    n = len(outline)
    for k in range(n):
        ax, az = outline[k]
        bx, bz = outline[(k + 1) % n]
        ex, ez = bx - ax, bz - az
        den = d[0] * ez - d[1] * ex
        if abs(den) < 1e-9:
            continue
        t = ((ax - o[0]) * ez - (az - o[1]) * ex) / den
        u = ((ax - o[0]) * d[1] - (az - o[1]) * d[0]) / den
        if t > best and -1e-6 <= u <= 1 + 1e-6:
            best = t
    return best


def clip_below(poly, zc):
    """The part of a closed (x, z) polygon at or below height zc."""
    out = []
    for i, p in enumerate(poly):
        q = poly[(i + 1) % len(poly)]
        if p[1] <= zc:
            out.append(p)
        if (p[1] - zc) * (q[1] - zc) < 0:
            t = (zc - p[1]) / (q[1] - p[1])
            out.append((p[0] + (q[0] - p[0]) * t, zc))
    return out or poly


def tube(bm_out, src_faces, stations, sides, cap_front=None, cap_back=None, mat=0, cap_mat=0, half=False,
         smooth_from=None, clip_top=None):
    """Adds to bm_out a low-poly tube (running along Y) that follows the outside of src_faces.
    At each station (a y position) the original is sliced, and the outline of that slice (without
    its hollows, such as the open cockpit) gets a ring of `sides` flat sides that touch it. So the
    shape is the original's, only with fewer, flat faces. The ends are closed with flat caps.
    With `half`, only the top half is made (a dome, like the canopy): the rays fan out from the
    bottom of each slice, `sides` faces from one side over the top to the other.
    With `smooth_from`, the rings in front of that y are evened out with their neighbours, so
    small bumps in the original (panels, frames) don't crumple the low-poly surface.
    With `clip_top`, a function of y giving a height (or None), each slice is cut off above that
    height, so the tube stays under the canopy instead of swallowing it."""
    edges = set()
    for f in src_faces:
        for e in f.edges:
            edges.add((e.verts[0].co.copy().freeze(), e.verts[1].co.copy().freeze()))
    rings = []
    sections = []
    clipped = []
    for y in stations:
        # where the surface crosses this slice
        near = []
        for p, q in edges:
            if (p.y - y) * (q.y - y) <= 0 and p.y != q.y:
                c = p.lerp(q, (y - p.y) / (q.y - p.y))
                near.append((round(c.x, 5), round(c.z, 5)))
        zc = clip_top(y) if clip_top else None
        if zc is not None and not half:
            near = clip_below(hull_2d(near), zc)
        outline = hull_2d(near)
        cx = (min(c[0] for c in near) + max(c[0] for c in near)) / 2
        cz = min(c[1] for c in near) + 0.005 if half else (min(c[1] for c in near) + max(c[1] for c in near)) / 2
        ring = []
        if half:
            for k in range(sides + 1):
                a = math.pi * k / sides
                d = (math.cos(a), math.sin(a))
                t = ray_to_outline((cx, cz), d, outline)
                ring.append(bm_out.verts.new((cx + d[0] * t, y, cz + d[1] * t)))
            rings.append(ring)
        else:
            # a ring whose flat sides touch the outline (top, bottom, left, right and the
            # diagonals), so the tube keeps the slice's full height and width. (Corners placed on
            # the outline would cut off its top and bottom and make the shape look squashed.)
            nrm = [(math.cos(2 * math.pi * j / sides), math.sin(2 * math.pi * j / sides)) for j in range(sides)]
            h = [max((px - cx) * n[0] + (pz - cz) * n[1] for px, pz in outline) for n in nrm]
            sections.append((y, cx, cz, h))
            clipped.append(zc is not None)
    if not half:
        nrm = [(math.cos(2 * math.pi * j / sides), math.sin(2 * math.pi * j / sides)) for j in range(sides)]
        # the support distance of side j, measured from a fixed point (cx = 0 for a centred tube)
        if smooth_from is not None:
            for _ in range(2):
                old = [(cx, cz, [hj + cx * n[0] + cz * n[1] for hj, n in zip(h, nrm)]) for _, cx, cz, h in sections]
                for i in range(1, len(sections) - 1):
                    y, cx, cz, h = sections[i]
                    if y < smooth_from or clipped[i]:
                        continue   # (a ring cut off under the canopy keeps its cut)
                    a, b, c = old[i - 1][2], old[i][2], old[i + 1][2]
                    w = [0.25 * a[j] + 0.5 * b[j] + 0.25 * c[j] for j in range(sides)]
                    # never smaller than the original here: the shape may only fill in, not shrink
                    w = [max(w[j], b[j]) for j in range(sides)]
                    sections[i] = (y, cx, cz, [w[j] - cx * nrm[j][0] - cz * nrm[j][1] for j in range(sides)])
        for y, cx, cz, h in sections:
            ring = []
            for k in range(sides):
                (a0, b0), (a1, b1) = nrm[k], nrm[(k + 1) % sides]
                det = a0 * b1 - a1 * b0
                dx = (h[k] * b1 - h[(k + 1) % sides] * b0) / det
                dzz = (a0 * h[(k + 1) % sides] - a1 * h[k]) / det
                ring.append(bm_out.verts.new((cx + dx, y, cz + dzz)))
            rings.append(ring)
    for r0, r1 in zip(rings, rings[1:]):
        for k in range(sides):
            k1 = k + 1 if half else (k + 1) % sides
            f = bm_out.faces.new((r0[k], r0[k1], r1[k1], r1[k]))
            f.material_index = mat
    # cap_mat may be (back, front) to give the two ends different colours
    caps = cap_mat if isinstance(cap_mat, tuple) else (cap_mat, cap_mat)
    for ring, cap, rev, cm in ((rings[0], cap_back, True, caps[0]), (rings[-1], cap_front, False, caps[1])):
        f = bm_out.faces.new(list(reversed(ring)) if rev else ring)
        f.material_index = cm if cap else mat
    # a dome is open underneath: close it for now, so its faces can be turned the right way out,
    # and give back those bottom faces to be removed again
    bottom = []
    if half:
        for r0, r1 in zip(rings, rings[1:]):
            bottom.append(bm_out.faces.new((r0[-1], r0[0], r1[0], r1[-1])))
    return bottom


def tube_object(ob, n_stations, sides, half=False, cap_mat=0):
    """Replaces all of ob with one low-poly tube that follows its outside."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    ys = [v.co.y for v in bm.verts]
    y0, y1 = min(ys), max(ys)
    e = min(0.05, (y1 - y0) / 20)
    st = [y0 + e + (y1 - y0 - 2 * e) * i / (n_stations - 1) for i in range(n_stations)]
    out = bmesh.new()
    bottom = tube(out, list(bm.faces), st, sides, mat=0, cap_mat=cap_mat, half=half)
    bm.free()
    bmesh.ops.recalc_face_normals(out, faces=out.faces[:])
    bmesh.ops.delete(out, geom=bottom, context="FACES_ONLY")
    bmesh.ops.triangulate(out, faces=out.faces[:])
    out.to_mesh(ob.data)
    out.free()
    for p in ob.data.polygons:
        p.use_smooth = False
    return ob, len(ob.data.polygons)


def take_tubes(ob, specs, mats):
    """Takes the round pieces named in specs out of ob and returns one object with their low-poly
    tubes. specs: [(test(min, max), sides, stations per metre, material, cap material[, extra])],
    where extra may give "front": (y, stations per metre in front of y) and "smooth_from": y (see
    tube). Pieces inside a tube (intakes, exhausts) go too: the tube's dark caps stand for them."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    isl = islands(bm)
    out = bmesh.new()
    gone, boxes = [], []
    swallow = []
    for spec in specs:
        test, sides, per_m, mat, cap_mat = spec[:5]
        extra = spec[5] if len(spec) > 5 else {}
        for group, mn, mx in isl:
            if not test(mn, mx):
                continue
            n = max(3, int(round((mx.y - mn.y) * per_m)) + 1)
            e = min(0.15, (mx.y - mn.y) / 20)   # keep the end rings off the rounded lips
            st = [mn.y + e + (mx.y - mn.y - 2 * e) * i / (n - 1) for i in range(n)]
            if "front" in extra:
                # more rings in front of y_from, where the shape changes quickly (the nose)
                y_from, per_front = extra["front"]
                y_end = mx.y - e
                nf = max(2, int(round((y_end - y_from) * per_front)))
                st = [y for y in st if y < y_from] + [y_from + (y_end - y_from) * i / nf for i in range(nf + 1)]
            tube(out, group, st, sides, cap_front=cap_mat != mat, cap_back=cap_mat != mat,
                 mat=mat, cap_mat=cap_mat, smooth_from=extra.get("smooth_from"), clip_top=extra.get("clip_top"))
            gone += group
            if cap_mat != mat:
                boxes.append((mn, mx))
    for group, mn, mx in isl:
        if group and group[0] not in gone and any(all(b0[k] - 0.15 <= mn[k] and mx[k] <= b1[k] + 0.15 for k in range(3))
                                                  for b0, b1 in boxes):
            gone += group
    gset = set(gone)
    bmesh.ops.delete(bm, geom=list(gset), context="FACES")
    bm.to_mesh(ob.data)
    bm.free()
    bmesh.ops.recalc_face_normals(out, faces=out.faces[:])
    bmesh.ops.triangulate(out, faces=out.faces[:])
    me = bpy.data.meshes.new(ob.name + "_tubes")
    out.to_mesh(me)
    out.free()
    for m in mats:
        me.materials.append(m)
    for p in me.polygons:
        p.use_smooth = False
    t = bpy.data.objects.new(ob.name + "_tubes", me)
    bpy.context.scene.collection.objects.link(t)
    return t, len(me.polygons)


def tri_total(faces):
    return sum(len(f.verts) - 2 for f in faces)


def add_rod(bm, a, b, r, sides=6, mat=0):
    """A plain closed rod (a thin tube) from point a to point b."""
    d = (b - a).normalized()
    u = d.orthogonal().normalized()
    w = d.cross(u)
    rings = []
    for p in (a, b):
        rings.append([bm.verts.new(p + (u * math.cos(2 * math.pi * k / sides) + w * math.sin(2 * math.pi * k / sides)) * r)
                      for k in range(sides)])
    for k in range(sides):
        k1 = (k + 1) % sides
        bm.faces.new((rings[0][k], rings[0][k1], rings[1][k1], rings[1][k])).material_index = mat
    bm.faces.new(list(reversed(rings[0]))).material_index = mat
    bm.faces.new(rings[1]).material_index = mat


def clean_front(parts):
    """Odie asked for a smoother front. Forward of NOSE_Y: the fuselage is smooth shaded; small
    loose pieces of the body (doors, frames, panels, the nose-wheel fairing) are left out; all three wheels keep their tyres and get plain new legs instead of the cut-down struts."""
    body = parts["A10_Body"]
    bm = bmesh.new()
    bm.from_mesh(body.data)
    gone = []
    for group, mn, mx in islands(bm):
        c = (mn + mx) / 2
        n = tri_total(group)
        if c.y > NOSE_Y and abs(c.x) < 1.2 and n < 100:
            gone += group
        elif n >= 100 and mx.y - mn.y > 12:
            # the fuselage: smooth in front, flat behind
            for f in group:
                f.smooth = f.calc_center_median().y > NOSE_Y
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    bm.to_mesh(body.data)
    bm.free()
    body.data.set_sharp_from_angle(angle=math.radians(40))

    gear = parts["A10_Gear"]
    bm = bmesh.new()
    bm.from_mesh(gear.data)
    black = None
    for mi, m in enumerate(gear.data.materials):
        if m and m.name == "LP Black":
            black = mi
    # Odie asked for the nose wheel and the rear gear to be fixed: keep the three black wheels,
    # leave out every cut-down strut (they came out as loose spikes) and build plain new legs.
    gone, wheels = [], []
    for group, mn, mx in islands(bm):
        if group[0].material_index == black and tri_total(group) >= 20:
            wheels.append((mn.copy(), mx.copy()))
        else:
            gone += group
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    grey = 0
    for mn, mx in wheels:
        c = (mn + mx) / 2
        hw = (mx.x - mn.x) / 2          # half the tyre's width
        r = (mx.z - mn.z) / 2           # tyre radius
        if c.y > 4.5:
            # nose gear: a shock strut straight down from the fuselage to a fork over the wheel
            crown = c.z + r + 0.1
            arm = hw + 0.05
            add_rod(bm, Vector((c.x, c.y - 0.05, 0.24)), Vector((c.x, c.y - 0.02, -0.45)), 0.09, 8, grey)
            add_rod(bm, Vector((c.x, c.y - 0.02, -0.45)), Vector((c.x, c.y, crown)), 0.065, 8, grey)
            add_rod(bm, Vector((c.x - arm, c.y, crown)), Vector((c.x + arm, c.y, crown)), 0.05, 6, grey)
            for sx in (-arm, arm):
                add_rod(bm, Vector((c.x + sx, c.y, crown)), Vector((c.x + sx, c.y, c.z)), 0.04, 6, grey)
            add_rod(bm, Vector((c.x - arm, c.y, c.z)), Vector((c.x + arm, c.y, c.z)), 0.035, 6, grey)
            # a brace from the strut forward into the fuselage
            add_rod(bm, Vector((c.x, c.y - 0.03, -0.25)), Vector((c.x, c.y + 0.5, 0.22)), 0.035, 6, grey)
        else:
            # main gear: a shock strut on the inner side of the wheel, from the wing pod to the axle
            side = 1 if c.x > 0 else -1
            sx = c.x - side * (hw + 0.08)
            top = 0.12
            add_rod(bm, Vector((sx, c.y + 0.12, top)), Vector((sx, c.y + 0.04, -0.6)), 0.1, 8, grey)
            add_rod(bm, Vector((sx, c.y + 0.04, -0.6)), Vector((sx, c.y, c.z)), 0.07, 8, grey)
            add_rod(bm, Vector((sx, c.y, c.z)), Vector((c.x, c.y, c.z)), 0.05, 6, grey)
            # a drag brace from the strut forward up into the pod
            add_rod(bm, Vector((sx, c.y + 0.07, -0.4)), Vector((sx, c.y + 0.75, 0.05)), 0.045, 6, grey)
    bm.to_mesh(gear.data)
    bm.free()
    for p in gear.data.polygons:
        p.use_smooth = False


def join_into(main, other):
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    if other.name not in bpy.context.view_layer.objects:
        main.users_collection[0].objects.link(other)
    other.select_set(True)
    main.select_set(True)
    bpy.context.view_layer.objects.active = main
    bpy.ops.object.join()


def decimate(ob, ratio, symmetric):
    mod = ob.modifiers.new("cut", "DECIMATE")
    mod.decimate_type = "COLLAPSE"
    mod.ratio = ratio
    mod.use_collapse_triangulate = True
    if symmetric:
        mod.use_symmetry = True
        mod.symmetry_axis = "X"
    with bpy.context.temp_override(object=ob, active_object=ob):
        bpy.ops.object.modifier_apply(modifier=mod.name)


def centre(o):
    vs = o.data.vertices
    return sum((v.co for v in vs), Vector()) / max(1, len(vs))


def mirror_of(right, left_original):
    """A mirror copy of `right` for the left side, which replaces the left original."""
    me = right.data.copy()
    me.transform(Matrix.Scale(-1, 4, (1, 0, 0)))
    me.flip_normals()
    ob = bpy.data.objects.new(left_original.name + "_m", me)
    for col in right.users_collection:
        col.objects.link(ob)
    bpy.data.objects.remove(left_original)
    return ob


def cut_down(ob, target, floor=8):
    """Cuts an object down to about target triangles. Each separate piece is cut on its own and keeps
    at least `floor` triangles, so small pieces (wheels, doors) keep their shape."""
    name = ob.name
    symmetric = name in SYMMETRIC
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.separate(type="LOOSE")
    bpy.ops.object.mode_set(mode="OBJECT")
    pieces = [o for o in bpy.context.selected_objects]
    counts = []
    for o in pieces:
        o.data.calc_loop_triangles()
        counts.append(len(o.data.loop_triangles))
    # find the share r that gives the budget: each piece keeps max(r * n, min(n, floor))
    lo, hi = 0.0, 1.0
    for _ in range(40):
        r = (lo + hi) / 2
        tot = sum(max(r * n, min(n, floor)) for n in counts)
        if tot > target:
            hi = r
        else:
            lo = r
    r = lo
    # pieces with a twin on the other side: cut the right one and mirror it for the left, so both
    # sides end up the same shape (cutting each on its own can eat one side's leading edge)
    centres = [centre(o) for o in pieces]
    twin = {}
    for i, (o, c) in enumerate(zip(pieces, centres)):
        if c.x > 0.05:
            for j, (o2, c2) in enumerate(zip(pieces, centres)):
                if j not in twin and counts[j] == counts[i] and \
                        (Vector((-c.x, c.y, c.z)) - c2).length < 0.02:
                    twin[j] = i
                    break
    for i, (o, n) in enumerate(zip(pieces, counts)):
        if i in twin:
            continue
        keep = max(r * n, min(n, floor))
        if keep < n:
            decimate(o, keep / n, symmetric and abs(centres[i].x) < 0.05)
    for j, i in twin.items():
        pieces[j] = mirror_of(pieces[i], pieces[j])
    # join the pieces again
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    for o in pieces:
        o.select_set(True)
    main = pieces[0]
    bpy.context.view_layer.objects.active = main
    if len(pieces) > 1:
        bpy.ops.object.join()
    main.name = name
    main.data.name = name
    bm = bmesh.new()
    bm.from_mesh(main.data)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges[:], dist=1e-5)
    bm.to_mesh(main.data)
    bm.free()
    # flat shading: each face one shade, the low-poly look (the wings are smooth, see SMOOTH)
    for p in main.data.polygons:
        p.use_smooth = name in SMOOTH
    if name in SMOOTH:
        main.data.set_sharp_from_angle(angle=SHARP)
    main.data.calc_loop_triangles()
    return main, len(main.data.loop_triangles)


def paint_material(name):
    B.COLOURS[name] = PAINT[name]
    m = B.mat(name)
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Roughness"].default_value = 0.8
    if name in GLASS:
        bsdf.inputs["Roughness"].default_value = 0.05
        bsdf.inputs["Alpha"].default_value = GLASS[name]["alpha"]
        m["game_colour"] = GLASS[name]["game_colour"]
        if hasattr(m, "surface_render_method"):
            m.surface_render_method = "BLENDED"
    return m


def paint_islands(ob, pick):
    """Gives each separate piece of ob the material pick(min corner, max corner) returns."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    isl = islands(bm)
    mats = []
    for group, mn, mx in isl:
        m = pick(mn, mx)
        if m not in mats:
            mats.append(m)
    ob.data.materials.clear()
    for m in mats:
        ob.data.materials.append(m)
    for group, mn, mx in isl:
        i = mats.index(pick(mn, mx))
        for f in group:
            f.material_index = i
    bm.to_mesh(ob.data)
    bm.free()


def set_material(ob, m):
    ob.data.materials.clear()
    ob.data.materials.append(m)
    for p in ob.data.polygons:
        p.material_index = 0


def main():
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

    src, dz = load_source()
    olive, grey, dark, tyre, glass, black = (paint_material(KINDS[k])
                                             for k in ("olive", "grey", "dark", "tyre", "glass", "black"))

    parts, hp, (gun_x, gun_z) = split_airframe(src["A-10-airframe"], c_plane)
    flaps, flap_y, flap_z = cut_flaps(parts["A10_Wing"], c_plane)
    parts.update(flaps)

    # canopy: the bubble opens, the windscreen in front stays
    can = src["A-10-canopy"]
    bm = bmesh.new()
    bm.from_mesh(can.data)
    bubble, screen = [], []
    for group, mn, mx in islands(bm):
        (bubble if (mx.y - mn.y) > 1.5 else screen).extend(group)
    parts["A10_Canopy"] = new_object_from_faces("A10_Canopy", can, bubble, c_plane)
    parts["A10_Glass"] = new_object_from_faces("A10_Glass", can, screen, c_plane)
    bm.free()
    cmn, cmx = bbox(parts["A10_Canopy"])

    gear = src["A-10-landingOn"]
    gear.name = "A10_Gear"
    gear.users_collection[0].objects.unlink(gear)
    c_plane.objects.link(gear)
    drop_tiny(gear, 0.3)
    tyres, n_tyres = simple_tyres(gear)
    parts["A10_Gear"] = gear

    drop_tiny(parts["A10_Pylons"], 0.3)
    # the low-poly look has no room for small bits (aerials, lights, actuators, vortex vanes):
    # cut down to a few faces they turn into slivers
    drop_tiny(parts["A10_Wing"], 0.6)
    drop_tiny(parts["A10_Body"], 0.5)
    drop_tiny(parts["A10_Gun"], 0.12)
    # plain colours, as in the reference pictures
    def engine(mn, mx):
        # the engines and their pylons: beside the back of the fuselage, above the wing
        c = (mn + mx) / 2
        return 0.3 < abs(c.x) < 2.3 and -4.3 < c.y < -0.6 and mn.z > 0.3
    for name, ob in parts.items():
        if name in ("A10_Canopy", "A10_Glass"):
            set_material(ob, glass)
        elif name == "A10_Gun":
            set_material(ob, dark)
        elif name in ("A10_Rudder_L", "A10_Rudder_R", "A10_Pylons", "A10_Gear"):
            set_material(ob, grey)
        elif name == "A10_Body":
            # the fins are grey, like the engines
            paint_islands(ob, lambda mn, mx: grey if abs((mn.x + mx.x) / 2) > 2.5 or engine(mn, mx) else olive)
        elif name == "A10_Wing":
            paint_islands(ob, lambda mn, mx: grey if engine(mn, mx) else olive)
        else:
            set_material(ob, olive)

    # the round parts (fuselage, engines, gear pods) become plain 8- to 12-sided tubes that follow the
    # original's outside; cutting a round shape down to a few faces crumples it
    tube_mats = [olive, grey, dark, black]

    def is_fuselage(mn, mx):
        return mx.y - mn.y > 12 and abs(mn.x + mx.x) < 0.1

    def is_nacelle(mn, mx):
        return engine(mn, mx) and mx.y - mn.y > 3.0 and mx.x - mn.x > 1.2

    def is_pod(mn, mx):
        return 2.0 < abs(mn.x + mx.x) / 2 < 3.0 and mx.y - mn.y > 3.5 and mx.z < 0.5
    # the front (nose, cockpit, gun bay) is a smooth 12-sided shape with more rings, evened out,
    # and under the canopy and windscreen it stops at their bottom edge (the cockpit sill)
    glass_pts = [v.co.copy() for o in (parts["A10_Canopy"], parts["A10_Glass"]) for v in o.data.vertices]

    def sill(y):
        near = [p.z for p in glass_pts if abs(p.y - y) < 0.15]
        return min(near) if near else None
    tubes = {"A10_Body": take_tubes(parts["A10_Body"],
                                    [(is_fuselage, 12, 1.1, 0, 0,
                                      {"front": (NOSE_Y, 2.2), "smooth_from": NOSE_Y, "clip_top": sill})],
                                    tube_mats),
             "A10_Wing": take_tubes(parts["A10_Wing"], [(is_nacelle, 12, 1.6, 1, (2, 3)), (is_pod, 10, 1.4, 0, 0)],
                                    tube_mats)}
    # the fuselage's top under the canopy is the black cockpit, seen through the glass
    fus = tubes["A10_Body"][0]
    for p in fus.data.polygons:
        if cmn.y < p.center.y < cmx.y - 0.2 and p.normal.z > 0.7 and abs(p.center.x) < 0.5:
            p.material_index = 3

    total = 0
    # the gun, the canopy bubble and the windscreen are simple round shapes: one tube each
    shaped = {"A10_Gun": (5, 8, False), "A10_Canopy": (9, 6, True), "A10_Glass": (4, 6, True)}
    for name, (n_st, sides, half) in shaped.items():
        parts[name], n = tube_object(parts[name], n_st, sides, half)
        total += n
        print("%-14s %5d triangles (tube)" % (name, n))
    for name in sorted(parts):
        if name in shaped:
            continue
        parts[name], n = cut_down(parts[name], BUDGET[name], FLOOR.get(name, 8))
        total += n
        print("%-14s %5d triangles" % (name, n))
    for name, (t, n) in tubes.items():
        join_into(parts[name], t)
        total += n
        print("%-14s %5d triangles (tubes)" % (name, n))
    # the plain tyres join the gear after its cut-down
    set_material(tyres, tyre)
    tyres.users_collection[0].objects.unlink(tyres)
    c_plane.objects.link(tyres)
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    tyres.select_set(True)
    parts["A10_Gear"].select_set(True)
    bpy.context.view_layer.objects.active = parts["A10_Gear"]
    bpy.ops.object.join()
    total += n_tyres
    print("%-14s %5d triangles (plain tyres)" % ("A10_Gear", n_tyres))

    print("plane total %d triangles" % total)

    # remove what is left of the original
    for ob in list(scene.collection.objects):
        bpy.data.objects.remove(ob)
    # wheels on the ground
    for ob in parts.values():
        ob.data.transform(Matrix.Translation((0, 0, dz)))
    flap_z += dz
    gun_z += dz
    clean_front(parts)
    hp = [(x, y, z + dz) for x, y, z in hp]

    # hinges
    def part_box(name):
        return bbox(parts[name])
    hinges = {}
    for side, sg in (("L", -1), ("R", 1)):
        mn, mx = part_box("A10_Aileron_" + side)
        hinges["Aileron_" + side] = ((mn.x + mx.x) / 2, mx.y - 0.08, (mn.z + mx.z) / 2)
        hinges["Flap_" + side] = (sg * (FLAP_X0 + FLAP_X1) / 2, flap_y, flap_z)
        mn, mx = part_box("A10_Rudder_" + side)
        hinges["Rudder_" + side] = ((mn.x + mx.x) / 2, mx.y - 0.06, (mn.z + mx.z) / 2)
    mn, mx = part_box("A10_Elevator")
    hinges["Elevator"] = (0.0, mx.y - 0.06, (mn.z + mx.z) / 2)
    hinges["Canopy"] = (0.0, cmn.y + 0.05, cmn.z)
    hinges["Gun"] = (gun_x, 8.9, gun_z)
    for k, v in hinges.items():
        B.empty("Hinge_" + k, v, c_misc, size=0.2)

    # lights
    wmn, wmx = part_box("A10_Wing")
    bmn, bmx = part_box("A10_Body")
    tip = [v.co for v in parts["A10_Wing"].data.vertices if abs(v.co.x) > wmx.x - 0.1]
    tip_y = sum(v.y for v in tip) / len(tip)
    tip_z = sum(v.z for v in tip) / len(tip)
    top_z = max(v.co.z for v in parts["A10_Body"].data.vertices if abs(v.co.x) < 0.5 and abs(v.co.y + 2.0) < 0.8)
    bot_z = min(v.co.z for v in parts["A10_Body"].data.vertices if abs(v.co.x) < 0.5 and abs(v.co.y + 1.0) < 0.8)
    tail = [v.co for v in parts["A10_Body"].data.vertices if v.co.y < bmn.y + 0.08]
    for name, loc in [("Light_Tip_L", (-wmx.x - 0.02, tip_y, tip_z)),
                      ("Light_Tip_R", (wmx.x + 0.02, tip_y, tip_z)),
                      ("Light_Tail", (0.0, bmn.y - 0.03, sum(v.z for v in tail) / len(tail))),
                      ("Light_Top", (0.0, -2.0, top_z + 0.03)),
                      ("Light_Bottom", (0.0, -1.0, bot_z - 0.03)),
                      ("Light_Landing", (0.37, 6.05, -1.03 + dz))]:
        B.empty(name, loc, c_misc, size=0.2, kind="SPHERE")

    # hardpoints at the bottom of the model's own pylons, numbered from the left wing tip
    for i, (x, y, z) in enumerate(hp):
        B.empty("HP_%02d" % (i + 1), (x, y, z), c_hp, size=0.25, kind="SINGLE_ARROW",
                station=i + 1, store=B.DEFAULT_LOADOUT[i])
    weapons = B.build_weapons(c_weap)
    B.place_loadout(weapons, c_hp, c_load)

    # remove data the game file doesn't need (the 4096 textures, the original meshes)
    for im in list(bpy.data.images):
        bpy.data.images.remove(im)
    bpy.ops.outliner.orphans_purge(do_recursive=True)

    bpy.ops.wm.save_as_mainfile(filepath=OUT_BLEND, compress=True, relative_remap=True)
    print("saved", OUT_BLEND)


if __name__ == "__main__":
    main()
