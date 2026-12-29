/* sim.h - flying in 3D: forces on the plane, ground contact, fuel, lights and autopilot.
 * World space: x east, z north, y up (metres). The plane's own space: x right, y up, z forward. */
#ifndef SIM_H
#define SIM_H

#include "planes.h"
#include "env.h"
#include "a10_data.h"
#include <stddef.h>

/* what the pilot (or the autopilot) asks for this moment */
typedef struct {
    float pitch;     /* -1..1, + pulls the nose up */
    float roll;      /* -1..1, + rolls right */
    float yaw;       /* -1..1, + yaws right (rudder), also steers on the ground */
    int brakes;      /* wheel brakes held */
    int sas_off;     /* the cockpit's stability switches: 1 yaw SAS off, 2 pitch SAS off (0: both on) */
    int no_antiskid; /* the anti-skid switch is off: the wheels lock and skid when braked hard and fast */
    int hyd_out;     /* hydraulics gone (emerg.h): 1 the left system, 2 the right one */
    int man_rev;     /* manual reversion: the controls move slowly and only part of the way */
    int gear_emer;   /* the emergency gear handle is pulled: the gear falls down and stays down */
} Controls;

/* outside lights, switched in the cockpit */
enum { LT_NAV = 1, LT_BEACON = 2, LT_STROBE = 4, LT_LANDING = 8, LT_TAXI = 16 };
/* the landing and taxi lights sit on the nose gear leg: they only shine with the gear down */

/* what the autopilot steers by */
enum { AP_HDG, AP_NAV };

/* off, spinning up, running (APU and engines) */
enum { SYS_OFF, SYS_STARTING, SYS_RUN };
#define FLAP_STEPS 2
#define AC_STATIONS 11           /* weapon hardpoints */
#define ENG_IDLE_N 0.6f

typedef struct {
    int type;                /* index into PLANES */
    double x, y, z;          /* position of the plane's middle (world metres) */
    float vel[3];            /* speed over the ground, world x y z (m/s) */
    float rot[9];            /* right, up, forward directions in the world */
    float rate[3];           /* turning speed: pitch (nose up), roll (right), yaw (right), rad/s */
    float throttle;          /* 0..1 */
    int flaps;               /* 0 up, 1 maneuver, 2 down */
    int gear_down;
    float gear;              /* animation 0 up .. 1 down */
    int park_brake;
    float fuel, payload;     /* kg */
    int on_ground;
    int engine_on;           /* at least one engine is running */
    float engine_rpm;        /* 0..1, the two engines' core speed averaged */
    /* engine start: the APU (a small engine in the back) spins the big engines up */
    int apu_sw;              /* APU switch on */
    int apu_state;           /* SYS_OFF, SYS_STARTING or SYS_RUN */
    float apu_rpm;           /* 0..1 */
    int pump[2];             /* left and right fuel boost pumps on */
    int eng_state[2];        /* SYS_OFF, SYS_STARTING or SYS_RUN */
    float eng_n[2];          /* core speed 0..1 (idle is 0.6) */
    float eng_start_t[2];    /* how long the starter has been turning */
    int eng_broken[2];       /* shot up: won't start until the ground crew fixes it */
    int thr_cut[2];          /* 1 = that throttle is in OFF (fuel cut off), 0 = IDLE or more */
    char eng_msg[64];        /* set when something about the engines needs saying; the game shows it */
    /* canopy */
    int canopy_open;
    float canopy;            /* animation 0 shut .. 1 open */
    int assist;              /* 1 = easy flying: the plane won't let you stall */
    int lights;              /* LT_* */
    int crashed;             /* 0, or CRASH_DEAD, CRASH_SLIDE or CRASH_LANDED */
    char crash_reason[48];
    /* autopilot */
    int ap_on;
    int ap_mode;             /* AP_HDG or AP_NAV */
    float ap_alt, ap_spd, ap_hdg;  /* metres, indicated m/s, radians */
    double ap_nav_x, ap_nav_z;     /* where NAV mode flies to */
    int ap_nav_valid;
    float ap_thr_i, ap_vs_i;
    /* control surfaces as they move (for the model and cockpit), -1..1 */
    float elev, ail, rud;
    /* worked out each step, for the instruments */
    float heading, pitch, bank;    /* radians */
    float ias, gs, vs, aoa, slip, agl, g_load, vs_stall, mach;
    int stall;
    float buffet;            /* 0..1 shaking: near the stall, too fast, or the speed brakes out */
    float spd_brake;         /* speed brakes, 0 shut .. 1 open (they open while X is held) */
    float susp_p;            /* on the wheels: how far the nose dips or rises on its oleo (rad) */
    float skid;              /* on the wheels: 0..1 how hard the tyres are sliding sideways */
    float brake_p;           /* wheel brake pressure, 0..1: builds up over a moment while X is held */
    float thrust_n;          /* both engines' push right now (newtons) */
    float prop_spin;
    float gust[3];
    float wind_x, wind_z;
    /* set when the wheels touch down, the game reads and clears these */
    int touchdown;
    float touchdown_vs;
    int fuel_out;            /* set once when the tanks run dry */
    /* what hangs on each of the 11 hardpoints (STORE_* from a10_data.h, 0 = nothing).
     * Station 1 is the left wing tip, 6 the middle of the body, 11 the right wing tip. */
    unsigned char stores[AC_STATIONS];
    /* ---- added in v0.25 (older saves stop before here; game.c fills these in) ---- */
    int xfeed;               /* fuel crossfeed: either boost pump feeds both engines */
    int ext_feed;            /* 1 = the drop tanks feed (they empty first), 0 = their fuel stays in them */
    float ext_hold;          /* fuel kept in the drop tanks while ext_feed is off (kg) */
    float bingo;             /* the BINGO fuel set on the fuel panel (kg): a caution light below it */
    int cockpit_lt;          /* the instrument and flood lights, 0 off .. 3 bright */
} Aircraft;
#define AC_SAVE_OLD_END offsetof(Aircraft, xfeed)

/* what a->crashed holds once something has gone wrong */
#define CRASH_DEAD 1     /* wrecked: the jet is gone */
#define CRASH_SLIDE 2    /* a belly landing: sliding along on its belly, sparks flying */
#define CRASH_LANDED 3   /* the belly landing is over: the jet won't fly again, but you can climb out */

/* park the plane on the ground at x, z facing heading hdg, engines running */
void ac_init(Aircraft *a, int type, double x, double z, float hdg);
/* switch everything off: engines, APU, pumps; throttles to OFF; canopy open */
void ac_cold(Aircraft *a);
/* press an engine's start button (0 left, 1 right) */
void ac_engine_start(Aircraft *a, int e);
/* move a throttle between OFF and IDLE (cut = 1 is OFF) */
void ac_set_cut(Aircraft *a, int e, int cut);
void ac_place(Aircraft *a, double x, double z, float hdg);
void ac_step(Aircraft *a, float dt, const Controls *c, const Env *env);
void ac_ap_engage(Aircraft *a, int on);
/* the jet is lost to enemy fire (works like a crash, with this reason) */
void ac_shot_down(Aircraft *a, const char *why);
float ac_mass(const Aircraft *a);
/* how much fuel the plane can hold now, drop tanks included (kg) */
float ac_fuel_max(const Aircraft *a);
/* the fuel in the drop tanks and in the jet's own tanks (kg); the two add up to a->fuel */
float ac_fuel_ext(const Aircraft *a);
float ac_fuel_int(const Aircraft *a);
/* switch the drop tank feed on or off (keeps the right amount in the tanks) */
void ac_set_ext_feed(Aircraft *a, int on);
/* an engine's boost pump gives it fuel pressure: its own pump, or the other one with crossfeed on */
int ac_pump_ok(const Aircraft *a, int e);
/* new fields' first values (a new jet, or a save from before they existed) */
void ac_systems_defaults(Aircraft *a);

/* the A-10's 600-gallon drop tank. It isn't part of the exported model, so its number comes after them. */
#define STORE_FUEL NUM_STORES
/* the Apache's stores: an M299 rack of four AGM-114 Hellfires, and an M261 pod of 19 Hydra rockets */
#define STORE_HF4 (NUM_STORES + 1)
#define STORE_M261 (NUM_STORES + 2)
#define STORE_ALL (NUM_STORES + 3)
#define TANK_FUEL_KG 1700
const char *store_name(int s);       /* short name ("Mk-82") */
const char *store_full_name(int s);  /* "Mk-82 500 lb bomb" */
int store_mass(int s);               /* kg, empty tank for the drop tank */
float store_drag(int s);             /* extra drag the store adds (share of the wing's drag number) */
int ac_tanks(const Aircraft *a);     /* how many drop tanks hang on the plane */
/* where hardpoint i is on a plane of this type (plane space, metres) */
const float *ac_station(int type, int i);
int ac_has_ab(const Aircraft *a);    /* the plane has afterburners */
int ac_ab_lit(const Aircraft *a);    /* they are burning now (throttle past AB_DETENT) */
float ac_burn_rate(const Aircraft *a);     /* kg per second right now */
float ac_range_km(const Aircraft *a);      /* how far the fuel left would take you at this speed */
int ac_stopped(const Aircraft *a);
float ac_default_ap_spd(int type);         /* a sensible autopilot speed (indicated) */
float ac_speed(const Aircraft *a);         /* ground speed, m/s */
/* the eye point of the pilot, in the plane's own space */
void ac_eye(int type, float *eye);
/* plane space point -> world */
void ac_to_world(const Aircraft *a, float lx, float ly, float lz, double *wx, double *wy, double *wz);

#endif
