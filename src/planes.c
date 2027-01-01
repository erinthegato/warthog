/* planes.c - plane data: how the A-10 flies and looks.
 * Rough real numbers: 16.3 m long, 17.5 m wingspan, 47 m2 of wing, about 11,300 kg empty,
 * two TF34 engines of 40.3 kN each, top speed near 380 knots clean (slower with bombs),
 * cruise near 300 knots, approach near 140 knots, clean stall near 120 knots, +7.33 / -3 G.
 * The F/A-18E Super Hornet: 18.3 m long, 13.6 m span, 46.5 m2 of wing, about 14,550 kg empty,
 * 6,780 kg of fuel inside, two F414 engines of 62 kN dry and 98 kN with afterburner each,
 * Mach 1.6 up high, carrier approach near 135 knots, +7.5 / -3 G.
 * The AH-64D Apache: 17.7 m long with the rotor turning, a 14.6 m four-blade main rotor, about
 * 5,165 kg empty and 1,140 kg of fuel inside, two T700 turboshafts of about 1,400 kW each, top
 * speed near 150 knots, cruise near 120, hovers out of ground effect at full weight on a cool day.
 * The wing numbers below are only there so the shared code never divides by zero: heli.c flies it. */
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
    {   .name = "F/A-18E", .role = "Carrier fighter. Fast, with afterburners, a tailhook and glass screens.",
        .length = 18.31f, .fus_h = 1.9f, .nose_len = 0.25f, .tail_len = 0.25f, .fin_h = 2.6f,
        .wing_x = -0.02f, .chord = 3.41f, .high_wing = 0, .engines = ENG_TAIL_JETS, .num_engines = 2,
        .windows = 0, .col_body = RGB(136, 142, 150), .col_stripe = RGB(110, 116, 124), .col_tail = RGB(126, 132, 140),
        .mass_empty = 14552, .fuel_max = 6780, .payload_max = 8050, .seats = 0,
        .wing_area = 46.45f, .cl0 = 0.1f, .cla = 4.0f, .alpha_stall = 0.45f, .cd0 = 0.024f, .k_ind = 0.11f,
        .flap_cl = 0.4f, .flap_cd = 0.05f, .spdbrk_cd = 0.05f, .mach_crit = 0.9f, .g_limit = 7.5f, .g_neg = 3.0f,
        .power = 0, .thrust = 124600, .thrust_ab = 196000, .fuel_burn = 1.7f, .eng_yaw = 0.03f,
        .vr = 75, .pitch_rate = 0.9f, .gear_h = 2.0f, .retract = 1, .runway_need = 1000, .crash_vs = 7.6f,
        .cabin = 0, .cruise_alt = 7600, .cruise_spd = 230, .climb_rate = 60.0f,
        .unlock_points = 0, .range_km = 2300, .value = 0 },
    {   .name = "AH-64D", .role = "Attack helicopter. Hovers and hides, with a gunner up front and Hellfires.",
        .length = 17.73f, .fus_h = 1.9f, .nose_len = 0.15f, .tail_len = 0.45f, .fin_h = 1.8f,
        .wing_x = 0.08f, .chord = 1.0f, .high_wing = 0, .engines = ENG_WING_JETS, .num_engines = 2,
        .windows = 0, .col_body = RGB(70, 76, 56), .col_stripe = RGB(56, 62, 46), .col_tail = RGB(66, 72, 54),
        .mass_empty = 5165, .fuel_max = 1140, .payload_max = 0, .seats = 0,
        .wing_area = 5.0f, .cl0 = 0.1f, .cla = 4.0f, .alpha_stall = 0.3f, .cd0 = 0.1f, .k_ind = 0.1f,
        .flap_cl = 0, .flap_cd = 0, .spdbrk_cd = 0, .mach_crit = 0.6f, .g_limit = 3.5f, .g_neg = 0.5f,
        .power = 2818000, .thrust = 0, .fuel_burn = 0.22f, .eng_yaw = 0,
        .vr = 20, .pitch_rate = 0.8f, .gear_h = 1.81f, .retract = 0, .runway_need = 0, .crash_vs = 3.5f,
        .cabin = 0, .cruise_alt = 150, .cruise_spd = 60, .climb_rate = 8.0f,
        .unlock_points = 0, .range_km = 480, .value = 0, .heli = 1 },
    {   .name = "B-1B", .role = "Heavy swing-wing bomber. Fast and long-legged, but slow to turn and it needs a runway.",
        .length = 44.5f, .fus_h = 4.2f, .nose_len = 0.16f, .tail_len = 0.2f, .fin_h = 5.5f,
        .wing_x = 0.02f, .chord = 7.5f, .high_wing = 0, .engines = ENG_WING_JETS, .num_engines = 4,
        .windows = 0, .col_body = RGB(104, 110, 118), .col_stripe = RGB(84, 90, 98), .col_tail = RGB(96, 102, 110),
        .mass_empty = 87000, .fuel_max = 52000, .payload_max = 34000, .seats = 0,
        .wing_area = 181.0f, .cl0 = 0.16f, .cla = 5.2f, .alpha_stall = 0.34f, .cd0 = 0.026f, .k_ind = 0.05f,
        .flap_cl = 0.55f, .flap_cd = 0.06f, .spdbrk_cd = 0.04f, .mach_crit = 0.88f, .g_limit = 2.5f, .g_neg = 1.0f,
        .power = 0, .thrust = 540000, .fuel_burn = 4.2f, .eng_yaw = 0.02f,
        .vr = 96, .pitch_rate = 0.30f, .gear_h = 3.4f, .retract = 1, .runway_need = 2200, .crash_vs = 4.5f,
        .cabin = 0, .cruise_alt = 9000, .cruise_spd = 225, .climb_rate = 16.0f,
        .unlock_points = 0, .range_km = 9000, .value = 0, .sweep = 1 },
};
