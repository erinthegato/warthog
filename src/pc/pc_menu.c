/* pc_menu.c - the PC's own settings, drawn over the game:
 *   page 0  Display: full screen, window size, v-sync, 3D sharpness, smooth edges, textures, look, HUD size
 *   page 1  Flight stick: which axis does what (with live bars), turned round, dead zones, softness
 *   page 2  Stick buttons: press a button on the stick to give it a job
 * Opened from Settings (PC display / Flight stick and gamepad) or with F10. Everything is saved to pc.ini
 * when the screen closes. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc.h"
#include "game.h"
#include "audio.h"

#define C_TEXT RGB(235, 240, 245)
#define C_DIM RGBA(190, 205, 220, 200)
#define C_ACC RGB(140, 210, 255)
#define C_SEL RGBA(80, 160, 230, 120)
#define C_GOOD RGB(120, 230, 140)

static int g_open, g_page, g_cur, g_wait_cmd = -1;   /* g_wait_cmd: waiting for a stick button for this job */
static float g_hold;
static unsigned char g_prev_raw[PC_MAX_BTN];

int pc_menu_active(void) { return g_open; }

void pc_menu_open(int page)
{
    g_open = 1;
    g_page = page < 0 || page > 2 ? 0 : page;
    g_cur = 0;
    g_wait_cmd = -1;
    for (int i = 0; i < PC_MAX_BTN; i++) g_prev_raw[i] = (unsigned char)hotas_button_raw(i);
}

static void close_menu(void)
{
    g_open = 0;
    pc_settings_save();
}

/* ---------------------------------------------------------------- the rows of each page */
enum { D_SCREEN, D_SIZE, D_VSYNC, D_SHARP, D_MSAA, D_TEX, D_LOOK, D_MODEL, D_HUD, D_BACK, D_ROWS };
enum { S_RESET, S_ROLL, S_PITCH, S_YAW, S_THR, S_DEAD, S_CURVE, S_RDEAD, S_RCURVE, S_HAT, S_BUTTONS, S_BACK, S_ROWS };
#define B_ROWS (EXT_COUNT + 1)

static const int SIZES[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
#define N_SIZES ((int)(sizeof SIZES / sizeof SIZES[0]))
static const int SHARP[] = {50, 67, 75, 85, 100, 125, 150, 200};
#define N_SHARP ((int)(sizeof SHARP / sizeof SHARP[0]))

static int rows(void) { return g_page == 0 ? D_ROWS : g_page == 1 ? S_ROWS : B_ROWS; }

static int step_in(const int *list, int n, int v, int dir)
{
    int best = 0;
    for (int i = 0; i < n; i++) if (abs(list[i] - v) < abs(list[best] - v)) best = i;
    best += dir;
    return list[best < 0 ? 0 : best >= n ? n - 1 : best];
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void change_display(int row, int dir)
{
    switch (row) {
    case D_SCREEN: pc_set_fullscreen(!PC.fullscreen); break;
    case D_SIZE: {
        int k = 0;
        for (int i = 0; i < N_SIZES; i++) if (SIZES[i][0] == PC.win_w) k = i;
        k = (k + dir + N_SIZES) % N_SIZES;
        pc_set_window_size(SIZES[k][0], SIZES[k][1]);
        break;
    }
    case D_VSYNC: pc_set_vsync(!PC.vsync); break;
    case D_SHARP: PC.render_pct = step_in(SHARP, N_SHARP, PC.render_pct, dir); break;
    case D_MSAA: {
        static const int M[] = {0, 2, 4, 8};
        int k = 0;
        for (int i = 0; i < 4; i++) if (M[i] == PC.msaa) k = i;
        PC.msaa = M[(k + dir + 4) % 4];
        break;
    }
    case D_TEX: PC.smooth_tex = !PC.smooth_tex; break;
    case D_LOOK: PC.retro = !PC.retro; break;
    case D_MODEL: PC.plane_hi = !PC.plane_hi; break;
    case D_HUD: PC.hud_pct = clampi(PC.hud_pct + dir * 5, 60, 110); pc_apply_hud(); break;
    case D_BACK: close_menu(); break;
    }
}

static int axis_of_row(int row) { return row == S_ROLL ? PA_ROLL : row == S_PITCH ? PA_PITCH : row == S_YAW ? PA_YAW : PA_THROTTLE; }

static void change_stick(int row, int dir, int enter)
{
    switch (row) {
    case S_RESET: if (enter) { pc_stick_defaults(hotas_name()); audio_play(SND_CLICK_BUTTON, 0.6f, 1.3f); } break;
    case S_ROLL: case S_PITCH: case S_YAW: case S_THR: {
        int a = axis_of_row(row);
        if (enter) PC.axis_inv[a] = !PC.axis_inv[a];   /* Enter or a click turns it round */
        else {
            int n = hotas_axes() > 0 ? hotas_axes() : 8;
            PC.axis[a] = PC.axis[a] + dir;
            if (PC.axis[a] < -1) PC.axis[a] = n - 1;
            if (PC.axis[a] >= n) PC.axis[a] = -1;
        }
        break;
    }
    case S_DEAD: PC.dead_pct[PA_ROLL] = PC.dead_pct[PA_PITCH] = clampi(PC.dead_pct[PA_ROLL] + dir * (enter ? 1 : 1), 0, 30); break;
    case S_CURVE: PC.curve_pct[PA_ROLL] = PC.curve_pct[PA_PITCH] = clampi(PC.curve_pct[PA_ROLL] + dir * 5, 0, 100); break;
    case S_RDEAD: PC.dead_pct[PA_YAW] = clampi(PC.dead_pct[PA_YAW] + dir, 0, 40); break;
    case S_RCURVE: PC.curve_pct[PA_YAW] = clampi(PC.curve_pct[PA_YAW] + dir * 5, 0, 100); break;
    case S_HAT: PC.hat_look = !PC.hat_look; break;
    case S_BUTTONS: if (enter) { g_page = 2; g_cur = 0; } break;
    case S_BACK: if (enter) close_menu(); break;
    }
}

static void buttons_of(int cmd, char *out, int cap)
{
    out[0] = 0;
    int n = 0;
    for (int b = 0; b < PC_MAX_BTN; b++) {
        if (PC.btn[b] != cmd) continue;
        char t[12];
        snprintf(t, sizeof t, "%s%d", n ? ", " : "", b + 1);
        if ((int)(strlen(out) + strlen(t)) < cap - 1) strcat(out, t);
        n++;
    }
    if (!n) snprintf(out, cap, "-");
}

/* ---------------------------------------------------------------- layout */
#define PANEL_W 780.0f
static float panel_x(void) { return SCREEN_W / 2 - PANEL_W / 2; }
static float row_h(void) { return g_page == 2 ? fminf(17.0f, (SCREEN_H - 150) / (float)B_ROWS) : g_page == 1 ? 29.0f : 34.0f; }
static float row_y0(void) { return g_page == 0 ? 96.0f : 88.0f; }

void pc_menu_input(const Input *in)
{
    if (!g_open) return;
    int n = rows();
    if (g_cur < 0 || g_cur >= n) g_cur = 0;

    /* waiting for a stick button to give a job to */
    if (g_wait_cmd >= 0) {
        for (int b = 0; b < PC_MAX_BTN && b < hotas_buttons(); b++) {
            int now = hotas_button_raw(b);
            if (now && !g_prev_raw[b]) {
                PC.btn[b] = (signed char)g_wait_cmd;
                g_wait_cmd = -1;
                audio_play(SND_CLICK_BUTTON, 0.6f, 1.3f);
                break;
            }
        }
        for (int b = 0; b < PC_MAX_BTN; b++) g_prev_raw[b] = (unsigned char)hotas_button_raw(b);
        if (g_wait_cmd >= 0) {
            if (in->pressed & BTN_START) g_wait_cmd = -1;   /* Esc: leave it as it was */
            else if (in->pressed & BTN_CIRCLE) {           /* Backspace: no button does it */
                for (int b = 0; b < PC_MAX_BTN; b++) if (PC.btn[b] == g_wait_cmd) PC.btn[b] = -1;
                g_wait_cmd = -1;
            }
        }
        return;
    }
    for (int b = 0; b < PC_MAX_BTN; b++) g_prev_raw[b] = (unsigned char)hotas_button_raw(b);

    int before = g_cur;
    if (in->pressed & BTN_UP) g_cur--;
    if (in->pressed & BTN_DOWN) g_cur++;
    if (fabsf(in->ly) > 0.6f) {
        g_hold += 1 / 60.0f;
        if (g_hold > 0.18f) { g_cur += in->ly < 0 ? -1 : 1; g_hold = 0; }
    } else g_hold = 0.2f;
    if (g_cur < 0) g_cur = n - 1;
    if (g_cur >= n) g_cur = 0;
    if (g_cur != before) audio_play(SND_CLICK_BUTTON, 0.4f, 1.0f);

    int dir = (in->pressed & BTN_RIGHT) ? 1 : (in->pressed & BTN_LEFT) ? -1 : 0;
    int enter = (in->pressed & BTN_CROSS) != 0;
    /* a click picks the row; a click on the left half of its value goes down, the right half goes up */
    if (in->tapped) {
        float y0 = row_y0(), rh = row_h();
        int r = (int)floorf((in->ty - y0) / rh);
        if (in->tx > panel_x() && in->tx < panel_x() + PANEL_W && r >= 0 && r < n) {
            g_cur = r;
            float vx = panel_x() + PANEL_W * 0.55f;
            if (g_page == 0 || (g_page == 1 && r >= S_DEAD && r <= S_HAT)) {
                if (in->tx > vx) dir = in->tx < vx + PANEL_W * 0.2f ? -1 : 1;
                else dir = 1;
            } else enter = 1;
        } else if (in->ty > SCREEN_H - 40) {
            enter = 0; dir = 0;
            if (g_page == 2) { g_page = 1; g_cur = S_BUTTONS; } else close_menu();
            return;
        }
    }
    if (in->pressed & (BTN_CIRCLE | BTN_START)) {
        audio_play(SND_CLICK_BUTTON, 0.5f, 0.9f);
        if (g_page == 2) { g_page = 1; g_cur = S_BUTTONS; } else close_menu();
        return;
    }
    if (!dir && !enter) return;
    audio_play(SND_CLICK_BUTTON, 0.5f, 1.1f);
    if (g_page == 0) change_display(g_cur, dir ? dir : 1);
    else if (g_page == 1) change_stick(g_cur, dir, enter);
    else {
        if (g_cur == EXT_COUNT) { if (enter) { g_page = 1; g_cur = S_BUTTONS; } }
        else if (enter) g_wait_cmd = g_cur;
    }
}

/* ---------------------------------------------------------------- drawing */
static void row_bg(int r, float y, float h)
{
    if (r == g_cur) gfx_rect(panel_x() + 10, y, PANEL_W - 20, h - 2, C_SEL);
}

static void value_text(float y, float rh, const char *v, int live)
{
    float x = panel_x() + PANEL_W * 0.55f;
    gfx_text(x, y + rh / 2 - 9, 17, live ? C_ACC : C_TEXT, v);
}

static void draw_display(void)
{
    static const char *names[D_ROWS] = {"Screen", "Window size", "V-sync", "3D sharpness", "Smooth edges",
                                        "Textures", "Look", "Plane detail", "HUD and menu size", "Back"};
    float y0 = row_y0(), rh = row_h(), x = panel_x() + 30;
    char v[96];
    for (int r = 0; r < D_ROWS; r++) {
        float y = y0 + r * rh;
        row_bg(r, y, rh);
        gfx_text(x, y + rh / 2 - 9, 18, C_TEXT, names[r]);
        v[0] = 0;
        switch (r) {
        case D_SCREEN: snprintf(v, sizeof v, "%s", PC.fullscreen ? "Full screen" : "Window"); break;
        case D_SIZE: snprintf(v, sizeof v, PC.fullscreen ? "%dx%d (in a window)" : "%dx%d", PC.win_w, PC.win_h); break;
        case D_VSYNC: snprintf(v, sizeof v, "%s", PC.vsync ? "On (no tearing)" : "Off"); break;
        case D_SHARP: snprintf(v, sizeof v, "%d %%%s", PC.render_pct, PC.render_pct == 100 ? " (screen's own pixels)" : ""); break;
        case D_MSAA: if (PC.msaa) snprintf(v, sizeof v, "%dx", PC.msaa); else snprintf(v, sizeof v, "Off"); break;
        case D_TEX: snprintf(v, sizeof v, "%s", PC.smooth_tex ? "Smooth" : "Blocky, like the Vita"); break;
        case D_LOOK: snprintf(v, sizeof v, "%s", PC.retro ? "Vita (PS1 wobble, low resolution)" : "Sharp"); break;
        case D_MODEL: snprintf(v, sizeof v, "%s", PC.plane_hi ? "High (rounder A-10, gun barrels)" : "Vita's low-poly A-10"); break;
        case D_HUD: snprintf(v, sizeof v, "%d %%", PC.hud_pct); break;
        }
        if (v[0]) {
            value_text(y, rh, v, 0);
            gfx_text_r(panel_x() + PANEL_W - 24, y + rh / 2 - 9, 17, C_DIM, "< >");
        }
    }
    float y = y0 + D_ROWS * rh + 10;
    char info[200];
    snprintf(info, sizeof info, "%s", r3dgl_info());
    gfx_text(x, y, 13, C_DIM, info);
    snprintf(info, sizeof info, "%.0f frames a second%s", pc_fps,
             PC.integrated ? "   Built-in laptop graphics: the 3D is kept to 1920x1080 or less at 100 % and under" : "");
    gfx_text(x, y + 18, 13, C_DIM, info);
}

static void bar(float x, float y, float w, float v, int from_zero)
{
    gfx_rect(x, y, w, 8, RGBA(255, 255, 255, 40));
    if (from_zero) gfx_rect(x, y, w * fmaxf(0, fminf(1, v)), 8, C_GOOD);
    else {
        float c = x + w / 2, e = c + w / 2 * fmaxf(-1, fminf(1, v));
        gfx_rect(fminf(c, e), y, fabsf(e - c) + 1, 8, C_GOOD);
        gfx_rect(c - 1, y - 2, 2, 12, C_DIM);
    }
}

static void draw_stick(void)
{
    static const char *names[S_ROWS] = {"Reset buttons and axes", "Roll (stick left / right)", "Pitch (stick back / forward)",
                                        "Rudder (twist)", "Throttle (lever)", "Stick dead zone", "Stick softness",
                                        "Rudder dead zone", "Rudder softness", "Hat 1 looks around", "Stick buttons...", "Back"};
    float y0 = row_y0(), rh = row_h(), x = panel_x() + 30;
    char v[96];
    const char *nm = hotas_name();
    gfx_text_c(SCREEN_W / 2, 60, 15, nm[0] ? C_ACC : C_DIM, nm[0] ? nm : "No flight stick found. Plug it in any time (gamepads work without setting up).");
    for (int r = 0; r < S_ROWS; r++) {
        float y = y0 + r * rh;
        row_bg(r, y, rh);
        gfx_text(x, y + rh / 2 - 9, 18, C_TEXT, names[r]);
        v[0] = 0;
        switch (r) {
        case S_RESET: snprintf(v, sizeof v, "%s", strstr(nm, "X52") ? "X52 layout (Enter)" : "plain layout (Enter)"); break;
        case S_ROLL: case S_PITCH: case S_YAW: case S_THR: {
            int a = axis_of_row(r);
            if (PC.axis[a] < 0) snprintf(v, sizeof v, "none");
            else snprintf(v, sizeof v, "axis %d%s", PC.axis[a] + 1, PC.axis_inv[a] ? ", turned round" : "");
            bar(panel_x() + PANEL_W - 190, y + rh / 2 - 4, 160, pc_axis_value(a), a == PA_THROTTLE);
            break;
        }
        case S_DEAD: snprintf(v, sizeof v, "%d %%", PC.dead_pct[PA_ROLL]); break;
        case S_CURVE: snprintf(v, sizeof v, "%d %%", PC.curve_pct[PA_ROLL]); break;
        case S_RDEAD: snprintf(v, sizeof v, "%d %%", PC.dead_pct[PA_YAW]); break;
        case S_RCURVE: snprintf(v, sizeof v, "%d %%", PC.curve_pct[PA_YAW]); break;
        case S_HAT: snprintf(v, sizeof v, "%s", PC.hat_look ? "On" : "Off"); break;
        }
        if (v[0]) value_text(y, rh, v, 0);
    }
    /* what the stick is doing right now */
    float y = y0 + S_ROWS * rh + 4;
    char held[160] = "Buttons held:";
    int any = 0;
    for (int b = 0; b < hotas_buttons() && b < PC_MAX_BTN; b++)
        if (hotas_button_raw(b)) {
            char t[8];
            snprintf(t, sizeof t, " %d", b + 1);
            if (strlen(held) + strlen(t) < sizeof held - 1) strcat(held, t);
            any = 1;
        }
    if (!any) strcat(held, " none");
    gfx_text(x, y, 14, C_DIM, held);
    char axes[200] = "Axes:";
    for (int i = 0; i < hotas_axes() && i < 8; i++) {
        char t[20];
        snprintf(t, sizeof t, "  %d: %+.2f", i + 1, hotas_axis_raw(i));
        strcat(axes, t);
    }
    gfx_text(x, y + 17, 14, C_DIM, axes);
}

static void draw_buttons(void)
{
    float y0 = row_y0(), rh = row_h(), x = panel_x() + 30;
    char v[64];
    gfx_text_c(SCREEN_W / 2, 62, 15, C_DIM, "Pick a job, press Enter, then press the stick button for it");
    for (int r = 0; r < B_ROWS; r++) {
        float y = y0 + r * rh;
        row_bg(r, y, rh);
        float size = rh * 0.82f;
        if (r == EXT_COUNT) { gfx_text(x, y + 1, size, C_TEXT, "Back"); continue; }
        gfx_text(x, y + 1, size, C_TEXT, ext_cmd_name(r));
        if (g_wait_cmd == r) snprintf(v, sizeof v, "press a stick button...");
        else { char b[48]; buttons_of(r, b, sizeof b); snprintf(v, sizeof v, "button %s", b); }
        gfx_text(panel_x() + PANEL_W * 0.6f, y + 1, size, g_wait_cmd == r ? C_ACC : C_TEXT, v);
    }
}

void pc_menu_draw(void)
{
    if (!g_open) return;
    static const char *titles[3] = {"PC display", "Flight stick", "Stick buttons"};
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 150));
    gfx_rect(panel_x(), 14, PANEL_W, SCREEN_H - 28, RGBA(8, 13, 22, 240));
    gfx_panel(panel_x(), 14, PANEL_W, SCREEN_H - 28);
    gfx_text_c(SCREEN_W / 2, 26, 26, C_TEXT, titles[g_page]);
    if (g_page == 0) draw_display();
    else if (g_page == 1) draw_stick();
    else draw_buttons();
    const char *help = g_wait_cmd >= 0 ? "Press a stick button   Esc: leave it   Backspace: no button for this"
                     : g_page == 0 ? "up/down: choose   left/right or click: change   Esc: back"
                     : g_page == 1 ? "left/right: change   Enter on an axis: turn it round   Esc: back"
                                   : "Enter: give a button   Esc: back";
    gfx_text_c(SCREEN_W / 2, SCREEN_H - 34, 14, C_DIM, help);
}
