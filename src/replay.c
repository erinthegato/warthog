/* replay.c - the last sortie, written down while you fly it and played back from outside cameras.
 * See replay.h for what is kept and how the controls work. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "replay.h"
#include "game.h"
#include "model.h"
#include "audio.h"
#include "eject.h"
#include "tanker.h"
#include "weapons.h"
#include "scene.h"

#define MAX_FRAMES 18000          /* 30 minutes at 10 a second, then the rate halves */
#define MAX_RECS 40000            /* things in the air, one line each per sample */
#define MAX_EVENTS 1024
#define MAX_NOW 64                /* things in the air at one time */

typedef struct {
    float x, y, z;                /* from the origin */
    int16_t q[4];                 /* which way it points (a quaternion, x 32767) */
    int16_t v[3];                 /* velocity, 0.1 m/s */
    uint8_t gear, sb, canopy, rpm, flaps;
    int8_t ail, elev, rud;
    uint8_t flags;                /* F_* */
    uint16_t stores;              /* a bit for each pylon that still has something on it */
} Frame;
enum { F_FIRING = 1, F_GROUND = 2, F_CRASHED = 4 };

typedef struct {
    uint16_t f;                   /* the frame it belongs to */
    uint8_t kind, pad;
    uint16_t id;
    int16_t h, p, b;              /* heading, pitch, bank, 1/10000 rad */
    float x, y, z;
} Rec;

typedef struct { float t; int kind, what; float x, y, z; } Event;

static Frame fr[MAX_FRAMES];
static Rec rec[MAX_RECS];
static uint32_t fstart[MAX_FRAMES + 1];
static Event ev[MAX_EVENTS];
static int nf, nr, nev, recording, full_recs;
static float step = 0.1f, acc;
static double ox, oy, oz;
static Aircraft base;             /* the jet as it was at the start (its type and its stores) */

/* watching */
static struct {
    int on, back, paused, speed_i, cam0, cam_shown0, hide;
    float t, look_yaw0, look_pitch0, msg_t;
    char msg[48];
    Aircraft plane;
} P;
static const float SPEEDS[] = {0.25f, 0.5f, 1, 2, 4, 8};
#define N_SPEEDS 6
static const int CAMS[] = {CAM_CHASE, CAM_ORBIT, CAM_FLYBY, CAM_TOWER, CAM_WING, CAM_CINEMA};
static const char *CAM_NAMES[] = {"Chase", "Orbit", "Fly-by", "Tower", "Wing", "Cinema"};
#define N_CAMS 6

/* ---- turning the jet's frame into four numbers and back ---- */
static void rot_to_q(const float *r, float *q)
{
    /* columns: right, up, forward. m[row][col] = r[col * 3 + row] */
    float m00 = r[0], m11 = r[4], m22 = r[8];
    float tr = m00 + m11 + m22;
    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2;
        q[3] = 0.25f * s;
        q[0] = (r[5] - r[7]) / s;
        q[1] = (r[6] - r[2]) / s;
        q[2] = (r[1] - r[3]) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2;
        q[3] = (r[5] - r[7]) / s;
        q[0] = 0.25f * s;
        q[1] = (r[3] + r[1]) / s;
        q[2] = (r[6] + r[2]) / s;
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2;
        q[3] = (r[6] - r[2]) / s;
        q[0] = (r[3] + r[1]) / s;
        q[1] = 0.25f * s;
        q[2] = (r[7] + r[5]) / s;
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2;
        q[3] = (r[1] - r[3]) / s;
        q[0] = (r[6] + r[2]) / s;
        q[1] = (r[7] + r[5]) / s;
        q[2] = 0.25f * s;
    }
}

static void q_to_rot(const float *q, float *r)
{
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float l = sqrtf(x * x + y * y + z * z + w * w);
    if (l < 1e-6f) { memset(r, 0, 9 * sizeof *r); r[0] = r[4] = r[8] = 1; return; }
    x /= l; y /= l; z /= l; w /= l;
    /* m[row][col] -> r[col * 3 + row] */
    r[0] = 1 - 2 * (y * y + z * z); r[3] = 2 * (x * y - z * w);     r[6] = 2 * (x * z + y * w);
    r[1] = 2 * (x * y + z * w);     r[4] = 1 - 2 * (x * x + z * z); r[7] = 2 * (y * z - x * w);
    r[2] = 2 * (x * z - y * w);     r[5] = 2 * (y * z + x * w);     r[8] = 1 - 2 * (x * x + y * y);
}

static int16_t s16(float v, float scale) { v *= scale; return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : lrintf(v)); }
static uint8_t u8f(float v) { v *= 255; return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : lrintf(v)); }
static int8_t s8f(float v) { v *= 127; return (int8_t)(v < -127 ? -127 : v > 127 ? 127 : lrintf(v)); }

/* ---- writing it down ---- */
int replay_recording(void) { return recording; }
int replay_available(void) { return nf >= 10; }
float replay_length(void) { return nf > 1 ? (nf - 1) * step : 0; }
int replay_frames(void) { return nf; }
float replay_step(void) { return step; }
int replay_events(void) { return nev; }
int replay_kills(void) { int n = 0; for (int i = 0; i < nev; i++) n += ev[i].kind == RE_KILL; return n; }

void replay_begin(void)
{
    if (P.on) return;
    nf = nr = nev = 0;
    full_recs = 0;
    step = 0.1f;
    acc = step;                   /* the first sample straight away */
    ox = G.ac.x; oy = G.ac.y; oz = G.ac.z;
    base = G.ac;
    fstart[0] = 0;
    recording = 1;
}

void replay_end(void) { recording = 0; }

/* full: keep every second sample and go on at half the rate */
static void halve(void)
{
    int w = 0, half = nf / 2;
    for (int i = 0; i < half; i++) {
        fr[i] = fr[i * 2];
        uint32_t a = fstart[i * 2], b = fstart[i * 2 + 1];
        fstart[i] = (uint32_t)w;
        for (uint32_t k = a; k < b; k++) { rec[w] = rec[k]; rec[w].f = (uint16_t)i; w++; }
    }
    nf = half;
    nr = w;
    fstart[nf] = (uint32_t)nr;
    step *= 2;
    full_recs = 0;
}

static void sample(void)
{
    if (nf >= MAX_FRAMES) halve();
    const Aircraft *a = &G.ac;
    Frame *f = &fr[nf];
    f->x = (float)(a->x - ox); f->y = (float)(a->y - oy); f->z = (float)(a->z - oz);
    float q[4];
    rot_to_q(a->rot, q);
    for (int k = 0; k < 4; k++) f->q[k] = s16(q[k], 32767);
    for (int k = 0; k < 3; k++) f->v[k] = s16(a->vel[k], 10);
    f->gear = u8f(a->gear); f->sb = u8f(a->spd_brake); f->canopy = u8f(a->canopy); f->rpm = u8f(a->engine_rpm);
    f->flaps = (uint8_t)(a->flaps < 0 ? 0 : a->flaps > 2 ? 2 : a->flaps);
    f->ail = s8f(a->ail); f->elev = s8f(a->elev); f->rud = s8f(a->rud);
    f->flags = (weapons_firing() ? F_FIRING : 0) | (a->on_ground ? F_GROUND : 0) | (a->crashed ? F_CRASHED : 0);
    f->stores = 0;
    for (int k = 0; k < AC_STATIONS && k < 16; k++) if (a->stores[k] != STORE_NONE) f->stores |= (uint16_t)(1u << k);

    fstart[nf] = (uint32_t)nr;
    RObj now[MAX_NOW];
    int n = weapons_replay_objs(now, MAX_NOW);
    n += migs_replay_objs(now + n, MAX_NOW - n);
    double p[3];
    float v[3], h;
    if (n < MAX_NOW && tanker_info(p, v, &h)) {
        RObj *o = &now[n++];
        o->kind = RO_TANKER; o->id = 0; o->x = p[0]; o->y = p[1]; o->z = p[2]; o->hdg = h; o->pitch = 0; o->bank = 0;
    }
    if (n < MAX_NOW && eject_active()) {
        RObj *o = &now[n++];
        o->kind = RO_SEAT; o->id = 0; o->hdg = o->pitch = o->bank = 0;
        eject_pos(&o->x, &o->y, &o->z);
    }
    if (nr + n > MAX_RECS) { full_recs = 1; n = 0; }   /* no room: the jet goes on, the rest stops */
    for (int i = 0; i < n; i++) {
        Rec *r = &rec[nr++];
        r->f = (uint16_t)nf; r->kind = (uint8_t)now[i].kind; r->pad = 0; r->id = (uint16_t)now[i].id;
        r->h = s16(now[i].hdg, 10000.0f / 4); r->p = s16(now[i].pitch, 10000.0f / 4); r->b = s16(now[i].bank, 10000.0f / 4);
        r->x = (float)(now[i].x - ox); r->y = (float)(now[i].y - oy); r->z = (float)(now[i].z - oz);
    }
    nf++;
    fstart[nf] = (uint32_t)nr;
}

void replay_tick(float dt)
{
    if (!recording || dt <= 0) return;
    acc += dt;
    if (acc < step) return;
    acc -= step;
    if (acc > step) acc = 0;
    sample();
}

void replay_event(int kind, int what, double x, double y, double z)
{
    if (!recording || nev >= MAX_EVENTS) return;
    Event *e = &ev[nev++];
    e->t = nf > 0 ? (nf - 1) * step + acc : 0;
    e->kind = kind; e->what = what;
    e->x = (float)(x - ox); e->y = (float)(y - oy); e->z = (float)(z - oz);
}

/* ---- reading it back ---- */
static float clampf_(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

static void frame_at(float t, int *i, float *u)
{
    float f = clampf_(t / step, 0, (float)(nf - 1));
    *i = (int)f;
    if (*i >= nf - 1) { *i = nf > 1 ? nf - 2 : 0; *u = nf > 1 ? 1 : 0; }
    else *u = f - *i;
}

static float lerpf(float a, float b, float u) { return a + (b - a) * u; }

static float lerp_angle(float a, float b, float u)
{
    float d = b - a;
    while (d > 3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    return a + d * u;
}

static void pose_at(float t)
{
    Aircraft *a = &P.plane;
    if (nf < 1) return;
    int i;
    float u;
    frame_at(t, &i, &u);
    const Frame *f0 = &fr[i], *f1 = &fr[i + 1 < nf ? i + 1 : i];
    a->x = ox + lerpf(f0->x, f1->x, u);
    a->y = oy + lerpf(f0->y, f1->y, u);
    a->z = oz + lerpf(f0->z, f1->z, u);
    float q0[4], q1[4], q[4], dot = 0;
    for (int k = 0; k < 4; k++) { q0[k] = f0->q[k] / 32767.0f; q1[k] = f1->q[k] / 32767.0f; dot += q0[k] * q1[k]; }
    if (dot < 0) for (int k = 0; k < 4; k++) q1[k] = -q1[k];
    for (int k = 0; k < 4; k++) q[k] = lerpf(q0[k], q1[k], u);
    q_to_rot(q, a->rot);
    for (int k = 0; k < 3; k++) a->vel[k] = lerpf(f0->v[k], f1->v[k], u) / 10.0f;
    a->gear = lerpf(f0->gear, f1->gear, u) / 255.0f;
    a->gear_down = a->gear > 0.5f;
    a->spd_brake = lerpf(f0->sb, f1->sb, u) / 255.0f;
    a->canopy = lerpf(f0->canopy, f1->canopy, u) / 255.0f;
    a->canopy_open = a->canopy > 0.5f;
    a->engine_rpm = lerpf(f0->rpm, f1->rpm, u) / 255.0f;
    a->flaps = u < 0.5f ? f0->flaps : f1->flaps;
    a->ail = lerpf(f0->ail, f1->ail, u) / 127.0f;
    a->elev = lerpf(f0->elev, f1->elev, u) / 127.0f;
    a->rud = lerpf(f0->rud, f1->rud, u) / 127.0f;
    const Frame *fn = u < 0.5f ? f0 : f1;
    a->on_ground = (fn->flags & F_GROUND) != 0;
    a->crashed = (fn->flags & F_CRASHED) ? CRASH_LANDED : 0;
    for (int k = 0; k < AC_STATIONS; k++) a->stores[k] = (k < 16 && (fn->stores >> k) & 1) ? base.stores[k] : STORE_NONE;
    a->heading = atan2f(a->rot[6], a->rot[8]);
    a->pitch = asinf(clampf_(a->rot[7], -1, 1));
    a->bank = atan2f(-a->rot[1], a->rot[4]);
    a->prop_spin = G.time_real * 40 * a->engine_rpm;
    a->throttle = a->engine_rpm;
}

static void rec_obj(const Rec *r, RObj *o)
{
    o->kind = r->kind; o->id = r->id;
    o->x = ox + r->x; o->y = oy + r->y; o->z = oz + r->z;
    o->hdg = r->h / 2500.0f; o->pitch = r->p / 2500.0f; o->bank = r->b / 2500.0f;
}

int replay_objects_at(float t, RObj *out, int max)
{
    if (nf < 1) return 0;
    int i;
    float u;
    frame_at(t, &i, &u);
    int j = i + 1 < nf ? i + 1 : i;
    if (u > 0.999f) { i = j; u = 0; }
    int n = 0;
    for (uint32_t k = fstart[i]; k < fstart[i + 1] && n < max; k++) {
        const Rec *r = &rec[k];
        RObj *o = &out[n++];
        rec_obj(r, o);
        if (j == i) continue;
        /* the same thing a sample later: slide between the two */
        for (uint32_t m = fstart[j]; m < fstart[j + 1]; m++) {
            const Rec *s = &rec[m];
            if (s->kind != r->kind || (s->id & 0xff) != (r->id & 0xff)) continue;
            RObj b;
            rec_obj(s, &b);
            o->x += (b.x - o->x) * u; o->y += (b.y - o->y) * u; o->z += (b.z - o->z) * u;
            o->hdg = lerp_angle(o->hdg, b.hdg, u);
            o->pitch = lerp_angle(o->pitch, b.pitch, u);
            o->bank = lerp_angle(o->bank, b.bank, u);
            break;
        }
    }
    return n;
}

/* ---- watching ---- */
int replay_alive_then(double x, double z)
{
    for (int i = 0; i < nev; i++) {
        const Event *e = &ev[i];
        if (e->kind != RE_KILL || e->what == RK_MIG || e->t <= P.t) continue;
        if (fabs(ox + e->x - x) < 2 && fabs(oz + e->z - z) < 2) return 1;
    }
    return 0;
}

int replay_watching(void) { return P.on && G.mode == M_REPLAY; }
Aircraft *replay_plane(void) { return &P.plane; }
float replay_time(void) { return P.t; }
int replay_paused(void) { return P.paused; }
float replay_speed(void) { return SPEEDS[P.speed_i]; }

static void set_cam(int c)
{
    G.cam = c;
    G.cam_shown = c == CAM_CINEMA ? CAM_CHASE : c;
    G.cam_t = 0;
    G.spot_ok = 0;
}

void replay_play(int back)
{
    if (!replay_available() || P.on) return;
    replay_end();                 /* nothing new goes in while you watch */
    P.on = 1;
    P.back = back;
    P.paused = 0;
    P.speed_i = 2;
    P.hide = 0;
    P.t = 0;
    P.msg_t = 0;
    P.cam0 = G.cam; P.cam_shown0 = G.cam_shown;
    P.look_yaw0 = G.look_yaw; P.look_pitch0 = G.look_pitch;
    P.plane = base;
    G.look_yaw = 0; G.look_pitch = 0;
    G.orbit_dist = 0;
    G.orbit_yaw = base.heading + 2.4f; G.orbit_pitch = 0.25f;
    int c = G.cam;
    int ok = 0;
    for (int k = 0; k < N_CAMS; k++) ok |= CAMS[k] == c;
    set_cam(ok ? c : CAM_CHASE);
    pose_at(0);
    G.chase_hdg = P.plane.heading;
    G.mode = M_REPLAY;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
}

static void replay_stop(void)
{
    P.on = 0;
    G.cam = P.cam0; G.cam_shown = P.cam_shown0;
    G.look_yaw = P.look_yaw0; G.look_pitch = P.look_pitch0;
    G.orbit_dist = 0;
    G.spot_ok = 0;
    G.mode = P.back;
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
}

void replay_seek(float t)
{
    float len = replay_length();
    float nt = clampf_(t, 0, len);
    if (fabsf(nt - P.t) > 2) G.spot_ok = 0;   /* a jump: the fly-by and tower cameras find a new spot */
    P.t = nt;
    pose_at(P.t);
    if (P.t >= len - 0.01f) P.paused = 1;
}

static void say(const char *s) { snprintf(P.msg, sizeof P.msg, "%s", s); P.msg_t = 1.6f; }

static void next_cam(int dir)
{
    int k = 0;
    for (int i = 0; i < N_CAMS; i++) if (CAMS[i] == G.cam) k = i;
    k = (k + dir + N_CAMS) % N_CAMS;
    set_cam(CAMS[k]);
    char b[40];
    snprintf(b, sizeof b, "Camera: %s", CAM_NAMES[k]);
    say(b);
}

static void change_speed(int dir)
{
    P.speed_i += dir;
    if (P.speed_i < 0) P.speed_i = 0;
    if (P.speed_i >= N_SPEEDS) P.speed_i = N_SPEEDS - 1;
    char b[32];
    float s = SPEEDS[P.speed_i];
    if (s < 1) snprintf(b, sizeof b, "Speed: 1/%d", (int)(1 / s + 0.5f));
    else snprintf(b, sizeof b, "Speed: x%d", (int)s);
    say(b);
}

static void toggle_pause(void)
{
    if (P.paused && P.t >= replay_length() - 0.01f) replay_seek(0);   /* at the end: from the start */
    P.paused = !P.paused;
}

/* the bar at the bottom: where the buttons are */
#define BAR_Y (SCREEN_H - 74)
#define BAR_X0 70.0f
#define BAR_X1 (SCREEN_W - 70.0f)
#define BTN_Y (SCREEN_H - 46)
#define BTN_W 120.0f
static const char *BTN_TEXT[6] = {"-10 s", "Play", "+10 s", "Speed", "Camera", "Back"};
static float btn_x(int i) { return SCREEN_W / 2 - 3 * (BTN_W + 10) + 5 + i * (BTN_W + 10); }

void replay_update(const Input *in, float dt)
{
    if (!P.on) { G.mode = M_FLY; return; }
    if (P.msg_t > 0) P.msg_t -= dt;
    if (in->pressed & (BTN_CIRCLE | BTN_START)) { replay_stop(); return; }
    if (in->pressed & BTN_CROSS) toggle_pause();
    if (in->pressed & BTN_LEFT) replay_seek(P.t - 10);
    if (in->pressed & BTN_RIGHT) replay_seek(P.t + 10);
    if (in->pressed & BTN_UP) change_speed(1);
    if (in->pressed & BTN_DOWN) change_speed(-1);
    if (in->pressed & BTN_SQUARE) next_cam(1);
    if (in->pressed & BTN_TRIANGLE) P.hide = !P.hide;
    if (in->pressed & BTN_L) replay_seek(P.t - 60);
    if (in->pressed & BTN_R) replay_seek(P.t + 60);
    /* the left stick winds through it fast */
    if (fabsf(in->lx) > 0.3f) replay_seek(P.t + in->lx * 40 * dt);
    if (in->tapped) {
        if (in->ty >= BAR_Y - 14 && in->ty <= BAR_Y + 18 && in->tx >= BAR_X0 - 10 && in->tx <= BAR_X1 + 10) {
            replay_seek((in->tx - BAR_X0) / (BAR_X1 - BAR_X0) * replay_length());
        } else if (in->ty >= BTN_Y - 4 && in->ty <= BTN_Y + 34) {
            for (int i = 0; i < 6; i++) {
                if (in->tx < btn_x(i) || in->tx > btn_x(i) + BTN_W) continue;
                if (i == 0) replay_seek(P.t - 10);
                else if (i == 1) toggle_pause();
                else if (i == 2) replay_seek(P.t + 10);
                else if (i == 3) change_speed(P.speed_i >= N_SPEEDS - 1 ? -(N_SPEEDS - 1) : 1);
                else if (i == 4) next_cam(1);
                else { replay_stop(); return; }
            }
        } else P.hide = !P.hide;
    }
    /* the right stick turns the chase or orbit camera */
    float rx = fabsf(in->rx) > 0.15f ? in->rx : 0, ry = fabsf(in->ry) > 0.15f ? in->ry : 0;
    if (G.cam_shown == CAM_ORBIT) {
        G.orbit_yaw += rx * 1.5f * dt;
        G.orbit_pitch = clampf_(G.orbit_pitch - ry * 1.0f * dt, -0.3f, 1.3f);
        if (rx == 0 && !P.paused) G.orbit_yaw += dt * 0.12f;
    } else if (G.cam_shown == CAM_CHASE) {
        G.look_yaw += rx * 2.2f * dt;
        G.look_pitch = clampf_(G.look_pitch - ry * 1.6f * dt, -0.12f, 1.2f);
    }
    if (!P.paused) {
        P.t += dt * SPEEDS[P.speed_i];
        if (P.t >= replay_length()) { P.t = replay_length(); P.paused = 1; }
    }
    pose_at(P.t);
}

/* in the 3D view: what flew, the blasts and the gun */
void replay_draw(void)
{
    if (!replay_watching()) return;
    const R3DCam *cam = r3d_camera();
    RObj now[MAX_NOW];
    int n = replay_objects_at(P.t, now, MAX_NOW);
    static Aircraft wing;
    for (int i = 0; i < n; i++) {
        const RObj *o = &now[i];
        double dx = o->x - cam->x, dz = o->z - cam->z;
        if (dx * dx + dz * dz > 14000.0 * 14000.0) continue;
        switch (o->kind) {
        case RO_MIG: case RO_AIM9: migs_replay_draw(o, G.time_real); break;
        case RO_WINGMAN: case RO_STRIKE: {
            wing = base;
            wing.gear = 0; wing.gear_down = 0; wing.canopy = 0; wing.spd_brake = 0; wing.engine_rpm = 0.9f;
            Xform xf;
            xf.x = o->x; xf.y = o->y; xf.z = o->z;
            rot_from_hpb(xf.rot, o->hdg, o->pitch, o->bank);
            model_draw_plane(&wing, &xf, 0, G.time_real);
            break;
        }
        case RO_TANKER: tanker_draw_at(o->x, o->y, o->z, o->hdg); break;
        case RO_SEAT: model_draw_person(o->x, o->y, o->z, 0, 0, RGB(90, 110, 70)); break;
        default: weapons_replay_draw(o, G.time_real); break;
        }
    }
    /* blasts: a flash that swells and fades; a kill keeps burning a while */
    for (int i = 0; i < nev; i++) {
        const Event *e = &ev[i];
        float age = P.t - e->t;
        if (age < 0 || age > 20) continue;
        double x = ox + e->x, y = oy + e->y, z = oz + e->z;
        if (e->kind == RE_BOOM && age < 1.4f) {
            float big = e->what == WPN_ROCKETS ? 6 : e->what == WPN_MAVERICK ? 9 : 14;
            float k = 1 - age / 1.4f;
            model_glow(x, y + 2 + age * 6, z, big * (0.4f + age), (int)(255 * k), (int)(180 * k), (int)(70 * k));
        } else if (e->kind == RE_KILL) {
            float fl = 0.7f + 0.3f * sinf(G.time_real * 17 + i);
            model_glow(x, y + 1.6, z, 2.6f * fl, (int)(200 * fl), (int)(90 * fl), 20);
        } else if (e->kind == RE_HIT && age < 0.4f) {
            model_glow(x, y, z, 2.5f, 255, 230, 160);
        }
    }
    /* the gun: the muzzle flash and a line of tracers ahead */
    int i;
    float u;
    frame_at(P.t, &i, &u);
    const Frame *f = &fr[u < 0.5f ? i : (i + 1 < nf ? i + 1 : i)];
    if (f->flags & F_FIRING) {
        const Aircraft *a = &P.plane;
        double mx, my, mz;
        ac_to_world(a, 0, -0.6f, 8.5f, &mx, &my, &mz);
        if ((int)(G.time_real * 30) & 1) model_glow(mx, my, mz, 1.2f, 255, 210, 120);
        for (int k = 0; k < 10; k++) {
            float d = fmodf(G.time_real * 1000 + k * 100, 1000) + 20;
            model_glow(mx + a->rot[6] * d - a->rot[3] * d * 0.004f, my + a->rot[7] * d - a->rot[4] * d * 0.004f, mz + a->rot[8] * d - a->rot[5] * d * 0.004f,
                       0.8f + d * 0.004f, 255, 200, 110);
        }
    }
}

static void mmss(char *b, int n, float t)
{
    int s = (int)t;
    snprintf(b, (size_t)n, "%d:%02d", s / 60, s % 60);
}

void replay_ui(void)
{
    if (!P.on) return;
    char b[96], l[16], r[16];
    const u32 TXT = RGB(235, 242, 250), DIM = RGB(150, 170, 190), ACC = RGB(120, 210, 255), PANEL = RGBA(10, 18, 30, 190);
    /* top left: REPLAY, the time, the speed and height then */
    gfx_rect(12, 12, 350, 52, PANEL);
    gfx_text(22, 18, 18, RGB(255, 120, 110), P.paused ? "REPLAY  paused" : "REPLAY");
    if (!P.paused && SPEEDS[P.speed_i] != 1) {
        float s = SPEEDS[P.speed_i];
        if (s < 1) snprintf(b, sizeof b, "1/%d", (int)(1 / s + 0.5f)); else snprintf(b, sizeof b, "x%d", (int)s);
        gfx_text(150, 18, 18, ACC, b);
    }
    const Aircraft *a = &P.plane;
    float kt = ac_speed(a) * 1.94384f;
    float ft = (float)((a->y - scene_ground(a->x, a->z)) * 3.28084);
    if (ft < 0) ft = 0;
    snprintf(b, sizeof b, "%3.0f kt   %5.0f ft above ground", kt, ft);
    gfx_text(22, 42, 14, DIM, b);
    if (P.msg_t > 0) gfx_text_c(SCREEN_W / 2, 80, 18, ACC, P.msg);
    /* the newest thing that happened, for a few seconds */
    for (int i = nev - 1; i >= 0; i--) {
        const Event *e = &ev[i];
        float age = P.t - e->t;
        if (age < 0 || age > 3 || e->kind == RE_BOOM) continue;
        if (e->kind == RE_KILL) {
            if (e->what == RK_MIG) snprintf(b, sizeof b, "MiG shot down");
            else if (e->what & 0x80) snprintf(b, sizeof b, "Friendly %s hit", weapons_target_name(e->what & 0x7f));
            else snprintf(b, sizeof b, "%s destroyed", weapons_target_name(e->what));
            gfx_text_c(SCREEN_W / 2, 110, 20, (e->what & 0x80) && e->what != RK_MIG ? RGB(255, 110, 90) : RGB(140, 240, 160), b);
        } else gfx_text_c(SCREEN_W / 2, 110, 20, RGB(255, 170, 90), "You were hit");
        break;
    }
    if (P.hide) return;
    /* the bar: where you are in the sortie, with a mark for each kill */
    float len = replay_length();
    gfx_rect(BAR_X0 - 20, BAR_Y - 22, BAR_X1 - BAR_X0 + 40, 92, PANEL);
    gfx_rect(BAR_X0, BAR_Y, BAR_X1 - BAR_X0, 6, RGBA(120, 140, 160, 200));
    float px = BAR_X0 + (len > 0 ? P.t / len : 0) * (BAR_X1 - BAR_X0);
    gfx_rect(BAR_X0, BAR_Y, px - BAR_X0, 6, ACC);
    for (int i = 0; i < nev; i++) {
        const Event *e = &ev[i];
        if (e->kind == RE_BOOM) continue;
        float ex = BAR_X0 + (len > 0 ? e->t / len : 0) * (BAR_X1 - BAR_X0);
        u32 c = e->kind == RE_HIT ? RGB(255, 170, 90) : (e->what & 0x80) && e->what != RK_MIG ? RGB(255, 110, 90) : RGB(140, 240, 160);
        gfx_rect(ex - 1.5f, BAR_Y - 3, 3, 12, c);
    }
    gfx_circle(px, BAR_Y + 3, 8, TXT);
    mmss(l, sizeof l, P.t);
    mmss(r, sizeof r, len);
    gfx_text(BAR_X0, BAR_Y - 20, 13, TXT, l);
    gfx_text_r(BAR_X1, BAR_Y - 20, 13, DIM, r);
    for (int i = 0; i < 6; i++) {
        float x = btn_x(i);
        gfx_rect(x, BTN_Y, BTN_W, 30, RGBA(30, 50, 75, 220));
        const char *t = BTN_TEXT[i];
        if (i == 1) t = P.paused ? "Play" : "Pause";
        gfx_text_c(x + BTN_W / 2, BTN_Y + 8, 14, TXT, t);
    }
    gfx_text_c(SCREEN_W / 2, BAR_Y - 20, 12, DIM, "X play/pause  <> 10 s  L R 1 min  up/down speed  [] camera  O back");
}
