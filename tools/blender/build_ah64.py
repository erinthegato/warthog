"""build_ah64.py - builds the AH-64D Apache Longbow from scratch in Blender and saves models/ah64/ah64.blend.

Every shape here is made by this script (no one else's model is used). The small mesh tools (MB,
loft, cyl, box, panel ...) come from build_f18.py.
    python -I tools/blender/build_ah64.py            (with the "bpy" Python module)
    blender --background --python tools/blender/build_ah64.py
Environment: AH64_DETAIL=vita (low-poly, for the PS Vita) or pc (smoother, the default).
             AH64_OUT=path.blend to save somewhere else.

Blender is X right, Y forward, Z up; metres. The main rotor's mast is at y = 0, the ground under the
wheels at z = GROUND. Parts (by object name):
  AH64_Body (fuselage, engines, tail boom, fin, TADS/PNVS nose turret, both crew),
  AH64_Wing (the stub wings), AH64_Pylons, AH64_Gun (the M230 30 mm chain gun, turning about Hinge_Gun),
  AH64_Stab (the stabilator, about Hinge_Stab), AH64_Canopy (the pilot's right-hand door glass, about
  Hinge_Canopy), AH64_Gear (fixed main wheels and the tail wheel), AH64_Glass (the rest of the canopy),
  AH64_Rotor (hub and four blades, spinning about Hinge_Rotor, axis up) and AH64_TailRotor (four
  blades in the Apache's scissor pairs, spinning about Hinge_TailRotor, axis across).
HP_01..HP_11 empties: hardpoints (1 = left wing tip .. 11 = right wing tip) with a "store" property;
the Apache uses 2 and 4 (left), 8 and 10 (right). Weapons collection: one master of each store.
"""
import math
import os
import sys

DETAIL = os.environ.get("AH64_DETAIL", "pc")
os.environ["F18_DETAIL"] = DETAIL           # the shared mesh tools read this for their detail
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bpy  # noqa: E402
from mathutils import Matrix, Vector  # noqa: E402

import build_f18 as T  # noqa: E402

MB, loft, cyl, box, panel, prism, refine, ring_pts, foil, mat = (T.MB, T.loft, T.cyl, T.box, T.panel, T.prism,
                                                                 T.refine, T.ring_pts, T.foil, T.mat)
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
HI = DETAIL != "vita"
GROUND = -1.95
# where the wheels touch the ground. The tail wheel is short, so the Apache sits a little nose-up
# (about 3.5 degrees), the way it does on the ramp.
MAIN_WHEEL = (2.30, GROUND)
TAIL_WHEEL = (-8.85, GROUND + 0.68)
SIT_PITCH = math.degrees(math.atan2(TAIL_WHEEL[1] - MAIN_WHEEL[1], MAIN_WHEEL[0] - TAIL_WHEEL[0]))
RING = 24 if HI else 10
SUB = 3 if HI else 1
FOIL = 10 if HI else 4
CYL = 12 if HI else 6

GREEN = "AH_Green"


def setup_mats():
    mat(GREEN, (0.235, 0.255, 0.19), rough=0.75)          # US Army aircraft green (FS 34031)
    mat("AH_GreenDark", (0.20, 0.22, 0.17), rough=0.8)   # walkways, panel edges
    mat("AH_Black", (0.07, 0.07, 0.07), rough=0.9)       # intakes, exhausts, tyres
    mat("AH_Metal", (0.34, 0.34, 0.33), rough=0.45, metal=0.6)
    mat("AH_Frame", (0.16, 0.17, 0.14))
    mat("AH_Glass", (0.50, 0.56, 0.52), glass=True)      # flat canopy panels, slightly green
    mat("AH_Sensor", (0.10, 0.12, 0.16), rough=0.1)      # TADS windows
    mat("AH_Blade", (0.15, 0.16, 0.14), rough=0.8)       # rotor blades
    mat("AH_Tip", (0.75, 0.72, 0.30))                   # blade tip strips
    mat("AH_Helmet", (0.32, 0.33, 0.26))
    mat("AH_Suit", (0.40, 0.38, 0.28))
    mat("AH_Seat", (0.14, 0.14, 0.12))
    mat("AH_Panel", (0.12, 0.12, 0.12))
    mat("AH_Screen", (0.10, 0.25, 0.14), rough=0.2)
    mat("AH_Radome", (0.33, 0.34, 0.28), rough=0.7)
    mat("AH_Red", (0.9, 0.1, 0.1))
    mat("AH_Green_Lt", (0.1, 0.85, 0.2))
    mat("ST_Olive", (0.36, 0.38, 0.28))
    mat("ST_Black", (0.08, 0.08, 0.08))
    mat("ST_Grey", (0.55, 0.57, 0.55))
    mat("ST_Band_Yellow", (0.92, 0.78, 0.15))
    mat("ST_Band_Brown", (0.45, 0.30, 0.15))
    mat("ST_Seeker", (0.15, 0.17, 0.2), rough=0.2)


# --------------------------------------------------------------------------------------------
# fuselage: y, half width, height above, depth below, centre height, squareness (bigger = boxier)
FUSE = [
    (5.05, 0.10, 0.10, 0.12, -0.30, 2.0),
    (4.85, 0.30, 0.26, 0.34, -0.30, 2.6),
    (4.35, 0.42, 0.40, 0.52, -0.26, 3.6),
    (3.60, 0.47, 0.52, 0.62, -0.22, 5.0),
    (2.80, 0.49, 0.62, 0.68, -0.18, 5.0),
    (2.00, 0.50, 0.78, 0.72, -0.14, 5.0),
    (1.00, 0.52, 0.88, 0.76, -0.10, 5.0),
    (0.00, 0.54, 0.92, 0.76, -0.08, 5.0),
    (-1.00, 0.52, 0.86, 0.72, -0.06, 4.6),
    (-1.90, 0.45, 0.64, 0.58, -0.02, 3.6),
    (-2.80, 0.34, 0.47, 0.42, 0.00, 3.2),
    (-4.50, 0.30, 0.40, 0.36, 0.01, 3.0),
    (-6.50, 0.26, 0.34, 0.31, 0.02, 2.8),
    (-8.20, 0.23, 0.30, 0.27, 0.03, 2.8),
    (-9.10, 0.19, 0.27, 0.23, 0.04, 2.6),
]


def fuselage(mb):
    secs = refine(FUSE, SUB)
    rings = [ring_pts(y, w, zt, zb, zc, n, RING) for (y, w, zt, zb, zc, n) in secs]
    loft(mb, rings, GREEN, smooth=HI)


def cheeks(mb):
    """The big avionics bays on each side under the cockpits (the Longbow's 'cheeks')."""
    for side in (-1, 1):
        x0, x1 = 0.40 * side, 0.80 * side
        o = [(x0, 3.55), (x1, 3.05), (x1, 0.15), (x0, -0.25)]
        if side < 0:
            o = list(reversed(o))
        prism(mb, o, -0.70, 0.05, GREEN)
        # sloped top towards the fuselage
        a = mb.add((x1, 3.05, 0.05)); b = mb.add((x1, 0.15, 0.05))
        c = mb.add((x0 * 1.05, 0.15, 0.35)); d = mb.add((x0 * 1.05, 3.20, 0.30))
        mb.face([a, b, c, d] if side > 0 else [d, c, b, a], GREEN)
        box(mb, (0.81 * side, 1.6, -0.32), (0.02, 1.2, 0.35), "AH_GreenDark")   # access panel


def engines(mb):
    # Odie: less prominent, set back so the front of each intake is flush with the front of the
    # stub wing (WING_LE)
    y0 = WING_LE
    for side in (-1, 1):
        x = 0.90 * side
        ez = 0.56
        # y, half width, half height: a round intake that grows into a boxy nacelle
        secs = [(y0, 0.23, 0.23, 2.0), (y0 - 0.18, 0.30, 0.32, 2.2), (y0 - 0.65, 0.35, 0.38, 2.8), (y0 - 1.45, 0.36, 0.39, 3.0),
                (y0 - 2.15, 0.35, 0.37, 3.0), (y0 - 2.55, 0.33, 0.35, 3.0)]
        n = RING if HI else 8
        rings = [[q + Vector((x, 0, 0)) for q in ring_pts(y, w, h, h, ez, sq, n)] for (y, w, h, sq) in refine(secs, SUB)]
        loft(mb, rings, GREEN, smooth=HI, front_mat="AH_Black", back_mat="AH_GreenDark")
        # pylon joining the nacelle to the body
        box(mb, (0.62 * side, y0 - 1.40, 0.44), (0.28, 1.80, 0.44), GREEN)
        # the exhaust: a short dark pipe out of the back of the pod (Odie: no outward-angled shroud)
        cyl(mb, (x, y0 - 2.50, ez), (x, y0 - 2.70, ez), 0.22, 0.20, n, "AH_GreenDark", caps=False)
        cyl(mb, (x, y0 - 2.69, ez), (x, y0 - 2.66, ez), 0.19, 0.05, n, "AH_Black")
        # intake front ring and its centre bullet
        cyl(mb, (x, y0 + 0.03, ez), (x, y0 - 0.02, ez), 0.22, 0.24, n, "AH_Metal", caps=False)
        cyl(mb, (x, y0 - 0.05, ez), (x, y0 + 0.06, ez), 0.08, 0.03, n, "AH_Metal")


def doghouse(mb):
    """The transmission fairing on top, between the engines, and the mast."""
    secs = [(1.30, 0.36, 0.05), (0.90, 0.50, 0.40), (-0.30, 0.52, 0.52), (-1.25, 0.48, 0.40), (-1.95, 0.30, 0.08)]
    n = RING if HI else 8
    rings = []
    for (y, w, h) in refine(secs, SUB):
        rings.append(ring_pts(y, w, h, 0.02, 0.86, 3.0, n))
    loft(mb, rings, GREEN, smooth=HI)
    # the mast (the rotor head on top of it is part of the rotor)
    cyl(mb, (0, 0, 1.20), (0, 0, 1.58), 0.17, 0.15, CYL, "AH_Metal")
    # the Longbow fire control radar: a flat round dome on a stalk through the middle of the rotor
    # head. It doesn't turn with the rotor, so it is part of the body.
    cyl(mb, (0, 0, 1.95), (0, 0, 2.16), 0.09, 0.10, CYL, "AH_Metal", caps=False)
    prof = [(2.12, 0.16), (2.17, 0.40), (2.25, 0.52), (2.37, 0.56), (2.49, 0.53), (2.58, 0.43), (2.64, 0.26), (2.665, 0.0)]
    if not HI:
        prof = [prof[0], prof[2], prof[3], prof[5], prof[7]]
    for (z0, r0), (z1, r1) in zip(prof, prof[1:]):
        cyl(mb, (0, 0, z0), (0, 0, z1), max(r0, 0.01), max(r1, 0.01), CYL, "AH_Radome", caps=(z0 == prof[0][0]))
    # the air intake hump and antennas on top of the fairing, behind the mast
    box(mb, (0, -0.75, 0.92), (0.30, 0.55, 0.16), GREEN)
    box(mb, (0.22, -1.45, 0.86), (0.03, 0.10, 0.22), "AH_GreenDark")


def nose_turret(mb):
    """TADS (the big turret with a sight drum on each side) under PNVS (the pilot's night sensor)."""
    n = CYL + 4 if HI else 8
    tz = -0.46
    # the turret's middle, hanging under the nose
    box(mb, (0, 5.12, tz), (0.36, 0.52, 0.62), GREEN)
    cyl(mb, (0, 4.95, tz + 0.30), (0, 4.95, tz + 0.40), 0.24, 0.26, n, GREEN)          # turntable
    for side in (-1, 1):
        # the round drums with the sight windows, one each side
        cyl(mb, (0.16 * side, 5.12, tz), (0.50 * side, 5.12, tz), 0.33, 0.30, n, GREEN)
        cyl(mb, (0.50 * side, 5.12, tz), (0.53 * side, 5.12, tz), 0.30, 0.22, n, "AH_GreenDark", caps=True)
    box(mb, (-0.10, 5.39, tz + 0.06), (0.14, 0.02, 0.14), "AH_Sensor")   # day TV
    box(mb, (0.10, 5.39, tz + 0.06), (0.14, 0.02, 0.18), "AH_Sensor")    # FLIR
    box(mb, (0.0, 5.39, tz - 0.17), (0.22, 0.02, 0.10), "AH_Sensor")     # laser
    # PNVS: a smaller drum on top of the nose, above the turret
    cyl(mb, (-0.17, 5.02, -0.02), (0.17, 5.02, -0.02), 0.15, 0.15, n, GREEN)
    box(mb, (0, 5.17, -0.02), (0.12, 0.02, 0.12), "AH_Sensor")
    box(mb, (0, 4.86, 0.02), (0.20, 0.20, 0.14), GREEN)


def boom_parts(mb):
    # tail fin, swept back, on top of the end of the boom
    up = Vector((1, 0, 0))
    panel(mb, Vector((0, -7.60, 0.20)), Vector((0, -9.25, 0.20)), Vector((0, -8.80, FIN_TOP)), Vector((0, -9.70, FIN_TOP)),
          up, 0.24, 0.13, GREEN, prof=foil(FOIL))
    # the fin's lower part under the end of the boom, where the tail wheel hangs
    panel(mb, Vector((0, -8.30, -0.05)), Vector((0, -9.25, -0.05)), Vector((0, -8.70, -0.42)), Vector((0, -9.15, -0.42)),
          up, 0.14, 0.09, GREEN, prof=foil(4))
    # tail rotor gearbox on the left, near the top of the fin
    cyl(mb, (0.05, TR.y, TR.z), (TR.x + 0.08, TR.y, TR.z), 0.14, 0.12, CYL, GREEN)
    box(mb, (0.0, -9.30, FIN_TOP + 0.02), (0.10, 0.55, 0.06), "AH_GreenDark")   # fin cap
    # walkway strips
    box(mb, (0, -4.0, 0.39), (0.20, 3.5, 0.02), "AH_GreenDark")


def cockpit_inside(mb):
    """Dark tubs, panels and screens under the glass: what you see of the cockpits from outside."""
    for (y, z, h) in ((3.35, 0.05, 0.55), (1.95, 0.25, 0.70)):
        box(mb, (0, y + 0.55, z + 0.20), (0.82, 0.18, 0.30), "AH_Panel")    # glareshield/panel
        box(mb, (-0.16, y + 0.46, z + 0.22), (0.20, 0.02, 0.18), "AH_Screen")
        box(mb, (0.16, y + 0.46, z + 0.22), (0.20, 0.02, 0.18), "AH_Screen")
        box(mb, (0, y, z - 0.05), (0.86, 1.2, 0.04), "AH_Panel")            # floor / sills
    # clear blast shield between the seats, kept under the roof glass
    box(mb, (0, 2.72, 0.70), (0.62, 0.02, 0.52), "AH_Glass")


def crew(mb):
    """Gunner in front (lower), pilot behind (higher)."""
    n = 12 if HI else 6
    for (y, z) in ((3.15, 0.08), (1.75, 0.38)):
        box(mb, (0, y - 0.22, z + 0.10), (0.48, 0.18, 0.60), "AH_Seat")
        cyl(mb, (0, y, z - 0.05), (0, y - 0.02, z + 0.30), 0.19, 0.17, 8, "AH_Suit")
        hy, hz = y + 0.02, z + 0.50
        rings = []
        for k in range(1, 6):
            a = math.pi * k / 6
            rings.append([Vector((0.13 * math.sin(a) * math.cos(2 * math.pi * i / n), hy + 0.14 * math.sin(a) * math.sin(2 * math.pi * i / n), hz + 0.15 * math.cos(a))) for i in range(n)])
        top = mb.add((0, hy, hz + 0.15))
        bot = mb.add((0, hy, hz - 0.15))
        idx = loft(mb, rings, "AH_Helmet", smooth=True, cap_front=False, cap_back=False)
        for i in range(n):
            j = (i + 1) % n
            mb.face([top, idx[0][j], idx[0][i]], "AH_Helmet", True)
            mb.face([bot, idx[-1][i], idx[-1][j]], "AH_Helmet", True)
        box(mb, (0.06, hy + 0.13, hz + 0.02), (0.08, 0.06, 0.06), "AH_Frame")   # the IHADSS monocle


# canopy: flat panels in two steps. y, half width at the sill, sill height, top half width, top height
# the canopy: y, half width at the sill, sill height, half width at the roof edge, roof height.
# Odie wants two separate roofs: each seat has a flat roof over the head, then the glass angles
# down toward the nose. The pilot's roof sits higher, and an angled pane (not a box step) leads
# down to the gunner's flat roof. Frames stay flush with the glass.
CAN = [
    (4.40, 0.40, 0.12, 0.30, 0.16),
    (3.90, 0.45, 0.22, 0.32, 0.78),
    (3.40, 0.47, 0.28, 0.33, 0.95),   # gunner's flat roof starts
    (2.75, 0.48, 0.35, 0.33, 0.95),   # gunner's flat roof ends, pilot's windscreen angles up
    (2.25, 0.49, 0.43, 0.34, 1.24),   # pilot's flat roof starts
    (1.85, 0.50, 0.49, 0.34, 1.24),
    (1.45, 0.50, 0.54, 0.33, 1.24),   # pilot's flat roof ends
    (1.15, 0.51, 0.64, 0.29, 1.17),
    (0.95, 0.52, 0.72, 0.20, 0.95),
]
DOOR_Y0, DOOR_Y1 = 1.30, 2.30            # the pilot's right-hand door


def canopy_parts():
    glass, door, frame = MB(), MB(), MB()
    for k in range(len(CAN) - 1):
        y0, w0, s0, t0, h0 = CAN[k]
        y1, w1, s1, t1, h1 = CAN[k + 1]
        for side in (-1, 1):
            # side pane (sill to top edge) and the roof pane half
            p = [Vector((w0 * side, y0, s0)), Vector((w1 * side, y1, s1)), Vector((t1 * side, y1, h1)), Vector((t0 * side, y0, h0))]
            roof = [Vector((t0 * side, y0, h0)), Vector((t1 * side, y1, h1)), Vector((0, y1, h1 + 0.03)), Vector((0, y0, h0 + 0.03))]
            if side < 0:
                p, roof = list(reversed(p)), list(reversed(roof))
            is_door = side > 0 and y0 <= DOOR_Y1 + 0.01 and y1 >= DOOR_Y0 - 0.01 and y0 > y1 and y1 >= 1.2
            tgt = door if is_door else glass
            tgt.face([tgt.add(v) for v in p], "AH_Glass")
            glass.face([glass.add(v) for v in roof], "AH_Glass")
        # frame bars round each pane, thin and sunk to the glass so nothing stands up off the roof
        fr = 0.016
        for side in (-1, 1):
            cyl(frame, (w0 * side, y0, s0), (t0 * side, y0, h0 - fr), fr, fr, 4, "AH_Frame", caps=False)
            cyl(frame, (t0 * side, y0, h0 - fr), (t1 * side, y1, h1 - fr), fr, fr, 4, "AH_Frame", caps=False)
            cyl(frame, (w0 * side, y0, s0), (w1 * side, y1, s1), 0.024, 0.024, 4, "AH_Frame", caps=False)
        for side in (-1, 1):   # roof cross bar, following the glass so its top is flush
            cyl(frame, (t0 * side, y0, h0 - fr), (0, y0, h0 + 0.03 - fr), fr, fr, 4, "AH_Frame", caps=False)
    # the front windscreen faces
    y0, w0, s0, t0, h0 = CAN[0]
    q = [Vector((-w0, y0, s0)), Vector((w0, y0, s0)), Vector((t0, y0, h0)), Vector((-t0, y0, h0))]
    glass.face([glass.add(v) for v in q], "AH_Glass")
    return glass, door, frame, Vector((CAN[6][3], (DOOR_Y0 + DOOR_Y1) / 2, CAN[6][4]))


def rotor():
    """Hub and four blades. The blades turn anticlockwise seen from above, so the leading edge of
    a blade pointing along +x is on its +y side."""
    mb = MB()
    hz = 1.72
    cyl(mb, (0, 0, 1.55), (0, 0, 1.90), 0.24, 0.20, CYL, "AH_Metal")
    cyl(mb, (0, 0, 1.40), (0, 0, 1.47), 0.34, 0.34, CYL, "AH_Black")      # swashplate
    cyl(mb, (0, 0, 1.90), (0, 0, 2.02), 0.16, 0.08, CYL, "AH_Black")      # hub cap
    for k in range(4):
        a = math.radians(45 + 90 * k)
        c, sn = math.cos(a), math.sin(a)
        cyl(mb, (0.30 * c - 0.10 * sn, 0.30 * sn + 0.10 * c, 1.46), (0.34 * c - 0.12 * sn, 0.34 * sn + 0.12 * c, 1.70),
            0.025, 0.025, 4, "AH_Metal", caps=False)                         # pitch links
    R, root, chord = 7.30, 0.55, 0.53
    prof = foil(FOIL)
    for k in range(4):
        a = math.radians(45 + 90 * k)
        rot = Matrix.Rotation(a, 3, "Z")
        # blade grip and the blade itself, drooping slightly
        box(mb, rot @ Vector((0.42, 0, hz)), (0.40, 0.16, 0.10), "AH_Metal", rot=rot)
        le_r, te_r = rot @ Vector((root, chord / 2, hz)), rot @ Vector((root, -chord / 2, hz))
        tip = R - 0.35
        le_t, te_t = rot @ Vector((tip, chord / 2, hz - 0.18)), rot @ Vector((tip, -chord / 2, hz - 0.18))
        panel(mb, le_r, te_r, le_t, te_t, Vector((0, 0, 1)), 0.08, 0.06, "AH_Blade", prof=prof)
        le_x, te_x = rot @ Vector((R, chord / 2 - 0.08, hz - 0.20)), rot @ Vector((R, -chord / 2, hz - 0.20))
        panel(mb, le_t, te_t, le_x, te_x, Vector((0, 0, 1)), 0.06, 0.04, "AH_Tip", prof=prof)
    return mb, Vector((0, 0, hz))


TR = Vector((-0.40, -9.20, 1.12))   # the tail rotor's hub
FIN_TOP = 1.70


def tail_rotor():
    mb = MB()
    cyl(mb, (TR.x + 0.08, TR.y, TR.z), (TR.x - 0.10, TR.y, TR.z), 0.10, 0.07, CYL, "AH_Metal")
    R, chord = 1.40, 0.25
    prof = foil(4)
    # two blade pairs crossed 55 degrees apart (the Apache's "scissors")
    for a in (0, 55, 180, 235):
        r = Matrix.Rotation(math.radians(a), 3, "X")
        d = r @ Vector((0, 1, 0))
        c = r @ Vector((0, 0, 1))
        le_r = TR + d * 0.12 + c * (chord / 2)
        te_r = TR + d * 0.12 - c * (chord / 2)
        le_t = TR + d * R + c * (chord / 2)
        te_t = TR + d * R - c * (chord / 2)
        panel(mb, le_r, te_r, le_t, te_t, Vector((1, 0, 0)), 0.05, 0.03, "AH_Blade", prof=prof)
        tip_l = TR + d * (R + 0.01) + c * (chord / 2)
        tip_t = TR + d * (R + 0.01) - c * (chord / 2)
        panel(mb, TR + d * (R - 0.15) + c * (chord / 2), TR + d * (R - 0.15) - c * (chord / 2), tip_l, tip_t,
              Vector((1, 0, 0)), 0.035, 0.03, "AH_Tip", prof=prof)
    return mb, TR.copy()


WING_RX, WING_TX = 0.50, 2.55
WING_LE, WING_TE = 0.55, -0.60
WING_Z = 0.00


def wings():
    mb = MB()
    for side in (-1, 1):
        rle = Vector((WING_RX * side, WING_LE, WING_Z)); rte = Vector((WING_RX * side, WING_TE, WING_Z))
        tle = Vector((WING_TX * side, WING_LE - 0.12, WING_Z - 0.04)); tte = Vector((WING_TX * side, WING_TE + 0.08, WING_Z - 0.04))
        if side < 0:
            panel(mb, rle, rte, tle, tte, Vector((0, 0, 1)), 0.22, 0.14, GREEN, prof=foil(FOIL))
        else:
            panel(mb, rle, rte, tle, tte, Vector((0, 0, 1)), 0.22, 0.14, GREEN, prof=foil(FOIL))
        # wing tip: the chaff/flare box and a small light pod
        box(mb, ((WING_TX + 0.06) * side, -0.05, WING_Z - 0.04), (0.14, 0.95, 0.20), GREEN)
        box(mb, (0.95 * side, 0.05, WING_Z - 0.14), (0.40, 0.55, 0.10), "AH_GreenDark")   # flare dispenser
    return mb


PYL_X = (1.25, 2.05)                 # inner and outer pylons
PYL_Z = WING_Z - 0.48                # where a store hangs


def pylons():
    mb = MB()
    for side in (-1, 1):
        for x in PYL_X:
            box(mb, (x * side, 0.0, WING_Z - 0.26), (0.10, 0.80, 0.40), GREEN)
            box(mb, (x * side, 0.05, PYL_Z + 0.04), (0.14, 0.55, 0.08), "AH_Metal")
    return mb


GUN_PIVOT = Vector((0, 2.75, -1.02))


def gun():
    mb = MB()
    n = CYL if HI else 6
    p = GUN_PIVOT
    cyl(mb, (p.x, p.y, p.z + 0.20), (p.x, p.y, p.z - 0.05), 0.17, 0.17, n, "AH_Black")     # turret
    box(mb, (p.x, p.y + 0.10, p.z - 0.10), (0.26, 0.70, 0.22), "AH_Black")             # the gun body
    cyl(mb, (p.x, p.y + 0.40, p.z - 0.10), (p.x, p.y + 1.70, p.z - 0.10), 0.05, 0.045, 6, "AH_Black")
    cyl(mb, (p.x, p.y + 0.42, p.z - 0.10), (p.x, p.y + 0.95, p.z - 0.10), 0.075, 0.075, 6, "AH_Black")  # barrel shroud
    box(mb, (p.x + 0.12, p.y - 0.10, p.z - 0.02), (0.08, 0.30, 0.12), "AH_Black")       # ammo feed
    return mb, p.copy(), Vector((p.x, p.y + 1.72, p.z - 0.10))


def gear():
    mb = MB()
    n = CYL if HI else 6
    for side in (-1, 1):
        hub = Vector((1.05 * side, 2.30, GROUND + 0.38))
        cyl(mb, (hub.x - 0.12 * side, hub.y, hub.z), (hub.x + 0.10 * side, hub.y, hub.z), 0.38, 0.38, n, "AH_Black")
        cyl(mb, (hub.x - 0.13 * side, hub.y, hub.z), (hub.x - 0.14 * side, hub.y, hub.z), 0.20, 0.20, n, "AH_Metal")
        # trailing arm up to the fuselage and the shock strut
        cyl(mb, (0.68 * side, 2.95, -0.62), (hub.x - 0.14 * side, hub.y, hub.z), 0.07, 0.06, 6, "AH_Metal")
        cyl(mb, (0.75 * side, 2.30, -0.55), (hub.x - 0.10 * side, hub.y + 0.08, hub.z + 0.25), 0.06, 0.05, 6, GREEN)
    # the short tail wheel under the fin, on a trailing fork
    tw = Vector((0, TAIL_WHEEL[0], TAIL_WHEEL[1] + 0.22))
    cyl(mb, (-0.08, tw.y, tw.z), (0.08, tw.y, tw.z), 0.22, 0.22, n, "AH_Black")
    cyl(mb, (-0.09, tw.y, tw.z), (0.09, tw.y, tw.z), 0.10, 0.10, n, "AH_Metal")
    for sx in (-1, 1):
        cyl(mb, (0.10 * sx, tw.y, tw.z), (0.10 * sx, tw.y + 0.28, -0.44), 0.035, 0.035, 6, "AH_Metal")
    cyl(mb, (0, tw.y + 0.20, -0.62), (0, tw.y + 0.30, -0.38), 0.07, 0.06, 6, "AH_Metal")   # oleo
    return mb


def body():
    mb = MB()
    fuselage(mb)
    cheeks(mb)
    engines(mb)
    doghouse(mb)
    nose_turret(mb)
    boom_parts(mb)
    cockpit_inside(mb)
    crew(mb)
    # antennas and the little bits that say "Apache"
    box(mb, (0, -2.6, 0.58), (0.04, 0.40, 0.18), "AH_GreenDark")     # radio blade
    box(mb, (0, 3.8, -0.85), (0.05, 0.25, 0.12), "AH_GreenDark")     # belly antenna
    cyl(mb, (0.42, 4.2, -0.15), (0.42, 4.6, -0.15), 0.06, 0.06, 6, GREEN)    # air data probe
    for side in (-1, 1):
        box(mb, (0.56 * side, -1.1, 0.95), (0.06, 0.30, 0.06), "AH_GreenDark")   # handholds
    return mb


def stab():
    mb = MB()
    pv = Vector((0, -8.70, 0.22))
    for side in (-1, 1):
        rle = Vector((0.18 * side, -8.30, 0.22)); rte = Vector((0.18 * side, -9.15, 0.22))
        tle = Vector((1.70 * side, -8.50, 0.22)); tte = Vector((1.70 * side, -9.10, 0.22))
        panel(mb, rle, rte, tle, tte, Vector((0, 0, 1)), 0.08, 0.05, GREEN, prof=foil(FOIL))
    return mb, pv


# --------------------------------------------------------------------------------------------
# weapons
def store_hf4():
    """M299 launcher with four AGM-114L Longbow Hellfires."""
    mb = MB()
    n = 10 if HI else 6
    box(mb, (0, 0.0, -0.12), (0.18, 1.0, 0.24), "ST_Olive")       # the rail rack
    box(mb, (0, 0.0, -0.30), (0.62, 0.85, 0.04), "ST_Olive")
    for x in (-0.18, 0.18):
        for z in (-0.18, -0.45):
            y0, y1 = -0.80, 0.83
            cyl(mb, (x, y0, z), (x, y1 - 0.12, z), 0.09, 0.09, n, "ST_Black")
            cyl(mb, (x, y1 - 0.12, z), (x, y1, z), 0.09, 0.04, n, "ST_Seeker", caps=False)
            cyl(mb, (x, 0.30, z), (x, 0.24, z), 0.092, 0.092, n, "ST_Band_Yellow", caps=False)
            for k in range(4):
                a = math.radians(45 + 90 * k)
                d = Vector((math.cos(a), 0, math.sin(a)))
                c = Vector((x, -0.7, z)) + d * 0.09
                box(mb, c + d * 0.06, (0.02, 0.18, 0.02), "ST_Black")
    return mb


def store_m261():
    """M261 pod: 19 Hydra 70 rockets."""
    mb = MB()
    r = 0.21
    n = 14 if HI else 8
    cyl(mb, (0, 0.80, -r - 0.05), (0, -0.85, -r - 0.05), r, r, n, "ST_Olive", cap_mat="ST_Black")
    cyl(mb, (0, 0.80, -r - 0.05), (0, 0.92, -r - 0.05), r, r * 0.88, n, "ST_Olive", caps=False)
    if HI:
        # the rocket noses in their tubes
        for k in range(19):
            if k == 0:
                x, z = 0.0, 0.0
            elif k < 7:
                a = 2 * math.pi * (k - 1) / 6
                x, z = 0.08 * math.cos(a), 0.08 * math.sin(a)
            else:
                a = 2 * math.pi * (k - 7) / 12
                x, z = 0.155 * math.cos(a), 0.155 * math.sin(a)
            cyl(mb, (x, 0.93, -r - 0.05 + z), (x, 0.96, -r - 0.05 + z), 0.03, 0.02, 5, "ST_Grey", caps=False)
    box(mb, (0, 0.0, -0.02), (0.06, 0.6, 0.06), "ST_Olive")
    return mb


STORES = [
    ("HF4", store_hf4, "HELLFIRE", "4 x AGM-114L Hellfire", 250),
    ("M261", store_m261, "HYDRA", "M261 pod, 19 Hydra 70 rockets", 280),
]


def stations():
    st = {}
    st[2] = ((-PYL_X[1], 0.05, PYL_Z), "HF4")
    st[4] = ((-PYL_X[0], 0.05, PYL_Z), "M261")
    st[8] = ((PYL_X[0], 0.05, PYL_Z), "M261")
    st[10] = ((PYL_X[1], 0.05, PYL_Z), "HF4")
    # the stations the Apache doesn't have sit on the inner pylons, empty
    for k in (1, 3, 5, 6, 7, 9, 11):
        x = -PYL_X[0] if k < 6 else PYL_X[0]
        st[k] = ((x if k != 6 else 0.0, 0.05, PYL_Z), None)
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
    T.MATS.clear()
    setup_mats()
    c_ac = coll("AH64")
    c_help = coll("Hinges")
    c_hp = coll("Hardpoints")
    c_weap = coll("Weapons")
    c_load = coll("Loadout")

    body().obj("AH64_Body", c_ac)
    wings().obj("AH64_Wing", c_ac)
    pylons().obj("AH64_Pylons", c_ac)
    gm, gp, gmz = gun()
    gm.obj("AH64_Gun", c_ac)
    empty("Hinge_Gun", gp, c_help)
    empty("Gun_Muzzle", gmz, c_help)
    s, sp = stab()
    s.obj("AH64_Stab", c_ac)
    empty("Hinge_Stab", sp, c_help)
    glass, door, frame, dh = canopy_parts()
    glass.obj("AH64_Glass", c_ac, recalc=False)
    door.obj("AH64_Canopy", c_ac, recalc=False)
    frame.obj("AH64_Frame", c_ac)
    empty("Hinge_Canopy", dh, c_help)
    gear().obj("AH64_Gear", c_ac)
    r, rh = rotor()
    r.obj("AH64_Rotor", c_ac)
    empty("Hinge_Rotor", rh, c_help)
    tr, trh = tail_rotor()
    tr.obj("AH64_TailRotor", c_ac)
    empty("Hinge_TailRotor", trh, c_help)

    empty("Light_Tip_L", (-(WING_TX + 0.1), 0.0, WING_Z), c_help)
    empty("Light_Tip_R", (WING_TX + 0.1, 0.0, WING_Z), c_help)
    empty("Light_Tail", (0, -9.72, 1.72), c_help)
    empty("Light_Top", (0, -1.5, 0.95), c_help)
    empty("Light_Bottom", (0, -1.0, -0.80), c_help)
    empty("Light_Landing", (0, 4.2, -0.80), c_help)
    empty("Eye", (0, 1.80, 0.98), c_help)          # the pilot, in the back seat
    empty("Eye_Gunner", (0, 3.20, 0.68), c_help)
    empty("Contact_Main", (0, MAIN_WHEEL[0], MAIN_WHEEL[1]), c_help)
    empty("Contact_Tail", (0, TAIL_WHEEL[0], TAIL_WHEEL[1]), c_help)

    masters = {}
    for key, fn, short, full, kg in STORES:
        o = fn().obj("Store_" + key, c_weap, recalc=True)
        o["store_id"], o["short_name"], o["full_name"], o["mass_kg"] = key, short, full, kg
        o.hide_render = True
        o.location = (0, 0, -50)
        masters[key] = o
    for num, (p, store) in sorted(stations().items()):
        e = empty("HP_%02d" % num, p, c_hp, size=0.25, kind="SINGLE_ARROW")
        e["store"] = store or ""
        if store:
            cp = bpy.data.objects.new("Load_%02d_%s" % (num, store), masters[store].data)
            cp.location = p
            c_load.objects.link(cp)

    tris = 0
    for ob in c_ac.objects:
        if ob.type == "MESH":
            tris += len(ob.data.polygons)
    print("AH-64D (%s): %d triangles without stores" % (DETAIL, tris))
    out = os.environ.get("AH64_OUT") or os.path.join(REPO, "models", "ah64", "ah64.blend" if HI else "ah64_vita.blend")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=out)
    print("saved", out)


if __name__ == "__main__":
    main()
