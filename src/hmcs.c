/* the helmet sight: see hmcs.h */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hmcs.h"
#include "game.h"
#include "panels.h"
#include "weapons.h"
#include "tgp.h"
#include "cdu.h"
#include "cockpit.h"
#include "scene.h"
#include "r3d.h"
#include "audio.h"

#define AIM_CONE 0.06f        /* about 3.5 degrees round the sight's middle */
#define AIM_RANGE 12000.0f
#define SEE_RANGE 3000.0f     /* closer than this, enemies get a box even if nobody found them yet */
#define BLANK_PITCH -0.3f     /* looking further down than this: into the cockpit, so it blanks */
#define HUD_HALF 12.0f        /* the front HUD's glass, in degrees each side of the nose */
#define HUD_UP 7.0f           /* its top edge, above the nose */
#define HUD_DOWN 35.0f        /* its bottom edge and the panel under it */

static const u32 VISOR = RGB(120, 255, 150);

static struct {
    int aim;                  /* the enemy under the sight, -1 */
    float aim_dist;
    float flash;              /* the sight blinks for a moment after a mark */
} H = {-1, 0, 0};

void hmcs_reset(void) { H.aim = -1; H.aim_dist = 0; H.flash = 0; }

int hmcs_power(void)
{
    const Aircraft *a = &G.ac;
    return a->type == PLANE_A10 && !a->crashed && panels_get(SW_HMCS) && panels_dc(a);
}

/* looking at the front HUD (or the panel under it): the view points there, so the sight
 * stays blank to keep the HUD's symbols clear */
static int looking_at_hud(const Aircraft *a)
{
    if (!panels_hud_on(a) || a->type == PLANE_AH64) return 0;
    const float *f = G.view.fwd;
    float x = f[0] * a->rot[6] + f[1] * a->rot[7] + f[2] * a->rot[8];
    if (x <= 0.2f) return 0;
    float r = f[0] * a->rot[0] + f[1] * a->rot[1] + f[2] * a->rot[2];
    float u = f[0] * a->rot[3] + f[1] * a->rot[4] + f[2] * a->rot[5];
    float h = atan2f(r, x) * 57.29578f, v = atan2f(u, x) * 57.29578f;
    return fabsf(h) <= HUD_HALF + 1.0f && v >= -(HUD_DOWN + 1.0f) && v <= HUD_UP + 1.0f;
}

int hmcs_on(void)
{
    return hmcs_power() && G.mode == M_FLY && view_in_cockpit() && G.look_pitch > BLANK_PITCH &&
           !looking_at_hud(&G.ac) && cockpit_mfd_zoomed() < 0 && !cockpit_tgp_live(NULL, NULL, NULL);
}

int hmcs_off_nose(void)
{
    const Aircraft *a = &G.ac;
    const float *f = G.view.fwd;
    float c = f[0] * a->rot[6] + f[1] * a->rot[7] + f[2] * a->rot[8];
    return c < 0.985f;   /* more than about 10 degrees */
}

/* the angle between the sight's line and a point, and how far away it is */
static float off_sight(double x, double y, double z, float *dist)
{
    double dx = x - G.view.x, dy = y - G.view.y, dz = z - G.view.z;
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    *dist = (float)d;
    if (d < 1) return 0;
    const float *f = G.view.fwd;
    float c = (float)((dx * f[0] + dy * f[1] + dz * f[2]) / d);
    return acosf(fminf(1, fmaxf(-1, c)));
}

/* enemies the sight boxes: ones the JTAC or the pod found, and any close enough to see */
static int shown(const Target *t, float dist)
{
    return t->alive && !t->hidden && !t->side && dist < AIM_RANGE && (t->marked || dist < SEE_RANGE);
}

void hmcs_update(float dt)
{
    H.flash -= dt;
    H.aim = -1;
    if (!hmcs_power() || G.mode != M_FLY || !view_in_cockpit()) return;
    const Target *t;
    int n = weapons_targets(&t);
    float best = AIM_CONE;
    for (int i = 0; i < n; i++) {
        float dist, ang = off_sight(t[i].x, t[i].y + 1, t[i].z, &dist);
        if (!shown(&t[i], dist) || ang >= best) continue;
        best = ang;
        H.aim = i;
        H.aim_dist = dist;
    }
}

int hmcs_aim(void) { return H.aim; }

/* where the sight's line first meets the ground, within 15 km */
static int sight_ground(double *out)
{
    const float *f = G.view.fwd;
    if (f[1] > -0.005f) return 0;   /* at or above the horizon */
    double s = 0, prev = 0;
    for (int k = 0; k < 160 && s < 15000; k++) {
        s += s < 600 ? 30 : s * 0.05;
        double x = G.view.x + f[0] * s, y = G.view.y + f[1] * s, z = G.view.z + f[2] * s;
        if (y < scene_ground(x, z)) {
            double lo = prev, hi = s;
            for (int i = 0; i < 10; i++) {
                double m = (lo + hi) * 0.5;
                if (G.view.y + f[1] * m < scene_ground(G.view.x + f[0] * m, G.view.z + f[2] * m)) hi = m; else lo = m;
            }
            out[0] = G.view.x + f[0] * hi; out[2] = G.view.z + f[2] * hi;
            out[1] = scene_ground(out[0], out[2]);
            return 1;
        }
        prev = s;
    }
    return 0;
}

static void say_dist(char *b, int n, float m)
{
    if (G.set.units) snprintf(b, n, "%.1f km", m / 1000.0f);
    else snprintf(b, n, "%.1f NM", m / 1852.0f);
}

int hmcs_mark(void)
{
    if (!hmcs_power()) { toast(RGB(255, 200, 90), "The helmet sight is off (HMCS switch, back of the right console)"); return 0; }
    if (!hmcs_on()) { toast(RGB(255, 200, 90), "Look outside to mark with the helmet sight"); return 0; }
    char d[24];
    if (H.aim >= 0) {
        Target *t = weapons_target(H.aim);
        t->marked = 1;
        weapons_set_lock(H.aim);   /* the pod follows the new lock by itself */
        say_dist(d, sizeof d, H.aim_dist);
        char nm[32];
        snprintf(nm, sizeof nm, "%s", weapons_target_name(t->kind));
        for (char *c = nm; *c; c++) if (*c >= 'A' && *c <= 'Z' && (c == nm || c[-1] == ' ')) *c += 'a' - 'A';
        if (nm[0] && nm[1] >= 'A' && nm[1] <= 'Z') snprintf(nm, sizeof nm, "%s", weapons_target_name(t->kind));
        toast(RGB(140, 240, 160), "Locked the %s, %s out. The pod's on it", nm, d);
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.5f);
        H.flash = 0.6f;
        return 1;
    }
    double p[3];
    if (!sight_ground(p)) { toast(RGB(255, 200, 90), "Look at the ground to mark a spot"); return 0; }
    weapons_set_lock(-1);
    tgp_cue_point(p);
    cdu_set_mark(p[0], p[2]);
    float dist;
    off_sight(p[0], p[1], p[2], &dist);
    say_dist(d, sizeof d, dist);
    toast(RGB(140, 240, 160), "Marked that spot, %s out. The pod's looking there", d);
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.3f);
    H.flash = 0.6f;
    return 1;
}

/* ------------------------------------------------------------------ drawing */

static int to_screen(double x, double y, double z, float *sx, float *sy)
{
    float px, py, depth;
    if (!r3d_project(x, y, z, &px, &py, &depth) || depth <= 0.5f) return 0;
    *sx = px * (SCREEN_W / (float)R3D_W);
    *sy = py * (SCREEN_H / (float)R3D_H);
    return *sx > -40 && *sx < SCREEN_W + 40 && *sy > -40 && *sy < SCREEN_H + 40;
}

static void corners(float x, float y, float r, float w, u32 c)
{
    float k = r * 0.45f;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            gfx_line(x + sx * r, y + sy * r, x + sx * (r - k), y + sy * r, w, c);
            gfx_line(x + sx * r, y + sy * r, x + sx * r, y + sy * (r - k), w, c);
        }
}

void hmcs_draw(void)
{
    if (!hmcs_on()) return;
    const Aircraft *a = &G.ac;
    const float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    char buf[40];
    /* the enemies it knows about: small corner boxes */
    const Target *t;
    int n = weapons_targets(&t), lock = weapons_lock();
    for (int i = 0; i < n; i++) {
        float dist;
        off_sight(t[i].x, t[i].y + 1, t[i].z, &dist);
        if (!shown(&t[i], dist)) continue;
        float sx, sy;
        if (!to_screen(t[i].x, t[i].y + 1, t[i].z, &sx, &sy)) continue;
        if (i == H.aim) continue;   /* drawn bigger below */
        corners(sx, sy, i == lock ? 9 : 6, 1.5f, i == lock ? RGB(255, 230, 120) : VISOR);
    }
    /* where the pod looks: a small diamond */
    if (tgp_have()) {
        double p[3];
        tgp_point(p);
        float sx, sy;
        if (to_screen(p[0], p[1], p[2], &sx, &sy)) {
            float r = 6;
            gfx_line(sx, sy - r, sx + r, sy, 1.5f, VISOR);
            gfx_line(sx + r, sy, sx, sy + r, 1.5f, VISOR);
            gfx_line(sx, sy + r, sx - r, sy, 1.5f, VISOR);
            gfx_line(sx - r, sy, sx, sy - r, 1.5f, VISOR);
        }
    }
    /* the sight itself: a ring with a dot, a little brighter for a moment after a mark */
    u32 c = H.flash > 0 && ((int)(H.flash * 10) & 1) ? RGB(255, 255, 255) : VISOR;
    gfx_ring(cx, cy, 16, 1.5f, c);
    gfx_circle(cx, cy, 1.8f, c);
    /* the enemy under the sight: a bigger box, its name and range */
    if (H.aim >= 0) {
        float sx, sy;
        if (to_screen(t[H.aim].x, t[H.aim].y + 1, t[H.aim].z, &sx, &sy)) corners(sx, sy, 13, 2, RGB(255, 230, 120));
        char d[24];
        say_dist(d, sizeof d, H.aim_dist);
        snprintf(buf, sizeof buf, "%s %s", weapons_target_name(t[H.aim].kind), d);
        gfx_text_c(cx, cy + 24, 12, RGB(255, 230, 120), buf);
        gfx_text_c(cx, cy + 38, 11, VISOR, H.aim == weapons_lock() ? "LOCKED" : "MARK to lock");
    }
    /* speed, height and heading, beside the sight, wherever the pilot looks */
    float ias = a->ias * (G.set.units ? 3.6f : 1.943844f);
    float alt = (float)a->y * (G.set.units ? 1.0f : 3.28084f);
    snprintf(buf, sizeof buf, "%d", (int)lroundf(ias));
    gfx_text_r(cx - 30, cy - 8, 12, VISOR, buf);
    snprintf(buf, sizeof buf, "%d", (int)lroundf(alt / 10) * 10);
    gfx_text(cx + 30, cy - 8, 12, VISOR, buf);
    int hdg = ((int)lroundf(atan2f(G.view.fwd[0], G.view.fwd[2]) * 57.29578f) + 360) % 360;
    snprintf(buf, sizeof buf, "%03d", hdg);
    gfx_text_c(cx, cy - 34, 12, VISOR, buf);
}
