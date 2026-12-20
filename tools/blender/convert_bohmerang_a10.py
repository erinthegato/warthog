"""convert_bohmerang_a10.py - makes the game's A-10 (models/a10/a10.blend) from bohmerang's
"A-10 Thunderbolt II - Free" model (https://skfb.ly/oLXBn, CC BY-NC-SA 4.0; see models/a10/LICENSE.md).

The original is far too detailed for the PS Vita (about 48,000 triangles and 4096 x 4096 textures),
so this script:
  - turns it to the game's axes and size (metres, X right, Y forward, Z up, wheels 1.7 m below the origin)
  - drops the tiny parts nobody can see on a 480 x 272 screen
  - splits off the parts that move (ailerons, flaps, elevators, rudders, canopy, gun barrels, gear)
  - cuts each part down to a few hundred triangles
  - shrinks the colour texture to 512 x 512 (the Vita renderer has no normal or shine maps)
  - adds our weapons, the 11 hardpoints (on the model's own pylons), hinges and lights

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
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_a10 as B  # noqa: E402  (our weapons, materials and helpers)

REPO = B.REPO
OUT_DIR = os.path.join(REPO, "models", "a10")
OUT_BLEND = os.path.join(OUT_DIR, "a10.blend")
SKIN_PNG = os.path.join(OUT_DIR, "a10_skin_512.png")
SRC = os.environ.get("A10_SOURCE", os.path.join(OUT_DIR, "source", "A-10.blend"))
SKIN_SIZE = 512

GEAR_H = 1.7          # the game's wheels are this far below the plane's origin
TINY = 0.15           # parts smaller than this (metres, corner to corner) are dropped

# how many triangles each game part may keep
BUDGET = {
    "A10_Body": 1250, "A10_Wing": 820, "A10_Pylons": 150, "A10_Gun": 48,
    "A10_Aileron_L": 60, "A10_Aileron_R": 60, "A10_Flap_L": 50, "A10_Flap_R": 50,
    "A10_Elevator": 120, "A10_Rudder_L": 56, "A10_Rudder_R": 56,
    "A10_Canopy": 90, "A10_Glass": 30, "A10_Gear": 340, "A10_Cockpit": 180,
}
# fewest triangles a loose piece keeps (struts, doors and pylon blades are many small pieces)
FLOOR = {"A10_Gear": 6, "A10_Pylons": 6, "A10_Cockpit": 6}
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
    names = ["A-10-airframe", "A-10-canopy", "A-10-cockpit", "A-10-landingOn"]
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


def simple_tyres(ob, sides=12):
    """Takes each big wheel (a round piece turning about X) out of the gear and returns plain
    12-sided ones in an object of their own, with the texture copied over from the original wheels.
    Cutting down a detailed tyre leaves a diamond, so the new tyres skip the cut-down."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    wheels, gone = [], []
    for group, mn, mx in islands(bm):
        d = mx - mn
        if tri_count(group) >= 500 and d.x < d.y * 0.7 and abs(d.y - d.z) < 0.2 * d.y:
            wheels.append(((mn + mx) / 2, d))
            gone += group
    # the original wheels, to copy the texture from
    src = ob.copy()
    src.data = ob.data.copy()
    bpy.context.scene.collection.objects.link(src)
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
                a = 2 * math.pi * k / sides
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
    me.uv_layers.new(name=src.data.uv_layers.active.name)
    for mat in src.data.materials:
        me.materials.append(mat)
    tyres = bpy.data.objects.new("A10_Tyres", me)
    bpy.context.scene.collection.objects.link(tyres)
    copy_uvs(tyres, src)
    bpy.data.objects.remove(src)
    return tyres, len(me.polygons)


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


def copy_uvs(dst, src, mirrored=False):
    """Gives each triangle of `dst` the texture of `src` (the same surface before it was cut down).
    With `mirrored`, dst is a mirror copy of the other side that still has that side's texture places:
    the original model maps most of its left side as a mirror image (across the texture) of the right,
    so where that holds the mirrored places are used as they are. Elsewhere each corner is placed in
    the piece of the texture of the nearest source triangle facing the same way (a triangle never
    spreads across two pieces of the texture, which smears it)."""
    sbm = bmesh.new()
    sbm.from_mesh(src.data)
    bmesh.ops.triangulate(sbm, faces=sbm.faces[:])
    sbm.faces.ensure_lookup_table()
    suv = sbm.loops.layers.uv.active
    tree = BVHTree.FromBMesh(sbm)
    dbm = bmesh.new()
    dbm.from_mesh(dst.data)
    duv = dbm.loops.layers.uv.active or dbm.loops.layers.uv.new()

    def source_face(c, n):
        # thin wings have their top and bottom close together: look along the face's own normal
        for d in (0.03, 0.1):
            hit = tree.ray_cast(c + n * d, -n, 2 * d + 0.05)
            if hit[2] is not None and sbm.faces[hit[2]].normal.dot(n) > 0.3:
                return sbm.faces[hit[2]], hit[0]
        hit = tree.find_nearest(c)
        return (sbm.faces[hit[2]], hit[0]) if hit[2] is not None else (None, None)

    def uv_on(sf, p):
        a, b, c = (l.vert.co for l in sf.loops)
        ua, ub, uc = (l[suv].uv.to_3d() for l in sf.loops)
        q = p - sf.normal * (p - a).dot(sf.normal)
        return barycentric_transform(q, a, b, c, ua, ub, uc).to_2d()

    found = []
    for f in dbm.faces:
        sf, hit = source_face(f.calc_center_median(), f.normal)
        found.append((f, sf, uv_on(sf, hit) if sf else None))
    if mirrored and found:
        ks = sorted(want.x + sum(l[duv].uv.x for l in f.loops) / len(f.loops)
                    for f, sf, want in found if sf)
        k = ks[len(ks) // 2]
        # the whole piece is mapped as a mirror image if most of its faces agree (a single face's
        # check is not reliable: the look-up can land on a nearby part)
        errs = sorted((Vector((k - sum(l[duv].uv.x for l in f.loops) / len(f.loops),
                               sum(l[duv].uv.y for l in f.loops) / len(f.loops))) - want).length
                      for f, sf, want in found if sf)
        if errs[len(errs) // 2] < 0.05:
            for f, sf, want in found:
                for l in f.loops:
                    l[duv].uv = Vector((k - l[duv].uv.x, l[duv].uv.y))
            found = []
    for f, sf, want in found:
        if sf is None:
            continue
        for l in f.loops:
            l[duv].uv = uv_on(sf, l.vert.co)
    dbm.to_mesh(dst.data)
    dbm.free()
    sbm.free()


def mirror_of(right, left_original):
    """A mirror copy of `right` for the left side, with the texture taken from the left original
    (the two sides have their own markings), which it replaces."""
    me = right.data.copy()
    me.transform(Matrix.Scale(-1, 4, (1, 0, 0)))
    me.flip_normals()
    ob = bpy.data.objects.new(left_original.name + "_m", me)
    for col in right.users_collection:
        col.objects.link(ob)
    copy_uvs(ob, left_original, mirrored=True)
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
    # smooth shading, with sharp edges kept sharp
    for p in main.data.polygons:
        p.use_smooth = True
    try:
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(40))
    except Exception:
        pass
    main.data.calc_loop_triangles()
    return main, len(main.data.loop_triangles)


def make_skin_material():
    """The 512 x 512 colour texture, made from the original 4096 x 4096 one."""
    src_img = None
    for im in bpy.data.images:
        if im.name.startswith("BaseColor"):
            src_img = im
    if src_img is None:
        raise SystemExit("no BaseColor image in the source file")
    os.makedirs(OUT_DIR, exist_ok=True)
    tmp = os.path.join(OUT_DIR, "_basecolor_full.png")
    src_img.filepath_raw = tmp
    src_img.file_format = "PNG"
    src_img.save()
    try:
        from PIL import Image
        Image.open(tmp).convert("RGB").resize((SKIN_SIZE, SKIN_SIZE), Image.LANCZOS).save(SKIN_PNG)
    except ImportError:
        img = bpy.data.images.load(tmp)
        img.scale(SKIN_SIZE, SKIN_SIZE)
        img.filepath_raw = SKIN_PNG
        img.save()
    os.remove(tmp)
    img = bpy.data.images.load(SKIN_PNG, check_existing=True)
    img.filepath = "//a10_skin_512.png"
    m = bpy.data.materials.new("A10_Skin")
    m.use_nodes = True
    nt = m.node_tree
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = img
    tex.interpolation = "Closest"
    bsdf = nt.nodes["Principled BSDF"]
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value = 0.6
    m["game_texture"] = "a10_skin_512.png"
    return m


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
    skin = make_skin_material()
    glass = B.mat("Glass")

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

    # the cockpit tub (seen through the canopy from outside) goes with the body
    ck = src["A-10-cockpit"]
    ck.name = "A10_Cockpit"
    ck.users_collection[0].objects.unlink(ck)
    c_plane.objects.link(ck)
    drop_tiny(ck, 0.3)
    parts["A10_Cockpit"] = ck
    gear = src["A-10-landingOn"]
    gear.name = "A10_Gear"
    gear.users_collection[0].objects.unlink(gear)
    c_plane.objects.link(gear)
    drop_tiny(gear, 0.3)
    tyres, n_tyres = simple_tyres(gear)
    parts["A10_Gear"] = gear

    drop_tiny(parts["A10_Pylons"], 0.3)
    drop_tiny(parts["A10_Gun"], 0.12)
    for name, ob in parts.items():
        set_material(ob, glass if name in ("A10_Canopy", "A10_Glass") else skin)

    total = 0
    for name in sorted(parts):
        parts[name], n = cut_down(parts[name], BUDGET[name], FLOOR.get(name, 8))
        total += n
        print("%-14s %5d triangles" % (name, n))
    # the plain tyres join the gear after its cut-down
    set_material(tyres, skin)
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

    # the cockpit tub is drawn with the body
    tub = parts.pop("A10_Cockpit")
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    tub.select_set(True)
    parts["A10_Body"].select_set(True)
    bpy.context.view_layer.objects.active = parts["A10_Body"]
    bpy.ops.object.join()
    print("plane total %d triangles" % total)

    # remove what is left of the original
    for ob in list(scene.collection.objects):
        bpy.data.objects.remove(ob)
    # wheels on the ground
    for ob in parts.values():
        ob.data.transform(Matrix.Translation((0, 0, dz)))
    flap_z += dz
    gun_z += dz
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
        if im.users == 0 or im.name.startswith(("BaseColor", "Normal", "Metallic", "Roughness")):
            bpy.data.images.remove(im)
    bpy.ops.outliner.orphans_purge(do_recursive=True)

    bpy.ops.wm.save_as_mainfile(filepath=OUT_BLEND, compress=True, relative_remap=True)
    print("saved", OUT_BLEND)


if __name__ == "__main__":
    main()
