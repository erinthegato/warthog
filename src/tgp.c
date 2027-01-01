/* the targeting pod: see tgp.h */
#include <math.h>
#include <string.h>
#include "panels.h"
#include "tgp.h"
#include "game.h"
#include "weapons.h"
#include "scene.h"
#include "a10_data.h"

static const float FOV[TGP_FOVS] = {0.35f, 0.07f, 0.015f};   /* about 20, 4 and 0.9 degrees */

static struct {
    int init;
    double p[3];          /* where it looks */
    int track;            /* vehicle it follows, -1 none */
    int last_lock;        /* the weapons lock it last saw, to follow a new lock */
    int fov;
    int laser;            /* laser armed */
    int lasing;
    int masked;
    int limit;            /* at a gimbal stop */
    float mask_t, find_t, limit_toast;
} T;

/* where the pod hangs: under the right wing (station 10), its ball a little below the pylon */
static const float POD_AT[3] = {4.779f, 0.249f - 0.35f, 1.014f + 1.2f};
/* the AH-64's TADS is in the nose turret, always part of the aircraft */
static const float NOSE_AT[3] = {0.0f, -0.40f, 5.42f};
/* how far it can turn: up to about 8 degrees above the wing, and back to 150 degrees from the nose */
#define LIM_UP 0.14f
#define LIM_BACK -0.866f
/* the nose turret turns further: about 31 degrees up, and 116 degrees back from the nose */
static float lim_up(void) { return G.ac.type == PLANE_AH64 ? 0.55f : LIM_UP; }
static float lim_back(void) { return G.ac.type == PLANE_AH64 ? -0.45f : LIM_BACK; }

void tgp_reset(void)
{
    memset(&T, 0, sizeof T);
    T.track = -1;
    T.last_lock = -1;
    T.fov = TGP_WIDE;
    T.laser = 1;
}

int tgp_have(void)
{
    const Aircraft *a = &G.ac;
    if (a->type == PLANE_AH64) return 1;   /* the TADS is built into the nose, nothing to hang */
    if (a->type != PLANE_A10 && a->type != PLANE_F18) return 0;   /* (the Hornet's pod is on its left intake) */
    for (int i = 0; i < AC_STATIONS; i++) if (a->stores[i] == STORE_TGP) return 1;
    return 0;
}

/* the pod's ball, in the world: the camera's eye */
static void pod_pos(double *o)
{
    const float *at = G.ac.type == PLANE_AH64 ? NOSE_AT : POD_AT;
    ac_to_world(&G.ac, at[0], at[1], at[2], &o[0], &o[1], &o[2]);
}

/* where a line from the pod along d first meets the ground; 0 if it never does (within 25 km) */
static int ray_ground(const float *d, double *out)
{
    double o[3];
    pod_pos(o);
    double s = 0, prev = 0;
    for (int k = 0; k < 160 && s < 25000; k++) {
        double step = s < 600 ? 40 : s * 0.06;
        s += step;
        double x = o[0] + d[0] * s, y = o[1] + d[1] * s, z = o[2] + d[2] * s;
        if (y < scene_ground(x, z)) {
            double lo = prev, hi = s;
            for (int i = 0; i < 10; i++) {
                double m = (lo + hi) * 0.5;
                if (o[1] + d[1] * m < scene_ground(o[0] + d[0] * m, o[2] + d[2] * m)) hi = m; else lo = m;
            }
            out[0] = o[0] + d[0] * hi; out[2] = o[2] + d[2] * hi;
            out[1] = scene_ground(out[0], out[2]);
            return 1;
        }
        prev = s;
    }
    return 0;
}

/* a world direction in the jet's own frame (x right, y up, z forward) and back */
static void to_body(const double *w, double *b)
{
    const float *r = G.ac.rot;
    b[0] = w[0] * r[0] + w[1] * r[1] + w[2] * r[2];
    b[1] = w[0] * r[3] + w[1] * r[4] + w[2] * r[5];
    b[2] = w[0] * r[6] + w[1] * r[7] + w[2] * r[8];
}

static void to_world(const double *b, double *w)
{
    const float *r = G.ac.rot;
    for (int i = 0; i < 3; i++) w[i] = r[i] * b[0] + r[3 + i] * b[1] + r[6 + i] * b[2];
}

/* keep a direction (length 1, world) inside the pod's gimbal; 1 if it had to be pulled in */
static int clamp_gimbal(double *w)
{
    double b[3];
    to_body(w, b);
    int hit = 0;
    float up = lim_up(), back = lim_back();
    if (b[1] > up) {
        double h = sqrt(b[0] * b[0] + b[2] * b[2]), k = sqrt(1 - up * up);
        if (h < 1e-6) { b[0] = 0; b[2] = k; } else { b[0] *= k / h; b[2] *= k / h; }
        b[1] = up;
        hit = 1;
    }
    if (b[2] < back) {
        double rest = 1 - back * back;      /* what is left for right and up */
        double s = sqrt(b[0] * b[0] + b[1] * b[1]);
        if (s < 1e-6) { b[0] = sqrt(rest); b[1] = 0; } else { b[0] *= sqrt(rest) / s; b[1] *= sqrt(rest) / s; }
        b[2] = back;
        hit = 1;
    }
    if (hit) to_world(b, w);
    return hit;
}

/* point the pod along a world direction: it looks where that line meets the ground */
static void look_vec(double *w)
{
    double l = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (l < 1e-9) return;
    w[0] /= l; w[1] /= l; w[2] /= l;
    clamp_gimbal(w);
    /* never at or above the horizon: it has to find the ground */
    if (w[1] > -0.015) {
        double h = sqrt(w[0] * w[0] + w[2] * w[2]), k = sqrt(1 - 0.015 * 0.015);
        if (h < 1e-6) return;
        w[0] *= k / h; w[2] *= k / h; w[1] = -0.015;
    }
    float d[3] = {(float)w[0], (float)w[1], (float)w[2]};
    double p[3];
    if (ray_ground(d, p)) { T.p[0] = p[0]; T.p[1] = p[1]; T.p[2] = p[2]; }
    else {
        /* past 25 km: park the point far out along that line */
        double o[3];
        pod_pos(o);
        T.p[0] = o[0] + d[0] * 25000; T.p[2] = o[2] + d[2] * 25000;
        T.p[1] = scene_ground(T.p[0], T.p[2]);
    }
}

/* look along heading az, angle el below the horizon (el negative = down) */
static void look_dir(float az, float el)
{
    if (el < -1.55f) el = -1.55f;
    double w[3] = {sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)};
    look_vec(w);
}

void tgp_bore(void)
{
    const Aircraft *a = &G.ac;
    float f[3] = {a->rot[6], a->rot[7], a->rot[8]};
    float az = atan2f(f[0], f[2]);
    float el = asinf(fmaxf(-1, fminf(1, f[1])));
    if (el > -0.14f) el = -0.14f;   /* level flight: a little below the horizon */
    T.track = -1;
    look_dir(az, el);
}

void tgp_cue_point(const double *p)
{
    T.track = -1;
    double o[3];
    pod_pos(o);
    double w[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
    double l = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (l < 1) return;
    w[0] /= l; w[1] /= l; w[2] /= l;
    /* past a stop it looks as near the spot as it can turn (and says so as it updates) */
    if (clamp_gimbal(w)) { look_vec(w); return; }
    T.p[0] = p[0]; T.p[1] = p[1]; T.p[2] = p[2];
}

static void los(float *az, float *el, float *dist)
{
    double o[3];
    pod_pos(o);
    double dx = T.p[0] - o[0], dy = T.p[1] - o[1], dz = T.p[2] - o[2];
    double h = sqrt(dx * dx + dz * dz);
    *az = (float)atan2(dx, dz);
    *el = (float)atan2(dy, h);
    *dist = (float)sqrt(h * h + dy * dy);
}

void tgp_slew(float dx, float dy)
{
    if (!T.init || (dx == 0 && dy == 0)) return;
    float az, el, d;
    los(&az, &el, &d);
    float f = FOV[T.fov];
    az += dx * f / fmaxf(0.2f, cosf(el));
    el -= dy * f;
    T.track = -1;
    if (el < -1.55f) el = -1.55f;
    double w[3] = {sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)};
    double b[3];
    to_body(w, b);
    /* at a stop it goes no further that way, and says so */
    if (b[1] > lim_up() || b[2] < lim_back()) T.limit = 1;
    look_vec(w);
}

/* the vehicle nearest a spot in the picture (u, v), within r of it; -1 if none */
static int pick(float u0, float v0, float r)
{
    const Target *t;
    int n = weapons_targets(&t), best = -1;
    float bd = r * r;
    for (int i = 0; i < n; i++) {
        if (!t[i].alive || t[i].hidden) continue;
        float u, v, dist;
        if (!tgp_project(t[i].x, t[i].y + 1, t[i].z, &u, &v, &dist)) continue;
        float d2 = (u - u0) * (u - u0) + (v - v0) * (v - v0);
        if (d2 < bd) { bd = d2; best = i; }
    }
    return best;
}

static void follow(int i)
{
    const Target *t;
    int n = weapons_targets(&t);
    if (i < 0 || i >= n) return;
    T.track = i;
    T.p[0] = t[i].x; T.p[1] = t[i].y + 1; T.p[2] = t[i].z;
    /* enemies become the weapons lock too, so a Maverick or a GBU-12 goes for them */
    if (!t[i].side) {
        weapons_target(i)->marked = 1;
        weapons_set_lock(i);
        T.last_lock = i;
    }
}

void tgp_tap(float u, float v)
{
    if (!T.init) return;
    int i = pick(u, v, 0.12f);
    if (i >= 0) { follow(i); return; }
    tgp_slew(u * 0.5f, v * 0.5f);
}

void tgp_track_toggle(void)
{
    if (!T.init) return;
    if (T.track >= 0) { T.track = -1; return; }
    int i = pick(0, 0, 0.25f);
    if (i >= 0) follow(i);
    else toast(RGB(255, 200, 90), "Pod: no vehicle in the cross to lock");
}

void tgp_set_fov(int f) { if (f >= 0 && f < TGP_FOVS) T.fov = f; }
int tgp_fov_idx(void) { return T.fov; }
float tgp_fov(void) { return FOV[T.fov]; }
void tgp_laser_toggle(void) { T.laser = !T.laser; }
int tgp_laser_armed(void) { return T.laser; }
int tgp_lasing(void) { return T.lasing; }
int tgp_masked(void) { return T.masked; }
int tgp_track(void) { return T.track; }
void tgp_point(double *p) { p[0] = T.p[0]; p[1] = T.p[1]; p[2] = T.p[2]; }

float tgp_range(void)
{
    float az, el, d;
    los(&az, &el, &d);
    return d;
}

int tgp_spot(double *p)
{
    if (!T.lasing) return 0;
    tgp_point(p);
    return 1;
}

int tgp_project(double x, double y, double z, float *u, float *v, float *dist)
{
    double o[3];
    pod_pos(o);
    double fx = T.p[0] - o[0], fy = T.p[1] - o[1], fz = T.p[2] - o[2];
    double fl = sqrt(fx * fx + fy * fy + fz * fz);
    if (fl < 1) return 0;
    fx /= fl; fy /= fl; fz /= fl;
    /* right: level, to the right of the line of sight; up: the rest */
    double rx = fz, rz = -fx, rl = sqrt(rx * rx + rz * rz);
    if (rl < 1e-6) { rx = 1; rz = 0; rl = 1; }
    rx /= rl; rz /= rl;
    double ux = rz * fy, uy = rx * fz - rz * fx, uz = -rx * fy;   /* up = forward x right */
    double qx = x - o[0], qy = y - o[1], qz = z - o[2];
    double cz = qx * fx + qy * fy + qz * fz;
    if (cz < 1) return 0;
    double cx = qx * rx + qz * rz;
    double cy = qx * ux + qy * uy + qz * uz;
    float t = tanf(FOV[T.fov] * 0.5f);
    *u = (float)(cx / cz) / t;
    *v = -(float)(cy / cz) / t;
    if (dist) *dist = (float)sqrt(qx * qx + qy * qy + qz * qz);
    return 1;
}

int tgp_live_weapon(void)
{
    if (!T.init || !tgp_have() || G.ac.crashed || !panels_tgp_on(&G.ac)) return 0;
    /* the AH-64's TADS is always a sensor: its zoomed page is the live picture with any weapon */
    if (G.ac.type == PLANE_AH64) return 1;
    int w = weapons_selected();
    return w == WPN_MAVERICK || w == WPN_GBU12;
}

void tgp_camera(R3DCam *c, float frac)
{
    const Aircraft *a = &G.ac;
    /* the eye is the pod's own ball (or the nose turret): the picture moves with the jet */
    double o[3];
    pod_pos(o);
    double fx = T.p[0] - o[0], fy = T.p[1] - o[1], fz = T.p[2] - o[2];
    double d = sqrt(fx * fx + fy * fy + fz * fz);
    if (d < 1) { fx = a->rot[6]; fy = a->rot[7]; fz = a->rot[8]; d = 1; }
    else { fx /= d; fy /= d; fz /= d; }
    /* the same right and up as tgp_project, so the picture and its marks agree */
    double rx = fz, rz = -fx, rl = sqrt(rx * rx + rz * rz);
    if (rl < 1e-6) { rx = 1; rz = 0; rl = 1; }
    rx /= rl; rz /= rl;
    c->right[0] = (float)rx; c->right[1] = 0; c->right[2] = (float)rz;
    c->up[0] = (float)(rz * fy); c->up[1] = (float)(rx * fz - rz * fx); c->up[2] = (float)(-rx * fy);
    c->fwd[0] = (float)fx; c->fwd[1] = (float)fy; c->fwd[2] = (float)fz;
    c->x = o[0]; c->y = o[1]; c->z = o[2];
    float half = tanf(FOV[T.fov] * 0.5f);                       /* tan of half the picture's width */
    float tx = half / (frac > 0.05f ? frac : 0.05f);            /* ... of the whole screen's width */
    c->fov_y = 2 * atanf(tx * R3D_H / (float)R3D_W);
    /* nothing is closer than the ground below: a far near plane keeps the far ground sharp */
    double agl = o[1] - scene_ground(o[0], o[2]);
    double zn = agl * 0.4;
    if (zn > d * 0.3) zn = d * 0.3;
    c->znear = zn > 0.5 ? (float)zn : 0.5f;
}

void tgp_focus(double *x, double *z, float *fog_add)
{
    double o[3];
    pod_pos(o);
    double dx = T.p[0] - o[0], dy = T.p[1] - o[1], dz = T.p[2] - o[2];
    float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
    *x = T.p[0]; *z = T.p[2];
    /* a heat camera sees through haze better than the eye: the spot looks as clear as from 1.5 km */
    *fog_add = d > 1500 ? d - 1500 : 0;
}

int tgp_gimbal(float *az, float *el)
{
    double o[3];
    pod_pos(o);
    double w[3] = {T.p[0] - o[0], T.p[1] - o[1], T.p[2] - o[2]};
    double l = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (l < 1e-6) { *az = 0; *el = 0; return T.limit; }
    w[0] /= l; w[1] /= l; w[2] /= l;
    double b[3];
    to_body(w, b);
    *az = (float)atan2(b[0], b[2]);
    *el = (float)asin(b[1] > 1 ? 1 : b[1] < -1 ? -1 : b[1]);
    return T.limit;
}

int tgp_at_limit(void) { return T.limit; }

/* can the pod see the point? not above the wing, and no hill in the way */
static int can_see(const double *p)
{
    const Aircraft *a = &G.ac;
    double o[3];
    pod_pos(o);
    double dx = p[0] - o[0], dy = p[1] - o[1], dz = p[2] - o[2];
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 1) return 1;
    double up = (dx * a->rot[3] + dy * a->rot[4] + dz * a->rot[5]) / d;
    if (up > lim_up() + 0.03f) return 0;
    for (int k = 1; k < 8; k++) {
        double f = k / 8.0;
        double x = o[0] + dx * f, y = o[1] + dy * f, z = o[2] + dz * f;
        if (y < scene_ground(x, z) + 1) return 0;
    }
    return 1;
}

void tgp_update(float dt)
{
    const Aircraft *a = &G.ac;
    if (!tgp_have() || a->crashed) { T.lasing = 0; return; }
    if (!T.init) { T.init = 1; tgp_bore(); }
    /* the first time a Maverick or a GBU-12 is picked: say where the live picture is */
    {
        static int told;
        if (!told && tgp_live_weapon() && !a->on_ground) {
            told = 1;
            if (a->type == PLANE_AH64) toast(RGB(140, 240, 160), "TADS: right stick slews, D-pad left/right zooms, square locks");
            else toast(RGB(140, 240, 160), "Pod: open the TGP screen for its live picture");
        }
    }
    const Target *t;
    int n = weapons_targets(&t);
    /* a new weapons lock (square): look at it and follow it */
    int lk = weapons_lock();
    if (lk != T.last_lock) {
        T.last_lock = lk;
        if (lk >= 0) follow(lk);
    }
    if (T.track >= 0) {
        if (T.track >= n || !t[T.track].alive || t[T.track].hidden) T.track = -1;   /* stays on the wreck's spot */
        else { T.p[0] = t[T.track].x; T.p[1] = t[T.track].y + 1; T.p[2] = t[T.track].z; }
    }
    /* the gimbal: when the jet turns the spot out of the pod's reach, the pod stops at its limit,
     * lets go of the vehicle and gets dragged along the ground until it is slewed back */
    {
        double o[3];
        pod_pos(o);
        double w[3] = {T.p[0] - o[0], T.p[1] - o[1], T.p[2] - o[2]};
        double l = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        int was = T.limit;
        T.limit = 0;
        if (l > 1) {
            w[0] /= l; w[1] /= l; w[2] /= l;
            double c[3] = {w[0], w[1], w[2]};
            if (clamp_gimbal(c)) {
                T.limit = 1;
                if (T.track >= 0) T.track = -1;
                look_vec(c);
            } else {
                /* still resting against a stop after a slew: say so until it moves off it */
                double b[3];
                to_body(w, b);
                if (was && (b[1] > lim_up() - 0.01 || b[2] < lim_back() + 0.01)) T.limit = 1;
            }
        }
        T.limit_toast -= dt;
        if (T.limit && !was && T.limit_toast <= 0 && !a->on_ground) {
            T.limit_toast = 6;
            toast(RGB(255, 200, 90), "Pod: at its gimbal limit");
        }
    }
    T.mask_t -= dt;
    if (T.mask_t <= 0) { T.mask_t = 0.1f; T.masked = !can_see(T.p); }
    T.lasing = T.laser && !T.masked && !a->on_ground && weapons_gbu_falling() && panels_tgp_on(a);
    /* looking closely at hidden vehicles finds them (they get the HUD box) */
    T.find_t -= dt;
    if (T.find_t <= 0 && !T.masked) {
        T.find_t = 0.25f;
        int found = 0;
        float tf = tanf(FOV[T.fov] * 0.5f);
        for (int i = 0; i < n; i++) {
            if (!t[i].alive || t[i].side || t[i].marked || t[i].hidden) continue;
            float u, v, dist, rad, hgt;
            if (!tgp_project(t[i].x, t[i].y + 1, t[i].z, &u, &v, &dist)) continue;
            if (fabsf(u) > 0.8f || fabsf(v) > 0.8f || dist > 14000) continue;
            weapons_target_size(t[i].kind, &rad, &hgt);
            if (rad / dist / tf < 0.012f) continue;   /* too small in the picture to make out */
            double q[3] = {t[i].x, t[i].y + 1, t[i].z};
            if (!can_see(q)) continue;
            weapons_target(i)->marked = 1;
            found++;
        }
        if (found) toast(RGB(140, 240, 160), "Pod: %d new target%s found", found, found > 1 ? "s" : "");
    }
}
