/* gpu_emul.c - a stand-in for r3d_gxm.c on a normal computer, used only by the test.
 *
 * It takes the same corners r3d.c sends to the Vita's graphics chip, records them in the same runs
 * (including the held-back depth-only halves of ground markings), and then draws them the way the
 * chip is set up to: clip-space corners through the 480x272 viewport, depth as a float compared with
 * "greater", corner values interpolated with perspective, and the pixel shader's maths step by step.
 * The pictures it makes are compared with the CPU renderer's, so mistakes in the corner maths,
 * depth or shader show up in the test even though no Vita is attached. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "r3d_gpu.h"

int r3d_gpu;

#define MAX_VERTS 98304
#define MAX_RUN 63000
#define MAX_RUNS 4096
#define MAX_PEND 3072
enum { K_TRIS, K_CLEAR };
typedef struct { int kind, state, dither; const R3DTex *tex; int first, count; } Run;
static R3DGVert g_v[MAX_VERTS];
static Run g_runs[MAX_RUNS];
static int g_nruns, g_nv, g_open, g_npend, g_dither, g_in_frame, g_has_pic;
static R3DGVert g_pend[MAX_PEND];
static uint8_t g_rgba[R3D_W * R3D_H * 4];
static float g_depth[R3D_W * R3D_H];

int r3dg_init(void) { r3d_gpu = 1; return 1; }
const char *r3dg_status(void) { return "GPU"; }
int r3dg_ready(void) { return 1; }
void r3dg_skip(const char *why) { (void)why; }
void r3dg_retry(void) {}
void r3dg_forget(R3DTex *t) { (void)t; }
int r3dg_has_picture(void) { return g_has_pic; }
void r3dg_show(float sx, float sy) { (void)sx; (void)sy; g_has_pic = 0; }

static void close_run(void)
{
    if (!g_open) return;
    g_open = 0;
    Run *r = &g_runs[g_nruns - 1];
    if (g_npend == 0) return;
    int n = g_npend;
    g_npend = 0;
    if (g_nruns >= MAX_RUNS || g_nv + n > MAX_VERTS) return;
    memcpy(&g_v[g_nv], g_pend, n * sizeof(R3DGVert));
    Run *d = &g_runs[g_nruns++];
    d->kind = K_TRIS;
    d->state = (r->state & ~(G_BLEND_MASK | G_ZWRITE)) | G_ZWRITE | G_DEPTH_ONLY;
    d->dither = 0;
    d->tex = r->tex;
    d->first = g_nv;
    d->count = n;
    g_nv += n;
}

static void add_clear(int state, px16 colour)
{
    close_run();
    if (g_nruns >= MAX_RUNS || g_nv + 6 > MAX_VERTS) return;
    R3DGVert *v = &g_v[g_nv];
    static const float P[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    uint8_t r = (uint8_t)((colour & 31) << 3), g = (uint8_t)(((colour >> 5) & 31) << 3), b = (uint8_t)(((colour >> 10) & 31) << 3);
    for (int i = 0; i < 6; i++) {
        memset(&v[i], 0, sizeof v[i]);
        v[i].x = P[i][0]; v[i].y = P[i][1]; v[i].w = 1;
        v[i].r = r; v[i].g = g; v[i].b = b; v[i].a = 255;
    }
    Run *run = &g_runs[g_nruns++];
    run->kind = K_CLEAR; run->state = state; run->dither = 0; run->tex = NULL;
    run->first = g_nv; run->count = 6;
    g_nv += 6;
}

void r3dg_begin(px16 clear, int dither)
{
    g_nruns = g_nv = g_open = g_npend = 0;
    g_dither = dither;
    g_in_frame = 1;
    g_has_pic = 0;
    add_clear(G_ZWRITE, clear);
}

R3DGVert *r3dg_tris(const R3DTex *tex, int state, int n)
{
    if (!g_in_frame || n <= 0) return NULL;
    Run *r = g_nruns ? &g_runs[g_nruns - 1] : NULL;
    int same = g_open && r && r->kind == K_TRIS && r->state == state && r->tex == tex && r->count + n <= MAX_RUN;
    if (!same) {
        close_run();
        if (g_nruns >= MAX_RUNS) return NULL;
        r = &g_runs[g_nruns++];
        r->kind = K_TRIS; r->state = state; r->dither = g_dither; r->tex = tex;
        r->first = g_nv; r->count = 0;
        g_open = !(state & G_DEPTH_ONLY);
    }
    if (g_nv + n + g_npend + 3 > MAX_VERTS) return NULL;
    R3DGVert *v = &g_v[g_nv];
    g_nv += n;
    r->count += n;
    return v;
}

R3DGVert *r3dg_tri(const R3DTex *tex, int state)
{
    if (!g_in_frame) return NULL;
    if (state & G_DEPTH_ONLY) {
        if (g_open && g_npend + 3 <= MAX_PEND) { g_npend += 3; return &g_pend[g_npend - 3]; }
    }
    return r3dg_tris(tex, state, 3);
}

void r3dg_clear_depth(void)
{
    if (g_in_frame) add_clear(G_ZWRITE | G_DEPTH_ONLY, 0);
}

/* ---- the chip's side ---- */
static const float DITHER[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

/* the pixel shader; returns 0 for a hole */
static int shade(const Run *r, float u, float v, const float *col, const float *fog, int px, int py, float *out)
{
    float c[3];
    if (r->tex) {
        const R3DTex *t = r->tex;
        int tx = (int)floorf(u * t->w) & (t->w - 1), ty = (int)floorf(v * t->h) & (t->h - 1);
        px16 tp = t->pix[ty * t->w + tx];
        if (!(tp & 0x8000)) return 0;
        float t8[3] = {(float)(tp & 31) * 8, (float)((tp >> 5) & 31) * 8, (float)((tp >> 10) & 31) * 8};
        for (int k = 0; k < 3; k++) c[k] = floorf(t8[k] * floorf(col[k] * 255.0f + 0.01f) / 128.0f);
    } else {
        for (int k = 0; k < 3; k++) c[k] = floorf(col[k] * 255.0f + 0.01f);
    }
    float ff = floorf(fog[3] * 255.0f + 0.01f);
    for (int k = 0; k < 3; k++) {
        float fc = floorf(fog[k] * 255.0f + 0.5f);
        c[k] = c[k] + floorf((fc - c[k]) * ff / 256.0f);
    }
    float d = r->dither ? DITHER[py & 3][px & 3] : 0;
    for (int k = 0; k < 3; k++) {
        float x = c[k] + d;
        x = x < 0 ? 0 : x > 255 ? 255 : x;
        out[k] = floorf(x / 8.0f) / 31.0f;
    }
    out[3] = col[3];
    return 1;
}

/* is an edge a top or left one (pixels exactly on it belong to this triangle)? y grows downwards */
static int top_left(float ax, float ay, float bx, float by)
{
    return (ay == by && bx > ax) || (by < ay);
}

static void draw_tri(const Run *r, const R3DGVert *v)
{
    float X[3], Y[3], Z[3], IW[3];
    for (int i = 0; i < 3; i++) {
        IW[i] = 1.0f / v[i].w;
        X[i] = 240.0f + 240.0f * v[i].x * IW[i];
        Y[i] = 136.0f - 136.0f * v[i].y * IW[i];
        Z[i] = v[i].z * IW[i];
    }
    float area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area == 0) return;
    int o[3] = {0, 1, 2};
    if (area < 0) { o[1] = 2; o[2] = 1; area = -area; }   /* make the corners go one way round */
    float x0 = X[o[0]], y0 = Y[o[0]], x1 = X[o[1]], y1 = Y[o[1]], x2 = X[o[2]], y2 = Y[o[2]];
    int bx0 = (int)floorf(fminf(x0, fminf(x1, x2))), bx1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int by0 = (int)floorf(fminf(y0, fminf(y1, y2))), by1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > R3D_W) bx1 = R3D_W;
    if (by1 > R3D_H) by1 = R3D_H;
    /* with this winding (clockwise on a y-down screen) the edge function is positive inside */
    int tl0 = top_left(x1, y1, x2, y2), tl1 = top_left(x2, y2, x0, y0), tl2 = top_left(x0, y0, x1, y1);
    int blend = (r->state & G_DEPTH_ONLY) ? 3 : (r->state & G_BLEND_MASK);
    int ztest = r->kind == K_CLEAR ? 0 : (r->state & G_ZTEST) != 0;
    int zwrite = (r->state & G_ZWRITE) != 0;
    for (int py = by0; py < by1; py++)
        for (int px = bx0; px < bx1; px++) {
            float cx = px + 0.5f, cy = py + 0.5f;
            float w0 = (x2 - x1) * (cy - y1) - (y2 - y1) * (cx - x1);
            float w1 = (x0 - x2) * (cy - y2) - (y0 - y2) * (cx - x2);
            float w2 = (x1 - x0) * (cy - y0) - (y1 - y0) * (cx - x0);
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            if ((w0 == 0 && !tl0) || (w1 == 0 && !tl1) || (w2 == 0 && !tl2)) continue;
            float b[3];
            b[o[0]] = w0 / area; b[o[1]] = w1 / area; b[o[2]] = w2 / area;
            float z = b[0] * Z[0] + b[1] * Z[1] + b[2] * Z[2];
            float *dz = &g_depth[py * R3D_W + px];
            if (ztest && !(z > *dz)) continue;
            /* perspective-correct weights */
            float pw[3] = {b[0] * IW[0], b[1] * IW[1], b[2] * IW[2]};
            float s = pw[0] + pw[1] + pw[2];
            for (int i = 0; i < 3; i++) pw[i] /= s;
            float u = 0, vv = 0, col[4] = {0, 0, 0, 0}, fog[4] = {0, 0, 0, 0};
            for (int i = 0; i < 3; i++) {
                u += pw[i] * v[i].u; vv += pw[i] * v[i].v;
                col[0] += pw[i] * v[i].r / 255.0f; col[1] += pw[i] * v[i].g / 255.0f;
                col[2] += pw[i] * v[i].b / 255.0f; col[3] += pw[i] * v[i].a / 255.0f;
                fog[0] += pw[i] * v[i].fr / 255.0f; fog[1] += pw[i] * v[i].fg / 255.0f;
                fog[2] += pw[i] * v[i].fb / 255.0f; fog[3] += pw[i] * v[i].ff / 255.0f;
            }
            float out[4];
            if (!shade(r, u, vv, col, fog, px, py, out)) continue;
            uint8_t *d = &g_rgba[(py * R3D_W + px) * 4];
            if (blend == 0) {
                for (int k = 0; k < 3; k++) d[k] = (uint8_t)lrintf(out[k] * 255.0f);
                d[3] = (uint8_t)lrintf(out[3] * 255.0f);
            } else if (blend == 1) {
                for (int k = 0; k < 3; k++) {
                    float x = out[k] * out[3] + d[k] / 255.0f * (1 - out[3]);
                    d[k] = (uint8_t)lrintf(x * 255.0f);
                }
            } else if (blend == 2) {
                for (int k = 0; k < 3; k++) {
                    float x = out[k] + d[k] / 255.0f;
                    d[k] = (uint8_t)lrintf((x > 1 ? 1 : x) * 255.0f);
                }
            }
            if (zwrite) *dz = z;
        }
}

extern int soft_timing;
void r3dg_finish(void)
{
    if (!g_in_frame) return;
    close_run();
    g_in_frame = 0;
    /* the speed test times only what the Vita's CPU does: the chip's own drawing is skipped */
    if (soft_timing) { g_has_pic = 1; return; }
    for (int i = 0; i < g_nruns; i++) {
        const Run *r = &g_runs[i];
        for (int k = 0; k + 2 < r->count; k += 3) draw_tri(r, &g_v[r->first + k]);
    }
    /* back to 15-bit colour, into the picture the test saves */
    px16 *fb = r3d_pixels();
    for (int i = 0; i < R3D_W * R3D_H; i++) {
        const uint8_t *d = &g_rgba[i * 4];
        int rr = (int)lrintf(d[0] * 31.0f / 255.0f), gg = (int)lrintf(d[1] * 31.0f / 255.0f), bb = (int)lrintf(d[2] * 31.0f / 255.0f);
        fb[i] = (px16)(rr | (gg << 5) | (bb << 10) | 0x8000);
    }
    g_has_pic = 1;
}
