/* weapons.h - the A-10's weapons: the GAU-8 gun, bombs, rockets and Maverick missiles,
 * the targets on the practice range, and the loadout (what hangs on the 11 hardpoints).
 *
 * How it plays: press L and R together (or tap ARM) to arm. Then, in the air:
 *   X (hold)  fire the gun          Circle    drop or fire the chosen weapon
 *   Triangle  choose the next weapon  Square  lock the next target (for Mavericks and GBU-12s)
 * When the weapons are safe, the buttons do their normal jobs (brakes, gear, autopilot, canopy). */
#ifndef WEAPONS_H
#define WEAPONS_H
#include "platform.h"
#include "sim.h"

/* the kinds of weapon you can choose with Triangle */
enum { WPN_MK82, WPN_GBU12, WPN_ROCKETS, WPN_MAVERICK, WPN_COUNT };

/* things on the ground that can be shot */
enum { TGT_TRUCK, TGT_TANK, TGT_AAA, TGT_BUNKER, TGT_SAM, TGT_MANPADS, TGT_COUNT };

#define GUN_ROUNDS 1150
#define MAX_TARGETS 48

typedef struct {
    int kind;             /* TGT_* */
    int alive;
    float hp, max_hp;
    double x, y, z;
    float hdg;            /* which way it faces (0 = north) */
    float speed;          /* m/s along its road (trucks) */
    double road_x, road_z;  /* middle of the road it drives up and down */
    float road_len, road_s, road_dir;
    float burn_t;         /* how long the wreck has been burning */
    int side;             /* 0 enemy, 1 friendly (friendlies carry orange panels and are never locked) */
    int group;            /* 0 the practice range, 1 the mission */
    int marked;           /* 1 = shown on the HUD when armed (a JTAC or the targeting pod has found it) */
    /* enemy mission units that shoot back (AA guns, SAMs, missile teams) */
    float cool;           /* seconds until it can shoot again */
    float burst;          /* an AA gun's burst still firing */
    int ammo;             /* missiles left */
} Target;

enum { SMOKE_GREEN, SMOKE_RED, SMOKE_WHITE };

/* a new game, or loading one: the range is put near the home airport and the jet is rearmed */
void weapons_reset(void);
/* fill the gun and the rocket pods (after the loadout changes) */
void weapons_rearm(void);
/* moves bullets, bombs, missiles, targets and smoke on; dt is game time */
void weapons_update(float dt);
/* the buttons while flying. Returns the buttons it used, so they don't do their normal job */
unsigned weapons_input(const Input *in, float dt);
int weapons_armed(void);
void weapons_set_armed(int on);
int weapons_firing(void);        /* the gun is shooting (for the sound) */
float weapons_gun_spin(void);    /* 0..1 how fast the barrels turn */
/* 3D: bullets, tracers, bombs, missiles, targets, fire and smoke (after the scene, before the plane) */
void weapons_draw(void);
/* 2D: the gun pipper, bomb fall line, target boxes and the weapons panel */
void weapons_hud(int cockpit, int level);
/* targets, for missions and tests */
int weapons_add_target(int kind, double x, double z, float hdg);
int weapons_targets(const Target **list);
int weapons_targets_alive(void);
void weapons_hit_target(int i, float damage);   /* hurt one target (the robot test uses it) */
/* a mission target: side 0 enemy / 1 friendly, group 1 = mission (not marked until someone marks it) */
int weapons_add_target_ex(int kind, double x, double z, float hdg, int side, int group);
Target *weapons_target(int i);
int weapons_alive(int group, int side);   /* how many still stand */
void weapons_clear_group(int group);
const char *weapons_target_name(int kind);
/* a coloured smoke marker on the ground for this many seconds */
void weapons_smoke(double x, double z, int colour, float seconds);
void weapons_clear_smoke(void);
/* the mission area shown in the weapons panel (on = 0 goes back to the range) */
void weapons_set_area(int on, double x, double z, const char *label);
/* a flat, dry spot near (x, z) that isn't an airport, searching out to about radius metres */
int weapons_find_site(double *x, double *z, double radius);
int weapons_gun_rounds(void);
int weapons_count(int wpn);      /* how many of a weapon are left */
int weapons_selected(void);
const char *weapons_name(int wpn);
int weapons_lock(void);          /* locked target number, or -1 */
/* where the gun and the chosen bomb or rocket would land now (0 = nowhere in reach) */
int weapons_gun_point(double *p);
int weapons_drop_point(double *p);
void weapons_last_blast(double *p);
/* where the range is (for the map and the tests) */
void weapons_range_pos(double *x, double *z);

/* ---- enemy fire ----
 * On a mission the AA guns fire tracer bursts, SAM launchers fire radar missiles (their radar can't
 * see you below about 100 m above the ground) and missile teams fire heat-seekers. The jet throws
 * out flares and chaff by itself when a missile comes close; pulling hard helps too. Hits add
 * damage: at 40% the left engine quits, at 80% the right one, at 100% the jet is shot down.
 * Rearming at base repairs it. Targets on the practice range never shoot. */
#define FLARES_FULL 60
float weapons_damage(void);          /* 0..100 */
int weapons_flares(void);            /* flares and chaff left */
void weapons_repair(void);           /* fix the jet and refill the flares */
int weapons_threat(void);            /* 0 quiet, 1 a SAM radar sees you, 2 a missile is coming */
int weapons_hits_taken(void);
int weapons_launches(void);          /* missiles fired at you since the last repair */

/* ---- the loadout ---- */
#define NUM_LOADOUTS 7
enum { LO_STANDARD, LO_TANK, LO_BOMBS, LO_LASER, LO_ROCKETS, LO_GUN, LO_DEEP };
const char *loadout_name(int i);
void loadout_apply(Aircraft *a, int i);
/* the stores that can hang on a station (STORE_* list, ends with -1) */
const int *loadout_station_stores(int station);

#endif
