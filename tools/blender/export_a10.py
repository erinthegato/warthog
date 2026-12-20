"""export_a10.py - turns models/a10.blend into src/a10_data.c and src/a10_data.h for the game.

Run it from the repository folder after changing the model in Blender:
    blender --background models/a10.blend --python tools/blender/export_a10.py
(or with the "bpy" Python module:  python tools/blender/export_a10.py)

What it reads from the .blend:
  - the plane's parts, by object name (A10_Body, A10_Wing, A10_Flap_L, ...; see PARTS below)
  - Hinge_* empties: the points control surfaces, the canopy and the gun turn about
  - Light_* empties: where the outside lights are
  - HP_01 .. HP_11 empties: the hardpoints. Their "store" property is the weapon hung there
    at the start (a store_id from below, or empty)
  - every object in the "Weapons" collection: one weapon each. Its origin is the point that hangs
    on the hardpoint. Properties: store_id, short_name, full_name, mass_kg
Colours come from each face's material. Smooth faces get smooth normals.

Blender is X right, Y forward, Z up; the game is x right, y up, z forward, so y and z swap.
"""
import math
import os

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))

# game part enum name -> Blender object name
PARTS = [
    ("BODY", "A10_Body"), ("WING", "A10_Wing"), ("PYLONS", "A10_Pylons"), ("GUN", "A10_Gun"),
    ("FLAP_L", "A10_Flap_L"), ("FLAP_R", "A10_Flap_R"), ("AIL_L", "A10_Aileron_L"), ("AIL_R", "A10_Aileron_R"),
    ("ELEV", "A10_Elevator"), ("RUD_L", "A10_Rudder_L"), ("RUD_R", "A10_Rudder_R"),
    ("CANOPY", "A10_Canopy"), ("GEAR", "A10_Gear"),
]
HINGES = [("FLAP_L", "Hinge_Flap_L"), ("FLAP_R", "Hinge_Flap_R"), ("AIL_L", "Hinge_Aileron_L"), ("AIL_R", "Hinge_Aileron_R"),
          ("ELEV", "Hinge_Elevator"), ("RUD_L", "Hinge_Rudder_L"), ("RUD_R", "Hinge_Rudder_R"),
          ("CANOPY", "Hinge_Canopy"), ("GUN", "Hinge_Gun")]
LIGHTS = [("TIP_L", "Light_Tip_L"), ("TIP_R", "Light_Tip_R"), ("TAIL", "Light_Tail"), ("TOP", "Light_Top"),
          ("BOTTOM", "Light_Bottom"), ("LANDING", "Light_Landing")]
NUM_STATIONS = 11


def g(v):
    """Blender point -> game point."""
    return (v[0], v[2], v[1])


def lin_to_srgb(c):
    c = max(0.0, min(1.0, c))
    return c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


def mat_colour(m):
    if m is None:
        return (128, 128, 128)
    if "game_colour" in m:
        return tuple(int(x) for x in m["game_colour"])
    c = m.diffuse_color
    return tuple(int(round(lin_to_srgb(c[i]) * 255)) for i in range(3))


def mesh_data(ob, local):
    """Triangles of an object as (corners, indices). Corners are (pos, normal, colour) in game space."""
    dg = bpy.context.evaluated_depsgraph_get()
    ev = ob.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    mw = None if local else ob.matrix_world
    nmat = None if local else ob.matrix_world.to_3x3().inverted().transposed()
    cols = [mat_colour(s.material) for s in ob.material_slots] or [(128, 128, 128)]
    cn = me.corner_normals
    verts, idx, seen = [], [], {}
    for tri in me.loop_triangles:
        colour = cols[min(tri.material_index, len(cols) - 1)]
        corners = []
        for li, vi in zip(tri.loops, tri.vertices):
            co = me.vertices[vi].co
            n = cn[li].vector if tri.use_smooth else tri.normal
            if mw is not None:
                co = mw @ co
                n = (nmat @ n).normalized()
            p = tuple(round(x, 3) for x in g(co))
            nn = tuple(round(x, 3) for x in g(n))
            key = (p, nn, colour)
            if key not in seen:
                seen[key] = len(verts)
                verts.append(key)
            corners.append(seen[key])
        # the game's front side: (b-a) x (c-a) points out. Swapping y and z mirrors the winding,
        # so check against the face normal and swap two corners when needed
        a, b, c = (verts[i][0] for i in corners)
        e1 = [b[i] - a[i] for i in range(3)]
        e2 = [c[i] - a[i] for i in range(3)]
        cr = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        fn = g(tri.normal if mw is None else (nmat @ tri.normal))
        if sum(cr[i] * fn[i] for i in range(3)) < 0:
            corners[1], corners[2] = corners[2], corners[1]
        idx.extend(corners)
    ev.to_mesh_clear()
    if len(verts) > 65000:
        raise SystemExit("%s has too many corners for the game (%d)" % (ob.name, len(verts)))
    return verts, idx


def fmt(x):
    s = ("%.3f" % x).rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


def write_mesh(out, name, verts, idx):
    out.append("static const A10Vert %s_v[%d] = {" % (name, len(verts)))
    line = ""
    for (p, n, c) in verts:
        item = "{{%s,%s,%s},{%s,%s,%s},{%d,%d,%d}}," % (fmt(p[0]), fmt(p[1]), fmt(p[2]), fmt(n[0]), fmt(n[1]), fmt(n[2]), c[0], c[1], c[2])
        if len(line) + len(item) > 120:
            out.append(line)
            line = ""
        line += item
    if line:
        out.append(line)
    out.append("};")
    out.append("static const uint16_t %s_i[%d] = {" % (name, len(idx)))
    for k in range(0, len(idx), 30):
        out.append(",".join(str(i) for i in idx[k:k + 30]) + ",")
    out.append("};")


def main():
    if not bpy.data.filepath:
        bpy.ops.wm.open_mainfile(filepath=os.path.join(REPO, "models", "a10.blend"))
    obj = bpy.data.objects
    src = []
    hdr = []
    stats = []

    src.append("/* a10_data.c - the A-10 model, made by tools/blender/export_a10.py from models/a10.blend.")
    src.append(" * Do not edit by hand: change the .blend in Blender and run the exporter again. */")
    src.append('#include "a10_data.h"')
    src.append("")

    total = 0
    for enum, name in PARTS:
        ob = obj.get(name)
        if ob is None:
            raise SystemExit("missing object " + name)
        v, i = mesh_data(ob, local=False)
        write_mesh(src, "part_" + enum.lower(), v, i)
        stats.append("%-14s %5d triangles" % (name, len(i) // 3))
        total += len(i) // 3
    src.append("const A10Mesh A10_PARTS[A10_NUM_PARTS] = {")
    for enum, name in PARTS:
        src.append("    {part_%s_v, sizeof part_%s_v / sizeof part_%s_v[0], part_%s_i, sizeof part_%s_i / sizeof part_%s_i[0]}," %
                   ((enum.lower(),) * 6))
    src.append("};")
    src.append("")

    def pt(name):
        ob = obj.get(name)
        if ob is None:
            raise SystemExit("missing empty " + name)
        p = g(ob.matrix_world.translation)
        def ff(x):
            t = fmt(x)
            return (t if "." in t else t + ".0") + "f"
        return "{%s, %s, %s}" % (ff(p[0]), ff(p[1]), ff(p[2]))

    src.append("const float A10_HINGES[A10_NUM_HINGES][3] = {")
    src.extend("    %s, /* %s */" % (pt(n), e) for e, n in HINGES)
    src.append("};")
    src.append("const float A10_LIGHTS[A10_NUM_LIGHTS][3] = {")
    src.extend("    %s, /* %s */" % (pt(n), e) for e, n in LIGHTS)
    src.append("};")

    # weapons
    weapons = sorted(bpy.data.collections["Weapons"].objects, key=lambda o: o.name)
    ids = []
    for ob in weapons:
        sid = str(ob.get("store_id", ob.name.replace("W_", ""))).upper()
        v, i = mesh_data(ob, local=True)
        write_mesh(src, "store_" + sid.lower(), v, i)
        ids.append((sid, ob))
        stats.append("%-14s %5d triangles" % (ob.name, len(i) // 3))
    src.append("const A10Store A10_STORES[NUM_STORES] = {")
    src.append('    {"", "Empty", 0, {0, 0, 0, 0}},')
    for sid, ob in ids:
        s = sid.lower()
        src.append('    {"%s", "%s", %d, {store_%s_v, sizeof store_%s_v / sizeof store_%s_v[0], store_%s_i, sizeof store_%s_i / sizeof store_%s_i[0]}},' %
                   (ob.get("short_name", sid), ob.get("full_name", sid), int(ob.get("mass_kg", 0)), s, s, s, s, s, s))
    src.append("};")

    # hardpoints
    stations, loadout = [], []
    for st in range(1, NUM_STATIONS + 1):
        hp = obj.get("HP_%02d" % st)
        if hp is None:
            raise SystemExit("missing hardpoint HP_%02d" % st)
        stations.append(pt(hp.name))
        key = str(hp.get("store", "")).upper()
        loadout.append("STORE_" + key if key else "STORE_NONE")
        if key and key not in [s for s, _ in ids]:
            raise SystemExit("HP_%02d has unknown store %s" % (st, key))
    src.append("const float A10_STATIONS[A10_NUM_STATIONS][3] = {")
    src.extend("    %s, /* station %d */" % (s, k + 1) for k, s in enumerate(stations))
    src.append("};")
    src.append("const uint8_t A10_DEFAULT_LOADOUT[A10_NUM_STATIONS] = {%s};" % ", ".join(loadout))

    hdr.append("/* a10_data.h - the A-10 model, made by tools/blender/export_a10.py from models/a10.blend.")
    hdr.append(" * Do not edit by hand: change the .blend in Blender and run the exporter again. */")
    hdr.append("#ifndef A10_DATA_H")
    hdr.append("#define A10_DATA_H")
    hdr.append("")
    hdr.append("#include <stdint.h>")
    hdr.append("")
    hdr.append("/* one corner: position and normal in plane space (x right, y up, z forward, metres), colour */")
    hdr.append("typedef struct { float p[3], n[3]; uint8_t c[3]; } A10Vert;")
    hdr.append("typedef struct { const A10Vert *v; int nv; const uint16_t *idx; int ni; } A10Mesh;")
    hdr.append("")
    hdr.append("enum { %s, A10_NUM_PARTS };" % ", ".join("A10_" + e for e, _ in PARTS))
    hdr.append("extern const A10Mesh A10_PARTS[A10_NUM_PARTS];")
    hdr.append("")
    hdr.append("/* points that moving parts turn about */")
    hdr.append("enum { %s, A10_NUM_HINGES };" % ", ".join("A10_H_" + e for e, _ in HINGES))
    hdr.append("extern const float A10_HINGES[A10_NUM_HINGES][3];")
    hdr.append("enum { %s, A10_NUM_LIGHTS };" % ", ".join("A10_L_" + e for e, _ in LIGHTS))
    hdr.append("extern const float A10_LIGHTS[A10_NUM_LIGHTS][3];")
    hdr.append("")
    hdr.append("/* weapons and pods (\"stores\"). Each mesh hangs from its own (0,0,0), pointing forward */")
    hdr.append("enum { STORE_NONE, %s, NUM_STORES };" % ", ".join("STORE_" + s for s, _ in ids))
    hdr.append("typedef struct { const char *name, *full_name; int mass_kg; A10Mesh mesh; } A10Store;")
    hdr.append("extern const A10Store A10_STORES[NUM_STORES];")
    hdr.append("")
    hdr.append("/* the 11 hardpoints, numbered from the left wing tip (1) to the right wing tip (11);")
    hdr.append(" * 6 is under the middle of the body. The point is the bottom of the pylon. */")
    hdr.append("#define A10_NUM_STATIONS %d" % NUM_STATIONS)
    hdr.append("extern const float A10_STATIONS[A10_NUM_STATIONS][3];")
    hdr.append("extern const uint8_t A10_DEFAULT_LOADOUT[A10_NUM_STATIONS];")
    hdr.append("")
    hdr.append("#endif")

    with open(os.path.join(REPO, "src", "a10_data.c"), "w") as f:
        f.write("\n".join(src) + "\n")
    with open(os.path.join(REPO, "src", "a10_data.h"), "w") as f:
        f.write("\n".join(hdr) + "\n")
    print("\n".join(stats))
    print("plane total %d triangles" % total)


if __name__ == "__main__":
    main()
