/* planes.h - the planes in the game (the A-10, the F/A-18E and the AH-64D Apache helicopter):
 * how they fly and how they look */
#ifndef PLANES_H
#define PLANES_H

#include "platform.h"

enum { ENG_NOSE_PROP, ENG_WING_PROPS, ENG_TAIL_JETS, ENG_WING_JETS, ENG_REAR_PODS };

typedef struct {
    const char *name;
    const char *role;          /* one line about it */
    /* looks */
    float length, fus_h;       /* metres */
    float nose_len, tail_len;  /* fraction of length */
    float fin_h;               /* tail fin height above the fuselage top (m) */
    float wing_x;              /* where the wing sits, from -0.5 (tail) to 0.5 (nose) */
    float chord;               /* wing depth seen from the side (m) */
    int high_wing;
    int engines;               /* ENG_* */
    int num_engines;
    int windows;               /* 1 = row of passenger windows */
    u32 col_body, col_stripe, col_tail;
    /* weights (kg) */
    float mass_empty, fuel_max, payload_max;
    int seats;                 /* passenger seats (0 = cargo only) */
    /* aerodynamics */
    float wing_area;           /* m^2 */
    float cl0, cla;            /* lift at zero angle, lift per radian */
    float alpha_stall;         /* radians */
    float cd0, k_ind;          /* drag: base and from lift */
    float flap_cl, flap_cd;    /* extra lift / drag with full flaps */
    float spdbrk_cd;           /* extra drag with the speed brakes fully open */
    float mach_crit;           /* above this Mach number the drag climbs steeply */
    float g_limit, g_neg;      /* the most G the jet pulls (up) and pushes (down) */
    /* engines */
    float power;               /* watts (propeller planes), 0 for jets */
    float thrust;              /* newtons at full power standing still */
    float thrust_ab;           /* newtons with the afterburners lit (throttle past 95%), 0 = none */
    float fuel_burn;           /* kg per second at full power */
    float eng_yaw;             /* how hard one engine alone swings the nose (the engines sit off the middle) */
    /* handling */
    float vr;                  /* speed to lift the nose (m/s) */
    float pitch_rate;          /* how fast the nose moves (rad/s) */
    float gear_h;              /* centre of the plane to the bottom of the wheels (m) */
    int retract;               /* gear can be raised */
    float runway_need;         /* runway length it needs (m) */
    float crash_vs;            /* hardest landing it survives (m/s down) */
    /* walking inside in flight */
    int cabin;                 /* 1 = you can walk in the cabin */
    float cabin_front, cabin_back; /* local x range of the cabin (m) */
    /* autopilot defaults */
    float cruise_alt, cruise_spd, climb_rate;
    /* progression */
    int unlock_points;
    float range_km;            /* rough range with full tanks, used to pick jobs */
    float value;               /* repair costs are a share of this ($) */
    int heli;                  /* 1 = a helicopter: heli.c flies it (rotor, collective, hover) */
    int sweep;                 /* 1 = swing wings (the B-1B): swept in the model and shown in the cockpit */
} PlaneSpec;

#define NUM_PLANES 4
#define PLANE_A10 0
#define PLANE_F18 1
#define PLANE_AH64 2
#define PLANE_B1B 3
/* the throttle past this lights the afterburners (planes that have them) */
#define AB_DETENT 0.95f
extern const PlaneSpec PLANES[NUM_PLANES];

#endif
