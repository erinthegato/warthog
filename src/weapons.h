/* weapons.h - the A-10's weapons: the GAU-8 gun, bombs, rockets and Maverick missiles,
 * the targets on the practice range, and the loadout (what hangs on the 11 hardpoints).
 *
 * How it plays: press L and R together (or tap ARM) to arm. Then, in the air:
 *   X (hold)  fire the gun          Circle    drop or fire the chosen weapon
 *   Triangle  choose the next weapon  Square  lock the next target (for Mavericks and GBU-12s)
 * The AIM-9s on the wing tips are for enemy fighters (migs.c): choose them and wait for the tone.
 * When the weapons are safe, the buttons do their normal jobs (brakes, gear, autopilot, canopy). */
#ifndef WEAPONS_H
#define WEAPONS_H
#include "platform.h"
#include "sim.h"

/* the kinds of weapon you can choose with Triangle */
enum { WPN_MK82, WPN_GBU12, WPN_ROCKETS, WPN_MAVERICK, WPN_AIM9, WPN_COUNT };

/* things on the ground that can be shot */
enum { TGT_TRUCK, TGT_TANK, TGT_AAA, TGT_BUNKER, TGT_SAM, TGT_MANPADS, TGT_PILOT, TGT_COUNT };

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
    int aim;              /* what it is shooting at: -1 the jet, 0.. a helicopter */
    /* a unit driving straight to a spot (the trucks hunting a downed pilot) */
    int seek;
    double goal_x, goal_z;
    int hidden;           /* taken away (a rescued pilot): not drawn or counted */
    /* a SAM that shot packs up and drives to a new spot (shoot and scoot): no radar while it moves */
    float scoot_t;        /* seconds until it packs up after a launch (0: staying) */
    int moving;           /* driving to goal_x, goal_z */
} Target;

enum { SMOKE_GREEN, SMOKE_RED, SMOKE_WHITE, SMOKE_ORANGE };

/* a new game, or loading one: the range is put near the home airport and the jet is rearmed */
void weapons_seed(uint32_t s);       /* the robot tests: the same dice every run */
void weapons_reset(void);
/* fill the gun and the rocket pods (after the loadout changes) */
void weapons_rearm(void);
/* moves bullets, bombs, missiles, targets and smoke on; dt is game time */
void weapons_update(float dt);
/* the buttons while flying. Returns the buttons it used, so they don't do their normal job */
unsigned weapons_input(const Input *in, float dt);
/* the PC's stick buttons and keys; 1 = the gun trigger is held but can't fire (wheel brakes then) */
int weapons_ext_input(const Input *in);
int weapons_armed(void);
void weapons_set_armed(int on);
int weapons_firing(void);        /* the gun is shooting (for the sound) */
float weapons_gun_spin(void);    /* 0..1 how fast the barrels turn */
/* 3D: bullets, tracers, bombs, missiles, targets, fire and smoke (after the scene, before the plane) */
void weapons_draw(void);
/* a puff of something at a world place: FX_* (size in metres) */
enum { FX_SPARK, FX_DUST, FX_FIRE, FX_SMOKE, FX_BLAST, FX_FLASH, FX_TRAIL, FX_FLARE };
void weapons_fx(int kind, double x, double y, double z, float size);
/* enemy fighters' fire (migs.c): a cannon round, and a heat-seeking missile at you, from (x, y, z) at v */
void weapons_air_shot(double x, double y, double z, const float *v);
void weapons_gun_air_point(float range, double *p);   /* where the rounds are at that range, for the air-to-air pipper */
void weapons_air_missile(double x, double y, double z, const float *v);
/* where a world point is on the screen (screen pixels); 0 if behind you or far off the edges */
int weapons_to_screen(double x, double y, double z, float *sx, float *sy);
/* a helicopter like the escorted ones (the rescue helicopter), nose along hdg, rotor = blade angle */
void weapons_draw_helo(double x, double y, double z, float hdg, float pitch, float bank, float rotor);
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
/* 1 once each time a mission SAM packs up and moves after shooting */
int weapons_sam_moved(void);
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
void weapons_next(void);         /* pick the next weapon that has some left */
int weapons_select(int wpn);     /* pick a weapon; 0 if none is loaded */
const char *weapons_name(int wpn);
int weapons_lock(void);
void weapons_set_lock(int i);    /* the targeting pod locks a target (-1 lets go) */
void weapons_target_size(int kind, float *radius, float *height);
int weapons_gbu_falling(void);   /* your GBU-12s in the air */          /* locked target number, or -1 */
/* where the gun and the chosen bomb or rocket would land now (0 = nowhere in reach) */
int weapons_gun_point(double *p);
int weapons_drop_point(double *p);
void weapons_last_blast(double *p);
/* where the range is (for the map and the tests) */
void weapons_range_pos(double *x, double *z);
void weapons_range_refill(void);   /* fresh targets on the range now (the road across your way in) */

/* ---- enemy fire ----
 * On a mission the AA guns fire tracer bursts, SAM launchers fire radar missiles (their radar can't
 * see you below about 100 m above the ground) and missile teams fire heat-seekers. The jet throws
 * out flares and chaff by itself when a missile comes close; pulling hard helps too. Hits add
 * damage: at 40% the left engine quits, at 80% the right one, at 100% the jet is shot down.
 * Rearming at base repairs it. Targets on the practice range never shoot. */
#define FLARES_FULL 60
float weapons_damage(void);          /* 0..100 */
int weapons_flares(void);            /* flares and chaff left */
void weapons_reload(void);           /* fill the gun and the rocket pods and missiles on the stations hung now */
void weapons_repair(void);
void weapons_refill_flares(void);           /* fix the jet and refill the flares */
int weapons_threat(void);            /* 0 quiet, 1 a SAM radar sees you, 2 a missile is coming */
int weapons_hits_taken(void);
int weapons_engine_fire(int e);
void weapons_extinguish(int e);      /* the fire handle's bottle puts that engine's fire out */
void weapons_engine_fire_start(int e);   /* that engine catches fire (it burns until its handle is pulled) */
void weapons_flare_button(void);     /* the FLARE button: a pair of flares now */
void weapons_test_jet_hit(float d, const double *at, int burst);  /* the robot test: hit the jet */     /* 1 while engine e (0 left, 1 right) burns after a hit */
int weapons_launches(void);          /* missiles fired at you since the last repair */

/* ---- friendly helicopters (escort and rescue missions) ----
 * They wait on the ground until told to go, then fly low (about 50 m up) along their waypoints.
 * At hold_at they stop and hover while 'hold' is set (the landing zone is still hot); at land_at
 * they land for ground_secs (troops out, or a pilot in), then fly on. The enemy's AA guns and
 * missile teams shoot at them too, so clear the way. */
#define MAX_HELOS 3
#define HELO_WP 6
enum { HS_WAIT, HS_FLY, HS_HOLD, HS_LAND, HS_GROUND, HS_UP, HS_DONE, HS_DOWN };
typedef struct {
    int on, state;        /* HS_* */
    char name[12];
    double x, y, z;
    float hdg, speed, vy, pitch, bank;
    float hp;
    double wx[HELO_WP], wz[HELO_WP];
    int nw, wi, land_at, hold_at;
    int hold;             /* hover at hold_at until this is cleared */
    float ground_t, ground_secs, rotor, flare_t, fall_t, burn_t;
    int hits, launches;   /* counted up for the radio calls */
} Helo;
int weapons_add_helo(const char *name, double x, double z, float hdg);
void weapons_helo_route(int h, const double *wx, const double *wz, int n, int land_at, int hold_at, float ground_secs);
Helo *weapons_helo(int h);
int weapons_helo_count(void);
int weapons_helos_alive(void);
void weapons_clear_helos(void);
void weapons_helo_hit(int h, float damage, const char *by);   /* (the robot test uses it) */

/* ---- the strike flight (airborne spotter missions) ----
 * One friendly A-10 flies in from 5 km back along hdg, drops four guided bombs on a line through
 * (x, z) and flies off. weapons_strike returns 0 if one is already on its way. */
int weapons_strike(const char *name, double x, double z, float hdg);
int weapons_strike_busy(void);
const char *weapons_strike_name(void);
int weapons_strike_where(double *p);  /* x, y, z and heading into p[0..3]; 0 when none is flying */
int weapons_strike_kills(void);      /* enemies its bombs destroyed */
void weapons_clear_strike(void);
/* ---- your wingman (campaign sorties) ----
 * Warthog 2 holds formation off your right wing. weapons_wing_order(1) sends it after your locked
 * target (or the nearest enemy near you) with gun runs, 0 calls it back. It can be hit, go home hurt
 * or be shot down, and it heads off to land when you land. */
enum { WG_OFF, WG_FORM, WG_ATTACK, WG_RTB, WG_LEAVE, WG_DOWN };
void weapons_wing_spawn(double home_x, double home_z);
void weapons_wing_skill(int level);  /* 0 rookie .. 3 ace (roster.h): set before the spawn. Better aim, fewer hits */
void weapons_wing_shot_down(void);   /* for tests: the enemy gets it now */
void weapons_wing_clear(void);
void weapons_wing_order(int attack);
int weapons_wing_state(void);        /* WG_* (WG_DOWN stays after the crash, until cleared) */
int weapons_wing_up(void);           /* flying with you and taking orders */
int weapons_wing_kills(void);
int weapons_wing_rounds(void);
float weapons_wing_hp(void);
int weapons_wing_where(double *p);   /* x, y, z, heading; 0 when it isn't flying */
const char *weapons_wing_msg(void);  /* a new radio call from it (once), or NULL */
/* mission enemies you destroyed yourself (not your wingman or the strike flight), by TGT_* kind */
void weapons_kills_reset(void);
int weapons_kills_of(int kind);
int weapons_blasts(void);            /* counts your own bomb, rocket and missile blasts (a new one = a mark) */

/* ---- the loadout ---- */
#define NUM_LOADOUTS 7
enum { LO_STANDARD, LO_TANK, LO_BOMBS, LO_LASER, LO_ROCKETS, LO_GUN, LO_DEEP };
const char *loadout_name(int i);
void loadout_apply(Aircraft *a, int i);
/* the stores that can hang on a station (STORE_* list, ends with -1) */
const int *loadout_station_stores(int station);

/* ---- the Apache's 30 mm turret and its gunner (gunner.c) ----
 * The turret points az right and el up (radians) from the nose; the gun fires along it. The gunner
 * pulls its trigger, and fires Hellfires at a target. */
void weapons_set_turret(float az, float el);
void weapons_turret(float *az, float *el);
void weapons_gunner_trigger(int on);
int weapons_fire_hellfire(int target);   /* 1 if one went */

#endif
