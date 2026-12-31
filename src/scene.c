/* scene.c - the 3D world: sky, terrain in rings of chunks (finer near the eye), sea,
 * airports, trees and clouds */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "scene.h"
#include "carrier.h"
#include "traffic.h"
#include "flyers.h"
#include "tex.h"
#include "noise.h"
#include "fob.h"
#include "towns.h"

SceneLight SL;

#define PI_F 3.14159265f

/* ------------------------------------------------------------------ light */

void scene_light(const Env *env, double x, double z, double alt)
{
    env_sun_dir(env, SL.sun);
    float sun = env_sun(env);
    float day = (float)smoothstep(-0.15, 0.25, sun);
    float cover = env_cover(env, x, z);
    SL.night = 1 - day;
    SL.amb = 0.22f + 0.33f * day;
    SL.dif = (0.12f + 0.68f * day) * (1 - 0.55f * cover);
    env_tint(env, &SL.tr, &SL.tg, &SL.tb);
    SL.flash = env->flash;
    if (SL.flash > 0) SL.amb += SL.flash * 0.6f;
    u32 top, bot;
    env_sky(env, x, z, alt, &top, &bot);
    SL.fog_r = COL_R(bot); SL.fog_g = COL_G(bot); SL.fog_b = COL_B(bot);
}

void scene_shade(const float *n, int r, int g, int b, uint8_t *out)
{
    float d = n[0] * SL.sun[0] + n[1] * SL.sun[1] + n[2] * SL.sun[2];
    float k = SL.amb + SL.dif * (d > 0 ? d : 0);
    int R = (int)(r * k * SL.tr), G = (int)(g * k * SL.tg), B = (int)(b * k * SL.tb);
    out[0] = (uint8_t)(R > 255 ? 255 : R);
    out[1] = (uint8_t)(G > 255 ? 255 : G);
    out[2] = (uint8_t)(B > 255 ? 255 : B);
}

static inline R3DVert vtx(float x, float y, float z, float u, float v, const uint8_t *c)
{
    R3DVert q = {x, y, z, u, v, c[0], c[1], c[2], 255};
    return q;
}

/* ------------------------------------------------------------------ sky */

static void draw_sky(const Env *env, const SceneOptions *opt, float time_real)
{
    const R3DCam *cam = r3d_camera();
    u32 top, bot;
    env_sky(env, cam->x, cam->z, cam->y, &top, &bot);
    uint8_t ct[3] = {(uint8_t)COL_R(top), (uint8_t)COL_G(top), (uint8_t)COL_B(top)};
    uint8_t cb[3] = {(uint8_t)COL_R(bot), (uint8_t)COL_G(bot), (uint8_t)COL_B(bot)};
    /* rings of the dome, from below the horizon to straight up */
    static const float elev[] = {-1.2f, -0.08f, 0.0f, 0.18f, 0.55f, 1.5707f};
    const int NR = 6, NS = 12;
    uint8_t rc[6][3];
    for (int i = 0; i < NR; i++) {
        float t = elev[i] <= 0 ? 0 : elev[i] >= 0.55f ? 1 : (elev[i] / 0.55f);
        t = sqrtf(t);
        for (int k = 0; k < 3; k++) rc[i][k] = (uint8_t)(cb[k] + (ct[k] - cb[k]) * t);
    }
    r3d_set_model_identity(cam->x, cam->y, cam->z);
    const float R = 1000;
    for (int i = 0; i + 1 < NR; i++)
        for (int s = 0; s < NS; s++) {
            float a0 = s * 2 * PI_F / NS, a1 = (s + 1) * 2 * PI_F / NS;
            float e0 = elev[i], e1 = elev[i + 1];
            R3DVert q[4] = {
                vtx(R * cosf(e0) * sinf(a0), R * sinf(e0), R * cosf(e0) * cosf(a0), 0, 0, rc[i]),
                vtx(R * cosf(e0) * sinf(a1), R * sinf(e0), R * cosf(e0) * cosf(a1), 0, 0, rc[i]),
                vtx(R * cosf(e1) * sinf(a1), R * sinf(e1), R * cosf(e1) * cosf(a1), 0, 0, rc[i + 1]),
                vtx(R * cosf(e1) * sinf(a0), R * sinf(e1), R * cosf(e1) * cosf(a0), 0, 0, rc[i + 1]),
            };
            r3d_quad(&q[0], &q[1], &q[2], &q[3], NULL, R3D_SKY | R3D_TWO_SIDED);
        }
    float cover = env_cover(env, cam->x, cam->z);
    /* stars */
    float dark = 1 - (float)smoothstep(-0.25, 0.02, env_sun(env));
    if (opt->stars && dark > 0.05f && cover < 0.9f) {
        int b = (int)(dark * (1 - cover) * 200);
        for (int i = 0; i < 160; i++) {
            uint32_t h = hash32(i * 977u + 5u);
            float az = (h & 0xffff) / 65536.0f * 2 * PI_F + env->time * 7.27e-5f;
            float el = ((h >> 16) & 0x3ff) / 1024.0f * 1.45f + 0.05f;
            float tw = 0.7f + 0.3f * sinf(time_real * (1 + (h & 7)) + i);
            uint8_t c[3] = {(uint8_t)(b * tw), (uint8_t)(b * tw), (uint8_t)(b * tw * 0.9f)};
            float x = R * cosf(el) * sinf(az), y = R * sinf(el), z = R * cosf(el) * cosf(az);
            float s = (h >> 28) == 0 ? 3.0f : 1.8f;
            R3DVert a = vtx(x - s, y - s, z, 0, 0, c), bb = vtx(x + s, y - s, z, 0, 0, c), cc = vtx(x + s, y + s, z, 0, 0, c), d = vtx(x - s, y + s, z, 0, 0, c);
            r3d_quad(&a, &bb, &cc, &d, NULL, R3D_SKY | R3D_ADD | R3D_TWO_SIDED);
        }
    }
    /* sun or moon */
    float sd[3];
    env_sun_dir(env, sd);
    float sun = env_sun(env);
    float vis = 1 - cover * 0.85f;
    if (vis > 0.05f) {
        int is_sun = sun > -0.1f;
        float size = is_sun ? 45 : 30;
        uint8_t c[3];
        if (is_sun) { c[0] = (uint8_t)(255 * vis); c[1] = (uint8_t)((200 + 50 * fminf(sun * 3, 1)) * vis); c[2] = (uint8_t)((120 + 120 * fminf(sun * 3, 1)) * vis); }
        else { c[0] = c[1] = (uint8_t)(170 * vis); c[2] = (uint8_t)(150 * vis); }
        float cx = sd[0] * R * 0.95f, cy = sd[1] * R * 0.95f, cz = sd[2] * R * 0.95f;
        /* a square facing the eye */
        float up[3] = {0, 1, 0}, rt[3];
        v3_cross(rt, up, sd); v3_norm(rt);
        float u2[3];
        v3_cross(u2, sd, rt);
        for (int ring = 0; ring < (is_sun ? 2 : 1); ring++) {
            float s = ring ? size * 2.6f : size;
            uint8_t cc[3] = {(uint8_t)(c[0] >> ring), (uint8_t)(c[1] >> (ring * 2)), (uint8_t)(c[2] >> (ring * 2))};
            if (ring) { cc[0] = (uint8_t)(c[0] * 0.35f); cc[1] = (uint8_t)(c[1] * 0.25f); cc[2] = (uint8_t)(c[2] * 0.15f); }
            R3DVert q[8];
            for (int k = 0; k < 8; k++) {
                float a = k * PI_F / 4;
                float ox = cosf(a) * s, oy = sinf(a) * s;
                q[k] = vtx(cx + rt[0] * ox + u2[0] * oy, cy + rt[1] * ox + u2[1] * oy, cz + rt[2] * ox + u2[2] * oy, 0, 0, cc);
            }
            for (int k = 1; k < 7; k++) r3d_tri(&q[0], &q[k], &q[k + 1], NULL, R3D_SKY | R3D_ADD | R3D_TWO_SIDED);
        }
    }
}

/* ------------------------------------------------------------------ terrain */

#define CR 8                       /* cells along each side of a chunk */
#define CV (CR + 1)
#define BASE 256.0                 /* size of the finest chunks (m) */
#define MAX_TREES 48
#define CACHE 1024

typedef struct { float x, y, z; uint8_t kind, size; } Tree;

/* a piece of road lying on this chunk's own ground: from (x0, z0) to (x1, z1) along its middle
 * (chunk space), y0 y1 the heights there, hw half its width, v0 v1 how far along it is (for the dashes) */
typedef struct { float x0, z0, y0, x1, z1, y1, hw, v0, v1; int street; } RoadQuad;
#define MAX_RQ 48
#define ROAD_LEVELS 3          /* roads are laid on the finest three rings (out to about 6 km) */
#define TINT_LEVELS 4          /* towns show grey-brown on the ground out to the fourth ring */

typedef struct {
    int used, level;
    int32_t ix, iz;
    uint32_t stamp;
    float h[CV * CV];
    int8_t n[CV * CV][3];
    uint8_t alb[CV * CV][3];
    float hmin, hmax;
    int ntree;
    Tree tree[MAX_TREES];
    int nrq;
    RoadQuad rq[MAX_RQ];
} Chunk;

/* a small index beside the chunks: a lookup reads only these few bytes instead of probing the
   big chunks (the ground, trees and roads of each one), which took a lot of memory reads */
typedef struct { int32_t ix, iz; uint32_t stamp; uint8_t level, used; } ChunkIdx;
static Chunk *g_chunks;
static ChunkIdx g_idx[CACHE];
static uint32_t g_stamp = 1;

void scene_reset(void)
{
    if (g_chunks) memset(g_chunks, 0, sizeof(Chunk) * CACHE);
    memset(g_idx, 0, sizeof g_idx);
}

static double cell_size(int level) { return BASE / CR * (double)(1 << level); }

static void albedo(double h, float slope, double x, double z, uint8_t *c)
{
    if (h < 0) {
        float d = (float)(-h);
        float t = d > 60 ? 1 : d / 60;
        c[0] = (uint8_t)(70 - 45 * t); c[1] = (uint8_t)(140 - 70 * t); c[2] = (uint8_t)(155 - 40 * t);
        return;
    }
    float n = (float)vnoise2(x / 3500.0, z / 3500.0, world_seed() ^ 0x5151u);   /* -1..1 */
    float r, g, b;
    if (h < 5 + n * 3) { r = 205; g = 192; b = 145; }                 /* beach */
    else {
        /* grass: greener where it is wetter, browner where dry and high */
        float dry = 0.5f + 0.5f * n;
        r = 70 + 45 * dry; g = 128 + 20 * (1 - dry); b = 52 + 10 * dry;
        float hi = (float)smoothstep(600, 1600, h);
        r += (95 - r) * hi * 0.6f; g += (100 - g) * hi * 0.6f; b += (70 - b) * hi * 0.6f;
        /* bare rock on cliffs and high up */
        float rock = (float)smoothstep(0.55, 0.9, slope) + (float)smoothstep(1700, 2300, h + n * 200);
        if (rock > 1) rock = 1;
        r += (125 - r) * rock; g += (118 - g) * rock; b += (108 - b) * rock;
        float snow = (float)smoothstep(2150, 2450, h + n * 250) * (1 - (float)smoothstep(0.9, 1.3, slope));
        r += (240 - r) * snow; g += (242 - g) * snow; b += (248 - b) * snow;
    }
    c[0] = (uint8_t)r; c[1] = (uint8_t)g; c[2] = (uint8_t)b;
}

/* the height of the chunk's own drawn ground at (u, w) in cells: the same triangles draw_chunk makes */
static float chunk_h(const Chunk *c, double u, double w)
{
    if (u < 0) u = 0;
    if (w < 0) w = 0;
    if (u > CR) u = CR;
    if (w > CR) w = CR;
    int i = (int)u, j = (int)w;
    if (i > CR - 1) i = CR - 1;
    if (j > CR - 1) j = CR - 1;
    float tx = (float)(u - i), tz = (float)(w - j);
    #define CH(a, b) fmaxf(c->h[(b) * CV + (a)], 0.0f)
    float h00 = CH(i, j), h10 = CH(i + 1, j), h01 = CH(i, j + 1), h11 = CH(i + 1, j + 1);
    #undef CH
    if (((i + j) & 1) == 0) {
        if (tx > tz) return h00 + (h10 - h00) * tx + (h11 - h10) * tz;
        return h00 + (h11 - h01) * tx + (h01 - h00) * tz;
    }
    if (tx + tz < 1) return h00 + (h10 - h00) * tx + (h01 - h00) * tz;
    return h11 + (h01 - h11) * (1 - tx) + (h10 - h11) * (1 - tz);
}

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/* lay one straight piece of road on the chunk: cut it where it crosses the chunk's triangle edges, so
 * it follows the ground exactly, then join the bits that lie in one straight line */
static void lay_road(Chunk *c, double ox, double oz, double cs, const RoadSeg *s)
{
    double x0 = s->x0 - ox, z0 = s->z0 - oz, x1 = s->x1 - ox, z1 = s->z1 - oz;
    double dx = x1 - x0, dz = z1 - z0, L = sqrt(dx * dx + dz * dz);
    if (L < 0.5) return;
    double size = CR * cs, e = s->w * 0.5;
    /* clip to the chunk, and half the road's width past it, so no notch shows where it crosses an edge */
    double t0 = 0, t1 = 1;
    double p[4] = {-dx, dx, -dz, dz}, q[4] = {x0 + e, size + e - x0, z0 + e, size + e - z0};
    for (int k = 0; k < 4; k++) {
        if (p[k] == 0) { if (q[k] < 0) return; continue; }
        double r = q[k] / p[k];
        if (p[k] < 0) { if (r > t1) return; if (r > t0) t0 = r; }
        else { if (r < t0) return; if (r < t1) t1 = r; }
    }
    if (t1 - t0 < 1e-6) return;
    /* every crossing of a cell edge or a cell's diagonal (u - w or u + w even) */
    float ts[160];
    int n = 0;
    ts[n++] = (float)t0; ts[n++] = (float)t1;
    double u0 = x0 / cs, w0 = z0 / cs, du = dx / cs, dw = dz / cs;
    for (int line = 0; line < 4; line++) {
        double a0 = line == 0 ? u0 : line == 1 ? w0 : line == 2 ? u0 - w0 : u0 + w0;
        double da = line == 0 ? du : line == 1 ? dw : line == 2 ? du - dw : du + dw;
        double step = line < 2 ? 1 : 2;
        if (fabs(da) < 1e-9) continue;
        double aa = a0 + da * t0, ab = a0 + da * t1;
        double lo = fmin(aa, ab), hi = fmax(aa, ab);
        for (double v = ceil(lo / step) * step; v < hi && n < 160; v += step) ts[n++] = (float)((v - a0) / da);
    }
    qsort(ts, n, sizeof ts[0], cmp_float);
    float hx[160], hy[160];
    int m = 0;
    for (int k = 0; k < n; k++) {
        if (k && ts[k] - hx[m - 1] < 1e-5f) continue;
        hx[m] = ts[k];
        hy[m] = chunk_h(c, u0 + du * ts[k], w0 + dw * ts[k]);
        m++;
    }
    /* join pieces whose heights lie on a straight line (within 12 cm), drop any over water */
    int a = 0;
    while (a + 1 < m && c->nrq < MAX_RQ) {
        int b = a + 1;
        while (b + 1 < m) {
            int ok = 1;
            for (int k = a + 1; k <= b; k++) {
                float f = (hx[k] - hx[a]) / (hx[b + 1] - hx[a]);
                if (fabsf(hy[a] + (hy[b + 1] - hy[a]) * f - hy[k]) > 0.12f) { ok = 0; break; }
            }
            if (!ok) break;
            b++;
        }
        float ya = hy[a], yb = hy[b];
        if (ya > 0.4f && yb > 0.4f) {
            double ta = hx[a], tb = hx[b];
            double mx = ox + x0 + dx * (ta + tb) * 0.5, mz = oz + z0 + dz * (ta + tb) * 0.5;
            Airport ap;
            /* the forward strip moves with the war: a road under it is left out there */
            int on_strip = airport_at(mx, mz, &ap) && !(ap.cx == 0 && ap.cz == 0);
            if (!on_strip) {
                RoadQuad *r = &c->rq[c->nrq++];
                r->x0 = (float)(x0 + dx * ta); r->z0 = (float)(z0 + dz * ta); r->y0 = ya;
                r->x1 = (float)(x0 + dx * tb); r->z1 = (float)(z0 + dz * tb); r->y1 = yb;
                r->hw = s->w * 0.5f;
                r->street = s->street;
                r->v0 = (float)(L * ta / 24.0); r->v1 = (float)(L * tb / 24.0);
            }
        }
        a = b;
    }
}

static void build_chunk(Chunk *c, int level, int32_t ix, int32_t iz)
{
    double cs = cell_size(level);
    double ox = ix * BASE * (1 << level), oz = iz * BASE * (1 << level);
    float hb[(CV + 2) * (CV + 2)];
    for (int j = 0; j < CV + 2; j++)
        for (int i = 0; i < CV + 2; i++)
            hb[j * (CV + 2) + i] = (float)world_height(ox + (i - 1) * cs, oz + (j - 1) * cs);
    c->hmin = 1e9f; c->hmax = -1e9f;
    for (int j = 0; j < CV; j++)
        for (int i = 0; i < CV; i++) {
            float h = hb[(j + 1) * (CV + 2) + i + 1];
            c->h[j * CV + i] = h;
            float hs = h > 0 ? h : 0;
            if (hs < c->hmin) c->hmin = hs;
            if (hs > c->hmax) c->hmax = hs;
            #define HS(a, b) fmaxf(hb[(b) * (CV + 2) + (a)], 0.0f)
            float dx = (HS(i + 2, j + 1) - HS(i, j + 1)) / (float)(2 * cs);
            float dz = (HS(i + 1, j + 2) - HS(i + 1, j)) / (float)(2 * cs);
            #undef HS
            float nv[3] = {-dx, 1, -dz};
            v3_norm(nv);
            c->n[j * CV + i][0] = (int8_t)(nv[0] * 127);
            c->n[j * CV + i][1] = (int8_t)(nv[1] * 127);
            c->n[j * CV + i][2] = (int8_t)(nv[2] * 127);
            float slope = sqrtf(dx * dx + dz * dz);
            albedo(h, slope, ox + i * cs, oz + j * cs, c->alb[j * CV + i]);
            if (level < TINT_LEVELS && h > 2) {   /* streets, yards and roofs: towns look grey-brown from afar */
                float b = town_builtup(ox + i * cs, oz + j * cs);
                if (b > 0) {
                    uint8_t *a = c->alb[j * CV + i];
                    a[0] = (uint8_t)(a[0] + (128 - a[0]) * b); a[1] = (uint8_t)(a[1] + (120 - a[1]) * b); a[2] = (uint8_t)(a[2] + (106 - a[2]) * b);
                }
            }
        }
    /* the roads that cross this chunk */
    const RoadSeg *near[96];
    int nnear = 0;
    c->nrq = 0;
    if (level < ROAD_LEVELS) {
        int nr;
        const RoadSeg *rs = roads_window(&nr);
        double size = CR * cs;
        for (int k = 0; k < nr && nnear < 96; k++) {
            const RoadSeg *s = &rs[k];
            double m = s->w;
            if (fmax(s->x0, s->x1) + m < ox || fmin(s->x0, s->x1) - m > ox + size || fmax(s->z0, s->z1) + m < oz || fmin(s->z0, s->z1) - m > oz + size) continue;
            near[nnear++] = s;
        }
        for (int k = 0; k < nnear; k++) if (!near[k]->street) lay_road(c, ox, oz, cs, near[k]);   /* the roads between towns first */
        for (int k = 0; k < nnear; k++) if (near[k]->street) lay_road(c, ox, oz, cs, near[k]);
    }
    c->ntree = 0;
    if (level == 0) {
        uint32_t s = world_seed() ^ 0x7EE5u;
        double cx0 = ox, cz0 = oz;
        float forest = 0.5f + 0.5f * (float)fbm2(cx0 / 2500.0, cz0 / 2500.0, s, 2);
        float want = forest > 0.55f ? 0.75f : forest > 0.4f ? 0.2f : 0.04f;
        for (int k = 0; k < 64 && c->ntree < MAX_TREES; k++) {
            int ci = k % 8, cj = k / 8;
            int32_t gx = ix * 8 + ci, gz = iz * 8 + cj;
            if (hash2i(gx, gz, s) > want) continue;
            float fx = ci + 0.15f + 0.7f * hash2i(gx, gz, s + 1), fz = cj + 0.15f + 0.7f * hash2i(gx, gz, s + 2);
            int i0 = (int)fx, j0 = (int)fz;
            float h = c->h[j0 * CV + i0];
            const uint8_t *a = c->alb[j0 * CV + i0];
            if (h < 8 || a[1] < a[0] + 25 || a[2] > 150) continue;   /* only on grass */
            double wx = ox + fx * cs, wz = oz + fz * cs;
            Airport ap;
            if (airport_at(wx, wz, &ap)) continue;
            if (town_builtup(wx, wz) > 0.05f) continue;   /* gardens are kept tidy */
            int on_road = 0;
            for (int q = 0; q < nnear && !on_road; q++) {
                const RoadSeg *r = near[q];
                double sx = r->x1 - r->x0, sz = r->z1 - r->z0, l2 = sx * sx + sz * sz;
                double tt = l2 > 0 ? ((wx - r->x0) * sx + (wz - r->z0) * sz) / l2 : 0;
                tt = tt < 0 ? 0 : tt > 1 ? 1 : tt;
                double ex = r->x0 + sx * tt - wx, ez = r->z0 + sz * tt - wz;
                if (ex * ex + ez * ez < (r->w * 0.5 + 5) * (r->w * 0.5 + 5)) on_road = 1;
            }
            if (on_road) continue;
            Tree *t = &c->tree[c->ntree++];
            t->x = (float)(fx * cs); t->z = (float)(fz * cs);
            t->y = (float)scene_ground(wx, wz);
            t->kind = (uint8_t)(hash2i(gx, gz, s + 3) < (h > 500 ? 0.8f : 0.35f) ? 0 : 1);
            t->size = (uint8_t)(10 + hash2i(gx, gz, s + 4) * 10);
        }
    }
    c->level = level; c->ix = ix; c->iz = iz; c->used = 1;
}

static int g_njobs;            /* chunks listed for the cores (see run_jobs) */
static void run_jobs(void);

static Chunk *get_chunk(int level, int32_t ix, int32_t iz)
{
    if (!g_chunks) g_chunks = calloc(CACHE, sizeof(Chunk));
    if (!g_chunks) return NULL;
    uint32_t h = hash32((uint32_t)ix * 73856093u ^ (uint32_t)iz * 19349663u ^ (uint32_t)level * 83492791u);
    int vi = -1;
    for (int p = 0; p < 12; p++) {
        int k = (h + p) & (CACHE - 1);
        ChunkIdx *e = &g_idx[k];
        if (e->used && e->level == level && e->ix == ix && e->iz == iz) { e->stamp = g_stamp; return &g_chunks[k]; }
        if (vi < 0 || !e->used || (g_idx[vi].used && e->stamp < g_idx[vi].stamp)) vi = k;
    }
    /* a chunk still waiting in this frame's list must not be replaced: send the list first */
    if (g_njobs && g_idx[vi].used && g_idx[vi].stamp == g_stamp) run_jobs();
    ChunkIdx *e = &g_idx[vi];
    e->ix = ix; e->iz = iz; e->level = (uint8_t)level; e->stamp = g_stamp; e->used = 0;
    build_chunk(&g_chunks[vi], level, ix, iz);
    e->used = 1;
    return &g_chunks[vi];
}

/* height of the ground the way the finest terrain draws it: flat triangles between 32 m points */
static float grid_h(int32_t gx, int32_t gz)
{
    /* ok holds the land's generation, so a new seed, map or forward strip never reads old heights */
    static struct { int32_t x, z; float h; unsigned ok; } cache[512];
    uint32_t k = hash32((uint32_t)gx * 2654435761u ^ (uint32_t)gz) & 511u;
    unsigned gen = world_gen();
    if (cache[k].ok == gen && cache[k].x == gx && cache[k].z == gz) return cache[k].h;
    float h = (float)world_height(gx * cell_size(0), gz * cell_size(0));
    if (h < 0) h = 0;
    if (world_cache_frozen()) return h;   /* other cores are reading it */
    cache[k].x = gx; cache[k].z = gz; cache[k].h = h; cache[k].ok = gen;
    return h;
}

double scene_ground(double x, double z)
{
    double deck;
    if (carrier_ground(x, z, &deck)) return deck;   /* the carrier's flight deck */
    double cs = cell_size(0);
    double fx = x / cs, fz = z / cs;
    int32_t gx = (int32_t)floor(fx), gz = (int32_t)floor(fz);
    float tx = (float)(fx - gx), tz = (float)(fz - gz);
    float h00 = grid_h(gx, gz), h10 = grid_h(gx + 1, gz), h01 = grid_h(gx, gz + 1), h11 = grid_h(gx + 1, gz + 1);
    if (((gx + gz) & 1) == 0) {
        /* split from (0,0) to (1,1) */
        if (tx > tz) return h00 + (h10 - h00) * tx + (h11 - h10) * tz;
        return h00 + (h11 - h01) * tx + (h01 - h00) * tz;
    }
    /* split from (1,0) to (0,1) */
    if (tx + tz < 1) return h00 + (h10 - h00) * tx + (h01 - h00) * tz;
    return h11 + (h01 - h11) * (1 - tx) + (h10 - h11) * (1 - tz);
}

/* is a box (in world space) wholly outside the view? */
static int box_hidden(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const R3DCam *cam = r3d_camera();
    float th = tanf(cam->fov_y * 0.5f) * 1.05f, tw = th * (float)R3D_W / R3D_H;
    int out[5] = {1, 1, 1, 1, 1};
    for (int k = 0; k < 8; k++) {
        float p[3] = {(float)(((k & 1) ? x1 : x0) - cam->x), (float)(((k & 2) ? y1 : y0) - cam->y), (float)(((k & 4) ? z1 : z0) - cam->z)};
        float cx = v3_dot(cam->right, p), cy = v3_dot(cam->up, p), cz = v3_dot(cam->fwd, p);
        if (cz > 0.5f) out[0] = 0;
        if (cx > -cz * tw) out[1] = 0;
        if (cx < cz * tw) out[2] = 0;
        if (cy > -cz * th) out[3] = 0;
        if (cy < cz * th) out[4] = 0;
    }
    return out[0] || out[1] || out[2] || out[3] || out[4];
}

int scene_hidden_box(double x0, double y0, double z0, double x1, double y1, double z1) { return box_hidden(x0, y0, z0, x1, y1, z1); }

static double g_ox, g_oz;   /* one origin for all terrain this frame, so shared corners match exactly */

/* edges: bit 0 = west, 1 = east, 2 = south, 3 = north borders a coarser ring.
   rec: recorded on whichever core runs it (see r3d_rec_begin), or NULL to draw it right away */
static void draw_chunk(Chunk *c, int edges, float time_real, R3DRec *rec)
{
    int L = c->level;
    double cs = cell_size(L);
    double ox = c->ix * BASE * (1 << L), oz = c->iz * BASE * (1 << L);
    if (box_hidden(ox, c->hmin - 1, oz, ox + CR * cs, c->hmax + 1, oz + CR * cs)) return;
    int textured = L <= 2;
    R3DVert g_tv[CV * CV];          /* on the stack: several cores may be doing chunks at once */
    uint16_t g_land[CR * CR * 6], g_sea[CR * CR * 6];
    float tscale = (float)(cs / 64.0);       /* ground texture repeats every 64 m */
    float wscale = (float)(cs / 48.0);
    float wave = time_real * 0.02f;
    for (int j = 0; j < CV; j++)
        for (int i = 0; i < CV; i++) {
            int k = j * CV + i;
            float h = c->h[k];
            float n[3] = {c->n[k][0] / 127.0f, c->n[k][1] / 127.0f, c->n[k][2] / 127.0f};
            uint8_t col[3];
            const uint8_t *a = c->alb[k];
            int r = a[0], g = a[1], b = a[2];
            if (textured) { r = r * 128 / 160; g = g * 128 / 160; b = b * 128 / 160; }
            scene_shade(n, r, g, b, col);
            R3DVert *v = &g_tv[k];
            v->x = (float)(ox + i * cs - g_ox); v->z = (float)(oz + j * cs - g_oz); v->y = h > 0 ? h : 0;
            v->u = i * tscale; v->v = j * tscale;
            v->r = col[0]; v->g = col[1]; v->b = col[2]; v->a = 255;
            if (h <= 0 && textured) { v->u = i * wscale + wave; v->v = j * wscale; }
        }
    /* where a coarser ring is next door, fold the in-between corners onto their neighbours,
       so this edge matches the coarser one exactly and no gaps show */
    for (int m = 1; m < CR; m += 2) {
        if (edges & 1) g_tv[m * CV] = g_tv[(m - 1) * CV];
        if (edges & 2) g_tv[m * CV + CR] = g_tv[(m - 1) * CV + CR];
        if (edges & 4) g_tv[m] = g_tv[m - 1];
        if (edges & 8) g_tv[CR * CV + m] = g_tv[CR * CV + m - 1];
    }
    int nl = 0, ns = 0;
    for (int j = 0; j < CR; j++)
        for (int i = 0; i < CR; i++) {
            uint16_t a = (uint16_t)(j * CV + i), b = (uint16_t)(a + 1), cc = (uint16_t)(a + CV), d = (uint16_t)(a + CV + 1);
            uint16_t t[6];
            if (((i + j) & 1) == 0) { t[0] = a; t[1] = d; t[2] = b; t[3] = a; t[4] = cc; t[5] = d; }
            else { t[0] = a; t[1] = cc; t[2] = b; t[3] = b; t[4] = cc; t[5] = d; }
            for (int q = 0; q < 2; q++) {
                int sea = c->h[t[q * 3]] <= 0 && c->h[t[q * 3 + 1]] <= 0 && c->h[t[q * 3 + 2]] <= 0;
                uint16_t *dst = sea ? &g_sea[ns] : &g_land[nl];
                dst[0] = t[q * 3]; dst[1] = t[q * 3 + 1]; dst[2] = t[q * 3 + 2];
                if (sea) ns += 3; else nl += 3;
            }
        }
    const R3DTex *gt = textured ? TEX[T_GROUND] : NULL, *wt = textured ? TEX[T_WATER] : NULL;
    int fl = textured ? R3D_TEX : 0;
    /* the roads, painted on this chunk's own ground */
    R3DVert rv[MAX_RQ * 4];
    uint16_t ri[MAX_RQ * 6];
    int nrv = 0, nri = 0;
    if (c->nrq) {
        float up[3] = {0, 1, 0};
        uint8_t col[3];
        scene_shade(up, 128, 128, 128, col);
        float bx = (float)(ox - g_ox), bz = (float)(oz - g_oz);
        for (int k = 0; k < c->nrq; k++) {
            const RoadQuad *r = &c->rq[k];
            float dx = r->x1 - r->x0, dz = r->z1 - r->z0, L2 = sqrtf(dx * dx + dz * dz);
            if (L2 < 0.01f) continue;
            /* further out the road is drawn a little wider and plain, so it stays a steady line
               instead of a row of flickering dashes */
            float hw = r->hw * (1 + 0.5f * L), u0 = L ? 0.3f : 0, u1 = L ? 0.3f : 1;
            if (r->street) { u0 = 0.12f; u1 = 0.4f; }   /* town streets: plain asphalt, no lines */
            float px = dz / L2 * hw, pz = -dx / L2 * hw;   /* to the right of the way it runs */
            R3DVert *v = &rv[nrv];
            v[0] = vtx(bx + r->x0 - px, r->y0 + 0.15f, bz + r->z0 - pz, u0, r->v0, col);
            v[1] = vtx(bx + r->x0 + px, r->y0 + 0.15f, bz + r->z0 + pz, u1, r->v0, col);
            v[2] = vtx(bx + r->x1 + px, r->y1 + 0.15f, bz + r->z1 + pz, u1, r->v1, col);
            v[3] = vtx(bx + r->x1 - px, r->y1 + 0.15f, bz + r->z1 - pz, u0, r->v1, col);
            /* corners in the order a ground quad wants (seen from above), whichever way the road runs */
            uint16_t b = (uint16_t)nrv;
            ri[nri++] = b; ri[nri++] = (uint16_t)(b + 3); ri[nri++] = (uint16_t)(b + 2);
            ri[nri++] = b; ri[nri++] = (uint16_t)(b + 2); ri[nri++] = (uint16_t)(b + 1);
            nrv += 4;
        }
    }
    /* painted on the ground; the graphics chip needn't write its depth again */
    int rfl = R3D_TEX | R3D_DECAL | (r3d_uses_gpu() ? R3D_NO_ZWRITE : 0);
    if (rec) {
        r3d_rec_model_identity(rec, g_ox, 0, g_oz);
        if (nl) r3d_rec_draw(rec, g_tv, CV * CV, g_land, nl / 3, gt, fl);
        if (ns) r3d_rec_draw(rec, g_tv, CV * CV, g_sea, ns / 3, wt, fl);
        if (nri) r3d_rec_draw(rec, rv, nrv, ri, nri / 3, TEX[T_ROAD], rfl);
        return;
    }
    r3d_set_model_identity(g_ox, 0, g_oz);
    if (nl) r3d_draw(g_tv, CV * CV, g_land, nl / 3, gt, fl);
    if (ns) r3d_draw(g_tv, CV * CV, g_sea, ns / 3, wt, fl);
    if (nri) r3d_draw(rv, nrv, ri, nri / 3, TEX[T_ROAD], rfl);
}

static void draw_trees_of(Chunk *c, float range, R3DRec *rec)
{
    const R3DCam *cam = r3d_camera();
    double fx, fz;
    scene_detail_point(&fx, &fz);
    double ox = c->ix * BASE, oz = c->iz * BASE;
    if (rec) r3d_rec_model_identity(rec, ox, 0, oz);
    else r3d_set_model_identity(ox, 0, oz);
    float up[3] = {0, 1, 0};
    uint8_t col[3];
    scene_shade(up, 128, 128, 128, col);
    for (int i = 0; i < c->ntree; i++) {
        Tree *t = &c->tree[i];
        float fdx = (float)(ox + t->x - fx), fdz = (float)(oz + t->z - fz);
        if (fdx * fdx + fdz * fdz > range * range) continue;
        float dx = (float)(ox + t->x - cam->x), dz = (float)(oz + t->z - cam->z);
        float d = sqrtf(dx * dx + dz * dz) + 0.01f;
        /* a flat card that always turns to face the eye */
        float rx = dz / d, rz = -dx / d;
        float h = t->size * (t->kind == 0 ? 1.0f : 0.8f), w = t->kind == 0 ? h * 0.25f : h * 0.5f;
        R3DVert q[4] = {
            vtx(t->x - rx * w, t->y - 0.5f, t->z - rz * w, 0, 1, col),
            vtx(t->x + rx * w, t->y - 0.5f, t->z + rz * w, 1, 1, col),
            vtx(t->x + rx * w, t->y + h, t->z + rz * w, 1, 0, col),
            vtx(t->x - rx * w, t->y + h, t->z - rz * w, 0, 0, col),
        };
        const R3DTex *tt = TEX[t->kind == 0 ? T_TREE_PINE : T_TREE_ROUND];
        if (rec) r3d_rec_quad(rec, &q[0], &q[1], &q[2], &q[3], tt, R3D_TEX | R3D_TWO_SIDED);
        else r3d_quad(&q[0], &q[1], &q[2], &q[3], tt, R3D_TEX | R3D_TWO_SIDED);
    }
}

/* With the graphics chip drawing, the chunks are worked out on all cores at once: this core lists them
   (and builds new ones), the cores record them, then this core sends them in the usual order. */
typedef struct { Chunk *c; int edges, trees; R3DRec rec; } ChunkJob;
#define MAX_JOBS 640
static ChunkJob g_jobs[MAX_JOBS];
static float g_job_time, g_job_range;

static void chunk_job(int i, void *user)
{
    (void)user;
    ChunkJob *j = &g_jobs[i];
    r3d_rec_begin(&j->rec);
    draw_chunk(j->c, j->edges, g_job_time, &j->rec);
    if (j->trees) draw_trees_of(j->c, g_job_range, &j->rec);
    r3d_rec_end(&j->rec);
}

static void run_jobs(void)
{
    if (!g_njobs) return;
    r3d_rec_reset();
    plat_parallel(g_njobs, chunk_job, NULL);
    for (int i = 0; i < g_njobs; i++) r3d_rec_send(&g_jobs[i].rec);
    g_njobs = 0;
}

static int g_levels = 5;

/* the targeting pod's picture: its eye is on the jet but it looks kilometres away, so the fine
   ground, the trees and the airports are laid out around the spot it looks at instead */
static int g_focus;
static double g_fx, g_fz;
static float g_fog_add;

void scene_set_focus(double x, double z, float fog_add)
{
    g_focus = 1; g_fx = x; g_fz = z; g_fog_add = fog_add > 0 ? fog_add : 0;
}

void scene_clear_focus(void) { g_focus = 0; g_fog_add = 0; }

void scene_detail_point(double *x, double *z)
{
    if (g_focus) { *x = g_fx; *z = g_fz; return; }
    const R3DCam *cam = r3d_camera();
    *x = cam->x; *z = cam->z;
}

/* how many rings: more when high up, so the ground reaches the horizon */
static int scene_levels(const SceneOptions *opt, double alt)
{
    int n = opt->view_dist == 0 ? 4 : opt->view_dist == 1 ? 5 : 6;
    double range = BASE * (1 << (n - 1)) * 4;
    double ground = scene_ground(r3d_camera()->x, r3d_camera()->z);
    double h = alt - ground;
    while (n < 9 && range < h * 6) { n++; range *= 2; }
    return n;
}

/* the chunks one frame wants, in drawing order */
typedef struct { int L, edges; int32_t i, j; Chunk *c; int slot; } Want;
#define MAX_WANT 640
static Want g_want[MAX_WANT];

static int list_wanted(const R3DCam *cam)
{
    int n = 0;
    double fx, fz;
    scene_detail_point(&fx, &fz);
    /* draw from the finest ring outward so the near ground fills the depth first */
    for (int L = 0; L < g_levels; L++) {
        double s = BASE * (1 << L);
        int32_t ci = (int32_t)floor(fx / s), cj = (int32_t)floor(fz / s);
        /* this ring is 8 x 8 chunks, made to line up with the next ring's chunks */
        int32_t pi = (int32_t)floor(fx / (2 * s)), pj = (int32_t)floor(fz / (2 * s));
        int32_t i0 = 2 * pi - 4, j0 = 2 * pj - 4;
        int top = L == g_levels - 1;
        for (int32_t j = j0; j < j0 + 8; j++)
            for (int32_t i = i0; i < i0 + 8; i++) {
                if (L > 0 && i >= ci - 2 && i < ci + 2 && j >= cj - 2 && j < cj + 2) continue;  /* finer ring is here */
                int edges = 0;
                if (!top) {
                    if (i == i0) edges |= 1;
                    if (i == i0 + 7) edges |= 2;
                    if (j == j0) edges |= 4;
                    if (j == j0 + 7) edges |= 8;
                }
                /* past the end of the fog every corner would be plain fog colour, the same as the sky
                   below the horizon behind it: in rain and fog most of the far rings are skipped */
                {
                    double dx = fmax(0.0, fmax(i * s - cam->x, cam->x - (i + 1) * s));
                    double dz = fmax(0.0, fmax(j * s - cam->z, cam->z - (j + 1) * s));
                    if (dx * dx + dz * dz > (double)SL.fog_end * SL.fog_end * 1.03) continue;
                }
                if (n >= MAX_WANT) return n;
                Want *w = &g_want[n++];
                w->L = L; w->i = i; w->j = j; w->edges = edges; w->c = NULL;
            }
    }
    return n;
}

/* Arriving somewhere new (a sortie, the title, a jump on the map) needs a couple of hundred new
   chunks in one frame. Instead of one core building them all, every core builds some. */
static Want *g_build[MAX_WANT];
static void build_job(int k, void *user)
{
    (void)user;
    Want *w = g_build[k];
    build_chunk(w->c, w->L, w->i, w->j);
    g_idx[w->slot].used = 1;   /* findable once it is built */
}

static void build_missing(int n)
{
    if (!g_chunks) g_chunks = calloc(CACHE, sizeof(Chunk));
    if (!g_chunks || plat_cores() < 2) return;
    int nb = 0;
    for (int k = 0; k < n; k++) {
        Want *w = &g_want[k];
        uint32_t h = hash32((uint32_t)w->i * 73856093u ^ (uint32_t)w->j * 19349663u ^ (uint32_t)w->L * 83492791u);
        int vi = -1, found = 0;
        for (int p = 0; p < 12; p++) {
            int k = (h + p) & (CACHE - 1);
            ChunkIdx *e = &g_idx[k];
            if (e->used && e->level == w->L && e->ix == w->i && e->iz == w->j) { e->stamp = g_stamp; found = 1; break; }
            if (e->stamp == g_stamp) continue;   /* already wanted or being built this frame */
            if (vi < 0 || !e->used || (g_idx[vi].used && e->stamp < g_idx[vi].stamp)) vi = k;
        }
        if (found || vi < 0) continue;       /* no free slot: get_chunk builds it the usual way */
        ChunkIdx *e = &g_idx[vi];
        e->used = 0;                         /* not findable until it is built */
        e->ix = w->i; e->iz = w->j; e->level = (uint8_t)w->L; e->stamp = g_stamp;
        w->c = &g_chunks[vi];
        w->slot = vi;
        g_build[nb++] = w;
    }
    if (nb == 0) return;
    if (nb < 4) {
        for (int k = 0; k < nb; k++) build_job(k, NULL);
        return;
    }
    r3d_sync();   /* the cores may still be drawing the sky */
    world_cache_freeze(1);
    plat_parallel(nb, build_job, NULL);
    world_cache_freeze(0);
}

static void draw_terrain(const SceneOptions *opt, float time_real)
{
    const R3DCam *cam = r3d_camera();
    g_levels = scene_levels(opt, cam->y);
    g_stamp++;
    g_ox = floor(cam->x / 4096) * 4096;
    g_oz = floor(cam->z / 4096) * 4096;
    float tree_range = opt->trees == 0 ? 0 : opt->trees == 1 ? 900 : 1600;
    int jobs = r3d_rec_ok() || (r3d_rec_reset(), r3d_rec_ok());
    g_njobs = 0;
    g_job_time = time_real;
    g_job_range = tree_range;
    {   /* the towns and roads near the detail point, ready for every core to read */
        double fx, fz;
        scene_detail_point(&fx, &fz);
        towns_frame(fx, fz);
    }
    int n = list_wanted(cam);
    build_missing(n);
    for (int k = 0; k < n; k++) {
        const Want *w = &g_want[k];
        Chunk *c = get_chunk(w->L, w->i, w->j);
        if (!c) continue;
        {   /* wholly outside the view: no need to hand it to a worker core */
            double cs = cell_size(w->L), ox = w->i * BASE * (1 << w->L), oz = w->j * BASE * (1 << w->L);
            if (box_hidden(ox, c->hmin - 1, oz, ox + CR * cs, c->hmax + 1, oz + CR * cs)) continue;
        }
        int trees = w->L == 0 && tree_range > 0;
        if (jobs) {
            if (g_njobs >= MAX_JOBS) run_jobs();
            ChunkJob *jb = &g_jobs[g_njobs++];
            jb->c = c; jb->edges = w->edges; jb->trees = trees;
            continue;
        }
        draw_chunk(c, w->edges, time_real, NULL);
        if (trees) draw_trees_of(c, tree_range, NULL);
    }
    run_jobs();
}

/* ------------------------------------------------------------------ airports */

static const R3DTex *g_tex;
static int g_flags;
static int g_indoor;       /* box(): lit by the lamps inside, not the sun */
static unsigned g_open;    /* 1 << BB_*: buildings you are near enough to walk into (rooms.c draws their walls) */
static int64_t g_open_cell;   /* ... at this airport */

/* a flat rectangle on the ground in airport space (x across, z along) */
static void ground_rect(float x0, float z0, float x1, float z1, float y, float u0, float v0, float u1, float v1, const uint8_t *c)
{
    R3DVert q[4] = {vtx(x0, y, z0, u0, v0, c), vtx(x0, y, z1, u0, v1, c), vtx(x1, y, z1, u1, v1, c), vtx(x1, y, z0, u1, v0, c)};
    r3d_quad(&q[0], &q[1], &q[2], &q[3], g_tex, g_flags);
}

/* a box: x, z are the centre of its floor, sx sz its size, h its height */
static void box(float x, float y, float z, float sx, float h, float sz, int wall_tex, int roof_tex, int r, int g, int b, float tex_m)
{
    float x0 = x - sx / 2, x1 = x + sx / 2, z0 = z - sz / 2, z1 = z + sz / 2, y1 = y + h;
    static const float N[5][3] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    /* face normals are in airport space; turn them into the world for lighting */
    const float *rot = NULL;
    (void)rot;
    float P[5][4][3] = {
        {{x1, y, z0}, {x0, y, z0}, {x0, y1, z0}, {x1, y1, z0}},
        {{x0, y, z1}, {x1, y, z1}, {x1, y1, z1}, {x0, y1, z1}},
        {{x0, y, z0}, {x0, y, z1}, {x0, y1, z1}, {x0, y1, z0}},
        {{x1, y, z1}, {x1, y, z0}, {x1, y1, z0}, {x1, y1, z1}},
        {{x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}},
    };
    float W[5] = {sx, sx, sz, sz, sx};
    for (int f = 0; f < 5; f++) {
        extern float g_ap_rot[9];
        float n[3] = {N[f][0] * g_ap_rot[0] + N[f][1] * g_ap_rot[3] + N[f][2] * g_ap_rot[6],
                      N[f][0] * g_ap_rot[1] + N[f][1] * g_ap_rot[4] + N[f][2] * g_ap_rot[7],
                      N[f][0] * g_ap_rot[2] + N[f][1] * g_ap_rot[5] + N[f][2] * g_ap_rot[8]};
        int t = f == 4 ? roof_tex : wall_tex;
        uint8_t c[3];
        if (g_indoor) {
            /* lit by the lamps inside: the same day and night, tops brightest */
            float k = f == 4 ? 1.0f : f < 2 ? 0.86f : 0.74f;
            int rr = t >= 0 ? 128 : r, gg = t >= 0 ? 128 : g, bb = t >= 0 ? 128 : b;
            c[0] = (uint8_t)fminf(255, rr * k); c[1] = (uint8_t)fminf(255, gg * k); c[2] = (uint8_t)fminf(255, bb * k);
        } else if (t >= 0) scene_shade(n, 128, 128, 128, c);
        else scene_shade(n, r, g, b, c);
        float us = W[f] / tex_m, vs = f == 4 ? sz / tex_m : h / tex_m;
        if (t == T_TERMINAL || t == T_TOWER_CAB) vs = 1;
        R3DVert q[4] = {
            vtx(P[f][0][0], P[f][0][1], P[f][0][2], 0, vs, c), vtx(P[f][1][0], P[f][1][1], P[f][1][2], us, vs, c),
            vtx(P[f][2][0], P[f][2][1], P[f][2][2], us, 0, c), vtx(P[f][3][0], P[f][3][1], P[f][3][2], 0, 0, c),
        };
        r3d_quad(&q[0], &q[1], &q[2], &q[3], t >= 0 ? TEX[t] : NULL, t >= 0 ? R3D_TEX : 0);
    }
}

float g_ap_rot[9];

/* ---- for rooms.c: the buildings you can walk into are drawn there, wall by wall ---- */
void scene_open_buildings(int64_t cell, unsigned mask) { g_open_cell = cell; g_open = mask; }
static unsigned open_at(const Airport *a) { return a->cell == g_open_cell ? g_open : 0; }

void scene_airport_frame(const Airport *a)
{
    rot_from_hpb(g_ap_rot, a->hdg, 0, 0);
    r3d_set_model(a->x, a->elev, a->z, g_ap_rot, 1);
}

void scene_box(float across, float y, float along, float wide, float h, float len, int wall_tex, int roof_tex, u32 col, float tex_m, int indoor)
{
    g_indoor = indoor;
    box(across, y, along, wide, h, len, wall_tex, roof_tex, COL_R(col), (int)((col >> 8) & 255u), (int)((col >> 16) & 255u), tex_m);
    g_indoor = 0;
}

void scene_flat(float x0, float z0, float x1, float z1, float y, u32 col, int down)
{
    uint8_t c[3] = {(uint8_t)COL_R(col), (uint8_t)((col >> 8) & 255u), (uint8_t)((col >> 16) & 255u)};
    if (down) {
        R3DVert q[4] = {vtx(x0, y, z0, 0, 0, c), vtx(x1, y, z0, 0, 0, c), vtx(x1, y, z1, 0, 0, c), vtx(x0, y, z1, 0, 0, c)};
        r3d_quad(&q[0], &q[1], &q[2], &q[3], NULL, 0);
    } else {
        R3DVert q[4] = {vtx(x0, y, z0, 0, 0, c), vtx(x0, y, z1, 0, 0, c), vtx(x1, y, z1, 0, 0, c), vtx(x1, y, z0, 0, 0, c)};
        r3d_quad(&q[0], &q[1], &q[2], &q[3], NULL, R3D_DECAL);
    }
}

static void light_dot(float x, float y, float z, float s, int r, int g, int b)
{
    uint8_t c[3] = {(uint8_t)r, (uint8_t)g, (uint8_t)b};
    R3DVert q[4] = {vtx(x - s, y, z, 0, 0, c), vtx(x, y + s, z, 0, 0, c), vtx(x + s, y, z, 0, 0, c), vtx(x, y - s, z, 0, 0, c)};
    R3DVert p[4] = {vtx(x, y, z - s, 0, 0, c), vtx(x, y + s, z, 0, 0, c), vtx(x, y, z + s, 0, 0, c), vtx(x, y - s, z, 0, 0, c)};
    r3d_quad(&q[0], &q[1], &q[2], &q[3], NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE | R3D_NO_FOG);
    r3d_quad(&p[0], &p[1], &p[2], &p[3], NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE | R3D_NO_FOG);
}

/* the base's car: an olive pickup a bit over 4 m long, made of boxes */
void scene_draw_car(const CarPose *c)
{
    float rot[9];
    rot_from_hpb(rot, c->yaw, c->pitch, c->roll);
    memcpy(g_ap_rot, rot, sizeof rot);
    r3d_set_model(c->x, c->y, c->z, rot, 1);
    const int R = 86, Gc = 96, Bc = 62;
    box(0, 0.38f, -0.05f, 1.8f, 0.5f, 4.3f, -1, -1, R, Gc, Bc, 4);          /* body */
    box(0, 0.88f, 1.35f, 1.76f, 0.22f, 1.5f, -1, -1, R + 6, Gc + 6, Bc + 4, 4);  /* hood */
    box(0, 0.88f, 2.12f, 1.7f, 0.14f, 0.06f, -1, -1, 40, 40, 40, 4);         /* grille */
    box(0, 0.88f, -1.45f, 1.8f, 0.32f, 1.35f, -1, -1, R - 8, Gc - 8, Bc - 6, 4); /* bed */
    box(0, 0.88f, 0.12f, 1.8f, 0.2f, 1.1f, -1, -1, R, Gc, Bc, 4);           /* doors, low and open */
    for (int s = -1; s <= 1; s += 2) {
        box(s * 0.84f, 1.08f, 0.62f, 0.07f, 0.84f, 0.07f, -1, -1, 50, 54, 40, 4);   /* windscreen frame */
        box(s * 0.84f, 1.08f, -0.8f, 0.07f, 0.84f, 0.07f, -1, -1, 50, 54, 40, 4);   /* roll bar */
        box(s * 0.84f, 1.92f, -0.09f, 0.07f, 0.06f, 1.42f, -1, -1, 50, 54, 40, 4);
    }
    box(0, 1.88f, 0.62f, 1.75f, 0.07f, 0.07f, -1, -1, 50, 54, 40, 4);
    box(0, 1.88f, -0.8f, 1.75f, 0.07f, 0.07f, -1, -1, 50, 54, 40, 4);
    for (int s = -1; s <= 1; s += 2) {
        box(s * 0.42f, 0.88f, -0.3f, 0.55f, 0.16f, 0.5f, -1, -1, 52, 48, 40, 4);   /* seat */
        box(s * 0.42f, 0.88f, -0.6f, 0.55f, 0.72f, 0.12f, -1, -1, 52, 48, 40, 4);  /* seat back */
    }
    box(0, 0.88f, 0.45f, 1.7f, 0.3f, 0.25f, -1, -1, 46, 46, 44, 4);           /* dashboard */
    box(-0.42f, 1.12f, 0.24f, 0.36f, 0.32f, 0.04f, -1, -1, 24, 24, 24, 4);   /* steering wheel */
    if (c->driver) {   /* the pilot at the wheel, seen from outside */
        box(-0.42f, 1.04f, -0.36f, 0.42f, 0.55f, 0.26f, -1, -1, 80, 90, 70, 4);
        box(-0.42f, 1.59f, -0.34f, 0.22f, 0.25f, 0.22f, -1, -1, 200, 160, 130, 4);
    }
    /* wheels: the front pair turns with the steering */
    for (int i = 0; i < 4; i++) {
        float wx = i & 1 ? 0.88f : -0.88f, wz = i < 2 ? 1.38f : -1.38f;
        float wr[9];
        rot_from_hpb(wr, c->yaw + (i < 2 ? c->steer : 0), c->pitch, c->roll);
        memcpy(g_ap_rot, wr, sizeof wr);
        double px = c->x + rot[0] * wx + rot[3] * 0.36f + rot[6] * wz;
        double py = c->y + rot[1] * wx + rot[4] * 0.36f + rot[7] * wz;
        double pz = c->z + rot[2] * wx + rot[5] * 0.36f + rot[8] * wz;
        r3d_set_model(px, py, pz, wr, 1);
        box(0, -0.36f, 0, 0.3f, 0.72f, 0.72f, -1, -1, 26, 26, 26, 4);
        box(0, -0.12f, 0, 0.32f, 0.24f, 0.24f, -1, -1, 90, 92, 80, 4);
    }
    if (c->lights && SL.night > 0.25f) {
        r3d_set_model(c->x, c->y, c->z, rot, 1);
        int k = (int)(230 * SL.night);
        light_dot(-0.62f, 0.78f, 2.18f, 0.2f, k, k, k * 9 / 10);
        light_dot(0.62f, 0.78f, 2.18f, 0.2f, k, k, k * 9 / 10);
        light_dot(-0.7f, 0.72f, -2.22f, 0.1f, k, k / 8, k / 8);
        light_dot(0.7f, 0.72f, -2.22f, 0.1f, k, k / 8, k / 8);
    }
}

/* the main base past the apron: a road, a paved square, the ops building, barracks, a mess hall,
 * the motor pool, a water tower and the flag. Plain boxes, a few dozen triangles in all. */
static void draw_base(const Airport *a, float dist, const SceneOptions *opt)
{
    float up[3] = {0, 1, 0};
    uint8_t c128[3];
    scene_shade(up, 128, 128, 128, c128);
    double rd[4], sq[4];
    airport_base_road(a, rd);
    airport_base_square(a, sq);
    g_tex = TEX[T_APRON]; g_flags = R3D_TEX | R3D_DECAL;
    ground_rect((float)rd[2], (float)rd[0], (float)rd[3], (float)rd[1], 0.1f, 0, 0, (float)(rd[3] - rd[2]) / 32, (float)(rd[1] - rd[0]) / 32, c128);
    for (float z = (float)sq[0]; z < (float)sq[1]; z += 110)
        ground_rect((float)sq[2], z, (float)sq[3], fminf(z + 110, (float)sq[1]), 0.1f, 0, 0, (float)(sq[3] - sq[2]) / 32, fminf(110, (float)sq[1] - z) / 32, c128);
    if (dist > 4500) return;
    AirportBuilding b[16];
    int n = airport_buildings(a, b, 16);
    int k = (int)(180 * SL.night);
    for (int i = 0; i < n; i++) {
        float x = b[i].across, z = b[i].along, w = b[i].wide, l = b[i].len, h = b[i].h;
        switch (b[i].kind) {
        case BB_HQ:
            if (!(open_at(a) & (1u << BB_HQ))) box(x, 0, z, w, h, l, T_BRICK, T_ROOF, 0, 0, 0, 4);
            break;
        case BB_HQ_PORCH:   /* a roof on two posts over the door */
            box(x - w / 2 + 0.2f, 0, z - l / 2 + 0.2f, 0.25f, h, 0.25f, -1, -1, 70, 72, 60, 4);
            box(x - w / 2 + 0.2f, 0, z + l / 2 - 0.2f, 0.25f, h, 0.25f, -1, -1, 70, 72, 60, 4);
            box(x - 0.1f, h, z, w + 0.4f, 0.3f, l + 1, -1, -1, 150, 150, 140, 4);
            if (opt->lights && SL.night > 0.3f) light_dot(x - w / 2 - 0.3f, h - 0.3f, z, 0.4f, k, k * 8 / 10, k / 2);
            break;
        case BB_BARRACKS:
        case BB_BARRACKS_B:
            if (b[i].kind == BB_BARRACKS_B || !(open_at(a) & (1u << BB_BARRACKS))) box(x, 0, z, w, h, l, -1, -1, 186, 168, 126, 4);
            box(x, h, z, w + 0.6f, 0.5f, l + 0.6f, -1, -1, 88, 84, 76, 4);
            if (opt->lights && SL.night > 0.3f) light_dot(x, h - 1.4f, z + (z < sq[0] + 110 ? l / 2 + 0.3f : -l / 2 - 0.3f), 0.5f, k, k * 8 / 10, k / 2);
            break;
        case BB_MESS:
            if (!(open_at(a) & (1u << BB_MESS))) box(x, 0, z, w, h, l, -1, -1, 196, 186, 160, 4);
            box(x, h, z, w + 0.6f, 0.5f, l + 0.6f, -1, -1, 120, 60, 50, 4);
            break;
        case BB_STORE:
            if (!(open_at(a) & (1u << BB_STORE))) box(x, 0, z, w, h, l, -1, -1, 168, 178, 186, 4);
            box(x, h, z, w + 0.6f, 0.4f, l + 0.6f, -1, -1, 70, 80, 96, 4);
            /* the sign over the door: a blue board with a red and a white band */
            box(x - w / 2 - 0.06f, 3.05f, z, 0.12f, 1.0f, 5.0f, -1, -1, 36, 64, 140, 4);
            box(x - w / 2 - 0.14f, 3.25f, z, 0.06f, 0.18f, 4.4f, -1, -1, 230, 230, 224, 4);
            box(x - w / 2 - 0.14f, 3.55f, z, 0.06f, 0.18f, 4.4f, -1, -1, 190, 40, 36, 4);
            if (opt->lights && SL.night > 0.3f) light_dot(x - w / 2 - 0.5f, 2.9f, z, 0.45f, k, k * 8 / 10, k / 2);
            break;
        case BB_MOTOR_POOL:
            box(x, 0, z, w, h, l, T_HANGAR, T_ROOF, 0, 0, 0, 8);
            break;
        case BB_WATER_TOWER:
            box(x, 0, z, 1.2f, h - 5, 1.2f, -1, -1, 110, 110, 104, 4);
            box(x, h - 5, z, w, 5, l, -1, -1, 200, 200, 190, 6);
            break;
        case BB_FLAGPOLE:
            box(x, 0, z, 0.25f, h, 0.25f, -1, -1, 220, 220, 220, 4);
            box(x, h - 2.2f, z + 1.1f, 0.08f, 1.4f, 2.2f, -1, -1, 40, 90, 170, 4);
            break;
        default: break;
        }
    }
}

static void draw_airport(const Airport *a, float dist, const SceneOptions *opt)
{
    rot_from_hpb(g_ap_rot, a->hdg, 0, 0);
    r3d_set_model(a->x, a->elev, a->z, g_ap_rot, 1);
    float up[3] = {0, 1, 0};
    uint8_t c128[3];
    scene_shade(up, 128, 128, 128, c128);
    float L = (float)a->len, W = (float)a->width;
    /* runway */
    if (a->size == AP_STRIP) {
        uint8_t dirt[3];
        scene_shade(up, 110, 100, 72, dirt);
        g_tex = TEX[T_GROUND]; g_flags = R3D_TEX | R3D_DECAL;
        for (float z = -L / 2; z < L / 2; z += 60)
            ground_rect(-W / 2, z, W / 2, fminf(z + 60, L / 2), 0.08f, 0, 0, W / 64, 60 / 64.0f, dirt);
    } else {
        g_tex = TEX[T_RUNWAY]; g_flags = R3D_TEX | R3D_DECAL;
        float ends = 70;
        for (float z = -L / 2 + ends; z < L / 2 - ends; z += 60)
            ground_rect(-W / 2, z, W / 2, fminf(z + 60, L / 2 - ends), 0.12f, 0, 0, 1, fminf(60, L / 2 - ends - z) / 60, c128);
        /* both ends: stripes then the number */
        int num = (int)floorf(a->hdg * 57.29578f / 10 + 0.5f);
        num = ((num - 1) % 36 + 36) % 36 + 1;
        int num2 = (num + 17) % 36 + 1;
        g_tex = TEX[T_PIANO];
        ground_rect(-W / 2, -L / 2, W / 2, -L / 2 + 30, 0.12f, 0, 0, 1, 1, c128);
        ground_rect(W / 2, L / 2, -W / 2, L / 2 - 30, 0.12f, 0, 0, 1, 1, c128);
        g_tex = tex_runway_number(num);
        ground_rect(-W / 2, -L / 2 + 30, W / 2, -L / 2 + ends, 0.12f, 0, 0, 1, 1, c128);
        g_tex = tex_runway_number(num2);
        ground_rect(W / 2, L / 2 - 30, -W / 2, L / 2 - ends, 0.12f, 0, 0, 1, 1, c128);
    }
    /* apron */
    float far = (float)airport_apron_far(a), alen = (float)airport_apron_len(a);
    g_tex = TEX[T_APRON]; g_flags = R3D_TEX | R3D_DECAL;
    uint8_t pad[3] = {c128[0], c128[1], c128[2]};
    if (fob_is(a)) { g_tex = TEX[T_GROUND]; scene_shade(up, 118, 108, 80, pad); }   /* the forward strip's pad is packed dirt */
    float az0 = -L / 2 + 20, az1 = -L / 2 + alen;
    for (float z = az0; z < az1; z += 64)
        ground_rect(W / 2 + 12, z, far, fminf(z + 64, az1), 0.1f, 0, 0, (far - W / 2 - 12) / 32, fminf(64, az1 - z) / 32, pad);
    /* the main base's taxiway: a lane beside the runway with turn-offs (traffic.c taxis the other jets along it) */
    if (airport_has_base(a) && !fob_is(a)) {
        float t0 = W / 2 + 30, t1 = W / 2 + 50;
        for (float z = az1; z < L / 2 - 60; z += 64)
            ground_rect(t0, z, t1, fminf(z + 64, L / 2 - 60), 0.1f, 0, 0, (t1 - t0) / 32, fminf(64, L / 2 - 60 - z) / 32, pad);
        float ex[6];
        int n = traffic_exits(L, ex, 6);
        for (int i = 0; i < n; i++) {
            float w = i == 0 || i == n - 1 ? 45 : 30;
            ground_rect(W / 2, ex[i] - w, t0 + 1, ex[i] + w, 0.1f, 0, 0, (t0 + 1 - W / 2) / 32, 2 * w / 32, pad);
        }
        /* the two Black Hawk pads (flyers.c): a dark square with a white edge and a white H */
        const R3DTex *keep_tex = g_tex;
        int keep_flags = g_flags;
        g_tex = NULL; g_flags = R3D_DECAL;
        uint8_t dk[3], wh[3];
        scene_shade(up, 70, 72, 70, dk);
        scene_shade(up, 225, 225, 215, wh);
        for (int k = 0; k < 2; k++) {
            double pal, pac;
            flyers_pad(k, &pal, &pac);
            float x = (float)pac, z = (float)pal;
            ground_rect(x - 11, z - 11, x + 11, z + 11, 0.12f, 0, 0, 1, 1, wh);
            ground_rect(x - 10, z - 10, x + 10, z + 10, 0.13f, 0, 0, 1, 1, dk);
            ground_rect(x - 4, z - 5, x - 2.6f, z + 5, 0.14f, 0, 0, 1, 1, wh);
            ground_rect(x + 2.6f, z - 5, x + 4, z + 5, 0.14f, 0, 0, 1, 1, wh);
            ground_rect(x - 2.6f, z - 0.7f, x + 2.6f, z + 0.7f, 0.14f, 0, 0, 1, 1, wh);
        }
        g_tex = keep_tex; g_flags = keep_flags;
    }
    /* runway lights at night (seen from far away too) */
    if (opt->lights && SL.night > 0.3f && a->size != AP_STRIP) {
        int k = (int)(200 * SL.night);
        for (float z = -L / 2; z <= L / 2 + 0.1f; z += 60) {
            light_dot(-W / 2 - 1, 0.6f, z, 1.0f, k, k, k * 9 / 10);
            light_dot(W / 2 + 1, 0.6f, z, 1.0f, k, k, k * 9 / 10);
        }
        for (float x = -W / 2; x <= W / 2; x += 6) {
            light_dot(x, 0.6f, -L / 2 - 2, 1.0f, k / 5, k, k / 4);
            light_dot(x, 0.6f, L / 2 + 2, 1.0f, k, k / 6, k / 6);
        }
    }
    if (dist > 7000) return;
    /* buildings */
    AirportSpot t = airport_spot_terminal(a), h = airport_spot_hangar(a), tw = airport_spot_tower(a), f = airport_spot_fuel(a);
    float tl = a->size == AP_STRIP ? 18 : a->size == AP_REGIONAL ? 70 : 140;
    float th = a->size == AP_STRIP ? 4 : a->size == AP_REGIONAL ? 9 : 14;
    float td = a->size == AP_STRIP ? 10 : 30;
    box((float)t.across + td / 2 - 6, 0, (float)t.along, td, th, tl, a->size == AP_STRIP ? T_BRICK : T_TERMINAL, T_ROOF, 0, 0, 0, a->size == AP_STRIP ? 4 : 16);
    float hs = a->size == AP_STRIP ? 18 : 40;
    if (!(open_at(a) & (1u << BB_HANGAR))) box((float)h.across, 0, (float)h.along, hs * 0.8f, hs * 0.35f, hs, T_HANGAR, T_ROOF, 0, 0, 0, 8);
    if (a->size != AP_STRIP) {
        float tht = a->size == AP_REGIONAL ? 18 : 32;
        box((float)tw.across, 0, (float)tw.along, 5, tht, 5, -1, -1, 190, 188, 180, 8);
        box((float)tw.across, tht, (float)tw.along, 9, 4, 9, T_TOWER_CAB, T_ROOF, 0, 0, 0, 9);
        box((float)tw.across, tht + 4, (float)tw.along, 10, 0.6f, 10, -1, -1, 80, 80, 85, 8);
    }
    /* fuel: a small hut and a tank */
    box((float)f.across + 14, 0, (float)f.along, 5, 3, 4, T_BRICK, T_ROOF, 0, 0, 0, 4);
    box((float)f.across + 14, 0, (float)f.along + 8, 4, 3.5f, 9, -1, -1, 220, 60, 50, 4);
    if (airport_has_base(a)) draw_base(a, dist, opt);
    /* windsock pole */
    box(-W / 2 - 25, 0, -L / 2 + 150, 0.3f, 6, 0.3f, -1, -1, 200, 200, 200, 4);
    box(-W / 2 - 25, 5.2f, -L / 2 + 151.5f, 0.9f, 0.9f, 3, -1, -1, 255, 120, 30, 4);
    if (opt->lights && SL.night > 0.3f) {
        int k = (int)(180 * SL.night);
        light_dot((float)t.across - 7, th + 1, (float)t.along - tl / 3, 2, k, k * 8 / 10, k / 2);
        light_dot((float)t.across - 7, th + 1, (float)t.along + tl / 3, 2, k, k * 8 / 10, k / 2);
        light_dot((float)h.across - hs * 0.4f - 1, hs * 0.35f, (float)h.along, 2, k, k * 8 / 10, k / 2);
    }
}

static void draw_airports(const SceneOptions *opt)
{
    const R3DCam *cam = r3d_camera();
    double range = opt->view_dist == 0 ? 12000 : opt->view_dist == 1 ? 22000 : 34000;
    Airport list[24];
    double fx, fz;
    scene_detail_point(&fx, &fz);
    int n = airport_list(fx, fz, range, list, 24);
    for (int i = 0; i < n; i++) {
        const Airport *a = &list[i];
        float d = (float)world_dist(fx, fz, a->x, a->z);
        float ext = (float)(a->len * 0.5 + 400);
        if ((float)world_dist(cam->x, cam->z, a->x, a->z) - ext > SL.fog_end * 1.02f) continue;   /* lost in the fog */
        if (box_hidden(a->x - ext, a->elev - 5, a->z - ext, a->x + ext, a->elev + 50, a->z + ext)) continue;
        draw_airport(a, d, opt);
    }
}

/* ------------------------------------------------------------------ towns */

/* the colours of walls and roofs (towns.h numbers them) */
static const uint8_t WALLS[8][3] = {{222, 210, 176}, {232, 228, 218}, {178, 176, 168}, {162, 92, 70},
                                    {214, 194, 134}, {172, 184, 192}, {150, 62, 48}, {198, 172, 130}};
static const uint8_t ROOFS[5][3] = {{168, 74, 52}, {80, 82, 92}, {114, 80, 60}, {98, 108, 96}, {150, 148, 140}};
static const uint8_t BLOCKS[4][3] = {{134, 132, 128}, {150, 136, 112}, {116, 130, 146}, {150, 110, 96}};

#define TV_MAX 3000
typedef struct { R3DVert v[TV_MAX]; uint16_t i[TV_MAX * 3 / 2]; int nv, ni; const R3DTex *tex; int flags; } TownBuf;
static TownBuf g_tb[2];   /* plain walls and roofs; textured city blocks */

static void tb_flush(TownBuf *b)
{
    if (b->ni) r3d_draw(b->v, b->nv, b->i, b->ni / 3, b->tex, b->flags);
    b->nv = b->ni = 0;
}

/* where the building's own frame is: (across, up, along) from its middle, turned by its yaw */
typedef struct { float x, y, z, s, c; float ex, ey, ez; } BFrame;   /* ex..ez: the eye in the building's frame */

static void bf_point(const BFrame *f, float ac, float y, float al, float *o)
{
    o[0] = f->x + f->c * ac + f->s * al;
    o[1] = f->y + y;
    o[2] = f->z - f->s * ac + f->c * al;
}

/* a face given as in box(): corners clockwise seen from outside; n is its outward direction in the
 * building's frame. Only faces turned toward the eye are sent */
static void tb_face(TownBuf *b, const BFrame *f, const float P[][3], int np, const float *n, const uint8_t *rgb, float us, float vs, int textured)
{
    if (b->nv + 4 > TV_MAX || b->ni + 6 > TV_MAX * 3 / 2) tb_flush(b);
    float wn[3] = {f->c * n[0] + f->s * n[2], n[1], -f->s * n[0] + f->c * n[2]};
    uint8_t c[3];
    if (textured) { scene_shade(wn, rgb[0], rgb[1], rgb[2], c); }
    else scene_shade(wn, rgb[0], rgb[1], rgb[2], c);
    static const float UV[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    int base = b->nv;
    for (int k = 0; k < np; k++) {
        float o[3];
        bf_point(f, P[k][0], P[k][1], P[k][2], o);
        b->v[b->nv++] = vtx(o[0], o[1], o[2], UV[k][0] * us, UV[k][1] * vs, c);
    }
    for (int k = 1; k + 1 < np; k++) {
        b->i[b->ni++] = (uint16_t)base; b->i[b->ni++] = (uint16_t)(base + k); b->i[b->ni++] = (uint16_t)(base + k + 1);
    }
}

/* a box with its floor's middle at (ac, y0, al) in the building's frame; top: draw the lid */
static void tb_box(TownBuf *b, const BFrame *f, float ac, float y0, float al, float w, float h, float l, const uint8_t *wall, const uint8_t *lid, int top, float tex_m)
{
    float x0 = ac - w / 2, x1 = ac + w / 2, z0 = al - l / 2, z1 = al + l / 2, y1 = y0 + h;
    int textured = b->tex != NULL;
    float vs = textured ? h / tex_m : 1;
    if (f->ez < z0) { float P[4][3] = {{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}; float n[3] = {0, 0, -1}; tb_face(b, f, P, 4, n, wall, textured ? w / tex_m : 1, vs, textured); }
    if (f->ez > z1) { float P[4][3] = {{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}; float n[3] = {0, 0, 1}; tb_face(b, f, P, 4, n, wall, textured ? w / tex_m : 1, vs, textured); }
    if (f->ex < x0) { float P[4][3] = {{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}; float n[3] = {-1, 0, 0}; tb_face(b, f, P, 4, n, wall, textured ? l / tex_m : 1, vs, textured); }
    if (f->ex > x1) { float P[4][3] = {{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}; float n[3] = {1, 0, 0}; tb_face(b, f, P, 4, n, wall, textured ? l / tex_m : 1, vs, textured); }
    if (top && f->ey > y1) {
        float P[4][3] = {{x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}};
        float n[3] = {0, 1, 0};
        tb_face(&g_tb[0], f, P, 4, n, lid, 1, 1, 0);   /* lids are plain colour */
    }
}

/* a pitched roof over a box of w x l whose walls are h high: two slopes and two gable ends */
static void tb_roof(TownBuf *b, const BFrame *f, float w, float h, float l, float roof, const uint8_t *wall, const uint8_t *tile)
{
    float o = 0.35f, x0 = -w / 2 - o, x1 = w / 2 + o, z0 = -l / 2 - o, z1 = l / 2 + o, y1 = h + roof, hw = w / 2 + o;
    float k = 1 / sqrtf(roof * roof + hw * hw);
    if (roof * (f->ex - x1) + hw * (f->ey - h) > 0) {
        float P[4][3] = {{x1, h, z1}, {x1, h, z0}, {0, y1, z0}, {0, y1, z1}};
        float n[3] = {roof * k, hw * k, 0};
        tb_face(b, f, P, 4, n, tile, 1, 1, 0);
    }
    if (roof * (-f->ex + x0) + hw * (f->ey - h) > 0) {
        float P[4][3] = {{x0, h, z0}, {x0, h, z1}, {0, y1, z1}, {0, y1, z0}};
        float n[3] = {-roof * k, hw * k, 0};
        tb_face(b, f, P, 4, n, tile, 1, 1, 0);
    }
    if (f->ez < -l / 2) { float P[3][3] = {{w / 2, h, -l / 2}, {-w / 2, h, -l / 2}, {0, y1 - 0.2f, -l / 2}}; float n[3] = {0, 0, -1}; tb_face(b, f, P, 3, n, wall, 1, 1, 0); }
    if (f->ez > l / 2) { float P[3][3] = {{-w / 2, h, l / 2}, {w / 2, h, l / 2}, {0, y1 - 0.2f, l / 2}}; float n[3] = {0, 0, 1}; tb_face(b, f, P, 3, n, wall, 1, 1, 0); }
    (void)z0; (void)z1;
}

/* a four-sided spire on a square of half size a, from y0 up to y1 */
static void tb_spire(TownBuf *b, const BFrame *f, float ac, float al, float a, float y0, float y1, const uint8_t *col)
{
    float x0 = ac - a, x1 = ac + a, z0 = al - a, z1 = al + a;
    float t[3] = {ac, y1, al};
    float hh = y1 - y0, k = 1 / sqrtf(hh * hh + a * a);
    float P0[3][3] = {{x1, y0, z0}, {x0, y0, z0}, {t[0], t[1], t[2]}};
    float P1[3][3] = {{x0, y0, z1}, {x1, y0, z1}, {t[0], t[1], t[2]}};
    float P2[3][3] = {{x0, y0, z0}, {x0, y0, z1}, {t[0], t[1], t[2]}};
    float P3[3][3] = {{x1, y0, z1}, {x1, y0, z0}, {t[0], t[1], t[2]}};
    float n0[3] = {0, a * k, -hh * k}, n1[3] = {0, a * k, hh * k}, n2[3] = {-hh * k, a * k, 0}, n3[3] = {hh * k, a * k, 0};
    if (f->ez < z0 || f->ey > y0) tb_face(b, f, P0, 3, n0, col, 1, 1, 0);
    if (f->ez > z1 || f->ey > y0) tb_face(b, f, P1, 3, n1, col, 1, 1, 0);
    if (f->ex < x0 || f->ey > y0) tb_face(b, f, P2, 3, n2, col, 1, 1, 0);
    if (f->ex > x1 || f->ey > y0) tb_face(b, f, P3, 3, n3, col, 1, 1, 0);
}

static int g_town_stat;   /* buildings drawn in the last frame (for the tests) */
int scene_town_buildings_drawn(void) { return g_town_stat; }

static void draw_town(const Town *t, const SceneOptions *opt)
{
    const R3DCam *cam = r3d_camera();
    int nb;
    const TownBuilding *bl = town_buildings(t, &nb);
    float fog = SL.fog_end * 1.02f;
    r3d_set_model_identity(t->x, 0, t->z);
    float ex = (float)(cam->x - t->x), ey = (float)cam->y, ez = (float)(cam->z - t->z);
    for (int i = 0; i < nb; i++) {
        const TownBuilding *b = &bl[i];
        float dx = ex - b->x, dz = ez - b->z, d = sqrtf(dx * dx + dz * dz);
        float lim = b->kind == TB_BLOCK ? 11000 : b->kind == TB_CHURCH || b->kind == TB_WATER_TOWER ? 7500 : b->kind == TB_SHOP ? 4500 : 3500;
        if (d > lim || d > fog) continue;
        float top = b->h + b->roof + (b->kind == TB_CHURCH ? 20 : 0);
        float rad = 0.5f * (b->w + b->l) + 4;
        if (box_hidden(t->x + b->x - rad, b->y, t->z + b->z - rad, t->x + b->x + rad, b->y + top + 6, t->z + b->z + rad)) continue;
        g_town_stat++;
        BFrame f;
        f.x = b->x; f.y = b->y; f.z = b->z; f.s = sinf(b->yaw); f.c = cosf(b->yaw);
        /* the eye in the building's frame */
        {
            float rx = ex - b->x, rz = ez - b->z;
            f.ex = f.c * rx - f.s * rz;
            f.ez = f.s * rx + f.c * rz;
            f.ey = ey - b->y;
        }
        int near = d < 1500;
        const uint8_t *wall = WALLS[b->wall & 7], *roof = ROOFS[b->top < 5 ? b->top : 0];
        switch (b->kind) {
        case TB_BLOCK:
            tb_box(&g_tb[1], &f, 0, 0, 0, b->w, b->h, b->l, BLOCKS[b->wall & 3], ROOFS[4], 1, 7.0f);
            if (near && b->h > 25) tb_box(&g_tb[0], &f, b->w * 0.15f, b->h, -b->l * 0.1f, b->w * 0.3f, 3.5f, b->l * 0.3f, ROOFS[4], ROOFS[1], 1, 4);   /* the lift house on the roof */
            break;
        case TB_WATER_TOWER:
            if (near) {
                tb_box(&g_tb[0], &f, 0, 0, 0, 1.4f, b->h - 6, 1.4f, WALLS[2], WALLS[2], 0, 4);
                tb_box(&g_tb[0], &f, 0, b->h - 6, 0, b->w, 6, b->l, WALLS[1], ROOFS[1], 1, 4);
            } else tb_box(&g_tb[0], &f, 0, b->h - 6, 0, b->w, 6, b->l, WALLS[1], ROOFS[1], 1, 4);
            break;
        case TB_CHURCH: {
            /* the nave, and a square tower with a spire at its front end */
            float tw = 4.6f, th = b->h + 9, tz = -b->l / 2 - tw / 2 + 0.6f;
            tb_box(&g_tb[0], &f, 0, 0, 0, b->w, b->h, b->l, wall, roof, !near, 4);
            if (near) tb_roof(&g_tb[0], &f, b->w, b->h, b->l, b->roof, wall, roof);
            tb_box(&g_tb[0], &f, 0, 0, tz, tw, th, tw, wall, roof, !near, 4);
            if (near) tb_spire(&g_tb[0], &f, 0, tz, tw / 2 + 0.2f, th, th + 11, ROOFS[1]);
            break;
        }
        default:
            if (near && b->roof > 0) {
                tb_box(&g_tb[0], &f, 0, 0, 0, b->w, b->h, b->l, wall, roof, 0, 4);
                tb_roof(&g_tb[0], &f, b->w, b->h, b->l, b->roof, wall, roof);
            } else {
                tb_box(&g_tb[0], &f, 0, 0, 0, b->w, b->h + b->roof * 0.5f, b->l, wall, b->roof > 0 ? roof : ROOFS[4], 1, 4);
            }
            break;
        }
    }
    tb_flush(&g_tb[0]);
    tb_flush(&g_tb[1]);
    /* night: porch lights, street lamps and lit windows; they grow with distance so a town stays a
       glow of dots from far away */
    if (opt->lights && SL.night > 0.3f) {
        int nl;
        const TownLight *L = town_lights(t, &nl);
        int k = (int)(220 * SL.night);
        float rx = cam->right[0], rz = cam->right[2], ux = cam->up[0], uy = cam->up[1], uz = cam->up[2];
        for (int i = 0; i < nl; i++) {
            float dx = L[i].x - ex, dy = L[i].y - ey, dz = L[i].z - ez;
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d > 12000 || d > fog) continue;
            float fade = 1 - d / fog;
            float sz = fmaxf(0.45f, d * 0.0021f);
            uint8_t c[3] = {(uint8_t)(k * fade), (uint8_t)(k * fade * 0.78f), (uint8_t)(k * fade * 0.45f)};
            R3DVert q[4] = {
                vtx(L[i].x - rx * sz - ux * sz, L[i].y - uy * sz, L[i].z - rz * sz - uz * sz, 0, 0, c),
                vtx(L[i].x + rx * sz - ux * sz, L[i].y - uy * sz, L[i].z + rz * sz - uz * sz, 0, 0, c),
                vtx(L[i].x + rx * sz + ux * sz, L[i].y + uy * sz, L[i].z + rz * sz + uz * sz, 0, 0, c),
                vtx(L[i].x - rx * sz + ux * sz, L[i].y + uy * sz, L[i].z - rz * sz + uz * sz, 0, 0, c),
            };
            r3d_quad(&q[0], &q[1], &q[2], &q[3], NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE | R3D_NO_FOG);
        }
    }
}

static void draw_towns(const SceneOptions *opt)
{
    g_town_stat = 0;
    g_tb[0].tex = NULL; g_tb[0].flags = 0;
    g_tb[1].tex = TEX[T_BLOCK]; g_tb[1].flags = R3D_TEX;
    int n;
    const Town *list = towns_window(&n);
    const R3DCam *cam = r3d_camera();
    int builds = 0;
    for (int i = 0; i < n; i++) {
        const Town *t = &list[i];
        float d = (float)world_dist(cam->x, cam->z, t->x, t->z) - t->radius;
        float lim = t->kind == TOWN_CITY ? 11000 : t->kind == TOWN_TOWN ? 7500 : 3500;
        int lit = opt->lights && SL.night > 0.3f;
        if (lit && lim < 12000) lim = 12000;
        if (d > lim || d > SL.fog_end * 1.02f) continue;
        double r = t->radius + 30;
        if (box_hidden(t->x - r, t->elev - 160, t->z - r, t->x + r, t->elev + 260, t->z + r)) continue;
        /* working out a town's buildings takes a moment: only a couple of new ones each frame */
        if (!town_built(t) && builds++ >= 2) continue;
        draw_town(t, opt);
    }
}

/* ------------------------------------------------------------------ clouds */

static void draw_clouds(const Env *env, const SceneOptions *opt)
{
    if (!opt->clouds) return;
    const R3DCam *cam = r3d_camera();
    const double CELL = 3000;
    int R = opt->clouds == 1 ? 4 : 6;
    int32_t ci = (int32_t)floor(cam->x / CELL), cj = (int32_t)floor(cam->z / CELL);
    double drift = env->time * 2.0;
    uint32_t s = world_seed() ^ 0xC10Du;
    float down[3] = {0, -1, 0}, upn[3] = {0, 1, 0};
    uint8_t top[3], bot[3];
    scene_shade(upn, 150, 150, 150, top);
    scene_shade(down, 150, 150, 150, bot);
    bot[0] = (uint8_t)(bot[0] * 0.75f + top[0] * 0.25f); bot[1] = (uint8_t)(bot[1] * 0.75f + top[1] * 0.25f); bot[2] = (uint8_t)(bot[2] * 0.75f + top[2] * 0.25f);
    for (int32_t j = cj - R; j <= cj + R; j++)
        for (int32_t i = ci - R; i <= ci + R; i++) {
            double cx = (i + hash2i(i, j, s)) * CELL + fmod(drift, CELL), cz = (j + hash2i(i, j, s + 1)) * CELL;
            float cover = env_cover(env, cx, cz);
            float chance = cover * (opt->clouds == 1 ? 0.8f : 1.1f);
            if (hash2i(i, j, s + 2) > chance) continue;
            int puffs = 1 + (int)(hash2i(i, j, s + 3) * (1 + cover * 4));
            float base = 900 + hash2i(i, j, s + 4) * 1400 - cover * 400;
            for (int p = 0; p < puffs; p++) {
                float px = (float)(cx + (hash2i(i * 7 + p, j, s + 5) - 0.5f) * 1400);
                float pz = (float)(cz + (hash2i(i, j * 7 + p, s + 6) - 0.5f) * 1400);
                float w = 500 + hash2i(i + p, j - p, s + 7) * 900 * (0.6f + cover);
                float hh = w * 0.5f;
                float py = base + (hash2i(i - p, j + p, s + 8) - 0.5f) * 150;
                float dx = (float)(px - cam->x), dz = (float)(pz - cam->z), d = sqrtf(dx * dx + dz * dz) + 0.01f;
                float dy = (float)(py - cam->y);
                if (d * d + dy * dy < w * w * 0.8f) continue; /* inside the puff: skip it */
                float rx = dz / d, rz = -dx / d;
                r3d_set_model_identity(px, py, pz);
                R3DVert q[4] = {
                    vtx(-rx * w, -hh * 0.2f, -rz * w, 0, 1, bot), vtx(rx * w, -hh * 0.2f, rz * w, 1, 1, bot),
                    vtx(rx * w, hh * 0.8f, rz * w, 1, 0, top), vtx(-rx * w, hh * 0.8f, -rz * w, 0, 0, top),
                };
                r3d_quad(&q[0], &q[1], &q[2], &q[3], TEX[T_CLOUD], R3D_TEX | R3D_TWO_SIDED);
            }
        }
}

/* ------------------------------------------------------------------ all of it */

void scene_draw(const Env *env, const SceneOptions *opt, float time_real)
{
    tex_init();
    const R3DCam *cam = r3d_camera();
    float range = (float)(BASE * (1 << (scene_levels(opt, cam->y) - 1)) * 4);
    float fog = env_fog(env, cam->x, cam->z);
    float end = range * 0.92f * (1 - 0.8f * fog);
    float rain = env_rain(env, cam->x, cam->z);
    end *= 1 - 0.45f * rain;
    if (env->mode == WX_FOG) end = fminf(end, 2600.0f);   /* a fog mission: the ground fades out past a couple of km */
    SL.fog_end = end + g_fog_add;
    SL.fog_start = end * (0.25f + 0.2f * (1 - fog)) + g_fog_add;
    r3d_set_fog(SL.fog_r, SL.fog_g, SL.fog_b, SL.fog_start, SL.fog_end);
    draw_sky(env, opt, time_real);
    r3d_flush();
    draw_terrain(opt, time_real);
    draw_airports(opt);
    draw_towns(opt);
    draw_clouds(env, opt);
}
