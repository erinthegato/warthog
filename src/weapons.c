/* weapons.c - the GAU-8 gun, Mk-82 and GBU-12 bombs, 70 mm rockets and Maverick missiles,
 * the targets on the practice range, and the fire, smoke and dust they make.
 *
 * Everything here is kept cheap to draw: bullets are flown in small batches (one per frame),
 * only every 5th round is a tracer, and smoke, fire and dust are flat squares that face the camera,
 * all drawn in two calls. Nothing here is saved except what hangs on the hardpoints (Aircraft.stores). */
#include <stdarg.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "weapons.h"
#include "towns.h"
#include "game.h"
#include "a10_data.h"
#include "f18_data.h"
#include "ah64_data.h"
#include "b1b.h"
#include "gunner.h"
#include "audio.h"
#include "scene.h"
#include "mesh.h"
#include "model.h"
#include "tgp.h"
#include "hmcs.h"
#include "migs.h"
#include "replay.h"
#include "emerg.h"
#include "damage.h"
#include "panels.h"
#include "cdu.h"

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
    {"Missile team", 25, 2.5f, 1.8f, 0},
    {"Downed pilot", 20, 1.5f, 1.8f, 0},
};
static const float GUN_DMG[4] = {30, 20, 10, 2};          /* per round, by armour */
static const float BLAST_MUL[4] = {1.0f, 1.0f, 0.8f, 0.6f};

typedef struct { float dmg, r_full, r_max, flash; } Blast;
static const Blast BLAST[WPN_COUNT] = {
    {700, 12, 45, 18},   /* Mk-82 */
    {700, 12, 45, 18},   /* GBU-12 */
    {150, 4, 14, 6},     /* rocket */
    {900, 4, 14, 9},     /* Maverick */
    {0, 0, 0, 0},        /* AIM-9 (flown by migs.c) */
};
static const char *WPN_NAME[WPN_COUNT] = {"MK-82", "GBU-12", "ROCKETS", "MAVERICK", "AIM-9"};
static const int WPN_STORE[WPN_COUNT] = {STORE_MK82, STORE_GBU12, STORE_LAU68, STORE_AGM65, STORE_AIM9X2};

typedef struct { int on, n, tracer, wing; double x, y, z; float v[3], life; } Slug;   /* wing: fired by your wingman */
typedef struct { int on, wpn, target, strike; double x, y, z; float v[3], t; double ax, az; } Proj;   /* strike: dropped by the strike flight at (ax, az) */
enum { PK_DUST, PK_SPARK, PK_FIRE, PK_SMOKE, PK_FLASH, PK_TRAIL, PK_SMOKE_G, PK_SMOKE_R, PK_SMOKE_W, PK_SMOKE_O, PK_FLARE, PK_SMOKE_K };
typedef struct { int on, kind; double x, y, z; float vy, size, grow, life, max; } Part;

static struct {
    int armed, sel, lock;
    int gun_rounds, firing, round_count;
    float spin, fire_acc, barrel;
    unsigned char rockets[AC_STATIONS];
    unsigned char aim9[AC_STATIONS];   /* AIM-9s left on each wing-tip rail */
    unsigned char hf[AC_STATIONS];     /* Hellfires left on each of the Apache's racks */
    float tur_az, tur_el;              /* where the Apache's turret points (radians, right and up) */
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
static int n_blasts, strike_blast, strike_kills;   /* your blasts (for marking), and what the strike flight destroyed */
static int wing_hit;                  /* the hit being worked out is your wingman's */
static int kills_by[TGT_COUNT];       /* mission enemies you destroyed, by kind (for the pilot record) */
static void wing_killed(int kind);
static Proj proj[MAX_PROJ];
static Part parts[MAX_PARTS];
static Target tg[MAX_TARGETS];
static int ntg;

static uint32_t g_rng = 0x1234567u;
void weapons_seed(uint32_t s) { g_rng = s; }
static float frand(void) { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) * (1.0f / 16777216.0f); }
static float srand1(void) { return frand() * 2 - 1; }

static float len3(const float *v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

/* ------------------------------------------------------------------ small helpers */

/* what carries weapons: the A-10, the F/A-18E and the Apache (the name is older than the others) */
static int a10(void) { return G.ac.type == PLANE_A10 || G.ac.type == PLANE_F18 || G.ac.type == PLANE_AH64 || G.ac.type == PLANE_B1B; }
static int apache(void) { return G.ac.type == PLANE_AH64; }
/* the Apache's 30 mm chain gun: slower, and it needs no spin-up */
#define AH_GUN_RATE 10.4f       /* rounds a second (625 a minute) */
#define AH_GUN_SPEED 805.0f
#define AH_GUN_ROUNDS 1200
/* the weapon's name: the Apache's guided missile is the Hellfire, in the Maverick's place */
static const char *wname(int w)
{
    if (w < 0 || w >= WPN_COUNT) return "";
    if (apache() && w == WPN_MAVERICK) return "HELLFIRE";
    return WPN_NAME[w];
}
/* what a weapon hangs on: the Apache's rockets are in M261 pods and its Hellfires on M299 racks */
static int wstore(int w)
{
    if (apache() && w == WPN_ROCKETS) return STORE_M261;
    if (apache() && w == WPN_MAVERICK) return STORE_HF4;
    return WPN_STORE[w];
}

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

static int to_screen(double x, double y, double z, float *sx, float *sy);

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
    t->cool = 4 + ntg % 5;          /* they don't all open up at once */
    t->ammo = kind == TGT_SAM ? 4 : kind == TGT_MANPADS ? 2 : 0;
    t->aim = -1;
    target_y(t);
    return ntg++;
}

int weapons_add_target(int kind, double x, double z, float hdg) { return weapons_add_target_ex(kind, x, z, hdg, 0, 0); }

Target *weapons_target(int i) { return i >= 0 && i < ntg ? &tg[i] : NULL; }

static int sam_moved_new;
int weapons_sam_moved(void) { int r = sam_moved_new; sam_moved_new = 0; return r; }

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
static void spawn_range(void);
void weapons_range_refill(void) { W.respawn_t = 0; spawn_range(); }
int weapons_gun_point(double *p) { memcpy(p, W.gun_p, sizeof W.gun_p); return W.gun_ok; }
void weapons_last_blast(double *p) { memcpy(p, last_blast, sizeof last_blast); }
int weapons_blasts(void) { return n_blasts; }
int weapons_strike_kills(void) { return strike_kills; }
void weapons_kills_reset(void) { memset(kills_by, 0, sizeof kills_by); }
int weapons_kills_of(int kind) { return kind >= 0 && kind < TGT_COUNT ? kills_by[kind] : 0; }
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
        if (town_near(x, z, 450, NULL)) continue;   /* out in the open, not in a town's streets */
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
        if (town_near(x, z, 600, NULL)) continue;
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
    replay_event(RE_KILL, t->kind | (t->side ? 0x80 : 0), t->x, t->y, t->z);
    if (W.lock == i) W.lock = -1;
    if (strike_blast && !t->side) strike_kills++;
    if (wing_hit && !t->side) wing_killed(t->kind);
    else if (!strike_blast && !t->side && t->group == 1) kills_by[t->kind]++;
    for (int k = 0; k < 5; k++) part_add(PK_FIRE, t->x + srand1() * 2, t->y + 1.5f, t->z + srand1() * 2, 3 + frand() * 2, 4, 0.8f + frand() * 0.4f, 3);
    part_add(PK_FLASH, t->x, t->y + 2, t->z, 8, 10, 0.35f, 0);
    play_at(SND_EXPLODE, t->x, t->y, t->z, 0.8f, 7000);
    if (t->side) toast(RGB(255, 110, 90), wing_hit ? "Warthog 2 hit a friendly %s!" : "Friendly %s hit!", TK[t->kind].name);
    else if (wing_hit) toast(RGB(120, 200, 255), "Warthog 2: %s destroyed", TK[t->kind].name);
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
static void blast_at(double x, double y, double z, int wpn, int strike)
{
    if (!strike) { last_blast[0] = x; last_blast[1] = y; last_blast[2] = z; n_blasts++; }
    strike_blast = strike;
    replay_event(RE_BOOM, wpn, x, y, z);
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
    strike_blast = 0;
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
        if (t->seek) {
            /* driving straight at a spot, stopping just short of it */
            double dx = t->goal_x - t->x, dz = t->goal_z - t->z, d = sqrt(dx * dx + dz * dz);
            if (d > 25 && t->speed > 0) {
                t->hdg = atan2f((float)dx, (float)dz);
                t->road_dir = 1;
                t->x += dx / d * t->speed * dt;
                t->z += dz / d * t->speed * dt;
                target_y(t);
            }
            continue;
        }
        if (t->moving) {
            /* a SAM launcher driving to its new spot; it sets up again there */
            double dx = t->goal_x - t->x, dz = t->goal_z - t->z, d = sqrt(dx * dx + dz * dz);
            if (d > 6) {
                float want = atan2f((float)dx, (float)dz), dh = want - t->hdg;
                while (dh > 3.14159f) dh -= 6.28318f;
                while (dh < -3.14159f) dh += 6.28318f;
                t->hdg += dh * fminf(1, dt * 1.5f);
                double step = fmin(d, 7.0 * dt);
                t->x += dx / d * step;
                t->z += dz / d * step;
                target_y(t);
            } else {
                t->moving = 0;
                t->cool = game_enemy(14, 10, 7);   /* the radar goes up again */
            }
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

/* the Apache's four pylons are stations 2, 4, 8 and 10 (outer and inner on each stub wing); each
 * takes a rack of four Hellfires or a pod of 19 Hydra rockets. Its ready-made loadouts take the same
 * places as the A-10's, so the briefing's suggestion still means something. */
#define H_ STORE_HF4
#define R_ STORE_M261
#define N_ STORE_NONE
static const char *AH_LOADOUT_NAME[NUM_LOADOUTS] = {"Standard: 8 Hellfires, 38 rockets", "Tank hunter: 16 Hellfires",
    "Rockets: 76 Hydras", "Hellfires inside, rockets out", "Rockets: 76 Hydras", "Gun only", "Standard: 8 Hellfires, 38 rockets"};
static const unsigned char AH_LOADOUTS[NUM_LOADOUTS][AC_STATIONS] = {
    {N_, H_, N_, R_, N_, N_, N_, R_, N_, H_, N_},
    {N_, H_, N_, H_, N_, N_, N_, H_, N_, H_, N_},
    {N_, R_, N_, R_, N_, N_, N_, R_, N_, R_, N_},
    {N_, R_, N_, H_, N_, N_, N_, H_, N_, R_, N_},
    {N_, R_, N_, R_, N_, N_, N_, R_, N_, R_, N_},
    {N_, N_, N_, N_, N_, N_, N_, N_, N_, N_, N_},
    {N_, H_, N_, R_, N_, N_, N_, R_, N_, H_, N_},
};
#undef H_
#undef R_
#undef N_
static const int AH_PYLON[] = {STORE_NONE, STORE_HF4, STORE_M261, -1};
static const int AH_NONE[] = {STORE_NONE, -1};

/* the F/A-18E's eleven stations: AIM-9s on the wing tips, three pylons under each wing (the inner
 * ones plumbed for tanks), the targeting pod on the left of the body and a tank or bombs on the
 * centre line. Same order of ready-made loadouts as the A-10's. */
#define A9 STORE_AIM9X2
#define MV STORE_AGM65
#define GB STORE_GBU12
#define MK STORE_MK82
#define RK STORE_LAU68
#define FT STORE_FUEL
#define TP STORE_TGP
#define N_ STORE_NONE
static const char *F18_LOADOUT_NAME[NUM_LOADOUTS] = {"Standard", "Tank hunter", "Bombs", "Laser bombs", "Rockets",
    "Air to air: 8 AIM-9s", "Deep strike (fuel tanks)"};
static const unsigned char F18_LOADOUTS[NUM_LOADOUTS][AC_STATIONS] = {
    {A9, MV, GB, FT, TP, N_, N_, FT, GB, MV, A9},
    {A9, MV, MV, FT, TP, N_, N_, FT, MV, MV, A9},
    {A9, MK, MK, MK, TP, FT, N_, MK, MK, MK, A9},
    {A9, GB, GB, FT, TP, N_, N_, FT, GB, GB, A9},
    {A9, RK, RK, FT, TP, N_, N_, FT, RK, RK, A9},
    {A9, A9, N_, FT, TP, FT, N_, FT, N_, A9, A9},
    {A9, GB, MK, FT, TP, FT, N_, FT, MK, GB, A9},
};
#undef A9
#undef MV
#undef GB
#undef MK
#undef RK
#undef FT
#undef TP
#undef N_
static const int F18_TIP[] = {STORE_NONE, STORE_AIM9X2, -1};
static const int F18_OUTER[] = {STORE_NONE, STORE_AIM9X2, STORE_AGM65, STORE_MK82, STORE_GBU12, STORE_LAU68, -1};
static const int F18_MID[] = {STORE_NONE, STORE_AGM65, STORE_MK82, STORE_GBU12, STORE_LAU68, STORE_FUEL, -1};
static const int F18_INNER[] = {STORE_NONE, STORE_FUEL, STORE_MK82, STORE_GBU12, STORE_AGM65, -1};
static const int F18_BODY[] = {STORE_NONE, STORE_TGP, -1};
static const int F18_CENTER[] = {STORE_NONE, STORE_FUEL, STORE_MK82, STORE_GBU12, -1};
static const int F18_NONE[] = {STORE_NONE, -1};

static int f18(void) { return G.ac.type == PLANE_F18; }

const char *loadout_name(int i)
{
    if (i < 0 || i >= NUM_LOADOUTS) return "";
    return apache() ? AH_LOADOUT_NAME[i] : f18() ? F18_LOADOUT_NAME[i] : LOADOUT_NAME[i];
}

void loadout_apply(Aircraft *a, int i)
{
    if (i < 0 || i >= NUM_LOADOUTS) return;
    memcpy(a->stores, a->type == PLANE_AH64 ? AH_LOADOUTS[i] : a->type == PLANE_F18 ? F18_LOADOUTS[i] : LOADOUTS[i], sizeof a->stores);
}

const int *loadout_station_stores(int s)
{
    if (apache()) return s == 1 || s == 3 || s == 7 || s == 9 ? AH_PYLON : AH_NONE;
    if (f18()) {
        switch (s) {
        case 0: case 10: return F18_TIP;
        case 1: case 9: return F18_OUTER;
        case 2: case 8: return F18_MID;
        case 3: case 7: return F18_INNER;
        case 4: return F18_BODY;
        case 5: return F18_CENTER;
        default: return F18_NONE;
        }
    }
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

static void threats_clear(void);

void weapons_rearm(void)
{
    weapons_repair();
    weapons_reload();
}

void weapons_reload(void)
{
    W.gun_rounds = apache() ? AH_GUN_ROUNDS : GUN_ROUNDS;
    for (int i = 0; i < AC_STATIONS; i++) {
        W.rockets[i] = G.ac.stores[i] == STORE_LAU68 ? 7 : G.ac.stores[i] == STORE_M261 ? 19 : 0;
        W.aim9[i] = G.ac.stores[i] == STORE_AIM9X2 ? 2 : 0;
        W.hf[i] = G.ac.stores[i] == STORE_HF4 ? 4 : 0;
    }
    W.lock = -1;
    if (weapons_count(W.sel) == 0)
        for (int k = 0; k < WPN_COUNT; k++) if (weapons_count(k) > 0) { W.sel = k; break; }
}

void weapons_reset(void)
{
    panels_reset();   /* the cockpit's small switches go back to their usual places */
    cdu_reset();      /* and the CDU to its first page, with no mark */
    memset(slugs, 0, sizeof slugs);
    memset(proj, 0, sizeof proj);
    memset(parts, 0, sizeof parts);
    threats_clear();
    migs_reset();
    weapons_clear_smoke();
    gunner_reset();
    W.armed = 0;
    W.spin = 0;
    W.firing = 0;
    W.respawn_t = 0;
    tgp_reset();
    hmcs_reset();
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
    if (W.armed) toast(RGB(255, 120, 100), "Master arm ON: X gun, O %s, triangle weapon, square lock", wname(W.sel));
    else { toast(RGB(200, 230, 255), "Master arm SAFE: buttons back to normal"); W.firing = 0; }
}
int weapons_firing(void) { return W.firing; }
float weapons_gun_spin(void) { return W.spin; }
int weapons_gun_rounds(void) { return W.gun_rounds; }
int weapons_selected(void) { return W.sel; }

void weapons_next(void)
{
    for (int k = 1; k <= WPN_COUNT; k++) {
        int w = (W.sel + k) % WPN_COUNT;
        if (weapons_count(w) > 0 || k == WPN_COUNT) { W.sel = w; break; }
    }
    toast(RGB(200, 230, 255), "%s  (%d left)", wname(W.sel), weapons_count(W.sel));
}

int weapons_select(int wpn)
{
    if (wpn < 0 || wpn >= WPN_COUNT) return 0;
    if (weapons_count(wpn) <= 0) { toast(RGB(255, 200, 90), "No %s loaded", wname(wpn)); return 0; }
    W.sel = wpn;
    toast(RGB(200, 230, 255), "%s  (%d left)", wname(W.sel), weapons_count(W.sel));
    return 1;
}
int weapons_lock(void) { return W.lock; }
void weapons_set_lock(int i) { W.lock = i >= 0 && i < ntg && tg[i].alive && !tg[i].side ? i : -1; }
void weapons_target_size(int kind, float *radius, float *height)
{
    if (kind < 0 || kind >= TGT_COUNT) kind = 0;
    *radius = TK[kind].radius; *height = TK[kind].height;
}
/* the jet's own GBU-12s still falling (the pod lights the spot for them) */
int weapons_gbu_falling(void)
{
    int n = 0;
    for (int i = 0; i < MAX_PROJ; i++) if (proj[i].on && proj[i].wpn == WPN_GBU12 && !proj[i].strike) n++;
    return n;
}
const char *weapons_name(int w) { return w >= 0 && w < WPN_COUNT ? wname(w) : ""; }

int weapons_count(int wpn)
{
    if (wpn < 0 || wpn >= WPN_COUNT) return 0;
    int n = 0;
    for (int i = 0; i < AC_STATIONS; i++) {
        if (wpn == WPN_ROCKETS) n += W.rockets[i];
        else if (wpn == WPN_MAVERICK && apache()) n += G.ac.stores[i] == STORE_HF4 ? W.hf[i] : 0;
        else if (wpn == WPN_AIM9) n += G.ac.stores[i] == STORE_AIM9X2 ? W.aim9[i] : 0;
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
    /* The ground can't climb faster than STEEPEST metres per metre (the land tops out near 0.3), so
     * while the path is still well above the last ground height checked, the check is skipped.
     * Same answer, far fewer ground lookups: the bomb line used to look 300 times every frame. */
    const double STEEPEST = 1.5;
    double chk_x = p[0], chk_z = p[2], chk_g = ground_at(p[0], p[2]);
    for (int step = 0; t < tmax; step++) {
        float sp = len3(v);
        float drag = kind == 0 ? GUN_DRAG : kind == 1 ? BOMB_DRAG : 0.00006f;
        float ax = -drag * sp * v[0], ay = -drag * sp * v[1] - GRAVITY, az = -drag * sp * v[2];
        if (t < motor && sp > 1) { ax += v[0] / sp * 320; ay += v[1] / sp * 320; az += v[2] / sp * 320; }
        v[0] += ax * dt; v[1] += ay * dt; v[2] += az * dt;
        p[0] += v[0] * dt; p[1] += v[1] * dt; p[2] += v[2] * dt;
        t += dt;
        if (step % 4 == 3 || t >= tmax) {
            double hx = p[0] - chk_x, hz = p[2] - chk_z;
            int maybe = p[1] < chk_g + STEEPEST * sqrt(hx * hx + hz * hz);
            if (maybe) { chk_x = p[0]; chk_z = p[2]; chk_g = ground_at(p[0], p[2]); }
            if (maybe && p[1] < chk_g) {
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

/* which way the Apache's gun points, in the world */
static void turret_dir(float *d)
{
    const Aircraft *a = &G.ac;
    float ca = cosf(W.tur_az), sa = sinf(W.tur_az), ce = cosf(W.tur_el), se = sinf(W.tur_el);
    float r = sa * ce, u = se, f = ca * ce;   /* in the helicopter's own right, up, forward */
    for (int k = 0; k < 3; k++) d[k] = a->rot[k] * r + a->rot[3 + k] * u + a->rot[6 + k] * f;
}

static void muzzle(double *p)
{
    if (apache()) {
        float d[3], loc[3];
        float ca = cosf(W.tur_az), sa = sinf(W.tur_az), ce = cosf(W.tur_el), se = sinf(W.tur_el);
        d[0] = sa * ce; d[1] = se; d[2] = ca * ce;
        for (int k = 0; k < 3; k++) loc[k] = AH64_GUN_PIVOT[k] + d[k] * 1.6f;
        jet_point(loc, &p[0], &p[1], &p[2]);
        return;
    }
    const float *gh = G.ac.type == PLANE_F18 ? F18_HINGES[A10_H_GUN] : A10_HINGES[A10_H_GUN];
    float m[3] = {gh[0], gh[1], gh[2] + 0.6f};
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
    if (apache()) {
        float d[3];
        turret_dir(d);
        for (int k = 0; k < 3; k++) v[k] = a->vel[k] + d[k] * AH_GUN_SPEED;
    }
    W.gun_ok = fly_path(0, p, v, W.gun_p, NULL);
    if (weapons_count(W.sel) == 0 || W.sel == WPN_MAVERICK || W.sel == WPN_AIM9) return;
    double q[3];
    float bv[3] = {a->vel[0], a->vel[1] - 2, a->vel[2]};
    /* from the hardpoint it will leave (the next one along) */
    int st = pick_station(wstore(W.sel), W.side);
    if (st >= 0) { jet_point(ac_station(G.ac.type, st), &q[0], &q[1], &q[2]); q[1] -= 0.4; }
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
        if (d > LOCK_RANGE || d < (apache() ? 150 : 300)) continue;
        float ang = acosf(fminf(1, (float)((dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]) / d)));
        if (ang > (apache() ? 1.9f : LOCK_CONE)) continue;   /* the Apache's sight turns 110 degrees each way */
        ang += i * 1e-5f;   /* no two the same */
        if (ang < first_ang) { first_ang = ang; first = i; }
        if (ang > cur_ang && ang < best_ang) { best_ang = ang; best = i; }
    }
    return best >= 0 ? best : first;
}

/* the lock button (square while armed): with the helmet sight on, what the pilot looks at (a vehicle
 * under the sight, or a spot when looking off the nose); otherwise the next target ahead of the nose */
static void lock_button(void)
{
    if (hmcs_on() && (hmcs_aim() >= 0 || hmcs_off_nose())) { hmcs_mark(); return; }
    int n = next_lock(W.lock);
    if (n < 0) toast(RGB(255, 200, 90), "No target ahead of the nose (within 9 km)");
    else { W.lock = n; audio_play(SND_CLICK_BUTTON, 0.6f, 1.4f); }
}

/* ------------------------------------------------------------------ firing */

static int pick_station(int store, int want_side)
{
    int lo = -1, hi = -1;
    for (int i = 0; i < AC_STATIONS; i++) {
        int ok = store == STORE_LAU68 || store == STORE_M261 ? (G.ac.stores[i] == store && W.rockets[i] > 0)
               : store == STORE_HF4 ? (G.ac.stores[i] == STORE_HF4 && W.hf[i] > 0)
               : store == STORE_AIM9X2 ? (G.ac.stores[i] == STORE_AIM9X2 && W.aim9[i] > 0) : G.ac.stores[i] == store;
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
        const float *st = ac_station(G.ac.type, station);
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
        toast(RGB(255, 200, 90), "No %s left. Triangle: next weapon", wname(wpn));
        return;
    }
    if (wpn == WPN_MAVERICK) {
        if (W.lock < 0) {
            W.lock = next_lock(-1);
            if (W.lock < 0) toast(RGB(255, 200, 90), apache() ? "Hellfire: no target in the sight. Look at one, or ask the gunner" : "Maverick: point the nose at a target to lock it");
            else { toast(RGB(140, 240, 160), "Locked %s. Press O again to fire", TK[tg[W.lock].kind].name); audio_play(SND_CLICK_BUTTON, 0.6f, 1.4f); }
            return;
        }
    }
    if (wpn == WPN_AIM9) {
        int st = pick_station(STORE_AIM9X2, W.side);
        if (st < 0) return;
        if (migs_seeker() != 2) {
            toast(RGB(255, 200, 90), migs_alive() ? "AIM-9: no tone yet. Put the MiG inside the circle" : "AIM-9: no enemy jets to shoot at");
            return;
        }
        double x, y, z;
        jet_point(ac_station(G.ac.type, st), &x, &y, &z);
        if (!migs_fire_aim9(x, y - 0.3, z)) return;
        W.side ^= 1;
        W.aim9[st]--;
        toast(RGB(140, 240, 160), "Fox two! AIM-9 away");
        if (weapons_count(WPN_AIM9) == 0) toast(RGB(255, 200, 90), "No AIM-9s left: the gun is all you have against fighters");
        return;   /* stays on the AIM-9 for the next shot, or for the gun's sake */
    }
    int st = pick_station(wstore(wpn), W.side);
    if (st < 0) return;
    W.side ^= 1;
    if (wpn == WPN_ROCKETS) {
        /* a pair: one from each side when we can */
        for (int k = 0; k < 2; k++) {
            int s = k == 0 ? st : pick_station(wstore(WPN_ROCKETS), W.side);
            if (s < 0) break;
            if (k == 1) W.side ^= 1;
            if (proj_add(WPN_ROCKETS, s, 40) >= 0) W.rockets[s]--;
        }
        play_at(SND_ROCKET, a->x, a->y, a->z, 0.9f, 3000);
    } else {
        if (proj_add(wpn, st, wpn == WPN_MAVERICK ? 25 : 0) < 0) return;
        if (G.ac.stores[st] == STORE_HF4) { if (--W.hf[st] == 0) {} }   /* the rack stays on, emptier */
        else a->stores[st] = STORE_NONE;
        if (wpn == WPN_MAVERICK) play_at(apache() ? SND_HELLFIRE : SND_MISSILE, a->x, a->y, a->z, 0.9f, 3000);
        else audio_play(SND_RELEASE, 0.8f, 1.0f);
        if (wpn == WPN_GBU12 && !tgp_have()) toast(RGB(255, 200, 90), "No targeting pod: the GBU-12 falls like a plain bomb");
        else if (wpn == WPN_GBU12 && !tgp_laser_armed()) toast(RGB(255, 200, 90), "Laser is SAFE (pod page): the GBU-12 falls like a plain bomb");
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
    if (W.firing && G.tc_idx > 0 && !(a->type == PLANE_B1B && b1b_copilot_flying())) G.tc_idx = 0;
    if ((in->held & BTN_CROSS) && W.gun_rounds <= 0 && (in->pressed & BTN_CROSS)) toast(RGB(255, 200, 90), "Gun empty: land and rearm");
    if (in->pressed & BTN_CIRCLE) release();
    if (in->pressed & BTN_TRIANGLE) {
        weapons_next();
        audio_play(SND_CLICK_KNOB, 0.6f, 1.0f);
    }
    if (in->pressed & BTN_SQUARE) lock_button();
    return used;
}

/* the PC's stick buttons and keys (Input.ext_*). Returns 1 when the gun trigger is held but the gun
   can't fire (on the ground, or master arm off): the game uses it for the wheel brakes then. */
int weapons_ext_input(const Input *in)
{
    unsigned p = in->ext_pressed, h = in->ext_held;
    const Aircraft *a = &G.ac;
    if (!a10()) return (h & EXT_GUN) != 0;
    if (p & EXT_ARM) weapons_set_armed(!W.armed);
    if (!W.armed || a->on_ground || a->crashed) {
        if ((p & (EXT_RELEASE | EXT_WPN_NEXT | EXT_LOCK)) && !a->on_ground && !a->crashed) toast(RGB(255, 200, 90), "Master arm is off");
        return (h & EXT_GUN) != 0;
    }
    if (h & EXT_GUN) {
        if (W.gun_rounds > 0) W.firing = 1;
        else if (p & EXT_GUN) toast(RGB(255, 200, 90), "Gun empty: land and rearm");
        if (W.firing && G.tc_idx > 0 && !(a->type == PLANE_B1B && b1b_copilot_flying())) G.tc_idx = 0;
    }
    if (p & EXT_RELEASE) release();
    if (p & EXT_WPN_NEXT) {
        weapons_next();
        audio_play(SND_CLICK_KNOB, 0.6f, 1.0f);
    }
    if (p & EXT_LOCK) lock_button();
    return 0;
}

/* ------------------------------------------------------------------ moving things on */

static void update_gun(float dt)
{
    Aircraft *a = &G.ac;
    /* GUN ARM on the armament panel too */
    static float safe_said;
    safe_said -= dt;
    if (W.firing && !apache() && !panels_get(SW_GUN)) {
        if (safe_said <= 0) { toast(RGB(255, 200, 90), "Gun is SAFE: GUN switch on the armament panel (under the left screen)"); safe_said = 4; }
        W.firing = 0;
    }
    int want = W.firing && W.armed && !a->on_ground;
    W.spin += (want ? 1 : -0.6f) * dt / (apache() ? 0.05f : GUN_SPINUP);   /* a chain gun fires at once */
    W.spin = W.spin < 0 ? 0 : W.spin > 1 ? 1 : W.spin;
    W.barrel += W.spin * dt * 40.0f;
    if (W.barrel > 6.2832f) W.barrel -= 6.2832f;
    model_set_gun_spin(W.barrel);
    if (!want || W.spin < 0.99f) { W.fire_acc = 0; if (!want) W.firing = 0; return; }
    W.fire_acc += (apache() ? AH_GUN_RATE : GUN_RATE) * dt;
    int n = (int)W.fire_acc;
    if (n > W.gun_rounds) n = W.gun_rounds;
    if (n <= 0) return;
    W.fire_acc -= n;
    W.gun_rounds -= n;
    if (W.gun_rounds <= 0) W.firing = 0;
    /* recoil: about 40 kN against the jet (the Apache's gun kicks much less) */
    float gd[3] = {a->rot[6], a->rot[7], a->rot[8]};
    if (apache()) turret_dir(gd);
    for (int k = 0; k < 3; k++) a->vel[k] -= gd[k] * (apache() ? 0.25f : 2.8f) * dt;
    /* one batch for this frame's rounds; a tracer if one of them is a 5th round */
    double p[3];
    muzzle(p);
    int tracer = (W.round_count / 5) != ((W.round_count + n) / 5);
    W.round_count += n;
    for (int i = 0; i < MAX_SLUGS; i++) {
        if (slugs[i].on) continue;
        Slug *s = &slugs[i];
        s->on = 1; s->n = n; s->tracer = tracer; s->life = 3.5f; s->wing = 0;
        s->x = p[0]; s->y = p[1]; s->z = p[2];
        /* a spread of about 5 milliradians */
        float sx = srand1() * 0.004f, sy = srand1() * 0.004f;
        if (apache()) {   /* the turret's 30 mm: a wider spread, slower rounds */
            sx *= 2; sy *= 2;
            for (int k = 0; k < 3; k++) s->v[k] = a->vel[k] + (gd[k] + a->rot[k] * sx + a->rot[3 + k] * sy) * AH_GUN_SPEED;
        } else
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
    if (G.time_real - snd_t > 0.12f) { snd_t = G.time_real; play_at(SND_GUN_HIT, x, y, z, 1.0f, 3500); }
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
        /* hit a target on the way? An enemy fighter first */
        int hit = !s->wing && migs_gun_hit(a, b, s->n);
        for (int t = 0; t < ntg && !hit; t++) {
            if (!tg[t].alive) continue;
            float u;
            if (seg_hits(a, b, tg[t].x, tg[t].y + TK[tg[t].kind].height * 0.5f, tg[t].z, TK[tg[t].kind].radius, &u)) {
                wing_hit = s->wing;
                gun_impact(s, a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u, a[2] + (b[2] - a[2]) * u);
                wing_hit = 0;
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
                wing_hit = s->wing;
                gun_impact(s, x, ground_at(x, z), z);
                wing_hit = 0;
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
        double spot[3];
        if (p->strike) {
            /* the strike flight's guided bombs fly to their aim point */
            for (int k = 0; k < 3; k++) acc[k] -= BOMB_DRAG * sp * p->v[k];
            double dx = p->ax - p->x, dy = ground_at(p->ax, p->az) + 1 - p->y, dz = p->az - p->z;
            float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
            if (d > 1) {
                float want[3] = {(float)(dx / d) * sp, (float)(dy / d) * sp, (float)(dz / d) * sp};
                float c[3] = {(want[0] - p->v[0]) * 1.5f, (want[1] - p->v[1]) * 1.5f, (want[2] - p->v[2]) * 1.5f};
                float cl = len3(c);
                if (cl > 40) for (int k = 0; k < 3; k++) c[k] *= 40 / cl;
                for (int k = 0; k < 3; k++) acc[k] += c[k];
            }
        } else if (p->wpn == WPN_MK82 || (p->wpn == WPN_GBU12 && !tgp_spot(spot))) {
            for (int k = 0; k < 3; k++) acc[k] -= BOMB_DRAG * sp * p->v[k];
        } else if (p->wpn == WPN_GBU12) {
            /* steers its fins toward the laser spot (the targeting pod keeps it lit while it falls) */
            for (int k = 0; k < 3; k++) acc[k] -= BOMB_DRAG * sp * p->v[k];
            double dx = spot[0] - p->x, dy = spot[1] - p->y, dz = spot[2] - p->z;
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
            if (boom) blast_at(bx, by, bz, p->wpn, p->strike);
            p->on = 0;
            continue;
        }
        p->x = b[0]; p->y = b[1]; p->z = b[2];
    }
}

/* ------------------------------------------------------------------ enemy fire */

#define MAX_ESLUG 64
#define MAX_EMIS 8
#define JET_HIT_R 8.0f          /* close enough to the jet's middle to count as a hit */

typedef struct { int on, mig; double x, y, z; float v[3], life; } ESlug;   /* mig: a fighter's cannon round */
static Helo helos[MAX_HELOS];
static int nhelo;

/* the strike flight an airborne spotter calls in: one A-10 that flies in, drops guided bombs, leaves */
#define STRIKE_BOMBS 4
static struct {
    int on, dropped;
    char name[12];
    double x, y, z, tx, tz;
    float hdg, bank, t;
    Aircraft look;        /* only for drawing the jet */
} strk;
typedef struct {
    int on, ir, mig;            /* ir: a heat-seeker (else a SAM's radar missile); mig: fired by an enemy fighter */
    double x, y, z;
    float v[3], t, best;
    int decoyed, dodge_tried;
    int aim;                    /* -1 the jet, else a helicopter */
    double dx, dy, dz;          /* the flare or chaff it went after */
} EMis;
/* what each kind of shooter can do */
typedef struct { float range, min_agl, max_up, cool; } Shooter;
static const Shooter SH[TGT_COUNT] = {
    [TGT_AAA] = {2800, 0, 2600, 4.5f},
    [TGT_SAM] = {9000, 100, 9000, 9},
    [TGT_MANPADS] = {4500, 0, 3500, 14},
};
/* how far they reach for a low, slow helicopter */
static const float HELO_RANGE[TGT_COUNT] = {[TGT_AAA] = 2200, [TGT_SAM] = 9000, [TGT_MANPADS] = 4000};
#define HELO_HIT_R 6.5f

static ESlug eslug[MAX_ESLUG];
static EMis emis[MAX_EMIS];
static struct {
    float damage;
    int flares, hits, launches;
    int eng_dead[2];
    float fire_t[2];          /* how long an engine has been burning (0: no fire) */
    int fire_said[2];         /* the fire is spreading: said once */
    int manual_flare;         /* the FLARE button was pressed */
    float flare_t, smoke_t, beep_t, radar_seen;
    int warn;
} TH;

static void threats_clear(void)
{
    memset(eslug, 0, sizeof eslug);
    memset(emis, 0, sizeof emis);
    TH.radar_seen = 0;
    TH.warn = 0;
}

void weapons_repair(void)
{
    TH.damage = 0;
    TH.flares = FLARES_FULL;
    TH.hits = TH.launches = 0;
    TH.eng_dead[0] = TH.eng_dead[1] = 0;
    TH.fire_t[0] = TH.fire_t[1] = 0;
    TH.fire_said[0] = TH.fire_said[1] = 0;
    emerg_reset();
    /* the crew resets the emergency handles and the manual reversion switch */
    panels_set(SW_MRFCS, 0);
    panels_set(SW_GEAR_EMER, 0);
    panels_set(SW_FIRE_L, 0);
    panels_set(SW_FIRE_R, 0);
    damage_clear();
    G.ac.eng_broken[0] = G.ac.eng_broken[1] = 0;
    threats_clear();
}

float weapons_damage(void) { return TH.damage; }
void weapons_refill_flares(void) { TH.flares = FLARES_FULL; }
int weapons_flares(void) { return TH.flares; }
int weapons_threat(void) { return TH.warn; }
int weapons_hits_taken(void) { return TH.hits; }
int weapons_engine_fire(int e) { return e >= 0 && e < 2 && TH.fire_t[e] > 0; }

/* the fire handle fired the bottle: the fire goes out */
void weapons_extinguish(int e)
{
    if (e < 0 || e > 1 || TH.fire_t[e] <= 0) return;
    TH.fire_t[e] = 0;
    TH.fire_said[e] = 0;
    toast(RGB(150, 255, 170), e ? "The right engine fire is out" : "The left engine fire is out");
}

/* an engine catches fire (a failure by itself, or a lesson): it keeps running until its handle is pulled */
void weapons_engine_fire_start(int e)
{
    if (e < 0 || e > 1 || G.ac.crashed || TH.fire_t[e] > 0) return;
    TH.fire_t[e] = 0.01f;
    TH.fire_said[e] = 0;
}

/* the FLARE button on the right console: a pair goes out now (the next frame) */
void weapons_flare_button(void)
{
    if (TH.flares <= 0) { toast(RGB(255, 200, 90), "No flares left: land and rearm"); return; }
    TH.manual_flare = 1;
}
int weapons_launches(void) { return TH.launches; }

/* can a shooter at p see the jet? (the ground between them blocks it) */
static int sees_jet(double x, double y, double z)
{
    const Aircraft *a = &G.ac;
    for (int k = 1; k < 8; k++) {
        double f = k / 8.0;
        double px = x + (a->x - x) * f, py = y + (a->y - y) * f, pz = z + (a->z - z) * f;
        if (py < scene_ground(px, pz) + 2) return 0;
    }
    return 1;
}

/* can a shooter at p see the point t? */
static int sees_point(double x, double y, double z, double tx, double ty, double tz)
{
    for (int k = 1; k < 8; k++) {
        double f = k / 8.0;
        double px = x + (tx - x) * f, py = y + (ty - y) * f, pz = z + (tz - z) * f;
        if (py < scene_ground(px, pz) + 2) return 0;
    }
    return 1;
}

static int helo_live(const Helo *h) { return h->on && h->state != HS_DOWN; }
static void helo_vel(const Helo *h, float *v) { v[0] = sinf(h->hdg) * h->speed; v[1] = h->vy; v[2] = cosf(h->hdg) * h->speed; }

void weapons_helo_hit(int i, float d, const char *by)
{
    if (i < 0 || i >= nhelo || !helo_live(&helos[i]) || d <= 0) return;
    Helo *h = &helos[i];
    h->hp -= d;
    h->hits++;
    for (int k = 0; k < 3; k++) part_add(PK_SPARK, h->x + srand1() * 2, h->y + 1.5f + srand1(), h->z + srand1() * 2, 1.0f, 1, 0.25f, 0);
    if (h->hp <= 0) {
        h->hp = 0;
        h->state = HS_DOWN;
        h->fall_t = 0;
        h->burn_t = 0;
        part_add(PK_FLASH, h->x, h->y + 1.5f, h->z, 9, 12, 0.35f, 0);
        play_at(SND_EXPLODE, h->x, h->y, h->z, 0.9f, 9000);
        toast(RGB(255, 110, 90), "%s shot down by %s!", h->name, by);
    }
}

static void jet_hit(float d, const char *what, const double *at, int burst)
{
    Aircraft *a = &G.ac;
    if (a->crashed || d <= 0) return;
    float before = TH.damage;
    d *= game_enemy(0.6f, 1, 1.25f);   /* the enemy setting */
    TH.damage += d;
    TH.hits++;
    replay_event(RE_HIT, 0, a->x, a->y, a->z);
    damage_hit(a, d, at, burst);   /* holes in the skin, maybe a crack in the glass */
    emerg_hit(d);                  /* maybe a hydraulic pipe */
    for (int k = 0; k < 4; k++) part_add(PK_SPARK, a->x + srand1() * 3, a->y + srand1() * 2, a->z + srand1() * 3, 1.2f, 1, 0.25f, 0);
    audio_play(SND_GUN_HIT, 0.5f, 1.4f);
    if (before < 40 && TH.damage >= 40) {
        TH.eng_dead[0] = 1;
        weapons_engine_fire_start(0);
        toast(RGB(255, 110, 90), "Left engine hit and on fire! It has shut down");
        audio_play(SND_V_ENGINE_OUT, 1, 1);
    } else if (before < 80 && TH.damage >= 80) {
        TH.eng_dead[1] = 1;
        weapons_engine_fire_start(1);
        toast(RGB(255, 110, 90), "Right engine hit and on fire! Glide to a landing");
        audio_play(SND_V_ENGINE_OUT, 1, 1);
    } else if ((int)(before / 10) != (int)(TH.damage / 10)) {
        toast(RGB(255, 170, 90), "Hit by %s! Damage %d%%", what, (int)fminf(TH.damage, 100));
    }
    if (TH.damage >= 100) {
        TH.damage = 100;
        char why[48];
        snprintf(why, sizeof why, "Shot down by %s", what);
        part_add(PK_FLASH, a->x, a->y, a->z, 14, 20, 0.4f, 0);
        play_at(SND_EXPLODE, a->x, a->y, a->z, 1.0f, 12000);
        ac_shot_down(a, why);
    }
}

/* the robot test: hit the jet */
void weapons_test_jet_hit(float d, const double *at, int burst) { jet_hit(d, "a test round", at, burst); }

/* an AA gun fires a round toward where its target will be, with some spread */
static void aaa_round(const Target *t)
{
    const Aircraft *a = &G.ac;
    double tx, ty, tz;
    float tv[3], spread;
    if (t->aim >= 0 && t->aim < nhelo && helo_live(&helos[t->aim])) {
        const Helo *h = &helos[t->aim];
        tx = h->x; ty = h->y + 1.5; tz = h->z;
        helo_vel(h, tv);
        spread = 0.012f;
    } else if (t->aim < 0 && !a->crashed) {
        tx = a->x; ty = a->y; tz = a->z;
        memcpy(tv, a->vel, sizeof tv);
        /* the gunner aims worse at a jet that is turning hard */
        spread = 0.010f + 0.006f * fminf(fabsf(a->g_load - 1), 5);
    } else return;
    double gx = t->x, gy = t->y + 2.2, gz = t->z;
    double dx = tx - gx, dy = ty - gy, dz = tz - gz;
    float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
    const float spd = 950;
    float tof = d / spd;
    double px = tx + tv[0] * tof, py = ty + tv[1] * tof + 4.9f * tof * tof, pz = tz + tv[2] * tof;
    float v[3] = {(float)(px - gx), (float)(py - gy), (float)(pz - gz)};
    float l = len3(v);
    if (l < 1) return;
    for (int k = 0; k < 3; k++) v[k] = v[k] / l + srand1() * spread;
    for (int i = 0; i < MAX_ESLUG; i++) {
        if (eslug[i].on) continue;
        ESlug *e = &eslug[i];
        e->on = 1; e->x = gx; e->y = gy; e->z = gz;
        for (int k = 0; k < 3; k++) e->v[k] = v[k] * spd;
        e->life = tof + 1.0f;
        return;
    }
}

static void launch_missile(const Target *t)
{
    double tx = G.ac.x, ty = G.ac.y, tz = G.ac.z;
    if (t->aim >= 0) { const Helo *h = &helos[t->aim]; tx = h->x; ty = h->y; tz = h->z; }
    for (int i = 0; i < MAX_EMIS; i++) {
        if (emis[i].on) continue;
        EMis *m = &emis[i];
        memset(m, 0, sizeof *m);
        m->on = 1;
        m->ir = t->kind == TGT_MANPADS;
        m->aim = t->aim;
        m->x = t->x; m->y = t->y + 2.5; m->z = t->z;
        double dx = tx - m->x, dy = ty - m->y, dz = tz - m->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz) + 1;
        float sp = m->ir ? 60 : 80;
        m->v[0] = (float)(dx / d) * sp; m->v[1] = (float)(dy / d) * sp + 25; m->v[2] = (float)(dz / d) * sp;
        m->best = 1e9f;
        for (int k = 0; k < 4; k++) part_add(PK_SMOKE, m->x + srand1() * 2, m->y, m->z + srand1() * 2, 2, 3, 3, 2);
        play_at(SND_MISSILE, m->x, m->y, m->z, 0.9f, 9000);
        if (t->aim < 0) {
            TH.launches++;
            toast(RGB(255, 110, 90), m->ir ? "Missile launch! A heat-seeker" : "SAM launch!");
        } else helos[t->aim].launches++;
        return;
    }
}

static void missile_burst(EMis *m, int near_jet, float dist)
{
    part_add(PK_FLASH, m->x, m->y, m->z, 7, 12, 0.3f, 0);
    for (int k = 0; k < 4; k++) part_add(PK_SMOKE, m->x + srand1() * 3, m->y + srand1() * 3, m->z + srand1() * 3, 3, 3, 3, 1);
    play_at(SND_EXPLODE, m->x, m->y, m->z, 0.7f, 8000);
    if (near_jet) {
        float f = 1 - dist / 26;
        if (f > 0 && m->aim < 0) {
            double at[3] = {m->x, m->y, m->z};
            jet_hit((m->ir ? 34 : 50) * (0.45f + 0.55f * f), m->mig ? "a MiG's missile" : m->ir ? "a heat-seeking missile" : "a SAM", at, 1);
        }
        else if (f > 0) weapons_helo_hit(m->aim, (m->ir ? 75 : 100) * (0.45f + 0.55f * f), m->ir ? "a heat-seeker" : "a SAM");
    }
    m->on = 0;
}

static int has_ecm(void)
{
    if (!panels_get(SW_JMR) || !panels_ac(&G.ac)) return 0;   /* the jammer switch on the right console */
    for (int i = 0; i < AC_STATIONS; i++) if (G.ac.stores[i] == STORE_ECM) return 1;
    return 0;
}

static void update_missiles(float dt)
{
    Aircraft *a = &G.ac;
    int coming = 0, flare_now = 0;
    /* the countermeasures switch lets them go out by themselves; the button sends a pair any time */
    int cms = panels_get(SW_CMS) && panels_dc(a);
    int manual = TH.manual_flare && TH.flare_t <= 0 && TH.flares > 0;
    TH.manual_flare = 0;
    TH.flare_t -= dt;
    for (int i = 0; i < MAX_EMIS; i++) {
        EMis *m = &emis[i];
        if (!m->on) continue;
        m->t += dt;
        double tx, ty, tz;
        float tv[3] = {0, 0, 0};
        int at_jet = m->aim < 0;
        Helo *h = at_jet ? NULL : &helos[m->aim];
        int alive = at_jet ? !a->crashed : helo_live(h);
        /* where its real target is now */
        double gx = at_jet ? a->x : h->x, gy = at_jet ? a->y : h->y + 1.5, gz = at_jet ? a->z : h->z;
        float g_agl = at_jet ? a->agl : (float)(h->y - scene_ground(h->x, h->z));
        if (m->decoyed || !alive) { tx = m->dx; ty = m->dy; tz = m->dz; m->dy -= 9 * dt; }
        else { tx = gx; ty = gy; tz = gz; if (at_jet) memcpy(tv, a->vel, sizeof tv); else helo_vel(h, tv); }
        /* a radar missile loses its target in the ground clutter when it flies very low */
        if (!m->ir && !m->decoyed && g_agl < 35 && m->t > 2) { m->decoyed = 1; m->dx = gx; m->dy = gy - 30; m->dz = gz; }
        double rx = tx - m->x, ry = ty - m->y, rz = tz - m->z;
        float dist = (float)sqrt(rx * rx + ry * ry + rz * rz);
        float sp = len3(m->v);
        /* the motor burns for a few seconds, then it coasts and slows */
        float vmax = m->ir ? 560 : 680;
        if (m->t < (m->ir ? 4.5f : 7)) sp += 140 * dt; else sp -= 22 * dt;
        if (sp > vmax) sp = vmax;
        /* steer toward where the target will be */
        float tgo = dist / (sp + 1);
        float want[3] = {(float)(rx + tv[0] * tgo), (float)(ry + tv[1] * tgo), (float)(rz + tv[2] * tgo)};
        float wl = len3(want);
        float dir[3] = {m->v[0] / (sp + 1e-3f), m->v[1] / (sp + 1e-3f), m->v[2] / (sp + 1e-3f)};
        if (m->t > 0.4f && wl > 1) {
            float turn = (m->ir ? 240.0f : 210.0f) / (sp + 1) * dt;   /* most it can turn this step */
            float d0 = 0;
            for (int k = 0; k < 3; k++) { want[k] /= wl; d0 += dir[k] * want[k]; }
            float ang = acosf(fmaxf(-1, fminf(1, d0)));
            float f = ang > turn ? turn / ang : 1;
            for (int k = 0; k < 3; k++) dir[k] += (want[k] - dir[k]) * f;
            float dl = len3(dir);
            for (int k = 0; k < 3; k++) dir[k] /= dl;
        } else {
            m->v[1] -= 9.8f * dt;
        }
        for (int k = 0; k < 3; k++) m->v[k] = dir[k] * sp;
        m->x += m->v[0] * dt; m->y += m->v[1] * dt; m->z += m->v[2] * dt;
        if (frand() < dt * 30) part_add(PK_TRAIL, m->x, m->y, m->z, 1.0f, 2.2f, 2.5f, 0);
        /* the fuze: goes off when it stops getting closer to its target */
        double jx = gx - m->x, jy = gy - m->y, jz = gz - m->z;
        float jd = (float)sqrt(jx * jx + jy * jy + jz * jz);
        if (!at_jet && alive && !m->decoyed && jd < 2000) {
            /* the helicopter's own flares */
            h->flare_t -= dt;
            if (h->flare_t <= 0) {
                h->flare_t = 0.7f;
                for (int k = -1; k <= 1; k += 2) part_add(PK_FLARE, h->x + k * 1.5f, h->y + 0.5f, h->z, 1.0f, 0, 2.5f, -3);
                if (frand() < (m->ir ? 0.25f : 0.15f)) { m->decoyed = 1; m->dx = h->x; m->dy = h->y - 5; m->dz = h->z; }
            }
        }
        if (at_jet && alive && !m->decoyed) {
            coming = 1;
            /* flares or chaff go out by themselves once it is close; each pair may pull it away */
            if (jd < 3000 && m->t > 1 && cms) flare_now = 1;
            /* a MiG's heat-seeker at the Apache down among the trees: the hot ground and the cooled
               exhaust can make it lose the helicopter by itself */
            if (m->mig && m->ir && apache() && a->agl < 30 && m->t > 1 && frand() < dt * 0.15f) {
                m->decoyed = 1; m->dx = a->x + a->vel[0]; m->dy = a->y - 25; m->dz = a->z + a->vel[2];
            }
            if ((jd < 3000 && m->t > 1 && TH.flare_t <= 0 && TH.flares > 0 && cms) || (manual && jd < 4000)) {   /* a pair goes out this frame */
                float chance = m->ir ? (apache() ? 0.3f : 0.22f) : 0.15f + (has_ecm() ? 0.12f : 0);
                if (frand() < chance) { m->decoyed = 1; m->dx = a->x; m->dy = a->y - 5; m->dz = a->z; }
            }
            /* a hard turn at the last moment can make it overshoot */
            if (jd < 1500 && !m->dodge_tried && a->g_load > 4) {
                m->dodge_tried = 1;
                if (frand() < 0.35f) { m->decoyed = 1; m->dx = a->x + a->vel[0] * 0.5; m->dy = a->y - 10; m->dz = a->z + a->vel[2] * 0.5; }
            }
        }
        if (alive && !m->decoyed && jd < 12) { missile_burst(m, 1, jd); continue; }
        if (alive && !m->decoyed && jd < 40 && jd > m->best + 0.5f) { missile_burst(m, 1, m->best); continue; }
        if (jd < m->best) m->best = jd;
        if (m->y < scene_ground(m->x, m->z) + 1 || m->t > 22 || (m->decoyed && dist < 8)) missile_burst(m, 0, 0);
    }
    if ((flare_now && TH.flare_t <= 0 && TH.flares > 0) || manual) {
        TH.flares -= 2;
        TH.flare_t = 0.5f;
        for (int s = -1; s <= 1; s += 2) {
            double x, y, z;
            float p[3] = {s * 2.0f, -0.5f, -6.0f};
            jet_point(p, &x, &y, &z);
            part_add(PK_FLARE, x, y, z, 1.1f, 0, 3.0f, -4);
        }
    }
    TH.warn = coming ? 2 : TH.radar_seen > 0 ? 1 : 0;
}

static void update_eslugs(float dt)
{
    Aircraft *a = &G.ac;
    for (int i = 0; i < MAX_ESLUG; i++) {
        ESlug *e = &eslug[i];
        if (!e->on) continue;
        double p0[3] = {e->x, e->y, e->z};
        e->v[1] -= 9.8f * dt;
        e->x += e->v[0] * dt; e->y += e->v[1] * dt; e->z += e->v[2] * dt;
        e->life -= dt;
        double p1[3] = {e->x, e->y, e->z};
        float t;
        if (!a->crashed && seg_hits(p0, p1, a->x, a->y, a->z, JET_HIT_R, &t)) {
            e->on = 0;
            double at[3] = {p0[0] + (p1[0] - p0[0]) * t, p0[1] + (p1[1] - p0[1]) * t, p0[2] + (p1[2] - p0[2]) * t};
            jet_hit(e->mig ? 4.0f : 2.5f, e->mig ? "a MiG's cannon" : "an AA gun", at, 0);
            continue;
        }
        int hit = 0;
        for (int h = 0; h < nhelo && !hit; h++) {
            if (!helo_live(&helos[h])) continue;
            if (seg_hits(p0, p1, helos[h].x, helos[h].y + 1.5, helos[h].z, HELO_HIT_R, &t)) { weapons_helo_hit(h, 5, e->mig ? "a MiG" : "an AA gun"); hit = 1; }
        }
        if (hit) { e->on = 0; continue; }
        if (e->life <= 0 || (e->mig && e->y < scene_ground(e->x, e->z))) {   /* the flak shell bursts at the end of its flight */
            if (!e->mig && cam_dist(e->x, e->y, e->z) < 4000) part_add(PK_SMOKE, e->x, e->y, e->z, 1.5f, 2.5f, 2.0f, 0);
            e->on = 0;
        }
    }
}

/* an enemy fighter's cannon round */
void weapons_air_shot(double x, double y, double z, const float *v)
{
    for (int i = 0; i < MAX_ESLUG; i++) {
        if (eslug[i].on) continue;
        ESlug *e = &eslug[i];
        e->on = 1; e->mig = 1;
        e->x = x; e->y = y; e->z = z;
        memcpy(e->v, v, sizeof e->v);
        e->life = 2.2f;
        return;
    }
}

/* an enemy fighter's heat-seeker, at you */
/* where the gun's rounds will be once they are range metres out ahead (drop and drag), for the air-to-air pipper */
void weapons_gun_air_point(float range, double *p)
{
    const Aircraft *a = &G.ac;
    double x[3];
    muzzle(x);
    float v[3];
    for (int k = 0; k < 3; k++) v[k] = a->vel[k] + a->rot[6 + k] * GUN_SPEED;
    const float dt = 1.0f / 120.0f;
    for (float t = 0; t < 3.0f; t += dt) {
        double ahead = (x[0] - a->x) * a->rot[6] + (x[1] - a->y) * a->rot[7] + (x[2] - a->z) * a->rot[8];
        if (ahead >= range) {   /* back up to just that range */
            float rel = GUN_SPEED;
            double over = (ahead - range) / rel;
            for (int k = 0; k < 3; k++) x[k] -= (v[k] - a->vel[k]) * over;
            break;
        }
        float sp = len3(v);
        for (int k = 0; k < 3; k++) v[k] -= GUN_DRAG * sp * v[k] * dt;
        v[1] -= GRAVITY * dt;
        for (int k = 0; k < 3; k++) x[k] += v[k] * dt;
        /* it travels on with the jet's speed, so measure against where the jet will be */
        for (int k = 0; k < 3; k++) x[k] -= a->vel[k] * dt;
    }
    /* back to the frame where the target flies along with you */
    for (int k = 0; k < 3; k++) p[k] = x[k];
}

void weapons_air_missile(double x, double y, double z, const float *v)
{
    for (int i = 0; i < MAX_EMIS; i++) {
        if (emis[i].on) continue;
        EMis *m = &emis[i];
        memset(m, 0, sizeof *m);
        m->on = 1; m->ir = 1; m->mig = 1;
        m->aim = -1;
        m->x = x; m->y = y; m->z = z;
        memcpy(m->v, v, sizeof m->v);
        m->best = 1e9f;
        m->t = 0.3f;   /* off the rail already pointing the right way */
        part_add(PK_SMOKE, x, y, z, 2, 3, 2, 0);
        play_at(SND_MISSILE, x, y, z, 0.9f, 9000);
        TH.launches++;
        toast(RGB(255, 110, 90), "A MiG fired a heat-seeker at you!");
        return;
    }
}

static void update_threats(float dt)
{
    Aircraft *a = &G.ac;
    update_eslugs(dt);
    update_missiles(dt);
    TH.radar_seen -= dt;
    /* a damaged engine stays dead until the jet is repaired */
    for (int e = 0; e < 2; e++) {
        a->eng_broken[e] = TH.eng_dead[e];
        if (TH.eng_dead[e] && a->eng_state[e] != SYS_OFF) a->eng_state[e] = SYS_OFF;
    }
    /* smoke from a damaged jet: a thin grey trail from the holes, black smoke from a hit engine, and
     * flames out of its back for a while after the hit */
    if (TH.damage >= 25 && !a->crashed) {
        TH.smoke_t -= dt;
        if (TH.smoke_t <= 0) {
            TH.smoke_t = TH.damage >= 60 ? 0.05f : 0.1f;
            double x, y, z;
            float p[3] = {(TH.eng_dead[0] ? -1.4f : 1.4f), 1.6f, -5.5f};
            jet_point(p, &x, &y, &z);
            part_add(TH.eng_dead[0] || TH.eng_dead[1] ? PK_SMOKE_K : PK_SMOKE, x, y, z, 1.0f, 3.0f, 3.5f, 1);
            if (TH.eng_dead[0] && TH.eng_dead[1]) {
                float q[3] = {1.4f, 1.6f, -5.5f};
                jet_point(q, &x, &y, &z);
                part_add(PK_SMOKE_K, x, y, z, 1.0f, 3.0f, 3.5f, 1);
            }
        }
    }
    for (int e = 0; e < 2; e++) {
        if (TH.fire_t[e] <= 0) continue;
        if (a->crashed) { TH.fire_t[e] = 0; continue; }
        /* a fire burns until its handle is pulled. After about 12 seconds it burns through that
         * side's hydraulic pipes; after 30 it spreads into the jet itself */
        TH.fire_t[e] += dt;
        if (TH.fire_t[e] > 12 && !emerg_leaking(e)) emerg_fail(e ? EM_HYD_R : EM_HYD_L);
        if (TH.fire_t[e] > 30 && G.mode == M_FLY) {
            if (!TH.fire_said[e]) {
                TH.fire_said[e] = 1;
                toast(RGB(255, 90, 70), "The %s engine fire is spreading! Pull its handle now", e ? "right" : "left");
            }
            TH.damage += dt * 1.5f;
            if (TH.damage >= 100) {
                TH.damage = 100;
                part_add(PK_FLASH, a->x, a->y, a->z, 14, 20, 0.4f, 0);
                play_at(SND_EXPLODE, a->x, a->y, a->z, 1.0f, 12000);
                ac_shot_down(a, "Lost to an engine fire");
                continue;
            }
        }
        /* the flames themselves are drawn on the jet (damage.c); here only a few sparks fly off */
        if (cam_dist(a->x, a->y, a->z) < 1500 && frand() < dt * 6) {
            double x, y, z;
            float p[3] = {e ? 1.45f : -1.45f, 1.6f + srand1() * 0.3f, -4.5f - frand()};
            jet_point(p, &x, &y, &z);
            part_add(PK_SPARK, x, y, z, 0.35f, 0, 0.3f, 0);
        }
    }
    if (TH.warn == 2 && panels_get(SW_MWS)) {   /* the missile warning tone needs MWS on */
        TH.beep_t -= dt;
        if (TH.beep_t <= 0) { TH.beep_t = 0.7f; audio_play(SND_CAUTION, 0.6f, 1.3f); }
    } else TH.beep_t = 0;
    int jet_ok = !a->crashed && !a->on_ground && G.mode != M_WALK && G.mode != M_DRIVE;
    /* guns and missile teams aim by eye: in thick fog they see the jet later (the SAM's radar doesn't care) */
    float eye = 1 - 0.45f * env_fog(&G.env, a->x, a->z);
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        if (!t->alive || t->side || t->group != 1) continue;
        const Shooter *sh = &SH[t->kind];
        if (sh->range <= 0) continue;
        if (t->moving) continue;   /* a SAM on the move: its radar is packed away */
        if (t->scoot_t > 0) {
            t->scoot_t -= dt;
            if (t->scoot_t <= 0) {
                /* its missile has flown: pack up and drive 500 to 900 m off before it is found */
                float ang = frand() * 6.28318f, far = 500 + frand() * 400;
                t->goal_x = t->x + sinf(ang) * far;
                t->goal_z = t->z + cosf(ang) * far;
                t->moving = 1;
                t->burst = 0;
                sam_moved_new = 1;
                continue;
            }
        }
        if (t->cool > 0) t->cool -= dt;
        /* an AA gun keeps firing through its burst */
        if (t->kind == TGT_AAA && t->burst > 0) {
            t->burst -= dt;
            if (frand() < dt * 10) aaa_round(t);
            continue;
        }
        /* pick a target: the jet or a helicopter, whichever is closer and in reach */
        int aim = -2;
        double best = 1e18;
        if (jet_ok) {
            double dx = a->x - t->x, dy = a->y - t->y, dz = a->z - t->z;
            double d = sqrt(dx * dx + dy * dy + dz * dz);
            float rng = (t->kind == TGT_SAM ? sh->range : sh->range * eye) * game_enemy(0.85f, 1, 1.1f);
            int reach = d <= rng && dy <= sh->max_up && a->agl >= sh->min_agl;   /* min_agl: under the radar */
            if (t->kind == TGT_SAM && reach) {
                /* the radar looks twice a second, and the jet's warning shows while it can see you */
                t->burst -= dt;
                if (t->burst <= 0) {
                    t->burst = 0.5f;
                    if (sees_jet(t->x, t->y + 2.5, t->z)) TH.radar_seen = 1.2f;
                    else reach = 0;
                }
                if (TH.radar_seen <= 0) reach = 0;
            }
            if (reach) { aim = -1; best = d; }
        }
        if (t->cool > 0) continue;
        for (int h = 0; h < nhelo; h++) {
            const Helo *hp = &helos[h];
            if (!helo_live(hp) || hp->state == HS_WAIT || hp->state == HS_DONE) continue;
            double dx = hp->x - t->x, dy = hp->y - t->y, dz = hp->z - t->z;
            double d = sqrt(dx * dx + dy * dy + dz * dz);
            if (d > HELO_RANGE[t->kind] || d >= best) continue;
            if (hp->y - scene_ground(hp->x, hp->z) < sh->min_agl) continue;
            if (!sees_point(t->x, t->y + 2.5, t->z, hp->x, hp->y + 1.5, hp->z)) continue;
            aim = h; best = d;
        }
        if (aim == -2) { t->cool = 1; continue; }
        if (aim == -1 && t->kind != TGT_SAM && !sees_jet(t->x, t->y + 2.5, t->z)) { t->cool = 1.5f; continue; }
        t->aim = aim;
        float slow = game_enemy(1.5f, 1, 0.75f);   /* the enemy setting: how soon they shoot again */
        if (t->kind == TGT_AAA) {
            t->burst = 1.0f + frand() * 0.6f;
            t->cool = (sh->cool + frand() * 2) * slow;
        } else if (t->ammo > 0) {
            int flying = 0;
            for (int k = 0; k < MAX_EMIS; k++) flying += emis[k].on;
            if (flying >= (G.set.enemy >= 2 ? 3 : 2)) { t->cool = 2; continue; }
            launch_missile(t);
            t->ammo--;
            t->cool = (sh->cool + frand() * 4) * slow;
            /* shoot and scoot: a SAM that fired at you may move once its missile has flown */
            if (t->kind == TGT_SAM && aim == -1 && t->ammo > 0 && frand() < game_enemy(0, 0.5f, 1)) t->scoot_t = 8 + frand() * 4;
        }
    }
}

/* ------------------------------------------------------------------ friendly helicopters */

int weapons_add_helo(const char *name, double x, double z, float hdg)
{
    if (nhelo >= MAX_HELOS) return -1;
    Helo *h = &helos[nhelo];
    memset(h, 0, sizeof *h);
    h->on = 1;
    h->state = HS_WAIT;
    snprintf(h->name, sizeof h->name, "%s", name);
    h->x = x; h->z = z; h->y = scene_ground(x, z);
    h->hdg = hdg;
    h->hp = 100;
    h->land_at = h->hold_at = -1;
    return nhelo++;
}

void weapons_helo_route(int i, const double *wx, const double *wz, int n, int land_at, int hold_at, float ground_secs)
{
    if (i < 0 || i >= nhelo) return;
    Helo *h = &helos[i];
    if (n > HELO_WP) n = HELO_WP;
    for (int k = 0; k < n; k++) { h->wx[k] = wx[k]; h->wz[k] = wz[k]; }
    h->nw = n; h->wi = 0;
    h->land_at = land_at; h->hold_at = hold_at;
    h->ground_secs = ground_secs;
}

Helo *weapons_helo(int i) { return i >= 0 && i < nhelo ? &helos[i] : NULL; }
int weapons_helo_count(void) { return nhelo; }
int weapons_helos_alive(void)
{
    int n = 0;
    for (int i = 0; i < nhelo; i++) n += helo_live(&helos[i]);
    return n;
}
void weapons_clear_helos(void) { memset(helos, 0, sizeof helos); nhelo = 0; }

/* ---- the strike flight ---- */
static float clampw(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
int weapons_strike(const char *name, double x, double z, float hdg)
{
    if (strk.on) return 0;
    memset(&strk, 0, sizeof strk);
    strk.on = 1;
    snprintf(strk.name, sizeof strk.name, "%s", name);
    strk.tx = x; strk.tz = z; strk.hdg = hdg;
    strk.x = x - sinf(hdg) * 5000; strk.z = z - cosf(hdg) * 5000;
    strk.y = ground_at(strk.x, strk.z) + 700;
    strk.look.type = PLANE_A10;
    loadout_apply(&strk.look, LO_LASER);
    return 1;
}
int weapons_strike_busy(void) { return strk.on; }
const char *weapons_strike_name(void) { return strk.on ? strk.name : NULL; }
int weapons_strike_where(double *p) { if (!strk.on) return 0; p[0] = strk.x; p[1] = strk.y; p[2] = strk.z; p[3] = strk.hdg; return 1; }
void weapons_clear_strike(void) { memset(&strk, 0, sizeof strk); strike_kills = 0; }

static void update_strike(float dt)
{
    if (!strk.on) return;
    const float sp = 210;
    strk.t += dt;
    double gy = ground_at(strk.x, strk.z);
    if (!strk.dropped) {
        /* straight in at the target, about 650 m above the ground */
        float want = atan2f((float)(strk.tx - strk.x), (float)(strk.tz - strk.z));
        float d = want - strk.hdg;
        while (d > 3.14159f) d -= 6.28318f;
        while (d < -3.14159f) d += 6.28318f;
        strk.hdg += clampw(d, -0.3f * dt, 0.3f * dt);
        strk.bank = clampw(d * 3, -0.5f, 0.5f);
        strk.y += (gy + 650 - strk.y) * dt * 0.4;
        double dx = strk.tx - strk.x, dz = strk.tz - strk.z;
        if (dx * dx + dz * dz < 2100.0 * 2100.0) {
            /* four guided bombs on a line through the target, along our track */
            float s = sinf(strk.hdg), c = cosf(strk.hdg);
            static const float off[STRIKE_BOMBS] = {-42, -14, 14, 42};
            for (int b = 0, i = 0; b < STRIKE_BOMBS && i < MAX_PROJ; i++) {
                Proj *p = &proj[i];
                if (p->on) continue;
                memset(p, 0, sizeof *p);
                p->on = 1; p->wpn = WPN_GBU12; p->target = -1; p->strike = 1;
                p->x = strk.x + c * (b - 1.5f) * 2.5f; p->y = strk.y - 1.5; p->z = strk.z - s * (b - 1.5f) * 2.5f;
                p->v[0] = s * sp; p->v[1] = -2; p->v[2] = c * sp;
                p->ax = strk.tx + s * off[b]; p->az = strk.tz + c * off[b];
                b++;
            }
            for (int st = 0; st < AC_STATIONS; st++) if (strk.look.stores[st] == STORE_GBU12) strk.look.stores[st] = STORE_NONE;
            strk.dropped = 1;
            strk.t = 0;
        }
    } else {
        /* off to the right and climbing away */
        strk.hdg += 0.22f * dt;
        strk.bank += (0.8f - strk.bank) * dt;
        strk.y += 30 * dt;
        if (strk.t > 35) strk.on = 0;
    }
    strk.x += sinf(strk.hdg) * sp * dt;
    strk.z += cosf(strk.hdg) * sp * dt;
}

/* ---- your wingman ----
 * Warthog 2 joins you after take-off on a campaign sortie and holds formation off your right wing.
 * Tell it to attack (the WING button) and it goes after the target you have locked, or the nearest
 * enemy it can see near you, with gun runs: set up about 2.6 km out, dive in, fire, pull off, again.
 * The enemy's guns and missiles can hurt it (worked out roughly, not round by round); badly hurt it
 * heads home, and it can be shot down. It leaves to land when you land. */
#define WING_ROUNDS 1150
static struct {
    int on, state, target, phase, rounds, kills, firing, round_count;
    double x, y, z, home_x, home_z;
    float v[3], hdg, pitch, bank, hp, t, fire_t, fire_acc, danger_t, flak_t, said_t, off_t;
    int msg_new;
    char msg[100];
    Aircraft look;
} WG;

/* the pilot's skill: how wide the rounds spray, how much the enemy's fire hurts, how far out it fires */
static int wing_level = 1;
static const float WING_SPREAD[4] = {0.010f, 0.006f, 0.0045f, 0.0032f};
static const float WING_DANGER[4] = {1.3f, 1.0f, 0.8f, 0.6f};
static const float WING_RANGE[4] = {1250, 1500, 1650, 1800};
void weapons_wing_skill(int level) { wing_level = level < 0 ? 0 : level > 3 ? 3 : level; }

static void wing_say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(WG.msg, sizeof WG.msg, fmt, ap);
    va_end(ap);
    WG.msg_new = 1;
}

static void wing_killed(int kind)
{
    WG.kills++;
    (void)kind;
}

static float wpi(float a)
{
    while (a > 3.14159f) a -= 6.28318f;
    while (a < -3.14159f) a += 6.28318f;
    return a;
}

void weapons_wing_spawn(double home_x, double home_z)
{
    Aircraft *a = &G.ac;
    memset(&WG, 0, sizeof WG);
    WG.on = 1;
    WG.state = WG_FORM;
    WG.hp = 100;
    WG.rounds = WING_ROUNDS;
    WG.target = -1;
    WG.home_x = home_x; WG.home_z = home_z;
    float h = atan2f(a->vel[0], a->vel[2]);
    if (hypotf(a->vel[0], a->vel[2]) < 20) h = atan2f(a->rot[6], a->rot[8]);
    /* coming up from behind and to the right */
    WG.x = a->x - sinf(h) * 450 + cosf(h) * 90;
    WG.z = a->z - cosf(h) * 450 - sinf(h) * 90;
    WG.y = fmax(a->y, ground_at(WG.x, WG.z) + 80);
    for (int k = 0; k < 3; k++) WG.v[k] = a->vel[k];
    float sp = len3(WG.v);
    if (sp < 120) { WG.v[0] = sinf(h) * 130; WG.v[1] = 0; WG.v[2] = cosf(h) * 130; }
    WG.hdg = h;
    WG.look.type = PLANE_A10;
    loadout_apply(&WG.look, LO_STANDARD);
}

void weapons_wing_shot_down(void)
{
    if (!WG.on || WG.state == WG_DOWN) return;
    WG.hp = 0;
    WG.state = WG_DOWN;
    wing_say("I'm hit bad, I can't hold it! Warthog 2 ejecting!");
}
void weapons_wing_clear(void) { memset(&WG, 0, sizeof WG); WG.target = -1; }
int weapons_wing_state(void) { return WG.state; }
int weapons_wing_up(void) { return WG.on && (WG.state == WG_FORM || WG.state == WG_ATTACK); }
int weapons_wing_kills(void) { return WG.kills; }
int weapons_wing_rounds(void) { return WG.rounds; }
float weapons_wing_hp(void) { return WG.hp; }
int weapons_wing_where(double *p) { if (!WG.on) return 0; p[0] = WG.x; p[1] = WG.y; p[2] = WG.z; p[3] = WG.hdg; return 1; }
const char *weapons_wing_msg(void)
{
    if (!WG.msg_new) return NULL;
    WG.msg_new = 0;
    return WG.msg;
}

/* the best enemy for the wingman: your locked target, else one marked near you, else the nearest it sees */
static int wing_pick(void)
{
    Aircraft *a = &G.ac;
    if (W.lock >= 0 && W.lock < ntg && tg[W.lock].alive && !tg[W.lock].side && tg[W.lock].group == 1) return W.lock;
    int best = -1;
    double bd = 1e18;
    for (int i = 0; i < ntg; i++) {
        const Target *t = &tg[i];
        if (!t->alive || t->side || t->group != 1 || t->hidden || t->kind == TGT_PILOT) continue;
        double dx = t->x - a->x, dz = t->z - a->z;
        double d = dx * dx + dz * dz;
        if (d > 7000.0 * 7000.0) continue;
        /* guns and missiles first: they are what keeps you both from working */
        if (t->kind == TGT_AAA || t->kind == TGT_MANPADS || t->kind == TGT_SAM) d *= 0.5;
        if (t->marked) d *= 0.7;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

void weapons_wing_order(int attack)
{
    if (!weapons_wing_up()) return;
    if (!attack) {
        if (WG.state == WG_ATTACK) wing_say("Copy, rejoining on your right wing.");
        WG.state = WG_FORM;
        WG.target = -1;
        return;
    }
    if (WG.rounds <= 0) { wing_say("I'm Winchester, no rounds left. Staying with you."); return; }
    int t = wing_pick();
    if (t < 0) { wing_say("No targets in sight from here. Staying on your wing."); return; }
    WG.state = WG_ATTACK;
    WG.target = t;
    WG.phase = 0;
    WG.t = 0;
    wing_say("Copy, going after the %s. Covering you.", TK[tg[t].kind].name);
}

/* steer the wingman's velocity toward 'want' (m/s), turning at about 3 G at most */
static void wing_steer(const float *want, float dt)
{
    float d[3] = {want[0] - WG.v[0], want[1] - WG.v[1], want[2] - WG.v[2]};
    float m = len3(d), lim = 30 * dt;
    if (m > lim) for (int k = 0; k < 3; k++) d[k] *= lim / m;
    for (int k = 0; k < 3; k++) WG.v[k] += d[k];
    float sp = len3(WG.v);
    if (sp < 75) for (int k = 0; k < 3; k++) WG.v[k] *= 75 / sp;
    if (sp > 240) for (int k = 0; k < 3; k++) WG.v[k] *= 240 / sp;
}

/* a velocity toward a point at a speed */
static void toward(double x, double y, double z, float speed, float *out)
{
    float d[3] = {(float)(x - WG.x), (float)(y - WG.y), (float)(z - WG.z)};
    float m = len3(d);
    if (m < 1) m = 1;
    for (int k = 0; k < 3; k++) out[k] = d[k] / m * speed;
}

static void wing_gun(float dt, const Target *t)
{
    WG.fire_acc += 65 * dt;   /* about 3,900 rounds a minute, like yours */
    int n = (int)WG.fire_acc;
    if (n > WG.rounds) n = WG.rounds;
    if (n <= 0) return;
    WG.fire_acc -= n;
    WG.rounds -= n;
    int tracer = (WG.round_count / 5) != ((WG.round_count + n) / 5);
    WG.round_count += n;
    /* aim at the target, leading it a little for its speed */
    double tx = t->x, ty = t->y + 1.2, tz = t->z;
    float dist = (float)sqrt((tx - WG.x) * (tx - WG.x) + (ty - WG.y) * (ty - WG.y) + (tz - WG.z) * (tz - WG.z));
    float tof = dist / GUN_SPEED;
    tx += sinf(t->hdg) * t->speed * tof; tz += cosf(t->hdg) * t->speed * tof;
    ty += 0.5f * GRAVITY * tof * tof;   /* the rounds drop on the way */
    float dir[3];
    toward(tx, ty, tz, 1, dir);
    for (int i = 0; i < MAX_SLUGS; i++) {
        if (slugs[i].on) continue;
        Slug *s = &slugs[i];
        s->on = 1; s->n = n; s->tracer = tracer; s->life = 3.5f; s->wing = 1;
        s->x = WG.x + dir[0] * 9; s->y = WG.y + dir[1] * 9 - 0.6; s->z = WG.z + dir[2] * 9;
        float sp = WING_SPREAD[wing_level];
        float sx = srand1() * sp, sy = srand1() * sp;
        s->v[0] = WG.v[0] + (dir[0] + sx) * GUN_SPEED;
        s->v[1] = WG.v[1] + (dir[1] + sy) * GUN_SPEED;
        s->v[2] = WG.v[2] + (dir[2] - sx) * GUN_SPEED;
        break;
    }
    WG.firing = 1;
}

/* the enemy's guns and missiles against the wingman, worked out once a second */
static void wing_danger(float dt)
{
    WG.danger_t += dt;
    WG.flak_t -= dt;
    if (WG.danger_t < 1) return;
    WG.danger_t -= 1;
    double agl = WG.y - ground_at(WG.x, WG.z);
    float mul = WG.state == WG_ATTACK && WG.phase == 1 ? 1.0f : 0.45f;   /* diving in at a gun is riskiest */
    mul *= WING_DANGER[wing_level];
    for (int i = 0; i < ntg; i++) {
        const Target *t = &tg[i];
        if (!t->alive || t->side || t->group != 1) continue;
        double dx = t->x - WG.x, dy = t->y - WG.y, dz = t->z - WG.z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        float p = 0, dmg = 0;
        if (t->kind == TGT_AAA && d < 2200) { p = 0.07f; dmg = 14; }
        else if (t->kind == TGT_MANPADS && d < 3500 && agl > 30) { p = 0.025f; dmg = 40; }
        else if (t->kind == TGT_SAM && d < 8000 && agl > 100) { p = 0.02f; dmg = 55; }
        if (p <= 0) continue;
        if (t->kind == TGT_AAA && cam_dist(WG.x, WG.y, WG.z) < 5000)   /* flak bursting around it */
            for (int k = 0; k < 2; k++) part_add(PK_SMOKE, WG.x + srand1() * 60, WG.y + srand1() * 30, WG.z + srand1() * 60, 1.5f, 2.5f, 2.0f, 0);
        if (t->kind != TGT_AAA && frand() < p * 3 * mul) {   /* a missile comes up: flares */
            for (int k = -1; k <= 1; k += 2) part_add(PK_FLARE, WG.x + k * 3, WG.y - 1, WG.z, 1.1f, 0, 3.0f, -4);
        }
        if (frand() >= p * mul) continue;
        WG.hp -= dmg * (0.6f + frand() * 0.6f);
        part_add(PK_FLASH, WG.x, WG.y, WG.z, 5, 8, 0.3f, 0);
        play_at(SND_EXPLODE, WG.x, WG.y, WG.z, 0.5f, 6000);
        if (WG.hp <= 0) {
            WG.state = WG_DOWN;
            WG.on = 1;
            wing_say("I'm hit bad, I can't hold it! Warthog 2 ejecting!");
            return;
        }
        if (WG.hp < 35) {
            WG.state = WG_RTB;
            wing_say("Warthog 2 is hit, too much damage. Heading home.");
            return;
        }
        wing_say("Warthog 2, I'm hit by %s, still flying.", t->kind == TGT_AAA ? "flak" : "a missile");
    }
}

static void update_wing(float dt)
{
    if (!WG.on) return;
    Aircraft *a = &G.ac;
    WG.t += dt;
    WG.firing = 0;
    double gy = ground_at(WG.x, WG.z);
    float want[3] = {WG.v[0], WG.v[1], WG.v[2]};
    float ph = atan2f(a->vel[0], a->vel[2]);
    float psp = hypotf(a->vel[0], a->vel[2]);
    if (psp < 20) ph = atan2f(a->rot[6], a->rot[8]);
    /* you landed, crashed or got out: it goes home too */
    if ((WG.state == WG_FORM || WG.state == WG_ATTACK) && (a->crashed || a->on_ground || G.mode == M_WALK || G.mode == M_DRIVE ||
        (a->agl < 70 && psp < 95 && a->gear_down))) {
        WG.state = WG_LEAVE;
        WG.off_t = 0;
        if (!a->crashed) wing_say("Warthog 2, landing after you. Nice flying.");
    }
    switch (WG.state) {
    case WG_FORM: {
        /* 45 m off your right wing, 15 m back, a little higher */
        float s = sinf(ph), c = cosf(ph);
        double px = a->x + c * 45 - s * 15, pz = a->z - s * 45 - c * 15, py = a->y + 5;
        if (py < ground_at(px, pz) + 60) py = ground_at(px, pz) + 60;
        float err[3] = {(float)(px - WG.x), (float)(py - WG.y), (float)(pz - WG.z)};
        float k = 0.35f, m = len3(err) * k;
        float lim = 70;
        for (int i = 0; i < 3; i++) want[i] = a->vel[i] + err[i] * k * (m > lim ? lim / m : 1);
        if (psp < 70) { want[0] = s * 120 + err[0] * 0.2f; want[2] = c * 120 + err[2] * 0.2f; }
        break;
    }
    case WG_ATTACK: {
        if (WG.target < 0 || WG.target >= ntg || !tg[WG.target].alive) {
            if (WG.phase == 1) WG.phase = 2, WG.t = 0;
            if (WG.phase != 2) {
                int t = wing_pick();
                if (t < 0) { wing_say("Target area looks clear. Rejoining."); WG.state = WG_FORM; break; }
                WG.target = t; WG.phase = 0;
                wing_say("Next, the %s.", TK[tg[t].kind].name);
            }
        }
        const Target *t = WG.target >= 0 ? &tg[WG.target] : NULL;
        if (!t) { toward(WG.x + WG.v[0], gy + 600, WG.z + WG.v[2], 190, want); break; }
        double dx = t->x - WG.x, dz = t->z - WG.z, hd = sqrt(dx * dx + dz * dz);
        if (WG.phase == 0) {
            /* set up 2.6 km out on our side of it, 650 m up */
            double ax = WG.x - t->x, az = WG.z - t->z, am = sqrt(ax * ax + az * az);
            if (am < 1) { ax = 1; am = 1; }
            double sx = t->x + ax / am * 2600, sz = t->z + az / am * 2600;
            toward(sx, ground_at(sx, sz) + 650, sz, 190, want);
            double ex = sx - WG.x, ez = sz - WG.z;
            if (ex * ex + ez * ez < 600.0 * 600.0 || (hd > 2300 && hd < 3200 && WG.t > 6)) { WG.phase = 1; WG.t = 0; WG.fire_t = 0; }
        } else if (WG.phase == 1) {
            /* the dive at it */
            toward(t->x, t->y + 2, t->z, 205, want);
            float dir[3];
            toward(t->x, t->y + 2, t->z, 1, dir);
            float sp = len3(WG.v), aim = (WG.v[0] * dir[0] + WG.v[1] * dir[1] + WG.v[2] * dir[2]) / sp;
            if (hd < WING_RANGE[wing_level] && aim > 0.97f && WG.rounds > 0 && WG.fire_t < 2.0f) { wing_gun(dt, t); WG.fire_t += dt; }
            if (hd < 650 || WG.fire_t >= 2.0f || WG.t > 25 || WG.y - gy < 90) {
                WG.phase = 2; WG.t = 0;
                if (WG.rounds <= 0) { wing_say("Winchester, out of rounds. Rejoining."); WG.state = WG_FORM; WG.target = -1; }
            }
        } else {
            /* pull off to the side and climb away */
            float s = sinf(WG.hdg + 0.9f), c = cosf(WG.hdg + 0.9f);
            want[0] = s * 200; want[2] = c * 200; want[1] = 35;
            if (WG.t > 7) { WG.phase = 0; WG.t = 0; }
        }
        break;
    }
    case WG_RTB: case WG_LEAVE: {
        double hx = WG.home_x, hz = WG.home_z;
        if (WG.state == WG_LEAVE) { hx = WG.x + WG.v[0] * 10; hz = WG.z + WG.v[2] * 10; }
        toward(hx, ground_at(hx, hz) + 500, hz, 180, want);
        WG.off_t += dt;
        if (WG.off_t > 20 && cam_dist(WG.x, WG.y, WG.z) > 5000) { WG.on = 0; return; }
        if (WG.off_t > 240) { WG.on = 0; return; }
        break;
    }
    case WG_DOWN: {
        /* out of control, smoking, into the ground */
        WG.v[1] -= 9.8f * dt;
        WG.bank += 1.5f * dt;
        if (frand() < dt * 30 && cam_dist(WG.x, WG.y, WG.z) < 9000) part_add(PK_SMOKE, WG.x, WG.y, WG.z, 2.0f, 4, 4.0f, 1);
        WG.x += WG.v[0] * dt; WG.y += WG.v[1] * dt; WG.z += WG.v[2] * dt;
        if (WG.y <= ground_at(WG.x, WG.z)) {
            WG.y = ground_at(WG.x, WG.z);
            part_add(PK_FLASH, WG.x, WG.y + 3, WG.z, 16, 20, 0.5f, 0);
            for (int k = 0; k < 7; k++) part_add(PK_FIRE, WG.x + srand1() * 8, WG.y + 2, WG.z + srand1() * 8, 4, 6, 1.0f, 3);
            play_at(SND_EXPLODE, WG.x, WG.y, WG.z, 1.0f, 12000);
            WG.on = 0;
        }
        return;
    }
    }
    if (!WG.on) return;
    /* keep clear of the ground */
    double ahead_x = WG.x + WG.v[0] * 3, ahead_z = WG.z + WG.v[2] * 3;
    double floor_y = fmax(gy, ground_at(ahead_x, ahead_z)) + (WG.state == WG_ATTACK && WG.phase == 1 ? 60 : 70);
    if (WG.y + WG.v[1] * 2 < floor_y) want[1] = fmaxf(want[1], (float)(floor_y - WG.y) * 0.8f + 15);
    float oh = WG.hdg;
    wing_steer(want, dt);
    WG.x += WG.v[0] * dt; WG.y += WG.v[1] * dt; WG.z += WG.v[2] * dt;
    if (WG.y < gy + 15) WG.y = gy + 15;
    float sp = len3(WG.v);
    WG.hdg = atan2f(WG.v[0], WG.v[2]);
    WG.pitch = asinf(WG.v[1] / sp);
    float rate = dt > 0 ? wpi(WG.hdg - oh) / dt : 0;
    float bank = atanf(rate * sp / 9.8f);
    if (bank > 1.2f) bank = 1.2f;
    if (bank < -1.2f) bank = -1.2f;
    WG.bank += (bank - WG.bank) * fminf(1, dt * 3);
    if (WG.firing) play_at(SND_GUN, WG.x, WG.y, WG.z, 0.35f, 5000);
    if (WG.state != WG_DOWN) wing_danger(dt);
    if (WG.hp < 60 && frand() < dt * 10 && cam_dist(WG.x, WG.y, WG.z) < 8000) part_add(PK_SMOKE, WG.x, WG.y + 1, WG.z, 1.2f, 3, 3.0f, 1);
}

static float wrap_pi(float a)
{
    while (a > 3.14159f) a -= 6.28318f;
    while (a < -3.14159f) a += 6.28318f;
    return a;
}

#define HELO_CRUISE 55.0f     /* m/s, about 107 knots */
#define HELO_AGL 50.0f

static void update_helos(float dt)
{
    for (int i = 0; i < nhelo; i++) {
        Helo *h = &helos[i];
        if (!h->on) continue;
        double gy = scene_ground(h->x, h->z);
        float spin = h->state == HS_WAIT || h->state == HS_DONE ? 6 : 24;
        if (h->state == HS_DOWN) spin = h->fall_t < 6 ? 14 : 0;
        h->rotor += spin * dt;
        if (h->state == HS_DOWN) {
            /* spinning down out of control, then a burning wreck */
            if (h->y > gy + 0.1) {
                h->fall_t += dt;
                h->hdg += 2.5f * dt;
                h->vy -= 9.8f * dt;
                h->speed *= 1 - dt * 0.5f;
                h->x += sinf(h->hdg) * h->speed * dt; h->z += cosf(h->hdg) * h->speed * dt;
                h->y += h->vy * dt;
                h->bank = 0.5f;
                if (frand() < dt * 25) part_add(PK_SMOKE, h->x, h->y + 1.5f, h->z, 1.5f, 3, 3, 1);
                if (h->y <= gy) {
                    h->y = gy; h->vy = 0; h->speed = 0;
                    part_add(PK_FLASH, h->x, h->y + 2, h->z, 10, 12, 0.4f, 0);
                    for (int k = 0; k < 5; k++) part_add(PK_FIRE, h->x + srand1() * 3, h->y + 1.5f, h->z + srand1() * 3, 3, 4, 0.9f, 3);
                    play_at(SND_EXPLODE, h->x, h->y, h->z, 0.9f, 9000);
                }
            } else {
                h->y = gy; h->vy = 0;
                h->fall_t = fmaxf(h->fall_t, 0.01f);   /* (shot up on the ground: a wreck straight away) */
                h->burn_t += dt;
            }
            continue;
        }
        if (h->hp < 50 && frand() < dt * 8) part_add(PK_SMOKE, h->x, h->y + 2, h->z, 1.2f, 2.5f, 2.5f, 1);
        if (h->state == HS_WAIT || h->state == HS_DONE) {
            /* on the ground (or settling onto it) */
            h->speed = 0;
            if (h->y > gy + 0.2) h->y -= fmin(3 * dt, h->y - gy); else h->y = gy;
            h->pitch = h->bank = 0;
            continue;
        }
        if (h->state == HS_GROUND) {
            h->y = gy; h->speed = 0; h->vy = 0;
            h->ground_t += dt;
            if (h->ground_t >= h->ground_secs) { h->wi++; h->state = HS_UP; }
            continue;
        }
        if (h->wi >= h->nw) { h->state = HS_DONE; continue; }
        double dx = h->wx[h->wi] - h->x, dz = h->wz[h->wi] - h->z;
        double d = sqrt(dx * dx + dz * dz);
        float want_spd = HELO_CRUISE, want_agl = HELO_AGL;
        if (h->state == HS_FLY && h->wi == h->hold_at && h->hold && d < 400) h->state = HS_HOLD;
        if (h->state == HS_HOLD) {
            want_spd = 0;
            if (!h->hold) h->state = HS_FLY;
        }
        if (h->state == HS_FLY && h->wi == h->land_at && d < 900) h->state = HS_LAND;
        if (h->state == HS_LAND) {
            want_spd = fminf(HELO_CRUISE, (float)d * 0.07f + 1.5f);
            want_agl = d < 60 ? 0 : fminf(HELO_AGL, (float)d * 0.06f);
            if (d < 60 && h->y - gy < 0.6) {
                h->state = HS_GROUND; h->ground_t = 0; h->y = gy;
                continue;
            }
        }
        if (h->state == HS_UP) {
            want_spd = h->y - gy > 15 ? HELO_CRUISE : 0;
            if (h->y - gy > 25) h->state = HS_FLY;
        }
        if (h->state == HS_FLY && d < 150 && h->wi != h->land_at) {
            h->wi++;
            if (h->wi >= h->nw) { h->state = HS_DONE; continue; }
        }
        /* turn toward the waypoint, speed up or slow down, follow the ground ahead */
        if (d > 1 && (h->speed > 3 || h->state == HS_HOLD || h->state == HS_UP)) {
            float want = atan2f((float)dx, (float)dz);
            float turn = wrap_pi(want - h->hdg);
            float rate = 0.4f * dt;
            float step = turn > rate ? rate : turn < -rate ? -rate : turn;
            h->hdg = wrap_pi(h->hdg + step);
            h->bank += (step / dt * 0.9f - h->bank) * fminf(1, dt * 3);
        }
        float acc = want_spd > h->speed ? 4.0f : 6.0f;
        if (fabsf(want_spd - h->speed) < acc * dt) h->speed = want_spd;
        else h->speed += want_spd > h->speed ? acc * dt : -acc * dt;
        double ahead = scene_ground(h->x + sinf(h->hdg) * 300, h->z + cosf(h->hdg) * 300);
        double floor_y = (h->state == HS_LAND || h->state == HS_UP) ? gy : fmax(gy, ahead);
        double want_y = floor_y + want_agl;
        if (h->state == HS_UP) want_y = gy + 30;
        float vy_want = (float)(want_y - h->y) * 0.8f;
        if (vy_want > 8) vy_want = 8;
        if (vy_want < -6) vy_want = -6;
        h->vy += (vy_want - h->vy) * fminf(1, dt * 2);
        h->x += sinf(h->hdg) * h->speed * dt;
        h->z += cosf(h->hdg) * h->speed * dt;
        h->y += h->vy * dt;
        if (h->y < gy) h->y = gy;
        /* nose down when flying fast, nose up when slowing */
        float pitch_want = -h->speed / HELO_CRUISE * 0.12f + (want_spd < h->speed - 2 ? 0.1f : 0);
        h->pitch += (pitch_want - h->pitch) * fminf(1, dt * 2);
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
        if (p->kind == PK_SMOKE || p->kind == PK_SMOKE_K || p->kind == PK_DUST) p->vy *= 1 - dt * 0.3f;
        if (p->kind == PK_FLARE) {
            p->vy -= 9 * dt;
            if (frand() < dt * 12) part_add(PK_TRAIL, p->x, p->y, p->z, 0.6f, 1.6f, 1.2f, 0);
        }
    }
}

void weapons_update(float dt)
{
    if (dt <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    tgp_update(dt);
    hmcs_update(dt);
    if (!a10()) { W.armed = 0; W.firing = 0; }
    if (W.armed && (G.ac.crashed || G.mode == M_WALK || G.mode == M_DRIVE)) { W.armed = 0; W.firing = 0; }
    update_gun(dt);
    update_slugs(dt);
    update_proj(dt);
    update_targets(dt);
    update_threats(dt);
    update_helos(dt);
    update_strike(dt);
    update_wing(dt);
    migs_update(dt);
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
        for (int i = 0; i < nhelo; i++) {
            Helo *h = &helos[i];
            if (!h->on || h->state != HS_DOWN || h->vy != 0 || h->burn_t > 120 || cam_dist(h->x, h->y, h->z) > 8000) continue;
            part_add(PK_SMOKE, h->x + srand1(), h->y + 2, h->z + srand1(), 2.5f, 3.5f, 5 + frand() * 2, 4 + frand() * 2);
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

static Mesh m_tgt[TGT_COUNT], m_rocket, m_panel, m_helo, m_hrotor, m_trotor;
#define HELO_SCALE 1.3f   /* the helicopter is built a bit small and scaled up */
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
    m = &m_tgt[TGT_MANPADS];   /* two soldiers, one with the launcher on his shoulder */
    mesh_init(m, NULL, 0);
    for (int s = -1; s <= 1; s += 2) {
        mesh_box(m, s * 0.8f, 0.45f, 0, 0.2f, 0.45f, 0.15f, RGB(70, 76, 50));   /* legs */
        mesh_box(m, s * 0.8f, 1.2f, 0, 0.26f, 0.32f, 0.17f, RGB(84, 90, 58));   /* body */
        mesh_box(m, s * 0.8f, 1.65f, 0, 0.12f, 0.13f, 0.12f, RGB(60, 66, 44));  /* helmet */
    }
    mesh_box(m, -0.8f, 1.6f, 0.2f, 0.07f, 0.07f, 0.8f, RGB(52, 60, 40));        /* launcher tube */
    m = &m_tgt[TGT_PILOT];   /* a pilot in a green flight suit with an orange vest */
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0.45f, 0, 0.22f, 0.45f, 0.14f, RGB(80, 92, 70));
    mesh_box(m, 0, 1.2f, 0, 0.27f, 0.32f, 0.17f, RGB(230, 120, 40));
    mesh_box(m, 0, 1.66f, 0, 0.12f, 0.13f, 0.12f, RGB(200, 160, 130));
    mesh_box(m, 0.36f, 1.55f, 0, 0.07f, 0.3f, 0.07f, RGB(80, 92, 70));        /* waving arm */
    /* a utility helicopter, olive drab, nose toward +z */
    {
        #define HS(v) ((v) * HELO_SCALE)
        u32 drab = RGB(78, 86, 60), drab2 = RGB(66, 74, 52), glass = RGB(70, 90, 110), black = RGB(30, 30, 28);
        m = &m_helo;
        mesh_init(m, NULL, 0);
        mesh_box(m, HS(0), HS(1.4f), HS(0.5f), HS(0.95f), HS(0.85f), HS(1.6f), drab);       /* cabin */
        mesh_box(m, HS(0), HS(1.15f), HS(2.5f), HS(0.8f), HS(0.6f), HS(0.45f), drab);       /* nose */
        mesh_box(m, HS(0), HS(1.75f), HS(2.45f), HS(0.78f), HS(0.38f), HS(0.42f), glass);   /* windscreen */
        for (int sd = -1; sd <= 1; sd += 2) mesh_box(m, HS(sd * 0.96f), HS(1.35f), HS(0.4f), HS(0.02f), HS(0.55f), HS(0.75f), black);   /* open doors */
        mesh_box(m, HS(0), HS(2.4f), HS(-0.3f), HS(0.55f), HS(0.32f), HS(1.15f), drab2);    /* engine */
        mesh_box(m, HS(0), HS(2.8f), HS(0.3f), HS(0.1f), HS(0.15f), HS(0.1f), black);       /* rotor mast */
        mesh_box(m, HS(0), HS(1.75f), HS(-3.6f), HS(0.22f), HS(0.22f), HS(2.6f), drab);     /* tail boom */
        mesh_box(m, HS(0), HS(2.4f), HS(-6.0f), HS(0.08f), HS(0.72f), HS(0.38f), drab2);    /* fin */
        mesh_box(m, HS(0), HS(1.75f), HS(-4.8f), HS(0.9f), HS(0.04f), HS(0.22f), drab2);    /* stabiliser */
        for (int sd = -1; sd <= 1; sd += 2) {
            mesh_box(m, HS(sd * 1.05f), HS(0.1f), HS(0.5f), HS(0.06f), HS(0.06f), HS(1.9f), black);   /* skids */
            mesh_box(m, HS(sd * 0.98f), HS(0.38f), HS(1.3f), HS(0.05f), HS(0.3f), HS(0.05f), black);
            mesh_box(m, HS(sd * 0.98f), HS(0.38f), HS(-0.5f), HS(0.05f), HS(0.3f), HS(0.05f), black);
        }
        mesh_init(&m_hrotor, NULL, 0);
        mesh_box(&m_hrotor, HS(0), HS(2.97f), HS(0.3f), HS(0.2f), HS(0.03f), HS(7.2f), black);
        mesh_box(&m_hrotor, HS(0), HS(2.97f), HS(0.3f), HS(7.2f), HS(0.03f), HS(0.2f), black);
        mesh_box(&m_hrotor, HS(0), HS(2.97f), HS(0.3f), HS(0.3f), HS(0.08f), HS(0.3f), drab2);
        mesh_init(&m_trotor, NULL, 0);
        mesh_box(&m_trotor, HS(0.14f), HS(2.45f), HS(-6.1f), HS(0.03f), HS(1.0f), HS(0.1f), black);
        mesh_box(&m_trotor, HS(0.14f), HS(2.45f), HS(-6.1f), HS(0.03f), HS(0.1f), HS(1.0f), black);
        #undef HS
    }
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
typedef struct { R3DVert v[(MAX_PARTS + MAX_SLUGS + MAX_ESLUG) * 4]; uint16_t idx[(MAX_PARTS + MAX_SLUGS + MAX_ESLUG) * 6]; int nv, ni; } Batch;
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

/* effects for the rest of the game (the belly landing's sparks, a crashed jet burning) */
void weapons_fx(int kind, double x, double y, double z, float size)
{
    switch (kind) {
    case FX_SPARK: part_add(PK_SPARK, x, y, z, size, size * 0.5f, 0.15f + frand() * 0.15f, 1 + frand() * 2); break;
    case FX_DUST: part_add(PK_DUST, x, y, z, size, size * 1.5f, 1.5f + frand(), 1 + frand()); break;
    case FX_FIRE: part_add(PK_FIRE, x + srand1() * size * 0.3f, y, z + srand1() * size * 0.3f, size, size * 0.8f, 0.7f + frand() * 0.5f, 3 + frand() * 3); break;
    case FX_SMOKE: part_add(PK_SMOKE, x + srand1() * size * 0.3f, y, z + srand1() * size * 0.3f, size, size * 1.2f, 5 + frand() * 3, 4 + frand() * 3); break;
    case FX_BLAST:
        part_add(PK_FLASH, x, y + size * 0.3f, z, size, size * 2, 0.35f, 0);
        for (int k = 0; k < 9; k++) {
            part_add(PK_FIRE, x + srand1() * size * 0.4f, y + frand() * size * 0.4f, z + srand1() * size * 0.4f, size * 0.4f, size * 0.7f, 0.8f + frand() * 0.6f, 4 + frand() * 6);
            part_add(PK_SMOKE, x + srand1() * size * 0.3f, y + size * 0.3f, z + srand1() * size * 0.3f, size * 0.5f, size * 0.5f, 5 + frand() * 3, 5 + frand() * 3);
        }
        play_at(SND_EXPLODE, x, y, z, 1.0f, 12000);
        break;
    case FX_FLASH:
        part_add(PK_FLASH, x, y, z, size, size * 1.6f, 0.3f, 0);
        for (int k = 0; k < 4; k++) part_add(PK_SMOKE, x + srand1() * size * 0.4f, y + srand1() * size * 0.4f, z + srand1() * size * 0.4f, size * 0.4f, size * 0.4f, 3, 1);
        break;
    case FX_TRAIL: part_add(PK_TRAIL, x, y, z, size, size * 2.2f, 2.5f, 0); break;
    case FX_FLARE: part_add(PK_FLARE, x, y, z, size, 0, 3.0f, -4); break;
    }
}

int weapons_to_screen(double x, double y, double z, float *sx, float *sy) { return to_screen(x, y, z, sx, sy); }

void weapons_draw_helo(double x, double y, double z, float hdg, float pitch, float bank, float rotor)
{
    if (!meshes_built) build_meshes();
    Xform body, part;
    body.x = x; body.y = y; body.z = z;
    rot_from_hpb(body.rot, hdg, pitch, bank);
    mesh_draw(&m_helo, &body);
    if (fmodf(G.time_real, 1.2f) < 0.15f) {
        double bx = body.x + body.rot[3] * 2.0f * HELO_SCALE - body.rot[6] * 4.4f * HELO_SCALE;
        double by = body.y + body.rot[4] * 2.0f * HELO_SCALE - body.rot[7] * 4.4f * HELO_SCALE;
        double bz = body.z + body.rot[5] * 2.0f * HELO_SCALE - body.rot[8] * 4.4f * HELO_SCALE;
        model_glow(bx, by, bz, 0.9f, 255, 40, 30);
    }
    xf_local(&part, &body, 0, 2.97f * HELO_SCALE, 0.3f * HELO_SCALE, 1, rotor);
    mesh_draw(&m_hrotor, &part);
    xf_local(&part, &body, 0.14f * HELO_SCALE, 2.45f * HELO_SCALE, -6.1f * HELO_SCALE, 0, rotor * 3);
    mesh_draw(&m_trotor, &part);
}

/* ---- the replay: what's flying, written down and drawn back ---- */
static int robj(RObj *out, int n, int max, int kind, int id, double x, double y, double z, float h, float p, float b)
{
    if (n >= max) return n;
    RObj *o = &out[n];
    o->kind = kind; o->id = id; o->x = x; o->y = y; o->z = z; o->hdg = h; o->pitch = p; o->bank = b;
    return n + 1;
}

static void dir_hp(const float *v, float *h, float *p)
{
    float l = len3(v);
    *h = atan2f(v[0], v[2]);
    *p = l > 0.1f ? asinf(fmaxf(-1, fminf(1, v[1] / l))) : 0;
}

int weapons_replay_objs(RObj *out, int max)
{
    int n = 0;
    float h, p;
    static const int KIND[WPN_COUNT] = {RO_MK82, RO_GBU12, RO_ROCKET, RO_MAVERICK, RO_AIM9};
    for (int i = 0; i < MAX_PROJ; i++) {
        const Proj *q = &proj[i];
        if (!q->on) continue;
        dir_hp(q->v, &h, &p);
        n = robj(out, n, max, KIND[q->wpn], i, q->x, q->y, q->z, h, p, 0);
    }
    for (int i = 0; i < MAX_EMIS; i++) {
        const EMis *m = &emis[i];
        if (!m->on) continue;
        dir_hp(m->v, &h, &p);
        n = robj(out, n, max, RO_ENEMY_MISSILE, i, m->x, m->y, m->z, h, p, 0);
    }
    for (int i = 0; i < nhelo; i++) {
        const Helo *c = &helos[i];
        if (c->on) n = robj(out, n, max, RO_HELO, i, c->x, c->y, c->z, c->hdg, c->pitch, c->bank);
    }
    if (WG.on) n = robj(out, n, max, RO_WINGMAN, 0, WG.x, WG.y, WG.z, WG.hdg, WG.pitch, WG.bank);
    if (strk.on) n = robj(out, n, max, RO_STRIKE, 0, strk.x, strk.y, strk.z, strk.hdg, strk.dropped ? 0.12f : 0, strk.bank);
    return n;
}


/* bombs, rockets, missiles and helicopters for the replay (the jets and MiGs are drawn elsewhere) */
void weapons_replay_draw(const RObj *o, float time)
{
    if (!meshes_built) build_meshes();
    if (o->kind == RO_HELO) { weapons_draw_helo(o->x, o->y, o->z, o->hdg, o->pitch, o->bank, time * 25); return; }
    Xform xf;
    xf.x = o->x; xf.y = o->y; xf.z = o->z;
    rot_from_hpb(xf.rot, o->hdg, o->pitch, 0);
    int wpn = o->kind == RO_MK82 ? WPN_MK82 : o->kind == RO_GBU12 ? WPN_GBU12 : o->kind == RO_MAVERICK ? WPN_MAVERICK : -1;
    if (wpn >= 0) {
        const Mesh *m = model_store(WPN_STORE[wpn]);
        if (m) mesh_draw(m, &xf);
    } else if (o->kind == RO_ROCKET || o->kind == RO_ENEMY_MISSILE) mesh_draw(&m_rocket, &xf);
    if (o->kind == RO_ROCKET || o->kind == RO_MAVERICK || o->kind == RO_ENEMY_MISSILE)
        model_glow(o->x - xf.rot[6] * 1.4f, o->y - xf.rot[7] * 1.4f, o->z - xf.rot[8] * 1.4f, o->kind == RO_ENEMY_MISSILE ? 1.6f : 0.9f, 255, 210, 110);
}

void weapons_draw(void)
{
    if (!meshes_built) build_meshes();
    const R3DCam *cam = r3d_camera();
    float night = SL.night;
    /* the replay: only the ground is drawn from here (as it was then); replay.c draws what flew */
    int rp = replay_watching();
    /* near the eye, or near where the pod looks when this is the pod's picture */
    double fx, fz;
    scene_detail_point(&fx, &fz);
    /* targets and wrecks */
    for (int i = 0; i < ntg; i++) {
        Target *t = &tg[i];
        if (t->hidden) continue;
        double dx = t->x - fx, dz = t->z - fz;
        if (dx * dx + dz * dz > DRAW_TARGETS * DRAW_TARGETS) continue;
        Xform xf;
        xf_heading(&xf, t->x, t->y, t->z, t->hdg + (t->road_dir < 0 ? 3.14159f : 0));
        if (t->alive || (rp && replay_alive_then(t->x, t->z))) {
            /* the pod's heat camera: engines and crews glow white */
            if (r3d_opt.nvg_grey) mesh_draw_ex(&m_tgt[t->kind], &xf, m_tgt[t->kind].tex, m_tgt[t->kind].flags, 3.2f);
            else mesh_draw(&m_tgt[t->kind], &xf);
            if (t->side && t->kind != TGT_PILOT) {   /* orange recognition panel on the roof */
                static const float roof[TGT_COUNT] = {2.48f, 2.04f, 1.78f, 2.97f, 2.4f, 1.9f, 0};
                Xform px;
                xf_heading(&px, t->x, t->y + roof[t->kind], t->z, t->hdg);
                mesh_draw(&m_panel, &px);
            }
        } else {
            mesh_draw_ex(&m_tgt[t->kind], &xf, NULL, 0, r3d_opt.nvg_grey && t->burn_t < 120 ? 2.2f : 0.28f);
            if (t->burn_t < 120) {
                float fl = 0.7f + 0.3f * sinf(G.time_real * 17 + i * 3.1f);
                model_glow(t->x, t->y + 1.6, t->z, 2.6f * fl, (int)(200 * fl), (int)(90 * fl), 20);
            }
        }
    }
    if (rp) return;
    /* friendly helicopters */
    for (int i = 0; i < nhelo; i++) {
        const Helo *h = &helos[i];
        double hdx = h->x - fx, hdz = h->z - fz;
        if (!h->on || hdx * hdx + hdz * hdz > 9000.0 * 9000.0) continue;
        Xform body, part;
        body.x = h->x; body.y = h->y; body.z = h->z;
        rot_from_hpb(body.rot, h->hdg, h->pitch, h->bank);
        int wreck = h->state == HS_DOWN && h->fall_t > 0 && h->vy == 0;
        if (wreck) {
            mesh_draw_ex(&m_helo, &body, NULL, 0, 0.28f);
            if (h->burn_t < 120) {
                float fl = 0.7f + 0.3f * sinf(G.time_real * 17 + i * 3.1f);
                model_glow(h->x, h->y + 1.6, h->z, 3.0f * fl, (int)(200 * fl), (int)(90 * fl), 20);
            }
            continue;
        }
        mesh_draw(&m_helo, &body);
        if (fmodf(G.time_real + i * 0.37f, 1.2f) < 0.15f) {   /* red beacon on the tail boom, blinking */
            float bp[3] = {0, 2.0f * HELO_SCALE, -4.4f * HELO_SCALE};
            double bx = body.x + body.rot[0] * bp[0] + body.rot[3] * bp[1] + body.rot[6] * bp[2];
            double by = body.y + body.rot[1] * bp[0] + body.rot[4] * bp[1] + body.rot[7] * bp[2];
            double bz = body.z + body.rot[2] * bp[0] + body.rot[5] * bp[1] + body.rot[8] * bp[2];
            model_glow(bx, by, bz, 0.9f, 255, 40, 30);
        }
        xf_local(&part, &body, 0, 2.97f * HELO_SCALE, 0.3f * HELO_SCALE, 1, h->rotor);
        mesh_draw(&m_hrotor, &part);
        xf_local(&part, &body, 0.14f * HELO_SCALE, 2.45f * HELO_SCALE, -6.1f * HELO_SCALE, 0, h->rotor * 3);
        mesh_draw(&m_trotor, &part);
    }
    /* the strike flight */
    if (strk.on) {
        double dx = strk.x - cam->x, dz = strk.z - cam->z;
        if (dx * dx + dz * dz < 12000.0 * 12000.0) {
            Xform xf;
            xf.x = strk.x; xf.y = strk.y; xf.z = strk.z;
            rot_from_hpb(xf.rot, strk.hdg, strk.dropped ? 0.12f : 0, strk.bank);
            model_draw_plane(&strk.look, &xf, 0, G.time_real);
        }
    }
    /* your wingman */
    if (WG.on) {
        double dx = WG.x - cam->x, dz = WG.z - cam->z;
        if (dx * dx + dz * dz < 12000.0 * 12000.0) {
            Xform xf;
            xf.x = WG.x; xf.y = WG.y; xf.z = WG.z;
            rot_from_hpb(xf.rot, WG.hdg, WG.pitch, WG.bank);
            model_draw_plane(&WG.look, &xf, 0, G.time_real);
        }
    }
    /* enemy fighters and your AIM-9s */
    migs_draw();
    /* bombs, rockets and missiles */
    for (int i = 0; i < MAX_PROJ; i++) {
        Proj *p = &proj[i];
        if (!p->on || (p->x - fx) * (p->x - fx) + (p->z - fz) * (p->z - fz) > 5000.0 * 5000.0) continue;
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
    /* missiles fired at the jet */
    for (int i = 0; i < MAX_EMIS; i++) {
        EMis *m = &emis[i];
        if (!m->on || (m->x - fx) * (m->x - fx) + (m->z - fz) * (m->z - fz) > 9000.0 * 9000.0) continue;
        Xform xf;
        xf_dir(&xf, m->x, m->y, m->z, m->v);
        mesh_draw(&m_rocket, &xf);
        if (m->t < (m->ir ? 4.5f : 7)) model_glow(m->x, m->y, m->z, 1.6f, 255, 220, 140);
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
    for (int i = 0; i < MAX_ESLUG; i++) {
        ESlug *e = &eslug[i];
        if (!e->on) continue;
        float w = cam_dist(e->x, e->y, e->z) * 0.007f;
        batch_streak(&g_add, e->x - e->v[0] * 0.06f, e->y - e->v[1] * 0.06f, e->z - e->v[2] * 0.06f, e->x, e->y, e->z, w < 0.8f ? 0.8f : w, 255, 120, 60);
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
        case PK_SMOKE_K: { int c = (int)((22 + 28 * (1 - f)) * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_TRAIL: { int c = (int)(205 * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_SMOKE_G: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(70 * shade), (int)(215 * shade), (int)(80 * shade)); break;
        case PK_SMOKE_R: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(230 * shade), (int)(70 * shade), (int)(55 * shade)); break;
        case PK_SMOKE_W: { int c = (int)(235 * shade); batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, c, c, c); break; }
        case PK_SMOKE_O: batch_sprite(&g_half, p->x, p->y, p->z, p->size, spin, (int)(250 * shade), (int)(130 * shade), (int)(30 * shade)); break;
        case PK_FIRE: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, (int)(255 * f), (int)(140 * f), (int)(40 * f)); break;
        case PK_SPARK: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, 255, (int)(220 * f), (int)(120 * f)); break;
        case PK_FLASH: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, 255, (int)(230 * f), (int)(160 * f)); break;
        case PK_FLARE: batch_sprite(&g_add, p->x, p->y, p->z, p->size, spin, 255, (int)(200 + 55 * f), (int)(120 + 100 * f)); break;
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

#define HUD_G (panels_get(SW_HUD_NIGHT) ? RGBA(80, 190, 105, 170) : RGBA(110, 255, 140, 235))
#define HUD_G2 (panels_get(SW_HUD_NIGHT) ? RGBA(80, 190, 105, 110) : RGBA(110, 255, 140, 150))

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
    /* the HUD's own marks need it powered and not at standby (armament panel) */
    int hud = panels_hud_on(a) && !panels_get(SW_HUD_STBY);
    /* where the targeting pod looks: a small square (a cross in it while the laser shines) */
    if (tgp_have() && !a->on_ground && hud && panels_tgp_on(a)) {
        double tp[3];
        tgp_point(tp);
        if (to_screen(tp[0], tp[1], tp[2], &sx, &sy)) {
            u32 c = tgp_masked() ? HUD_G2 : HUD_G;
            gfx_frame(sx - 6, sy - 6, 12, 12, 1.4f, c);
            if (tgp_lasing() && ((int)(G.time_real * 4) & 1)) { gfx_line(sx - 4, sy, sx + 4, sy, 1.4f, c); gfx_line(sx, sy - 4, sx, sy + 4, 1.4f, c); }
        }
    }
    /* boxes on the targets you can see (armed only, so the range isn't marked all the time) */
    if (W.armed && hud) {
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
        int fc = panels_get(SW_IFFCC) && hud;   /* the fire control computer works out these two */
        if (W.gun_ok && fc && to_screen(W.gun_p[0], W.gun_p[1], W.gun_p[2], &sx, &sy)) {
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
        if (W.drop_ok && fc && to_screen(W.drop_p[0], W.drop_p[1], W.drop_p[2], &sx, &sy)) {
            float fx, fy;
            float spd = len3(a->vel);
            if (spd > 1 && to_screen(a->x + a->vel[0] / spd * 1000, a->y + a->vel[1] / spd * 1000, a->z + a->vel[2] / spd * 1000, &fx, &fy))
                gfx_line(fx, fy, sx, sy, 1.2f, HUD_G2);
            if (W.sel == WPN_ROCKETS) gfx_ring(sx, sy, 7, 1.5f, HUD_G);
            else { gfx_circle(sx, sy, 4, HUD_G); gfx_line(sx - 12, sy, sx - 6, sy, 1.5f, HUD_G); gfx_line(sx + 6, sy, sx + 12, sy, 1.5f, HUD_G); }
        }
    }
    /* friendly helicopters: a blue bracket with the callsign */
    for (int i = 0; i < nhelo; i++) {
        const Helo *h = &helos[i];
        if (!helo_live(h)) continue;
        double dx = h->x - a->x, dy = h->y - a->y, dz = h->z - a->z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 15000) continue;
        u32 hc = h->hp < 50 ? RGBA(255, 170, 90, 230) : RGBA(120, 200, 255, 230);
        char hb[32];
        fmt_km(buf, sizeof buf, d);
        snprintf(hb, sizeof hb, "%s %s", h->name, buf);
        if (d < 700) {   /* close enough to see: just the name, above it */
            if (to_screen(h->x, h->y + 4 + d * 0.012, h->z, &sx, &sy)) gfx_text_c(sx, sy - 14, 11, hc, hb);
            continue;
        }
        if (!to_screen(h->x, h->y + 2, h->z, &sx, &sy)) continue;
        gfx_line(sx - 9, sy - 6, sx - 9, sy + 6, 1.5f, hc); gfx_line(sx + 9, sy - 6, sx + 9, sy + 6, 1.5f, hc);
        gfx_line(sx - 9, sy - 6, sx - 5, sy - 6, 1.5f, hc); gfx_line(sx + 9, sy - 6, sx + 5, sy - 6, 1.5f, hc);
        gfx_line(sx - 9, sy + 6, sx - 5, sy + 6, 1.5f, hc); gfx_line(sx + 9, sy + 6, sx + 5, sy + 6, 1.5f, hc);
        gfx_text_c(sx, sy + 9, 11, hc, hb);
    }
    /* the strike flight: its callsign in blue */
    if (strk.on) {
        double dx = strk.x - a->x, dy = strk.y - a->y, dz = strk.z - a->z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d < 15000 && to_screen(strk.x, strk.y + 3, strk.z, &sx, &sy)) {
            char hb[32];
            fmt_km(buf, sizeof buf, d);
            snprintf(hb, sizeof hb, "%s %s", strk.name, buf);
            gfx_text_c(sx, sy - 16, 11, RGBA(120, 200, 255, 230), hb);
        }
    }
    /* your wingman: its callsign in blue, and what it is doing */
    if (WG.on && WG.state != WG_DOWN) {
        double dx = WG.x - a->x, dy = WG.y - a->y, dz = WG.z - a->z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 120 && d < 15000 && to_screen(WG.x, WG.y + 3, WG.z, &sx, &sy)) {
            char hb[40];
            fmt_km(buf, sizeof buf, d);
            snprintf(hb, sizeof hb, "Warthog 2 %s", buf);
            gfx_text_c(sx, sy - 16, 11, RGBA(120, 200, 255, 230), hb);
        }
    }
    migs_hud(cockpit);
    /* threat warnings: a missile in the air, or a SAM radar watching */
    if (TH.warn && !(TH.warn == 2 && !panels_get(SW_MWS))) {
        double best = 1e18;
        float rel = 0;
        if (TH.warn == 2) {
            for (int i = 0; i < MAX_EMIS; i++) {
                if (!emis[i].on || emis[i].decoyed) continue;
                double dx = emis[i].x - a->x, dz = emis[i].z - a->z;
                if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; rel = atan2f((float)dx, (float)dz) - a->heading; }
            }
        } else {
            for (int i = 0; i < ntg; i++) {
                if (!tg[i].alive || tg[i].kind != TGT_SAM || tg[i].group != 1) continue;
                double dx = tg[i].x - a->x, dz = tg[i].z - a->z;
                if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; rel = atan2f((float)dx, (float)dz) - a->heading; }
            }
        }
        int clock = (int)lroundf(fmodf(rel / 0.5236f + 48, 12));
        if (clock == 0) clock = 12;
        /* two short lines in the gap between the radio box and the weapons panel */
        char l1[32];
        snprintf(l1, sizeof l1, TH.warn == 2 ? "MISSILE %d O'CLOCK" : "RADAR %d O'CLOCK", clock);
        const char *l2 = TH.warn == 2 ? "TURN HARD, GO LOW" : "FLY BELOW 100 M";
        int on = TH.warn == 1 || (int)(G.time_real * 4) % 2 == 0;
        float tw = 214, cx = cockpit ? 566 : 512, wy = 62;
        gfx_rect(cx - tw / 2, wy, tw, 46, RGBA(60, 0, 0, on ? 200 : 120));
        gfx_frame(cx - tw / 2, wy, tw, 46, 2, RGBA(255, 80, 60, on ? 255 : 120));
        unsigned col = TH.warn == 2 ? RGB(255, 120, 100) : RGB(255, 200, 110);
        gfx_text_c(cx, wy + 5, 16, col, l1);
        gfx_text_c(cx, wy + 25, 14, col, l2);
    }
    if (level >= 2) return;
    /* the weapons panel: top right corner in the cockpit, under the instruments outside */
    float px = SCREEN_W - 282, py = cockpit ? 8 : 184, w = 272;
    int show_th = TH.damage > 0 || TH.flares < FLARES_FULL || weapons_alive(1, 0) > 0;
    gfx_panel(px, py, w, show_th ? 106 : 88);
    if (show_th) {
        snprintf(buf, sizeof buf, "FLARES %d", TH.flares);
        gfx_text(px + 12, py + 86, 13, TH.flares ? RGB(200, 215, 230) : RGB(255, 100, 90), buf);
        snprintf(buf, sizeof buf, "DAMAGE %d%%", (int)TH.damage);
        gfx_text_r(px + w - 12, py + 86, 13, TH.damage >= 40 ? RGB(255, 100, 90) : TH.damage > 0 ? RGB(255, 200, 110) : RGB(140, 240, 160), buf);
    }
    if (W.armed) {
        gfx_text(px + 12, py + 6, 16, RGB(255, 110, 90), "ARMED");
        gfx_text_r(px + w - 12, py + 8, 12, RGB(150, 170, 190), "L+R: safe");
    } else {
        gfx_text(px + 12, py + 6, 16, RGB(150, 170, 190), "SAFE");
        gfx_text_r(px + w - 12, py + 8, 12, RGB(150, 170, 190), "L+R or ARM: arm");
    }
    snprintf(buf, sizeof buf, "GUN %d", W.gun_rounds);
    gfx_text(px + 12, py + 28, 15, W.gun_rounds ? RGB(235, 242, 250) : RGB(255, 100, 90), buf);
    snprintf(buf, sizeof buf, "%s x%d", wname(W.sel), weapons_count(W.sel));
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

/* ---- the Apache's turret and its gunner (gunner.c) ---- */
void weapons_set_turret(float az, float el)
{
    W.tur_az = az; W.tur_el = el;
    model_set_turret(az, el);
}
void weapons_turret(float *az, float *el) { *az = W.tur_az; *el = W.tur_el; }
void weapons_gunner_trigger(int on)
{
    if (!apache()) return;
    if (on && W.armed && W.gun_rounds > 0 && !G.ac.on_ground && !G.ac.crashed) W.firing = 1;
    else if (!on) W.firing = 0;
}
int weapons_fire_hellfire(int target)
{
    if (!apache() || !W.armed || G.ac.crashed || weapons_count(WPN_MAVERICK) == 0) return 0;
    if (target < 0 || target >= ntg || !tg[target].alive || tg[target].side) return 0;
    int st = pick_station(STORE_HF4, W.side);
    if (st < 0) return 0;
    int keep = W.lock;
    W.lock = target;
    int i = proj_add(WPN_MAVERICK, st, 25);
    W.lock = keep < 0 ? target : keep;
    if (i < 0) return 0;
    W.side ^= 1;
    W.hf[st]--;
    play_at(SND_HELLFIRE, G.ac.x, G.ac.y, G.ac.z, 0.9f, 3000);
    return 1;
}
