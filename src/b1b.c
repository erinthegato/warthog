/* b1b.c - the B-1B Lancer's swing wing, weapon bay doors and weapon bay positions: see b1b.h */
#include <math.h>
#include <string.h>
#include "b1b.h"
#include "game.h"
#include "weapons.h"
#include "scene.h"
#include "world.h"

static int g_sweep;      /* index into SWEEP_DEG (0 = 15 degrees, forward) */
static int g_bay;        /* 1 = weapon bay doors open */
static int g_cp_fly;     /* 1 = the AI copilot has flight control */

static const float SWEEP_DEG[B1B_SWEEP_STEPS] = {15.0f, 28.0f, 42.0f, 55.0f, 67.5f};

void b1b_reset(void)
{
    g_sweep = 0;
    g_bay = 0;
    g_cp_fly = 0;
}

float b1b_sweep_frac(void) { return g_sweep / (float)(B1B_SWEEP_STEPS - 1); }

float b1b_sweep_deg(void) { return SWEEP_DEG[g_sweep]; }

float b1b_sweep_rad(void) { return SWEEP_DEG[g_sweep] * 0.017453292f; }

void b1b_sweep_step(int delta)
{
    if (delta == 0) delta = 1;
    g_sweep += delta;
    if (g_sweep < 0) g_sweep = 0;
    if (g_sweep > B1B_SWEEP_STEPS - 1) g_sweep = B1B_SWEEP_STEPS - 1;
}

int b1b_bay_open(void) { return g_bay; }
void b1b_bay_set(int on) { g_bay = on ? 1 : 0; }
void b1b_bay_toggle(void) { g_bay = !g_bay; }

/* 11 weapon stations: three internal bays along the belly (two forward, one aft), split left/right */
static const float STATIONS[11][3] = {
    {-0.75f, -1.72f, 5.6f}, {0.75f, -1.72f, 5.6f},
    {-0.75f, -1.75f, 3.0f}, {0.75f, -1.75f, 3.0f},
    {-0.75f, -1.78f, 0.4f}, {0.75f, -1.78f, 0.4f},
    {-0.75f, -1.75f, -2.2f}, {0.75f, -1.75f, -2.2f},
    {-0.75f, -1.72f, -4.8f}, {0.75f, -1.72f, -4.8f},
    {0.0f, -1.70f, -7.2f}
};

const float *b1b_station(int i)
{
    if (i < 0) i = 0;
    if (i > 10) i = 10;
    return STATIONS[i];
}

/* ---- the AI copilot in the right seat ---- */

int b1b_copilot_flying(void) { return g_cp_fly; }
void b1b_copilot_set_fly(int on) { g_cp_fly = on ? 1 : 0; }

/* He flies with the plane's own autopilot (sim.c): the heading, altitude and speed the player set,
 * or the job's waypoint when NAV is on. This only keeps him safe: never below a safe speed, and
 * never into rising ground. If the ground ahead is higher than his height, he climbs over it. */
void b1b_copilot_update(Aircraft *a, float dt)
{
    (void)dt;
    if (!g_cp_fly) return;
    if (!a || a->type != PLANE_B1B || a->crashed || a->on_ground) { g_cp_fly = 0; return; }
    if (!a->ap_on) ac_ap_engage(a, 1);   /* he always flies on the autopilot */
    float stall = a->vs_stall > 10.0f ? a->vs_stall : 80.0f;
    if (a->ap_spd < stall * 1.25f) a->ap_spd = stall * 1.35f;
    float hdg = a->ap_mode == AP_NAV && a->ap_nav_valid ? world_bearing(a->x, a->z, a->ap_nav_x, a->ap_nav_z) : a->ap_hdg;
    double sx = sinf(hdg), sz = cosf(hdg);
    float high = (float)scene_ground(a->x, a->z);
    for (int d = 400; d <= 12000; d += 400) {
        float g = (float)scene_ground(a->x + sx * d, a->z + sz * d);
        if (g > high) high = g;
    }
    float safe = ceilf((high + 600.0f) / 100.0f) * 100.0f;
    if (safe > 13500.0f) safe = 13500.0f;
    if (a->ap_alt < safe) a->ap_alt = safe;
    if (a->agl < 250.0f && a->vs < 1.0f) {
        float climb_to = ceilf(((float)a->y + 600.0f) / 100.0f) * 100.0f;
        if (a->ap_alt < climb_to) a->ap_alt = climb_to > 13500.0f ? 13500.0f : climb_to;
    }
}

/* Mark up to 3 useful ground targets the same way the player's own marks show: target->marked
 * puts them in the HUD and the pod, and weapons_set_lock locks the nearest (seen on TAD, TGP,
 * the weapons panel and the HUD). Mission targets come first, then the practice range. */
int b1b_copilot_find_targets(void)
{
    const Aircraft *a = &G.ac;
    const Target *t;
    int n = weapons_targets(&t), best[3] = {-1, -1, -1};
    double bd[3] = {1e18, 1e18, 1e18};
    for (int pass = 0; pass < 2 && best[0] < 0; pass++) {
        for (int i = 0; i < n; i++) {
            if (!t[i].alive || t[i].hidden || t[i].side) continue;
            if (pass == 0 && t[i].group != 1) continue;
            double d = world_dist(a->x, a->z, t[i].x, t[i].z);
            if (d > 60000.0) continue;
            for (int k = 0; k < 3; k++) if (d < bd[k]) {
                for (int j = 2; j > k; j--) { bd[j] = bd[j - 1]; best[j] = best[j - 1]; }
                bd[k] = d; best[k] = i;
                break;
            }
        }
    }
    int cnt = 0;
    for (int k = 0; k < 3; k++) if (best[k] >= 0) { weapons_target(best[k])->marked = 1; cnt++; }
    if (cnt > 0) weapons_set_lock(best[0]);
    return cnt;
}

/* Mark and lock the enemy nearest the middle of the view (the player's eyes), if one is there. */
int b1b_copilot_mark_look(void)
{
    const Target *t;
    int n = weapons_targets(&t), best = -1;
    float bestc = 0.90f;   /* within about 25 degrees of the middle of the view */
    const float *f = G.view.fwd;
    for (int i = 0; i < n; i++) {
        if (!t[i].alive || t[i].hidden || t[i].side) continue;
        double dx = t[i].x - G.view.x, dy = t[i].y + 1.0 - G.view.y, dz = t[i].z - G.view.z;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d < 50.0 || d > 60000.0) continue;
        float c = (float)((dx * f[0] + dy * f[1] + dz * f[2]) / d);
        if (c > bestc) { bestc = c; best = i; }
    }
    if (best < 0) return -1;
    weapons_target(best)->marked = 1;
    weapons_set_lock(best);
    return best;
}
