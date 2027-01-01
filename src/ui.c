/* ui.c - instruments on screen (HUD) and all the menus */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "testlog.h"
#include "game.h"
#include "weapons.h"
#include "gunner.h"
#include "heli.h"
#include "eject.h"
#include "migs.h"
#include "campaign.h"
#include "roster.h"
#include "career.h"
#include "training.h"
#include "radio.h"
#include "tower.h"
#include "crew.h"
#include "a10_data.h"
#include "audio.h"
#include "cockpit.h"
#include "panels.h"
#include "hmcs.h"
#include "tanker.h"
#include "replay.h"
#include "fob.h"
#include "carrier.h"
#include "b1b.h"
#include "exchange.h"
#include "traffic.h"
#include "war.h"
#include "font5x7.h"

/* the day on screen: the day of the war in the campaign, the clock's own day in training and free flight */
static int day_shown(void) { return !G.practice && CAMP.day > 0 ? CAMP.day : env_day(&G.env) + 1; }

void game_enter_title(void);

#define C_TEXT RGB(235, 242, 250)
#define C_DIM RGB(150, 170, 190)
#define C_ACC RGB(120, 210, 255)
#define C_GOOD RGB(140, 240, 160)
#define C_WARN RGB(255, 200, 90)
#define C_BAD RGB(255, 100, 90)

/* ------------------------------------------------------------------ number formatting */

static void fmt_int(char *buf, int n, long v)
{
    char tmp[32];
    int neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    int len = snprintf(tmp, sizeof tmp, "%lu", u);
    char out[40];
    int o = 0;
    if (neg) out[o++] = '-';
    for (int i = 0; i < len; i++) {
        out[o++] = tmp[i];
        int left = len - 1 - i;
        if (left > 0 && left % 3 == 0) out[o++] = ',';
    }
    out[o] = 0;
    snprintf(buf, n, "%s", out);
}

void fmt_money(char *buf, int n, int money)
{
    char t[40];
    fmt_int(t, sizeof t, money < 0 ? -money : money);
    snprintf(buf, n, "%s$%s", money < 0 ? "-" : "", t);
}

void fmt_speed(char *buf, int n, float ms)
{
    if (G.set.units) snprintf(buf, n, "%d km/h", (int)lroundf(ms * 3.6f));
    else snprintf(buf, n, "%d kt", (int)lroundf(ms * 1.94384f));
}

void fmt_alt(char *buf, int n, float m)
{
    char t[32];
    if (G.set.units) { fmt_int(t, sizeof t, lroundf(m)); snprintf(buf, n, "%s m", t); }
    else { fmt_int(t, sizeof t, lroundf(m * 3.28084f / 10) * 10); snprintf(buf, n, "%s ft", t); }
}

void fmt_vs(char *buf, int n, float ms)
{
    if (G.set.units) snprintf(buf, n, "%+.1f m/s", ms);
    else snprintf(buf, n, "%+d fpm", (int)(lroundf(ms * 196.85f / 50) * 50));
}

static void fmt_dist(char *buf, int n, double m)
{
    double km = fabs(m) / 1000.0;
    if (km < 10) snprintf(buf, n, "%.1f km", km);
    else { char t[32]; fmt_int(t, sizeof t, lround(km)); snprintf(buf, n, "%s km", t); }
}

/* ------------------------------------------------------------------ HUD */

/* a compass bearing as text, like "045" */
static void fmt_bearing(char *buf, int n, double x0, double z0, double x1, double z1)
{
    int deg = (int)lroundf(world_bearing(x0, z0, x1, z1) * 57.29578f) % 360;
    if (deg == 0) deg = 360;
    snprintf(buf, n, "%03d", deg);
}

/* ---- the thumb menu: one round button in the bottom right corner, under the right thumb. A tap
 * opens the other buttons in two rings around it (the ones used most on the inner ring); a tap on
 * one does it and closes the rings, a tap anywhere else just closes them. The radio's list opens
 * from the same corner (radio.c). */
#define HUB_R 34.0f
#define ITEM_R 30.0f
#define RING1 128.0f
#define RING2 200.0f
#define HUD_SLOP 12

typedef struct { int id, on; const char *label, *sub; } HudItem;
static struct { int open, mode; } RING = {0, -1};

void ui_hub_pos(float *x, float *y) { *x = SCREEN_W - 58; *y = SCREEN_H - 58; }
int ui_hub_hit(float x, float y)
{
    float hx, hy;
    ui_hub_pos(&hx, &hy);
    float dx = x - hx, dy = y - hy, r = HUB_R + HUD_SLOP;
    return dx * dx + dy * dy <= r * r;
}
int ui_ring_open(void) { return RING.open && RING.mode == (int)G.mode; }
void ui_ring_close(void) { RING.open = 0; }

/* the buttons this screen has, in their order around the rings */
static int hud_items(HudItem *it)
{
    const Aircraft *a = &G.ac;
    int n = 0;
#define ADD(i, o, l, s) (it[n].id = (i), it[n].on = (o), it[n].label = (l), it[n].sub = (s), n++)
    if (G.mode == M_FLY) {
        if (a->type == PLANE_A10 || a->type == PLANE_F18 || a->type == PLANE_AH64 || a->type == PLANE_B1B) ADD(HB_ARM, 1, weapons_armed() ? "ARMED" : "ARM", weapons_armed() ? "tap: safe" : NULL);
        if (a->type == PLANE_B1B && !a->crashed) {
            ADD(HB_B1_CP, 1, "COPILOT", b1b_copilot_flying() ? "flying" : "you fly");
            ADD(HB_B1_FIND, 1, "FIND", "targets");
            ADD(HB_B1_MARK, 1, "MARK", "my view");
        }
        if (a->type == PLANE_F18 && carrier_cat() == CAT_HOLD) ADD(HB_LAUNCH, a->throttle >= 0.9f, "LAUNCH", a->throttle < 0.9f ? "power up" : NULL);
        if (a->type == PLANE_F18) ADD(HB_HOOK, carrier_hook_down(), "HOOK", carrier_hook_down() ? "down" : "up");
        if (hmcs_power()) ADD(HB_MARK, hmcs_on(), "MARK", hmcs_aim() >= 0 ? "lock" : NULL);
        if (!a->crashed) ADD(HB_RADIO, 1, "RADIO", NULL);
        ADD(HB_CAM, 1, "CAM", NULL);
        ADD(HB_MAP, 1, "MAP", NULL);
        ADD(HB_NVG, 1, "NVG", G.nvg ? "on" : NULL);
        ADD(HB_TIME, (a->type == PLANE_B1B ? b1b_copilot_flying() : a->ap_on) && !a->on_ground, "TIME", NULL);
        ADD(HB_WALK, game_can_walk(), "WALK", NULL);
        ADD(HB_MENU, 1, "PAUSE", NULL);
        if (a->type == PLANE_AH64 && !a->crashed) ADD(HB_WING, 1, "CPG", gunner_mode() == GN_HOLD ? "hold fire" : gunner_mode() == GN_FREE ? "free" : "engage");
        else if (weapons_wing_up()) ADD(HB_WING, 1, "WING", weapons_wing_state() == WG_ATTACK ? "rejoin" : "attack");
    } else if (G.mode == M_WALK) {
        int t = G.walk_target;
        ADD(HB_WALK, t == WT_PLANE || t == WT_CAR || t == WT_HQ || t == WT_HELO || t >= WT_MAPTABLE,
            t == WT_CAR ? "CAR" : t == WT_HQ ? "OPS" : t == WT_HELO ? "BOARD" : t >= WT_MAPTABLE ? "USE" : "PLANE", NULL);
        ADD(HB_MAP, 1, "MAP", NULL);
        ADD(HB_NVG, 1, "NVG", G.nvg ? "on" : NULL);
        ADD(HB_MENU, 1, "PAUSE", NULL);
    } else if (G.mode == M_DRIVE) {
        ADD(HB_WALK, fabsf(G.car_speed) < 3, "OUT", NULL);
        ADD(HB_MAP, 1, "MAP", NULL);
        ADD(HB_NVG, 1, "NVG", G.nvg ? "on" : NULL);
        ADD(HB_MENU, 1, "PAUSE", NULL);
    } else if (G.mode == M_CABIN) {
        ADD(HB_WALK, 1, "SEAT", NULL);
        if (G.ac.type == PLANE_B1B && !a->crashed) {
            ADD(HB_B1_CP, 1, "COPILOT", b1b_copilot_flying() ? "flying" : "you fly");
            ADD(HB_B1_FIND, 1, "FIND", "targets");
            ADD(HB_B1_MARK, 1, "MARK", "my view");
        }
        ADD(HB_TIME, (a->type == PLANE_B1B ? b1b_copilot_flying() : a->ap_on), "TIME", NULL);
        ADD(HB_MAP, 1, "MAP", NULL);
        ADD(HB_NVG, 1, "NVG", G.nvg ? "on" : NULL);
        ADD(HB_MENU, 1, "PAUSE", NULL);
    }
#undef ADD
    return n;
}

/* where button i of n sits: the inner ring holds the first four, the outer ring the rest, spread
 * from straight left of the corner button to straight above it */
static void item_pos(int i, int n, float *x, float *y)
{
    float hx, hy;
    ui_hub_pos(&hx, &hy);
    int inner = n < 4 ? n : 4, ring = i >= 4, k = ring ? i - 4 : i, m = ring ? n - 4 : inner;
    float r = ring ? RING2 : RING1;
    float ang = m > 1 ? k * (1.5707963f / (m - 1)) : 0.785398f;
    *x = hx - r * cosf(ang);
    *y = hy - r * sinf(ang);
}

int ui_hud_item_pos(int id, float *x, float *y)
{
    HudItem it[16];
    int n = hud_items(it);
    for (int i = 0; i < n; i++)
        if (it[i].id == id) { item_pos(i, n, x, y); return 1; }
    return 0;
}

/* the ejection handle, when the jet is hurt: a button of its own beside the corner one (tap twice) */
static int eject_shown(void) { return G.mode == M_FLY && game_eject_button() && !ui_ring_open() && !radio_open(); }
static void eject_rect(float *x, float *y, float *w, float *h)
{
    float hx, hy;
    ui_hub_pos(&hx, &hy);
    *w = 84; *h = 40;
    *x = hx - HUB_R - 16 - *w;
    *y = hy - *h / 2;
}
void ui_eject_pos(float *x, float *y)
{
    float ex, ey, ew, eh;
    eject_rect(&ex, &ey, &ew, &eh);
    *x = ex + ew / 2; *y = ey + eh / 2;
}

int ui_hud_touch(float x, float y)
{
    if (G.mode != M_FLY && G.mode != M_WALK && G.mode != M_DRIVE && G.mode != M_CABIN) return 0;
    if (ui_ring_open()) {
        HudItem it[16];
        int n = hud_items(it), best = -1;
        float bd = (ITEM_R + HUD_SLOP) * (ITEM_R + HUD_SLOP);
        for (int i = 0; i < n; i++) {
            float ix, iy;
            item_pos(i, n, &ix, &iy);
            float d = (x - ix) * (x - ix) + (y - iy) * (y - iy);
            if (d < bd) { bd = d; best = i; }
        }
        RING.open = 0;
        audio_play(SND_CLICK, 0.4f, 0.9f);
        return best >= 0 ? it[best].id : HB_HUB;     /* anywhere else: only closes the rings */
    }
    if (ui_hub_hit(x, y)) {
        RING.open = 1;
        RING.mode = (int)G.mode;
        audio_play(SND_CLICK, 0.5f, 1.15f);
        return HB_HUB;
    }
    if (eject_shown()) {
        float ex, ey, ew, eh;
        eject_rect(&ex, &ey, &ew, &eh);
        if (x > ex - HUD_SLOP && x < ex + ew + HUD_SLOP && y > ey - HUD_SLOP && y < ey + eh + HUD_SLOP) return HB_EJECT;
    }
    return 0;
}

static void round_button(float x, float y, float r, int on, int lit, int red, const char *label, const char *sub)
{
    u32 fill = red ? RGBA(90, 16, 12, 215) : lit ? RGBA(20, 70, 24, 215) : RGBA(8, 14, 24, on ? 200 : 120);
    u32 edge = red ? RGBA(255, 110, 90, 230) : lit ? RGBA(120, 255, 130, 230) : on ? RGBA(120, 200, 255, 200) : RGBA(120, 140, 160, 90);
    u32 text = red ? RGB(255, 150, 130) : lit ? RGB(170, 255, 170) : on ? C_TEXT : RGBA(150, 160, 170, 130);
    gfx_circle(x, y, r, fill);
    gfx_ring(x, y, r, 2, edge);
    float size = 15, tw = gfx_text_width(size, label), room = 2 * r - 10;
    if (tw > room) size *= room / tw;
    float ty = sub ? y - size * 0.5f - 6 : y - size * 0.5f;
    gfx_text_c(x, ty, size, text, label);
    if (sub) {
        float ss = 10, sw = gfx_text_width(ss, sub);
        if (sw > room) ss *= room / sw;
        gfx_text_c(x, ty + size + 2, ss, text, sub);
    }
}

static void draw_buttons(void)
{
    if (RING.mode != (int)G.mode) RING.open = 0;
    float hx, hy;
    ui_hub_pos(&hx, &hy);
    if (eject_shown()) {
        float ex, ey, ew, eh;
        eject_rect(&ex, &ey, &ew, &eh);
        int pulse = fmodf(G.time_real, 1.0f) < 0.5f;
        gfx_rect(ex, ey, ew, eh, pulse ? RGBA(200, 150, 10, 220) : RGBA(60, 40, 0, 200));
        gfx_frame(ex, ey, ew, eh, 2, RGBA(20, 20, 20, 255));
        gfx_text_c(ex + ew / 2, ey + 12, 15, pulse ? RGB(20, 20, 20) : RGB(255, 210, 60), "EJECT");
    }
    int armed = (G.mode == M_FLY || (G.mode == M_CABIN && G.ac.type == PLANE_B1B)) &&
                (G.ac.type == PLANE_A10 || G.ac.type == PLANE_F18 || G.ac.type == PLANE_B1B) && weapons_armed();
    if (ui_ring_open()) {
        HudItem it[16];
        int n = hud_items(it);
        gfx_circle(hx, hy, (n > 4 ? RING2 : RING1) + ITEM_R + 14, RGBA(0, 0, 0, 90));   /* a shade behind the rings */
        for (int i = 0; i < n; i++) {
            float ix, iy;
            item_pos(i, n, &ix, &iy);
            int lit = it[i].id == HB_NVG && G.nvg;
            round_button(ix, iy, ITEM_R, it[i].on, lit, it[i].id == HB_ARM && armed, it[i].label, it[i].sub);
        }
        round_button(hx, hy, HUB_R, 1, 0, 0, "CLOSE", NULL);
        return;
    }
    if (radio_open()) { round_button(hx, hy, HUB_R, 1, 1, 0, radio_page() < 0 ? "CLOSE" : "BACK", "radio"); return; }
    /* closed: the corner button shows when the guns are armed or night vision is on */
    round_button(hx, hy, HUB_R, 1, G.nvg && !armed, armed, "MENU", armed ? "armed" : G.nvg ? "nvg" : NULL);
}

static void bar(float x, float y, float w, float h, float frac, u32 c)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    gfx_rect(x, y, w, h, RGBA(255, 255, 255, 30));
    gfx_rect(x, y + h * (1 - frac), w, h * frac, c);
    gfx_frame(x, y, w, h, 1, RGBA(255, 255, 255, 90));
}

static void draw_toasts(float y, float step)
{
    for (int i = 0; i < MAX_TOASTS; i++) {
        if (G.toast[i].t <= 0) continue;
        int a = G.toast[i].t < 1 ? (int)(255 * G.toast[i].t) : 255;
        float size = 17;
        float w = gfx_text_width(size, G.toast[i].text);
        if (w > SCREEN_W - 60) { size = size * (SCREEN_W - 60) / w; w = gfx_text_width(size, G.toast[i].text); }
        w += 30;
        gfx_rect(SCREEN_W / 2 - w / 2, y, w, 28, RGBA(8, 14, 24, a * 3 / 4));
        gfx_text_c(SCREEN_W / 2, y + 5, size, col_alpha(G.toast[i].col, a), G.toast[i].text);
        y += step;
    }
}

static void here_pos(double *x, double *z)
{
    if (G.mode == M_WALK || G.back_mode == M_WALK || G.mode == M_DRIVE || G.back_mode == M_DRIVE) { *x = G.walk_x; *z = G.walk_z; }
    else { *x = G.ac.x; *z = G.ac.z; }
}

static void prompt_box(const char *t)
{
    if (!t[0]) return;
    float w = gfx_text_width(22, t) + 40;
    gfx_rect(SCREEN_W / 2 - w / 2, 112, w, 38, RGBA(8, 14, 24, 200));
    gfx_text_c(SCREEN_W / 2, 120, 22, C_ACC, t);
}


/* ---- the A-10's head-up display, drawn over the HUD glass in the cockpit view ---- */

/* the HUD's green, dimmer with the HUD switch at NIGHT (armament panel) */
#define HUD_GREEN (panels_get(SW_HUD_NIGHT) ? RGBA(80, 190, 105, 170) : RGBA(110, 255, 140, 235))

typedef struct { float x0, y0, x1, y1; } Box;

/* cut a line to a box (Liang-Barsky); 0 if none of it is inside */
static int clip_line(const Box *b, float *x0, float *y0, float *x1, float *y1)
{
    float t0 = 0, t1 = 1, dx = *x1 - *x0, dy = *y1 - *y0;
    float p[4] = {-dx, dx, -dy, dy}, q[4] = {*x0 - b->x0, b->x1 - *x0, *y0 - b->y0, b->y1 - *y0};
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return 0; continue; }
        float r = q[i] / p[i];
        if (p[i] < 0) { if (r > t1) return 0; if (r > t0) t0 = r; }
        else { if (r < t0) return 0; if (r < t1) t1 = r; }
    }
    float ax = *x0 + t0 * dx, ay = *y0 + t0 * dy;
    *x1 = *x0 + t1 * dx; *y1 = *y0 + t1 * dy;
    *x0 = ax; *y0 = ay;
    return 1;
}

/* where a direction from the eye lands on the screen (960 x 544) */
static int hud_dir(float dx, float dy, float dz, float *sx, float *sy)
{
    float x, y, d;
    if (!r3d_project(G.view.x + dx * 1000.0, G.view.y + dy * 1000.0, G.view.z + dz * 1000.0, &x, &y, &d) || d <= 0.05f) return 0;
    *sx = x * (SCREEN_W / (float)R3D_W);
    *sy = y * (SCREEN_H / (float)R3D_H);
    return 1;
}

static int hud_hp(float hdg, float pitch, float *sx, float *sy)
{
    return hud_dir(sinf(hdg) * cosf(pitch), sinf(pitch), cosf(hdg) * cosf(pitch), sx, sy);
}

static void hud_seg(const Box *b, float x0, float y0, float x1, float y1, float w)
{
    if (clip_line(b, &x0, &y0, &x1, &y1)) gfx_line(x0, y0, x1, y1, w, HUD_GREEN);
}

/* ---- the Apache's helmet display (IHADSS): fixed in front of the pilot's right eye, so it stays in
 * the middle of the view wherever the head turns. Heading tape with a caret for where the head looks,
 * torque top left, speed left, radar height right with its bar, a horizon line, and the hover's
 * velocity line from the middle that shows which way and how fast the helicopter drifts ---- */
static void draw_ihadss(const Aircraft *a)
{
    const u32 C = RGBA(110, 255, 140, 230);
    char buf[40];
    float cx = SCREEN_W * 0.5f, cy = 212;   /* in the windscreen, over the panel's top */
    int metric = G.set.units;
    /* the line of sight cross in the middle */
    gfx_line(cx - 14, cy, cx - 5, cy, 1.5f, C);
    gfx_line(cx + 5, cy, cx + 14, cy, 1.5f, C);
    gfx_line(cx, cy - 14, cx, cy - 5, 1.5f, C);
    gfx_line(cx, cy + 5, cx, cy + 14, 1.5f, C);
    /* heading tape across the top, the helicopter's heading under the middle mark */
    float hd = a->heading * 57.29578f, top = cy - 72, ppd = 3.4f;
    for (int d = (int)floorf(hd / 10) * 10 - 60; d <= (int)hd + 60; d += 10) {
        float x = cx + (d - hd) * ppd;
        if (x < cx - 170 || x > cx + 170) continue;
        gfx_line(x, top, x, top + (d % 30 == 0 ? 8 : 4), 1.3f, C);
        if (d % 30 == 0) {
            int dd = ((d % 360) + 360) % 360;
            if (dd % 90 == 0) snprintf(buf, sizeof buf, "%s", dd == 0 ? "N" : dd == 90 ? "E" : dd == 180 ? "S" : "W");
            else snprintf(buf, sizeof buf, "%d", dd / 10);
            gfx_text_c(x, top - 16, 13, C, buf);
        }
    }
    gfx_line(cx, top + 10, cx, top + 20, 2.0f, C);
    /* where the head looks, on the same tape */
    float lx = cx + G.look_yaw * 57.29578f * ppd;
    if (lx > cx - 170 && lx < cx + 170) {
        gfx_line(lx - 5, top + 26, lx, top + 20, 1.5f, C);
        gfx_line(lx + 5, top + 26, lx, top + 20, 1.5f, C);
    }
    /* torque top left, rotor speed under it when it is off 100% */
    float tq = heli_torque() * 100, nr = heli_nr() * 100;
    snprintf(buf, sizeof buf, "%d%%", (int)lroundf(tq));
    gfx_text(cx - 200, top + 28, 17, tq > 100 ? RGBA(255, 120, 90, 240) : C, buf);
    if (nr < 97 || nr > 104) {
        snprintf(buf, sizeof buf, "NR %d%%", (int)lroundf(nr));
        gfx_text(cx - 200, top + 48, 14, RGBA(255, 120, 90, 240), buf);
    }
    /* speed on the left */
    snprintf(buf, sizeof buf, "%d", (int)lroundf(panels_ias(a) * (metric ? 3.6f : 1.944f)));
    gfx_text_r(cx - 150, cy - 9, 17, C, buf);
    /* height: the radar's over the ground, with a bar that fills up to 200 ft (60 m) */
    float agl = a->agl > 0 ? a->agl : 0, h = agl * (metric ? 1.0f : 3.281f);
    snprintf(buf, sizeof buf, "%d", h < 50 ? (int)lroundf(h) : (int)lroundf(h / 10) * 10);
    gfx_text(cx + 150, cy - 9, 17, C, buf);
    {
        float bx = cx + 136, b0 = cy + 45, b1 = cy - 45, f = fminf(agl / 60.0f, 1.0f);
        gfx_line(bx, b0, bx, b1, 1.0f, RGBA(110, 255, 140, 120));
        gfx_line(bx - 4, b0, bx + 4, b0, 1.0f, C);
        gfx_rect(bx - 3, b0 - (b0 - b1) * f, 6, (b0 - b1) * f, C);
    }
    snprintf(buf, sizeof buf, "%d", (int)lroundf((float)a->y * (metric ? 1.0f : 3.281f) / 10) * 10);
    gfx_text(cx + 150, cy - 40, 12, C, buf);
    /* vertical speed, a short arrow by the height */
    float vs = a->vs;
    if (fabsf(vs) > 0.3f) {
        float L = fminf(fabsf(vs) * 6, 50) * (vs > 0 ? -1 : 1);
        gfx_line(cx + 128, cy, cx + 128, cy + L, 2.0f, C);
    }
    /* the horizon: two bars that tilt and move with the helicopter */
    {
        float pitch = asinf(fmaxf(-1, fminf(1, a->rot[7]))), roll = atan2f(-a->rot[1], a->rot[4]);
        float ppx = (SCREEN_H * 0.5f) / tanf(G.view.fov_y * 0.5f) * 0.01745f;
        float hy = cy + pitch * 57.29578f * ppx, ca = cosf(roll), sa = sinf(roll);
        for (int sd = -1; sd <= 1; sd += 2) {
            float x0 = sd * 40, x1 = sd * 110;
            gfx_line(cx + x0 * ca, hy + x0 * sa, cx + x1 * ca, hy + x1 * sa, 1.6f, C);
        }
    }
    /* the velocity line: the drift over the ground, as seen from above (up = forward) */
    {
        float vr = a->vel[0] * a->rot[0] + a->vel[2] * a->rot[2];
        float fl = sqrtf(a->rot[6] * a->rot[6] + a->rot[8] * a->rot[8]);
        float vf = fl > 0 ? (a->vel[0] * a->rot[6] + a->vel[2] * a->rot[8]) / fl : 0;
        float gs = sqrtf(vr * vr + vf * vf);
        if (gs > 0.3f && gs < 30) {
            float k = 60.0f / 10.0f;   /* the line's full length (60 px) is 10 m/s (about 20 knots) */
            gfx_line(cx, cy, cx + vr * k, cy - vf * k, 2.0f, C);
            gfx_ring(cx + vr * k, cy - vf * k, 3, 1.2f, C);
        }
    }
    /* where the gun turret points, when it is in the view */
    if (weapons_armed()) {
        float az, el, sx, sy;
        weapons_turret(&az, &el);
        float r = sinf(az) * cosf(el), u = sinf(el), f = cosf(az) * cosf(el), d[3];
        for (int k = 0; k < 3; k++) d[k] = a->rot[k] * r + a->rot[3 + k] * u + a->rot[6 + k] * f;
        if (hud_dir(d[0], d[1], d[2], &sx, &sy)) {
            gfx_line(sx - 7, sy - 7, sx - 3, sy - 3, 1.4f, C); gfx_line(sx + 7, sy - 7, sx + 3, sy - 3, 1.4f, C);
            gfx_line(sx - 7, sy + 7, sx - 3, sy + 3, 1.4f, C); gfx_line(sx + 7, sy + 7, sx + 3, sy + 3, 1.4f, C);
        }
    }
    /* the bottom line: hover or height hold, warnings, and what the gunner is doing */
    int w = heli_warn();
    const char *mode = (w & HW_HOVER) ? "HOVER HOLD" : (w & HW_ALT_HOLD) ? "ALT HOLD" : NULL;
    if (mode) gfx_text_c(cx, cy + 52, 13, C, mode);
    const char *warn = (w & HW_LOW_RPM) ? "LOW ROTOR RPM" : (w & HW_TORQUE) ? "TORQUE LIMIT" : (w & HW_VRS) ? "SETTLING: MOVE FORWARD" :
                       (w & HW_HIGH_RPM) ? "ROTOR OVERSPEED" : NULL;
    if (warn && (int)(G.time_real * 3) % 2 == 0) gfx_text_c(cx, cy - 34, 16, RGBA(255, 120, 90, 240), warn);
    snprintf(buf, sizeof buf, "CPG %s", gunner_mode_name());
    gfx_text(cx - 200, cy + 52, 13, gunner_mode() == GN_HOLD ? RGBA(110, 255, 140, 150) : C, buf);
}

static void draw_hud(const Aircraft *a)
{
    if (a->type == PLANE_AH64) { if (panels_hud_on(a)) draw_ihadss(a); return; }
    if (!panels_hud_on(a)) return;   /* no AC power (a generator and an engine or the APU), no HUD */
    float bx, by;
    if (!hud_dir(a->rot[6], a->rot[7], a->rot[8], &bx, &by)) return;
    /* about 24 degrees wide, from 15 below the gun line to 7 above */
    float ppd = (SCREEN_H * 0.5f) / tanf(G.view.fov_y * 0.5f) * 0.01745f;  /* pixels per degree */
    Box b = {bx - 12 * ppd, by - 7 * ppd, bx + 12 * ppd, by + 15 * ppd};
    char buf[32];
    if (panels_get(SW_HUD_STBY)) {   /* standby: only the fixed cross to aim the gun by */
        gfx_line(bx - 12, by, bx + 12, by, 1.5f, HUD_GREEN);
        gfx_line(bx, by - 12, bx, by + 12, 1.5f, HUD_GREEN);
        gfx_text_c(bx, by + 18, 11, HUD_GREEN, "STBY");
        return;
    }
    /* pitch ladder every 5 degrees */
    for (int k = -18; k <= 18; k++) {
        float p = k * 5 * 0.017453f;
        float half = (k == 0 ? 9.0f : 4.0f) * 0.017453f, gap = (k == 0 ? 2.0f : 1.6f) * 0.017453f;
        float ax, ay, bx2, by2, cx, cy, dx, dy;
        float cp = cosf(p) > 0.2f ? cosf(p) : 0.2f;
        if (!hud_hp(a->heading - half / cp, p, &ax, &ay) || !hud_hp(a->heading - gap / cp, p, &bx2, &by2)) continue;
        if (!hud_hp(a->heading + gap / cp, p, &cx, &cy) || !hud_hp(a->heading + half / cp, p, &dx, &dy)) continue;
        if (k < 0) {   /* below the horizon: dashed */
            for (int s = 0; s < 3; s++) {
                float f0 = s / 3.0f, f1 = f0 + 0.2f;
                hud_seg(&b, ax + (bx2 - ax) * f0, ay + (by2 - ay) * f0, ax + (bx2 - ax) * f1, ay + (by2 - ay) * f1, 1.5f);
                hud_seg(&b, cx + (dx - cx) * f0, cy + (dy - cy) * f0, cx + (dx - cx) * f1, cy + (dy - cy) * f1, 1.5f);
            }
        } else {
            hud_seg(&b, ax, ay, bx2, by2, k == 0 ? 2.0f : 1.5f);
            hud_seg(&b, cx, cy, dx, dy, k == 0 ? 2.0f : 1.5f);
        }
        if (k != 0) {
            float tx = dx + (dx - cx) * 0.25f, ty = dy + (dy - cy) * 0.25f;
            if (tx > b.x0 && tx < b.x1 - 14 && ty > b.y0 + 4 && ty < b.y1 - 8) {
                snprintf(buf, sizeof buf, "%d", k * 5);
                gfx_text(tx + 2, ty - 6, 12, HUD_GREEN, buf);
            }
        }
    }
    /* gun cross (where the nose points) and the gun pipper just under it */
    gfx_line(bx - 8, by, bx + 8, by, 1.5f, HUD_GREEN);
    gfx_line(bx, by - 8, bx, by + 8, 1.5f, HUD_GREEN);
    if (!weapons_armed()) {   /* armed, the weapons draw a real gun pipper */
        float d = 0.035f, px, py;
        if (hud_dir(a->rot[6] - a->rot[3] * d, a->rot[7] - a->rot[4] * d, a->rot[8] - a->rot[5] * d, &px, &py)) {
            gfx_ring(px, py, 13, 1.5f, HUD_GREEN);
            gfx_circle(px, py, 1.8f, HUD_GREEN);
        }
    }
    /* flight path marker: where the jet is really going */
    float sp = sqrtf(a->vel[0] * a->vel[0] + a->vel[1] * a->vel[1] + a->vel[2] * a->vel[2]);
    if (sp > 15) {
        float fx, fy;
        if (hud_dir(a->vel[0] / sp, a->vel[1] / sp, a->vel[2] / sp, &fx, &fy)) {
            fx = fminf(fmaxf(fx, b.x0 + 12), b.x1 - 12);
            fy = fminf(fmaxf(fy, b.y0 + 12), b.y1 - 12);
            gfx_ring(fx, fy, 6, 1.5f, HUD_GREEN);
            gfx_line(fx - 15, fy, fx - 6, fy, 1.5f, HUD_GREEN);
            gfx_line(fx + 6, fy, fx + 15, fy, 1.5f, HUD_GREEN);
            gfx_line(fx, fy - 6, fx, fy - 11, 1.5f, HUD_GREEN);
        }
    }
    /* speed on the left, height on the right, heading tape at the top */
    int metric = G.set.units;
    snprintf(buf, sizeof buf, "%d", (int)lroundf(panels_ias(a) * (metric ? 3.6f : 1.944f)));
    gfx_text_r(b.x0 + 4, by - 8, 16, HUD_GREEN, buf);
    gfx_text_r(b.x0 + 4, by + 10, 11, HUD_GREEN, metric ? "KMH" : "KT");
    /* with the altitude source at RADAR: height over the ground, with an R after it */
    if (panels_get(SW_ALT_SCE)) snprintf(buf, sizeof buf, "%dR", (int)lroundf((a->agl > 0 ? a->agl : 0) * (metric ? 1.0f : 3.281f) / 10) * 10);
    else snprintf(buf, sizeof buf, "%d", (int)lroundf((float)a->y * (metric ? 1.0f : 3.281f) / 10) * 10);
    gfx_text(b.x1 - 4, by - 8, 16, HUD_GREEN, buf);
    snprintf(buf, sizeof buf, "%+d", (int)lroundf(a->vs * (metric ? 1.0f : 196.85f) / 10) * 10);
    gfx_text(b.x1 - 4, by + 10, 11, HUD_GREEN, buf);
    {
        float hd = a->heading * 57.29578f, top = b.y0 + 2;
        for (int d = (int)floorf(hd / 5) * 5 - 15; d <= (int)hd + 15; d += 5) {
            float x = bx + (d - hd) * ppd * 0.8f;
            if (x < b.x0 + 6 || x > b.x1 - 6) continue;
            gfx_line(x, top, x, top + (d % 10 == 0 ? 6 : 3), 1.2f, HUD_GREEN);
            if (d % 10 == 0) {
                snprintf(buf, sizeof buf, "%02d", ((d / 10) % 36 + 36) % 36);
                gfx_text_c(x, top + 7, 11, HUD_GREEN, buf);
            }
        }
        gfx_line(bx, top + 20, bx - 4, top + 26, 1.2f, HUD_GREEN);
        gfx_line(bx, top + 20, bx + 4, top + 26, 1.2f, HUD_GREEN);
    }
    /* power and the gear, in the bottom corners */
    snprintf(buf, sizeof buf, "THR %d", (int)lroundf(a->throttle * 100));
    gfx_text(b.x0 + 2, b.y1 - 14, 11, HUD_GREEN, buf);
    if (a->gear > 0.01f) gfx_text_r(b.x1 - 2, b.y1 - 14, 11, HUD_GREEN, a->gear > 0.99f ? "GEAR" : "GEAR ..");
    if (a->spd_brake > 0.05f) gfx_text_r(b.x1 - 2, b.y1 - 28, 11, HUD_GREEN, "SPD BRK");
    if (a->on_ground && a->brake_p > 0.1f) gfx_text_r(b.x1 - 2, b.y1 - (a->spd_brake > 0.05f ? 42 : 28), 11, HUD_GREEN, "BRAKES");
}

/* one sharp label, for the switch or lever in the middle of the view: look at a control to read
 * it, and the rest of the cockpit stays clear (a touched control still shows its name at the top) */
static void draw_cockpit_tags(const Aircraft *a)
{
    CockpitTag t[96];
    int n = cockpit_tags(a, t, 96);
    const float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f, reach = 64;
    int best = -1;
    float bd = reach * reach;
    for (int i = 0; i < n; i++) {
        float dx = t[i].x - cx, dy = t[i].y - cy, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    if (best < 0) return;
    const CockpitTag *g = &t[best];
    u32 c = g->state == 1 ? C_GOOD : g->state == 2 ? C_WARN : g->state == 3 ? C_BAD : RGB(215, 215, 220);
    float size = 13, w = gfx_text_width(size, g->text);
    float y = g->y + 16;
    if (y > SCREEN_H - 18) y = g->y - 32;
    gfx_ring(g->x, g->y, 9, 1.5f, RGBA(255, 255, 255, 140));
    gfx_rect(g->x - w / 2 - 4, y - 2, w + 8, 17, RGBA(0, 0, 0, 160));
    gfx_text_c(g->x, y, size, c, g->text);
}

static void hud_fly(void)
{
    const Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    char b1[48], b2[48], b3[48], buf[128];
    int level = G.set.hud;                 /* 0 full, 1 minimal, 2 off */
    int cockpit = view_in_cockpit();
    /* no oxygen up high (OXY switch, right console): the edges of the view go dark */
    float hyp = panels_hypoxia();
    if (hyp > 0.01f) {
        for (int k = 0; k < 6; k++) {
            float d = (k + 1) * 26 * hyp, al = 60 * hyp;
            gfx_rect(0, 0, SCREEN_W, d, RGBA(0, 0, 0, (int)al));
            gfx_rect(0, SCREEN_H - d, SCREEN_W, d, RGBA(0, 0, 0, (int)al));
            gfx_rect(0, d, d * 1.4f, SCREEN_H - 2 * d, RGBA(0, 0, 0, (int)al));
            gfx_rect(SCREEN_W - d * 1.4f, d, d * 1.4f, SCREEN_H - 2 * d, RGBA(0, 0, 0, (int)al));
        }
    }

    /* top left: autopilot, time, clock, weather */
    if (level < 2) {
        gfx_panel(10, 8, 548, level == 0 ? 52 : 30);
        if (a->type == PLANE_B1B) {
            int cp = b1b_copilot_flying();
            fmt_alt(b2, sizeof b2, cp || a->ap_on ? a->ap_alt : (float)a->y);
            fmt_speed(b1, sizeof b1, cp || a->ap_on ? a->ap_spd : a->ias);
            if (cp) {
                if (a->ap_mode == AP_NAV && a->ap_nav_valid) snprintf(buf, sizeof buf, "COPILOT FLYING  NAV  %s  %s", b2, b1);
                else snprintf(buf, sizeof buf, "COPILOT FLYING  HDG %03d  %s  %s", ((int)lroundf(a->ap_hdg * 57.29578f) + 360) % 360, b2, b1);
                gfx_text(22, 14, 16, C_GOOD, buf);
            } else if (a->ap_on) {
                if (a->ap_mode == AP_NAV && a->ap_nav_valid) snprintf(buf, sizeof buf, "PILOT FLYING  AUTOPILOT NAV  %s  %s", b2, b1);
                else snprintf(buf, sizeof buf, "PILOT FLYING  AP HDG %03d  %s  %s", ((int)lroundf(a->ap_hdg * 57.29578f) + 360) % 360, b2, b1);
                gfx_text(22, 14, 16, C_TEXT, buf);
            } else {
                gfx_text(22, 14, 16, C_TEXT, "PILOT FLYING  AUTOPILOT off  (triangle)");
            }
        } else if (a->ap_on) {
            fmt_alt(b2, sizeof b2, a->ap_alt);
            fmt_speed(b1, sizeof b1, a->ap_spd);
            if (a->ap_mode == AP_NAV && a->ap_nav_valid) snprintf(buf, sizeof buf, "AUTOPILOT  NAV  %s  %s", b2, b1);
            else snprintf(buf, sizeof buf, "AUTOPILOT  HDG %03d  %s  %s", ((int)lroundf(a->ap_hdg * 57.29578f) + 360) % 360, b2, b1);
            gfx_text(22, 14, 16, C_GOOD, buf);
        } else if (s->heli) {
            int hw = heli_warn();
            if (!G.set.assist) gfx_text(22, 14, 16, hw & HW_HOVER ? C_GOOD : C_DIM, hw & HW_HOVER ? "EASY FLYING  hover hold" : hw & HW_ALT_HOLD ? "EASY FLYING  height hold" : "EASY FLYING");
            else gfx_text(22, 14, 16, C_DIM, "FULL CONTROLS  (Settings > Gameplay)");
        } else {
            gfx_text(22, 14, 16, C_DIM, "AUTOPILOT off  (triangle)");
        }
        if (G.tc_idx > 0) {
            snprintf(buf, sizeof buf, "TIME x%d", (int)game_tc());
            gfx_text_r(546, 14, 16, C_WARN, buf);
        }
        if (level == 0) {
            float h = env_hour(&G.env);
            snprintf(buf, sizeof buf, "Day %d  %02d:%02d   %s   %s", day_shown(), (int)h, (int)((h - (int)h) * 60),
                     env_weather_name(&G.env, a->x, a->z), s->name);
            gfx_text(22, 36, 14, C_DIM, buf);
        }
    }

    /* outside the cockpit the instruments are on screen */
    if (!cockpit && level < 2) {
        gfx_panel(10, 66, 256, level == 0 ? 104 : 58);
        fmt_speed(b1, sizeof b1, a->ias);
        snprintf(buf, sizeof buf, "SPEED  %s", b1);
        gfx_text(22, 72, 20, a->ias < a->vs_stall * 1.1f && !a->on_ground && !s->heli ? C_BAD : C_TEXT, buf);
        fmt_alt(b2, sizeof b2, (float)a->y);
        snprintf(buf, sizeof buf, "HEIGHT %s", b2);
        gfx_text(22, 96, 20, C_TEXT, buf);
        if (level == 0) {
            fmt_vs(b3, sizeof b3, a->vs);
            snprintf(buf, sizeof buf, "CLIMB %s  HDG %03d", b3, ((int)lroundf(a->heading * 57.29578f) + 360) % 360);
            gfx_text(22, 122, 15, C_DIM, buf);
            fmt_alt(b2, sizeof b2, a->agl > 0 ? a->agl : 0);
            snprintf(buf, sizeof buf, "ABOVE GROUND %s", b2);
            gfx_text(22, 140, 15, C_DIM, buf);
        }
        float rx = SCREEN_W - 200;
        gfx_panel(rx, 52, 190, 104);
        if (s->heli) {   /* the Apache: torque, fuel, rotor speed */
            float ff = a->fuel / ac_fuel_max(a), tq = heli_torque();
            bar(rx + 12, 62, 16, 84, fminf(tq, 1.2f) / 1.2f, tq > 1.0f ? C_BAD : C_ACC);
            bar(rx + 36, 62, 16, 84, ff, ff < 0.1f ? C_BAD : ff < 0.25f ? C_WARN : C_GOOD);
            snprintf(buf, sizeof buf, "TORQUE %d%%", (int)lroundf(tq * 100));
            gfx_text(rx + 62, 60, 15, tq > 1.0f ? C_BAD : C_TEXT, buf);
            snprintf(buf, sizeof buf, "FUEL %d%%", (int)(ff * 100));
            gfx_text(rx + 62, 78, 15, ff < 0.1f ? C_BAD : C_TEXT, buf);
            snprintf(buf, sizeof buf, "ROTOR %d%%", (int)lroundf(heli_nr() * 100));
            gfx_text(rx + 62, 96, 15, heli_warn() & (HW_LOW_RPM | HW_HIGH_RPM) ? C_BAD : C_DIM, buf);
            snprintf(buf, sizeof buf, "COLL %d%%", (int)lroundf(heli_coll() * 100));
            gfx_text(rx + 62, 114, 15, C_DIM, buf);
            snprintf(buf, sizeof buf, "CPG %s", gunner_mode_name());
            gfx_text(rx + 62, 132, 15, gunner_mode() == GN_HOLD ? C_DIM : C_WARN, buf);
            if (a->park_brake) gfx_text_r(rx - 10, 62, 16, C_WARN, "PARK BRAKE");
        } else {
        bar(rx + 12, 62, 16, 84, a->throttle, C_ACC);
        float ff = a->fuel / ac_fuel_max(a);
        bar(rx + 36, 62, 16, 84, ff, ff < 0.1f ? C_BAD : ff < 0.25f ? C_WARN : C_GOOD);
        snprintf(buf, sizeof buf, "POWER %d%%", (int)(a->throttle * 100));
        gfx_text(rx + 62, 60, 15, C_TEXT, buf);
        snprintf(buf, sizeof buf, "FUEL %d%%", (int)(ff * 100));
        gfx_text(rx + 62, 78, 15, ff < 0.1f ? C_BAD : C_TEXT, buf);
        snprintf(buf, sizeof buf, "ENG L%d R%d", (int)(a->eng_n[0] * 100 + 0.5f), (int)(a->eng_n[1] * 100 + 0.5f));
        {
            float sz = 15, w = gfx_text_width(sz, buf);
            if (w > 122) sz *= 122 / w;
            gfx_text(rx + 62, 96, sz, C_DIM, buf);
        }
        snprintf(buf, sizeof buf, "FLAPS %s", a->flaps == 0 ? "UP" : a->flaps == 1 ? "MVR" : "DOWN");
        gfx_text(rx + 62, 114, 15, a->flaps ? C_WARN : C_DIM, buf);
        const char *gear = !s->retract ? "GEAR FIXED" : a->gear > 0.99f ? "GEAR DOWN" : a->gear < 0.01f ? "GEAR UP" : "GEAR ...";
        gfx_text(rx + 62, 132, 15, a->gear > 0.99f ? C_GOOD : C_WARN, gear);
        if (a->park_brake) gfx_text_r(rx - 10, 62, 16, C_WARN, "PARK BRAKE");
        else if (a->brake_p > 0.1f && a->on_ground) gfx_text_r(rx - 10, 62, 16, C_WARN, "BRAKES");
        else if (a->spd_brake > 0.05f) gfx_text_r(rx - 10, 62, 16, C_WARN, "SPEED BRAKES");
        }
    } else if (cockpit && level < 2 && a->park_brake) {
        gfx_text_r(SCREEN_W - 12, 122, 16, C_WARN, "PARK BRAKE");   /* under the weapons panel */
    }
    /* the pod's live picture is up: the 3D view is the pod's, so the HUD's marks would be in the wrong
     * places (the zoomed screen covers the rest anyway) */
    int pod_live = cockpit && cockpit_tgp_live(NULL, NULL, NULL);
    if (cockpit && !pod_live) {
        draw_hud(a);
        hmcs_draw();
        if (cockpit_mfd_zoomed() < 0 && level < 2 && G.look_pitch < 0.5f) draw_cockpit_tags(a);
    }
    /* the next step of the engine start, while the jet is cold */
    if (level < 2 && G.set.assist == 0 && !training_active()) {
        const char *h = game_start_hint();
        if (h) {
            float w = gfx_text_width(16, h) + 28;
            gfx_rect(SCREEN_W / 2 - w / 2, 68, w, 28, RGBA(10, 30, 16, 210));
            gfx_frame(SCREEN_W / 2 - w / 2, 68, w, 28, 1.5f, C_GOOD);
            gfx_text_c(SCREEN_W / 2, 74, 16, C_GOOD, h);
        }
    }

    /* the cockpit control under the finger, or the camera's name */
    const char *lab = cockpit ? cockpit_label(a) : NULL;
    if (lab) prompt_box(lab);
    else if (G.cam_msg_t > 0) {
        snprintf(buf, sizeof buf, "Camera: %s", game_cam_name(G.cam));
        prompt_box(buf);
    }


    /* bottom: nearest airport (not over the cockpit panel) */
    if (!cockpit && level == 0) {
        Airport ap;
        if (airport_nearest(a->x, a->z, 2, &ap)) {
            char d[32], b[8];
            double dist = world_dist(a->x, a->z, ap.x, ap.z);
            fmt_dist(d, sizeof d, dist);
            fmt_bearing(b, sizeof b, a->x, a->z, ap.x, ap.z);
            int here = dist < ap.len / 2 + 500;
            if (here) snprintf(buf, sizeof buf, "AT %s %s  %s", ap.code, ap.name, airport_size_name(ap.size));
            else snprintf(buf, sizeof buf, "%s %s  %s %s  %s", ap.code, ap.name, b, d, airport_size_name(ap.size));
            gfx_panel(10, SCREEN_H - 48, 540, 38);
            gfx_text(22, SCREEN_H - 38, 16, here ? C_GOOD : C_TEXT, buf);
        }
    }
    if (!pod_live) {
        weapons_hud(cockpit, level);
        campaign_hud(cockpit);
    }
    /* a zoomed side screen goes over the HUD's symbols, and the warnings over it */
    if (cockpit && cockpit_mfd_zoomed() >= 0) cockpit_mfd_draw_zoom(a);
    training_hud(cockpit);
    tower_draw(cockpit);
    radio_draw(cockpit);
    crew_hud(cockpit);
    tanker_hud(cockpit);
    carrier_hud(cockpit);
    float blink = fmodf(G.time_real, 0.6f) < 0.35f;
    if (a->stall && blink) gfx_text_c(SCREEN_W / 2, 170, 34, C_BAD, "STALL - NOSE DOWN");
    else if (!a->on_ground && a->vs < -4 && a->agl + a->vs * 6 < 0 && blink && !(a->gear > 0.9f && a->vs > -s->crash_vs && a->ias < s->vr * 1.6f))
        gfx_text_c(SCREEN_W / 2, 170, 34, C_BAD, "PULL UP");
    else if (!a->engine_on && !a->on_ground && blink) gfx_text_c(SCREEN_W / 2, 170, 30, C_BAD, "NO ENGINE - GLIDE");
    draw_buttons();
    if (G.set.show_fps) { snprintf(buf, sizeof buf, "%d fps  %.1f ms  3D %.1f  %s", (int)(G.fps + 0.5f), G.work_ms, G.d3_ms, r3d_mode()); gfx_text_r(SCREEN_W - 12, 164, 14, C_DIM, buf); }
}

static void hud_walk(void)
{
    char buf[96];
    Airport ap;
    if (airport_at(G.walk_x, G.walk_z, &ap)) {
        gfx_panel(10, 8, 420, 52);
        gfx_text(22, 14, 20, C_TEXT, ap.name);
        snprintf(buf, sizeof buf, "%s  %s", ap.code, airport_size_name(ap.size));
        gfx_text(22, 38, 15, C_DIM, buf);
    }
    float h = env_hour(&G.env);
    snprintf(buf, sizeof buf, "Day %d  %02d:%02d  %s", day_shown(), (int)h, (int)((h - (int)h) * 60), env_weather_name(&G.env, G.walk_x, G.walk_z));
    gfx_panel(SCREEN_W - 330, 52, 320, 30);
    gfx_text(SCREEN_W - 318, 58, 15, C_DIM, buf);
    prompt_box(G.walk_prompt);
    gfx_text(14, SCREEN_H - 26, 14, RGBA(255, 255, 255, 170), "Move: left stick   Look: right stick   Run: hold R   Jump: circle   Use: X");
    draw_buttons();
}

/* driving the base car: the speed, the gear, what the buttons do */
static void hud_drive(void)
{
    char buf[96];
    Airport ap;
    if (airport_at(G.walk_x, G.walk_z, &ap)) {
        gfx_panel(10, 8, 420, 52);
        gfx_text(22, 14, 20, C_TEXT, ap.name);
        double al, ac, sq[4];
        airport_local(&ap, G.walk_x, G.walk_z, &al, &ac);
        int base = 0;
        if (airport_has_base(&ap)) {
            airport_base_square(&ap, sq);
            base = al > sq[0] - 20 && al < sq[1] + 20 && ac > sq[2] - 20;
        }
        gfx_text(22, 38, 15, C_DIM, base ? "Main base" : ac > airport_apron_far(&ap) ? "Base road" : "Flight line");
    }
    float v = G.car_speed;
    int kmh = (int)(fabsf(v) * 3.6f + 0.5f);
    gfx_panel(SCREEN_W / 2 - 90, SCREEN_H - 92, 180, 56);
    if (G.set.units) snprintf(buf, sizeof buf, "%d km/h", kmh);
    else snprintf(buf, sizeof buf, "%d mph", (int)(fabsf(v) * 2.237f + 0.5f));
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 86, 26, C_TEXT, buf);
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 56, 14, v < -0.3f ? C_WARN : C_DIM, v < -0.3f ? "REVERSE" : G.car_lights ? "LIGHTS ON" : "DRIVE");
    if (fabsf(v) < 3) prompt_box("X: Get out");
    gfx_text(14, SCREEN_H - 26, 14, RGBA(255, 255, 255, 170), "Drive: R   Brake, reverse: L   Steer: left stick   Camera: triangle   Lights: square");
    draw_buttons();
}

static void hud_cabin(void)
{
    const Aircraft *a = &G.ac;
    char b1[32], b2[32], buf[96];
    gfx_panel(10, 8, 548, 52);
    fmt_alt(b2, sizeof b2, (float)a->y);
    fmt_speed(b1, sizeof b1, a->ias);
    if (a->type == PLANE_B1B) {
        int cp = b1b_copilot_flying();
        snprintf(buf, sizeof buf, "%s  %s   %s", b2, b1, cp ? "COPILOT FLYING" : a->ap_on ? "PILOT FLYING  AUTOPILOT ON" : "PILOT FLYING  AUTOPILOT OFF!");
        gfx_text(22, 14, 18, cp ? C_GOOD : a->ap_on ? C_TEXT : C_BAD, buf);
        snprintf(buf, sizeof buf, "Fuel %d%%   %s%s", (int)(a->fuel / ac_fuel_max(a) * 100), env_weather_name(&G.env, a->x, a->z),
                 G.tc_idx ? "" : cp ? "   TIME: speed up" : "   TIME: copilot flying only");
    } else {
        snprintf(buf, sizeof buf, "%s  %s   %s", b2, b1, a->ap_on ? "AUTOPILOT ON" : "AUTOPILOT OFF!");
        gfx_text(22, 14, 18, a->ap_on ? C_TEXT : C_BAD, buf);
        snprintf(buf, sizeof buf, "Fuel %d%%   %s%s", (int)(a->fuel / ac_fuel_max(a) * 100), env_weather_name(&G.env, a->x, a->z),
                 G.tc_idx ? "" : "   SELECT: speed up time");
    }
    gfx_text(22, 38, 15, C_DIM, buf);
    if (G.tc_idx > 0) { snprintf(buf, sizeof buf, "TIME x%d", (int)game_tc()); gfx_text_r(546, 38, 15, C_WARN, buf); }
    prompt_box(G.walk_prompt);
    draw_buttons();
}

static void hud_board(void)
{
    static const char *STEP[] = {"Walking to the ladder", "Opening the boarding ladder", "Climbing up",
                                 "Climbing into the cockpit", "Strapping in", "Strapped in"};
    int ph = G.board_phase;
    if (ph < 0 || ph > B_SETTLE) ph = 0;
    const char *t = STEP[ph];
    if (!game_board_has_ladder() && ph == B_APPROACH) t = "Walking to the door";
    if (G.ac.type == PLANE_F18 && ph == B_STEPIN) t = "Along the LEX and into the cockpit";
    float w = gfx_text_width(20, t) + 40;
    /* in the seat you look down at your lap, so the caption moves to the top */
    float y = ph >= B_STRAP ? 14 : SCREEN_H - 70;
    gfx_rect(SCREEN_W / 2 - w / 2, y, w, 36, RGBA(8, 14, 24, 190));
    gfx_text_c(SCREEN_W / 2, y + 8, 20, C_TEXT, t);
    gfx_text_r(SCREEN_W - 14, SCREEN_H - 24, 14, RGBA(255, 255, 255, 170), "Circle: skip");
}

void ui_hud(void)
{
    switch (G.mode) {
    case M_FLY: hud_fly(); break;
    case M_WALK: hud_walk(); break;
    case M_DRIVE: hud_drive(); break;
    case M_BOARD: hud_board(); break;
    case M_CABIN: hud_cabin(); break;
    case M_EJECT: eject_hud(); break;
    default: break;
    }
    if (G.mode == M_WALK) eject_hud();
    /* in the cockpit the messages go under the box with the touched control's name (or the camera's) */
    float ty0, ty1;
    int tbox = training_box(&ty0, &ty1);   /* the lesson's box: the messages go around it */
    if (G.mode == M_FLY && view_in_cockpit() && cockpit_mfd_zoomed() >= 0) draw_toasts(tbox ? ty0 - 34 : SCREEN_H - 40, -32);
    else if (G.mode == M_FLY && view_in_cockpit()) {
        float ty = cockpit_label(&G.ac) || G.cam_msg_t > 0 ? 156 : 104;
        if (tbox && ty < ty1 + 6) ty = ty1 + 6;
        draw_toasts(ty, 32);
    }
    else if (G.mode == M_FLY || G.mode == M_WALK || G.mode == M_CABIN || G.mode == M_DRIVE || G.mode == M_EJECT) draw_toasts(SCREEN_H - 134, -32);
}

/* ------------------------------------------------------------------ menus */

static int settings_from = M_TITLE;
static int help_from = M_TITLE;

int ui_in_title_menus(void)
{
    return G.mode == M_TITLE || G.mode == M_CONFIRM_NEW ||
           (G.mode == M_SETTINGS && settings_from == M_TITLE) || (G.mode == M_HELP && help_from == M_TITLE);
}

typedef struct { int id; char label[64]; int enabled; } Item;

static void menu_box(float x, float y, float w, float h, const char *title)
{
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 110));
    gfx_panel(x, y, w, h);
    gfx_rect(x, y, w, 40, RGBA(30, 70, 110, 200));
    gfx_text(x + 18, y + 9, 22, C_TEXT, title);
}

static void draw_items(const Item *it, int n, int cursor, float x, float y, float w, float rowh)
{
    for (int i = 0; i < n; i++) {
        float ry = y + i * rowh;
        if (i == cursor) gfx_rect(x, ry, w, rowh - 4, RGBA(80, 160, 230, 110));
        gfx_text(x + 14, ry + (rowh - 4) / 2 - 10, 20, it[i].enabled ? C_TEXT : RGBA(140, 150, 160, 160), it[i].label);
    }
}

static int move_cursor(const Input *in, int cur, int n)
{
    if (n <= 0) return 0;
    int before = cur;
    static float hold = 0;
    if (in->pressed & BTN_UP) cur--;
    if (in->pressed & BTN_DOWN) cur++;
    if (in->ly < -0.6f || in->ly > 0.6f) {
        hold += 1.0f / 60.0f;
        if (hold > 0.18f) { cur += in->ly < 0 ? -1 : 1; hold = 0; }
    } else hold = 0.2f;
    if (in->tapped) {
        /* rows start at y = 150 with 44 px each in the standard menus */
        (void)0;
    }
    if (cur < 0) cur = n - 1;
    if (cur >= n) cur = 0;
    if (cur != before) audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f);
    return cur;
}

/* ---- title ---- */

enum { T_CONTINUE, T_NEW, T_MAP, T_TRAIN, T_FREE, T_CARRIER, T_APACHE, T_B1B, T_SETTINGS, T_HELP };

/* the main menu: rows from TITLE_Y, TITLE_RH apart */
#define TITLE_Y 148
#define TITLE_RH 30

static int title_items(Item *it, const char **about)
{
    int n = 0;
    #define ADD(ID, TXT, ABOUT) do { it[n].id = ID; strcpy(it[n].label, TXT); it[n].enabled = 1; about[n++] = ABOUT; } while (0)
    static char cont[80], map[64];
    int sm = G.has_save ? game_save_map() : -1;
    snprintf(cont, sizeof cont, "Back to the war on %s, where you left it", world_map_name(sm < 0 ? 0 : sm));
    snprintf(map, sizeof map, "Map:  <  %s  >", world_map_name(G.set.map));
    if (G.has_save) ADD(T_CONTINUE, "Continue campaign", cont);
    ADD(T_NEW, G.has_save ? "New campaign" : "Campaign", "A new war on the map below: start the jet at the main base");
    ADD(T_MAP, map, world_map_about(G.set.map));
    ADD(T_TRAIN, "Training", "Lessons from start-up to bombing, step by step");
    ADD(T_FREE, "Free flight", "In the air near the base, no war, nothing saved");
    ADD(T_CARRIER, "Carrier (F/A-18E)", "The Super Hornet on a supercarrier off Gull Coast: catapult off, land on the wires");
    ADD(T_APACHE, "Apache (AH-64D)", "The attack helicopter, with an AI gunner up front, at the main base");
    ADD(T_B1B, "B-1B Lancer", "The heavy swing-wing bomber: four engines, a walk-in cockpit and a weapon bay, at the main base");
    ADD(T_SETTINGS, "Settings", "Graphics, gameplay, buttons, test log");
    ADD(T_HELP, "Controls", "What every button and touch does");
    #undef ADD
    return n;
}

static void title_draw(void)
{
    gfx_rect_vgrad(0, 0, SCREEN_W, 170, RGBA(0, 0, 0, 150), RGBA(0, 0, 0, 0));
    gfx_text_c(SCREEN_W / 2, 26, 64, RGB(255, 255, 255), "WARTHOG");
#ifdef WARTHOG_PC
    gfx_text_c(SCREEN_W / 2, 98, 22, RGB(200, 230, 255), "an A-10 flight sim for PC");
#else
    gfx_text_c(SCREEN_W / 2, 98, 22, RGB(200, 230, 255), "an A-10 flight sim for PS Vita");
#endif
    Item it[10];
    const char *about[10];
    int n = title_items(it, about);
    gfx_panel(SCREEN_W / 2 - 200, TITLE_Y - 10, 400, n * TITLE_RH + 20);
    draw_items(it, n, G.title_cursor, SCREEN_W / 2 - 190, TITLE_Y, 380, TITLE_RH);
    if (G.title_cursor >= 0 && G.title_cursor < n) {
        float y = TITLE_Y + n * TITLE_RH + 16;
        float w = gfx_text_width(16, about[G.title_cursor]) + 30;
        gfx_rect(SCREEN_W / 2 - w / 2, y, w, 30, RGBA(8, 14, 24, 170));
        gfx_text_c(SCREEN_W / 2, y + 6, 16, RGB(200, 225, 245), about[G.title_cursor]);
    }
#ifdef WARTHOG_PC
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 30, 14, RGBA(255, 255, 255, 170), "Enter or click: choose   up/down: move   v" GAME_VERSION);
#else
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 30, 14, RGBA(255, 255, 255, 170), "X or tap: choose   up/down: move   v" GAME_VERSION);
#endif
}

static int train_from_title;   /* the lesson list was opened from the main menu: O goes back there */

static void title_input(const Input *in)
{
    Item it[10];
    const char *about[10];
    int n = title_items(it, about);
    G.title_cursor = move_cursor(in, G.title_cursor, n);
    /* the Map row: left/right (or a tap on its left or right half) picks the map */
    if (G.title_cursor >= 0 && G.title_cursor < n && it[G.title_cursor].id == T_MAP && (in->pressed & (BTN_LEFT | BTN_RIGHT))) {
        game_title_map(G.set.map + ((in->pressed & BTN_LEFT) ? -1 : 1));
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.1f);
        return;
    }
    if (in->tapped) {
        for (int i = 0; i < n; i++) if (in->ty >= TITLE_Y + i * TITLE_RH && in->ty < TITLE_Y + (i + 1) * TITLE_RH && fabsf(in->tx - SCREEN_W / 2) < 200) {
            G.title_cursor = i;
            if (it[i].id == T_MAP) { game_title_map(G.set.map + (in->tx < SCREEN_W / 2 ? -1 : 1)); audio_play(SND_CLICK_BUTTON, 0.6f, 1.1f); return; }
            goto choose;
        }
    }
    if (!(in->pressed & BTN_CROSS)) return;
choose:
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
    switch (it[G.title_cursor].id) {
    case T_CONTINUE: if (!game_load()) toast(C_BAD, "Couldn't load your save"); break;
    case T_NEW: if (G.has_save) { G.mode = M_CONFIRM_NEW; G.cursor = 1; } else game_new(); break;
    case T_MAP: game_title_map(G.set.map + 1); break;
    case T_TRAIN: game_practice(PR_TRAIN); train_from_title = 1; break;
    case T_FREE: game_practice(PR_FREE); break;
    case T_CARRIER: game_practice(PR_CARRIER); break;
    case T_APACHE: game_practice(PR_APACHE); break;
    case T_B1B: game_practice(PR_B1B); break;
    case T_SETTINGS: ui_settings_open(M_TITLE); break;
    case T_HELP: help_from = M_TITLE; G.mode = M_HELP; break;
    }
}

/* the main menu row with this label (-1 if it isn't there), for the tests */
int ui_title_row(const char *label)
{
    Item it[10];
    const char *about[10];
    int n = title_items(it, about);
    for (int i = 0; i < n; i++) if (strcmp(it[i].label, label) == 0) return i;
    return -1;
}

/* ---- pause ---- */

static void loadout_open(int from_brief);

enum { P_RESUME, P_MISSIONS, P_ABORT, P_AUTOSTART, P_FUEL, P_LOADOUT, P_WALK, P_MAP, P_SETTINGS, P_HELP, P_SAVE, P_TITLE, P_EJECT, P_PICKUP, P_NEWJET, P_MIGS, P_TRAIN, P_TRAIN_STOP, P_FIX, P_REPLAY, P_TARGETS, P_SABOTAGE };

static int pause_items(Item *it)
{
    int n = 0;
    Airport ap;
    int at = game_at_airport(&ap);
    #define ADD(ID, TXT, EN) do { it[n].id = ID; snprintf(it[n].label, sizeof it[n].label, "%s", TXT); it[n++].enabled = EN; } while (0)
    ADD(P_RESUME, "Resume", 1);
    if (G.back_mode == M_FLY && CAMP.state == CS_NONE && G.ac.on_ground && !G.ac.crashed && campaign_at_base() && !training_active() && !G.practice)
        ADD(P_MISSIONS, "Missions", 1);
    if (G.back_mode == M_FLY && CAMP.state == CS_NONE && G.ac.on_ground && !G.ac.crashed && campaign_at_base() && !training_active() && !G.practice)
        ADD(P_TARGETS, "Campaign targets", 1);
    if (G.back_mode == M_FLY && G.ac.on_ground && !G.ac.crashed && !G.practice && war_sabotage_near(G.ac.x, G.ac.z) >= 0)
        ADD(P_SABOTAGE, "Sabotage supply line", 1);
    if (G.back_mode == M_FLY && CAMP.state == CS_NONE && G.ac.on_ground && !G.ac.crashed && replay_available() && !training_active())
        ADD(P_REPLAY, "Watch the last sortie", 1);
    if (training_active()) ADD(P_TRAIN_STOP, "Stop this lesson", 1);
    if (G.back_mode == M_FLY && CAMP.state == CS_NONE && !G.ac.crashed && G.ac.type == PLANE_A10 && !eject_active())
        ADD(P_TRAIN, "Training lessons", 1);
    if (CAMP.state == CS_ACTIVE || CAMP.state == CS_DONE || CAMP.state == CS_LOST) ADD(P_ABORT, "End this sortie", 1);
    if (G.back_mode == M_FLY && G.ac.on_ground && !G.ac.crashed && !(G.ac.eng_state[0] == SYS_RUN && G.ac.eng_state[1] == SYS_RUN))
        ADD(P_AUTOSTART, "Start the engines for me", 1);
    if (at && G.back_mode == M_FLY && G.ac.on_ground) ADD(P_FUEL, "Refuel", 1);
    if (at && G.back_mode == M_FLY && G.ac.on_ground && (G.ac.type == PLANE_A10 || G.ac.type == PLANE_F18 || G.ac.type == PLANE_AH64 || G.ac.type == PLANE_B1B)) ADD(P_LOADOUT, "Load weapons", 1);
    if (at && G.back_mode == M_FLY && G.ac.on_ground && crew_jet_hurt() && !(crew_jobs() & CREW_FIX)) ADD(P_FIX, "Fix the jet", 1);
    if (G.back_mode == M_FLY && game_can_walk()) ADD(P_WALK, G.ac.on_ground ? "Get out and walk" : "Walk around the cabin", 1);
    if ((G.back_mode == M_WALK || G.back_mode == M_CABIN || G.back_mode == M_DRIVE) && !G.ac.crashed && !eject_active()) ADD(P_WALK, "Back to the cockpit", 1);
    if (eject_down()) ADD(P_PICKUP, "Get picked up now", 1);
    else if ((G.back_mode == M_WALK || G.back_mode == M_DRIVE) && G.ac.crashed && !eject_active()) ADD(P_NEWJET, "New jet at the base", 1);
    if (G.back_mode == M_FLY && !G.ac.on_ground && !G.ac.crashed && G.ac.type == PLANE_A10 && !eject_active()) ADD(P_EJECT, "Eject!", 1);
    if (G.back_mode == M_FLY && !G.ac.on_ground && !G.ac.crashed && !eject_active() && !migs_alive())
        if (!training_active()) ADD(P_MIGS, "Practice: MiGs attack", 1);
    ADD(P_MAP, "World map", 1);
    ADD(P_SETTINGS, "Settings", 1);
    ADD(P_HELP, "Controls", 1);
    if (!G.practice) ADD(P_SAVE, "Save game", !G.ac.crashed && !eject_active());
    ADD(P_TITLE, G.practice ? "Quit to main menu" : "Save and quit to main menu", 1);
    #undef ADD
    return n;
}

/* the label of pause menu line i ("" past the end), for the tests */
const char *ui_pause_label(int i)
{
    static Item it[24];
    int n = pause_items(it);
    return i >= 0 && i < n ? it[i].label : "";
}

/* the pause menu's line height: 40, less when there are many lines, so it fits the screen */
static float pause_row(int n) { float r = (SCREEN_H - 70) / (float)(n > 0 ? n : 1); return r < 40 ? r : 40; }

static void pause_draw(void)
{
    Item it[24];
    int n = pause_items(it);
    float rh = pause_row(n), h = 60 + n * rh;
    menu_box(SCREEN_W / 2 - 200, SCREEN_H / 2 - h / 2, 400, h, "Paused");
    draw_items(it, n, G.cursor, SCREEN_W / 2 - 190, SCREEN_H / 2 - h / 2 + 50, 380, rh);
}

static void pause_input(const Input *in)
{
    Item it[24];
    int n = pause_items(it);
    G.cursor = move_cursor(in, G.cursor, n);
    if ((in->pressed & (BTN_CIRCLE | BTN_START))) { G.mode = G.back_mode; return; }
    float rh = pause_row(n), h = 60 + n * rh, top = SCREEN_H / 2 - h / 2 + 50;
    int chosen = -1;
    if (in->tapped) for (int i = 0; i < n; i++) if (in->ty >= top + i * rh && in->ty < top + i * rh + rh && fabsf(in->tx - SCREEN_W / 2) < 200) chosen = i;
    if (in->pressed & BTN_CROSS) chosen = G.cursor;
    if (chosen < 0) return;
    G.cursor = chosen;
    switch (it[chosen].id) {
    case P_RESUME: G.mode = G.back_mode; break;
    case P_AUTOSTART: G.mode = G.back_mode; game_autostart(); break;
    case P_FUEL: game_refuel(1.0f); G.mode = G.back_mode; break;
    case P_MISSIONS:
        G.mode = M_BRIEF; G.cursor2 = 0;
        for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;   /* the briefing has the screen */
        break;
    case P_ABORT: campaign_abort(); G.mode = G.back_mode; break;
    case P_TARGETS: G.mode = M_TARGETS; G.cursor2 = 0; break;
    case P_SABOTAGE: {
        int ri = war_sabotage_near(G.ac.x, G.ac.z);
        char wm[96];
        if (war_sabotage(ri, wm, sizeof wm)) toast(C_GOOD, "%s", wm);
        G.mode = G.back_mode;
        break;
    }
    case P_LOADOUT: loadout_open(0); break;
    case P_FIX:
        if (G.set.crew && crew_start(CREW_FIX, NULL, 0)) toast(C_GOOD, "The crew chief is on the way to look at the jet");
        else { weapons_repair(); toast(C_GOOD, "The ground crew fixed the jet"); }
        G.mode = G.back_mode;
        break;
    case P_WALK:
        if (G.back_mode == M_WALK || G.back_mode == M_CABIN || G.back_mode == M_DRIVE) game_back_to_cockpit();
        else game_start_walk();
        break;
    case P_MAP: here_pos(&G.map_cx, &G.map_cz); G.map_page = 0; G.mode = M_MAP; break;
    case P_SETTINGS: ui_settings_open(M_PAUSE); break;
    case P_HELP: help_from = M_PAUSE; G.mode = M_HELP; break;
    case P_SAVE: game_save(); toast(C_GOOD, "Game saved"); G.mode = G.back_mode; break;
    case P_TITLE: game_enter_title(); break;
    case P_EJECT: G.mode = G.back_mode; eject_start(); break;
    case P_PICKUP: eject_board(); break;
    case P_NEWJET: game_recover(); break;
    case P_MIGS: G.mode = G.back_mode; migs_practice(); break;
    case P_TRAIN: train_from_title = 0; G.mode = M_TRAIN; G.cursor2 = training_lesson() >= 0 ? training_lesson() : 0; break;
    case P_REPLAY: replay_play(M_PAUSE); break;
    case P_TRAIN_STOP: training_stop(); G.mode = G.back_mode; toast(C_DIM, "Lesson stopped"); break;
    }
}

/* ---- training lessons ---- */

/* draw s in lines no wider than w; returns how many lines */
static int text_wrap(float x, float y, float size, float w, u32 col, const char *s)
{
    char line[128];
    int lines = 0;
    while (*s) {
        int n = 0, cut = 0;
        while (s[n] && n < 126) {
            if (s[n] == ' ') {
                memcpy(line, s, n); line[n] = 0;
                if (gfx_text_width(size, line) > w && cut) break;
                cut = n;
            }
            n++;
        }
        if (!s[n]) { memcpy(line, s, n); line[n] = 0; if (gfx_text_width(size, line) > w && cut) n = cut; }
        else if (cut) n = cut;
        memcpy(line, s, n); line[n] = 0;
        gfx_text(x, y + lines * (size + 6), size, col, line);
        lines++;
        s += n;
        while (*s == ' ') s++;
    }
    return lines;
}

#define TR_X 50
#define TR_Y 66
#define TR_RH 50
#define TR_W 400

static void train_draw(void)
{
    char buf[96];
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Training lessons");
    int passed = 0;
    for (int i = 0; i < TRAIN_LESSONS; i++) passed += training_passed(i);
    snprintf(buf, sizeof buf, "%d of %d passed", passed, TRAIN_LESSONS);
    gfx_text_r(SCREEN_W - 50, 24, 15, passed == TRAIN_LESSONS ? C_GOOD : C_DIM, buf);
    for (int i = 0; i < TRAIN_LESSONS; i++) {
        float y = TR_Y + i * TR_RH;
        gfx_rect(TR_X, y, TR_W, TR_RH - 6, i == G.cursor2 ? RGBA(80, 160, 230, 110) : RGBA(255, 255, 255, 18));
        snprintf(buf, sizeof buf, "%d. %s", i + 1, training_name(i));
        gfx_text(TR_X + 14, y + 13, 20, C_TEXT, buf);
        if (training_passed(i)) gfx_text_r(TR_X + TR_W - 12, y + 16, 15, C_GOOD, "PASSED");
        else if (training_lesson() == i) gfx_text_r(TR_X + TR_W - 12, y + 16, 15, C_WARN, "FLYING");
    }
    int c = G.cursor2;
    float px = TR_X + TR_W + 20, pw = SCREEN_W - 50 - px;
    gfx_panel(px, TR_Y, pw, 300);
    gfx_text(px + 16, TR_Y + 12, 22, C_ACC, training_name(c));
    text_wrap(px + 16, TR_Y + 52, 17, pw - 32, C_TEXT, training_about(c));
    text_wrap(px + 16, TR_Y + 150, 14, pw - 32, C_DIM, "The jet is put in place for you. Steps show at the top of the screen and move on by themselves when you do them.");
    gfx_rect(px, TR_Y + 320, pw, 46, RGBA(80, 160, 230, 110));
    gfx_text_c(px + pw / 2, TR_Y + 332, 20, C_TEXT, training_lesson() == c ? "Start this lesson again" : "Start this lesson");
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 15, C_DIM, "up/down: choose   X: start   O: back");
}

static void train_input(const Input *in)
{
    G.cursor2 = move_cursor(in, G.cursor2, TRAIN_LESSONS);
    int go = (in->pressed & BTN_CROSS) != 0;
    if (in->tapped) {
        float px = TR_X + TR_W + 20;
        for (int i = 0; i < TRAIN_LESSONS; i++)
            if (in->tx > TR_X && in->tx < TR_X + TR_W && in->ty >= TR_Y + i * TR_RH && in->ty < TR_Y + (i + 1) * TR_RH) {
                if (G.cursor2 == i) go = 1;
                G.cursor2 = i;
            }
        if (in->tx > px && in->ty > TR_Y + 320 && in->ty < TR_Y + 366) go = 1;
    }
    if (go) {
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
        train_from_title = 0;
        training_start(G.cursor2);
        return;
    }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) {
        if (train_from_title) { train_from_title = 0; game_enter_title(); return; }
        G.mode = M_PAUSE; G.cursor = 0;
    }
}

/* the screens below can be opened from the pause menu or while walking; O goes back */
static void back_from_sub(void)
{
    if (G.back_mode == M_WALK) G.mode = M_WALK;
    else { G.mode = M_PAUSE; }
}

/* ---- jobs ---- */

static const char *kind_name(int k) { return k == JOB_PAX ? "Passengers" : k == JOB_MAIL ? "Mail" : "Cargo"; }

static void jobs_draw(void)
{
    menu_box(40, 30, SCREEN_W - 80, SCREEN_H - 60, "Job board");
    Airport ap;
    char buf[160], d[32], m[32];
    if (game_at_airport(&ap)) { snprintf(buf, sizeof buf, "%s  -  %s", ap.code, ap.name); gfx_text_r(SCREEN_W - 60, 39, 16, C_DIM, buf); }
    float y = 80;
    if (G.job.active) {
        snprintf(buf, sizeof buf, "Current job: %s to %s %s (%.0f km). Triangle: cancel it.", kind_name(G.job.kind), G.job.to_code, G.job.to_name, G.job.dist_km);
        gfx_text(60, y, 16, C_WARN, buf);
        y += 26;
    }
    if (G.board_n == 0) gfx_text(60, y + 10, 18, C_DIM, "No jobs here today. Try another airport or come back tomorrow.");
    for (int i = 0; i < G.board_n; i++) {
        const Job *j = &G.board[i];
        float ry = y + i * 60;
        if (i == G.cursor2) gfx_rect(50, ry - 2, SCREEN_W - 100, 56, RGBA(80, 160, 230, 100));
        char load[48], why[48];
        if (j->kind == JOB_PAX) snprintf(load, sizeof load, "%d passenger%s", j->pax, j->pax == 1 ? "" : "s");
        else snprintf(load, sizeof load, "%d kg %s", (int)j->cargo_kg, j->kind == JOB_MAIL ? "of mail" : "of cargo");
        fmt_dist(d, sizeof d, j->dist_km * 1000.0);
        fmt_money(m, sizeof m, j->reward);
        char brg[8];
        fmt_bearing(brg, sizeof brg, G.ac.x, G.ac.z, j->to_x, j->to_z);
        snprintf(buf, sizeof buf, "%s  %s   %s %s  (%s)", j->to_code, j->to_name, brg, d, load);
        gfx_text(62, ry + 4, 18, C_TEXT, buf);
        int ok = job_check(j, G.ac.type, why, sizeof why);
        snprintf(buf, sizeof buf, "Pays %s  +%d pts   Suits: %s", m, j->points, PLANES[j->plane_tier].name);
        gfx_text(62, ry + 28, 15, C_ACC, buf);
        gfx_text_r(SCREEN_W - 64, ry + 28, 15, ok ? (strcmp(why, "Ready") == 0 ? C_GOOD : C_WARN) : C_BAD, why);
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 58, 15, C_DIM, "X: take job   Triangle: cancel current job   O: back");
}

static void jobs_input(const Input *in)
{
    G.cursor2 = move_cursor(in, G.cursor2, G.board_n);
    if (in->pressed & BTN_CIRCLE) { back_from_sub(); return; }
    if (in->pressed & BTN_TRIANGLE) game_cancel_job();
    float y = G.job.active ? 106 : 80;
    if (in->tapped) for (int i = 0; i < G.board_n; i++) if (in->ty >= y + i * 60 && in->ty < y + i * 60 + 56) { if (G.cursor2 == i) game_accept_job(i); G.cursor2 = i; return; }
    if (in->pressed & BTN_CROSS) game_accept_job(G.cursor2);
}

/* ---- fuel ---- */

static void fuel_draw(void)
{
    menu_box(SCREEN_W / 2 - 260, 90, 520, 340, "Refuel");
    Airport ap;
    if (!game_at_airport(&ap)) return;
    const PlaneSpec *s = &PLANES[G.ac.type];
    char buf[96], m[32];
    float price = fuel_price(&ap);
    snprintf(buf, sizeof buf, "%s: %d / %d kg   price $%.2f per kg", s->name, (int)G.ac.fuel, (int)ac_fuel_max(&G.ac), price);
    gfx_text(SCREEN_W / 2 - 240, 146, 17, C_TEXT, buf);
    float x = SCREEN_W / 2 - 240, y = 180, w = 480;
    gfx_rect(x, y, w, 26, RGBA(255, 255, 255, 30));
    gfx_rect(x, y, w * G.ac.fuel / ac_fuel_max(&G.ac), 26, C_GOOD);
    static const float opt[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    for (int i = 0; i < 4; i++) {
        float bx = x + i * 122, by = 230;
        float add = ac_fuel_max(&G.ac) * opt[i] - G.ac.fuel;
        int cost = add > 0 ? (int)ceilf(add * price) : 0;
        if (i == G.fuel_choice) gfx_rect(bx, by, 112, 80, RGBA(80, 160, 230, 120));
        gfx_frame(bx, by, 112, 80, 2, RGBA(120, 200, 255, 150));
        snprintf(buf, sizeof buf, "%d%%", (int)(opt[i] * 100));
        gfx_text_c(bx + 56, by + 10, 24, C_TEXT, buf);
        fmt_money(m, sizeof m, cost);
        gfx_text_c(bx + 56, by + 48, 16, cost ? C_ACC : C_DIM, cost ? m : "full");
        gfx_line(x + w * opt[i], y - 4, x + w * opt[i], y + 30, 2, RGBA(255, 255, 255, 120));
    }
    fmt_money(m, sizeof m, G.money);
    snprintf(buf, sizeof buf, "You have %s", m);
    gfx_text(SCREEN_W / 2 - 240, 330, 17, G.money < 0 ? C_BAD : C_GOOD, buf);
    snprintf(buf, sizeof buf, "Full tanks fly about %d km in the %s.", (int)s->range_km, s->name);
    gfx_text(SCREEN_W / 2 - 240, 356, 15, C_DIM, buf);
    gfx_text_c(SCREEN_W / 2, 396, 15, C_DIM, "left/right: choose   X: buy fuel   O: back");
}

static void fuel_input(const Input *in)
{
    if (in->pressed & BTN_LEFT) G.fuel_choice = (G.fuel_choice + 3) % 4;
    if (in->pressed & BTN_RIGHT) G.fuel_choice = (G.fuel_choice + 1) % 4;
    if (in->pressed & BTN_CIRCLE) { back_from_sub(); return; }
    static const float opt[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    if (in->tapped && in->ty >= 230 && in->ty <= 310) {
        int i = (int)((in->tx - (SCREEN_W / 2 - 240)) / 122);
        if (i >= 0 && i < 4) { G.fuel_choice = i; game_refuel(opt[i]); }
    }
    if (in->pressed & BTN_CROSS) game_refuel(opt[G.fuel_choice]);
}

/* ---- hangar ---- */

/* a little plane seen from above, sized by its length and wingspan */
static void plane_icon(const PlaneSpec *s, float cx, float cy, int have)
{
    float k = 52.0f / 70.0f;
    float L = fminf(s->length * k, 54), W = fminf(s->length * 1.05f * k, 60);
    float wy = cy - (s->wing_x) * L;
    u32 c = have ? RGB(225, 232, 240) : RGBA(150, 160, 170, 110);
    gfx_ellipse(cx, cy, fmaxf(L * 0.07f, 2.5f), L * 0.5f, 0, c);
    gfx_quad(cx - W / 2, wy + 3, cx + W / 2, wy + 3, cx + L * 0.08f, wy - L * 0.12f, cx - L * 0.08f, wy - L * 0.12f, c);
    gfx_quad(cx - L * 0.2f, cy + L * 0.47f, cx + L * 0.2f, cy + L * 0.47f, cx + 2, cy + L * 0.36f, cx - 2, cy + L * 0.36f, c);
}

static void hangar_draw(void)
{
    menu_box(30, 20, SCREEN_W - 60, SCREEN_H - 40, "Hangar");
    Airport ap;
    int at = game_at_airport(&ap);
    char buf[160];
    for (int i = 0; i < NUM_PLANES; i++) {
        const PlaneSpec *s = &PLANES[i];
        float y = 70 + i * 62;
        if (i == G.cursor2) gfx_rect(40, y - 2, SCREEN_W - 80, 58, RGBA(80, 160, 230, 100));
        int have = (G.unlocked >> i) & 1;
        plane_icon(s, 110, y + 28, have);
        snprintf(buf, sizeof buf, "%s%s", s->name, i == G.ac.type ? "  (flying now)" : "");
        gfx_text(190, y + 1, 19, have ? C_TEXT : C_DIM, buf);
        gfx_text(190, y + 23, 13, have ? C_ACC : C_DIM, s->role);
        snprintf(buf, sizeof buf, "%d seats   %d kg cargo   %d km range   needs %d m of runway", s->seats, (int)s->payload_max, (int)s->range_km, (int)s->runway_need);
        gfx_text(190, y + 40, 13, C_DIM, buf);
        const char *st;
        u32 sc;
        char need[48];
        if (!have) { snprintf(need, sizeof need, "Locked: %d / %d pts", G.points, s->unlock_points); st = need; sc = C_BAD; }
        else if (at && s->runway_need > ap.len) { st = "Runway too short here"; sc = C_WARN; }
        else { st = "Ready"; sc = C_GOOD; }
        gfx_text_r(SCREEN_W - 54, y + 4, 16, sc, st);
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 44, 15, C_DIM, "X: fly this plane   O: back   Deliver jobs to earn points and unlock planes");
}

static void hangar_input(const Input *in)
{
    G.cursor2 = move_cursor(in, G.cursor2, NUM_PLANES);
    if (in->pressed & BTN_CIRCLE) { back_from_sub(); return; }
    if (in->tapped) for (int i = 0; i < NUM_PLANES; i++) if (in->ty >= 68 + i * 62 && in->ty < 126 + i * 62) { if (G.cursor2 == i && game_switch_plane(i)) back_from_sub(); G.cursor2 = i; return; }
    if ((in->pressed & BTN_CROSS) && game_switch_plane(G.cursor2)) back_from_sub();
}

/* ---- map ---- */

/* the map is a picture seen from above, north up. MAP_SPAN is how wide it is */
static const double MAP_SPAN[5] = {40000, 160000, 600000, 2400000, 8000000};
#define MAP_W 240
#define MAP_H 136

typedef struct { double x, z; char code[5]; int size; int64_t cell; } MapAirport;
static MapAirport g_map_ap[300];
static int g_map_nap;
static double g_ap_cx = 1e30, g_ap_cz, g_map_key_cx = 1e30, g_map_key_cz;
static int g_ap_zoom = -1, g_map_key_zoom = -1, g_map_ready;
static uint32_t g_map_seed;
static px16 g_map_lo[MAP_W * MAP_H];

int ui_wants_map(void) { return G.mode == M_MAP; }
int ui_map_page(void) { return G.map_page; }   /* 0 = world map, 1 = airport map */

static void map_to_screen(double x, double z, float *sx, float *sy)
{
    double span = MAP_SPAN[G.map_zoom];
    *sx = (float)(SCREEN_W / 2 + (x - G.map_cx) / span * SCREEN_W);
    *sy = (float)(SCREEN_H / 2 - (z - G.map_cz) / span * SCREEN_W);
}

static px16 map_colour(double h, double hx, double hz)
{
    if (h <= 0) {
        float d = (float)fmin(-h / 3000.0, 1.0);
        return PX16(30 - d * 15, 90 - d * 50, 160 - d * 60);
    }
    /* light from the north west */
    float shade = (float)(1.0 + fmax(-0.4, fmin(0.4, (hz - hx) * 0.004)));
    int r, g, b;
    if (h > 2600) { r = 235; g = 235; b = 240; }
    else if (h > 1400) { r = 140; g = 120; b = 95; }
    else if (h > 500) { r = 105; g = 140; b = 70; }
    else if (h > 25) { r = 80; g = 150; b = 70; }
    else { r = 200; g = 190; b = 140; }
    r = (int)fminf(255, r * shade); g = (int)fminf(255, g * shade); b = (int)fminf(255, b * shade);
    return PX16(r, g, b);
}

/* make the airport list again when the map has moved a lot */
static void map_airports(void)
{
    double span = MAP_SPAN[G.map_zoom];
    if (g_ap_zoom == G.map_zoom && fabs(g_ap_cx - G.map_cx) < span * 0.15 && fabs(g_ap_cz - G.map_cz) < span * 0.15) return;
    g_ap_zoom = G.map_zoom; g_ap_cx = G.map_cx; g_ap_cz = G.map_cz;
    g_map_nap = 0;
    if (G.map_zoom > 2) return;     /* too many to show */
    double hw = span * 0.65, hh = span * 0.4;
    int32_t cx0, cz0, cx1, cz1;
    world_cell_of(G.map_cx - hw, G.map_cz - hh, &cx0, &cz0);
    world_cell_of(G.map_cx + hw, G.map_cz + hh, &cx1, &cz1);
    for (int32_t cz = cz0; cz <= cz1; cz++)
        for (int32_t cx = cx0; cx <= cx1; cx++) {
            Airport ap;
            if (g_map_nap >= 300) return;
            if (!airport_in_cell(cx, cz, &ap)) continue;
            if (G.map_zoom == 2 && ap.size == AP_STRIP && !fob_is(&ap)) continue;
            MapAirport *m = &g_map_ap[g_map_nap++];
            m->x = ap.x; m->z = ap.z; m->size = ap.size; m->cell = ap.cell;
            memcpy(m->code, ap.code, 5);
        }
}

/* one row of the map picture, worked out from the map's centre */
static void map_row(int y, double step)
{
    double z = G.map_cz - (y + 0.5 - MAP_H / 2.0) * step;
    double prev = world_height(G.map_cx - (MAP_W / 2.0 + 0.5) * step, z);
    for (int x = 0; x < MAP_W; x++) {
        double wx = G.map_cx + (x + 0.5 - MAP_W / 2.0) * step;
        double h = world_height(wx, z);
        double hn = world_height(wx, z + step * 0.5);
        g_map_lo[y * MAP_W + x] = map_colour(h, h - prev, h - hn);
        prev = h;
    }
}

/* one pixel of the map picture, on its own (for the edge left after a move) */
static void map_pixel(int x, int y, double step)
{
    double wx = G.map_cx + (x + 0.5 - MAP_W / 2.0) * step;
    double wz = G.map_cz - (y + 0.5 - MAP_H / 2.0) * step;
    double h = world_height(wx, wz);
    double hw = world_height(wx - step, wz);
    double hn = world_height(wx, wz + step * 0.5);
    g_map_lo[y * MAP_W + x] = map_colour(h, h - hw, h - hn);
}

/* draw the map picture. A new place (the first frame, a zoom step, a new world) is painted in
   one go, so no part of the picture is ever out of date. Moving the map moves the old picture
   by whole picture pixels (4 screen pixels each) and paints only the new edge, so the screen
   never mixes old rows with new ones. */
void ui_map_image(void)
{
    double span = MAP_SPAN[G.map_zoom];
    double step = span / MAP_W;
    uint32_t seed = world_seed();
    int full = !g_map_ready || G.map_zoom != g_map_key_zoom || seed != g_map_seed;
    int sx = 0, sy = 0;
    if (!full) {
        sx = -(int)llround((G.map_cx - g_map_key_cx) / step);   /* east moves the picture left */
        sy = (int)llround((G.map_cz - g_map_key_cz) / step);    /* north moves the picture down */
        if (sx <= -MAP_W || sx >= MAP_W || sy <= -MAP_H || sy >= MAP_H) full = 1;
    }
    if (full) {
        for (int y = 0; y < MAP_H; y++) map_row(y, step);
        g_map_ready = 1;
    } else if (sx || sy) {
        if (sx > 0) for (int y = 0; y < MAP_H; y++) {
            px16 *r = &g_map_lo[y * MAP_W];
            memmove(r + sx, r, (size_t)(MAP_W - sx) * sizeof *r);
        } else if (sx < 0) for (int y = 0; y < MAP_H; y++) {
            px16 *r = &g_map_lo[y * MAP_W];
            memmove(r, r - sx, (size_t)(MAP_W + sx) * sizeof *r);
        }
        if (sy > 0) memmove(&g_map_lo[sy * MAP_W], &g_map_lo[0], (size_t)(MAP_H - sy) * MAP_W * sizeof(px16));
        else if (sy < 0) memmove(&g_map_lo[0], &g_map_lo[-sy * MAP_W], (size_t)(MAP_H + sy) * MAP_W * sizeof(px16));
        /* paint the new rows and columns */
        if (sy > 0) for (int y = 0; y < sy; y++) map_row(y, step);
        else if (sy < 0) for (int y = MAP_H + sy; y < MAP_H; y++) map_row(y, step);
        if (sx > 0) {
            for (int y = 0; y < MAP_H; y++) for (int x = 0; x < sx; x++) map_pixel(x, y, step);
        } else if (sx < 0) {
            for (int y = 0; y < MAP_H; y++) for (int x = MAP_W + sx; x < MAP_W; x++) map_pixel(x, y, step);
        }
    }
    g_map_key_cx = G.map_cx; g_map_key_cz = G.map_cz; g_map_key_zoom = G.map_zoom; g_map_seed = seed;
    /* the map picture goes to the screen as it is, stretched 4 x 4: no copy is made first */
    gfx_image(g_map_lo, MAP_W, MAP_H);
}

/* tests: the map picture, MAP_W x MAP_H pixels */
const uint16_t *ui_map_pixels(void) { return g_map_lo; }

static void airport_map_draw(void);

/* a short, readable list of the campaign targets on the world map page */
static void war_panel_draw(float x, float y, float w, float h)
{
    char buf[96], st[40];
    gfx_rect(x, y, w, h, RGBA(6, 12, 20, 200));
    gfx_frame(x, y, w, h, 1, RGBA(140, 200, 255, 110));
    gfx_text(x + 8, y + 5, 12, RGB(255, 220, 120), "CAMPAIGN TARGETS");
    float ly = y + 22;
    for (int i = WAR_ENEMY0; i < war_field_count(); i++) {
        const WarField *f = war_field(i);
        if (!f || !f->active) continue;
        if (f->enemy) snprintf(buf, sizeof buf, "%s  enemy %d%%", f->code, (int)f->damage);
        else snprintf(buf, sizeof buf, "%s  captured (friendly)", f->code);
        gfx_text(x + 8, ly, 10, f->enemy ? RGB(255, 110, 100) : RGB(110, 185, 255), buf);
        ly += 12;
    }
    for (int i = 0; i < war_factory_count(); i++) {
        const WarFactory *f = war_factory(i);
        if (!f || !f->active) continue;
        snprintf(buf, sizeof buf, "%s  %s  made %d sent %d", f->name, f->destroyed ? "destroyed" : "working", f->made, f->sent);
        gfx_text(x + 8, ly, 10, f->destroyed ? RGB(160, 160, 160) : RGB(255, 180, 90), buf);
        ly += 12;
    }
    for (int i = 0; i < war_route_count(); i++) {
        const WarRoute *r = war_route(i);
        if (!r || !r->active) continue;
        war_route_state(r, st, sizeof st);
        snprintf(buf, sizeof buf, "Line %d (%s)  %s", i + 1, war_carry_name(r->carries), st);
        gfx_text(x + 8, ly, 10, r->cut_days > 0 ? RGB(255, 170, 100) : RGB(130, 220, 150), buf);
        ly += 12;
    }
    war_next_target(st, sizeof st, NULL, NULL);
    snprintf(buf, sizeof buf, "NEXT: %s", st[0] ? st : "none");
    gfx_text(x + 8, ly + 2, 10, RGB(255, 230, 140), buf);
}

static void map_draw(void)
{
    if (G.map_page == 1) { airport_map_draw(); return; }   /* the airport diagram is page 2 */
    char buf[128];
    map_airports();
    double span = MAP_SPAN[G.map_zoom];
    for (int i = 0; i < g_map_nap; i++) {
        const MapAirport *m = &g_map_ap[i];
        float px, py;
        map_to_screen(m->x, m->z, &px, &py);
        if (px < -20 || px > SCREEN_W + 20 || py < -20 || py > SCREEN_H + 20) continue;
        u32 col = m->size == AP_INTERNATIONAL ? RGB(255, 120, 220) : m->size == AP_REGIONAL ? RGB(255, 220, 90) : RGB(235, 235, 235);
        float r = 3.0f + m->size * 1.5f;
        gfx_rect(px - r, py - r, r * 2, r * 2, RGB(20, 20, 30));
        gfx_rect(px - r + 1.5f, py - r + 1.5f, r * 2 - 3, r * 2 - 3, col);
        if (G.map_zoom <= 1 || m->size >= AP_REGIONAL) gfx_text_c(px, py + r + 2, 12, col, m->code);
    }
    campaign_map(map_to_screen);
    war_panel_draw(SCREEN_W - 296, 52, 284, 198);   /* the campaign targets, simple and short */
    /* the job's destination, even when far away */
    if (G.job.active) {
        float px, py;
        map_to_screen(G.job.to_x, G.job.to_z, &px, &py);
        float cx = fmaxf(30, fminf(SCREEN_W - 30, px)), cy = fmaxf(60, fminf(SCREEN_H - 70, py));
        gfx_ring(cx, cy, 11, 3, C_GOOD);
        gfx_text_c(cx, cy - 30, 14, C_GOOD, G.job.to_code);
        float ax, ay;
        map_to_screen(G.ac.x, G.ac.z, &ax, &ay);
        gfx_line(ax, ay, px, py, 2, RGBA(140, 240, 160, 120));
    }
    /* you: an arrow pointing the way you face */
    {
        double hx, hz;
        here_pos(&hx, &hz);
        float px, py;
        map_to_screen(hx, hz, &px, &py);
        float h = G.mode == M_MAP && (G.back_mode == M_WALK || G.back_mode == M_DRIVE) ? G.walk_yaw : G.ac.heading;
        float s = sinf(h), c = cosf(h);
        float tx = px + s * 14, ty = py - c * 14;
        gfx_tri(tx, ty, px - c * 8 - s * 8, py - s * 8 + c * 8, px + c * 8 - s * 8, py + s * 8 + c * 8, RGB(20, 20, 30));
        gfx_tri(px + s * 11, py - c * 11, px - c * 6 - s * 6, py - s * 6 + c * 6, px + c * 6 - s * 6, py + s * 6 + c * 6, RGB(120, 220, 255));
    }
    /* title and help */
    gfx_rect(0, 0, SCREEN_W, 44, RGBA(8, 14, 24, 200));
    gfx_text(16, 11, 22, C_TEXT, "World map");
    snprintf(buf, sizeof buf, "%s: about %d km of fuel left", PLANES[G.ac.type].name, (int)ac_range_km(&G.ac));
    gfx_text(176, 15, 14, C_TEXT, buf);
    snprintf(buf, sizeof buf, "%d km across   north is up", (int)(span / 1000));
    gfx_text_r(SCREEN_W - 16, 14, 16, C_DIM, buf);
    gfx_rect(0, SCREEN_H - 66, SCREEN_W, 66, RGBA(8, 14, 24, 200));
    float ly = SCREEN_H - 58;
    {   /* legend, laid out by the real width of each word: the airfields and the marks of the war */
        static const char *names[3] = {"Grass strip", "Airfield", "Air base"};
        static const unsigned cols[3] = {RGB(235, 235, 235), RGB(255, 220, 90), RGB(255, 120, 220)};
        float lx = 20;
        for (int i = 0; i < 3; i++) {
            gfx_rect(lx, ly + 3, 10, 10, cols[i]);
            gfx_text(lx + 16, ly, 14, C_DIM, names[i]);
            lx += 16 + gfx_text_width(14, names[i]) + 18;
        }
        gfx_line(lx, ly + 8, lx + 16, ly + 8, 3, RGBA(255, 80, 70, 210));
        gfx_text(lx + 22, ly, 14, C_DIM, "front line");
        lx += 22 + gfx_text_width(14, "front line") + 18;
        gfx_ring(lx + 7, ly + 8, 7, 2, RGB(255, 210, 120)); gfx_text(lx + 20, ly, 14, C_DIM, "target");
        lx += 20 + gfx_text_width(14, "target") + 18;
        /* a free-flight job's destination is only on the map while there is one */
        if (G.job.active) { gfx_ring(lx + 7, ly + 8, 7, 2, C_GOOD); gfx_text(lx + 20, ly, 14, C_DIM, "your job"); }
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 30, 15, C_DIM, "Stick/drag: move  up/down: zoom  L/R: airport map  Triangle: centre  O: back");
}

static void map_input(const Input *in)
{
    static int dragging;
    static float lx, ly;
    static double hold_x, hold_z, shown_x = 1e30, shown_z = 1e30;
    /* L / R turn between the world map and the airport map; they never zoom */
    int page0 = G.map_page;
    if (in->pressed & BTN_R) G.map_page = (G.map_page + 1) % 2;
    if (in->pressed & BTN_L) G.map_page = (G.map_page + 1) % 2;
    if (G.map_page != page0) { audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f); return; }
    if (G.map_page == 1) {   /* airport map: only back (and the focus stay on the current field) */
        if (in->pressed & (BTN_CIRCLE | BTN_START)) {
            if (G.back_mode == M_FLY || G.back_mode == M_WALK || G.back_mode == M_CABIN || G.back_mode == M_DRIVE) G.mode = G.back_mode;
            else G.mode = M_PAUSE;
        }
        return;
    }
    double span = MAP_SPAN[G.map_zoom];
    /* the map sits on whole picture pixels (4 screen pixels across). If something else moved the
       map (opening it, Triangle, the rooms), start again from there */
    if (G.map_cx != shown_x || G.map_cz != shown_z) { hold_x = G.map_cx; hold_z = G.map_cz; }
    float mx = fabsf(in->lx) < 0.2f ? 0 : in->lx, mz = fabsf(in->ly) < 0.2f ? 0 : -in->ly;
    if (in->held & BTN_LEFT) mx = -1;
    if (in->held & BTN_RIGHT) mx = 1;
    hold_x += mx * span * 0.4 / 60.0;
    hold_z += mz * span * 0.4 / 60.0;
    if (in->touching) {
        if (dragging && in->ty > 44 && in->ty < SCREEN_H - 66) {
            hold_x -= (in->tx - lx) / SCREEN_W * span;
            hold_z += (in->ty - ly) / SCREEN_W * span;
        }
        dragging = 1; lx = in->tx; ly = in->ty;
    } else dragging = 0;
    if ((in->pressed & BTN_UP) && G.map_zoom > 0) G.map_zoom--;
    if ((in->pressed & BTN_DOWN) && G.map_zoom < 4) G.map_zoom++;
    if (in->pressed & BTN_TRIANGLE) here_pos(&hold_x, &hold_z);
    /* round to whole picture pixels and keep what is left for the next frame, so a slow drag
       still moves the map */
    double step = MAP_SPAN[G.map_zoom] / MAP_W;
    G.map_cx = floor(hold_x / step + 0.5) * step;
    G.map_cz = floor(hold_z / step + 0.5) * step;
    shown_x = G.map_cx; shown_z = G.map_cz;
    if (in->pressed & (BTN_CIRCLE | BTN_START)) {
        if (G.back_mode == M_FLY || G.back_mode == M_WALK || G.back_mode == M_CABIN || G.back_mode == M_DRIVE) G.mode = G.back_mode;
        else G.mode = M_PAUSE;
    }
}

/* ---- settings ---- */

#define SET_BUTTONS 20
static int btn_page;   /* Settings > Gameplay > Buttons is open */
static int btn_cursor;

static int btn_changed(void)
{
    for (int j = 0; j < NUM_JOBS; j++) if (G.set.btn_job[j] != JOB_DEFAULT[j]) return 1;
    return 0;
}

static void setting_text(int i, char *name, char *val, int n)
{
    static const char *nmf[] = {"Near", "Medium", "Far"};
    static const char *osm[] = {"Off", "Some", "Many"};
    static const char *ofm[] = {"Off", "Few", "Many"};
    static const char *olh[] = {"Off", "Light", "Heavy"};
    static const char *onoff[] = {"Off", "On"};
    static const char *days[] = {"12 minutes", "24 minutes", "48 minutes", "96 minutes"};
    static const char *huds[] = {"Full", "Minimal", "Off"};
    Settings *s = &G.set;
    switch (i) {
    case 0: strcpy(name, "View distance"); snprintf(val, n, "%s", nmf[s->view_dist]); break;
    case 1: strcpy(name, "Trees"); snprintf(val, n, "%s", osm[s->trees]); break;
    case 2: strcpy(name, "Clouds"); snprintf(val, n, "%s", ofm[s->clouds]); break;
    case 3: strcpy(name, "Rain"); snprintf(val, n, "%s", olh[s->rain_fx]); break;
    case 4: strcpy(name, "Stars at night"); snprintf(val, n, "%s", onoff[s->stars]); break;
    case 5: strcpy(name, "Runway and town lights"); snprintf(val, n, "%s", onoff[s->lights]); break;
    case 6: strcpy(name, "PS1 wobbly textures"); snprintf(val, n, "%s", onoff[s->wobble]); break;
    case 7: strcpy(name, "PS1 shaky corners"); snprintf(val, n, "%s", onoff[s->jitter]); break;
    case 8: strcpy(name, "Dithering"); snprintf(val, n, "%s", onoff[s->dither]); break;
    case 9: strcpy(name, "Show FPS"); snprintf(val, n, "%s", onoff[s->show_fps]); break;
    case 10: strcpy(name, "Weather"); snprintf(val, n, "%s", env_mode_name(s->weather)); break;
    case 11: strcpy(name, "Length of a day"); snprintf(val, n, "%s", days[s->day_len]); break;
    case 12: strcpy(name, "Units"); snprintf(val, n, "%s", s->units ? "km/h and metres" : "knots and feet"); break;
    case 13: strcpy(name, "Pitch control"); snprintf(val, n, "%s", s->invert_pitch ? "Push up to climb" : "Pull back to climb"); break;
    case 14: strcpy(name, "On-screen info"); snprintf(val, n, "%s", huds[s->hud]); break;
    case 15: strcpy(name, "Cockpit view springs back"); snprintf(val, n, "%s", onoff[s->look_spring]); break;
    case 16: strcpy(name, "Sound effects volume"); if (s->sound_vol) snprintf(val, n, "%d", s->sound_vol); else snprintf(val, n, "Off"); break;
    case 17: strcpy(name, "Music volume"); if (s->music_vol) snprintf(val, n, "%d", s->music_vol); else snprintf(val, n, "Off"); break;
    case 24: strcpy(name, "Gun volume"); if (s->gun_vol) snprintf(val, n, "%d", s->gun_vol); else snprintf(val, n, "Off"); break;
    case 18: strcpy(name, "Flying assist"); snprintf(val, n, "%s", s->assist ? "Normal" : "Easy (no stalls, start tips)"); break;
    case 19: strcpy(name, "Use the graphics chip"); snprintf(val, n, "%s", onoff[s->gpu]); break;
    case 22: { static const char *lv[] = {"Easy", "Normal", "Hard"};
        strcpy(name, "Enemies"); snprintf(val, n, "%s", lv[s->enemy]); break; }
    case 23: strcpy(name, "Radio voices"); snprintf(val, n, "%s", onoff[s->voices]); break;
    case 21: strcpy(name, "Ground crew"); snprintf(val, n, "%s", s->crew ? "Watch them work" : "Done at once"); break;
    case 26: strcpy(name, "Base traffic"); snprintf(val, n, "%s", onoff[s->traffic]); break;
    case 27: strcpy(name, "Other aircraft"); snprintf(val, n, "%s", onoff[s->flyers]); break;
    case 28: { static const char *fl[] = {"Off", "Rare", "Often"};
        strcpy(name, "Failures in flight"); snprintf(val, n, "%s", fl[s->failures]); break; }
    case 25: strcpy(name, "Start the day in"); snprintf(val, n, "%s", s->start_in ? "The cockpit" : "Your barracks room"); break;
    case SET_BUTTONS: strcpy(name, "Buttons"); snprintf(val, n, "%s", btn_changed() ? "Changed" : "Usual"); break;
    default: strcpy(name, "Back"); val[0] = 0; break;
    }
}

static void setting_change(int i, int d)
{
    Settings *s = &G.set;
    #define CYC(v, n) v = ((v) + d + (n)) % (n)
    switch (i) {
    case 0: CYC(s->view_dist, 3); break;
    case 1: CYC(s->trees, 3); break;
    case 2: CYC(s->clouds, 3); break;
    case 3: CYC(s->rain_fx, 3); break;
    case 4: CYC(s->stars, 2); break;
    case 5: CYC(s->lights, 2); break;
    case 6: CYC(s->wobble, 2); break;
    case 7: CYC(s->jitter, 2); break;
    case 8: CYC(s->dither, 2); break;
    case 9: CYC(s->show_fps, 2); break;
    case 10: CYC(s->weather, WX_COUNT); break;
    case 11: CYC(s->day_len, 4); break;
    case 12: CYC(s->units, 2); break;
    case 13: CYC(s->invert_pitch, 2); break;
    case 14: CYC(s->hud, 3); break;
    case 15: CYC(s->look_spring, 2); break;
    case 16: s->sound_vol += d; if (s->sound_vol < 0) s->sound_vol = 0; if (s->sound_vol > 10) s->sound_vol = 10; break;
    case 17: s->music_vol += d; if (s->music_vol < 0) s->music_vol = 0; if (s->music_vol > 10) s->music_vol = 10; break;
    case 24: s->gun_vol += d; if (s->gun_vol < 0) s->gun_vol = 0; if (s->gun_vol > 10) s->gun_vol = 10; break;
    case 18: CYC(s->assist, 2); break;
    case 19: CYC(s->gpu, 2); if (s->gpu) r3d_gpu_retry(); break;
    case 21: CYC(s->crew, 2); break;
    case 22: CYC(s->enemy, 3); break;
    case 23: CYC(s->voices, 2); break;
    case 25: CYC(s->start_in, 2); break;
    case 26: CYC(s->traffic, 2); break;
    case 27: CYC(s->flyers, 2); break;
    case 28: CYC(s->failures, 3); break;
    case SET_BUTTONS: btn_page = 1; btn_cursor = 0; break;
    }
    #undef CYC
    audio_volumes(s->sound_vol / 10.0f, s->music_vol / 10.0f);
    audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f);
}

#define SET_Y 70
#define SET_ROW 20

/* ---- settings > buttons ---- */

static const char *JOB_WHAT[NUM_JOBS] = {
    "brakes, gun, get in or out", "gear, fire weapon, jump", "canopy, next weapon",
    "autopilot, lock target", "rudder left, slower", "rudder right, faster", "camera",
};
#define BTN_ROWS (NUM_JOBS + 2)   /* the jobs, then "Usual buttons", then "Back" */
#define BTN_Y 112
#define BTN_ROW 34

static void buttons_draw(void)
{
    menu_box(SCREEN_W / 2 - 330, 14, 660, SCREEN_H - 28, "Buttons");
    gfx_text(SCREEN_W / 2 - 310, 58, 14, C_DIM, "Which button does each job when you fly, walk or drive.");
    gfx_text(SCREEN_W / 2 - 310, 78, 14, C_DIM, "Jobs swap buttons, so none is lost. Menus don't change.");
    for (int i = 0; i < BTN_ROWS; i++) {
        float y = BTN_Y + i * BTN_ROW;
        if (i == btn_cursor) gfx_rect(SCREEN_W / 2 - 320, y - 2, 640, BTN_ROW - 2, RGBA(80, 160, 230, 110));
        if (i < NUM_JOBS) {
            char name[48], v[48];
            snprintf(name, sizeof name, "%s jobs", btn_label(JOB_DEFAULT[i]));
            gfx_text(SCREEN_W / 2 - 306, y + 1, 16, C_TEXT, name);
            gfx_text(SCREEN_W / 2 - 306, y + 18, 11, C_DIM, JOB_WHAT[i]);
            int moved = G.set.btn_job[i] != JOB_DEFAULT[i];
            snprintf(v, sizeof v, "<  %s  >", btn_label(G.set.btn_job[i]));
            gfx_text_r(SCREEN_W / 2 + 306, y + 7, 16, moved ? RGB(255, 210, 120) : C_ACC, v);
        } else {
            gfx_text(SCREEN_W / 2 - 306, y + 7, 16, C_TEXT, i == NUM_JOBS ? "Reset all buttons" : "Back");
        }
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 14, C_DIM, "up/down: choose   left/right: change the button   O: back");
}

static void buttons_change(int j, int d)
{
    /* step through the buttons that can take a job: X O square triangle L R SELECT */
    int at = 0;
    for (int k = 0; k < NUM_JOBS; k++) if (JOB_DEFAULT[k] == G.set.btn_job[j]) at = k;
    btn_assign(j, JOB_DEFAULT[(at + d + NUM_JOBS) % NUM_JOBS]);
    audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f);
}

static void buttons_input(const Input *in)
{
    btn_cursor = move_cursor(in, btn_cursor, BTN_ROWS);
    int pick = -1;
    if (in->tapped) for (int i = 0; i < BTN_ROWS; i++) if (in->ty >= BTN_Y + i * BTN_ROW - 2 && in->ty < BTN_Y + (i + 1) * BTN_ROW - 2) {
        if (i < NUM_JOBS && btn_cursor == i) buttons_change(i, in->tx < SCREEN_W / 2 ? -1 : 1);
        else if (i >= NUM_JOBS) pick = i;
        btn_cursor = i;
    }
    if (btn_cursor < NUM_JOBS) {
        if (in->pressed & BTN_LEFT) buttons_change(btn_cursor, -1);
        if (in->pressed & (BTN_RIGHT | BTN_CROSS)) buttons_change(btn_cursor, 1);
    } else if (in->pressed & BTN_CROSS) pick = btn_cursor;
    if (pick == NUM_JOBS) { btn_reset(); audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f); }
    if (pick == NUM_JOBS + 1 || (in->pressed & BTN_CIRCLE)) {
        btn_page = 0;
        settings_save();
        audio_play(SND_CLICK_BUTTON, 0.5f, 0.9f);
    }
}

/* Settings is split in two pages: Graphics (how the world is drawn) and Gameplay (how the jet flies,
 * the world, the sound and the buttons). The top page only picks one of them. The settings file
 * doesn't change: each page lists the same setting numbers as setting_text() above. */
enum { SP_TOP, SP_GFX, SP_PLAY };
static int set_page;     /* SP_* */
static int log_page;     /* Settings > Test log is open */
static int set_top_cursor;
static const signed char PAGE_GFX[] = {19, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
static const signed char PAGE_PLAY[] = {18, 22, 13, 15, 14, 12, 10, 11, 16, 17, 24, 23, SET_BUTTONS, 21, 26, 27, 25, 28};
#define N_GFX ((int)sizeof PAGE_GFX)
#define N_PLAY ((int)sizeof PAGE_PLAY)
#ifdef WARTHOG_PC
#define TOP_ROWS 6       /* Graphics, Gameplay, PC display, Flight stick, Test log, Back */
#define TOP_ROW 58
#else
#define TOP_ROWS 4       /* Graphics, Gameplay, Test log, Back */
#define TOP_ROW 64
#endif
#define TOP_Y 120
#define PG_Y 92
#define PG_ROW 34
/* a long page squeezes its rows a little so Back still fits above the help line */
static float pg_row(int rows) { float r = (SCREEN_H - 46 - PG_Y) / (float)rows; return r < PG_ROW ? r : PG_ROW; }

void ui_settings_open(int from)
{
    settings_from = from;
    G.mode = M_SETTINGS;
    set_page = SP_TOP; set_top_cursor = 0; btn_page = 0; log_page = 0;
    G.cursor2 = 0;
}

/* the settings on the open page, then one more row for "Back" */
static int page_rows(void) { return (set_page == SP_GFX ? N_GFX : N_PLAY) + 1; }
static int page_item(int row)
{
    const signed char *ids = set_page == SP_GFX ? PAGE_GFX : PAGE_PLAY;
    int n = set_page == SP_GFX ? N_GFX : N_PLAY;
    return row < n ? ids[row] : -1;
}

static void settings_top_draw(void)
{
#ifdef WARTHOG_PC
    static const char *names[TOP_ROWS] = {"Graphics", "Gameplay", "PC display", "Flight stick and gamepad", "Test log", "Back"};
    static const char *about[TOP_ROWS] = {
        "View distance, trees, clouds, Show FPS",
        "Flying assist, controls, units, weather, day, sound, buttons",
        "Full screen, window size, 3D sharpness, smooth edges, HUD and menu size (F10)",
        "Which axis does what, turned round, dead zones, the stick's buttons",
        "Speed, memory and crashes, ready to photograph",
        "",
    };
#else
    static const char *names[TOP_ROWS] = {"Graphics", "Gameplay", "Test log", "Back"};
    static const char *about[TOP_ROWS] = {
        "Graphics chip, view distance, trees, clouds, PS1 look, Show FPS",
        "Flying assist, controls, units, weather, day, sound, buttons",
        "Speed, memory and crashes on this Vita, ready to photograph",
        "",
    };
#endif
    menu_box(SCREEN_W / 2 - 300, 14, 600, SCREEN_H - 28, "Settings");
    if (set_top_cursor < 0 || set_top_cursor >= TOP_ROWS) set_top_cursor = 0;
    for (int i = 0; i < TOP_ROWS; i++) {
        float y = TOP_Y + i * TOP_ROW;
        if (i == set_top_cursor) gfx_rect(SCREEN_W / 2 - 290, y - 4, 580, TOP_ROW - 8, RGBA(80, 160, 230, 110));
        if (about[i][0]) {
            gfx_text(SCREEN_W / 2 - 270, y + 2, 20, C_TEXT, names[i]);
            gfx_text_r(SCREEN_W / 2 + 270, y + 6, 14, C_ACC, ">");
            gfx_text(SCREEN_W / 2 - 270, y + 28, 12, C_DIM, about[i]);
        } else gfx_text(SCREEN_W / 2 - 270, y + 14, 20, C_TEXT, names[i]);
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 31, 13, C_DIM, "up/down: choose   X: open   O: back");
}

/* Settings > Test log: the same words as ux0:data/Warthog/test_log.txt, small enough to fit one photo */
static void testlog_page_draw(void)
{
    static char lines[TESTLOG_LINES][TESTLOG_COLS];
    int n = testlog_lines(lines, TESTLOG_LINES);
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(6, 10, 16, 245));
    float size = 12, row = 13.4f;
    if (n * row > SCREEN_H - 40) { row = (SCREEN_H - 40) / (float)n; size = row - 1.2f; }
    for (int i = 0; i < n; i++) {
        u32 c = i == 0 ? C_ACC : strstr(lines[i], "CRASHED") ? C_BAD : C_TEXT;
        /* table rows: the first column at the left, the numbers right-aligned in their columns */
        static const float colx[] = {12, 320, 390, 480, 580, 690, 800};
        char cell[TESTLOG_COLS];
        const char *s = lines[i];
        for (int col = 0; col < 7; col++) {
            const char *tab = strchr(s, '\t');
            int len = tab ? (int)(tab - s) : (int)strlen(s);
            memcpy(cell, s, len); cell[len] = 0;
            if (col == 0) gfx_text(colx[0], 6 + i * row, size, c, cell);
            else gfx_text_r(colx[col], 6 + i * row, size, c, cell);
            if (!tab) break;
            s = tab + 1;
        }
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 22, 13, C_DIM, "Also in ux0:data/Warthog/test_log.txt   X: write the file now   O: back");
}

static void settings_draw(void)
{
    if (log_page) { testlog_page_draw(); return; }
    if (btn_page) { buttons_draw(); return; }
    if (set_page == SP_TOP) { settings_top_draw(); return; }
    int rows = page_rows();
    if (G.cursor2 < 0 || G.cursor2 >= rows) G.cursor2 = 0;
    menu_box(SCREEN_W / 2 - 300, 14, 600, SCREEN_H - 28, set_page == SP_GFX ? "Settings > Graphics" : "Settings > Gameplay");
    gfx_text(SCREEN_W / 2 - 280, 62, 13, C_DIM, set_page == SP_GFX ? "Lower choices run smoother."
                                                                 : "How the jet flies, the world, the sound and the buttons.");
    for (int i = 0; i < rows; i++) {
        char name[48], val[48];
        setting_text(page_item(i), name, val, sizeof val);
        float row = pg_row(rows), y = PG_Y + i * row, ty = y + (row - 22) / 2;
        if (i == G.cursor2) gfx_rect(SCREEN_W / 2 - 290, y - 2, 580, row - 2, RGBA(80, 160, 230, 110));
        gfx_text(SCREEN_W / 2 - 276, ty, 16, C_TEXT, name);
        if (val[0]) {
            char v2[64];
            snprintf(v2, sizeof v2, page_item(i) == SET_BUTTONS ? "%s  >" : "<  %s  >", val);
            /* a long value gets smaller letters, so it never runs into the setting's name */
            float vs = 16, room = 552 - gfx_text_width(16, name) - 20, vw = gfx_text_width(vs, v2);
            if (vw > room) vs = vs * room / vw;
            gfx_text_r(SCREEN_W / 2 + 276, ty + (16 - vs) / 2, vs, C_ACC, v2);
        }
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 31, 13, C_DIM, "up/down: choose   left/right: change   O: back");
}

/* saves and puts the weather in, whenever you step back out of a page */
static void settings_apply(void)
{
    settings_save();
    G.env.mode = G.set.weather;
}

static void settings_top_input(const Input *in)
{
    if (set_top_cursor < 0 || set_top_cursor >= TOP_ROWS) set_top_cursor = 0;
    set_top_cursor = move_cursor(in, set_top_cursor, TOP_ROWS);
    int pick = -1;
    if (in->tapped) for (int i = 0; i < TOP_ROWS; i++) if (in->ty >= TOP_Y + i * TOP_ROW - 4 && in->ty < TOP_Y + (i + 1) * TOP_ROW - 4) { set_top_cursor = i; pick = i; }
    if (in->pressed & (BTN_CROSS | BTN_RIGHT)) pick = set_top_cursor;
    if (in->pressed & BTN_CIRCLE) pick = TOP_ROWS - 1;
    if (pick < 0) return;
    audio_play(SND_CLICK_BUTTON, 0.5f, pick == TOP_ROWS - 1 ? 0.9f : 1.1f);
    if (pick == 0) { set_page = SP_GFX; G.cursor2 = 0; }
    else if (pick == 1) { set_page = SP_PLAY; G.cursor2 = 0; }
#ifdef WARTHOG_PC
    else if (pick == 2) pc_menu_open(0);
    else if (pick == 3) pc_menu_open(1);
    else if (pick == 4) { log_page = 1; testlog_write(); }
#else
    else if (pick == 2) { log_page = 1; testlog_write(); }
#endif
    else { settings_apply(); G.mode = settings_from; }
}

static void settings_input(const Input *in)
{
    if (log_page) {
        if (in->pressed & BTN_CROSS) { testlog_write(); toast(C_GOOD, "Test log written"); audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f); }
        if (in->pressed & BTN_CIRCLE || in->tapped) { log_page = 0; audio_play(SND_CLICK_BUTTON, 0.5f, 0.9f); }
        return;
    }
    if (btn_page) { buttons_input(in); return; }
    if (set_page == SP_TOP) { settings_top_input(in); return; }
    int rows = page_rows();
    if (G.cursor2 < 0 || G.cursor2 >= rows) G.cursor2 = 0;
    G.cursor2 = move_cursor(in, G.cursor2, rows);
    int item = page_item(G.cursor2);
    if (in->pressed & BTN_LEFT) { if (item >= 0) setting_change(item, -1); }
    if ((in->pressed & BTN_RIGHT) || ((in->pressed & BTN_CROSS) && item >= 0)) { if (item >= 0) setting_change(item, 1); }
    if (in->tapped) for (int i = 0; i < rows; i++) if (in->ty >= PG_Y + i * pg_row(rows) - 2 && in->ty < PG_Y + (i + 1) * pg_row(rows) - 2) {
        if (i == rows - 1) goto back;
        if (G.cursor2 == i || page_item(i) == SET_BUTTONS) setting_change(page_item(i), in->tx < SCREEN_W / 2 ? -1 : 1);
        G.cursor2 = i;
    }
    if ((in->pressed & BTN_CIRCLE) || ((in->pressed & BTN_CROSS) && item < 0)) goto back;
    return;
back:
    /* back to the Graphics / Gameplay choice, with the page you came from picked */
    settings_apply();
    set_top_cursor = set_page == SP_GFX ? 0 : 1;
    set_page = SP_TOP;
    G.cursor2 = 0;
    audio_play(SND_CLICK_BUTTON, 0.5f, 0.9f);
}

/* ---- help ---- */

/* the controls, one page per subject; tabs along the top, L / R or left / right to turn */
typedef struct { const char *tab; const char *lines[13]; } HelpPage;
#ifdef WARTHOG_PC
static const HelpPage HELP[] = {
    {"Keyboard", {
        "Arrows or numpad: fly (down arrow climbs)    Z / X: rudder",
        "W / S or Shift / Ctrl: more / less power    F / V: flaps down / up",
        "G: landing gear    P: parking brake    C: canopy    J: autopilot",
        "Space: wheel brakes, or the gun when armed    B (hold): speed brakes",
        "M: arm the weapons    Enter: release weapon    Tab: next weapon    T: lock target",
        "N: night vision    R: radio    F1: camera    F2: map    F3: time faster",
        "K: wingman    Y: walk    Home / numpad 5: look ahead    Ctrl+E twice: eject",
        "Esc: pause    F11 or Alt+Enter: full screen / window    F12: screenshot",
        "Mouse: click the switches, hold the right button to look, wheel to zoom",
        "Menus: arrows and Enter, Backspace goes back. Walking: WASD, Shift runs",
        "Take-off: parking brake off, full power, flaps MVR, pull gently at 120 knots",
        "Landing: gear down, flaps DN, about 130 knots, then hold Space to brake"}},
    {"X52 stick", {
        "Stick: fly    Twist: rudder    Throttle lever: power",
        "(move the lever a little to take over from the keys or autopilot)",
        "Trigger: gun when armed, wheel brakes on the ground",
        "Fire: release weapon    A: next weapon    B: lock target    C: arm",
        "Pinkie (hold): speed brakes    Hat 1: look around",
        "D: radio    E: camera",
        "T1: gear    T2: parking brake    T3 / T4: flaps up / down",
        "T5: autopilot    T6: night vision",
        "Other flight sticks work too, with plainer buttons.",
        "Button numbers can be changed in pc.ini (a controls screen is coming)."}},
    {"Gamepad", {
        "Xbox, PlayStation and most other gamepads. Plug in any time.",
        "Left stick: fly    Right stick: look around    Triggers: rudder",
        "A: brakes / gun    B: gear / release weapon",
        "X: canopy / lock target    Y: autopilot / next weapon",
        "Bumpers: L / R (both together arm the weapons, one wheel's brake)",
        "D-pad up / down: power    D-pad left / right: flaps",
        "Left stick click: camera    Right stick click: look ahead",
        "Back: camera    Start: pause",
        "Menus, walking and driving: like the Vita (A = X, B = Circle)"}},
    {"Engines", {
        "Click the switches on the left console, behind the throttles.",
        "1. FUEL L and FUEL R on.",
        "2. APU on, and wait for APU READY.",
        "3. Press START L.",
        "4. When it spins up, set throttle L to IDLE (or W).",
        "5. The same for the right engine.",
        "6. APU off, and close the canopy.",
        "",
        "The easy way: press AUTO START in the cockpit,",
        "or pick Start the engines for me in the pause menu."}},
    {"Weapons", {
        "Arm: M, the X52's C button, both bumpers, or click ARM",
        "Aim with the HUD: put the gun circle or the bomb dot on the target",
        "Mavericks need a lock. GBU-12 bombs steer to the lock.",
        "Pod: with a Maverick or GBU-12, click the TGP screen to zoom it",
        "for its heat camera, then click a vehicle to lock it",
        "MiGs: pick AIM-9, put the MiG in the circle, wait for the tone, release",
        "Gun on a MiG: put the small ring on it",
        "Load weapons: pause menu, when parked at a base"}},
    {"War & radio", {
        "The war: main menu > Campaign",
        "Parked at your base, pause and pick Missions",
        "Fly the mission, then land at base for the debrief",
        "Lessons: main menu > Training, or pause > Training lessons",
        "Radio (R): the tower, Magic (AWACS), your mission or Warthog 2",
        "Wingman (K): ATTACK sends Warthog 2 at targets, REJOIN calls it back",
        "In trouble: Ctrl+E twice, click EJECT twice, or pause > Eject!",
        "Under the chute the stick steers. A helicopter comes for you.",
        "Gear up on landing means a belly slide"}},
    {"On foot", {
        "Press Y or click WALK when the jet is stopped to climb out",
        "WASD: walk    Shift: run    Backspace: jump    Enter: use",
        "Walk through a doorway at the base to go inside the rooms",
        "The car by the jet drives to the main base:",
        "Shift: go    Ctrl: brake    Enter: get out",
        "Back to the jet: pause > Back to the cockpit"}},
    {"B-1B", {
        "Main menu > B-1B Lancer, or pause > Hangar at the main base",
        "Start: battery on right console, APU on, START L and R (left console)",
        "Four throttles, wing sweep lever and flap lever: centre pedestal",
        "Wing sweep: 15 degrees for take-off, sweep back for high speed",
        "Weapon bay switch and master arm: under the left gauges",
        "Walk inside: Y or WALK when stopped, or in flight with autopilot on",
        "In the cabin: WASD to walk, mouse or right stick to look, Enter: cockpit",
        "Pilot on the left, co-pilot on the right, two crew seats behind",
        "Keep to the middle aisle between the seats to get to the back",
        "COPILOT FLY (right seat panel or round menu): he flies, you work weapons",
        "FIND: marks 3 targets   MARK: marks what you see   TIME: copilot only"}},
    {"Credits", {
        "A-10 model: \"A-10 Thunderbolt II - Free\" by bohmerang (skfb.ly/oLXBn)",
        "License: CC BY-NC-SA 4.0, remade low-poly for the game",
        "Warthog is free and not for sale",
        "Font: DejaVu Sans Bold    SDL2: zlib license    stb_truetype: public domain"}},
};
#else
static const HelpPage HELP[] = {
    {"Flying", {
        "Left stick: fly (pull back to climb)",
        "Right stick: look around    Swipe up or down on the back: zoom",
        "L / R: rudder",
        "D-pad up / down: more / less power",
        "D-pad left / right: flaps up / down",
        "X (hold): brakes, speed brakes in the air (+ L / R: one wheel)",
        "Circle: landing gear    Square: canopy    Triangle: autopilot",
        "Autopilot on: D-pad sets height and heading, L / R set speed",
        "SELECT or CAM: camera    START: pause",
        "Take-off: parking brake off, full power, flaps MVR, pull gently at 120 knots",
        "Landing: gear down, flaps DN, about 130 knots, then hold X to brake",
        "Settings > Gameplay > Buttons swaps which button does each job"}},
    {"Engines", {
        "Touch the switches on the left console, behind the throttles.",
        "1. FUEL L and FUEL R on.",
        "2. APU on, and wait for APU READY.",
        "3. Press START L.",
        "4. When it spins up, set throttle L to IDLE (or D-pad up).",
        "5. The same for the right engine.",
        "6. APU off, and close the canopy.",
        "",
        "The easy way: press AUTO START in the cockpit,",
        "or pick Start the engines for me in the pause menu."}},
    {"Weapons", {
        "Arm: press L and R together, or tap ARM",
        "Armed, in the air: X (hold) fires the gun",
        "Circle: drop a bomb, or fire rockets or a Maverick",
        "Triangle: next weapon    Square: lock the next target",
        "Mavericks need a lock. GBU-12 bombs steer to the lock.",
        "Aim with the HUD: put the gun circle or the bomb dot on the target",
        "Pod: with a Maverick or GBU-12, tap the TGP screen to zoom it",
        "for its heat camera, then tap a vehicle to lock it",
        "MiGs: pick AIM-9, put the MiG in the circle, wait for the tone, Circle",
        "Gun on a MiG: put the small ring on it",
        "Load weapons: pause menu, when parked at a base"}},
    {"War & radio", {
        "The war: main menu > Campaign",
        "Parked at your base, pause and pick Missions",
        "Fly the mission, then land at base for the debrief",
        "Lessons: main menu > Training, or pause > Training lessons",
        "Radio: tap RADIO for the tower, Magic (AWACS), your mission or Warthog 2",
        "Wingman: ATTACK sends Warthog 2 at targets, REJOIN calls it back",
        "In trouble: pull the yellow seat handle twice, tap EJECT twice,",
        "or pick Eject! in the pause menu",
        "Under the chute the left stick steers. A helicopter comes for you.",
        "Gear up on landing means a belly slide"}},
    {"On foot", {
        "Tap WALK when the jet is stopped to climb out",
        "Left stick: walk    R: run    Circle: jump    X: use",
        "Walk through a doorway at the base to go inside the rooms",
        "The car by the jet drives to the main base:",
        "R: go    L: brake    X: get out",
        "Back to the jet: pause > Back to the cockpit"}},
    {"Touch", {
        "CAM: next camera    TIME: speed up time (autopilot on, up high)",
        "WALK: climb out    MAP: world map    MENU: pause",
        "NVG: night vision goggles    ARM: weapons on or off",
        "RADIO: radio calls    ATTACK / REJOIN: your wingman",
        "EJECT shows when the jet is badly hurt: tap it twice",
        "A tap just next to a button still counts",
        "In the cockpit: tap a switch to flip it, tap a knob's left or right side",
        "Tap a cockpit screen to zoom it, tap outside it to close it",
        "The right stick turns the pod while its screen is zoomed"}},
    {"B-1B", {
        "Main menu: B-1B Lancer. Or Hangar at the main base",
        "Start: battery on, APU on, START L and R (left console)",
        "Throttles and wing sweep lever: centre pedestal",
        "Wing sweep: 15 for take-off, sweep back for speed",
        "Weapon bay and arming: left panel under the gauges",
        "Fly: autopilot on, then WALK to move around inside",
        "Left stick: walk   Right stick: look   X: back to the cockpit",
        "Tap switches and levers to use them while walking",
        "Use the middle aisle between the seats to get to the back",
        "COPILOT: FLY hands him the plane, FIND marks 3, MARK marks what you see",
        "TIME works only while the copilot flies   X: back to the cockpit"}},
    {"Credits", {
        "A-10 model: \"A-10 Thunderbolt II - Free\" by bohmerang (skfb.ly/oLXBn)",
        "License: CC BY-NC-SA 4.0, remade low-poly for the Vita",
        "Warthog is free and not for sale"}},
};
#endif
#define HELP_PAGES ((int)(sizeof HELP / sizeof HELP[0]))
#define HELP_TAB_Y 58
#define HELP_TAB_H 44
static int help_page;

static float help_tab_x(int i) { return 40 + i * (SCREEN_W - 80) / (float)HELP_PAGES; }

/* ---- the airport map page (world map menu, page 2): a top-down diagram of the airfield you are at ----
 * The goal is the same field the tower and ATIS use (the nearest airport within radio range). It is
 * drawn from the airport's real runway length, width and heading, the apron, and the main base's
 * taxi lane and turn-offs (scene.c and traffic.c). The forward strip and any other field have no
 * taxiway data in the game, so a simple set is drawn there: a parallel taxiway, links to both ends
 * of the runway and a link to the parking apron. Runway numbers point the way the runway heading
 * runs, like the numbers painted on the runway. Your aircraft is marked live, every frame. */
#define APMAP_PI 3.14159265f

typedef struct { float ox, oy, s; } ApMap;   /* world (x east, z north) to screen pixels, north up */

static void apmap_xy(const ApMap *m, double x, double z, float *sx, float *sy)
{
    *sx = m->ox + (float)(x * m->s);
    *sy = m->oy - (float)(z * m->s);
}

static void apmap_local(const Airport *ap, const ApMap *m, double al, double ac, float *sx, float *sy)
{
    double x, z;
    airport_point(ap, al, ac, &x, &z);
    apmap_xy(m, x, z, sx, sy);
}

static void apmap_line(const Airport *ap, const ApMap *m, double al0, double ac0, double al1, double ac1, float w, u32 col)
{
    float x0, y0, x1, y1;
    apmap_local(ap, m, al0, ac0, &x0, &y0);
    apmap_local(ap, m, al1, ac1, &x1, &y1);
    gfx_line(x0, y0, x1, y1, w, col);
}

/* text turned to a heading: the top of each digit points along hdg (screen: sin hdg, -cos hdg),
 * so a runway number reads right when you fly onto that end of the runway */
static void apmap_rot_text(float cx, float cy, float px, float hdg, const char *s, u32 col, u32 plate)
{
    float fx = sinf(hdg), fy = -cosf(hdg);   /* forward */
    float rx = cosf(hdg), ry = sinf(hdg);    /* to the right when facing hdg */
    float dx = -fx, dy = -fy;                /* down the face of the letters */
    int n = (int)strlen(s);
    if (n <= 0) return;
    float total = (n * 6 - 1) * px, hw = total * 0.5f, hh = 3.5f * px;
    if (plate) {
        float pw = hw + px * 1.7f, ph = hh + px * 1.5f;
        gfx_quad(cx - rx * pw - dx * ph, cy - ry * pw - dy * ph, cx + rx * pw - dx * ph, cy + ry * pw - dy * ph,
                 cx + rx * pw + dx * ph, cy + ry * pw + dy * ph, cx - rx * pw + dx * ph, cy - ry * pw + dy * ph, plate);
    }
    for (int k = 0; k < n; k++) {
        const unsigned char *g = font5x7_glyph((unsigned char)s[k]);
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++) {
                if (!(g[c] & (1 << r))) continue;
                float lx = -hw + (k * 6 + c + 0.5f) * px, ly = -hh + (r + 0.5f) * px;
                float x = cx + rx * lx + dx * ly, y = cy + ry * lx + dy * ly;
                float ex = rx * px * 0.54f, ey = ry * px * 0.54f, gx = dx * px * 0.54f, gy = dy * px * 0.54f;
                gfx_quad(x - ex - gx, y - ey - gy, x + ex - gx, y + ey - gy, x + ex + gx, y + ey + gy, x - ex + gx, y - ey + gy, col);
            }
    }
}

static void apmap_tw_label(const Airport *ap, const ApMap *m, double al, double ac, float size, const char *s, u32 col)
{
    float sx, sy;
    apmap_local(ap, m, al, ac, &sx, &sy);
    gfx_text(sx + size * 0.8f, sy - size * 0.55f, size, col, s);
}

/* the field the player is using: the tower's airport (the same one the ATIS is for), or the
 * nearest airport if out of tower range */
static int airport_map_field(Airport *ap)
{
    double x, z;
    if (radio_tower(ap, NULL, 0)) return 1;
    here_pos(&x, &z);
    return airport_nearest(x, z, 2, ap);
}

static void airport_map_draw(void)
{
    float px0 = 46, px1 = SCREEN_W - 46;
    float py0 = 52, py1 = SCREEN_H - 56;
    char buf[128];
    gfx_rect(px0, py0, px1 - px0, py1 - py0, RGBA(6, 12, 22, 245));
    gfx_frame(px0, py0, px1 - px0, py1 - py0, 1.5f, RGBA(120, 140, 160, 120));
    Airport ap;
    if (!airport_map_field(&ap)) {
        gfx_text_c(SCREEN_W / 2, (py0 + py1) / 2 - 12, 20, C_DIM, "No airfield nearby");
        return;
    }
    float ui = SCREEN_H / 544.0f;   /* a little bigger on the PC's larger layouts */
    /* runway numbers, worked out the same way as the painted numbers in scene.c */
    int num = (int)floorf(ap.hdg * 57.29578f / 10.0f + 0.5f);
    num = ((num - 1) % 36 + 36) % 36 + 1;
    int num2 = (num + 17) % 36 + 1;
    /* the diagram's box, fitted round the runway, apron and taxiways, north up */
    double al0 = -ap.len / 2 - 80, al1 = ap.len / 2 + 80;
    double ac0 = -ap.width / 2 - 70, ac1 = airport_apron_far(&ap) + 60;
    double minx = 1e30, maxx = -1e30, minz = 1e30, maxz = -1e30;
    const double ca[4][2] = {{al0, ac0}, {al0, ac1}, {al1, ac0}, {al1, ac1}};
    for (int i = 0; i < 4; i++) {
        double x, z;
        airport_point(&ap, ca[i][0], ca[i][1], &x, &z);
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (z < minz) minz = z;
        if (z > maxz) maxz = z;
    }
    float mx0 = px0 + 14, mx1 = px1 - 14, my0 = py0 + 34, my1 = py1 - 22;
    double dx = maxx - minx, dz = maxz - minz;
    if (dx < 1) dx = 1;
    if (dz < 1) dz = 1;
    ApMap m;
    m.s = (float)fmin((mx1 - mx0) / dx, (my1 - my0) / dz);
    m.ox = (float)((mx0 + mx1) * 0.5 - (minx + maxx) * 0.5 * m.s);
    m.oy = (float)((my0 + my1) * 0.5 + (minz + maxz) * 0.5 * m.s);
    /* apron: the paved parking and building strip on the right of the runway's start */
    double apron_far = airport_apron_far(&ap), apron_len = airport_apron_len(&ap);
    double az0 = -ap.len / 2 + 20, az1 = -ap.len / 2 + apron_len;
    {
        float q[8];
        apmap_local(&ap, &m, az0, ap.width / 2 + 12, &q[0], &q[1]);
        apmap_local(&ap, &m, az1, ap.width / 2 + 12, &q[2], &q[3]);
        apmap_local(&ap, &m, az1, apron_far, &q[4], &q[5]);
        apmap_local(&ap, &m, az0, apron_far, &q[6], &q[7]);
        gfx_poly(q, 4, RGB(52, 62, 76));
    }
    /* taxiways: yellow, thinner than the runway */
    u32 tw_c = RGB(225, 195, 95), tw_txt = RGB(240, 215, 140);
    float tw_w = fmaxf(3.0f, (float)(16.0 * m.s));
    float lbl = 12.0f * ui;
    int paved = airport_has_base(&ap) && !fob_is(&ap);
    if (paved) {
        /* the main base's real taxi lane and five turn-offs (scene.c, traffic.c) */
        double lane = ap.width / 2 + 40, lane0 = az1, lane1 = ap.len / 2 - 60;
        apmap_line(&ap, &m, lane0, lane, lane1, lane, tw_w, tw_c);
        float ex[6];
        int ne = traffic_exits((float)ap.len, ex, 6);
        for (int i = 0; i < ne; i++) apmap_line(&ap, &m, ex[i], ap.width / 2, ex[i], lane, tw_w * 0.9f, tw_c);
        apmap_tw_label(&ap, &m, (lane0 + lane1) * 0.5, lane, lbl, "A", tw_txt);
        for (int i = 0; i < ne; i++) {
            snprintf(buf, sizeof buf, "A%d", i + 1);
            apmap_tw_label(&ap, &m, ex[i], lane, lbl, buf, tw_txt);
        }
    } else {
        /* no taxiway data here (the forward strip): a simple parallel taxiway, links to both
         * runway ends and a link into the parking apron */
        double lane = ap.width / 2 + 42, lane0 = -ap.len / 2 + 80, lane1 = ap.len / 2 - 80;
        AirportSpot ramp = airport_spot_ramp(&ap);
        double park_al = -ap.len / 2 + apron_len * 0.62;
        apmap_line(&ap, &m, lane0, lane, lane1, lane, tw_w, tw_c);
        apmap_line(&ap, &m, lane0, ap.width / 2, lane0, lane, tw_w * 0.9f, tw_c);
        apmap_line(&ap, &m, lane1, ap.width / 2, lane1, lane, tw_w * 0.9f, tw_c);
        apmap_line(&ap, &m, park_al, lane, park_al, ramp.across, tw_w * 0.9f, tw_c);
        apmap_tw_label(&ap, &m, (lane0 + lane1) * 0.5, lane, lbl, "A", tw_txt);
        apmap_tw_label(&ap, &m, park_al, lane, lbl, "A1", tw_txt);
        apmap_tw_label(&ap, &m, lane0, lane, lbl, "A2", tw_txt);
        apmap_tw_label(&ap, &m, lane1, lane, lbl, "A3", tw_txt);
    }
    /* runway: a thick line along the real runway heading */
    float rw_w = fmaxf(9.0f, (float)(ap.width * m.s));
    apmap_line(&ap, &m, -ap.len / 2, 0, ap.len / 2, 0, rw_w + 2, RGB(18, 24, 32));
    apmap_line(&ap, &m, -ap.len / 2, 0, ap.len / 2, 0, rw_w, RGB(96, 102, 112));
    double c0 = -ap.len / 2 + 190, c1 = ap.len / 2 - 190;
    for (double al = c0; al < c1; al += 120) {
        double e = al + 60 < c1 ? al + 60 : c1;
        apmap_line(&ap, &m, al, 0, e, 0, fmaxf(1.2f, 1.1f * ui), RGBA(235, 235, 225, 135));
    }
    /* the runway numbers at each end, turned with the runway heading */
    float dpx = 2.9f * ui;
    double inset = fmin(330.0, fmax(100.0, ap.len * 0.135));
    {
        float sx, sy;
        apmap_local(&ap, &m, -ap.len / 2 + inset, 0, &sx, &sy);
        snprintf(buf, sizeof buf, "%02d", num);
        apmap_rot_text(sx, sy, dpx, ap.hdg, buf, RGB(245, 245, 240), RGBA(12, 18, 26, 235));
        apmap_local(&ap, &m, ap.len / 2 - inset, 0, &sx, &sy);
        snprintf(buf, sizeof buf, "%02d", num2);
        apmap_rot_text(sx, sy, dpx, ap.hdg + APMAP_PI, buf, RGB(245, 245, 240), RGBA(12, 18, 26, 235));
    }
    /* the player's aircraft: live position and heading, clamped to the edge when it is off the map */
    float asx, asy;
    apmap_xy(&m, G.ac.x, G.ac.z, &asx, &asy);
    int clipped = 0;
    float bx0 = mx0 + 10, bx1 = mx1 - 10, by0 = my0 + 10, by1 = my1 - 10;
    if (asx < bx0) { asx = bx0; clipped = 1; }
    if (asx > bx1) { asx = bx1; clipped = 1; }
    if (asy < by0) { asy = by0; clipped = 1; }
    if (asy > by1) { asy = by1; clipped = 1; }
    {
        float h = G.ac.heading, sn = sinf(h), cs = cosf(h), k = ui;
        gfx_tri(asx + sn * 15 * k, asy - cs * 15 * k, asx - cs * 9 * k - sn * 9 * k, asy - sn * 9 * k + cs * 9 * k,
                asx + cs * 9 * k - sn * 9 * k, asy + sn * 9 * k + cs * 9 * k, RGB(12, 18, 26));
        gfx_tri(asx + sn * 12 * k, asy - cs * 12 * k, asx - cs * 7 * k - sn * 7 * k, asy - sn * 7 * k + cs * 7 * k,
                asx + cs * 7 * k - sn * 7 * k, asy + sn * 7 * k + cs * 7 * k, RGB(120, 220, 255));
    }
    /* the field's name, code, ownership state and runway pair at the top */
    gfx_text(px0 + 14, py0 + 8, 18, C_ACC, ap.name);
    gfx_text(px0 + 14 + gfx_text_width(18, ap.name) + 10, py0 + 12, 13, C_DIM, ap.code);
    {
        char ws[48];
        u32 wc = C_DIM;
        war_airport_state(&ap, ws, sizeof ws, &wc);
        if (ws[0]) gfx_text_r(px1 - 14, py0 + 6, 14, wc, ws);
        snprintf(buf, sizeof buf, "RWY %02d/%02d   north up", num, num2);
        gfx_text_r(px1 - 14, py0 + 24, 12, C_DIM, buf);
    }
    /* small legend inside the map, and the distance to the field when the arrow is at the edge */
    {
        float ly = py1 - 18, lx = px0 + 14;
        gfx_rect(lx, ly + 4, 16, 5, RGB(96, 102, 112));
        gfx_text(lx + 22, ly, 12, C_DIM, "runway");
        lx += 22 + gfx_text_width(12, "runway") + 24;
        gfx_rect(lx, ly + 4, 16, 4, tw_c);
        gfx_text(lx + 22, ly, 12, C_DIM, "taxiway");
        lx += 22 + gfx_text_width(12, "taxiway") + 24;
        gfx_tri(lx + 7, ly + 1, lx, ly + 11, lx + 14, ly + 11, RGB(120, 220, 255));
        gfx_text(lx + 20, ly, 12, C_DIM, "you");
        if (clipped) {
            snprintf(buf, sizeof buf, "Your aircraft is %.1f km from the field", world_dist(G.ac.x, G.ac.z, ap.x, ap.z) / 1000.0);
            gfx_text_r(px1 - 14, ly, 12, C_WARN, buf);
        }
    }
    #ifdef WARTHOG_PC
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 14, C_DIM, "Map 2 of 2: airport     L / R: world map     Esc: back");
    #else
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 14, C_DIM, "Map 2 of 2: airport     L / R: world map     O: back");
    #endif
}

static void help_draw(void)
{
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Controls");
    if (help_page < 0 || help_page >= HELP_PAGES) help_page = 0;
    float tw = (SCREEN_W - 80) / (float)HELP_PAGES;
    for (int i = 0; i < HELP_PAGES; i++) {
        float x = help_tab_x(i);
        int on = i == help_page;
        gfx_rect(x + 2, HELP_TAB_Y, tw - 4, HELP_TAB_H, on ? RGBA(80, 160, 230, 150) : RGBA(8, 14, 24, 150));
        gfx_frame(x + 2, HELP_TAB_Y, tw - 4, HELP_TAB_H, 2, on ? RGBA(160, 220, 255, 220) : RGBA(120, 140, 160, 90));
        float size = 16, w = gfx_text_width(size, HELP[i].tab);
        if (w > tw - 14) size *= (tw - 14) / w;
        gfx_text_c(x + tw / 2, HELP_TAB_Y + HELP_TAB_H / 2 - size * 0.55f, size, on ? C_TEXT : C_DIM, HELP[i].tab);
    }
    {
        const HelpPage *pg = &HELP[help_page];
        float y = HELP_TAB_Y + HELP_TAB_H + 18;
        for (int i = 0; i < 13 && pg->lines[i]; i++) {
            const char *l = pg->lines[i];
            float size = 18, w = gfx_text_width(size, l), room = SCREEN_W - 120;
            if (w > room) size *= room / w;   /* shrink a long line so it fits */
            gfx_text(60, y, size, C_TEXT, l);
            y += 29;
        }
    }
    char foot[96];
    #ifdef WARTHOG_PC
    snprintf(foot, sizeof foot, "Page %d of %d     left / right or click a tab: turn the page     Esc: back", help_page + 1, HELP_PAGES);
#else
    snprintf(foot, sizeof foot, "Page %d of %d     L / R or tap a tab: turn the page     O: back", help_page + 1, HELP_PAGES);
#endif
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 14, C_DIM, foot);
}

static void help_input(const Input *in)
{
    int before = help_page;
    if (in->pressed & (BTN_R | BTN_RIGHT)) help_page = (help_page + 1) % HELP_PAGES;
    if (in->pressed & (BTN_L | BTN_LEFT)) help_page = (help_page + HELP_PAGES - 1) % HELP_PAGES;
    if (in->tapped && in->ty >= HELP_TAB_Y - 8 && in->ty < HELP_TAB_Y + HELP_TAB_H + 8 && in->tx >= 40 && in->tx < SCREEN_W - 40)
        help_page = (int)((in->tx - 40) / ((SCREEN_W - 80) / (float)HELP_PAGES));
    if (help_page >= HELP_PAGES) help_page = HELP_PAGES - 1;
    if (help_page != before) { audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f); return; }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) G.mode = help_from;
    else if (in->tapped && in->ty > SCREEN_H - 60) G.mode = help_from;   /* a tap on the line at the bottom */
}

/* which controls page is showing, and turning to one, for the tests */
int ui_help_page(void) { return help_page; }
int ui_help_pages(void) { return HELP_PAGES; }

/* ---- loadout: what hangs on the 11 hardpoints ---- */

static int g_preset;
#define LO_ROWS 13            /* the preset, 11 stations, done */
#define LO_Y 70
#define LO_ROW 30

static const char *station_where(int i)
{
    static const char *w[AC_STATIONS] = {"left wing tip", "left wing", "left wing", "left wing root", "left of body", "under the body",
                                         "right of body", "right wing root", "right wing", "right wing", "right wing tip"};
    if (G.ac.type == PLANE_AH64) {
        static const char *h[AC_STATIONS] = {"-", "left outer pylon", "-", "left inner pylon", "-", "-",
                                             "-", "right inner pylon", "-", "right outer pylon", "-"};
        return h[i];
    }
    if (G.ac.type == PLANE_F18) {
        static const char *f[AC_STATIONS] = {"left wing tip", "left outer pylon", "left middle pylon", "left inner pylon",
                                             "left of body", "centre line", "right of body", "right inner pylon",
                                             "right middle pylon", "right outer pylon", "right wing tip"};
        return f[i];
    }
    if (G.ac.type == PLANE_B1B) {
        static const char *b[AC_STATIONS] = {"bay 1 left", "bay 1 right", "bay 2 left", "bay 2 right", "bay 3 left", "bay 3 right",
                                             "bay 4 left", "bay 4 right", "bay 5 left", "bay 5 right", "bay 5 centre"};
        return b[i];
    }
    return w[i];
}

static void loadout_draw(void)
{
    const Aircraft *a = &G.ac;
    char buf[96];
    menu_box(120, 14, SCREEN_W - 240, SCREEN_H - 28, "Load weapons");
    float x = 140, w = SCREEN_W - 280;
    for (int r = 0; r < LO_ROWS; r++) {
        float y = LO_Y + r * LO_ROW + (r == LO_ROWS - 1 ? 8 : 0);
        if (r == G.cursor2) gfx_rect(x, y, w, LO_ROW - 3, RGBA(80, 160, 230, 110));
        if (r == 0) {
            snprintf(buf, sizeof buf, "<  Ready-made: %s  >", loadout_name(g_preset));
            gfx_text(x + 14, y + 5, 18, C_ACC, buf);
        } else if (r <= AC_STATIONS) {
            int st = r - 1, k = a->stores[st];
            snprintf(buf, sizeof buf, "%2d  %s", st + 1, station_where(st));
            gfx_text(x + 14, y + 6, 16, C_DIM, buf);
            gfx_text(x + 268, y + 5, 17, k ? C_TEXT : RGBA(140, 150, 160, 160), k ? store_full_name(k) : "empty");
            if (r == G.cursor2) gfx_text_r(x + w - 12, y + 6, 15, C_ACC, "< >");
        } else {
            gfx_text(x + 14, y + 5, 18, C_GOOD, "Load and close");
        }
    }
    int kg = 0;
    for (int i = 0; i < AC_STATIONS; i++) kg += store_mass(a->stores[i]);
    if (a->type == PLANE_AH64) snprintf(buf, sizeof buf, "Weapons weigh %d kg (a heavier Apache needs more power to hover).  Gun: 1200 rounds", kg);
    else if (a->type == PLANE_B1B) snprintf(buf, sizeof buf, "Weapons weigh %d kg (a heavier bomber needs more runway and turns slower).  11 stations in the belly bay", kg);
    else snprintf(buf, sizeof buf, "Weapons weigh %d kg (a heavier jet needs more runway and turns slower).  Gun: %d rounds", kg, GUN_ROUNDS);
    float sz = 14, tw = gfx_text_width(sz, buf);
    if (tw > w - 20) sz *= (w - 20) / tw;
    gfx_text(x + 10, LO_Y + LO_ROWS * LO_ROW + 18, sz, C_DIM, buf);
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 15, C_DIM, "up/down: choose   left/right: change   X: done   O: back");
}

static void loadout_change(int row, int d)
{
    Aircraft *a = &G.ac;
    if (row == 0) {
        g_preset = (g_preset + d + NUM_LOADOUTS) % NUM_LOADOUTS;
        loadout_apply(a, g_preset);
    } else if (row <= AC_STATIONS) {
        int st = row - 1;
        const int *list = loadout_station_stores(st);
        int n = 0, at = 0;
        while (list[n] >= 0) { if (list[n] == a->stores[st]) at = n; n++; }
        at = (at + d + n) % n;
        a->stores[st] = (unsigned char)list[at];
    } else return;
    audio_play(SND_CLICK_KNOB, 0.5f, 1.0f);
}

static int g_lo_tanks0, g_lo_brief;
static unsigned char g_lo_stores0[AC_STATIONS];   /* what hung on the jet when the loadout opened */

/* opens the loadout screen (from the pause menu, or from the briefing with the suggested loadout) */
static void loadout_open(int from_brief)
{
    g_lo_tanks0 = ac_tanks(&G.ac);
    memcpy(g_lo_stores0, G.ac.stores, sizeof g_lo_stores0);
    g_lo_brief = from_brief;
    if (from_brief) { g_preset = CAMP.m.loadout; loadout_apply(&G.ac, g_preset); }
    G.mode = M_LOADOUT;
    G.cursor2 = from_brief ? LO_ROWS - 1 : 0;
}

static void loadout_close(void)
{
    Aircraft *a = &G.ac;
    if (G.set.crew && crew_can_work()) {
        /* the ground crew come out and do it: the loaders swap the stores one pylon at a time */
        unsigned char want[AC_STATIONS];
        memcpy(want, a->stores, sizeof want);
        memcpy(a->stores, g_lo_stores0, sizeof want);
        int jobs = CREW_ARM | (crew_jet_hurt() ? CREW_FIX : 0);
        crew_start(jobs, want, 0);
        audio_play(SND_GEAR, 0.4f, 1.3f);
        toast(C_GOOD, "Loaders on the way. Tap SKIP to finish now");
    } else {
    weapons_rearm();
    /* new fuel tanks come full; tanks taken off take their fuel with them */
    int d = ac_tanks(a) - g_lo_tanks0;
    if (d > 0) a->fuel += d * TANK_FUEL_KG;
    if (a->fuel > ac_fuel_max(a)) a->fuel = ac_fuel_max(a);
    audio_play(SND_GEAR, 0.4f, 1.3f);
    toast(C_GOOD, d > 0 ? "Weapons loaded, gun and fuel tanks full" : "Weapons loaded and the gun is full");
    }
    /* from the ops building at the main base: you head out to the jet */
    if (G.back_mode == M_WALK) { game_back_to_cockpit(); G.back_mode = M_FLY; }
    else G.mode = M_FLY;
    if (g_lo_brief) { g_lo_brief = 0; campaign_start(); }
}

/* ---- the campaign briefing and debrief ---- */

static int g_pilot_page;   /* the briefing is showing the pilot record */
static int g_squad_page, g_squad_cur;   /* the briefing is showing the squadron, and the row picked */

/* text that shrinks to fit maxw */
static void text_fit(float x, float y, float size, float maxw, u32 c, const char *t)
{
    float w = gfx_text_width(size, t);
    if (w > maxw) size *= maxw / w;
    gfx_text(x, y, size, c, t);
}

static int g_pilot_tab, g_log_top;   /* the record's page (this war, career, logbook) and the logbook's top row */
#define LOG_ROWS 15
static const char *PILOT_TAB[3] = {"This war", "Career", "Logbook"};

/* the rank: its insignia, its name, and how far there is to the next one */
static void pilot_rank_head(char *buf, size_t n)
{
    int cs = campaign_career_score(), r = campaign_rank(cs);
    campaign_insignia(64, 62, 28, r);
    snprintf(buf, n, "%s \"Warthog\"", campaign_rank_name(r));
    gfx_text(118, 60, 22, C_TEXT, buf);
    if (r + 1 < CAMP_RANKS) {
        int a = campaign_rank_score(r), b = campaign_rank_score(r + 1);
        float f = (float)(cs - a) / (float)(b - a);
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        gfx_rect(56, 98, 360, 10, RGBA(255, 255, 255, 30));
        gfx_rect(56, 98, 360 * f, 10, C_ACC);
        snprintf(buf, n, "Career score %d   %s at %d", cs, campaign_rank_short(r + 1), b);
        gfx_text(430, 95, 14, C_DIM, buf);
    } else {
        snprintf(buf, n, "Career score %d   the top rank", cs);
        gfx_text(56, 95, 14, C_DIM, buf);
    }
}

static void medal_ribbon(float x, float y, float w, float h, int i, int won)
{
    gfx_rect(x, y, w, h, won ? campaign_medal_colour(i) : RGBA(110, 110, 110, 120));
    gfx_rect(x + w * 0.4f, y, w * 0.2f, h, won ? RGB(240, 240, 240) : RGBA(150, 150, 150, 120));
    gfx_frame(x, y, w, h, 1, RGBA(0, 0, 0, 150));
}

static void pilot_war(char *buf, size_t n)
{
    const Pilot *p = &CAMP.rec;
    pilot_rank_head(buf, n);
    float y = 128;
    int mins = (int)(p->flight_secs / 60);
    #define LROW(...) do { snprintf(buf, n, __VA_ARGS__); gfx_text(60, y, 15, C_TEXT, buf); y += 24; } while (0)
    LROW("Day %d of war %d   Score this war: %d", CAMP.day, career_war(), CAMP.score);
    LROW("Sorties: %d   done %d   failed %d", CAMP.sorties, CAMP.wins, CAMP.losses);
    LROW("Combat flying: %d h %02d min", mins / 60, mins % 60);
    LROW("Landings at base: %d   Jets lost: %d", p->landings, p->crashes);
    LROW("Gun rounds fired: %d", p->rounds);
    LROW("Bombs, rockets, missiles: %d", p->stores);
    LROW("Pilots rescued: %d   Helos home: %d", p->rescues, p->helos_home);
    if (p->fr_hits) LROW("Friendlies hit: %d", p->fr_hits);
    #undef LROW
    y = 128;
    snprintf(buf, n, "Destroyed yourself: %d", campaign_kills());
    gfx_text(580, y, 15, C_TEXT, buf); y += 26;
    static const int order[] = {TGT_TANK, TGT_TRUCK, TGT_AAA, TGT_SAM, TGT_MANPADS, TGT_BUNKER};
    for (int i = 0; i < 6; i++) {
        snprintf(buf, n, "%s: %d", weapons_target_name(order[i]), p->kills[order[i]]);
        gfx_text(596, y, 14, C_DIM, buf); y += 22;
    }
    snprintf(buf, n, "MiGs: %d", p->kills[CAMP_MIG_KILLS]);
    gfx_text(596, y, 14, C_DIM, buf); y += 22;
    snprintf(buf, n, "Wingmen: %d destroyed, %d lost", p->wing_kills, p->wing_lost);
    gfx_text(580, y + 4, 14, C_DIM, buf);
    /* the medals won in this war */
    gfx_text(56, 352, 16, C_ACC, "Medals this war");
    int k = 0;
    for (int i = 0; i < CAMP_MEDALS; i++) {
        if (!((p->medals >> i) & 1)) continue;
        float mx = 56 + (k % 4) * 214, my = 382 + (k / 4) * 30;
        medal_ribbon(mx, my + 2, 34, 13, i, 1);
        gfx_text(mx + 42, my, 14, C_TEXT, campaign_medal_name(i));
        k++;
    }
    if (!k) gfx_text(56, 384, 14, C_DIM, "None yet. The Career page says how each one is won.");
}

static void pilot_career(char *buf, size_t n)
{
    pilot_rank_head(buf, n);
    float y = 128;
    int mins = (int)((CAREER.flight_secs + CAMP.rec.flight_secs) / 60);
    #define LROW(...) do { snprintf(buf, n, __VA_ARGS__); gfx_text(60, y, 15, C_TEXT, buf); y += 24; } while (0)
    if (CAREER.wars) LROW("War %d. Before it: %d won, %d lost", career_war(), CAREER.won, CAREER.lost);
    else LROW("Your first war");
    LROW("Sorties in every war: %d", CAREER.sorties + CAMP.sorties);
    LROW("Combat flying: %d h %02d min", mins / 60, mins % 60);
    LROW("Enemy destroyed: %d", CAREER.kills + campaign_kills());
    #undef LROW
    /* the ladder of ranks, yours lit */
    int r = campaign_rank(campaign_career_score());
    for (int i = 0; i < CAMP_RANKS; i++) {
        float ry = 230 + i * 25;
        if (i == r) gfx_rect(52, ry - 3, 380, 24, RGBA(80, 160, 230, 90));
        campaign_insignia(66, ry, 17, i);
        gfx_text(106, ry - 1, 15, i <= r ? C_TEXT : C_DIM, campaign_rank_name(i));
        snprintf(buf, n, "%d", campaign_rank_score(i));
        gfx_text_r(424, ry - 1, 14, C_DIM, buf);
    }
    /* every medal: grey until won, then how many times and when the first was */
    for (int i = 0; i < CAMP_MEDALS && i < CAREER_MEDALS; i++) {
        float mx = 448 + (i % 2) * 236, my = 128 + (i / 2) * 62;
        int won = (CAREER.medals >> i) & 1;
        medal_ribbon(mx, my + 3, 34, 14, i, won);
        text_fit(mx + 42, my, 15, 186, won ? C_TEXT : C_DIM, campaign_medal_name(i));
        text_fit(mx + 42, my + 19, 11, 186, C_DIM, campaign_medal_why(i));
        if (won) {
            if (CAREER.medal_count[i] > 1) snprintf(buf, n, "%d times, first in war %d day %d", CAREER.medal_count[i], CAREER.medal_war[i], CAREER.medal_day[i]);
            else snprintf(buf, n, "Won in war %d, day %d", CAREER.medal_war[i], CAREER.medal_day[i]);
            text_fit(mx + 42, my + 34, 11, 186, C_GOOD, buf);
        }
    }
}

static void pilot_log(char *buf, size_t n)
{
    int cnt = career_log_count();
    if (!cnt) {
        gfx_text_c(SCREEN_W / 2, 200, 17, C_TEXT, "No sorties in the logbook yet.");
        gfx_text_c(SCREEN_W / 2, 230, 15, C_DIM, "Every sortie you fly from now on is written in here.");
        return;
    }
    const float cx[8] = {52, 130, 292, 424, 552, 610, 680, SCREEN_W - 52};
    static const char *head[7] = {"When", "Mission", "Conditions", "Result", "Kills", "Score", "Wingman"};
    for (int c = 0; c < 7; c++) gfx_text(cx[c], 66, 13, C_ACC, head[c]);
    gfx_rect(52, 86, SCREEN_W - 104, 1, RGBA(120, 200, 255, 90));
    if (g_log_top > cnt - LOG_ROWS) g_log_top = cnt - LOG_ROWS;
    if (g_log_top < 0) g_log_top = 0;
    for (int i = 0; i < LOG_ROWS && g_log_top + i < cnt; i++) {
        const LogEntry *e = career_log_get(g_log_top + i);
        float y = 92 + i * 25;
        if (i & 1) gfx_rect(52, y - 2, SCREEN_W - 104, 24, RGBA(255, 255, 255, 12));
        #define CELL(c, col, t) text_fit(cx[c], y, 14, cx[(c) + 1] - cx[c] - 8, col, t)
        snprintf(buf, n, "W%d day %d", e->war, e->day);
        CELL(0, C_DIM, buf);
        CELL(1, C_TEXT, campaign_type_name(e->type));
        char sky[24];
        snprintf(sky, sizeof sky, "%s", campaign_sky_name(e->sky));
        if (sky[0] >= 'A' && sky[0] <= 'Z') sky[0] = (char)(sky[0] - 'A' + 'a');
        snprintf(buf, n, "%s, %s", campaign_when_name(e->when), sky);
        CELL(2, e->when == WHEN_DAY && e->sky == SKY_CLEAR ? C_DIM : C_ACC, buf);
        static const char *res[3] = {"Failed", "Part done", "Done"};
        snprintf(buf, n, "%s%s", res[e->result], e->crashed ? ", jet lost" : "");
        CELL(3, e->crashed || e->result == 0 ? C_BAD : e->result == 2 ? C_GOOD : C_WARN, buf);
        if (e->migs) snprintf(buf, n, "%d+%dM", e->kills - e->migs, e->migs);
        else snprintf(buf, n, "%d", e->kills);
        CELL(4, C_TEXT, buf);
        snprintf(buf, n, "%+d", e->score);
        CELL(5, e->score >= 0 ? C_TEXT : C_BAD, buf);
        if (e->wing[0]) {
            static const char *ws[4] = {"", "", " (hurt)", " (lost)"};
            snprintf(buf, n, "%s%s", e->wing, ws[e->wing_state & 3]);
            CELL(6, e->wing_state == LW_LOST ? C_BAD : e->wing_state == LW_HURT ? C_WARN : C_TEXT, buf);
        } else CELL(6, C_DIM, "alone");
        #undef CELL
    }
    snprintf(buf, n, "Sorties %d-%d of %d, newest first", g_log_top + 1, g_log_top + LOG_ROWS < cnt ? g_log_top + LOG_ROWS : cnt, cnt);
    gfx_text_r(SCREEN_W - 56, 472, 13, C_DIM, buf);
}

static void pilot_draw(void)
{
    char buf[160];
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Pilot record");
    for (int i = 0; i < 3; i++) {   /* the three pages, as tabs in the title bar */
        float tx = 480 + i * 146;
        gfx_rect(tx, 18, 138, 32, i == g_pilot_tab ? RGBA(80, 160, 230, 200) : RGBA(255, 255, 255, 22));
        gfx_text_c(tx + 69, 24, 16, i == g_pilot_tab ? C_TEXT : C_DIM, PILOT_TAB[i]);
    }
    if (g_pilot_tab == 0) pilot_war(buf, sizeof buf);
    else if (g_pilot_tab == 1) pilot_career(buf, sizeof buf);
    else pilot_log(buf, sizeof buf);
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 14, C_DIM,
               g_pilot_tab == 2 ? "L/R: page   up/down: scroll   O: back to the missions" : "L/R or left/right: page   O: back to the missions");
}

/* returns 1 when the record is closed */
static int pilot_input(const Input *in)
{
    int t = g_pilot_tab;
    if (in->pressed & (BTN_R | (g_pilot_tab == 2 ? 0 : BTN_RIGHT))) t = (t + 1) % 3;
    if (in->pressed & (BTN_L | (g_pilot_tab == 2 ? 0 : BTN_LEFT))) t = (t + 2) % 3;
    if (g_pilot_tab == 2) {
        if (in->pressed & BTN_DOWN) g_log_top++;
        if (in->pressed & BTN_UP) g_log_top--;
        if (in->pressed & BTN_RIGHT) g_log_top += LOG_ROWS;
        if (in->pressed & BTN_LEFT) g_log_top -= LOG_ROWS;
        if (g_log_top > career_log_count() - LOG_ROWS) g_log_top = career_log_count() - LOG_ROWS;
        if (g_log_top < 0) g_log_top = 0;
    }
    if (in->tapped) {
        if (in->ty < 54 && in->tx >= 480 && in->tx < 480 + 3 * 146) t = (int)((in->tx - 480) / 146);
        else if (g_pilot_tab == 2 && in->ty > 86 && in->ty < 470 && career_log_count() > LOG_ROWS)
            g_log_top += in->ty < 278 ? -LOG_ROWS : LOG_ROWS;   /* the top half pages up, the bottom half down */
        else return 1;
    }
    if (t != g_pilot_tab) { g_pilot_tab = t; audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f); }
    return (in->pressed & (BTN_TRIANGLE | BTN_CIRCLE | BTN_START)) != 0;
}

/* "Resting, back on day 5" */
static void squad_status(const RPilot *p, char *buf, size_t n, u32 *col)
{
    switch (p->state) {
    case RS_READY: snprintf(buf, n, "Ready"); *col = C_GOOD; break;
    case RS_REST: snprintf(buf, n, "Resting, back day %d", p->day); *col = C_WARN; break;
    case RS_MISSING: snprintf(buf, n, "Missing: rescue on the board"); *col = C_BAD; break;
    default: snprintf(buf, n, "Captured"); *col = C_DIM; break;
    }
}

static void squad_draw(void)
{
    char buf[160];
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Squadron");
    gfx_text(56, 58, 15, C_DIM, "Pick who flies as Warthog 2. Pilots get better with every sortie they fly home.");
    gfx_text(70, 86, 13, C_DIM, "Pilot");
    gfx_text(330, 86, 13, C_DIM, "Level");
    gfx_text(520, 86, 13, C_DIM, "Sorties");
    gfx_text(600, 86, 13, C_DIM, "Kills");
    gfx_text(680, 86, 13, C_DIM, "Status");
    float y = 106;
    for (int i = 0; i < ROSTER_N; i++, y += 40) {
        const RPilot *p = roster_get(i);
        if (!p) continue;
        int sel = i == g_squad_cur, wing = i == roster_pick();
        gfx_rect(48, y, SCREEN_W - 96, 36, sel ? RGBA(80, 160, 230, 110) : RGBA(255, 255, 255, wing ? 40 : 14));
        if (wing) gfx_text(56, y + 9, 16, C_ACC, ">");
        gfx_text(70, y + 3, 18, p->state == RS_READY ? C_TEXT : C_DIM, p->call);
        gfx_text(70, y + 22, 11, C_DIM, p->name);
        /* the level: a pip for each, filled up to theirs, and how far to the next */
        for (int l = 0; l < RL_COUNT; l++)
            gfx_rect(330 + l * 14, y + 8, 10, 10, l <= p->level ? C_ACC : RGBA(255, 255, 255, 40));
        gfx_text(392, y + 5, 15, C_TEXT, roster_level_name(p->level));
        if (p->level + 1 < RL_COUNT) {
            int a = roster_xp_for(p->level), b = roster_xp_for(p->level + 1);
            float f = (float)(p->xp - a) / (float)(b - a);
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            gfx_rect(330, y + 25, 160, 4, RGBA(255, 255, 255, 30));
            gfx_rect(330, y + 25, 160 * f, 4, C_ACC);
        }
        snprintf(buf, sizeof buf, "%d", p->sorties);
        gfx_text(536, y + 8, 16, C_TEXT, buf);
        snprintf(buf, sizeof buf, "%d", p->kills);
        gfx_text(612, y + 8, 16, C_TEXT, buf);
        u32 col;
        squad_status(p, buf, sizeof buf, &col);
        gfx_text(680, y + 9, 14, col, buf);
    }
    snprintf(buf, sizeof buf, "Warthog 2 today: %s", roster_pick() >= 0 ? roster_get(roster_pick())->call : "nobody (you fly alone)");
    gfx_text(56, SCREEN_H - 72, 15, C_TEXT, buf);
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 15, C_DIM, "up/down: choose   X: fly with this pilot   square: fly alone   O: back");
}

static void squad_input(const Input *in)
{
    if (in->pressed & (BTN_CIRCLE | BTN_TRIANGLE | BTN_START)) { g_squad_page = 0; audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f); return; }
    int dir = (in->pressed & BTN_DOWN) ? 1 : (in->pressed & BTN_UP) ? -1 : 0;
    if (dir) {
        for (int k = 0; k < ROSTER_N; k++) {
            g_squad_cur = (g_squad_cur + dir + ROSTER_N) % ROSTER_N;
            if (roster_get(g_squad_cur)) break;
        }
        audio_play(SND_CLICK_BUTTON, 0.3f, 1.3f);
    }
    int choose = -2;
    if (in->pressed & BTN_CROSS) choose = g_squad_cur;
    if (in->pressed & BTN_SQUARE) choose = -1;
    if (in->tapped) {
        for (int i = 0; i < ROSTER_N; i++)
            if (roster_get(i) && in->tx > 48 && in->tx < SCREEN_W - 48 && in->ty >= 106 + i * 40 && in->ty < 142 + i * 40) {
                if (g_squad_cur == i) choose = i;
                g_squad_cur = i;
            }
    }
    if (choose > -2) {
        if (roster_set_pick(choose)) {
            CAMP.wing_off = roster_pick() < 0;
            campaign_save();
            audio_play(SND_CLICK_BUTTON, 0.6f, 1.1f);
        } else {
            const RPilot *p = roster_get(choose);
            if (p) toast(C_WARN, "%s can't fly today", p->call);
        }
    }
}

/* "Wingman: Hex" and a pip for each level */
static void wing_row(float x, float y)
{
    char buf[48];
    const RPilot *p = roster_get(roster_pick());
    if (!p) { gfx_text(x, y, 13, C_DIM, "Wingman: none"); return; }
    snprintf(buf, sizeof buf, "Wingman: %s", p->call);
    gfx_text(x, y, 13, C_TEXT, buf);
    float px = x + gfx_text_width(13, buf) + 10;
    for (int l = 0; l < RL_COUNT; l++) gfx_rect(px + l * 10, y + 3, 7, 7, l <= p->level ? C_ACC : RGBA(255, 255, 255, 40));
}

/* "Dusk, rain" */
static void brief_conditions(int i, char *buf, size_t n)
{
    char sky[16];
    snprintf(sky, sizeof sky, "%s", campaign_sky_name(CAMP.offer_sky[i]));
    sky[0] = (char)(sky[0] - 'A' + 'a');
    snprintf(buf, n, "%s, %s", campaign_when_name(CAMP.offer_when[i]), sky);
}

static void brief_draw(void)
{
    char buf[160];
    if (g_pilot_page) { pilot_draw(); return; }
    if (g_squad_page) { squad_draw(); return; }
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Briefing");
    snprintf(buf, sizeof buf, "Day %d of the war   Front line %.0f km %s of base", CAMP.day, CAMP.front_km, campaign_dir_word(CAMP.axis));
    gfx_text_r(SCREEN_W - 50, 24, 15, C_DIM, buf);
    {
        /* the goal, and how close each end is */
        float to_go = campaign_hq_to_go(), margin = campaign_base_margin();
        int soon = campaign_attack_soon(), cas_there = soon && campaign_sector_of(&CAMP.offer[0]) == CAMP.atk_sector;
        u32 col = C_TEXT;
        if (margin < 6) { snprintf(buf, sizeof buf, "The Pact is only %.0f km from taking this base. Push them back!", margin < 1 ? 1 : margin); col = C_WARN; }
        else if (soon == 2) {
            snprintf(buf, sizeof buf, "The Pact attacks in sector %s today!%s", campaign_sector_name(CAMP.atk_sector), cas_there ? " Fly mission 1 to stop them." : "");
            col = C_BAD;
        } else if (CAMP.atk_sector >= 0 && !CAMP.over) {
            snprintf(buf, sizeof buf, "Pact armour is gathering in sector %s to attack on day %d.%s", campaign_sector_name(CAMP.atk_sector), CAMP.atk_day,
                     cas_there ? " Mission 1 is there." : "");
            col = C_WARN;
        } else snprintf(buf, sizeof buf, "Push the front %.0f km more to take the Pact HQ (the star) and win the war.", to_go < 1 ? 1 : to_go);
        text_fit(50, 62, 15, SCREEN_W - 100, col, buf);
    }
    /* the three missions on the left */
    for (int i = 0; i < CAMP_OFFERS; i++) {
        float y = 96 + i * 62;
        const Mission *m = &CAMP.offer[i];
        if (i == G.cursor2) gfx_rect(48, y, 300, 56, RGBA(80, 160, 230, 110));
        else gfx_rect(48, y, 300, 56, RGBA(255, 255, 255, 18));
        if (roster_rescue_for(i) >= 0) {
            snprintf(buf, sizeof buf, "Rescue %s", roster_get(roster_rescue_for(i))->call);
            gfx_text(60, y + 7, 19, C_WARN, buf);
        } else gfx_text(60, y + 7, 19, C_TEXT, campaign_type_name(m->type));
        static const char *thr[3] = {"light threat", "medium threat", "heavy threat"};
        gfx_text(60, y + 33, 13, m->threat == 2 ? C_WARN : C_DIM, thr[m->threat]);
        brief_conditions(i, buf, sizeof buf);
        gfx_text_r(340, y + 33, 13, CAMP.offer_when[i] == WHEN_DAY && CAMP.offer_sky[i] == SKY_CLEAR ? C_DIM : C_ACC, buf);
    }
    int rk = campaign_rank(campaign_career_score());
    campaign_insignia(54, 285, 13, rk);
    snprintf(buf, sizeof buf, "%s Warthog  %d", campaign_rank_short(rk), CAMP.score);
    text_fit(76, 285, 13, 186, C_TEXT, buf);
    gfx_text_r(346, 285, 13, C_ACC, "Record");
    campaign_war_map(48, 306, 300, 118, 0, G.cursor2);
    if (CAMP.focus >= 0) snprintf(buf, sizeof buf, "Sector %s  L/R", campaign_sector_name(CAMP.focus));
    else snprintf(buf, sizeof buf, "All sectors  L/R");
    gfx_text_r(344, 310, 10, CAMP.focus >= 0 ? C_ACC : C_DIM, buf);
    wing_row(52, 431);
    gfx_text_r(346, 431, 13, C_ACC, "Squadron >");
    /* what the chosen one is about */
    const Mission *m = &CAMP.offer[G.cursor2 < CAMP_OFFERS ? G.cursor2 : 0];
    char lines[8][96];
    int n = campaign_brief(m, lines, 8);
    gfx_panel(366, 96, SCREEN_W - 416, 300);
    gfx_text(382, 106, 19, C_ACC, campaign_type_name(m->type));
    brief_conditions(G.cursor2 < CAMP_OFFERS ? G.cursor2 : 0, buf, sizeof buf);
    gfx_text_r(SCREEN_W - 66, 110, 15, C_TEXT, buf);
    for (int i = 0; i < n; i++) {
        float sz = 14, w = gfx_text_width(sz, lines[i]), room = SCREEN_W - 416 - 32;
        if (w > room) sz *= room / w;
        gfx_text(382, 140 + i * 26, sz, i == n - 1 ? C_GOOD : C_TEXT, lines[i]);
    }
    gfx_rect(366, 410, SCREEN_W - 416, 42, RGBA(80, 160, 230, 90));
    gfx_text_c(366 + (SCREEN_W - 416) / 2, 420, 19, C_TEXT, "Take this mission");
    {
        const char *foot = "X: take it   L/R: sector   square: wingman   select: squadron   triangle: record   O: back";
        float sz = 14, w = gfx_text_width(sz, foot);
        if (w > SCREEN_W - 80) sz *= (SCREEN_W - 80) / w;
        gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, sz, C_DIM, foot);
    }
}

static void brief_take(void)
{
    campaign_pick(G.cursor2);
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
    loadout_open(1);
    G.cursor2 = 0;   /* start on the ready-made row so the suggested loadout is easy to change */
}

static void brief_input(const Input *in)
{
    if (g_pilot_page) {
        if (pilot_input(in)) { g_pilot_page = 0; audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f); }
        return;
    }
    if (g_squad_page) { squad_input(in); return; }
    if (in->pressed & BTN_TRIANGLE) { g_pilot_page = 1; audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f); return; }
    if (in->pressed & BTN_SQUARE) { roster_cycle(); CAMP.wing_off = roster_pick() < 0; campaign_save(); audio_play(SND_CLICK_BUTTON, 0.5f, 1.2f); return; }
    if (in->pressed & BTN_SELECT) { g_squad_page = 1; g_squad_cur = roster_pick() >= 0 ? roster_pick() : 0; audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f); return; }
    if (in->pressed & (BTN_L | BTN_R)) {   /* ask ops for missions in another sector of the front */
        int k = CAMP.focus + ((in->pressed & BTN_R) ? 1 : -1);
        if (k < -1) k = CAMP_SECTORS - 1;
        if (k >= CAMP_SECTORS) k = -1;
        campaign_set_focus(k);
        audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f);
        return;
    }
    G.cursor2 = move_cursor(in, G.cursor2, CAMP_OFFERS);
    if (in->tapped) {
        if (in->tx > 48 && in->tx < 348 && in->ty > 280 && in->ty < 302) { g_pilot_page = 1; return; }
        if (in->tx > 48 && in->tx < 348 && in->ty > 306 && in->ty < 424) {   /* a tap on the map picks that sector; again for all of them */
            float span = (CAMP_SECTORS - 1) * CAMP_SECTOR_KM + 10, kx = (300 - 16) / span;
            float ac = (in->tx - (48 + 150)) / kx;
            int k = (int)floorf(ac / CAMP_SECTOR_KM + CAMP_SECTORS * 0.5f);
            if (k < 0) k = 0;
            if (k >= CAMP_SECTORS) k = CAMP_SECTORS - 1;
            campaign_set_focus(k == CAMP.focus ? -1 : k);
            audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f);
            return;
        }
        if (in->tx > 48 && in->tx < 348 && in->ty > 426 && in->ty < 452) { g_squad_page = 1; g_squad_cur = roster_pick() >= 0 ? roster_pick() : 0; return; }
        for (int i = 0; i < CAMP_OFFERS; i++)
            if (in->tx > 48 && in->tx < 348 && in->ty >= 96 + i * 62 && in->ty < 152 + i * 62) {
                if (G.cursor2 == i) { brief_take(); return; }
                G.cursor2 = i;
            }
        if (in->tx > 366 && in->ty > 410 && in->ty < 452) { brief_take(); return; }
    }
    if (in->pressed & BTN_CROSS) { brief_take(); return; }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) { G.mode = M_PAUSE; G.cursor = 0; }
}

static void debrief_draw(void)
{
    char buf[160];
    static const char *res[3] = {"Mission failed", "Partly done", "Mission done"};
    float bx = SCREEN_W / 2 - 420, bw = 840;
    menu_box(bx, 30, bw, SCREEN_H - 60, "Debrief");
    u32 col = CAMP.result == 2 ? C_GOOD : CAMP.result == 1 ? C_WARN : C_BAD;
    snprintf(buf, sizeof buf, "%s: %s", campaign_type_name(CAMP.m.type), res[CAMP.result]);
    gfx_text_c(SCREEN_W / 2, 80, 24, col, buf);
    float y = 118, lx = bx + 30;
    #define ROW(...) do { snprintf(buf, sizeof buf, __VA_ARGS__); gfx_text(lx, y, 16, C_TEXT, buf); y += 25; } while (0)
    if (CAMP.why[0]) { gfx_text(lx, y, 15, C_BAD, CAMP.why); y += 26; }
    int mine = CAMP.killed - CAMP.wing_kills - weapons_strike_kills();
    if (mine < 0) mine = 0;
    const RPilot *wp = roster_get(CAMP.wing_pilot);
    const char *wn = wp ? wp->call : "Warthog 2";
    if (CAMP.wing_kills) ROW("Enemy destroyed: %d of %d (you %d, %s %d)", CAMP.killed, CAMP.enemies, mine, wn, CAMP.wing_kills);
    else ROW("Enemy destroyed: %d of %d", CAMP.killed, CAMP.enemies);
    if (CAMP.mig_kills) ROW("MiGs shot down: %d", CAMP.mig_kills);
    if (CAMP.friendlies || CAMP.fr_lost) ROW("Friendlies you hit: %d", CAMP.fr_lost);
    ROW("Gun rounds fired: %d", CAMP.rounds_used);
    ROW("Bombs, rockets and missiles used: %d", CAMP.stores_used);
    if (CAMP.hits_taken || CAMP.launches) ROW("Hits taken: %d   Damage: %d%%", CAMP.hits_taken, CAMP.damage);
    if (CAMP.launches) ROW("Missiles fired at you: %d", CAMP.launches);
    if (CAMP.helos_total) ROW("Helicopters brought home: %d of %d", CAMP.helos_total - CAMP.helos_lost, CAMP.helos_total);
    if (CAMP.m.type == MIS_CSAR) ROW("%s: %s", campaign_downed_name(&CAMP.m), CAMP.rescued ? "rescued" : CAMP.pilot_taken ? "captured" : "not rescued");
    if (CAMP.m.type == MIS_SPOTTER) ROW("Hawg flight: %d bomb runs, %d destroyed", CAMP.runs_called, weapons_strike_kills());
    if (CAMP.wing_lost) {
        snprintf(buf, sizeof buf, "%s was shot down and is missing", wn);
        gfx_text(lx, y, 16, C_BAD, buf); y += 25;
        if (wp) ROW("A rescue is on the missions board");
    } else if (CAMP.wing_called && CAMP.wing_rest)
        ROW("%s made it home hurt: %d day%s off", wn, CAMP.wing_rest, CAMP.wing_rest > 1 ? "s" : "");
    else if (CAMP.wing_called) ROW("%s made it home", wn);
    int m = (int)(CAMP.sortie_secs / 60);
    ROW("Time in the air: %d min", m);
    if (!G.practice && CAMP.gained > 0) ROW("Score this sortie: %+d (points for the Base Exchange)", CAMP.gained);
    else ROW("Score this sortie: %+d", CAMP.gained);
    #undef ROW
    /* the war map on the right: grey is where the front was, red where it is now */
    float mx = bx + bw - 290, my = 112;
    campaign_war_map(mx, my, 260, 170, 1, 0);
    float ty = my + 178;
    float fc = CAMP.front_change;
    if (fc > 0.05f) snprintf(buf, sizeof buf, "Front moved %.1f km forward", fc);
    else if (fc < -0.05f) snprintf(buf, sizeof buf, "Pact pushed %.1f km closer", -fc);
    else snprintf(buf, sizeof buf, "The front held");
    gfx_text(mx, ty, 14, fc >= -0.05f ? C_GOOD : C_BAD, buf); ty += 20;
    if (fabsf(CAMP.war_change) > 0.3f) {
        snprintf(buf, sizeof buf, CAMP.war_change > 0 ? "Elsewhere we gained %.1f km" : "Elsewhere the Pact gained %.1f km", fabsf(CAMP.war_change));
        gfx_text(mx, ty, 13, C_DIM, buf); ty += 20;
    }
    if (CAMP.atk_result) {
        if (CAMP.atk_result == 1) snprintf(buf, sizeof buf, "You stopped the Pact attack in sector %s (+300)", campaign_sector_name(CAMP.atk_sector));
        else if (CAMP.atk_result == 2) snprintf(buf, sizeof buf, "You slowed the attack in sector %s: line back %.1f km", campaign_sector_name(CAMP.atk_sector), CAMP.atk_km);
        else snprintf(buf, sizeof buf, "The Pact broke through in sector %s: line back %.1f km", campaign_sector_name(CAMP.atk_sector), CAMP.atk_km);
        text_fit(mx, ty, 14, bx + bw - mx - 14, CAMP.atk_result == 1 ? C_GOOD : CAMP.atk_result == 2 ? C_WARN : C_BAD, buf); ty += 20;
    }
    if (CAMP.rank_up >= 0) {
        snprintf(buf, sizeof buf, "Promoted to %s!", campaign_rank_name(CAMP.rank_up));
        text_fit(mx, ty + 4, 16, bx + bw - mx - 14, C_ACC, buf); ty += 26;
    }
    if (CAMP.wing_level_up >= 0 && roster_get(CAMP.wing_pilot)) {
        snprintf(buf, sizeof buf, "%s is now a%s %s!", roster_get(CAMP.wing_pilot)->call, CAMP.wing_level_up == RL_ACE ? "n" : "",
                 roster_level_name(CAMP.wing_level_up));
        text_fit(mx, ty + 4, 16, bx + bw - mx - 14, C_ACC, buf); ty += 26;
    }
    for (int i = 0; i < CAMP_MEDALS; i++) {
        if (!((CAMP.medal_new >> i) & 1)) continue;
        gfx_rect(mx, ty + 4, 30, 12, campaign_medal_colour(i));
        gfx_rect(mx + 12, ty + 4, 6, 12, RGB(240, 240, 240));
        snprintf(buf, sizeof buf, "Medal: %s", campaign_medal_name(i));
        gfx_text(mx + 38, ty + 1, 15, C_TEXT, buf); ty += 22;
    }
    if (CAMP.end_now == WAR_WON) gfx_text_c(SCREEN_W / 2, SCREEN_H - 90, 20, C_GOOD, "Our tanks have reached the Pact headquarters!");
    else if (CAMP.end_now == WAR_LOST) gfx_text_c(SCREEN_W / 2, SCREEN_H - 90, 20, C_BAD, "Pact tanks have reached the base!");
    else gfx_text_c(SCREEN_W / 2, SCREEN_H - 84, 15, C_DIM, "New missions are up: pause > Missions.");
    if (replay_available()) {
        gfx_text_c(SCREEN_W / 2 - 130, SCREEN_H - 60, 18, C_ACC, "X: continue");
        gfx_text_c(SCREEN_W / 2 + 130, SCREEN_H - 60, 18, C_ACC, "Square: watch the replay");
    } else gfx_text_c(SCREEN_W / 2, SCREEN_H - 60, 18, C_ACC, "X: continue");
}

static void debrief_input(const Input *in)
{
    if (replay_available() && ((in->pressed & BTN_SQUARE) || (in->tapped && in->tx > SCREEN_W / 2 && in->ty > SCREEN_H - 80))) {
        replay_play(M_DEBRIEF);
        return;
    }
    if ((in->pressed & (BTN_CROSS | BTN_CIRCLE)) || in->tapped) {
        campaign_finish();
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
        G.mode = CAMP.over ? M_WAREND : M_FLY;
        G.cursor2 = 0;
    }
}

/* ---- the end of the war ---- */

static void warend_draw(void)
{
    char buf[160];
    int won = CAMP.over == WAR_WON;
    float bx = SCREEN_W / 2 - 400, bw = 800, by = 26, bh = SCREEN_H - 52;
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 120));
    menu_box(bx, by, bw, bh, won ? "Victory" : "Defeat");
    /* a big word across the top, in a band of the winner's colour */
    gfx_rect(bx + 2, by + 44, bw - 4, 64, won ? RGBA(40, 120, 60, 150) : RGBA(130, 30, 26, 150));
    gfx_text_c(SCREEN_W / 2, by + 52, 40, won ? C_GOOD : C_BAD, won ? "THE WAR IS WON" : "THE WAR IS LOST");
    Airport ap;
    char base[40] = "the base";
    if (airport_by_id(CAMP.base_cell, &ap)) snprintf(base, sizeof base, "%s", ap.name);
    if (won) snprintf(buf, sizeof buf, "On day %d our tanks took the Kessar Pact headquarters. They have asked for peace.", CAMP.day - 1);
    else snprintf(buf, sizeof buf, "On day %d Pact tanks reached %s. What was left of the wing pulled back.", CAMP.day - 1, base);
    float sz = 16, w = gfx_text_width(sz, buf);
    if (w > bw - 40) sz *= (bw - 40) / w;
    gfx_text_c(SCREEN_W / 2, by + 122, sz, C_TEXT, buf);
    /* the record on the left */
    const Pilot *p = &CAMP.rec;
    float lx = bx + 34, y = by + 162;
    int rk = campaign_rank(campaign_career_score());
    #define ROW(label, ...) do { gfx_text(lx, y, 16, C_DIM, label); snprintf(buf, sizeof buf, __VA_ARGS__); gfx_text(lx + 190, y, 16, C_TEXT, buf); y += 27; } while (0)
    ROW("Days of war", "%d", CAMP.day - 1);
    ROW("Sorties flown", "%d (%d won, %d lost)", CAMP.sorties, CAMP.wins, CAMP.losses);
    ROW("Enemy destroyed", "%d", campaign_kills());
    ROW("MiGs shot down", "%d", p->kills[CAMP_MIG_KILLS]);
    ROW("Pilots rescued", "%d", p->rescues);
    ROW("Hours flown", "%.1f", p->flight_secs / 3600.0f);
    ROW("Final rank", "%s", campaign_rank_name(rk));
    ROW("Score", "%d", CAMP.score);
    #undef ROW
    int medals = 0;
    for (int i = 0; i < CAMP_MEDALS; i++) {
        if (!((p->medals >> i) & 1)) continue;
        medal_ribbon(lx + 190 + medals * 30, y + 4, 24, 12, i, 1);
        medals++;
    }
    gfx_text(lx, y, 16, C_DIM, "Medals");
    if (!medals) gfx_text(lx + 190, y, 16, C_TEXT, "none");
    /* the war map on the right: where the front ended */
    campaign_war_map(bx + bw - 290, by + 162, 262, 220, 0, -1);
    /* the two ways on */
    static const char *opt[2] = {"Start a new war", "Main menu"};
    for (int i = 0; i < 2; i++) {
        float ox = SCREEN_W / 2 - 250 + i * 260, oy = by + bh - 70;
        gfx_rect(ox, oy, 240, 44, i == G.cursor2 ? RGBA(80, 160, 230, 150) : RGBA(255, 255, 255, 24));
        gfx_text_c(ox + 120, oy + 11, 19, C_TEXT, opt[i]);
    }
}

static void warend_pick(int i)
{
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
    if (i == 0) game_new_war();
    else game_enter_title();
}

static void warend_input(const Input *in)
{
    if (in->pressed & (BTN_LEFT | BTN_UP)) G.cursor2 = 0;
    if (in->pressed & (BTN_RIGHT | BTN_DOWN)) G.cursor2 = 1;
    if (in->tapped) {
        for (int i = 0; i < 2; i++) {
            float ox = SCREEN_W / 2 - 250 + i * 260, oy = 26 + (SCREEN_H - 52) - 70;
            if (in->tx >= ox && in->tx < ox + 240 && in->ty >= oy - 6 && in->ty < oy + 50) { warend_pick(i); return; }
        }
    }
    if (in->pressed & BTN_CROSS) { warend_pick(G.cursor2 ? 1 : 0); return; }
    if (in->pressed & BTN_CIRCLE) warend_pick(1);
}

/* ---- the Base Exchange (store.c): helmets and nose art for mission points ---- */

#ifndef PI_F
#define PI_F 3.14159265f
#endif
#define ST_X 50
#define ST_Y 112
#define ST_W 380
#define ST_RH 38
#define ST_TAB_Y 62
#define ST_BTN_Y 424

static float st_px(void) { return ST_X + ST_W + 24; }
static float st_pw(void) { return SCREEN_W - 50 - st_px(); }

/* a helmet seen from its left side, facing right */
static void draw_helmet_2d(float cx, float cy, float r, int i)
{
    u32 shell, stripe;
    bx_helmet_cols(i, &shell, &stripe);
    float pts[2 * 14];
    int n = 0;
    for (int k = 0; k <= 12; k++) {   /* from the back of the neck over the top to the brow */
        float a = PI_F * (1.15f - k * 1.3f / 12.0f);
        pts[n * 2] = cx + cosf(a) * r; pts[n * 2 + 1] = cy - sinf(a) * r; n++;
    }
    pts[n * 2] = cx + r * 0.62f; pts[n * 2 + 1] = cy + r * 0.62f; n++;
    gfx_poly(pts, n, shell);
    gfx_rect(cx - r * 0.95f, cy + r * 0.4f, r * 1.6f, r * 0.22f, shell);   /* the rim round the bottom */
    if (stripe) {
        for (int k = 0; k < 9; k++) {
            float a0 = PI_F * (1.05f - k * 1.05f / 9.0f), a1 = PI_F * (1.05f - (k + 1) * 1.05f / 9.0f);
            gfx_line(cx + cosf(a0) * r * 0.86f, cy - sinf(a0) * r * 0.86f, cx + cosf(a1) * r * 0.86f, cy - sinf(a1) * r * 0.86f, r * 0.16f, stripe);
        }
    }
    /* the dark visor over the face, and the ear piece */
    float v[8] = {cx + r * 0.35f, cy - r * 0.2f, cx + r * 0.98f, cy - r * 0.05f, cx + r * 0.9f, cy + r * 0.42f, cx + r * 0.3f, cy + r * 0.3f};
    gfx_poly(v, 4, RGB(34, 36, 46));
    gfx_circle(cx - r * 0.12f, cy + r * 0.18f, r * 0.2f, RGBA(0, 0, 0, 70));
}

/* the nose art on a grey nose, front on the left as on the jet's left side */
static void draw_art_2d(float x, float y, float w, int i)
{
    float c = w / ART_W, h = c * ART_H;
    gfx_rect(x, y, w, h, RGB(150, 154, 152));
    const char *const *rows = bx_art_rows(i);
    if (!rows) return;
    for (int r = 0; r < ART_H; r++)
        for (int k = 0; k < ART_W;) {
            u32 col = bx_art_col(rows[r][k]);
            int e = k + 1;
            while (e < ART_W && rows[r][e] == rows[r][k]) e++;
            if (col) gfx_rect(x + k * c, y + r * c, (e - k) * c + 0.5f, c + 0.5f, col);
            k = e;
        }
}

static void bx_draw(void)
{
    char buf[128];
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Base Exchange");
    snprintf(buf, sizeof buf, "Mission points: %d", bx_points());
    gfx_text_r(SCREEN_W - 50, 24, 18, C_ACC, buf);
    int kind = G.store_tab ? BX_ART : BX_HELMET;
    static const char *const TABS[2] = {"Helmets", "Nose art"};
    for (int t = 0; t < 2; t++) {
        float tx = ST_X + t * 196;
        gfx_rect(tx, ST_TAB_Y, 186, 40, t == G.store_tab ? RGBA(80, 160, 230, 150) : RGBA(255, 255, 255, 22));
        gfx_text_c(tx + 93, ST_TAB_Y + 10, 20, C_TEXT, TABS[t]);
    }
    int n = bx_count(kind);
    for (int i = 0; i < n; i++) {
        float y = ST_Y + i * ST_RH;
        gfx_rect(ST_X, y, ST_W, ST_RH - 4, i == G.cursor2 ? RGBA(80, 160, 230, 110) : RGBA(255, 255, 255, 18));
        if (kind == BX_HELMET) {
            u32 shell, stripe;
            bx_helmet_cols(i, &shell, &stripe);
            gfx_circle(ST_X + 22, y + 17, 12, shell);
            if (stripe) gfx_rect(ST_X + 19, y + 5, 6, 12, stripe);
        } else draw_art_2d(ST_X + 6, y + 11, 34, i);
        gfx_text(ST_X + 48, y + 7, 19, C_TEXT, bx_name(kind, i));
        if (bx_chosen(kind) == i) gfx_text_r(ST_X + ST_W - 12, y + 10, 15, C_GOOD, kind == BX_HELMET ? "WEARING" : "ON YOUR JET");
        else if (bx_owned(kind, i)) gfx_text_r(ST_X + ST_W - 12, y + 10, 15, C_DIM, "YOURS");
        else {
            snprintf(buf, sizeof buf, "%d pts", bx_price(kind, i));
            gfx_text_r(ST_X + ST_W - 12, y + 10, 15, bx_points() >= bx_price(kind, i) ? C_TEXT : C_BAD, buf);
        }
    }
    /* the one you are looking at, big */
    int c = G.cursor2 < n ? G.cursor2 : 0;
    float px = st_px(), pw = st_pw();
    gfx_panel(px, ST_Y, pw, 296);
    gfx_text(px + 16, ST_Y + 12, 22, C_ACC, bx_name(kind, c));
    if (kind == BX_HELMET) {
        draw_helmet_2d(px + pw / 2, ST_Y + 140, 72, c);
        text_wrap(px + 16, ST_Y + 226, 15, pw - 32, C_DIM, "You wear it in the seat, seen through the canopy from the outside views, and when you eject.");
    } else {
        draw_art_2d(px + 16, ST_Y + 70, pw - 32, c);
        text_wrap(px + 16, ST_Y + 70 + (pw - 32) / ART_W * ART_H + 18, 15, pw - 32, C_DIM,
                  c ? "Painted on both sides of your own jet's nose. The front of the jet is on the left." : "No paint: the jet's plain grey nose.");
    }
    /* what X does */
    int owned = bx_owned(kind, c), price = bx_price(kind, c), worn = bx_chosen(kind) == c;
    if (worn) snprintf(buf, sizeof buf, kind == BX_HELMET ? "You're wearing this one" : "This is on your jet");
    else if (owned) snprintf(buf, sizeof buf, kind == BX_HELMET ? "Wear it" : "Paint it on");
    else if (bx_points() >= price) snprintf(buf, sizeof buf, "Buy for %d points", price);
    else snprintf(buf, sizeof buf, "You need %d more points", price - bx_points());
    int can = !worn && (owned || bx_points() >= price);
    gfx_rect(px, ST_BTN_Y, pw, 46, can ? RGBA(80, 160, 230, 130) : RGBA(255, 255, 255, 22));
    gfx_text_c(px + pw / 2, ST_BTN_Y + 12, 20, can ? C_TEXT : C_DIM, buf);
    if (G.store_msg[0]) gfx_text_c(SCREEN_W / 2, SCREEN_H - 66, 17, G.store_msg_col, G.store_msg);
    else if (bx_points() == 0) gfx_text_c(SCREEN_W / 2, SCREEN_H - 66, 17, C_DIM, "Campaign sorties earn mission points to spend here.");
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 40, 15, C_DIM, "up/down: choose   L/R: helmets or nose art   X: buy or wear   O: leave");
}

static void bx_use(int kind, int i)
{
    if (bx_chosen(kind) == i) return;
    if (bx_owned(kind, i)) {
        bx_choose(kind, i);
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
        G.store_msg_col = C_GOOD;
        snprintf(G.store_msg, sizeof G.store_msg, kind == BX_HELMET ? "Clerk: the %s helmet suits you." : "Clerk: %s it is. The crew will paint it on.", bx_name(kind, i));
        return;
    }
    int price = bx_price(kind, i);
    if (bx_buy(kind, i)) {
        audio_play(SND_CLICK, 0.7f, 1.0f);
        G.store_msg_col = C_GOOD;
        snprintf(G.store_msg, sizeof G.store_msg, kind == BX_HELMET ? "Bought the %s helmet for %d points. You're wearing it." :
                 "Bought %s for %d points. It's on your jet now.", bx_name(kind, i), price);
    } else {
        audio_play(SND_CLICK_BUTTON, 0.4f, 0.6f);
        G.store_msg_col = C_WARN;
        snprintf(G.store_msg, sizeof G.store_msg, "Clerk: that's %d points, and you have %d. Campaign sorties earn more.", price, bx_points());
    }
}

static void bx_input(const Input *in)
{
    int kind = G.store_tab ? BX_ART : BX_HELMET;
    int n = bx_count(kind);
    G.cursor2 = move_cursor(in, G.cursor2, n);
    if (in->pressed & (BTN_L | BTN_R | BTN_LEFT | BTN_RIGHT)) {
        G.store_tab = !G.store_tab;
        G.cursor2 = bx_chosen(G.store_tab ? BX_ART : BX_HELMET);
        audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f);
        return;
    }
    if (in->tapped) {
        for (int t = 0; t < 2; t++) {
            float tx = ST_X + t * 196;
            if (in->tx >= tx && in->tx < tx + 186 && in->ty >= ST_TAB_Y && in->ty < ST_TAB_Y + 40 && t != G.store_tab) {
                G.store_tab = t;
                G.cursor2 = bx_chosen(t ? BX_ART : BX_HELMET);
                audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f);
                return;
            }
        }
        for (int i = 0; i < n; i++)
            if (in->tx >= ST_X && in->tx < ST_X + ST_W && in->ty >= ST_Y + i * ST_RH && in->ty < ST_Y + (i + 1) * ST_RH) {
                if (G.cursor2 != i) audio_play(SND_CLICK_BUTTON, 0.5f, 1.0f);
                G.cursor2 = i;
            }
        if (in->tx >= st_px() && in->tx < st_px() + st_pw() && in->ty >= ST_BTN_Y && in->ty < ST_BTN_Y + 46) { bx_use(kind, G.cursor2); return; }
    }
    if (G.cursor2 >= n) G.cursor2 = 0;
    if (in->pressed & BTN_CROSS) { bx_use(kind, G.cursor2); return; }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) { G.mode = M_WALK; G.cursor2 = 0; }
}

static void loadout_input(const Input *in)
{
    G.cursor2 = move_cursor(in, G.cursor2, LO_ROWS);
    if (in->tapped) {
        for (int r = 0; r < LO_ROWS; r++) {
            float y = LO_Y + r * LO_ROW + (r == LO_ROWS - 1 ? 8 : 0);
            if (in->ty >= y && in->ty < y + LO_ROW && in->tx > 140 && in->tx < SCREEN_W - 140) {
                if (r == LO_ROWS - 1) { loadout_close(); return; }
                if (G.cursor2 == r) loadout_change(r, in->tx < SCREEN_W / 2 ? -1 : 1);
                G.cursor2 = r;
            }
        }
    }
    if (in->pressed & BTN_LEFT) loadout_change(G.cursor2, -1);
    if (in->pressed & BTN_RIGHT) loadout_change(G.cursor2, 1);
    if ((in->pressed & BTN_CROSS) && G.cursor2 == LO_ROWS - 1) { loadout_close(); return; }
    if (in->pressed & BTN_CROSS) loadout_change(G.cursor2, 1);
    if (in->pressed & (BTN_CIRCLE | BTN_START)) loadout_close();
}

/* ---- crash ---- */

static void crash_draw(void)
{
    if (G.ac.crashed == CRASH_LANDED) {
        menu_box(SCREEN_W / 2 - 280, 150, 560, 230, "Crash landing");
        gfx_text_c(SCREEN_W / 2, 206, 22, C_WARN, G.ac.crash_reason);
        gfx_text_c(SCREEN_W / 2, 248, 17, C_TEXT, "The jet won't fly again, but you're fine.");
        gfx_text_c(SCREEN_W / 2, 276, 16, C_DIM, "A new jet is waiting at the base, engines running.");
        gfx_text_c(SCREEN_W / 2, 330, 18, C_ACC, "X: new jet at the base     Square: climb out");
        return;
    }
    menu_box(SCREEN_W / 2 - 280, 150, 560, 220, "Crashed!");
    gfx_text_c(SCREEN_W / 2, 210, 22, C_BAD, G.ac.crash_reason);
    char buf[128];
    Airport ap;
    if (airport_by_id(G.home_cell, &ap)) snprintf(buf, sizeof buf, "Go back to %s", ap.name);
    else snprintf(buf, sizeof buf, "Go back to the last airport");
    gfx_text_c(SCREEN_W / 2, 256, 18, C_TEXT, buf);
    gfx_text_c(SCREEN_W / 2, 284, 16, C_DIM, "A new jet will be waiting, engines running.");
    gfx_text_c(SCREEN_W / 2, 330, 18, C_ACC, "X: recover");
}

/* ---- confirm new game ---- */

static void confirm_draw(void)
{
    menu_box(SCREEN_W / 2 - 260, 180, 520, 180, "Start a new game?");
    gfx_text_c(SCREEN_W / 2, 236, 18, C_TEXT, "This replaces your saved game and makes a new world.");
    gfx_text_c(SCREEN_W / 2, 300, 18, C_ACC, "X: yes, start over      O: no");
}

/* the morning card: the screen comes up out of black, with the day of the war on it */
static void day_card_draw(void)
{
    float t = G.day_card_t;
    float dark = t > 3.6f ? 1 : t > 2.2f ? (t - 2.2f) / 1.4f : 0;
    float txt = t > 0.9f ? 1 : t / 0.9f;
    if (dark > 0) gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, (int)(255 * dark)));
    int a = (int)(255 * txt);
    char buf[96];
    Airport ap;
    float hr = env_hour(&G.env);
    int hh = (int)hr, mm = (int)((hr - hh) * 60);
    snprintf(buf, sizeof buf, "Day %d", G.day_card_day);
    gfx_rect(SCREEN_W / 2 - 220, 176, 440, 112, RGBA(10, 16, 24, a * 3 / 4));
    gfx_text_c(SCREEN_W / 2, 190, 44, RGBA(240, 236, 220, a), buf);
    if (airport_at(G.walk_x, G.walk_z, &ap)) snprintf(buf, sizeof buf, "%02d:%02d   %s", hh, mm, ap.name);
    else snprintf(buf, sizeof buf, "%02d:%02d", hh, mm);
    gfx_text_c(SCREEN_W / 2, 250, 18, RGBA(180, 200, 220, a), buf);
}

/* ---- the campaign targets page: enemy airfields, factories and supply lines ---- */

typedef struct { int kind, id; } TargetRow;

static int target_rows(TargetRow *out)
{
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const WarField *f = war_field(WAR_ENEMY0 + i);
        if (f && f->active) { out[n].kind = 0; out[n].id = i; n++; }
    }
    for (int i = 0; i < war_factory_count(); i++) {
        const WarFactory *f = war_factory(i);
        if (f && f->active) { out[n].kind = 1; out[n].id = i; n++; }
    }
    for (int i = 0; i < war_route_count(); i++) {
        const WarRoute *r = war_route(i);
        if (r && r->active) { out[n].kind = 2; out[n].id = i; n++; }
    }
    return n;
}

static int target_can_strike(const TargetRow *t)
{
    if (t->kind == 0) { const WarField *f = war_field(WAR_ENEMY0 + t->id); return f && f->active && f->enemy; }
    if (t->kind == 1) { const WarFactory *f = war_factory(t->id); return f && f->active && !f->destroyed; }
    return war_route_can_strike(t->id);
}

static void targets_draw(void)
{
    char buf[160], st[48];
    TargetRow rows[16];
    int n = target_rows(rows);
    menu_box(30, 14, SCREEN_W - 60, SCREEN_H - 28, "Campaign targets");
    int nk = -1, ni = -1;
    war_next_target(st, sizeof st, &nk, &ni);
    snprintf(buf, sizeof buf, "Next useful target: %s", st[0] ? st : "none");
    gfx_text(50, 58, 14, RGB(255, 225, 130), buf);
    if (G.cursor2 < 0 || G.cursor2 >= n) G.cursor2 = 0;
    float top = 80, bottom = SCREEN_H - 46;
    float rh = (bottom - top) / (n > 0 ? n : 1);
    if (rh > 36) rh = 36;
    for (int i = 0; i < n; i++) {
        float y = top + i * rh;
        const TargetRow *t = &rows[i];
        int next = t->kind == nk && t->id == ni;
        if (i == G.cursor2) gfx_rect(44, y - 1, SCREEN_W - 88, rh - 2, RGBA(80, 160, 230, 110));
        else if (next) gfx_rect(44, y - 1, SCREEN_W - 88, rh - 2, RGBA(255, 220, 110, 35));
        const char *label = "";
        u32 col = C_TEXT;
        if (t->kind == 0) {
            const WarField *f = war_field(WAR_ENEMY0 + t->id);
            snprintf(buf, sizeof buf, "%s  %s", f->name, f->code);
            if (f->enemy) snprintf(st, sizeof st, "Enemy airfield - %d%% damaged", (int)f->damage);
            else snprintf(st, sizeof st, "Captured - friendly base");
            col = f->enemy ? (f->damage >= 60 ? RGB(255, 190, 100) : RGB(255, 110, 100)) : RGB(110, 185, 255);
        } else if (t->kind == 1) {
            const WarFactory *f = war_factory(t->id);
            snprintf(buf, sizeof buf, "%s", f->name);
            snprintf(st, sizeof st, "%s - %d made, %d sent", f->destroyed ? "Destroyed" : "Working", f->made, f->sent);
            col = f->destroyed ? RGB(160, 160, 160) : RGB(255, 180, 90);
        } else {
            const WarRoute *r = war_route(t->id);
            if (r->to_field >= 0) snprintf(buf, sizeof buf, "Supply line %d: factory to %s (%s)", t->id + 1, war_field(r->to_field) ? war_field(r->to_field)->code : "airfield", war_carry_name(r->carries));
            else snprintf(buf, sizeof buf, "Supply line %d: factory to the front (%s)", t->id + 1, war_carry_name(r->carries));
            war_route_state(r, st, sizeof st);
            col = r->cut_days > 0 ? RGB(255, 170, 100) : RGB(130, 220, 150);
        }
        gfx_text(58, y + (rh - 18) / 2, 15, col, buf);
        gfx_text_r(SCREEN_W - 58, y + (rh - 16) / 2, 13, col, st);
        if (next) gfx_text(48, y + (rh - 14) / 2, 11, RGB(255, 225, 130), "NEXT");
        (void)label;
    }
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 34, 14, C_DIM, "up/down: choose   X: fly a strike mission   O: back   (land near a route to sabotage it)");
}

static void targets_input(const Input *in)
{
    TargetRow rows[16];
    int n = target_rows(rows);
    if (n <= 0) { if (in->pressed & (BTN_CIRCLE | BTN_START)) G.mode = M_PAUSE; return; }
    G.cursor2 = move_cursor(in, G.cursor2, n);
    int pick = (in->pressed & BTN_CROSS) != 0;
    if (in->tapped) {
        float top = 80, bottom = SCREEN_H - 46, rh = (bottom - top) / n;
        if (rh > 36) rh = 36;
        for (int i = 0; i < n; i++) if (in->ty >= top + i * rh - 1 && in->ty < top + (i + 1) * rh - 1 && in->tx > 44 && in->tx < SCREEN_W - 44) {
            if (G.cursor2 == i) pick = 1;
            G.cursor2 = i;
        }
    }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) { G.mode = M_PAUSE; return; }
    if (!pick) return;
    TargetRow *t = &rows[G.cursor2];
    if (!target_can_strike(t)) { toast(C_WARN, "That target is already done"); return; }
    campaign_pick_target(t->kind, t->id);
    audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
    loadout_open(1);
    G.cursor2 = 0;
}

/* ------------------------------------------------------------------ dispatch */

void ui_draw_mode(void)
{
    switch (G.mode) {
    case M_TITLE: title_draw(); break;
    case M_PAUSE: pause_draw(); break;
    case M_JOBS: jobs_draw(); break;
    case M_FUEL: fuel_draw(); break;
    case M_HANGAR: hangar_draw(); break;
    case M_MAP: map_draw(); break;
    case M_SETTINGS: settings_draw(); break;
    case M_HELP: help_draw(); break;
    case M_CRASH: crash_draw(); break;
    case M_CONFIRM_NEW: confirm_draw(); break;
    case M_LOADOUT: loadout_draw(); break;
    case M_BRIEF: brief_draw(); break;
    case M_TRAIN: train_draw(); break;
    case M_DEBRIEF: debrief_draw(); break;
    case M_REPLAY: replay_ui(); break;
    case M_WAREND: warend_draw(); break;
    case M_STORE: bx_draw(); break;
    case M_TARGETS: targets_draw(); break;
    default: break;
    }
    if (G.mode == M_WALK && G.day_card_t > 0) day_card_draw();
    /* the pause menu, settings and controls cover the whole middle of the screen: messages from flying wait
       until you are back. Other menus show them near the bottom so they don't cover the title or the list */
    if (G.mode == M_PAUSE || G.mode == M_SETTINGS || G.mode == M_HELP || G.mode == M_REPLAY || G.mode == M_WAREND) return;
    if (G.mode != M_FLY && G.mode != M_WALK && G.mode != M_CABIN && G.mode != M_BOARD && G.mode != M_DRIVE && G.mode != M_EJECT) draw_toasts(G.mode == M_MAP ? SCREEN_H - 104 : SCREEN_H - 66, -34);
}

void ui_input(const Input *in)
{
    switch (G.mode) {
    case M_TITLE: title_input(in); break;
    case M_PAUSE: pause_input(in); break;
    case M_JOBS: jobs_input(in); break;
    case M_FUEL: fuel_input(in); break;
    case M_HANGAR: hangar_input(in); break;
    case M_MAP: map_input(in); break;
    case M_SETTINGS: settings_input(in); break;
    case M_HELP: help_input(in); break;
    case M_CRASH:
        if ((in->pressed & BTN_SQUARE) && G.ac.crashed == CRASH_LANDED) game_start_walk();
        else if (in->pressed & BTN_CROSS || in->tapped) game_recover();
        break;
    case M_LOADOUT: loadout_input(in); break;
    case M_BRIEF: brief_input(in); break;
    case M_TRAIN: train_input(in); break;
    case M_DEBRIEF: debrief_input(in); break;
    case M_WAREND: warend_input(in); break;
    case M_STORE: bx_input(in); break;
    case M_TARGETS: targets_input(in); break;
    case M_CONFIRM_NEW:
        if (in->pressed & BTN_CROSS) game_new();
        else if (in->pressed & BTN_CIRCLE) G.mode = M_TITLE;
        break;
    default: break;
    }
}
