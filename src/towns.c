/* towns.c - villages, towns, cities and the roads between them (see towns.h).
 * Everything here is worked out from the world seed; a few small caches keep what was worked out
 * recently, so each place is only worked out once while you fly near it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "towns.h"
#include "world.h"
#include "noise.h"

#define PI 3.14159265358979323846
#define MAX_LINKS 3

static uint32_t tseed(void) { return hash32(world_seed() * 2654435761u ^ (world_map() == MAP_COAST ? 0x5EA5C0u : 0x9A1A51u)); }

void town_cell_of(double x, double z, int32_t *cx, int32_t *cz)
{
    double fx = floor(x / TOWN_CELL), fz = floor(z / TOWN_CELL);
    *cx = (int32_t)(fx > -1e8 ? (fx < 1e8 ? fx : 1e8) : -1e8);
    *cz = (int32_t)(fz > -1e8 ? (fz < 1e8 ? fz : 1e8) : -1e8);
}

const char *town_kind_name(int kind) { return kind == TOWN_CITY ? "City" : kind == TOWN_TOWN ? "Town" : kind == TOWN_VILLAGE ? "Village" : ""; }

/* ------------------------------------------------------------------ the main base */

static int base_airport(Airport *ap) { return world_start_airport(ap); }

/* is x, z on the main base's flat ground (runway, apron, base square), or within m metres of it? */
static int in_base_zone(const Airport *a, double x, double z, double m)
{
    double al, ac;
    airport_local(a, x, z, &al, &ac);
    if (al > -a->len / 2 - 260 - m && al < a->len / 2 + 260 + m && ac > -a->width / 2 - 70 - m && ac < airport_apron_far(a) + 40 + m) return 1;
    if (airport_has_base(a)) {
        double sq[4];
        airport_base_square(a, sq);
        if (al > sq[0] - 30 - m && al < sq[1] + 30 + m && ac > airport_apron_far(a) - m && ac < sq[3] + 30 + m) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ where the places are */

/* room for a place of radius r here: dry land above the beach, not too steep or high, and clear of
 * the main base and the approaches to its runway */
static int site_ok(double x, double z, double r, const Airport *base)
{
    if (base) {
        if (world_dist(x, z, base->x, base->z) < r + 5500) return 0;
        double al, ac;
        airport_local(base, x, z, &al, &ac);
        if (fabs(al) < base->len / 2 + 15000 && fabs(ac) < r + 1500) return 0;   /* under the approach */
    }
    double lo = 1e9, hi = -1e9;
    for (int k = 0; k < 17; k++) {
        double px = x, pz = z;
        if (k > 0) {
            double a = (k - 1) * (PI / 4) + (k > 8 ? PI / 8 : 0), rr = k <= 8 ? r : r * 0.5;
            px += sin(a) * rr; pz += cos(a) * rr;
        }
        double h = world_height_raw(px, pz);
        if (h < 6 || h > 1500) return 0;
        if (h < lo) lo = h;
        if (h > hi) hi = h;
    }
    return hi - lo <= 18 + r * 0.09;
}

/* each region of TOWN_REGION x TOWN_REGION squares has one city, in the first of a few squares that has room */
typedef struct { int32_t rx, rz; unsigned gen; int has; int32_t cx, cz; double x, z; float r; } Region;
static Region g_reg[64];

static int32_t fdiv(int32_t a, int32_t b) { return (int32_t)floor((double)a / b); }

static void region_city(int32_t rx, int32_t rz, Region *out)
{
    unsigned gen = world_gen();
    Region *s = &g_reg[hash32((uint32_t)rx * 7919u ^ (uint32_t)rz * 104729u) & 63u];
    if (s->gen == gen && s->rx == rx && s->rz == rz) { *out = *s; return; }
    Region r;
    memset(&r, 0, sizeof r);
    r.rx = rx; r.rz = rz; r.gen = gen;
    uint32_t sd = tseed();
    Airport base;
    const Airport *bp = base_airport(&base) ? &base : NULL;
    for (int k = 0; k < 4 && !r.has; k++) {
        int32_t cx = rx * TOWN_REGION + 1 + (int32_t)(hash2i(rx, rz, sd + 20 + k * 3) * (TOWN_REGION - 2));
        int32_t cz = rz * TOWN_REGION + 1 + (int32_t)(hash2i(rx, rz, sd + 21 + k * 3) * (TOWN_REGION - 2));
        double x = (cx + 0.3 + 0.4 * hash2i(cx, cz, sd + 30)) * TOWN_CELL, z = (cz + 0.3 + 0.4 * hash2i(cx, cz, sd + 31)) * TOWN_CELL;
        float rad = 950 + 350 * hash2i(cx, cz, sd + 32);
        if (site_ok(x, z, rad, bp)) { r.has = 1; r.cx = cx; r.cz = cz; r.x = x; r.z = z; r.r = rad; }
    }
    if (!world_cache_frozen()) *s = r;
    *out = r;
}

static void make_name(Town *t)
{
    static const char *a[] = {"Ash", "Bram", "Cal", "Dun", "El", "Fen", "Gar", "Hol", "Iver", "Kel", "Lin", "Mar", "Nor", "Oak",
                              "Pen", "Red", "Sal", "Tal", "Wex", "Yar", "Brook", "Stone", "Mill", "Hart", "Wil", "Ross", "Cor", "Bel"};
    static const char *b[] = {"ford", "ton", "ville", "field", "bury", "dale", "wick", "by", "ham", "stead", "more", "well",
                              "ridge", "port", "haven", "mouth", "cross", "burg"};
    uint32_t h = hash32(t->seed ^ 0xA11Eu);
    snprintf(t->name, sizeof t->name, "%s%s", a[h % (sizeof a / sizeof a[0])], b[(h >> 8) % (sizeof b / sizeof b[0])]);
}

static int place(int32_t cx, int32_t cz, Town *t)
{
    memset(t, 0, sizeof *t);
    t->cx = cx; t->cz = cz;
    uint32_t sd = tseed();
    Airport base;
    const Airport *bp = base_airport(&base) ? &base : NULL;
    Region rg;
    region_city(fdiv(cx, TOWN_REGION), fdiv(cz, TOWN_REGION), &rg);
    if (rg.has && rg.cx == cx && rg.cz == cz) {
        t->kind = TOWN_CITY; t->x = rg.x; t->z = rg.z; t->radius = rg.r;
    } else {
        float h = hash2i(cx, cz, sd + 1);
        int kind = h < 0.13f ? TOWN_TOWN : h < 0.56f ? TOWN_VILLAGE : TOWN_NONE;
        if (!kind) return 0;
        int found = 0;
        for (int k = 0; k < 3 && !found; k++) {
            float r = kind == TOWN_TOWN ? 300 + 160 * hash2i(cx, cz, sd + 2 + k) : 110 + 90 * hash2i(cx, cz, sd + 2 + k);
            double x = (cx + 0.2 + 0.6 * hash2i(cx, cz, sd + 5 + k * 2)) * TOWN_CELL, z = (cz + 0.2 + 0.6 * hash2i(cx, cz, sd + 6 + k * 2)) * TOWN_CELL;
            if (rg.has && world_dist(x, z, rg.x, rg.z) < rg.r + r + 2500) continue;   /* the city is right next door */
            if (!site_ok(x, z, r, bp)) continue;
            t->kind = kind; t->x = x; t->z = z; t->radius = r;
            found = 1;
        }
        if (!found) return 0;
    }
    t->hdg = (float)(hash2i(cx, cz, sd + 12) * PI);
    t->elev = (float)world_height_raw(t->x, t->z);
    t->seed = hash32(sd ^ hash32((uint32_t)cx * 73856093u ^ (uint32_t)cz * 19349663u));
    make_name(t);
    t->valid = 1;
    return 1;
}

/* ------------------------------------------------------------------ the cache of places and their roads */

typedef struct {
    int64_t id;
    unsigned gen;
    int8_t nlink;               /* -1: roads not worked out yet */
    int32_t link[MAX_LINKS][2]; /* the squares of the places its roads go to */
    Town t;
} TSlot;
#define TCACHE 1024
static TSlot g_tc[TCACHE];

static TSlot *slot_of(int32_t cx, int32_t cz) { return &g_tc[hash32((uint32_t)cx * 2654435761u ^ (uint32_t)cz * 40503u ^ 0x7700u) & (TCACHE - 1)]; }

int town_in_cell(int32_t cx, int32_t cz, Town *out)
{
    int64_t id = world_cell_id(cx, cz);
    unsigned gen = world_gen();
    TSlot *s = slot_of(cx, cz);
    if (s->gen == gen && s->id == id) { *out = s->t; return out->valid; }
    Town t;
    place(cx, cz, &t);
    if (!world_cache_frozen()) { s->id = id; s->gen = gen; s->nlink = -1; s->t = t; }
    *out = t;
    return t.valid;
}

/* the corners of a road from a to b: it wanders a little, the same way whichever end you start from */
#define PATH_MAX 26
static int path_between(double ax, double az, double bx, double bz, uint32_t sd, double *px, double *pz)
{
    double dx = bx - ax, dz = bz - az, d = sqrt(dx * dx + dz * dz);
    if (d < 1) { px[0] = ax; pz[0] = az; px[1] = bx; pz[1] = bz; return 2; }
    int n = (int)(d / 700);
    if (n < 2) n = 2;
    if (n > PATH_MAX - 1) n = PATH_MAX - 1;
    double ux = dx / d, uz = dz / d, qx = uz, qz = -ux;
    for (int i = 0; i <= n; i++) {
        double t = (double)i / n, env = sin(PI * t);
        double w = env * (0.09 * d * fbm(t * 1.7 + 0.37, sd, 2) + 0.012 * d * vnoise(t * 9.0 + 0.5, sd + 7u));
        px[i] = ax + dx * t + qx * w;
        pz[i] = az + dz * t + qz * w;
    }
    return n + 1;
}

static int64_t tid(const Town *t) { return world_cell_id(t->cx, t->cz); }

static int town_path(const Town *a, const Town *b, double *px, double *pz)
{
    if (tid(a) > tid(b)) { const Town *k = a; a = b; b = k; }
    uint64_t ia = (uint64_t)tid(a), ib = (uint64_t)tid(b);
    uint32_t sd = hash32((uint32_t)ia ^ hash32((uint32_t)(ia >> 32) + 0x51u) ^ hash32((uint32_t)ib * 31u) ^ (uint32_t)(ib >> 32) ^ tseed());
    return path_between(a->x, a->z, b->x, b->z, sd, px, pz);
}

/* can a road run along these corners? Dry land, no steep slopes, not too high, clear of the base */
static int path_ok(const double *px, const double *pz, int n, const Airport *base, int from)
{
    double hp = world_height_raw(px[from], pz[from]);
    for (int i = from; i + 1 < n; i++) {
        double dx = px[i + 1] - px[i], dz = pz[i + 1] - pz[i], L = sqrt(dx * dx + dz * dz);
        int steps = (int)ceil(L / 300);
        if (steps < 1) steps = 1;
        double st = L / steps;
        for (int k = 1; k <= steps; k++) {
            double x = px[i] + dx * k / steps, z = pz[i] + dz * k / steps;
            double h = world_height_raw(x, z);
            if (h < 4 || h > 1600) return 0;
            if (fabs(h - hp) > st * 0.11 + 4) return 0;
            if (base && in_base_zone(base, x, z, 150)) return 0;
            hp = h;
        }
    }
    return 1;
}

/* which neighbours a place's roads go to: its nearest few, where a road can get through */
static int compute_links(const Town *t, int32_t out[MAX_LINKS][2])
{
    struct { double d; int32_t cx, cz; } c[24];
    int nc = 0;
    for (int j = -2; j <= 2; j++)
        for (int i = -2; i <= 2; i++) {
            if (!i && !j) continue;
            Town u;
            if (!town_in_cell(t->cx + i, t->cz + j, &u)) continue;
            double d = world_dist(t->x, t->z, u.x, u.z);
            if (d > 15000) continue;
            int k = nc++;
            while (k > 0 && c[k - 1].d > d) { c[k] = c[k - 1]; k--; }
            c[k].d = d; c[k].cx = u.cx; c[k].cz = u.cz;
        }
    int want = t->kind == TOWN_CITY ? 3 : t->kind == TOWN_TOWN ? 2 : 1, n = 0;
    Airport base;
    const Airport *bp = base_airport(&base) ? &base : NULL;
    for (int k = 0; k < nc && k < 6 && n < want; k++) {
        Town u;
        town_in_cell(c[k].cx, c[k].cz, &u);
        double px[PATH_MAX], pz[PATH_MAX];
        int np = town_path(t, &u, px, pz);
        if (!path_ok(px, pz, np, bp, 0)) continue;
        out[n][0] = u.cx; out[n][1] = u.cz;
        n++;
    }
    return n;
}

/* a place, and the squares of the places its roads go to */
static int town_full(int32_t cx, int32_t cz, Town *t, int32_t links[MAX_LINKS][2], int *nlink)
{
    *nlink = 0;
    if (!town_in_cell(cx, cz, t)) return 0;
    TSlot *s = slot_of(cx, cz);
    int64_t id = world_cell_id(cx, cz);
    if (s->gen == world_gen() && s->id == id && s->nlink >= 0) {
        *nlink = s->nlink;
        memcpy(links, s->link, sizeof s->link);
        return 1;
    }
    *nlink = compute_links(t, links);
    s = slot_of(cx, cz);   /* working the links out may have filled other slots */
    if (!world_cache_frozen() && s->gen == world_gen() && s->id == id) {
        s->nlink = (int8_t)*nlink;
        memcpy(s->link, links, sizeof s->link);
    }
    return 1;
}

int town_list(double x, double z, double radius, Town *out, int max)
{
    int32_t cx, cz;
    town_cell_of(x, z, &cx, &cz);
    int r = (int)ceil(radius / TOWN_CELL) + 1;
    if (r > 12) r = 12;
    int n = 0;
    for (int32_t j = cz - r; j <= cz + r; j++)
        for (int32_t i = cx - r; i <= cx + r; i++) {
            Town t;
            if (!town_in_cell(i, j, &t)) continue;
            double d = world_dist(x, z, t.x, t.z);
            if (d > radius) continue;
            int k = n < max ? n++ : max;
            if (k == max) {
                if (d >= world_dist(x, z, out[max - 1].x, out[max - 1].z)) continue;
                k = max - 1;
            }
            while (k > 0 && world_dist(x, z, out[k - 1].x, out[k - 1].z) > d) { out[k] = out[k - 1]; k--; }
            out[k] = t;
        }
    return n;
}

int town_near(double x, double z, double margin, Town *out)
{
    int32_t cx, cz;
    town_cell_of(x, z, &cx, &cz);
    int r = margin > 2500 ? 2 : 1;
    for (int32_t j = cz - r; j <= cz + r; j++)
        for (int32_t i = cx - r; i <= cx + r; i++) {
            Town t;
            if (!town_in_cell(i, j, &t)) continue;
            if (world_dist(x, z, t.x, t.z) < t.radius + margin) { if (out) *out = t; return 1; }
        }
    return 0;
}

/* ------------------------------------------------------------------ the road out of the main base */

static struct { unsigned gen; int n; double x[PATH_MAX + 3], z[PATH_MAX + 3]; } g_bl;

int road_base_link(double *px, double *pz, int max)
{
    unsigned gen = world_gen();
    double lx[PATH_MAX + 3], lz[PATH_MAX + 3];
    int n = 0;
    if (g_bl.gen == gen) {
        n = g_bl.n;
        memcpy(lx, g_bl.x, sizeof lx);
        memcpy(lz, g_bl.z, sizeof lz);
    } else {
        Airport a;
        if (base_airport(&a) && airport_has_base(&a)) {
            double sq[4];
            airport_base_square(&a, sq);
            double c = (sq[0] + sq[1]) / 2;
            double x0, z0, x1, z1;
            airport_point(&a, c, sq[3], &x0, &z0);          /* the square's far edge */
            airport_point(&a, c, sq[3] + 350, &x1, &z1);    /* straight on, away from the runway */
            Town list[8];
            int nt = town_list(a.x, a.z, 30000, list, 8);
            for (int k = 0; k < nt && !n; k++)
                for (int route = 0; route < 3 && !n; route++) {
                    int m = 0;
                    lx[m] = x0; lz[m++] = z0;
                    lx[m] = x1; lz[m++] = z1;
                    if (route) {   /* round the runway's north or south end */
                        double dx, dz;
                        airport_point(&a, (route == 1 ? 1 : -1) * (a.len / 2 + 2200), sq[3] + 600, &dx, &dz);
                        lx[m] = dx; lz[m++] = dz;
                    }
                    uint32_t sd = hash32(tseed() ^ 0xBA5Eu ^ (uint32_t)k * 77u);
                    m += path_between(lx[m - 1], lz[m - 1], list[k].x, list[k].z, sd, lx + m - 1, lz + m - 1) - 1;
                    if (path_ok(lx, lz, m, &a, 1)) n = m;
                }
        }
        if (!world_cache_frozen()) {
            g_bl.n = n;
            memcpy(g_bl.x, lx, sizeof lx);
            memcpy(g_bl.z, lz, sizeof lz);
            g_bl.gen = gen;
        }
    }
    int k = n < max ? n : max;
    memcpy(px, lx, sizeof(double) * k);
    memcpy(pz, lz, sizeof(double) * k);
    return k;
}

/* ------------------------------------------------------------------ collecting the roads */

static int seg_touches(double ax, double az, double bx, double bz, double m, double x0, double z0, double x1, double z1)
{
    return fmax(ax, bx) + m >= x0 && fmin(ax, bx) - m <= x1 && fmax(az, bz) + m >= z0 && fmin(az, bz) - m <= z1;
}

static int add_path(const double *px, const double *pz, int np, float w, int street, double x0, double z0, double x1, double z1, RoadSeg *out, int n, int max)
{
    for (int i = 0; i + 1 < np && n < max; i++) {
        if (!seg_touches(px[i], pz[i], px[i + 1], pz[i + 1], w, x0, z0, x1, z1)) continue;
        RoadSeg *s = &out[n++];
        s->x0 = px[i]; s->z0 = pz[i]; s->x1 = px[i + 1]; s->z1 = pz[i + 1]; s->w = w; s->street = (uint8_t)street;
    }
    return n;
}

/* the street grid of a town or city, in its own directions: a town has a main street with a few
 * short side streets; a city a grid of streets all across it */
static int add_streets(const Town *t, double x0, double z0, double x1, double z1, RoadSeg *out, int n, int max)
{
    if (t->kind < TOWN_TOWN) return n;
    double r = t->radius;
    if (t->x + r < x0 || t->x - r > x1 || t->z + r < z0 || t->z - r > z1) return n;
    double ax = sin(t->hdg), az = cos(t->hdg), cx = cos(t->hdg), cz = -sin(t->hdg);
    int city = t->kind == TOWN_CITY;
    double sp = city ? 140 : 100;
    int K = city ? (int)(r / sp) : 1;
    for (int dir = 0; dir < 2; dir++)
        for (int k = -K; k <= K && n < max; k++) {
            double off = k * sp;
            if (!city && dir == 0 && k) continue;   /* a town: one main street along, side streets across it */
            if (fabs(off) > r * 0.9) continue;
            double half = sqrt(r * r - off * off) * (city ? 0.92 : (dir == 0 ? 0.8 : 0.5));
            /* dir 0: streets along the town's way, dir 1: across it */
            double ux = dir ? cx : ax, uz = dir ? cz : az, ox = dir ? ax : cx, oz = dir ? az : cz;
            double px[2] = {t->x + ox * off - ux * half, t->x + ox * off + ux * half};
            double pz[2] = {t->z + oz * off - uz * half, t->z + oz * off + uz * half};
            float w = (k == 0 && city) ? 9.0f : 6.0f;
            n = add_path(px, pz, 2, w, 1, x0, z0, x1, z1, out, n, max);
        }
    return n;
}

int roads_collect(double x0, double z0, double x1, double z1, RoadSeg *out, int max)
{
    int n = 0;
    int32_t ca, cb, da, db;
    town_cell_of(x0 - 17000, z0 - 17000, &ca, &da);
    town_cell_of(x1 + 17000, z1 + 17000, &cb, &db);
    if (cb - ca > 24) { int32_t m = (ca + cb) / 2; ca = m - 12; cb = m + 12; }
    if (db - da > 24) { int32_t m = (da + db) / 2; da = m - 12; db = m + 12; }
    for (int32_t j = da; j <= db; j++)
        for (int32_t i = ca; i <= cb; i++) {
            Town t;
            int32_t lk[MAX_LINKS][2];
            int nl;
            if (!town_full(i, j, &t, lk, &nl)) continue;
            n = add_streets(&t, x0, z0, x1, z1, out, n, max);
            for (int k = 0; k < nl; k++) {
                Town u;
                int32_t ul[MAX_LINKS][2];
                int nu;
                if (!town_full(lk[k][0], lk[k][1], &u, ul, &nu)) continue;
                int listed = 0;
                for (int q = 0; q < nu; q++) if (ul[q][0] == i && ul[q][1] == j) listed = 1;
                if (listed && tid(&u) < tid(&t)) continue;   /* u draws this one */
                double px[PATH_MAX], pz[PATH_MAX];
                int np = town_path(&t, &u, px, pz);
                n = add_path(px, pz, np, 7.5f, 0, x0, z0, x1, z1, out, n, max);
            }
        }
    double bx[PATH_MAX + 3], bz[PATH_MAX + 3];
    int nb = road_base_link(bx, bz, PATH_MAX + 3);
    n = add_path(bx, bz, nb, 7.5f, 0, x0, z0, x1, z1, out, n, max);
    return n;
}

static double seg_dist(double x, double z, double ax, double az, double bx, double bz)
{
    double dx = bx - ax, dz = bz - az, L2 = dx * dx + dz * dz;
    double t = L2 > 0 ? ((x - ax) * dx + (z - az) * dz) / L2 : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    double ex = ax + dx * t - x, ez = az + dz * t - z;
    return sqrt(ex * ex + ez * ez);
}

double road_dist(double x, double z, double lim)
{
    static RoadSeg s[512];
    int n = roads_collect(x - lim, z - lim, x + lim, z + lim, s, 512);
    double best = lim;
    for (int i = 0; i < n; i++) {
        double d = seg_dist(x, z, s[i].x0, s[i].z0, s[i].x1, s[i].z1);
        if (d < best) best = d;
    }
    return best;
}

/* ------------------------------------------------------------------ the buildings */

#define MAX_LIGHTS 90
typedef struct {
    int64_t id;
    unsigned gen;
    int n, nl;
    TownBuilding b[TOWN_MAX_BUILDINGS];
    TownLight l[MAX_LIGHTS];
} BSlot;
static BSlot g_bs[24];
static int g_bs_next;

typedef struct { float x0, z0, x1, z1, w; } LSeg;   /* a road in the town's own space */

typedef struct {
    const Town *t;
    BSlot *o;
    LSeg *seg;
    int nseg;
    uint32_t rng;
    int max;
} Gen;

static float rnd(Gen *g) { g->rng = g->rng * 1664525u + 1013904223u; return (hash32(g->rng) >> 8) * (1.0f / 16777216.0f); }

static float lseg_dist(float x, float z, const LSeg *s)
{
    return (float)seg_dist(x, z, s->x0, s->z0, s->x1, s->z1);
}

/* add a building if it fits: off the roads, clear of the others, on dry and fairly level ground,
 * and not on an airfield */
static int try_add(Gen *g, float x, float z, float yaw, float w, float l, float h, float roof, int kind, int wall, int top)
{
    BSlot *o = g->o;
    if (o->n >= g->max) return 0;
    const Town *t = g->t;
    float rad = 0.5f * sqrtf(w * w + l * l);
    if (x * x + z * z > (t->radius * 1.08f) * (t->radius * 1.08f)) return 0;
    for (int i = 0; i < g->nseg; i++)
        if (lseg_dist(x, z, &g->seg[i]) < g->seg[i].w * 0.5f + rad * 0.85f + 1.5f) return 0;
    for (int i = 0; i < o->n; i++) {
        const TownBuilding *b = &o->b[i];
        float br = 0.5f * sqrtf(b->w * b->w + b->l * b->l);
        float dx = b->x - x, dz = b->z - z;
        float need = (br + rad) * 0.8f + 2;
        if (dx * dx + dz * dz < need * need) return 0;
    }
    double X = t->x + x, Z = t->z + z;
    float s = sinf(yaw), c = cosf(yaw);
    float lo = 1e9f, hi = -1e9f;
    for (int k = 0; k < 5; k++) {
        float ac = k == 4 ? 0 : ((k & 1) ? w : -w) * 0.5f, al = k == 4 ? 0 : ((k & 2) ? l : -l) * 0.5f;
        double px = X + c * ac + s * al, pz = Z - s * ac + c * al;
        float hh = (float)world_height(px, pz);
        if (hh < lo) lo = hh;
        if (hh > hi) hi = hh;
    }
    if (lo < 3) return 0;                                   /* water or the beach */
    if (hi - lo > (kind == TB_BLOCK ? 7.0f : 4.0f)) return 0;  /* too steep */
    Airport ap;
    if (airport_at(X, Z, &ap)) return 0;
    Airport base;
    if (base_airport(&base) && in_base_zone(&base, X, Z, 60 + rad)) return 0;
    TownBuilding *b = &o->b[o->n++];
    b->x = x; b->z = z; b->y = lo - 0.6f; b->yaw = yaw;
    b->w = w; b->l = l; b->h = h + (hi - lo) * 0.5f; b->roof = roof;
    b->kind = (uint8_t)kind; b->wall = (uint8_t)wall; b->top = (uint8_t)top;
    return 1;
}

static void add_light(Gen *g, float x, float z, float y)
{
    BSlot *o = g->o;
    int cap = g->t->kind == TOWN_CITY ? MAX_LIGHTS : g->t->kind == TOWN_TOWN ? 40 : 10;
    if (o->nl >= cap) return;
    TownLight *l = &o->l[o->nl++];
    l->x = x; l->z = z; l->y = y;
}

static void house(Gen *g, float x, float z, float yaw, int near_middle)
{
    float w = 7 + rnd(g) * 3, l = 9 + rnd(g) * 5, h = 3 + rnd(g) * 2.5f;
    int kind = TB_HOUSE;
    float roof = 2.2f + rnd(g) * 1.5f;
    if (near_middle && rnd(g) < 0.55f) { kind = TB_SHOP; w = 10 + rnd(g) * 4; l = 11 + rnd(g) * 6; h = 6.5f + rnd(g) * 4; roof = 0; }
    try_add(g, x, z, yaw, w, l, h, roof, kind, (int)(rnd(g) * 8), (int)(rnd(g) * 4));
}

/* places for houses on both sides of every road in reach, facing it; tried nearest the middle first,
 * so a town fills from its centre outward and the cap on buildings leaves the edges thin */
typedef struct { float key, x, z, yaw, lx, lz; uint8_t mid, lamp; } Spot;
#define MAX_SPOTS 900
static int cmp_spot(const void *a, const void *b)
{
    float x = ((const Spot *)a)->key, y = ((const Spot *)b)->key;
    return x < y ? -1 : x > y;
}

static void along_roads(Gen *g, float spacing, float chance, float mid)
{
    static Spot sp[MAX_SPOTS];
    int ns = 0;
    const Town *t = g->t;
    for (int i = 0; i < g->nseg; i++) {
        const LSeg *s = &g->seg[i];
        float dx = s->x1 - s->x0, dz = s->z1 - s->z0, L = sqrtf(dx * dx + dz * dz);
        if (L < 1) continue;
        float ux = dx / L, uz = dz / L, yaw = atan2f(ux, uz);
        for (float d = spacing * 0.5f; d < L && ns < MAX_SPOTS - 1; d += spacing * (0.8f + 0.4f * rnd(g))) {
            float x = s->x0 + ux * d, z = s->z0 + uz * d;
            float r2 = x * x + z * z;
            if (r2 > t->radius * t->radius) continue;
            for (int side = -1; side <= 1; side += 2) {
                if (rnd(g) > chance) continue;
                float off = s->w * 0.5f + 9 + rnd(g) * 4, lo = s->w * 0.5f + 1.5f;
                Spot *p = &sp[ns++];
                p->x = x + uz * off * side; p->z = z - ux * off * side; p->yaw = yaw;
                p->lx = x + uz * lo * side; p->lz = z - ux * lo * side;
                p->mid = r2 < mid * mid;
                p->lamp = rnd(g) < 0.3f;
                p->key = sqrtf(r2) * (0.7f + 0.6f * rnd(g));
            }
        }
    }
    qsort(sp, ns, sizeof sp[0], cmp_spot);
    for (int i = 0; i < ns && g->o->n < g->max; i++) {
        int before = g->o->n;
        house(g, sp[i].x, sp[i].z, sp[i].yaw, sp[i].mid);
        if (g->o->n > before && sp[i].lamp) add_light(g, sp[i].lx, sp[i].lz, 4.5f);   /* a street lamp */
    }
}

static void gen_buildings(const Town *t, BSlot *o)
{
    o->n = 0; o->nl = 0;
    static RoadSeg rs[400];
    static LSeg ls[400];
    double r = t->radius + 80;
    int nr = roads_collect(t->x - r, t->z - r, t->x + r, t->z + r, rs, 400);
    for (int i = 0; i < nr; i++) {
        ls[i].x0 = (float)(rs[i].x0 - t->x); ls[i].z0 = (float)(rs[i].z0 - t->z);
        ls[i].x1 = (float)(rs[i].x1 - t->x); ls[i].z1 = (float)(rs[i].z1 - t->z);
        ls[i].w = rs[i].w;
    }
    Gen g = {t, o, ls, nr, t->seed | 1u, t->kind == TOWN_CITY ? TOWN_MAX_BUILDINGS : t->kind == TOWN_TOWN ? 80 : 20};
    float R = t->radius;
    float ax = sinf(t->hdg), az = cosf(t->hdg), cx = cosf(t->hdg), cz = -sinf(t->hdg);
    /* the landmarks first, so they get their places */
    if (t->kind >= TOWN_TOWN || rnd(&g) < 0.4f) {   /* a church near the middle */
        for (int k = 0; k < 6; k++) {
            float a = rnd(&g) * 6.2832f, d = 25 + rnd(&g) * (t->kind == TOWN_VILLAGE ? 40 : 90);
            if (try_add(&g, sinf(a) * d, cosf(a) * d, t->hdg, 10, 22, 8, 5.5f, TB_CHURCH, 1, 1)) break;
        }
    }
    if (t->kind >= TOWN_TOWN)   /* a water tower out toward the edge */
        for (int k = 0; k < 8; k++) {
            float a = rnd(&g) * 6.2832f, d = R * (0.55f + 0.3f * rnd(&g));
            if (try_add(&g, sinf(a) * d, cosf(a) * d, 0, 8, 8, 24, 0, TB_WATER_TOWER, 2, 2)) break;
        }
    if (t->kind == TOWN_CITY) {
        /* tall blocks in the middle, between the streets: the taller the nearer the middle */
        float sp = 140, core = R * 0.55f;
        int K = (int)(core / sp) + 1;
        for (int j = -K; j < K; j++)
            for (int i = -K; i < K; i++)
                for (int q = 0; q < 4; q++) {
                    float al = (i + 0.5f) * sp + ((q & 1) ? 33 : -33), ac = (j + 0.5f) * sp + ((q & 2) ? 33 : -33);
                    float x = ax * al + cx * ac, z = az * al + cz * ac, d = sqrtf(x * x + z * z);
                    if (d > core || rnd(&g) < 0.15f) continue;
                    float k = 1 - d / core;
                    float h = 12 + (10 + 45 * k) * (0.35f + 0.65f * rnd(&g));
                    float w = 30 + rnd(&g) * 20, l = 30 + rnd(&g) * 20;
                    if (try_add(&g, x, z, t->hdg, w, l, h, 0, TB_BLOCK, (int)(rnd(&g) * 4), 4) && rnd(&g) < 0.5f) add_light(&g, x + cx * (w * 0.5f + 0.4f), z + cz * (w * 0.5f + 0.4f), 4 + rnd(&g) * (h - 6));
                }
        along_roads(&g, 21, 0.6f, R * 0.7f);
    } else if (t->kind == TOWN_TOWN) {
        along_roads(&g, 19, 0.82f, R * 0.35f);
    } else {
        along_roads(&g, 23, 0.6f, 0);
    }
    /* a few houses and barns off the roads, round the edge */
    int extra = t->kind == TOWN_VILLAGE ? 6 : 10;
    for (int k = 0; k < extra * 3 && extra > 0; k++) {
        float a = rnd(&g) * 6.2832f, d = R * (0.3f + 0.6f * sqrtf(rnd(&g)));
        float x = sinf(a) * d, z = cosf(a) * d, yaw = t->hdg + (rnd(&g) < 0.5f ? 0 : 1.5708f);
        int ok;
        if (rnd(&g) < 0.3f) ok = try_add(&g, x, z, yaw, 12 + rnd(&g) * 4, 18 + rnd(&g) * 8, 5 + rnd(&g) * 2, 4, TB_BARN, 6, 3);
        else ok = try_add(&g, x, z, yaw, 7 + rnd(&g) * 3, 9 + rnd(&g) * 4, 3 + rnd(&g) * 2, 2.5f, TB_HOUSE, (int)(rnd(&g) * 8), (int)(rnd(&g) * 4));
        if (ok) extra--;
    }
    /* a village always has a handful of houses round its crossroads */
    for (int k = 0; k < 40 && o->n < 5; k++) {
        float a = rnd(&g) * 6.2832f, d = 15 + R * 0.7f * rnd(&g);
        try_add(&g, sinf(a) * d, cosf(a) * d, t->hdg + a * 0.1f, 7 + rnd(&g) * 3, 9 + rnd(&g) * 4, 3 + rnd(&g) * 2, 2.5f, TB_HOUSE, (int)(rnd(&g) * 8), (int)(rnd(&g) * 4));
    }
    /* lights: some front doors, the church and the shops */
    for (int i = 0; i < o->n && o->nl < MAX_LIGHTS; i++) {
        const TownBuilding *b = &o->b[i];
        if ((b->kind == TB_CHURCH || b->kind == TB_SHOP) || (b->kind == TB_HOUSE && rnd(&g) < 0.25f)) {
            float s = sinf(b->yaw), c = cosf(b->yaw), side = rnd(&g) < 0.5f ? -1.0f : 1.0f;
            add_light(&g, b->x + c * (b->w * 0.5f + 0.4f) * side, b->z - s * (b->w * 0.5f + 0.4f) * side, 2.6f);   /* over the door */
        }
    }
    /* every light's height was given above the ground under it */
    for (int i = 0; i < o->nl; i++) o->l[i].y += (float)world_height(t->x + o->l[i].x, t->z + o->l[i].z);
}

static BSlot *bslot(const Town *t)
{
    int64_t id = tid(t);
    unsigned gen = world_gen();
    for (int i = 0; i < (int)(sizeof g_bs / sizeof g_bs[0]); i++)
        if (g_bs[i].gen == gen && g_bs[i].id == id) return &g_bs[i];
    BSlot *o = &g_bs[g_bs_next];
    g_bs_next = (g_bs_next + 1) % (int)(sizeof g_bs / sizeof g_bs[0]);
    o->id = id; o->gen = 0;
    gen_buildings(t, o);
    o->gen = gen;
    return o;
}

int town_built(const Town *t)
{
    if (!t || !t->valid) return 1;
    int64_t id = tid(t);
    unsigned gen = world_gen();
    for (int i = 0; i < (int)(sizeof g_bs / sizeof g_bs[0]); i++)
        if (g_bs[i].gen == gen && g_bs[i].id == id) return 1;
    return 0;
}

const TownBuilding *town_buildings(const Town *t, int *n)
{
    *n = 0;
    if (!t || !t->valid) return NULL;
    BSlot *o = bslot(t);
    *n = o->n;
    return o->n ? o->b : NULL;
}

const TownLight *town_lights(const Town *t, int *n)
{
    *n = 0;
    if (!t || !t->valid) return NULL;
    BSlot *o = bslot(t);
    *n = o->nl;
    return o->nl ? o->l : NULL;
}

/* ------------------------------------------------------------------ the window for drawing */

#define WIN_TOWNS 64
#define WIN_ROADS 2048
#define WIN_STEP 4000.0
typedef struct {
    unsigned gen;
    int32_t tx, tz;
    int nt, nr;
    Town t[WIN_TOWNS];
    RoadSeg r[WIN_ROADS];
} Window;
static Window g_win[2];
static Window *g_cur;
static int g_win_next;

void towns_frame(double x, double z)
{
    double fx = floor(x / WIN_STEP), fz = floor(z / WIN_STEP);
    if (!(fx > -1e8 && fx < 1e8 && fz > -1e8 && fz < 1e8)) fx = fz = 0;
    int32_t tx = (int32_t)fx, tz = (int32_t)fz;
    unsigned gen = world_gen();
    for (int i = 0; i < 2; i++)
        if (g_win[i].gen == gen && g_win[i].tx == tx && g_win[i].tz == tz) { g_cur = &g_win[i]; return; }
    Window *w = &g_win[g_win_next];
    g_win_next ^= 1;
    double cx = (tx + 0.5) * WIN_STEP, cz = (tz + 0.5) * WIN_STEP;
    w->gen = 0;
    w->nt = town_list(cx, cz, 18000, w->t, WIN_TOWNS);
    w->nr = roads_collect(cx - 10000, cz - 10000, cx + 10000, cz + 10000, w->r, WIN_ROADS);
    w->tx = tx; w->tz = tz; w->gen = gen;
    g_cur = w;
}

const Town *towns_window(int *n)
{
    *n = g_cur && g_cur->gen == world_gen() ? g_cur->nt : 0;
    return *n ? g_cur->t : NULL;
}

const RoadSeg *roads_window(int *n)
{
    *n = g_cur && g_cur->gen == world_gen() ? g_cur->nr : 0;
    return *n ? g_cur->r : NULL;
}

float town_builtup(double x, double z)
{
    int n;
    const Town *t = towns_window(&n);
    float best = 0;
    for (int i = 0; i < n; i++) {
        double dx = x - t[i].x, dz = z - t[i].z, r = t[i].radius;
        if (fabs(dx) > r * 1.1 || fabs(dz) > r * 1.1) continue;
        double d = sqrt(dx * dx + dz * dz);
        float k = t[i].kind == TOWN_CITY ? 0.75f : t[i].kind == TOWN_TOWN ? 0.6f : 0.4f;
        float in = (float)(1 - smoothstep(r * 0.45, r * 1.05, d)) * k;
        if (in > best) best = in;
    }
    return best;
}
