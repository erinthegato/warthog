/* carrier.c - the supercarrier (see carrier.h).
 *
 * The ship's own space: x to starboard (right), y up from the sea, z towards the bow. The hull is
 * 333 m long; the flight deck is 77 m across at its widest, where the angled landing area hangs out
 * over the port (left) side. The deck outline below is the one place the ship's shape is written
 * down: the drawing, the ground under the wheels and the walking all use it. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "carrier.h"
#include "game.h"
#include "mesh.h"
#include "model.h"
#include "scene.h"
#include "world.h"
#include "planes.h"
#include "audio.h"
#include "weapons.h"
#include "f18_data.h"

#define PI_F 3.14159265f
#define DECK_Y ((float)CARRIER_DECK_Y)

/* the flight deck's outline, (x, z) in the ship's space, going round anticlockwise seen from above */
static const float DECK[][2] = {
    {-12, 166}, {-22, 128}, {-26, 60}, {-42, 22}, {-44, -40}, {-40, -118}, {-18, -166},
    {20, -166}, {24, -100}, {36, -64}, {36, 12}, {24, 20}, {24, 110}, {12, 166},
};
#define NDECK ((int)(sizeof DECK / sizeof DECK[0]))

/* the angled landing area: from the round-down at the stern, 9 degrees left of the bow */
#define LAND_ANG (9.0f * PI_F / 180.0f)
static const float LAND_O[2] = {4, -166};               /* x, z where its centre line starts */
static const float WIRE_S[CARRIER_WIRES] = {50, 62, 74, 86};   /* the wires, metres up the centre line */
#define WIRE_HALF 15.0f                                 /* the wires reach this far each side */
#define GLIDE (3.5f * PI_F / 180.0f)                    /* the lens's glide path */

/* catapult 1, up the starboard bow */
#define CAT_X 8.0f
#define CAT_Z0 52.0f
#define CAT_Z1 150.0f
#define CAT_END_SPD 82.0f      /* m/s off the end of the stroke */
#define CAT_WAIT 2.5f          /* seconds at full power before the shot fires by itself */

static struct {
    int on;
    double x, z;
    float hdg, fx, fz, rx, rz;   /* bow and starboard directions in the world */
    int cat;
    float cat_t, cat_spd, cat_z;   /* the shuttle's speed and where it is on the track */
    int trap, wire, traps, bolters;
    float trap_t, trap_v0;
    float hook, hook_want;
    float last_s;                /* where the hook was on the centre line last step */
    int touched;                 /* touched the deck since the last trap or bolter */
    float msg_t;
    char msg[48];
    const Aircraft *jet;
} C;

static Mesh g_near, g_far;
static int g_built;

/* ------------------------------------------------------------------ the ship's space */

static void to_ship(double x, double z, float *sx, float *sz)
{
    double dx = x - C.x, dz = z - C.z;
    *sx = (float)(dx * C.rx + dz * C.rz);
    *sz = (float)(dx * C.fx + dz * C.fz);
}

static void to_world(float sx, float sz, double *x, double *z)
{
    *x = C.x + sx * C.rx + sz * C.fx;
    *z = C.z + sx * C.rz + sz * C.fz;
}

static int in_outline(float px, float pz)
{
    int in = 0;
    for (int i = 0, j = NDECK - 1; i < NDECK; j = i++) {
        float xi = DECK[i][0], zi = DECK[i][1], xj = DECK[j][0], zj = DECK[j][1];
        if ((zi > pz) != (zj > pz) && px < (xj - xi) * (pz - zi) / (zj - zi) + xi) in = !in;
    }
    return in;
}

/* the landing centre line: s metres along it, l metres to its right */
static void land_coords(float sx, float sz, float *s, float *l)
{
    float dx = sx - LAND_O[0], dz = sz - LAND_O[1];
    float ux = -sinf(LAND_ANG), uz = cosf(LAND_ANG);   /* along: forward and to port */
    *s = dx * ux + dz * uz;
    *l = dx * uz - dz * ux;
}

static void land_point(float s, float l, float *sx, float *sz)
{
    float ux = -sinf(LAND_ANG), uz = cosf(LAND_ANG);
    *sx = LAND_O[0] + ux * s + uz * l;
    *sz = LAND_O[1] + uz * s - ux * l;
}

int carrier_active(void) { return C.on; }

void carrier_pos(double *x, double *z, float *hdg)
{
    if (x) *x = C.x;
    if (z) *z = C.z;
    if (hdg) *hdg = C.hdg;
}

int carrier_on_deck(double x, double z)
{
    if (!C.on) return 0;
    double dx = x - C.x, dz = z - C.z;
    if (dx * dx + dz * dz > 175.0 * 175.0) return 0;
    float sx, sz;
    to_ship(x, z, &sx, &sz);
    return in_outline(sx, sz);
}

int carrier_ground(double x, double z, double *h)
{
    if (!carrier_on_deck(x, z)) return 0;
    *h = DECK_Y;
    return 1;
}

void carrier_reset(void)
{
    memset(&C, 0, sizeof C);
}

/* deep water under the whole ship? */
static int deep_at(double x, double z, float hdg)
{
    float fx = sinf(hdg), fz = cosf(hdg);
    for (int i = -2; i <= 2; i++)
        for (int j = -1; j <= 1; j++) {
            double px = x + fx * i * 110 + fz * j * 60, pz = z + fz * i * 110 - fx * j * 60;
            if (world_height_raw(px, pz) > -15) return 0;
        }
    /* and open sea a good way round it, so the approach is over water */
    for (int k = 0; k < 8; k++) {
        float a = k * PI_F / 4;
        if (world_height_raw(x + sinf(a) * 1500, z + cosf(a) * 1500) > -5) return 0;
    }
    return 1;
}

int carrier_place(double x, double z)
{
    carrier_reset();
    /* look outwards in rings for open water, steaming away from the land */
    for (int r = 6; r <= 160; r += 2) {
        for (int k = 0; k < 24; k++) {
            float a = k * (2 * PI_F / 24) + r * 0.37f;
            double px = x + sinf(a) * r * 1000.0, pz = z + cosf(a) * r * 1000.0;
            /* the bow faces away from the land the ship was found from */
            float hdg = a;
            if (!deep_at(px, pz, hdg)) continue;
            C.on = 1;
            C.x = px; C.z = pz;
            while (hdg >= 2 * PI_F) hdg -= 2 * PI_F;
            C.hdg = hdg;
            C.fx = sinf(hdg); C.fz = cosf(hdg);
            C.rx = cosf(hdg); C.rz = -sinf(hdg);
            scene_reset();
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ the jet on deck */

void carrier_spawn(Aircraft *a)
{
    if (!C.on) return;
    double x, z;
    to_world(CAT_X, CAT_Z0, &x, &z);
    ac_place(a, x, z, C.hdg);
    a->park_brake = 0;
    a->flaps = FLAP_STEPS;     /* full flaps for the shot */
    a->throttle = 0;
    C.cat = CAT_HOLD;
    C.cat_t = 0;
    C.cat_spd = 0;
    C.trap = TRAP_NONE;
    C.hook = C.hook_want = 0;
    C.touched = 0;
    C.jet = a;
}

/* the jet parked cold on the deck behind catapult 1, on the starboard side by the island, its nose to
 * the bow: start it, taxi forward onto the catapult and it hooks on by itself */
#define DECK_SPOT_X 16.0f
#define DECK_SPOT_Z 8.0f
void carrier_spawn_deck(Aircraft *a)
{
    if (!C.on) return;
    double x, z;
    to_world(DECK_SPOT_X, DECK_SPOT_Z, &x, &z);
    ac_place(a, x, z, C.hdg);
    a->park_brake = 1;
    a->throttle = 0;
    C.cat = CAT_NONE;
    C.cat_t = 0;
    C.cat_spd = 0;
    C.trap = TRAP_NONE;
    C.hook = C.hook_want = 0;
    C.touched = 0;
    C.jet = a;
}

/* how far the jet is from catapult 1's hook-up point (m), and how far its nose is off the bow (rad) */
static void cat_offset(const Aircraft *a, float *dist, float *ang)
{
    float sx, sz;
    to_ship(a->x, a->z, &sx, &sz);
    *dist = sqrtf((sx - CAT_X) * (sx - CAT_X) + (sz - CAT_Z0) * (sz - CAT_Z0));
    float d = a->heading - C.hdg;
    while (d > PI_F) d -= 2 * PI_F;
    while (d < -PI_F) d += 2 * PI_F;
    *ang = d;
}

int carrier_cat_distance(const Aircraft *a, float *dist)
{
    if (!C.on || a->type != PLANE_F18 || !a->on_ground || C.cat != CAT_NONE || C.trap != TRAP_NONE) return 0;
    if (!carrier_on_deck(a->x, a->z)) return 0;
    float ang;
    cat_offset(a, dist, &ang);
    return 1;
}

/* put the jet in the air on the glide path, dist metres short of the target wire: gear, flaps and hook
 * down, on speed. For the tests, and for a quick practice approach */
void carrier_set_approach(Aircraft *a, float dist)
{
    if (!C.on) return;
    float sx, sz;
    land_point(WIRE_S[2] - dist, 0, &sx, &sz);
    double x, z;
    to_world(sx, sz, &x, &z);
    float ux = -sinf(LAND_ANG), uz = cosf(LAND_ANG);              /* down the landing line, ship space */
    float wx = ux * C.rx + uz * C.fx, wz = ux * C.rz + uz * C.fz;  /* ... in the world */
    float hdg = atan2f(wx, wz);
    float spd = 70.0f;
    a->x = x; a->z = z;
    a->y = DECK_Y + PLANES[a->type].gear_h + tanf(GLIDE) * dist;
    a->on_ground = 0; a->park_brake = 0;
    a->gear = 1; a->gear_down = 1; a->flaps = FLAP_STEPS;
    a->canopy_open = 0; a->canopy = 0; a->ap_on = 0;
    rot_from_hpb(a->rot, hdg, 0.14f - GLIDE, 0);
    memset(a->rate, 0, sizeof a->rate);
    a->vel[0] = wx * spd * cosf(GLIDE);
    a->vel[2] = wz * spd * cosf(GLIDE);
    a->vel[1] = -spd * sinf(GLIDE);
    a->throttle = 0.6f;
    C.cat = CAT_NONE;
    C.trap = TRAP_NONE;
    C.hook = C.hook_want = 1;
    C.touched = 0;
    C.last_s = WIRE_S[2] - dist;
    C.jet = a;
}

int carrier_cat(void) { return C.cat; }
int carrier_trap(void) { return C.trap; }
int carrier_last_wire(void) { return C.wire; }
int carrier_traps(void) { return C.traps; }
int carrier_bolters(void) { return C.bolters; }

void carrier_hook_toggle(void)
{
    C.hook_want = C.hook_want > 0.5f ? 0.0f : 1.0f;
    if (C.trap == TRAP_HELD && C.hook_want < 0.5f) {
        C.trap = TRAP_NONE;
        toast(RGB(200, 230, 255), "Hook up: the wire drops off. Taxi clear");
    } else toast(RGB(200, 230, 255), "Hook %s", C.hook_want > 0.5f ? "down" : "up");
    audio_play(SND_CLICK, 0.5f, 1.0f);
}
int carrier_hook_down(void) { return C.hook_want > 0.5f; }
float carrier_hook(void) { return C.hook; }
float carrier_hook_angle(const Aircraft *a)
{
    if (!a || a != C.jet) return 0;
    return -0.95f * C.hook;
}

static void say(const char *s)
{
    snprintf(C.msg, sizeof C.msg, "%s", s);
    C.msg_t = 4;
}

static void fire(Aircraft *a)
{
    C.cat = CAT_STROKE;
    C.cat_spd = 0;
    C.cat_z = CAT_Z0;
    a->park_brake = 0;
    audio_play(SND_CANOPY, 0.9f, 0.6f);   /* the shuttle's thump and hiss */
    toast(RGB(150, 255, 170), "Catapult fired!");
}

void carrier_launch(Aircraft *a)
{
    if (C.cat != CAT_HOLD) { toast(RGB(255, 210, 120), "Not on the catapult"); return; }
    if (a->throttle < 0.9f || a->eng_state[0] != SYS_RUN || a->eng_state[1] != SYS_RUN) {
        toast(RGB(255, 210, 120), "Full power first (D-pad up), then LAUNCH");
        return;
    }
    fire(a);
}

/* the hook's tip in the world (it scrapes the deck when it's down) */
static void hook_tip(const Aircraft *a, double *x, double *y, double *z)
{
    float ang = -0.95f * C.hook;
    float ly = -0.1f, lz = -1.81f, c = cosf(ang), s = sinf(ang);
    float ty = F18_HOOK_HINGE[1] + ly * c - lz * s;
    float tz = F18_HOOK_HINGE[2] + ly * s + lz * c;
    ac_to_world(a, 0, ty, tz, x, y, z);
}

static void trap_result(int wire)
{
    static const char *GRADE[CARRIER_WIRES] = {"wire 1: a little short", "wire 2: good",
        "wire 3: the target wire, OK!", "wire 4: a little long"};
    char buf[48];
    snprintf(buf, sizeof buf, "Trap! %s", GRADE[wire - 1]);
    say(buf);
    toast(RGB(150, 255, 170), "%s", buf);
}

void carrier_step(Aircraft *a, float dt)
{
    if (!C.on || dt <= 0) return;
    if (a->type != PLANE_F18) { C.cat = CAT_NONE; C.trap = TRAP_NONE; C.hook = C.hook_want = 0; return; }
    C.jet = a;
    /* the hook swings down under its own weight, and is pulled up slower */
    float hs = C.hook_want > C.hook ? 1.4f : 0.5f;
    C.hook += fmaxf(-hs * dt, fminf(hs * dt, C.hook_want - C.hook));
    if (C.msg_t > 0) C.msg_t -= dt;
    if (a->crashed) { C.cat = CAT_NONE; C.trap = TRAP_NONE; return; }
    float sx, sz;
    to_ship(a->x, a->z, &sx, &sz);

    /* ---- the catapult: held at the start, then thrown down the track ---- */
    if (C.cat == CAT_HOLD) {
        double x, z;
        to_world(CAT_X, CAT_Z0, &x, &z);
        a->x = x; a->z = z;
        a->vel[0] = a->vel[1] = a->vel[2] = 0;
        if (!a->on_ground) { C.cat = CAT_NONE; return; }
        int full = a->throttle >= 0.9f && a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN;
        C.cat_t = full ? C.cat_t + dt : 0;
        if (C.cat_t > CAT_WAIT) fire(a);
        return;
    }
    if (C.cat == CAT_STROKE) {
        C.cat_spd = fminf(CAT_END_SPD, C.cat_spd + (CAT_END_SPD * CAT_END_SPD / (2 * (CAT_Z1 - CAT_Z0))) * dt);
        double x, z;
        C.cat_z += C.cat_spd * dt;      /* the shuttle sets the pace, not the flight model */
        float nz = C.cat_z;
        to_world(CAT_X, nz, &x, &z);
        a->x = x; a->z = z;
        a->vel[0] = C.fx * C.cat_spd; a->vel[2] = C.fz * C.cat_spd; a->vel[1] = 0;
        a->y = DECK_Y + PLANES[a->type].gear_h;
        a->on_ground = 1;
        a->ias = a->gs = C.cat_spd;
        if (nz >= CAT_Z1) {
            /* off the end: the jet's nose comes up to fly away */
            C.cat = CAT_NONE;
            rot_from_hpb(a->rot, C.hdg, 0.17f, 0);
            a->on_ground = 0;
            a->vel[1] = 1.5f;
            a->y += 0.2;
            say("Off the cat: gear up, climb away");
        }
        return;
    }

    /* ---- taxiing onto catapult 1: the launch bar drops into the shuttle ---- */
    if (C.cat == CAT_NONE && C.trap == TRAP_NONE && a->on_ground && carrier_on_deck(a->x, a->z)) {
        float d, ang;
        cat_offset(a, &d, &ang);
        if (d < 4.0f && fabsf(ang) < 0.45f && ac_speed(a) < 6.0f) {
            carrier_spawn(a);       /* lined up on the shuttle, held there, flaps full for the shot */
            say("Hooked up on catapult 1");
            toast(RGB(150, 255, 170), "On catapult 1. Full power (D-pad up), then LAUNCH.");
            return;
        }
    }

    /* ---- landing: the hook catching a wire ---- */
    double hx, hy, hz;
    hook_tip(a, &hx, &hy, &hz);
    float hsx, hsz, s, l;
    to_ship(hx, hz, &hsx, &hsz);
    land_coords(hsx, hsz, &s, &l);
    int on_deck = carrier_on_deck(a->x, a->z);
    if (a->on_ground && on_deck) C.touched = 1;
    if (C.trap == TRAP_NONE && C.hook > 0.9f && hy < DECK_Y + 0.5 && carrier_on_deck(hx, hz) && fabsf(l) < WIRE_HALF) {
        for (int w = 0; w < CARRIER_WIRES; w++)
            if (C.last_s < WIRE_S[w] && s >= WIRE_S[w]) {
                C.trap = TRAP_PULLING;
                C.wire = w + 1;
                C.trap_v0 = fmaxf(ac_speed(a), 20);
                audio_play(SND_FLAPS, 0.9f, 0.5f);
                break;
            }
    }
    C.last_s = s;
    if (C.trap == TRAP_PULLING) {
        /* the wire pays out and stops the jet in about 100 m, whatever the throttle does */
        float spd = ac_speed(a);
        float dec = fmaxf(15.0f, C.trap_v0 * C.trap_v0 / (2 * 95.0f));
        float ns = fmaxf(0, spd - dec * dt);
        float k = spd > 0.01f ? ns / spd : 0;
        a->vel[0] *= k; a->vel[2] *= k;
        if (!a->on_ground && a->y - DECK_Y < PLANES[a->type].gear_h + 1.0) {
            /* caught just before the wheels touched: the wire pulls it down onto the deck */
            a->vel[1] = fminf(a->vel[1], -1.0f);
        }
        if (ns < 0.5f && a->on_ground) {
            a->vel[0] = a->vel[2] = 0;
            C.trap = TRAP_HELD;
            C.trap_t = 0;
            C.traps++;
            C.touched = 0;
            trap_result(C.wire);
        }
        return;
    }
    if (C.trap == TRAP_HELD) {
        /* the wire holds the jet back until the hook comes up */
        float f = a->vel[0] * C.fx + a->vel[2] * C.fz;
        if (f > 0) { a->vel[0] -= C.fx * f; a->vel[2] -= C.fz * f; }
        C.trap_t += dt;
        if (C.trap_t > 0.5f && C.trap_t - dt <= 0.5f) toast(RGB(200, 230, 255), "Throttle to idle, then raise the hook");
        return;
    }
    /* a bolter: touched the deck and flew off it again without a wire */
    if (C.touched && !a->on_ground && !on_deck) {
        C.touched = 0;
        C.bolters++;
        say(C.hook > 0.5f ? "Bolter! Missed the wires: go around" : "Bolter! Hook up: lower it with the HOOK handle");
        toast(RGB(255, 210, 120), "%s", C.msg);
    }
}

/* ------------------------------------------------------------------ the landing aid */

int carrier_approach(const Aircraft *a, float *ball, float *lineup, float *dist)
{
    if (!C.on || a->on_ground || a->crashed) return 0;
    float sx, sz, s, l;
    to_ship(a->x, a->z, &sx, &sz);
    land_coords(sx, sz, &s, &l);
    float d = WIRE_S[2] - s;           /* to the target wire */
    if (d < 0 || d > 6000) return 0;
    if (fabsf(l) > d * 0.4f + 60) return 0;
    /* flying towards the ship, more or less */
    float ux = -sinf(LAND_ANG), uz = cosf(LAND_ANG);
    float vx = a->vel[0] * C.rx + a->vel[2] * C.rz, vz = a->vel[0] * C.fx + a->vel[2] * C.fz;
    if (vx * ux + vz * uz < 20) return 0;
    float h = (float)(a->y - PLANES[a->type].gear_h - DECK_Y);
    float ang = atan2f(h, fmaxf(d, 1));
    *ball = (ang - GLIDE) / (0.75f * PI_F / 180.0f);
    *lineup = l;
    *dist = d;
    return 1;
}

void carrier_hud(int cockpit)
{
    if (!C.on || G.ac.type != PLANE_F18) return;
    const Aircraft *a = &G.ac;
    float y0 = cockpit ? 190 : 150;
    char buf[64];
    if (C.msg_t > 0) gfx_text_c(SCREEN_W / 2, y0 - 22, 15, RGBA(150, 255, 170, 235), C.msg);
    if (C.cat == CAT_HOLD) {
        if (a->throttle < 0.9f) gfx_text_c(SCREEN_W / 2, y0, 14, RGBA(255, 210, 120, 235), "ON CATAPULT 1: FULL POWER, THEN LAUNCH");
        else {
            snprintf(buf, sizeof buf, "FULL POWER - SHOT IN %.1f", fmaxf(0, CAT_WAIT - C.cat_t));
            gfx_text_c(SCREEN_W / 2, y0, 15, RGBA(150, 255, 170, 235), buf);
        }
        return;
    }
    if (C.trap == TRAP_HELD) return;
    {
        float d;
        if (carrier_cat_distance(a, &d) && d < 250) {
            /* on deck and free: where catapult 1 is */
            snprintf(buf, sizeof buf, "TAXI ONTO CATAPULT 1: %.0f M", d);
            gfx_text_c(SCREEN_W / 2, y0, 14, RGBA(255, 210, 120, 235), buf);
            double cx, cz;
            to_world(CAT_X, CAT_Z0, &cx, &cz);
            float px, py;
            if (weapons_to_screen(cx, DECK_Y + 0.3, cz, &px, &py)) {
                u32 col = RGBA(255, 210, 120, 235);
                gfx_line(px - 8, py - 8, px, py, 2, col);
                gfx_line(px + 8, py - 8, px, py, 2, col);
            }
            return;
        }
    }
    /* the ship's place, when it's out of sight */
    float sx, sy;
    double dx = C.x - a->x, dz = C.z - a->z;
    float dist = (float)sqrt(dx * dx + dz * dz);
    if (dist > 1500 && weapons_to_screen(C.x, DECK_Y + 20, C.z, &sx, &sy)) {
        u32 col = RGBA(120, 220, 255, 235);
        float r = 9;
        gfx_line(sx - r, sy, sx, sy + r, 1.6f, col);
        gfx_line(sx, sy + r, sx + r, sy, 1.6f, col);
        gfx_line(sx - r, sy, sx + r, sy, 1.6f, col);
        if (G.set.units == 0) snprintf(buf, sizeof buf, "CARRIER %.1f NM", dist / 1852.0f);
        else snprintf(buf, sizeof buf, "CARRIER %.1f KM", dist / 1000.0f);
        gfx_text_c(sx, sy + r + 2, 11, col, buf);
    }
    float ball, lu, d;
    if (!carrier_approach(a, &ball, &lu, &d) || d > 3000) return;
    /* the lens (on the left, clear of the other boxes): a column of cells with the ball on it,
       a row of green datum lights across its middle */
    float lx = 82, ly = cockpit ? 300 : 250, cell = 11;
    gfx_rect(lx - 9, ly - cell * 2.6f - 2, 18, cell * 5.2f + 4, RGBA(0, 0, 0, 130));
    for (int i = 1; i <= 4; i++) {
        gfx_rect(lx - 12 - i * 9, ly - 1.5f, 6, 3, RGBA(90, 255, 120, 230));
        gfx_rect(lx + 6 + i * 9, ly - 1.5f, 6, 3, RGBA(90, 255, 120, 230));
    }
    float b = fmaxf(-2.6f, fminf(2.6f, ball));
    u32 bc = b < -1.6f ? RGBA(255, 60, 40, 255) : RGBA(255, 190, 60, 255);
    gfx_circle(lx, ly - b * cell, 5, bc);
    const char *call = ball > 1.0f ? "HIGH" : ball < -1.6f ? "LOW - POWER!" : ball < -0.6f ? "A LITTLE LOW" : ball > 0.4f ? "A LITTLE HIGH" : "ON THE BALL";
    gfx_text_c(lx, ly + cell * 2.5f + 6, 11, fabsf(ball) < 0.6f ? RGBA(110, 255, 140, 235) : RGBA(255, 200, 90, 235), call);
    if (fabsf(lu) > 3) {
        snprintf(buf, sizeof buf, "LINE UP %s %d M", lu > 0 ? "LEFT" : "RIGHT", (int)fabsf(lu));
        gfx_text_c(lx, ly + cell * 2.5f + 20, 11, RGBA(255, 200, 90, 235), buf);
    }
    if (!carrier_hook_down()) gfx_text_c(lx, ly + cell * 2.5f + 34, 11, RGBA(255, 120, 100, 235), "HOOK UP");
    else if (!a->gear_down) gfx_text_c(lx, ly + cell * 2.5f + 34, 11, RGBA(255, 120, 100, 235), "GEAR UP");
}

/* ------------------------------------------------------------------ the drawing */

static void deck_top(Mesh *m, float y, u32 col)
{
    /* a fan from the middle (the outline has no deep dents, so the fan stays inside it) */
    float up[3] = {0, 1, 0};
    int c = mesh_vert(m, 0, y, 0, up, 0, 0, col);
    int first = -1, prev = -1;
    for (int i = 0; i < NDECK; i++) {
        int v = mesh_vert(m, DECK[i][0], y, DECK[i][1], up, 0, 0, col);
        if (prev >= 0) mesh_tri(m, c, v, prev);
        else first = v;
        prev = v;
    }
    mesh_tri(m, c, first, prev);
}

static void deck_edge(Mesh *m, float y0, float y1, u32 col)
{
    float mid[3] = {0, (y0 + y1) * 0.5f, 0};
    for (int i = 0; i < NDECK; i++) {
        int j = (i + 1) % NDECK;
        float p0[3] = {DECK[i][0], y1, DECK[i][1]}, p1[3] = {DECK[j][0], y1, DECK[j][1]};
        float p2[3] = {DECK[j][0], y0, DECK[j][1]}, p3[3] = {DECK[i][0], y0, DECK[i][1]};
        mesh_quad(m, p0, p1, p2, p3, mid, NULL, col);
    }
}

/* a flat stripe painted on the deck from (x0, z0) to (x1, z1) */
static void stripe(Mesh *m, float x0, float z0, float x1, float z1, float w, u32 col)
{
    float dx = x1 - x0, dz = z1 - z0, l = sqrtf(dx * dx + dz * dz);
    if (l < 0.01f) return;
    float nx = -dz / l * w * 0.5f, nz = dx / l * w * 0.5f, y = DECK_Y + 0.06f;
    float p0[3] = {x0 + nx, y, z0 + nz}, p1[3] = {x1 + nx, y, z1 + nz};
    float p2[3] = {x1 - nx, y, z1 - nz}, p3[3] = {x0 - nx, y, z0 - nz};
    float below[3] = {(x0 + x1) * 0.5f, y - 5, (z0 + z1) * 0.5f};
    mesh_quad(m, p0, p1, p2, p3, below, NULL, col);
}

static void land_stripe(Mesh *m, float s0, float l0, float s1, float l1, float w, u32 col)
{
    float x0, z0, x1, z1;
    land_point(s0, l0, &x0, &z0);
    land_point(s1, l1, &x1, &z1);
    stripe(m, x0, z0, x1, z1, w, col);
}

static void build_hull(Mesh *m, int sides)
{
    /* below the deck: a grey hull, narrow at the bow, wider at the waterline aft, flared to the deck */
    static const float z[7] = {-166, -150, -100, 0, 80, 135, 166};
    static const float y[7] = {9.5f, 9.0f, 8.5f, 8.5f, 8.5f, 9.5f, 11.0f};
    static const float rx[7] = {16, 18, 19.5f, 20, 19, 13, 3};
    static const float ry[7] = {8.5f, 9.5f, 10.5f, 10.5f, 10.5f, 9.5f, 7.5f};
    mesh_tube(m, 7, z, y, rx, ry, sides, 0, RGB(92, 98, 106), NULL, 1);
    /* the deck's own thickness and its overhangs */
    deck_edge(m, DECK_Y - 1.6f, DECK_Y, RGB(84, 90, 98));
}

static void build_island(Mesh *m, int detail)
{
    u32 g = RGB(118, 124, 132), d = RGB(40, 46, 54);
    mesh_box(m, 30, DECK_Y + 6, -30, 5, 6, 16, g);            /* the island's base */
    mesh_box(m, 30, DECK_Y + 15, -34, 4.2f, 3, 11, g);        /* the bridge decks */
    mesh_box(m, 30, DECK_Y + 20, -36, 3.6f, 2, 8, g);
    mesh_box(m, 30, DECK_Y + 26, -37, 1.0f, 4, 1.0f, g);      /* the mast */
    if (detail) {
        mesh_box(m, 30, DECK_Y + 15.6f, -22.9f, 4.25f, 1.0f, 0.1f, d);   /* the bridge windows */
        mesh_box(m, 30, DECK_Y + 20.4f, -27.9f, 3.65f, 0.7f, 0.1f, d);
        mesh_box(m, 30, DECK_Y + 30.5f, -37, 3.5f, 0.3f, 0.3f, g);       /* the yardarm */
        mesh_box(m, 30, DECK_Y + 23, -30, 2.2f, 1.2f, 0.2f, RGB(150, 156, 162));   /* the radar face */
        mesh_box(m, 30.1f, DECK_Y + 9, -14.05f, 4.0f, 1.6f, 0.05f, RGB(236, 236, 236));   /* the hull number board */
        /* the landing lens on the port edge, beside the wires */
        float lx, lz;
        land_point(120, -18, &lx, &lz);
        mesh_box(m, -36, DECK_Y + 1.4f, -76, 0.6f, 1.4f, 0.6f, RGB(60, 64, 70));
        mesh_box(m, -36, DECK_Y + 2.4f, -75.4f, 1.8f, 0.6f, 0.05f, RGB(255, 170, 40));
        mesh_glow_last(m, 4);
        (void)lx; (void)lz;
        /* the jet blast deflector behind catapult 1, lying flat */
        mesh_box(m, CAT_X, DECK_Y + 0.15f, CAT_Z0 - 14, 6, 0.15f, 2, RGB(70, 72, 76));
    }
}

static void build_marks(Mesh *m)
{
    u32 w = RGB(220, 222, 220), y = RGB(222, 190, 60), dark = RGB(48, 50, 54), red = RGB(200, 60, 50);
    /* the landing area: edge lines, the dashed centre line and the foul lines */
    land_stripe(m, 0, -15, 230, -15, 0.5f, w);
    land_stripe(m, 0, 15, 200, 15, 0.5f, w);
    for (float s = 6; s < 220; s += 18) land_stripe(m, s, 0, s + 9, 0, 0.6f, w);
    land_stripe(m, 0, 15.5f, 200, 15.5f, 0.35f, y);
    /* the round-down at the stern: red and white */
    stripe(m, -18, -165.5f, 20, -165.5f, 1.0f, red);
    /* the wires, with their sheaves */
    for (int k = 0; k < CARRIER_WIRES; k++) {
        land_stripe(m, WIRE_S[k], -WIRE_HALF, WIRE_S[k], WIRE_HALF, 0.12f, RGB(30, 30, 30));
        float x, z;
        land_point(WIRE_S[k], -WIRE_HALF - 0.6f, &x, &z);
        mesh_box(m, x, DECK_Y + 0.15f, z, 0.6f, 0.15f, 0.6f, y);
        land_point(WIRE_S[k], WIRE_HALF + 0.6f, &x, &z);
        mesh_box(m, x, DECK_Y + 0.15f, z, 0.6f, 0.15f, 0.6f, y);
    }
    /* the catapult tracks, and catapult 2 beside it */
    stripe(m, CAT_X, CAT_Z0 - 2, CAT_X, CAT_Z1 + 6, 0.5f, dark);
    stripe(m, -8, CAT_Z0 + 4, -8, CAT_Z1 + 6, 0.5f, dark);
    stripe(m, CAT_X - 3.5f, CAT_Z0 - 4, CAT_X - 3.5f, CAT_Z1, 0.18f, y);
    stripe(m, CAT_X + 3.5f, CAT_Z0 - 4, CAT_X + 3.5f, CAT_Z1, 0.18f, y);
    /* the four lifts' outlines and the hull number on the bow */
    stripe(m, 24, -2, 24, 18, 0.25f, y);
    stripe(m, 24, 64, 24, 84, 0.25f, y);
    stripe(m, -42, -18, -42, 2, 0.25f, y);
    for (int k = 0; k < 2; k++) stripe(m, -6 + k * 5, 128, -6 + k * 5, 142, 1.2f, w);
}

static void build(void)
{
    mesh_init(&g_near, NULL, 0);
    mesh_init(&g_far, NULL, 0);
    float up[3] = {0, 1, 0};
    (void)up;
    /* close by */
    build_hull(&g_near, 10);
    deck_top(&g_near, DECK_Y, RGB(66, 68, 72));
    build_island(&g_near, 1);
    build_marks(&g_near);
    /* far off */
    build_hull(&g_far, 6);
    deck_top(&g_far, DECK_Y, RGB(70, 72, 76));
    build_island(&g_far, 0);
    g_built = 1;
}

int carrier_tris(void)
{
    if (!g_built) build();
    return g_near.ni / 3;
}

/* jets parked by the island, their wings spread */
static const float PARK[][3] = {{14, -98, 0.4f}, {14, -118, 0.4f}, {-28, 92, 2.7f}};

void carrier_draw(void)
{
    if (!C.on) return;
    const R3DCam *cam = r3d_camera();
    double dx = cam->x - C.x, dz = cam->z - C.z;
    double d2 = dx * dx + dz * dz;
    if (d2 > 30000.0 * 30000.0) return;
    if (!g_built) build();
    Xform xf;
    xf_identity(&xf);
    xf.x = C.x; xf.y = 0; xf.z = C.z;
    rot_from_hpb(xf.rot, C.hdg, 0, 0);
    int near = d2 < 4000.0 * 4000.0;
    mesh_draw(near ? &g_near : &g_far, &xf);
    if (!near) return;
    /* the parked jets (the far-away model, a few hundred triangles each) */
    if (d2 < 2500.0 * 2500.0) {
        Aircraft p;
        memset(&p, 0, sizeof p);
        p.type = PLANE_F18;
        p.gear = 1; p.gear_down = 1;
        for (int i = 0; i < (int)(sizeof PARK / sizeof PARK[0]); i++) {
            double px, pz;
            to_world(PARK[i][0], PARK[i][1], &px, &pz);
            Xform t;
            xf_identity(&t);
            t.x = px; t.y = DECK_Y + PLANES[PLANE_F18].gear_h; t.z = pz;
            rot_from_hpb(t.rot, C.hdg + PARK[i][2], 0, 0);
            const PlaneModel *pm = model_plane_far(PLANE_F18);
            mesh_draw(&pm->fus, &t);
            mesh_draw(&pm->wing, &t);
            mesh_draw(&pm->elev, &t);
            mesh_draw(&pm->rud, &t);
            mesh_draw(&pm->gear, &t);
        }
    }
    /* deck lights at night: the landing area's edges and centre line, and the drop lights at the stern */
    if (SL.night > 0.3f) {
        int k = (int)(230 * SL.night);
        for (float s = 0; s <= 200; s += 25)
            for (int side = -1; side <= 1; side++) {
                float x, z;
                land_point(s, side * 15.0f, &x, &z);
                double wx, wz;
                to_world(x, z, &wx, &wz);
                if (side == 0) model_glow(wx, DECK_Y + 0.3, wz, 0.45f, k, k, k * 9 / 10);
                else model_glow(wx, DECK_Y + 0.3, wz, 0.4f, k * 9 / 10, k * 8 / 10, k / 3);
            }
        for (int i = 0; i < 5; i++) {
            double wx, wz;
            to_world(LAND_O[0], LAND_O[1] - 2 - i * 3, &wx, &wz);
            model_glow(wx, DECK_Y - 1.5 - i * 2.2, wz, 0.45f, k, k * 7 / 10, k / 4);
        }
        double wx, wz;
        to_world(30, -37, &wx, &wz);
        model_glow(wx, DECK_Y + 31, wz, 0.6f, k, k / 6, k / 8);
    }
}
