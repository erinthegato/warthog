/* the targeting pod: see tgp.h */
#include <math.h>
#include <string.h>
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
    float mask_t, find_t;
} T;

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
    if (a->type != PLANE_A10) return 0;
    for (int i = 0; i < AC_STATIONS; i++) if (a->stores[i] == STORE_TGP) return 1;
    return 0;
}

/* where a line from the jet along d first meets the ground; 0 if it never does (within 25 km) */
static int ray_ground(const float *d, double *out)
{
    const Aircraft *a = &G.ac;
    double s = 0, prev = 0;
    for (int k = 0; k < 160 && s < 25000; k++) {
        double step = s < 600 ? 40 : s * 0.06;
        s += step;
        double x = a->x + d[0] * s, y = a->y + d[1] * s, z = a->z + d[2] * s;
        if (y < scene_ground(x, z)) {
            double lo = prev, hi = s;
            for (int i = 0; i < 10; i++) {
                double m = (lo + hi) * 0.5;
                if (a->y + d[1] * m < scene_ground(a->x + d[0] * m, a->z + d[2] * m)) hi = m; else lo = m;
            }
            out[0] = a->x + d[0] * hi; out[2] = a->z + d[2] * hi;
            out[1] = scene_ground(out[0], out[2]);
            return 1;
        }
        prev = s;
    }
    return 0;
}

/* look along heading az, angle el below the horizon (el negative = down) */
static void look_dir(float az, float el)
{
    if (el > -0.015f) el = -0.015f;
    if (el < -1.55f) el = -1.55f;
    float d[3] = {sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)};
    double p[3];
    if (ray_ground(d, p)) { T.p[0] = p[0]; T.p[1] = p[1]; T.p[2] = p[2]; }
    else {
        /* past 25 km: park the point far out along that line */
        const Aircraft *a = &G.ac;
        T.p[0] = a->x + d[0] * 25000; T.p[2] = a->z + d[2] * 25000;
        T.p[1] = scene_ground(T.p[0], T.p[2]);
    }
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

static void los(float *az, float *el, float *dist)
{
    const Aircraft *a = &G.ac;
    double dx = T.p[0] - a->x, dy = T.p[1] - a->y, dz = T.p[2] - a->z;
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
    look_dir(az, el);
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
    const Aircraft *a = &G.ac;
    double fx = T.p[0] - a->x, fy = T.p[1] - a->y, fz = T.p[2] - a->z;
    double fl = sqrt(fx * fx + fy * fy + fz * fz);
    if (fl < 1) return 0;
    fx /= fl; fy /= fl; fz /= fl;
    /* right: level, to the right of the line of sight; up: the rest */
    double rx = fz, rz = -fx, rl = sqrt(rx * rx + rz * rz);
    if (rl < 1e-6) { rx = 1; rz = 0; rl = 1; }
    rx /= rl; rz /= rl;
    double ux = rz * fy, uy = rx * fz - rz * fx, uz = -rx * fy;   /* up = forward x right */
    double qx = x - a->x, qy = y - a->y, qz = z - a->z;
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
    int w = weapons_selected();
    return T.init && tgp_have() && !G.ac.crashed && (w == WPN_MAVERICK || w == WPN_GBU12);
}

void tgp_camera(R3DCam *c, float frac)
{
    const Aircraft *a = &G.ac;
    double fx = T.p[0] - a->x, fy = T.p[1] - a->y, fz = T.p[2] - a->z;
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
    /* a long way off, the eye moves up the line of sight (with a wider lens), so the ground and the
     * vehicles there are drawn in full detail. With the narrow lenses the picture looks the same. */
    double cd = d < 1500 ? d : 1500;
    c->x = T.p[0] - fx * cd; c->y = T.p[1] - fy * cd; c->z = T.p[2] - fz * cd;
    float half = (float)(d * tanf(FOV[T.fov] * 0.5f) / cd);   /* tan of half the picture's width */
    float tx = half / (frac > 0.05f ? frac : 0.05f);            /* ... of the whole screen's width */
    c->fov_y = 2 * atanf(tx * R3D_H / (float)R3D_W);
    c->znear = cd > 300 ? (float)(cd * 0.004) : 0.5f;
}

/* can the pod see the point? not above the wing, and no hill in the way */
static int can_see(const double *p)
{
    const Aircraft *a = &G.ac;
    double dx = p[0] - a->x, dy = p[1] - a->y, dz = p[2] - a->z;
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 1) return 1;
    double up = (dx * a->rot[3] + dy * a->rot[4] + dz * a->rot[5]) / d;
    if (up > 0.17) return 0;
    for (int k = 1; k < 8; k++) {
        double f = k / 8.0;
        double x = a->x + dx * f, y = a->y + dy * f, z = a->z + dz * f;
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
            toast(RGB(140, 240, 160), "Pod: open the TGP screen for its live picture");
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
    T.mask_t -= dt;
    if (T.mask_t <= 0) { T.mask_t = 0.1f; T.masked = !can_see(T.p); }
    T.lasing = T.laser && !T.masked && !a->on_ground && weapons_gbu_falling();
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
