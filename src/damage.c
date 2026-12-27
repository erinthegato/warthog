/* damage.c - bullet holes in the jet's skin and cracks in its canopy glass.
 *
 * A hole is a spot on one of the model's own triangles (the fuselage's or the wing's), so it sits on
 * the skin wherever the hit was: a dark ragged hole with a ring of scorched, torn skin round it.
 * A crack is a star of thin bright lines on one of the cockpit's glass panels, with a broken ring
 * round the middle, drawn over the cockpit like the rain drops are. Both stay until the jet is repaired. */
#include <math.h>
#include <string.h>
#include "damage.h"
#include "game.h"
#include "model.h"
#include "cockpit.h"
#include "env.h"
#include "r3d.h"
#include "weapons.h"

#define MAX_HOLES 32
#define MAX_CRACKS 4
#define CRACK_RAYS 8

typedef struct {
    float p[3], n[3], t[3];   /* where on the skin (plane space), its outward normal, and a direction along it */
    float r;                  /* how big */
    int wing;                 /* 1 = on the wing mesh (also seen from the cockpit) */
    unsigned seed;
} Hole;

typedef struct {
    int s;                    /* which glass panel */
    float u, v, r;            /* where on it and how far the lines run (metres) */
    unsigned seed;
} Crack;

static Hole holes[MAX_HOLES];
static int nholes, next_hole;
static Crack cracks[MAX_CRACKS];
static int ncracks;
static unsigned g_seed = 0x2545f491u;

static float frand(void) { g_seed = g_seed * 1664525u + 1013904223u; return (g_seed >> 8) * (1.0f / 16777216.0f); }
static float rnd_of(unsigned *s) { *s = *s * 1664525u + 1013904223u; return (*s >> 8) * (1.0f / 16777216.0f); }

void damage_clear(void) { nholes = next_hole = 0; ncracks = 0; }
int damage_holes(void) { return nholes; }
int damage_cracks(void) { return ncracks; }

/* a random spot on mesh m: a triangle picked by its size, then a point inside it */
static int skin_spot(const Mesh *m, float *p, float *n, float *t)
{
    int ntri = m->ni / 3;
    if (ntri <= 0) return 0;
    for (int tries = 0; tries < 24; tries++) {
        int k = (int)(frand() * ntri);
        if (k >= ntri) k = ntri - 1;
        const float *a = m->v[m->idx[k * 3]].p, *b = m->v[m->idx[k * 3 + 1]].p, *c = m->v[m->idx[k * 3 + 2]].p;
        float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float area = sqrtf(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]) * 0.5f;
        /* big panels get most hits; slivers and tiny faces are no place for a hole */
        if (area < 0.12f || frand() > fminf(1, area / 1.5f)) continue;
        float u = frand(), v = frand();
        if (u + v > 1) { u = 1 - u; v = 1 - v; }
        for (int i = 0; i < 3; i++) p[i] = a[i] + e1[i] * u + e2[i] * v;
        float l = area * 2;
        for (int i = 0; i < 3; i++) n[i] = cr[i] / l;
        /* face it the way the model's own corners say is outside */
        const float *vn = m->v[m->idx[k * 3]].n;
        if (n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2] < 0) for (int i = 0; i < 3; i++) n[i] = -n[i];
        float el = sqrtf(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]) + 1e-6f;
        for (int i = 0; i < 3; i++) t[i] = e1[i] / el;
        return 1;
    }
    return 0;
}

static void add_hole(const Aircraft *a, float size, const float *near)
{
    const PlaneModel *pm = model_plane(a->type);
    /* a few spots, and keep the one nearest where the round came in */
    Hole best;
    float bd = 1e9f;
    int got = 0;
    for (int k = 0; k < (near ? 16 : 1); k++) {
        Hole h;
        h.wing = frand() < 0.55f;
        if (!skin_spot(h.wing ? &pm->wing : &pm->fus, h.p, h.n, h.t)) continue;
        float d = 0;
        if (near) for (int i = 0; i < 3; i++) d += (h.p[i] - near[i]) * (h.p[i] - near[i]);
        if (d < bd) { bd = d; best = h; got = 1; }
    }
    if (!got) return;
    best.r = size * (0.75f + frand() * 0.5f);
    best.seed = (unsigned)(frand() * 4e9f) | 1u;
    holes[next_hole] = best;
    next_hole = (next_hole + 1) % MAX_HOLES;
    if (nholes < MAX_HOLES) nholes++;
}

static void add_crack(const Aircraft *a, float size)
{
    const CockpitGlass *g = cockpit_glass(a->type, NULL);
    if (!g->n || model_canopy_gone()) return;
    Crack c;
    /* mostly the windscreen and the canopy's top, where rounds from the front and above come through */
    float r = frand();
    c.s = r < 0.45f ? 0 : r < 0.6f ? 1 : r < 0.75f ? 2 : 3 + (int)(frand() * 3);
    if (c.s >= g->n) c.s = 0;
    c.u = 0.2f + frand() * 0.6f;
    c.v = 0.2f + frand() * 0.6f;
    c.r = size;
    c.seed = (unsigned)(frand() * 4e9f) | 1u;
    if (ncracks < MAX_CRACKS) cracks[ncracks++] = c;
    else cracks[(int)(frand() * MAX_CRACKS) % MAX_CRACKS] = c;
}

void damage_test_crack(const Aircraft *a) { add_crack(a, 0.18f); }

void damage_hit(const Aircraft *a, float d, const double *at, int burst)
{
    float near[3], *np = NULL;
    if (at) {
        const float *R = a->rot, *U = a->rot + 3, *F = a->rot + 6;
        double dx = at[0] - a->x, dy = at[1] - a->y, dz = at[2] - a->z;
        near[0] = (float)(dx * R[0] + dy * R[1] + dz * R[2]);
        near[1] = (float)(dx * U[0] + dy * U[1] + dz * U[2]);
        near[2] = (float)(dx * F[0] + dy * F[1] + dz * F[2]);
        np = near;
    }
    if (burst) {
        /* a missile's fragments: a spray of holes on the side it went off, maybe the glass too */
        int n = 5 + (int)(d / 8);
        for (int k = 0; k < n; k++) add_hole(a, 0.13f + frand() * 0.09f, np);
        if (frand() < 0.6f) add_crack(a, 0.16f + frand() * 0.08f);
    } else {
        add_hole(a, d > 3 ? 0.28f : 0.22f, np);
        /* a cannon round now and then comes through the glass (more often from in front and above) */
        float front = np && np[2] > 0 && np[1] > -0.5f ? 0.25f : 0.1f;
        if (frand() < front) add_crack(a, 0.12f + frand() * 0.08f);
    }
}

/* ------------------------------------------------------------------ drawing */

#define DV_MAX 1200
static R3DVert g_v[2][DV_MAX];
static uint16_t g_i[2][DV_MAX * 2];

static void vtx(R3DVert *o, const float *p, float a, const float *e1, float b, const float *e2, const float *off, int r, int g, int bl)
{
    o->x = p[0] + e1[0] * a + e2[0] * b + off[0];
    o->y = p[1] + e1[1] * a + e2[1] * b + off[1];
    o->z = p[2] + e1[2] * a + e2[2] * b + off[2];
    o->u = o->v = 0;
    o->r = (uint8_t)r; o->g = (uint8_t)g; o->b = (uint8_t)bl; o->a = 255;
}

/* a burning engine: flames out of the back of its pod, flickering, longer the faster the jet goes */
static void draw_fire(const Aircraft *a, const Xform *plane, int e, float t)
{
    static R3DVert v[2 * 9];
    static uint16_t ix[2 * 8 * 3];
    float sp = sqrtf(a->vel[0] * a->vel[0] + a->vel[1] * a->vel[1] + a->vel[2] * a->vel[2]);
    float x0 = e ? 1.45f : -1.45f, y0 = 1.61f, z0 = -3.9f;
    for (int L = 0; L < 2; L++) {
        float fl = 0.75f + 0.25f * sinf(t * (31 + L * 7) + e * 2) * sinf(t * 13 + L);
        float len = (L ? 1.4f : 2.4f + fminf(sp, 160) * 0.015f) * fl, rad = L ? 0.26f : 0.42f;
        R3DVert *q = &v[L * 9];
        /* the tip, then a ring round the pod's back */
        q[0].x = x0; q[0].y = y0 + len * 0.08f; q[0].z = z0 - len;
        q[0].r = L ? 120 : 70; q[0].g = L ? 50 : 14; q[0].b = 0; q[0].a = 255; q[0].u = q[0].v = 0;
        for (int k = 0; k < 8; k++) {
            float an = k * 0.785398f;
            R3DVert *o = &q[1 + k];
            o->x = x0 + cosf(an) * rad; o->y = y0 + sinf(an) * rad; o->z = z0;
            o->r = 255; o->g = L ? 230 : 150; o->b = L ? 120 : 40; o->a = 255; o->u = o->v = 0;
            uint16_t *w = &ix[(L * 8 + k) * 3];
            w[0] = (uint16_t)(L * 9); w[1] = (uint16_t)(L * 9 + 1 + k); w[2] = (uint16_t)(L * 9 + 1 + (k + 1) % 8);
        }
    }
    r3d_set_model(plane->x, plane->y, plane->z, plane->rot, 1);
    r3d_draw(v, 18, ix, 16, NULL, R3D_ADD | R3D_NO_ZWRITE | R3D_TWO_SIDED);
}

void damage_draw_plane(const Aircraft *a, const Xform *plane, int inside)
{
    const R3DCam *cam = r3d_camera();
    double cx = plane->x - cam->x, cy = plane->y - cam->y, cz = plane->z - cam->z;
    double cd = cx * cx + cy * cy + cz * cz;
    if (cd < 4000.0 * 4000.0) for (int e = 0; e < 2; e++) if (weapons_engine_fire(e)) draw_fire(a, plane, e, G.time_real);
    if (!nholes) return;
    if (cd > 300.0 * 300.0) return;   /* too small to see */
    float lt = env_light(&G.env, a->x, a->z);
    /* [0] the scorched, torn skin round each hole, [1] the dark hole on top of it */
    int nv[2] = {0, 0}, ni[2] = {0, 0};
    int mr = (int)(62 * lt), mg = (int)(58 * lt), mb = (int)(52 * lt);   /* scorched skin round the hole */
    int hr = (int)(22 * lt), hg = (int)(20 * lt), hb = (int)(18 * lt);
    for (int h = 0; h < nholes; h++) {
        const Hole *o = &holes[h];
        if (inside && !o->wing) continue;
        if (nv[0] + 9 > DV_MAX || nv[1] + 9 > DV_MAX) break;
        float b2[3] = {o->n[1] * o->t[2] - o->n[2] * o->t[1], o->n[2] * o->t[0] - o->n[0] * o->t[2], o->n[0] * o->t[1] - o->n[1] * o->t[0]};
        unsigned s = o->seed;
        float off0[3] = {o->n[0] * 0.07f, o->n[1] * 0.07f, o->n[2] * 0.07f};
        float off1[3] = {o->n[0] * 0.085f, o->n[1] * 0.085f, o->n[2] * 0.085f};
        /* a ragged ring of eight points, each its own distance out */
        for (int L = 0; L < 2; L++) {
            R3DVert *v = &g_v[L][nv[L]];
            uint16_t *ix = &g_i[L][ni[L]];
            int base = nv[L];
            int c0 = L ? hr : mr, c1 = L ? hg : mg, c2 = L ? hb : mb;
            vtx(&v[0], o->p, 0, o->t, 0, b2, L ? off1 : off0, c0, c1, c2);
            for (int k = 0; k < 8; k++) {
                float ang = k * 0.785398f + (rnd_of(&s) - 0.5f) * 0.5f;
                float rr = o->r * (L ? 0.5f + rnd_of(&s) * 0.3f : 1.0f + rnd_of(&s) * 0.6f);
                int sh = L ? 0 : (int)(rnd_of(&s) * 30) - 15;   /* the torn edge is uneven */
                vtx(&v[1 + k], o->p, cosf(ang) * rr, o->t, sinf(ang) * rr, b2, L ? off1 : off0,
                    c0 + sh < 0 ? 0 : c0 + sh, c1 + sh < 0 ? 0 : c1 + sh, c2 + sh < 0 ? 0 : c2 + sh);
            }
            for (int k = 0; k < 8; k++) { ix[k * 3] = (uint16_t)base; ix[k * 3 + 1] = (uint16_t)(base + 1 + k); ix[k * 3 + 2] = (uint16_t)(base + 1 + (k + 1) % 8); }
            nv[L] += 9; ni[L] += 24;
        }
    }
    if (!ni[0]) return;
    r3d_set_model(plane->x, plane->y, plane->z, plane->rot, 1);
    r3d_draw(g_v[0], nv[0], g_i[0], ni[0] / 3, NULL, R3D_TWO_SIDED);
    r3d_draw(g_v[1], nv[1], g_i[1], ni[1] / 3, NULL, R3D_TWO_SIDED);
}

static void patch(const float p[4][3], float u, float v, float *o, float *pu, float *pv)
{
    for (int i = 0; i < 3; i++) {
        float b0 = p[0][i] + (p[1][i] - p[0][i]) * u, b1 = p[3][i] + (p[2][i] - p[3][i]) * u;
        o[i] = b0 + (b1 - b0) * v;
        pu[i] = (1 - v) * (p[1][i] - p[0][i]) + v * (p[2][i] - p[3][i]);
        pv[i] = (1 - u) * (p[3][i] - p[0][i]) + u * (p[2][i] - p[1][i]);
    }
}

static void norm3(float *v) { float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) + 1e-9f; v[0] /= l; v[1] /= l; v[2] /= l; }

/* a thin line on the glass from a to b (in the panel's own two directions) */
static int line(R3DVert *v, uint16_t *ix, int base, const float *p, const float *e1, const float *e2,
                float ax, float ay, float bx, float by, float w, int c)
{
    float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy) + 1e-6f;
    float nx = -dy / l * w, ny = dx / l * w;
    static const float z[3] = {0, 0, 0};
    vtx(&v[0], p, ax + nx, e1, ay + ny, e2, z, c, c, c + 6);
    vtx(&v[1], p, bx + nx * 0.5f, e1, by + ny * 0.5f, e2, z, c, c, c + 6);
    vtx(&v[2], p, bx - nx * 0.5f, e1, by - ny * 0.5f, e2, z, c, c, c + 6);
    vtx(&v[3], p, ax - nx, e1, ay - ny, e2, z, c, c, c + 6);
    uint16_t t[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; k++) ix[k] = (uint16_t)(base + t[k]);
    return 4;
}

void damage_draw_glass(const Aircraft *a, const Xform *plane)
{
    if (!ncracks) return;
    float hinge[3];
    const CockpitGlass *g = cockpit_glass(a->type, hinge);
    if (model_canopy_gone()) return;
    float lt = env_light(&G.env, a->x, a->z);
    int c = (int)(40 + 80 * lt);
    for (int L = 0; L < 2; L++) {
        int nv = 0, ni = 0;
        for (int k = 0; k < ncracks; k++) {
            const Crack *cr = &cracks[k];
            if (cr->s >= g->n || g->on_canopy[cr->s] != L) continue;
            float p[3], pu[3], pv[3], nn[3];
            patch(g->p[cr->s], cr->u, cr->v, p, pu, pv);
            nn[0] = pu[1] * pv[2] - pu[2] * pv[1]; nn[1] = pu[2] * pv[0] - pu[0] * pv[2]; nn[2] = pu[0] * pv[1] - pu[1] * pv[0];
            norm3(nn);
            float e1[3] = {pu[0], pu[1], pu[2]}, e2[3];
            norm3(e1);
            e2[0] = nn[1] * e1[2] - nn[2] * e1[1]; e2[1] = nn[2] * e1[0] - nn[0] * e1[2]; e2[2] = nn[0] * e1[1] - nn[1] * e1[0];
            unsigned s = cr->seed;
            float ring_r[CRACK_RAYS], ang[CRACK_RAYS];
            for (int r = 0; r < CRACK_RAYS; r++) {
                if (nv + 16 > DV_MAX) break;
                /* each ray: three bent pieces, thinner and dimmer toward its end */
                float an = r * 6.2832f / CRACK_RAYS + (rnd_of(&s) - 0.5f) * 0.6f;
                float len = cr->r * (0.55f + rnd_of(&s) * 0.6f);
                float x = 0, y = 0;
                ang[r] = an;
                ring_r[r] = len * (0.3f + rnd_of(&s) * 0.15f);
                for (int seg = 0; seg < 3; seg++) {
                    an += (rnd_of(&s) - 0.5f) * 0.5f;
                    float nx = x + cosf(an) * len / 3, ny = y + sinf(an) * len / 3;
                    int cc = c - seg * c / 4;
                    nv += line(&g_v[0][nv], &g_i[0][ni], nv, p, e1, e2, x, y, nx, ny, 0.0016f - seg * 0.0003f, cc);
                    ni += 6;
                    x = nx; y = ny;
                }
            }
            /* the broken ring round the middle, joining the rays */
            for (int r = 0; r < CRACK_RAYS && nv + 4 <= DV_MAX; r++) {
                if (rnd_of(&s) < 0.3f) continue;
                int q = (r + 1) % CRACK_RAYS;
                nv += line(&g_v[0][nv], &g_i[0][ni], nv, p, e1, e2, cosf(ang[r]) * ring_r[r], sinf(ang[r]) * ring_r[r],
                           cosf(ang[q]) * ring_r[q], sinf(ang[q]) * ring_r[q], 0.0011f, c * 3 / 4);
                ni += 6;
            }
            /* the star where it hit: frosted white */
            if (nv + 9 <= DV_MAX) {
                static const float z[3] = {0, 0, 0};
                int base = nv;
                vtx(&g_v[0][nv++], p, 0, e1, 0, e2, z, c + 30, c + 30, c + 36);
                for (int k2 = 0; k2 < 8; k2++) {
                    float an = k2 * 0.785f, rr = 0.007f * (0.6f + rnd_of(&s) * 0.8f);
                    vtx(&g_v[0][nv++], p, cosf(an) * rr, e1, sinf(an) * rr, e2, z, c / 2, c / 2, c / 2);
                }
                for (int k2 = 0; k2 < 8; k2++) { g_i[0][ni++] = (uint16_t)base; g_i[0][ni++] = (uint16_t)(base + 1 + k2); g_i[0][ni++] = (uint16_t)(base + 1 + (k2 + 1) % 8); }
            }
        }
        if (!ni) continue;
        if (L == 0) r3d_set_model(plane->x, plane->y, plane->z, plane->rot, 1);
        else {
            Xform cx;
            xf_local(&cx, plane, hinge[0], hinge[1], hinge[2], 0, a->canopy * 0.5f);
            r3d_set_model(cx.x, cx.y, cx.z, cx.rot, 1);
        }
        r3d_draw(g_v[0], nv, g_i[0], ni / 3, NULL, R3D_ADD | R3D_NO_ZWRITE | R3D_TWO_SIDED | R3D_NO_FOG);
    }
}
