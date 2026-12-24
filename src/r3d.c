/* r3d.c - the software 3D renderer (see r3d.h) */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "r3d.h"
#include "platform.h"
#include "font5x7.h"

R3DOptions r3d_opt = {1, 1, 1, 1};
int r3d_stat_tris, r3d_stat_drawn;

static px16 *g_fb;
static float *g_zb;
static R3DCam g_cam;
static float g_f;                 /* pixels per unit at distance 1 */
static float g_fog_start = 1e9f, g_fog_end = 2e9f;
static int g_fog_r, g_fog_g, g_fog_b;
static float g_M[9], g_T[3];       /* model -> camera: camera = T + x*M[0..2] + y*M[3..5] + z*M[6..8] */

/* ---------- triangles waiting to be drawn ---------- */
enum { A_IZ, A_U, A_V, A_R, A_G, A_B, A_F, NA };
typedef struct {
    float x[3], y[3];              /* sorted from top to bottom */
    float rx, ry;                  /* where the attributes are measured from */
    float a0[NA], dx[NA], dy[NA];
    int ymin, ymax;                /* rows covered, ymax is one past the last */
    const R3DTex *tex;
    int flags;
} Cmd;

#define MAX_CMDS 40000
static Cmd *g_cmds;
static int g_ncmd;

/* ---------- small helpers ---------- */
void v3_norm(float *v)
{
    float l = sqrtf(v3_dot(v, v));
    if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

void rot_from_hpb(float *r, float h, float p, float b)
{
    float sh = sinf(h), ch = cosf(h), sp = sinf(p), cp = cosf(p), sb = sinf(b), cb = cosf(b);
    float f[3] = {sh * cp, sp, ch * cp};
    float r0[3] = {ch, 0, -sh};
    float u0[3];
    v3_cross(u0, f, r0);
    for (int i = 0; i < 3; i++) {
        r[i] = r0[i] * cb - u0[i] * sb;
        r[3 + i] = u0[i] * cb + r0[i] * sb;
        r[6 + i] = f[i];
    }
}

R3DTex *tex_new(int wbits, int hbits)
{
    R3DTex *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->wbits = wbits; t->hbits = hbits;
    t->w = 1 << wbits; t->h = 1 << hbits;
    t->pix = calloc((size_t)t->w * t->h, sizeof(px16));
    if (!t->pix) { free(t); return NULL; }
    return t;
}

void tex_free(R3DTex *t)
{
    if (!t) return;
    free(t->pix);
    free(t);
}

void r3d_init(void)
{
    if (!g_fb) g_fb = calloc(R3D_W * R3D_H, sizeof(px16));
    if (!g_zb) g_zb = calloc(R3D_W * R3D_H, sizeof(float));
    if (!g_cmds) g_cmds = malloc(sizeof(Cmd) * MAX_CMDS);
}

void r3d_begin(px16 clear)
{
    r3d_init();
    for (int i = 0; i < R3D_W * R3D_H; i++) g_fb[i] = clear;
    memset(g_zb, 0, sizeof(float) * R3D_W * R3D_H);
    g_ncmd = 0;
    r3d_stat_tris = r3d_stat_drawn = 0;
}

px16 *r3d_pixels(void) { return g_fb; }

void r3d_set_camera(const R3DCam *cam)
{
    g_cam = *cam;
    if (g_cam.znear <= 0) g_cam.znear = 0.5f;
    g_f = (R3D_H * 0.5f) / tanf(g_cam.fov_y * 0.5f);
}

const R3DCam *r3d_camera(void) { return &g_cam; }

void r3d_set_fog(int r, int g, int b, float start, float end)
{
    g_fog_r = r; g_fog_g = g; g_fog_b = b;
    g_fog_start = start;
    g_fog_end = end > start + 1 ? end : start + 1;
}

void r3d_set_model(double px, double py, double pz, const float rot[9], float scale)
{
    float t[3] = {(float)(px - g_cam.x), (float)(py - g_cam.y), (float)(pz - g_cam.z)};
    g_T[0] = v3_dot(g_cam.right, t);
    g_T[1] = v3_dot(g_cam.up, t);
    g_T[2] = v3_dot(g_cam.fwd, t);
    for (int i = 0; i < 3; i++) {
        const float *a = rot + 3 * i;
        g_M[3 * i + 0] = v3_dot(g_cam.right, a) * scale;
        g_M[3 * i + 1] = v3_dot(g_cam.up, a) * scale;
        g_M[3 * i + 2] = v3_dot(g_cam.fwd, a) * scale;
    }
}

void r3d_set_model_identity(double px, double py, double pz)
{
    static const float I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    r3d_set_model(px, py, pz, I, 1);
}

static inline void to_cam(float x, float y, float z, float *o)
{
    o[0] = g_T[0] + x * g_M[0] + y * g_M[3] + z * g_M[6];
    o[1] = g_T[1] + x * g_M[1] + y * g_M[4] + z * g_M[7];
    o[2] = g_T[2] + x * g_M[2] + y * g_M[5] + z * g_M[8];
}

int r3d_project_model(float x, float y, float z, float *sx, float *sy, float *depth)
{
    float c[3];
    to_cam(x, y, z, c);
    if (depth) *depth = c[2];
    if (c[2] < 0.01f) return 0;
    *sx = R3D_W * 0.5f + c[0] * g_f / c[2];
    *sy = R3D_H * 0.5f - c[1] * g_f / c[2];
    return 1;
}

int r3d_project(double x, double y, double z, float *sx, float *sy, float *depth)
{
    float t[3] = {(float)(x - g_cam.x), (float)(y - g_cam.y), (float)(z - g_cam.z)};
    float cz = v3_dot(g_cam.fwd, t);
    if (depth) *depth = cz;
    if (cz < 0.01f) return 0;
    *sx = R3D_W * 0.5f + v3_dot(g_cam.right, t) * g_f / cz;
    *sy = R3D_H * 0.5f - v3_dot(g_cam.up, t) * g_f / cz;
    return 1;
}

/* ---------- clipping and setup ---------- */
/* a corner in camera space: x y z, u v, r g b, fog */
typedef struct { float p[3]; float a[6]; } CV;

#define GUARD 1.6f   /* how far past the screen edge corners may go before the side planes clip */

static float plane_d(const CV *v, int plane)
{
    float kx = GUARD * (R3D_W * 0.5f) / g_f, ky = GUARD * (R3D_H * 0.5f) / g_f;
    switch (plane) {
    case 0: return v->p[2] - g_cam.znear;
    case 1: return v->p[0] + v->p[2] * kx;
    case 2: return -v->p[0] + v->p[2] * kx;
    case 3: return v->p[1] + v->p[2] * ky;
    default: return -v->p[1] + v->p[2] * ky;
    }
}

static int clip_poly(CV *in, int n, CV *out, int plane)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        CV *a = &in[i], *b = &in[(i + 1) % n];
        float da = plane_d(a, plane), db = plane_d(b, plane);
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            CV *c = &out[m++];
            for (int k = 0; k < 3; k++) c->p[k] = a->p[k] + (b->p[k] - a->p[k]) * t;
            for (int k = 0; k < 6; k++) c->a[k] = a->a[k] + (b->a[k] - a->a[k]) * t;
        }
    }
    return m;
}

static void setup_tri(const CV *v0, const CV *v1, const CV *v2, const R3DTex *tex, int flags)
{
    if (g_ncmd >= MAX_CMDS) return;
    const CV *v[3] = {v0, v1, v2};
    float sx[3], sy[3], at[3][NA];
    /* ground markings (runways, apron) are always perspective correct: they are big flat quads seen at a
       low angle, where the PS1 wobble bends the painted lines into zigzags */
    int persp = (!r3d_opt.affine || (flags & R3D_DECAL)) && (flags & R3D_TEX);
    for (int i = 0; i < 3; i++) {
        float iz = 1.0f / v[i]->p[2];
        sx[i] = R3D_W * 0.5f + v[i]->p[0] * g_f * iz;
        sy[i] = R3D_H * 0.5f - v[i]->p[1] * g_f * iz;
        if (r3d_opt.snap) { sx[i] = floorf(sx[i] + 0.5f); sy[i] = floorf(sy[i] + 0.5f); }
        at[i][A_IZ] = iz;
        at[i][A_U] = v[i]->a[0];
        at[i][A_V] = v[i]->a[1];
        at[i][A_R] = v[i]->a[2];
        at[i][A_G] = v[i]->a[3];
        at[i][A_B] = v[i]->a[4];
        at[i][A_F] = v[i]->a[5];
    }
    float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (fabsf(area) < 1e-4f) return;
    if (tex && (flags & R3D_TEX)) {
        /* keep texture coordinates small so the fixed-point maths stays exact */
        float fu = floorf(fminf(at[0][A_U], fminf(at[1][A_U], at[2][A_U])));
        float fv = floorf(fminf(at[0][A_V], fminf(at[1][A_V], at[2][A_V])));
        for (int i = 0; i < 3; i++) {
            at[i][A_U] = (at[i][A_U] - fu) * tex->w;
            at[i][A_V] = (at[i][A_V] - fv) * tex->h;
            if (persp) { at[i][A_U] *= at[i][A_IZ]; at[i][A_V] *= at[i][A_IZ]; }
        }
    }
    Cmd *c = &g_cmds[g_ncmd++];
    float inv = 1.0f / area;
    c->rx = sx[0]; c->ry = sy[0];
    for (int k = 0; k < NA; k++) {
        float d1 = at[1][k] - at[0][k], d2 = at[2][k] - at[0][k];
        c->a0[k] = at[0][k];
        c->dx[k] = (d1 * (sy[2] - sy[0]) - d2 * (sy[1] - sy[0])) * inv;
        c->dy[k] = (d2 * (sx[1] - sx[0]) - d1 * (sx[2] - sx[0])) * inv;
    }
    /* sort the corners top to bottom */
    int o[3] = {0, 1, 2};
    if (sy[o[1]] < sy[o[0]]) { int t = o[0]; o[0] = o[1]; o[1] = t; }
    if (sy[o[2]] < sy[o[1]]) { int t = o[1]; o[1] = o[2]; o[2] = t; }
    if (sy[o[1]] < sy[o[0]]) { int t = o[0]; o[0] = o[1]; o[1] = t; }
    for (int i = 0; i < 3; i++) { c->x[i] = sx[o[i]]; c->y[i] = sy[o[i]]; }
    c->ymin = (int)ceilf(c->y[0] - 0.5f);
    c->ymax = (int)ceilf(c->y[2] - 0.5f);
    if (c->ymin < 0) c->ymin = 0;
    if (c->ymax > R3D_H) c->ymax = R3D_H;
    if (c->ymin >= c->ymax) { g_ncmd--; return; }
    c->tex = (flags & R3D_TEX) ? tex : NULL;
    c->flags = flags | (persp ? 0x10000 : 0);
}

static void add_tri(const CV *a, const CV *b, const CV *c, const R3DTex *tex, int flags)
{
    r3d_stat_tris++;
    /* skip the back side */
    if (!(flags & R3D_TWO_SIDED)) {
        float e1[3] = {b->p[0] - a->p[0], b->p[1] - a->p[1], b->p[2] - a->p[2]};
        float e2[3] = {c->p[0] - a->p[0], c->p[1] - a->p[1], c->p[2] - a->p[2]};
        float n[3];
        v3_cross(n, e1, e2);
        if (v3_dot(n, a->p) >= 0) return;
    }
    /* which planes is each corner outside? */
    int out_all = 31, out_any = 0;
    const CV *vs[3] = {a, b, c};
    for (int i = 0; i < 3; i++) {
        int code = 0;
        for (int pl = 0; pl < 5; pl++)
            if (plane_d(vs[i], pl) < 0) code |= 1 << pl;
        out_all &= code;
        out_any |= code;
    }
    if (out_all) return;                    /* wholly outside one plane */
    if (!out_any) { setup_tri(a, b, c, tex, flags); return; }
    CV buf1[12], buf2[12];
    buf1[0] = *a; buf1[1] = *b; buf1[2] = *c;
    int n = 3;
    CV *in = buf1, *out = buf2;
    for (int pl = 0; pl < 5 && n >= 3; pl++) {
        if (!(out_any & (1 << pl))) continue;
        n = clip_poly(in, n, out, pl);
        CV *t = in; in = out; out = t;
    }
    for (int i = 1; i + 1 < n; i++) setup_tri(&in[0], &in[i], &in[i + 1], tex, flags);
}

#define MAX_DRAW_VERTS 8192
static CV g_cv[MAX_DRAW_VERTS];

static inline void make_cv(const R3DVert *v, CV *o, int flags)
{
    to_cam(v->x, v->y, v->z, o->p);
    o->a[0] = v->u; o->a[1] = v->v;
    o->a[2] = v->r; o->a[3] = v->g; o->a[4] = v->b;
    if (flags & (R3D_NO_FOG | R3D_SKY)) o->a[5] = 0;
    else {
        float d = sqrtf(o->p[0] * o->p[0] + o->p[1] * o->p[1] + o->p[2] * o->p[2]);
        float f = (d - g_fog_start) / (g_fog_end - g_fog_start);
        o->a[5] = f <= 0 ? 0 : f >= 1 ? 255 : f * 255;
    }
}

void r3d_draw(const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags)
{
    if (nv > MAX_DRAW_VERTS) nv = MAX_DRAW_VERTS;
    for (int i = 0; i < nv; i++) make_cv(&v[i], &g_cv[i], flags);
    for (int t = 0; t < ntri; t++) {
        int a = idx[3 * t], b = idx[3 * t + 1], c = idx[3 * t + 2];
        if (a >= nv || b >= nv || c >= nv) continue;
        add_tri(&g_cv[a], &g_cv[b], &g_cv[c], tex, flags);
    }
}

void r3d_tri(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DTex *tex, int flags)
{
    CV ca, cb, cc;
    make_cv(a, &ca, flags); make_cv(b, &cb, flags); make_cv(c, &cc, flags);
    add_tri(&ca, &cb, &cc, tex, flags);
}

void r3d_quad(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags)
{
    CV ca, cb, cc, cd;
    make_cv(a, &ca, flags); make_cv(b, &cb, flags); make_cv(c, &cc, flags); make_cv(d, &cd, flags);
    add_tri(&ca, &cb, &cc, tex, flags);
    add_tri(&ca, &cc, &cd, tex, flags);
}

/* ---------- drawing pixels ---------- */
static const int DITHER[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static void raster_rows(const Cmd *c, int y0, int y1)
{
    const int flags = c->flags;
    const R3DTex *tex = c->tex;
    const int ztest = !(flags & (R3D_NO_ZTEST | R3D_SKY)), zwrite = !(flags & (R3D_NO_ZWRITE | R3D_SKY));
    const int half = flags & R3D_HALF, add = flags & R3D_ADD, persp = flags & 0x10000;
    const int dith = r3d_opt.dither;
    const float zmul = (flags & R3D_DECAL) ? 1.025f : 1.0f;
    const int fr = g_fog_r, fg = g_fog_g, fb = g_fog_b;
    const float *X = c->x, *Y = c->y;
    int wm = tex ? tex->w - 1 : 0, hm = tex ? tex->h - 1 : 0, wb = tex ? tex->wbits : 0;
    const px16 *tp = tex ? tex->pix : NULL;
    float dy02 = Y[2] - Y[0], dy01 = Y[1] - Y[0], dy12 = Y[2] - Y[1];
    float s02 = dy02 > 0 ? (X[2] - X[0]) / dy02 : 0;
    float s01 = dy01 > 0 ? (X[1] - X[0]) / dy01 : 0;
    float s12 = dy12 > 0 ? (X[2] - X[1]) / dy12 : 0;
    /* is the middle corner on the left or right of the long edge? */
    float xm = X[0] + s02 * dy01;
    int mid_left = X[1] < xm;
    if (y0 < c->ymin) y0 = c->ymin;
    if (y1 > c->ymax) y1 = c->ymax;
    for (int y = y0; y < y1; y++) {
        float py = y + 0.5f;
        float xl = X[0] + s02 * (py - Y[0]);
        float xs = py < Y[1] ? X[0] + s01 * (py - Y[0]) : X[1] + s12 * (py - Y[1]);
        float xa, xb;
        if (mid_left) { xa = xs; xb = xl; } else { xa = xl; xb = xs; }
        int ix0 = (int)ceilf(xa - 0.5f), ix1 = (int)ceilf(xb - 0.5f);
        if (ix0 < 0) ix0 = 0;
        if (ix1 > R3D_W) ix1 = R3D_W;
        if (ix0 >= ix1) continue;
        float ox = ix0 + 0.5f - c->rx, oy = py - c->ry;
        float iz = c->a0[A_IZ] + c->dx[A_IZ] * ox + c->dy[A_IZ] * oy;
        float diz = c->dx[A_IZ];
        float uf = c->a0[A_U] + c->dx[A_U] * ox + c->dy[A_U] * oy;
        float vf = c->a0[A_V] + c->dx[A_V] * ox + c->dy[A_V] * oy;
        int r = (int)((c->a0[A_R] + c->dx[A_R] * ox + c->dy[A_R] * oy) * 256);
        int g = (int)((c->a0[A_G] + c->dx[A_G] * ox + c->dy[A_G] * oy) * 256);
        int b = (int)((c->a0[A_B] + c->dx[A_B] * ox + c->dy[A_B] * oy) * 256);
        int f = (int)((c->a0[A_F] + c->dx[A_F] * ox + c->dy[A_F] * oy) * 256);
        int dr = (int)(c->dx[A_R] * 256), dg = (int)(c->dx[A_G] * 256), db = (int)(c->dx[A_B] * 256), df = (int)(c->dx[A_F] * 256);
        uint32_t u = 0, v = 0, du = 0, dv = 0;
        float duf = c->dx[A_U], dvf = c->dx[A_V];
        int seg_left = 0;
        if (tex && !persp) {
            u = (uint32_t)(int64_t)(uf * 65536.0f); v = (uint32_t)(int64_t)(vf * 65536.0f);
            du = (uint32_t)(int32_t)(duf * 65536.0f); dv = (uint32_t)(int32_t)(dvf * 65536.0f);
        }
        px16 *row = g_fb + y * R3D_W;
        float *zrow = g_zb + y * R3D_W;
        const int *drow = DITHER[y & 3];
        for (int x = ix0; x < ix1; x++) {
            if (tex && persp && seg_left == 0) {
                /* perspective-correct textures: find the true position every 16 pixels */
                int n = ix1 - x < 16 ? ix1 - x : 16;
                float iz1 = iz + diz * n;
                float ua = uf / iz, va = vf / iz;
                float ub = (uf + duf * n) / iz1, vb = (vf + dvf * n) / iz1;
                u = (uint32_t)(int64_t)(ua * 65536.0f); v = (uint32_t)(int64_t)(va * 65536.0f);
                du = (uint32_t)(int32_t)((ub - ua) / n * 65536.0f); dv = (uint32_t)(int32_t)((vb - va) / n * 65536.0f);
                uf += duf * n; vf += dvf * n;
                seg_left = n;
            }
            seg_left--;
            int cr, cg, cb;
            if (ztest && iz * zmul <= zrow[x]) goto next;
            if (tex) {
                px16 t = tp[(((v >> 16) & hm) << wb) | ((u >> 16) & wm)];
                if (!(t & 0x8000)) goto next;
                cr = ((t & 31) << 3) * (r >> 8) >> 7;
                cg = (((t >> 5) & 31) << 3) * (g >> 8) >> 7;
                cb = (((t >> 10) & 31) << 3) * (b >> 8) >> 7;
            } else {
                cr = r >> 8; cg = g >> 8; cb = b >> 8;
            }
            if (f > 0) {
                int ff = f >> 8;
                cr += (fr - cr) * ff >> 8;
                cg += (fg - cg) * ff >> 8;
                cb += (fb - cb) * ff >> 8;
            }
            if (dith) { int d = drow[x & 3]; cr += d; cg += d; cb += d; }
            cr = clamp255(cr); cg = clamp255(cg); cb = clamp255(cb);
            if (half || add) {
                px16 o = row[x];
                int orr = (o & 31) << 3, og = ((o >> 5) & 31) << 3, ob = ((o >> 10) & 31) << 3;
                if (half) { cr = (cr + orr) >> 1; cg = (cg + og) >> 1; cb = (cb + ob) >> 1; }
                else { cr = clamp255(cr + orr); cg = clamp255(cg + og); cb = clamp255(cb + ob); }
            }
            row[x] = (px16)((cr >> 3) | ((cg >> 3) << 5) | ((cb >> 3) << 10) | 0x8000);
            if (zwrite) zrow[x] = iz;
        next:
            iz += diz;
            u += du; v += dv;
            r += dr; g += dg; b += db; f += df;
        }
    }
}

#define BANDS 16
static void draw_band(int band, void *user)
{
    (void)user;
    int y0 = band * R3D_H / BANDS, y1 = (band + 1) * R3D_H / BANDS;
    for (int i = 0; i < g_ncmd; i++) {
        const Cmd *c = &g_cmds[i];
        if (c->ymax <= y0 || c->ymin >= y1) continue;
        raster_rows(c, y0, y1);
    }
}

void r3d_flush(void)
{
    if (g_ncmd == 0) return;
    r3d_stat_drawn += g_ncmd;
    plat_parallel(BANDS, draw_band, NULL);
    g_ncmd = 0;
}

void r3d_clear_depth(void)
{
    r3d_flush();
    memset(g_zb, 0, sizeof(float) * R3D_W * R3D_H);
}

px16 *r3d_finish(void)
{
    r3d_flush();
    return g_fb;
}

/* ---------- 2D drawing into textures ---------- */
void cv_clear(R3DTex *t, px16 c)
{
    for (int i = 0; i < t->w * t->h; i++) t->pix[i] = c;
}

void cv_rect(R3DTex *t, int x, int y, int w, int h, px16 c)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > t->w ? t->w : x + w, y1 = y + h > t->h ? t->h : y + h;
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++) t->pix[j * t->w + i] = c;
}

void cv_tri(R3DTex *t, float x0, float y0, float x1, float y1, float x2, float y2, px16 c)
{
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-6f) return;
    int ix0 = (int)floorf(fminf(x0, fminf(x1, x2))), ix1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int iy0 = (int)floorf(fminf(y0, fminf(y1, y2))), iy1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > t->w) ix1 = t->w;
    if (iy1 > t->h) iy1 = t->h;
    float s = area > 0 ? 1.0f : -1.0f;
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) * s;
            float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) * s;
            float w2 = ((x0 - px) * (y1 - py) - (x1 - px) * (y0 - py)) * s;
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) t->pix[y * t->w + x] = c;
        }
}

void cv_line(R3DTex *t, float x0, float y0, float x1, float y1, float width, px16 c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-4f) return;
    float nx = -dy / l * width * 0.5f, ny = dx / l * width * 0.5f;
    cv_tri(t, x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
    cv_tri(t, x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

void cv_ring(R3DTex *t, float cx, float cy, float r, float width, px16 c)
{
    float ro = r * r, ri = (r - width) > 0 ? (r - width) * (r - width) : -1;
    int y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r), x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r);
    if (y0 < 0) y0 = 0;
    if (x0 < 0) x0 = 0;
    if (y1 > t->h) y1 = t->h;
    if (x1 > t->w) x1 = t->w;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = dx * dx + dy * dy;
            if (d <= ro && d > ri) t->pix[y * t->w + x] = c;
        }
}

void cv_circle(R3DTex *t, float cx, float cy, float r, px16 c) { cv_ring(t, cx, cy, r, r + 1, c); }

int cv_text_w(int scale, const char *s) { return (int)strlen(s) * 6 * scale - scale; }

void cv_text(R3DTex *t, int x, int y, int scale, px16 c, const char *s)
{
    for (; *s; s++, x += 6 * scale) {
        const unsigned char *g = font5x7_glyph((unsigned char)*s);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (1 << row)) cv_rect(t, x + col * scale, y + row * scale, scale, scale, c);
    }
}

void cv_text_c(R3DTex *t, int cx, int y, int scale, px16 c, const char *s)
{
    cv_text(t, cx - cv_text_w(scale, s) / 2, y, scale, c, s);
}
