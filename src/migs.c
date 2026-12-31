/* migs.c - enemy fighters and your AIM-9 heat-seekers (see migs.h).
 *
 * The MiGs are flown simply: each has a velocity that turns toward where it wants to go, no faster
 * than about 6 G, and a speed it speeds up or slows down to. That is enough for them to close on you,
 * turn behind you, run past and come back. Their shots and missiles are flown by weapons.c with the
 * rest of the enemy fire, so your flares and hard turns work against them the same way.
 * Drawn with one small mesh (about 120 triangles); nothing here is saved. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "panels.h"
#include "migs.h"
#include "game.h"
#include "weapons.h"
#include "audio.h"
#include "scene.h"
#include "mesh.h"
#include "model.h"
#include "replay.h"
#include "carrier.h"

#define MIG_SPEED 235.0f        /* m/s cruising in (about 460 knots) */
#define MIG_TURN 0.27f          /* most it turns, radians a second (about 6 G at its speed) */
#define MIG_HP 100.0f
#define MIG_MISSILES 2
#define MIG_ROUNDS 150
#define MIG_FLARES 12
#define MIG_HIT_R 7.0f          /* your rounds count as hits this close to its middle */
#define MIG_FIGHT_SECS 150.0f   /* fuel for this long near you, then it goes home */
#define MAX_AIM9 4
#define HELO_SPEED 62.0f        /* the attack helicopter, m/s (about 120 knots) */
#define HELO_TURN 0.55f
#define HELO_HP 80.0f
#define HELO_ROUNDS 360
#define HELO_FIGHT_SECS 320.0f
#define AIM9_CONE 0.21f         /* the seeker sees about 12 degrees off the nose */
#define AIM9_MIN 300.0f
#define AIM9_MAX 6000.0f

enum { MG_OFF, MG_INBOUND, MG_ATTACK, MG_EXTEND, MG_DEFEND, MG_LEAVE, MG_DOWN };

typedef struct {
    int state, missiles, rounds, flares, burst;
    int helo;                   /* an attack helicopter, not a MiG */
    double hx, hz;              /* the helicopter's hunting ground */
    float rotor, jink_t, jink, see;
    double x, y, z;
    float v[3], hdg, pitch, bank;
    float hp, state_t, fight_t, life, gun_cool, mis_cool, shot_t, flare_t, hit_t;
    float home_hdg;
    /* hunting a helicopter: it has to be seen before it can be shot at */
    int sees;                   /* the pilot has the Apache in sight now */
    float spot_t, gci_t, hunt_t;        /* the next look, the next steer from their ground radar */
    double lx, ly, lz;          /* where they last knew it was */
} Mig;

typedef struct {
    int on, target, decoyed;
    double x, y, z, dx, dy, dz;
    float v[3], t, best;
} Aim9;

static Mig mig[MAX_MIGS];
static Aim9 aim9[MAX_AIM9];
static int kills, seek, seek_mig = -1, said_tone;
static char msg[100];
static int msg_new;
static Mesh m_mig, m_aim9, m_hind, m_hind_rotor, m_hind_tail;
static int built;
static int said_spot;           /* "they've seen you" said for this lot of MiGs */
static int said_home;           /* "low on fuel, heading home" said for this lot */
static float raid_t = -1;       /* the carrier's MiG raids: seconds to the next one (-1 not counting) */
static int raid_told, raids;

static uint32_t g_rng = 0x51f15e7u;
void migs_seed(uint32_t s) { g_rng = s; }
static float frand(void) { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) * (1.0f / 16777216.0f); }
static float srand1(void) { return frand() * 2 - 1; }
static float len3(const float *v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static float wrap_pi(float a)
{
    while (a > 3.14159f) a -= 6.28318f;
    while (a < -3.14159f) a += 6.28318f;
    return a;
}

static void say(const char *s) { snprintf(msg, sizeof msg, "%s", s); msg_new = 1; }

const char *migs_callsign(void)
{
    return G.ac.type == PLANE_F18 ? "Rhino" : G.ac.type == PLANE_AH64 ? "Gunfighter" : "Warthog";
}

/* you are in the Apache: the MiGs hunt a low, slow helicopter, not a jet */
static int heli_target(void) { return G.ac.type == PLANE_AH64; }
const char *migs_msg(void) { if (!msg_new) return NULL; msg_new = 0; return msg; }

static float view_dist(double x, double y, double z)
{
    double dx = x - G.view.x, dy = y - G.view.y, dz = z - G.view.z;
    return (float)sqrt(dx * dx + dy * dy + dz * dz);
}

static void play_at(int snd, double x, double y, double z, float loud, float range)
{
    float d = view_dist(x, y, z);
    float v = loud * (1.0f - d / range);
    if (v > 0.02f) audio_play(snd, v, d > range * 0.4f ? 0.85f : 1.0f);
}

static int live(const Mig *m) { return m->state != MG_OFF && m->state != MG_DOWN; }

/* you are flying (not parked, crashed, walking about or hanging under the parachute) */
static int jet_flying(void)
{
    const Aircraft *a = &G.ac;
    return !a->crashed && !a->on_ground && (G.mode == M_FLY || G.mode == M_PAUSE) &&
           (G.ac.type == PLANE_A10 || G.ac.type == PLANE_F18 || G.ac.type == PLANE_AH64);
}

/* nothing but sky between two points */
static int clear_line(double x0, double y0, double z0, double x1, double y1, double z1)
{
    for (int k = 1; k < 8; k++) {
        double f = k / 8.0;
        double px = x0 + (x1 - x0) * f, py = y0 + (y1 - y0) * f, pz = z0 + (z1 - z0) * f;
        if (py < scene_ground(px, pz) + 2) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ the model */

static void build(void)
{
    built = 1;
    u32 grey = RGB(128, 134, 140), dark = RGB(58, 62, 66), belly = RGB(160, 166, 170);
    u32 glass = RGB(40, 60, 80), mark = RGB(220, 180, 40), red = RGB(190, 40, 35);
    Mesh *m = &m_mig;
    mesh_init(m, NULL, 0);
    /* the body: a tube from the nose intake to the jet pipe, 15 m long */
    static const float z[6] = {7.6f, 6.4f, 3.0f, -2.0f, -6.0f, -7.4f};
    static const float y[6] = {0, 0.05f, 0.1f, 0.1f, 0.15f, 0.15f};
    static const float rx[6] = {0.55f, 0.72f, 0.82f, 0.85f, 0.7f, 0.6f};
    static const float ry[6] = {0.55f, 0.75f, 0.95f, 0.9f, 0.75f, 0.6f};
    mesh_tube(m, 6, z, y, rx, ry, 6, 0, grey, NULL, 1);
    mesh_box(m, 0, -0.62f, 0, 0.55f, 0.12f, 4.0f, belly);          /* belly */
    mesh_box(m, 0, 0.92f, 4.1f, 0.38f, 0.32f, 1.0f, glass);        /* canopy */
    mesh_box(m, 0, 0.75f, 2.6f, 0.3f, 0.2f, 0.8f, grey);           /* spine behind it */
    mesh_box(m, 0, 0, 7.75f, 0.32f, 0.32f, 0.12f, dark);           /* the intake's dark mouth */
    mesh_box(m, 0, 0.15f, -7.5f, 0.42f, 0.42f, 0.12f, dark);       /* the jet pipe */
    for (int s = -1; s <= 1; s += 2) {
        /* swept wings, thin, from the middle of the body */
        float w[4][3] = {{s * 0.8f, -0.1f, 1.6f}, {s * 0.8f, -0.1f, -2.6f}, {s * 4.7f, -0.25f, -3.9f}, {s * 4.7f, -0.25f, -2.6f}};
        float off[3] = {0, 0.14f, 0};
        mesh_slab(m, w, off, grey);
        /* the tail planes */
        float t[4][3] = {{s * 0.6f, 0.1f, -4.9f}, {s * 0.6f, 0.1f, -7.2f}, {s * 2.6f, 0.05f, -7.6f}, {s * 2.6f, 0.05f, -6.6f}};
        mesh_slab(m, t, off, grey);
        /* the made-up Kessar Pact mark: a yellow triangle with a red bar, under each wing tip */
        mesh_box(m, s * 3.6f, -0.27f, -3.1f, 0.42f, 0.02f, 0.42f, mark);
        mesh_box(m, s * 3.6f, -0.29f, -3.1f, 0.42f, 0.02f, 0.1f, red);
    }
    /* the fin, swept back */
    float fin[4][3] = {{-0.07f, 0.6f, -3.6f}, {-0.07f, 0.6f, -6.9f}, {-0.07f, 3.3f, -7.8f}, {-0.07f, 3.3f, -6.4f}};
    float fo[3] = {0.14f, 0, 0};
    mesh_slab(m, fin, fo, grey);
    mesh_box(m, 0, 2.2f, -6.6f, 0.09f, 0.35f, 0.35f, red);          /* a red band on the fin */

    /* the attack helicopter: a long body with two cockpits one behind the other, stub wings with
       rocket pods, in brown and green, nose toward +z (about 150 triangles with its rotors) */
    {
        u32 tan = RGB(120, 104, 70), green = RGB(72, 86, 56), dk = RGB(36, 38, 34), gl = RGB(60, 80, 96);
        m = &m_hind;
        mesh_init(m, NULL, 0);
        static const float hz[6] = {6.2f, 5.2f, 2.5f, -1.5f, -3.5f, -4.2f};
        static const float hy[6] = {-0.2f, 0, 0.15f, 0.3f, 0.4f, 0.45f};
        static const float hrx[6] = {0.35f, 0.62f, 0.95f, 1.0f, 0.7f, 0.45f};
        static const float hry[6] = {0.4f, 0.75f, 1.05f, 1.1f, 0.8f, 0.5f};
        mesh_tube(m, 6, hz, hy, hrx, hry, 6, 0, tan, NULL, 1);
        mesh_box(m, 0, 0.55f, 4.7f, 0.42f, 0.35f, 0.75f, gl);        /* the gunner's glass, low in front */
        mesh_box(m, 0, 1.05f, 3.2f, 0.45f, 0.38f, 0.7f, gl);         /* the pilot's glass, higher behind */
        mesh_box(m, 0, 1.3f, 0.2f, 0.7f, 0.42f, 1.9f, green);        /* the engines on top */
        mesh_box(m, 0, 1.85f, 0.4f, 0.12f, 0.2f, 0.12f, dk);         /* rotor mast */
        mesh_box(m, 0, 0.7f, -8.0f, 0.22f, 0.25f, 3.9f, tan);        /* tail boom */
        mesh_box(m, 0, 1.7f, -11.4f, 0.1f, 1.25f, 0.55f, green);     /* fin */
        mesh_box(m, 0, -0.75f, 5.6f, 0.14f, 0.14f, 0.5f, dk);        /* the gun under the nose */
        for (int sd = -1; sd <= 1; sd += 2) {
            mesh_box(m, sd * 1.75f, 0.05f, 0.6f, 0.85f, 0.07f, 0.55f, green);   /* stub wing */
            mesh_box(m, sd * 2.1f, -0.25f, 0.6f, 0.22f, 0.22f, 0.8f, dk);       /* rocket pod */
            mesh_box(m, sd * 1.4f, -0.25f, 0.6f, 0.2f, 0.2f, 0.75f, dk);
            mesh_box(m, sd * 0.75f, -1.05f, 1.8f, 0.06f, 0.35f, 0.06f, dk);     /* wheels */
            mesh_box(m, sd * 2.55f, -0.05f, 0.4f, 0.03f, 0.3f, 0.3f, mark);     /* the Kessar Pact mark */
            mesh_box(m, sd * 2.56f, -0.05f, 0.4f, 0.03f, 0.08f, 0.3f, red);
        }
        mesh_init(&m_hind_rotor, NULL, 0);
        for (int k = 0; k < 5; k++) {   /* five blades */
            float a = k * 1.2566f, c = cosf(a), sn = sinf(a);
            float b[4][3] = {{c * 0.4f - sn * 0.25f, 0, -sn * 0.4f - c * 0.25f}, {c * 8.6f - sn * 0.25f, 0, -sn * 8.6f - c * 0.25f},
                             {c * 8.6f + sn * 0.25f, 0, -sn * 8.6f + c * 0.25f}, {c * 0.4f + sn * 0.25f, 0, -sn * 0.4f + c * 0.25f}};
            float off[3] = {0, 0.05f, 0};
            mesh_slab(&m_hind_rotor, b, off, dk);
        }
        mesh_box(&m_hind_rotor, 0, 0, 0, 0.35f, 0.12f, 0.35f, green);
        mesh_init(&m_hind_tail, NULL, 0);
        mesh_box(&m_hind_tail, 0, 0, 0, 0.03f, 1.3f, 0.12f, dk);
        mesh_box(&m_hind_tail, 0, 0, 0, 0.03f, 0.12f, 1.3f, dk);
    }

    m = &m_aim9;
    mesh_init(m, NULL, 0);
    mesh_box(m, 0, 0, 0, 0.065f, 0.065f, 1.45f, RGB(225, 225, 220));
    mesh_box(m, 0, 0, 1.5f, 0.05f, 0.05f, 0.08f, RGB(60, 60, 60));
    for (int k = 0; k < 2; k++) {
        mesh_box(m, k ? 0.22f : 0, k ? 0 : 0.22f, -1.2f, k ? 0.2f : 0.015f, k ? 0.015f : 0.2f, 0.18f, RGB(200, 200, 195));
        mesh_box(m, k ? 0.14f : 0, k ? 0 : 0.14f, 0.9f, k ? 0.12f : 0.012f, k ? 0.012f : 0.12f, 0.1f, RGB(200, 200, 195));
    }
}

/* ------------------------------------------------------------------ in the air */

void migs_reset(void)
{
    memset(mig, 0, sizeof mig);
    memset(aim9, 0, sizeof aim9);
    seek = 0; seek_mig = -1;
    msg_new = 0;
    said_spot = 0;
    said_home = 0;
    raid_t = -1;
    raid_told = 0;
    raids = 0;
}

void migs_kills_reset(void) { kills = 0; }
int migs_kills(void) { return kills; }

int migs_spawn(int n, double x, double z, float hdg)
{
    int made = 0;
    said_home = 0;
    double ground = scene_ground(x, z);
    double alt = fmax(G.ac.y + 700, ground + 1500);
    for (int i = 0; i < MAX_MIGS && made < n; i++) {
        if (mig[i].state != MG_OFF) continue;
        Mig *m = &mig[i];
        memset(m, 0, sizeof *m);
        m->state = MG_INBOUND;
        /* the second one 700 m off to the side and a little behind */
        float side = made * 700.0f, back = made * 250.0f;
        m->x = x + cosf(hdg) * side - sinf(hdg) * back;
        m->z = z - sinf(hdg) * side - cosf(hdg) * back;
        m->y = alt + made * 120;
        m->hdg = hdg;
        m->home_hdg = hdg + 3.14159f;
        m->v[0] = sinf(hdg) * MIG_SPEED; m->v[1] = 0; m->v[2] = cosf(hdg) * MIG_SPEED;
        m->hp = MIG_HP;
        m->missiles = (int)game_enemy(1, MIG_MISSILES, MIG_MISSILES + 1);   /* the enemy setting */
        m->rounds = MIG_ROUNDS;
        m->flares = MIG_FLARES;
        m->mis_cool = 6 + made * 5;    /* the pair don't both fire at once */
        m->jink = made & 1 ? 1 : -1;   /* the second one swings out to its own side, the first to the other */
        /* their ground radar sends them where you are now */
        m->lx = G.ac.x; m->ly = G.ac.y; m->lz = G.ac.z;
        m->gci_t = 20;
        made++;
    }
    return made;
}

int migs_spawn_helos(int n, double x, double z, double hx, double hz)
{
    int made = 0;
    float hdg = atan2f((float)(hx - x), (float)(hz - z));
    for (int i = 0; i < MAX_MIGS && made < n; i++) {
        if (mig[i].state != MG_OFF) continue;
        Mig *m = &mig[i];
        memset(m, 0, sizeof *m);
        m->helo = 1;
        m->state = MG_INBOUND;
        /* the second one 150 m off to the side and a little behind */
        m->x = x + cosf(hdg) * made * 150 - sinf(hdg) * made * 80;
        m->z = z - sinf(hdg) * made * 150 - cosf(hdg) * made * 80;
        m->y = scene_ground(m->x, m->z) + 45;
        m->hdg = hdg;
        m->home_hdg = hdg + 3.14159f;
        m->v[0] = sinf(hdg) * HELO_SPEED; m->v[2] = cosf(hdg) * HELO_SPEED;
        m->hp = HELO_HP;
        m->rounds = HELO_ROUNDS;
        m->flares = 8;
        m->hx = hx + made * 300; m->hz = hz - made * 200;
        m->jink = made & 1 ? -1 : 1;
        m->rotor = made * 0.7f;
        made++;
    }
    return made;
}

int migs_helos_alive(void)
{
    int n = 0;
    for (int i = 0; i < MAX_MIGS; i++) n += live(&mig[i]) && mig[i].helo && mig[i].state != MG_LEAVE;
    return n;
}
int migs_is_helo(int i) { return i >= 0 && i < MAX_MIGS && mig[i].helo; }
int migs_state(int i) { return i >= 0 && i < MAX_MIGS ? mig[i].state : 0; }
int migs_sees(int i) { return i >= 0 && i < MAX_MIGS && live(&mig[i]) && (mig[i].helo ? mig[i].see > 0 : mig[i].sees); }
int migs_test_rounds(int i) { return i >= 0 && i < MAX_MIGS ? mig[i].rounds : 0; }

int migs_practice(void)
{
    const Aircraft *a = &G.ac;
    float h = atan2f(a->rot[6], a->rot[8]) + srand1() * 0.5f;
    double x = a->x + sinf(h) * 14000, z = a->z + cosf(h) * 14000;
    int n = migs_spawn(2, x, z, h + 3.14159f);
    if (n) say(heli_target() ? "Two MiGs, dead ahead, 14 km and hunting you! Get low, behind a hill. Your gunner can hit one that comes round low."
                             : "Two MiGs, dead ahead, 14 km and coming at you! Triangle to the AIM-9s.");
    return n;
}

/* the carrier's Super Hornet: once you are out past 12 km from the ship, MiGs come out to meet you
   every few minutes (sooner and more of them on Hard). Close to the ship it stays quiet for deck practice */
#define RAID_KM 12000.0
static void carrier_raids(float dt)
{
    const Aircraft *a = &G.ac;
    if (G.practice != PR_CARRIER || a->type != PLANE_F18 || !carrier_active() || !jet_flying() || G.mode != M_FLY) return;
    double cx, cz;
    float ch;
    carrier_pos(&cx, &cz, &ch);
    double dx = a->x - cx, dz = a->z - cz, d = sqrt(dx * dx + dz * dz);
    if (!raid_told && a->agl > 150) {
        raid_told = 1;
        say("Rhino, Magic. Kessar Pact MiGs are about. Past 12 km from the ship, expect company. Close in, it's quiet.");
    }
    if (d < RAID_KM || a->agl < 150 || migs_active()) return;
    if (raid_t < 0) raid_t = (raids ? game_enemy(240, 150, 90) : game_enemy(90, 60, 40)) + frand() * 60;
    raid_t -= dt;
    if (raid_t > 0) return;
    raid_t = -1;
    /* they come from further out, away from the ship */
    float h = atan2f((float)dx, (float)dz) + srand1() * 0.9f;
    double x = a->x + sinf(h) * 24000, z = a->z + cosf(h) * 24000;
    int want = (int)game_enemy(1, 2, 2);
    int n = migs_spawn(want, x, z, h + 3.14159f);
    if (!n) return;
    raids++;
    static const char *DIR[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    float hd = h;
    while (hd < 0) hd += 6.2831853f;
    char line[100];
    snprintf(line, sizeof line, n == 2 ? "Rhino, Magic. Two bandits, MiGs, %s of you, 24 km, hot! Select AIM-9."
                                       : "Rhino, Magic. A bandit, a MiG, %s of you, 24 km, hot! Select AIM-9.", DIR[(int)(hd / 0.785398f + 0.5f) % 8]);
    say(line);
}

int migs_alive(void)
{
    int n = 0;
    for (int i = 0; i < MAX_MIGS; i++) if (live(&mig[i]) && mig[i].state != MG_LEAVE) n++;
    return n;
}

int migs_active(void)
{
    int n = 0;
    for (int i = 0; i < MAX_MIGS; i++) if (mig[i].state != MG_OFF) n++;
    for (int i = 0; i < MAX_AIM9; i++) if (aim9[i].on) n++;
    return n;
}

int migs_aim9_flying(void)
{
    int n = 0;
    for (int i = 0; i < MAX_AIM9; i++) if (aim9[i].on) n++;
    return n;
}

void migs_test_place(int i, double x, double y, double z, float hdg, int state)
{
    if (i < 0 || i >= MAX_MIGS) return;
    Mig *m = &mig[i];
    if (m->state == MG_OFF) { memset(m, 0, sizeof *m); m->hp = MIG_HP; m->missiles = MIG_MISSILES; m->rounds = MIG_ROUNDS; m->flares = MIG_FLARES; m->home_hdg = hdg + 3.14159f; }
    m->state = state;
    m->state_t = 0;
    m->x = x; m->y = y; m->z = z;
    m->hdg = hdg; m->pitch = 0; m->bank = 0;
    m->v[0] = sinf(hdg) * MIG_SPEED; m->v[1] = 0; m->v[2] = cosf(hdg) * MIG_SPEED;
}

void migs_test_flares(int i, int n) { if (i >= 0 && i < MAX_MIGS) mig[i].flares = n; }

int migs_info(int i, double *p, float *v)
{
    if (i < 0 || i >= MAX_MIGS) return 0;
    const Mig *m = &mig[i];
    if (p) { p[0] = m->x; p[1] = m->y; p[2] = m->z; }
    if (v) memcpy(v, m->v, sizeof m->v);
    return m->state;
}

/* turn the velocity toward a direction, no faster than the MiG can, and speed it up or slow it to spd */
static void steer(Mig *m, const float *want, float spd, float turn, float dt)
{
    float sp = len3(m->v);
    if (sp < 1) sp = 1;
    float d[3] = {m->v[0] / sp, m->v[1] / sp, m->v[2] / sp};
    float wl = len3(want);
    if (wl > 1e-3f) {
        float w[3] = {want[0] / wl, want[1] / wl, want[2] / wl};
        float dot = d[0] * w[0] + d[1] * w[1] + d[2] * w[2];
        float ang = acosf(fmaxf(-1, fminf(1, dot)));
        float most = turn * dt;
        float f = ang > most ? most / ang : 1;
        for (int k = 0; k < 3; k++) d[k] += (w[k] - d[k]) * f;
        float dl = len3(d);
        if (dl < 1e-4f) { d[0] = w[0]; d[1] = w[1]; d[2] = w[2]; dl = 1; }   /* straight behind: just turn */
        for (int k = 0; k < 3; k++) d[k] /= dl;
    }
    float acc = 18 * dt;
    sp += spd > sp ? fminf(acc, spd - sp) : -fminf(acc, sp - spd);
    for (int k = 0; k < 3; k++) m->v[k] = d[k] * sp;
}

static void fire_gun(Mig *m, const float *aim)
{
    float al = len3(aim);
    if (al < 1) return;
    double fx = m->v[0] / (len3(m->v) + 1e-3f), fy = m->v[1] / (len3(m->v) + 1e-3f), fz = m->v[2] / (len3(m->v) + 1e-3f);
    float v[3];
    float spread = game_enemy(0.013f, 0.007f, 0.005f);   /* the enemy setting: how well it aims */
    for (int k = 0; k < 3; k++) v[k] = m->v[k] + (aim[k] / al + srand1() * spread) * 820.0f;
    weapons_air_shot(m->x + fx * 8, m->y + fy * 8, m->z + fz * 8, v);
    m->rounds--;
}

static void mig_down(Mig *m, const char *by)
{
    m->state = MG_DOWN;
    m->state_t = 0;
    replay_event(RE_KILL, RK_MIG, m->x, m->y, m->z);
    weapons_fx(FX_FLASH, m->x, m->y, m->z, 10);
    play_at(SND_EXPLODE, m->x, m->y, m->z, 1.0f, 12000);
    kills++;
    char line[80];
    if (m->helo) {
        toast(RGB(140, 240, 160), "Enemy helicopter shot down by your %s!", by);
        snprintf(line, sizeof line, "Enemy helicopter down! Good kill, %s.", migs_callsign());
        say(line);
        return;
    }
    toast(RGB(140, 240, 160), "MiG shot down by your %s!", by);
    snprintf(line, sizeof line, kills > 1 ? "Splash another MiG! Good shooting, %s." : "Splash one MiG! Good kill, %s.", migs_callsign());
    say(line);
}

/* a friendly fighter (Lion flight) shot it down: not one of your kills */
int migs_friend_kill(int i, const char *by)
{
    if (i < 0 || i >= MAX_MIGS || !live(&mig[i])) return 0;
    Mig *m = &mig[i];
    m->state = MG_DOWN;
    m->state_t = 0;
    replay_event(RE_KILL, RK_MIG, m->x, m->y, m->z);
    weapons_fx(FX_FLASH, m->x, m->y, m->z, 10);
    play_at(SND_EXPLODE, m->x, m->y, m->z, 1.0f, 12000);
    toast(RGB(140, 240, 160), "%s shot down by %s", m->helo ? "Enemy helicopter" : "MiG", by);
    return 1;
}

static void mig_hit(Mig *m, float d, const char *by)
{
    if (!live(m) || d <= 0) return;
    m->hp -= d;
    m->hit_t = 0.3f;
    for (int k = 0; k < 3; k++) weapons_fx(FX_SPARK, m->x + srand1() * 3, m->y + srand1(), m->z + srand1() * 3, 1.0f);
    if (m->hp <= 0) mig_down(m, by);
    else if (m->state != MG_LEAVE && m->hp < 45) {   /* badly hurt: it gives up and runs for home */
        m->state = MG_LEAVE;
        m->state_t = 0;
        say(m->helo ? "That helicopter is smoking and turning back." : "That MiG is trailing smoke and running for home.");
    }
}

int migs_gun_hit(const double *p0, const double *p1, int n)
{
    double dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
    double dd = dx * dx + dy * dy + dz * dz;
    for (int i = 0; i < MAX_MIGS; i++) {
        Mig *m = &mig[i];
        if (!live(m)) continue;
        double fx = m->x - p0[0], fy = m->y - p0[1], fz = m->z - p0[2];
        double u = dd > 0 ? (fx * dx + fy * dy + fz * dz) / dd : 0;
        if (u < 0) u = 0;
        if (u > 1) u = 1;
        double ex = p0[0] + dx * u - m->x, ey = p0[1] + dy * u - m->y, ez = p0[2] + dz * u - m->z;
        if (ex * ex + ey * ey + ez * ez > MIG_HIT_R * MIG_HIT_R) continue;
        mig_hit(m, n * 11.0f, "gun");
        play_at(SND_GUN_HIT, m->x, m->y, m->z, 0.8f, 4000);
        return 1;
    }
    return 0;
}

/* flares against an AIM-9 coming at it: a pair every half second or so, each may pull the missile away */
static void defend(int i, float dt)
{
    Mig *m = &mig[i];
    m->flare_t -= dt;
    for (int k = 0; k < MAX_AIM9; k++) {
        Aim9 *s = &aim9[k];
        if (!s->on || s->target != i || s->decoyed) continue;
        double dx = s->x - m->x, dy = s->y - m->y, dz = s->z - m->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 1500 || m->flare_t > 0 || m->flares <= 0) continue;   /* it sees the missile late */
        m->flare_t = 0.6f;
        m->flares -= 2;
        for (int s2 = -1; s2 <= 1; s2 += 2)
            weapons_fx(FX_FLARE, m->x + s2 * 2 - m->v[0] * 0.03f, m->y - 1, m->z - m->v[2] * 0.03f, 1.2f);
        if (frand() < 0.05f) { s->decoyed = 1;   /* the AIM-9X is hard to fool */
            s->dx = m->x - m->v[0] * 0.05f; s->dy = m->y - 6; s->dz = m->z - m->v[2] * 0.05f; }
        /* and it breaks hard across the missile's path */
        if ((m->state == MG_ATTACK || m->state == MG_EXTEND || m->state == MG_INBOUND) && m->state != MG_DEFEND) { m->state = MG_DEFEND; m->state_t = 0; }
    }
}

static void update_helo(int i, float dt);

static void update_mig(int i, float dt)
{
    Mig *m = &mig[i];
    const Aircraft *a = &G.ac;
    m->life += dt;
    m->state_t += dt;
    m->gun_cool -= dt;
    m->mis_cool -= dt;
    m->hit_t -= dt;
    double gy = scene_ground(m->x, m->z);
    if (m->state == MG_DOWN) {
        /* out of control, burning, rolling into the ground */
        m->v[1] -= 9.8f * dt;
        m->bank += 2.2f * dt;
        if (frand() < dt * 40 && view_dist(m->x, m->y, m->z) < 10000) weapons_fx(FX_SMOKE, m->x, m->y, m->z, 2.5f);
        if (frand() < dt * 20) weapons_fx(FX_FIRE, m->x, m->y, m->z, 1.5f);
        m->x += m->v[0] * dt; m->y += m->v[1] * dt; m->z += m->v[2] * dt;
        float sp = len3(m->v);
        m->hdg = atan2f(m->v[0], m->v[2]);
        m->pitch = asinf(fmaxf(-1, fminf(1, m->v[1] / (sp + 1e-3f))));
        if (m->y <= gy) {
            weapons_fx(FX_BLAST, m->x, gy, m->z, 16);
            m->state = MG_OFF;
        }
        return;
    }
    if (m->helo) { update_helo(i, dt); return; }
    int fly = jet_flying();
    /* you landed, crashed or got out: they go home */
    if (!fly && m->state != MG_LEAVE) { m->state = MG_LEAVE; m->state_t = 0; }
    /* against the Apache they have to find you first. Their ground radar steers them to you while
       you are up high; low among the hills only their own eyes can pick you out, and not from far */
    int heli = heli_target();
    if (heli) {
        m->spot_t -= dt;
        m->gci_t -= dt;
        if (m->spot_t <= 0) {
            m->spot_t = 0.5f;
            double ex = a->x - m->x, ey = a->y - m->y, ez = a->z - m->z;
            float d = (float)sqrt(ex * ex + ey * ey + ez * ez);
            float range = a->agl > 150 ? 9000 : a->agl > 40 ? game_enemy(4000, 5000, 6000) : game_enemy(2200, 3000, 3800);
            if (a->agl < 15 && ac_speed(a) < 15) range *= 0.6f;   /* hovering low, behind cover */
            if (m->sees) range *= 2;   /* once they have you, they keep watching you further out (a hill still hides you) */
            int saw = fly && d < range && m->state != MG_LEAVE && clear_line(m->x, m->y, m->z, a->x, a->y + 1, a->z);
            if (saw && !said_spot) { said_spot = 1; say("The MiGs have spotted you! Get lower and put a hill between you and them."); }
            m->sees = saw;
        }
        if (m->sees || (m->gci_t <= 0 && a->agl > 60)) { m->lx = a->x; m->ly = a->y; m->lz = a->z; }
        if (m->sees && m->hunt_t > 25) m->hunt_t = 25;   /* lose you again and they search close in, not from the start */
        if (m->gci_t <= 0) m->gci_t = 20;
    } else m->sees = 1;
    /* where they go for: you, or where they last knew you were */
    double px = m->sees ? a->x : m->lx, py = m->sees ? a->y : m->ly, pz = m->sees ? a->z : m->lz;
    float tv[3] = {0, 0, 0};
    if (m->sees) memcpy(tv, a->vel, sizeof tv);
    double rx = px - m->x, ry = py - m->y, rz = pz - m->z;
    float dist = (float)sqrt(rx * rx + ry * ry + rz * rz);
    float sp = len3(m->v);
    float fwd[3] = {m->v[0] / (sp + 1e-3f), m->v[1] / (sp + 1e-3f), m->v[2] / (sp + 1e-3f)};
    float to[3] = {(float)rx / (dist + 1e-3f), (float)ry / (dist + 1e-3f), (float)rz / (dist + 1e-3f)};
    float off = acosf(fmaxf(-1, fminf(1, fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2])));
    float want[3] = {fwd[0], fwd[1], fwd[2]};
    float spd = MIG_SPEED, turn = MIG_TURN * game_enemy(0.85f, 1, 1.1f);
    if (m->state != MG_INBOUND && m->state != MG_LEAVE) m->fight_t += dt;
    /* you sit on its tail, nose on it: it breaks hard to one side and may throw out flares first */
    if (!heli && (m->state == MG_ATTACK || m->state == MG_EXTEND) && fly && dist < 2500 && dist > 150) {
        float nose = (float)((-rx * a->rot[6] - ry * a->rot[7] - rz * a->rot[8]) / (dist + 1e-3f));
        float tail = -(fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2]);   /* 1: you are straight behind it */
        if (nose > 0.95f && tail > 0.3f && frand() < dt * game_enemy(0.3f, 0.9f, 1.6f)) {
            m->state = MG_DEFEND;
            m->state_t = 0;
            m->jink = -m->jink;   /* the other way from last time */
            if (seek == 2 && seek_mig == i && m->flares > 0 && G.set.enemy > 0) {
                m->flares -= 2;
                for (int s2 = -1; s2 <= 1; s2 += 2) weapons_fx(FX_FLARE, m->x + s2 * 2, m->y - 1, m->z, 1.2f);
            }
        }
    }
    if ((m->state == MG_ATTACK || m->state == MG_EXTEND || m->state == MG_DEFEND) &&
        (m->fight_t > MIG_FIGHT_SECS || (m->missiles == 0 && m->rounds <= 0))) {
        m->state = MG_LEAVE;
        m->state_t = 0;
        if (!said_home) { said_home = 1; say("The MiGs are low on fuel and heading home."); }   /* once for the pair */
    }
    switch (m->state) {
    case MG_INBOUND: {
        /* straight at you, a little above (at a helicopter, high enough to look down into the valleys) */
        double ty = heli ? scene_ground(px, pz) + 900 : fmax(a->y + 400, scene_ground(a->x, a->z) + 500);
        want[0] = (float)rx; want[1] = (float)(ty - m->y) * 0.6f; want[2] = (float)rz;
        /* the pair split, each swinging out to one side, to come at you from two directions */
        if (dist > 9000) {
            float hr = sqrtf((float)(rx * rx + rz * rz)) + 1, out = game_enemy(0, 3500, 4500) * m->jink;
            want[0] += (float)(rz / hr) * out;
            want[2] -= (float)(rx / hr) * out;
        }
        spd = 250;
        if (dist < 7500) { m->state = MG_ATTACK; m->state_t = 0; }
        break;
    }
    case MG_ATTACK: {
        if (heli && !m->sees) {
            /* lost you: circle where they last saw you, looking down; the longer they search, the tighter
               and lower they come (2.5 km round at 750 m, down to 1 km round at 400 m after about 45 s) */
            m->hunt_t += dt;
            float rad = fmaxf(1000, 2500 - m->hunt_t * 33), up = fmaxf(400, 750 - m->hunt_t * 8);
            double ox = m->lx - m->x, oz = m->lz - m->z;
            float od = (float)sqrt(ox * ox + oz * oz) + 1, side = m->jink < 0 ? -1.0f : 1.0f, pull = (od - rad) / 1500;
            want[0] = (float)(-oz / od) * side + (float)(ox / od) * pull;
            want[2] = (float)(ox / od) * side + (float)(oz / od) * pull;
            double ty = scene_ground(m->lx, m->lz) + up;
            want[1] = fmaxf(-0.3f, fminf(0.3f, (float)(ty - m->y) / 1000.0f));
            spd = 210;
            m->burst = 0;
            break;
        }
        /* lead pursuit: point where you will be */
        float tgo = dist / (dist < 2500 ? 820.0f + sp : 600.0f + sp);
        float lead[3] = {(float)rx + tv[0] * tgo, (float)ry + tv[1] * tgo + 4.9f * tgo * tgo, (float)rz + tv[2] * tgo};
        memcpy(want, lead, sizeof want);
        spd = dist > 3000 ? 245 : fmaxf(185, ac_speed(a) + 50);
        float ll = len3(lead);
        float aim_off = ll > 1 ? acosf(fmaxf(-1, fminf(1, (fwd[0] * lead[0] + fwd[1] * lead[1] + fwd[2] * lead[2]) / ll))) : 3;
        int see = clear_line(m->x, m->y, m->z, a->x, a->y, a->z);
        /* a heat-seeker from a few km, nose roughly on you (a helicopter's cooled exhaust lets it get closer first) */
        if (m->missiles > 0 && m->mis_cool <= 0 && dist > 1200 && dist < (heli ? 3500 : 4500) && off < 0.5f && see) {
            float mv[3];
            for (int k = 0; k < 3; k++) mv[k] = m->v[k] + fwd[k] * 30;
            weapons_air_missile(m->x + fwd[0] * 6, m->y - 1, m->z + fwd[2] * 6, mv);
            m->missiles--;
            m->mis_cool = 16 + frand() * 8;
        }
        /* the cannon from close behind, in short bursts */
        if (m->burst > 0) {
            m->shot_t -= dt;
            while (m->shot_t <= 0 && m->burst > 0 && m->rounds > 0) { fire_gun(m, lead); m->burst--; m->shot_t += 1.0f / 14; }
            if (m->burst <= 0 || m->rounds <= 0) { m->burst = 0; m->gun_cool = 2.5f; }
        } else if (m->rounds > 0 && m->gun_cool <= 0 && dist < 1000 && aim_off < 0.06f && see) {
            m->burst = 14;
            m->shot_t = 0;
            play_at(SND_GUN, m->x, m->y, m->z, 0.39f, 5000);
        }
        /* about to fly into you, or past you: run out and come back */
        float behind = fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2];
        /* diving on a helicopter near the ground it pulls off sooner */
        if (dist < (heli ? 650 : 380) || (dist < 1400 && behind < 0) || (m->state_t > 40 && dist < 2000)) { m->state = MG_EXTEND; m->state_t = 0; m->burst = 0; }
        break;
    }
    case MG_EXTEND: {
        /* straight on and climbing a little, then turn back in */
        want[1] = 0.12f;
        spd = 270;
        if (m->state_t > 7 + (i & 1) * 2) { m->state = MG_ATTACK; m->state_t = 0; }
        break;
    }
    case MG_DEFEND: {
        /* a hard break across the missile, down toward the ground clutter */
        float rgt[3] = {cosf(m->hdg), 0, -sinf(m->hdg)};
        float sgn = m->jink < 0 ? -1.0f : 1.0f;
        for (int k = 0; k < 3; k++) want[k] = fwd[k] * 0.3f + rgt[k] * sgn;
        want[1] = -0.25f;
        turn = MIG_TURN * 1.3f;
        if (m->state_t > 4) { m->state = MG_ATTACK; m->state_t = 0; }
        break;
    }
    case MG_LEAVE: {
        want[0] = sinf(m->home_hdg); want[1] = 0.1f; want[2] = cosf(m->home_hdg);
        spd = 260;
        if ((m->state_t > 25 && dist > 12000) || m->state_t > 120 || dist > 30000) { m->state = MG_OFF; return; }
        break;
    }
    }
    if (m->hp < 60 && frand() < dt * 12 && view_dist(m->x, m->y, m->z) < 9000) weapons_fx(FX_SMOKE, m->x, m->y, m->z, 1.6f);
    /* keep clear of the ground (look 4 s ahead) */
    double ahead = scene_ground(m->x + m->v[0] * 4, m->z + m->v[2] * 4);
    double floor_y = fmax(gy, ahead) + (m->state == MG_ATTACK ? 110 : 200);
    float wl = len3(want);
    if (wl > 1e-3f) for (int k = 0; k < 3; k++) want[k] /= wl;
    if (m->y + m->v[1] * 3 < floor_y) want[1] = fmaxf(want[1], 0.35f + (float)(floor_y - m->y) * 0.004f);
    if (m->y > gy + 9000 && want[1] > 0) want[1] = 0;
    defend(i, dt);
    float oh = m->hdg;
    steer(m, want, spd, turn, dt);
    m->x += m->v[0] * dt; m->y += m->v[1] * dt; m->z += m->v[2] * dt;
    if (m->y < gy + 20) { m->y = gy + 20; if (m->v[1] < 0) m->v[1] = 0; }
    sp = len3(m->v);
    m->hdg = atan2f(m->v[0], m->v[2]);
    m->pitch = asinf(fmaxf(-1, fminf(1, m->v[1] / (sp + 1e-3f))));
    float rate = dt > 0 ? wrap_pi(m->hdg - oh) / dt : 0;
    float bank = atanf(rate * sp / 9.8f);
    if (bank > 1.35f) bank = 1.35f;
    if (bank < -1.35f) bank = -1.35f;
    m->bank += (bank - m->bank) * fminf(1, dt * 3);
}

/* an enemy attack helicopter: low over the battle, circling where it hunts, and when you come in
   low and close it turns its nose and chin gun on you */
static void update_helo(int i, float dt)
{
    Mig *m = &mig[i];
    const Aircraft *a = &G.ac;
    m->rotor += dt * 26;
    double gy = scene_ground(m->x, m->z);
    int fly = jet_flying();
    if (!fly && m->state != MG_LEAVE && m->state != MG_ATTACK && m->state != MG_INBOUND) { m->state = MG_ATTACK; m->state_t = 0; }
    double rx = a->x - m->x, ry = a->y - m->y, rz = a->z - m->z;
    float dist = (float)sqrt(rx * rx + ry * ry + rz * rz), hd = sqrtf((float)(rx * rx + rz * rz)) + 1e-3f;
    float sp = len3(m->v) + 1e-3f;
    float fwd[3] = {m->v[0] / sp, 0, m->v[2] / sp};
    float want[3] = {fwd[0], 0, fwd[2]};
    float spd = HELO_SPEED;
    float agl = 38 + 10 * m->jink;
    if (m->state == MG_ATTACK || m->state == MG_DEFEND) m->fight_t += dt;
    if (m->state != MG_LEAVE && (m->fight_t > HELO_FIGHT_SECS || m->rounds <= 0)) {
        m->state = MG_LEAVE;
        m->state_t = 0;
        say("The enemy helicopters are turning back.");
    }
    /* it sees you: close, low enough to matter and nothing in between (looked at twice a second) */
    m->jink_t -= dt;
    if (m->jink_t <= 0) {
        m->jink_t = 0.5f;
        m->see = fly && dist < game_enemy(2400, 3200, 3800) && a->agl < 1100 && clear_line(m->x, m->y + 2, m->z, a->x, a->y, a->z) ? 1 : -1;
    }
    int threat = m->see > 0 && m->state != MG_LEAVE;
    double ox = m->hx - m->x, oz = m->hz - m->z, od = sqrt(ox * ox + oz * oz) + 1e-3;
    switch (m->state) {
    case MG_INBOUND:
        want[0] = (float)(ox / od); want[2] = (float)(oz / od);
        if (od < 1300 || threat) { m->state = MG_ATTACK; m->state_t = 0; }
        break;
    case MG_ATTACK: {
        if (threat) {
            /* nose round toward you; the chin gun swings up to 35 degrees each way */
            want[0] = (float)(rx / hd); want[2] = (float)(rz / hd);
            spd = 40;
            float off = acosf(fmaxf(-1, fminf(1, fwd[0] * want[0] + fwd[2] * want[2])));
            float tgo = dist / 900.0f;
            float lead[3] = {(float)rx + a->vel[0] * tgo, (float)ry + a->vel[1] * tgo + 4.9f * tgo * tgo, (float)rz + a->vel[2] * tgo};
            if (m->burst > 0) {
                m->shot_t -= dt;
                while (m->shot_t <= 0 && m->burst > 0 && m->rounds > 0) {
                    float al = len3(lead), v[3];
                    float spread = game_enemy(0.022f, 0.013f, 0.009f);
                    for (int k = 0; k < 3; k++) v[k] = m->v[k] + (lead[k] / al + srand1() * spread) * 900.0f;
                    weapons_air_shot(m->x + fwd[0] * 5, m->y - 0.8, m->z + fwd[2] * 5, v);
                    m->rounds--; m->burst--;
                    m->shot_t += 1.0f / 12;
                }
                if (m->burst <= 0 || m->rounds <= 0) { m->burst = 0; m->gun_cool = game_enemy(4.0f, 2.5f, 1.8f); }
            } else if (m->gun_cool <= 0 && dist < 1700 && off < 0.6f && m->rounds > 0) {
                m->burst = 16;
                m->shot_t = 0;
                play_at(SND_GUN, m->x, m->y, m->z, 0.35f, 4500);
            }
        } else {
            /* circle the hunting ground, about 900 m round */
            float side = (float)m->jink;
            want[0] = (float)(-oz / od) * side + (float)(ox / od) * (float)((od - 900) / 600);
            want[2] = (float)(ox / od) * side + (float)(oz / od) * (float)((od - 900) / 600);
            spd = 48;
            m->burst = 0;
        }
        break;
    }
    case MG_DEFEND: {
        /* an AIM-9 is coming: drop to the treetops and turn hard across it */
        float rgt[3] = {cosf(m->hdg), 0, -sinf(m->hdg)};
        for (int k = 0; k < 3; k += 2) want[k] = fwd[k] * 0.3f + rgt[k] * (float)m->jink;
        agl = 14;
        spd = HELO_SPEED + 8;
        if (m->state_t > 4) { m->state = MG_ATTACK; m->state_t = 0; }
        break;
    }
    case MG_LEAVE:
        want[0] = sinf(m->home_hdg); want[2] = cosf(m->home_hdg);
        spd = HELO_SPEED;
        if ((m->state_t > 30 && dist > 9000) || m->state_t > 160) { m->state = MG_OFF; return; }
        break;
    }
    if (m->hp < 55 && frand() < dt * 10 && view_dist(m->x, m->y, m->z) < 7000) weapons_fx(FX_SMOKE, m->x, m->y + 1.5, m->z, 1.4f);
    defend(i, dt);
    /* straight behind: pick a side to turn to, or it never starts the turn */
    if (fwd[0] * want[0] + fwd[2] * want[2] < -0.9f) {
        float side = m->jink ? (float)m->jink : 1;
        want[0] = fwd[2] * side; want[2] = -fwd[0] * side;
    }
    /* turn flat, then hold its height over the ground (looking 3 s ahead) */
    float oh = m->hdg;
    float vy = m->v[1];
    m->v[1] = 0;
    steer(m, want, spd, HELO_TURN * game_enemy(0.85f, 1, 1.1f), dt);
    double ahead = scene_ground(m->x + m->v[0] * 3, m->z + m->v[2] * 3);
    double ty = fmax(gy, ahead) + agl;
    float wantvy = fmaxf(-7, fminf(10, (float)(ty - m->y) * 0.9f));
    vy += (wantvy - vy) * fminf(1, dt * 2.5f);
    m->v[1] = vy;
    m->x += m->v[0] * dt; m->y += m->v[1] * dt; m->z += m->v[2] * dt;
    if (m->y < gy + 6) { m->y = gy + 6; if (m->v[1] < 0) m->v[1] = 0; }
    sp = sqrtf(m->v[0] * m->v[0] + m->v[2] * m->v[2]);
    m->hdg = atan2f(m->v[0], m->v[2]);
    /* nose down to fly forward, more the faster it goes; nose up a little to aim at a jet above */
    float pitch = -0.16f * sp / HELO_SPEED;
    if (threat && m->state == MG_ATTACK) pitch += fminf(0.25f, fmaxf(0, (float)(ry / hd)) * 0.5f);
    m->pitch += (pitch - m->pitch) * fminf(1, dt * 2);
    float rate = dt > 0 ? wrap_pi(m->hdg - oh) / dt : 0;
    float bank = fmaxf(-0.6f, fminf(0.6f, atanf(rate * sp / 9.8f)));
    m->bank += (bank - m->bank) * fminf(1, dt * 3);
}

/* ------------------------------------------------------------------ your AIM-9s */

/* which MiG the seeker sees: the one nearest the middle of the circle */
static int seeker_target(void)
{
    const Aircraft *a = &G.ac;
    int best = -1;
    float best_ang = AIM9_CONE;
    for (int i = 0; i < MAX_MIGS; i++) {
        const Mig *m = &mig[i];
        if (!live(m)) continue;
        double dx = m->x - a->x, dy = m->y - a->y, dz = m->z - a->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        if (d < AIM9_MIN || d > AIM9_MAX) continue;
        float ang = acosf(fmaxf(-1, fminf(1, (float)((dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]) / d))));
        if (ang < best_ang && clear_line(a->x, a->y, a->z, m->x, m->y, m->z)) { best_ang = ang; best = i; }
    }
    return best;
}

int migs_seeker(void) { return seek; }

int migs_fire_aim9(double x, double y, double z)
{
    if (seek != 2 || seek_mig < 0) return 0;
    for (int i = 0; i < MAX_AIM9; i++) {
        if (aim9[i].on) continue;
        Aim9 *s = &aim9[i];
        memset(s, 0, sizeof *s);
        s->on = 1;
        s->target = seek_mig;
        s->x = x; s->y = y; s->z = z;
        const Aircraft *a = &G.ac;
        for (int k = 0; k < 3; k++) s->v[k] = a->vel[k] + a->rot[6 + k] * 25 - a->rot[3 + k] * 3;
        s->best = 1e9f;
        play_at(SND_MISSILE, x, y, z, 1.0f, 3000);
        return 1;
    }
    return 0;
}

static void aim9_burst(Aim9 *s, float dist)
{
    weapons_fx(FX_FLASH, s->x, s->y, s->z, 6);
    play_at(SND_EXPLODE, s->x, s->y, s->z, 0.7f, 8000);
    if (dist >= 0 && s->target >= 0) {
        float f = 1 - dist / 22;   /* a kill inside about 12 m, damage out to 22 m */
        if (f > 0) mig_hit(&mig[s->target], 60 + 90 * f, "AIM-9");
    }
    s->on = 0;
}

static void update_aim9(float dt)
{
    for (int i = 0; i < MAX_AIM9; i++) {
        Aim9 *s = &aim9[i];
        if (!s->on) continue;
        s->t += dt;
        Mig *m = s->target >= 0 ? &mig[s->target] : NULL;
        int alive = m && live(m);
        double tx, ty, tz;
        float tv[3] = {0, 0, 0};
        if (s->decoyed || !alive) { tx = s->dx; ty = s->dy; tz = s->dz; s->dy -= 9 * dt; }
        else { tx = m->x; ty = m->y; tz = m->z; memcpy(tv, m->v, sizeof tv); }
        double rx = tx - s->x, ry = ty - s->y, rz = tz - s->z;
        float dist = (float)sqrt(rx * rx + ry * ry + rz * rz);
        float sp = len3(s->v);
        /* the motor burns for about 3 s (to about Mach 2.5), then it coasts and slows */
        if (s->t < 3.0f) sp += 260 * dt; else sp -= 30 * dt;
        if (sp > 850) sp = 850;
        float dir[3] = {s->v[0] / (sp + 1e-3f), s->v[1] / (sp + 1e-3f), s->v[2] / (sp + 1e-3f)};
        float tgo = dist / (sp + 1);
        float want[3] = {(float)rx + tv[0] * tgo, (float)ry + tv[1] * tgo, (float)rz + tv[2] * tgo};
        float wl = len3(want);
        if (s->t > 0.25f && wl > 1) {
            float d0 = 0;
            for (int k = 0; k < 3; k++) { want[k] /= wl; d0 += dir[k] * want[k]; }
            float ang = acosf(fmaxf(-1, fminf(1, d0)));
            /* it can't see past about 60 degrees off its nose: then it flies on blind */
            float los = (float)((rx * dir[0] + ry * dir[1] + rz * dir[2]) / (dist + 1e-3f));
            if (!s->decoyed && alive && dist > 150 && los < 0.5f) { s->decoyed = 1; s->dx = s->x + dir[0] * 3000; s->dy = s->y + dir[1] * 3000; s->dz = s->z + dir[2] * 3000; }
            float turn = 340.0f / (sp + 1) * dt;   /* about 35 G */
            float f = ang > turn ? turn / ang : 1;
            for (int k = 0; k < 3; k++) dir[k] += (want[k] - dir[k]) * f;
            float dl = len3(dir);
            for (int k = 0; k < 3; k++) dir[k] /= dl;
        } else {
            s->v[1] -= 9.8f * dt;
        }
        for (int k = 0; k < 3; k++) s->v[k] = dir[k] * sp;
        s->x += s->v[0] * dt; s->y += s->v[1] * dt; s->z += s->v[2] * dt;
        if (s->t < 3.2f && frand() < dt * 40) weapons_fx(FX_TRAIL, s->x, s->y, s->z, 0.9f);
        if (alive && !s->decoyed) {
            /* the fuze: the closest it came to the MiG during this step, not just where it ended up
               (at these speeds it covers 10 m or more a frame) */
            double jx = m->x - s->x, jy = m->y - s->y, jz = m->z - s->z;
            double px = jx + (s->v[0] - m->v[0]) * dt, py = jy + (s->v[1] - m->v[1]) * dt, pz = jz + (s->v[2] - m->v[2]) * dt;
            double ex = jx - px, ey = jy - py, ez = jz - pz, ee = ex * ex + ey * ey + ez * ez;
            double u = ee > 0 ? (px * ex + py * ey + pz * ez) / ee : 1;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            double cx = px + ex * u, cy = py + ey * u, cz = pz + ez * u;
            float cd = (float)sqrt(cx * cx + cy * cy + cz * cz);
            float jd = (float)sqrt(jx * jx + jy * jy + jz * jz);
            if (cd < 9) { aim9_burst(s, cd); continue; }
            if (jd < 30 && jd > s->best + 0.5f) { aim9_burst(s, s->best); continue; }
            if (cd < s->best) s->best = cd;
        }
        if (s->y < scene_ground(s->x, s->z) + 1 || s->t > 20 || (s->decoyed && dist < 10)) aim9_burst(s, -1);
    }
}

void migs_update(float dt)
{
    if (dt <= 0) return;
    carrier_raids(dt);
    for (int i = 0; i < MAX_MIGS; i++) if (mig[i].state != MG_OFF) update_mig(i, dt);
    update_aim9(dt);
    /* the seeker looks while the AIM-9 is chosen, armed and in the air */
    int prev = seek;
    seek = 0; seek_mig = -1;
    if (weapons_armed() && weapons_selected() == WPN_AIM9 && weapons_count(WPN_AIM9) > 0 && jet_flying()) {
        seek_mig = seeker_target();
        seek = seek_mig >= 0 ? 2 : 1;
    }
    if (seek == 2 && prev != 2 && !said_tone) { said_tone = 1; toast(RGB(140, 240, 160), "AIM-9 tone: the seeker has the MiG. Press O to fire"); }
}

/* ------------------------------------------------------------------ drawing and sound */

static void draw_helo(const Xform *xf, int down, float rotor, int firing)
{
    if (down) mesh_draw_ex(&m_hind, xf, NULL, 0, 0.4f);
    else mesh_draw(&m_hind, xf);
    Xform part;
    xf_local(&part, xf, 0, 2.05f, 0.4f, 1, rotor);
    mesh_draw(&m_hind_rotor, &part);
    xf_local(&part, xf, 0.2f, 2.2f, -11.6f, 0, rotor * 3);
    mesh_draw(&m_hind_tail, &part);
    if (firing && ((int)(G.time_real * 24) & 1))
        model_glow(xf->x + xf->rot[6] * 6.3f - xf->rot[3] * 0.8f, xf->y + xf->rot[7] * 6.3f - xf->rot[4] * 0.8f, xf->z + xf->rot[8] * 6.3f - xf->rot[5] * 0.8f, 0.9f, 255, 210, 120);
}

void migs_draw(void)
{
    if (!built) build();
    const R3DCam *cam = r3d_camera();
    for (int i = 0; i < MAX_MIGS; i++) {
        const Mig *m = &mig[i];
        if (m->state == MG_OFF) continue;
        double dx = m->x - cam->x, dz = m->z - cam->z;
        if (dx * dx + dz * dz > 14000.0 * 14000.0) continue;
        Xform xf;
        xf.x = m->x; xf.y = m->y; xf.z = m->z;
        rot_from_hpb(xf.rot, m->hdg, m->pitch, m->bank);
        if (m->helo) { draw_helo(&xf, m->state == MG_DOWN, m->rotor, m->burst > 0); continue; }
        if (m->state == MG_DOWN) mesh_draw_ex(&m_mig, &xf, NULL, 0, 0.45f);
        else mesh_draw(&m_mig, &xf);
        /* the jet pipe glows; brighter with the afterburner in a hard turn */
        float hot = m->state == MG_DOWN ? 0.6f : (m->state == MG_DEFEND || m->state == MG_EXTEND ? 1.6f : 1.0f);
        double px = m->x - xf.rot[6] * 7.8f + xf.rot[3] * 0.15f, py = m->y - xf.rot[7] * 7.8f + xf.rot[4] * 0.15f, pz = m->z - xf.rot[8] * 7.8f + xf.rot[5] * 0.15f;
        model_glow(px, py, pz, 0.9f * hot, 255, 150, 70);
        if (m->burst > 0 && ((int)(G.time_real * 30) & 1)) model_glow(m->x + xf.rot[6] * 5 + xf.rot[0] * 0.9f, m->y + xf.rot[7] * 5, m->z + xf.rot[8] * 5, 1.0f, 255, 210, 120);
    }
    for (int i = 0; i < MAX_AIM9; i++) {
        const Aim9 *s = &aim9[i];
        if (!s->on || view_dist(s->x, s->y, s->z) > 6000) continue;
        Xform xf;
        float f[3] = {s->v[0], s->v[1], s->v[2]};
        float l = len3(f);
        if (l < 1) continue;
        rot_from_hpb(xf.rot, atan2f(f[0], f[2]), asinf(fmaxf(-1, fminf(1, f[1] / l))), 0);
        xf.x = s->x; xf.y = s->y; xf.z = s->z;
        mesh_draw(&m_aim9, &xf);
        if (s->t < 3.0f) model_glow(s->x - f[0] / l * 1.6f, s->y - f[1] / l * 1.6f, s->z - f[2] / l * 1.6f, 1.1f, 255, 220, 140);
    }
}

/* the replay: the MiGs and AIM-9s in the air now, and drawing one back */
int migs_replay_objs(RObj *out, int max)
{
    int n = 0;
    for (int i = 0; i < MAX_MIGS && n < max; i++) {
        const Mig *m = &mig[i];
        if (m->state == MG_OFF) continue;
        RObj *o = &out[n++];
        o->kind = RO_MIG; o->id = i | (m->state == MG_DOWN ? 0x100 : 0) | (m->helo ? 0x200 : 0);
        o->x = m->x; o->y = m->y; o->z = m->z; o->hdg = m->hdg; o->pitch = m->pitch; o->bank = m->bank;
    }
    for (int i = 0; i < MAX_AIM9 && n < max; i++) {
        const Aim9 *s = &aim9[i];
        if (!s->on) continue;
        float l = len3(s->v);
        RObj *o = &out[n++];
        o->kind = RO_AIM9; o->id = i;
        o->x = s->x; o->y = s->y; o->z = s->z;
        o->hdg = atan2f(s->v[0], s->v[2]); o->pitch = l > 1 ? asinf(fmaxf(-1, fminf(1, s->v[1] / l))) : 0; o->bank = 0;
    }
    return n;
}

void migs_replay_draw(const RObj *o, float time)
{
    if (!built) build();
    Xform xf;
    xf.x = o->x; xf.y = o->y; xf.z = o->z;
    rot_from_hpb(xf.rot, o->hdg, o->pitch, o->bank);
    if (o->kind == RO_AIM9) {
        mesh_draw(&m_aim9, &xf);
        model_glow(o->x - xf.rot[6] * 1.6f, o->y - xf.rot[7] * 1.6f, o->z - xf.rot[8] * 1.6f, 1.0f, 255, 220, 140);
        return;
    }
    int down = (o->id & 0x100) != 0;
    if (o->id & 0x200) { draw_helo(&xf, down, time * 26, 0); return; }
    if (down) mesh_draw_ex(&m_mig, &xf, NULL, 0, 0.45f);
    else mesh_draw(&m_mig, &xf);
    model_glow(o->x - xf.rot[6] * 7.8f, o->y - xf.rot[7] * 7.8f, o->z - xf.rot[8] * 7.8f, down ? 0.6f + 0.3f * sinf(time * 20) : 0.9f, 255, 150, 70);
}

#define BANDIT RGBA(255, 95, 80, 235)
#define HUD_G (panels_get(SW_HUD_NIGHT) ? RGBA(80, 190, 105, 170) : RGBA(110, 255, 140, 235))
#define HUD_G2 (panels_get(SW_HUD_NIGHT) ? RGBA(80, 190, 105, 110) : RGBA(110, 255, 140, 150))

void migs_hud(int cockpit)
{
    const Aircraft *a = &G.ac;
    if (a->crashed) return;
    char buf[48];
    float sx, sy, lab_x[MAX_MIGS], lab_y[MAX_MIGS];
    int n = 0;
    for (int i = 0; i < MAX_MIGS; i++) {
        const Mig *m = &mig[i];
        if (!live(m)) continue;
        n++;
        lab_x[n - 1] = lab_y[n - 1] = -1000;
        double dx = m->x - a->x, dy = m->y - a->y, dz = m->z - a->z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 20000 || !weapons_to_screen(m->x, m->y, m->z, &sx, &sy)) continue;
        /* a red box on each MiG with how far it is */
        float r = d < 1500 ? 14 : 9;
        gfx_frame(sx - r, sy - r, r * 2, r * 2, 1.6f, BANDIT);
        /* two MiGs side by side: the second label goes above its box */
        int above = 0;
        for (int j = 0; j < n - 1; j++) if (fabsf(lab_x[j] - sx) < 60 && fabsf(lab_y[j] - sy) < 24) above = 1;
        lab_x[n - 1] = sx; lab_y[n - 1] = sy;
        const char *nm = m->helo ? "HELO" : "MIG";
        if (G.set.units == 0) snprintf(buf, sizeof buf, "%s %.1f", nm, d / 1852.0);
        else snprintf(buf, sizeof buf, "%s %.1f", nm, d / 1000.0);
        gfx_text_c(sx, above ? sy - r - 14 : sy + r + 2, 11, BANDIT, buf);
    }
    if (n) {
        snprintf(buf, sizeof buf, "BANDITS %d", n);
        /* in the cockpit the top of the screen is the HUD's: put it low in the HUD glass instead */
        gfx_text_c(SCREEN_W / 2, cockpit ? 178 : 92, cockpit ? 13 : 15, ((int)(G.time_real * 2) & 1) ? BANDIT : RGBA(255, 160, 140, 235), buf);
    }
    /* the gun's air-to-air pipper: where the rounds will be at the range of the MiG near the nose */
    if (weapons_armed() && weapons_gun_rounds() > 0 && jet_flying() && !heli_target()) {   /* the Apache's gun is the gunner's turret */
        int best = -1;
        float best_ang = 0.45f;
        double bd = 0;
        for (int i = 0; i < MAX_MIGS; i++) {
            const Mig *m = &mig[i];
            if (!live(m)) continue;
            double dx = m->x - a->x, dy = m->y - a->y, dz = m->z - a->z;
            double d = sqrt(dx * dx + dy * dy + dz * dz);
            if (d < 150 || d > 1800) continue;
            float ang = acosf(fmaxf(-1.0f, fminf(1.0f, (float)((dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]) / d))));
            if (ang < best_ang) { best_ang = ang; best = i; bd = d; }
        }
        double gp[3];
        if (best >= 0) {
            weapons_gun_air_point((float)bd, gp);
            if (weapons_to_screen(gp[0], gp[1], gp[2], &sx, &sy)) {
                gfx_ring(sx, sy, 11, 1.6f, HUD_G);
                gfx_circle(sx, sy, 2, HUD_G);
                for (int k = 0; k < 4; k++) {   /* four ticks round the ring */
                    float c = cosf(k * 1.5708f), s = sinf(k * 1.5708f);
                    gfx_line(sx + c * 11, sy + s * 11, sx + c * 16, sy + s * 16, 1.4f, HUD_G);
                }
            }
        }
    }
    /* the AIM-9 seeker: a circle on the nose, on the MiG once it has a tone */
    if (seek) {
        double fx = a->x + a->rot[6] * 1000, fy = a->y + a->rot[7] * 1000, fz = a->z + a->rot[8] * 1000;
        if (weapons_to_screen(fx, fy, fz, &sx, &sy)) {
            /* the circle's size is the seeker's 12 degrees on the screen */
            float ex, ey;
            float r = 60;
            if (weapons_to_screen(fx + a->rot[0] * 212, fy + a->rot[1] * 212, fz + a->rot[2] * 212, &ex, &ey)) r = hypotf(ex - sx, ey - sy);
            if (r < 20) r = 20;
            if (r > 160) r = 160;
            gfx_ring(sx, sy, r, 1.4f, seek == 2 ? HUD_G2 : HUD_G);
        }
        if (seek == 2 && seek_mig >= 0 && weapons_to_screen(mig[seek_mig].x, mig[seek_mig].y, mig[seek_mig].z, &sx, &sy)) {
            gfx_ring(sx, sy, 18, 2.2f, HUD_G);
            gfx_circle(sx, sy, 2.5f, HUD_G);
            gfx_text_c(sx, sy - 34, 13, HUD_G, "TONE");
        }
        gfx_text_c(SCREEN_W / 2, cockpit ? 194 : 112, 13, HUD_G, seek == 2 ? "AIM-9  LOCKED - O TO FIRE" : "AIM-9  SEARCHING");
    }
}

void migs_sounds(float *want, float *pitch)
{
    if (G.mode == M_PAUSE) return;
    /* the nearest MiG's roar, higher while it comes at you */
    float best = 1e9f;
    int bi = -1;
    for (int i = 0; i < MAX_MIGS; i++) {
        if (mig[i].state == MG_OFF || mig[i].helo) continue;
        float d = view_dist(mig[i].x, mig[i].y, mig[i].z);
        if (d < best) { best = d; bi = i; }
    }
    /* the nearest enemy helicopter's blades */
    float hb = 1e9f;
    for (int i = 0; i < MAX_MIGS; i++) if (live(&mig[i]) && mig[i].helo) hb = fminf(hb, view_dist(mig[i].x, mig[i].y, mig[i].z));
    if (hb < 2500) {
        float w = fminf(0.7f, 1.0f / (1.0f + hb / 120.0f));
        if (w > want[SND_ROTOR]) { want[SND_ROTOR] = w; pitch[SND_ROTOR] = 0.85f; }
    }
    if (bi >= 0 && best < 6000) {
        const Mig *m = &mig[bi];
        double dx = G.view.x - m->x, dy = G.view.y - m->y, dz = G.view.z - m->z;
        float closing = (float)((m->v[0] * dx + m->v[1] * dy + m->v[2] * dz) / (best + 1));
        want[SND_MIG] = fminf(0.9f, 1.0f / (1.0f + best / 300.0f)) * (G.mode == M_FLY && G.cam_shown == CAM_COCKPIT ? 0.6f : 1.0f);
        pitch[SND_MIG] = fmaxf(0.75f, fminf(1.3f, 1.0f + closing / 900.0f));
    }
    if (seek == 1) { want[SND_GROWL] = 0.28f; pitch[SND_GROWL] = 1.0f; }
    if (seek == 2) { want[SND_TONE] = 0.24f; pitch[SND_TONE] = 1.0f; }
}
