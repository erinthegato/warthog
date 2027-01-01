/* world.c - endless terrain made from noise, with continents, oceans, islands and airports.
 * Nothing is stored: every height and airport is worked out from the world seed when needed,
 * so the world never ends and is the same every time you fly over it. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "world.h"
#include "carrier.h"
#include "noise.h"

#define PI 3.14159265358979323846

static uint32_t g_seed = 1234567u;
static int g_map = MAP_PLAINS;
static unsigned g_gen = 1;

typedef struct { int64_t cell; int filled; Airport ap; } CacheSlot;
static CacheSlot g_cache[512];
/* one more airport that the game places itself (the forward strip near the front) */
static Airport g_extra;
static int g_extra_on;
/* campaign bases and enemy airfields (war.c) */
static Airport g_xap[WORLD_EXTRA_MAX];
static int g_xap_n;

void world_set_seed(uint32_t seed)
{
    g_seed = seed;
    g_extra_on = 0;
    g_xap_n = 0;
    memset(g_cache, 0, sizeof g_cache);
    g_gen++;
}

void world_set_map(int map)
{
    if (map < 0 || map >= WORLD_MAPS) map = MAP_PLAINS;
    g_map = map;
    g_extra_on = 0;
    g_xap_n = 0;
    memset(g_cache, 0, sizeof g_cache);
    g_gen++;
}

int world_map(void) { return g_map; }
unsigned world_gen(void) { return g_gen; }

const char *world_map_name(int map) { return map == MAP_COAST ? "Gull Coast" : "Talon Plains"; }
const char *world_map_about(int map)
{
    return map == MAP_COAST ? "Sea and beaches to the west, green hills, towns and roads, snowy mountains east"
                            : "Farmland, hills, towns joined by roads, snowy mountains far to the east";
}

uint32_t world_seed(void) { return g_seed; }

/* the main base's runway middle (both maps put it in the middle of the first square) */
#define BASE_X (0.5 * AIRPORT_CELL)
#define BASE_Z (0.5 * AIRPORT_CELL)

/* clusters of real hills, here and there; none within 9 km of the main base, so the runway's
 * approaches stay clear and low */
static double hill_clusters(double x, double z, uint32_t salt)
{
    double db = sqrt((x - BASE_X) * (x - BASE_X) + (z - BASE_Z) * (z - BASE_Z));
    double near = smoothstep(9000, 16000, db);
    if (near <= 0) return 0;
    double m = smoothstep(0.0, 0.55, vnoise2(x / 15000.0, z / 15000.0, g_seed ^ salt));
    if (m <= 0) return 0;
    double hill = 0.5 + 0.5 * fbm2(x / 2100.0, z / 2100.0, g_seed ^ (salt + 1u), 3);
    return near * m * 300 * pow(hill, 1.5);
}

/* Talon Plains' mountains: 0 on the plains, 1 in the high peaks. One long range runs north to south
 * about 45 km east of the main base (it has a few low passes); far away (60+ km out) more ranges
 * wind across the plains. */
static double plains_mountain_mask(double x, double z, double *foot)
{
    double mx = BASE_X + 46000 + 9000 * fbm(z / 70000.0, g_seed ^ 0x61u, 2) + 2500 * fbm(z / 17000.0, g_seed ^ 0x62u, 2);
    double d = fabs(x - mx);
    double pass = 0.55 + 0.45 * smoothstep(-0.45, 0.1, fbm(z / 26000.0, g_seed ^ 0x67u, 2));   /* lower here and there */
    double band = (1 - smoothstep(3500, 12500, d)) * pass;
    double fb = 1 - smoothstep(8000, 21000, d);
    double db = sqrt((x - BASE_X) * (x - BASE_X) + (z - BASE_Z) * (z - BASE_Z));
    double far = smoothstep(60000, 80000, db);
    if (far > 0) {
        double r = 1 - fabs(vnoise2(x / 120000.0, z / 120000.0, g_seed ^ 0x63u));
        double b2 = smoothstep(0.84, 0.95, r) * far, f2 = smoothstep(0.72, 0.9, r) * far;
        if (b2 > band) band = b2;
        if (f2 > fb) fb = f2;
    }
    *foot = fb;
    return band;
}

/* Talon Plains: farmland with rolling hills, clusters of steeper hills further out, and snowy
 * mountain ranges well away from the main base; no sea */
static double plains_height(double x, double z)
{
    double hills = 40 + 220 * (0.5 + 0.5 * fbm2(x / 3500.0, z / 3500.0, g_seed ^ 0x11u, 4));
    double rise = 180 * smoothstep(-0.2, 0.8, vnoise2(x / 30000.0, z / 30000.0, g_seed ^ 0x22u));
    double h = hills + rise + hill_clusters(x, z, 0x64u);
    double foot;
    double m = plains_mountain_mask(x, z, &foot);
    if (foot > 0) h += 420 * foot * (0.55 + 0.45 * fbm2(x / 4500.0, z / 4500.0, g_seed ^ 0x65u, 3));
    if (m > 0) {
        double r = ridge2(x / 9000.0, z / 9000.0, g_seed ^ 0x66u, 5);   /* 0..1, sharp ridges */
        h += m * (250 + 2700 * pow(r, 1.35));
    }
    return h;
}

/* Gull Coast: where the shore runs (x in metres) at a given z. It wanders, but stays 3 to 9 km west of
 * the main base's runway (x = 12.5 km), so the base sits on the coastal plain with the sea in sight */
static double coast_x(double z)
{
    return 12500 - 6500 + 5000 * fbm(z / 55000.0, g_seed ^ 0x30u, 2) + 2600 * fbm(z / 16000.0, g_seed ^ 0x31u, 3) + 700 * fbm(z / 3500.0, g_seed ^ 0x32u, 2);
}

/* how far inland the mountains start, wandering too */
static double coast_mountains(double z) { return 24000 + 7000 * fbm(z / 21000.0, g_seed ^ 0x35u, 2); }

/* Gull Coast: the sea in the west with a few rocky islands, beaches, a low green coastal plain,
 * foothills, then high mountains with snow on the peaks and deep valleys between them */
static double coast_height(double x, double z)
{
    double d = x - coast_x(z);           /* metres inland (below 0: out to sea) */
    if (d < 0) {
        double sea = -3 - 60 * smoothstep(0, 4000, -d) - 60 * smoothstep(4000, 25000, -d);
        if (-d > 3000) {                  /* islands, well out from the shore */
            double isl = fbm2(x / 2600.0, z / 2600.0, g_seed ^ 0x33u, 3);
            if (isl > 0.56) sea += (isl - 0.56) * 2200 * smoothstep(3000, 6000, -d);
        }
        return sea;
    }
    double h = 1 + 6 * smoothstep(0, 350, d);                 /* the beach */
    double roll = 0.5 + 0.5 * fbm2(x / 3000.0, z / 3000.0, g_seed ^ 0x11u, 4);
    h += 25 * smoothstep(250, 5000, d) + 80 * roll * smoothstep(300, 4000, d);   /* the coastal plain */
    h += hill_clusters(x, z, 0x37u) * smoothstep(2000, 6000, d);                 /* green hills inland */
    double m0 = coast_mountains(z);
    double foot = smoothstep(m0 - 12000, m0, d);
    if (foot > 0) {
        h += 380 * foot * (0.55 + 0.45 * fbm2(x / 4500.0, z / 4500.0, g_seed ^ 0x36u, 3));
        double high = smoothstep(m0 - 2000, m0 + 14000, d);
        if (high > 0) {
            double r = ridge2(x / 9000.0, z / 9000.0, g_seed ^ 0x44u, 5);   /* 0..1, sharp ridges */
            h += high * (300 + 2900 * pow(r, 1.35));
        }
    }
    return h;
}

static double height_raw(double x, double z)
{
    return g_map == MAP_COAST ? coast_height(x, z) : plains_height(x, z);
}

double world_continent(double x, double z)
{
    if (g_map == MAP_COAST) return x - coast_x(z);   /* above 0 = land, below 0 = sea */
    (void)x; (void)z;
    return 1;
}

int64_t world_cell_id(int32_t cx, int32_t cz) { return (int64_t)(((uint64_t)(uint32_t)cx << 32) | (uint32_t)cz); }

void world_cell_of(double x, double z, int32_t *cx, int32_t *cz)
{
    /* clamped, so a wild position can never overflow the square numbers */
    double fx = floor(x / AIRPORT_CELL), fz = floor(z / AIRPORT_CELL);
    *cx = (int32_t)(fx > -1e9 ? (fx < 1e9 ? fx : 1e9) : -1e9);
    *cz = (int32_t)(fz > -1e9 ? (fz < 1e9 ? fz : 1e9) : -1e9);
}

void airport_axes(const Airport *a, double *ax, double *az, double *cx, double *cz)
{
    double s = sin(a->hdg), c = cos(a->hdg);
    *ax = s; *az = c;          /* along the runway */
    *cx = c; *cz = -s;         /* across, to the right */
}

void airport_point(const Airport *a, double along, double across, double *x, double *z)
{
    double ax, az, cx, cz;
    airport_axes(a, &ax, &az, &cx, &cz);
    *x = a->x + ax * along + cx * across;
    *z = a->z + az * along + cz * across;
}

void airport_local(const Airport *a, double x, double z, double *along, double *across)
{
    double ax, az, cx, cz;
    airport_axes(a, &ax, &az, &cx, &cz);
    double dx = x - a->x, dz = z - a->z;
    *along = dx * ax + dz * az;
    *across = dx * cx + dz * cz;
}

double airport_apron_far(const Airport *a) { return a->size == AP_STRIP ? 150 : a->size == AP_REGIONAL ? 230 : 300; }
double airport_apron_len(const Airport *a) { return a->size == AP_STRIP ? 260 : a->size == AP_REGIONAL ? 480 : 640; }

AirportSpot airport_spot_fuel(const Airport *a)
{
    AirportSpot s = {-a->len / 2 + 70, a->width / 2 + 26};
    return s;
}
AirportSpot airport_spot_terminal(const Airport *a)
{
    AirportSpot s = {-a->len / 2 + (a->size == AP_STRIP ? 140 : 230), airport_apron_far(a) - (a->size == AP_STRIP ? 35 : 55)};
    return s;
}
AirportSpot airport_spot_hangar(const Airport *a)
{
    AirportSpot s = {-a->len / 2 + airport_apron_len(a) - (a->size == AP_STRIP ? 50 : 80), airport_apron_far(a) - 45};
    return s;
}
AirportSpot airport_spot_tower(const Airport *a)
{
    AirportSpot s = {-a->len / 2 + 30, airport_apron_far(a) - 20};
    return s;
}

int airport_has_base(const Airport *a) { return a->size == AP_INTERNATIONAL; }

/* the base square sits past the apron, level with the terminal's far end */
void airport_base_square(const Airport *a, double r[4])
{
    double c = -a->len / 2 + 350;
    r[0] = c - 110; r[1] = c + 110;
    r[2] = airport_apron_far(a) + 140; r[3] = airport_apron_far(a) + 340;
}

void airport_base_road(const Airport *a, double r[4])
{
    double sq[4];
    airport_base_square(a, sq);
    double c = (sq[0] + sq[1]) / 2;
    r[0] = c - 6; r[1] = c + 6;
    r[2] = airport_apron_far(a) - 2; r[3] = sq[2] + 2;
}

AirportSpot airport_spot_hq_door(const Airport *a)
{
    double sq[4];
    airport_base_square(a, sq);
    AirportSpot s = {(sq[0] + sq[1]) / 2, sq[3] - 40 - 9 - 2.4 - 1.5};   /* in front of the porch */
    return s;
}

AirportSpot airport_spot_ramp(const Airport *a)
{
    /* the flight line: on the apron near the runway's start, behind the taxi lane and clear of
     * the fuel hut, the bowser's route and the parking row; the jet faces the runway */
    double ac = a->width / 2 + 75, far = airport_apron_far(a) - 25;
    AirportSpot s = {-a->len / 2 + 45, ac < far ? ac : far};
    return s;
}

AirportSpot airport_spot_car(const Airport *a)
{
    /* on the apron edge by the runway start, a short walk from the flight line */
    AirportSpot s = {-a->len / 2 + 20, a->width / 2 + 21};
    return s;
}

int airport_buildings(const Airport *a, AirportBuilding *out, int max)
{
    int n = 0;
    #define B(AL, AC, LEN, WIDE, H, K) do { if (n < max) { AirportBuilding b = {(float)(AL), (float)(AC), (float)(LEN), (float)(WIDE), (float)(H), K}; out[n++] = b; } } while (0)
    AirportSpot t = airport_spot_terminal(a), h = airport_spot_hangar(a), tw = airport_spot_tower(a), f = airport_spot_fuel(a);
    int strip = a->size == AP_STRIP;
    float tl = strip ? 18 : a->size == AP_REGIONAL ? 70 : 140, th = strip ? 4 : a->size == AP_REGIONAL ? 9 : 14, td = strip ? 10 : 30;
    float hs = strip ? 18 : 40;
    B(t.along, t.across + td / 2 - 6, tl, td, th, BB_TERMINAL);
    B(h.along, h.across, hs, hs * 0.8f, hs * 0.35f, BB_HANGAR);
    if (!strip) B(tw.along, tw.across, 9, 9, a->size == AP_REGIONAL ? 22 : 36, BB_TOWER);
    B(f.along, f.across + 14, 4, 5, 3, BB_FUEL_HUT);
    B(f.along + 8, f.across + 14, 9, 4, 3.5f, BB_FUEL_TANK);
    if (airport_has_base(a)) {
        double sq[4];
        airport_base_square(a, sq);
        double c = (sq[0] + sq[1]) / 2, x0 = sq[2], x1 = sq[3];
        B(c, x1 - 40, 36, 18, 9, BB_HQ);                  /* ops building, door toward the road */
        B(c, x1 - 40 - 9 - 1.2, 6, 2.4f, 3.2f, BB_HQ_PORCH);
        B(c - 80, x0 + 100, 12, 40, 6, BB_BARRACKS);
        B(c + 80, x0 + 100, 12, 40, 6, BB_BARRACKS_B);
        B(c + 60, x0 + 28, 18, 24, 6, BB_MESS);
        B(c - 70, x0 + 30, 16, 26, 7, BB_MOTOR_POOL);
        B(c - 100, x1 - 15, 6, 6, 18, BB_WATER_TOWER);
        B(c, x0 + 90, 0.6f, 0.6f, 11, BB_FLAGPOLE);
        B(c + 55, x0 + 155, 18, 14, 5, BB_STORE);         /* the Base Exchange, beside the ops building */
    }
    #undef B
    return n;
}

/* the flat area: runway with some room at each end, and the apron on the right;
 * at the big base also the road and the main base past the apron */
static double rect_dist(double al, double ac, double a0, double a1, double c0, double c1)
{
    double da = al < a0 ? a0 - al : al > a1 ? al - a1 : 0;
    double dc = ac < c0 ? c0 - ac : ac > c1 ? ac - c1 : 0;
    return sqrt(da * da + dc * dc);
}

static double zone_dist(const Airport *a, double x, double z)
{
    double al, ac;
    airport_local(a, x, z, &al, &ac);
    double d = rect_dist(al, ac, -a->len / 2 - 260, a->len / 2 + 260, -a->width / 2 - 70, airport_apron_far(a) + 40);
    if (airport_has_base(a) && d > 0) {
        double sq[4];
        airport_base_square(a, sq);
        double db = rect_dist(al, ac, sq[0] - 30, sq[1] + 30, airport_apron_far(a), sq[3] + 30);
        if (db < d) d = db;
    }
    return d;
}

static int airport_compute(int32_t cx, int32_t cz, Airport *a)
{
    memset(a, 0, sizeof *a);
    a->cx = cx; a->cz = cz;
    a->cell = world_cell_id(cx, cz);
    if (g_extra_on && g_extra.cx == cx && g_extra.cz == cz) { *a = g_extra; return 1; }
    for (int i = 0; i < g_xap_n; i++)
        if (g_xap[i].cx == cx && g_xap[i].cz == cz) { *a = g_xap[i]; return 1; }
    /* milestone 1: one air base, in the middle of the first square */
    if (cx != 0 || cz != 0) return 0;
    a->size = AP_INTERNATIONAL;
    a->len = 2400;
    a->width = 45;
    a->x = 0.5 * AIRPORT_CELL;
    a->z = 0.5 * AIRPORT_CELL;
    a->hdg = 0;   /* runway 36/18, north-south */
    double lo = 1e9, hi = -1e9, sum = 0;
    int n = 0;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 3; j++) {
            double al = -a->len / 2 - 200 + (a->len + 400) * i / 4.0;
            double ac = -60 + (airport_apron_far(a) + 100) * j / 2.0;
            double x, z;
            airport_point(a, al, ac, &x, &z);
            double h = height_raw(x, z);
            if (h < lo) lo = h;
            if (h > hi) hi = h;
            sum += h;
            n++;
        }
    (void)lo; (void)hi;
    a->elev = floor(sum / n);
    a->island = 0;
    if (g_map == MAP_COAST) {
        snprintf(a->name, sizeof a->name, "Gull Point Air Base");
        snprintf(a->code, sizeof a->code, "KGPB");
    } else {
        snprintf(a->name, sizeof a->name, "Fort Talon Air Base");
        snprintf(a->code, sizeof a->code, "KFTB");
    }
    a->valid = 1;
    return 1;
}

double world_height_raw(double x, double z) { return height_raw(x, z); }

/* the runway's height: the mean of the ground under its flat area */
static double zone_elev(const Airport *a)
{
    double sum = 0;
    int n = 0;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 3; j++) {
            double al = -a->len / 2 - 200 + (a->len + 400) * i / 4.0;
            double ac = -60 + (airport_apron_far(a) + 100) * j / 2.0;
            double x, z;
            airport_point(a, al, ac, &x, &z);
            sum += height_raw(x, z);
            n++;
        }
    return floor(sum / n);
}

int world_set_extra_airport(const Airport *in)
{
    memset(g_cache, 0, sizeof g_cache);
    g_extra_on = 0;
    g_gen++;
    if (!in) return 0;
    Airport a = *in;
    world_cell_of(a.x, a.z, &a.cx, &a.cz);
    if (a.cx == 0 && a.cz == 0) return 0;   /* the main base's square */
    for (int i = 0; i < g_xap_n; i++) if (g_xap[i].cx == a.cx && g_xap[i].cz == a.cz) return 0;
    a.cell = world_cell_id(a.cx, a.cz);
    a.elev = zone_elev(&a);
    a.valid = 1;
    g_extra = a;
    g_extra_on = 1;
    return 1;
}

int world_extra_airport(Airport *out)
{
    if (!g_extra_on) return 0;
    if (out) *out = g_extra;
    return 1;
}

int world_add_extra_airport(const Airport *in)
{
    if (!in || g_xap_n >= WORLD_EXTRA_MAX) return 0;
    Airport a = *in;
    world_cell_of(a.x, a.z, &a.cx, &a.cz);
    if (a.cx == 0 && a.cz == 0) return 0;   /* the main base's square */
    if (g_extra_on && g_extra.cx == a.cx && g_extra.cz == a.cz) return 0;
    for (int i = 0; i < g_xap_n; i++) if (g_xap[i].cx == a.cx && g_xap[i].cz == a.cz) return 0;
    a.cell = world_cell_id(a.cx, a.cz);
    a.elev = zone_elev(&a);
    a.valid = 1;
    g_xap[g_xap_n++] = a;
    memset(g_cache, 0, sizeof g_cache);
    g_gen++;
    return 1;
}

void world_clear_extra_airports(void)
{
    if (!g_xap_n) return;
    g_xap_n = 0;
    memset(g_cache, 0, sizeof g_cache);
    g_gen++;
}

/* while several cores build terrain at once nobody may write the cache: a miss is worked out and not kept */
static volatile int g_frozen;
void world_cache_freeze(int on) { g_frozen = on; }
int world_cache_frozen(void) { return g_frozen; }

int airport_in_cell(int32_t cx, int32_t cz, Airport *out)
{
    int64_t id = world_cell_id(cx, cz);
    uint32_t slot = hash32((uint32_t)cx * 2654435761u ^ (uint32_t)cz * 40503u) & 511u;
    CacheSlot *s = &g_cache[slot];
    if (g_frozen && (!s->filled || s->cell != id)) {
        airport_compute(cx, cz, out);
        return out->valid;
    }
    if (!s->filled || s->cell != id) {
        s->cell = id;
        s->filled = 1;
        airport_compute(cx, cz, &s->ap);
    }
    *out = s->ap;
    return out->valid;
}

int airport_by_id(int64_t cell, Airport *out)
{
    return airport_in_cell((int32_t)(cell >> 32), (int32_t)(uint32_t)cell, out);
}

const char *airport_size_name(int size)
{
    return size == AP_STRIP ? "Grass strip" : size == AP_REGIONAL ? "Airfield" : "Air base";
}

double world_height(double x, double z)
{
    int32_t cx, cz;
    world_cell_of(x, z, &cx, &cz);
    /* is there an airport close enough to flatten the ground? The nearest one decides */
    Airport best;
    memset(&best, 0, sizeof best);
    double bd = 1e18;
    for (int32_t i = cx - 1; i <= cx + 1; i++)
        for (int32_t j = cz - 1; j <= cz + 1; j++) {
            Airport a;
            if (!airport_in_cell(i, j, &a)) continue;
            double d0 = fabs(x - a.x) + fabs(z - a.z);
            if (d0 > a.len + 14000) continue;
            double d = zone_dist(&a, x, z);
            if (d < bd) { bd = d; best = a; }
        }
    if (bd <= 0) return best.elev;
    if (bd < 9000) {
        const Airport *a = &best;
        double d = bd;
        double raw = height_raw(x, z);
        /* blend into the land around, but keep hills under a gentle slope so planes can climb out */
        double t = smoothstep(0, 2500, d);
        double h = a->elev + (raw - a->elev) * t;
        double cap = 10 + d * 0.04;
        if (h > a->elev + cap) h = a->elev + cap;
        if (h < a->elev - cap && raw > 0) h = a->elev - cap;
        if (raw <= 0 && h > raw && d > 2500) h = raw;
        return h;
    }
    return height_raw(x, z);
}

double world_surface(double x, double z)
{
    double h = world_height(x, z);
    return h > 0 ? h : 0;
}

int world_is_water(double x, double z) { return world_height(x, z) < 0 && !carrier_on_deck(x, z); }   /* the carrier's deck is dry */

int airport_at(double x, double z, Airport *out)
{
    int32_t cx, cz;
    world_cell_of(x, z, &cx, &cz);
    for (int32_t i = cx - 1; i <= cx + 1; i++)
        for (int32_t j = cz - 1; j <= cz + 1; j++) {
            Airport a;
            if (!airport_in_cell(i, j, &a)) continue;
            if (zone_dist(&a, x, z) < 60) { *out = a; return 1; }
        }
    return 0;
}

double world_dist(double x0, double z0, double x1, double z1)
{
    double dx = x1 - x0, dz = z1 - z0;
    return sqrt(dx * dx + dz * dz);
}

float world_bearing(double x0, double z0, double x1, double z1)
{
    double b = atan2(x1 - x0, z1 - z0);
    if (b < 0) b += 2 * PI;
    return (float)b;
}

int airport_list(double x, double z, double radius, Airport *out, int max)
{
    int32_t cx, cz;
    world_cell_of(x, z, &cx, &cz);
    int r = (int)ceil(radius / AIRPORT_CELL) + 1;
    if (r > 40) r = 40;
    int n = 0;
    for (int32_t i = cx - r; i <= cx + r; i++)
        for (int32_t j = cz - r; j <= cz + r; j++) {
            Airport a;
            if (!airport_in_cell(i, j, &a)) continue;
            double d = world_dist(x, z, a.x, a.z);
            if (d > radius) continue;
            /* insert sorted by distance */
            int k = n < max ? n++ : max;
            if (k == max) {
                if (d >= world_dist(x, z, out[max - 1].x, out[max - 1].z)) continue;
                k = max - 1;
            }
            while (k > 0 && world_dist(x, z, out[k - 1].x, out[k - 1].z) > d) { out[k] = out[k - 1]; k--; }
            out[k] = a;
        }
    return n;
}

int airport_nearest(double x, double z, int max_cells, Airport *out)
{
    if (airport_at(x, z, out)) return 1;
    int32_t cx, cz;
    world_cell_of(x, z, &cx, &cz);
    double best = 1e18;
    int found = 0;
    for (int r = 0; r <= max_cells; r++) {
        for (int32_t i = cx - r; i <= cx + r; i++)
            for (int32_t j = cz - r; j <= cz + r; j++) {
                if (i != cx - r && i != cx + r && j != cz - r && j != cz + r) continue;   /* ring only */
                Airport a;
                if (!airport_in_cell(i, j, &a)) continue;
                double d = world_dist(x, z, a.x, a.z);
                if (d < best) { best = d; *out = a; found = 1; }
            }
        /* anything in a further ring is at least r cells away */
        if (found && best < r * AIRPORT_CELL) return 1;
    }
    return found;
}

int world_start_airport(Airport *out)
{
    return airport_in_cell(0, 0, out);
}
