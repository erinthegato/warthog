"""export_ah64.py - turns the AH-64D Apache (made by build_ah64.py) into game data:
src/ah64_data.c and src/ah64_data.h (the Vita's low-poly helicopter, from models/ah64/ah64_vita.blend)
and src/pc/ah64_pc_data.c (the PC's finer one, from models/ah64/ah64.blend).

Run it from the repository folder with the "bpy" Python module:
    python tools/blender/build_ah64.py                      (the PC model)
    AH64_DETAIL=vita python tools/blender/build_ah64.py     (the Vita model)
    python tools/blender/export_ah64.py

The Apache uses the A-10's kind of meshes (A10Mesh, a10_data.h) with its parts in the same order
(A10_BODY ... A10_GLASS), so the game builds it the same way. It has no flaps, ailerons or rudders
(those parts are empty); the stabilator is the elevator; the pilot's right door is the canopy.
The main rotor, the tail rotor and the two weapons (Hellfire rack, Hydra pod) are extra meshes.
"""
import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import export_a10 as ex  # noqa: E402  (mesh_data, write_mesh, g, fmt)

PARTS = [
    ("BODY", ["AH64_Body", "AH64_Frame"]), ("WING", ["AH64_Wing"]), ("PYLONS", ["AH64_Pylons"]),
    ("GUN", ["AH64_Gun"]), ("FLAP_L", []), ("FLAP_R", []), ("AIL_L", []), ("AIL_R", []),
    ("ELEV", ["AH64_Stab"]), ("RUD_L", []), ("RUD_R", []), ("CANOPY", ["AH64_Canopy"]),
    ("GEAR", ["AH64_Gear"]), ("GLASS", ["AH64_Glass"]),
]
EXTRA = [("ROTOR", ["AH64_Rotor"]), ("TROTOR", ["AH64_TailRotor"]),
         ("HF4", ["Store_HF4"]), ("M261", ["Store_M261"])]
# A10_H_* order; None = the Apache has no such part
HINGES = [None, None, None, None, "Hinge_Stab", None, None, "Hinge_Canopy", "Gun_Muzzle"]
LIGHTS = ["Light_Tip_L", "Light_Tip_R", "Light_Tail", "Light_Top", "Light_Bottom", "Light_Landing"]
STORE_OF = {"HF4": "STORE_HF4", "M261": "STORE_M261", "": "STORE_NONE"}


def joined(names, local=False):
    verts, idx = [], []
    for n in names:
        ob = bpy.data.objects.get(n)
        if ob is None:
            raise SystemExit("missing object " + n)
        v, i, _ = ex.mesh_data(ob, local=local)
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


def ref(n):
    return "{%s_v, sizeof %s_v / sizeof %s_v[0], %s_i, sizeof %s_i / sizeof %s_i[0], 0}" % ((n,) * 6)


def parts(src, suffix):
    total = 0
    s = suffix.lower()
    for enum, names in PARTS:
        if not names:
            continue
        v, i = joined(names)
        ex.write_mesh(src, "ah64_%s%s" % (enum.lower(), s), v, i)
        total += len(i) // 3
    for enum, names in EXTRA:
        # the stores are drawn hanging from their own (0,0,0), so they keep their own space
        v, i = joined(names, local=enum in ("HF4", "M261"))
        ex.write_mesh(src, "ah64_%s%s" % (enum.lower(), s), v, i)
        total += len(i) // 3
    src.append("const A10Mesh AH64_PARTS%s[A10_NUM_PARTS] = {" % suffix)
    for enum, names in PARTS:
        if not names:
            src.append("    {0, 0, 0, 0, 0},   /* %s: the Apache has none */" % enum)
        else:
            src.append("    %s," % ref("ah64_%s%s" % (enum.lower(), s)))
    src.append("};")
    for enum, _ in EXTRA:
        src.append("const A10Mesh AH64_%s%s = %s;" % (enum, suffix, ref("ah64_%s%s" % (enum.lower(), s))))
    return total


def export(blend, out_c, suffix, header):
    bpy.ops.wm.open_mainfile(filepath=blend)
    src = ["/* %s - the AH-64D Apache, made by tools/blender/export_ah64.py from %s" % (os.path.basename(out_c), os.path.relpath(blend, REPO)),
           " * (modelled from scratch in tools/blender/build_ah64.py). Do not edit by hand. */",
           '#include %s' % header, ""]
    total = parts(src, suffix)
    if not suffix:
        src.append("const float AH64_HINGES[A10_NUM_HINGES][3] = {")
        for h in HINGES:
            src.append("    %s," % (pt(h) if h else "{0.0f, 0.0f, 0.0f}"))
        src.append("};")
        src.append("const float AH64_GUN_PIVOT[3] = %s;" % pt("Hinge_Gun"))
        src.append("const float AH64_ROTOR_HUB[3] = %s;" % pt("Hinge_Rotor"))
        src.append("const float AH64_TROTOR_HUB[3] = %s;" % pt("Hinge_TailRotor"))
        src.append("const float AH64_LIGHTS[A10_NUM_LIGHTS][3] = {")
        src.extend("    %s," % pt(n) for n in LIGHTS)
        src.append("};")
        src.append("const float AH64_EYE[3] = %s;" % pt("Eye"))
        src.append("const float AH64_EYE_GUNNER[3] = %s;" % pt("Eye_Gunner"))
        src.append("const float AH64_CONTACT_MAIN[3] = %s;" % pt("Contact_Main"))
        src.append("const float AH64_CONTACT_TAIL[3] = %s;" % pt("Contact_Tail"))
        src.append("const float AH64_STATIONS[A10_NUM_STATIONS][3] = {")
        src.extend("    %s, /* station %d */" % (pt("HP_%02d" % k), k) for k in range(1, 12))
        src.append("};")
        load = [STORE_OF[bpy.data.objects["HP_%02d" % k].get("store", "")] for k in range(1, 12)]
        src.append("const uint8_t AH64_DEFAULT_LOADOUT[A10_NUM_STATIONS] = {%s};" % ", ".join(load))
    with open(out_c, "w") as f:
        f.write("\n".join(src) + "\n")
    print("%s: %d triangles" % (out_c, total))


HEADER = """/* ah64_data.h - the AH-64D Apache, made by tools/blender/export_ah64.py. Do not edit by hand.
 * The parts come in the A-10's order (A10_BODY ... A10_GLASS of a10_data.h); the flaps, ailerons and
 * rudders are empty, ELEV is the stabilator, CANOPY the pilot's door and GUN the 30 mm turret. */
#ifndef AH64_DATA_H
#define AH64_DATA_H

#include "a10_data.h"

extern const A10Mesh AH64_PARTS[A10_NUM_PARTS];
extern const A10Mesh AH64_ROTOR;                     /* main rotor, turning about AH64_ROTOR_HUB (up) */
extern const A10Mesh AH64_TROTOR;                    /* tail rotor, turning about AH64_TROTOR_HUB (sideways) */
extern const A10Mesh AH64_HF4;                       /* M299 rack with four Hellfires (from its own 0,0,0) */
extern const A10Mesh AH64_M261;                      /* M261 pod, 19 Hydra rockets */
extern const float AH64_HINGES[A10_NUM_HINGES][3];  /* A10_H_*; ELEV the stabilator, GUN the muzzle */
extern const float AH64_GUN_PIVOT[3];               /* the turret turns and lifts about here */
extern const float AH64_ROTOR_HUB[3], AH64_TROTOR_HUB[3];
extern const float AH64_LIGHTS[A10_NUM_LIGHTS][3];
extern const float AH64_EYE[3];                     /* the pilot (back seat) */
extern const float AH64_EYE_GUNNER[3];              /* the gunner (front seat) */
/* where the main wheels and the tail wheel touch the ground (the tail wheel is short, so on the
 * ground the Apache sits a little nose-up) */
extern const float AH64_CONTACT_MAIN[3], AH64_CONTACT_TAIL[3];
extern const float AH64_STATIONS[A10_NUM_STATIONS][3];
extern const uint8_t AH64_DEFAULT_LOADOUT[A10_NUM_STATIONS];
#include "sim.h"   /* STORE_HF4, STORE_M261 */

#endif
"""


def main():
    vita = os.path.join(REPO, "models", "ah64", "ah64_vita.blend")
    pc = os.path.join(REPO, "models", "ah64", "ah64.blend")
    export(vita, os.path.join(REPO, "src", "ah64_data.c"), "", '"ah64_data.h"')
    with open(os.path.join(REPO, "src", "ah64_data.h"), "w") as f:
        f.write(HEADER)
    export(pc, os.path.join(REPO, "src", "pc", "ah64_pc_data.c"), "_HI", '"../ah64_data.h"\n#include "ah64_pc_data.h"')
    with open(os.path.join(REPO, "src", "pc", "ah64_pc_data.h"), "w") as f:
        f.write("/* ah64_pc_data.h - the PC's finer AH-64D (tools/blender/export_ah64.py). Do not edit by hand. */\n"
                "#ifndef AH64_PC_DATA_H\n#define AH64_PC_DATA_H\n#include \"../ah64_data.h\"\n"
                "extern const A10Mesh AH64_PARTS_HI[A10_NUM_PARTS];\nextern const A10Mesh AH64_ROTOR_HI, AH64_TROTOR_HI, AH64_HF4_HI, AH64_M261_HI;\n#endif\n")


if __name__ == "__main__":
    main()
