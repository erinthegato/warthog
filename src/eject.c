/* eject.c - the ejection seat, the parachute, the rescue helicopter, and the fire and smoke
 * after a crash. See eject.h for how it plays. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "eject.h"
#include "game.h"
#include "sim.h"
#include "model.h"
#include "weapons.h"
#include "audio.h"
#include "scene.h"
#include "world.h"
#include "mesh.h"
#include "r3d.h"

#define PI_F 3.14159265f
#define SEAT_PUSH 42.0f      /* m/s the catapult and rocket add, along the jet's up */
#define SEAT_SEP 1.0f        /* s: the seat lets go of you */
#define CHUTE_FROM 1.2f      /* s: the chute starts to come out ... */
#define CHUTE_FULL 2.4f      /* ... and is full of air */
#define HELO_SPEED 55.0f     /* m/s, a bit under 110 knots */
#define HELO_CRUISE 60.0f    /* m above the ground on the way in */

enum { EJ_NONE, EJ_SEAT, EJ_CHUTE, EJ_DOWN };
enum { HL_NONE, HL_INBOUND, HL_WAIT };

static struct {
    int state;
    float t;                 /* since the seat fired */
    double x, y, z;          /* the pilot's feet */
    float vel[3];
    float rot[9];            /* the pilot's (and the seat's) directions */
    float hdg;               /* under the chute: the way you face */
    float chute;             /* 0 packed .. 1 full */
    int in_water;
    double land_x, land_z;
    float pull_t;            /* the handle's first pull is good for this long */
    /* the seat, falling away once it has let go */
    int seat_on;
    double sx, sy, sz;
    float svel[3], srot[9], sspin;
    /* the canopy, blown off and tumbling */
    int can_on;
    Xform can_xf;
    float can_vel[3], can_ang;
    /* the jet flying on alone */
    int jet_was_ok;
    /* the helicopter */
    int hstate;
    double hx, hy, hz;
    float hhdg, hspd, hpitch, hbank, rotor, hwait;
    double hland_x, hland_z;
} E;

/* a crashed jet burns for a while */
static struct { int prev; float t; double x, y, z; int wet; } W;

static Mesh m_chute, m_lines, m_seat;
static int meshes;

static float frnd(void)
{
    static uint32_t s = 12345u;
    s = s * 1664525u + 1013904223u;
    return (float)(s >> 8) / 16777216.0f;
}
static float srnd(void) { return frnd() * 2 - 1; }
static float wrapa(float a) { while (a > PI_F) a -= 2 * PI_F; while (a < -PI_F) a += 2 * PI_F; return a; }

static void build(void)
{
    /* the canopy: an olive and white dome of 12 panels, built along z and stood up when drawn */
    float z[5] = {0, 0.9f, 1.7f, 2.2f, 2.45f};
    float y[5] = {0, 0, 0, 0, 0};
    float r[5] = {3.6f, 3.4f, 2.8f, 1.8f, 0.4f};
    u32 cols[4 * 12];
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 12; k++) cols[i * 12 + k] = (k & 1) ? RGB(232, 230, 220) : RGB(200, 96, 30);
    mesh_init(&m_chute, NULL, R3D_TWO_SIDED);
    mesh_tube(&m_chute, 5, z, y, r, r, 12, 0, RGB(220, 220, 210), cols, 0);
    /* four bunches of lines from the skirt down to your shoulders */
    mesh_init(&m_lines, NULL, 0);
    /* the seat: a bucket with a tall back and the yellow handles */
    mesh_init(&m_seat, NULL, 0);
    mesh_box(&m_seat, 0, 0.45f, 0.05f, 0.27f, 0.08f, 0.3f, RGB(48, 50, 46));
    mesh_box(&m_seat, 0, 0.95f, -0.25f, 0.26f, 0.55f, 0.07f, RGB(56, 58, 54));
    mesh_box(&m_seat, 0, 1.55f, -0.27f, 0.12f, 0.12f, 0.06f, RGB(66, 68, 64));
    for (int s = -1; s <= 1; s += 2) mesh_box(&m_seat, s * 0.27f, 0.62f, 0.12f, 0.03f, 0.035f, 0.08f, RGB(232, 196, 40));
    mesh_box(&m_seat, 0, 0.3f, -0.2f, 0.12f, 0.1f, 0.1f, RGB(40, 40, 40));   /* the rocket */
    meshes = 1;
}

void eject_reset(void)
{
    memset(&E, 0, sizeof E);
    model_set_canopy_gone(0);
}

int eject_active(void) { return E.state != EJ_NONE; }
int eject_down(void) { return E.state == EJ_DOWN; }
int eject_in_air(void) { return E.state == EJ_SEAT || E.state == EJ_CHUTE; }

void eject_pos(double *x, double *y, double *z) { *x = E.x; *y = E.y; *z = E.z; }

float eject_cam_dist(void) { return E.state == EJ_SEAT ? 9.0f + E.t * 6.0f : 18.0f; }

/* ------------------------------------------------------------------ going out */

int eject_start(void)
{
    Aircraft *a = &G.ac;
    if (E.state != EJ_NONE || a->crashed || a->type != PLANE_A10) return 0;
    if (G.mode != M_FLY && G.mode != M_PAUSE) return 0;
    memset(&E, 0, sizeof E);
    E.state = EJ_SEAT;
    /* you start where you sit: the hips are 0.8 m under the eyes, the feet's frame 0.85 under that */
    float eye[3];
    ac_eye(a->type, eye);
    ac_to_world(a, eye[0], eye[1] - 1.65f, eye[2], &E.x, &E.y, &E.z);
    memcpy(E.rot, a->rot, sizeof E.rot);
    for (int i = 0; i < 3; i++) E.vel[i] = a->vel[i] + a->rot[3 + i] * SEAT_PUSH;
    E.hdg = a->heading;
    /* the canopy goes first, up and back */
    const PlaneModel *pm = model_plane(a->type);
    if (pm->canopy.nv) {
        E.can_on = 1;
        E.can_xf.x = a->x; E.can_xf.y = a->y; E.can_xf.z = a->z;
        memcpy(E.can_xf.rot, a->rot, sizeof E.can_xf.rot);
        for (int i = 0; i < 3; i++) E.can_vel[i] = a->vel[i] * 0.9f + a->rot[3 + i] * 20.0f - a->rot[6 + i] * 4.0f;
        E.can_ang = 0;
    }
    model_set_canopy_gone(1);
    a->canopy_open = 1;
    a->canopy = 1;
    a->ap_on = 0;
    E.jet_was_ok = 1;
    /* sitting still on the ground: the jet stays where it is, finished */
    if (a->on_ground && ac_speed(a) < 25) {
        a->crashed = CRASH_LANDED;
        snprintf(a->crash_reason, sizeof a->crash_reason, "You ejected on the ground");
        memset(a->vel, 0, sizeof a->vel);
        a->throttle = 0;
        a->eng_state[0] = a->eng_state[1] = SYS_OFF;
        a->engine_on = 0;
        E.jet_was_ok = 0;
    }
    G.tc_idx = 0;
    G.mode = M_EJECT;
    G.orbit_yaw = a->heading + PI_F * 0.8f;
    G.orbit_pitch = 0.15f;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    audio_play(SND_EJECT, 1.0f, 1.0f);
    toast(RGB(255, 200, 120), "Ejected! The chute opens in a moment. Left stick steers it.");
    return 1;
}

void eject_pull(void)
{
    if (E.state != EJ_NONE) return;
    if (G.time_real - E.pull_t < 2.0f && E.pull_t > 0) { eject_start(); return; }
    E.pull_t = G.time_real;
    audio_play(SND_CLICK, 0.6f, 0.7f);
    toast(RGB(255, 200, 120), "Ejection handle: pull it again to eject");
}

/* ------------------------------------------------------------------ the helicopter */

static void helo_spawn(void)
{
    Airport ap;
    double hx, hz;
    if (airport_by_id(G.home_cell, &ap) || world_start_airport(&ap)) { hx = ap.x; hz = ap.z; }
    else { hx = E.x + 3000; hz = E.z; }
    double dx = hx - E.x, dz = hz - E.z, d = sqrt(dx * dx + dz * dz);
    if (d < 400) { dx = 1; dz = 0.3; d = sqrt(dx * dx + dz * dz); }
    dx /= d; dz /= d;
    double start = d < 3000 && d >= 400 ? d : 3000;
    E.hx = E.x + dx * start;
    E.hz = E.z + dz * start;
    E.hy = scene_ground(E.hx, E.hz) + HELO_CRUISE;
    E.hhdg = atan2f((float)-dx, (float)-dz);
    E.hspd = HELO_SPEED;
    E.hstate = HL_INBOUND;
    /* it sets down 25 m from you, on your side toward home (or hovers over you in the water) */
    E.hland_x = E.x + dx * 25;
    E.hland_z = E.z + dz * 25;
    if (E.in_water || world_is_water(E.hland_x, E.hland_z)) { E.hland_x = E.x; E.hland_z = E.z; }
}

static void helo_update(float dt)
{
    if (E.hstate == HL_NONE) return;
    E.rotor += dt * 32.0f;
    if (E.rotor > 2 * PI_F) E.rotor -= 2 * PI_F;
    double g = scene_ground(E.hx, E.hz);
    if (E.hstate == HL_WAIT) {
        E.hwait += dt;
        if (E.in_water && E.hwait > 5) eject_board();   /* the hoist: up you come */
        return;
    }
    double dx = E.hland_x - E.hx, dz = E.hland_z - E.hz;
    double d = sqrt(dx * dx + dz * dz);
    float want_hdg = atan2f((float)dx, (float)dz);
    float turn = wrapa(want_hdg - E.hhdg);
    float maxt = 0.6f * dt;
    float tt = turn > maxt ? maxt : turn < -maxt ? -maxt : turn;
    E.hhdg = wrapa(E.hhdg + (d > 20 ? tt : 0));
    float want_spd = fminf(HELO_SPEED, (float)d * 0.14f + 1.5f);
    float acc = want_spd - E.hspd;
    E.hspd += fmaxf(-4.0f * dt, fminf(3.0f * dt, acc));
    float step = fminf(E.hspd * dt, (float)d);
    if (d > 0.01) { E.hx += dx / d * step; E.hz += dz / d * step; }
    double hover = E.in_water ? 9.0 : 0.0;
    double want_y = g + (d > 260 ? HELO_CRUISE : hover + (HELO_CRUISE - hover) * fmax(0, (d - 15) / 245));
    E.hy += (want_y - E.hy) * fminf(1.0f, dt * 1.2f);
    if (E.hy < g) E.hy = g;
    E.hpitch += ((-0.12f * E.hspd / HELO_SPEED + (acc < 0 ? 0.18f : 0)) - E.hpitch) * fminf(1, dt * 2);
    E.hbank += (tt / (maxt > 0 ? maxt : 1) * 0.25f * (d > 20) - E.hbank) * fminf(1, dt * 2);
    if (d < 2.0 && E.hy - g - hover < 0.6) {
        E.hstate = HL_WAIT;
        E.hy = g + hover;
        E.hpitch = E.hbank = 0;
        E.hspd = 0;
        if (E.in_water) toast(RGB(150, 230, 255), "Jolly 1 is overhead: the hoist is coming down.");
        else toast(RGB(150, 230, 255), "Jolly 1 is down. Walk to it and press X to climb aboard.");
    }
    /* rotor wash kicks up dust once it's low */
    if (E.hy - g < 20 && frnd() < dt * 5) {
        float a = frnd() * 2 * PI_F;
        weapons_fx(FX_DUST, E.hx + sinf(a) * 8, g + 0.3, E.hz + cosf(a) * 8, 1.3f);
    }
}

int eject_walk_anchor(double *x, double *z)
{
    if (E.state != EJ_DOWN) return 0;
    *x = E.land_x; *z = E.land_z;
    return 1;
}

int eject_walk_target(char *prompt, int n)
{
    if (E.state != EJ_DOWN || E.hstate != HL_WAIT || E.in_water) return 0;
    if (world_dist(G.walk_x, G.walk_z, E.hx, E.hz) > 10) return 0;
    snprintf(prompt, n, "X: Climb aboard Jolly 1");
    return 1;
}

int eject_helo(double *x, double *y, double *z)
{
    *x = E.hx; *y = E.hy; *z = E.hz;
    return E.hstate == HL_NONE ? 0 : E.hstate == HL_INBOUND ? 1 : 2;
}

void eject_board(void)
{
    if (E.state == EJ_NONE) return;
    eject_reset();
    game_recover();
    toast(RGB(150, 230, 255), "Jolly 1 flew you home. Welcome back.");
}

/* ------------------------------------------------------------------ moving on */

static void land(void)
{
    E.state = EJ_DOWN;
    E.land_x = E.x; E.land_z = E.z;
    E.in_water = world_is_water(E.x, E.z);
    E.vel[0] = E.vel[1] = E.vel[2] = 0;
    G.walk_x = E.x; G.walk_z = E.z;
    G.walk_y = scene_ground(E.x, E.z);
    G.walk_yaw = E.hdg;
    G.walk_jump = 0; G.walk_vy = 0;
    G.look_yaw = 0; G.look_pitch = -0.2f;
    G.mode = M_WALK;
    helo_spawn();
    double d = world_dist(E.x, E.z, E.hx, E.hz);
    if (E.in_water) toast(RGB(150, 230, 255), "You came down in the water. Jolly 1 is %.1f km out.", d / 1000.0);
    else toast(RGB(150, 230, 255), "You're down safe. Jolly 1 is on its way, %.1f km out.", d / 1000.0);
    audio_play(SND_FOOTSTEP, 0.9f, 0.8f);
}

static void killed(const char *why)
{
    Aircraft *a = &G.ac;
    eject_reset();
    model_set_canopy_gone(1);
    if (!a->crashed) ac_shot_down(a, why);
    a->crashed = CRASH_DEAD;
    snprintf(a->crash_reason, sizeof a->crash_reason, "%s", why);
    G.mode = M_CRASH;
    audio_play(SND_CRASH, 1.0f, 1.0f);
}

static void air_update(const Input *in, float dt)
{
    E.t += dt;
    float wx = G.ac.wind_x, wz = G.ac.wind_z;
    if (E.state == EJ_SEAT) {
        /* the rocket burns for a quarter second, the seat tips back, the air slows you */
        float sp = sqrtf(E.vel[0] * E.vel[0] + E.vel[1] * E.vel[1] + E.vel[2] * E.vel[2]);
        float k = 0.0045f;
        for (int i = 0; i < 3; i++) E.vel[i] -= E.vel[i] * sp * k * dt;
        E.vel[1] -= 9.81f * dt;
        if (E.t < 0.25f && frnd() < 0.9f) weapons_fx(FX_FIRE, E.x - E.rot[3] * 0.4f, E.y - E.rot[4] * 0.4f, E.z - E.rot[5] * 0.4f, 0.5f);
        if (E.t < 0.8f && frnd() < dt * 40) weapons_fx(FX_SMOKE, E.x, E.y, E.z, 0.8f);
        if (E.t >= SEAT_SEP) {
            E.seat_on = 1;
            E.sx = E.x; E.sy = E.y; E.sz = E.z;
            memcpy(E.svel, E.vel, sizeof E.svel);
            memcpy(E.srot, E.rot, sizeof E.srot);
            E.sspin = 1.5f + frnd();
            E.state = EJ_CHUTE;
        }
    } else {
        /* the chute fills, you swing upright, and drift with the wind; the stick steers */
        float open = (E.t - CHUTE_FROM) / (CHUTE_FULL - CHUTE_FROM);
        if (E.chute <= 0 && open > 0) audio_play(SND_CHUTE, 0.9f, 1.0f);
        E.chute = open < 0 ? 0 : open > 1 ? 1 : open;
        float lx = in ? (fabsf(in->lx) > 0.15f ? in->lx : 0) : 0;
        float ly = in ? (fabsf(in->ly) > 0.15f ? in->ly : 0) : 0;
        if (in && (in->held & BTN_LEFT)) lx = -1;
        if (in && (in->held & BTN_RIGHT)) lx = 1;
        E.hdg = wrapa(E.hdg + lx * 0.6f * dt * E.chute);
        float glide = 3.5f - ly * 1.8f;
        float k = 0.004f + E.chute * E.chute * 0.27f;
        float tv[3] = {wx + sinf(E.hdg) * glide * E.chute, 0, wz + cosf(E.hdg) * glide * E.chute};
        float rel[3] = {E.vel[0] - tv[0], E.vel[1], E.vel[2] - tv[2]};
        float sp = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
        float f = fminf(1.0f, sp * k * dt);
        for (int i = 0; i < 3; i++) E.vel[i] -= rel[i] * f;
        E.vel[1] -= 9.81f * dt;
        /* stand upright under the chute, facing E.hdg */
        float want[9];
        rot_from_hpb(want, E.hdg, 0, sinf(G.time_real * 1.3f) * 0.05f * E.chute);
        float b = fminf(1.0f, dt * (0.6f + 3.0f * E.chute));
        for (int i = 0; i < 9; i++) E.rot[i] += (want[i] - E.rot[i]) * b;
        /* keep the directions square */
        float *R = E.rot, *U = E.rot + 3, *F = E.rot + 6;
        float l = sqrtf(U[0] * U[0] + U[1] * U[1] + U[2] * U[2]);
        for (int i = 0; i < 3; i++) U[i] /= l;
        R[0] = U[1] * F[2] - U[2] * F[1]; R[1] = U[2] * F[0] - U[0] * F[2]; R[2] = U[0] * F[1] - U[1] * F[0];
        l = sqrtf(R[0] * R[0] + R[1] * R[1] + R[2] * R[2]);
        for (int i = 0; i < 3; i++) R[i] /= l;
        F[0] = R[1] * U[2] - R[2] * U[1]; F[1] = R[2] * U[0] - R[0] * U[2]; F[2] = R[0] * U[1] - R[1] * U[0];
    }
    E.x += E.vel[0] * dt;
    E.y += E.vel[1] * dt;
    E.z += E.vel[2] * dt;
    double g = scene_ground(E.x, E.z);
    if (E.y <= g) {
        E.y = g;
        if (E.chute >= 0.7f && E.vel[1] > -11) land();
        else killed(E.state == EJ_SEAT ? "Ejected into the ground" : "Ejected too low - the chute didn't open");
    }
}

/* the seat and the canopy fall away; they stop where they land */
static void bits_update(float dt)
{
    if (E.seat_on) {
        E.svel[1] -= 9.81f * dt;
        E.sx += E.svel[0] * dt; E.sy += E.svel[1] * dt; E.sz += E.svel[2] * dt;
        float sp = sqrtf(E.svel[0] * E.svel[0] + E.svel[1] * E.svel[1] + E.svel[2] * E.svel[2]);
        for (int i = 0; i < 3; i++) E.svel[i] -= E.svel[i] * sp * 0.006f * dt;
        if (E.sy <= scene_ground(E.sx, E.sz)) E.seat_on = 0;
    }
    if (E.can_on) {
        E.can_vel[1] -= 9.81f * dt;
        float sp = sqrtf(E.can_vel[0] * E.can_vel[0] + E.can_vel[1] * E.can_vel[1] + E.can_vel[2] * E.can_vel[2]);
        for (int i = 0; i < 3; i++) E.can_vel[i] -= E.can_vel[i] * sp * 0.02f * dt;
        E.can_xf.x += E.can_vel[0] * dt; E.can_xf.y += E.can_vel[1] * dt; E.can_xf.z += E.can_vel[2] * dt;
        E.can_ang += dt * 2.5f;
        if (E.can_xf.y <= scene_ground(E.can_xf.x, E.can_xf.z)) E.can_on = 0;
    }
}

/* the jet goes on alone: no hands on the stick, until it hits something */
static void jet_update(float dt)
{
    Aircraft *a = &G.ac;
    if (a->crashed) return;
    /* nobody flying it: the trim runs out and it rolls off into a slow spiral down */
    Controls c;
    memset(&c, 0, sizeof c);
    float t = E.t > 6 ? 6 : E.t;
    c.roll = 0.04f * t;
    c.pitch = -0.02f * t;
    int n = (int)ceilf(dt / (1.0f / 60.0f));
    if (n < 1) n = 1;
    float h = dt / n;
    for (int i = 0; i < n && !a->crashed; i++) ac_step(a, h, &c, &G.env);
    a->touchdown = 0;
    if (a->crashed) {
        snprintf(a->crash_reason, sizeof a->crash_reason, "You ejected - the jet was lost");
        if (a->crashed == CRASH_SLIDE || a->crashed == CRASH_LANDED) a->crashed = CRASH_DEAD;
    }
}

/* fire and smoke where a jet crashed; sparks and dust while one slides on its belly */
static void wreck_update(float dt)
{
    Aircraft *a = &G.ac;
    if (a->crashed == CRASH_DEAD && W.prev != CRASH_DEAD) {
        W.t = 0;
        W.x = a->x; W.y = a->y; W.z = a->z;
        W.wet = world_is_water(a->x, a->z);
        if (!W.wet) weapons_fx(FX_BLAST, W.x, W.y, W.z, 14.0f);
        else for (int k = 0; k < 6; k++) weapons_fx(FX_DUST, W.x + srnd() * 6, W.y, W.z + srnd() * 6, 6.0f);
    }
    W.prev = a->crashed;
    if (a->crashed == CRASH_DEAD) {
        W.t += dt;
        double dx = W.x - G.view.x, dz = W.z - G.view.z;
        if (dx * dx + dz * dz < 8000.0 * 8000.0) {
            if (!W.wet && W.t < 60 && frnd() < dt * 12) weapons_fx(FX_FIRE, W.x + srnd() * 5, W.y, W.z + srnd() * 5, 3.0f);
            if (W.t < 120 && frnd() < dt * (W.wet ? 3 : 8)) weapons_fx(FX_SMOKE, W.x + srnd() * 4, W.y + 2, W.z + srnd() * 4, 4.0f);
        }
    }
    if (a->crashed == CRASH_SLIDE) {
        float sp = ac_speed(a);
        const PlaneSpec *s = &PLANES[a->type];
        double gy = a->y - s->fus_h * 0.5f;
        int n = (int)(sp * dt * 1.2f) + (frnd() < sp * dt * 1.2f - (int)(sp * dt * 1.2f));
        for (int k = 0; k < n && k < 6; k++) {
            double px, py, pz;
            ac_to_world(a, srnd() * 0.8f, 0, -2.0f - frnd() * 4, &px, &py, &pz);
            weapons_fx(FX_SPARK, px, gy + 0.2, pz, 0.25f + frnd() * 0.3f);
        }
        if (frnd() < dt * 6) {
            double px, py, pz;
            ac_to_world(a, srnd() * 2, 0, -5.0f, &px, &py, &pz);
            weapons_fx(FX_DUST, px, gy + 0.3, pz, 0.9f + sp * 0.015f);
        }
    }
}

void eject_update(const Input *in, float dt)
{
    wreck_update(dt);
    if (E.state == EJ_NONE) return;
    if (E.jet_was_ok) jet_update(dt);
    bits_update(dt);
    if (E.state == EJ_SEAT || E.state == EJ_CHUTE) {
        air_update(in, dt);
        if (G.mode == M_EJECT) game_env_step(dt, E.x, E.z);
    }
    if (E.state == EJ_NONE) return;   /* killed */
    helo_update(dt);
    /* Start: the pause menu (it has "Get picked up now" once you're down) */
    if (G.mode == M_EJECT && in && (in->pressed & BTN_START)) {
        G.back_mode = M_EJECT;
        G.mode = M_PAUSE;
        G.cursor = 0;
    }
}

/* ------------------------------------------------------------------ drawing */

static void line_box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    /* a thin bar from one world point to the other */
    float d[3] = {(float)(x1 - x0), (float)(y1 - y0), (float)(z1 - z0)};
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 0.01f) return;
    Xform xf;
    float f[3] = {d[0] / l, d[1] / l, d[2] / l};
    float up[3] = {0, 1, 0}, r[3], u[3];
    if (fabsf(f[1]) > 0.95f) { up[0] = 1; up[1] = 0; }
    r[0] = up[1] * f[2] - up[2] * f[1]; r[1] = up[2] * f[0] - up[0] * f[2]; r[2] = up[0] * f[1] - up[1] * f[0];
    float rl = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (int i = 0; i < 3; i++) r[i] /= rl;
    u[0] = f[1] * r[2] - f[2] * r[1]; u[1] = f[2] * r[0] - f[0] * r[2]; u[2] = f[0] * r[1] - f[1] * r[0];
    memcpy(xf.rot, r, sizeof r); memcpy(xf.rot + 3, u, sizeof u); memcpy(xf.rot + 6, f, sizeof f);
    xf.x = (x0 + x1) / 2; xf.y = (y0 + y1) / 2; xf.z = (z0 + z1) / 2;
    mesh_clear(&m_lines);
    mesh_box(&m_lines, 0, 0, 0, 0.03f, 0.03f, l / 2, RGB(40, 40, 36));
    mesh_draw(&m_lines, &xf);
}

void eject_draw(void)
{
    if (E.state == EJ_NONE) return;
    if (!meshes) build();
    double cx = G.view.x, cz = G.view.z;
    if (E.can_on) {
        const PlaneModel *pm = model_plane(PLANE_A10);
        Xform t;
        xf_local(&t, &E.can_xf, pm->canopy_hinge[0], pm->canopy_hinge[1], pm->canopy_hinge[2], 0, E.can_ang);
        mesh_draw(&pm->canopy, &t);
    }
    if (E.seat_on) {
        Xform s;
        s.x = E.sx; s.y = E.sy; s.z = E.sz;
        memcpy(s.rot, E.srot, sizeof s.rot);
        Xform t;
        xf_local(&t, &s, 0, 0.9f, 0, 0, -(E.t - SEAT_SEP) * E.sspin);
        mesh_draw(&m_seat, &t);
    }
    if (E.state == EJ_SEAT || E.state == EJ_CHUTE) {
        Xform p;
        p.x = E.x; p.y = E.y; p.z = E.z;
        memcpy(p.rot, E.rot, sizeof p.rot);
        PilotPose pose;
        memset(&pose, 0, sizeof pose);
        if (E.state == EJ_SEAT) {
            /* sitting in the seat, which tips back as it goes */
            Xform t;
            xf_local(&t, &p, 0, 0.85f, 0, 0, -E.t * 0.9f);
            mesh_draw(&m_seat, &t);
            pose.leg[0] = pose.leg[1] = 1.45f;
            pose.arm[0] = pose.arm[1] = 0.5f;
            model_draw_pilot(&t, &pose);
        } else {
            /* hanging in the harness, hands up on the risers, legs swinging a little */
            float sw = sinf(G.time_real * 2.1f) * 0.15f;
            pose.arm[0] = pose.arm[1] = 2.7f;
            pose.leg[0] = 0.15f + sw; pose.leg[1] = 0.15f - sw;
            model_draw_pilot(&p, &pose);
            if (E.chute > 0.02f) {
                float o = E.chute;
                float hgt = 1.6f + 6.5f * o;             /* the canopy pulls out above you */
                Xform c;
                c.x = E.x + E.rot[3] * hgt; c.y = E.y + E.rot[4] * hgt; c.z = E.z + E.rot[5] * hgt;
                /* stand the dome up: its z goes up, its y goes back */
                for (int i = 0; i < 3; i++) {
                    c.rot[0 + i] = E.rot[0 + i] * (0.15f + 0.85f * o);
                    c.rot[3 + i] = -E.rot[6 + i];
                    c.rot[6 + i] = E.rot[3 + i] * (0.5f + 0.5f * o);
                }
                mesh_draw(&m_chute, &c);
                for (int s = -1; s <= 1; s += 2)
                    for (int f = -1; f <= 1; f += 2) {
                        double sx = E.x + E.rot[0] * s * 0.22f + E.rot[3] * 1.5f;
                        double sy = E.y + E.rot[1] * s * 0.22f + E.rot[4] * 1.5f;
                        double sz = E.z + E.rot[2] * s * 0.22f + E.rot[5] * 1.5f;
                        float rx = s * 3.3f * (0.15f + 0.85f * o) * 0.75f, rz = f * 3.3f * 0.6f;
                        double ex = c.x + E.rot[0] * rx + E.rot[6] * rz;
                        double ey = c.y + E.rot[1] * rx + E.rot[7] * rz;
                        double ez = c.z + E.rot[2] * rx + E.rot[8] * rz;
                        line_box(sx, sy, sz, ex, ey, ez);
                    }
            }
        }
    }
    if (E.hstate != HL_NONE) {
        double dx = E.hx - cx, dz = E.hz - cz;
        if (dx * dx + dz * dz < 9000.0 * 9000.0) weapons_draw_helo(E.hx, E.hy, E.hz, E.hhdg, E.hpitch, E.hbank, E.rotor);
        if (E.in_water && E.hstate == HL_WAIT) line_box(E.hx, E.hy + 1.2, E.hz, E.x, E.y + 1.6, E.z);   /* the hoist cable */
    }
}

void eject_hud(void)
{
    char buf[96];
    if (E.state == EJ_SEAT || E.state == EJ_CHUTE) {
        double g = scene_ground(E.x, E.z);
        float h = (float)(E.y - g);
        gfx_panel(20, 470, 330, 56);
        if (G.set.units) snprintf(buf, sizeof buf, "Height %d m   falling %.0f m/s", (int)h, -E.vel[1] > 0 ? -E.vel[1] : 0.0f);
        else snprintf(buf, sizeof buf, "Height %d ft   falling %.0f ft/s", (int)(h * 3.281f), (-E.vel[1] > 0 ? -E.vel[1] : 0.0f) * 3.281f);
        gfx_text(34, 478, 18, RGB(235, 242, 250), buf);
        const char *st = E.state == EJ_SEAT ? "In the seat" : E.chute < 1 ? "The chute is opening" : "Chute open: left stick steers";
        gfx_text(34, 502, 15, E.chute >= 1 ? RGB(140, 240, 160) : RGB(255, 200, 90), st);
    } else if (E.state == EJ_DOWN && E.hstate == HL_INBOUND) {
        double d = world_dist(G.walk_x, G.walk_z, E.hx, E.hz);
        snprintf(buf, sizeof buf, "Jolly 1 is %.1f km out", d / 1000.0);
        gfx_text_r(SCREEN_W - 20, 470, 16, RGB(150, 230, 255), buf);
    }
}

void eject_sounds(float *want, float *pitch)
{
    if (G.ac.crashed == CRASH_SLIDE && G.mode != M_PAUSE) {
        float v = fminf(1.0f, ac_speed(&G.ac) / 35.0f);
        double d = world_dist(G.view.x, G.view.z, G.ac.x, G.ac.z);
        want[SND_SCRAPE] = (0.3f + 0.65f * v) / (1.0f + (float)d / 60.0f);
        pitch[SND_SCRAPE] = 0.8f + 0.3f * v;
    }
    if (E.state == EJ_SEAT || E.state == EJ_CHUTE) {
        float sp = sqrtf(E.vel[0] * E.vel[0] + E.vel[1] * E.vel[1] + E.vel[2] * E.vel[2]);
        want[SND_WIND] = fminf(0.8f, 0.12f + sp * 0.012f);
        pitch[SND_WIND] = 0.9f + fminf(0.4f, sp * 0.006f);
    }
    if (E.hstate != HL_NONE) {
        double dx = E.hx - G.view.x, dy = E.hy - G.view.y, dz = E.hz - G.view.z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        want[SND_ROTOR] = fminf(0.85f, 1.0f / (1.0f + d / 90.0f));
        pitch[SND_ROTOR] = 1.0f;
    }
}
