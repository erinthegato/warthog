/* weapons.c - the GAU-8 gun, Mk-82 and GBU-12 bombs, 70 mm rockets and Maverick missiles,
 * the targets on the practice range, and the fire, smoke and dust they make.
 *
 * Everything here is kept cheap to draw: bullets are flown in small batches (one per frame),
 * only every 5th round is a tracer, and smoke, fire and dust are flat squares that face the camera,
 * all drawn in two calls. Nothing here is saved except what hangs on the hardpoints (Aircraft.stores). */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "weapons.h"
#include "game.h"
#include "a10_data.h"
#include "audio.h"
#include "scene.h"
#include "mesh.h"
#include "model.h"

#define GRAVITY 9.81f
#define GUN_RATE 65.0f          /* rounds a second (3,900 a minute) */
#define GUN_SPEED 1010.0f       /* m/s out of the barrel */
#define GUN_DRAG 0.00020f       /* slows the rounds: about 790 m/s after 1.2 km */
#define GUN_SPINUP 0.4f         /* seconds for the barrels to get up to speed */
#define BOMB_DRAG 0.00004f
#define LOCK_RANGE 9000.0f
#define LOCK_CONE 0.55f         /* radians off the nose (about 30 degrees) */
#define DRAW_TARGETS 6500.0

#define MAX_SLUGS 96
#define MAX_PROJ 24
#define MAX_PARTS 256

/* ------------------------------------------------------------------ data */

typedef struct { const char *name; float hp, radius, height; int armor; } TargetKind;
/* armour: 0 soft, 1 light, 2 armoured, 3 hardened */
static const TargetKind TK[TGT_COUNT] = {
    {"Truck", 80, 4.0f, 2.6f, 0},
    {"Tank", 300, 4.5f, 2.4f, 2},
    {"AA gun", 120, 4.0f, 2.4f, 1},
    {"Bunker", 900, 7.0f, 3.0f, 3},
    {"SAM launcher", 150, 5.0f, 3.0f, 1},
};
static const float GUN_DMG[4] = {30, 20, 10, 2};          /* per round, by armour */
static const float BLAST_MUL[4] = {1.0f, 1.0f, 0.8f, 0.6f};

typedef struct { float dmg, r_full, r_max, flash; } Blast;
static const Blast BLAST[WPN_COUNT] = {
    {700, 12, 45, 18},   /* Mk-82 */
    {700, 12, 45, 18},   /* GBU-12 */
    {150, 4, 14, 6},     /* rocket */
    {900, 4, 14, 9},     /* Maverick */
};
static const char *WPN_NAME[WPN_COUNT] = {"MK-82", "GBU-12", "ROCKETS", "MAVERICK"};
static const int WPN_STORE[WPN_COUNT] = {STORE_MK82, STORE_GBU12, STORE_LAU68, STORE_AGM65};

typedef struct { int on, n, tracer; double x, y, z; float v[3], life; } Slug;
typedef struct { int on, wpn, target; double x, y, z; float v[3], t; } Proj;
enum { PK_DUST, PK_SPARK, PK_FIRE, PK_SMOKE, PK_FLASH, PK_TRAIL, PK_SMOKE_G, PK_SMOKE_R, PK_SMOKE_W };
typedef struct { int on, kind; double x, y, z; float vy, size, grow, life, max; } Part;

static struct {
    int armed, sel, lock;
    int gun_rounds, firing, round_count;
    float spin, fire_acc, barrel;
    unsigned char rockets[AC_STATIONS];
    int side;                  /* which wing drops next */
    double range_x, range_z;
    int range_ok;
    float respawn_t, smoke_t;
    /* where the gun and the chosen weapon would hit now (for the HUD) */
    int gun_ok, drop_ok;
    double gun_p[3], drop_p[3];
    float drop_time;
} W;

static Slug slugs[MAX_SLUGS];
static double last_blast[3];
static Proj proj[MAX_PROJ];
static Part parts[MAX_PARTS];
static Target tg[MAX_TARGETS];
static int ntg;

static uint32_t g_rng = 0x1234567u;
static float frand(void) { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) * (1.0f / 16777216.0f); }
static float srand1(void) { return frand() * 2 - 1; }

static float len3(const float *v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

/* ------------------------------------------------------------------ small helpers */

static int a10(void) { return G.ac.type == PLANE_A10; }

static float cam_dist(double x, double y, double z)
{
    double dx = x - G.view.x, dy = y - G.view.y, dz = z - G.view.z;
    return (float)sqrt(dx * dx + dy * dy + dz * dz);
}

static void play_at(int snd, double x, double y, double z, float loud, float range)
{
    float d = cam_dist(x, y, z);
    float v = loud * (1.0f - d / range);
    if (v <= 0.02f) return;
    audio_play(snd, v, d > range * 0.4f ? 0.8f : 1.0f);
}

static void part_add(int kind, double x, double y, double z, float size, float grow, float life, float vy)
{
    static int next;
    for (int k = 0; k < MAX_PARTS; k++) {
        int i = (next + k) % MAX_PARTS;
        if (parts[i].on) continue;
        parts[i] = (Part){1, kind, x, y, z, vy, size, grow, life, life};
        next = i + 1;
        return;
    }
    /* full: replace the oldest-looking one */
    int i = next++ % MAX_PARTS;
    parts[i] = (Part){1, kind, x, y, z, vy, size, grow, life, life};
}

/* the world position of a point on the jet (plane space) */
static void jet_point(const float *p, double *x, double *y, double *z)
{
    ac_to_world(&G.ac, p[0], p[1], p[2], x, y, z);
}

/* ------------------------------------------------------------------ targets */

static void target_y(Target *t) { t->y = scene_ground(t->x, t->z); }

int weapons_add_target_ex(int kind, double x, double z, float hdg, int side, int group)
{
    if (ntg >= MAX_TARGETS || kind < 0 || kind >= TGT_COUNT) return -1;
    Target *t = &tg[ntg];
    memset(t, 0, sizeof *t);
    t->kind = kind;
    t->alive = 1;
    t->hp = t->max_hp = TK[kind].hp;
    t->x = x; t->z = z; t->hdg = hdg;
    t->side = side;
    t->group = group;
    t->marked = group == 0;
    target_y(t);
    return ntg++;
}

int weapons_add_target(int kind, double x, double z, float hdg) { return weapons_add_target_ex(kind, x, z, hdg, 0, 0); }

Target *weapons_target(int i) { return i >= 0 && i < ntg ? &tg[i] : NULL; }

const char *weapons_target_name(int kind) { return kind >= 0 && kind < TGT_COUNT ? TK[kind].name : ""; }

int weapons_alive(int group, int side)
{
    int n = 0;
    for (int i = 0; i < ntg; i++) n += tg[i].alive && tg[i].group == group && tg[i].side == side;
    return n;
}

void weapons_clear_group(int group)
{
    int n = 0;
    for (int i = 0; i < ntg; i++) if (tg[i].group != group) tg[n++] = tg[i];
    ntg = n;
    W.lock = -1;
}

/* coloured smoke markers */
#define MAX_SMOKE 8
static struct { int on, col; double x, y, z; float t, acc; } smk[MAX_SMOKE];

void weapons_smoke(double x, double z, int colour, float seconds)
{
    int k = 0;
    for (int i = 0; i < MAX_SMOKE; i++) if (!smk[i].on || smk[i].t < smk[k].t) { k = i; if (!smk[i].on) break; }
    smk[k].on = 1; smk[k].col = colour; smk[k].x = x; smk[k].z = z;
    smk[k].y = scene_ground(x, z);
    smk[k].t = seconds; smk[k].acc = 0;
}

void weapons_clear_smoke(void) { memset(smk, 0, sizeof smk); }

static struct { int on; double x, z; char label[16]; } area;

void weapons_set_area(int on, double x, double z, const char *label)
{
    area.on = on; area.x = x; area.z = z;
    snprintf(area.label, sizeof area.label, "%s", label ? label : "TGT");
}

int weapons_targets(const Target **list) { *list = tg; return ntg; }

int weapons_targets_alive(void) { return weapons_alive(0, 0); }

void weapons_range_pos(double *x, double *z) { *x = W.range_x; *z = W.range_z; }
int weapons_gun_point(double *p) { memcpy(p, W.gun_p, sizeof W.gun_p); return W.gun_ok; }
void weapons_last_blast(double *p) { memcpy(p, last_blast, sizeof last_blast); }
int weapons_drop_point(double *p) { memcpy(p, W.drop_p, sizeof W.drop_p); return W.drop_ok; }

int weapons_find_site(double *px, double *pz, double radius)
{
    double cx = *px, cz = *pz, best_x = cx, best_z = cz;
    float best = 1e9f;
    int found = 0;
    for (int k = 0; k < 40; k++) {
        float ang = k * 2.39996f;                       /* a spiral outwards */
        double dist = radius * sqrt((k + 0.5) / 40.0);
        double x = cx + sin(ang) * dist, z = cz + cos(ang) * dist;
        Airport other;
        if (world_is_water(x, z) || airport_at(x, z, &other)) continue;
        double h[5] = {world_height(x, z), world_height(x + 250, z), world_height(x - 250, z), world_height(x, z + 250), world_height(x, z - 250)};
        double lo = h[0], hi = h[0];
        int wet = 0;
        for (int i = 0; i < 5; i++) { if (h[i] < lo) lo = h[i]; if (h[i] > hi) hi = h[i]; if (h[i] <= 1) wet = 1; }
        if (wet) continue;
        float score = (float)(hi - lo) + (float)(dist / radius) * 4;   /* flat first, then close */
        if (score < best) { best = score; best_x = x; best_z = z; found = 1; }
    }
    *px = best_x; *pz = best_z;
    return found;
}

/* a fairly flat bit of land about 7 km from the home airport */
static void find_range(void)
{
    Airport ap;
    if (!airport_by_id(G.home_cell, &ap) && !world_start_airport(&ap)) { W.range_ok = 0; return; }
    double best_x = ap.x + 7000, best_z = ap.z;
    float best = 1e9f;
    for (int k = 0; k < 24; k++) {
        float ang = ap.hdg + 1.2f + k * 0.2618f;
        double dist = k < 12 ? 7000 : 9500;
        double x = ap.x + sin(ang) * dist, z = ap.z + cos(ang) * dist;
        Airport other;
        if (world_is_water(x, z) || airport_at(x, z, &other)) continue;
        double h[5] = {world_height(x, z), world_height(x + 200, z), world_height(x - 200, z), world_height(x, z + 200), world_height(x, z - 200)};
        double lo = h[0], hi = h[0];
        int wet = 0;
        for (int i = 0; i < 5; i++) { if (h[i] < lo) lo = h[i]; if (h[i] > hi) hi = h[i]; if (h[i] <= 1) wet = 1; }
        if (wet) continue;
        float score = (float)(hi - lo);
        if (score < best) { best = score; best_x = x; best_z = z; }
        if (score < 12) break;
    }
    W.range_x = best_x;
    W.range_z = best_z;
    W.range_ok = 1;
}

/* the practice range: a column of trucks driving up and down a road, tanks, two AA guns,
 * a SAM launcher and a bunker. None of them shoot back yet. */
static void spawn_range(void)
{
    weapons_clear_group(0);
    if (!W.range_ok) return;
    float dir = world_bearing(W.range_x, W.range_z, G.ac.x, G.ac.z) + 1.5708f;   /* road across the way in */
    float sx = sinf(dir), sz = cosf(dir), cx = cosf(dir), cz = -sinf(dir);
    for (int i = 0; i < 6; i++) {
        int k = weapons_add_target(TGT_TRUCK, W.range_x + sx * (i * 32 - 80), W.range_z + sz * (i * 32 - 80), dir);
        if (k < 0) break;
        Target *t = &tg[k];
        t->speed = 6;
        t->road_x = W.range_x; t->road_z = W.range_z;
        t->road_len = 900;
        t->road_s = i * 32 - 80;
        t->road_dir = 1;
    }
    for (int i = 0; i < 4; i++)
        weapons_add_target(TGT_TANK, W.range_x + cx * (130 + (i & 1) * 25) + sx * (i * 45 - 70), W.range_z + cz * (130 + (i & 1) * 25) + sz * (i * 45 - 70), dir + srand1());
    weapons_add_target(TGT_AAA, W.range_x - cx * 170 + sx * 60, W.range_z - cz * 170 + sz * 60, dir + 3.1f);
    weapons_add_target(TGT_AAA, W.range_x - cx * 170 - sx * 120, W.range_z - cz * 170 - sz * 120, dir + 2.5f);
    weapons_add_target(TGT_SAM, W.range_x - cx * 260 - sx * 20, W.range_z - cz * 260 - sz * 20, dir + 1.0f);
    weapons_add_target(TGT_BUNKER, W.range_x + cx * 320 - sx * 200, W.range_z + cz * 320 - sz * 200, dir);
}

static void target_killed(int i)
{
    Target *t = &tg[i];
    t->alive = 0;
    t->hp = 0;
    t->burn_t = 0;
    t->speed = 0;
    if (W.lock == i) W.lock = -1;
    for (int k = 0; k < 5; k++) part_add(PK_FIRE, t->x + srand1() * 2, t->y + 1.5f, t->z + srand1() * 2, 3 + frand() * 2, 4, 0.8f + frand() * 0.4f, 3);
    part_add(PK_FLASH, t->x, t->y + 2, t->z, 8, 10, 0.35f, 0);
    play_at(SND_EXPLODE, t->x, t->y, t->z, 0.8f, 7000);
    if (t->side) toast(RGB(255, 110, 90), "Friendly %s hit!", TK[t->kind].name);
    else toast(RGB(140, 240, 160), "%s destroyed", TK[t->kind].name);
    if (t->group == 0 && weapons_targets_alive() == 0) {
        toast(RGB(140, 240, 160), "Range cleared! New targets in a minute");
        W.respawn_t = 60;
    }
}

static void damage(int i, float d)
{
    Target *t = &tg[i];
    if (!t->alive || d <= 0) return;
    t->hp -= d;
    if (t->hp <= 0) target_killed(i);
}

void weapons_hit_target(int i, float d) { if (i >= 0 && i < ntg) damage(i, d); }

/* a blast at a point: hurts every target inside it */
static void blast_at(double x, double y, double z, int wpn)
{
    last_blast[0] = x; last_blast[1] = y; last_blast[2] = z;
    const Blast *b = &BLAST[wpn];
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        if (!t->alive) continue;
        double dx = t->x - x, dy = (t->y + 1) - y, dz = t->z - z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz) - TK[t->kind].radius * 0.5f;
        if (d > b->r_max) continue;
        float f = d <= b->r_full ? 1.0f : 1.0f - (d - b->r_full) / (b->r_max - b->r_full);
        float mul = BLAST_MUL[TK[t->kind].armor];
        if (wpn == WPN_MAVERICK && TK[t->kind].armor == 2) mul = 1.0f;   /* made for tanks */
        damage(i, b->dmg * mul * f);
    }
    /* fire, smoke and dust */
    float s = b->flash;
    part_add(PK_FLASH, x, y + s * 0.3f, z, s, s * 2, 0.3f, 0);
    int n = wpn == WPN_ROCKETS ? 3 : 7;
    for (int k = 0; k < n; k++) {
        part_add(PK_FIRE, x + srand1() * s * 0.3f, y + frand() * s * 0.4f, z + srand1() * s * 0.3f, s * 0.35f, s * 0.6f, 0.6f + frand() * 0.4f, 4 + frand() * 6);
        part_add(PK_DUST, x + srand1() * s * 0.4f, y + 1, z + srand1() * s * 0.4f, s * 0.4f, s * 0.5f, 2.5f + frand() * 2, 2 + frand() * 3);
        part_add(PK_SMOKE, x + srand1() * s * 0.2f, y + s * 0.3f, z + srand1() * s * 0.2f, s * 0.4f, s * 0.4f, 4 + frand() * 3, 5 + frand() * 3);
    }
    play_at(SND_EXPLODE, x, y, z, wpn == WPN_ROCKETS ? 0.6f : 1.0f, wpn == WPN_ROCKETS ? 5000 : 12000);
}

static void update_targets(float dt)
{
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        if (!t->alive) {
            t->burn_t += dt;
            continue;
        }
        if (t->speed > 0) {
            t->road_s += t->road_dir * t->speed * dt;
            if (t->road_s > t->road_len / 2) { t->road_s = t->road_len / 2; t->road_dir = -1; }
            if (t->road_s < -t->road_len / 2) { t->road_s = -t->road_len / 2; t->road_dir = 1; }
            /* the road runs along the heading the column was given (they face the other way coming back) */
            t->x = t->road_x + sinf(t->hdg) * t->road_s;
            t->z = t->road_z + cosf(t->hdg) * t->road_s;
            target_y(t);
        }
    }
}

/* ------------------------------------------------------------------ the loadout */

static const char *LOADOUT_NAME[NUM_LOADOUTS] = {"Standard", "Tank hunter", "Bombs", "Laser bombs", "Rockets", "Gun only", "Deep strike (fuel tanks)"};
static const unsigned char LOADOUTS[NUM_LOADOUTS][AC_STATIONS] = {
    {STORE_AIM9X2, STORE_LAU68, STORE_AGM65, STORE_GBU12, STORE_MK82, STORE_NONE, STORE_MK82, STORE_GBU12, STORE_AGM65, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_LAU68, STORE_AGM65, STORE_AGM65, STORE_NONE, STORE_NONE, STORE_NONE, STORE_AGM65, STORE_AGM65, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_NONE, STORE_MK82, STORE_MK82, STORE_MK82, STORE_MK82, STORE_MK82, STORE_MK82, STORE_MK82, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_LAU68, STORE_GBU12, STORE_GBU12, STORE_NONE, STORE_NONE, STORE_NONE, STORE_GBU12, STORE_GBU12, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_LAU68, STORE_LAU68, STORE_LAU68, STORE_NONE, STORE_NONE, STORE_NONE, STORE_LAU68, STORE_LAU68, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_NONE, STORE_NONE, STORE_NONE, STORE_NONE, STORE_NONE, STORE_NONE, STORE_NONE, STORE_NONE, STORE_TGP, STORE_ECM},
    {STORE_AIM9X2, STORE_NONE, STORE_GBU12, STORE_FUEL, STORE_MK82, STORE_NONE, STORE_MK82, STORE_FUEL, STORE_GBU12, STORE_TGP, STORE_ECM},
};
static const int ST_TIP[] = {STORE_NONE, STORE_AIM9X2, STORE_ECM, -1};
static const int ST_OUTER[] = {STORE_NONE, STORE_LAU68, STORE_TGP, STORE_ECM, -1};
static const int ST_MID[] = {STORE_NONE, STORE_AGM65, STORE_MK82, STORE_GBU12, STORE_LAU68, -1};
static const int ST_INNER[] = {STORE_NONE, STORE_MK82, STORE_GBU12, -1};
static const int ST_ROOT[] = {STORE_NONE, STORE_AGM65, STORE_MK82, STORE_GBU12, STORE_LAU68, STORE_FUEL, -1};
static const int ST_CENTER[] = {STORE_NONE, STORE_MK82, STORE_GBU12, STORE_FUEL, -1};

const char *loadout_name(int i) { return i >= 0 && i < NUM_LOADOUTS ? LOADOUT_NAME[i] : ""; }

void loadout_apply(Aircraft *a, int i)
{
    if (i < 0 || i >= NUM_LOADOUTS) return;
    memcpy(a->stores, LOADOUTS[i], sizeof a->stores);
}

const int *loadout_station_stores(int s)
{
    switch (s) {
    case 0: case 10: return ST_TIP;
    case 1: case 9: return ST_OUTER;
    case 2: case 8: return ST_MID;
    case 3: case 7: return ST_ROOT;
    case 5: return ST_CENTER;
    default: return ST_INNER;
    }
}

/* ------------------------------------------------------------------ state */

void weapons_rearm(void)
{
    W.gun_rounds = GUN_ROUNDS;
    for (int i = 0; i < AC_STATIONS; i++) W.rockets[i] = G.ac.stores[i] == STORE_LAU68 ? 7 : 0;
    W.lock = -1;
    if (weapons_count(W.sel) == 0)
        for (int k = 0; k < WPN_COUNT; k++) if (weapons_count(k) > 0) { W.sel = k; break; }
}

void weapons_reset(void)
{
    memset(slugs, 0, sizeof slugs);
    memset(proj, 0, sizeof proj);
    memset(parts, 0, sizeof parts);
    weapons_clear_smoke();
    W.armed = 0;
    W.spin = 0;
    W.firing = 0;
    W.respawn_t = 0;
    weapons_rearm();
    find_range();
    spawn_range();
}

int weapons_armed(void) { return W.armed; }
void weapons_set_armed(int on)
{
    if (!a10() || W.armed == (on ? 1 : 0)) return;
    W.armed = on ? 1 : 0;
    audio_play(SND_CLICK, 0.6f, 1.0f);
    if (W.armed) toast(RGB(255, 120, 100), "Master arm ON: X gun, O %s, triangle weapon, square lock", WPN_NAME[W.sel]);
    else { toast(RGB(200, 230, 255), "Master arm SAFE: buttons back to normal"); W.firing = 0; }
}
int weapons_firing(void) { return W.firing; }
float weapons_gun_spin(void) { return W.spin; }
int weapons_gun_rounds(void) { return W.gun_rounds; }
int weapons_selected(void) { return W.sel; }
int weapons_lock(void) { return W.lock; }
const char *weapons_name(int w) { return w >= 0 && w < WPN_COUNT ? WPN_NAME[w] : ""; }

int weapons_count(int wpn)
{
    if (wpn < 0 || wpn >= WPN_COUNT) return 0;
    int n = 0;
    for (int i = 0; i < AC_STATIONS; i++) {
        if (wpn == WPN_ROCKETS) n += W.rockets[i];
        else if (G.ac.stores[i] == WPN_STORE[wpn]) n++;
    }
    return n;
}

/* ------------------------------------------------------------------ aiming */

static double ground_at(double x, double z) { return scene_ground(x, z); }

/* flies something from p with velocity v until it hits the ground. kind: 0 gun round, 1 bomb, 2 rocket.
 * Ground is checked every few steps and then the last part is narrowed down. Returns 1 if it lands. */
static int fly_path(int kind, const double *p0, const float *v0, double *hit, float *time)
{
    double p[3] = {p0[0], p0[1], p0[2]};
    float v[3] = {v0[0], v0[1], v0[2]};
    float dt = kind == 1 ? 0.05f : 0.02f, tmax = kind == 1 ? 60 : kind == 2 ? 7 : 3.5f;
    float t = 0, motor = kind == 2 ? 1.2f : 0;
    double last[3] = {p[0], p[1], p[2]};
    for (int step = 0; t < tmax; step++) {
        float sp = len3(v);
        float drag = kind == 0 ? GUN_DRAG : kind == 1 ? BOMB_DRAG : 0.00006f;
        float ax = -drag * sp * v[0], ay = -drag * sp * v[1] - GRAVITY, az = -drag * sp * v[2];
        if (t < motor && sp > 1) { ax += v[0] / sp * 320; ay += v[1] / sp * 320; az += v[2] / sp * 320; }
        v[0] += ax * dt; v[1] += ay * dt; v[2] += az * dt;
        p[0] += v[0] * dt; p[1] += v[1] * dt; p[2] += v[2] * dt;
        t += dt;
        if (step % 4 == 3 || t >= tmax) {
            if (p[1] < ground_at(p[0], p[2])) {
                /* between last and p: narrow it down */
                double a[3] = {last[0], last[1], last[2]}, b[3] = {p[0], p[1], p[2]};
                for (int k = 0; k < 6; k++) {
                    double m[3] = {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
                    if (m[1] < ground_at(m[0], m[2])) { b[0] = m[0]; b[1] = m[1]; b[2] = m[2]; }
                    else { a[0] = m[0]; a[1] = m[1]; a[2] = m[2]; }
                }
                hit[0] = b[0]; hit[1] = ground_at(b[0], b[2]); hit[2] = b[2];
                if (time) *time = t;
                return 1;
            }
            last[0] = p[0]; last[1] = p[1]; last[2] = p[2];
        }
    }
    return 0;
}

static void muzzle(double *p)
{
    float m[3] = {A10_HINGES[A10_H_GUN][0], A10_HINGES[A10_H_GUN][1], A10_HINGES[A10_H_GUN][2] + 0.6f};
    jet_point(m, &p[0], &p[1], &p[2]);
}

static int pick_station(int store, int want_side);

static void update_aim(void)
{
    const Aircraft *a = &G.ac;
    W.gun_ok = W.drop_ok = 0;
    if (!W.armed || a->on_ground) return;
    double p[3];
    muzzle(p);
    float v[3] = {a->vel[0] + a->rot[6] * GUN_SPEED, a->vel[1] + a->rot[7] * GUN_SPEED, a->vel[2] + a->rot[8] * GUN_SPEED};
    W.gun_ok = fly_path(0, p, v, W.gun_p, NULL);
    if (weapons_count(W.sel) == 0 || W.sel == WPN_MAVERICK) return;
    double q[3];
    float bv[3] = {a->vel[0], a->vel[1] - 2, a->vel[2]};
    /* from the hardpoint it will leave (the next one along) */
    int st = pick_station(WPN_STORE[W.sel], W.side);
    if (st >= 0) { jet_point(A10_STATIONS[st], &q[0], &q[1], &q[2]); q[1] -= 0.4; }
    else ac_to_world(a, 0, -0.6f, 1.0f, &q[0], &q[1], &q[2]);
    if (W.sel == WPN_ROCKETS) {
        bv[0] = a->vel[0] + a->rot[6] * 40; bv[1] = a->vel[1] + a->rot[7] * 40; bv[2] = a->vel[2] + a->rot[8] * 40;
        W.drop_ok = fly_path(2, q, bv, W.drop_p, &W.drop_time);
    } else {
        W.drop_ok = fly_path(1, q, bv, W.drop_p, &W.drop_time);
    }
}

/* the next target near the nose, after the one locked now */
static int next_lock(int from)
{
    const Aircraft *a = &G.ac;
    int best = -1, first = -1;
    float best_ang = 1e9f, first_ang = 1e9f, cur_ang = -1;
    if (from >= 0 && from < ntg) {
        double dx = tg[from].x - a->x, dy = tg[from].y - a->y, dz = tg[from].z - a->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        cur_ang = acosf(fminf(1, (float)((dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]) / d)));
    }
    for (int i = 0; i < ntg; i++) {
        if (!tg[i].alive || i == from || tg[i].side || !tg[i].marked) continue;
        double dx = tg[i].x - a->x, dy = tg[i].y + 1 - a->y, dz = tg[i].z - a->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        if (d > LOCK_RANGE || d < 300) continue;
        float ang = acosf(fminf(1, (float)((dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]) / d)));
        if (ang > LOCK_CONE) continue;
        ang += i * 1e-5f;   /* no two the same */
        if (ang < first_ang) { first_ang = ang; first = i; }
        if (ang > cur_ang && ang < best_ang) { best_ang = ang; best = i; }
    }
    return best >= 0 ? best : first;
}

/* ------------------------------------------------------------------ firing */

static int pick_station(int store, int want_side)
{
    int lo = -1, hi = -1;
    for (int i = 0; i < AC_STATIONS; i++) {
        int ok = store == STORE_LAU68 ? (G.ac.stores[i] == STORE_LAU68 && W.rockets[i] > 0) : G.ac.stores[i] == store;
        if (!ok) continue;
        if (lo < 0) lo = i;
        hi = i;
    }
    if (lo < 0) return -1;
    return want_side ? hi : lo;
}

static int proj_add(int wpn, int station, float speed_add)
{
    const Aircraft *a = &G.ac;
    for (int i = 0; i < MAX_PROJ; i++) {
        if (proj[i].on) continue;
        Proj *p = &proj[i];
        memset(p, 0, sizeof *p);
        p->on = 1;
        p->wpn = wpn;
        p->target = wpn == WPN_MAVERICK || wpn == WPN_GBU12 ? W.lock : -1;
        const float *st = A10_STATIONS[station];
        jet_point(st, &p->x, &p->y, &p->z);
        p->y -= 0.4;
        for (int k = 0; k < 3; k++) p->v[k] = a->vel[k] + a->rot[6 + k] * speed_add - a->rot[3 + k] * (wpn <= WPN_GBU12 ? 2.0f : 0.0f);
        if (wpn == WPN_ROCKETS) for (int k = 0; k < 3; k++) p->v[k] += srand1() * 1.8f;
        return i;
    }
    return -1;
}

static void release(void)
{
    Aircraft *a = &G.ac;
    int wpn = W.sel;
    if (weapons_count(wpn) == 0) {
        toast(RGB(255, 200, 90), "No %s left. Triangle: next weapon", WPN_NAME[wpn]);
        return;
    }
    if (wpn == WPN_MAVERICK) {
        if (W.lock < 0) {
            W.lock = next_lock(-1);
            if (W.lock < 0) toast(RGB(255, 200, 90), "Maverick: point the nose at a target to lock it");
            else { toast(RGB(140, 240, 160), "Locked %s. Press O again to fire", TK[tg[W.lock].kind].name); audio_play(SND_CLICK_BUTTON, 0.6f, 1.4f); }
            return;
        }
    }
    int st = pick_station(WPN_STORE[wpn], W.side);
    if (st < 0) return;
    W.side ^= 1;
    if (wpn == WPN_ROCKETS) {
        /* a pair: one from each side when we can */
        for (int k = 0; k < 2; k++) {
            int s = k == 0 ? st : pick_station(STORE_LAU68, W.side);
            if (s < 0) break;
            if (k == 1) W.side ^= 1;
            if (proj_add(WPN_ROCKETS, s, 40) >= 0) W.rockets[s]--;
        }
        play_at(SND_ROCKET, a->x, a->y, a->z, 0.9f, 3000);
    } else {
        if (proj_add(wpn, st, wpn == WPN_MAVERICK ? 25 : 0) < 0) return;
        a->stores[st] = STORE_NONE;
        if (wpn == WPN_MAVERICK) play_at(SND_MISSILE, a->x, a->y, a->z, 0.9f, 3000);
        else audio_play(SND_RELEASE, 0.8f, 1.0f);
    }
    if (weapons_count(wpn) == 0) {
        for (int k = 1; k < WPN_COUNT; k++) {
            int w = (wpn + k) % WPN_COUNT;
            if (weapons_count(w) > 0) { W.sel = w; break; }
        }
    }
}

unsigned weapons_input(const Input *in, float dt)
{
    (void)dt;
    unsigned used = 0;
    const Aircraft *a = &G.ac;
    if (!a10()) return 0;
    /* L and R together: master arm */
    if ((in->held & (BTN_L | BTN_R)) == (BTN_L | BTN_R)) {
        used |= BTN_L | BTN_R;
        if (in->pressed & (BTN_L | BTN_R)) weapons_set_armed(!W.armed);
    }
    if (!W.armed || a->on_ground || a->crashed) { W.firing = 0; return used; }
    used |= BTN_CROSS | BTN_CIRCLE | BTN_TRIANGLE | BTN_SQUARE;
    W.firing = (in->held & BTN_CROSS) && W.gun_rounds > 0;
    if (W.firing && G.tc_idx > 0) G.tc_idx = 0;
    if ((in->held & BTN_CROSS) && W.gun_rounds <= 0 && (in->pressed & BTN_CROSS)) toast(RGB(255, 200, 90), "Gun empty: land and rearm");
    if (in->pressed & BTN_CIRCLE) release();
    if (in->pressed & BTN_TRIANGLE) {
        for (int k = 1; k <= WPN_COUNT; k++) {
            int w = (W.sel + k) % WPN_COUNT;
            if (weapons_count(w) > 0 || k == WPN_COUNT) { W.sel = w; break; }
        }
        audio_play(SND_CLICK_KNOB, 0.6f, 1.0f);
        toast(RGB(200, 230, 255), "%s  (%d left)", WPN_NAME[W.sel], weapons_count(W.sel));
    }
    if (in->pressed & BTN_SQUARE) {
        int n = next_lock(W.lock);
        if (n < 0) toast(RGB(255, 200, 90), "No target in front of the nose (within 9 km)");
        else { W.lock = n; audio_play(SND_CLICK_BUTTON, 0.6f, 1.4f); }
    }
    return used;
}

/* ------------------------------------------------------------------ moving things on */

static void update_gun(float dt)
{
    Aircraft *a = &G.ac;
    int want = W.firing && W.armed && !a->on_ground;
    W.spin += (want ? 1 : -0.6f) * dt / GUN_SPINUP;
    W.spin = W.spin < 0 ? 0 : W.spin > 1 ? 1 : W.spin;
    W.barrel += W.spin * dt * 40.0f;
    if (W.barrel > 6.2832f) W.barrel -= 6.2832f;
    model_set_gun_spin(W.barrel);
    if (!want || W.spin < 0.99f) { W.fire_acc = 0; if (!want) W.firing = 0; return; }
    W.fire_acc += GUN_RATE * dt;
    int n = (int)W.fire_acc;
    if (n > W.gun_rounds) n = W.gun_rounds;
    if (n <= 0) return;
    W.fire_acc -= n;
    W.gun_rounds -= n;
    if (W.gun_rounds <= 0) W.firing = 0;
    /* recoil: about 40 kN against the jet */
    for (int k = 0; k < 3; k++) a->vel[k] -= a->rot[6 + k] * 2.8f * dt;
    /* one batch for this frame's rounds; a tracer if one of them is a 5th round */
    double p[3];
    muzzle(p);
    int tracer = (W.round_count / 5) != ((W.round_count + n) / 5);
    W.round_count += n;
    for (int i = 0; i < MAX_SLUGS; i++) {
        if (slugs[i].on) continue;
        Slug *s = &slugs[i];
        s->on = 1; s->n = n; s->tracer = tracer; s->life = 3.5f;
        s->x = p[0]; s->y = p[1]; s->z = p[2];
        /* a spread of about 5 milliradians */
        float sx = srand1() * 0.004f, sy = srand1() * 0.004f;
        for (int k = 0; k < 3; k++) s->v[k] = a->vel[k] + (a->rot[6 + k] + a->rot[k] * sx + a->rot[3 + k] * sy) * GUN_SPEED;
        /* step it once so it starts ahead of the nose */
        s->x += s->v[0] * dt * 0.5f; s->y += s->v[1] * dt * 0.5f; s->z += s->v[2] * dt * 0.5f;
        break;
    }
}

/* does the segment a->b pass within r of the point c? t gets where (0..1) */
static int seg_hits(const double *a, const double *b, double cx, double cy, double cz, float r, float *t)
{
    double dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    double fx = cx - a[0], fy = cy - a[1], fz = cz - a[2];
    double dd = dx * dx + dy * dy + dz * dz;
    double u = dd > 0 ? (fx * dx + fy * dy + fz * dz) / dd : 0;
    if (u < 0) u = 0;
    if (u > 1) u = 1;
    double ex = a[0] + dx * u - cx, ey = a[1] + dy * u - cy, ez = a[2] + dz * u - cz;
    if (ex * ex + ey * ey + ez * ez > (double)r * r) return 0;
    *t = (float)u;
    return 1;
}

static void gun_impact(Slug *s, double x, double y, double z)
{
    /* the rounds land spread over a few metres; damage falls off from the middle */
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        if (!t->alive) continue;
        double dx = t->x - x, dz = t->z - z;
        float d = (float)sqrt(dx * dx + dz * dz);
        float r = TK[t->kind].radius + 3;
        if (d > r || fabs(t->y + 1 - y) > 6) continue;
        float f = 1.0f - d / r * 0.6f;
        damage(i, s->n * GUN_DMG[TK[t->kind].armor] * f);
    }
    part_add(PK_DUST, x, y + 1.5, z, 2.5f, 5, 1.4f + frand(), 2.0f);
    part_add(PK_SPARK, x, y + 0.8, z, 1.8f, 3, 0.18f, 0);
    static float snd_t;
    if (G.time_real - snd_t > 0.12f) { snd_t = G.time_real; play_at(SND_GUN_HIT, x, y, z, 0.7f, 3500); }
}

static void update_slugs(float dt)
{
    for (int i = 0; i < MAX_SLUGS; i++) {
        Slug *s = &slugs[i];
        if (!s->on) continue;
        float sp = len3(s->v);
        for (int k = 0; k < 3; k++) s->v[k] -= GUN_DRAG * sp * s->v[k] * dt;
        s->v[1] -= GRAVITY * dt;
        double a[3] = {s->x, s->y, s->z};
        double b[3] = {s->x + s->v[0] * dt, s->y + s->v[1] * dt, s->z + s->v[2] * dt};
        s->life -= dt;
        /* hit a target on the way? */
        int hit = 0;
        for (int t = 0; t < ntg && !hit; t++) {
            if (!tg[t].alive) continue;
            float u;
            if (seg_hits(a, b, tg[t].x, tg[t].y + TK[tg[t].kind].height * 0.5f, tg[t].z, TK[tg[t].kind].radius, &u)) {
                gun_impact(s, a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u, a[2] + (b[2] - a[2]) * u);
                hit = 1;
            }
        }
        if (!hit) {
            double g = ground_at(b[0], b[2]);
            if (b[1] < g) {
                /* where it went in, between a and b */
                double ga = ground_at(a[0], a[2]);
                double ha = a[1] - ga, hb = b[1] - g;
                float u = ha - hb > 1e-6 ? (float)(ha / (ha - hb)) : 1;
                double x = a[0] + (b[0] - a[0]) * u, z = a[2] + (b[2] - a[2]) * u;
                gun_impact(s, x, ground_at(x, z), z);
                hit = 1;
            }
        }
        if (hit || s->life <= 0) { s->on = 0; continue; }
        s->x = b[0]; s->y = b[1]; s->z = b[2];
    }
}

static void update_proj(float dt)
{
    for (int i = 0; i < MAX_PROJ; i++) {
        Proj *p = &proj[i];
        if (!p->on) continue;
        p->t += dt;
        float sp = len3(p->v);
        float acc[3] = {0, -GRAVITY, 0};
        Target *t = p->target >= 0 && p->target < ntg && tg[p->target].alive ? &tg[p->target] : NULL;
        if (p->wpn == WPN_MK82 || (p->wpn == WPN_GBU12 && !t)) {
            for (int k = 0; k < 3; k++) acc[k] -= BOMB_DRAG * sp * p->v[k];
        } else if (p->wpn == WPN_GBU12) {
            /* steers its fins toward the laser spot on the target (the targeting pod keeps it lit) */
            for (int k = 0; k < 3; k++) acc[k] -= BOMB_DRAG * sp * p->v[k];
            double dx = t->x - p->x, dy = t->y + 1 - p->y, dz = t->z - p->z;
            float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
            if (d > 1) {
                float want[3] = {(float)(dx / d) * sp, (float)(dy / d) * sp, (float)(dz / d) * sp};
                float c[3] = {(want[0] - p->v[0]) * 1.2f, (want[1] - p->v[1]) * 1.2f, (want[2] - p->v[2]) * 1.2f};
                float cl = len3(c);
                if (cl > 30) for (int k = 0; k < 3; k++) c[k] *= 30 / cl;
                for (int k = 0; k < 3; k++) acc[k] += c[k];
            }
        } else if (p->wpn == WPN_ROCKETS) {
            for (int k = 0; k < 3; k++) acc[k] -= 0.00006f * sp * p->v[k];
            if (p->t < 1.2f && sp > 1) for (int k = 0; k < 3; k++) acc[k] += p->v[k] / sp * 320;
            if (p->t < 1.2f && cam_dist(p->x, p->y, p->z) < 4000) part_add(PK_TRAIL, p->x, p->y, p->z, 0.8f, 3, 1.2f, 0.5f);
        } else if (p->wpn == WPN_MAVERICK) {
            /* rocket motor, then it flies itself to the target it was locked on */
            acc[1] = 0;
            if (sp < 330 && sp > 1) for (int k = 0; k < 3; k++) acc[k] += p->v[k] / sp * 90;
            if (t && p->t > 0.4f) {
                float tgo = 0;
                double dx = t->x - p->x, dy = t->y + 1 - p->y, dz = t->z - p->z;
                float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
                if (sp > 1) tgo = d / sp;
                float tv = t->speed * t->road_dir;
                dx += sinf(t->hdg) * tv * tgo; dz += cosf(t->hdg) * tv * tgo;
                d = (float)sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 1) {
                    float want[3] = {(float)(dx / d) * sp, (float)(dy / d) * sp, (float)(dz / d) * sp};
                    float c[3] = {(want[0] - p->v[0]) * 3, (want[1] - p->v[1]) * 3, (want[2] - p->v[2]) * 3};
                    float cl = len3(c);
                    if (cl > 150) for (int k = 0; k < 3; k++) c[k] *= 150 / cl;
                    for (int k = 0; k < 3; k++) acc[k] += c[k];
                }
            } else if (!t) acc[1] = -GRAVITY;
            if (cam_dist(p->x, p->y, p->z) < 5000 && p->t < 20) part_add(PK_TRAIL, p->x, p->y, p->z, 1.0f, 4, 1.6f, 0.5f);
        }
        for (int k = 0; k < 3; k++) p->v[k] += acc[k] * dt;
        double a[3] = {p->x, p->y, p->z};
        double b[3] = {p->x + p->v[0] * dt, p->y + p->v[1] * dt, p->z + p->v[2] * dt};
        int boom = 0;
        double bx = b[0], by = b[1], bz = b[2];
        /* a direct hit on any target on the way */
        for (int k = 0; k < ntg && !boom; k++) {
            if (!tg[k].alive) continue;
            float u;
            if (seg_hits(a, b, tg[k].x, tg[k].y + TK[tg[k].kind].height * 0.5f, tg[k].z, TK[tg[k].kind].radius, &u)) {
                bx = a[0] + (b[0] - a[0]) * u; by = a[1] + (b[1] - a[1]) * u; bz = a[2] + (b[2] - a[2]) * u;
                boom = 1;
            }
        }
        if (!boom) {
            double g = ground_at(b[0], b[2]);
            if (b[1] < g) { by = g; boom = 1; }
        }
        if (boom || p->t > 70) {
            if (boom) blast_at(bx, by, bz, p->wpn);
            p->on = 0;
            continue;
        }
        p->x = b[0]; p->y = b[1]; p->z = b[2];
    }
}

static void update_parts(float dt)
{
    for (int i = 0; i < MAX_PARTS; i++) {
        Part *p = &parts[i];
        if (!p->on) continue;
        p->life -= dt;
        if (p->life <= 0) { p->on = 0; continue; }
        p->y += p->vy * dt;
        p->size += p->grow * dt;
        if (p->kind == PK_SMOKE || p->kind == PK_DUST) p->vy *= 1 - dt * 0.3f;
    }
}

void weapons_update(float dt)
{
    if (dt <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    if (!a10()) { W.armed = 0; W.firing = 0; }
    if (W.armed && (G.ac.crashed || G.mode == M_WALK)) { W.armed = 0; W.firing = 0; }
    update_gun(dt);
    update_slugs(dt);
    update_proj(dt);
    update_targets(dt);
    update_parts(dt);
    if (W.lock >= 0 && (W.lock >= ntg || !tg[W.lock].alive)) W.lock = -1;
    if (W.lock >= 0) {
        double dx = tg[W.lock].x - G.ac.x, dz = tg[W.lock].z - G.ac.z;
        if (dx * dx + dz * dz > 14000.0 * 14000.0) W.lock = -1;
    }
    /* burning wrecks smoke (only near the camera) */
    W.smoke_t -= dt;
    if (W.smoke_t <= 0) {
        W.smoke_t = 0.25f;
        for (int i = 0; i < ntg; i++) {
            Target *t = &tg[i];
            if (t->alive || t->burn_t > 120 || cam_dist(t->x, t->y, t->z) > 8000) continue;
            part_add(PK_SMOKE, t->x + srand1(), t->y + 2, t->z + srand1(), 2.5f, 3.5f, 5 + frand() * 2, 4 + frand() * 2);
            if (frand() < 0.5f) part_add(PK_FIRE, t->x + srand1(), t->y + 1.2f, t->z + srand1(), 1.5f, 1, 0.5f, 2);
        }
    }
    for (int i = 0; i < MAX_SMOKE; i++) {
        if (!smk[i].on) continue;
        smk[i].t -= dt;
        if (smk[i].t <= 0) { smk[i].on = 0; continue; }
        smk[i].acc += dt;
        while (smk[i].acc > 0.2f) {
            smk[i].acc -= 0.2f;
            part_add(PK_SMOKE_G + smk[i].col, smk[i].x + srand1(), smk[i].y + 1, smk[i].z + srand1(), 2.0f, 4.0f, 7 + frand() * 2, 3.5f + frand());
        }
    }
    if (W.respawn_t > 0) {
        W.respawn_t -= dt;
        if (W.respawn_t <= 0) {
            W.respawn_t = 0;
            find_range();
            spawn_range();
            toast(RGB(200, 230, 255), "New targets on the range");
        }
    }
    update_aim();
}

/* ------------------------------------------------------------------ drawing */

static Mesh m_tgt[TGT_COUNT], m_rocket, m_panel;
static int meshes_built;

static void build_meshes(void)
{
    u32 olive = RGB(92, 98, 62), dark = RGB(40, 40, 36), canvas = RGB(110, 108, 78), tank = RGB(70, 82, 56);
    Mesh *m = &m_tgt[TGT_TRUCK];
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 1.3f, 2.5f, 1.1f, 0.85f, 0.8f, olive);      /* cab */
    mesh_box(m, 0, 1.45f, -0.9f, 1.2f, 1.0f, 2.3f, canvas);    /* covered back */
    mesh_box(m, 0, 0.55f, 0.2f, 0.9f, 0.15f, 3.2f, dark);      /* chassis */
    for (int s = -1; s <= 1; s += 2) {
        mesh_box(m, s * 1.05f, 0.45f, 2.5f, 0.18f, 0.45f, 0.45f, dark);
        mesh_box(m, s * 1.05f, 0.45f, -0.6f, 0.18f, 0.45f, 0.45f, dark);
        mesh_box(m, s * 1.05f, 0.45f, -1.9f, 0.18f, 0.45f, 0.45f, dark);
    }
    m = &m_tgt[TGT_TANK];
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0.95f, 0, 1.55f, 0.45f, 3.1f, tank);        /* hull */
    mesh_box(m, -1.55f, 0.55f, 0, 0.35f, 0.55f, 3.3f, dark);   /* tracks */
    mesh_box(m, 1.55f, 0.55f, 0, 0.35f, 0.55f, 3.3f, dark);
    mesh_box(m, 0, 1.7f, -0.3f, 1.1f, 0.32f, 1.3f, tank);      /* turret */
    mesh_box(m, 0, 1.75f, 2.9f, 0.09f, 0.09f, 2.1f, dark);     /* gun */
    m = &m_tgt[TGT_AAA];
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0.6f, 0, 1.4f, 0.4f, 2.6f, tank);
    mesh_box(m, 0, 1.35f, -0.2f, 0.9f, 0.4f, 0.9f, olive);
    mesh_box(m, -0.35f, 1.9f, 1.4f, 0.07f, 0.07f, 1.6f, dark);
    mesh_box(m, 0.35f, 1.9f, 1.4f, 0.07f, 0.07f, 1.6f, dark);
    for (int s = -1; s <= 1; s += 2) mesh_box(m, s * 1.25f, 0.4f, 0, 0.25f, 0.4f, 2.4f, dark);
    m = &m_tgt[TGT_BUNKER];
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 1.3f, 0, 6.0f, 1.3f, 5.0f, RGB(120, 118, 108));
    mesh_box(m, 0, 2.75f, 0, 5.2f, 0.2f, 4.2f, RGB(96, 104, 70));
    mesh_box(m, 0, 1.6f, 5.0f, 3.0f, 0.25f, 0.05f, dark);      /* firing slit */
    m = &m_tgt[TGT_SAM];
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0.9f, 0, 1.3f, 0.5f, 3.6f, olive);
    mesh_box(m, 0, 1.6f, 2.6f, 1.1f, 0.4f, 0.8f, olive);
    mesh_box(m, -0.5f, 2.1f, -0.3f, 0.28f, 0.28f, 2.6f, RGB(210, 210, 200));
    mesh_box(m, 0.5f, 2.1f, -0.3f, 0.28f, 0.28f, 2.6f, RGB(210, 210, 200));
    for (int s = -1; s <= 1; s += 2) { mesh_box(m, s * 1.1f, 0.45f, 2.2f, 0.18f, 0.45f, 0.45f, dark); mesh_box(m, s * 1.1f, 0.45f, -1.8f, 0.18f, 0.45f, 0.45f, dark); }
    mesh_init(&m_panel, NULL, 0);
    mesh_box(&m_panel, 0, 0.02f, 0, 0.7f, 0.02f, 0.9f, RGB(255, 120, 30));
    mesh_glow_last(&m_panel, 24);
    mesh_init(&m_rocket, NULL, 0);
    mesh_box(&m_rocket, 0, 0, 0, 0.04f, 0.04f, 0.7f, RGB(200, 200, 190));
    meshes_built = 1;
}

static void xf_heading(Xform *xf, double x, double y, double z, float hdg)
{
    xf->x = x; xf->y = y; xf->z = z;
    rot_from_hpb(xf->rot, hdg, 0, 0);
}

static void xf_dir(Xform *xf, double x, double y, double z, const float *v)
{
    float f[3] = {v[0], v[1], v[2]};
    float l = len3(f);
    if (l < 1e-3f) { f[0] = 0; f[1] = -1; f[2] = 0.001f; l = 1; }
    f[0] /= l; f[1] /= l; f[2] /= l;
    float up0[3] = {0, 1, 0}, r[3], u[3];
    v3_cross(r, up0, f);
    if (len3(r) < 1e-3f) { r[0] = 1; r[1] = 0; r[2] = 0; }
    v3_norm(r);
    v3_cross(u, f, r);
    xf->x = x; xf->y = y; xf->z = z;
    memcpy(xf->rot, r, sizeof r);
    memcpy(xf->rot + 3, u, sizeof u);
    memcpy(xf->rot + 6, f, sizeof f);
}

/* a flat square facing the camera, added to a batch (corners relative to the camera) */
typedef struct { R3DVert v[MAX_PARTS * 4 + 4 * MAX_SLUGS]; uint16_t idx[(MAX_PARTS + MAX_SLUGS) * 6]; int nv, ni; } Batch;
static Batch g_add, g_half;

static void batch_quad(Batch *b, const float *c0, const float *c1, const float *c2, const float *c3, int r, int g, int bl)
{
    if (b->nv + 4 > (int)(sizeof b->v / sizeof b->v[0])) return;
    const float *c[4] = {c0, c1, c2, c3};
    for (int k = 0; k < 4; k++) b->v[b->nv + k] = (R3DVert){c[k][0], c[k][1], c[k][2], 0, 0, (uint8_t)r, (uint8_t)g, (uint8_t)bl, 255};
    uint16_t o = (uint16_t)b->nv;
    uint16_t *ix = b->idx + b->ni;
    ix[0] = o; ix[1] = o + 1; ix[2] = o + 2; ix[3] = o; ix[4] = o + 2; ix[5] = o + 3;
    b->nv += 4;
    b->ni += 6;
}

static void batch_sprite(Batch *b, double x, double y, double z, float s, float spin, int r, int g, int bl)
{
    const R3DCam *cam = r3d_camera();
    float px = (float)(x - cam->x), py = (float)(y - cam->y), pz = (float)(z - cam->z);
    /* never smaller than a couple of pixels, so far-off hits and fires still show on the small screen */
    float dmin = sqrtf(px * px + py * py + pz * pz) * 0.006f;
    if (s < dmin) s = dmin;
    float cs = cosf(spin) * s, sn = sinf(spin) * s;
    float ax[3], ay[3];
    for (int k = 0; k < 3; k++) { ax[k] = cam->right[k] * cs + cam->up[k] * sn; ay[k] = -cam->right[k] * sn + cam->up[k] * cs; }
    float c0[3] = {px - ax[0] - ay[0], py - ax[1] - ay[1], pz - ax[2] - ay[2]};
    float c1[3] = {px + ax[0] - ay[0], py + ax[1] - ay[1], pz + ax[2] - ay[2]};
    float c2[3] = {px + ax[0] + ay[0], py + ax[1] + ay[1], pz + ax[2] + ay[2]};
    float c3[3] = {px - ax[0] + ay[0], py - ax[1] + ay[1], pz - ax[2] + ay[2]};
    batch_quad(b, c0, c1, c2, c3, r, g, bl);
}

/* a streak from a to b, w wide, turned to face the camera */
static void batch_streak(Batch *b, double ax, double ay, double az, double bx, double by, double bz, float w, int r, int g, int bl)
{
    const R3DCam *cam = r3d_camera();
    float a[3] = {(float)(ax - cam->x), (float)(ay - cam->y), (float)(az - cam->z)};
    float e[3] = {(float)(bx - cam->x), (float)(by - cam->y), (float)(bz - cam->z)};
    float d[3] = {e[0] - a[0], e[1] - a[1], e[2] - a[2]}, side[3];
    v3_cross(side, d, a);
    float l = len3(side);
    if (l < 1e-6f) return;
    for (int k = 0; k < 3; k++) side[k] *= w / l;
    float c0[3] = {a[0] - side[0], a[1] - side[1], a[2] - side[2]};
    float c1[3] = {a[0] + side[0], a[1] + side[1], a[2] + side[2]};
    float c2[3] = {e[0] + side[0], e[1] + side[1], e[2] + side[2]};
    float c3[3] = {e[0] - side[0], e[1] - side[1], e[2] - side[2]};
    batch_quad(b, c0, c1, c2, c3, r, g, bl);
}

void weapons_draw(void)
{
    if (!meshes_built) build_meshes();
    const R3DCam *cam = r3d_camera();
    float night = SL.night;
    /* targets and wrecks */
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        double dx = t->x - cam->x, dz = t->z - cam->z;
        if (dx * dx + dz * dz > DRAW_TARGETS * DRAW_TARGETS) continue;
        Xform xf;
        xf_heading(&xf, t->x, t->y, t->z, t->hdg + (t->road_dir < 0 ? 3.14159f : 0));
        if (t->alive) {
            mesh_draw(&m_tgt[t->kind], &xf);
            if (t->side) {   /* orange recognition panel on the roof */
                static const float roof[TGT_COUNT] = {2.48f, 2.04f, 1.78f, 2.97f, 2.4f};
                Xform px;
                xf_heading(&px, t->x, t->y + roof[t->kind], t->z, t->hdg);
                mesh_draw(&m_panel, &px);
            }
        } else {
            mesh_draw_ex(&m_tgt[t->kind], &xf, NULL, 0, 0.28f);
            if (t->burn_t < 120) {
                float fl = 0.7f + 0.3f * sinf(G.time_real * 17 + i * 3.1f);
                model_glow(t->x, t->y + 1.6, t->z, 2.6f * fl, (int)(200 * fl), (int)(90 * fl), 20);
            }
        }
    }
    /* bombs, rockets and missiles */
    for (int i = 0; i < MAX_PROJ; i++) {
        Proj *p = &proj[i];
        if (!p->on || cam_dist(p->x, p->y, p->z) > 5000) continue;
        Xform xf;
        xf_dir(&xf, p->x, p->y, p->z, p->v);
        if (p->wpn == WPN_ROCKETS) mesh_draw(&m_rocket, &xf);
        else {
            const Mesh *m = model_store(WPN_STORE[p->wpn]);
            if (m) mesh_draw(m, &xf);
        }
        if ((p->wpn == WPN_ROCKETS && p->t < 1.2f) || (p->wpn == WPN_MAVERICK && p->t < 20)) {
            float sp = len3(p->v) + 1;
            model_glow(p->x - p->v[0] / sp * 1.2, p->y - p->v[1] / sp * 1.2, p->z - p->v[2] / sp * 1.2, 0.9f, 255, 200, 90);
        }
    }
    /* muzzle flash */
    if (W.firing && W.spin > 0.99f && (int)(G.time_real * 30) % 2 == 0) {
        double p[3];
        muzzle(p);
        model_glow(p[0], p[1], p[2], 1.1f, 255, 210, 120);
    }
    /* tracers, fire, smoke and dust: two batches */
    g_add.nv = g_add.ni = g_half.nv = g_half.ni = 0;
    for (int i = 0; i < MAX_SLUGS; i++) {
        Slug *s = &slugs[i];
        if (!s->on || !s->tracer) continue;
        float sp = len3(s->v);
        if (sp < 1) continue;
        float l = 40.0f / sp;
        /* at least a pixel or so wide however far away, or a burst is invisible */
        float w = cam_dist(s->x, s->y, s->z) * 0.005f;
        batch_streak(&g_add, s->x - s->v[0] * l, s->y - s->v[1] * l, s->z - s->v[2] * l, s->x, s->y, s->z, w < 0.4f ? 0.4f : w, 255, 190, 80);
    }
    float shade = 1.0f - night * 0.75f;
    for (int i = 0; i < MAX_PARTS; i++) {
        Part *p = &parts[i];
        if (!p->on) continue;
        float f = p->life / p->max;
        float spin = i * 0.7f + p->life * 0.3f;
        switch (p->kind) {
        case PK_DUST: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(150 * shade), (int)(128 * shade), (int)(92 * shade)); break;
        case PK_SMOKE: { int c = (int)((50 + 50 * (1 - f)) * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_TRAIL: { int c = (int)(205 * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_SMOKE_G: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(70 * shade), (int)(215 * shade), (int)(80 * shade)); break;
        case PK_SMOKE_R: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(230 * shade), (int)(70 * shade), (int)(55 * shade)); break;
        case PK_SMOKE_W: { int c = (int)(235 * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_FIRE: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, (int)(255 * f), (int)(140 * f), (int)(40 * f)); break;
        case PK_SPARK: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, 255, (int)(220 * f), (int)(120 * f)); break;
        case PK_FLASH: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, 255, (int)(230 * f), (int)(160 * f)); break;
        }
    }
    if (g_half.ni) {
        r3d_set_model_identity(cam->x, cam->y, cam->z);
        r3d_draw(g_half.v, g_half.nv, g_half.idx, g_half.ni / 3, NULL, R3D_HALF | R3D_NO_ZWRITE | R3D_TWO_SIDED);
    }
    if (g_add.ni) {
        r3d_set_model_identity(cam->x, cam->y, cam->z);
        r3d_draw(g_add.v, g_add.nv, g_add.idx, g_add.ni / 3, NULL, R3D_ADD | R3D_NO_ZWRITE | R3D_NO_FOG | R3D_TWO_SIDED);
    }
}

/* ------------------------------------------------------------------ HUD */

#define HUD_G RGBA(110, 255, 140, 235)
#define HUD_G2 RGBA(110, 255, 140, 150)

/* text that shrinks to fit a width */
static void fit_text(float x, float y, float size, float maxw, unsigned col, const char *s)
{
    float tw = gfx_text_width(size, s);
    if (tw > maxw) size *= maxw / tw;
    gfx_text(x, y + (size < 12 ? 1 : 0), size, col, s);
}

static int to_screen(double x, double y, double z, float *sx, float *sy)
{
    float px, py, d;
    if (!r3d_project(x, y, z, &px, &py, &d) || d <= 0.5f) return 0;
    *sx = px * (SCREEN_W / (float)R3D_W);
    *sy = py * (SCREEN_H / (float)R3D_H);
    return *sx > -50 && *sx < SCREEN_W + 50 && *sy > -50 && *sy < SCREEN_H + 50;
}

static void fmt_km(char *b, int n, double m)
{
    if (G.set.units == 0) snprintf(b, n, "%.1f NM", m / 1852.0);
    else snprintf(b, n, "%.1f KM", m / 1000.0);
}

void weapons_hud(int cockpit, int level)
{
    const Aircraft *a = &G.ac;
    if (!a10() || a->crashed) return;
    char buf[64];
    float sx, sy;
    /* boxes on the targets you can see (armed only, so the range isn't marked all the time) */
    if (W.armed) {
        for (int i = 0; i < ntg; i++) {
            Target *t = &tg[i];
            if (!t->alive || t->side || !t->marked) continue;
            double dx = t->x - a->x, dz = t->z - a->z;
            if (dx * dx + dz * dz > 10000.0 * 10000.0) continue;
            if (!to_screen(t->x, t->y + 1.5, t->z, &sx, &sy)) continue;
            if (i == W.lock) {
                gfx_frame(sx - 12, sy - 12, 24, 24, 2, HUD_G);
                gfx_line(sx - 18, sy, sx - 12, sy, 2, HUD_G); gfx_line(sx + 12, sy, sx + 18, sy, 2, HUD_G);
                gfx_line(sx, sy - 18, sx, sy - 12, 2, HUD_G); gfx_line(sx, sy + 12, sx, sy + 18, 2, HUD_G);
            } else {
                float r = 5;
                gfx_line(sx, sy - r, sx + r, sy, 1.2f, HUD_G2); gfx_line(sx + r, sy, sx, sy + r, 1.2f, HUD_G2);
                gfx_line(sx, sy + r, sx - r, sy, 1.2f, HUD_G2); gfx_line(sx - r, sy, sx, sy - r, 1.2f, HUD_G2);
            }
        }
        /* the gun pipper: where the rounds would land now */
        if (W.gun_ok && to_screen(W.gun_p[0], W.gun_p[1], W.gun_p[2], &sx, &sy)) {
            double dx = W.gun_p[0] - a->x, dy = W.gun_p[1] - a->y, dz = W.gun_p[2] - a->z;
            float range = (float)sqrt(dx * dx + dy * dy + dz * dz);
            gfx_ring(sx, sy, 16, 1.6f, HUD_G);
            gfx_circle(sx, sy, 2, HUD_G);
            /* the ring's tick shows the range: a full turn is 4 km */
            float f = fminf(range / 4000.0f, 1.0f) * 6.2832f;
            gfx_line(sx + sinf(f) * 16, sy - cosf(f) * 16, sx + sinf(f) * 21, sy - cosf(f) * 21, 2, HUD_G);
            if (range < 1200) gfx_text_c(sx, sy + 20, 11, HUD_G, "IN RANGE");
        }
        /* the bomb or rocket fall line and the dot where it lands */
        if (W.drop_ok && to_screen(W.drop_p[0], W.drop_p[1], W.drop_p[2], &sx, &sy)) {
            float fx, fy;
            float spd = len3(a->vel);
            if (spd > 1 && to_screen(a->x + a->vel[0] / spd * 1000, a->y + a->vel[1] / spd * 1000, a->z + a->vel[2] / spd * 1000, &fx, &fy))
                gfx_line(fx, fy, sx, sy, 1.2f, HUD_G2);
            if (W.sel == WPN_ROCKETS) gfx_ring(sx, sy, 7, 1.5f, HUD_G);
            else { gfx_circle(sx, sy, 4, HUD_G); gfx_line(sx - 12, sy, sx - 6, sy, 1.5f, HUD_G); gfx_line(sx + 6, sy, sx + 12, sy, 1.5f, HUD_G); }
        }
    }
    if (level >= 2) return;
    /* the weapons panel: top right in the cockpit, under the instruments outside */
    float px = SCREEN_W - 282, py = cockpit ? 52 : 184, w = 272;
    gfx_panel(px, py, w, 88);
    if (W.armed) {
        gfx_text(px + 12, py + 6, 16, RGB(255, 110, 90), "ARMED");
        gfx_text_r(px + w - 12, py + 8, 12, RGB(150, 170, 190), "L+R: safe");
    } else {
        gfx_text(px + 12, py + 6, 16, RGB(150, 170, 190), "SAFE");
        gfx_text_r(px + w - 12, py + 8, 12, RGB(150, 170, 190), "L+R or ARM: arm");
    }
    snprintf(buf, sizeof buf, "GUN %d", W.gun_rounds);
    gfx_text(px + 12, py + 28, 15, W.gun_rounds ? RGB(235, 242, 250) : RGB(255, 100, 90), buf);
    snprintf(buf, sizeof buf, "%s x%d", WPN_NAME[W.sel], weapons_count(W.sel));
    gfx_text_r(px + w - 12, py + 28, 15, weapons_count(W.sel) ? RGB(120, 210, 255) : RGB(150, 170, 190), buf);
    char line[64];
    unsigned col = RGB(150, 170, 190);
    line[0] = 0;
    if (W.lock >= 0) {
        Target *t = &tg[W.lock];
        fmt_km(buf, sizeof buf, world_dist(a->x, a->z, t->x, t->z));
        snprintf(line, sizeof line, "LOCK %s  %s", TK[t->kind].name, buf);
        col = RGB(140, 240, 160);
    } else if (area.on) {
        fmt_km(buf, sizeof buf, world_dist(a->x, a->z, area.x, area.z));
        int deg = (int)lroundf(world_bearing(a->x, a->z, area.x, area.z) * 57.29578f) % 360;
        snprintf(line, sizeof line, "%s %03d  %s  %d left", area.label, deg ? deg : 360, buf, weapons_alive(1, 0));
        col = RGB(255, 210, 120);
    } else if (weapons_targets_alive() > 0 && W.range_ok) {
        fmt_km(buf, sizeof buf, world_dist(a->x, a->z, W.range_x, W.range_z));
        int deg = (int)lroundf(world_bearing(a->x, a->z, W.range_x, W.range_z) * 57.29578f) % 360;
        snprintf(line, sizeof line, "RANGE %03d  %s  %d left", deg ? deg : 360, buf, weapons_targets_alive());
    } else if (W.respawn_t > 0) {
        snprintf(line, sizeof line, "New targets in %d s", (int)W.respawn_t + 1);
    }
    if (line[0]) fit_text(px + 12, py + 50, 14, w - 24, col, line);
    const char *hint = W.armed && !a->on_ground ? "X gun  O fire  /\\ weapon  [] lock"
                     : W.armed ? "Weapons work once you're in the air"
                     : "Pause menu: Load weapons (when parked)";
    fit_text(px + 12, py + 69, 12, w - 24, RGB(150, 170, 190), hint);
}
