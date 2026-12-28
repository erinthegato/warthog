"""make_a10_pc.py - the PC version's higher-detail A-10, made from the same models/a10/a10.blend.

The Vita keeps the low-poly plane (about 3,200 triangles). This script takes that plane and, for the
PC only:
  - smooths every part with a subdivision surface, keeping the sharp edges (wing edges, panel
    corners, the tail) sharp, so the engines, the body and the canopy are round instead of faceted
  - builds round wheels with tread and hubs in place of the eight-sided ones
  - builds the 7-barrel GAU-8 gun in place of the simple barrel block (it spins when firing)
  - puts engine fans (blades and a spinner) in the two intakes
  - adds blade antennas on the back and belly and a pitot tube on the left wing tip
  - smooths the weapons the same way
and writes src/pc/a10_pc_data.c (A10_PARTS_HI and A10_STORES_HI). The PC draws these for planes
close to the camera and the Vita's low-poly ones further out. The parts, hinges, lights and
hardpoints stay exactly where they are, so src/a10_data.h is shared.

The A-10 parts are adapted from "A-10 Thunderbolt II - Free" by bohmerang (https://skfb.ly/oLXBn),
CC BY-NC-SA 4.0: see models/a10/LICENSE.md. The same licence covers this PC version.

Run it from the repository folder (the .blend is saved by Blender 5.3):
    blender --background --python tools/blender/make_a10_pc.py
(or with the "bpy" Python module:  python -I tools/blender/make_a10_pc.py)
Add --previews (after -- with blender) to also render pictures into models/previews/pc/.
"""
import math
import os
import sys

import bpy
import bmesh  # after bpy: the bpy module brings bmesh with it
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import export_a10  # noqa: E402

SHARP = math.radians(32)       # edges folded more than this stay sharp
LEVELS = {"A10_Gear": 0}       # subdivision levels; 2 when not listed
FLAT_DEG = float(os.environ.get("A10_FLAT_DEG", "2.0"))   # faces this close to flat are merged


def material(name, rgb):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m["game_colour"] = list(rgb)
    m.diffuse_color = tuple((c / 255.0) ** 2.2 for c in rgb) + (1.0,)
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = m.diffuse_color
    return m


def slot(ob, mat):
    for i, s in enumerate(ob.material_slots):
        if s.material == mat:
            return i
    ob.data.materials.append(mat)
    return len(ob.material_slots) - 1


def smooth_part(ob, levels):
    """Quads where the triangles allow, sharp edges creased, then a subdivision surface, applied."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
    bmesh.ops.join_triangles(bm, faces=bm.faces, angle_face_threshold=math.radians(12),
                             angle_shape_threshold=math.radians(40))
    crease = bm.edges.layers.float.get("crease_edge") or bm.edges.layers.float.new("crease_edge")
    for e in bm.edges:
        if not e.is_manifold or e.calc_face_angle(0) > SHARP:
            e[crease] = 1.0
    bm.to_mesh(ob.data)
    bm.free()
    if not levels:
        return
    m = ob.modifiers.new("PC smooth", "SUBSURF")
    m.levels = m.render_levels = levels
    m.boundary_smooth = "PRESERVE_CORNERS"
    # then merge the flat stretches back into bigger triangles: the curves keep their detail and the game
    # does not spend time on flat wing skin
    d = ob.modifiers.new("PC flat", "DECIMATE")
    d.decimate_type = "DISSOLVE"
    d.angle_limit = math.radians(FLAT_DEG)
    d.delimit = {"MATERIAL", "SHARP"}
    t = ob.modifiers.new("PC tris", "TRIANGULATE")
    t.quad_method = "SHORTEST_DIAGONAL"
    dg = bpy.context.evaluated_depsgraph_get()
    new = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    ob.modifiers.clear()
    old = ob.data
    for o in bpy.data.objects:        # the loadout preview shares the weapons' meshes
        if o.data == old:
            o.data = new
    bpy.data.meshes.remove(old)


def shade(ob):
    """Smooth shading, with every edge folded more than SHARP (and every open edge) kept sharp."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    for f in bm.faces:
        f.smooth = True
    for e in bm.edges:
        e.smooth = e.is_manifold and e.calc_face_angle(0) <= SHARP
    bm.to_mesh(ob.data)
    bm.free()


def add_geom(ob, build):
    """build(bm, mat_index) adds faces in the object's own space (all A-10 parts sit at the origin)."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    build(bm)
    bm.to_mesh(ob.data)
    bm.free()


def spin_profile(bm, profile, axis_pt, axis, segs, mat, loop=False):
    """Lathe a profile [(r, t), ...] (r from the axis, t along it) all the way round. A profile that
    starts and ends on the axis, or a loop (last point joined back to the first), makes a closed solid."""
    axis = Vector(axis).normalized()
    side = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    u = axis.cross(side).normalized()
    w = axis.cross(u)
    base = Vector(axis_pt)
    on_axis = {j: bm.verts.new(base + axis * t) for j, (r, t) in enumerate(profile) if r < 1e-6}
    rings = []
    for k in range(segs):
        a = 2 * math.pi * k / segs
        d = u * math.cos(a) + w * math.sin(a)
        rings.append([on_axis[j] if j in on_axis else bm.verts.new(base + axis * t + d * r)
                      for j, (r, t) in enumerate(profile)])
    n = len(profile)
    faces = []
    for k in range(segs):
        r0, r1 = rings[k], rings[(k + 1) % segs]
        for j in range(n if loop else n - 1):
            j1 = (j + 1) % n
            q = []
            for v in (r0[j], r0[j1], r1[j1], r1[j]):
                if v not in q:
                    q.append(v)
            if len(q) < 3:
                continue
            f = bm.faces.new(q)
            f.material_index = mat
            faces.append(f)
    bmesh.ops.recalc_face_normals(bm, faces=faces)
    return faces


def box(bm, centre, size, rot, mat):
    out = bmesh.ops.create_cube(bm, size=1.0)
    vs = out["verts"]
    m = Matrix.Translation(centre) @ rot @ Matrix.Diagonal(Vector(size).to_4d())
    bmesh.ops.transform(bm, matrix=m, verts=vs)
    for f in {f for v in vs for f in v.link_faces}:
        f.material_index = mat
        f.smooth = False


def ray_down(ob, x, y, z_from, up=False):
    """Where a straight line down (or up) at x, y meets a part's surface."""
    origin = Vector((x, y, z_from))
    d = Vector((0, 0, 1 if up else -1))
    hit, loc, nor, _ = ob.ray_cast(origin, d)
    return loc if hit else None


# ------------------------------------------------------------------ the new details

def wheels(gear, black, metal):
    """The three eight-sided wheels -> round tyres with a tread and a hub."""
    bm = bmesh.new()
    bm.from_mesh(gear.data)
    bm.faces.ensure_lookup_table()
    bi = [i for i, s in enumerate(gear.material_slots) if s.material and s.material.name == "LP Black"]
    todo = {f.index for f in bm.faces if f.material_index in bi}
    found = []
    while todo:
        stack, isl = [todo.pop()], []
        while stack:
            f = bm.faces[stack.pop()]
            isl.append(f)
            for e in f.edges:
                for g in e.link_faces:
                    if g.index in todo:
                        todo.remove(g.index)
                        stack.append(g.index)
        vs = {v for f in isl for v in f.verts}
        lo = Vector([min(v.co[i] for v in vs) for i in range(3)])
        hi = Vector([max(v.co[i] for v in vs) for i in range(3)])
        found.append((lo, hi))
    kill = set()
    for lo, hi in found:
        pad = Vector((0.03, 0.01, 0.01))
        for f in bm.faces:
            if all(lo.x - pad.x <= v.co.x <= hi.x + pad.x and lo.y - pad.y <= v.co.y <= hi.y + pad.y and
                   lo.z - pad.z <= v.co.z <= hi.z + pad.z for v in f.verts):
                kill.add(f)
    bmesh.ops.delete(bm, geom=list(kill), context="FACES_ONLY")
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context="VERTS")
    for lo, hi in found:
        c = (lo + hi) / 2
        width = hi.x - lo.x
        r = (hi.z - lo.z) / 2
        hw = width / 2
        # tyre: shoulder-rounded tread with shallow grooves, sidewalls down to the rim
        rim = r * 0.58
        prof = [(rim, -hw * 0.86), (r * 0.80, -hw), (r * 0.95, -hw * 0.93), (r, -hw * 0.72),
                (r, -hw * 0.30), (r * 0.985, -hw * 0.22), (r * 0.985, -hw * 0.14), (r, -hw * 0.06),
                (r, hw * 0.06), (r * 0.985, hw * 0.14), (r * 0.985, hw * 0.22), (r, hw * 0.30),
                (r, hw * 0.72), (r * 0.95, hw * 0.93), (r * 0.80, hw), (rim, hw * 0.86)]
        spin_profile(bm, prof, c, (1, 0, 0), 40, black, loop=True)
        # hub: dished wheel with a centre cap, both sides
        hub = [(0.0, -hw * 0.62), (rim * 0.30, -hw * 0.62), (rim * 0.36, -hw * 0.70), (rim * 0.92, -hw * 0.70),
               (rim, -hw * 0.86), (rim, hw * 0.86), (rim * 0.92, hw * 0.70), (rim * 0.36, hw * 0.70),
               (rim * 0.30, hw * 0.62), (0.0, hw * 0.62)]
        spin_profile(bm, hub, c, (1, 0, 0), 24, metal)
    bm.to_mesh(gear.data)
    bm.free()
    return found


def gau8(gun, metal, dark):
    """The GAU-8: seven barrels round the spin axis, two clamps and the rear drum."""
    hinge = bpy.data.objects["Hinge_Gun"].matrix_world.translation
    cx, cz = hinge.x, hinge.z
    ys = [v.co.y for v in gun.data.vertices]
    y0, y1 = min(ys), max(ys)
    gun.data.clear_geometry()
    mi_m = slot(gun, metal)
    mi_d = slot(gun, dark)

    def build(bm):
        ring_r = 0.082
        for k in range(7):
            a = 2 * math.pi * k / 7
            p = Vector((cx + ring_r * math.cos(a), y0 + 0.08, cz + ring_r * math.sin(a)))
            L = (y1 + 0.06) - (y0 + 0.08)
            # a barrel with its dark bore
            spin_profile(bm, [(0.0, L - 0.005), (0.013, L - 0.005), (0.013, L), (0.024, L), (0.024, 0.0), (0.0, 0.0)],
                         p, (0, 1, 0), 10, mi_m)
        centre = Vector((cx, 0, cz))
        for yc, rr, ln in ((y0 + 0.30, 0.125, 0.05), (y1 - 0.12, 0.12, 0.04)):
            spin_profile(bm, [(0.10, -ln), (rr, -ln), (rr, ln), (0.10, ln)], centre + Vector((0, yc, 0)), (0, 1, 0), 20, mi_d, loop=True)
        spin_profile(bm, [(0.0, 0.0), (0.12, 0.0), (0.145, 0.03), (0.145, 0.10), (0.11, 0.12), (0.0, 0.12)],
                     centre + Vector((0, y0, 0)), (0, 1, 0), 20, mi_d)
    add_geom(gun, build)


def engine_fans(wing, metal, dark):
    """A spinner and 18 blades in each intake (the black discs at the front of the engine pods)."""
    bi = [i for i, s in enumerate(wing.material_slots) if s.material and s.material.name == "LP Black"]
    centres = []
    bm = bmesh.new()
    bm.from_mesh(wing.data)
    bi_set = set(bi)
    for right in (False, True):
        pts = [v.co.copy() for f in bm.faces if f.material_index in bi_set and f.normal.y > 0.95
               and (f.calc_center_median().x > 0) == right for v in f.verts]
        if not pts:
            continue
        lo = Vector([min(p[i] for p in pts) for i in range(3)])
        hi = Vector([max(p[i] for p in pts) for i in range(3)])
        c = (lo + hi) / 2
        r = (hi.x - lo.x) / 2
        centres.append((c, r))
    mi_m = slot(wing, metal)
    mi_d = slot(wing, dark)
    for c, r in centres:
        y = c.y + 0.004
        # spinner cone
        spin_profile(bm, [(0.0, 0.26), (r * 0.10, 0.22), (r * 0.22, 0.12), (r * 0.30, 0.0), (0.0, 0.0)],
                     Vector((c.x, y, c.z)), (0, 1, 0), 20, mi_m)
        # blades: thin twisted plates from the spinner to near the lip
        n = 18
        for k in range(n):
            a = 2 * math.pi * (k + 0.5) / n
            mid = (r * 0.30 + r * 0.93) / 2
            ln = r * 0.93 - r * 0.30
            rot = Matrix.Rotation(a, 4, "Y") @ Matrix.Rotation(math.radians(35), 4, "X")
            pos = Vector((c.x + mid * math.cos(a), y + 0.05, c.z - mid * math.sin(a)))
            box(bm, pos, (ln, 0.008, 2 * math.pi * mid / n * 0.62), rot, mi_d)
    # the exhausts: the flat backs of the pods turn dark, with a cone in the middle
    mi_x = slot(wing, material("PC Exhaust", (46, 44, 42)))
    for c, r in centres:
        back = [f for f in bm.faces if f.normal.y < -0.95 and
                all((v.co.x - c.x) ** 2 + (v.co.z - c.z) ** 2 < (r * 1.15) ** 2 for v in f.verts) and
                f.calc_center_median().y < c.y - 1.0]
        if not back:
            continue
        yb = min(f.calc_center_median().y for f in back)
        for f in back:
            f.material_index = mi_x
        spin_profile(bm, [(0.0, -0.30), (r * 0.12, -0.26), (r * 0.30, -0.10), (r * 0.36, 0.0), (0.0, 0.0)],
                     Vector((c.x, yb - 0.004, c.z)), (0, 1, 0), 20, mi_d)
    bm.to_mesh(wing.data)
    bm.free()
    return centres


def antennas_and_pitot(body, wing, metal, dark):
    """Blade antennas on the back and the belly, and the pitot tube on the left wing tip."""
    mi = slot(body, dark)

    def blade(bm, base, up, height, length):
        s = 1 if up else -1
        v = [bm.verts.new(base + Vector(p)) for p in (
            (-0.012, -length / 2, 0), (-0.012, length / 2, 0), (-0.012, length * 0.05, s * height), (-0.012, -length * 0.35, s * height),
            (0.012, -length / 2, 0), (0.012, length / 2, 0), (0.012, length * 0.05, s * height), (0.012, -length * 0.35, s * height))]
        for q in ((0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)):
            f = bm.faces.new([v[i] for i in q])
            f.material_index = mi
        bmesh.ops.recalc_face_normals(bm, faces=list({f for x in v for f in x.link_faces}))

    spots = []
    for y, up, h, ln in ((-1.2, True, 0.26, 0.30), (2.6, True, 0.16, 0.22), (-0.3, False, 0.22, 0.26), (3.4, False, 0.16, 0.20)):
        hit = ray_down(body, 0.0, y, 5.0) if up else ray_down(body, 0.0, y, -5.0, up=True)
        if hit is not None:
            spots.append((hit - Vector((0, 0, 0.02 if up else -0.02)), up, h, ln))
    add_geom(body, lambda bm: [blade(bm, p, up, h, ln) for p, up, h, ln in spots])

    tip = bpy.data.objects["Light_Tip_L"].matrix_world.translation
    mw = slot(wing, metal)
    # the wing's leading edge at the tip: the most forward wing point near the tip's span and height
    near = [v.co for v in wing.data.vertices if abs(v.co.x - (tip.x + 0.35)) < 0.25 and abs(v.co.z - tip.z) < 0.3]
    if near:
        front = max(near, key=lambda p: p.y)
        base = Vector((tip.x + 0.35, front.y - 0.05, front.z))

        def build(bm):
            spin_profile(bm, [(0.0, 0.0), (0.035, 0.0), (0.035, 0.45), (0.018, 0.55), (0.012, 1.15), (0.0, 1.16)],
                         base, (0, 1, 0), 12, mw)
        add_geom(wing, build)
    return spots


def main(previews=False):
    bpy.ops.wm.open_mainfile(filepath=os.path.join(REPO, "models", "a10", "a10.blend"))
    metal = material("PC Metal", (150, 152, 156))
    dark = material("PC Dark metal", (70, 72, 76))
    black = bpy.data.materials.get("LP Black") or material("PC Tyre", (28, 28, 30))
    obj = bpy.data.objects

    # smooth the parts first; the new details are built round and go on afterwards
    for _, name in export_a10.PARTS:
        if name not in ("A10_Gear", "A10_Gun"):
            smooth_part(obj[name], 2)
    for ob in bpy.data.collections["Weapons"].objects:
        smooth_part(ob, 2)

    gear = obj["A10_Gear"]
    found = wheels(gear, slot(gear, black), slot(gear, metal))
    print("wheels rebuilt:", len(found))
    gau8(obj["A10_Gun"], metal, dark)
    fans = engine_fans(obj["A10_Wing"], metal, dark)
    print("engine fans:", len(fans))
    spots = antennas_and_pitot(obj["A10_Body"], obj["A10_Wing"], metal, dark)
    print("antennas:", len(spots))

    for _, name in export_a10.PARTS:
        shade(obj[name])
    for ob in bpy.data.collections["Weapons"].objects:
        shade(ob)

    out_c = os.path.join(REPO, "src", "pc", "a10_pc_data.c")
    hdr = export_a10.main(out_c=out_c, out_h=False, skin=False, suffix="_HI", include='"a10_pc_data.h"',
                          note="This is the PC's higher-detail version (A10_PARTS_HI, A10_STORES_HI), made by "
                               "tools/blender/make_a10_pc.py.")
    with open(os.path.join(REPO, "src", "a10_data.h")) as f:
        if f.read() != hdr:
            raise SystemExit("the PC model's parts no longer match src/a10_data.h: run export_a10.py first")
    print("wrote", os.path.relpath(out_c, REPO))

    if previews:
        import render_previews
        render_previews.OUT = os.path.join(REPO, "models", "previews", "pc")
        render_previews.main()


if __name__ == "__main__":
    main(previews="--previews" in sys.argv)
