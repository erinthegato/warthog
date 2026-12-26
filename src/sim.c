/* sim.c - a simple but honest 3D flight model.
 * Lift and drag depend on speed, air density and the wing's angle to the air, so planes stall
 * when slow, climb with power and glide without it. Turning is done by banking: the tilted lift
 * pulls the plane round. To keep it friendly on a gamepad the plane holds its pitch and bank when
 * the stick is let go, and the tail keeps the nose pointed into the wind. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "sim.h"
#include "a10_data.h"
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
    return s > STORE_NONE && s < NUM_STORES ? A10_STORES[s].name : "";
}

const char *store_full_name(int s)
{
    if (s == STORE_FUEL) return "600-gallon fuel tank";
    return s >= STORE_NONE && s < NUM_STORES ? A10_STORES[s].full_name : "Empty";
}

int store_mass(int s)
{
    if (s == STORE_FUEL) return 200;
    return s > STORE_NONE && s < NUM_STORES ? A10_STORES[s].mass_kg : 0;
}

int ac_tanks(const Aircraft *a)
{
    int n = 0;
    if (a->type != PLANE_A10) return 0;
    for (int i = 0; i < AC_STATIONS; i++) n += a->stores[i] == STORE_FUEL;
    return n;
}

float ac_fuel_max(const Aircraft *a)
{
    return PLANES[a->type].fuel_max + ac_tanks(a) * TANK_FUEL_KG;
}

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
    memcpy(a->stores, A10_DEFAULT_LOADOUT, sizeof a->stores);
    ac_place(a, x, z, hdg);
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
    if (a->apu_sw && a->fuel > 0) {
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
        int fuel_ok = a->fuel > 0;
        switch (a->eng_state[e]) {
        case SYS_STARTING:
            a->eng_start_t[e] += dt;
            if (*n < 0.24f && !start_air(a, e)) {
                a->eng_state[e] = SYS_OFF;
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine start stopped: no air from the APU", SIDE[e]);
                break;
            }
            if (*n < 0.22f) *n = fminf(0.22f, *n + dt * 0.045f);       /* the starter turns it */
            if (*n >= 0.2f && !a->thr_cut[e] && a->pump[e] && fuel_ok) {
                *n += dt * 0.085f;                                       /* fuel lit: it spins up by itself */
                if (*n >= ENG_IDLE_N) {
                    *n = ENG_IDLE_N;
                    a->eng_state[e] = SYS_RUN;
                    snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine running", SIDE[e]);
                }
            } else if (a->eng_start_t[e] > 40) {
                a->eng_state[e] = SYS_OFF;
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s start failed: %s", SIDE[e],
                         a->thr_cut[e] ? "throttle was at OFF" : !a->pump[e] ? "fuel pump was off" : "no fuel");
            } else if (*n >= 0.2f && a->eng_start_t[e] > 6 && a->eng_start_t[e] - dt <= 6) {
                snprintf(a->eng_msg, sizeof a->eng_msg, "%s engine needs %s", SIDE[e],
                         a->thr_cut[e] ? "its throttle at IDLE" : !a->pump[e] ? "its fuel pump on" : "fuel");
            }
            break;
        case SYS_RUN:
            if (a->thr_cut[e] || !fuel_ok) { a->eng_state[e] = SYS_OFF; break; }
            {
                float t = ENG_IDLE_N + (1 - ENG_IDLE_N) * a->throttle;
                *n += (t - *n) * fminf(1, dt * 0.55f);                 /* jets spool up slowly */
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
    float sigma = expf(-s->cruise_alt / 8500.0f);
    float ias = s->cruise_spd * sqrtf(sigma);
    float m = s->mass_empty + s->fuel_max * 0.6f + s->payload_max * 0.5f;
    float clmax = s->cl0 + s->cla * s->alpha_stall;
    float vstall = sqrtf(2.0f * m * 9.81f / (1.225f * s->wing_area * clmax));
    if (ias < vstall * 1.45f) ias = vstall * 1.45f;
    return roundf(ias / 2.572f) * 2.572f;
}

float ac_speed(const Aircraft *a) { return sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2]); }

int ac_stopped(const Aircraft *a) { return a->on_ground && ac_speed(a) < 0.5f; }

void ac_ap_engage(Aircraft *a, int on)
{
    if (on && (a->on_ground || a->crashed)) return;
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
    float r = s->fuel_burn * (0.12f + 0.88f * a->throttle) * running * 0.5f;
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
    if (a->crashed) return;
    a->crashed = 1;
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
    alpha_need = clampf(alpha_need, -0.1f, s->alpha_stall - 0.05f);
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

void ac_step(Aircraft *a, float dt, const Controls *cin, const Env *env)
{
    const PlaneSpec *s = &PLANES[a->type];
    Controls c = *cin;
    a->touchdown = 0;
    if (a->crashed) return;
    float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;

    float rho = air_density(a->y);
    double ground = gnd(a->x, a->z);
    double agl = a->y - s->gear_h - ground;
    a->agl = (float)agl;

    /* the air the plane flies through */
    float wx = 0, wz = 0;
    env_wind(env, a->x, a->z, a->y, agl, &wx, &wz);
    if (agl < 30) { float k = agl < 0 ? 0 : (float)agl / 30.0f; wx *= 0.4f + 0.6f * k; wz *= 0.4f + 0.6f * k; }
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
    if (a->on_ground) beta = 0;

    if (a->ap_on) autopilot(a, dt, &c, rho, V);
    engine_systems(a, dt);

    /* easy flying: ease the stick off before the wing stalls */
    if (a->assist && !a->on_ground && V > 20) {
        float ff = a->flaps / (float)FLAP_STEPS;
        float margin = s->alpha_stall - 0.02f * ff - 0.035f - alpha;
        if (margin < 0.07f && c.pitch > 0) c.pitch *= clampf(margin / 0.07f, 0, 1);
        if (margin < 0) c.pitch = fminf(c.pitch, margin * 6.0f);
    }

    /* canopy: takes about four seconds to open or shut */
    {
        float ct = a->canopy_open ? 1.0f : 0.0f;
        if (a->canopy < ct) a->canopy = fminf(ct, a->canopy + dt * 0.25f);
        if (a->canopy > ct) a->canopy = fmaxf(ct, a->canopy - dt * 0.25f);
    }

    /* gear */
    float gt = a->gear_down ? 1.0f : 0.0f;
    if (!s->retract) gt = 1, a->gear_down = 1;
    if (a->gear < gt) a->gear = fminf(gt, a->gear + dt * 0.25f);
    if (a->gear > gt) a->gear = fmaxf(gt, a->gear - dt * 0.25f);

    /* control surfaces follow the stick (they show in the model and the cockpit) */
    float k_cs = fminf(1, dt * 8);
    a->elev += (c.pitch - a->elev) * k_cs;
    a->ail += (c.roll - a->ail) * k_cs;
    a->rud += (c.yaw - a->rud) * k_cs;

    /* lift and drag */
    float flapfac = a->flaps / (float)FLAP_STEPS;
    float astall = s->alpha_stall - 0.02f * flapfac;
    float clmax = s->cl0 + s->cla * astall + s->flap_cl * flapfac;
    float cl = s->cl0 + s->cla * alpha + s->flap_cl * flapfac;
    a->stall = 0;
    if (alpha > astall) {
        cl = clmax * fmaxf(0.45f, 1.0f - (alpha - astall) * 2.2f);
        a->stall = !a->on_ground && V > 3;
    } else if (cl < -clmax * 0.7f) {
        cl = -clmax * 0.7f;
    }
    float cd = s->cd0 + s->k_ind * cl * cl + s->flap_cd * flapfac + 0.6f * sinf(alpha) * sinf(alpha) + 0.3f * sinf(beta) * sinf(beta);
    if (s->retract && a->gear > 0.5f) cd += 0.012f;
    if (a->stall) cd += 0.08f;
    cd += 0.05f * a->canopy;
    float q = 0.5f * rho * V * V;
    float lift = cl * q * s->wing_area;
    float drag = cd * q * s->wing_area;
    float side = -1.2f * beta * q * s->wing_area * 0.25f;

    /* engines: each gives half the thrust */
    float thrust = 0;
    {
        float dens = rho / 1.225f;
        float vf = V / 300.0f;
        for (int e = 0; e < 2; e++) {
            if (a->eng_state[e] != SYS_RUN) continue;
            float pw = clampf((a->eng_n[e] - ENG_IDLE_N) / (1 - ENG_IDLE_N), 0, 1);
            thrust += (0.04f + 0.96f * pw) * s->thrust * 0.5f * powf(dens, 0.75f) * (1.0f - 0.3f * (vf > 1 ? 1 : vf));
        }
        a->fuel -= ac_burn_rate(a) * dt;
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
    a->mach = V / (340.0f - (float)fmin(a->y, 11000) * 0.004f);

    float qref = 0.5f * 1.225f * s->vr * s->vr;
    float auth = clampf(q / qref, 0.08f, 1.0f);

    if (a->on_ground) {
        /* rolling on the wheels: heading, pitch and speed along the ground */
        float hdg = a->heading, pitch = a->pitch;
        float fx = sinf(hdg), fz = cosf(hdg);
        double ga = gnd(a->x + fx * 4, a->z + fz * 4), gb = gnd(a->x - fx * 4, a->z - fz * 4);
        float ground_ang = atanf((float)((ga - gb) / 8.0));
        float spd = a->vel[0] * fx + a->vel[2] * fz;
        float along = Fw[0] * fx + Fw[2] * fz - m * G_ACC * sinf(ground_ang);
        float N = m * G_ACC - (Fw[1] + m * G_ACC);   /* weight not carried by the wings */
        if (N < 0) N = 0;
        Airport ap;
        int on_paved = airport_at(a->x, a->z, &ap) && ap.size != AP_STRIP;
        float mu = on_paved ? 0.018f : 0.05f;
        if (c.brakes || a->park_brake) mu = a->park_brake && fabsf(spd) < 1 ? 2.0f : 0.45f;
        float spd_new = spd + along / m * dt;
        float fd = mu * N / m * dt;
        if (spd_new > fd) spd_new -= fd;
        else if (spd_new < -fd) spd_new += fd;
        else spd_new = 0;
        if (spd_new < 0 && a->throttle < 0.05f && spd >= 0) spd_new = 0;  /* no rolling back on its own */
        /* steering: the nose wheel when slow, the rudder when fast */
        float steer = clampf(c.yaw + c.roll * 0.7f, -1, 1);
        float rmin = 7 + s->length * 0.35f;
        float hrate = steer * fminf(fabsf(spd) / rmin, 0.5f) * (spd < 0 ? -1 : 1);
        hdg += hrate * dt;
        a->rate[2] = hrate;
        /* lifting the nose for take-off */
        float vr = s->vr;
        float pmax = fminf(0.26f, asinf(clampf(s->gear_h / (s->length * 0.5f), 0, 1)) * 0.85f);
        float prate = (V > 0.65f * vr) ? c.pitch * s->pitch_rate * auth : 0;
        pitch += prate * dt;
        if (c.pitch < 0.05f && V < 0.8f * vr) pitch += (ground_ang - pitch) * fminf(1, dt * 2);
        pitch = clampf(pitch, ground_ang, ground_ang + pmax);
        a->rate[0] = prate;
        a->rate[1] = 0;
        float bank = a->bank * (1 - fminf(1, dt * 4));
        rot_from_hpb(a->rot, hdg, pitch, bank);
        a->vel[0] = fx * spd_new;
        a->vel[2] = fz * spd_new;
        a->vel[1] = 0;
        a->x += a->vel[0] * dt;
        a->z += a->vel[2] * dt;
        double g2 = gnd(a->x, a->z);
        a->y = g2 + s->gear_h;
        /* enough lift to fly? */
        if (Fw[1] > 0 && V > vr * 0.9f) {
            a->on_ground = 0;
            a->vel[1] = Fw[1] / m * dt + 0.3f;
            a->y += 0.05;
        }
        update_angles(a);
        a->vs = a->vel[1];
        a->gs = ac_speed(a);
        Airport ap2;
        int water = world_is_water(a->x, a->z) && !airport_at(a->x, a->z, &ap2);
        if (water && g2 <= 0.5) crash(a, "Rolled into the water");
        else {
            double gc = gnd(a->x + fx * 6, a->z + fz * 6);
            float slope = fabsf((float)((gc - g2) / 6.0));
            if (!airport_at(a->x, a->z, &ap2) && slope > 0.3f && fabsf(spd_new) > 5) crash(a, "Ran into rough ground");
        }
        return;
    }

    /* ---- flying ---- */
    float cb = cosf(a->bank), sb = sinf(a->bank);
    float gs_h = sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2]);
    float turn = G_ACC * tanf(clampf(a->bank, -1.3f, 1.3f)) / (gs_h > 15 ? gs_h : 15);   /* coordinated turn */
    float p_t = c.pitch * s->pitch_rate * auth + turn * sb * auth;
    if (a->stall) p_t -= (alpha - astall) * 2.5f + 0.12f;
    float roll_rate = 0.4f + 2.2f * s->pitch_rate;
    float r_t = c.roll * roll_rate * auth;
    if (fabsf(c.roll) < 0.05f && fabsf(a->bank) < 0.12f) r_t -= a->bank * 0.4f;   /* settles level */
    if (a->stall && frand() < dt) a->rate[1] += (frand() - 0.5f) * 0.8f;       /* a wing drops */
    float y_t = c.yaw * 0.35f * s->pitch_rate * auth + turn * cb + beta * 2.5f * auth;
    float kr = fminf(1, dt * 5);
    a->rate[0] += (p_t - a->rate[0]) * kr;
    a->rate[1] += (r_t - a->rate[1]) * kr;
    a->rate[2] += (y_t - a->rate[2]) * kr;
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
    int at_airport = airport_at(a->x, a->z, &ap);
    int water = world_is_water(a->x, a->z) && !at_airport;
    float span = wing_span(s) * 0.5f;
    float wy = s->high_wing ? s->fus_h * 0.5f : -s->fus_h * 0.35f;
    float pts[3][3] = {{0, -s->fus_h * 0.3f, s->length * 0.5f}, {span, wy, 0}, {-span, wy, 0}};
    for (int k = 0; k < 3; k++) {
        double px, py, pz;
        ac_to_world(a, pts[k][0], pts[k][1], pts[k][2], &px, &py, &pz);
        double gk = gnd(px, pz);
        if (py < gk - 0.3) {
            int wet = world_is_water(px, pz) && !airport_at(px, pz, &ap);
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
        if (s->retract && a->gear < 0.5f && spd > 8) { crash(a, "Belly landing - the gear was up"); return; }
        if (a->pitch - ground_ang < -0.1f) { crash(a, "The nose hit the ground first"); return; }
        if (fabsf(a->bank) > 0.3f) { crash(a, "A wingtip hit the ground"); return; }
        if (slope > 0.14f && !at_airport) { crash(a, "Hit the side of a hill"); return; }
        if (!at_airport && s->runway_need > 900 && spd > 15) { crash(a, "Big planes need a runway"); return; }
        if (spd > s->vr * 1.8f) { crash(a, "Touched down far too fast"); return; }
        a->on_ground = 1;
        a->touchdown = 1;
        a->touchdown_vs = vs;
        a->ap_on = 0;
        /* the wheels roll along the nose's direction; sideways drift is scrubbed off */
        a->vel[0] = fx * spd;
        a->vel[2] = fz * spd;
        a->vel[1] = 0;
        memset(a->rate, 0, sizeof a->rate);
    }
}
