/* tanker.c - Shell 1 and its refuelling boom (see tanker.h).
 *
 * The tanker is flown simply: straight and level at its speed, drifting with the wind like your jet
 * does, and turning round a racetrack only while you are far away. The boom hangs from a hinge under
 * the tail. It has three numbers: how far down it points (elevation), how far to the side (azimuth)
 * and how long it is. Out of contact the boom operator holds it up out of the way, then follows your
 * receptacle once you are under it. After you have held steady in the box for a moment it goes in.
 * In contact a gentle hand keeps you close (on a thumb stick, holding a jet to a metre is hard),
 * but a big push of the stick or throttle still takes you out of the limits and off the boom.
 * Drawn with three small meshes (about 400 triangles). */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "tanker.h"
#include "game.h"
#include "campaign.h"
#include "weapons.h"
#include "audio.h"
#include "scene.h"
#include "mesh.h"
#include "model.h"
#include "env.h"
#include "planes.h"

#define TK_SPEED 120.0f         /* m/s through the air (about 235 knots) */
#define TK_TURN 0.045f          /* radians a second in its racetrack turns (about a 2.7 km circle) */
#define TK_LEG 150.0f           /* seconds on each straight leg of the racetrack */
#define FLOW 30.0f              /* kg of fuel a second down the boom */
#define DEG 0.0174533f

/* the boom's hinge under the tail, in the tanker's own space (x right, y up, z forward) */
static const float HINGE[3] = {0, -1.9f, -14.5f};
#define BOOM_FIXED 9.0f         /* the outer tube */
#define BOOM_IN 7.0f            /* the tube that slides out of it */
/* where the boom is when you are in contact in the middle of the limits */
#define C_EL (30.0f * DEG)
#define C_LEN 14.0f
/* the limits: out of these in contact, the boom comes out */
#define L_EL0 (19.0f * DEG)
#define L_EL1 (41.0f * DEG)
#define L_AZ (16.0f * DEG)
#define L_LEN0 10.4f
#define L_LEN1 18.8f
/* the box you hold in for the boom to go in */
#define BOX_X 2.2f
#define BOX_Y 1.8f
#define BOX_Z 2.8f
#define BOX_V 2.0f              /* m/s: steadier than this */
#define BOX_T 1.2f              /* s held there */
#define BREAK_V 4.5f            /* m/s: faster than this in contact and it comes out */
/* the receptacle on the A-10's nose, in front of the windscreen, in the jet's own space */
static const float RECEPT[3] = {0, 1.62f, 7.0f};

static struct {
    int on;
    double x, y, z;
    float hdg, bank, leg_t, turn_left;      /* turn_left: radians still to turn (0 straight) */
    float v[3];
    /* the boom */
    float el, az, len;
    int contact, contacts, disconnects;
    float steady_t, cool_t, given, full_t;
    int said_near, said_pre, said_full, door;
    float err[3], closure;                  /* how far the receptacle is from the box (tanker space) */
    float dist;                             /* metres from your jet */
} K;

static Mesh m_tanker, m_boom, m_boom_in, m_door;
static int built;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static int jet_flying(void)
{
    const Aircraft *a = &G.ac;
    return !a->crashed && !a->on_ground && G.ac.type == PLANE_A10 && G.mode != M_EJECT;
}

static void say(const char *s) { campaign_say("Shell 1", s); }

/* ------------------------------------------------------------------ the model */

static void build(void)
{
    built = 1;
    u32 grey = RGB(150, 156, 160), dark = RGB(62, 66, 70), belly = RGB(172, 176, 180);
    u32 glass = RGB(34, 48, 64), eng = RGB(118, 122, 126), mark = RGB(40, 70, 140);
    Mesh *m = &m_tanker;
    mesh_init(m, NULL, 0);
    /* the body, 41 m from the nose to the tail cone */
    static const float z[7] = {20.0f, 18.4f, 15.0f, 0.0f, -11.0f, -17.5f, -21.0f};
    static const float y[7] = {-0.4f, -0.15f, 0, 0, 0.1f, 0.55f, 1.0f};
    static const float rx[7] = {0.35f, 1.35f, 1.95f, 1.95f, 1.85f, 1.1f, 0.35f};
    static const float ry[7] = {0.35f, 1.4f, 2.05f, 2.05f, 1.95f, 1.2f, 0.4f};
    mesh_tube(m, 7, z, y, rx, ry, 8, 0, grey, NULL, 1);
    mesh_box(m, 0, -1.55f, 0, 1.25f, 0.45f, 9.0f, belly);           /* the belly fairing over the wing */
    mesh_box(m, 0, 0.95f, 18.0f, 1.05f, 0.42f, 0.9f, glass);        /* the cockpit windows */
    mesh_box(m, 0, 1.3f, 5.0f, 0.5f, 0.05f, 9.0f, mark);            /* a blue band along the top */
    mesh_box(m, 0, -1.55f, -14.0f, 0.55f, 0.4f, 1.6f, dark);        /* the boom's fairing under the tail */
    for (int s = -1; s <= 1; s += 2) {
        /* swept wings, low on the body, rising to the tips */
        float w[4][3] = {{s * 1.8f, -1.3f, 5.0f}, {s * 1.8f, -1.3f, -4.6f}, {s * 19.8f, -0.1f, -11.0f}, {s * 19.8f, -0.1f, -8.6f}};
        float off[3] = {0, 0.3f, 0};
        mesh_slab(m, w, off, grey);
        /* four engines in pods hung forward of the wing */
        for (int e = 0; e < 2; e++) {
            float ex = s * (e ? 13.2f : 7.2f), ez = e ? -2.8f : 1.6f, ey = e ? -1.95f : -2.6f;
            mesh_box(m, ex, ey, ez, 0.78f, 0.78f, 2.5f, eng);
            mesh_box(m, ex, ey, ez + 2.52f, 0.56f, 0.56f, 0.05f, dark);   /* the intake */
            mesh_box(m, ex, ey + 0.95f, ez - 1.2f, 0.12f, 0.35f, 1.4f, grey);   /* the pylon */
        }
        /* the tail planes */
        float t[4][3] = {{s * 0.8f, 0.6f, -15.6f}, {s * 0.8f, 0.6f, -19.6f}, {s * 7.4f, 0.8f, -21.6f}, {s * 7.4f, 0.8f, -19.8f}};
        float to[3] = {0, 0.22f, 0};
        mesh_slab(m, t, to, grey);
    }
    /* the fin, tall and swept */
    float fin[4][3] = {{-0.12f, 1.2f, -12.6f}, {-0.12f, 1.2f, -20.4f}, {-0.12f, 11.0f, -22.6f}, {-0.12f, 11.0f, -19.4f}};
    float fo[3] = {0.24f, 0, 0};
    mesh_slab(m, fin, fo, grey);
    mesh_box(m, 0, 8.5f, -20.4f, 0.14f, 0.9f, 1.3f, mark);          /* a blue band on the fin */

    /* the boom: built along +z from its hinge */
    m = &m_boom;
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0, BOOM_FIXED * 0.5f, 0.32f, 0.32f, BOOM_FIXED * 0.5f, grey);
    mesh_box(m, 0, 0, 0.4f, 0.45f, 0.45f, 0.4f, dark);                /* the hinge */
    for (int s = -1; s <= 1; s += 2) {   /* the two little wings the operator steers it with, in a V */
        float r[4][3] = {{s * 0.3f, 0.1f, 6.8f}, {s * 0.3f, 0.1f, 5.6f}, {s * 2.0f, 1.0f, 5.9f}, {s * 2.0f, 1.0f, 6.5f}};
        float ro[3] = {0, 0.07f, 0};
        mesh_slab(m, r, ro, grey);
    }
    m = &m_boom_in;
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0, -BOOM_IN * 0.5f, 0.17f, 0.17f, BOOM_IN * 0.5f, belly);
    mesh_box(m, 0, 0, -0.15f, 0.12f, 0.12f, 0.15f, dark);             /* the nozzle */
    /* the receptacle's door on the jet, open: a flap tilted up, and the dark slot behind it */
    m = &m_door;
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, -0.02f, 0, 0.09f, 0.02f, 0.2f, RGB(30, 30, 32));
    mesh_box(m, 0, 0.06f, 0.22f, 0.1f, 0.07f, 0.02f, RGB(120, 124, 126));
}

/* ------------------------------------------------------------------ where things are */

static void tk_rot(float *rot) { rot_from_hpb(rot, K.hdg, 0, K.bank); }

/* tanker space to the world, and back */
static void to_world(const float *rot, const float *l, double *w)
{
    for (int k = 0; k < 3; k++) w[k] = (k == 0 ? K.x : k == 1 ? K.y : K.z) + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
}

static void to_local(const float *rot, const double *w, float *l)
{
    float d[3] = {(float)(w[0] - K.x), (float)(w[1] - K.y), (float)(w[2] - K.z)};
    for (int k = 0; k < 3; k++) l[k] = rot[k * 3] * d[0] + rot[k * 3 + 1] * d[1] + rot[k * 3 + 2] * d[2];
}

/* the receptacle on your jet, in the world */
static void receptacle(double *w)
{
    const Aircraft *a = &G.ac;
    w[0] = a->x + a->rot[0] * RECEPT[0] + a->rot[3] * RECEPT[1] + a->rot[6] * RECEPT[2];
    w[1] = a->y + a->rot[1] * RECEPT[0] + a->rot[4] * RECEPT[1] + a->rot[7] * RECEPT[2];
    w[2] = a->z + a->rot[2] * RECEPT[0] + a->rot[5] * RECEPT[1] + a->rot[8] * RECEPT[2];
}

/* the boom's direction in tanker space for an elevation (down from level) and azimuth (to the right) */
static void boom_dir(float el, float az, float *d)
{
    d[0] = sinf(az) * cosf(el);
    d[1] = -sinf(el);
    d[2] = -cosf(az) * cosf(el);
}

/* the middle of the box: where the receptacle sits with the boom in the middle of its limits */
static void box_mid(float *l)
{
    float d[3];
    boom_dir(C_EL, 0, d);
    for (int k = 0; k < 3; k++) l[k] = HINGE[k] + d[k] * C_LEN;
}

/* ------------------------------------------------------------------ calling it */

void tanker_reset(void) { memset(&K, 0, sizeof K); }

void tanker_place(double x, double y, double z, float hdg)
{
    memset(&K, 0, sizeof K);
    K.on = 1;
    K.x = x; K.y = y; K.z = z;
    K.hdg = hdg;
    K.el = 22 * DEG; K.len = 10;
    K.v[0] = sinf(hdg) * TK_SPEED;
    K.v[2] = cosf(hdg) * TK_SPEED;
}

int tanker_call(void)
{
    const Aircraft *a = &G.ac;
    if (!jet_flying()) return 0;
    if (K.on && K.dist < 20000) return 2;
    /* in front of you, a little to the side, flying your way at your height (not too low or high) */
    float h = atan2f(a->rot[6], a->rot[8]);
    double x = a->x + sinf(h) * 5000 + cosf(h) * 300, z = a->z + cosf(h) * 5000 - sinf(h) * 300;
    double y = a->y;
    double floor_y = scene_ground(x, z) + 1200;
    if (y < floor_y) y = floor_y;
    if (y < 1500) y = 1500;
    if (y > 6000) y = 6000;
    tanker_place(x, y, z, h);
    K.dist = 5000;
    return 1;
}

int tanker_state(void)
{
    if (!K.on) return TK_OFF;
    if (K.contact) return TK_CONTACT;
    if (K.steady_t > 0) return TK_PRE;
    return K.dist < 400 ? TK_NEAR : TK_FAR;
}

float tanker_given(void) { return K.given; }
int tanker_contacts(void) { return K.contacts; }
int tanker_disconnects(void) { return K.disconnects; }

int tanker_info(double *p, float *v, float *hdg)
{
    if (!K.on) return 0;
    if (p) { p[0] = K.x; p[1] = K.y; p[2] = K.z; }
    if (v) memcpy(v, K.v, sizeof K.v);
    if (hdg) *hdg = K.hdg;
    return 1;
}

int tanker_contact_spot(double *p)
{
    if (!K.on) return 0;
    float rot[9], l[3];
    tk_rot(rot);
    box_mid(l);
    double w[3];
    to_world(rot, l, w);
    const Aircraft *a = &G.ac;
    for (int k = 0; k < 3; k++) p[k] = w[k] - (a->rot[k] * RECEPT[0] + a->rot[3 + k] * RECEPT[1] + a->rot[6 + k] * RECEPT[2]);
    return 1;
}

/* ------------------------------------------------------------------ flying it */

/* fuel down the boom: the jet's own tanks first, then the drop tanks */
static float take_fuel(float kg)
{
    Aircraft *a = &G.ac;
    float int_max = PLANES[a->type].fuel_max;
    float ext_cap = ac_fuel_max(a) - int_max;
    float int_room = fmaxf(0, int_max - ac_fuel_int(a)), ext_room = fmaxf(0, ext_cap - ac_fuel_ext(a));
    float to_int = fminf(kg, int_room), to_ext = fminf(kg - to_int, ext_room);
    a->fuel += to_int + to_ext;
    if (!a->ext_feed) a->ext_hold += to_ext;
    if (to_int + to_ext > 0) { a->fuel_out = 0; G.low_fuel_warned = 0; }
    return to_int + to_ext;
}

static void disconnect(const char *why)
{
    K.contact = 0;
    K.disconnects++;
    K.steady_t = 0;
    K.cool_t = 3.0f;
    audio_play(SND_GEAR_LOCK, 0.7f, 1.25f);
    say(why);
}

static void fly(float dt)
{
    /* turn round the racetrack only while you are far away; finish a turn quickly once you come */
    if (K.turn_left > 0) {
        float rate = K.dist < 8000 ? TK_TURN * 2 : TK_TURN;
        float t = fminf(K.turn_left, rate * dt);
        K.hdg += t;
        K.turn_left -= t;
        K.bank = 22 * DEG * (rate / TK_TURN > 1.5f ? 1.4f : 1.0f);
        if (K.turn_left <= 0) { K.turn_left = 0; K.leg_t = 0; }
    } else {
        K.bank *= fmaxf(0, 1 - dt * 1.5f);
        K.leg_t += dt;
        if (K.leg_t > TK_LEG && K.dist > 12000) K.turn_left = 3.14159f;
    }
    if (K.hdg > 6.28318f) K.hdg -= 6.28318f;
    /* it flies through the air like you do: the wind moves it */
    float wx = 0, wz = 0;
    double gy = scene_ground(K.x, K.z);
    env_wind(&G.env, K.x, K.z, K.y, K.y - gy, &wx, &wz);
    K.v[0] = sinf(K.hdg) * TK_SPEED + wx;
    K.v[2] = cosf(K.hdg) * TK_SPEED + wz;
    /* climb over high ground ahead */
    double ahead = scene_ground(K.x + sinf(K.hdg) * 3000, K.z + cosf(K.hdg) * 3000);
    double floor_y = fmax(gy, ahead) + 900;
    K.v[1] = K.y < floor_y ? 8.0f : 0.0f;
    K.x += K.v[0] * dt; K.y += K.v[1] * dt; K.z += K.v[2] * dt;
}

void tanker_update(float dt)
{
    if (!K.on || dt <= 0) return;
    Aircraft *a = &G.ac;
    if (!jet_flying()) {
        /* you landed, crashed or got out: Shell 1 goes home */
        if (K.contact) K.contact = 0;
        if (a->crashed || G.mode == M_EJECT || a->on_ground) { K.on = 0; return; }
    }
    fly(dt);
    float rot[9];
    tk_rot(rot);
    double rec[3];
    receptacle(rec);
    float l[3];
    to_local(rot, rec, l);
    K.dist = (float)sqrt((a->x - K.x) * (a->x - K.x) + (a->y - K.y) * (a->y - K.y) + (a->z - K.z) * (a->z - K.z));
    if (K.dist > 80000) { K.on = 0; return; }

    /* where the receptacle is from the hinge: the boom's numbers to reach it */
    float hl[3] = {l[0] - HINGE[0], l[1] - HINGE[1], l[2] - HINGE[2]};
    float len = sqrtf(hl[0] * hl[0] + hl[1] * hl[1] + hl[2] * hl[2]);
    float el = asinf(clampf(-hl[1] / fmaxf(len, 0.1f), -1, 1)), az = atan2f(hl[0], -hl[2]);
    int in_limits = len > L_LEN0 && len < L_LEN1 && el > L_EL0 && el < L_EL1 && fabsf(az) < L_AZ;
    /* how fast you move against the tanker */
    float rv[3] = {a->vel[0] - K.v[0], a->vel[1] - K.v[1], a->vel[2] - K.v[2]};
    float rspd = sqrtf(rv[0] * rv[0] + rv[1] * rv[1] + rv[2] * rv[2]);
    float mid[3];
    box_mid(mid);
    for (int k = 0; k < 3; k++) K.err[k] = mid[k] - l[k];
    /* closing on the box: positive if you move toward it */
    float el_d = sqrtf(K.err[0] * K.err[0] + K.err[1] * K.err[1] + K.err[2] * K.err[2]);
    float rvl[3];
    for (int k = 0; k < 3; k++) rvl[k] = rot[k * 3] * rv[0] + rot[k * 3 + 1] * rv[1] + rot[k * 3 + 2] * rv[2];
    K.closure = el_d > 0.3f ? (rvl[0] * K.err[0] + rvl[1] * K.err[1] + rvl[2] * K.err[2]) / el_d : 0;

    if (!K.said_near && K.dist < 1500 && jet_flying()) {
        K.said_near = 1;
        say("Warthog 1, Shell 1, cleared to pre-contact. Boom is ready.");
        toast(RGB(150, 220, 255), "Fly into the box under the boom: the HUD and the lights under Shell 1 show the way");
    }
    if (K.cool_t > 0) K.cool_t -= dt;

    /* the boom operator */
    float want_el = 22 * DEG, want_az = 0, want_len = 10.0f;
    int under = l[2] < -16 && l[2] > -70 && fabsf(l[0]) < 25 && l[1] < -2;
    if (K.contact) { want_el = el; want_az = az; want_len = len; }
    else if (under && in_limits) { want_el = el; want_az = az; want_len = fmaxf(L_LEN0, len - 1.4f); }
    else if (under) { want_el = clampf(el, L_EL0, L_EL1); want_az = clampf(az, -L_AZ, L_AZ); want_len = 11.0f; }
    float slew = K.contact ? 10.0f : 0.5f * dt;     /* radians this step */
    K.el += clampf(want_el - K.el, -slew, slew);
    K.az += clampf(want_az - K.az, -slew, slew);
    float ext = K.contact ? 100.0f : 3.0f * dt;
    K.len += clampf(want_len - K.len, -ext, ext);

    int in_box = fabsf(K.err[0]) < BOX_X && fabsf(K.err[1]) < BOX_Y && fabsf(K.err[2]) < BOX_Z && rspd < BOX_V;
    if (K.contact) {
        if (!jet_flying()) { K.contact = 0; return; }
        if (!in_limits) { disconnect("Disconnect. You went outside the limits."); return; }
        if (rspd > BREAK_V) { disconnect("Disconnect. Too much movement there."); return; }
        /* the gentle hand: ease your speed toward the tanker's, and back toward the middle of the box */
        double mw[3];
        to_world(rot, mid, mw);
        float k = fminf(1.0f, 1.6f * dt);
        for (int i = 0; i < 3; i++) {
            float want = K.v[i] + 0.45f * (float)(mw[i] - rec[i]);
            a->vel[i] += (want - a->vel[i]) * k;
        }
        float got = take_fuel(FLOW * dt);
        K.given += got;
        if (a->fuel >= ac_fuel_max(a) - 2) {   /* the engines burn a little each step: full is near enough */
            K.full_t += dt;
            if (K.full_t > 2.5f) {
                K.said_full = 1;
                disconnect("Warthog 1, you're full. Disconnect. Cleared off, good hunting.");
            }
        } else K.full_t = 0;
    } else {
        if (in_box && in_limits && K.cool_t <= 0 && jet_flying()) {
            K.steady_t += dt;
            if (!K.said_pre) { K.said_pre = 1; say("Stabilized. Hold there."); }
        } else K.steady_t = 0;
        /* held steady and the boom is on the receptacle: in it goes */
        if (K.steady_t > BOX_T && fabsf(K.el - el) < 3 * DEG && fabsf(K.az - az) < 3 * DEG && ac_fuel_max(a) - a->fuel > 5) {
            K.contact = 1;
            K.contacts++;
            K.full_t = 0;
            K.len = len;
            audio_play(SND_GEAR_LOCK, 0.85f, 0.9f);
            say(K.contacts == 1 ? "Contact. Fuel flowing." : "Contact.");
        }
    }
}

/* ------------------------------------------------------------------ drawing */

/* a frame from a forward direction, keeping its up near the tanker's up */
static void frame_from(const float *f, const float *up_hint, float *rot)
{
    float r[3] = {up_hint[1] * f[2] - up_hint[2] * f[1], up_hint[2] * f[0] - up_hint[0] * f[2], up_hint[0] * f[1] - up_hint[1] * f[0]};
    float rl = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (rl < 1e-4f) { r[0] = 1; r[1] = 0; r[2] = 0; rl = 1; }
    for (int k = 0; k < 3; k++) r[k] /= rl;
    float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    for (int k = 0; k < 3; k++) { rot[k] = r[k]; rot[3 + k] = u[k]; rot[6 + k] = f[k]; }
}

/* the replay: just the tanker's body, where it was */
void tanker_draw_at(double x, double y, double z, float hdg)
{
    if (!built) build();
    Xform xf;
    xf.x = x; xf.y = y; xf.z = z;
    rot_from_hpb(xf.rot, hdg, 0, 0);
    mesh_draw(&m_tanker, &xf);
}

void tanker_draw(void)
{
    if (!K.on) return;
    if (!built) build();
    const R3DCam *cam = r3d_camera();
    double dx = K.x - cam->x, dz = K.z - cam->z;
    if (dx * dx + dz * dz > 18000.0 * 18000.0) return;
    Xform xf;
    xf.x = K.x; xf.y = K.y; xf.z = K.z;
    tk_rot(xf.rot);
    mesh_draw(&m_tanker, &xf);
    /* the boom: the outer tube from the hinge, the inner one sliding out to the length */
    float dl[3], dw[3];
    boom_dir(K.el, K.az, dl);
    for (int k = 0; k < 3; k++) dw[k] = xf.rot[k] * dl[0] + xf.rot[3 + k] * dl[1] + xf.rot[6 + k] * dl[2];
    double hw[3];
    to_world(xf.rot, HINGE, hw);
    Xform bx;
    bx.x = hw[0]; bx.y = hw[1]; bx.z = hw[2];
    frame_from(dw, xf.rot + 3, bx.rot);
    mesh_draw(&m_boom, &bx);
    Xform ix = bx;
    ix.x = hw[0] + dw[0] * K.len; ix.y = hw[1] + dw[1] * K.len; ix.z = hw[2] + dw[2] * K.len;
    mesh_draw(&m_boom_in, &ix);

    float t = G.time_real;
    double p[3];
    /* the lights: red on the left wing tip, green on the right, white on the tail, a red beacon */
    float lt[3] = {-19.9f, -0.05f, -10.0f};
    to_world(xf.rot, lt, p); model_glow(p[0], p[1], p[2], 0.8f, 255, 40, 40);
    lt[0] = 19.9f; to_world(xf.rot, lt, p); model_glow(p[0], p[1], p[2], 0.8f, 40, 255, 70);
    float tl[3] = {0, 1.0f, -21.2f};
    to_world(xf.rot, tl, p); model_glow(p[0], p[1], p[2], 0.6f, 255, 255, 240);
    if (fmodf(t, 1.2f) < 0.12f) { float bl[3] = {0, 2.2f, 2.0f}; to_world(xf.rot, bl, p); model_glow(p[0], p[1], p[2], 1.0f, 255, 60, 40); }
    /* the two director light bars under the body: up/down on the left, fore/aft on the right.
     * Three lamps each: the end one lit amber tells you which way to go, the middle green says hold */
    if (K.dist < 250 && !K.contact) {
        for (int bar = 0; bar < 2; bar++) {
            float e = bar == 0 ? K.err[1] : K.err[2];
            float tol = bar == 0 ? BOX_Y * 0.6f : BOX_Z * 0.6f;
            int lit = e > tol ? 0 : e < -tol ? 2 : 1;          /* 0: up / forward, 2: down / back */
            for (int i = 0; i < 3; i++) {
                float ll[3] = {bar == 0 ? -1.2f : 1.2f, -2.05f, 6.0f - i * 1.6f};
                to_world(xf.rot, ll, p);
                if (i == lit) model_glow(p[0], p[1], p[2], 0.55f, i == 1 ? 60 : 255, i == 1 ? 255 : 180, i == 1 ? 90 : 40);
                else model_glow(p[0], p[1], p[2], 0.25f, 90, 90, 90);
            }
        }
    }
    if (K.contact) { double tw[3] = {ix.x, ix.y, ix.z}; model_glow(tw[0], tw[1], tw[2], 0.35f, 120, 255, 140); }
    /* the receptacle door on your nose opens once the tanker is near */
    if (K.dist < 1500 && jet_flying()) {
        const Aircraft *a = &G.ac;
        Xform dx2;
        double rec[3];
        receptacle(rec);
        dx2.x = rec[0]; dx2.y = rec[1]; dx2.z = rec[2];
        memcpy(dx2.rot, a->rot, sizeof dx2.rot);
        mesh_draw(&m_door, &dx2);
    }
}

#define TK_COL RGBA(120, 220, 255, 235)
#define GOOD RGBA(110, 255, 140, 235)
#define ADJ RGBA(255, 200, 90, 235)

void tanker_hud(int cockpit)
{
    if (!K.on || !jet_flying()) return;
    const Aircraft *a = &G.ac;
    char buf[64];
    float sx, sy;
    /* a blue diamond on Shell 1 with how far it is */
    if (K.dist > 120 && weapons_to_screen(K.x, K.y, K.z, &sx, &sy)) {
        float r = 9;
        gfx_line(sx, sy - r, sx + r, sy, 1.6f, TK_COL);
        gfx_line(sx + r, sy, sx, sy + r, 1.6f, TK_COL);
        gfx_line(sx, sy + r, sx - r, sy, 1.6f, TK_COL);
        gfx_line(sx - r, sy, sx, sy - r, 1.6f, TK_COL);
        if (G.set.units == 0) snprintf(buf, sizeof buf, "SHELL 1 %.1f", K.dist / 1852.0);
        else snprintf(buf, sizeof buf, "SHELL 1 %.1f", K.dist / 1000.0);
        gfx_text_c(sx, sy + r + 2, 11, TK_COL, buf);
    }
    float y0 = cockpit ? 166 : 132;
    if (K.contact) {
        snprintf(buf, sizeof buf, "CONTACT   FUEL %d / %d KG", (int)a->fuel, (int)ac_fuel_max(a));
        gfx_text_c(SCREEN_W / 2, y0, 15, GOOD, buf);
        return;
    }
    if (K.dist > 600) {
        /* far off: how much faster than Shell 1 you are, to judge the join */
        float my = sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2]);
        float its = sqrtf(K.v[0] * K.v[0] + K.v[2] * K.v[2]);
        snprintf(buf, sizeof buf, "TANKER  CLOSING %+d KT", (int)lroundf((my - its) * 1.94384f));
        gfx_text_c(SCREEN_W / 2, y0, 13, TK_COL, buf);
        return;
    }
    /* close: which way to the box, in metres */
    char ud[16], fa[16], lr[16];
    snprintf(ud, sizeof ud, "%s %.1f", K.err[1] >= 0 ? "UP" : "DOWN", fabsf(K.err[1]));
    snprintf(fa, sizeof fa, "%s %.1f", K.err[2] >= 0 ? "FWD" : "BACK", fabsf(K.err[2]));
    snprintf(lr, sizeof lr, "%s %.1f", K.err[0] >= 0 ? "RIGHT" : "LEFT", fabsf(K.err[0]));
    float x0 = SCREEN_W / 2.0f;
    gfx_text_c(x0 - 110, y0, 14, fabsf(K.err[1]) < BOX_Y ? GOOD : ADJ, ud);
    gfx_text_c(x0, y0, 14, fabsf(K.err[2]) < BOX_Z ? GOOD : ADJ, fa);
    gfx_text_c(x0 + 110, y0, 14, fabsf(K.err[0]) < BOX_X ? GOOD : ADJ, lr);
    float rv[3] = {a->vel[0] - K.v[0], a->vel[1] - K.v[1], a->vel[2] - K.v[2]};
    float rspd = sqrtf(rv[0] * rv[0] + rv[1] * rv[1] + rv[2] * rv[2]);
    if (K.steady_t > 0) snprintf(buf, sizeof buf, "STABILIZED - HOLD");
    else snprintf(buf, sizeof buf, "CLOSURE %+.1f M/S", K.closure);
    gfx_text_c(x0, y0 + 18, 13, K.steady_t > 0 || rspd < BOX_V ? GOOD : ADJ, buf);
}

void tanker_sounds(float *want, float *pitch)
{
    if (!K.on || G.mode == M_PAUSE) return;
    /* Shell 1's four engines: a low rumble when you are close */
    if (K.dist < 600) {
        float v = 0.4f * (1 - K.dist / 600) * (G.cam_shown == CAM_COCKPIT ? 0.7f : 1.0f);
        if (v > want[SND_MIG]) { want[SND_MIG] = v; pitch[SND_MIG] = 0.6f; }
    }
    if (K.contact && K.full_t <= 0 && G.ac.fuel < ac_fuel_max(&G.ac) - 2) { want[SND_PUMP] = fmaxf(want[SND_PUMP], 0.3f); pitch[SND_PUMP] = 1.25f; }
}
