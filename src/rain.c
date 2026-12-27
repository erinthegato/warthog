/* rain.c - the rain you see.
 *
 * On the glass: drops land on the windscreen and canopy panels (more on the windscreen the faster
 * you fly, as you fly into the rain), sit there as beads with a dark edge and a bright spot, slide
 * down when they are big and you are slow, and are blown up and back along the glass by the air
 * once you are moving, leaving a short streak. Each drop lives on one of the cockpit's glass panels
 * (cockpit_glass) at a spot (u, v), so it stays on the glass when you look round, and the canopy's
 * drops swing up with the canopy.
 *
 * Outside: a box of streaks round the camera falls with the wind. Each streak is drawn as one thin
 * see-through triangle in the world, stretched by how fast the rain goes past the camera, so the jet
 * and the buildings hide the rain behind them, and flying fast makes it rush past.
 *
 * Both cost a few hundred tiny triangles at most. */
#include <math.h>
#include <string.h>
#include "rain.h"
#include "game.h"
#include "cockpit.h"
#include "model.h"
#include "rooms.h"
#include "env.h"
#include "world.h"

/* ------------------------------------------------------------------ drops on the glass */

#define GLASS_DROPS 160

typedef struct {
    float r;            /* half its size (m); 0 = no drop */
    float u, v;         /* where on its panel */
    float life;         /* seconds left before it runs off or dries */
    float sp;           /* how fast it moves along the glass (m/s) */
    float dir[3];       /* which way it moves (panel space) */
    signed char s;      /* which panel */
} Drop;

static Drop g_d[GLASS_DROPS];
static float g_acc[GLASS_MAX];
static unsigned g_seed = 12345u;
static int g_world_drawn;

static float frand(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return (float)(g_seed >> 8) * (1.0f / 16777216.0f);
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

/* a point on a panel and the two directions along it */
static void patch(const float p[4][3], float u, float v, float *o, float *pu, float *pv)
{
    for (int i = 0; i < 3; i++) {
        float b0 = p[0][i] + (p[1][i] - p[0][i]) * u, b1 = p[3][i] + (p[2][i] - p[3][i]) * u;
        o[i] = b0 + (b1 - b0) * v;
        if (pu) pu[i] = (1 - v) * (p[1][i] - p[0][i]) + v * (p[2][i] - p[3][i]);
        if (pv) pv[i] = (1 - u) * (p[3][i] - p[0][i]) + u * (p[2][i] - p[1][i]);
    }
}

static int pool_size(void) { return G.set.rain_fx == 1 ? 90 : GLASS_DROPS; }

static void spawn(int s)
{
    int n = pool_size(), k = -1;
    for (int i = 0; i < n; i++) if (g_d[i].r <= 0) { k = i; break; }
    if (k < 0) {
        /* the glass is full: now and then a new drop lands on an old one */
        if (frand() < 0.6f) return;
        k = (int)(frand() * n) % n;
    }
    Drop *d = &g_d[k];
    d->s = (signed char)s;
    d->u = 0.03f + 0.94f * frand();
    d->v = 0.03f + 0.94f * frand();
    d->r = 0.005f + 0.004f * frand();
    d->life = 6 + 12 * frand();
    if (s == 0) d->life *= 1.6f;
    d->sp = 0;
    d->dir[0] = d->dir[1] = 0; d->dir[2] = -1;
}

void rain_clear(void)
{
    memset(g_d, 0, sizeof g_d);
    memset(g_acc, 0, sizeof g_acc);
}

void rain_update(const Aircraft *a, float dt)
{
    if (!G.set.rain_fx) { rain_clear(); return; }   /* Settings > Rain Off */
    if (dt <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    float hinge[3];
    const CockpitGlass *g = cockpit_glass(a->type, hinge);
    float rain = G.set.rain_fx ? env_rain(&G.env, a->x, a->z) : 0;
    if (rain < 0.05f || rooms_roof_over(a->x, a->z) || (a->crashed && a->crashed != CRASH_SLIDE)) rain = 0;
    int n = pool_size();
    for (int i = n; i < GLASS_DROPS; i++) g_d[i].r = 0;

    /* the air over the glass blows the drops back along it once you are moving */
    float spd = a->crashed == CRASH_DEAD ? 0 : fmaxf(a->ias, 0);
    float air = clampf((spd - 12) / 40, 0, 1) * (0.25f + spd * 0.012f);
    float fair[3] = {0, 0, -1};
    /* which way is down, in the jet's own axes */
    float down[3] = {-a->rot[1], -a->rot[4], -a->rot[7]};

    /* new drops: the rain comes at the glass with the jet's speed (in the jet's own axes) */
    if (rain > 0) {
        float wx, wz;
        env_wind(&G.env, a->x, a->z, a->y, a->agl, &wx, &wz);
        float rv[3] = {wx - a->vel[0], -8.5f - a->vel[1], wz - a->vel[2]};
        float rl[3] = {rv[0] * a->rot[0] + rv[1] * a->rot[1] + rv[2] * a->rot[2],
                       rv[0] * a->rot[3] + rv[1] * a->rot[4] + rv[2] * a->rot[5],
                       rv[0] * a->rot[6] + rv[1] * a->rot[7] + rv[2] * a->rot[8]};
        float eye[3];
        ac_eye(a->type, eye);
        for (int s = 0; s < g->n; s++) {
            float c[3], pu[3], pv[3], nn[3];
            patch(g->p[s], 0.5f, 0.5f, c, pu, pv);
            v3_cross(nn, pu, pv);
            float area = sqrtf(v3_dot(nn, nn));
            if (area < 1e-6f) continue;
            for (int i = 0; i < 3; i++) nn[i] /= area;
            float out[3] = {c[0] - eye[0], c[1] - eye[1], c[2] - eye[2]};
            if (v3_dot(nn, out) < 0) for (int i = 0; i < 3; i++) nn[i] = -nn[i];
            float hit = fmaxf(0, -v3_dot(nn, rl)) + (g->on_canopy[s] ? 1.0f : 3.0f);   /* splashes and the wind's swirl */
            /* the windscreen is what you look through, so it gets a bigger share of the drops */
            g_acc[s] += 5.0f * rain * area * hit * dt * (G.set.rain_fx == 1 ? 0.6f : 1.0f) * (g->on_canopy[s] ? 1.0f : 4.0f);
            int k = 0;
            while (g_acc[s] >= 1 && k++ < 8) { g_acc[s] -= 1; spawn(s); }
            if (g_acc[s] > 1) g_acc[s] = 1;
        }
    }

    for (int i = 0; i < n; i++) {
        Drop *d = &g_d[i];
        if (d->r <= 0) continue;
        if (d->s >= g->n) { d->r = 0; continue; }
        float p[3], pu[3], pv[3];
        patch(g->p[d->s], d->u, d->v, p, pu, pv);
        /* big drops slide down slowly when the air doesn't hold them */
        float slide = d->r > 0.0075f ? (d->r - 0.0075f) * 30.0f : 0;
        float f[3];
        for (int k = 0; k < 3; k++) f[k] = fair[k] * air + down[k] * slide;
        /* move along the panel: the part of f that lies in it */
        float a11 = v3_dot(pu, pu), a12 = v3_dot(pu, pv), a22 = v3_dot(pv, pv);
        float b1 = v3_dot(pu, f), b2 = v3_dot(pv, f), det = a11 * a22 - a12 * a12;
        float du = 0, dv = 0;
        if (det > 1e-9f) { du = (a22 * b1 - a12 * b2) / det; dv = (a11 * b2 - a12 * b1) / det; }
        float m[3] = {pu[0] * du + pv[0] * dv, pu[1] * du + pv[1] * dv, pu[2] * du + pv[2] * dv};
        d->sp = sqrtf(v3_dot(m, m));
        if (d->sp > 1e-4f) for (int k = 0; k < 3; k++) d->dir[k] = m[k] / d->sp;
        d->u += du * dt;
        d->v += dv * dt;
        d->life -= dt * (rain > 0 ? 1 : 2.5f);
        /* running drops pick up the ones they meet and grow, so they leave a longer trail */
        if (d->sp > 0.02f && d->r < 0.01f) d->r += 0.0005f * dt;
        if (d->life <= 0 || d->u < -0.02f || d->u > 1.02f || d->v < -0.02f || d->v > 1.02f) d->r = 0;
    }
}

int rain_glass_drops(void)
{
    int k = 0;
    for (int i = 0; i < GLASS_DROPS; i++) k += g_d[i].r > 0;
    return k;
}

float rain_glass_speed(void)
{
    float s = 0;
    int k = 0;
    for (int i = 0; i < GLASS_DROPS; i++) if (g_d[i].r > 0) { s += g_d[i].sp; k++; }
    return k ? s / k : 0;
}

/* the triangles of the drops, one list per space (the jet's, the canopy's) */
#define GV_MAX (GLASS_DROPS * 6)
static R3DVert g_gv[2][2][GV_MAX];
static uint16_t g_gi[2][2][GLASS_DROPS * 12];

static void vert(R3DVert *o, const float *p, float a, const float *e1, float b, const float *e2, int r, int g, int bl)
{
    o->x = p[0] + e1[0] * a + e2[0] * b;
    o->y = p[1] + e1[1] * a + e2[1] * b;
    o->z = p[2] + e1[2] * a + e2[2] * b;
    o->u = o->v = 0;
    o->r = (uint8_t)r; o->g = (uint8_t)g; o->b = (uint8_t)bl; o->a = 255;
}

void rain_draw_glass(const Aircraft *a, const Xform *plane)
{
    if (!G.set.rain_fx) return;
    float hinge[3];
    const CockpitGlass *g = cockpit_glass(a->type, hinge);
    int gone = model_canopy_gone();
    float lt = env_light(&G.env, a->x, a->z);
    float eye[3];
    ac_eye(a->type, eye);
    /* two lists per space: [L][0] the drops' dark edges (half see-through), [L][1] their bright spots
     * and trails (added light, so they show over the dark ground and the grey sky alike) */
    int nv[2][2] = {{0, 0}, {0, 0}}, ni[2][2] = {{0, 0}, {0, 0}};
    int dr = (int)(30 * lt), dg = (int)(36 * lt), db = (int)(46 * lt);
    int br = (int)(95 * lt), bg = (int)(100 * lt), bb = (int)(110 * lt);
    int sr = (int)(55 * lt), sg = (int)(60 * lt), sb = (int)(68 * lt);
    for (int i = 0; i < GLASS_DROPS; i++) {
        const Drop *d = &g_d[i];
        if (d->r <= 0 || d->s >= g->n) continue;
        int L = g->on_canopy[d->s];
        if (L && gone) continue;
        if (nv[L][0] + 6 > GV_MAX || nv[L][1] + 4 > GV_MAX) continue;
        float p[3], pu[3], pv[3], nn[3];
        patch(g->p[d->s], d->u, d->v, p, pu, pv);
        v3_cross(nn, pu, pv);
        v3_norm(nn);
        /* two directions along the glass: across the drop's way, and along it */
        float al[3] = {d->dir[0], d->dir[1], d->dir[2]}, ac[3];
        v3_cross(ac, nn, al);
        v3_norm(ac);
        v3_cross(al, ac, nn);
        /* drops right over your head would look huge: keep them near the size of the windscreen's */
        float eo[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
        float r = d->r * clampf(sqrtf(v3_dot(eo, eo)) / 0.6f, 0.55f, 1.0f);
        R3DVert *e = &g_gv[L][0][nv[L][0]], *h = &g_gv[L][1][nv[L][1]];
        uint16_t *ie = &g_gi[L][0][ni[L][0]], *ih = &g_gi[L][1][ni[L][1]];
        int be = nv[L][0], bh = nv[L][1];
        if (d->sp < 0.03f) {
            /* a bead: a dark six-sided edge, and a bright spot on its upper side */
            static const float HX[6] = {1, 0.5f, -0.5f, -1, -0.5f, 0.5f}, HY[6] = {0, 0.87f, 0.87f, 0, -0.87f, -0.87f};
            for (int k = 0; k < 6; k++) vert(&e[k], p, HX[k] * r, ac, HY[k] * r, al, dr, dg, db);
            uint16_t t[12] = {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5};
            for (int k = 0; k < 12; k++) ie[k] = (uint16_t)(be + t[k]);
            nv[L][0] += 6; ni[L][0] += 12;
            float q[3] = {p[0] - al[0] * r * 0.3f, p[1] - al[1] * r * 0.3f, p[2] - al[2] * r * 0.3f};
            float s5 = r * 0.5f;
            vert(&h[0], q, -s5, ac, 0, al, br, bg, bb); vert(&h[1], q, 0, ac, -s5, al, br, bg, bb);
            vert(&h[2], q, s5, ac, 0, al, br, bg, bb);  vert(&h[3], q, 0, ac, s5, al, br, bg, bb);
            uint16_t t2[6] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; k++) ih[k] = (uint16_t)(bh + t2[k]);
            nv[L][1] += 4; ni[L][1] += 6;
        } else {
            /* running: a small bright head and a thin fading trail behind it, longer the faster it goes */
            float len = r + fminf(d->sp * 0.07f, 0.12f), w = r * 0.55f;
            vert(&h[0], p, -w, ac, 0, al, sr, sg, sb); vert(&h[1], p, 0, ac, w * 1.2f, al, br, bg, bb);
            vert(&h[2], p, w, ac, 0, al, sr, sg, sb);  vert(&h[3], p, 0, ac, -len, al, sr / 4, sg / 4, sb / 4);
            uint16_t t[6] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; k++) ih[k] = (uint16_t)(bh + t[k]);
            nv[L][1] += 4; ni[L][1] += 6;
        }
    }
    for (int L = 0; L < 2; L++) {
        if (!ni[L][0] && !ni[L][1]) continue;
        if (L == 0) r3d_set_model(plane->x, plane->y, plane->z, plane->rot, 1);
        else {
            Xform cx;
            xf_local(&cx, plane, hinge[0], hinge[1], hinge[2], 0, a->canopy * 0.5f);
            r3d_set_model(cx.x, cx.y, cx.z, cx.rot, 1);
        }
        if (ni[L][0]) r3d_draw(g_gv[L][0], nv[L][0], g_gi[L][0], ni[L][0] / 3, NULL, R3D_HALF | R3D_NO_ZWRITE | R3D_TWO_SIDED | R3D_NO_FOG);
        if (ni[L][1]) r3d_draw(g_gv[L][1], nv[L][1], g_gi[L][1], ni[L][1] / 3, NULL, R3D_ADD | R3D_NO_ZWRITE | R3D_TWO_SIDED | R3D_NO_FOG);
    }
}

/* ------------------------------------------------------------------ streaks in the world */

#define WORLD_DROPS 300
#define BOX_W 26.0
#define BOX_H 22.0

static float g_bx[WORLD_DROPS], g_by[WORLD_DROPS], g_bz[WORLD_DROPS];
static int g_bset;
static double g_clock;                  /* rain time: stops under menus */
static double g_px, g_py, g_pz;         /* the camera last frame */
static float g_cv[3];                   /* the camera's speed, smoothed */
static int g_have_prev;
static double g_clock_prev;          /* the rain clock at the last picture */
static R3DVert g_wv[WORLD_DROPS * 3];

static void world_tick(float dt) { g_clock += dt; }

int rain_world_drawn(void) { return g_world_drawn; }

void rain_draw_world(const R3DCam *cam)
{
    g_world_drawn = 0;
    /* the camera's speed from where it was last frame (a jump to another view counts as standing still) */
    /* (time on the rain clock, which stops under menus, so pictures that are skipped don't matter) */
    float pdt = (float)(g_clock - g_clock_prev);
    g_clock_prev = g_clock;
    if (g_have_prev && pdt > 0.001f) {
        float v[3] = {(float)((cam->x - g_px) / pdt), (float)((cam->y - g_py) / pdt), (float)((cam->z - g_pz) / pdt)};
        if (v3_dot(v, v) > 400.0f * 400.0f || pdt > 0.5f) v[0] = v[1] = v[2] = 0;
        float k = fminf(1, pdt * 8);
        for (int i = 0; i < 3; i++) g_cv[i] += (v[i] - g_cv[i]) * k;
    }
    g_px = cam->x; g_py = cam->y; g_pz = cam->z; g_have_prev = 1;

    if (!G.set.rain_fx) return;
    float rain = env_rain(&G.env, cam->x, cam->z);
    if (rain < 0.05f) return;
    if (!g_bset) {
        unsigned s = 777u;
        for (int i = 0; i < WORLD_DROPS; i++) {
            s = s * 1664525u + 1013904223u; g_bx[i] = (float)(s >> 8) / 16777216.0f * (float)BOX_W;
            s = s * 1664525u + 1013904223u; g_by[i] = (float)(s >> 8) / 16777216.0f * (float)BOX_H;
            s = s * 1664525u + 1013904223u; g_bz[i] = (float)(s >> 8) / 16777216.0f * (float)BOX_W;
        }
        g_bset = 1;
    }
    int n = (int)(WORLD_DROPS * rain * (G.set.rain_fx == 1 ? 0.6f : 1.0f));
    float wx, wz;
    double gh = world_height(cam->x, cam->z);
    env_wind(&G.env, cam->x, cam->z, cam->y, cam->y - gh, &wx, &wz);
    float vd[3] = {wx, -9.0f, wz};
    /* how the rain moves past the camera, over the short time an eye blurs it */
    float st[3] = {(vd[0] - g_cv[0]) * 0.04f, (vd[1] - g_cv[1]) * 0.04f, (vd[2] - g_cv[2]) * 0.04f};
    float sl = sqrtf(v3_dot(st, st));
    if (sl > 3.5f) for (int i = 0; i < 3; i++) st[i] *= 3.5f / sl;
    else if (sl < 0.25f) { st[0] = 0; st[1] = -0.25f; st[2] = 0; }
    float lt = env_light(&G.env, cam->x, cam->z);
    uint8_t cr = (uint8_t)(205 * lt), cg = (uint8_t)(212 * lt), cb = (uint8_t)(228 * lt);
    double ox = vd[0] * g_clock, oy = vd[1] * g_clock, oz = vd[2] * g_clock;
    int indoors_check = rooms_any_open();
    int k = 0;
    for (int i = 0; i < n; i++) {
        double px = g_bx[i] + ox - cam->x, py = g_by[i] + oy - cam->y, pz = g_bz[i] + oz - cam->z;
        px -= BOX_W * floor(px / BOX_W) + BOX_W / 2;
        py -= BOX_H * floor(py / BOX_H) + BOX_H / 2;
        pz -= BOX_W * floor(pz / BOX_W) + BOX_W / 2;
        float p[3] = {(float)px, (float)py, (float)pz};
        float dist = sqrtf(v3_dot(p, p));
        if (dist < 1.6f) continue;
        /* behind the camera: not seen anyway */
        if (v3_dot(p, cam->fwd) < 0.5f) continue;
        if (cam->y + py < gh - 1) continue;
        if (indoors_check && rooms_roof_over(cam->x + px, cam->z + pz)) continue;
        float side[3];
        v3_cross(side, st, p);
        float s2 = sqrtf(v3_dot(side, side));
        if (s2 < 1e-5f) continue;
        float w = 0.004f * dist / s2;
        R3DVert *v = &g_wv[k * 3];
        v[0].x = p[0] + side[0] * w; v[0].y = p[1] + side[1] * w; v[0].z = p[2] + side[2] * w;
        v[1].x = p[0] - side[0] * w; v[1].y = p[1] - side[1] * w; v[1].z = p[2] - side[2] * w;
        v[2].x = p[0] - st[0]; v[2].y = p[1] - st[1]; v[2].z = p[2] - st[2];
        for (int j = 0; j < 3; j++) { v[j].u = v[j].v = 0; v[j].r = cr; v[j].g = cg; v[j].b = cb; v[j].a = 255; }
        k++;
    }
    if (!k) return;
    static uint16_t idx[WORLD_DROPS * 3];
    static int idx_set;
    if (!idx_set) { for (int i = 0; i < WORLD_DROPS * 3; i++) idx[i] = (uint16_t)i; idx_set = 1; }
    r3d_set_model_identity(cam->x, cam->y, cam->z);
    r3d_draw(g_wv, k * 3, idx, k, NULL, R3D_HALF | R3D_NO_ZWRITE | R3D_TWO_SIDED);
    g_world_drawn = k;
}

/* the world's rain clock and the glass drops both stop under menus */
void rain_tick(float dt) { world_tick(dt); }
