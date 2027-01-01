/* sim.c - a simple but honest 3D flight model of the A-10.
 * Lift and drag depend on speed, air density and the wing's angle to the air, so the jet stalls
 * when slow, climbs with power and glides without it. The lift rounds off near the stall (with a
 * shake to warn you), each bomb and pod adds drag, the TF34 engines lose push as speed builds and
 * spool up slowly, the jet can't pull more than 7.33 G, and the wing floats a little in ground effect.
 * Turning is done by banking: the tilted lift pulls the plane round, and a hard turn bleeds speed.
 * To keep it friendly on a gamepad the plane holds its pitch and bank when the stick is let go,
 * and the tail keeps the nose pointed into the wind. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "sim.h"
#include "a10_data.h"
#include "f18_data.h"
#include "ah64_data.h"
#include "heli.h"
#include "b1b.h"
#include "carrier.h"
#include "world.h"
#include "scene.h"
#include "r3d.h"

#define G_ACC 9.81f
#define PI_F 3.14159265f

static unsigned g_rng = 777u;
static float frand(void)
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return (g_rng >> 8) * (1.0f / 16777216.0f);
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float wrap_pi(float a)
{
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}

float ac_mass(const Aircraft *a)
{
    const PlaneSpec *s = &PLANES[a->type];
    float stores = 0;
    for (int i = 0; i < AC_STATIONS; i++) stores += store_mass(a->stores[i]);
    return s->mass_empty + a->fuel + a->payload + stores;
}

const char *store_name(int s)
{
    if (s == STORE_FUEL) return "Fuel tank";
    if (s == STORE_HF4) return "Hellfire x4";
    if (s == STORE_M261) return "Hydra pod";
    return s > STORE_NONE && s < NUM_STORES ? A10_STORES[s].name : "";
}

const char *store_full_name(int s)
{
    if (s == STORE_FUEL) return "600-gallon fuel tank";
    if (s == STORE_HF4) return "Four AGM-114 Hellfire missiles";
    if (s == STORE_M261) return "M261 pod, 19 Hydra rockets";
    return s >= STORE_NONE && s < NUM_STORES ? A10_STORES[s].full_name : "Empty";
}

int store_mass(int s)
{
    if (s == STORE_FUEL) return 200;
    if (s == STORE_HF4) return 4 * 49 + 45;    /* four 49 kg missiles and the M299 launcher */
    if (s == STORE_M261) return 19 * 12 + 36; /* 19 rockets and the pod */
    return s > STORE_NONE && s < NUM_STORES ? A10_STORES[s].mass_kg : 0;
}

/* each store's drag, as a part of the wing-area drag number (the pylons are in cd0) */
float store_drag(int s)
{
    switch (s) {
    case STORE_FUEL: return 0.0040f;
    case STORE_HF4: case STORE_M261: return 0.0030f;
    case STORE_LAU68: return 0.0030f;     /* rocket pod: a blunt tube */
    case STORE_AGM65: return 0.0030f;     /* Maverick on its rail */
    case STORE_GBU12: return 0.0025f;
    case STORE_MK82: return 0.0020f;
    case STORE_TGP: case STORE_ECM: return 0.0020f;
    case STORE_AIM9X2: return 0.0015f;
    default: return 0;
    }
}

/* what the stores add: drag, and how much harder they make the jet to roll (weight far out on the wing) */
static void stores_load(const Aircraft *a, float *drag, float *roll_inertia)
{
    float d = 0, mom = 0;
    for (int i = 0; i < AC_STATIONS; i++) {
        int st = a->stores[i];
        if (!st) continue;
        float out = (i - AC_STATIONS / 2) / (float)(AC_STATIONS / 2);   /* 0 middle .. 1 wing tip */
        d += store_drag(st);
        mom += store_mass(st) * out * out;
    }
    *drag = d;
    *roll_inertia = 1.0f + mom / 1500.0f;
}

const float *ac_station(int type, int i)
{
    if (i < 0) i = 0;
    if (i >= AC_STATIONS) i = AC_STATIONS - 1;
    if (type == PLANE_B1B) return b1b_station(i);
    return type == PLANE_F18 ? F18_STATIONS[i] : type == PLANE_AH64 ? AH64_STATIONS[i] : A10_STATIONS[i];
}

int ac_has_ab(const Aircraft *a) { return PLANES[a->type].thrust_ab > 0; }
int ac_ab_lit(const Aircraft *a)
{
    return ac_has_ab(a) && a->throttle > AB_DETENT && !a->crashed &&
           (a->eng_state[0] == SYS_RUN || a->eng_state[1] == SYS_RUN) && a->fuel > 0;
}

/* the runway, or the carrier's deck: somewhere a plane may roll, land and stop */
static int field_at(double x, double z, Airport *ap)
{
    if (carrier_on_deck(x, z)) {
        memset(ap, 0, sizeof *ap);
        ap->valid = 1;
        ap->size = AP_INTERNATIONAL;
        return 1;
    }
    return airport_at(x, z, ap);
}

int ac_tanks(const Aircraft *a)
{
    int n = 0;
    for (int i = 0; i < AC_STATIONS; i++) n += a->stores[i] == STORE_FUEL;
    return n;
}

float ac_fuel_max(const Aircraft *a)
{
    return PLANES[a->type].fuel_max + ac_tanks(a) * TANK_FUEL_KG;
}

float ac_fuel_ext(const Aircraft *a)
{
    float cap = (float)(ac_tanks(a) * TANK_FUEL_KG);
    float e = a->ext_feed ? a->fuel - PLANES[a->type].fuel_max : a->ext_hold;
    return e < 0 ? 0 : e > cap ? cap : e > a->fuel ? a->fuel : e;
}

float ac_fuel_int(const Aircraft *a) { return a->fuel - ac_fuel_ext(a); }

void ac_set_ext_feed(Aircraft *a, int on)
{
    if (!on && a->ext_feed) a->ext_hold = ac_fuel_ext(a);
    a->ext_feed = on ? 1 : 0;
    if (on) a->ext_hold = 0;
}

int ac_pump_ok(const Aircraft *a, int e) { return a->pump[e] || (a->xfeed && a->pump[1 - e]); }

void ac_systems_defaults(Aircraft *a)
{
    a->xfeed = 0;
    a->ext_feed = 1;
    a->ext_hold = 0;
    a->bingo = 1500;
    a->cockpit_lt = 2;
}

/* fuel the engines can reach: with the drop tanks shut off, only what is in the jet's own tanks */
static int fuel_reachable(const Aircraft *a)
{
    return a->fuel > 0 && (a->ext_feed || ac_fuel_int(a) > 0.5f);
}

static void update_angles(Aircraft *a);
/* for heli.c */
int sim_field_at(double x, double z, Airport *ap) { return field_at(x, z, ap); }
void sim_update_angles(Aircraft *a) { update_angles(a); }

static void update_angles(Aircraft *a)
{
    const float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;
    a->heading = atan2f(F[0], F[2]);
    if (a->heading < 0) a->heading += 2 * PI_F;
    a->pitch = asinf(clampf(F[1], -1, 1));
    a->bank = atan2f(-R[1], U[1]);
}

void ac_place(Aircraft *a, double x, double z, float hdg)
{
    const PlaneSpec *s = &PLANES[a->type];
    a->x = x;
    a->z = z;
    a->y = scene_ground(x, z) + s->gear_h;
    rot_from_hpb(a->rot, hdg, 0, 0);
    memset(a->vel, 0, sizeof a->vel);
    memset(a->rate, 0, sizeof a->rate);
    a->on_ground = 1;
    a->gear_down = 1;
    a->gear = 1;
    a->ap_on = 0;
    a->crashed = 0;
    a->crash_reason[0] = 0;
    a->elev = a->ail = a->rud = 0;
    update_angles(a);
}

void ac_init(Aircraft *a, int type, double x, double z, float hdg)
{
    const PlaneSpec *s = &PLANES[type];
    memset(a, 0, sizeof *a);
    a->type = type;
    a->fuel = s->fuel_max * 0.6f;
    a->engine_on = 1;
    a->engine_rpm = ENG_IDLE_N;
    for (int e = 0; e < 2; e++) {
        a->pump[e] = 1;
        a->eng_state[e] = SYS_RUN;
        a->eng_n[e] = ENG_IDLE_N;
    }
    a->lights = LT_NAV | LT_BEACON;
    a->ap_alt = s->cruise_alt;
    a->ap_spd = ac_default_ap_spd(type);
    a->ap_hdg = hdg;
    a->ap_mode = AP_HDG;
    memcpy(a->stores, type == PLANE_F18 ? F18_DEFAULT_LOADOUT : type == PLANE_AH64 ? AH64_DEFAULT_LOADOUT : A10_DEFAULT_LOADOUT, sizeof a->stores);
    ac_systems_defaults(a);
    if (s->heli) {   /* a helicopter's engines run at flight speed (the governor) */
        a->engine_rpm = 1;
        for (int e = 0; e < 2; e++) a->eng_n[e] = 1;
    }
    ac_place(a, x, z, hdg);
    if (s->heli) heli_reset(a);
    if (type == PLANE_B1B) b1b_reset();
}

void ac_cold(Aircraft *a)
{
    a->engine_on = 0;
    a->engine_rpm = 0;
    a->apu_sw = 0;
    a->apu_state = SYS_OFF;
    a->apu_rpm = 0;
    for (int e = 0; e < 2; e++) {
        a->pump[e] = 0;
        a->eng_state[e] = SYS_OFF;
        a->eng_n[e] = 0;
        a->eng_start_t[e] = 0;
        a->thr_cut[e] = 1;
    }
    a->throttle = 0;
    a->canopy_open = 1;
    a->canopy = 1;
    a->lights = 0;
    if (PLANES[a->type].heli) heli_reset(a);
}

static const char *SIDE[2] = {"Left", "Right"};

/* air to turn the starter: the APU, or the other engine once it runs */
static int start_air(const Aircraft *a, int e)
{
    return a->apu_state == SYS_RUN || (a->eng_state[1 - e] == SYS_RUN && a->eng_n[1 - e] > ENG_IDLE_N - 0.05f);
}

void ac_engine_start(Aircraft *a, int e)
{
    if (e < 0 || e > 1) return;
    if (a->eng_state[e] == SYS_RUN) { snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine is already running", SIDE[e]); return; }
    if (a->eng_state[e] == SYS_STARTING) return;
    if (a->eng_broken[e]) { snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine is shot up - land and get it fixed", SIDE[e]); return; }
    if (!start_air(a, e)) { snprintf(a->eng_msg, sizeof a->eng_msg, "Start the APU first and wait for APU READY"); return; }
    a->eng_state[e] = SYS_STARTING;
    a->eng_start_t[e] = 0;
    snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine starting", SIDE[e]);
}

void ac_set_cut(Aircraft *a, int e, int cut)
{
    if (e < 0 || e > 1) return;
    a->thr_cut[e] = cut ? 1 : 0;
    if (cut) {
        if (a->eng_state[e] == SYS_RUN) snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine shut down", SIDE[e]);
        if (a->eng_state[e] != SYS_STARTING || a->eng_n[e] > 0.24f) a->eng_state[e] = SYS_OFF;
    }
}

/* the APU and the two engines, each step */
static void engine_systems(Aircraft *a, float dt)
{
    if (a->apu_sw && fuel_reachable(a)) {
        if (a->apu_state == SYS_OFF) a->apu_state = SYS_STARTING;
        a->apu_rpm = fminf(1, a->apu_rpm + dt / 8.0f);
        if (a->apu_rpm >= 1 && a->apu_state != SYS_RUN) {
            a->apu_state = SYS_RUN;
            snprintf(a->eng_msg, sizeof a->eng_msg, "APU ready");
        }
    } else {
        a->apu_rpm = fmaxf(0, a->apu_rpm - dt / 5.0f);
        a->apu_state = SYS_OFF;
    }
    for (int e = 0; e < 2; e++) {
        float *n = &a->eng_n[e];
        int fuel_ok = fuel_reachable(a);
        switch (a->eng_state[e]) {
        case SYS_STARTING:
            a->eng_start_t[e] += dt;
            if (*n < 0.24f && !start_air(a, e)) {
                a->eng_state[e] = SYS_OFF;
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine start stopped: no air from the APU", SIDE[e]);
                break;
            }
            if (*n < 0.22f) *n = fminf(0.22f, *n + dt * 0.045f);       /* the starter turns it */
            if (*n >= 0.2f && !a->thr_cut[e] && ac_pump_ok(a, e) && fuel_ok) {
                *n += dt * 0.085f;                                       /* fuel lit: it spins up by itself */
                if (*n >= ENG_IDLE_N) {
                    *n = ENG_IDLE_N;
                    a->eng_state[e] = SYS_RUN;
                    snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine running", SIDE[e]);
                }
            } else if (a->eng_start_t[e] > 40) {
                a->eng_state[e] = SYS_OFF;
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s start failed: %s", SIDE[e],
                         a->thr_cut[e] ? "throttle was at OFF" : !ac_pump_ok(a, e) ? "fuel pump was off" : "no fuel");
            } else if (*n >= 0.2f && a->eng_start_t[e] > 6 && a->eng_start_t[e] - dt <= 6) {
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine needs %s", SIDE[e],
                         a->thr_cut[e] ? "its throttle at IDLE" : !ac_pump_ok(a, e) ? "its fuel pump on" : !a->ext_feed && a->fuel > 0 ? "fuel: switch EXT TANKS to FEED" : "fuel");
            }
            break;
        case SYS_RUN:
            if (a->thr_cut[e] || !fuel_ok) {
                a->eng_state[e] = SYS_OFF;
                if (!fuel_ok && a->fuel > 0) snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine flamed out: main tanks dry, EXT TANKS off", SIDE[e]);
                break;
            }
            {
                /* the TF34s spool up slowly from idle (about 6 s to full power) and faster
                 * once they are turning quickly; they wind down quicker than they wind up */
                float t = ENG_IDLE_N + (1 - ENG_IDLE_N) * a->throttle;
                if (PLANES[a->type].heli) t = 1.0f;   /* the Apache's power levers sit in FLY: the governor holds the rotor at 100% */
                if (!ac_pump_ok(a, e) && t > 0.88f) t = 0.88f;   /* no boost pump: it only sucks fuel up, so less power */
                float x = clampf((*n - ENG_IDLE_N) / (1 - ENG_IDLE_N), 0, 1);
                float k = t > *n ? 0.18f + 0.55f * x : 0.7f;
                *n += (t - *n) * fminf(1, dt * k);
            }
            break;
        default:
            *n = fmaxf(0, *n - dt * 0.06f);
            break;
        }
    }
    a->engine_on = a->eng_state[0] == SYS_RUN || a->eng_state[1] == SYS_RUN;
    a->engine_rpm = (a->eng_n[0] + a->eng_n[1]) * 0.5f;
}

/* the autopilot holds the speed shown on the instruments (indicated airspeed).
 * Start with the cruise speed, but never closer than 45% above the stall speed. */
float ac_default_ap_spd(int type)
{
    const PlaneSpec *s = &PLANES[type];
    if (s->heli) return s->cruise_spd;
    float sigma = expf(-s->cruise_alt / 8500.0f);
    float ias = s->cruise_spd * sqrtf(sigma);
    float m = s->mass_empty + s->fuel_max * 0.6f + s->payload_max * 0.5f;
    float clmax = s->cl0 + s->cla * (s->alpha_stall - 0.03f);
    float vstall = sqrtf(2.0f * m * 9.81f / (1.225f * s->wing_area * clmax));
    if (ias < vstall * 1.45f) ias = vstall * 1.45f;
    return roundf(ias / 2.572f) * 2.572f;
}

float ac_speed(const Aircraft *a) { return sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2]); }

int ac_stopped(const Aircraft *a) { return a->on_ground && ac_speed(a) < 0.5f; }

void ac_ap_engage(Aircraft *a, int on)
{
    if (on && (a->on_ground || a->crashed || PLANES[a->type].heli)) return;   /* (the Apache's easy flying holds height instead) */
    a->ap_on = on;
    if (on) {
        a->ap_thr_i = a->throttle;
        a->ap_vs_i = 0;
        a->ap_hdg = a->heading;
    }
}

static float air_density(double alt)
{
    if (alt < 0) alt = 0;
    return 1.225f * expf((float)(-alt / 8500.0));
}

float ac_burn_rate(const Aircraft *a)
{
    const PlaneSpec *s = &PLANES[a->type];
    if (a->fuel <= 0) return 0;
    int running = (a->eng_state[0] == SYS_RUN) + (a->eng_state[1] == SYS_RUN);
    if (s->heli) {
        /* the T700s burn by the power they give, a fifth of full flow at flat pitch */
        float r = running ? s->fuel_burn * (0.2f + 0.8f * fminf(1.1f, heli_power_frac())) * (running * 0.5f) : 0;
        if (a->apu_state != SYS_OFF) r += 0.02f;
        return r;
    }
    float r = s->fuel_burn * (0.12f + 0.88f * fminf(a->throttle, AB_DETENT) / AB_DETENT) * running * 0.5f;
    if (ac_ab_lit(a)) r *= 3.2f;   /* the afterburners pour fuel into the exhaust */
    if (a->apu_state != SYS_OFF) r += 0.03f;
    if (r <= 0) return 0;
    if (s->power == 0) r *= 0.35f + 0.65f * air_density(a->y) / 1.225f;   /* jets sip fuel up high */
    return r;
}

float ac_range_km(const Aircraft *a)
{
    const PlaneSpec *s = &PLANES[a->type];
    float gs = ac_speed(a);
    if (a->on_ground || gs < s->vr) return s->range_km * a->fuel / s->fuel_max;   /* range per kg stays the same with tanks */
    float burn = ac_burn_rate(a);
    if (burn <= 0) return s->range_km * a->fuel / s->fuel_max;
    return a->fuel / burn * gs / 1000.0f;
}

void ac_eye(int type, float *eye)
{
    const PlaneSpec *s = &PLANES[type];
    if (type == PLANE_AH64) {
        /* the Apache's pilot, in the back seat (the Blender model's Eye) */
        eye[0] = AH64_EYE[0]; eye[1] = AH64_EYE[1]; eye[2] = AH64_EYE[2];
        return;
    }
    if (type == PLANE_B1B) {
        /* the B-1B pilot, in the left seat of the walk-in cockpit */
        eye[0] = B1B_EYE_X; eye[1] = B1B_EYE_Y; eye[2] = B1B_EYE_Z;
        return;
    }
    if (type == PLANE_F18) {
        /* the Super Hornet's pilot, from the Blender model's Eye */
        eye[0] = F18_EYE[0]; eye[1] = F18_EYE[1]; eye[2] = F18_EYE[2];
        return;
    }
    if (s->engines == ENG_REAR_PODS) {
        /* the A-10 pilot sits high, in the middle, under the bubble canopy
         * (the seat in bohmerang's model: its back at 5.15 m in front of the middle, the canopy
         * from 1.73 to 2.41 m up) */
        eye[0] = 0;
        eye[1] = 2.08f;
        eye[2] = s->length * 0.5f - 2.63f;
        return;
    }
    int jet = s->power == 0;
    float w = s->fus_h * 0.95f;
    eye[0] = -fminf(0.33f, w * 0.22f);
    eye[1] = s->fus_h * (jet ? 0.14f : 0.2f);
    eye[2] = s->length * (0.5f - s->nose_len * (jet ? 0.55f : 1.0f)) - (jet ? 1.2f : 0.75f);
}

void ac_to_world(const Aircraft *a, float lx, float ly, float lz, double *wx, double *wy, double *wz)
{
    const float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;
    *wx = a->x + R[0] * lx + U[0] * ly + F[0] * lz;
    *wy = a->y + R[1] * lx + U[1] * ly + F[1] * lz;
    *wz = a->z + R[2] * lx + U[2] * ly + F[2] * lz;
}

static void crash(Aircraft *a, const char *why)
{
    if (a->crashed && a->crashed != CRASH_SLIDE) return;
    a->crashed = CRASH_DEAD;
    a->ap_on = 0;
    snprintf(a->crash_reason, sizeof a->crash_reason, "%s", why);
    memset(a->vel, 0, sizeof a->vel);
    memset(a->rate, 0, sizeof a->rate);
    a->throttle = 0;
    a->engine_on = 0;
    a->eng_state[0] = a->eng_state[1] = SYS_OFF;
    a->apu_sw = 0;
}

void ac_shot_down(Aircraft *a, const char *why) { crash(a, why); }

static void rotate_body(float *rot, float dpitch, float droll, float dyaw);
void sim_rotate_body(float *rot, float dpitch, float droll, float dyaw) { rotate_body(rot, dpitch, droll, dyaw); }

/* turn the plane's directions by small angles: nose up, right wing down, nose right */
static void rotate_body(float *rot, float dpitch, float droll, float dyaw)
{
    float *R = rot, *U = rot + 3, *F = rot + 6;
    float r[3], u[3], f[3];
    for (int i = 0; i < 3; i++) {
        f[i] = F[i] + dpitch * U[i] + dyaw * R[i];
        u[i] = U[i] - dpitch * F[i] + droll * R[i];
        r[i] = R[i] - droll * U[i] - dyaw * F[i];
    }
    (void)r;
    v3_norm(f);
    /* right = up x forward, then up = forward x right keeps them square */
    v3_cross(R, u, f);
    v3_norm(R);
    v3_cross(U, f, R);
    v3_norm(U);
    F[0] = f[0]; F[1] = f[1]; F[2] = f[2];
}

static float wing_span(const PlaneSpec *s) { return s->wing_area / s->chord; }

static void autopilot(Aircraft *a, float dt, Controls *c, float rho, float V)
{
    const PlaneSpec *s = &PLANES[a->type];
    if (a->on_ground) { a->ap_on = 0; return; }
    /* which way to fly */
    float want_hdg = a->ap_hdg;
    if (a->ap_mode == AP_NAV && a->ap_nav_valid) {
        want_hdg = world_bearing(a->x, a->z, a->ap_nav_x, a->ap_nav_z);
        a->ap_hdg = want_hdg;
    }
    float err = wrap_pi(want_hdg - a->heading);
    float bank_t = clampf(err * 1.6f, -0.44f, 0.44f);
    c->roll = clampf((bank_t - a->bank) * 2.2f - a->rate[1] * 0.6f, -1, 1);
    c->yaw = 0;
    /* how high */
    float vs_t = clampf((a->ap_alt - (float)a->y) * 0.04f, -s->climb_rate * 1.3f, s->climb_rate);
    float deficit = a->ap_spd - a->ias;
    if (vs_t > 0 && deficit > 4) vs_t *= clampf(1.0f - (deficit - 4) / 20.0f, 0, 1);
    if (V < a->vs_stall * 1.3f && vs_t > -1) vs_t = -1;
    if (vs_t < 0 && deficit < -8) vs_t *= clampf(1.0f + (deficit + 8) / 25.0f, 0.15f, 1);
    float vh = V > 10 ? V : 10;
    float gamma_t = asinf(clampf(vs_t / vh, -0.5f, 0.5f));
    float q = 0.5f * rho * V * V;
    float flapfac = a->flaps / (float)FLAP_STEPS;
    float cb = cosf(a->bank);
    if (cb < 0.5f) cb = 0.5f;
    float cl_need = ac_mass(a) * G_ACC * cosf(gamma_t) / cb / (q * s->wing_area + 1.0f);
    float alpha_need = (cl_need - s->cl0 - s->flap_cl * flapfac) / s->cla;
    alpha_need = clampf(alpha_need, -0.1f, s->alpha_stall - 0.08f);
    a->ap_vs_i = clampf(a->ap_vs_i + (vs_t - a->vs) * dt * 0.004f, -0.08f, 0.08f);
    float pitch_t = gamma_t + alpha_need + a->ap_vs_i + (vs_t - a->vs) * 0.01f;
    float qref = 0.5f * 1.225f * s->vr * s->vr;
    float auth = clampf(q / qref, 0.1f, 1.0f);
    float want_rate = (pitch_t - a->pitch) * 2.0f;
    c->pitch = clampf(want_rate / (s->pitch_rate * auth), -1, 1);
    /* how fast */
    float serr = a->ap_spd - a->ias;
    a->ap_thr_i = clampf(a->ap_thr_i + serr * dt * 0.03f, 0, 1);
    a->throttle = clampf(a->ap_thr_i + serr * 0.1f, 0, 1);
}

/* ground under a point; sea counts as 0 */
static double gnd(double x, double z) { return scene_ground(x, z); }

/* how much lift the wing makes at this angle to the air. It grows in a straight line, rounds off
 * over the last few degrees before the stall (that is where the buffet starts), then falls away. */
#define STALL_ROUND 0.06f
static float lift_coef(const PlaneSpec *s, float alpha, float astall, float flapfac, float *clmax)
{
    float base = s->cl0 + s->flap_cl * flapfac;
    float a0 = astall - STALL_ROUND;
    float cmax = base + s->cla * (a0 + STALL_ROUND * 0.5f);
    *clmax = cmax;
    if (alpha <= a0) {
        float cl = base + s->cla * alpha;
        return cl < -cmax * 0.7f ? -cmax * 0.7f : cl;
    }
    if (alpha <= astall) {
        float t = (alpha - a0) / STALL_ROUND;
        return base + s->cla * (a0 + STALL_ROUND * (t - 0.5f * t * t));
    }
    /* stalled: the air breaks away from the top of the wing */
    return cmax * (1.0f - 0.4f * fminf(1.0f, (alpha - astall) / 0.15f));
}

/* the jet sliding on its belly after landing with the gear up: the ground scrubs the speed off,
 * the tail swings a little, and it stops in a few hundred metres (less on grass) */
static void belly_slide(Aircraft *a, float dt)
{
    const PlaneSpec *s = &PLANES[a->type];
    Airport ap;
    int at = field_at(a->x, a->z, &ap);
    float spd = ac_speed(a);
    a->engine_rpm = fmaxf(0, a->engine_rpm - dt * 0.15f);
    if (spd < 0.4f) {
        a->vel[0] = a->vel[1] = a->vel[2] = 0;
        memset(a->rate, 0, sizeof a->rate);
        a->crashed = CRASH_LANDED;
        snprintf(a->crash_reason, sizeof a->crash_reason, "Belly landing - you walked away");
        a->ias = a->gs = 0;
        return;
    }
    float dec = (at ? 0.42f : 0.62f) * 9.81f + 0.002f * spd * spd;   /* rubbing, and the air */
    float nsp = fmaxf(0, spd - dec * dt);
    /* the nose wanders a little as it grinds along; the slide slowly follows the nose */
    rotate_body(a->rot, 0, 0, a->rate[2] * dt);
    a->rate[2] *= 1.0f - fminf(1.0f, dt * 0.4f);
    update_angles(a);
    float hx = sinf(a->heading), hz = cosf(a->heading);
    float vx = a->vel[0] / spd, vz = a->vel[2] / spd;
    float k = fminf(1.0f, dt * 0.6f);
    vx += (hx - vx) * k; vz += (hz - vz) * k;
    float l = sqrtf(vx * vx + vz * vz);
    if (l < 1e-4f) { vx = hx; vz = hz; l = 1; }
    a->vel[0] = vx / l * nsp;
    a->vel[2] = vz / l * nsp;
    a->vel[1] = 0;
    a->x += a->vel[0] * dt;
    a->z += a->vel[2] * dt;
    double g = gnd(a->x, a->z);
    a->y = g + s->fus_h * 0.5f;
    a->ias = a->gs = nsp;
    a->vs = 0;
    a->agl = -s->gear_h + s->fus_h * 0.5f;
    if (world_is_water(a->x, a->z) && !field_at(a->x, a->z, &ap)) { crash(a, "Slid into the water"); return; }
    if (!at && nsp > 6) {
        float fx = a->vel[0] / nsp, fz = a->vel[2] / nsp;
        double ga = gnd(a->x + fx * 6, a->z + fz * 6);
        if ((ga - g) / 6.0 > 0.3) crash(a, "Slid into rough ground");
    }
}

void ac_step(Aircraft *a, float dt, const Controls *cin, const Env *env)
{
    const PlaneSpec *s = &PLANES[a->type];
    Controls c = *cin;
    a->touchdown = 0;
    if (a->crashed == CRASH_SLIDE) { belly_slide(a, dt); return; }
    if (a->crashed) return;
    float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;

    float rho = air_density(a->y);
    double ground = gnd(a->x, a->z);
    double agl = a->y - s->gear_h - ground;
    a->agl = (float)agl;

    /* the air the plane flies through */
    float wx = 0, wz = 0;
    env_wind(env, a->x, a->z, a->y, agl, &wx, &wz);
    if (agl < 30) { float k = agl < 0 ? 0 : (float)agl / 30.0f; wx *= 0.6f + 0.4f * k; wz *= 0.6f + 0.4f * k; }
    a->wind_x = wx;
    a->wind_z = wz;
    if (!a->on_ground) {
        float turb = env_turbulence(env, a->x, a->z, agl);
        if (frand() < dt * 2.0f)
            for (int i = 0; i < 3; i++) a->gust[i] += (frand() - 0.5f) * turb * (i == 1 ? 0.8f : 1.0f);
        for (int i = 0; i < 3; i++) a->gust[i] *= 1.0f - dt * 0.8f;
    } else {
        memset(a->gust, 0, sizeof a->gust);
    }
    float va[3] = {a->vel[0] - wx - a->gust[0], a->vel[1] - a->gust[1], a->vel[2] - wz - a->gust[2]};
    float V = sqrtf(va[0] * va[0] + va[1] * va[1] + va[2] * va[2]);
    float u = v3_dot(va, F), v = v3_dot(va, R), w = v3_dot(va, U);
    float alpha = (u > 1 || V > 1) ? atan2f(-w, fabsf(u) > 0.1f ? u : 0.1f) : 0;
    float beta = (V > 1) ? atan2f(v, fabsf(u) > 0.1f ? fabsf(u) : 0.1f) : 0;
    float beta_wind = beta;           /* on the ground: the crosswind the tail feels */
    if (a->on_ground) beta = 0;
    float mach = V / (340.0f - (float)fmin(a->y, 11000) * 0.004f);

    if (a->ap_on && !s->heli) autopilot(a, dt, &c, rho, V);
    engine_systems(a, dt);

    float flapfac = a->flaps / (float)FLAP_STEPS;
    float astall = s->alpha_stall - 0.02f * flapfac;
    if (c.hyd_out & 2) astall -= 0.015f;   /* no right hydraulics: the slats don't come out */

    /* easy flying: ease the stick off before the wing stalls */
    if (a->assist && !a->on_ground && V > 20) {
        float margin = astall - 0.035f - alpha;
        if (margin < 0.07f && c.pitch > 0) c.pitch *= clampf(margin / 0.07f, 0, 1);
        if (margin < 0) c.pitch = fminf(c.pitch, margin * 6.0f);
    }

    /* canopy: takes about four seconds to open or shut */
    {
        float ct = a->canopy_open ? 1.0f : 0.0f;
        if (a->canopy < ct) a->canopy = fminf(ct, a->canopy + dt * 0.25f);
        if (a->canopy > ct) a->canopy = fmaxf(ct, a->canopy - dt * 0.25f);
    }
    if (s->heli) { heli_step(a, dt, &c, env, rho, wx, wz); return; }   /* the Apache flies by its rotor (heli.c) */

    /* gear */
    float gt = a->gear_down ? 1.0f : 0.0f;
    if (!s->retract) gt = 1, a->gear_down = 1;
    if (c.gear_emer) {
        /* the emergency handle: the gear falls down by its own weight, and stays down */
        a->gear_down = 1;
        a->gear = fminf(1, a->gear + dt * 0.4f);
    } else if (!(c.hyd_out & 1)) {
        /* the left hydraulics move it; without them it stays where it is */
        if (a->gear < gt) a->gear = fminf(gt, a->gear + dt * 0.25f);
        if (a->gear > gt) a->gear = fmaxf(gt, a->gear - dt * 0.25f);
    }

    /* speed brakes: the A-10's split ailerons open top and bottom while X is held. In the air with
     * the gear down they only open 40%, so the ailerons can still roll the jet. On the ground they
     * open on the landing roll (above about 30 knots) to help the wheel brakes. */
    {
        float bt = 0;
        if (c.brakes) bt = !a->on_ground ? (a->gear_down ? 0.4f : 1.0f) : (ac_speed(a) > 15 ? 1.0f : 0.0f);
        if (c.hyd_out & 1) bt = a->spd_brake;   /* no left hydraulics: they stay as they are */
        if (a->spd_brake < bt) a->spd_brake = fminf(bt, a->spd_brake + dt * 0.7f);
        if (a->spd_brake > bt) a->spd_brake = fmaxf(bt, a->spd_brake - dt * 0.7f);
    }

    /* control surfaces follow the stick (they show in the model and the cockpit). Two hydraulic
     * systems move them (emerg.h): with one gone the other does it a little slower; with both gone
     * they stay where they were. Manual reversion moves them by cables and trim tabs instead:
     * slowly, and only part of the way */
    float k_cs = fminf(1, dt * 8);
    int stuck = 0;
    if (c.man_rev) {
        k_cs = fminf(1, dt * 2.2f);
        c.pitch = clampf(c.pitch, -0.45f, 0.5f);
        c.roll = clampf(c.roll, -0.4f, 0.4f);
        c.yaw = clampf(c.yaw, -0.6f, 0.6f);
    } else if ((c.hyd_out & 3) == 3) {
        k_cs = 0;
        stuck = 1;
    } else if (c.hyd_out) k_cs = fminf(1, dt * 5);
    a->elev += (c.pitch - a->elev) * k_cs;
    a->ail += (c.roll - a->ail) * k_cs;
    a->rud += (c.yaw - a->rud) * k_cs;
    if (c.man_rev || c.hyd_out) {
        /* the jet answers the surfaces, not the stick */
        int ground_yaw = a->on_ground;
        float yaw_in = c.yaw;
        c.pitch = a->elev; c.roll = a->ail; c.yaw = a->rud;
        if (ground_yaw && !(c.hyd_out & 1)) c.yaw = yaw_in;   /* the nose wheel still steers */
    }

    /* lift and drag */
    float st_drag, roll_inertia;
    stores_load(a, &st_drag, &roll_inertia);
    float clmax;
    float cl = lift_coef(s, alpha, astall, flapfac, &clmax);
    a->stall = alpha > astall && !a->on_ground && V > 3;
    /* ground effect: close to the ground (lower than the wing is wide) the wing makes less drag
     * and a little more lift, so the jet floats in the flare */
    float ge = 1.0f;
    {
        float span = wing_span(s);
        float hw = (float)agl + s->gear_h * 0.8f;
        if (hw < span) { float r = 16.0f * (hw > 0 ? hw : 0) / span; r *= r; ge = r / (1.0f + r); }
    }
    float swf = s->sweep ? b1b_sweep_frac() : 0;
    if (s->sweep) cl *= 1.0f - 0.10f * swf;   /* wings swept back make less lift and less drag */
    float cd = s->cd0 + st_drag + s->k_ind * ge * cl * cl + s->flap_cd * flapfac
             + 0.6f * sinf(alpha) * sinf(alpha) + 0.3f * sinf(beta) * sinf(beta) + 0.010f * swf;
    if (s->sweep && b1b_bay_open()) cd += 0.012f;   /* the weapon bay doors open: a little more drag */
    if (s->retract) cd += 0.012f * a->gear;
    if (a->stall) cd += 0.08f;
    cd += 0.05f * a->canopy;
    cd += s->spdbrk_cd * a->spd_brake;
    if (mach > s->mach_crit) {
        /* the air starts to bunch up. A thin-winged fighter slips through it far better, and past
         * Mach 1.2 the drag stops climbing so fast */
        float dm = mach - s->mach_crit;
        if (s->thrust_ab > 0) cd += 0.06f * dm / (0.1f + dm) + 0.5f * dm * dm * (dm < 0.3f ? 1.0f : 0.3f / dm);
        else cd += 6.0f * dm * dm;
    }
    if (!a->on_ground) for (int e = 0; e < 2; e++) if (a->eng_state[e] != SYS_RUN) cd += 0.002f;   /* a stopped engine windmills */
    float q = 0.5f * rho * V * V;
    float lift = cl * q * s->wing_area * (1.0f + 0.06f * (1.0f - ge));
    float drag = cd * q * s->wing_area;
    float side = -1.2f * beta * q * s->wing_area * 0.25f;

    /* engines: each gives half the thrust. A high-bypass fan like the TF34 pushes hardest standing
     * still and loses push as the speed builds and as the air thins with height. */
    float thrust = 0, thr_e[2] = {0, 0};
    {
        float dens = rho / 1.225f;
        float lapse = powf(dens, 0.85f) * fmaxf(0.3f, 1.0f - 0.7f * mach + 0.25f * mach * mach);
        /* a low-bypass fighter engine like the F414 keeps its push as the speed builds (the air
         * rams into its intake) */
        if (s->thrust_ab > 0) lapse = powf(dens, 0.8f) * fmaxf(0.6f, 1.0f - 0.2f * mach + 0.35f * mach * mach);
        int ab = ac_ab_lit(a);
        for (int e = 0; e < 2; e++) {
            if (a->eng_state[e] != SYS_RUN) continue;
            float pw = clampf((a->eng_n[e] - ENG_IDLE_N) / (1 - ENG_IDLE_N), 0, 1);
            thr_e[e] = (0.05f + 0.95f * pw) * s->thrust * 0.5f * lapse;
            if (ab && pw > 0.9f) thr_e[e] = s->thrust_ab * 0.5f * lapse * (0.85f + 0.15f * (a->throttle - AB_DETENT) / (1 - AB_DETENT));
            thrust += thr_e[e];
        }
        a->thrust_n = thrust;
        a->fuel -= ac_burn_rate(a) * dt;
        if (!a->ext_feed) {
            /* the drop tanks keep their fuel, but never more than they hold or than the jet has */
            float cap = (float)(ac_tanks(a) * TANK_FUEL_KG);
            if (a->ext_hold > cap) a->ext_hold = cap;
            if (a->ext_hold < a->fuel - PLANES[a->type].fuel_max) a->ext_hold = a->fuel - PLANES[a->type].fuel_max;
            if (a->ext_hold > a->fuel) a->ext_hold = a->fuel;
            if (a->ext_hold < 0) a->ext_hold = 0;
        }
        if (a->fuel <= 0 && (a->engine_on || a->apu_state != SYS_OFF)) {
            a->fuel = 0;
            a->engine_on = 0;
            a->eng_state[0] = a->eng_state[1] = SYS_OFF;
            a->apu_sw = 0;
            a->fuel_out = 1;
            a->ap_on = 0;
        }
        if (a->fuel < 0) a->fuel = 0;
    }
    /* one engine alone pushes the nose away from its side (left engine alone: nose goes right) */
    float asym = (thr_e[0] - thr_e[1]) / s->thrust;
    a->prop_spin += (5 + 45 * a->engine_rpm) * (a->engine_rpm > 0.02f) * dt;

    float m = ac_mass(a);
    float Fw[3] = {0, -m * G_ACC, 0};
    for (int i = 0; i < 3; i++) Fw[i] += F[i] * thrust + R[i] * side;
    if (V > 0.5f) {
        float ld[3];
        v3_cross(ld, va, R);      /* up from the airflow, square to it */
        v3_norm(ld);
        for (int i = 0; i < 3; i++) Fw[i] += -drag * va[i] / V + lift * ld[i];
    }
    a->g_load = lift / (m * G_ACC);
    a->aoa = alpha;
    a->slip = beta;
    a->vs_stall = sqrtf(2 * m * G_ACC / (rho * s->wing_area * clmax));
    a->ias = V * sqrtf(rho / 1.225f);
    a->mach = mach;

    /* buffet: the jet shakes a few degrees before the stall, hard once stalled, when diving too
     * fast, and a little with the speed brakes out */
    {
        float bf = 0;
        if (!a->on_ground && V > 20) {
            bf = clampf((alpha - (astall - STALL_ROUND - 0.01f)) / (STALL_ROUND + 0.01f), 0, 1) * 0.7f;
            if (a->stall) bf = 1;
            if (mach > s->mach_crit) bf = fmaxf(bf, clampf((mach - s->mach_crit) * 8.0f, 0, 1));
            bf = fmaxf(bf, a->spd_brake * 0.25f * clampf(q / 15000.0f, 0, 1));
        }
        a->buffet += (bf - a->buffet) * fminf(1, dt * 6);
    }

    float qref = 0.5f * 1.225f * s->vr * s->vr;
    float auth = clampf(q / qref, 0.08f, 1.0f);

    if (a->on_ground) {
        /* rolling on the wheels: heading, pitch and speed along the ground */
        float hdg = a->heading, pitch = a->pitch - a->susp_p;   /* take off the oleo's dip first */
        float fx = sinf(hdg), fz = cosf(hdg);
        double ga = gnd(a->x + fx * 4, a->z + fz * 4), gb = gnd(a->x - fx * 4, a->z - fz * 4);
        float ground_ang = atanf((float)((ga - gb) / 8.0));
        float spd = a->vel[0] * fx + a->vel[2] * fz;
        float along = Fw[0] * fx + Fw[2] * fz - m * G_ACC * sinf(ground_ang);
        float N = m * G_ACC - (Fw[1] + m * G_ACC);   /* weight not carried by the wings */
        if (N < 0) N = 0;
        Airport ap;
        int on_paved = field_at(a->x, a->z, &ap) && ap.size != AP_STRIP;
        float rain = env_rain(env, a->x, a->z), wet = clampf(rain * 1.5f, 0, 1);
        float sp = fabsf(spd);
        float steer = (c.hyd_out & 1) ? 0 : clampf(c.yaw + c.roll * 0.7f, -1, 1);   /* nose wheel steering needs the left hydraulics */
        /* wheel brakes: holding X builds the pressure up over about a quarter of a second and
         * brakes both main wheels hard. Like a pilot's toe brakes on the rudder pedals, holding L or
         * R as well brakes that side's wheel harder, so the jet pivots that way */
        a->brake_p += ((c.brakes ? 1.0f : 0.0f) - a->brake_p) * fminf(1, dt * (c.brakes ? 8.0f : 12.0f));
        if (c.hyd_out & 1) a->brake_p = fminf(a->brake_p, 0.45f);   /* only the spare tank: weak brakes */
        float bl = a->brake_p, br = a->brake_p;
        if (c.brakes) { bl *= 1 - fmaxf(0, c.yaw) * 0.85f; br *= 1 + fminf(0, c.yaw) * 0.85f; }
        float bmean = (bl + br) * 0.5f, bdiff = bl - br;   /* bdiff > 0: the left wheel is braked harder */
        /* rolling: tyres on concrete or grass, a little more drag as they speed up, and a little
         * extra push needed to get a parked jet moving. Braking: anti-skid brakes grip about half
         * the weight on the wheels on dry concrete, less when fast, wet or on grass */
        float mu_roll = (on_paved ? 0.015f : 0.05f) + sp * 0.0001f;
        if (sp < 0.3f) mu_roll *= 1.8f;
        float mu_brk = on_paved ? (0.52f - 0.12f * clampf(sp / 70.0f, 0, 1)) * (1 - 0.4f * wet) : 0.3f * (1 - 0.3f * wet);
        /* without anti-skid, hard braking at speed locks the wheels: a skidding tyre grips less */
        if (c.no_antiskid && sp > 12 && bmean > 0.6f) mu_brk *= 0.6f - 0.15f * wet;
        float mu = mu_roll + mu_brk * bmean;
        if (a->park_brake) mu = fabsf(spd) < 1 ? 2.0f : fmaxf(mu, mu_brk);
        float spd_new = spd + along / m * dt;
        float fd = mu * N / m * dt;
        if (spd_new > fd) spd_new -= fd;
        else if (spd_new < -fd) spd_new += fd;
        else spd_new = 0;
        if (spd_new < 0 && a->throttle < 0.05f && spd >= 0) spd_new = 0;  /* no rolling back on its own */
        /* turning. The nose wheel steers up to about 50 degrees while taxiing, but at speed only a
         * few degrees before the tyres would slide, and not at all once the nose lifts. The rudder
         * takes over as air flows over the tail. The tall tails turn the nose into a crosswind, and
         * one engine pushing harder than the other swings it too */
        float wb = s->length * 0.33f, track = wing_span(s) * 0.3f;
        int nose_down = pitch < ground_ang + 0.03f;
        float dlim = atanf(0.3f * G_ACC * wb / fmaxf(sp * sp, 1));
        float delta = nose_down ? steer * fminf(0.87f, dlim) : 0;
        float r_t = spd * tanf(delta) / wb;
        if (spd > 0) {
            r_t += c.yaw * 0.05f * auth;   /* the rudder: the tyres hold the jet straight, so only a little on the ground */
            r_t += beta_wind * 0.25f * auth * (nose_down ? 0.5f : 1.0f);
            r_t += asym * s->eng_yaw * (nose_down ? 0.4f : 0.8f);
        }
        r_t -= bdiff * fminf(sp / (track * 0.6f), mu_brk * G_ACC * 0.35f / fmaxf(sp, 1));
        /* the jet has weight to swing round, so it takes a moment to start and stop turning */
        a->rate[2] += (r_t - a->rate[2]) * fminf(1, dt * 4 / sqrtf(m / 16000.0f));
        hdg += a->rate[2] * dt;
        /* lifting the nose for take-off */
        float vr = s->vr;
        float pmax = fminf(0.26f, asinf(clampf(s->gear_h / (s->length * 0.5f), 0, 1)) * 0.85f);
        float prate = (V > 0.65f * vr) ? c.pitch * s->pitch_rate * auth : 0;
        pitch += prate * dt;
        if (c.pitch < 0.05f && V < 0.8f * vr) pitch += (ground_ang - pitch) * fminf(1, dt * 2);
        pitch = clampf(pitch, ground_ang, ground_ang + pmax);
        a->rate[0] = prate;
        a->rate[1] = 0;
        /* the tyres: a turn leaves the jet sliding a little sideways until the tyres pull it round.
         * They grip hard on dry concrete, less when wet, when braking hard or on grass, so too much
         * steering at speed or a strong crosswind on a slippery runway makes it skid */
        float rx = fz, rz = -fx;
        float lat = a->vel[0] * rx + a->vel[2] * rz;
        {
            float vrel = lat - (a->wind_x * rx + a->wind_z * rz);
            float side_area = s->length * s->fus_h * 1.6f;
            lat -= 0.5f * rho * side_area * 0.8f * vrel * fabsf(vrel) / m * dt;   /* the crosswind pushes on the side */
            float slip = fabsf(lat) / fmaxf(sp, 1.5f);
            float mu_lat = (on_paved ? 0.7f : 0.4f) * (1 - 0.35f * wet) * sqrtf(fmaxf(0.15f, 1 - 0.8f * bmean * bmean));
            float grip = mu_lat * fminf(1, slip / 0.1f) * N / m * dt;
            a->skid = clampf((slip - 0.1f) * 5, 0, 1) * clampf(fabsf(lat) - 0.5f, 0, 1);
            if (fabsf(lat) <= grip) lat = 0;
            else lat -= copysignf(grip, lat);
        }
        /* the oleos: the nose dips under braking and rises a touch under power, the jet leans out
         * in a turn, and grass is bumpy */
        float a_long = (spd_new - spd) / fmaxf(dt, 1e-3f);
        float dip = nose_down ? clampf(a_long * 0.006f, -0.045f, 0.015f) : 0;
        float lean = clampf(-spd_new * a->rate[2] * 0.006f, -0.04f, 0.04f);
        if (!on_paved && sp > 1) {
            float ph = (float)(a->x * 0.41 + a->z * 0.57);
            float amp = 0.008f * fminf(sp / 15.0f, 1);
            dip += amp * sinf(ph * 1.3f);
            lean += amp * sinf(ph * 0.9f + 2.0f);
        }
        a->susp_p += (dip - a->susp_p) * fminf(1, dt * 6);
        float bank = a->bank + (lean - a->bank) * fminf(1, dt * 6);
        rot_from_hpb(a->rot, hdg, pitch + a->susp_p, bank);
        a->vel[0] = fx * spd_new + rx * lat;
        a->vel[2] = fz * spd_new + rz * lat;
        a->vel[1] = 0;
        int was_deck = carrier_on_deck(a->x, a->z);
        a->x += a->vel[0] * dt;
        a->z += a->vel[2] * dt;
        double g2 = gnd(a->x, a->z);
        if (was_deck && !carrier_on_deck(a->x, a->z) && g2 < a->y - s->gear_h - 2.0) {
            /* rolled off the end of the carrier's deck: the ground falls away, and the jet flies or falls */
            a->on_ground = 0;
            a->susp_p = 0;
            a->skid = 0;
            a->brake_p = 0;
            a->vel[1] = 0;
            update_angles(a);
            a->vs = 0;
            a->gs = ac_speed(a);
            return;
        }
        a->y = g2 + s->gear_h;
        /* enough lift to fly? */
        if (Fw[1] > 0 && V > vr * 0.9f) {
            a->on_ground = 0;
            a->susp_p = 0;
            a->skid = 0;
            a->brake_p = 0;
            a->vel[1] = Fw[1] / m * dt + 0.3f;
            a->y += 0.05;
        }
        update_angles(a);
        a->vs = a->vel[1];
        a->gs = ac_speed(a);
        Airport ap2;
        int water = world_is_water(a->x, a->z) && !field_at(a->x, a->z, &ap2);
        if (water && g2 <= 0.5) crash(a, "Rolled into the water");
        else {
            double gc = gnd(a->x + fx * 6, a->z + fz * 6);
            float slope = fabsf((float)((gc - g2) / 6.0));
            if (!field_at(a->x, a->z, &ap2) && slope > 0.3f && fabsf(spd_new) > 5) crash(a, "Ran into rough ground");
        }
        return;
    }

    /* ---- flying ---- */
    float cb = cosf(a->bank), sb = sinf(a->bank);
    float gs_h = sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2]);
    float turn = G_ACC * tanf(clampf(a->bank, -1.3f, 1.3f)) / (gs_h > 15 ? gs_h : 15);   /* coordinated turn */
    /* the stick asks for a pitch rate. Slow, the tail can't move the nose fast; fast, the rate is
     * held to what the wing can take without going past +7.33 / -3 G */
    float vg = V > 30 ? V : 30;
    float p_lim = c.pitch >= 0 ? (s->g_limit + 0.4f - U[1]) * G_ACC / vg : (s->g_neg + U[1]) * G_ACC / vg;   /* U[1]: the part of gravity the wing already holds up */
    float p_t = c.pitch * fminf(s->pitch_rate * auth, p_lim) + turn * sb * auth;
    if (a->g_load > s->g_limit) p_t -= (a->g_load - s->g_limit) * 0.3f;
    if (a->g_load < -s->g_neg) p_t += (-s->g_neg - a->g_load) * 0.15f;
    if (a->stall) p_t -= (alpha - astall) * 2.5f + 0.12f;
    /* heavy bombs far out on the wings make the jet slower to roll */
    float roll_rate = (0.4f + 2.2f * s->pitch_rate) / sqrtf(roll_inertia);
    float r_t = c.roll * roll_rate * auth;
    if (fabsf(c.roll) < 0.05f && fabsf(a->bank) < 0.12f && !stuck) r_t -= a->bank * 0.4f;   /* settles level */
    if (a->stall && frand() < dt) a->rate[1] += (frand() - 0.5f) * 0.8f;       /* a wing drops */
    float y_t = c.yaw * 0.35f * s->pitch_rate * auth + turn * cb + beta * 2.5f * auth + asym * s->eng_yaw;
#ifdef WARTHOG_PC
    /* PC: fuller handling for a flight stick with a rudder.
     * - sideslip rolls the jet (the wing's dihedral and sweep): rudder alone banks it, and the
     *   upwind wing lifts in a crosswind
     * - the down-going aileron drags, so rolling swings the nose a little the wrong way, most when
     *   slow and at a high angle of attack (adverse yaw): a touch of rudder keeps the ball centred
     * - stalled, the wing drops towards the slip, and rudder held into a stall starts a spin;
     *   stick forward (less angle of attack) stops it
     * - slow, the controls feel softer and take longer to bite */
    {
        float aoa_k = clampf(alpha / astall, 0, 1);
        r_t -= beta * 3.0f * auth;
        y_t -= a->ail * 0.05f * (0.3f + aoa_k) * (1.2f - 0.6f * auth);
        if (a->stall) {
            r_t -= beta * 6.0f;
            if (fabsf(c.yaw) > 0.3f) {
                r_t += c.yaw * 1.6f;
                y_t += c.yaw * 0.5f;
            }
        }
    }
    float soft = 0.45f + 0.55f * sqrtf(auth);
#else
    float soft = 1.0f;
#endif
    /* a heavier jet answers the stick a little more slowly */
    float heavy = sqrtf(m / 16000.0f);
    float kp = fminf(1, dt * 5 * soft / heavy), kr = fminf(1, dt * 5 * soft / roll_inertia);
    /* the stability switches (SAS) off: the nose answers more slowly and wanders, and the
     * sideways slip isn't damped out, so the tail wags */
    float kpp = kp, kpy = kp;
    if (c.sas_off & 2) {
        kpp = fminf(1, kp * 0.45f);
        if (frand() < dt * 2) a->rate[0] += (frand() - 0.5f) * 0.03f * auth;
    }
    if (c.sas_off & 1) {
        kpy = fminf(1, kp * 0.35f);
        y_t -= beta * 1.5f * auth;
        if (frand() < dt * 3) a->rate[2] += (frand() - 0.5f) * 0.04f * auth;
    }
    a->rate[0] += (p_t - a->rate[0]) * kpp;
    a->rate[1] += (r_t - a->rate[1]) * kr;
    a->rate[2] += (y_t - a->rate[2]) * kpy;
    rotate_body(a->rot, a->rate[0] * dt, a->rate[1] * dt, a->rate[2] * dt);

    for (int i = 0; i < 3; i++) a->vel[i] += Fw[i] / m * dt;
    a->x += a->vel[0] * dt;
    a->y += a->vel[1] * dt;
    a->z += a->vel[2] * dt;
    update_angles(a);
    a->vs = a->vel[1];
    a->gs = ac_speed(a);

    /* hitting things */
    ground = gnd(a->x, a->z);
    Airport ap;
    int at_airport = field_at(a->x, a->z, &ap);
    int water = world_is_water(a->x, a->z) && !at_airport;
    float span = wing_span(s) * 0.5f;
    float wy = s->high_wing ? s->fus_h * 0.5f : -s->fus_h * 0.35f;
    float pts[3][3] = {{0, -s->fus_h * 0.3f, s->length * 0.5f}, {span, wy, 0}, {-span, wy, 0}};
    for (int k = 0; k < 3; k++) {
        double px, py, pz;
        ac_to_world(a, pts[k][0], pts[k][1], pts[k][2], &px, &py, &pz);
        double gk = gnd(px, pz);
        if (py < gk - 0.3) {
            int wet = world_is_water(px, pz) && !field_at(px, pz, &ap);
            if (k == 0) crash(a, wet ? "Flew into the sea" : "Flew into the terrain");
            else crash(a, wet ? "A wingtip hit the water" : "A wingtip hit the ground");
            return;
        }
    }
    float gh = a->gear > 0.5f ? s->gear_h : s->fus_h * 0.5f;
    if (a->y - gh <= ground) {
        float vs = a->vel[1];
        float fx = sinf(a->heading), fz = cosf(a->heading);
        double ga = gnd(a->x + fx * 6, a->z + fz * 6), gb = gnd(a->x - fx * 6, a->z - fz * 6);
        float ground_ang = atanf((float)((ga - gb) / 12.0));
        double gr = gnd(a->x + fz * 6, a->z - fx * 6), gl = gnd(a->x - fz * 6, a->z + fx * 6);
        float slope = sqrtf(ground_ang * ground_ang + (float)((gr - gl) / 12.0) * (float)((gr - gl) / 12.0));
        float spd = a->vel[0] * fx + a->vel[2] * fz;
        a->y = ground + gh;
        if (water) { crash(a, "Ditched in the water"); return; }
        if (vs < -s->crash_vs) { crash(a, "Landed far too hard"); return; }
        if (a->pitch - ground_ang < -0.1f) { crash(a, "The nose hit the ground first"); return; }
        if (fabsf(a->bank) > 0.3f) { crash(a, "A wingtip hit the ground"); return; }
        if (slope > 0.14f && !at_airport) { crash(a, "Hit the side of a hill"); return; }
        if (s->retract && a->gear < 0.5f && spd > 8) {
            /* gear up: it comes down on its belly. Gently enough and it slides to a stop (the
             * A-10's wheels stick out a little even when they're up, just for this) */
            if (spd > s->vr * 1.8f) { crash(a, "Belly landing far too fast"); return; }
            a->crashed = CRASH_SLIDE;
            snprintf(a->crash_reason, sizeof a->crash_reason, "Belly landing");
            a->on_ground = 1;
            a->ap_on = 0;
            a->vel[1] = 0;
            memset(a->rate, 0, sizeof a->rate);
            a->rate[2] = (a->slip > 0 ? 1.0f : -1.0f) * (0.05f + 0.25f * fabsf(a->bank));
            a->throttle = 0;
            a->engine_on = 0;
            a->eng_state[0] = a->eng_state[1] = SYS_OFF;
            a->apu_sw = 0;
            return;
        }
        if (!at_airport && s->runway_need > 900 && spd > 15) { crash(a, "Big planes need a runway"); return; }
        if (spd > s->vr * 1.8f) { crash(a, "Touched down far too fast"); return; }
        a->on_ground = 1;
        a->touchdown = 1;
        a->touchdown_vs = vs;
        a->ap_on = 0;
        /* any sideways drift left from a crab into a crosswind goes onto the tyres, which scrub it off */
        float lat = clampf(a->vel[0] * fz - a->vel[2] * fx, -6, 6);
        a->vel[0] = fx * spd + fz * lat;
        a->vel[2] = fz * spd - fx * lat;
        a->susp_p = 0;
        a->vel[1] = 0;
        memset(a->rate, 0, sizeof a->rate);
    }
}
