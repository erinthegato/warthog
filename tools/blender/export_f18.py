"""export_f18.py - turns the F/A-18E Super Hornet (made by build_f18.py) into game data:
src/f18_data.c and src/f18_data.h (the Vita's low-poly jet, from models/f18/f18_vita.blend) and
src/pc/f18_pc_data.c (the PC's finer jet, from models/f18/f18.blend).

Run it from the repository folder with the "bpy" Python module:
    python tools/blender/build_f18.py                      (the PC model)
    F18_DETAIL=vita python tools/blender/build_f18.py      (the Vita model)
    python tools/blender/export_f18.py

The jet uses the same kind of meshes as the A-10 (A10Mesh, a10_data.h) and its parts come in the
same order (A10_BODY ... A10_GLASS), so the game builds it the same way. The fins, the windscreen
frame and the pilot are part of the body; both tailplanes (they move together) are the elevator;
the jet has no outside gun barrels (the M61 is inside the nose). The tailhook is extra.
The weapons are the game's own (the A-10's meshes): Sidewinders, Mavericks, GBU-12s, a pod, tanks.
"""
import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import export_a10 as ex  # noqa: E402  (mesh_data, write_mesh, g, fmt)

# A-10 part order -> F-18 objects (joined)
PARTS = [
    ("BODY", ["F18_Body", "F18_Fins", "F18_Frame", "F18_Pilot"]), ("WING", ["F18_Wing"]), ("PYLONS", ["F18_Pylons"]),
    ("GUN", []), ("FLAP_L", ["F18_Flap_L"]), ("FLAP_R", ["F18_Flap_R"]), ("AIL_L", ["F18_Aileron_L"]),
    ("AIL_R", ["F18_Aileron_R"]), ("ELEV", ["F18_Stab_L", "F18_Stab_R"]), ("RUD_L", ["F18_Rudder_L"]),
    ("RUD_R", ["F18_Rudder_R"]), ("CANOPY", ["F18_Canopy"]), ("GEAR", ["F18_Gear"]), ("GLASS", ["F18_Glass"]),
]
HINGES = ["Hinge_Flap_L", "Hinge_Flap_R", "Hinge_Aileron_L", "Hinge_Aileron_R", "Hinge_Stab_L",
          "Hinge_Rudder_L", "Hinge_Rudder_R", "Hinge_Canopy", None]
GUN_MUZZLE = (0.0, 0.38, 7.05)   # game space: the M61's port on top of the nose
LIGHTS = ["Light_Tip_L", "Light_Tip_R", "Light_Tail", "Light_Top", "Light_Bottom", "Light_Landing"]
# the Blender loadout -> the game's stores. The game has no AMRAAM yet: AIM-120 stations carry
# Mavericks on the wings and nothing on the cheeks, except the left cheek's targeting pod
LOADOUT = ["STORE_AIM9X2", "STORE_AGM65", "STORE_GBU12", "STORE_FUEL", "STORE_TGP", "STORE_NONE",
           "STORE_NONE", "STORE_FUEL", "STORE_GBU12", "STORE_AGM65", "STORE_AIM9X2"]


def joined(names):
    verts, idx = [], []
    for n in names:
        ob = bpy.data.objects.get(n)
        if ob is None:
            raise SystemExit("missing object " + n)
        v, i, _ = ex.mesh_data(ob, local=False)
        base = len(verts)
        verts.extend(v)
        idx.extend(k + base for k in i)
    if len(verts) > 65000:
        raise SystemExit("too many corners in %s" % names)
    return verts, idx


def ff(x):
    t = ex.fmt(x)
    return (t if "." in t else t + ".0") + "f"


def pt(name):
    ob = bpy.data.objects.get(name)
    if ob is None:
        raise SystemExit("missing empty " + name)
    p = ex.g(ob.matrix_world.translation)
    return "{%s, %s, %s}" % (ff(p[0]), ff(p[1]), ff(p[2]))


def parts(src, suffix):
    total = 0
    for enum, names in PARTS:
        if not names:
            continue
        v, i = joined(names)
        ex.write_mesh(src, "f18_%s%s" % (enum.lower(), suffix.lower()), v, i)
        total += len(i) // 3
    v, i = joined(["F18_Hook"])
    ex.write_mesh(src, "f18_hook%s" % suffix.lower(), v, i)
    total += len(i) // 3
    src.append("const A10Mesh F18_PARTS%s[A10_NUM_PARTS] = {" % suffix)
    for enum, names in PARTS:
        if not names:
            src.append("    {0, 0, 0, 0, 0},   /* GUN: inside the nose */")
            continue
        n = "f18_%s%s" % (enum.lower(), suffix.lower())
        src.append("    {%s_v, sizeof %s_v / sizeof %s_v[0], %s_i, sizeof %s_i / sizeof %s_i[0], 0}," % ((n,) * 6))
    src.append("};")
    n = "f18_hook%s" % suffix.lower()
    src.append("const A10Mesh F18_HOOK%s = {%s_v, sizeof %s_v / sizeof %s_v[0], %s_i, sizeof %s_i / sizeof %s_i[0], 0};" % ((suffix,) + (n,) * 6))
    return total


def export(blend, out_c, suffix, header):
    bpy.ops.wm.open_mainfile(filepath=blend)
    src = ["/* %s - the F/A-18E Super Hornet, made by tools/blender/export_f18.py from %s" % (os.path.basename(out_c), os.path.relpath(blend, REPO)),
           " * (modelled from scratch in tools/blender/build_f18.py). Do not edit by hand. */",
           '#include %s' % header, ""]
    total = parts(src, suffix)
    if not suffix:
        src.append("const float F18_HINGES[A10_NUM_HINGES][3] = {")
        for h in HINGES:
            src.append("    %s," % (pt(h) if h else "{%s, %s, %s}" % tuple(ff(x) for x in GUN_MUZZLE)))
        src.append("};")
        src.append("const float F18_HOOK_HINGE[3] = %s;" % pt("Hinge_Hook"))
        src.append("const float F18_LIGHTS[A10_NUM_LIGHTS][3] = {")
        src.extend("    %s," % pt(n) for n in LIGHTS)
        src.append("};")
        src.append("const float F18_EYE[3] = %s;" % pt("Eye"))
        src.append("const float F18_STATIONS[A10_NUM_STATIONS][3] = {")
        src.extend("    %s, /* station %d */" % (pt("HP_%02d" % k), k) for k in range(1, 12))
        src.append("};")
        src.append("const uint8_t F18_DEFAULT_LOADOUT[A10_NUM_STATIONS] = {%s};" % ", ".join(LOADOUT))
    with open(out_c, "w") as f:
        f.write("\n".join(src) + "\n")
    print("%s: %d triangles" % (out_c, total))


HEADER = """/* f18_data.h - the F/A-18E Super Hornet, made by tools/blender/export_f18.py. Do not edit by hand.
 * The parts come in the A-10's order (A10_BODY ... A10_GLASS of a10_data.h); GUN is empty. */
#ifndef F18_DATA_H
#define F18_DATA_H

#include "a10_data.h"

extern const A10Mesh F18_PARTS[A10_NUM_PARTS];
extern const A10Mesh F18_HOOK;                       /* the tailhook, turning about F18_HOOK_HINGE */
extern const float F18_HINGES[A10_NUM_HINGES][3];   /* A10_H_*; ELEV is the tailplanes' pivot, GUN the muzzle */
extern const float F18_HOOK_HINGE[3];
extern const float F18_LIGHTS[A10_NUM_LIGHTS][3];
extern const float F18_EYE[3];                      /* the pilot's eye */
extern const float F18_STATIONS[A10_NUM_STATIONS][3];
extern const uint8_t F18_DEFAULT_LOADOUT[A10_NUM_STATIONS];
#include "sim.h"   /* STORE_FUEL */

#endif
"""


def main():
    vita = os.path.join(REPO, "models", "f18", "f18_vita.blend")
    pc = os.path.join(REPO, "models", "f18", "f18.blend")
    export(vita, os.path.join(REPO, "src", "f18_data.c"), "", '"f18_data.h"')
    with open(os.path.join(REPO, "src", "f18_data.h"), "w") as f:
        f.write(HEADER)
    export(pc, os.path.join(REPO, "src", "pc", "f18_pc_data.c"), "_HI", '"../f18_data.h"\n#include "f18_pc_data.h"')
    with open(os.path.join(REPO, "src", "pc", "f18_pc_data.h"), "w") as f:
        f.write("/* f18_pc_data.h - the PC's finer F/A-18E (tools/blender/export_f18.py). Do not edit by hand. */\n"
                "#ifndef F18_PC_DATA_H\n#define F18_PC_DATA_H\n#include \"../f18_data.h\"\n"
                "extern const A10Mesh F18_PARTS_HI[A10_NUM_PARTS];\nextern const A10Mesh F18_HOOK_HI;\n#endif\n")


if __name__ == "__main__":
    main()
