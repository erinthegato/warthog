/* cockpit.c - the A-10 cockpit built from boxes, with instruments drawn into small textures
 * every frame and switches, buttons and levers that move when used (by touch or by the pad) */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cockpit.h"
#include "tex.h"
#include "scene.h"
#include "world.h"

#define PI_F 3.14159265f

enum { I_ASI, I_ATT, I_ALT, I_HDG, I_VSI, I_ENG, I_GEARP, I_RPLATE, I_START, I_LCON, I_TAD, I_FUEL,
       I_EGAUGE, I_UFC, I_CDU, I_SWP, I_STBY, I_CANOPY, I_COUNT };
/* these never change, so they are drawn once */
#define I_FIRST_STATIC I_UFC
enum { K_SWITCH, K_BUTTON, K_KNOB, K_PLUNGER, K_LEVER, K_GEAR, K_FLAPSW, K_PULL };
enum { FR_PLANE, FR_PANEL, FR_PEDESTAL, FR_OVERHEAD, FR_RPED, FR_ROVER, FR_COUNT };

typedef struct {
    int kind, action, frame;
    float pos[3];            /* in its frame */
    float anim, press;
    Xform base;              /* in plane space */
    float sx, sy;            /* on screen (960 x 544) last frame, sy < 0 if not seen */
    u32 col;
    int index;               /* which engine lever, for looks */
} Ctl;

typedef struct {
    int built;
    Mesh fixed;              /* panel, frame, glareshield */
    Mesh inst[I_COUNT];      /* faces of the instruments */
    Ctl ctl[40];
    int nctl;
    Xform fr[FR_COUNT];      /* frames in plane space */
    float eye[3];
    float stick[3];          /* where the stick's foot is */
} Cockpit;

static Cockpit g_ck[NUM_PLANES];
static R3DTex *g_tex[I_COUNT];
static Mesh m_bat, m_plate, m_btn, m_btn_lit, m_knob, m_plunger, m_lever_thr, m_lever_flap, m_lever_park, m_gear, m_pull, m_stick, m_flapsw;
static int g_parts_built;

/* ---------------------------------------------------------------- small helpers */

static px16 C(int r, int g, int b) { return PX16(r, g, b); }

static void tick(R3DTex *t, float cx, float cy, float r0, float r1, float a, float w, px16 c)
{
    cv_line(t, cx + sinf(a) * r0, cy - cosf(a) * r0, cx + sinf(a) * r1, cy - cosf(a) * r1, w, c);
}

static void dial(R3DTex *t)
{
    float c = t->w * 0.5f;
    cv_clear(t, C(44, 46, 48));
    cv_circle(t, c - 0.5f, c - 0.5f, c - 1, C(12, 12, 14));
    cv_ring(t, c - 0.5f, c - 0.5f, c - 1, 3, C(28, 28, 30));
    cv_ring(t, c - 0.5f, c - 0.5f, c - 3.5f, 1, C(80, 80, 86));
}

static void needle(R3DTex *t, float a, float len, float w, px16 col)
{
    float c = t->w * 0.5f - 0.5f;
    cv_line(t, c, c, c + sinf(a) * len, c - cosf(a) * len, w, col);
    cv_circle(t, c, c, 2.5f, C(60, 60, 60));
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float wrap2pi(float a)
{
    while (a < 0) a += 2 * PI_F;
    while (a >= 2 * PI_F) a -= 2 * PI_F;
    return a;
}

/* sky above, ground below, turned by bank and moved by pitch; only inside the given box/circle */
static void horizon(R3DTex *t, int x0, int y0, int x1, int y1, float cx, float cy, float rad, float pitch, float bank, float ppr)
{
    float sb = sinf(bank), cb = cosf(bank);
    px16 sky = C(60, 125, 215), sky2 = C(90, 160, 235), gnd = C(140, 90, 45), gnd2 = C(110, 70, 35), line = C(240, 240, 240);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = x - cx, dy = y - cy;
            if (rad > 0 && dx * dx + dy * dy > rad * rad) continue;
            /* turn the point into the horizon's frame */
            float hy = dx * sb + dy * cb + pitch * ppr;   /* below the horizon when > 0 */
            float hx = dx * cb - dy * sb;
            px16 c = hy > 0 ? (hy > 14 ? gnd2 : gnd) : (hy < -14 ? sky2 : sky);
            if (fabsf(hy) < 0.7f) c = line;
            /* pitch lines every 10 degrees */
            float step = ppr * 0.1745f;
            float m = fmodf(fabsf(hy), step);
            if (fabsf(hy) > 2 && (m < 0.8f || m > step - 0.2f) && fabsf(hx) < (fmodf(fabsf(hy) + 1, step * 2) < step ? 8 : 4)) c = line;
            t->pix[y * t->w + x] = c;
        }
    t->rev++;
}

/* ---------------------------------------------------------------- the instruments */

static void draw_asi(R3DTex *t, float kt, float vmax)
{
    dial(t);
    float c = 31.5f;
    for (int k = 0; k <= 10; k++) tick(t, c, c, 23, 29, -2.6f + 5.2f * k / 10, k % 2 ? 1 : 2, C(230, 230, 230));
    needle(t, -2.6f + 5.2f * clampf(kt / vmax, 0, 1.05f), 26, 2, C(250, 250, 250));
    char b[8];
    snprintf(b, sizeof b, "%d", (int)(kt + 0.5f));
    cv_rect(t, 18, 40, 28, 10, C(10, 10, 10));
    cv_text_c(t, 32, 42, 1, C(250, 250, 250), b);
    cv_text_c(t, 32, 14, 1, C(170, 170, 170), "KT");
}

static void draw_att(R3DTex *t, float pitch, float bank)
{
    dial(t);
    horizon(t, 3, 3, 61, 61, 31.5f, 31.5f, 27, pitch, bank, 70);
    px16 o = C(250, 170, 30);
    cv_line(t, 14, 32, 26, 32, 2, o);
    cv_line(t, 38, 32, 50, 32, 2, o);
    cv_circle(t, 31.5f, 32, 2, o);
    tick(t, 31.5f, 31.5f, 23, 28, 0, 2, C(250, 250, 250));
    tick(t, 31.5f, 31.5f, 24, 28, -bank, 3, o);
}

static void draw_alt(R3DTex *t, float ft)
{
    dial(t);
    for (int k = 0; k < 10; k++) tick(t, 31.5f, 31.5f, 23, 29, k * 0.6283f, 2, C(230, 230, 230));
    needle(t, fmodf(ft, 10000) / 10000 * 2 * PI_F, 15, 3, C(220, 220, 220));
    needle(t, fmodf(ft, 1000) / 1000 * 2 * PI_F, 26, 2, C(250, 250, 250));
    char b[10];
    snprintf(b, sizeof b, "%d", (int)(ft / 10) * 10);
    cv_rect(t, 14, 40, 36, 10, C(10, 10, 10));
    cv_text_c(t, 32, 42, 1, C(250, 250, 250), b);
}

static void draw_hdg(R3DTex *t, float hdg, float bug)
{
    dial(t);
    float c = 31.5f;
    for (int k = 0; k < 36; k++) {
        float a = k * 0.1745f - hdg;
        tick(t, c, c, k % 3 ? 25 : 22, 28, a, 1, C(230, 230, 230));
    }
    static const char *L[4] = {"N", "E", "S", "W"};
    for (int k = 0; k < 4; k++) {
        float a = k * PI_F * 0.5f - hdg;
        cv_text(t, (int)(c + sinf(a) * 17 - 2), (int)(c - cosf(a) * 17 - 3), 1, k ? C(240, 240, 240) : C(250, 160, 40), L[k]);
    }
    tick(t, c, c, 27, 31, bug - hdg, 3, C(250, 120, 40));
    /* the plane in the middle points up */
    cv_line(t, c, c - 8, c, c + 7, 2, C(250, 170, 30));
    cv_line(t, c - 6, c - 1, c + 6, c - 1, 2, C(250, 170, 30));
    tick(t, c, c, 26, 31, 0, 2, C(250, 170, 30));
}

static void draw_vsi(R3DTex *t, float fpm)
{
    dial(t);
    for (int k = -4; k <= 4; k++) tick(t, 31.5f, 31.5f, 23, 29, -PI_F / 2 + k * 0.38f, k % 2 ? 1 : 2, C(230, 230, 230));
    float a = -PI_F / 2 + clampf(fpm / 2000, -1, 1) * 1.52f;
    needle(t, a, 26, 2, C(250, 250, 250));
    cv_text(t, 36, 20, 1, C(160, 160, 160), "UP");
    cv_text(t, 36, 38, 1, C(160, 160, 160), "DN");
}

static const char *flap_name(int f) { return f <= 0 ? "UP" : f == 1 ? "MVR" : "DN"; }

/* a square display (MFD): a dark bezel with five buttons down each side and along the
 * top and bottom, and a black screen inside (5..58) */
static void mfd_bezel(R3DTex *t)
{
    cv_clear(t, C(30, 31, 33));
    for (int k = 0; k < 5; k++) {
        int p = 12 + k * 9;
        cv_rect(t, 1, p, 3, 4, C(86, 88, 92));
        cv_rect(t, 60, p, 3, 4, C(86, 88, 92));
        cv_rect(t, p, 1, 4, 3, C(86, 88, 92));
        cv_rect(t, p, 60, 4, 3, C(86, 88, 92));
    }
    cv_rect(t, 5, 5, 54, 54, C(4, 8, 6));
}

/* left display: two core speed bars (L and R), the APU and fuel */
static void draw_eng(R3DTex *t, const Aircraft *a)
{
    mfd_bezel(t);
    px16 w = C(200, 230, 210), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(90, 110, 96);
    cv_text_c(t, 32, 7, 1, g, "ENG");
    char b[16];
    for (int e = 0; e < 2; e++) {
        int x = e ? 48 : 8;
        int h = (int)(clampf(a->eng_n[e], 0, 1) * 30 + 0.5f);
        cv_rect(t, x, 16, 8, 30, C(20, 32, 24));
        px16 c = a->eng_state[e] == SYS_RUN ? g : a->eng_state[e] == SYS_STARTING ? am : dim;
        if (h > 0) cv_rect(t, x, 46 - h, 8, h, c);
        snprintf(b, sizeof b, "%d", (int)(a->eng_n[e] * 100 + 0.5f));
        cv_text_c(t, x + 4, 49, 1, c, b);
    }
    px16 ac = a->apu_state == SYS_RUN ? g : a->apu_state == SYS_STARTING ? am : dim;
    cv_text_c(t, 32, 16, 1, ac, "APU");
    snprintf(b, sizeof b, "%d", (int)(a->apu_rpm * 100 + 0.5f));
    cv_text_c(t, 32, 25, 1, ac, b);
    snprintf(b, sizeof b, "F%s", flap_name(a->flaps));
    cv_text_c(t, 32, 37, 1, w, b);
}

/* right display: a simple map, heading up, with the airfield (or the job's airport) on it */
static Airport g_tad_ap;
static int g_tad_ok;
static float g_tad_t;

static void draw_tad(R3DTex *t, const Aircraft *a, const CockpitInfo *in, float dt)
{
    mfd_bezel(t);
    px16 g = C(70, 235, 100), dim = C(30, 80, 44), cy = C(80, 220, 235), w = C(210, 230, 215);
    float c = 31.5f, r = 22;
    cv_ring(t, c, c + 2, r, 1, dim);
    cv_ring(t, c, c + 2, r * 0.5f, 1, dim);
    /* north mark on the ring, turned by the heading */
    tick(t, c, c + 2, r - 3, r + 2, -a->heading, 2, g);
    /* where to: the job's airport if there is one, else the nearest field (looked up now and then) */
    double tx = 0, tz = 0, rhdg = 0;
    int have = 0;
    char code[6] = "";
    g_tad_t -= dt;
    if (in->has_dest) { tx = in->dest_x; tz = in->dest_z; have = 1; snprintf(code, sizeof code, "%s", in->dest_code); rhdg = -1; }
    else {
        if (g_tad_t <= 0) { g_tad_ok = airport_nearest(a->x, a->z, 2, &g_tad_ap); g_tad_t = 1.0f; }
        if (g_tad_ok) { tx = g_tad_ap.x; tz = g_tad_ap.z; rhdg = g_tad_ap.hdg; have = 1; snprintf(code, sizeof code, "%s", g_tad_ap.code); }
    }
    if (have) {
        double dx = tx - a->x, dz = tz - a->z, dist = sqrt(dx * dx + dz * dz);
        float brg = (float)atan2(dx, dz) - a->heading;
        float rr = (float)(dist / 20000.0) * r;     /* the outer ring is 20 km */
        if (rr > r) rr = r;
        float px = c + sinf(brg) * rr, py = c + 2 - cosf(brg) * rr;
        if (rhdg >= 0) {
            float ra = (float)rhdg - a->heading;
            cv_line(t, px - sinf(ra) * 4, py + cosf(ra) * 4, px + sinf(ra) * 4, py - cosf(ra) * 4, 2, cy);
        } else cv_circle(t, px, py, 2.5f, cy);
        cv_text(t, 7, 50, 1, cy, code);
        char b[12];
        snprintf(b, sizeof b, "%d", (int)(dist / (in->metric ? 1000.0 : 1852.0) + 0.5));
        cv_text(t, 57 - cv_text_w(1, b), 50, 1, w, b);
    }
    /* our plane in the middle, pointing up */
    cv_line(t, c, c - 2, c, c + 6, 2, w);
    cv_line(t, c - 4, c + 1, c + 4, c + 1, 1, w);
    char h[6];
    snprintf(h, sizeof h, "%03d", ((int)(wrap2pi(a->heading) * 57.2958f + 0.5f)) % 360);
    cv_text_c(t, 32, 7, 1, g, h);
}

/* small fuel gauge, needle from empty to full */
static void draw_fuel(R3DTex *t, const Aircraft *a)
{
    dial(t);
    float fmax = ac_fuel_max(a) > 0 ? ac_fuel_max(a) : 5000;
    for (int k = 0; k <= 4; k++) tick(t, 31.5f, 31.5f, 22, 29, -2.2f + 4.4f * k / 4, 2, C(230, 230, 230));
    needle(t, -2.2f + 4.4f * clampf(a->fuel / fmax, 0, 1), 24, 2, a->fuel_out ? C(250, 70, 50) : C(250, 250, 250));
    cv_text_c(t, 32, 42, 1, C(180, 180, 180), "FUEL");
}

/* left plate under the left display (128 x 64): three gear lights over the gear handle,
 * and the parking brake on the right */
static void draw_gearp(R3DTex *t, const Aircraft *a)
{
    cv_clear(t, C(44, 46, 48));
    px16 w = C(225, 225, 225);
    cv_text_c(t, 22, 3, 1, w, "GEAR");
    px16 lc = a->gear > 0.99f ? C(60, 240, 90) : a->gear < 0.01f ? C(30, 34, 30) : C(240, 60, 40);
    float lp[3][2] = {{22, 16}, {13, 25}, {31, 25}};
    for (int i = 0; i < 3; i++) {
        cv_circle(t, lp[i][0], lp[i][1], 4.5f, C(14, 14, 14));
        cv_circle(t, lp[i][0], lp[i][1], 3.2f, lc);
    }
    cv_text(t, 40, 41, 1, C(170, 170, 170), a->gear_down ? "DN" : "UP");
    cv_rect(t, 64, 2, 1, 60, C(70, 74, 78));
    cv_text_c(t, 106, 3, 1, w, "PARK");
    cv_text_c(t, 106, 12, 1, w, "BRAKE");
    if (a->park_brake) cv_text_c(t, 106, 54, 1, C(250, 80, 60), "SET");
}

/* right plate under the right display (128 x 64): the autopilot button */
static void draw_rplate(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    cv_clear(t, C(44, 46, 48));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), dim = C(150, 150, 150);
    (void)in;
    cv_text_c(t, 64, 3, 1, w, "AUTOPILOT");
    cv_text_c(t, 64, 54, 1, a->ap_on ? g : dim, a->ap_on ? "ON" : "OFF");
}

/* the engine start panel on the left console, behind the throttles, seen from above with
 * forward up the texture (128 x 256): fuel pumps, then the APU and auto start, then the two
 * engine start buttons, left engine on the left */
static void draw_start(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    cv_clear(t, C(40, 43, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114), line = C(70, 74, 78);
    cv_rect(t, 0, 0, 128, 1, line);
    cv_rect(t, 0, 82, 128, 1, line);
    cv_rect(t, 0, 164, 128, 1, line);
    cv_rect(t, 64, 2, 1, 252, line);
    for (int e = 0; e < 2; e++) {
        int cx = e ? 96 : 32;
        cv_text_c(t, cx, 4, 1, w, e ? "FUEL R" : "FUEL L");
        cv_text_c(t, cx, 68, 1, a->pump[e] ? g : dim, a->pump[e] ? "ON" : "OFF");
        cv_text_c(t, cx, 168, 1, w, e ? "START R" : "START L");
        const char *st = a->eng_state[e] == SYS_RUN ? "RUN" : a->eng_state[e] == SYS_STARTING ? "SPIN" : "OFF";
        px16 c = a->eng_state[e] == SYS_RUN ? g : a->eng_state[e] == SYS_STARTING ? am : dim;
        cv_text_c(t, cx, 240, 1, c, st);
    }
    cv_text_c(t, 32, 86, 1, w, "APU");
    cv_text_c(t, 32, 150, 1, a->apu_state == SYS_RUN ? g : a->apu_state == SYS_STARTING ? am : dim,
              a->apu_state == SYS_RUN ? "READY" : a->apu_state == SYS_STARTING ? "SPIN" : "OFF");
    cv_text_c(t, 96, 86, 1, w, "AUTO");
    cv_text_c(t, 96, 95, 1, w, "START");
    cv_text_c(t, 96, 150, 1, in->autostart ? g : dim, in->autostart ? "ON" : "OFF");
}

/* the canopy switch plate under the right display (64 x 32) */
static void draw_canopy(R3DTex *t, const Aircraft *a)
{
    cv_clear(t, C(40, 43, 46));
    cv_text_c(t, 32, 2, 1, C(225, 225, 225), "CANOPY");
    cv_text_c(t, 32, 22, 1, a->canopy_open ? C(250, 175, 40) : C(110, 110, 114), a->canopy_open ? "OPEN" : "SHUT");
}

/* left console, seen from above (forward is up the texture): flaps, throttles, cutoffs */
static void draw_lcon(R3DTex *t, const Aircraft *a)
{
    cv_clear(t, C(44, 46, 48));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), r = C(250, 80, 60);
    char b[16];
    snprintf(b, sizeof b, "FLAP %s", flap_name(a->flaps));
    cv_text(t, 18, 3, 1, w, b);
    cv_text_c(t, 32, 70, 1, w, "THROTTLE");
    cv_text_c(t, 32, 84, 1, w, "CUTOFF");
    for (int e = 0; e < 2; e++) {
        const char *s = a->thr_cut[e] ? "OFF" : "IDLE";
        int x = e ? 48 : 16;
        cv_text_c(t, x, 117, 1, a->thr_cut[e] ? r : g, s);
        cv_text_c(t, x, 62, 1, C(170, 170, 170), e ? "R" : "L");
    }
}


/* a tiny round gauge with a needle, for the engine block */
static void mini_dial(R3DTex *t, float cx, float cy, float r, float v, px16 nc)
{
    cv_circle(t, cx, cy, r, C(12, 12, 14));
    cv_ring(t, cx, cy, r, 1, C(80, 80, 86));
    float a = -2.4f + 4.8f * clampf(v, 0, 1);
    cv_line(t, cx, cy, cx + sinf(a) * (r - 2), cy - cosf(a) * (r - 2), 1, nc);
}

/* engine gauges right of the heading dial (128 x 64): four across, three down, left and right
 * engine side by side (temperature and fan, core and fuel flow, oil and hydraulics) */
static void draw_egauge(R3DTex *t, const Aircraft *a)
{
    cv_clear(t, C(44, 46, 48));
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 4; col++) {
            int e = col & 1;
            float n = clampf(a->eng_n[e], 0, 1);
            float v = row == 0 ? (col < 2 ? n * 0.8f : n) : row == 1 ? (col < 2 ? n : n * 0.7f) : (n > 0.3f ? 0.6f : n * 2);
            px16 nc = a->eng_state[e] == SYS_RUN ? C(250, 250, 250) : a->eng_state[e] == SYS_STARTING ? C(250, 175, 40) : C(150, 150, 150);
            mini_dial(t, 16 + col * 32, 11 + row * 21, 9.5f, v, nc);
        }
}

/* the keypad under the HUD (64 x 32): rows of small keys */
static void draw_ufc(R3DTex *t)
{
    cv_clear(t, C(30, 31, 33));
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 8; k++) cv_rect(t, 3 + k * 7 + (r == 1 ? 0 : 0), 4 + r * 9, 5, 6, C(78, 80, 84));
    cv_rect(t, 3, 1, 58, 2, C(20, 60, 30));
}

/* the keypad and screen on the centre pedestal (64 x 64) */
static void draw_cdu(R3DTex *t)
{
    cv_clear(t, C(36, 38, 40));
    cv_rect(t, 6, 3, 52, 18, C(4, 8, 6));
    for (int k = 0; k < 4; k++) cv_rect(t, 9, 5 + k * 4, 30 - k * 5, 1, C(70, 235, 100));
    for (int r = 0; r < 5; r++)
        for (int k = 0; k < 6; k++) cv_rect(t, 4 + k * 10, 25 + r * 8, 7, 5, C(80, 82, 86));
}

/* switch panels for the long side consoles (64 x 128): panels split by lines, each with a few
 * switches, knobs and a lamp */
static void draw_swp(R3DTex *t)
{
    cv_clear(t, C(42, 44, 46));
    px16 line = C(70, 74, 78), sw = C(180, 180, 186), knob = C(20, 20, 22), lab = C(200, 200, 205);
    for (int p = 0; p < 4; p++) {
        int y = p * 32;
        cv_rect(t, 0, y, 64, 1, line);
        cv_rect(t, 6, y + 4, 22, 2, lab);
        if (p & 1) {
            for (int k = 0; k < 3; k++) cv_circle(t, 12 + k * 20, y + 19, 5, knob);
        } else {
            for (int k = 0; k < 4; k++) cv_rect(t, 8 + k * 14, y + 13, 3, 10, sw);
            cv_circle(t, 54, y + 6, 2, p ? C(250, 175, 40) : C(70, 235, 100));
        }
    }
}

/* the small standby gauges beside the HUD (32 x 32) */
static void draw_stby(R3DTex *t)
{
    cv_clear(t, C(30, 31, 33));
    cv_circle(t, 15.5f, 15.5f, 13, C(12, 12, 14));
    cv_ring(t, 15.5f, 15.5f, 13, 1, C(90, 90, 96));
    cv_line(t, 15.5f, 15.5f, 15.5f, 5, 1, C(240, 240, 240));
}

static void draw_static(void)
{
    draw_ufc(g_tex[I_UFC]);
    draw_cdu(g_tex[I_CDU]);
    draw_swp(g_tex[I_SWP]);
    draw_stby(g_tex[I_STBY]);
}

static void glow_all(Mesh *m)
{
    mesh_glow_last(m, m->nv);
}

static void build_parts(void)
{
    u32 metal = RGB(185, 185, 190), black = RGB(25, 25, 28);
    mesh_init(&m_bat, NULL, 0);
    mesh_box(&m_bat, 0, 0, -0.022f, 0.005f, 0.005f, 0.022f, metal);
    mesh_box(&m_bat, 0, 0, -0.045f, 0.007f, 0.007f, 0.004f, RGB(230, 230, 235));
    mesh_init(&m_plate, NULL, 0);
    mesh_box(&m_plate, 0, 0, -0.003f, 0.014f, 0.02f, 0.003f, RGB(30, 30, 34));
    mesh_init(&m_btn, NULL, 0);
    mesh_box(&m_btn, 0, 0, -0.008f, 0.018f, 0.012f, 0.008f, RGB(70, 70, 76));
    mesh_init(&m_btn_lit, NULL, 0);
    mesh_box(&m_btn_lit, 0, 0, -0.008f, 0.018f, 0.012f, 0.008f, RGB(90, 255, 130));
    glow_all(&m_btn_lit);
    mesh_init(&m_knob, NULL, 0);
    {
        float z[3] = {0, -0.012f, -0.022f}, y[3] = {0, 0, 0}, r[3] = {0.017f, 0.016f, 0.013f};
        mesh_tube(&m_knob, 3, z, y, r, r, 8, 0, RGB(40, 40, 44), NULL, 1);
        mesh_box(&m_knob, 0, 0.009f, -0.023f, 0.002f, 0.006f, 0.002f, RGB(230, 230, 230));   /* pointer line */
    }
    mesh_init(&m_plunger, NULL, 0);
    mesh_box(&m_plunger, 0, 0, -0.04f, 0.004f, 0.004f, 0.04f, metal);
    mesh_box(&m_plunger, 0, 0, -0.085f, 0.016f, 0.016f, 0.01f, black);
    mesh_init(&m_lever_thr, NULL, 0);
    mesh_box(&m_lever_thr, 0, 0.05f, 0, 0.004f, 0.05f, 0.005f, metal);
    mesh_box(&m_lever_thr, 0, 0.11f, 0.004f, 0.013f, 0.015f, 0.021f, black);
    mesh_box(&m_lever_thr, 0, 0.127f, 0.013f, 0.008f, 0.004f, 0.005f, RGB(70, 70, 74));   /* thumb switch */
    mesh_init(&m_lever_flap, NULL, 0);
    mesh_box(&m_lever_flap, 0, 0.035f, 0, 0.003f, 0.035f, 0.004f, metal);
    mesh_box(&m_lever_flap, 0, 0.074f, 0, 0.011f, 0.005f, 0.012f, RGB(230, 230, 230));
    mesh_init(&m_lever_park, NULL, 0);
    mesh_box(&m_lever_park, 0, 0.05f, 0, 0.004f, 0.05f, 0.005f, metal);
    mesh_box(&m_lever_park, 0, 0.105f, 0, 0.012f, 0.012f, 0.012f, RGB(200, 40, 30));
    mesh_init(&m_gear, NULL, 0);
    mesh_box(&m_gear, 0, 0, -0.035f, 0.005f, 0.005f, 0.035f, metal);
    {
        float z[2] = {-0.07f, -0.085f}, y[2] = {0, 0}, r[2] = {0.016f, 0.016f};
        mesh_tube(&m_gear, 2, z, y, r, r, 8, 0, RGB(235, 235, 235), NULL, 1);
    }
    mesh_init(&m_flapsw, NULL, 0);
    mesh_box(&m_flapsw, 0, 0, -0.025f, 0.005f, 0.005f, 0.025f, metal);
    mesh_box(&m_flapsw, 0, 0, -0.05f, 0.016f, 0.006f, 0.008f, RGB(235, 235, 235));
    mesh_init(&m_pull, NULL, 0);
    mesh_box(&m_pull, 0, 0, -0.02f, 0.004f, 0.004f, 0.02f, metal);
    mesh_box(&m_pull, 0, 0, -0.045f, 0.025f, 0.008f, 0.006f, RGB(200, 40, 30));
    mesh_init(&m_stick, NULL, 0);
    mesh_box(&m_stick, 0, 0.02f, 0, 0.04f, 0.02f, 0.04f, RGB(30, 30, 32));      /* boot */
    mesh_box(&m_stick, 0, 0.16f, 0, 0.011f, 0.14f, 0.011f, RGB(45, 45, 48));
    mesh_box(&m_stick, 0, 0.32f, 0.005f, 0.024f, 0.05f, 0.026f, RGB(28, 28, 30)); /* grip */
    mesh_box(&m_stick, 0, 0.372f, 0.012f, 0.02f, 0.006f, 0.02f, RGB(40, 40, 43));  /* top with its hat switches */
    mesh_box(&m_stick, 0, 0.36f, 0.03f, 0.008f, 0.006f, 0.006f, RGB(200, 40, 30));
    mesh_box(&m_stick, 0, 0.3f, 0.034f, 0.006f, 0.012f, 0.006f, RGB(60, 60, 64));  /* trigger */
    Mesh *all[] = {&m_bat, &m_plate, &m_btn, &m_knob, &m_plunger, &m_lever_thr, &m_lever_flap, &m_lever_park, &m_gear, &m_flapsw, &m_pull, &m_stick};
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) glow_all(all[i]);
    int sizes[I_COUNT][2] = {{6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {6, 6}, {7, 6}, {7, 6}, {7, 8}, {6, 7}, {6, 6}, {6, 6},
                             {7, 6}, {6, 5}, {6, 6}, {6, 7}, {5, 5}, {6, 5}};
    for (int i = 0; i < I_COUNT; i++) g_tex[i] = tex_new(sizes[i][0], sizes[i][1]);
    draw_static();
    g_parts_built = 1;
}

static Xform frame_tilt(float ox, float oy, float oz, float t)
{
    Xform x;
    xf_identity(&x);
    x.x = ox; x.y = oy; x.z = oz;
    x.rot[0] = 1; x.rot[1] = 0; x.rot[2] = 0;
    x.rot[3] = 0; x.rot[4] = cosf(t); x.rot[5] = sinf(t);
    x.rot[6] = 0; x.rot[7] = -sinf(t); x.rot[8] = cosf(t);
    return x;
}

/* add a box given in a frame to the fixed mesh (in plane space) */
static void fbox(Cockpit *ck, int fr, float cx, float cy, float cz, float hx, float hy, float hz, u32 col)
{
    const Xform *f = &ck->fr[fr];
    float c[8][3];
    for (int k = 0; k < 8; k++) {
        float lx = cx + ((k & 1) ? hx : -hx), ly = cy + ((k & 2) ? hy : -hy), lz = cz + ((k & 4) ? hz : -hz);
        c[k][0] = (float)f->x + f->rot[0] * lx + f->rot[3] * ly + f->rot[6] * lz;
        c[k][1] = (float)f->y + f->rot[1] * lx + f->rot[4] * ly + f->rot[7] * lz;
        c[k][2] = (float)f->z + f->rot[2] * lx + f->rot[5] * ly + f->rot[8] * lz;
    }
    float mid[3] = {0, 0, 0};
    for (int k = 0; k < 8; k++) for (int i = 0; i < 3; i++) mid[i] += c[k][i] / 8;
    static const int F[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (int f6 = 0; f6 < 6; f6++) mesh_quad(&ck->fixed, c[F[f6][0]], c[F[f6][1]], c[F[f6][2]], c[F[f6][3]], mid, NULL, col);
}

/* a solid between two points (a beam), square section of half size h */
static void beam(Cockpit *ck, const float *a, const float *b, float h, u32 col)
{
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float s[3] = {0, 1, 0};
    if (fabsf(d[1]) > fabsf(d[0]) + fabsf(d[2])) { s[0] = 1; s[1] = 0; }
    float u[3], v[3];
    v3_cross(u, d, s); v3_norm(u);
    v3_cross(v, d, u); v3_norm(v);
    float p[4][3];
    for (int k = 0; k < 4; k++) {
        float su = (k == 1 || k == 2) ? h : -h, sv = (k >= 2) ? h : -h;
        for (int i = 0; i < 3; i++) p[k][i] = a[i] + u[i] * su + v[i] * sv;
    }
    mesh_slab(&ck->fixed, p, d, col);
}

/* an instrument face: a square (w x h) on a frame at (cx, cy), facing the pilot, cz in front of
 * the frame's plane (negative is toward the pilot) */
static void face_at(Cockpit *ck, int fr, int inst, float cx, float cy, float cz, float w, float h)
{
    const Xform *f = &ck->fr[fr];
    float lp[4][2] = {{cx - w / 2, cy - h / 2}, {cx + w / 2, cy - h / 2}, {cx + w / 2, cy + h / 2}, {cx - w / 2, cy + h / 2}};
    float p[4][3];
    for (int k = 0; k < 4; k++) {
        float lz = cz - 0.002f;
        p[k][0] = (float)f->x + f->rot[0] * lp[k][0] + f->rot[3] * lp[k][1] + f->rot[6] * lz;
        p[k][1] = (float)f->y + f->rot[1] * lp[k][0] + f->rot[4] * lp[k][1] + f->rot[7] * lz;
        p[k][2] = (float)f->z + f->rot[2] * lp[k][0] + f->rot[5] * lp[k][1] + f->rot[8] * lz;
    }
    float behind[3] = {(float)f->x + f->rot[6], (float)f->y + f->rot[7], (float)f->z + f->rot[8]};
    float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    Mesh *m = &ck->inst[inst];
    if (!m->tex) mesh_init(m, g_tex[inst], R3D_TEX);
    /* the face looks away from a point behind the panel, so toward the pilot */
    float mid[3] = {(p[0][0] + p[2][0]) / 2, (p[0][1] + p[2][1]) / 2, (p[0][2] + p[2][2]) / 2};
    float in[3] = {mid[0] + (behind[0] - (float)f->x), mid[1] + (behind[1] - (float)f->y), mid[2] + (behind[2] - (float)f->z)};
    mesh_quad(m, p[0], p[1], p[2], p[3], in, uv, RGB(128, 128, 128));
    mesh_glow_last(m, 4);
}

static void face(Cockpit *ck, int fr, int inst, float cx, float cy, float w, float h)
{
    face_at(ck, fr, inst, cx, cy, 0, w, h);
}

static void add_ctl(Cockpit *ck, int kind, int action, int fr, float x, float y, float z, int index)
{
    if (ck->nctl >= 40) return;
    Ctl *c = &ck->ctl[ck->nctl++];
    memset(c, 0, sizeof *c);
    c->kind = kind; c->action = action; c->frame = fr;
    c->pos[0] = x; c->pos[1] = y; c->pos[2] = z;
    c->index = index;
    Xform l;
    xf_identity(&l);
    l.x = x; l.y = y; l.z = z;
    xf_mul(&c->base, &ck->fr[fr], &l);
    if (kind == K_SWITCH || kind == K_FLAPSW) fbox(ck, fr, x, y, z - 0.003f, 0.014f, 0.02f, 0.003f, RGB(30, 30, 34));
    if (kind == K_KNOB) fbox(ck, fr, x, y, z - 0.002f, 0.022f, 0.022f, 0.002f, RGB(35, 35, 38));
}

/* a point given in a frame, in plane space */
static void fpt(const Cockpit *ck, int fr, float x, float y, float z, float *o)
{
    const Xform *f = &ck->fr[fr];
    o[0] = (float)f->x + f->rot[0] * x + f->rot[3] * y + f->rot[6] * z;
    o[1] = (float)f->y + f->rot[1] * x + f->rot[4] * y + f->rot[7] * z;
    o[2] = (float)f->z + f->rot[2] * x + f->rot[5] * y + f->rot[8] * z;
}

/* the A-10's single seat cockpit: a front panel with the flight instruments, a canopy switch,
 * gear and brake on the left, auto start and autopilot on the right, throttles and flaps on
 * the left console, a centre stick and the HUD frame on the glareshield */
static void build(Cockpit *ck, int type)
{
    if (!g_parts_built) build_parts();
    tex_init();
    memset(ck, 0, sizeof *ck);
    mesh_init(&ck->fixed, NULL, 0);
    ac_eye(type, ck->eye);
    const float *E = ck->eye;
    float cw = 0.46f, hw = 0.36f;
    float ccy = E[1] - 0.42f, ccz = E[2] + 0.26f;   /* left console top */
    ck->fr[FR_PLANE] = (Xform){0, 0, 0, {1, 0, 0, 0, 1, 0, 0, 0, 1}};
    ck->fr[FR_PANEL] = frame_tilt(0, E[1] - 0.32f, E[2] + 0.52f, 0.12f);
    ck->fr[FR_PEDESTAL] = frame_tilt(-0.33f, ccy, ccz, -0.12f);
    ck->fr[FR_OVERHEAD] = frame_tilt(-0.33f, ccy, ccz, -0.12f + PI_F * 0.5f);
    ck->fr[FR_RPED] = frame_tilt(0.33f, ccy, ccz, -0.12f);
    ck->fr[FR_ROVER] = frame_tilt(0.33f, ccy, ccz, -0.12f + PI_F * 0.5f);
    u32 panel = RGB(44, 46, 48), frame = RGB(40, 42, 44), dark = RGB(18, 19, 20), wall = RGB(70, 76, 78);

    /* panel, glareshield (deep and black, like the real one), and below the panel so no gap shows */
    fbox(ck, FR_PANEL, 0, -0.025f, 0.015f, hw, 0.175f, 0.015f, panel);
    fbox(ck, FR_PANEL, 0, 0.16f, -0.05f, hw + 0.01f, 0.01f, 0.065f, dark);
    fbox(ck, FR_PANEL, 0, 0.151f, -0.112f, hw + 0.01f, 0.004f, 0.004f, RGB(30, 31, 32));   /* its front lip */
    fbox(ck, FR_PANEL, 0, -0.42f, 0.1f, hw, 0.22f, 0.1f, RGB(32, 34, 36));
    /* raised frames round the two displays */
    for (int side = -1; side <= 1; side += 2) {
        float x = side * 0.225f;
        fbox(ck, FR_PANEL, x, 0.133f, -0.006f, 0.081f, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x, -0.023f, -0.006f, 0.081f, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x - 0.081f, 0.055f, -0.006f, 0.006f, 0.084f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x + 0.081f, 0.055f, -0.006f, 0.006f, 0.084f, 0.006f, RGB(34, 35, 37));
    }
    /* walls, floor, consoles */
    float zb = E[2] - 0.8f, zf = E[2] + 0.75f, ysill = E[1] - 0.17f, yfl = E[1] - 0.95f;
    for (int side = -1; side <= 1; side += 2) {
        fbox(ck, FR_PLANE, side * cw, (yfl + ysill) / 2, (zb + zf) / 2, 0.03f, (ysill - yfl) / 2, (zf - zb) / 2, wall);
        float a[3] = {side * cw * 0.97f, ysill, zb}, b[3] = {side * cw * 0.97f, ysill, zf};
        beam(ck, a, b, 0.04f, frame);
    }
    fbox(ck, FR_PLANE, 0, yfl, (zb + zf) / 2, cw, 0.02f, (zf - zb) / 2, RGB(40, 42, 44));
    /* long side consoles, from beside the panel back past the seat */
    fbox(ck, FR_PEDESTAL, 0, -0.12f, -0.2f, 0.09f, 0.12f, 0.42f, RGB(50, 54, 56));
    fbox(ck, FR_RPED, 0, -0.12f, -0.2f, 0.09f, 0.12f, 0.42f, RGB(50, 54, 56));
    /* centre pedestal under the panel, between the knees, with its keypad */
    fbox(ck, FR_PANEL, 0, -0.33f, -0.04f, 0.075f, 0.13f, 0.04f, RGB(38, 40, 42));
    face_at(ck, FR_PANEL, I_CDU, 0, -0.31f, -0.08f, 0.13f, 0.13f);
    {
        /* windscreen frame: thick posts from the glareshield corners to a top bow */
        float a[3], b[3], c[3], d[3];
        fpt(ck, FR_PANEL, -hw * 0.96f, 0.18f, -0.12f, a);
        fpt(ck, FR_PANEL, hw * 0.96f, 0.18f, -0.12f, b);
        c[0] = -0.3f; c[1] = E[1] + 0.25f; c[2] = E[2] + 0.3f;
        d[0] = 0.3f; d[1] = c[1]; d[2] = c[2];
        beam(ck, a, c, 0.042f, frame);
        beam(ck, b, d, 0.042f, frame);
        beam(ck, c, d, 0.036f, frame);
        /* the canopy bow behind the seat */
        float p[4][3] = {{-cw, ysill, E[2] - 0.45f}, {-0.26f, E[1] + 0.3f, E[2] - 0.45f}, {0.26f, E[1] + 0.3f, E[2] - 0.45f}, {cw, ysill, E[2] - 0.45f}};
        for (int i = 0; i < 3; i++) beam(ck, p[i], p[i + 1], 0.04f, frame);
        /* HUD: a frame of two side posts and a top bar standing on the glareshield, big enough to go
         * all the way round the HUD picture (24 degrees wide with its numbers at the sides, 7 degrees
         * above the gun line to 15 below), and a box at its foot */
        float hb[3];
        fpt(ck, FR_PANEL, 0, 0.18f, -0.09f, hb);
        float zd = hb[2] - E[2];                       /* how far in front of the eye the frame stands */
        float hx = zd * 0.374f;                        /* tan 20.5 degrees: past the speed and height numbers */
        float h0[3], h1[3], t0[3], t1[3];
        fpt(ck, FR_PANEL, -hx, 0.18f, -0.09f, h0);
        fpt(ck, FR_PANEL, hx, 0.18f, -0.09f, h1);
        t0[0] = h0[0]; t0[2] = h0[2] - 0.035f;
        t0[1] = E[1] + (t0[2] - E[2]) * 0.141f;        /* tan 8 degrees: just above the heading tape */
        t1[0] = h1[0]; t1[1] = t0[1]; t1[2] = t0[2];
        beam(ck, h0, t0, 0.012f, RGB(24, 25, 26));
        beam(ck, h1, t1, 0.012f, RGB(24, 25, 26));
        beam(ck, t0, t1, 0.01f, RGB(24, 25, 26));
        fbox(ck, FR_PLANE, 0, hb[1], hb[2] + 0.01f, hx + 0.015f, 0.012f, 0.035f, RGB(26, 27, 28));
        /* the keypad block in front of the HUD, and a small standby gauge on each side */
        fbox(ck, FR_PANEL, 0, 0.19f, -0.09f, 0.08f, 0.02f, 0.025f, RGB(26, 27, 28));
        face_at(ck, FR_PANEL, I_UFC, 0, 0.19f, -0.115f, 0.15f, 0.036f);
        for (int side = -1; side <= 1; side += 2) {
            fbox(ck, FR_PANEL, side * 0.21f, 0.2f, -0.09f, 0.026f, 0.026f, 0.015f, RGB(26, 27, 28));
            face_at(ck, FR_PANEL, I_STBY, side * 0.21f, 0.2f, -0.105f, 0.042f, 0.042f);
        }
        /* behind the seat: the seat's back and head box, a wall, and the top of the plane going
         * back behind the canopy, so looking over a shoulder shows the jet, not a hole */
        u32 skin = RGB(128, 130, 136);
        fbox(ck, FR_PLANE, E[0], E[1] - 0.52f, E[2] - 0.27f, 0.19f, 0.3f, 0.05f, RGB(60, 62, 58));
        fbox(ck, FR_PLANE, E[0], E[1] - 0.02f, E[2] - 0.3f, 0.1f, 0.1f, 0.05f, RGB(66, 68, 64));
        fbox(ck, FR_PLANE, E[0], E[1] - 0.16f, E[2] - 0.29f, 0.04f, 0.05f, 0.03f, RGB(50, 52, 48));
        float yt = ysill + 0.06f;
        fbox(ck, FR_PLANE, 0, (yfl + yt) / 2, E[2] - 0.62f, cw + 0.03f, (yt - yfl) / 2, 0.03f, RGB(56, 60, 62));
        fbox(ck, FR_PLANE, 0, (yfl + yt) / 2, E[2] - 1.65f, cw + 0.03f, (yt - yfl) / 2, 1.0f, skin);
        fbox(ck, FR_PLANE, 0, yt + 0.03f, E[2] - 1.5f, 0.26f, 0.03f, 0.85f, skin);
    }
    for (int side = -1; side <= 1; side += 2) {
        /* the ejection seat's sides with their yellow and black handles, where the strapping-in
         * view (model_draw_harness) has them, so they are there when you look down in flight too */
        float sx = E[0] + side * 0.27f;
        fbox(ck, FR_PLANE, sx, E[1] - 0.78f, E[2] + 0.02f, 0.035f, 0.08f, 0.24f, RGB(40, 42, 44));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.12f, 0.03f, 0.035f, 0.07f, RGB(232, 196, 40));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.05f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.19f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
    }

    /* the two square displays: engines on the left, a map on the right */
    face(ck, FR_PANEL, I_TAD, -0.225f, 0.055f, 0.15f, 0.15f);
    face(ck, FR_PANEL, I_ENG, 0.225f, 0.055f, 0.15f, 0.15f);
    /* round flight instruments between them: attitude over heading in the middle,
     * airspeed and fuel on the left, altitude and climb on the right */
    face(ck, FR_PANEL, I_ATT, 0.0f, 0.078f, 0.105f, 0.105f);
    face(ck, FR_PANEL, I_HDG, 0.0f, -0.036f, 0.105f, 0.105f);
    face(ck, FR_PANEL, I_ASI, -0.105f, 0.1f, 0.062f, 0.062f);
    face(ck, FR_PANEL, I_FUEL, -0.105f, 0.032f, 0.062f, 0.062f);
    face(ck, FR_PANEL, I_ALT, 0.105f, 0.1f, 0.062f, 0.062f);
    face(ck, FR_PANEL, I_VSI, 0.105f, 0.032f, 0.062f, 0.062f);
    /* under the left display: gear lights and handle, parking brake */
    face(ck, FR_PANEL, I_GEARP, -0.2525f, -0.065f, 0.205f, 0.075f);
    add_ctl(ck, K_GEAR, ACT_GEAR, FR_PANEL, -0.32f, -0.079f, 0, 0);
    add_ctl(ck, K_PULL, ACT_PARK, FR_PANEL, -0.185f, -0.074f, 0, 0);
    /* right of the heading dial: the engine gauges, then the autopilot */
    face(ck, FR_PANEL, I_EGAUGE, 0.1225f, -0.067f, 0.125f, 0.074f);
    face(ck, FR_PANEL, I_RPLATE, 0.275f, -0.065f, 0.17f, 0.075f);
    add_ctl(ck, K_BUTTON, ACT_AP, FR_PANEL, 0.275f, -0.072f, 0, 0);
    /* the canopy switch, low on the right (the engine switches are on the left console) */
    face(ck, FR_PANEL, I_CANOPY, 0.275f, -0.148f, 0.09f, 0.045f);
    add_ctl(ck, K_SWITCH, ACT_CANOPY, FR_PANEL, 0.275f, -0.158f, 0, 0);
    /* left console: labels on top, two throttles, the flap lever, two cutoff switches, then
     * behind them (with a gap so the throttles have room) the engine start panel: fuel pumps,
     * APU, auto start and the two start buttons, then a switch panel to the back */
    face(ck, FR_OVERHEAD, I_LCON, 0, 0, 0.12f, 0.24f);
    face(ck, FR_OVERHEAD, I_START, 0, -0.28f, 0.12f, 0.24f);
    face(ck, FR_OVERHEAD, I_SWP, 0, -0.55f, 0.13f, 0.28f);
    add_ctl(ck, K_SWITCH, ACT_PUMP_L, FR_OVERHEAD, -0.03f, -0.197f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_PUMP_R, FR_OVERHEAD, 0.03f, -0.197f, 0, 1);
    add_ctl(ck, K_SWITCH, ACT_APU, FR_OVERHEAD, -0.03f, -0.277f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_ENGINE, FR_OVERHEAD, 0.03f, -0.277f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_L, FR_OVERHEAD, -0.03f, -0.357f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_R, FR_OVERHEAD, 0.03f, -0.357f, 0, 1);
    /* right console: switch panels all along */
    face(ck, FR_ROVER, I_SWP, 0, 0.0f, 0.13f, 0.24f);
    face(ck, FR_ROVER, I_SWP, 0, -0.41f, 0.13f, 0.4f);
    for (int e = 0; e < 2; e++) add_ctl(ck, K_LEVER, ACT_THROTTLE, FR_PEDESTAL, e ? 0.02f : -0.02f, 0, 0.02f, e);
    add_ctl(ck, K_LEVER, ACT_FLAPS, FR_PEDESTAL, -0.05f, 0, 0.085f, 100);
    add_ctl(ck, K_SWITCH, ACT_CUT_L, FR_OVERHEAD, -0.03f, -0.07f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_CUT_R, FR_OVERHEAD, 0.03f, -0.07f, 0, 1);
    /* the stick, between the knees */
    ck->stick[0] = 0; ck->stick[1] = E[1] - 0.62f; ck->stick[2] = E[2] + 0.3f;
    ck->built = 1;
}


static Cockpit *get(int type)
{
    if (type < 0 || type >= NUM_PLANES) type = 0;
    if (!g_ck[type].built) build(&g_ck[type], type);
    return &g_ck[type];
}

void cockpit_eye(int type, float *eye) { ac_eye(type, eye); }

/* ---------------------------------------------------------------- drawing */

static CockpitInfo g_info;

static float target_of(const Ctl *c, const Aircraft *a)
{
    switch (c->action) {
    case ACT_THROTTLE: return a->throttle;
    case ACT_FLAPS: return a->flaps / (float)FLAP_STEPS;
    case ACT_GEAR: return a->gear_down ? 1.0f : 0.0f;
    case ACT_PARK: return a->park_brake ? 1.0f : 0.0f;
    case ACT_APU: return a->apu_sw ? 1.0f : 0.0f;
    case ACT_PUMP_L: return a->pump[0] ? 1.0f : 0.0f;
    case ACT_PUMP_R: return a->pump[1] ? 1.0f : 0.0f;
    case ACT_CUT_L: return a->thr_cut[0] ? 0.0f : 1.0f;
    case ACT_CUT_R: return a->thr_cut[1] ? 0.0f : 1.0f;
    case ACT_CANOPY: return a->canopy_open ? 1.0f : 0.0f;
    case ACT_LT_NAV: return (a->lights & LT_NAV) ? 1.0f : 0.0f;
    case ACT_LT_BCN: return (a->lights & LT_BEACON) ? 1.0f : 0.0f;
    case ACT_LT_STROBE: return (a->lights & LT_STROBE) ? 1.0f : 0.0f;
    case ACT_LT_LAND: return (a->lights & LT_LANDING) ? 1.0f : 0.0f;
    case ACT_HDG: return a->ap_hdg * 4.0f;
    case ACT_ALT: return a->ap_alt / 30.48f * 0.25f;
    case ACT_SPD: return a->ap_spd * 0.25f;
    }
    return 0;
}

static int lit_of(const Ctl *c, const Aircraft *a)
{
    switch (c->action) {
    case ACT_AP: return a->ap_on;
    case ACT_AP_NAV: return a->ap_mode == AP_NAV;
    case ACT_ENGINE: return g_info.autostart;
    case ACT_START_L: return a->eng_state[0] != SYS_OFF;
    case ACT_START_R: return a->eng_state[1] != SYS_OFF;
    }
    return 0;
}

static int g_type_drawn = -1;

void cockpit_draw(const Aircraft *a, const Xform *plane, const CockpitInfo *in, float dt)
{
    Cockpit *ck = get(a->type);
    const PlaneSpec *sp = &PLANES[a->type];
    g_type_drawn = a->type;
    int metric = in->metric;
    g_info = *in;
    (void)sp;
    float kt = a->ias * (metric ? 3.6f : 1.944f);
    draw_asi(g_tex[I_ASI], kt, metric ? 800.0f : 450.0f);
    draw_att(g_tex[I_ATT], a->pitch, a->bank);
    draw_alt(g_tex[I_ALT], (float)a->y * (metric ? 1.0f : 3.281f));
    draw_hdg(g_tex[I_HDG], a->heading, a->ap_hdg);
    draw_vsi(g_tex[I_VSI], a->vs * 196.85f);
    draw_eng(g_tex[I_ENG], a);
    draw_gearp(g_tex[I_GEARP], a);
    draw_rplate(g_tex[I_RPLATE], a, in);
    draw_start(g_tex[I_START], a, in);
    draw_canopy(g_tex[I_CANOPY], a);
    draw_lcon(g_tex[I_LCON], a);
    draw_tad(g_tex[I_TAD], a, in, dt);
    draw_fuel(g_tex[I_FUEL], a);
    draw_egauge(g_tex[I_EGAUGE], a);

    float light = 0.3f + 0.7f * in->daylight;
    float inst_light = fmaxf(light, 0.85f);
    mesh_draw_ex(&ck->fixed, plane, NULL, 0, light);
    for (int i = 0; i < I_COUNT; i++)
        if (ck->inst[i].nv) mesh_draw_ex(&ck->inst[i], plane, g_tex[i], R3D_TEX, inst_light);

    /* the stick: pull back for nose up, push sideways for bank */
    {
        Xform sk = *plane, t1, t2;
        const float *p = ck->stick;
        sk.x += plane->rot[0] * p[0] + plane->rot[3] * p[1] + plane->rot[6] * p[2];
        sk.y += plane->rot[1] * p[0] + plane->rot[4] * p[1] + plane->rot[7] * p[2];
        sk.z += plane->rot[2] * p[0] + plane->rot[5] * p[1] + plane->rot[8] * p[2];
        xf_local(&t1, &sk, 0, 0, 0, 0, a->elev * 0.3f);
        xf_local(&t2, &t1, 0, 0, 0, 2, a->ail * 0.3f);
        mesh_draw_ex(&m_stick, &t2, NULL, 0, light);
    }

    /* controls: ease toward what the plane is set to, then draw */
    float k = fminf(1, dt * 10);
    for (int i = 0; i < ck->nctl; i++) {
        Ctl *c = &ck->ctl[i];
        float tgt = target_of(c, a);
        if (c->kind == K_KNOB) {
            float d = tgt - c->anim;
            if (fabsf(d) > 6) c->anim = tgt;   /* big jump: no spinning */
            else c->anim += d * k;
        } else {
            c->anim += (tgt - c->anim) * fminf(1, dt * 7);
        }
        c->press -= dt * 4;
        if (c->press < 0) c->press = 0;
        Xform b, m;
        xf_mul(&b, plane, &c->base);
        const Mesh *mesh = NULL;
        switch (c->kind) {
        case K_SWITCH:
            xf_local(&m, &b, 0, 0, 0, 0, -(c->anim * 2 - 1) * 0.45f);
            mesh = &m_bat;
            break;
        case K_FLAPSW:
            xf_local(&m, &b, 0, 0, 0, 0, (c->anim - 0.5f) * 0.9f);
            mesh = &m_flapsw;
            break;
        case K_BUTTON:
            m = b;
            {
                float d = sinf(fminf(c->press, 1) * PI_F) * 0.007f;
                m.x += b.rot[6] * d; m.y += b.rot[7] * d; m.z += b.rot[8] * d;
            }
            mesh = lit_of(c, a) ? &m_btn_lit : &m_btn;
            break;
        case K_KNOB:
            xf_local(&m, &b, 0, 0, 0, 2, c->anim);
            {
                float d = sinf(fminf(c->press, 1) * PI_F) * 0.004f;
                m.x += b.rot[6] * d; m.y += b.rot[7] * d; m.z += b.rot[8] * d;
            }
            mesh = &m_knob;
            break;
        case K_PLUNGER:
            m = b;
            {
                float d = (1 - c->anim) * 0.06f;   /* pushed in = full power */
                m.x -= b.rot[6] * d; m.y -= b.rot[7] * d; m.z -= b.rot[8] * d;
            }
            mesh = &m_plunger;
            break;
        case K_PULL:
            m = b;
            {
                float d = c->anim * 0.05f;
                m.x -= b.rot[6] * d; m.y -= b.rot[7] * d; m.z -= b.rot[8] * d;
            }
            mesh = &m_pull;
            break;
        case K_GEAR:
            xf_local(&m, &b, 0, 0, 0, 0, (c->anim - 0.5f) * 0.9f);
            mesh = &m_gear;
            break;
        case K_LEVER: {
            float ang = c->action == ACT_FLAPS ? (c->anim - 0.5f) * 0.9f : -(c->anim - 0.5f) * 0.9f;
            xf_local(&m, &b, 0, 0, 0, 0, ang);
            mesh = c->action == ACT_THROTTLE ? &m_lever_thr : c->action == ACT_FLAPS ? &m_lever_flap : &m_lever_park;
            break;
        }
        }
        if (mesh) mesh_draw_ex(mesh, &m, NULL, 0, mesh == &m_btn_lit ? 1.0f : light);
        /* remember where it is on the screen, for touching */
        float sx, sy, dep;
        if (r3d_project(b.x, b.y, b.z, &sx, &sy, &dep) && dep > 0.05f) {
            c->sx = sx * (960.0f / R3D_W);
            c->sy = sy * (544.0f / R3D_H);
        } else {
            c->sx = -1000;
            c->sy = -1000;
        }
    }
}

/* ---------------------------------------------------------------- touching */

static int g_active = -1;
static float g_hold, g_label_t;
static int g_label_ctl = -1;

static int find(float tx, float ty)
{
    if (g_type_drawn < 0) return -1;
    Cockpit *ck = get(g_type_drawn);
    int best = -1;
    float bd = 40 * 40;
    for (int i = 0; i < ck->nctl; i++) {
        Ctl *c = &ck->ctl[i];
        float dx = c->sx - tx, dy = c->sy - ty, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static int act_of(Ctl *c, float tx, float ty, int *delta)
{
    *delta = 0;
    switch (c->kind) {
    case K_KNOB: *delta = tx < c->sx ? -1 : 1; break;
    case K_PLUNGER: *delta = ty < c->sy ? 1 : -1; break;
    case K_LEVER:
        if (c->action == ACT_THROTTLE) *delta = ty < c->sy - 6 ? 1 : -1;
        else if (c->action == ACT_FLAPS) *delta = ty < c->sy - 6 ? -1 : 1;
        break;
    case K_FLAPSW: *delta = ty < c->sy ? -1 : 1; break;
    }
    c->press = 1;
    return c->action;
}

int cockpit_touch(int tapped, int touching, float tx, float ty, float dt, int *delta)
{
    *delta = 0;
    g_label_t -= dt;
    if (!touching) { g_active = -1; return ACT_NONE; }
    if (g_type_drawn < 0) return ACT_NONE;
    Cockpit *ck = get(g_type_drawn);
    if (tapped) {
        g_active = find(tx, ty);
        g_hold = 0;
        if (g_active < 0) return ACT_NONE;
        g_label_ctl = g_active;
        g_label_t = 2.0f;
        return act_of(&ck->ctl[g_active], tx, ty, delta);
    }
    if (g_active < 0) return ACT_NONE;
    Ctl *c = &ck->ctl[g_active];
    g_label_t = 2.0f;
    /* knobs and throttles repeat while held */
    int repeats = c->kind == K_KNOB || c->kind == K_PLUNGER || (c->kind == K_LEVER && c->action == ACT_THROTTLE);
    if (!repeats) return ACT_NONE;
    float before = g_hold;
    g_hold += dt;
    float start = 0.35f, step = g_hold > 1.5f ? 0.04f : 0.09f;
    if (g_hold > start && floorf((g_hold - start) / step) != floorf((before - start) / step)) return act_of(c, tx, ty, delta);
    return ACT_NONE;
}

static const char *NAMES[ACT_COUNT] = {"", "Throttle", "Flaps", "Landing gear", "Parking brake", "Auto start",
    "Navigation lights", "Beacon", "Strobe lights", "Landing lights", "Autopilot", "Autopilot NAV",
    "Autopilot heading", "Autopilot altitude", "Autopilot speed",
    "APU", "Left fuel pump", "Right fuel pump", "Start left engine", "Start right engine",
    "Left throttle", "Right throttle", "Canopy"};

static const char *sys_word(int st) { return st == SYS_RUN ? "RUNNING" : st == SYS_STARTING ? "STARTING" : "OFF"; }

const char *cockpit_label(const Aircraft *a)
{
    static char buf[64];
    if (g_label_t <= 0 || g_label_ctl < 0 || g_type_drawn != a->type) return NULL;
    Cockpit *ck = get(a->type);
    if (g_label_ctl >= ck->nctl) return NULL;
    const Ctl *c = &ck->ctl[g_label_ctl];
    const char *n = NAMES[c->action] ? NAMES[c->action] : "";
    static const char *FL[3] = {"UP", "MANEUVER", "DOWN"};
    switch (c->action) {
    case ACT_THROTTLE: snprintf(buf, sizeof buf, "%s %d%%", n, (int)(a->throttle * 100 + 0.5f)); break;
    case ACT_FLAPS: snprintf(buf, sizeof buf, "%s %s", n, FL[a->flaps < 0 ? 0 : a->flaps > 2 ? 2 : a->flaps]); break;
    case ACT_GEAR: snprintf(buf, sizeof buf, "%s %s", n, a->gear_down ? "DOWN" : "UP"); break;
    case ACT_PARK: snprintf(buf, sizeof buf, "%s %s", n, a->park_brake ? "SET" : "OFF"); break;
    case ACT_HDG: snprintf(buf, sizeof buf, "%s %03d", n, ((int)(wrap2pi(a->ap_hdg) * 57.2958f + 0.5f)) % 360); break;
    case ACT_ALT: case ACT_SPD: snprintf(buf, sizeof buf, "%s", n); break;
    case ACT_AP: snprintf(buf, sizeof buf, "%s %s", n, a->ap_on ? "ON" : "OFF"); break;
    case ACT_AP_NAV: snprintf(buf, sizeof buf, "%s %s", n, a->ap_mode == AP_NAV ? "ON" : "OFF"); break;
    case ACT_ENGINE: snprintf(buf, sizeof buf, "%s %s", n, g_info.autostart ? "ON" : "OFF"); break;
    case ACT_APU: snprintf(buf, sizeof buf, "%s %s", n, a->apu_state == SYS_RUN ? "READY" : sys_word(a->apu_state)); break;
    case ACT_START_L: snprintf(buf, sizeof buf, "%s: %s", n, sys_word(a->eng_state[0])); break;
    case ACT_START_R: snprintf(buf, sizeof buf, "%s: %s", n, sys_word(a->eng_state[1])); break;
    case ACT_CUT_L: snprintf(buf, sizeof buf, "%s %s", n, a->thr_cut[0] ? "OFF" : "IDLE"); break;
    case ACT_CUT_R: snprintf(buf, sizeof buf, "%s %s", n, a->thr_cut[1] ? "OFF" : "IDLE"); break;
    case ACT_CANOPY: snprintf(buf, sizeof buf, "%s %s", n, a->canopy_open ? "OPEN" : "CLOSED"); break;
    default: snprintf(buf, sizeof buf, "%s %s", n, target_of(c, a) > 0.5f ? "ON" : "OFF"); break;
    }
    return buf;
}

/* a short, sharp label for each control that can be seen, drawn by the HUD at full resolution
 * (the panel's own painted labels are too small to read on the Vita's screen) */
int cockpit_tags(const Aircraft *a, CockpitTag *out, int max)
{
    if (g_type_drawn != a->type) return 0;
    Cockpit *ck = get(a->type);
    int n = 0;
    for (int i = 0; i < ck->nctl && n < max; i++) {
        const Ctl *c = &ck->ctl[i];
        if (c->sx < 0 || c->sx > 960 || c->sy < 0 || c->sy > 544) continue;
        CockpitTag *t = &out[n];
        t->x = c->sx; t->y = c->sy; t->state = 0; t->text = NULL;
        switch (c->action) {
        case ACT_PUMP_L: t->text = "FUEL L"; t->state = a->pump[0]; break;
        case ACT_PUMP_R: t->text = "FUEL R"; t->state = a->pump[1]; break;
        case ACT_APU: t->text = a->apu_state == SYS_RUN ? "APU READY" : "APU"; t->state = a->apu_state == SYS_RUN ? 1 : a->apu_state ? 2 : 0; break;
        case ACT_START_L: t->text = "START L"; t->state = a->eng_state[0] == SYS_RUN ? 1 : a->eng_state[0] ? 2 : 0; break;
        case ACT_START_R: t->text = "START R"; t->state = a->eng_state[1] == SYS_RUN ? 1 : a->eng_state[1] ? 2 : 0; break;
        case ACT_CANOPY: t->text = a->canopy_open ? "CANOPY OPEN" : "CANOPY"; t->state = a->canopy_open ? 2 : 0; break;
        case ACT_GEAR: t->text = a->gear_down ? "GEAR DN" : "GEAR UP"; t->state = a->gear > 0.99f ? 1 : a->gear < 0.01f ? 0 : 3; break;
        case ACT_PARK: t->text = a->park_brake ? "BRAKE SET" : "BRAKE"; t->state = a->park_brake ? 2 : 0; break;
        case ACT_ENGINE: t->text = "AUTO START"; t->state = g_info.autostart; break;
        case ACT_AP: t->text = "AUTOPILOT"; t->state = a->ap_on; break;
        case ACT_CUT_L: t->text = a->thr_cut[0] ? "L OFF" : "L IDLE"; t->state = a->thr_cut[0] ? 3 : 1; break;
        case ACT_CUT_R: t->text = a->thr_cut[1] ? "R OFF" : "R IDLE"; t->state = a->thr_cut[1] ? 3 : 1; break;
        case ACT_FLAPS: t->text = a->flaps == 0 ? "FLAPS UP" : a->flaps == 1 ? "FLAPS MVR" : "FLAPS DN"; t->state = a->flaps ? 2 : 0; break;
        case ACT_THROTTLE: if (c->index == 0) t->text = "THROTTLES"; break;
        }
        if (t->text) n++;
    }
    return n;
}

void cockpit_pressed(int action)
{
    if (g_type_drawn < 0) return;
    Cockpit *ck = get(g_type_drawn);
    for (int i = 0; i < ck->nctl; i++)
        if (ck->ctl[i].action == action) ck->ctl[i].press = 1;
}
