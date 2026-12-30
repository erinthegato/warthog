/* r3d.c - the software 3D renderer (see r3d.h) */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "r3d.h"
#include "platform.h"
#include "font5x7.h"
#ifdef R3D_GPU
#include "r3d_gpu.h"
#else
#define r3d_gpu 0
#endif

R3DOptions r3d_opt = {1, 1, 1, 1, 1, 0, 0, 1};
int r3d_stat_tris, r3d_stat_drawn;

static px16 *g_fb;
static float *g_zb;
static R3DCam g_cam;
static float g_f;                 /* pixels per unit at distance 1 */
static float g_kx, g_ky;          /* side planes of the view (set with the camera) */
static float g_fog_start = 1e9f, g_fog_end = 2e9f;
static int g_fog_r, g_fog_g, g_fog_b;
/* model -> camera: camera = T + x*M[0..2] + y*M[3..5] + z*M[6..8] */
typedef struct { float M[9], T[3]; } Xf;
static Xf g_xf;
typedef struct Lane Lane;   /* a core recording its own triangles (see "recording" below) */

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

/* extra flags the renderer adds to a triangle for itself */
enum { F_PERSP = 0x10000, F_FLAT = 0x20000, F_FOG = 0x40000 };

/* Triangles wait in a batch. When a batch is full (or a flush is asked for) the other cores start
   drawing it, while this core goes on working out the next batch in the second buffer. */
#define MAX_CMDS 2048
#define GUARD 1.6f   /* how far past the screen edge corners may go before the side planes clip */
typedef void (*RasterFn)(const Cmd *, int, int);
#define BANDS 16
typedef struct {
    Cmd *cmds;
    RasterFn *fn;              /* the pixel loop each triangle uses */
    uint16_t *bin;             /* triangle numbers, band by band, in drawing order */
    int bin_cap;
    int bin_start[BANDS + 1];
} Batch;
static Batch g_batch[2];
static int g_cur;              /* the batch being filled */
static int g_busy;             /* 1 while the other batch is still being drawn */
static Cmd *g_cmds;            /* = g_batch[g_cur].cmds */
static int g_ncmd;
static void r3d_wait(void);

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

int r3d_canvas_scale = 1;
static const uint16_t *epx_glyph(unsigned char ch);

R3DTex *tex_new_canvas(int wbits, int hbits)
{
    int sb = r3d_canvas_scale >= 4 ? 2 : r3d_canvas_scale >= 2 ? 1 : 0;
    if (sb) for (int ch = 0; ch < 256; ch++) epx_glyph((unsigned char)ch);
    R3DTex *t = tex_new(wbits + sb, hbits + sb);
    if (t) t->cs = 1 << sb;
    return t;
}

void tex_free(R3DTex *t)
{
    if (!t) return;
#ifdef R3D_GPU
    r3dg_forget(t);
#endif
    free(t->pix);
    free(t);
}

void r3d_init(void)
{
    if (!g_fb) g_fb = calloc(R3D_W * R3D_H, sizeof(px16));
    if (!g_zb) g_zb = calloc(R3D_W * R3D_H, sizeof(float));
    for (int i = 0; i < 2; i++) {
        if (!g_batch[i].cmds) g_batch[i].cmds = malloc(sizeof(Cmd) * MAX_CMDS);
        if (!g_batch[i].fn) g_batch[i].fn = malloc(sizeof(RasterFn) * MAX_CMDS);
    }
    g_cmds = g_batch[g_cur].cmds;
}

void r3d_begin(px16 clear)
{
    r3d_init();
    r3d_wait();
    clear |= 0x8000;
#ifdef R3D_GPU
#ifdef R3D_GPU
    r3d_gpu = r3d_opt.gpu && r3dg_ready();   /* the setting can switch it each frame */
#endif
    if (r3d_gpu) {
        g_ncmd = 0;
        r3d_stat_tris = r3d_stat_drawn = 0;
        r3dg_begin(clear, r3d_opt.dither);
        return;
    }
#endif   /* every pixel solid, so the picture can be copied to the screen as it is */
    for (int i = 0; i < R3D_W * R3D_H; i++) g_fb[i] = clear;
    memset(g_zb, 0, sizeof(float) * R3D_W * R3D_H);
    g_ncmd = 0;
    r3d_stat_tris = r3d_stat_drawn = 0;
}

px16 *r3d_pixels(void) { return g_fb; }

void r3d_gpu_retry(void)
{
#ifdef R3D_GPU
    r3dg_retry();
#endif
}

const char *r3d_mode(void)
{
#ifdef R3D_GPU
    if (!r3d_gpu && r3dg_ready()) return "CPU (graphics chip off)";
    return r3dg_status();
#else
    return "CPU";
#endif
}

void r3d_set_camera(const R3DCam *cam)
{
    g_cam = *cam;
    if (g_cam.znear <= 0) g_cam.znear = 0.5f;
    g_f = (R3D_H * 0.5f) / tanf(g_cam.fov_y * 0.5f);
    g_kx = GUARD * (R3D_W * 0.5f) / g_f;
    g_ky = GUARD * (R3D_H * 0.5f) / g_f;
}

const R3DCam *r3d_camera(void) { return &g_cam; }

/* night vision: turn a colour into the goggles' green, brighter by r3d_opt.nvg */
static inline void nvg_rgb(float *r, float *g, float *b)
{
    float l = (*r * 0.3f + *g * 0.59f + *b * 0.11f) * r3d_opt.nvg;
    if (l > 255) l = 255;
    if (r3d_opt.nvg_grey) { *r = l * 0.94f; *g = l; *b = l * 0.96f; }
    else { *r = l * 0.32f; *g = l; *b = l * 0.38f; }
}

void r3d_set_fog(int r, int g, int b, float start, float end)
{
    if (r3d_opt.nvg > 0) {
        float fr = r, fg = g, fb = b;
        nvg_rgb(&fr, &fg, &fb);
        r = (int)fr; g = (int)fg; b = (int)fb;
    }
    g_fog_r = r; g_fog_g = g; g_fog_b = b;
    g_fog_start = start;
    g_fog_end = end > start + 1 ? end : start + 1;
}

static void make_xf(Xf *x, double px, double py, double pz, const float rot[9], float scale)
{
    float t[3] = {(float)(px - g_cam.x), (float)(py - g_cam.y), (float)(pz - g_cam.z)};
    x->T[0] = v3_dot(g_cam.right, t);
    x->T[1] = v3_dot(g_cam.up, t);
    x->T[2] = v3_dot(g_cam.fwd, t);
    for (int i = 0; i < 3; i++) {
        const float *a = rot + 3 * i;
        x->M[3 * i + 0] = v3_dot(g_cam.right, a) * scale;
        x->M[3 * i + 1] = v3_dot(g_cam.up, a) * scale;
        x->M[3 * i + 2] = v3_dot(g_cam.fwd, a) * scale;
    }
}

void r3d_set_model(double px, double py, double pz, const float rot[9], float scale)
{
    make_xf(&g_xf, px, py, pz, rot, scale);
}

void r3d_set_model_identity(double px, double py, double pz)
{
    static const float I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    r3d_set_model(px, py, pz, I, 1);
}

static inline void to_cam_x(const Xf *m, float x, float y, float z, float *o)
{
    o[0] = m->T[0] + x * m->M[0] + y * m->M[3] + z * m->M[6];
    o[1] = m->T[1] + x * m->M[1] + y * m->M[4] + z * m->M[7];
    o[2] = m->T[2] + x * m->M[2] + y * m->M[5] + z * m->M[8];
}
static inline void to_cam(float x, float y, float z, float *o) { to_cam_x(&g_xf, x, y, z, o); }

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

float r3d_depth_at(int x, int y)
{
    if (r3d_gpu || !g_zb || x < 0 || y < 0 || x >= R3D_W || y >= R3D_H) return -1;
    float iz = g_zb[y * R3D_W + x];
    return iz > 0 ? 1.0f / iz : 1e9f;
}

/* ---------- clipping and setup ---------- */
/* a corner in camera space: x y z, u v, r g b, fog */
typedef struct { float p[3]; float a[6]; int out; } CV;   /* out: which planes the corner is outside */


static inline float plane_d(const CV *v, int plane)
{
    switch (plane) {
    case 0: return v->p[2] - g_cam.znear;
    case 1: return v->p[0] + v->p[2] * g_kx;
    case 2: return -v->p[0] + v->p[2] * g_kx;
    case 3: return v->p[1] + v->p[2] * g_ky;
    default: return -v->p[1] + v->p[2] * g_ky;
    }
}

/* which of the 5 planes a corner is outside (worked out once per corner, not once per triangle) */
static inline int out_code(const CV *v)
{
    int code = 0;
    for (int pl = 0; pl < 5; pl++)
        if (plane_d(v, pl) < 0) code |= 1 << pl;
    return code;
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

#ifdef R3D_GPU
/* GPU mode: the same screen corners as below, written for the graphics chip instead of being drawn here */
static void gpu_corners(R3DGVert *o, const CV *const v[3], const float *sx, const float *sy, const float *iz,
                        float fu, float fv, float zk, int persp, int flags)
{
    uint8_t a = (flags & R3D_HALF) ? 128 : 255;
    /* filled in here first and copied over whole: the chip's memory is uncached, where
       one big copy is much quicker than many small writes */
    R3DGVert *out = o, tmp[3];
    o = tmp;
    for (int i = 0; i < 3; i++) {
        float w = persp ? v[i]->p[2] : 1.0f;
        o[i].x = (sx[i] * (2.0f / R3D_W) - 1.0f) * w;
        o[i].y = (1.0f - sy[i] * (2.0f / R3D_H)) * w;
        o[i].z = iz[i] * zk * w;
        o[i].w = w;
        o[i].u = v[i]->a[0] - fu;
        o[i].v = v[i]->a[1] - fv;
        for (int k = 0; k < 3; k++) {
            float c = v[i]->a[2 + k] + 0.5f;
            (&o[i].r)[k] = (uint8_t)(c <= 0 ? 0 : c >= 255 ? 255 : c);
        }
        o[i].a = a;
        float f = v[i]->a[5] + 0.5f;
        o[i].fr = (uint8_t)g_fog_r; o[i].fg = (uint8_t)g_fog_g; o[i].fb = (uint8_t)g_fog_b;
        o[i].ff = (uint8_t)(f <= 0 ? 0 : f >= 255 ? 255 : f);
    }
    memcpy(out, tmp, sizeof tmp);
}

static R3DGVert *lane_tri(Lane *ln, const R3DTex *tex, int state);
static inline R3DGVert *out_tri(Lane *ln, const R3DTex *tex, int state)
{
    return ln ? lane_tri(ln, tex, state) : r3dg_tri(tex, state);
}
static inline void count_drawn(Lane *ln);

static void gpu_tri(Lane *ln, const CV *v0, const CV *v1, const CV *v2, const R3DTex *tex, int flags)
{
    const CV *const v[3] = {v0, v1, v2};
    int textured = tex && (flags & R3D_TEX);
    int persp = (!r3d_opt.affine || (flags & R3D_DECAL)) && textured;
    float sx[3], sy[3], iz[3];
    for (int i = 0; i < 3; i++) {
        iz[i] = 1.0f / v[i]->p[2];
        sx[i] = R3D_W * 0.5f + v[i]->p[0] * g_f * iz[i];
        sy[i] = R3D_H * 0.5f - v[i]->p[1] * g_f * iz[i];
        if (r3d_opt.snap) { sx[i] = floorf(sx[i] + 0.5f); sy[i] = floorf(sy[i] + 0.5f); }
    }
    float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (fabsf(area) < 1e-4f) return;
    /* skip triangles that cover no pixel row, as the CPU renderer does */
    float y0 = fminf(sy[0], fminf(sy[1], sy[2])), y1 = fmaxf(sy[0], fmaxf(sy[1], sy[2]));
    float rf = r3d_opt.fine > 1 ? (float)r3d_opt.fine : 1.0f;
    int ymin = (int)ceilf(y0 * rf - 0.5f), ymax = (int)ceilf(y1 * rf - 0.5f);
    if (ymin < 0) ymin = 0;
    if (ymax > (int)(R3D_H * rf)) ymax = (int)(R3D_H * rf);
    if (ymin >= ymax) return;
    float fu = 0, fv = 0;
    if (textured) {
        fu = floorf(fminf(v0->a[0], fminf(v1->a[0], v2->a[0])));
        fv = floorf(fminf(v0->a[1], fminf(v1->a[1], v2->a[1])));
    }
    int zt = !(flags & (R3D_NO_ZTEST | R3D_SKY)), zw = !(flags & (R3D_NO_ZWRITE | R3D_SKY));
    int state = ((flags & R3D_HALF) ? 1 : (flags & R3D_ADD) ? 2 : 0) | (zt ? G_ZTEST : 0) | (zw ? G_ZWRITE : 0);
    /* depth is 1/distance scaled into 0..1 (near = big), the same value the CPU renderer compares */
    float zk = g_cam.znear * 0.95f;
    const R3DTex *t = textured ? tex : NULL;
    count_drawn(ln);
    if (flags & R3D_DECAL) {
        /* a ground marking wins against the ground just under it (2.5% nearer for the test), but
           stores its true depth, like the CPU renderer: drawn once for colour, once for depth */
        R3DGVert *o = out_tri(ln, t, state & ~G_ZWRITE);
        if (o) gpu_corners(o, v, sx, sy, iz, fu, fv, zk * 1.025f, persp, flags);
        if (zw && o) {
            R3DGVert *d = out_tri(ln, t, state | G_DEPTH_ONLY);
            if (d) gpu_corners(d, v, sx, sy, iz, fu, fv, zk, persp, flags);
        }
        return;
    }
    R3DGVert *o = out_tri(ln, t, state);
    if (o) gpu_corners(o, v, sx, sy, iz, fu, fv, zk, persp, flags);
}
#endif

static void setup_tri(Lane *ln, const CV *v0, const CV *v1, const CV *v2, const R3DTex *tex, int flags)
{
#ifdef R3D_GPU
    if (r3d_gpu) { gpu_tri(ln, v0, v1, v2, tex, flags); return; }
#endif
    (void)ln;
    if (g_ncmd >= MAX_CMDS) r3d_flush();   /* the batch is full: send it off and start the next */
    if (!g_cmds || g_ncmd >= MAX_CMDS) return;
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
    /* note two things that let the pixel loop skip work: the same colour at all 3 corners,
       and no fog at any corner (then both stay exactly the same over the whole triangle) */
    int flat = at[0][A_R] == at[1][A_R] && at[0][A_R] == at[2][A_R] && at[0][A_G] == at[1][A_G] &&
               at[0][A_G] == at[2][A_G] && at[0][A_B] == at[1][A_B] && at[0][A_B] == at[2][A_B];
    int fog = at[0][A_F] != 0 || at[1][A_F] != 0 || at[2][A_F] != 0;
    int textured = tex && (flags & R3D_TEX);
    for (int k = 0; k < NA; k++) {
        c->a0[k] = at[0][k];
        /* only work out how a value changes across the triangle if the pixel loop will use it */
        int used = k == A_IZ || ((k == A_U || k == A_V) && textured) ||
                   ((k == A_R || k == A_G || k == A_B) && !flat) || (k == A_F && fog);
        if (!used) { c->dx[k] = c->dy[k] = 0; continue; }
        float d1 = at[1][k] - at[0][k], d2 = at[2][k] - at[0][k];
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
    c->flags = flags | (persp ? F_PERSP : 0) | (flat ? F_FLAT : 0) | (fog ? F_FOG : 0);
}

static inline void count_tri(Lane *ln);
static void add_tri(Lane *ln, const CV *a, const CV *b, const CV *c, const R3DTex *tex, int flags)
{
    count_tri(ln);
    /* skip the back side */
    if (!(flags & R3D_TWO_SIDED)) {
        float e1[3] = {b->p[0] - a->p[0], b->p[1] - a->p[1], b->p[2] - a->p[2]};
        float e2[3] = {c->p[0] - a->p[0], c->p[1] - a->p[1], c->p[2] - a->p[2]};
        float n[3];
        v3_cross(n, e1, e2);
        if (v3_dot(n, a->p) >= 0) return;
    }
    /* which planes is each corner outside? */
    int out_all = a->out & b->out & c->out, out_any = a->out | b->out | c->out;
    if (out_all) return;                    /* wholly outside one plane */
    if (!out_any) { setup_tri(ln, a, b, c, tex, flags); return; }
    CV buf1[12], buf2[12];
    buf1[0] = *a; buf1[1] = *b; buf1[2] = *c;
    int n = 3;
    CV *in = buf1, *out = buf2;
    for (int pl = 0; pl < 5 && n >= 3; pl++) {
        if (!(out_any & (1 << pl))) continue;
        n = clip_poly(in, n, out, pl);
        CV *t = in; in = out; out = t;
    }
    for (int i = 1; i + 1 < n; i++) setup_tri(ln, &in[0], &in[i], &in[i + 1], tex, flags);
}

#ifdef WARTHOG_PC
#define MAX_DRAW_VERTS 65536
#else
#define MAX_DRAW_VERTS 8192
#endif
static CV g_cv[MAX_DRAW_VERTS];

static inline void make_cv_x(const Xf *m, const R3DVert *v, CV *o, int flags)
{
    to_cam_x(m, v->x, v->y, v->z, o->p);
    o->a[0] = v->u; o->a[1] = v->v;
    o->a[2] = v->r; o->a[3] = v->g; o->a[4] = v->b;
    if (r3d_opt.nvg > 0) nvg_rgb(&o->a[2], &o->a[3], &o->a[4]);
    if (flags & (R3D_NO_FOG | R3D_SKY)) o->a[5] = 0;
    else {
        float d = sqrtf(o->p[0] * o->p[0] + o->p[1] * o->p[1] + o->p[2] * o->p[2]);
        float f = (d - g_fog_start) / (g_fog_end - g_fog_start);
        o->a[5] = f <= 0 ? 0 : f >= 1 ? 255 : f * 255;
    }
    o->out = out_code(o);
}
static inline void make_cv(const R3DVert *v, CV *o, int flags) { make_cv_x(&g_xf, v, o, flags); }

void r3d_draw(const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags)
{
    if (nv > MAX_DRAW_VERTS) nv = MAX_DRAW_VERTS;
    for (int i = 0; i < nv; i++) make_cv(&v[i], &g_cv[i], flags);
    for (int t = 0; t < ntri; t++) {
        int a = idx[3 * t], b = idx[3 * t + 1], c = idx[3 * t + 2];
        if (a >= nv || b >= nv || c >= nv) continue;
        add_tri(NULL, &g_cv[a], &g_cv[b], &g_cv[c], tex, flags);
    }
}

void r3d_tri(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DTex *tex, int flags)
{
    CV ca, cb, cc;
    make_cv(a, &ca, flags); make_cv(b, &cb, flags); make_cv(c, &cc, flags);
    add_tri(NULL, &ca, &cb, &cc, tex, flags);
}

void r3d_quad(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags)
{
    CV ca, cb, cc, cd;
    make_cv(a, &ca, flags); make_cv(b, &cb, flags); make_cv(c, &cc, flags); make_cv(d, &cd, flags);
    add_tri(NULL, &ca, &cb, &cc, tex, flags);
    add_tri(NULL, &ca, &cc, &cd, tex, flags);
}

/* ---------- recording: several cores work out triangles at once (graphics chip only) ----------
 * In GPU mode the slow part of a frame is the CPU turning corners into screen triangles. Pieces of the
 * scene that do not depend on each other (the ground's chunks) are worked out on all cores at once:
 * each core "records" its triangles into its own lane of a shared pool, and afterwards this core sends
 * the recordings to the chip in the same order as before, so the picture is exactly the same. */
#ifdef R3D_GPU
#define NLANES 4                         /* at least as many as cores */
#define REC_BLOCK (3 * 683)              /* corners a lane takes from the pool at a time */
#define REC_VERTS (98304 + NLANES * REC_BLOCK)
#define REC_SEGS 8192
#define REC_CV 1024
typedef struct { const R3DTex *tex; int state, first, count; } RecSeg;
struct Lane {
    int busy;
    int nseg, seg0;                      /* segments so far; where the current recording's start */
    int blk, left;                       /* the lane's block in the pool, and corners left in it */
    int tris, drawn;                     /* counted for the current recording */
    RecSeg seg[REC_SEGS];
    CV cv[REC_CV];
};
static Lane *g_lanes;
static R3DGVert *g_pool;
static int g_pool_used;

static inline void count_tri(Lane *ln) { if (ln) ln->tris++; else r3d_stat_tris++; }
static inline void count_drawn(Lane *ln) { if (ln) ln->drawn++; else r3d_stat_drawn++; }

static R3DGVert *lane_tri(Lane *ln, const R3DTex *tex, int state)
{
    if (ln->left < 3) {
        int b = __atomic_fetch_add(&g_pool_used, REC_BLOCK, __ATOMIC_RELAXED);
        if (b + REC_BLOCK > REC_VERTS) { ln->left = 0; return NULL; }   /* full: dropped, like the chip's own limit */
        ln->blk = b;
        ln->left = REC_BLOCK;
    }
    int at = ln->blk + REC_BLOCK - ln->left;
    RecSeg *sg = ln->nseg > ln->seg0 ? &ln->seg[ln->nseg - 1] : NULL;
    if (!sg || sg->tex != tex || sg->state != state || sg->first + sg->count != at) {
        if (ln->nseg >= REC_SEGS) return NULL;
        sg = &ln->seg[ln->nseg++];
        sg->tex = tex; sg->state = state; sg->first = at; sg->count = 0;
    }
    sg->count += 3;
    ln->left -= 3;
    return &g_pool[at];
}

int r3d_rec_ok(void)
{
    return r3d_gpu && g_lanes && g_pool;
}

int r3d_uses_gpu(void) { return r3d_gpu; }

void r3d_rec_reset(void)
{
    if (!r3d_gpu) return;
    if (!g_lanes) g_lanes = calloc(NLANES, sizeof(Lane));
    if (!g_pool) g_pool = malloc(sizeof(R3DGVert) * REC_VERTS);
    if (!g_lanes || !g_pool) return;
    g_pool_used = 0;
    for (int i = 0; i < NLANES; i++) { g_lanes[i].nseg = 0; g_lanes[i].left = 0; }
}

void r3d_rec_begin(R3DRec *r)
{
    for (;;) {
        for (int i = 0; i < NLANES; i++) {
            int free_ = 0;
            if (__atomic_compare_exchange_n(&g_lanes[i].busy, &free_, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                Lane *ln = &g_lanes[i];
                r->lane = i;
                r->seg0 = ln->seg0 = ln->nseg;
                r->nseg = r->tris = r->drawn = 0;
                ln->tris = ln->drawn = 0;
                return;
            }
        }
    }
}

void r3d_rec_model(R3DRec *r, double px, double py, double pz, const float rot[9], float scale)
{
    make_xf((Xf *)r->xf, px, py, pz, rot, scale);
}

void r3d_rec_model_identity(R3DRec *r, double px, double py, double pz)
{
    static const float I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    make_xf((Xf *)r->xf, px, py, pz, I, 1);
}

void r3d_rec_draw(R3DRec *r, const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags)
{
    Lane *ln = &g_lanes[r->lane];
    const Xf *m = (const Xf *)r->xf;
    if (nv > REC_CV) nv = REC_CV;
    for (int i = 0; i < nv; i++) make_cv_x(m, &v[i], &ln->cv[i], flags);
    for (int t = 0; t < ntri; t++) {
        int a = idx[3 * t], b = idx[3 * t + 1], c = idx[3 * t + 2];
        if (a >= nv || b >= nv || c >= nv) continue;
        add_tri(ln, &ln->cv[a], &ln->cv[b], &ln->cv[c], tex, flags);
    }
}

void r3d_rec_quad(R3DRec *r, const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags)
{
    Lane *ln = &g_lanes[r->lane];
    const Xf *m = (const Xf *)r->xf;
    CV ca, cb, cc, cd;
    make_cv_x(m, a, &ca, flags); make_cv_x(m, b, &cb, flags); make_cv_x(m, c, &cc, flags); make_cv_x(m, d, &cd, flags);
    add_tri(ln, &ca, &cb, &cc, tex, flags);
    add_tri(ln, &ca, &cc, &cd, tex, flags);
}

void r3d_rec_end(R3DRec *r)
{
    Lane *ln = &g_lanes[r->lane];
    r->nseg = ln->nseg - r->seg0;
    r->tris = ln->tris;
    r->drawn = ln->drawn;
    __atomic_store_n(&ln->busy, 0, __ATOMIC_RELEASE);
}

void r3d_rec_send(const R3DRec *r)
{
    const Lane *ln = &g_lanes[r->lane];
    for (int i = 0; i < r->nseg; i++) {
        const RecSeg *sg = &ln->seg[r->seg0 + i];
        const R3DGVert *src = &g_pool[sg->first];
        if (sg->state & G_DEPTH_ONLY) {
            /* the held-back halves of ground markings keep their own rules (see r3dg_tri) */
            for (int k = 0; k + 2 < sg->count; k += 3) {
                R3DGVert *d = r3dg_tri(sg->tex, sg->state);
                if (d) memcpy(d, src + k, 3 * sizeof(R3DGVert));
            }
            continue;
        }
        R3DGVert *d = r3dg_tris(sg->tex, sg->state, sg->count);
        if (d) memcpy(d, src, (size_t)sg->count * sizeof(R3DGVert));
    }
    r3d_stat_tris += r->tris;
    r3d_stat_drawn += r->drawn;
}
#else
static inline void count_tri(Lane *ln) { (void)ln; r3d_stat_tris++; }
int r3d_rec_ok(void) { return 0; }
int r3d_uses_gpu(void) { return 0; }
void r3d_rec_reset(void) {}
void r3d_rec_begin(R3DRec *r) { (void)r; }
void r3d_rec_model(R3DRec *r, double px, double py, double pz, const float rot[9], float scale) { (void)r; (void)px; (void)py; (void)pz; (void)rot; (void)scale; }
void r3d_rec_model_identity(R3DRec *r, double px, double py, double pz) { (void)r; (void)px; (void)py; (void)pz; }
void r3d_rec_draw(R3DRec *r, const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags) { (void)r; (void)v; (void)nv; (void)idx; (void)ntri; (void)tex; (void)flags; }
void r3d_rec_quad(R3DRec *r, const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags) { (void)r; (void)a; (void)b; (void)c; (void)d; (void)tex; (void)flags; }
void r3d_rec_end(R3DRec *r) { (void)r; }
void r3d_rec_send(const R3DRec *r) { (void)r; }
#endif

/* ---------- drawing pixels ---------- */
static const int DITHER[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* colour (0..255, a little past either end is fine) -> its 5 bits, already moved into place.
   Looking it up is faster than clamping and shifting three times per pixel. */
#define PK_OFS 16
#define PK_N 1024
static uint16_t g_pk_r[PK_N], g_pk_g[PK_N], g_pk_b[PK_N];
static void pack_init(void)
{
    if (g_pk_r[PK_N - 1]) return;
    for (int i = 0; i < PK_N; i++) {
        unsigned v = (unsigned)clamp255(i - PK_OFS) >> 3;
        g_pk_r[i] = (uint16_t)v; g_pk_g[i] = (uint16_t)(v << 5); g_pk_b[i] = (uint16_t)((v << 10) | 0x8000);
    }
}
static inline px16 pack(int r, int g, int b)
{
    return (px16)(g_pk_r[r + PK_OFS] | g_pk_g[g + PK_OFS] | g_pk_b[b + PK_OFS]);
}

/* Draws rows y0..y1-1 of one triangle. The upper-case arguments say which features the triangle
   uses. The common mixes are called with fixed values, so the compiler makes a separate, lean
   copy of this loop for each one; anything unusual goes through one general copy. The pixels come
   out exactly the same either way.
   TEX: 0 plain, 1 wobbly texture, 2 perspective-correct texture. GOUR: colour changes across the
   triangle. FOG: some fog. DITH: dithering. ZT/ZW: depth test/write. BLEND: 0 solid, 1 half, 2 add.
   DEC: painted on the ground (wins against the ground just under it). */
static inline __attribute__((always_inline))
void raster_k(const Cmd *c, int y0, int y1, const int TEX, const int GOUR, const int FOG, const int DITH,
              const int ZT, const int ZW, const int BLEND, const int DEC)
{
    const R3DTex *tex = c->tex;
    const float zmul = DEC ? 1.025f : 1.0f;
    const int fr = g_fog_r, fg = g_fog_g, fb = g_fog_b;
    const float *X = c->x, *Y = c->y;
    int wm = TEX ? tex->w - 1 : 0, hm = TEX ? tex->h - 1 : 0, wb = TEX ? tex->wbits : 0;
    const px16 *tp = TEX ? tex->pix : NULL;
    float dy02 = Y[2] - Y[0], dy01 = Y[1] - Y[0], dy12 = Y[2] - Y[1];
    float s02 = dy02 > 0 ? (X[2] - X[0]) / dy02 : 0;
    float s01 = dy01 > 0 ? (X[1] - X[0]) / dy01 : 0;
    float s12 = dy12 > 0 ? (X[2] - X[1]) / dy12 : 0;
    /* is the middle corner on the left or right of the long edge? */
    float xm = X[0] + s02 * dy01;
    int mid_left = X[1] < xm;
    if (y0 < c->ymin) y0 = c->ymin;
    if (y1 > c->ymax) y1 = c->ymax;
    /* a single colour: worked out once for the whole triangle */
    const int r0 = (int)(c->a0[A_R] * 256), g0 = (int)(c->a0[A_G] * 256), b0 = (int)(c->a0[A_B] * 256);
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
        float uf = 0, vf = 0, duf = 0, dvf = 0;
        int r, g, b, f = 0, dr = 0, dg = 0, db = 0, df = 0;
        if (GOUR) {
            r = (int)((c->a0[A_R] + c->dx[A_R] * ox + c->dy[A_R] * oy) * 256);
            g = (int)((c->a0[A_G] + c->dx[A_G] * ox + c->dy[A_G] * oy) * 256);
            b = (int)((c->a0[A_B] + c->dx[A_B] * ox + c->dy[A_B] * oy) * 256);
            dr = (int)(c->dx[A_R] * 256); dg = (int)(c->dx[A_G] * 256); db = (int)(c->dx[A_B] * 256);
        } else { r = r0; g = g0; b = b0; }
        if (FOG) {
            f = (int)((c->a0[A_F] + c->dx[A_F] * ox + c->dy[A_F] * oy) * 256);
            df = (int)(c->dx[A_F] * 256);
        }
        uint32_t u = 0, v = 0, du = 0, dv = 0;
        int seg_left = 0;
        if (TEX) {
            uf = c->a0[A_U] + c->dx[A_U] * ox + c->dy[A_U] * oy;
            vf = c->a0[A_V] + c->dx[A_V] * ox + c->dy[A_V] * oy;
            duf = c->dx[A_U]; dvf = c->dx[A_V];
        }
        if (TEX == 1) {
            u = (uint32_t)(int64_t)(uf * 65536.0f); v = (uint32_t)(int64_t)(vf * 65536.0f);
            du = (uint32_t)(int32_t)(duf * 65536.0f); dv = (uint32_t)(int32_t)(dvf * 65536.0f);
        }
        px16 *row = g_fb + y * R3D_W;
        float *zrow = g_zb + y * R3D_W;
        const int *drow = DITHER[y & 3];
        /* one plain colour, no fog, solid: the four dithered versions of it, ready to store */
        px16 pal[4] = {0, 0, 0, 0};
        const int SOLID_FILL = !TEX && !GOUR && !FOG && !BLEND;
        if (SOLID_FILL)
            for (int k = 0; k < 4; k++) {
                int d = DITH ? drow[k] : 0;
                pal[k] = pack((r >> 8) + d, (g >> 8) + d, (b >> 8) + d);
            }
        for (int x = ix0; x < ix1; x++) {
            if (TEX == 2 && seg_left == 0) {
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
            if (TEX == 2) seg_left--;
            if (ZT && iz * zmul <= zrow[x]) goto next;
            if (SOLID_FILL) {
                row[x] = pal[x & 3];
            } else {
                int cr, cg, cb;
                if (TEX) {
                    px16 t = tp[(((v >> 16) & hm) << wb) | ((u >> 16) & wm)];
                    if (!(t & 0x8000)) goto next;
                    cr = ((t & 31) << 3) * (r >> 8) >> 7;
                    cg = (((t >> 5) & 31) << 3) * (g >> 8) >> 7;
                    cb = (((t >> 10) & 31) << 3) * (b >> 8) >> 7;
                } else {
                    cr = r >> 8; cg = g >> 8; cb = b >> 8;
                }
                if (FOG && f > 0) {
                    int ff = f >> 8;
                    cr += (fr - cr) * ff >> 8;
                    cg += (fg - cg) * ff >> 8;
                    cb += (fb - cb) * ff >> 8;
                }
                int d = DITH ? drow[x & 3] : 0;
                if (!BLEND) {
                    row[x] = pack(cr + d, cg + d, cb + d);
                } else {
                    cr = clamp255(cr + d); cg = clamp255(cg + d); cb = clamp255(cb + d);
                    px16 o = row[x];
                    int orr = (o & 31) << 3, og = ((o >> 5) & 31) << 3, ob = ((o >> 10) & 31) << 3;
                    if (BLEND == 1) { cr = (cr + orr) >> 1; cg = (cg + og) >> 1; cb = (cb + ob) >> 1; }
                    else { cr = clamp255(cr + orr); cg = clamp255(cg + og); cb = clamp255(cb + ob); }
                    row[x] = (px16)((cr >> 3) | ((cg >> 3) << 5) | ((cb >> 3) << 10) | 0x8000);
                }
            }
            if (ZW) zrow[x] = iz;
        next:
            iz += diz;
            if (TEX) { u += du; v += dv; }
            if (GOUR) { r += dr; g += dg; b += db; }
            if (FOG) f += df;
        }
    }
}

/* the general copy: every feature is checked while drawing */
static __attribute__((noinline)) void raster_any(const Cmd *c, int y0, int y1)
{
    const int fl = c->flags;
    raster_k(c, y0, y1, c->tex ? ((fl & F_PERSP) ? 2 : 1) : 0, !(fl & F_FLAT), (fl & F_FOG) != 0, r3d_opt.dither,
             !(fl & (R3D_NO_ZTEST | R3D_SKY)), !(fl & (R3D_NO_ZWRITE | R3D_SKY)),
             (fl & R3D_HALF) ? 1 : (fl & R3D_ADD) ? 2 : 0, (fl & R3D_DECAL) != 0);
}

/* lean copies for the usual triangles: solid, depth tested and written */
#define K_SOLID(T, G, F, D) static __attribute__((noinline)) void raster_s##T##G##F##D(const Cmd *c, int y0, int y1) \
    { raster_k(c, y0, y1, T, G, F, D, 1, 1, 0, 0); }
#define K_SOLID_D(T, G, F) K_SOLID(T, G, F, 0) K_SOLID(T, G, F, 1)
#define K_SOLID_FD(T, G) K_SOLID_D(T, G, 0) K_SOLID_D(T, G, 1)
K_SOLID_FD(0, 0) K_SOLID_FD(0, 1) K_SOLID_FD(1, 0) K_SOLID_FD(1, 1) K_SOLID_FD(2, 0) K_SOLID_FD(2, 1)
/* ground markings (perspective-correct, decal) */
#define K_DECAL(G, F, D) static __attribute__((noinline)) void raster_d##G##F##D(const Cmd *c, int y0, int y1) \
    { raster_k(c, y0, y1, 2, G, F, D, 1, 1, 0, 1); }
K_DECAL(0, 0, 0) K_DECAL(0, 0, 1) K_DECAL(0, 1, 0) K_DECAL(0, 1, 1)
K_DECAL(1, 0, 0) K_DECAL(1, 0, 1) K_DECAL(1, 1, 0) K_DECAL(1, 1, 1)
/* the sky: plain shaded colour, no depth, no fog */
static __attribute__((noinline)) void raster_sky0(const Cmd *c, int y0, int y1) { raster_k(c, y0, y1, 0, 1, 0, 0, 0, 0, 0, 0); }
static __attribute__((noinline)) void raster_sky1(const Cmd *c, int y0, int y1) { raster_k(c, y0, y1, 0, 1, 0, 1, 0, 0, 0, 0); }
static __attribute__((noinline)) void raster_skyf0(const Cmd *c, int y0, int y1) { raster_k(c, y0, y1, 0, 0, 0, 0, 0, 0, 0, 0); }
static __attribute__((noinline)) void raster_skyf1(const Cmd *c, int y0, int y1) { raster_k(c, y0, y1, 0, 0, 0, 1, 0, 0, 0, 0); }

#define KS(T, G) {{raster_s##T##G##00, raster_s##T##G##01}, {raster_s##T##G##10, raster_s##T##G##11}}
static const RasterFn K_SOLIDS[3][2][2][2] = {{KS(0, 0), KS(0, 1)}, {KS(1, 0), KS(1, 1)}, {KS(2, 0), KS(2, 1)}};
static const RasterFn K_DECALS[2][2][2] = {{{raster_d000, raster_d001}, {raster_d010, raster_d011}},
                                           {{raster_d100, raster_d101}, {raster_d110, raster_d111}}};

/* picks the copy of the pixel loop that fits this triangle */
static RasterFn pick_raster(const Cmd *c)
{
    const int fl = c->flags;
    const int dith = r3d_opt.dither != 0;
    const int gour = !(fl & F_FLAT), fog = (fl & F_FOG) != 0;
    const int tex = c->tex ? ((fl & F_PERSP) ? 2 : 1) : 0;
    if (fl & (R3D_HALF | R3D_ADD)) return raster_any;
    if (fl & R3D_SKY) {
        if (tex || fog || (fl & R3D_DECAL)) return raster_any;
        return gour ? (dith ? raster_sky1 : raster_sky0) : (dith ? raster_skyf1 : raster_skyf0);
    }
    if (fl & (R3D_NO_ZTEST | R3D_NO_ZWRITE)) return raster_any;
    if (fl & R3D_DECAL) return tex == 2 ? K_DECALS[gour][fog][dith] : raster_any;
    return K_SOLIDS[tex][gour][fog][dith];
}

static void draw_band(int band, void *user)
{
    const Batch *bt = (const Batch *)user;
    int y0 = band * R3D_H / BANDS, y1 = (band + 1) * R3D_H / BANDS;
    for (int k = bt->bin_start[band]; k < bt->bin_start[band + 1]; k++) {
        int i = bt->bin[k];
        bt->fn[i](&bt->cmds[i], y0, y1);
    }
}

static int band_of_row(int y) { return y * BANDS / R3D_H; }

/* wait until the batch that is being drawn is finished */
static void r3d_wait(void)
{
    if (!g_busy) return;
    plat_parallel_wait();
    g_busy = 0;
}

void r3d_sync(void) { r3d_wait(); }

void r3d_flush(void)
{
    if (g_ncmd == 0 || r3d_gpu) return;
    r3d_stat_drawn += g_ncmd;
    pack_init();
    Batch *bt = &g_batch[g_cur];
    /* count how many triangles touch each band, then list them */
    int count[BANDS] = {0};
    int total = 0;
    for (int i = 0; i < g_ncmd; i++) {
        const Cmd *c = &bt->cmds[i];
        bt->fn[i] = pick_raster(c);
        int b0 = band_of_row(c->ymin), b1 = band_of_row(c->ymax - 1);
        for (int b = b0; b <= b1; b++) count[b]++;
        total += b1 - b0 + 1;
    }
    if (total > bt->bin_cap) {
        uint16_t *nb = realloc(bt->bin, sizeof(uint16_t) * total);
        if (!nb) { g_ncmd = 0; return; }
        bt->bin = nb; bt->bin_cap = total;
    }
    int fill[BANDS];
    bt->bin_start[0] = 0;
    for (int b = 0; b < BANDS; b++) { bt->bin_start[b + 1] = bt->bin_start[b] + count[b]; fill[b] = bt->bin_start[b]; }
    for (int i = 0; i < g_ncmd; i++) {
        const Cmd *c = &bt->cmds[i];
        int b0 = band_of_row(c->ymin), b1 = band_of_row(c->ymax - 1);
        for (int b = b0; b <= b1; b++) bt->bin[fill[b]++] = (uint16_t)i;
    }
    /* the batch before this one must be finished first, so things are still drawn in order */
    r3d_wait();
    plat_parallel_start(BANDS, draw_band, bt);
    g_busy = 1;
    g_cur ^= 1;
    g_cmds = g_batch[g_cur].cmds;
    g_ncmd = 0;
}

void r3d_clear_depth(void)
{
#ifdef R3D_GPU
    if (r3d_gpu) { r3dg_clear_depth(); return; }
#endif
    r3d_flush();
    r3d_wait();
    memset(g_zb, 0, sizeof(float) * R3D_W * R3D_H);
}

px16 *r3d_finish(void)
{
#ifdef R3D_GPU
    if (r3d_gpu) { r3dg_finish(); return g_fb; }
#endif
    r3d_flush();
    r3d_wait();
    return g_fb;
}

/* ---------- 2D drawing into textures ---------- */
void cv_clear(R3DTex *t, px16 c)
{
    t->rev++;
    for (int i = 0; i < t->w * t->h; i++) t->pix[i] = c;
}

void cv_rect(R3DTex *t, int x, int y, int w, int h, px16 c)
{
    int k = cv_scale(t);
    x *= k; y *= k; w *= k; h *= k;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > t->w ? t->w : x + w, y1 = y + h > t->h ? t->h : y + h;
    t->rev++;
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++) t->pix[j * t->w + i] = c;
}

void cv_tri(R3DTex *t, float x0, float y0, float x1, float y1, float x2, float y2, px16 c)
{
    if (t->cs > 1) {
        float k = (float)t->cs;
        x0 *= k; y0 *= k; x1 *= k; y1 *= k; x2 *= k; y2 *= k;
    }
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-6f) return;
    int ix0 = (int)floorf(fminf(x0, fminf(x1, x2))), ix1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int iy0 = (int)floorf(fminf(y0, fminf(y1, y2))), iy1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > t->w) ix1 = t->w;
    if (iy1 > t->h) iy1 = t->h;
    float s = area > 0 ? 1.0f : -1.0f;
    t->rev++;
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

/* the pixels a ring covers on one row are one run (or two, either side of the hole), so each row
   works out where its runs start and end and fills them, instead of testing every pixel of the
   square around the ring. The ends are checked with the same sum as before, so the same pixels are set. */
static inline int ring_in(int x, float cx, float dy2, float lim)
{
    float dx = x + 0.5f - cx;
    return dx * dx + dy2 <= lim;
}

/* the first and one-past-last x in [x0, x1) with dx*dx + dy2 <= lim (they form one run) */
static int ring_span(float cx, float dy2, float lim, int x0, int x1, int *a, int *b)
{
    float k = lim - dy2;
    if (k < 0) return 0;
    float h = sqrtf(k);
    int s = (int)floorf(cx - h - 0.5f), e = (int)ceilf(cx + h - 0.5f) + 1;
    if (s < x0) s = x0;
    if (e > x1) e = x1;
    while (s < e && !ring_in(s, cx, dy2, lim)) s++;
    while (s > x0 && ring_in(s - 1, cx, dy2, lim)) s--;
    while (e > s && !ring_in(e - 1, cx, dy2, lim)) e--;
    while (e < x1 && ring_in(e, cx, dy2, lim)) e++;
    if (s >= e) return 0;
    *a = s; *b = e;
    return 1;
}

void cv_ring(R3DTex *t, float cx, float cy, float r, float width, px16 c)
{
    if (t->cs > 1) {
        float k = (float)t->cs;
        cx = (cx + 0.5f) * k - 0.5f; cy = (cy + 0.5f) * k - 0.5f; r *= k; width *= k;
    }
    float ro = r * r, ri = (r - width) > 0 ? (r - width) * (r - width) : -1;
    int y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r), x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r);
    if (y0 < 0) y0 = 0;
    if (x0 < 0) x0 = 0;
    if (y1 > t->h) y1 = t->h;
    if (x1 > t->w) x1 = t->w;
    t->rev++;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        int a, b;
        if (!ring_span(cx, dy2, ro, x0, x1, &a, &b)) continue;
        px16 *row = t->pix + y * t->w;
        int ha, hb;   /* the hole: pixels with d <= ri are left alone */
        if (ri >= 0 && ring_span(cx, dy2, ri, a, b, &ha, &hb)) {
            for (int x = a; x < ha; x++) row[x] = c;
            for (int x = hb; x < b; x++) row[x] = c;
        } else {
            for (int x = a; x < b; x++) row[x] = c;
        }
    }
}

void cv_circle(R3DTex *t, float cx, float cy, float r, px16 c) { cv_ring(t, cx, cy, r, r + 1, c); }

int cv_text_w(int scale, const char *s) { return (int)strlen(s) * 6 * scale - scale; }

#ifdef WARTHOG_PC
/* smooth letters on the PC (font.c); 0 when they could not be drawn */
int font_canvas_text(R3DTex *t, float x, float y, float h, float boxw, int centre, px16 c, const char *s);
#endif

/* a letter at twice the size with its steps smoothed (the "EPX" way: where two neighbours that touch
 * corner to corner are both on, the corner between them is filled). Each row is 10 bits. Made once. */
static const uint16_t *epx_glyph(unsigned char ch)
{
    static uint16_t cache[256][14];
    static unsigned char made[256];
    uint16_t *o = cache[ch];
    if (made[ch]) return o;   /* (tex_new_canvas makes them all first, before the cores paint at once) */
    const unsigned char *g = font5x7_glyph(ch);
#define GP(cx, cy) ((cx) >= 0 && (cx) < 5 && (cy) >= 0 && (cy) < 7 && (g[cx] >> (cy) & 1))
    memset(o, 0, sizeof cache[0]);
    for (int y = 0; y < 7; y++)
        for (int x = 0; x < 5; x++) {
            int p = GP(x, y), a = GP(x, y - 1), b = GP(x + 1, y), c = GP(x - 1, y), d = GP(x, y + 1);
            int e1 = p, e2 = p, e3 = p, e4 = p;
            if (c == a && c != d && a != b) e1 = a;
            if (a == b && a != c && b != d) e2 = b;
            if (d == c && d != b && c != a) e3 = c;
            if (b == d && b != a && d != c) e4 = d;
            if (e1) o[y * 2] |= (uint16_t)(1u << (x * 2));
            if (e2) o[y * 2] |= (uint16_t)(1u << (x * 2 + 1));
            if (e3) o[y * 2 + 1] |= (uint16_t)(1u << (x * 2));
            if (e4) o[y * 2 + 1] |= (uint16_t)(1u << (x * 2 + 1));
        }
#undef GP
    made[ch] = 1;
    return o;
}

void cv_text(R3DTex *t, int x, int y, int scale, px16 c, const char *s)
{
#ifdef WARTHOG_PC
    if (t->cs > 1) {
        float k = (float)t->cs;
        if (font_canvas_text(t, x * k, y * k, 7.0f * scale * k, cv_text_w(scale, s) * k, 0, c, s)) return;
    }
#endif
    int k = cv_scale(t);
    if (k > 1 && !(k & 1)) {   /* the letters with their corners rounded (see epx_glyph), in the real pixels */
        int cs = t->cs, cell = scale * k / 2;
        t->cs = 1;
        for (; *s; s++, x += 6 * scale) {
            const uint16_t *g = epx_glyph((unsigned char)*s);
            for (int row = 0; row < 14; row++)
                for (int col = 0; col < 10; col++)
                    if (g[row] >> col & 1) cv_rect(t, x * k + col * cell, y * k + row * cell, cell, cell, c);
        }
        t->cs = cs;
        return;
    }
    if (k > 1) {   /* the square letters, drawn straight into the real pixels */
        int cs = t->cs;
        t->cs = 1;
        for (; *s; s++, x += 6 * scale) {
            const unsigned char *g = font5x7_glyph((unsigned char)*s);
            for (int col = 0; col < 5; col++)
                for (int row = 0; row < 7; row++)
                    if (g[col] & (1 << row)) cv_rect(t, (x + col * scale) * k, (y + row * scale) * k, scale * k, scale * k, c);
        }
        t->cs = cs;
        return;
    }
    for (; *s; s++, x += 6 * scale) {
        const unsigned char *g = font5x7_glyph((unsigned char)*s);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (1 << row)) cv_rect(t, x + col * scale, y + row * scale, scale, scale, c);
    }
}

void cv_text_c(R3DTex *t, int cx, int y, int scale, px16 c, const char *s)
{
#ifdef WARTHOG_PC
    if (t->cs > 1) {
        float k = (float)t->cs, w = (float)cv_text_w(scale, s);
        if (font_canvas_text(t, (cx - w / 2) * k, y * k, 7.0f * scale * k, w * k, 1, c, s)) return;
    }
#endif
    cv_text(t, cx - cv_text_w(scale, s) / 2, y, scale, c, s);
}
