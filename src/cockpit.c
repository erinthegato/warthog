/* cockpit.c - the A-10 cockpit built from boxes, with instruments drawn into small textures
 * every frame and switches, buttons and levers that move when used (by touch or by the pad) */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cockpit.h"
#include "b1b.h"
#include "tex.h"
#include "scene.h"
#include "world.h"
#include "weapons.h"
#include "emerg.h"
#include "tgp.h"
#include "game.h"
#include "platform.h"
#include "model.h"
#include "cdu.h"
#include "carrier.h"
#include "heli.h"

#define PI_F 3.14159265f

/* I_MFDL and I_MFDR are the two side screens (MFCDs), left and right */
enum { I_ASI, I_ATT, I_ALT, I_HDG, I_VSI, I_MFDR, I_GEARP, I_RPLATE, I_START, I_LCON, I_MFDL, I_FUEL,
       I_EGAUGE, I_LIGHTS, I_FUELP, I_CAUTION, I_MCAUTION, I_AHCP, I_FCTL, I_CMSP, I_ELEC, I_ENV, I_RADIO,
       I_HMCSP, I_LAD, I_IFEI, I_F18L, I_F18R, I_AHFIRE, I_AHL, I_AHR, I_UFC, I_CDU, I_STBY, I_CANOPY,
       I_B1SWP, I_B1BAY, I_B1OH, I_B1CP, I_COUNT };
/* (I_LAD, I_IFEI, I_F18L and I_F18R are the F/A-18E's: its big centre screen, the engine and fuel
 * display under it, and the plates either side of its two screens; I_AHFIRE, I_AHL and I_AHR are the
 * AH-64D's: its fire panel on the glareshield and the plates either side of its two screens. The
 * Apache's up-front display (EUFD) is drawn into I_IFEI and its keyboard unit (KU) into I_CDU) */
/* these never change, so they are drawn once */
#define I_FIRST_STATIC I_UFC
/* K_HOT is a place to touch with nothing drawn (a side screen, the master caution light) */
/* K_FIRE: a fire T-handle on the glareshield's face, pulled toward the pilot (it glows red in a fire) */
/* K_FIREBTN: the Apache's red-capped fire button (it glows red in a fire) */
enum { K_SWITCH, K_BUTTON, K_KNOB, K_PLUNGER, K_LEVER, K_GEAR, K_FLAPSW, K_PULL, K_HOT, K_FIRE, K_FIREBTN };
/* the Apache's collective: a K_LEVER with this index */
#define COLL_INDEX 50
#define MAX_CTL 128
enum { FR_PLANE, FR_PANEL, FR_PEDESTAL, FR_OVERHEAD, FR_RPED, FR_ROVER, FR_COUNT };

typedef struct {
    int kind, action, frame;
    float pos[3];            /* in its frame */
    float anim, press;
    Xform base;              /* in plane space */
    float sx, sy;            /* on screen (960 x 544) last frame, sy < 0 if not seen */
    float sd;                /* and how far in front of the eye (m) */
    int small;               /* on a small panel (a shorter switch) */
    u32 col;
    int index;               /* which engine lever, for looks */
    float rad;               /* how near (screen pixels) a finger must be */
} Ctl;

typedef struct {
    int built;
    Mesh fixed;              /* panel, frame, glareshield */
    Mesh canopy;             /* the canopy's frame and glass, which swing up about its back hinge */
    float hinge[3];          /* where the canopy is hinged, in plane space */
    CockpitGlass glass;      /* the windscreen and canopy glass, for the rain drops on it */
    Mesh inst[I_COUNT];      /* faces of the instruments */
    Ctl ctl[MAX_CTL];
    int nctl;
    Xform fr[FR_COUNT];      /* frames in plane space */
    float eye[3];
    float stick[3];          /* where the stick's foot is */
} Cockpit;

static Cockpit g_ck[NUM_PLANES];
static R3DTex *g_tex[I_COUNT];
/* the textures come in two sets: the usual ones, and (made the first time the view zooms in, the Vita
 * only: the PC's are sharp already) ones with twice the pixels each way, so the dials and letters
 * stay sharp up close. g_tex points at the set in use */
static R3DTex *g_tex1[I_COUNT], *g_tex2[I_COUNT];
static int g_tex_size[I_COUNT][2];
static int g_sharp;          /* the sharp set is in use */
static int g_repaint = 1;    /* every panel is painted again on the next frame (after a swap) */
static Mesh m_bat, m_bat_s, m_plate, m_btn, m_btn_lit, m_knob, m_plunger, m_lever_thr, m_lever_flap, m_lever_park, m_gear, m_pull, m_stick, m_flapsw, m_fire, m_fire_lit,
            m_firebtn, m_firebtn_lit, m_coll;
static int g_parts_built;

/* ---------------------------------------------------------------- small helpers */

static px16 C(int r, int g, int b) { return PX16(r, g, b); }

static void tick(R3DTex *t, float cx, float cy, float r0, float r1, float a, float w, px16 c)
{
    cv_line(t, cx + sinf(a) * r0, cy - cosf(a) * r0, cx + sinf(a) * r1, cy - cosf(a) * r1, w, c);
}

/* a panel's plate: its colour, and on the PC (where the textures have more pixels) a darker edge
 * and a screw in each corner */
static void plate(R3DTex *t, px16 col)
{
    cv_clear(t, col);
    if (cv_scale(t) < 2) return;
    int w = cv_w(t), h = cv_h(t);
    px16 edge = C(22, 23, 25), lit = C(70, 73, 77);
    cv_rect(t, 0, 0, w, 1, lit);
    cv_rect(t, 0, h - 1, w, 1, edge);
    cv_rect(t, 0, 0, 1, h, lit);
    cv_rect(t, w - 1, 0, 1, h, edge);
    float sx[2] = {3.5f, w - 4.5f}, sy[2] = {3.5f, h - 4.5f};
    for (int i = 0; i < 4; i++) {
        float x = sx[i & 1], y = sy[i >> 1];
        cv_circle(t, x, y, 1.7f, C(18, 18, 20));
        cv_circle(t, x, y, 1.3f, C(96, 98, 102));
        cv_line(t, x - 1.1f, y + 0.6f, x + 1.1f, y - 0.6f, 0.45f, C(30, 30, 32));
    }
}

static void dial(R3DTex *t)
{
    float c = cv_w(t) * 0.5f;
    cv_clear(t, C(44, 46, 48));
    cv_circle(t, c - 0.5f, c - 0.5f, c - 1, C(12, 12, 14));
    cv_ring(t, c - 0.5f, c - 0.5f, c - 1, 3, C(28, 28, 30));
    cv_ring(t, c - 0.5f, c - 0.5f, c - 3.5f, 1, C(80, 80, 86));
}

static void needle(R3DTex *t, float a, float len, float w, px16 col)
{
    float c = cv_w(t) * 0.5f - 0.5f;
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
    /* the texture may have more pixels than drawing squares (the PC): each real pixel is worked out
       at its own place in squares */
    int k = cv_scale(t);
    float ik = 1.0f / k;
    for (int y = y0 * k; y < y1 * k; y++)
        for (int x = x0 * k; x < x1 * k; x++) {
            float dx = (x + 0.5f) * ik - 0.5f - cx, dy = (y + 0.5f) * ik - 0.5f - cy;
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

static CockpitInfo g_info;
static float g_info_time;    /* seconds, for blinking lights */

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

/* ---------------------------------------------------------------- the side screens (MFCDs)
 * Each page is drawn with a "pen" that either paints the screen's small texture in the cockpit,
 * or draws it big and sharp over the picture when the screen is zoomed (tapped). Positions are
 * in the texture's 64 x 64 squares either way. */

typedef struct {
    R3DTex *t;               /* the texture, or NULL to draw on the screen */
    float ox, oy, s;         /* on the screen: where square (0, 0) goes and how big a square is
                                (on a texture: ox, oy move the page across it, for the F/A-18E's wide screen) */
    float ts;                /* text height in squares on the screen (the texture's font is 7) */
} Pen;

static px16 u2p(u32 c) { return PX16(c & 255, (c >> 8) & 255, (c >> 16) & 255); }

static void pn_rect(const Pen *p, float x, float y, float w, float h, u32 c)
{
    if (p->t) cv_rect(p->t, (int)(x + p->ox), (int)(y + p->oy), (int)w, (int)h, u2p(c));
    else gfx_rect(p->ox + x * p->s, p->oy + y * p->s, w * p->s, h * p->s, c);
}
static void pn_line(const Pen *p, float x0, float y0, float x1, float y1, float w, u32 c)
{
    if (p->t) cv_line(p->t, x0 + p->ox, y0 + p->oy, x1 + p->ox, y1 + p->oy, w, u2p(c));
    else gfx_line(p->ox + x0 * p->s, p->oy + y0 * p->s, p->ox + x1 * p->s, p->oy + y1 * p->s, fmaxf(1.5f, w * p->s * 0.45f), c);
}
static void pn_circle(const Pen *p, float x, float y, float r, u32 c)
{
    if (p->t) cv_circle(p->t, x + p->ox, y + p->oy, r, u2p(c));
    else gfx_circle(p->ox + x * p->s, p->oy + y * p->s, r * p->s, c);
}
static void pn_ring(const Pen *p, float x, float y, float r, float w, u32 c)
{
    if (p->t) cv_ring(p->t, x + p->ox, y + p->oy, r, w, u2p(c));
    else gfx_ring(p->ox + x * p->s, p->oy + y * p->s, r * p->s, fmaxf(1.5f, w * p->s * 0.45f), c);
}
static float pn_tw(const Pen *p, const char *s)
{
    return p->t ? (float)cv_text_w(1, s) : gfx_text_width(p->ts * p->s, s) / p->s;
}
static void pn_text(const Pen *p, float x, float y, u32 c, const char *s)
{
    if (p->t) cv_text(p->t, (int)(x + p->ox), (int)(y + p->oy), 1, u2p(c), s);
    else gfx_text(p->ox + x * p->s, p->oy + (y + (7 - p->ts) * 0.5f) * p->s, p->ts * p->s, c, s);
}
static void pn_text_c(const Pen *p, float cx, float y, u32 c, const char *s) { pn_text(p, p->t ? (float)(int)(cx - pn_tw(p, s) / 2 + 0.5f) : cx - pn_tw(p, s) / 2, y, c, s); }
static void pn_text_r(const Pen *p, float rx, float y, u32 c, const char *s) { pn_text(p, rx - pn_tw(p, s), y, c, s); }

#define MG RGB(70, 235, 100)
#define MDIM RGB(30, 80, 44)
#define MGREY RGB(90, 110, 96)
#define MAMB RGB(250, 175, 40)
#define MWHITE RGB(210, 230, 215)
#define MCYAN RGB(80, 220, 235)
#define MRED RGB(250, 80, 60)

static const char *PAGE_NAME[PG_COUNT] = {"TAD", "WPN", "ENG", "TGP", "CDU"};
static int g_page[2] = {PG_TAD, PG_ENG};
static int g_zoom = -1;
static const float TAD_KM[3] = {10, 20, 40};
static int g_tad_rng = 1;

/* the Apache's engine page: the two engines' torque bars (they share the load), rotor speed, the
 * APU and fuel; zoomed, the engines' gas generator speed too */
static void page_eng_ah(const Pen *p, const Aircraft *a, const CockpitInfo *in)
{
    char b[16];
    float tq = heli_torque(), nr = heli_nr();
    for (int e = 0; e < 2; e++) {
        float x = e ? 21 : 9;
        int run = a->eng_state[e] == SYS_RUN;
        float v = run ? clampf(tq, 0, 1.25f) : 0;
        pn_rect(p, x, 16, 7, 30, RGB(20, 32, 24));
        pn_rect(p, x - 1, 46 - 30 / 1.25f, 9, 1, MAMB);   /* the 100% line */
        u32 c = !run ? MGREY : tq > 1.0f ? MRED : tq > 0.9f ? MAMB : MG;
        if (v * 24 > 0.5f) pn_rect(p, x, 46 - v * 24, 7, v * 24, c);
    }
    snprintf(b, sizeof b, "%d", (int)(tq * 100 + 0.5f));
    pn_text_c(p, 19, 49, tq > 1.0f ? MRED : MG, b);
    pn_text_c(p, 19, 13 - (p->t ? 0 : 1), MGREY, "TQ");
    pn_text_c(p, 46, 15, MGREY, "NR");
    snprintf(b, sizeof b, "%d", (int)(nr * 100 + 0.5f));
    pn_text_c(p, 46, 24, nr < 0.95f || nr > 1.1f ? MRED : MG, b);
    float f = a->fuel * (in->metric ? 1.0f : 2.2046f) / 1000;
    pn_text_c(p, 46, 35, MGREY, "FUEL");
    snprintf(b, sizeof b, "%.2f", f);
    pn_text_c(p, 46, 44, a->fuel <= a->bingo ? MAMB : MWHITE, b);
    if (p->t) return;
    for (int e = 0; e < 2; e++) {
        snprintf(b, sizeof b, "NG%d %d", e + 1, (int)(a->eng_n[e] * 100 + 0.5f));
        pn_text_c(p, e ? 50 : 14, 55, a->eng_state[e] == SYS_RUN ? MG : a->eng_state[e] ? MAMB : MGREY, b);
    }
}

/* engines: two core speed bars (L and R), the APU, flaps and fuel */
static void page_eng(const Pen *p, const Aircraft *a, const CockpitInfo *in)
{
    char b[16];
    if (a->type == PLANE_AH64) { page_eng_ah(p, a, in); return; }
    for (int e = 0; e < 2; e++) {
        float x = e ? 48 : 8;
        float h = clampf(a->eng_n[e], 0, 1) * 30;
        pn_rect(p, x, 16, 8, 30, RGB(20, 32, 24));
        u32 c = a->eng_state[e] == SYS_RUN ? MG : a->eng_state[e] == SYS_STARTING ? MAMB : MGREY;
        if (h > 0.5f) pn_rect(p, x, 46 - h, 8, h, c);
        snprintf(b, sizeof b, "%d", (int)(a->eng_n[e] * 100 + 0.5f));
        pn_text_c(p, x + 4, 49, c, b);
    }
    u32 ac = a->apu_state == SYS_RUN ? MG : a->apu_state == SYS_STARTING ? MAMB : MGREY;
    float f = a->fuel * (in->metric ? 1.0f : 2.2046f) / 1000;
    if (p->t) {
        /* the small screen keeps to the fuel (and the APU while it runs): the rest is zoomed */
        pn_text_c(p, 32, 18, MGREY, "FUEL");
        snprintf(b, sizeof b, "%.1f", f);
        pn_text_c(p, 32, 27, a->fuel <= a->bingo ? MAMB : MWHITE, b);
        if (a->apu_state) pn_text_c(p, 32, 40, ac, "APU");
        return;
    }
    pn_text_c(p, 32, 15, ac, "APU");
    snprintf(b, sizeof b, "%d", (int)(a->apu_rpm * 100 + 0.5f));
    pn_text_c(p, 32, 23, ac, b);
    snprintf(b, sizeof b, "F%s", flap_name(a->flaps));
    pn_text_c(p, 32, 33, MWHITE, b);
    snprintf(b, sizeof b, "%.1f", f);
    pn_text_c(p, 32, 43, a->fuel <= a->bingo ? MAMB : MWHITE, b);
}

/* a simple map, heading up: the CDU's steerpoint (the job's airport, home, a field...) and the
 * locked target */

static void page_tad(const Pen *p, const Aircraft *a, const CockpitInfo *in, float dt)
{
    float c = 31.5f, r = 22, cy = c + 2;
    float range = TAD_KM[g_tad_rng] * 1000;
    pn_ring(p, c, cy, r, 1, MDIM);
    pn_ring(p, c, cy, r * 0.5f, 1, MDIM);
    /* north mark on the ring, turned by the heading */
    {
        float n = -a->heading;
        pn_line(p, c + sinf(n) * (r - 3), cy - cosf(n) * (r - 3), c + sinf(n) * (r + 2), cy - cosf(n) * (r + 2), 2, MG);
    }
    /* where to: the steerpoint picked on the CDU (on its own, the job's airport, else the nearest field) */
    double tx = 0, tz = 0;
    float rhdg = -1;
    char code[6] = "";
    (void)dt;
    int have = cdu_steer(a, &tx, &tz, &rhdg, code);
    /* without the navigator (EGI, right console) the map doesn't know where the jet is */
    int egi = panels_get(SW_EGI);
    if (!egi) pn_text_c(p, 32, 50, MAMB, "EGI OFF");
    if (have && egi) {
        double dx = tx - a->x, dz = tz - a->z, dist = sqrt(dx * dx + dz * dz);
        float brg = (float)atan2(dx, dz) - a->heading;
        float rr = (float)(dist / range) * r;
        if (rr > r) rr = r;
        float px = c + sinf(brg) * rr, py = cy - cosf(brg) * rr;
        if (rhdg >= 0) {
            float ra = (float)rhdg - a->heading;
            pn_line(p, px - sinf(ra) * 4, py + cosf(ra) * 4, px + sinf(ra) * 4, py - cosf(ra) * 4, 2, MCYAN);
        } else pn_circle(p, px, py, 2.5f, MCYAN);
        pn_text(p, 7, 50, MCYAN, code);
        char b[12];
        snprintf(b, sizeof b, "%d", (int)(dist / (in->metric ? 1000.0 : 1852.0) + 0.5));
        pn_text_r(p, 57, 50, MWHITE, b);
    }
    /* the locked target, as a small red diamond (sent over the datalink: JTRS on the armament panel) */
    int lk = weapons_lock();
    if (lk >= 0 && egi && panels_get(SW_JTRS)) {
        const Target *tl;
        int n = weapons_targets(&tl);
        if (lk < n) {
            double dx = tl[lk].x - a->x, dz = tl[lk].z - a->z;
            float brg = (float)atan2(dx, dz) - a->heading, rr = (float)(sqrt(dx * dx + dz * dz) / range) * r;
            if (rr > r) rr = r;
            float px = c + sinf(brg) * rr, py = cy - cosf(brg) * rr;
            pn_line(p, px - 2.5f, py, px, py - 2.5f, 1, MRED);
            pn_line(p, px, py - 2.5f, px + 2.5f, py, 1, MRED);
            pn_line(p, px + 2.5f, py, px, py + 2.5f, 1, MRED);
            pn_line(p, px, py + 2.5f, px - 2.5f, py, 1, MRED);
        }
    }
    /* the carrier, as a small cyan boat */
    if (carrier_active()) {
        double sx, sz;
        float sh;
        carrier_pos(&sx, &sz, &sh);
        double dx = sx - a->x, dz = sz - a->z;
        float brg = (float)atan2(dx, dz) - a->heading, rr = (float)(sqrt(dx * dx + dz * dz) / range) * r;
        if (rr > r) rr = r;
        float px = c + sinf(brg) * rr, py = cy - cosf(brg) * rr, ra = sh - a->heading;
        pn_line(p, px - sinf(ra) * 3.5f, py + cosf(ra) * 3.5f, px + sinf(ra) * 3.5f, py - cosf(ra) * 3.5f, 2, MCYAN);
        pn_circle(p, px + sinf(ra) * 3.5f, py - cosf(ra) * 3.5f, 1.2f, MCYAN);
    }
    /* our plane in the middle, pointing up */
    pn_line(p, c, cy - 4, c, cy + 4, 2, MWHITE);
    pn_line(p, c - 4, cy - 1, c + 4, cy - 1, 1, MWHITE);
    if (!p->t) {   /* the heading, zoomed (the small screen leaves it to the HUD) */
        char h[8];
        snprintf(h, sizeof h, "%03d", ((int)(wrap2pi(a->heading) * 57.2958f + 0.5f)) % 360);
        pn_text(p, 7, 15, MG, h);
    }
}

/* weapons: what is left of each, which is picked, and master arm */
static const char *WPN_SHORT[WPN_COUNT] = {"MK82", "GBU12", "RKT", "AGM65", "AIM9"};
static void page_wpn(const Pen *p, const Aircraft *a, const CockpitInfo *in)
{
    (void)a;
    char b[20];
    snprintf(b, sizeof b, "GUN %d", weapons_gun_rounds());
    pn_text(p, 8, 14, weapons_gun_rounds() > 0 ? MWHITE : MGREY, b);
    int sel = weapons_selected();
    /* the small screen lists only what is carried (and the picked one), 8 squares apart */
    int row = 0, rows = p->t ? 3 : WPN_COUNT;
    for (int k = 0; k < WPN_COUNT && row < rows; k++) {
        int n = weapons_count(k);
        if (p->t && n <= 0 && k != sel) continue;
        float y = p->t ? 23 + row * 8 : 21 + k * 6;
        row++;
        if (k == sel) pn_rect(p, 6, y - 1, 52, 7, RGB(20, 60, 30));
        pn_text(p, 8, y, n > 0 ? (k == sel ? MG : MWHITE) : MGREY, WPN_SHORT[k]);
        snprintf(b, sizeof b, "%d", n);
        pn_text_r(p, 56, y, n > 0 ? (k == sel ? MG : MWHITE) : MGREY, b);
    }
    pn_text(p, 8, 51, in->armed ? MRED : MG, in->armed ? "ARM" : "SAFE");
    snprintf(b, sizeof b, "F%d", weapons_flares());
    pn_text_r(p, 56, 51, MAMB, b);
}

/* targeting pod: a black-and-white heat picture (hot is white) with the cross in the middle */
/* the picture's box in squares: on the panel under the page name, zoomed taller */
static float TX0 = 8, TY0 = 14, TW = 48, TH = 35;
static void tgp_box(int zoomed)
{
    TX0 = 8; TW = 48;
    if (zoomed) { TY0 = 3; TH = 46; } else { TY0 = 14; TH = 35; }
}
static float g_tgp_blink;

/* a line cut to the picture's box (Liang-Barsky) */
static void tgp_line(const Pen *p, float x0, float y0, float x1, float y1, float w, u32 c)
{
    float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
    float pp[4] = {-dx, dx, -dy, dy}, q[4] = {x0 - TX0, TX0 + TW - x0, y0 - TY0, TY0 + TH - y0};
    for (int i = 0; i < 4; i++) {
        if (pp[i] == 0) { if (q[i] < 0) return; continue; }
        float r = q[i] / pp[i];
        if (pp[i] < 0) { if (r > t1) return; if (r > t0) t0 = r; }
        else { if (r < t0) return; if (r < t1) t1 = r; }
    }
    pn_line(p, x0 + dx * t0, y0 + dy * t0, x0 + dx * t1, y0 + dy * t1, w, c);
}
static void tgp_rect(const Pen *p, float x, float y, float w, float h, u32 c)
{
    float x1 = fminf(x + w, TX0 + TW), y1 = fminf(y + h, TY0 + TH);
    x = fmaxf(x, TX0); y = fmaxf(y, TY0);
    if (x1 > x && y1 > y) pn_rect(p, x, y, x1 - x, y1 - y, c);
}
static int tgp_xy(double x, double y, double z, float *px, float *py, float *dist)
{
    float u, v;
    if (!tgp_project(x, y, z, &u, &v, dist)) return 0;
    *px = TX0 + TW / 2 + u * TW / 2;
    *py = TY0 + TH / 2 + v * TW / 2;
    return 1;
}

static void page_tgp(const Pen *p, const Aircraft *a, const CockpitInfo *in, float dt)
{
    g_tgp_blink += dt > 0 ? dt : 0.016f;
    tgp_box(!p->t);
    Pen sm = *p;            /* zoomed, the words in the picture are smaller */
    if (!p->t) sm.ts = 4;
    pn_rect(p, TX0, TY0, TW, TH, RGB(34, 38, 36));
    if (!tgp_have()) { pn_text_c(p, 32, 28, MGREY, "NO POD"); return; }
    if (!panels_tgp_on(a)) {   /* the TGP switch on the armament panel, or no AC power */
        pn_text_c(p, 32, 24, MAMB, "POD OFF");
        pn_text_c(&sm, 32, 34, MGREY, panels_ac(a) ? "TGP SWITCH" : "NO POWER");
        return;
    }
    double c[3];
    tgp_point(c);
    float range = tgp_range(), tf = tanf(tgp_fov() * 0.5f);
    /* the ground: a grid round the point (the spacing keeps about six squares across) */
    {
        float hw = range * tf, s = 25;
        while (s < hw / 3) s *= 2;
        double gx = floor(c[0] / s) * s, gz = floor(c[2] / s) * s;
        for (int d = 0; d < 2; d++)
            for (int i = -5; i <= 5; i++) {
                float lx = 0, ly = 0;
                int have = 0;
                for (int k = 0; k <= 8; k++) {
                    double along = (k - 4) * s * 1.25;
                    double x = d ? gx + i * s : gx + along, z = d ? gz + along : gz + i * s;
                    float px, py, dist;
                    int ok = tgp_xy(x, c[1], z, &px, &py, &dist);
                    if (ok && have) tgp_line(p, lx, ly, px, py, 1, RGB(62, 68, 64));
                    lx = px; ly = py; have = ok;
                }
            }
    }
    /* vehicles and buildings: hot white blocks, cold grey wrecks */
    const Target *t;
    int n = weapons_targets(&t), trk = tgp_track();
    float sdep = range > 1 ? fminf(1, fmaxf(0, (float)(a->y - c[1]) / range)) : 0;
    for (int i = 0; i < n; i++) {
        if (t[i].hidden) continue;
        float px, py, dist, rad, hgt;
        if (!tgp_xy(t[i].x, t[i].y, t[i].z, &px, &py, &dist)) continue;
        weapons_target_size(t[i].kind, &rad, &hgt);
        float k = TW / 2 / tf / dist;
        /* looking down, the roof shows as well as the side */
        float w = fmaxf(rad * 1.6f * k, 1), h = fmaxf((hgt * (1 - sdep * 0.5f) + rad * 1.4f * sdep) * k, 1);
        if (px + w < TX0 || px - w > TX0 + TW || py < TY0 || py - h > TY0 + TH) continue;
        tgp_rect(p, px - w / 2, py - h, w, h, t[i].alive ? RGB(235, 240, 235) : RGB(90, 96, 92));
        if (i == trk) {   /* point track: corner brackets round it */
            float bx = fmaxf(w, 3) * 0.5f + 1.5f, by = fmaxf(h, 3) * 0.5f + 1.5f, my = py - h / 2;
            u32 bc = MG;
            tgp_line(p, px - bx, my - by, px - bx + 2, my - by, 1, bc); tgp_line(p, px - bx, my - by, px - bx, my - by + 2, 1, bc);
            tgp_line(p, px + bx, my - by, px + bx - 2, my - by, 1, bc); tgp_line(p, px + bx, my - by, px + bx, my - by + 2, 1, bc);
            tgp_line(p, px - bx, my + by, px - bx + 2, my + by, 1, bc); tgp_line(p, px - bx, my + by, px - bx, my + by - 2, 1, bc);
            tgp_line(p, px + bx, my + by, px + bx - 2, my + by, 1, bc); tgp_line(p, px + bx, my + by, px + bx, my + by - 2, 1, bc);
        }
    }
    /* the cross, with a gap in the middle */
    {
        float cx = TX0 + TW / 2, cy = TY0 + TH / 2;
        u32 cc = tgp_masked() ? MGREY : RGB(20, 20, 20);
        pn_line(p, TX0, cy, cx - 3, cy, 1, cc); pn_line(p, cx + 3, cy, TX0 + TW, cy, 1, cc);
        pn_line(p, cx, TY0, cx, cy - 3, 1, cc); pn_line(p, cx, cy + 3, cx, TY0 + TH, 1, cc);
    }
    static const char *FN[TGP_FOVS] = {"WIDE", "NAR", "ZOOM"}, *FS[TGP_FOVS] = {"W", "N", "Z"};
    pn_text(&sm, TX0 + 1, TY0 + 1, MG, p->t ? FS[tgp_fov_idx()] : FN[tgp_fov_idx()]);
    pn_text_r(&sm, TX0 + TW - 1, TY0 + 1, MG, trk >= 0 ? (p->t ? "PT" : "POINT") : (p->t ? "" : "AREA"));
    if (p->t && tgp_live_weapon() && fmodf(g_tgp_blink, 1.0f) < 0.7f) pn_text_c(&sm, 32, TY0 + 1, MG, "LIVE");
    /* where the pod points on the jet: a small box, nose up the middle, the dot moving right and
     * down as the pod turns; LIMIT when it sits on a stop */
    {
        float az, el;
        int lim = tgp_gimbal(&az, &el);
        float bx = TX0 + TW - 11, by = TY0 + TH - 9, bw = 10, bh = 8;
        pn_line(p, bx, by, bx + bw, by, 1, MGREY); pn_line(p, bx, by + bh, bx + bw, by + bh, 1, MGREY);
        pn_line(p, bx, by, bx, by + bh, 1, MGREY); pn_line(p, bx + bw, by, bx + bw, by + bh, 1, MGREY);
        float dx = bx + bw / 2 + clampf(az / PI_F, -1, 1) * bw / 2, dy = by + 1 + clampf(-el / 1.6f, 0, 1) * (bh - 1);
        pn_rect(p, dx - 0.75f, dy - 0.75f, 1.5f, 1.5f, lim ? MAMB : MG);
        if (lim && fmodf(g_tgp_blink, 0.8f) < 0.55f) pn_text_c(&sm, 32, TY0 + TH - 8, MAMB, "LIMIT");
    }
    /* the bottom row: range, the laser, and what is wrong */
    char b[16];
    if (in->metric) snprintf(b, sizeof b, "%.1fK", range / 1000);
    else snprintf(b, sizeof b, "%.1fN", range / 1852);
    pn_text(p, 7, 51, MWHITE, b);
    if (tgp_masked()) pn_text_c(p, 34, 51, MAMB, "MASK");
    else if (tgp_lasing()) { if (fmodf(g_tgp_blink, 0.5f) < 0.3f) pn_text_c(p, 37, 51, MRED, "L"); }
    pn_text_r(p, 57, 51, tgp_laser_armed() ? MG : MAMB, tgp_laser_armed() ? "ARM" : "SAFE");
}

/* the CDU on a side screen. Small: the steerpoint, its bearing and distance. Zoomed: the CDU's
 * own rows beside the screen's side buttons (they work as its line select keys), what was
 * typed at the bottom, and its pages on the bottom buttons */
static void page_cdu(const Pen *p, const Aircraft *a, const CockpitInfo *in)
{
    if (!cdu_on(a)) {
        pn_text_c(p, 32, 24, MAMB, "CDU OFF");
        pn_text_c(p, 32, 34, MGREY, panels_dc(a) ? "RIGHT CONSOLE" : "NO POWER");
        return;
    }
    if (p->t) {
        double x, z;
        float h;
        char code[6], b[16];
        pn_text_c(p, 32, 15, MG, cdu_steer_name(cdu_steer_kind()));
        if (!cdu_steer(a, &x, &z, &h, code)) { pn_text_c(p, 32, 27, MGREY, "----"); return; }
        pn_text_c(p, 32, 25, MCYAN, code);
        int brg = (int)lroundf(world_bearing(a->x, a->z, x, z) * 57.29578f) % 360;
        double d = sqrt((x - a->x) * (x - a->x) + (z - a->z) * (z - a->z)) / (in->metric ? 1000.0 : 1852.0);
        snprintf(b, sizeof b, "%03d", brg == 0 ? 360 : brg);
        pn_text_c(p, 32, 35, MWHITE, b);
        snprintf(b, sizeof b, d < 10 ? "%.1f%s" : "%.0f%s", d, in->metric ? "KM" : "NM");
        pn_text_c(p, 32, 44, MWHITE, b);
        return;
    }
    CduRow r[CDU_ROWS];
    cdu_lines(a, in->metric, r);
    Pen t = *p;
    t.ts = 3.2f;
    for (int i = 1; i <= 5; i++) {
        float y = 14 + (i - 1) * 9 - 3.5f;
        if (r[i].lit) pn_rect(p, 6, y + 1.6f, 52, 3.8f, RGB(20, 60, 30));
        pn_text(&t, 7, y, r[i].lit ? MG : MWHITE, r[i].l);
        pn_text_r(&t, 57, y, r[i].lit ? MG : MCYAN, r[i].r);
    }
    t.ts = 2.8f;
    pn_text(&t, 7, 50.5f, MG, r[7].l);
    pn_text_r(&t, 57, 50.5f, MAMB, r[6].l);
}

static void mfd_page(const Pen *p, int page, const Aircraft *a, const CockpitInfo *in, float dt)
{
    /* the screens need AC power and their computer (CICU on the armament panel) */
    if (!panels_mfd_on(a)) {
        pn_text_c(p, 32, 27, MAMB, panels_ac(a) ? "CICU OFF" : "NO POWER");
        return;
    }
    switch (page) {
    case PG_TGP: page_tgp(p, a, in, dt); break;
    case PG_TAD: page_tad(p, a, in, dt); break;
    case PG_WPN: page_wpn(p, a, in); break;
    case PG_CDU: page_cdu(p, a, in); break;
    default: page_eng(p, a, in); break;
    }
}

/* the screen in the cockpit: page name at the top, then the page */
static void draw_mfd(R3DTex *t, int side, const Aircraft *a, const CockpitInfo *in, float dt)
{
    mfd_bezel(t);
    Pen p = {t, 0, 0, 1, 7};
    pn_text_c(&p, 32, 6, MG, PAGE_NAME[g_page[side]]);
    mfd_page(&p, g_page[side], a, in, dt);
}

/* ---- zoomed: the screen big in the middle, with its 20 buttons round the edge */
#define ZS 6.75f                 /* screen pixels per square: 64 squares = 432 pixels */
#define ZX ((SCREEN_W - 64 * ZS) / 2)
#define ZY ((SCREEN_H - 64 * ZS) / 2)
#define ZK 0.6f                  /* the page inside is drawn this much smaller */

/* where button i is (in squares): 0-4 along the top, 5-9 down the right, 10-14 along the bottom,
 * 15-19 down the left */
static void osb_pos(int i, float *x, float *y)
{
    float p = 12 + (i % 5) * 9 + 2;
    switch (i / 5) {
    case 0: *x = p; *y = 2.5f; break;
    case 1: *x = 61.5f; *y = p; break;
    case 2: *x = p; *y = 61.5f; break;
    default: *x = 2.5f; *y = p; break;
    }
}

/* what button i says on this page ("" for nothing), and whether it is lit */
static const char *osb_label(int side, int i, int *lit)
{
    static char buf[8];
    int pg = g_page[side];
    *lit = 0;
    if (i < 5) {
        if (i < PG_COUNT) { *lit = pg == i; return PAGE_NAME[i]; }
        return "";
    }
    if (pg == PG_CDU) {
        /* the side buttons are the CDU's line select keys; the bottom ones its pages */
        static const char *K[4] = {"WP", "NAV", "SYS", "CLR"};
        if (i >= 10 && i < 14) { *lit = i < 13 && cdu_page() == i - 10; return K[i - 10]; }
        return i / 5 == 1 || i / 5 == 3 ? " " : "";
    }
    if (pg == PG_TAD && i >= 5 && i < 8) {
        *lit = g_tad_rng == i - 5;
        snprintf(buf, sizeof buf, "%dKM", (int)TAD_KM[i - 5]);
        return buf;
    }
    if (pg == PG_TGP) {
        static const char *FN[TGP_FOVS] = {"WIDE", "NAR", "ZOOM"};
        if (i >= 5 && i < 5 + TGP_FOVS) { *lit = tgp_fov_idx() == i - 5; return FN[i - 5]; }
        if (i == 15) { *lit = tgp_track() >= 0; return "TRACK"; }
        if (i == 16) { *lit = tgp_laser_armed(); return "LASER"; }
        if (i == 17) return "BORE";
    }
    if (pg == PG_WPN) {
        if (i >= 5 && i < 5 + WPN_COUNT) { *lit = weapons_selected() == i - 5; return WPN_SHORT[i - 5]; }
        if (i == 15) { *lit = g_info.armed; return g_info.armed ? "ARM" : "SAFE"; }
        if (i == 16) return "NEXT";
    }
    return "";
}

/* ---- the CDU zoomed: its screen at the top, the line select keys beside it, then the page
 * keys and the number pad (screen pixels) */
#define CDU_PX 232.0f
#define CDU_PW 496.0f
#define CDU_GX 292.0f            /* the glass */
#define CDU_GY 14.0f
#define CDU_GW 376.0f
#define CDU_RH 29.0f             /* a row's height */
typedef struct { float x, y, w, h; int key; const char *lab; } CduKey;
#define CK_COUNT 24
static CduKey CK[CK_COUNT];
static int g_cdu_flash = -1;
static float g_cdu_flash_t;

static void cdu_keys(void)
{
    if (CK[0].w > 0) return;
    int n = 0;
    for (int i = 0; i < 5; i++) {   /* the line select keys, beside rows 1-5 */
        float y = CDU_GY + (i + 1) * CDU_RH + CDU_RH / 2 - 11;
        CK[n++] = (CduKey){CDU_PX + 12, y, 40, 22, CDU_LSK_L + i, ""};
        CK[n++] = (CduKey){CDU_GX + CDU_GW + 8, y, 40, 22, CDU_LSK_R + i, ""};
    }
    static const char *PN[4] = {"WP", "NAV", "SYS", "CLR"};
    for (int i = 0; i < 4; i++)
        CK[n++] = (CduKey){CDU_GX + i * 96, 262, 88, 40, i < 3 ? CDU_KEY_WP + i : CDU_KEY_CLR, PN[i]};
    /* the digits in two rows, 1-5 and 6-0 (the bottom of the screen is left for messages) */
    static const char *DG[10] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    for (int k = 0; k < 10; k++) {
        int d = (k + 1) % 10;
        CK[n++] = (CduKey){CDU_GX + (k % 5) * 77, 318 + (k / 5) * 66, 68, 56, CDU_KEY_0 + d, DG[d]};
    }
}

static void draw_cdu_zoom(const Aircraft *a)
{
    cdu_keys();
    g_cdu_flash_t -= 1 / 60.0f;
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 110));
    gfx_rect(CDU_PX, 4, CDU_PW, SCREEN_H - 8, RGB(38, 40, 43));
    gfx_frame(CDU_PX, 4, CDU_PW, SCREEN_H - 8, 2, RGB(70, 72, 76));
    float gh = CDU_RH * CDU_ROWS + 8;
    gfx_rect(CDU_GX, CDU_GY, CDU_GW, gh, RGB(4, 8, 6));
    gfx_frame(CDU_GX - 1, CDU_GY - 1, CDU_GW + 2, gh + 2, 1, RGB(14, 16, 15));
    if (cdu_on(a)) {
        CduRow r[CDU_ROWS];
        cdu_lines(a, g_info.metric, r);
        for (int i = 0; i < CDU_ROWS; i++) {
            float y = CDU_GY + 4 + i * CDU_RH + 4;
            u32 lc = i == 0 ? MG : i == 6 ? MAMB : i == 7 ? MG : MWHITE, rc = i == 0 || i == 7 ? MGREY : MCYAN;
            if (r[i].lit) {
                gfx_rect(CDU_GX + 3, y - 3, CDU_GW - 6, CDU_RH - 2, RGB(20, 60, 30));
                lc = rc = MG;
            }
            gfx_text(CDU_GX + 10, y, 19, lc, r[i].l);
            gfx_text_r(CDU_GX + CDU_GW - 10, y, 19, rc, r[i].r);
        }
    } else {
        gfx_text_c(CDU_GX + CDU_GW / 2, CDU_GY + 90, 19, MAMB, "CDU OFF");
        gfx_text_c(CDU_GX + CDU_GW / 2, CDU_GY + 120, 15, MGREY,
                   panels_dc(a) ? "Switch it on: right console" : "No power");
    }
    for (int i = 0; i < CK_COUNT; i++) {
        const CduKey *k = &CK[i];
        int lit = i == g_cdu_flash && g_cdu_flash_t > 0;
        gfx_rect(k->x, k->y, k->w, k->h, lit ? RGB(150, 152, 158) : RGB(78, 80, 86));
        gfx_frame(k->x, k->y, k->w, k->h, 1, RGB(24, 25, 27));
        if (*k->lab) gfx_text_c(k->x + k->w / 2, k->y + k->h / 2 - 10, 20, RGB(235, 235, 238), k->lab);
    }
    gfx_text_c(CDU_PX / 2, SCREEN_H - 40, 13, RGB(200, 200, 205), "tap outside");
    gfx_text_c(CDU_PX / 2, SCREEN_H - 24, 13, RGB(200, 200, 205), "to close");
}

void cockpit_mfd_zoom(int side) { g_zoom = side < 0 || side > ZOOM_CDU ? -1 : side; }
int cockpit_mfd_zoomed(void) { return g_zoom; }
int cockpit_mfd_page(int side) { return g_page[side & 1]; }

int cockpit_mfd_touch(float tx, float ty, int *osb)
{
    *osb = -1;
    if (g_zoom < 0) return ACT_NONE;
    if (g_zoom == ZOOM_CDU) {
        cdu_keys();
        for (int i = 0; i < CK_COUNT; i++) {
            const CduKey *k = &CK[i];
            if (tx >= k->x - 4 && tx <= k->x + k->w + 4 && ty >= k->y - 4 && ty <= k->y + k->h + 4) {
                *osb = k->key;
                g_cdu_flash = i;
                g_cdu_flash_t = 0.15f;
                return ACT_CDU_KEY;
            }
        }
        if (tx < CDU_PX - 10 || tx > CDU_PX + CDU_PW + 10) g_zoom = -1;
        return ACT_NONE;
    }
    for (int i = 0; i < 20; i++) {
        float x, y;
        osb_pos(i, &x, &y);
        if (fabsf(ZX + x * ZS - tx) < 34 && fabsf(ZY + y * ZS - ty) < 34) { *osb = i; return ACT_MFD_OSB; }
    }
    /* the pod's picture: a tap there turns the pod to that spot (or locks the vehicle there) */
    float lx, ly, lw;
    if (cockpit_tgp_live(&lx, &ly, &lw)) {
        if (tx >= lx && tx <= lx + lw && ty >= ly && ty <= ly + lw) {
            tgp_tap((tx - lx - lw / 2) / (lw / 2), (ty - ly - lw / 2) / (lw / 2));
            return ACT_NONE;
        }
    } else if (g_page[g_zoom] == PG_TGP) {
        tgp_box(1);
        float s = ZS * ZK, ox = ZX + 32 * ZS * (1 - ZK), oy = ZY + 32 * ZS * (1 - ZK);
        float qx = (tx - ox) / s, qy = (ty - oy) / s;
        if (qx >= TX0 && qx <= TX0 + TW && qy >= TY0 && qy <= TY0 + TH) {
            tgp_tap((qx - TX0 - TW / 2) / (TW / 2), (qy - TY0 - TH / 2) / (TW / 2));
            return ACT_NONE;
        }
    }
    /* a tap off the screen closes it; on the screen (not a button) does nothing */
    if (tx < ZX - 10 || tx > ZX + 64 * ZS + 10 || ty < ZY - 10 || ty > ZY + 64 * ZS + 10) g_zoom = -1;
    return ACT_NONE;
}

int cockpit_mfd_osb(int i, int *delta)
{
    *delta = 0;
    if (g_zoom < 0 || g_zoom > 1 || i < 0 || i >= 20) return ACT_NONE;
    int side = g_zoom, pg = g_page[side];
    if (i < PG_COUNT) {
        static int told;
        if (i == PG_TGP && g_page[side] != PG_TGP && !told) {
            told = 1;
            toast(RGB(140, 240, 160), "Pod: tap the picture to look there or lock a vehicle. Right stick turns it");
        }
        g_page[side] = i;
        if (i == PG_TGP && G.ac.type == PLANE_AH64) tgp_bore();
        return ACT_NONE;
    }
    if (pg == PG_TAD && i >= 5 && i < 8) { g_tad_rng = i - 5; return ACT_NONE; }
    if (pg == PG_CDU) {
        /* left 15-19 are L1-L5, right 5-9 R1-R5, bottom WP NAV SYS CLR */
        if (i >= 15) *delta = CDU_LSK_L + i - 15;
        else if (i >= 5 && i < 10) *delta = CDU_LSK_R + i - 5;
        else if (i >= 10 && i < 13) *delta = CDU_KEY_WP + i - 10;
        else if (i == 13) *delta = CDU_KEY_CLR;
        else return ACT_NONE;
        return ACT_CDU_KEY;
    }
    if (pg == PG_TGP) {
        if (i >= 5 && i < 5 + TGP_FOVS) tgp_set_fov(i - 5);
        else if (i == 15) tgp_track_toggle();
        else if (i == 16) tgp_laser_toggle();
        else if (i == 17) tgp_bore();
        return ACT_NONE;
    }
    if (pg == PG_WPN) {
        if (i >= 5 && i < 5 + WPN_COUNT) { weapons_select(i - 5); return ACT_NONE; }
        if (i == 15) return ACT_MASTER_ARM;
        if (i == 16) return ACT_WPN_NEXT;
    }
    return ACT_NONE;
}

/* the 20 buttons round the zoomed screen and their words (on a dark patch over the live picture) */
static void draw_osbs(int side, int backing)
{
    float x0 = ZX, y0 = ZY;
    Pen lb = {NULL, x0, y0, ZS, 3.0f};
    for (int i = 0; i < 20; i++) {
        float x, y;
        osb_pos(i, &x, &y);
        int lit;
        const char *s = osb_label(side, i, &lit);
        int h = i / 5 == 0 || i / 5 == 2;
        float bw = h ? 5 : 3, bh = h ? 3 : 5;
        gfx_rect(x0 + (x - bw / 2) * ZS, y0 + (y - bh / 2) * ZS, bw * ZS, bh * ZS, *s ? RGB(110, 112, 118) : RGB(70, 72, 76));
        if (!*s) continue;
        u32 c = lit ? RGB(10, 20, 12) : MG;
        float tw = pn_tw(&lb, s);
        float lx = i / 5 == 1 ? 58 - tw : i / 5 == 3 ? 6 : x - tw / 2;
        float ly = i / 5 == 0 ? 6 : i / 5 == 2 ? 54 : y - 3.5f;
        if (backing && !lit) pn_rect(&lb, lx - 0.8f, ly + 0.8f, tw + 1.6f, 5.2f, RGBA(0, 0, 0, 150));
        if (lit) pn_rect(&lb, lx - 0.6f, ly + 1.2f, tw + 1.2f, 4.6f, MG);
        pn_text(&lb, lx, ly, c, s);
    }
}

/* the live picture fills the zoomed screen's glass: 54 squares across, in the middle of the screen */
#define LV_W (54 * ZS)
#define LV_X (ZX + 5 * ZS)
#define LV_Y (ZY + 5 * ZS)

int cockpit_tgp_live(float *x, float *y, float *w)
{
    if (g_zoom < 0 || g_zoom > 1 || g_page[g_zoom] != PG_TGP || !tgp_live_weapon() || !view_in_cockpit()) return 0;
    if (x) *x = LV_X;
    if (y) *y = LV_Y;
    if (w) *w = LV_W;
    return 1;
}

/* the marks over the live picture: the cross, the lens, the lock's corners and the bottom row */
static void draw_tgp_live(void)
{
    float x0 = LV_X, y0 = LV_Y, w = LV_W, cx = x0 + w / 2, cy = y0 + w / 2, h = w / 2;
    (void)y0;
    u32 mk = RGB(20, 24, 22), lt = RGB(235, 240, 236);
    int masked = tgp_masked();
    u32 cc = masked ? RGB(140, 140, 140) : mk;
    /* the cross, with a gap in the middle (black, with a light edge so it shows on dark ground too) */
    for (int k = 0; k < 2; k++) {
        float lw = k ? 1.6f : 3.6f;
        u32 c = k ? cc : RGBA(235, 240, 236, 120);
        gfx_line(x0 + 4, cy, cx - 14, cy, lw, c); gfx_line(cx + 14, cy, x0 + w - 4, cy, lw, c);
        gfx_line(cx, y0 + 4, cx, cy - 14, lw, c); gfx_line(cx, cy + 14, cx, y0 + w - 4, lw, c);
    }
    /* the vehicle it follows: corner brackets */
    int trk = tgp_track();
    const Target *t;
    int n = weapons_targets(&t);
    if (trk >= 0 && trk < n) {
        float u, v, dist, rad, hgt;
        if (tgp_project(t[trk].x, t[trk].y + 1, t[trk].z, &u, &v, &dist)) {
            weapons_target_size(t[trk].kind, &rad, &hgt);
            float bx = cx + u * h, by = cy + v * h;
            float s = fmaxf(10, fminf(80, rad * 1.6f / dist / tanf(tgp_fov() * 0.5f) * h)) + 6, k = s * 0.45f;
            if (fabsf(u) < 1.1f && fabsf(v) < 1.1f)
                for (int i = 0; i < 4; i++) {
                    float sx = i & 1 ? 1 : -1, sy = i & 2 ? 1 : -1, px = bx + sx * s, py = by + sy * s;
                    gfx_line(px, py, px - sx * k, py, 2.2f, lt); gfx_line(px, py, px, py - sy * k, 2.2f, lt);
                }
        }
    }
    /* where the pod points on its pylon: a small box at the bottom right, its dot left and right
     * as the pod turns and down as it looks down; amber and LIMIT on a gimbal stop */
    {
        float az, el;
        int lim = tgp_gimbal(&az, &el);
        float bw = 46, bh = 34, gx = x0 + w - bw - 10, gy = y0 + w - bh - 8;
        gfx_rect(gx, gy, bw, bh, RGBA(0, 0, 0, 120));
        gfx_frame(gx, gy, bw, bh, 1, RGB(170, 175, 172));
        float dx = gx + bw / 2 + clampf(az / PI_F, -1, 1) * (bw / 2 - 3), dy = gy + 3 + clampf(-el / 1.6f, 0, 1) * (bh - 6);
        u32 dc = lim ? RGB(255, 190, 70) : lt;
        gfx_rect(dx - 3, dy - 3, 6, 6, dc);
        if (lim && fmodf(g_tgp_blink, 0.8f) < 0.55f) {
            float lw2 = gfx_text_width(15, "LIMIT");
            gfx_rect(cx - lw2 / 2 - 6, cy + 40, lw2 + 12, 21, RGBA(0, 0, 0, 150));
            gfx_text_c(cx, cy + 43, 15, RGB(255, 190, 70), "LIMIT");
        }
    }
    /* top (under the page buttons): the weapon it is for and what it follows; bottom: range, the
     * laser, ARM or SAFE */
    int sel = weapons_selected();
    float ty = ZY + 12.8f * ZS, by = ZY + 47.5f * ZS;
    char b[40];
    if (G.ac.type == PLANE_AH64) snprintf(b, sizeof b, "TGP   %s", trk >= 0 ? "POINT" : "AREA");
    else snprintf(b, sizeof b, "%s   %s", sel == WPN_MAVERICK ? "MAV" : "GBU-12", trk >= 0 ? "POINT" : "AREA");
    float tw = gfx_text_width(15, b);
    gfx_rect(cx - tw / 2 - 6, ty - 3, tw + 12, 21, RGBA(0, 0, 0, 140));
    gfx_text_c(cx, ty, 15, lt, b);
    float r = tgp_range();
    char rb[16];
    if (g_info.metric) snprintf(rb, sizeof rb, "%.1f KM", r / 1000);
    else snprintf(rb, sizeof rb, "%.1f NM", r / 1852);
    const char *ls = tgp_laser_armed() ? "LASER ARM" : "LASER SAFE";
    int lon = tgp_lasing() && fmodf(g_tgp_blink, 0.5f) < 0.3f;
    snprintf(b, sizeof b, "%s   %s   %s", rb, masked ? "MASK" : lon ? "L" : " ", ls);
    tw = gfx_text_width(15, b);
    gfx_rect(cx - tw / 2 - 6, by - 3, tw + 12, 21, RGBA(0, 0, 0, 140));
    float bx = cx - tw / 2;
    gfx_text(bx, by, 15, lt, rb);
    bx += gfx_text_width(15, rb) + gfx_text_width(15, "   ");
    if (masked) gfx_text(bx, by, 15, RGB(255, 190, 70), "MASK");
    else if (lon) gfx_text(bx, by, 15, RGB(255, 80, 60), "L");
    gfx_text_r(cx + tw / 2, by, 15, tgp_laser_armed() ? lt : RGB(255, 190, 70), ls);
}

void cockpit_mfd_draw_zoom(const Aircraft *a)
{
    if (g_zoom < 0) return;
    if (g_zoom == ZOOM_CDU) { draw_cdu_zoom(a); return; }
    if (cockpit_tgp_live(NULL, NULL, NULL)) {
        /* the live picture is the 3D view under this: cover the rest of the screen, not the glass */
        int side = g_zoom;
        float x0 = ZX, y0 = ZY, w = 64 * ZS;
        g_tgp_blink += 1 / 60.0f;
        gfx_rect(0, 0, SCREEN_W, y0, RGB(8, 9, 10));
        gfx_rect(0, y0 + w, SCREEN_W, SCREEN_H - y0 - w, RGB(8, 9, 10));
        gfx_rect(0, y0, x0, w, RGB(8, 9, 10));
        gfx_rect(x0 + w, y0, SCREEN_W - x0 - w, w, RGB(8, 9, 10));
        u32 bz = RGB(30, 31, 33);
        gfx_rect(x0, y0, w, LV_Y - y0, bz);
        gfx_rect(x0, LV_Y + LV_W, w, y0 + w - LV_Y - LV_W, bz);
        gfx_rect(x0, LV_Y, LV_X - x0, LV_W, bz);
        gfx_rect(LV_X + LV_W, LV_Y, x0 + w - LV_X - LV_W, LV_W, bz);
        gfx_frame(x0, y0, w, w, 2, RGB(70, 72, 76));
        gfx_frame(LV_X - 1, LV_Y - 1, LV_W + 2, LV_W + 2, 1, RGB(12, 14, 12));
        draw_tgp_live();
        draw_osbs(side, 1);
        gfx_text_c(SCREEN_W / 2, y0 + w + 4 > SCREEN_H - 14 ? SCREEN_H - 14 : y0 + w + 4, 12, RGB(200, 200, 205), "tap outside to close");
        (void)a;
        return;
    }
    int side = g_zoom;
    float x0 = ZX, y0 = ZY, w = 64 * ZS;
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 110));
    gfx_rect(x0, y0, w, w, RGB(30, 31, 33));
    gfx_frame(x0, y0, w, w, 2, RGB(70, 72, 76));
    gfx_rect(x0 + 5 * ZS, y0 + 5 * ZS, 54 * ZS, 54 * ZS, RGB(4, 8, 6));
    /* the page itself, a bit smaller than the screen so the buttons' words fit round it */
    float k = ZK;
    if (g_page[side] == PG_CDU) k = 1;   /* the CDU's rows sit beside the side buttons */
    Pen pg = {NULL, x0 + 32 * ZS * (1 - k), y0 + 32 * ZS * (1 - k), ZS * k, 5.5f};
    mfd_page(&pg, g_page[side], a, &g_info, 0);
    draw_osbs(side, 0);
    gfx_text_c(SCREEN_W / 2, y0 + w + 4 > SCREEN_H - 14 ? SCREEN_H - 14 : y0 + w + 4, 12, RGB(200, 200, 205), "tap outside to close");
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
    plate(t, C(44, 46, 48));
    px16 w = C(225, 225, 225);
    cv_text_c(t, 22, 6, 1, w, "GEAR");   /* a little down: the display frame above hides the top rows */
    px16 lc = a->gear > 0.99f ? C(60, 240, 90) : a->gear < 0.01f ? C(30, 34, 30) : C(240, 60, 40);
    float lp[3][2] = {{22, 19}, {13, 28}, {31, 28}};
    for (int i = 0; i < 3; i++) {
        cv_circle(t, lp[i][0], lp[i][1], 4.5f, C(14, 14, 14));
        cv_circle(t, lp[i][0], lp[i][1], 3.2f, lc);
    }
    cv_text(t, 40, 41, 1, C(170, 170, 170), a->gear_down ? "DN" : "UP");
    /* the emergency gear handle, above that */
    cv_text_c(t, 50, 6, 1, panels_get(SW_GEAR_EMER) ? C(250, 80, 60) : C(200, 60, 50), "EMER");
    cv_rect(t, 64, 2, 1, 60, C(70, 74, 78));
    /* the name lights red when the brake is set (a word under the handle would hide behind it pulled out) */
    px16 pk = a->park_brake ? C(250, 80, 60) : w;
    cv_text_c(t, 106, 6, 1, pk, "PARK");
    cv_text_c(t, 106, 15, 1, pk, a->park_brake ? "SET" : "BRAKE");
}

/* right plate under the right display (128 x 64): the autopilot button */
static void draw_rplate(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    plate(t, C(44, 46, 48));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), dim = C(150, 150, 150);
    (void)in;
    cv_text_c(t, 64, 7, 1, w, "AUTOPILOT");
    cv_text_c(t, 64, 54, 1, a->ap_on ? g : dim, a->ap_on ? "ON" : "OFF");
}

/* the engine start panel on the left console, behind the throttles, seen from above with
 * forward up the texture (128 x 256): fuel pumps, then the APU and auto start, then the two
 * engine start buttons, left engine on the left */
static void draw_start(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    plate(t, C(40, 43, 46));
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
    plate(t, C(40, 43, 46));
    cv_text_c(t, 32, 2, 1, C(225, 225, 225), "CANOPY");
    cv_text_c(t, 32, 22, 1, a->canopy_open ? C(250, 175, 40) : C(110, 110, 114), a->canopy_open ? "OPEN" : "SHUT");
}

/* the lights panel on the right console, seen from above, forward up (64 x 128): navigation,
 * beacon, strobe, landing and taxi light switches, and the cockpit lights knob */
static void draw_lights(R3DTex *t, const Aircraft *a)
{
    plate(t, C(40, 43, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), dim = C(110, 110, 114), line = C(70, 74, 78);
    cv_text_c(t, 32, 2, 1, w, "LIGHTS");
    cv_rect(t, 0, 11, 64, 1, line);
    cv_rect(t, 32, 12, 1, 116, line);
    static const char *L[5] = {"NAV", "BCN", "STRB", "LAND", "TAXI"};
    static const int B[5] = {LT_NAV, LT_BEACON, LT_STROBE, LT_LANDING, LT_TAXI};
    for (int i = 0; i < 6; i++) {
        int cx = i & 1 ? 47 : 17, row = i / 2;
        int y = 14 + row * 37;
        if (i < 5) {
            int on = (a->lights & B[i]) != 0;
            cv_text_c(t, cx, y, 1, w, L[i]);
            cv_text_c(t, cx, y + 24, 1, on ? g : dim, on ? "ON" : "OFF");
        } else {
            static const char *K[4] = {"OFF", "DIM", "MED", "BRT"};
            int lt = a->cockpit_lt < 0 ? 0 : a->cockpit_lt > 3 ? 3 : a->cockpit_lt;
            cv_text_c(t, cx, y, 1, w, "CKPT");
            cv_text_c(t, cx, y + 24, 1, lt ? g : dim, K[lt]);
        }
    }
    t->rev++;
}

/* the fuel panel on the left console, behind the engine start panel (64 x 128): drop tank feed
 * and crossfeed switches, what is left inside and outside, and the bingo knob */
static void draw_fuelp(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    plate(t, C(40, 43, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114), line = C(70, 74, 78);
    float u = in->metric ? 1.0f : 2.2046f;
    char b[16];
    cv_text_c(t, 32, 2, 1, w, in->metric ? "FUEL KG" : "FUEL LB");
    cv_text_c(t, 17, 12, 1, w, "EXT");
    cv_text_c(t, 47, 12, 1, w, "XFD");
    int tanks = ac_tanks(a) > 0;
    cv_text_c(t, 17, 38, 1, a->ext_feed ? (tanks ? g : dim) : am, a->ext_feed ? "FEED" : "OFF");
    cv_text_c(t, 47, 38, 1, a->xfeed ? g : dim, a->xfeed ? "ON" : "OFF");
    cv_rect(t, 0, 48, 64, 1, line);
    const char *R[3] = {"INT", "EXT", "TOT"};
    float v[3] = {ac_fuel_int(a), ac_fuel_ext(a), a->fuel};
    for (int i = 0; i < 3; i++) {
        cv_text(t, 3, 51 + i * 9, 1, C(170, 170, 170), R[i]);
        snprintf(b, sizeof b, "%d", (int)(v[i] * u + 0.5f));
        cv_text(t, 61 - cv_text_w(1, b), 51 + i * 9, 1, i == 2 && a->fuel <= a->bingo ? am : w, b);
    }
    cv_rect(t, 0, 79, 64, 1, line);
    cv_text_c(t, 32, 82, 1, w, "BINGO");
    snprintf(b, sizeof b, "%d", (int)(a->bingo * u + 0.5f));
    cv_text_c(t, 32, 113, 1, a->fuel <= a->bingo ? am : g, b);
}

/* the caution panel (128 x 64): fifteen amber lights in three columns */
static const char *CAU_NAME[CAU_COUNT] = {"L ENG", "R ENG", "L PUMP", "R PUMP", "FUEL LO", "BINGO", "EXT OFF",
    "L HYD", "R HYD", "GEAR", "SPD BRK", "PARK", "CANOPY", "APU ON", "DAMAGE"};

static void draw_caution(R3DTex *t, unsigned lit)
{
    cv_clear(t, C(26, 27, 29));
    for (int i = 0; i < CAU_COUNT; i++) {
        int col = i % 3, row = i / 3;
        int x = 2 + col * 42, y = 2 + row * 12;
        int on = (lit >> i) & 1;
        cv_rect(t, x, y, 40, 11, on ? C(250, 175, 40) : C(46, 40, 30));
        cv_text_c(t, x + 20, y + 2, 1, on ? C(40, 22, 4) : C(96, 86, 70), CAU_NAME[i]);
    }
}

/* the master caution light (32 x 32): amber and flashing when something new needs a look */
static void draw_mcaution(R3DTex *t, int on, float time)
{
    int lit = on && fmodf(time, 0.8f) < 0.5f;
    cv_clear(t, C(26, 27, 29));
    cv_rect(t, 2, 2, 28, 28, lit ? C(250, 175, 40) : C(60, 48, 30));
    cv_text_c(t, 16, 7, 1, lit ? C(40, 22, 4) : C(120, 100, 70), "MSTR");
    cv_text_c(t, 16, 18, 1, lit ? C(40, 22, 4) : C(120, 100, 70), "CAUT");
}

unsigned cockpit_cautions(const Aircraft *a)
{
    unsigned c = 0;
    const PlaneSpec *s = &PLANES[a->type];
    for (int e = 0; e < 2; e++) {
        if (a->eng_state[e] != SYS_RUN) c |= 1u << (CAU_L_ENG + e);
        if (a->eng_state[e] == SYS_RUN && !ac_pump_ok(a, e)) c |= 1u << (CAU_L_PUMP + e);
    }
    if (ac_fuel_int(a) < 0.12f * s->fuel_max) c |= 1u << CAU_FUEL_LOW;
    if (a->bingo > 0 && a->fuel <= a->bingo) c |= 1u << CAU_BINGO;
    if (!a->ext_feed && ac_fuel_ext(a) > 1) c |= 1u << CAU_EXT_OFF;
    float d = weapons_damage();
    int hyd = a->type == PLANE_A10 ? emerg_hyd_out() : (d >= 50 ? 1 : 0) | (d >= 80 ? 2 : 0);
    if (hyd & 1) c |= 1u << CAU_L_HYD;
    if (hyd & 2) c |= 1u << CAU_R_HYD;
    if (d > 0.5f) c |= 1u << CAU_DAMAGE;
    if (s->retract && !a->on_ground && a->gear < 0.99f && a->agl < 150 && a->ias < 80 && a->vs < -1) c |= 1u << CAU_GEAR;
    if (a->spd_brake > 0.05f) c |= 1u << CAU_SPD_BRK;
    if (a->park_brake) c |= 1u << CAU_PARK;
    if (a->canopy_open) c |= 1u << CAU_CANOPY;
    if (a->apu_state != SYS_OFF) c |= 1u << CAU_APU;
    return c;
}

/* left console, seen from above (forward is up the texture): flaps, throttles, cutoffs */
static void draw_lcon(R3DTex *t, const Aircraft *a)
{
    plate(t, C(44, 46, 48));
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
    plate(t, C(44, 46, 48));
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

/* the CDU on the centre pedestal (256 x 128, squeezed onto a square face): its eight rows of
 * words at the top, the keys below */
static void draw_cdu(R3DTex *t, const CduRow *r, int on)
{
    plate(t, C(36, 38, 40));
    cv_rect(t, 4, 2, 248, 66, C(4, 8, 6));
    if (on && r)
        for (int i = 0; i < CDU_ROWS; i++) {
            int y = 3 + i * 8;
            px16 lc = i == 6 ? C(250, 175, 40) : r[i].lit || i == 0 || i == 7 ? C(70, 235, 100) : C(210, 230, 215);
            px16 rc = r[i].lit ? C(70, 235, 100) : C(80, 220, 235);
            cv_text(t, 8, y, 1, lc, r[i].l);
            cv_text(t, 248 - cv_text_w(1, r[i].r), y, 1, rc, r[i].r);
        }
    for (int k = 0; k < 5; k++) {   /* the line select keys at the glass's sides */
        cv_rect(t, 0, 11 + k * 8, 3, 5, C(80, 82, 86));
        cv_rect(t, 253, 11 + k * 8, 3, 5, C(80, 82, 86));
    }
    for (int k = 0; k < 4; k++) cv_rect(t, 24 + k * 54, 73, 44, 9, C(80, 82, 86));
    for (int rr = 0; rr < 2; rr++)
        for (int k = 0; k < 5; k++) cv_rect(t, 24 + k * 43, 88 + rr * 16, 36, 12, C(80, 82, 86));
}

/* ---------------------------------------------------------------- the F/A-18E's glass */

/* the big centre touch screen (128 x 64): two pages side by side, each like a side screen's.
 * A tap on a half shows its next page */
static int g_lad[2] = {PG_TAD, PG_ENG};
static const int LAD_ORDER[3] = {PG_TAD, PG_ENG, PG_WPN};
void cockpit_lad_next(int half)
{
    half &= 1;
    int k = 0;
    for (int i = 0; i < 3; i++) if (LAD_ORDER[i] == g_lad[half]) k = i;
    g_lad[half] = LAD_ORDER[(k + 1) % 3];
    if (g_lad[half] == g_lad[half ^ 1]) g_lad[half] = LAD_ORDER[(k + 2) % 3];
}

static void draw_lad(R3DTex *t, const Aircraft *a, const CockpitInfo *in, float dt)
{
    cv_clear(t, C(20, 21, 23));
    cv_rect(t, 2, 2, 124, 60, C(3, 7, 10));
    cv_rect(t, 63, 5, 2, 54, C(26, 38, 46));
    for (int h = 0; h < 2; h++) {
        Pen p = {t, h * 64.0f, 0, 1, 7};
        pn_text_c(&p, 32, 4, MCYAN, PAGE_NAME[g_lad[h]]);
        mfd_page(&p, g_lad[h], a, in, dt);
    }
}

/* the engine and fuel display under the centre screen (128 x 64): white digits on black, as an LCD.
 * Left: both engines' rpm, exhaust temperature, fuel flow and nozzle. Right: fuel and bingo */
static void draw_ifei(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    cv_clear(t, C(24, 25, 27));
    cv_rect(t, 2, 2, 124, 60, C(6, 8, 8));
    px16 w = C(225, 235, 230), lab = C(120, 160, 150), am = C(250, 175, 40);
    char b[16];
    int on = a->eng_state[0] != SYS_OFF || a->eng_state[1] != SYS_OFF || a->apu_state == SYS_RUN || panels_get(SW_BATT);
    if (!on) return;
    static const char *R[4] = {"RPM", "TEMP", "FF", "NOZ"};
    int ab = ac_ab_lit(a);
    for (int r = 0; r < 4; r++) {
        int y = 5 + r * 14;
        cv_text_c(t, 34, y, 1, lab, R[r]);
        for (int e = 0; e < 2; e++) {
            float n = clampf(a->eng_n[e], 0, 1.05f);
            int v = r == 0 ? (int)(n * 100 + 0.5f)
                  : r == 1 ? (a->eng_state[e] == SYS_OFF ? 20 : (int)(300 + n * 450 + (ab ? 120 : 0)))
                  : r == 2 ? (a->eng_state[e] == SYS_RUN ? (int)(ac_burn_rate(a) * 1800.0f * (in->metric ? 1.0f : 2.2046f) / 10) * 10 : 0)
                  : (ab ? 80 : (int)((1 - n) * 40));
            snprintf(b, sizeof b, "%d", v);
            int x = e ? 62 - cv_text_w(1, b) : 6;
            cv_text(t, x, y, 1, r == 3 && ab ? am : w, b);
        }
    }
    cv_rect(t, 66, 4, 1, 56, C(40, 46, 46));
    float u = in->metric ? 1.0f : 2.2046f;
    cv_text_c(t, 96, 5, 1, lab, in->metric ? "FUEL KG" : "FUEL LB");
    snprintf(b, sizeof b, "%d", (int)(a->fuel * u / 10 + 0.5f) * 10);
    cv_text_c(t, 96, 15, 1, a->fuel <= a->bingo ? am : w, b);
    snprintf(b, sizeof b, "%d", (int)(ac_fuel_int(a) * u / 10 + 0.5f) * 10);
    cv_text_c(t, 96, 25, 1, C(170, 190, 185), b);
    cv_text_c(t, 96, 37, 1, lab, "BINGO");
    snprintf(b, sizeof b, "%d", (int)(a->bingo * u + 0.5f));
    cv_text_c(t, 96, 47, 1, a->fuel <= a->bingo ? am : w, b);
}

/* the plate left of the left screen (64 x 128): master arm, then the flaps switch */
#define F18L_ARM_Y 44
#define F18L_FLAP_Y 100
static void draw_f18l(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114);
    cv_text_c(t, 32, 4, 1, w, "MASTER");
    cv_text_c(t, 32, 13, 1, w, "ARM");
    cv_text_c(t, 32, 26, 1, weapons_armed() ? am : dim, weapons_armed() ? "ARM" : "SAFE");
    cv_rect(t, 2, 62, 60, 1, C(70, 74, 78));
    static const char *F[3] = {"AUTO", "HALF", "FULL"};
    cv_text_c(t, 32, 66, 1, w, "FLAPS");
    cv_text_c(t, 32, 76, 1, a->flaps ? g : dim, F[a->flaps < 0 ? 0 : a->flaps > 2 ? 2 : a->flaps]);
}

/* the plate right of the right screen (64 x 128): the two fire lights, the hook handle, the launch bar */
#define F18R_FIRE_Y 22
#define F18R_HOOK_Y 66
#define F18R_BAR_Y 112
static void draw_f18r(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114), red = C(250, 70, 50);
    cv_text_c(t, 32, 3, 1, w, "FIRE");
    for (int e = 0; e < 2; e++) cv_text_c(t, e ? 46 : 18, 31, 1, weapons_engine_fire(e) ? red : dim, e ? "R" : "L");
    cv_rect(t, 2, 41, 60, 1, C(70, 74, 78));
    cv_text_c(t, 32, 44, 1, w, "HOOK");
    float hk = carrier_hook();
    cv_rect(t, 26, 52, 12, 4, hk > 0.98f ? g : hk < 0.02f ? C(30, 34, 30) : am);
    cv_rect(t, 2, 90, 60, 1, C(70, 74, 78));
    cv_text_c(t, 32, 93, 1, w, "LAUNCH");
    (void)a;
    cv_text_c(t, 32, 102, 1, carrier_cat() == CAT_HOLD ? g : carrier_cat() == CAT_STROKE ? am : dim,
              carrier_cat() == CAT_HOLD ? "ON CAT" : carrier_cat() == CAT_STROKE ? "SHOT" : "--");
}

/* ---- the AH-64D's panels */

/* the fire panel on the glareshield (128 x 32): ENG 1, APU, ENG 2 over their red buttons, and the
 * two extinguisher bottles' lights. The buttons' middles are at x 26, 64 and 102, y 20 */
#define AHF_Y 20
static const int AHF_X[3] = {26, 64, 102};
static void draw_ahfire(R3DTex *t, const Aircraft *a)
{
    plate(t, C(36, 38, 40));
    px16 w = C(225, 225, 225), red = C(250, 70, 50), dim = C(110, 110, 114);
    static const char *N[3] = {"ENG 1", "APU", "ENG 2"};
    int fire[3] = {weapons_engine_fire(0), 0, weapons_engine_fire(1)};
    for (int i = 0; i < 3; i++) cv_text_c(t, AHF_X[i], 2, 1, fire[i] ? red : w, N[i]);
    cv_text(t, 41, 26, 1, dim, "PRI");
    cv_text(t, 76, 26, 1, dim, "RES");
    (void)a;
}

/* the plate left of the left screen (64 x 128): master arm, laser, then the parking brake */
#define AHL_ARM_Y 30
#define AHL_LASR_Y 72
#define AHL_PARK_Y 112
static void draw_ahl(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114);
    cv_text_c(t, 32, 2, 1, w, "MASTER");
    cv_text_c(t, 32, 11, 1, weapons_armed() ? am : dim, weapons_armed() ? "ARM" : "SAFE");
    cv_rect(t, 2, 46, 60, 1, C(70, 74, 78));
    cv_text_c(t, 32, 50, 1, w, "LASER");
    cv_text_c(t, 32, 59, 1, tgp_laser_armed() ? g : dim, tgp_laser_armed() ? "ARM" : "SAFE");
    cv_rect(t, 2, 86, 60, 1, C(70, 74, 78));
    cv_text_c(t, 32, 90, 1, w, "PARK BRK");
    cv_text_c(t, 32, 99, 1, a->park_brake ? am : dim, a->park_brake ? "SET" : "OFF");
}

/* the plate right of the right screen (64 x 128): the pilot's door, then flares */
#define AHR_DOOR_Y 34
#define AHR_FLARE_Y 96
static void draw_ahr(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), am = C(250, 175, 40), dim = C(110, 110, 114);
    char b[16];
    cv_text_c(t, 32, 2, 1, w, "DOOR");
    cv_text_c(t, 32, 11, 1, a->canopy_open ? am : dim, a->canopy_open ? "OPEN" : "SHUT");
    cv_rect(t, 2, 62, 60, 1, C(70, 74, 78));
    cv_text_c(t, 32, 66, 1, w, "FLARE");
    snprintf(b, sizeof b, "%d", weapons_flares());
    cv_text_c(t, 32, 75, 1, weapons_flares() ? w : am, b);
}

/* the up-front display (EUFD, 128 x 64): green on black. Left: engine torque (both engines share
 * the load), rotor speed and the warnings; right: fuel, the radios */
static void draw_eufd(R3DTex *t, const Aircraft *a, const CockpitInfo *in)
{
    cv_clear(t, C(24, 25, 27));
    cv_rect(t, 2, 2, 124, 60, C(4, 8, 5));
    px16 g = C(80, 240, 110), dim = C(40, 110, 60), am = C(250, 175, 40), red = C(250, 70, 50);
    char b[24];
    if (!panels_dc(a) && a->apu_state != SYS_RUN && a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF) return;
    int tq = (int)(heli_torque() * 100 + 0.5f), nr = (int)(heli_nr() * 100 + 0.5f);
    unsigned wn = heli_warn();
    for (int e = 0; e < 2; e++) {
        int run = a->eng_state[e] == SYS_RUN;
        snprintf(b, sizeof b, "TQ%d %3d", e + 1, run ? tq : 0);
        cv_text(t, 5, 5 + e * 10, 1, run && tq > 100 ? red : run ? g : dim, b);
    }
    snprintf(b, sizeof b, "NR  %3d", nr);
    cv_text(t, 5, 26, 1, (wn & (HW_LOW_RPM | HW_HIGH_RPM)) ? red : g, b);
    snprintf(b, sizeof b, "COL %3d", (int)(heli_coll() * 100 + 0.5f));
    cv_text(t, 5, 36, 1, g, b);
    const char *wt = (wn & HW_LOW_RPM) ? "LOW RPM" : (wn & HW_TORQUE) ? "OVER TQ" : (wn & HW_VRS) ? "SETTLING"
                   : (wn & HW_RBS) ? "BLADE STL" : (wn & HW_HIGH_RPM) ? "HIGH RPM" : NULL;
    if (wt && (int)(g_info_time * 3) % 2 == 0) cv_text(t, 5, 49, 1, red, wt);
    else if (wn & HW_ALT_HOLD) cv_text(t, 5, 49, 1, g, "ALT HOLD");
    cv_rect(t, 66, 4, 1, 56, C(30, 60, 38));
    float u = in->metric ? 1.0f : 2.2046f;
    cv_text(t, 70, 5, 1, dim, in->metric ? "FUEL KG" : "FUEL LB");
    snprintf(b, sizeof b, "%d", (int)(a->fuel * u / 10 + 0.5f) * 10);
    cv_text(t, 70, 15, 1, a->fuel <= a->bingo ? am : g, b);
    cv_text(t, 70, 28, 1, dim, "UHF");
    cv_text(t, 70, 37, 1, g, "251.00");
    cv_text(t, 70, 50, 1, dim, "VHF");
    cv_text(t, 92, 50, 1, g, "124.8");
}

/* the small switch panels: each switch gets a short name above it and a lamp beside the
 * panel's title that shows whether it has power. pos are texture pixels (the switch's middle) */
typedef struct { int id; const char *lab; int x, y; } PanelSw;

static void panel_paint(R3DTex *t, const char *title, int powered, const PanelSw *sw, int n, int tw, int th)
{
    plate(t, C(40, 43, 46));
    px16 w = C(215, 215, 220), line = C(70, 74, 78);
    cv_rect(t, 0, 0, tw, 1, line);
    cv_rect(t, 0, th - 1, tw, 1, line);
    if (title) {
        cv_text(t, 3, 2, 1, C(150, 150, 156), title);
        cv_circle(t, tw - 6, 5.5f, 2.5f, powered ? C(70, 235, 100) : C(40, 46, 42));
    }
    for (int i = 0; i < n; i++) {
        const PanelSw *p = &sw[i];
        int v = p->id >= 0 ? panels_get(p->id) : 0;
        px16 c = p->id < 0 || panels_state_good(p->id) ? w : C(250, 175, 40);
        (void)v;
        cv_text_c(t, p->x, p->y - (p->id >= KN_UHF_VOL ? 20 : 15), 1, c, p->lab);
    }
}

/* the armament panel (AHCP) under the left screen (128 x 64): two rows of five switches */
static const PanelSw AHCP_SW[10] = {
    {-1, "ARM", 13, 22}, {SW_GUN, "GUN", 38, 22}, {-1, "LASR", 64, 22}, {SW_TGP, "TGP", 90, 22}, {SW_ALT_SCE, "ALT", 115, 22},
    {SW_HUD_NIGHT, "NGT", 12, 54}, {SW_HUD_STBY, "HUD", 35, 54}, {SW_CICU, "CICU", 61, 54}, {SW_JTRS, "JTRS", 88, 54}, {SW_IFFCC, "IFCC", 115, 54}};
static void draw_ahcp(R3DTex *t, const Aircraft *a)
{
    panel_paint(t, NULL, 0, AHCP_SW, 10, 128, 64);
    /* master arm and the laser arm light their names red */
    if (weapons_armed()) cv_text_c(t, 13, 7, 1, C(250, 80, 60), "ARM");
    if (tgp_laser_armed()) cv_text_c(t, 64, 7, 1, C(250, 80, 60), "LASR");
    (void)a;
}

/* left console, in front of the throttles (128 x 64): stability (SAS), attitude control,
 * anti-skid and the take-off trim button */
static const PanelSw FCTL_SW[6] = {
    {SW_YAW_SAS, "YAW", 24, 24}, {SW_PITCH_SAS, "PTCH", 64, 24}, {SW_EAC, "EAC", 104, 24},
    {SW_ANTISKID, "SKID", 24, 56}, {SW_MRFCS, "MREV", 64, 56}, {-1, "TRIM", 104, 56}};
static void draw_fctl(R3DTex *t, const Aircraft *a)
{
    panel_paint(t, NULL, 0, FCTL_SW, 6, 128, 64);   /* (MREV turns amber when it is on) */
    (void)a;
}

/* right console, in front of the lights (128 x 64): countermeasures and the flare button */
static const PanelSw CMSP_SW[4] = {{SW_CMS, "CMS", 24, 24}, {SW_MWS, "MWS", 64, 24}, {SW_JMR, "JMR", 104, 24}, {-1, "FLARE", 64, 56}};
static void draw_cmsp(R3DTex *t, const Aircraft *a)
{
    (void)a;
    panel_paint(t, NULL, 0, CMSP_SW, 4, 128, 64);
    char b[8];
    snprintf(b, sizeof b, "%d", weapons_flares());
    cv_text(t, 92, 50, 1, weapons_flares() ? C(70, 235, 100) : C(250, 80, 60), b);
}

/* right console, behind the lights (64 x 64): generators, battery, inverter, and lamps for
 * AC and DC power */
static const PanelSw ELEC_SW[5] = {{SW_GEN_L, "L", 12, 30}, {SW_GEN_APU, "APU", 32, 30}, {SW_GEN_R, "R", 52, 30},
                                   {SW_BATT, "BAT", 17, 58}, {SW_INV, "INV", 47, 58}};
static void draw_elec(R3DTex *t, const Aircraft *a)
{
    panel_paint(t, "ELEC", panels_dc(a), ELEC_SW, 5, 64, 64);
    cv_text(t, 30, 2, 1, panels_ac(a) ? C(70, 235, 100) : C(70, 70, 74), "AC");
}

/* behind that (64 x 64): oxygen, pitot heat and the defog knob */
static const PanelSw ENV_SW[3] = {{SW_OXY, "OXY", 17, 22}, {SW_PITOT, "PITO", 47, 22}, {KN_DEFOG, "DEFOG", 32, 52}};
static void draw_env(R3DTex *t, const Aircraft *a) { panel_paint(t, NULL, 0, ENV_SW, 3, 64, 64); (void)a; }

/* at the back (64 x 128): the radio's power and volume, then IFF, the keypad screen and the navigator */
static const PanelSw RADIO_SW[5] = {{SW_UHF, "UHF", 17, 38}, {KN_UHF_VOL, "VOL", 47, 38},
                                    {SW_IFF, "IFF", 12, 100}, {SW_CDU, "CDU", 32, 100}, {SW_EGI, "EGI", 52, 100}};
static void draw_radio(R3DTex *t, const Aircraft *a) { panel_paint(t, "RADIO", panels_dc(a) && panels_get(SW_UHF), RADIO_SW, 5, 64, 128); }

/* right at the back (128 x 64): the helmet sight and night vision */
static const PanelSw HMCS_SW[2] = {{SW_HMCS, "HMCS", 40, 34}, {SW_NVG, "NVG", 88, 34}};
static void draw_hmcsp(R3DTex *t, const Aircraft *a) { panel_paint(t, "HMCS", panels_dc(a) && panels_get(SW_HMCS), HMCS_SW, 2, 128, 64); }

/* the small standby gauges beside the HUD (32 x 32) */
static void draw_stby(R3DTex *t)
{
    plate(t, C(30, 31, 33));
    cv_circle(t, 15.5f, 15.5f, 13, C(12, 12, 14));
    cv_ring(t, 15.5f, 15.5f, 13, 1, C(90, 90, 96));
    cv_line(t, 15.5f, 15.5f, 15.5f, 5, 1, C(240, 240, 240));
}

/* ---- the B-1B Lancer's own panels ---- */

/* the wing sweep gauge under the centre gauges (128 x 64): a needle from 15 to 67.5 degrees, a
 * digital read-out and the weapon bay's state */
static void draw_b1swp(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40);
    char b[24];
    (void)a;
    cv_text_c(t, 36, 2, 1, w, "WING SWEEP");
    float cx = 36, cy = 42, r = 22;
    cv_circle(t, cx, cy, r + 3, C(14, 14, 16));
    for (int k = 0; k <= 4; k++) tick(t, cx, cy, r - 4, r, -0.9f + 1.8f * k / 4.0f, 1.5f, C(220, 220, 220));
    cv_text(t, cx - 16, cy - 16, 1, C(150, 150, 156), "15");
    cv_text(t, cx + 8, cy - 16, 1, C(150, 150, 156), "67");
    float deg = b1b_sweep_deg();
    float an = -0.9f + 1.8f * clampf((deg - 15.0f) / 52.5f, 0, 1);
    cv_line(t, cx, cy, cx + sinf(an) * (r - 3), cy - cosf(an) * (r - 3), 2, g);
    cv_circle(t, cx, cy, 2.5f, C(200, 200, 200));
    snprintf(b, sizeof b, "%d", (int)(deg + 0.5f));
    cv_text_c(t, cx, 52, 1, w, b);
    cv_rect(t, 72, 6, 1, 52, C(70, 74, 78));
    cv_text(t, 77, 6, 1, C(170, 170, 174), "SWEEP");
    snprintf(b, sizeof b, "%d DEG", (int)(deg + 0.5f));
    cv_text(t, 77, 17, 1, w, b);
    cv_text(t, 77, 31, 1, C(170, 170, 174), "BAY");
    cv_text(t, 77, 43, 1, b1b_bay_open() ? am : C(110, 110, 114), b1b_bay_open() ? "OPEN" : "SHUT");
    snprintf(b, sizeof b, "%d", b1b_bay_open() ? 1 : 0);
    cv_text(t, 77, 54, 1, C(120, 120, 126), "DOOR");
}

/* the weapon bay panel under the left gauges (128 x 64): the bay door switch on the left and the
 * master arm switch on the right, with what is loaded */
static void draw_b1bay(R3DTex *t, const Aircraft *a)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(110, 110, 114), red = C(250, 80, 60);
    char b[24];
    cv_text_c(t, 64, 2, 1, w, "WEAPON BAY");
    cv_text_c(t, 25, 12, 1, w, "BAY");
    cv_text_c(t, 103, 12, 1, w, "ARM");
    cv_text_c(t, 25, 55, 1, b1b_bay_open() ? am : dim, b1b_bay_open() ? "OPEN" : "SHUT");
    cv_text_c(t, 103, 55, 1, weapons_armed() ? red : dim, weapons_armed() ? "ARMED" : "SAFE");
    int n = 0;
    for (int i = 0; i < AC_STATIONS; i++) if (a->stores[i] > 0) n++;
    cv_text_c(t, 64, 26, 1, C(170, 170, 174), "STORES");
    snprintf(b, sizeof b, "%d", n);
    cv_text_c(t, 64, 36, 1, n ? g : dim, b);
    cv_text_c(t, 64, 46, 1, C(140, 140, 144), "TRIG FIRE");
}

/* the co-pilot's panel (128 x 64): the FLY, FIND and MARK buttons and who has the aircraft now */
static void draw_b1cp(R3DTex *t)
{
    plate(t, C(42, 44, 46));
    px16 w = C(225, 225, 225), g = C(70, 235, 100), am = C(250, 175, 40), dim = C(120, 120, 126);
    int fly = b1b_copilot_flying();
    static const char *L[3] = {"FLY", "FIND", "MARK"};
    static const int BX[3] = {22, 64, 106};
    cv_text_c(t, 64, 2, 1, w, "COPILOT");
    for (int k = 0; k < 3; k++) {
        cv_rect(t, BX[k] - 18, 13, 36, 17, C(26, 28, 30));
        cv_rect(t, BX[k] - 17, 14, 34, 1, C(70, 74, 78));
        cv_text_c(t, BX[k], 18, 1, k == 0 && fly ? g : w, L[k]);
    }
    cv_text_c(t, 64, 36, 1, fly ? g : am, fly ? "COPILOT FLYING" : "YOU FLYING");
    cv_text_c(t, 64, 48, 1, dim, fly ? "TIME x2 x4 ..." : "TIME: COPILOT ONLY");
    cv_text_c(t, 64, 57, 1, dim, "RIGHT SEAT");
}

/* the overhead switch panel above the pilot (128 x 64): rows of circuit breakers and switches,
 * four small gauges and lamps, painted once: the busy look of a real overhead panel */
static void draw_b1oh(R3DTex *t)
{
    plate(t, C(40, 43, 46));
    px16 w = C(200, 202, 206), dim = C(120, 122, 126), g = C(70, 235, 100), am = C(250, 175, 40);
    cv_text(t, 4, 2, 1, C(160, 160, 166), "OVERHEAD");
    cv_text(t, 40, 2, 1, C(160, 160, 166), "ELEC   HYD   FUEL   ICE");
    for (int row = 0; row < 3; row++)
        for (int k = 0; k < 7; k++) {
            int x = 8 + k * 12, y = 16 + row * 16;
            cv_rect(t, x - 4, y - 4, 8, 4, C(50, 52, 56));
            cv_rect(t, x - 1, y - 9, 2, 6, ((row * 3 + k) % 4) ? C(190, 190, 196) : am);
            if (row == 0) cv_text_c(t, x, y + 4, 1, dim, k & 1 ? "ON" : "OFF");
        }
    cv_rect(t, 87, 4, 1, 56, C(70, 74, 78));
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 2; j++) mini_dial(t, 99 + k * 20, 14 + j * 26, 8.5f, k ? 0.55f : 0.8f, j ? C(180, 180, 186) : g);
    cv_text(t, 90, 28, 1, dim, "GEN");
    cv_text(t, 110, 28, 1, dim, "HYD");
    cv_text(t, 90, 54, 1, dim, "FUEL");
    cv_text(t, 110, 54, 1, dim, "ANTI");
    cv_rect(t, 0, 0, 128, 1, C(70, 74, 78));
    (void)w;
}

static void draw_static(void)
{
    draw_ufc(g_tex[I_UFC]);
    draw_cdu(g_tex[I_CDU], NULL, 0);
    draw_stby(g_tex[I_STBY]);
    draw_b1oh(g_tex[I_B1OH]);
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
    mesh_init(&m_bat_s, NULL, 0);   /* the small panels' shorter switches, so they hide no name under them */
    mesh_box(&m_bat_s, 0, 0, -0.013f, 0.004f, 0.004f, 0.013f, metal);
    mesh_box(&m_bat_s, 0, 0, -0.028f, 0.0055f, 0.0055f, 0.0035f, RGB(230, 230, 235));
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
    mesh_box(&m_pull, 0, 0, -0.012f, 0.004f, 0.004f, 0.012f, metal);   /* short, so it hides no switch under it */
    mesh_box(&m_pull, 0, 0, -0.028f, 0.018f, 0.007f, 0.005f, RGB(200, 40, 30));
    mesh_init(&m_stick, NULL, 0);
    mesh_box(&m_stick, 0, 0.02f, 0, 0.04f, 0.02f, 0.04f, RGB(30, 30, 32));      /* boot */
    mesh_box(&m_stick, 0, 0.16f, 0, 0.011f, 0.14f, 0.011f, RGB(45, 45, 48));
    mesh_box(&m_stick, 0, 0.32f, 0.005f, 0.024f, 0.05f, 0.026f, RGB(28, 28, 30)); /* grip */
    mesh_box(&m_stick, 0, 0.372f, 0.012f, 0.02f, 0.006f, 0.02f, RGB(40, 40, 43));  /* top with its hat switches */
    mesh_box(&m_stick, 0, 0.36f, 0.03f, 0.008f, 0.006f, 0.006f, RGB(200, 40, 30));
    mesh_box(&m_stick, 0, 0.3f, 0.034f, 0.006f, 0.012f, 0.006f, RGB(60, 60, 64));  /* trigger */
    /* the fire T-handle: a stem and a red bar (it glows when that engine burns) */
    for (int lit = 0; lit < 2; lit++) {
        Mesh *m = lit ? &m_fire_lit : &m_fire;
        mesh_init(m, NULL, 0);
        mesh_box(m, 0, 0, -0.006f, 0.004f, 0.004f, 0.006f, metal);
        mesh_box(m, 0, 0, -0.016f, 0.026f, 0.0065f, 0.005f, lit ? RGB(255, 70, 40) : RGB(196, 198, 192));
        mesh_box(m, 0, 0, -0.0212f, 0.018f, 0.0015f, 0.0003f, RGB(25, 25, 25));   /* the black stripe */
    }
    glow_all(&m_fire_lit);
    /* the Apache's fire button: a red cap on a black base with a guard each side */
    for (int lit = 0; lit < 2; lit++) {
        Mesh *m = lit ? &m_firebtn_lit : &m_firebtn;
        mesh_init(m, NULL, 0);
        mesh_box(m, 0, 0, -0.003f, 0.017f, 0.011f, 0.003f, black);
        mesh_box(m, 0, 0, -0.01f, 0.013f, 0.008f, 0.005f, lit ? RGB(255, 60, 40) : RGB(170, 28, 22));
        if (!lit) {
            mesh_box(m, -0.016f, 0, -0.009f, 0.002f, 0.011f, 0.006f, RGB(60, 62, 64));
            mesh_box(m, 0.016f, 0, -0.009f, 0.002f, 0.011f, 0.006f, RGB(60, 62, 64));
        }
    }
    glow_all(&m_firebtn_lit);
    /* the collective: an arm going forward from its pivot beside the seat, a twist grip and the
     * switch box on its end (lever space: z forward along the arm) */
    mesh_init(&m_coll, NULL, 0);
    mesh_box(&m_coll, 0, 0, 0.2f, 0.014f, 0.014f, 0.2f, RGB(58, 60, 58));
    mesh_box(&m_coll, 0, 0, 0.44f, 0.019f, 0.019f, 0.045f, RGB(28, 28, 30));          /* twist grip */
    mesh_box(&m_coll, 0, 0.03f, 0.5f, 0.03f, 0.028f, 0.035f, RGB(40, 41, 44));        /* switch box */
    mesh_box(&m_coll, 0, 0.06f, 0.5f, 0.008f, 0.006f, 0.008f, RGB(200, 200, 205));   /* its switches */
    mesh_box(&m_coll, -0.015f, 0.06f, 0.485f, 0.006f, 0.005f, 0.006f, RGB(200, 40, 30));
    mesh_box(&m_coll, 0.016f, 0.055f, 0.515f, 0.007f, 0.005f, 0.007f, RGB(60, 60, 64));
    Mesh *all[] = {&m_firebtn, &m_coll, &m_bat, &m_bat_s, &m_plate, &m_btn, &m_knob, &m_plunger, &m_lever_thr, &m_lever_flap, &m_lever_park, &m_gear, &m_flapsw, &m_pull, &m_stick, &m_fire};
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) glow_all(all[i]);
    /* each texture's size as powers of two (64 x 64 unless named) */
    int (*sizes)[2] = g_tex_size;
    for (int i = 0; i < I_COUNT; i++) { sizes[i][0] = 6; sizes[i][1] = 6; }
    static const int BIG[][3] = {{I_GEARP, 7, 6}, {I_RPLATE, 7, 6}, {I_START, 7, 8}, {I_LCON, 6, 7}, {I_EGAUGE, 7, 6},
                                 {I_LIGHTS, 6, 7}, {I_FUELP, 6, 7}, {I_CAUTION, 7, 6}, {I_MCAUTION, 5, 5}, {I_UFC, 6, 5},
                                 {I_STBY, 5, 5}, {I_CANOPY, 6, 5}, {I_AHCP, 7, 6}, {I_FCTL, 7, 6}, {I_CMSP, 7, 6},
                                 {I_RADIO, 6, 7}, {I_HMCSP, 7, 6}, {I_CDU, 8, 7},
                                 {I_LAD, 7, 6}, {I_IFEI, 7, 6}, {I_F18L, 6, 7}, {I_F18R, 6, 7},
                                 {I_AHFIRE, 7, 5}, {I_AHL, 6, 7}, {I_AHR, 6, 7},
                                 {I_B1SWP, 7, 6}, {I_B1BAY, 7, 6}, {I_B1OH, 7, 6}, {I_B1CP, 7, 6}};
    for (unsigned i = 0; i < sizeof BIG / sizeof BIG[0]; i++) { sizes[BIG[i][0]][0] = BIG[i][1]; sizes[BIG[i][0]][1] = BIG[i][2]; }
    for (int i = 0; i < I_COUNT; i++) g_tex[i] = g_tex1[i] = tex_new_canvas(sizes[i][0], sizes[i][1]);
    draw_static();
    g_parts_built = 1;
}

int cockpit_sharp(void) { return g_sharp; }

/* swap to the sharp textures (zoomed in) or back. They are painted again at once, so nothing shows
 * a blank panel. On the PC (whose textures already have 4 times the pixels) it does nothing. */
void cockpit_set_sharp(int on)
{
    if (r3d_canvas_scale > 1) on = 0;
    on = on ? 1 : 0;
    if (on == g_sharp || !g_parts_built) return;
    if (on && !g_tex2[0]) {
        int keep = r3d_canvas_scale, ok = 1;
        r3d_canvas_scale = 2;
        for (int i = 0; i < I_COUNT; i++) {
            g_tex2[i] = tex_new_canvas(g_tex_size[i][0], g_tex_size[i][1]);
            if (!g_tex2[i]) ok = 0;
        }
        r3d_canvas_scale = keep;
        if (!ok) {   /* no memory for them: stay as we are */
            for (int i = 0; i < I_COUNT; i++) { tex_free(g_tex2[i]); g_tex2[i] = NULL; }
            return;
        }
    }
    g_sharp = on;
    for (int i = 0; i < I_COUNT; i++) g_tex[i] = on ? g_tex2[i] : g_tex1[i];
    draw_static();
    g_repaint = 1;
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

/* fbox and beam add to this mesh when it is set (the moving canopy), else to the fixed one */
static Mesh *g_into;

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
    Mesh *dst = g_into ? g_into : &ck->fixed;
    for (int f6 = 0; f6 < 6; f6++) mesh_quad(dst, c[F[f6][0]], c[F[f6][1]], c[F[f6][2]], c[F[f6][3]], mid, NULL, col);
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
    mesh_slab(g_into ? g_into : &ck->fixed, p, d, col);
}

static void fpt(const Cockpit *ck, int fr, float x, float y, float z, float *o);
/* ---------------------------------------------------------------- curved parts (the F/A-18E's)
 * Smooth shading makes these read as round: each corner's normal is the surface's at that point,
 * not the flat face's */

/* a surface through a grid of nu x nv points (P[i * nv + j], in plane space), facing away from inside */
static void surf(Cockpit *ck, int nu, int nv, float (*P)[3], const float *inside, u32 col)
{
    Mesh *m = g_into ? g_into : &ck->fixed;
    int base = m->nv;
    for (int i = 0; i < nu; i++)
        for (int j = 0; j < nv; j++) {
            const float *a = P[(i > 0 ? i - 1 : i) * nv + j], *b = P[(i < nu - 1 ? i + 1 : i) * nv + j];
            const float *c = P[i * nv + (j > 0 ? j - 1 : j)], *d = P[i * nv + (j < nv - 1 ? j + 1 : j)];
            float du[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, dv[3] = {d[0] - c[0], d[1] - c[1], d[2] - c[2]}, n[3];
            v3_cross(n, du, dv);
            const float *q = P[i * nv + j];
            float out[3] = {q[0] - inside[0], q[1] - inside[1], q[2] - inside[2]};
            if (v3_dot(n, out) < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
            v3_norm(n);
            mesh_vert(m, q[0], q[1], q[2], n, 0, 0, col);
        }
    for (int i = 0; i + 1 < nu; i++)
        for (int j = 0; j + 1 < nv; j++) {
            int k0 = base + i * nv + j, k1 = k0 + nv, k2 = k1 + 1, k3 = k0 + 1;
            const float *a = m->v[k0].p, *b = m->v[k1].p, *c = m->v[k2].p;
            float t1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, t2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]}, tn[3];
            v3_cross(tn, t1, t2);
            float vn[3] = {m->v[k0].n[0] + m->v[k2].n[0], m->v[k0].n[1] + m->v[k2].n[1], m->v[k0].n[2] + m->v[k2].n[2]};
            if (v3_dot(tn, vn) > 0) { mesh_tri(m, k0, k1, k2); mesh_tri(m, k0, k2, k3); }
            else { mesh_tri(m, k0, k2, k1); mesh_tri(m, k0, k3, k2); }
        }
}

/* a round tube of radius r through n points (a curved frame or rail) */
#define TUBE_SIDES 6
static void tube_path(Cockpit *ck, const float (*pts)[3], int n, float r, u32 col)
{
    static float P[40 * (TUBE_SIDES + 1)][3];
    if (n > 40) n = 40;
    for (int i = 0; i < n; i++) {
        const float *a = pts[i > 0 ? i - 1 : i], *b = pts[i < n - 1 ? i + 1 : i];
        float t[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, s0[3] = {0, 1, 0}, u[3], v[3];
        if (fabsf(t[1]) > fabsf(t[0]) + fabsf(t[2])) { s0[0] = 1; s0[1] = 0; }
        v3_cross(u, t, s0); v3_norm(u);
        v3_cross(v, t, u); v3_norm(v);
        for (int k = 0; k <= TUBE_SIDES; k++) {
            float an = k * 2 * PI_F / TUBE_SIDES, ca = cosf(an) * r, sa = sinf(an) * r;
            for (int q = 0; q < 3; q++) P[i * (TUBE_SIDES + 1) + k][q] = pts[i][q] + u[q] * ca + v[q] * sa;
        }
    }
    /* each ring faces away from its own middle: done one ring pair at a time */
    for (int i = 0; i + 1 < n; i++) {
        float mid[3] = {(pts[i][0] + pts[i + 1][0]) / 2, (pts[i][1] + pts[i + 1][1]) / 2, (pts[i][2] + pts[i + 1][2]) / 2};
        surf(ck, 2, TUBE_SIDES + 1, &P[i * (TUBE_SIDES + 1)], mid, col);
    }
}

/* n points on a round arch from a to b through top (a half ellipse, a little full at the shoulders) */
static void arch(const float *a, const float *b, const float *top, int n, float (*o)[3])
{
    for (int i = 0; i < n; i++) {
        float th = PI_F * i / (n - 1), c = cosf(th), sn = powf(fmaxf(0.0f, sinf(th)), 0.8f);
        for (int q = 0; q < 3; q++) {
            float m = (a[q] + b[q]) / 2;
            o[i][q] = m + (a[q] - b[q]) / 2 * c + (top[q] - m) * sn;
        }
    }
}

/* the Hornet's glareshield: a rounded hood over the panel, its lip curving back at the sides */
static void build_f18_hood(Cockpit *ck, float hw)
{
    enum { NU = 15, NV = 7 };
    float P[NU * NV][3];
    /* the hood's section, front (at the windscreen) to the lip and under it, as (z, y) in the panel's frame */
    static const float SEC[NV][2] = {{0.02f, 0.15f}, {0.015f, 0.172f}, {-0.03f, 0.184f}, {-0.075f, 0.18f},
                                     {-0.105f, 0.168f}, {-0.117f, 0.152f}, {-0.1f, 0.143f}};
    for (int i = 0; i < NU; i++) {
        float x = (hw + 0.01f) * (2.0f * i / (NU - 1) - 1), f = x / (hw + 0.01f), f2 = f * f;
        for (int j = 0; j < NV; j++) {
            float z = SEC[j][0], y = SEC[j][1];
            if (j >= 2) z += 0.07f * f2 * (j - 1) / (NV - 2);   /* the lip curves back toward the sides */
            y += 0.012f * (1 - f2) - 0.008f * f2;              /* and the top is highest in the middle */
            fpt(ck, FR_PANEL, x, y, z, P[i * NV + j]);
        }
    }
    float in[3];
    fpt(ck, FR_PANEL, 0, 0.12f, -0.02f, in);
    surf(ck, NU, NV, P, in, RGB(18, 19, 20));
}

/* the Hornet's side walls: curving out from the floor and back in to the sill (tumblehome), with a
 * round rail along the top */
static void build_f18_walls(Cockpit *ck, float cw, float ysill, float yfl, float zb, float zf)
{
    enum { NZ = 6, NY = 7 };
    float P[NZ * NY][3];
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < NZ; i++) {
            float z = zb + (zf - zb) * i / (NZ - 1);
            for (int j = 0; j < NY; j++) {
                float t = (float)j / (NY - 1), y = yfl + (ysill - yfl) * t;
                float bulge = sinf(t * PI_F * 0.85f);             /* widest a little below the sill */
                float x = side * (cw * 0.86f + cw * 0.15f * bulge);
                P[i * NY + j][0] = x; P[i * NY + j][1] = y; P[i * NY + j][2] = z;
            }
        }
        float out[3] = {side * 5.0f, (ysill + yfl) / 2, (zb + zf) / 2};
        surf(ck, NZ, NY, P, out, RGB(70, 76, 78));
        float rail[2][3] = {{side * cw * 0.97f, ysill, zb}, {side * cw * 0.97f, ysill, zf}};
        tube_path(ck, rail, 2, 0.035f, RGB(40, 42, 44));
    }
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

/* the small switch panels have smaller plates under their switches, so their names show */
static int g_small;

static void add_ctl(Cockpit *ck, int kind, int action, int fr, float x, float y, float z, int index)
{
    if (ck->nctl >= MAX_CTL) return;
    Ctl *c = &ck->ctl[ck->nctl++];
    memset(c, 0, sizeof *c);
    c->kind = kind; c->action = action; c->frame = fr;
    c->pos[0] = x; c->pos[1] = y; c->pos[2] = z;
    c->index = index;
    c->rad = kind == K_HOT ? 70 : 40;
    Xform l;
    xf_identity(&l);
    l.x = x; l.y = y; l.z = z;
    xf_mul(&c->base, &ck->fr[fr], &l);
    if (g_small) c->rad = 30;
    c->small = g_small;
    if ((kind == K_SWITCH || kind == K_FLAPSW) && g_small) fbox(ck, fr, x, y, z - 0.002f, 0.009f, 0.011f, 0.002f, RGB(30, 30, 34));
    else if (kind == K_SWITCH || kind == K_FLAPSW) fbox(ck, fr, x, y, z - 0.003f, 0.014f, 0.02f, 0.003f, RGB(30, 30, 34));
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

/* a small switch panel: its face, and a switch (or knob, or button) where each name is painted */
static void small_panel(Cockpit *ck, int fr, int inst, float cx, float cy, float w, float h, int tw, int th,
                        const PanelSw *sw, int n)
{
    face(ck, fr, inst, cx, cy, w, h);
    g_small = 1;
    for (int i = 0; i < n; i++) {
        const PanelSw *p = &sw[i];
        float x = cx - w / 2 + p->x / (float)tw * w, y = cy + h / 2 - p->y / (float)th * h;
        int kind = K_SWITCH, act = ACT_PANEL0 + p->id;
        if (p->id < 0) {
            if (!strcmp(p->lab, "ARM")) act = ACT_MASTER_ARM;
            else if (!strcmp(p->lab, "LASR")) act = ACT_LASER;
            else if (!strcmp(p->lab, "TRIM")) { act = ACT_TOTRIM; kind = K_BUTTON; }
            else { act = ACT_FLARE; kind = K_BUTTON; }
        } else if (p->id >= KN_UHF_VOL) kind = K_KNOB;
        add_ctl(ck, kind, act, fr, x, y, 0, i);
    }
    g_small = 0;
}

/* the F/A-18E's front panel, glass like the Super Hornet's: the upfront display under the HUD with
 * the autopilot buttons and master caution beside it, a screen each side (the same pages and buttons
 * as the A-10's), the big centre touch screen under them, the engine and fuel display and three small
 * standby gauges below it, gear and brake low on the left, cautions and canopy low on the right, and
 * a plate beside each screen: master arm and flaps on the left; fire lights, hook and launch bar on
 * the right */
static void build_f18_front(Cockpit *ck)
{
    u32 bez = RGB(26, 27, 29);
    /* the upfront display, on a block under the HUD */
    fbox(ck, FR_PANEL, 0, 0.106f, -0.012f, 0.094f, 0.047f, 0.012f, bez);
    face_at(ck, FR_PANEL, I_CDU, 0, 0.106f, -0.024f, 0.172f, 0.086f);
    add_ctl(ck, K_HOT, ACT_CDU, FR_PANEL, 0, 0.106f, -0.024f, 0);
    add_ctl(ck, K_BUTTON, ACT_AP, FR_PANEL, -0.115f, 0.128f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_AP_NAV, FR_PANEL, -0.115f, 0.093f, 0, 0);
    face(ck, FR_PANEL, I_MCAUTION, 0.115f, 0.115f, 0.036f, 0.036f);
    add_ctl(ck, K_HOT, ACT_MCAUTION, FR_PANEL, 0.115f, 0.115f, 0, 0);
    /* the two side screens */
    face(ck, FR_PANEL, I_MFDL, -0.2f, 0.07f, 0.13f, 0.13f);
    face(ck, FR_PANEL, I_MFDR, 0.2f, 0.07f, 0.13f, 0.13f);
    add_ctl(ck, K_HOT, ACT_MFD_L, FR_PANEL, -0.2f, 0.07f, 0, 0);
    add_ctl(ck, K_HOT, ACT_MFD_R, FR_PANEL, 0.2f, 0.07f, 0, 1);
    /* the big centre screen, in its own raised frame */
    fbox(ck, FR_PANEL, 0, -0.03f, -0.005f, 0.133f, 0.068f, 0.005f, bez);
    face_at(ck, FR_PANEL, I_LAD, 0, -0.03f, -0.01f, 0.256f, 0.128f);
    add_ctl(ck, K_HOT, ACT_LAD, FR_PANEL, -0.064f, -0.03f, -0.01f, 0);
    add_ctl(ck, K_HOT, ACT_LAD, FR_PANEL, 0.064f, -0.03f, -0.01f, 1);
    /* under it: the engine and fuel display, and the standby attitude, speed and height */
    face(ck, FR_PANEL, I_IFEI, -0.088f, -0.133f, 0.11f, 0.055f);
    face(ck, FR_PANEL, I_ATT, 0.058f, -0.133f, 0.048f, 0.048f);
    face(ck, FR_PANEL, I_ASI, 0.107f, -0.133f, 0.043f, 0.043f);
    face(ck, FR_PANEL, I_ALT, 0.152f, -0.133f, 0.043f, 0.043f);
    /* low left: gear lights and handle, parking brake; low right: cautions, then the canopy */
    face(ck, FR_PANEL, I_GEARP, -0.255f, -0.085f, 0.15f, 0.07f);
    add_ctl(ck, K_GEAR, ACT_GEAR, FR_PANEL, -0.3f, -0.097f, 0, 0);
    add_ctl(ck, K_PULL, ACT_PARK, FR_PANEL, -0.205f, -0.094f, 0, 0);
    face(ck, FR_PANEL, I_CAUTION, 0.255f, -0.085f, 0.15f, 0.07f);
    face(ck, FR_PANEL, I_CANOPY, 0.205f, -0.155f, 0.07f, 0.035f);   /* clear of the right console's front end */
    add_ctl(ck, K_SWITCH, ACT_CANOPY, FR_PANEL, 0.205f, -0.162f, 0, 0);
    /* the plates beside the screens (64 x 128 textures on 0.055 x 0.13) */
    {
        const float w = 0.055f, h = 0.13f, cy = 0.07f, lx = -0.3f, rx = 0.3f;
#define PY(ty) (cy + h / 2 - (ty) / 128.0f * h)
        face(ck, FR_PANEL, I_F18L, lx, cy, w, h);
        add_ctl(ck, K_SWITCH, ACT_MASTER_ARM, FR_PANEL, lx, PY(F18L_ARM_Y), 0, 0);
        add_ctl(ck, K_FLAPSW, ACT_FLAPS, FR_PANEL, lx, PY(F18L_FLAP_Y), 0, 0);
        face(ck, FR_PANEL, I_F18R, rx, cy, w, h);
        add_ctl(ck, K_BUTTON, ACT_PANEL0 + SW_FIRE_L, FR_PANEL, rx - 0.013f, PY(F18R_FIRE_Y), 0, 0);
        add_ctl(ck, K_BUTTON, ACT_PANEL0 + SW_FIRE_R, FR_PANEL, rx + 0.013f, PY(F18R_FIRE_Y), 0, 1);
        add_ctl(ck, K_GEAR, ACT_HOOK, FR_PANEL, rx, PY(F18R_HOOK_Y), 0, 0);
        add_ctl(ck, K_BUTTON, ACT_LAUNCH, FR_PANEL, rx, PY(F18R_BAR_Y), 0, 0);
#undef PY
    }
}

/* the AH-64D's pilot station (the back seat), after the real one: two big colour screens with their
 * buttons round the edge, the standby attitude, speed and height in a column between them, the
 * fire panel with its red-capped buttons hanging under the glareshield, master caution and the
 * caution lights at its corners, the keyboard unit (KU) low on the left and the up-front display
 * (EUFD) low on the right, and a plate beside each screen: master arm, laser and the parking brake
 * on the left; the door and flares on the right */
static void build_ah64_front(Cockpit *ck)
{
    u32 bez = RGB(26, 27, 29), key = RGB(54, 56, 58);
    const float mx = 0.13f, my = 0.005f, ms = 0.165f;
    /* the two screens, and their buttons: six along each side, six over and under */
    face(ck, FR_PANEL, I_MFDL, -mx, my, ms, ms);
    face(ck, FR_PANEL, I_MFDR, mx, my, ms, ms);
    add_ctl(ck, K_HOT, ACT_MFD_L, FR_PANEL, -mx, my, 0, 0);
    add_ctl(ck, K_HOT, ACT_MFD_R, FR_PANEL, mx, my, 0, 1);
    for (int side = -1; side <= 1; side += 2)
        for (int k = 0; k < 6; k++) {
            float t = -0.0625f + k * 0.025f, e = 0.101f, x = side * mx;
            fbox(ck, FR_PANEL, x + t, my + e, -0.009f, 0.0075f, 0.0045f, 0.004f, key);
            fbox(ck, FR_PANEL, x + t, my - e, -0.009f, 0.0075f, 0.0045f, 0.004f, key);
            fbox(ck, FR_PANEL, x - e, my + t, -0.009f, 0.0045f, 0.0075f, 0.004f, key);
            fbox(ck, FR_PANEL, x + e, my + t, -0.009f, 0.0045f, 0.0075f, 0.004f, key);
        }
    /* the standby instruments between the screens */
    face(ck, FR_PANEL, I_ATT, 0, 0.05f, 0.056f, 0.056f);
    face(ck, FR_PANEL, I_ASI, 0, -0.01f, 0.046f, 0.046f);
    face(ck, FR_PANEL, I_ALT, 0, -0.062f, 0.046f, 0.046f);
    /* the fire panel, on a block under the glareshield's lip */
    {
        const float fy = 0.132f, fz = -0.117f;
        fbox(ck, FR_PANEL, 0, fy, -0.105f, 0.108f, 0.027f, 0.011f, bez);
        face_at(ck, FR_PANEL, I_AHFIRE, 0, fy, fz, 0.2f, 0.05f);
        static const int FA[3] = {SW_FIRE_L, SW_FIRE_APU, SW_FIRE_R};
        for (int i = 0; i < 3; i++)
            add_ctl(ck, K_FIREBTN, ACT_PANEL0 + FA[i], FR_PANEL, -0.1f + AHF_X[i] / 128.0f * 0.2f,
                    fy + 0.025f - AHF_Y / 32.0f * 0.05f, fz - 0.001f, i);
    }
    /* master caution top left, the caution lights top right */
    face(ck, FR_PANEL, I_MCAUTION, -0.275f, 0.1f, 0.042f, 0.042f);
    add_ctl(ck, K_HOT, ACT_MCAUTION, FR_PANEL, -0.275f, 0.1f, 0, 0);
    face(ck, FR_PANEL, I_CAUTION, 0.28f, 0.1f, 0.11f, 0.055f);
    /* the plates beside the screens (64 x 128 textures on 0.06 x 0.12) */
    {
        const float w = 0.06f, h = 0.12f, cy = 0.0f, lx = -0.275f, rx = 0.275f;
#define PY(ty) (cy + h / 2 - (ty) / 128.0f * h)
        face(ck, FR_PANEL, I_AHL, lx, cy, w, h);
        add_ctl(ck, K_SWITCH, ACT_MASTER_ARM, FR_PANEL, lx, PY(AHL_ARM_Y), 0, 0);
        add_ctl(ck, K_SWITCH, ACT_LASER, FR_PANEL, lx, PY(AHL_LASR_Y), 0, 0);
        add_ctl(ck, K_PULL, ACT_PARK, FR_PANEL, lx, PY(AHL_PARK_Y), 0, 0);
        face(ck, FR_PANEL, I_AHR, rx, cy, w, h);
        add_ctl(ck, K_SWITCH, ACT_CANOPY, FR_PANEL, rx, PY(AHR_DOOR_Y), 0, 0);
        add_ctl(ck, K_BUTTON, ACT_FLARE, FR_PANEL, rx, PY(AHR_FLARE_Y), 0, 0);
#undef PY
    }
    /* low down: the keyboard unit on the left (tap it to type), the up-front display on the right */
    fbox(ck, FR_PANEL, -mx, -0.14f, -0.006f, 0.09f, 0.047f, 0.006f, bez);
    face_at(ck, FR_PANEL, I_CDU, -mx, -0.14f, -0.013f, 0.17f, 0.085f);
    add_ctl(ck, K_HOT, ACT_CDU, FR_PANEL, -mx, -0.14f, -0.013f, 0);
    fbox(ck, FR_PANEL, mx, -0.14f, -0.006f, 0.082f, 0.043f, 0.006f, bez);
    face_at(ck, FR_PANEL, I_IFEI, mx, -0.14f, -0.013f, 0.15f, 0.075f);
}

/* the Apache's canopy round the back seat: flat panes, as on the real one. The windscreen leans
 * back from the glareshield to a flat roof over the pilot's head, which then slopes down behind
 * it; the side windows lean in from the sills. It does not swing (the door is on the outside
 * model), so none of its glass moves */
static void build_ah64_canopy(Cockpit *ck, float cw, float hw, float ysill, float yfl)
{
    const float *E = ck->eye;
    u32 frame = RGB(40, 42, 44);
    float a[3], b[3];
    fpt(ck, FR_PANEL, -hw * 0.96f, 0.18f, -0.12f, a);
    fpt(ck, FR_PANEL, hw * 0.96f, 0.18f, -0.12f, b);
    float yr = E[1] + 0.3f, zr0 = E[2] + 0.36f, zr1 = E[2] - 0.08f, zb = E[2] - 0.62f, yb = E[1] + 0.04f;
    float c[3] = {-0.29f, yr - 0.02f, zr0}, d[3] = {0.29f, yr - 0.02f, zr0};          /* top of the windscreen */
    float rl[3] = {-0.29f, yr, zr1}, rr[3] = {0.29f, yr, zr1};                         /* back of the roof */
    float bl[3] = {-0.27f, yb, zb}, br[3] = {0.27f, yb, zb};                           /* foot of the slope */
    float sf[2][3] = {{-cw * 0.97f, ysill + 0.03f, a[2] - 0.02f}, {cw * 0.97f, ysill + 0.03f, b[2] - 0.02f}};
    float sb[2][3] = {{-cw * 0.97f, ysill + 0.03f, zb + 0.08f}, {cw * 0.97f, ysill + 0.03f, zb + 0.08f}};
    beam(ck, a, c, 0.03f, frame);
    beam(ck, b, d, 0.03f, frame);
    beam(ck, c, d, 0.028f, frame);
    beam(ck, c, rl, 0.022f, frame);
    beam(ck, d, rr, 0.022f, frame);
    beam(ck, rl, rr, 0.024f, frame);
    beam(ck, rl, bl, 0.022f, frame);
    beam(ck, rr, br, 0.022f, frame);
    for (int s = 0; s < 2; s++) {
        float *top = s ? rr : rl, *fr = s ? b : a;
        beam(ck, sf[s], sb[s], 0.025f, RGB(52, 54, 56));   /* the sill */
        beam(ck, sf[s], fr, 0.02f, frame);
        /* the door's (and the left window's) post, from the sill up to the back of the roof */
        float p0[3] = {sf[s][0], sf[s][1], zr1};
        beam(ck, p0, top, 0.02f, frame);
        beam(ck, sb[s], s ? br : bl, 0.02f, frame);
    }
    /* behind the slope: the bulkhead behind the seat */
    fbox(ck, FR_PLANE, 0, (yfl + yb) / 2, zb - 0.02f, cw + 0.03f, (yb - yfl) / 2, 0.03f, RGB(56, 60, 58));
    /* the glass: windscreen, the two sides, the roof, then the slope behind */
    CockpitGlass *g = &ck->glass;
    memcpy(g->p[0][0], a, 12); memcpy(g->p[0][1], b, 12); memcpy(g->p[0][2], d, 12); memcpy(g->p[0][3], c, 12);
    for (int s = 0; s < 2; s++) {
        float *fr = s ? b : a, *top = s ? rr : rl, *tf = s ? d : c;
        (void)fr;
        memcpy(g->p[1 + s][0], sf[s], 12); memcpy(g->p[1 + s][1], sb[s], 12);
        memcpy(g->p[1 + s][2], top, 12); memcpy(g->p[1 + s][3], tf, 12);
    }
    memcpy(g->p[3][0], c, 12); memcpy(g->p[3][1], d, 12); memcpy(g->p[3][2], rr, 12); memcpy(g->p[3][3], rl, 12);
    memcpy(g->p[4][0], rl, 12); memcpy(g->p[4][1], rr, 12); memcpy(g->p[4][2], br, 12); memcpy(g->p[4][3], bl, 12);
    g->n = 5;
    ck->hinge[0] = 0; ck->hinge[1] = yr; ck->hinge[2] = zb;
    /* the seat: armoured, with side wings, and its headrest */
    fbox(ck, FR_PLANE, E[0], E[1] - 0.5f, E[2] - 0.3f, 0.21f, 0.32f, 0.05f, RGB(58, 60, 54));
    fbox(ck, FR_PLANE, E[0], E[1] - 0.05f, E[2] - 0.32f, 0.11f, 0.1f, 0.05f, RGB(66, 68, 62));
    for (int s = -1; s <= 1; s += 2) {
        fbox(ck, FR_PLANE, E[0] + s * 0.21f, E[1] - 0.58f, E[2] - 0.2f, 0.015f, 0.12f, 0.1f, RGB(62, 64, 58));   /* low, so the consoles' back panels show over them */
        fbox(ck, FR_PLANE, E[0] + s * 0.2f, E[1] - 0.8f, E[2] + 0.02f, 0.03f, 0.05f, 0.24f, RGB(40, 42, 44));
    }
    fbox(ck, FR_PLANE, E[0], E[1] - 0.82f, E[2] + 0.02f, 0.19f, 0.03f, 0.24f, RGB(50, 52, 48));   /* its cushion */
}

/* the A-10's single seat cockpit: a front panel with the flight instruments, a canopy switch,
 * gear and brake on the left, auto start and autopilot on the right, throttles and flaps on
 * the left console, a centre stick and the HUD frame on the glareshield */
/* the B-1B Lancer's cockpit and cabin: side by side seats (pilot left, co-pilot right) with a
 * stick each, a centre pedestal with four throttles, the wing sweep and the flap lever, a main
 * panel with the two side screens and the gauges between them, the left and right consoles, an
 * overhead panel, and behind the seats a walk-in cabin with two more seats and equipment racks.
 * The player can walk around in here in flight (M_CABIN in view.c/game.c) */
/* a bar with rounded edges (in the x-y section, running along z): the B-1B's seats, consoles,
 * racks and roof fittings use this so they read as soft equipment, not sharp bricks */
static void rbox(Cockpit *ck, float cx, float cy, float cz, float hx, float hy, float hz, float r, u32 col)
{
    enum { K = 4, NP = 4 * K };
    if (r > fminf(hx, hy) * 0.95f) r = fminf(hx, hy) * 0.95f;
    if (r < 0.002f) r = 0.002f;
    float P[(NP + 1) * 4][3], in[3] = {cx, cy, cz};
    for (int i = 0; i <= NP; i++) {
        int c = (i % NP) / K, k = (i % NP) % K;
        float an = (c * 0.5f + (float)k / K * 0.5f) * PI_F;
        float sx = (c == 0 || c == 3) ? hx - r : -(hx - r);
        float sy = (c < 2) ? hy - r : -(hy - r);
        float x = sx + r * cosf(an), y = sy + r * sinf(an);
        P[i * 4 + 0][0] = cx + x * 0.03f; P[i * 4 + 0][1] = cy + y * 0.03f; P[i * 4 + 0][2] = cz - hz;
        P[i * 4 + 1][0] = cx + x;         P[i * 4 + 1][1] = cy + y;         P[i * 4 + 1][2] = cz - hz;
        P[i * 4 + 2][0] = cx + x;         P[i * 4 + 2][1] = cy + y;         P[i * 4 + 2][2] = cz + hz;
        P[i * 4 + 3][0] = cx + x * 0.03f; P[i * 4 + 3][1] = cy + y * 0.03f; P[i * 4 + 3][2] = cz + hz;
    }
    surf(ck, NP + 1, 4, P, in, col);
}

static void build_b1b_cockpit(Cockpit *ck)
{
    float E[3];
    ac_eye(PLANE_B1B, E);
    memcpy(ck->eye, E, sizeof E);
    u32 panel = RGB(44, 46, 48), frame = RGB(40, 42, 44), dark = RGB(18, 19, 20), wall = RGB(84, 90, 92);
    u32 console = RGB(52, 56, 58), bez = RGB(26, 27, 29), seatc = RGB(58, 60, 58);
    ck->fr[FR_PLANE] = (Xform){0, 0, 0, {1, 0, 0, 0, 1, 0, 0, 0, 1}};
    ck->fr[FR_PANEL] = frame_tilt(0, 0.62f, 16.62f, 0.16f);
    ck->fr[FR_PEDESTAL] = frame_tilt(0, 0.51f, 16.05f, 0.0f);              /* centre pedestal: levers stand up */
    ck->fr[FR_OVERHEAD] = frame_tilt(-0.82f, 0.50f, 16.10f, PI_F * 0.5f);   /* left console, up */
    ck->fr[FR_ROVER] = frame_tilt(0.82f, 0.50f, 16.10f, PI_F * 0.5f);       /* right console, up */
    ck->fr[FR_RPED] = frame_tilt(0, 1.45f, 15.90f, -PI_F * 0.5f);          /* overhead panel, facing down */

    /* ---- main panel: body, glareshield, raised frames round the two screens ---- */
    fbox(ck, FR_PANEL, 0, -0.02f, 0.015f, 0.80f, 0.175f, 0.015f, panel);
    fbox(ck, FR_PANEL, 0, 0.156f, -0.05f, 0.81f, 0.01f, 0.065f, dark);
    fbox(ck, FR_PANEL, 0, 0.147f, -0.112f, 0.81f, 0.004f, 0.004f, RGB(30, 31, 32));
    fbox(ck, FR_PANEL, 0, -0.40f, 0.10f, 0.80f, 0.22f, 0.10f, RGB(32, 34, 36));
    for (int side = -1; side <= 1; side += 2) {
        float x = side * 0.56f, cy = 0.03f, hx = 0.10f, dy = 0.10f;
        fbox(ck, FR_PANEL, x, cy + dy, -0.006f, hx, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x, cy - dy, -0.006f, hx, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x - hx, cy, -0.006f, 0.006f, dy + 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x + hx, cy, -0.006f, 0.006f, dy + 0.006f, 0.006f, RGB(34, 35, 37));
    }
    /* the two square side screens (the same pages as the other jets) */
    face(ck, FR_PANEL, I_MFDL, -0.56f, 0.03f, 0.19f, 0.19f);
    face(ck, FR_PANEL, I_MFDR, 0.56f, 0.03f, 0.19f, 0.19f);
    add_ctl(ck, K_HOT, ACT_MFD_L, FR_PANEL, -0.56f, 0.03f, 0, 0);
    add_ctl(ck, K_HOT, ACT_MFD_R, FR_PANEL, 0.56f, 0.03f, 0, 1);
    /* the flight gauges in the middle, in three rows */
    face(ck, FR_PANEL, I_ATT, -0.38f, 0.105f, 0.08f, 0.08f);
    face(ck, FR_PANEL, I_HDG, -0.285f, 0.105f, 0.08f, 0.08f);
    face(ck, FR_PANEL, I_EGAUGE, -0.13f, 0.105f, 0.13f, 0.08f);
    face(ck, FR_PANEL, I_ASI, 0.02f, 0.105f, 0.058f, 0.058f);
    face(ck, FR_PANEL, I_ALT, 0.09f, 0.105f, 0.058f, 0.058f);
    face(ck, FR_PANEL, I_VSI, 0.16f, 0.105f, 0.058f, 0.058f);
    face(ck, FR_PANEL, I_FUEL, 0.23f, 0.105f, 0.058f, 0.058f);
    face(ck, FR_PANEL, I_GEARP, -0.38f, 0.012f, 0.16f, 0.072f);
    add_ctl(ck, K_GEAR, ACT_GEAR, FR_PANEL, -0.4325f, -0.002f, 0, 0);
    add_ctl(ck, K_PULL, ACT_PARK, FR_PANEL, -0.3275f, -0.002f, 0, 0);
    face(ck, FR_PANEL, I_B1SWP, -0.13f, 0.012f, 0.22f, 0.105f);
    face(ck, FR_PANEL, I_RPLATE, 0.10f, 0.012f, 0.15f, 0.072f);
    add_ctl(ck, K_BUTTON, ACT_AP, FR_PANEL, 0.10f, 0.006f, 0, 0);
    face(ck, FR_PANEL, I_MCAUTION, 0.205f, 0.03f, 0.04f, 0.04f);
    add_ctl(ck, K_HOT, ACT_MCAUTION, FR_PANEL, 0.205f, 0.03f, 0, 0);
    face(ck, FR_PANEL, I_CAUTION, 0.345f, 0.025f, 0.12f, 0.058f);
    /* weapon bay panel: bay door switch and master arm; keyboard unit beside it */
    face(ck, FR_PANEL, I_B1BAY, -0.30f, -0.10f, 0.20f, 0.075f);
    add_ctl(ck, K_SWITCH, ACT_B1_BAY, FR_PANEL, -0.336f, -0.1122f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_MASTER_ARM, FR_PANEL, -0.239f, -0.1122f, 0, 1);
    /* the co-pilot's panel under the right screen: FLY, FIND, MARK */
    face(ck, FR_PANEL, I_B1CP, 0.56f, -0.10f, 0.20f, 0.075f);
    add_ctl(ck, K_BUTTON, ACT_B1_CPFLY, FR_PANEL, 0.524f, -0.1122f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_B1_CPFIND, FR_PANEL, 0.56f, -0.1122f, 0, 1);
    add_ctl(ck, K_BUTTON, ACT_B1_CPMARK, FR_PANEL, 0.596f, -0.1122f, 0, 2);
    fbox(ck, FR_PANEL, 0.0f, -0.105f, -0.005f, 0.09f, 0.06f, 0.005f, bez);
    face_at(ck, FR_PANEL, I_CDU, 0.0f, -0.105f, -0.012f, 0.11f, 0.10f);
    add_ctl(ck, K_HOT, ACT_CDU, FR_PANEL, 0.0f, -0.105f, -0.012f, 0);
    face(ck, FR_PANEL, I_UFC, 0.19f, -0.105f, 0.13f, 0.032f);

    /* ---- structure: curved side walls, arched roof, floor, arched back bulkhead, front shroud ---- */
    {
        const float zb = 11.42f, zf = 16.62f, yfl = -0.12f, ys = 1.32f, yc = 1.76f, hw = 0.94f;
        enum { NZ = 5, NY = 7, NA = 11 };
        fbox(ck, FR_PLANE, 0, yfl - 0.02f, (zb + zf) / 2, hw + 0.02f, 0.02f, (zf - zb) / 2 + 0.02f, RGB(38, 40, 42));
        /* side walls: belly out a little and curve in to the shoulders */
        for (int sd = -1; sd <= 1; sd += 2) {
            float P[NZ * NY][3];
            for (int i = 0; i < NZ; i++) {
                float z = zb + (zf - zb) * i / (NZ - 1);
                for (int j = 0; j < NY; j++) {
                    float t = (float)j / (NY - 1), y = yfl + (ys - yfl) * t;
                    P[i * NY + j][0] = sd * (hw + 0.035f * sinf(t * PI_F * 0.9f));
                    P[i * NY + j][1] = y; P[i * NY + j][2] = z;
                }
            }
            float out[3] = {sd * 5.0f, (yfl + ys) / 2, (zb + zf) / 2};
            surf(ck, NZ, NY, P, out, wall);
            /* round trim strip along the shoulder (in short steps so the part near the walk camera draws) */
            float trim[6][3];
            for (int i = 0; i < 6; i++) { trim[i][0] = sd * hw; trim[i][1] = ys; trim[i][2] = zb + (zf - zb) * i / 5; }
            tube_path(ck, trim, 6, 0.024f, RGB(48, 52, 54));
        }
        /* arched roof: smooth from shoulder to shoulder, highest in the middle */
        {
            enum { NZR = 5 };
            float row[NA][3], P[NA * NZR][3];
            for (int k = 0; k < NZR; k++) {
                float z = zb + (zf - zb) * k / (NZR - 1);
                float a[3] = {-hw, ys, z}, b[3] = {hw, ys, z}, top[3] = {0, yc, z};
                arch(a, b, top, NA, row);
                for (int i = 0; i < NA; i++) memcpy(P[i * NZR + k], row[i], 12);
            }
            float outside[3] = {0, 5.0f, (zb + zf) / 2};
            surf(ck, NA, NZR, P, outside, RGB(78, 84, 86));

        }
        /* back bulkhead: an arched wall behind the seats, closed all the way up to the roof */
        {
            float row[NA][3], P[NA * 2][3];
            float a[3] = {-hw, yfl, zb - 0.01f}, b[3] = {hw, yfl, zb - 0.01f}, top[3] = {0, yc, zb - 0.01f};
            arch(a, b, top, NA, row);
            for (int i = 0; i < NA; i++) {
                P[i * 2][0] = row[i][0] * 0.4f; P[i * 2][1] = yfl + (row[i][1] - yfl) * 0.4f; P[i * 2][2] = zb - 0.01f;
                memcpy(P[i * 2 + 1], row[i], 12);
            }
            float behind[3] = {0, (yfl + yc) / 2, zb - 5.0f};
            surf(ck, NA, 2, P, behind, RGB(74, 80, 82));
            /* a rounded doorway frame at the middle of the bulkhead */
            static const float DZ = 11.415f;
            float dl[2][3] = {{-0.42f, 0.0f, DZ}, {-0.42f, 1.42f, DZ}};
            float dr[2][3] = {{0.42f, 0.0f, DZ}, {0.42f, 1.42f, DZ}};
            float dt[2][3] = {{-0.42f, 1.42f, DZ}, {0.42f, 1.42f, DZ}};
            tube_path(ck, dl, 2, 0.028f, RGB(46, 50, 52));
            tube_path(ck, dr, 2, 0.028f, RGB(46, 50, 52));
            tube_path(ck, dt, 2, 0.028f, RGB(46, 50, 52));
        }
        /* the front shroud: fills the space between the windscreen and the cabin shell */
        {
            /* lower front wall behind the instrument panel */
            float low[4][3] = {{-hw - 0.04f, yfl, 16.74f}, {-hw - 0.04f, 0.86f, 16.74f}, {hw + 0.04f, yfl, 16.74f}, {hw + 0.04f, 0.86f, 16.74f}};
            float ahead[3] = {0, 0.3f, 30.0f};
            surf(ck, 2, 2, low, ahead, RGB(52, 56, 58));
            /* short side returns that join the wall front edges to that lower wall */
            for (int sd = -1; sd <= 1; sd += 2) {
                float xs = sd * (hw + 0.02f);
                float ret[4][3] = {{xs, yfl, 16.60f}, {xs, 0.86f, 16.60f}, {xs, yfl, 16.74f}, {xs, 0.86f, 16.74f}};
                float outr[3] = {sd * 5.0f, 0.3f, 16.7f};
                surf(ck, 2, 2, ret, outr, RGB(52, 56, 58));
            }
            /* side wedges between the windscreen side frames and the cabin wall edges */
            for (int sd = -1; sd <= 1; sd += 2) {
                enum { NS = 4 };
                float P[NS * 2][3];
                float e0[3] = {sd * 0.80f, 0.82f, 16.70f}, e1[3] = {sd * 0.48f, 1.50f, 17.20f};
                float w0[3] = {sd * (hw + 0.02f), 0.80f, 16.60f}, w1[3] = {sd * (hw + 0.02f), ys, 16.60f};
                for (int i = 0; i < NS; i++) {
                    float t = (float)i / (NS - 1);
                    for (int q = 0; q < 3; q++) {
                        P[i * 2][q] = e0[q] + (e1[q] - e0[q]) * t;
                        P[i * 2 + 1][q] = w0[q] + (w1[q] - w0[q]) * t;
                    }
                }
                float out2[3] = {sd * 5.0f, 1.05f, 15.0f};
                surf(ck, NS, 2, P, out2, RGB(64, 68, 70));
            }
            /* roof header: from the front edge of the roof down to the top of the windscreen */
            float roof[NA][3], P[NA * 2][3];
            float a[3] = {-hw, ys, 16.62f}, b[3] = {hw, ys, 16.62f}, top[3] = {0, yc, 16.62f};
            arch(a, b, top, NA, roof);
            for (int i = 0; i < NA; i++) {
                float x = roof[i][0], ax = fabsf(x);
                memcpy(P[i * 2], roof[i], 12);
                if (ax <= 0.48f) {
                    P[i * 2 + 1][0] = x; P[i * 2 + 1][1] = 1.50f; P[i * 2 + 1][2] = 17.20f;
                } else {
                    float u = (ax - 0.48f) / (hw - 0.48f), sg = x < 0 ? -1.0f : 1.0f;
                    P[i * 2 + 1][0] = sg * (0.48f + (hw - 0.48f) * u);
                    P[i * 2 + 1][1] = 1.50f + (ys - 1.50f) * u;
                    P[i * 2 + 1][2] = 17.20f + (16.62f - 17.20f) * u;
                }
            }
            float above[3] = {0, 5.0f, 15.0f};
            surf(ck, NA, 2, P, above, RGB(68, 72, 74));
        }
        /* engine nacelle-like side housings beside the panel (rounded, not slabs) */
        rbox(ck, -0.875f, 0.62f, 16.58f, 0.07f, 0.20f, 0.08f, 0.04f, RGB(44, 46, 48));
        rbox(ck, 0.875f, 0.62f, 16.58f, 0.07f, 0.20f, 0.08f, 0.04f, RGB(44, 46, 48));
    }
    rbox(ck, -0.82f, 0.37f, 16.10f, 0.15f, 0.13f, 0.44f, 0.03f, console);
    rbox(ck, 0.82f, 0.37f, 16.10f, 0.15f, 0.13f, 0.44f, 0.03f, console);
    rbox(ck, 0, 0.35f, 15.90f, 0.15f, 0.16f, 0.42f, 0.03f, console);
    rbox(ck, 0, 0.513f, 15.90f, 0.15f, 0.006f, 0.42f, 0.006f, RGB(38, 40, 42));
    /* the overhead panel hangs from the roof in a rounded fairing */
    rbox(ck, 0, 1.605f, 16.00f, 0.33f, 0.15f, 0.19f, 0.05f, RGB(40, 42, 44));

    /* ---- seats: pilot (left) and co-pilot (right), with sticks; two crew seats in the cabin ---- */
    for (int sd = -1; sd <= 1; sd += 2) {
        float x = sd * 0.42f;
        rbox(ck, x, 0.20f, 15.95f, 0.22f, 0.05f, 0.22f, 0.045f, seatc);
        rbox(ck, x, 0.60f, 15.62f, 0.21f, 0.36f, 0.055f, 0.05f, RGB(54, 56, 52));
        rbox(ck, x, 1.08f, 15.62f, 0.10f, 0.10f, 0.055f, 0.045f, RGB(60, 62, 56));
        /* a crew seat behind in the cabin */
        rbox(ck, x, 0.20f, 13.55f, 0.21f, 0.05f, 0.21f, 0.045f, seatc);
        rbox(ck, x, 0.58f, 13.24f, 0.20f, 0.34f, 0.05f, 0.05f, RGB(54, 56, 52));
        rbox(ck, x, 1.02f, 13.24f, 0.09f, 0.09f, 0.05f, 0.04f, RGB(60, 62, 56));
    }
    /* equipment racks down the right wall and a locker on the left, leaving the aisle clear */
    rbox(ck, 0.74f, 0.60f, 12.80f, 0.17f, 0.56f, 1.10f, 0.06f, RGB(52, 56, 58));
    rbox(ck, 0.74f, 1.22f, 12.80f, 0.17f, 0.05f, 1.10f, 0.04f, RGB(44, 48, 50));
    rbox(ck, -0.78f, 0.36f, 12.45f, 0.14f, 0.36f, 0.85f, 0.06f, RGB(54, 58, 60));
    /* rounded equipment boxes on the aisle side of the racks */
    rbox(ck, 0.555f, 0.92f, 12.42f, 0.018f, 0.11f, 0.24f, 0.014f, RGB(38, 42, 45));
    rbox(ck, 0.555f, 0.92f, 12.98f, 0.018f, 0.11f, 0.24f, 0.014f, RGB(38, 42, 45));
    rbox(ck, 0.555f, 0.60f, 12.70f, 0.018f, 0.10f, 0.40f, 0.014f, RGB(42, 46, 49));
    rbox(ck, -0.625f, 0.50f, 12.20f, 0.018f, 0.12f, 0.30f, 0.014f, RGB(42, 46, 49));
    /* the pilot's stick moves with the controls; the co-pilot's stands still */
    ck->stick[0] = -0.42f; ck->stick[1] = 0.22f; ck->stick[2] = 16.10f;
    {
        float a[3] = {0.42f, 0.22f, 16.10f}, b[3] = {0.42f, 0.35f, 16.10f};
        beam(ck, a, b, 0.022f, RGB(40, 40, 42));
        fbox(ck, FR_PLANE, 0.42f, 0.39f, 16.10f, 0.028f, 0.05f, 0.028f, RGB(30, 30, 32));
    }

    /* ---- windscreen frame and glass (for the rain): rounded rails that meet the cabin shell ---- */
    {
        float a[3] = {-0.80f, 0.82f, 16.70f}, b[3] = {0.80f, 0.82f, 16.70f};
        float c[3] = {-0.48f, 1.50f, 17.20f}, d[3] = {0.48f, 1.50f, 17.20f};
        float mid0[3] = {0, 0.82f, 16.70f}, mid1[3] = {0, 1.50f, 17.20f};
        float bot[2][3] = {{a[0], a[1], a[2]}, {b[0], b[1], b[2]}};
        float topp[2][3] = {{c[0], c[1], c[2]}, {d[0], d[1], d[2]}};
        float lft[2][3] = {{a[0], a[1], a[2]}, {c[0], c[1], c[2]}};
        float rgt[2][3] = {{b[0], b[1], b[2]}, {d[0], d[1], d[2]}};
        float ctr[2][3] = {{mid0[0], mid0[1], mid0[2]}, {mid1[0], mid1[1], mid1[2]}};
        tube_path(ck, bot, 2, 0.032f, frame);
        tube_path(ck, topp, 2, 0.030f, frame);
        tube_path(ck, lft, 2, 0.032f, frame);
        tube_path(ck, rgt, 2, 0.032f, frame);
        tube_path(ck, ctr, 2, 0.024f, frame);
        CockpitGlass *g = &ck->glass;
        memcpy(g->p[0][0], a, 12); memcpy(g->p[0][1], b, 12);
        memcpy(g->p[0][2], d, 12); memcpy(g->p[0][3], c, 12);
        g->n = 1;
    }

    /* ---- left console: engine start, fuel, flight controls ---- */
    face(ck, FR_OVERHEAD, I_START, 0, 0.16f, 0.14f, 0.28f);
    add_ctl(ck, K_SWITCH, ACT_PUMP_L, FR_OVERHEAD, -0.035f, 0.2568f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_PUMP_R, FR_OVERHEAD, 0.035f, 0.2568f, 0, 1);
    add_ctl(ck, K_SWITCH, ACT_APU, FR_OVERHEAD, -0.035f, 0.164f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_ENGINE, FR_OVERHEAD, 0.035f, 0.164f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_L, FR_OVERHEAD, -0.035f, 0.070f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_R, FR_OVERHEAD, 0.035f, 0.070f, 0, 1);
    face(ck, FR_OVERHEAD, I_FUELP, 0, -0.15f, 0.13f, 0.26f);
    add_ctl(ck, K_SWITCH, ACT_EXT_FEED, FR_OVERHEAD, -0.0305f, -0.0748f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_XFEED, FR_OVERHEAD, 0.0305f, -0.0748f, 0, 1);
    add_ctl(ck, K_KNOB, ACT_BINGO, FR_OVERHEAD, 0, -0.2187f, 0, 0);
    small_panel(ck, FR_OVERHEAD, I_FCTL, 0, -0.36f, 0.16f, 0.08f, 128, 64, FCTL_SW, 6);

    /* ---- right console: lights, electrics, countermeasures, oxygen, radio ---- */
    face(ck, FR_ROVER, I_LIGHTS, 0, 0.20f, 0.13f, 0.24f);
    {
        static const int A[6] = {ACT_LT_NAV, ACT_LT_BCN, ACT_LT_STROBE, ACT_LT_LAND, ACT_LT_TAXI, ACT_LT_CKPT};
        for (int i = 0; i < 6; i++) {
            float x = i & 1 ? 0.03f : -0.03f, y = 0.20f + (i / 2 == 0 ? 0.066f : i / 2 == 1 ? -0.004f : -0.073f);
            add_ctl(ck, i == 5 ? K_KNOB : K_SWITCH, A[i], FR_ROVER, x, y, 0, i);
        }
    }
    small_panel(ck, FR_ROVER, I_ELEC, 0, 0.00f, 0.11f, 0.11f, 64, 64, ELEC_SW, 5);
    small_panel(ck, FR_ROVER, I_CMSP, 0, -0.105f, 0.13f, 0.065f, 128, 64, CMSP_SW, 4);
    small_panel(ck, FR_ROVER, I_ENV, 0, -0.19f, 0.11f, 0.11f, 64, 64, ENV_SW, 3);
    small_panel(ck, FR_ROVER, I_RADIO, 0, -0.33f, 0.10f, 0.20f, 64, 128, RADIO_SW, 5);

    /* ---- centre pedestal: four throttles (two engine pairs), wing sweep lever, flap lever ---- */
    for (int e = 0; e < 4; e++) {
        static const float TX[4] = {-0.09f, -0.03f, 0.03f, 0.09f};
        add_ctl(ck, K_LEVER, ACT_THROTTLE, FR_PEDESTAL, TX[e], 0, -0.02f, e < 2 ? 0 : 1);
    }
    add_ctl(ck, K_LEVER, ACT_B1_SWEEP, FR_PEDESTAL, -0.075f, 0, -0.18f, 0);
    add_ctl(ck, K_LEVER, ACT_FLAPS, FR_PEDESTAL, -0.075f, 0, -0.34f, 100);

    /* ---- overhead: the busy switch panel on the ceiling above the pilot ---- */
    face(ck, FR_RPED, I_B1OH, 0, -0.10f, 0.42f, 0.21f);

    ck->built = 1;
}

static void build(Cockpit *ck, int type)
{
    if (!g_parts_built) build_parts();
    tex_init();
    memset(ck, 0, sizeof *ck);
    mesh_init(&ck->fixed, NULL, 0);
    ac_eye(type, ck->eye);
    const float *E = ck->eye;
    if (type == PLANE_B1B) { build_b1b_cockpit(ck); ck->built = 1; return; }
    int f18 = type == PLANE_F18, ah = type == PLANE_AH64;
    float cw = f18 ? 0.44f : ah ? 0.43f : 0.46f, hw = f18 ? 0.34f : ah ? 0.35f : 0.36f;
    float ccy = E[1] - 0.42f, ccz = E[2] + 0.26f;   /* left console top */
    ck->fr[FR_PLANE] = (Xform){0, 0, 0, {1, 0, 0, 0, 1, 0, 0, 0, 1}};
    ck->fr[FR_PANEL] = f18 ? frame_tilt(0, E[1] - 0.3f, E[2] + 0.5f, 0.14f)
                     : ah ? frame_tilt(0, E[1] - 0.32f, E[2] + 0.44f, 0.12f) : frame_tilt(0, E[1] - 0.32f, E[2] + 0.52f, 0.12f);
    ck->fr[FR_PEDESTAL] = frame_tilt(-0.33f, ccy, ccz, -0.12f);
    ck->fr[FR_OVERHEAD] = frame_tilt(-0.33f, ccy, ccz, -0.12f + PI_F * 0.5f);
    ck->fr[FR_RPED] = frame_tilt(0.33f, ccy, ccz, -0.12f);
    ck->fr[FR_ROVER] = frame_tilt(0.33f, ccy, ccz, -0.12f + PI_F * 0.5f);
    u32 panel = RGB(44, 46, 48), frame = RGB(40, 42, 44), dark = RGB(18, 19, 20), wall = RGB(70, 76, 78);

    /* panel, glareshield (deep and black, like the real one), and below the panel so no gap shows */
    fbox(ck, FR_PANEL, 0, -0.025f, 0.015f, hw, 0.175f, 0.015f, panel);
    if (f18) build_f18_hood(ck, hw);
    else {
        fbox(ck, FR_PANEL, 0, 0.16f, -0.05f, hw + 0.01f, 0.01f, 0.065f, dark);
        fbox(ck, FR_PANEL, 0, 0.151f, -0.112f, hw + 0.01f, 0.004f, 0.004f, RGB(30, 31, 32));   /* its front lip */
    }
    fbox(ck, FR_PANEL, 0, -0.42f, 0.1f, hw, 0.22f, 0.1f, RGB(32, 34, 36));
    /* raised frames round the two displays */
    for (int side = -1; side <= 1; side += 2) {
        float x = side * (f18 ? 0.2f : ah ? 0.13f : 0.225f), dy = f18 ? 0.071f : ah ? 0.088f : 0.078f,
              cy = f18 ? 0.07f : ah ? 0.005f : 0.055f, hx = f18 ? 0.071f : ah ? 0.088f : 0.081f;
        fbox(ck, FR_PANEL, x, cy + dy, -0.006f, hx, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x, cy - dy, -0.006f, hx, 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x - hx, cy, -0.006f, 0.006f, dy + 0.006f, 0.006f, RGB(34, 35, 37));
        fbox(ck, FR_PANEL, x + hx, cy, -0.006f, 0.006f, dy + 0.006f, 0.006f, RGB(34, 35, 37));
    }
    /* walls, floor, consoles */
    float zb = E[2] - 0.8f, zf = E[2] + 0.75f, ysill = E[1] - (ah ? 0.26f : 0.17f), yfl = E[1] - 0.95f;
    if (f18) build_f18_walls(ck, cw, ysill, yfl, zb, zf);
    for (int side = -1; side <= 1 && !f18; side += 2) {
        fbox(ck, FR_PLANE, side * cw, (yfl + ysill) / 2, (zb + zf) / 2, 0.03f, (ysill - yfl) / 2, (zf - zb) / 2, wall);
        float a[3] = {side * cw * 0.97f, ysill, zb}, b[3] = {side * cw * 0.97f, ysill, zf};
        beam(ck, a, b, 0.04f, frame);
    }
    fbox(ck, FR_PLANE, 0, yfl, (zb + zf) / 2, cw, 0.02f, (zf - zb) / 2, RGB(40, 42, 44));
    /* long side consoles, from beside the panel back past the seat */
    fbox(ck, FR_PEDESTAL, 0, -0.12f, -0.2f, 0.09f, 0.12f, 0.42f, RGB(50, 54, 56));
    fbox(ck, FR_RPED, 0, -0.12f, -0.2f, 0.09f, 0.12f, 0.42f, RGB(50, 54, 56));
    if (f18)   /* round edges along the consoles' tops */
        for (int s2 = 0; s2 < 2; s2++)
            for (int e = -1; e <= 1; e += 2) {
                float ed[2][3];
                fpt(ck, s2 ? FR_RPED : FR_PEDESTAL, e * 0.09f, -0.004f, -0.62f, ed[0]);
                fpt(ck, s2 ? FR_RPED : FR_PEDESTAL, e * 0.09f, -0.004f, 0.22f, ed[1]);
                tube_path(ck, (const float (*)[3])ed, 2, 0.014f, RGB(50, 54, 56));
            }
    /* centre pedestal under the panel, between the knees, with its keypad */
    fbox(ck, FR_PANEL, 0, -0.33f, -0.04f, 0.065f, 0.13f, 0.04f, RGB(38, 40, 42));   /* (narrow: its top hides nothing on the panel) */
    if (!f18 && !ah) face_at(ck, FR_PANEL, I_CDU, 0, -0.31f, -0.08f, 0.125f, 0.125f);
    if (ah) build_ah64_canopy(ck, cw, hw, ysill, yfl);
    else {
        /* windscreen frame: thick posts from the glareshield corners to a top bow */
        float a[3], b[3], c[3], d[3];
        fpt(ck, FR_PANEL, -hw * 0.96f, 0.18f, -0.12f, a);
        fpt(ck, FR_PANEL, hw * 0.96f, 0.18f, -0.12f, b);
        float f18w[15][3];
        c[0] = -0.3f; c[1] = E[1] + 0.25f; c[2] = E[2] + 0.3f;
        d[0] = 0.3f; d[1] = c[1]; d[2] = c[2];
        if (f18) {
            /* the Hornet's windscreen: one round arch from glareshield to glareshield */
            float top[3] = {0, E[1] + 0.34f, E[2] + 0.46f}, w[15][3];
            float wa[3] = {-cw * 0.95f, ysill + 0.035f, E[2] + 0.2f}, wb[3] = {cw * 0.95f, ysill + 0.035f, E[2] + 0.2f};
            arch(wa, wb, top, 15, w);
            tube_path(ck, (const float (*)[3])w, 15, 0.02f, frame);
            memcpy(c, w[5], 12); memcpy(d, w[9], 12);   /* (for the glass) */
            memcpy(f18w, w, sizeof f18w);
        } else {
            beam(ck, a, c, 0.042f, frame);
            beam(ck, b, d, 0.042f, frame);
            beam(ck, c, d, 0.036f, frame);
        }
        /* the glass inside those frames: the windscreen, then the small side panels between its posts
         * and the canopy's front bow (corners: bottom front, bottom back / right, top back, top front) */
        {
            CockpitGlass *g = &ck->glass;
            float ra[3] = {-cw * 0.97f, ysill + 0.035f, E[2] + 0.29f}, rb[3] = {cw * 0.97f, ysill + 0.035f, E[2] + 0.29f};
            float ca[3] = {-0.3f, c[1] + 0.03f, E[2] + 0.27f}, cb[3] = {0.3f, c[1] + 0.03f, E[2] + 0.27f};
            if (f18) {   /* the side glass runs from the glareshield's corners out to the arch's feet */
                memcpy(ra, f18w[0], 12); memcpy(ca, f18w[2], 12);
                memcpy(rb, f18w[14], 12); memcpy(cb, f18w[12], 12);
            }
            memcpy(g->p[0][0], a, 12); memcpy(g->p[0][1], b, 12); memcpy(g->p[0][2], d, 12); memcpy(g->p[0][3], c, 12);
            memcpy(g->p[1][0], a, 12); memcpy(g->p[1][1], ra, 12); memcpy(g->p[1][2], ca, 12); memcpy(g->p[1][3], c, 12);
            memcpy(g->p[2][0], b, 12); memcpy(g->p[2][1], rb, 12); memcpy(g->p[2][2], cb, 12); memcpy(g->p[2][3], d, 12);
        }
        /* the canopy: its own mesh, so it swings up about its hinge behind the seat when it opens.
         * Its front bow sits just behind the windscreen's, its rails lie on the sills, and its
         * bow behind the seat and the rails go back to the hinge */
        {
            const PlaneModel *pm = model_plane(type);
            ck->hinge[0] = 0;
            ck->hinge[1] = pm ? pm->canopy_hinge[1] : ysill;
            ck->hinge[2] = pm ? pm->canopy_hinge[2] : E[2] - 1.2f;
            if (ck->hinge[2] > E[2] - 0.6f) ck->hinge[2] = E[2] - 1.2f;   /* keep it behind the seat */
            mesh_init(&ck->canopy, NULL, 0);
            g_into = &ck->canopy;
            float zf2 = E[2] + (f18 ? 0.17f : 0.27f), zr = E[2] - 0.45f, zh = ck->hinge[2] + 0.12f, yr = ysill + 0.035f;
            float fb[4][3] = {{-cw * 0.97f, yr, zf2 + 0.02f}, {-0.3f, c[1] + 0.03f, zf2}, {0.3f, c[1] + 0.03f, zf2}, {cw * 0.97f, yr, zf2 + 0.02f}};
            float p[4][3] = {{-cw * 0.97f, yr, zr}, {-0.26f, E[1] + 0.3f, zr}, {0.26f, E[1] + 0.3f, zr}, {cw * 0.97f, yr, zr}};
            if (f18) {
                /* the bubble canopy: its front and back bows are round arches over the head */
                float w[15][3], t1[3] = {0, E[1] + 0.355f, E[2] + 0.44f}, t2[3] = {0, E[1] + 0.33f, zr};
                arch(fb[0], fb[3], t1, 15, w);
                tube_path(ck, (const float (*)[3])w, 15, 0.02f, frame);
                memcpy(fb[1], w[5], 12); memcpy(fb[2], w[9], 12);
                arch(p[0], p[3], t2, 15, w);
                tube_path(ck, (const float (*)[3])w, 15, 0.03f, frame);
                memcpy(p[1], w[5], 12); memcpy(p[2], w[9], 12);
            } else {
                for (int i = 0; i < 3; i++) beam(ck, fb[i], fb[i + 1], 0.03f, frame);
                for (int i = 0; i < 3; i++) beam(ck, p[i], p[i + 1], 0.04f, frame);
            }
            /* the canopy's glass: three panels (left side, top, right side) from the front bow to the bow
             * behind the seat, in the canopy's own space so they swing up with it */
            for (int i = 0; i < 3; i++) {
                CockpitGlass *g = &ck->glass;
                memcpy(g->p[3 + i][0], fb[i], 12); memcpy(g->p[3 + i][1], fb[i + 1], 12);
                memcpy(g->p[3 + i][2], p[i + 1], 12); memcpy(g->p[3 + i][3], p[i], 12);
                g->on_canopy[3 + i] = 1;
            }
            ck->glass.n = 6;
            for (int side = -1; side <= 1; side += 2) {
                /* the rail along the sill, and the frame's foot going back to the hinge */
                float r0[3] = {side * cw * 0.97f, yr, zf2 + 0.02f}, r1[3] = {side * cw * 0.97f, yr, zh};
                if (f18) { float rl[2][3]; memcpy(rl[0], r0, 12); memcpy(rl[1], r1, 12); tube_path(ck, (const float (*)[3])rl, 2, 0.022f, RGB(52, 54, 56)); }
                else beam(ck, r0, r1, 0.025f, RGB(52, 54, 56));
                /* a handle on the inside of the left rail to pull it down with */
                if (side < 0) fbox(ck, FR_PLANE, -cw * 0.9f, yr + 0.02f, E[2] + 0.05f, 0.012f, 0.03f, 0.06f, RGB(30, 30, 30));
            }
            /* the canopy's top behind the seat, over the hump, down to the hinge */
            float t0[3] = {-0.22f, E[1] + 0.27f, zr - 0.02f}, t1[3] = {-0.2f, ck->hinge[1] + 0.32f, zh};
            float t2[3] = {0.22f, E[1] + 0.27f, zr - 0.02f}, t3[3] = {0.2f, ck->hinge[1] + 0.32f, zh};
            beam(ck, t0, t1, 0.025f, frame);
            beam(ck, t2, t3, 0.025f, frame);
            g_into = NULL;
        }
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
        if (f18) {
            /* one thin round frame with rounded top corners */
            float hp[10][3];
            for (int i = 0; i < 5; i++) {   /* up the left post, round the corner */
                float k = i / 4.0f, an = k * PI_F / 2, r = 0.04f;
                hp[i][0] = t0[0] + r * (1 - cosf(an)); hp[i][2] = t0[2];
                hp[i][1] = t0[1] - r * (1 - sinf(an));
                hp[9 - i][0] = -hp[i][0]; hp[9 - i][1] = hp[i][1]; hp[9 - i][2] = hp[i][2];
            }
            float fr[12][3];
            memcpy(fr[0], h0, 12); memcpy(&fr[1], hp, sizeof hp); memcpy(fr[11], h1, 12);
            tube_path(ck, (const float (*)[3])fr, 12, 0.008f, RGB(24, 25, 26));
        } else {
            beam(ck, h0, t0, 0.012f, RGB(24, 25, 26));
            beam(ck, h1, t1, 0.012f, RGB(24, 25, 26));
            beam(ck, t0, t1, 0.01f, RGB(24, 25, 26));
        }
        fbox(ck, FR_PLANE, 0, hb[1], hb[2] + 0.01f, hx + 0.015f, 0.012f, 0.035f, RGB(26, 27, 28));
        /* the keypad block in front of the HUD, and a small standby gauge on each side */
        if (!f18) fbox(ck, FR_PANEL, 0, 0.19f, -0.09f, 0.08f, 0.02f, 0.025f, RGB(26, 27, 28));
        if (!f18) face_at(ck, FR_PANEL, I_UFC, 0, 0.19f, -0.115f, 0.15f, 0.036f);
        for (int side = -1; side <= 1 && !f18; side += 2) {
            fbox(ck, FR_PANEL, side * 0.195f, 0.2f, -0.09f, 0.026f, 0.026f, 0.015f, RGB(26, 27, 28));
            face_at(ck, FR_PANEL, I_STBY, side * 0.195f, 0.2f, -0.105f, 0.042f, 0.042f);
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
    for (int side = -1; side <= 1 && !ah; side += 2) {
        /* the ejection seat's sides with their yellow and black handles, where the strapping-in
         * view (model_draw_harness) has them, so they are there when you look down in flight too */
        float sx = E[0] + side * 0.27f;
        fbox(ck, FR_PLANE, sx, E[1] - 0.78f, E[2] + 0.02f, 0.035f, 0.08f, 0.24f, RGB(40, 42, 44));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.12f, 0.03f, 0.035f, 0.07f, RGB(232, 196, 40));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.05f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
        fbox(ck, FR_PLANE, sx, E[1] - 0.66f, E[2] + 0.19f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
    }
    /* the right handle ejects (touch the front of it; it's low, so look down to find it) */
    if (!ah) add_ctl(ck, K_HOT, ACT_EJECT, FR_PLANE, E[0] + 0.27f, E[1] - 0.64f, E[2] + 0.2f, 0);

    if (f18) build_f18_front(ck);
    else if (ah) build_ah64_front(ck);
    else {
    /* the two side screens (MFCDs): a map on the left, engines on the right to start with; tap
     * one to see it big with its buttons */
    face(ck, FR_PANEL, I_MFDL, -0.225f, 0.055f, 0.15f, 0.15f);
    face(ck, FR_PANEL, I_MFDR, 0.225f, 0.055f, 0.15f, 0.15f);
    add_ctl(ck, K_HOT, ACT_MFD_L, FR_PANEL, -0.225f, 0.055f, 0, 0);
    add_ctl(ck, K_HOT, ACT_MFD_R, FR_PANEL, 0.225f, 0.055f, 0, 1);
    add_ctl(ck, K_HOT, ACT_CDU, FR_PANEL, 0, -0.31f, -0.08f, 0);   /* the CDU's face: tap to bring it up */
    /* the caution panel low on the right (clear of the stick), and the master caution light up
     * at the left edge of the panel, where the eye passes on the way to the left screen */
    face(ck, FR_PANEL, I_CAUTION, 0.11f, -0.148f, 0.1f, 0.05f);
    face(ck, FR_PANEL, I_MCAUTION, -0.333f, 0.105f, 0.04f, 0.04f);
    add_ctl(ck, K_HOT, ACT_MCAUTION, FR_PANEL, -0.333f, 0.105f, 0, 0);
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
    add_ctl(ck, K_PULL, ACT_PARK, FR_PANEL, -0.185f, -0.06f, 0, 0);   /* high, so its handle hides nothing on the armament panel */
    add_ctl(ck, K_PULL, ACT_PANEL0 + SW_GEAR_EMER, FR_PANEL, -0.272f, -0.05f, 0, 0);
    /* right of the heading dial: the engine gauges, then the autopilot */
    face(ck, FR_PANEL, I_EGAUGE, 0.1225f, -0.067f, 0.125f, 0.074f);
    face(ck, FR_PANEL, I_RPLATE, 0.275f, -0.065f, 0.17f, 0.075f);
    add_ctl(ck, K_BUTTON, ACT_AP, FR_PANEL, 0.275f, -0.072f, 0, 0);
    /* the canopy switch, low on the right (the engine switches are on the left console) */
    face(ck, FR_PANEL, I_CANOPY, 0.205f, -0.148f, 0.07f, 0.035f);   /* clear of the right console's front end */
    add_ctl(ck, K_SWITCH, ACT_CANOPY, FR_PANEL, 0.205f, -0.156f, 0, 0);
    }
    /* left console: labels on top, two throttles, the flap lever, two cutoff switches, then
     * behind them (with a gap so the throttles have room) the engine start panel: fuel pumps,
     * APU, auto start and the two start buttons, then a switch panel to the back */
    if (!ah) face(ck, FR_OVERHEAD, I_LCON, 0, 0, 0.12f, 0.24f);
    else fbox(ck, FR_OVERHEAD, 0, 0, 0.003f, 0.06f, 0.12f, 0.003f, RGB(40, 43, 46));
    face(ck, FR_OVERHEAD, I_START, 0, -0.28f, 0.12f, 0.24f);
    face(ck, FR_OVERHEAD, I_FUELP, 0, -0.55f, 0.13f, 0.28f);
    add_ctl(ck, K_SWITCH, ACT_EXT_FEED, FR_OVERHEAD, -0.03f, -0.469f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_XFEED, FR_OVERHEAD, 0.03f, -0.469f, 0, 1);
    add_ctl(ck, K_KNOB, ACT_BINGO, FR_OVERHEAD, 0, -0.624f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_PUMP_L, FR_OVERHEAD, -0.03f, -0.197f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_PUMP_R, FR_OVERHEAD, 0.03f, -0.197f, 0, 1);
    add_ctl(ck, K_SWITCH, ACT_APU, FR_OVERHEAD, -0.03f, -0.277f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_ENGINE, FR_OVERHEAD, 0.03f, -0.277f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_L, FR_OVERHEAD, -0.03f, -0.357f, 0, 0);
    add_ctl(ck, K_BUTTON, ACT_START_R, FR_OVERHEAD, 0.03f, -0.357f, 0, 1);
    /* right console: the lights panel, then switch panels to the back */
    face(ck, FR_ROVER, I_LIGHTS, 0, 0.0f, 0.13f, 0.24f);
    {
        static const int A[6] = {ACT_LT_NAV, ACT_LT_BCN, ACT_LT_STROBE, ACT_LT_LAND, ACT_LT_TAXI, ACT_LT_CKPT};
        for (int i = 0; i < 6; i++) {
            float x = i & 1 ? 0.03f : -0.03f, y = 0.12f - (14 + (i / 2) * 37 + 15) / 128.0f * 0.24f;
            add_ctl(ck, i == 5 ? K_KNOB : K_SWITCH, A[i], FR_ROVER, x, y, 0, i);
        }
    }
    /* the smaller panels (added in v0.61): armament under the left screen, flight controls in
     * front of the throttles, countermeasures in front of the lights, then electrics, oxygen and
     * pitot heat, and the radios down the right console. The F/A-18E has only the electrics panel
     * (battery and generators, for its cold start) */
    if (f18) small_panel(ck, FR_ROVER, I_ELEC, 0, 0.19f, 0.13f, 0.12f, 64, 64, ELEC_SW, 5);   /* in front of the lights, clear of the curved wall */
    if (!f18) {
    if (!ah) small_panel(ck, FR_PANEL, I_AHCP, -0.145f, -0.1495f, 0.19f, 0.095f, 128, 64, AHCP_SW, 10);   /* clear of the left console's front end */
    small_panel(ck, FR_OVERHEAD, I_FCTL, 0, 0.17f, 0.13f, 0.09f, 128, 64, FCTL_SW, 6);
    small_panel(ck, FR_ROVER, I_CMSP, 0, 0.17f, 0.13f, 0.09f, 128, 64, CMSP_SW, 4);
    small_panel(ck, FR_ROVER, I_ELEC, 0, -0.19f, 0.13f, 0.12f, 64, 64, ELEC_SW, 5);
    small_panel(ck, FR_ROVER, I_ENV, 0, -0.32f, 0.13f, 0.12f, 64, 64, ENV_SW, 3);
    small_panel(ck, FR_ROVER, I_RADIO, 0, -0.47f, 0.13f, 0.16f, 64, 128, RADIO_SW, 5);
    small_panel(ck, FR_ROVER, I_HMCSP, 0, -0.588f, 0.13f, 0.062f, 128, 64, HMCS_SW, 2);
    /* the three fire T-handles in a row across the glareshield's face, under the keypad, as in the
     * A-10C: left engine, APU in the middle, right engine; each on a grey plate, pulled toward the
     * pilot. Yellow and black stripes mark the ends of the row. */
    if (!ah) {
        static const float FX[3] = {-0.115f, 0, 0.115f};
        static const int FA[3] = {SW_FIRE_L, SW_FIRE_APU, SW_FIRE_R};
        const float fy = 0.1605f, fz = -0.1155f;
        for (int i = 0; i < 3; i++) {
            fbox(ck, FR_PANEL, FX[i], fy, fz - 0.0012f, 0.036f, 0.0085f, 0.0012f, RGB(92, 96, 98));
            add_ctl(ck, K_FIRE, ACT_PANEL0 + FA[i], FR_PANEL, FX[i], fy + 0.001f, fz - 0.0024f, i);
        }
        for (int side = -1; side <= 1; side += 2)
            for (int k = 0; k < 3; k++)
                fbox(ck, FR_PANEL, side * (0.163f + k * 0.008f), fy, fz - 0.0012f, 0.004f, 0.0085f, 0.0012f,
                     k & 1 ? RGB(20, 20, 20) : RGB(225, 190, 40));
    }
    }
    if (ah) {
        /* the Apache: the two engines' power levers where the jets' throttles are, and the collective
         * beside the seat, pivoted behind the pilot's hip */
        add_ctl(ck, K_LEVER, ACT_CUT_L, FR_PEDESTAL, -0.02f, 0, 0.02f, 0);
        add_ctl(ck, K_LEVER, ACT_CUT_R, FR_PEDESTAL, 0.02f, 0, 0.02f, 1);
        add_ctl(ck, K_LEVER, ACT_THROTTLE, FR_PLANE, E[0] - 0.22f, E[1] - 0.52f, E[2] - 0.24f, COLL_INDEX);
    } else {
    for (int e = 0; e < 2; e++) add_ctl(ck, K_LEVER, ACT_THROTTLE, FR_PEDESTAL, e ? 0.02f : -0.02f, 0, 0.02f, e);
    if (!f18) add_ctl(ck, K_LEVER, ACT_FLAPS, FR_PEDESTAL, -0.05f, 0, 0.085f, 100);   /* (the F/A-18E's flaps switch is on its panel) */
    add_ctl(ck, K_SWITCH, ACT_CUT_L, FR_OVERHEAD, -0.03f, -0.07f, 0, 0);
    add_ctl(ck, K_SWITCH, ACT_CUT_R, FR_OVERHEAD, 0.03f, -0.07f, 0, 1);
    }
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

const CockpitGlass *cockpit_glass(int type, float *hinge)
{
    Cockpit *ck = get(type);
    if (hinge) memcpy(hinge, ck->hinge, sizeof ck->hinge);
    return &ck->glass;
}

/* ---------------------------------------------------------------- drawing */


static float target_of(const Ctl *c, const Aircraft *a)
{
    if (c->index == COLL_INDEX && c->kind == K_LEVER) return heli_coll();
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
    case ACT_LT_TAXI: return (a->lights & LT_TAXI) ? 1.0f : 0.0f;
    case ACT_LT_CKPT: return a->cockpit_lt * 0.9f;
    case ACT_EXT_FEED: return a->ext_feed ? 1.0f : 0.0f;
    case ACT_XFEED: return a->xfeed ? 1.0f : 0.0f;
    case ACT_BINGO: return a->bingo / 1000.0f * 1.2f;
    case ACT_HDG: return a->ap_hdg * 4.0f;
    case ACT_ALT: return a->ap_alt / 30.48f * 0.25f;
    case ACT_SPD: return a->ap_spd * 0.25f;
    case ACT_MASTER_ARM: return weapons_armed() ? 1.0f : 0.0f;
    case ACT_LASER: return tgp_laser_armed() ? 1.0f : 0.0f;
    case ACT_HOOK: return carrier_hook_down() ? 1.0f : 0.0f;
    case ACT_B1_SWEEP: return b1b_sweep_frac();
    case ACT_B1_BAY: return b1b_bay_open() ? 1.0f : 0.0f;
    case ACT_B1_CPFLY: return b1b_copilot_flying() ? 1.0f : 0.0f;
    }
    if (c->action >= ACT_PANEL0 && c->action < ACT_COUNT) {
        int id = c->action - ACT_PANEL0, v = panels_get(id);
        return c->kind == K_KNOB ? v * 0.9f : (float)v;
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
    case ACT_LAUNCH: return carrier_cat() == CAT_HOLD && (int)(g_info_time * 2) % 2 == 0;
    case ACT_B1_CPFLY: return b1b_copilot_flying();
    case ACT_PANEL0 + SW_FIRE_L: return weapons_engine_fire(0);
    case ACT_PANEL0 + SW_FIRE_R: return weapons_engine_fire(1);
    }
    return 0;
}

/* one gauge each, the slowest first so they finish together */
enum { G_ATT, G_HDG, G_EGAUGE, G_ASI, G_ALT, G_VSI, G_FUEL, G_START, G_GEARP, G_LCON, G_RPLATE, G_CANOPY, G_B1SWP, G_B1BAY, G_COUNT };
typedef struct {
    const Aircraft *a;
    const CockpitInfo *in;
    float kt, kt_max, alt;
    unsigned skip;           /* gauges not painted this frame (off the screen while zoomed in) */
} GaugeJob;
static const int GAUGE_INST[G_COUNT] = {I_ATT, I_HDG, I_EGAUGE, I_ASI, I_ALT, I_VSI, I_FUEL, I_START, I_GEARP,
                                        I_LCON, I_RPLATE, I_CANOPY, I_B1SWP, I_B1BAY};

/* is some of instrument i on the screen? (asked while zoomed in, so the sharp textures of the ones
 * out of sight are not painted: a 2x texture has 4 times the pixels) */
static int inst_on_screen(const Cockpit *ck, int i, const Xform *pl)
{
    const Mesh *m = &ck->inst[i];
    if (!m->nv) return 0;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int k = 0; k < m->nv; k++) {
        const float *p = m->v[k].p;
        double wx = pl->x + pl->rot[0] * p[0] + pl->rot[3] * p[1] + pl->rot[6] * p[2];
        double wy = pl->y + pl->rot[1] * p[0] + pl->rot[4] * p[1] + pl->rot[7] * p[2];
        double wz = pl->z + pl->rot[2] * p[0] + pl->rot[5] * p[1] + pl->rot[8] * p[2];
        float sx, sy, d;
        if (!r3d_project(wx, wy, wz, &sx, &sy, &d)) {
            if (d > -0.3f) return 1;   /* right beside the eye: say yes */
            continue;
        }
        x0 = fminf(x0, sx); x1 = fmaxf(x1, sx); y0 = fminf(y0, sy); y1 = fmaxf(y1, sy);
    }
    return x1 >= -4 && x0 <= R3D_W + 4 && y1 >= -4 && y0 <= R3D_H + 4;
}

static void paint_gauge(int i, void *user)
{
    const GaugeJob *j = user;
    const Aircraft *a = j->a;
    if (j->skip >> i & 1) return;
    switch (i) {
    case G_ATT:
        draw_att(g_tex[I_ATT], a->pitch, a->bank);
        if (!panels_ac(a) && !(panels_dc(a) && panels_get(SW_INV))) {   /* no power: the red OFF flag */
            cv_rect(g_tex[I_ATT], 8, 26, 20, 11, C(200, 40, 30));
            cv_text(g_tex[I_ATT], 9, 28, 1, C(240, 240, 240), "OFF");
        }
        break;
    case G_HDG: draw_hdg(g_tex[I_HDG], a->heading, a->ap_hdg); break;
    case G_EGAUGE: draw_egauge(g_tex[I_EGAUGE], a); break;
    case G_ASI: draw_asi(g_tex[I_ASI], j->kt, j->kt_max); break;
    case G_ALT: draw_alt(g_tex[I_ALT], j->alt); break;
    case G_VSI: draw_vsi(g_tex[I_VSI], a->vs * 196.85f); break;
    case G_FUEL: draw_fuel(g_tex[I_FUEL], a); break;
    case G_START: draw_start(g_tex[I_START], a, j->in); break;
    case G_GEARP: draw_gearp(g_tex[I_GEARP], a); break;
    case G_LCON: draw_lcon(g_tex[I_LCON], a); break;
    case G_RPLATE: draw_rplate(g_tex[I_RPLATE], a, j->in); break;
    case G_CANOPY: draw_canopy(g_tex[I_CANOPY], a); break;
    case G_B1SWP: draw_b1swp(g_tex[I_B1SWP], a); break;
    case G_B1BAY: draw_b1bay(g_tex[I_B1BAY], a); break;
    }
}

static int g_type_drawn = -1;

void cockpit_draw(const Aircraft *a, const Xform *plane, const CockpitInfo *in, float dt)
{
    Cockpit *ck = get(a->type);
    const PlaneSpec *sp = &PLANES[a->type];
    if (g_type_drawn != a->type) {   /* a new type: its screens' first pages (the Hornet's centre screen has the map) */
        g_page[0] = a->type == PLANE_F18 ? PG_WPN : PG_TAD;
        g_page[1] = a->type == PLANE_F18 ? PG_TGP : PG_ENG;   /* (the Apache: the map, and its engines) */
    }
    g_type_drawn = a->type;
    int metric = in->metric;
    g_info = *in;
    (void)sp;
    /* the round gauges and plain panels only read the plane and paint their own picture, so the
       other cores paint them while this one does the two screens (which read the weapons and the pod) */
    GaugeJob gj = {a, in, panels_ias(a) * (metric ? 3.6f : 1.944f), metric ? 800.0f : 450.0f,
                   (float)a->y * (metric ? 1.0f : 3.281f), 0};
    if (g_sharp && !g_repaint)
        for (int i = 0; i < G_COUNT; i++)
            if (!inst_on_screen(ck, GAUGE_INST[i], plane)) gj.skip |= 1u << i;
    int f18 = a->type == PLANE_F18, ah = a->type == PLANE_AH64;
    if (f18) gj.skip |= 1u << G_HDG | 1u << G_EGAUGE | 1u << G_VSI | 1u << G_FUEL | 1u << G_RPLATE;   /* (glass instead) */
    if (ah) gj.skip |= 1u << G_HDG | 1u << G_EGAUGE | 1u << G_VSI | 1u << G_FUEL | 1u << G_RPLATE | 1u << G_GEARP |
                       1u << G_LCON | 1u << G_CANOPY;
    /* (with software drawing the other cores are busy with the picture, so they are painted here) */
    int par = r3d_uses_gpu();
    if (par) plat_parallel_start(G_COUNT, paint_gauge, &gj);
    else for (int i = 0; i < G_COUNT; i++) paint_gauge(i, &gj);
    draw_mfd(g_tex[I_MFDR], 1, a, in, dt);
    draw_mfd(g_tex[I_MFDL], 0, a, in, dt);
    if (f18) draw_lad(g_tex[I_LAD], a, in, dt);
    if (par) plat_parallel_wait();
    /* panels that change seldom are only redrawn when they do */
    {
        static int lt_key = -1, cau_key = -1;
        static float fuel_t;
        static int fuel_key = -1;
        static unsigned sw_key = ~0u;
        static unsigned cdu_key = ~0u;
        if (g_repaint) { lt_key = cau_key = fuel_key = -1; sw_key = cdu_key = ~0u; fuel_t = 0; }
        int k = a->lights * 8 + a->cockpit_lt;
        if (k != lt_key) { lt_key = k; draw_lights(g_tex[I_LIGHTS], a); }
        unsigned cau = cockpit_cautions(a);
        int ck2 = (int)cau;
        if (ck2 != cau_key) { cau_key = ck2; draw_caution(g_tex[I_CAUTION], cau); }
        fuel_t -= dt;
        int fk = (int)a->bingo * 16 + a->ext_feed * 2 + a->xfeed * 4 + in->metric * 8;
        if (fuel_t <= 0 || fk != fuel_key) { draw_fuelp(g_tex[I_FUELP], a, in); fuel_key = fk; fuel_t = 0.25f; }
        static float mc_time;
        mc_time += dt;
        g_info_time = mc_time;
        draw_mcaution(g_tex[I_MCAUTION], in->master_caution, mc_time);
        /* the small switch panels: redrawn when a switch moves or the power changes */
        static int fl_key = -1;
        unsigned sk = (unsigned)panels_ac(a) | (unsigned)panels_dc(a) << 1 | (unsigned)weapons_armed() << 2 |
                      (unsigned)tgp_laser_armed() << 3;
        for (int i = 0; i < SW_COUNT; i++) sk = sk * 31u + (unsigned)panels_get(i);
        if (f18) {
            static float ifei_t;
            static int f18_key = -1;
            ifei_t -= dt;
            if (ifei_t <= 0 || g_repaint) { ifei_t = 0.1f; draw_ifei(g_tex[I_IFEI], a, in); }
            int fk2 = weapons_armed() | a->flaps << 1 | weapons_engine_fire(0) << 4 | weapons_engine_fire(1) << 5 |
                      (int)(carrier_hook() * 8) << 6 | carrier_cat() << 10;
            if (fk2 != f18_key) { f18_key = fk2; draw_f18l(g_tex[I_F18L], a); draw_f18r(g_tex[I_F18R], a); }
            if (g_repaint) f18_key = -1;
        }
        if (ah) {
            static float eufd_t;
            static int ah_key = -1;
            eufd_t -= dt;
            if (eufd_t <= 0 || g_repaint) { eufd_t = 0.1f; draw_eufd(g_tex[I_IFEI], a, in); }
            int k2 = weapons_armed() | tgp_laser_armed() << 1 | a->park_brake << 2 | a->canopy_open << 3 |
                     weapons_engine_fire(0) << 4 | weapons_engine_fire(1) << 5 | weapons_flares() << 6;
            if (k2 != ah_key || g_repaint) { ah_key = k2; draw_ahfire(g_tex[I_AHFIRE], a); draw_ahl(g_tex[I_AHL], a); draw_ahr(g_tex[I_AHR], a); }
        }
        if (f18 && sk != sw_key) { sw_key = sk; draw_elec(g_tex[I_ELEC], a); }
        if (a->type == PLANE_B1B) {
            static int b1_key = -1;
            if (g_repaint) b1_key = -1;
            int k2 = weapons_armed() | (b1b_bay_open() << 1) | (b1b_copilot_flying() << 2);
            for (int i = 0; i < SW_COUNT; i++) k2 = k2 * 31 + panels_get(i);
            if (k2 != b1_key) { b1_key = k2; draw_b1bay(g_tex[I_B1BAY], a); draw_b1cp(g_tex[I_B1CP]); }
        }
        if (!f18 && (sk != sw_key || fl_key != weapons_flares())) {
            sw_key = sk;
            fl_key = weapons_flares();
            draw_ahcp(g_tex[I_AHCP], a);
            draw_fctl(g_tex[I_FCTL], a);
            draw_cmsp(g_tex[I_CMSP], a);
            draw_elec(g_tex[I_ELEC], a);
            draw_env(g_tex[I_ENV], a);
            draw_radio(g_tex[I_RADIO], a);
            draw_hmcsp(g_tex[I_HMCSP], a);
        }
        /* the CDU: four times a second, when its words change */
        static float cdu_t;
        if (g_repaint) cdu_t = 0;
        cdu_set_mission(in->has_dest, in->dest_x, in->dest_z, in->dest_code);
        cdu_t -= dt;
        if (cdu_t <= 0) {
            cdu_t = 0.25f;
            CduRow r[CDU_ROWS];
            cdu_lines(a, metric, r);
            unsigned k = (unsigned)cdu_on(a);
            for (int i = 0; i < CDU_ROWS; i++) {
                for (const char *s = r[i].l; *s; s++) k = k * 31u + (unsigned char)*s;
                for (const char *s = r[i].r; *s; s++) k = k * 37u + (unsigned char)*s;
                k = k * 3u + (unsigned)r[i].lit;
            }
            if (k != cdu_key) { cdu_key = k; draw_cdu(g_tex[I_CDU], r, cdu_on(a)); }
        }
        g_repaint = 0;
    }

    /* the cockpit lights knob: floodlights over the panels at night, and how bright the
     * instruments glow (the middle setting is how they always were) */
    int clt = a->cockpit_lt < 0 ? 0 : a->cockpit_lt > 3 ? 3 : a->cockpit_lt;
    float light = fminf(1, 0.3f + 0.7f * in->daylight + clt * 0.07f * (1 - in->daylight));
    float inst_light = fmaxf(light, 0.55f + 0.15f * clt);
    mesh_draw_ex(&ck->fixed, plane, NULL, 0, light);
    /* the canopy swings up with the jet's own (the same hinge and angle), and is gone after an ejection */
    if (ck->canopy.nv && !model_canopy_gone()) {
        Xform cx;
        xf_local(&cx, plane, ck->hinge[0], ck->hinge[1], ck->hinge[2], 0, a->canopy * 0.5f);
        mesh_draw_ex(&ck->canopy, &cx, NULL, 0, light);
    }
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
            mesh = c->small ? &m_bat_s : &m_bat;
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
                float d = c->anim * 0.03f;
                m.x -= b.rot[6] * d; m.y -= b.rot[7] * d; m.z -= b.rot[8] * d;
            }
            mesh = &m_pull;
            break;
        case K_FIRE:
            m = b;
            {
                float d = c->anim * 0.03f;   /* pulled: it comes out toward the pilot */
                m.x -= b.rot[6] * d; m.y -= b.rot[7] * d; m.z -= b.rot[8] * d;
            }
            /* it glows while that engine burns, blinking so the eye finds it */
            mesh = lit_of(c, a) && (int)(g_info_time * 3) % 2 == 0 ? &m_fire_lit : &m_fire;
            break;
        case K_GEAR:
            xf_local(&m, &b, 0, 0, 0, 0, (c->anim - 0.5f) * 0.9f);
            mesh = &m_gear;
            break;
        case K_FIREBTN:
            m = b;
            {
                float d = sinf(fminf(c->press, 1) * PI_F) * 0.005f;
                m.x += b.rot[6] * d; m.y += b.rot[7] * d; m.z += b.rot[8] * d;
            }
            /* it glows while that engine burns, blinking so the eye finds it */
            mesh = lit_of(c, a) && (int)(g_info_time * 3) % 2 == 0 ? &m_firebtn_lit : &m_firebtn;
            break;
        case K_LEVER:
            if (c->index == COLL_INDEX) {
                /* the collective: its front end goes up as the blades take more pitch */
                xf_local(&m, &b, 0, 0, 0, 0, -0.06f - c->anim * 0.32f);
                mesh = &m_coll;
                break;
            } else {
                float ang = c->action == ACT_FLAPS ? (c->anim - 0.5f) * 0.9f : -(c->anim - 0.5f) * 0.9f;
                xf_local(&m, &b, 0, 0, 0, 0, ang);
                mesh = c->action == ACT_THROTTLE || c->action == ACT_CUT_L || c->action == ACT_CUT_R ? &m_lever_thr : c->action == ACT_FLAPS ? &m_lever_flap : &m_lever_park;
            }
            break;
        }
        if (mesh && !cockpit_test_no_ctls) mesh_draw_ex(mesh, &m, NULL, 0, mesh == &m_btn_lit || mesh == &m_fire_lit || mesh == &m_firebtn_lit ? 1.0f : light);
        /* remember where it is on the screen, for touching (the collective by its grip) */
        float sx, sy, dep;
        if (c->index == COLL_INDEX && c->kind == K_LEVER) {
            b.x = m.x + m.rot[6] * 0.47f + m.rot[3] * 0.03f;
            b.y = m.y + m.rot[7] * 0.47f + m.rot[4] * 0.03f;
            b.z = m.z + m.rot[8] * 0.47f + m.rot[5] * 0.03f;
        }
        if (r3d_project(b.x, b.y, b.z, &sx, &sy, &dep) && dep > 0.05f) {
            c->sx = sx * (SCREEN_W / (float)R3D_W);
            c->sy = sy * (SCREEN_H / (float)R3D_H);
            c->sd = dep;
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
    float bd = 1;
    for (int i = 0; i < ck->nctl; i++) {
        Ctl *c = &ck->ctl[i];
        /* reach a little past each control, at least 22 px, so a thumb finds small switches */
        float r = fmaxf(c->rad * 1.35f, 22.0f);
        float dx = c->sx - tx, dy = c->sy - ty, d = (dx * dx + dy * dy) / (r * r);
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
        else if (c->action == ACT_B1_SWEEP) *delta = ty < c->sy - 6 ? 1 : -1;
        break;
    case K_FLAPSW: *delta = ty < c->sy ? -1 : 1; break;
    }
    if (c->action == ACT_LAD) *delta = c->index;
    c->press = 1;
    return c->action;
}

int cockpit_touch_held(void) { return g_active >= 0; }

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
    int repeats = c->kind == K_KNOB || c->kind == K_PLUNGER || (c->kind == K_LEVER && (c->action == ACT_THROTTLE || c->action == ACT_B1_SWEEP));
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
    "Left throttle", "Right throttle", "Canopy",
    "Taxi light", "Cockpit lights", "Drop tank feed", "Crossfeed", "Bingo fuel", "Master caution",
    "Left screen", "Right screen", "Screen button", "Next weapon", "Master arm", "Ejection handle",
    "Laser arm", "Flares", "Take-off trim", "CDU", "CDU key", "Tailhook", "Catapult", "Centre screen",
    "Wing sweep", "Weapon bay", "Copilot flight", "Copilot find targets", "Copilot mark target"};

const char *cockpit_action_name(int act)
{
    if (act >= ACT_PANEL0 && act < ACT_COUNT) return panels_name(act - ACT_PANEL0);
    return act > 0 && act < ACT_PANEL0 && NAMES[act] ? NAMES[act] : "?";
}

static const char *sys_word(int st) { return st == SYS_RUN ? "RUNNING" : st == SYS_STARTING ? "STARTING" : "OFF"; }

const char *cockpit_label(const Aircraft *a)
{
    static char buf[64];
    if (g_label_t <= 0 || g_label_ctl < 0 || g_type_drawn != a->type || g_zoom >= 0) return NULL;
    Cockpit *ck = get(a->type);
    if (g_label_ctl >= ck->nctl) return NULL;
    const Ctl *c = &ck->ctl[g_label_ctl];
    const char *n = NAMES[c->action] ? NAMES[c->action] : "";
    static const char *FL[3] = {"UP", "MANEUVER", "DOWN"};
    if (a->type == PLANE_AH64) {
        /* the Apache's own names for what the jets share */
        switch (c->action) {
        case ACT_THROTTLE: snprintf(buf, sizeof buf, "Collective %d%%", (int)(heli_coll() * 100 + 0.5f)); return buf;
        case ACT_CUT_L: case ACT_CUT_R: {
            int e = c->action == ACT_CUT_R;
            snprintf(buf, sizeof buf, "Engine %d power lever %s", e + 1, a->thr_cut[e] ? "OFF" : "FLY");
            return buf;
        }
        case ACT_CANOPY: snprintf(buf, sizeof buf, "Pilot's door %s", a->canopy_open ? "OPEN" : "SHUT"); return buf;
        case ACT_CDU: snprintf(buf, sizeof buf, "Keyboard unit: %s", cdu_on(a) ? cdu_page_name(cdu_page()) : "off"); return buf;
        case ACT_PANEL0 + SW_FIRE_L: case ACT_PANEL0 + SW_FIRE_APU: case ACT_PANEL0 + SW_FIRE_R: {
            int id = c->action - ACT_PANEL0;
            snprintf(buf, sizeof buf, "%s fire button %s", id == SW_FIRE_L ? "Engine 1" : id == SW_FIRE_R ? "Engine 2" : "APU",
                     panels_state(id));
            return buf;
        }
        }
    }
    switch (c->action) {
    case ACT_THROTTLE: snprintf(buf, sizeof buf, "%s %d%%", n, (int)(a->throttle * 100 + 0.5f)); break;
    case ACT_FLAPS: {
        static const char *F18F[3] = {"AUTO", "HALF", "FULL"};
        snprintf(buf, sizeof buf, "%s %s", n, (a->type == PLANE_F18 ? F18F : FL)[a->flaps < 0 ? 0 : a->flaps > 2 ? 2 : a->flaps]);
        break;
    }
    case ACT_HOOK: snprintf(buf, sizeof buf, "%s %s", n, carrier_hook_down() ? "DOWN" : "UP"); break;
    case ACT_LAUNCH: snprintf(buf, sizeof buf, "%s: %s", n, carrier_cat() == CAT_HOLD ? "press to launch" : "not on the catapult"); break;
    case ACT_LAD: snprintf(buf, sizeof buf, "%s: %s", n, PAGE_NAME[g_lad[c->index & 1]]); break;
    case ACT_B1_SWEEP: snprintf(buf, sizeof buf, "%s %d deg", n, (int)(b1b_sweep_deg() + 0.5f)); break;
    case ACT_B1_BAY: snprintf(buf, sizeof buf, "%s %s", n, b1b_bay_open() ? "OPEN" : "SHUT"); break;
    case ACT_B1_CPFLY: snprintf(buf, sizeof buf, "%s: %s", n, b1b_copilot_flying() ? "COPILOT FLYING" : "you flying"); break;
    case ACT_B1_CPFIND: snprintf(buf, sizeof buf, "%s: mark nearest targets", n); break;
    case ACT_B1_CPMARK: snprintf(buf, sizeof buf, "%s: mark what I see", n); break;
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
    case ACT_LT_CKPT: {
        static const char *K[4] = {"OFF", "DIM", "MEDIUM", "BRIGHT"};
        snprintf(buf, sizeof buf, "%s %s", n, K[a->cockpit_lt < 0 ? 0 : a->cockpit_lt > 3 ? 3 : a->cockpit_lt]);
        break;
    }
    case ACT_EXT_FEED: snprintf(buf, sizeof buf, "%s %s", n, a->ext_feed ? "ON" : "OFF (tanks kept)"); break;
    case ACT_BINGO:
        if (g_info.metric) snprintf(buf, sizeof buf, "%s %d kg", n, (int)(a->bingo + 0.5f));
        else snprintf(buf, sizeof buf, "%s %d lb", n, (int)(a->bingo * 2.2046f + 0.5f));
        break;
    case ACT_MCAUTION: snprintf(buf, sizeof buf, "%s: %s", n, g_info.master_caution ? "press to reset" : "off"); break;
    case ACT_EJECT: snprintf(buf, sizeof buf, "%s: pull twice to eject", n); break;
    case ACT_MFD_L: case ACT_MFD_R: snprintf(buf, sizeof buf, "%s: %s", n, PAGE_NAME[g_page[c->action == ACT_MFD_R]]); break;
    case ACT_MASTER_ARM: snprintf(buf, sizeof buf, "%s %s", n, weapons_armed() ? "ARM" : "SAFE"); break;
    case ACT_LASER: snprintf(buf, sizeof buf, "%s %s", n, tgp_laser_armed() ? "ARM" : "SAFE"); break;
    case ACT_FLARE: snprintf(buf, sizeof buf, "%s: %d left", n, weapons_flares()); break;
    case ACT_TOTRIM: snprintf(buf, sizeof buf, "%s button", n); break;
    case ACT_CDU: snprintf(buf, sizeof buf, "%s: %s", n, cdu_on(a) ? cdu_page_name(cdu_page()) : "off"); break;
    default:
        if (c->action >= ACT_PANEL0) {
            int id = c->action - ACT_PANEL0;
            snprintf(buf, sizeof buf, "%s %s", panels_name(id), panels_state(id));
        } else snprintf(buf, sizeof buf, "%s %s", n, target_of(c, a) > 0.5f ? "ON" : "OFF");
        break;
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
    /* the main controls first, then the small panels' switches (the HUD leaves out tags that overlap) */
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < ck->nctl && n < max; i++) {
        const Ctl *c = &ck->ctl[i];
        int small = c->action >= ACT_LASER || c->action == ACT_MASTER_ARM;
        if (small != pass) continue;
        if (c->sx < 0 || c->sx > SCREEN_W || c->sy < 0 || c->sy > SCREEN_H) continue;
        CockpitTag *t = &out[n];
        t->x = c->sx; t->y = c->sy; t->state = 0; t->text = NULL;
        switch (c->action) {
        case ACT_PUMP_L: t->text = "FUEL L"; t->state = a->pump[0]; break;
        case ACT_PUMP_R: t->text = "FUEL R"; t->state = a->pump[1]; break;
        case ACT_APU: t->text = a->apu_state == SYS_RUN ? "APU READY" : "APU"; t->state = a->apu_state == SYS_RUN ? 1 : a->apu_state ? 2 : 0; break;
        case ACT_START_L: t->text = "START L"; t->state = a->eng_state[0] == SYS_RUN ? 1 : a->eng_state[0] ? 2 : 0; break;
        case ACT_START_R: t->text = "START R"; t->state = a->eng_state[1] == SYS_RUN ? 1 : a->eng_state[1] ? 2 : 0; break;
        case ACT_CANOPY:
            if (a->type == PLANE_AH64) t->text = a->canopy_open ? "DOOR OPEN" : "DOOR";
            else t->text = a->canopy_open ? "CANOPY OPEN" : "CANOPY";
            t->state = a->canopy_open ? 2 : 0;
            break;
        case ACT_GEAR: t->text = a->gear_down ? "GEAR DN" : "GEAR UP"; t->state = a->gear > 0.99f ? 1 : a->gear < 0.01f ? 0 : 3; break;
        case ACT_PARK: t->text = a->park_brake ? "BRAKE SET" : "BRAKE"; t->state = a->park_brake ? 2 : 0; break;
        case ACT_ENGINE: t->text = "AUTO START"; t->state = g_info.autostart; break;
        case ACT_AP: t->text = "AUTOPILOT"; t->state = a->ap_on; break;
        case ACT_CUT_L:
            if (a->type == PLANE_AH64) t->text = a->thr_cut[0] ? "ENG 1 OFF" : "ENG 1 FLY";
            else t->text = a->thr_cut[0] ? "L OFF" : "L IDLE";
            t->state = a->thr_cut[0] ? 3 : 1;
            break;
        case ACT_CUT_R:
            if (a->type == PLANE_AH64) t->text = a->thr_cut[1] ? "ENG 2 OFF" : "ENG 2 FLY";
            else t->text = a->thr_cut[1] ? "R OFF" : "R IDLE";
            t->state = a->thr_cut[1] ? 3 : 1;
            break;
        case ACT_FLAPS:
            if (a->type == PLANE_F18) t->text = a->flaps == 0 ? "FLAPS AUTO" : a->flaps == 1 ? "FLAPS HALF" : "FLAPS FULL";
            else t->text = a->flaps == 0 ? "FLAPS UP" : a->flaps == 1 ? "FLAPS MVR" : "FLAPS DN";
            t->state = a->flaps ? 2 : 0;
            break;
        case ACT_THROTTLE: if (c->index == 0) t->text = "THROTTLES"; else if (c->index == COLL_INDEX) t->text = "COLLECTIVE"; break;
        case ACT_LT_NAV: t->text = "NAV LT"; t->state = (a->lights & LT_NAV) != 0; break;
        case ACT_LT_BCN: t->text = "BEACON"; t->state = (a->lights & LT_BEACON) != 0; break;
        case ACT_LT_STROBE: t->text = "STROBE"; t->state = (a->lights & LT_STROBE) != 0; break;
        case ACT_LT_LAND: t->text = "LAND LT"; t->state = (a->lights & LT_LANDING) != 0; break;
        case ACT_LT_TAXI: t->text = "TAXI LT"; t->state = (a->lights & LT_TAXI) != 0; break;
        case ACT_LT_CKPT: t->text = "CKPT LT"; t->state = a->cockpit_lt > 0; break;
        case ACT_EXT_FEED: t->text = a->ext_feed ? "EXT TANKS" : "EXT OFF"; t->state = a->ext_feed ? (ac_tanks(a) ? 1 : 0) : 2; break;
        case ACT_XFEED: t->text = "XFEED"; t->state = a->xfeed ? 2 : 0; break;
        case ACT_BINGO: t->text = "BINGO"; t->state = a->fuel <= a->bingo ? 2 : 0; break;
        case ACT_MCAUTION: t->text = "MASTER CAUTION"; t->state = g_info.master_caution ? 3 : 0; break;
        case ACT_EJECT: t->text = "EJECT"; t->state = 3; break;
        case ACT_MASTER_ARM: t->text = weapons_armed() ? "MASTER ARM" : "MASTER SAFE"; t->state = weapons_armed() ? 2 : 0; break;
        case ACT_LASER: t->text = tgp_laser_armed() ? "LASER ARM" : "LASER SAFE"; t->state = tgp_laser_armed(); break;
        case ACT_FLARE: t->text = "FLARE"; t->state = weapons_flares() ? 0 : 3; break;
        case ACT_TOTRIM: t->text = "T/O TRIM"; break;
        case ACT_CDU: t->text = a->type == PLANE_F18 ? "UFCD" : a->type == PLANE_AH64 ? "KU" : "CDU"; t->state = cdu_on(a); break;
        case ACT_HOOK: t->text = carrier_hook_down() ? "HOOK DN" : "HOOK UP"; t->state = carrier_hook_down() ? 2 : 0; break;
        case ACT_B1_SWEEP: t->text = "WING SWEEP"; t->state = 1; break;
        case ACT_B1_BAY: t->text = b1b_bay_open() ? "BAY OPEN" : "BAY SHUT"; t->state = b1b_bay_open() ? 2 : 0; break;
        case ACT_B1_CPFLY: t->text = b1b_copilot_flying() ? "COPILOT FLYING" : "COPILOT FLY"; t->state = b1b_copilot_flying() ? 1 : 0; break;
        case ACT_B1_CPFIND: t->text = "FIND TARGETS"; t->state = 0; break;
        case ACT_B1_CPMARK: t->text = "MARK MY VIEW"; t->state = 0; break;
        case ACT_LAUNCH: t->text = "LAUNCH"; t->state = carrier_cat() == CAT_HOLD ? 2 : 0; break;
        case ACT_LAD: if (c->index == 0) t->text = "CENTRE"; break;
        case ACT_AP_NAV: if (a->type == PLANE_F18) { t->text = "A/P NAV"; t->state = a->ap_mode == AP_NAV; } break;
        default:
            if (c->action >= ACT_PANEL0 && c->action < ACT_COUNT) {
                /* "GUN ARM", "OXY OFF": the switch's name and where it is, coloured when it is not
                 * where it usually is for flying */
                static char tb[MAX_CTL][20];
                int id = c->action - ACT_PANEL0;
                snprintf(tb[i], sizeof tb[i], "%s %s", panels_tag(id), panels_state(id));
                t->text = tb[i];
                int fire = (id == SW_FIRE_L && weapons_engine_fire(0)) || (id == SW_FIRE_R && weapons_engine_fire(1));
                t->state = fire ? 3 : panels_state_good(id) ? 0 : (id >= SW_FIRE_L && id <= SW_FIRE_R) ? 3 : 2;
                if (id == SW_HMCS || id == SW_NVG) t->state = panels_get(id);   /* green when on */
            }
            break;
        }
        if (t->text) n++;
    }
    return n;
}

int cockpit_find_action(int action, float *x, float *y)
{
    if (g_type_drawn < 0) return 0;
    Cockpit *ck = get(g_type_drawn);
    for (int i = 0; i < ck->nctl; i++) {
        const Ctl *c = &ck->ctl[i];
        if (c->action != action || c->sx < 0 || c->sx > SCREEN_W || c->sy < 0 || c->sy > SCREEN_H) continue;
        *x = c->sx; *y = c->sy;
        return 1;
    }
    return 0;
}

int cockpit_test_no_ctls;

int cockpit_ctl_count(void)
{
    return g_type_drawn < 0 ? 0 : get(g_type_drawn)->nctl;
}

int cockpit_ctl_info(int i, int *action, int *kind, float *sx, float *sy, float *depth)
{
    if (g_type_drawn < 0) return 0;
    Cockpit *ck = get(g_type_drawn);
    if (i < 0 || i >= ck->nctl) return 0;
    const Ctl *c = &ck->ctl[i];
    *action = c->action; *kind = c->kind; *sx = c->sx; *sy = c->sy; *depth = c->sd;
    return 1;
}

void cockpit_pressed(int action)
{
    if (g_type_drawn < 0) return;
    Cockpit *ck = get(g_type_drawn);
    for (int i = 0; i < ck->nctl; i++)
        if (ck->ctl[i].action == action) ck->ctl[i].press = 1;
}

