/* heli.c - flying the AH-64D Apache.
 *
 * The main rotor makes lift straight up through the top of the helicopter. The collective sets how
 * hard it pushes; tilting the helicopter with the cyclic tilts that push, which is how it moves
 * forward, back and sideways. The rotor turns at a steady 100% (the engines' governor holds it
 * there); asking for more lift than the two T700 engines can give drags the rotor speed down.
 *
 * What the numbers rest on (AH-64D, round figures):
 *   rotor 14.6 m across (7.3 m blades), 289 rpm; two T700-GE-701C engines, 1,409 kW each
 *   typical mission weight about 6,700 kg; hover needs about 65% torque out of ground effect
 *   cruise about 140 knots (72 m/s), never-exceed about 197 knots (101 m/s)
 * The model is simple on purpose (it has to run at 60 frames a second on the Vita):
 *   - lift = full lift x collective x (rotor speed squared) x air density, plus
 *     ground effect (more lift low over the ground), translational lift (more once moving),
 *     and less as the helicopter climbs into its own downwash
 *   - power = lifting power (falls as speed builds) + blade drag + body drag, so the helicopter
 *     needs most power hovering high and flying flat out, and least at about 60 knots
 *   - coming straight down into its own downwash (vortex ring state) it loses lift and shakes
 *   - too fast, the retreating blades stall and it shakes and pitches up
 * Easy flying (Aircraft.assist) flies it for you a good deal: see heli.h. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "heli.h"
#include "world.h"
#include "scene.h"
#include "r3d.h"

/* from sim.c */
void sim_rotate_body(float *rot, float dpitch, float droll, float dyaw);
void sim_update_angles(Aircraft *a);
int sim_field_at(double x, double z, Airport *ap);

#define G_ACC 9.81f
#define PI_F 3.14159265f

#define ROTOR_R 7.3f
#define T_MAX 140000.0f        /* rotor lift at full collective, 100% rotor speed, sea level (N) */
#define P_ENG 1409000.0f       /* one engine's power (W) */
#define P_EMER 1.12f           /* the engines can give a little past 100% torque (it shows red) */
#define ROTOR_E 4.9e6f         /* twice the rotor's spinning energy at 100% (J): how fast it slows */
#define HUB_UP 3.9f            /* the rotor above the wheels (m) */
#define SIT_PITCH 0.061f       /* on its wheels the Apache sits 3.5 degrees nose-up (short tail wheel) */
#define F_FRONT 5.0f           /* flat-plate drag areas (m^2): front, side, top */
#define F_SIDE 12.0f
#define F_TOP 10.0f

static struct {
    float nr;          /* rotor speed, 1 = 100% */
    float coll;        /* collective pitch now, 0..1 */
    float torque;      /* both engines' torque, 1 = 100% */
    float pfrac;       /* the share of full power given now */
    int warn;
    int hovering;
    float alt_hold;    /* easy flying: the height held when the collective is in the middle */
    int alt_on;
    float coll_i;      /* the height hold's slow correction */
    float hdg_hold;
    int hdg_on;
    float pitch_hold;  /* easy flying, stick let go at speed: the pitch held */
    int pitch_on;
    float vrs;         /* 0..1 how deep into its own downwash */
    float shake;
} H;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float wrap_pi(float a)
{
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}
static float smooth01(float x) { x = clampf(x, 0, 1); return x * x * (3 - 2 * x); }

void heli_reset(const Aircraft *a)
{
    memset(&H, 0, sizeof H);
    int run = a && (a->eng_state[0] == 2 || a->eng_state[1] == 2);   /* SYS_RUN */
    H.nr = run ? 1.0f : 0.0f;
    H.coll = 0.1f;
    if (a) { H.hdg_hold = a->heading; H.alt_hold = (float)a->y; }
}

float heli_nr(void) { return H.nr; }
float heli_torque(void) { return H.torque; }
float heli_coll(void) { return H.coll; }
float heli_power_frac(void) { return H.pfrac; }
int heli_warn(void) { return H.warn; }
int heli_hovering(void) { return H.hovering; }

/* the power the engines can give now (W): each running engine, by how far it has spun up */
static float power_avail(const Aircraft *a, float rho)
{
    float p = 0;
    for (int e = 0; e < 2; e++) {
        if (a->eng_state[e] != 2) continue;
        float pw = clampf((a->eng_n[e] - 0.2f) / 0.8f, 0, 1);
        p += P_ENG * pw;
    }
    return p * powf(rho / 1.225f, 0.85f) * P_EMER;
}

/* lift for a given collective: everything but the collective itself (N per unit of collective) */
static float lift_gain(float rho, float etl, float ige, float w_axial)
{
    float climb = clampf(1.0f - 0.02f * w_axial, 0.5f, 1.3f);
    return T_MAX * H.nr * H.nr * (rho / 1.225f) * etl * ige * climb * (1.0f - 0.3f * H.vrs);
}

static float coll_lift(float coll) { return 0.1f + 0.9f * coll; }

/* the power the rotor needs for this lift at this speed (W) */
static float power_need(float T, float rho, float vh, float w_axial, float V)
{
    float A = PI_F * ROTOR_R * ROTOR_R;
    float vi0 = sqrtf(fmaxf(T, 0) / (2 * rho * A));
    float vi;
    if (w_axial >= 0) vi = -w_axial * 0.5f + sqrtf(w_axial * w_axial * 0.25f + vi0 * vi0);   /* climbing */
    else vi = vi0;
    vi = vi * vi0 / sqrtf(vh * vh + vi0 * vi0 + 1e-3f);   /* moving along: the rotor meets fresh air */
    float mu = vh / 221.0f;                    /* forward speed over the blade tip speed */
    float p_ind = fmaxf(T, 0) * vi / 0.65f;
    float p_climb = fmaxf(T, 0) * w_axial;     /* negative coming down: the air turns the rotor */
    float p_prof = 250000.0f * (1 + 4.65f * mu * mu) * H.nr * H.nr * H.nr;
    float p_body = 0.5f * rho * F_FRONT * V * V * V;
    return (p_ind + p_climb + p_prof + p_body) * 1.08f;   /* + the tail rotor */
}

static void crash_h(Aircraft *a, const char *why) { ac_shot_down(a, why); }

static void burn_fuel(Aircraft *a, float dt)
{
    a->fuel -= ac_burn_rate(a) * dt;
    if (a->fuel <= 0 && (a->engine_on || a->apu_state != 0)) {
        a->fuel = 0;
        a->engine_on = 0;
        a->eng_state[0] = a->eng_state[1] = 0;
        a->apu_sw = 0;
        a->fuel_out = 1;
    }
    if (a->fuel < 0) a->fuel = 0;
}

void heli_step(Aircraft *a, float dt, const Controls *c, const Env *env, float rho, float wx, float wz)
{
    const PlaneSpec *s = &PLANES[a->type];
    float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;
    float m = ac_mass(a);
    float W = m * G_ACC;
    double ground = scene_ground(a->x, a->z);
    float agl = (float)(a->y - s->gear_h - ground);
    a->agl = agl;
    a->ap_on = 0;
    (void)env;

    /* the air */
    float va[3] = {a->vel[0] - wx - a->gust[0], a->vel[1] - a->gust[1], a->vel[2] - wz - a->gust[2]};
    float V = sqrtf(va[0] * va[0] + va[1] * va[1] + va[2] * va[2]);
    float vh = sqrtf(va[0] * va[0] + va[2] * va[2]);
    float u = v3_dot(va, F), v = v3_dot(va, R), w_axial = v3_dot(va, U);   /* w_axial > 0: climbing through the rotor */
    float gs = ac_speed(a);

    /* ground effect: low over the ground (rotor less than a rotor's width up) the air cushions it,
     * less once moving */
    float hr = fmaxf(agl, 0) + HUB_UP;
    float ige = 1.0f;
    {
        float r = ROTOR_R / (4 * hr);
        ige = fminf(1.25f, 1.0f / fmaxf(0.2f, 1 - r * r));
        ige = 1 + (ige - 1) * (1 - smooth01(vh / 12.0f));
    }
    /* translational lift: from about 8 knots the rotor bites into clean air */
    float etl = 1.0f + 0.15f * smooth01((vh - 4) / 10.0f);
    /* vortex ring state: coming down nearly straight into its own downwash with power on */
    {
        float want = 0;
        if (-w_axial > 5 && vh < 10 && H.coll > 0.3f && !a->on_ground) want = clampf((-w_axial - 5) / 3.0f, 0, 1) * (1 - vh / 10.0f);
        H.vrs += (want - H.vrs) * fminf(1, dt * 1.5f);
    }

    float gain = lift_gain(rho, etl, ige, w_axial);
    float pav = power_avail(a, rho);

    /* ---- the collective ---- */
    float lever = clampf(a->throttle, 0, 1);
    float hover_coll = ((W / fmaxf(cosf(a->pitch) * cosf(a->bank), 0.5f)) / fmaxf(gain, 1) - 0.1f) / 0.9f;
    H.warn = 0;
    if (a->assist) {
        /* the lever asks for a climb (up) or a descent (down); in the middle it holds the height */
        float d = lever - 0.5f;
        float vs_t = 0;
        if (fabsf(d) < 0.06f) {
            if (!H.alt_on) { H.alt_on = 1; H.alt_hold = (float)a->y; }
            vs_t = clampf((H.alt_hold - (float)a->y) * 0.5f, -3, 3);
            H.warn |= HW_ALT_HOLD;
        } else {
            H.alt_on = 0;
            float k = (fabsf(d) - 0.06f) / 0.44f;
            vs_t = d > 0 ? k * 10.0f : -k * 8.0f;
        }
        /* slow, don't come down so fast that it sinks into its own downwash */
        if (vh < 10 && vs_t < -4) vs_t = -4;
        /* near the ground: settle gently onto the wheels */
        if (agl < 20 && vs_t < 0) vs_t = fmaxf(vs_t, -0.5f - agl * 0.25f);
        float want;
        if (a->on_ground && vs_t <= 0.5f) {
            want = 0.0f;                         /* on the wheels, lever not up: flat pitch */
            H.coll_i = 0;
            H.alt_hold = (float)a->y;
        } else {
            H.coll_i = clampf(H.coll_i + (vs_t - a->vs) * dt * 0.06f, -0.15f, 0.15f);
            want = hover_coll + (vs_t - a->vs) * 0.3f + H.coll_i;
        }
        /* keep inside the torque the engines can give */
        float hi = 1.0f, lo = 0.0f;
        for (int it = 0; it < 6; it++) {
            float mid = (hi + lo) * 0.5f;
            float P = power_need(gain * coll_lift(mid), rho, vh, w_axial, V);
            if (P > fminf(pav / P_EMER, pav) * 0.98f) hi = mid; else lo = mid;
        }
        float lim = lo * smooth01((H.nr - 0.85f) / 0.1f);
        want = clampf(want, 0, fmaxf(lim, 0.0f));
        H.coll += (want - H.coll) * fminf(1, dt * 4);
    } else {
        H.alt_on = 0;
        H.coll += (lever - H.coll) * fminf(1, dt * 6);
    }
    H.coll = clampf(H.coll, 0, 1);

    /* ---- the rotor and the engines ---- */
    float T = gain * coll_lift(H.coll);
    if (H.nr < 0.02f) T = 0;
    float P = power_need(T, rho, vh, w_axial, V);
    if (H.nr < 0.05f) P = 0;
    {
        /* the governor holds 100% while there's power to spare; run-up from a start takes about
         * 17 seconds. Short of power, the rotor slows */
        float spin_t = 0;
        for (int e = 0; e < 2; e++) if (a->eng_state[e] == 2) spin_t = fmaxf(spin_t, clampf((a->eng_n[e] - 0.2f) / 0.8f, 0, 1));
        float surplus = pav - P;
        if (H.nr < spin_t && surplus > 0) H.nr = fminf(spin_t, H.nr + fminf(0.06f, surplus / (ROTOR_E * fmaxf(H.nr, 0.2f))) * dt);
        else if (surplus < 0 || pav <= 0) {
            /* engines can't keep up (or are off): the rotor's own spin pays the difference */
            float give = pav > 0 ? pav : 0;
            float need = P > 0 ? P : 0;
            float d = (give - need) / (ROTOR_E * fmaxf(H.nr, 0.15f));
            /* coming down, the air flowing up through the rotor drives it (autorotation) */
            if (w_axial < -2 && !a->on_ground) d += clampf((-w_axial - 2) * 0.012f, 0, 0.08f) * (1.0f - H.coll * 0.9f);
            H.nr += d * dt;
            if (pav <= 0 && a->on_ground) H.nr -= dt * 0.02f;   /* the rotor brake winds it down */
        }
        if (H.nr > 1.0f && pav > 0) H.nr += (1.0f - H.nr) * fminf(1, dt * 0.5f);
        H.nr = clampf(H.nr, 0, 1.12f);
    }
    float Pd = fminf(fmaxf(P, 0), pav);
    H.torque = Pd / (2 * P_ENG * fmaxf(H.nr, 0.3f));
    if (H.nr < 0.05f) H.torque = 0;
    H.pfrac = clampf(Pd / (2 * P_ENG), 0, 1.2f);
    if (H.nr < 0.94f && H.nr > 0.05f && !(a->on_ground && pav <= 0)) H.warn |= HW_LOW_RPM;
    if (H.nr > 1.06f) H.warn |= HW_HIGH_RPM;
    if (H.torque > 1.0f) H.warn |= HW_TORQUE;
    if (H.vrs > 0.3f) H.warn |= HW_VRS;
    if (V > 92 && !a->on_ground) H.warn |= HW_RBS;
    a->prop_spin += 30.3f * H.nr * dt;
    a->thrust_n = T;
    burn_fuel(a, dt);

    /* gear (fixed) and the pilot's door */
    a->gear = 1;
    a->gear_down = 1;
    a->stall = 0;
    a->aoa = 0;
    a->slip = V > 3 ? atan2f(v, fmaxf(fabsf(u), 1)) : 0;
    a->ias = V * sqrtf(rho / 1.225f);
    a->mach = V / 340.0f;
    a->vs_stall = 0;
    a->g_load = T * U[1] / W + 0.0f;
    a->elev += (c->pitch - a->elev) * fminf(1, dt * 8);
    a->ail += (c->roll - a->ail) * fminf(1, dt * 8);
    a->rud += (c->yaw - a->rud) * fminf(1, dt * 8);
    /* shaking: translational lift coming in, vortex ring, retreating blade stall, the rotor too slow */
    {
        float bf = 0;
        if (!a->on_ground && vh > 4 && vh < 9) bf = 0.12f;
        bf = fmaxf(bf, H.vrs * 0.8f);
        if (V > 92) bf = fmaxf(bf, clampf((V - 92) / 10.0f, 0, 1));
        if (H.nr < 0.9f && H.nr > 0.3f) bf = fmaxf(bf, (0.9f - H.nr) * 3);
        a->buffet += (bf - a->buffet) * fminf(1, dt * 5);
    }

    if (a->on_ground) {
        /* ---- on the wheels ---- */
        float hdg = a->heading;
        float fx = sinf(hdg), fz = cosf(hdg), rx = fz, rz = -fx;
        float lift_up = T * cosf(SIT_PITCH);
        if (lift_up > W * 1.01f && T > 0) {
            /* light on the wheels: off it goes */
            a->on_ground = 0;
            a->vel[1] = 0.3f;
            a->y += 0.05;
            H.hdg_hold = a->heading;
            H.pitch_on = 0;
        } else {
            float N = fmaxf(0, W - lift_up);
            Airport ap;
            int paved = sim_field_at(a->x, a->z, &ap) && ap.size != AP_STRIP;
            float spd = a->vel[0] * fx + a->vel[2] * fz;
            float lat = a->vel[0] * rx + a->vel[2] * rz;
            /* tilting the cyclic tilts the rotor's push: it taxis on its wheels */
            float push_f = T * clampf(-c->pitch, -1, 1) * 0.12f;
            float push_r = T * clampf(c->roll, -1, 1) * 0.06f;
            float mu = (paved ? 0.03f : 0.08f) + (c->brakes || a->park_brake ? 0.5f : 0);
            float fric = mu * N / m * dt;
            spd += push_f / m * dt;
            if (spd > fric) spd -= fric; else if (spd < -fric) spd += fric; else spd = 0;
            lat += push_r / m * dt;
            float gl = (paved ? 0.7f : 0.5f) * N / m * dt;
            if (fabsf(lat) <= gl) lat = 0; else lat -= copysignf(gl, lat);
            /* the pedals turn it (the tail rotor, once the rotor turns); the brakes hold it */
            float r_t = c->yaw * 0.5f * H.nr;
            if (a->park_brake) r_t *= 0.2f;
            a->rate[2] += (r_t - a->rate[2]) * fminf(1, dt * 3);
            hdg += a->rate[2] * dt;
            a->rate[0] = a->rate[1] = 0;
            double ga = scene_ground(a->x + fx * 4, a->z + fz * 4), gb = scene_ground(a->x - fx * 4, a->z - fz * 4);
            float ground_ang = atanf((float)((ga - gb) / 8.0));
            double gr = scene_ground(a->x + rx * 3, a->z + rz * 3), gl2 = scene_ground(a->x - rx * 3, a->z - rz * 3);
            float side_ang = atanf((float)((gr - gl2) / 6.0));
            rot_from_hpb(a->rot, hdg, ground_ang + SIT_PITCH, -side_ang * 0.8f);
            a->vel[0] = fx * spd + rx * lat;
            a->vel[2] = fz * spd + rz * lat;
            a->vel[1] = 0;
            a->x += a->vel[0] * dt;
            a->z += a->vel[2] * dt;
            a->y = scene_ground(a->x, a->z) + s->gear_h;
            sim_update_angles(a);
            a->vs = 0;
            a->gs = ac_speed(a);
            a->agl = 0;
            H.alt_hold = (float)a->y;
            H.hdg_hold = a->heading;
            H.hovering = 0;
            if (fabsf(side_ang) > 0.3f) crash_h(a, "Rolled over on the slope");
            else if (world_is_water(a->x, a->z) && !sim_field_at(a->x, a->z, &ap) && scene_ground(a->x, a->z) <= 0.5) crash_h(a, "Rolled into the water");
            return;
        }
    }

    /* ---- flying ---- */
    float cb = cosf(a->bank), sb = sinf(a->bank);
    float cy = sinf(a->heading), sy = cosf(a->heading);   /* forward on the ground: (cy, sy) */
    float v_fwd = a->vel[0] * cy + a->vel[2] * sy;
    float v_right = a->vel[0] * sy - a->vel[2] * cy;
    float turn = (gs > 15) ? G_ACC * tanf(clampf(a->bank, -1.2f, 1.2f)) / gs : 0;
    float p_t, r_t, y_t;
    int stick_free = fabsf(c->pitch) < 0.08f && fabsf(c->roll) < 0.08f;
    H.hovering = 0;
    if (a->assist) {
        /* the stick asks for a pitch and a bank; let go, it levels the wings, holds the pitch (at
         * speed) or stops and hovers (slow) */
        float th_t, ph_t;
        if (stick_free && gs < 7) {
            th_t = clampf(0.03f + 0.05f * v_fwd, -0.2f, 0.25f);
            ph_t = clampf(-0.06f * v_right, -0.25f, 0.25f);
            H.pitch_on = 0;
            H.hovering = gs < 1.0f;
            if (H.hovering) H.warn |= HW_HOVER;
        } else {
            if (fabsf(c->pitch) < 0.08f) {
                if (!H.pitch_on) { H.pitch_on = 1; H.pitch_hold = a->pitch; }
                th_t = H.pitch_hold;
            } else {
                H.pitch_on = 0;
                th_t = 0.03f + c->pitch * 0.35f;
            }
            ph_t = c->roll * 0.6f;
        }
        if (V > 85 && th_t < a->pitch) th_t = fmaxf(th_t, a->pitch - 0.02f);   /* don't push it into blade stall */
        p_t = clampf((th_t - a->pitch) * 2.0f, -0.6f, 0.6f) * cb + turn * sb;
        r_t = clampf((ph_t - a->bank) * 2.5f, -1.2f, 1.2f);
        /* the pedals turn the nose; let go, the heading holds (slow) or the turn is flown
         * coordinated (fast) */
        if (fabsf(c->yaw) > 0.05f) {
            H.hdg_on = 0;
            y_t = c->yaw * 0.9f + turn * cb;
        } else if (gs < 15) {
            if (!H.hdg_on) { H.hdg_on = 1; H.hdg_hold = a->heading; }
            y_t = clampf(wrap_pi(H.hdg_hold - a->heading) * 2.0f, -0.6f, 0.6f);
        } else {
            H.hdg_on = 0;
            y_t = turn * cb + a->slip * 2.0f;
        }
    } else {
        /* the stick turns it; it keeps the attitude you leave it in. The rotor's twist yaws the
         * nose right as the torque rises: the left pedal holds it */
        p_t = c->pitch * 0.8f + turn * sb * 0.5f;
        r_t = c->roll * 1.5f;
        y_t = c->yaw * 1.0f + 0.35f * (H.torque - 0.55f) * H.nr;
        if (gs > 15) y_t += a->slip * 1.5f * clampf(vh / 40.0f, 0, 1) + turn * cb * 0.5f;   /* the tail fin weathervanes */
        H.pitch_on = H.hdg_on = 0;
    }
    /* too fast: the blades going back stall, it shakes and pitches up and rolls left */
    if (V > 92) { p_t += (V - 92) * 0.02f; r_t -= (V - 92) * 0.02f; }
    if (H.vrs > 0.3f) { p_t += (sinf(a->prop_spin * 0.37f)) * 0.15f * H.vrs; r_t += sinf(a->prop_spin * 0.53f) * 0.2f * H.vrs; }
    float kp = fminf(1, dt * 4.0f);
    a->rate[0] += (p_t - a->rate[0]) * kp;
    a->rate[1] += (r_t - a->rate[1]) * kp;
    a->rate[2] += (y_t - a->rate[2]) * fminf(1, dt * 3.0f);
    sim_rotate_body(a->rot, a->rate[0] * dt, a->rate[1] * dt, a->rate[2] * dt);

    /* forces: the rotor's push along the helicopter's up, the body's drag, and its weight */
    float Fw[3] = {0, -W, 0};
    float dv[3] = {u * fabsf(u) * F_FRONT, v * fabsf(v) * F_SIDE, w_axial * fabsf(w_axial) * F_TOP};
    for (int i = 0; i < 3; i++) {
        Fw[i] += U[i] * T;
        Fw[i] -= 0.5f * rho * (F[i] * dv[0] + R[i] * dv[1] + U[i] * dv[2]);
    }
    for (int i = 0; i < 3; i++) a->vel[i] += Fw[i] / m * dt;
    a->x += a->vel[0] * dt;
    a->y += a->vel[1] * dt;
    a->z += a->vel[2] * dt;
    sim_update_angles(a);
    a->vs = a->vel[1];
    a->gs = ac_speed(a);
    (void)v_right;

    /* ---- hitting things ---- */
    ground = scene_ground(a->x, a->z);
    Airport ap;
    int at_field = sim_field_at(a->x, a->z, &ap);
    int water = world_is_water(a->x, a->z) && !at_field;
    /* the nose, the tail and the four rotor tips */
    static const float PTS[6][3] = {{0, -1.0f, 7.2f}, {0, -0.6f, -9.0f}, {ROTOR_R, 2.0f, 0}, {-ROTOR_R, 2.0f, 0}, {0, 2.0f, ROTOR_R}, {0, 2.0f, -ROTOR_R}};
    for (int k = 0; k < 6; k++) {
        double px, py, pz;
        ac_to_world(a, PTS[k][0], PTS[k][1], PTS[k][2], &px, &py, &pz);
        double gk = scene_ground(px, pz);
        if (py < gk - 0.2) {
            int wet = world_is_water(px, pz) && !sim_field_at(px, pz, &ap);
            crash_h(a, k >= 2 ? (wet ? "The rotor hit the water" : "The rotor hit the ground")
                              : wet ? "Flew into the water" : k == 0 ? "Flew into the terrain" : "The tail hit the ground");
            return;
        }
    }
    if (a->y - s->gear_h <= ground) {
        float vs = a->vel[1];
        float fx = sinf(a->heading), fz = cosf(a->heading);
        double ga = scene_ground(a->x + fx * 5, a->z + fz * 5), gb = scene_ground(a->x - fx * 5, a->z - fz * 5);
        double gr = scene_ground(a->x + fz * 3, a->z - fx * 3), gl = scene_ground(a->x - fz * 3, a->z + fx * 3);
        float slope = sqrtf(powf((float)((ga - gb) / 10.0), 2) + powf((float)((gr - gl) / 6.0), 2));
        a->y = ground + s->gear_h;
        if (water) { crash_h(a, "Ditched in the water"); return; }
        if (vs < -s->crash_vs * 1.6f) { crash_h(a, "Hit the ground far too hard"); return; }
        if (vs < -s->crash_vs) { crash_h(a, "Landed far too hard: the gear collapsed"); return; }
        if (fabsf(a->bank) > 0.26f) { crash_h(a, "Rolled over on landing"); return; }
        if (a->pitch < -0.2f) { crash_h(a, "The nose dug in on landing"); return; }
        if (slope > 0.25f && !at_field) { crash_h(a, "Rolled over on the slope"); return; }
        if (gs > 18) { crash_h(a, "Touched down far too fast"); return; }
        a->on_ground = 1;
        a->touchdown = 1;
        a->touchdown_vs = vs;
        a->vel[1] = 0;
        memset(a->rate, 0, sizeof a->rate);
        H.alt_hold = (float)a->y;
        H.coll_i = 0;
    }
}
