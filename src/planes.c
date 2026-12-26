/* planes.c - plane data: how the A-10 flies and looks.
 * Rough real numbers: 16.3 m long, 17.5 m wingspan, 47 m2 of wing, about 11,300 kg empty,
 * two TF34 engines of 40.3 kN each, top speed near 380 knots clean (slower with bombs),
 * cruise near 300 knots, approach near 140 knots, clean stall near 120 knots, +7.33 / -3 G. */
#include <math.h>
#include "planes.h"

const PlaneSpec PLANES[NUM_PLANES] = {
    {   .name = "A-10C", .role = "Twin-engine ground attack jet. Tough, slow and steady.",
        .length = 16.26f, .fus_h = 1.8f, .nose_len = 0.2f, .tail_len = 0.3f, .fin_h = 2.4f,
        .wing_x = 0.06f, .chord = 2.68f, .high_wing = 0, .engines = ENG_REAR_PODS, .num_engines = 2,
        .windows = 0, .col_body = RGB(128, 134, 138), .col_stripe = RGB(96, 102, 108), .col_tail = RGB(118, 124, 130),
        .mass_empty = 11300, .fuel_max = 4850, .payload_max = 3000, .seats = 0,
        .wing_area = 47, .cl0 = 0.3f, .cla = 5.0f, .alpha_stall = 0.27f, .cd0 = 0.040f, .k_ind = 0.061f,
        .flap_cl = 0.5f, .flap_cd = 0.04f, .spdbrk_cd = 0.07f, .mach_crit = 0.62f, .g_limit = 7.33f, .g_neg = 3.0f,
        .power = 0, .thrust = 80600, .fuel_burn = 0.85f, .eng_yaw = 0.08f,
        .vr = 62, .pitch_rate = 0.55f, .gear_h = 1.7f, .retract = 1, .runway_need = 1200, .crash_vs = 4.0f,
        .cabin = 0, .cruise_alt = 3000, .cruise_spd = 160, .climb_rate = 15.0f,
        .unlock_points = 0, .range_km = 1300, .value = 0 },
};
