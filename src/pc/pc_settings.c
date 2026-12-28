/* pc_settings.c - the PC's own settings, kept in pc.ini next to the save game.
 * (The game's own settings, shared with the Vita, stay in its save file as before.) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc.h"

PcSettings PC;

/* commands by bit number, to keep the lists below readable */
enum {
    C_GUN, C_RELEASE, C_WPN_NEXT, C_LOCK, C_ARM, C_GEAR, C_FLAPS_UP, C_FLAPS_DOWN, C_SPDBRK, C_AP,
    C_CANOPY, C_PARK, C_CAM, C_RADIO, C_NVG, C_EJECT, C_MAP, C_TIME, C_LOOK_CENTER, C_PAUSE, C_WING,
    C_WALK, C_THR_UP, C_THR_DOWN
};

void pc_stick_defaults(const char *name)
{
    for (int i = 0; i < PC_MAX_BTN; i++) PC.btn[i] = -1;
    snprintf(PC.stick_name, sizeof PC.stick_name, "%s", name ? name : "");
    PC.axis[PA_ROLL] = 0;
    PC.axis[PA_PITCH] = 1;
    PC.axis[PA_THROTTLE] = 2;
    PC.axis[PA_YAW] = 3;
    for (int i = 0; i < PA_COUNT; i++) PC.axis_inv[i] = 0;
    PC.axis_inv[PA_THROTTLE] = 1;   /* sticks report the lever pushed forward as -1 */
    PC.dead_pct[PA_ROLL] = PC.dead_pct[PA_PITCH] = 4;
    PC.dead_pct[PA_YAW] = 8;
    PC.dead_pct[PA_THROTTLE] = 2;
    PC.curve_pct[PA_ROLL] = PC.curve_pct[PA_PITCH] = 25;
    PC.curve_pct[PA_YAW] = 35;
    PC.curve_pct[PA_THROTTLE] = 0;
    PC.hat_look = 1;
    if (name && (strstr(name, "X52") || strstr(name, "x52"))) {
        /* X52 / X52 Pro as Windows reports it: X roll, Y pitch, Z throttle, Rz the twist */
        PC.axis[PA_YAW] = 5;
        PC.btn[0] = C_GUN;         /* trigger, first stage */
        PC.btn[14] = C_GUN;        /* trigger, pulled all the way */
        PC.btn[1] = C_RELEASE;     /* the red Fire button */
        PC.btn[2] = C_WPN_NEXT;    /* A */
        PC.btn[3] = C_LOCK;        /* B */
        PC.btn[4] = C_ARM;         /* C */
        PC.btn[5] = C_SPDBRK;      /* pinkie switch, held */
        PC.btn[6] = C_RADIO;       /* D on the throttle */
        PC.btn[7] = C_CAM;         /* E on the throttle */
        PC.btn[8] = C_GEAR;        /* T1 */
        PC.btn[9] = C_PARK;        /* T2 */
        PC.btn[10] = C_FLAPS_UP;   /* T3 */
        PC.btn[11] = C_FLAPS_DOWN; /* T4 */
        PC.btn[12] = C_AP;         /* T5 */
        PC.btn[13] = C_NVG;        /* T6 */
    } else {
        PC.btn[0] = C_GUN;
        PC.btn[1] = C_RELEASE;
        PC.btn[2] = C_WPN_NEXT;
        PC.btn[3] = C_LOCK;
        PC.btn[4] = C_ARM;
        PC.btn[5] = C_SPDBRK;
        PC.btn[6] = C_GEAR;
        PC.btn[7] = C_FLAPS_DOWN;
        PC.btn[8] = C_FLAPS_UP;
        PC.btn[9] = C_AP;
        PC.btn[10] = C_CAM;
        PC.btn[11] = C_PAUSE;
    }
}

void pc_settings_defaults(void)
{
    memset(&PC, 0, sizeof PC);
    PC.win_w = 1600;
    PC.win_h = 900;
    PC.fullscreen = 1;
    PC.vsync = 1;
    PC.render_pct = 100;
    PC.msaa = 4;
    PC.smooth_tex = 1;
    PC.retro = 0;
    PC.hud_pct = 100;
    PC.view_far = 1;
    PC.plane_hi = 1;
    pc_stick_defaults("");
}

static char g_path[1024];
static int g_existed;
int pc_settings_existed(void) { return g_existed; }

static const char *path(void)
{
    if (!g_path[0]) snprintf(g_path, sizeof g_path, "%spc.ini", plat_data_dir());
    return g_path;
}

#define INT_KEYS(X) X(win_w) X(win_h) X(fullscreen) X(vsync) X(render_pct) X(msaa) X(smooth_tex) X(retro) \
    X(hud_pct) X(view_far) X(plane_hi) X(hat_look)

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void pc_settings_load(void)
{
    pc_settings_defaults();
    FILE *f = fopen(path(), "r");
    g_existed = f != NULL;
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        int v = atoi(val);
#define READ_INT(k) if (!strcmp(key, #k)) PC.k = v;
        INT_KEYS(READ_INT)
#undef READ_INT
        if (!strcmp(key, "stick")) snprintf(PC.stick_name, sizeof PC.stick_name, "%s", val);
        for (int i = 0; i < PA_COUNT; i++) {
            char k[32];
            snprintf(k, sizeof k, "axis%d", i);
            if (!strcmp(key, k)) sscanf(val, "%d %d %d %d", &PC.axis[i], &PC.axis_inv[i], &PC.dead_pct[i], &PC.curve_pct[i]);
        }
        if (!strcmp(key, "buttons")) {
            /* every button's command in order, -1 = nothing */
            char *p = val;
            for (int b = 0; b < PC_MAX_BTN; b++) {
                char *end;
                long c = strtol(p, &end, 10);
                if (end == p) break;
                PC.btn[b] = (signed char)clampi((int)c, -1, EXT_COUNT - 1);
                p = end;
            }
        }
    }
    fclose(f);
    PC.render_pct = clampi(PC.render_pct, 50, 200);
    PC.hud_pct = clampi(PC.hud_pct, 60, 140);
    PC.win_w = clampi(PC.win_w, 640, 7680);
    PC.win_h = clampi(PC.win_h, 360, 4320);
    for (int i = 0; i < PA_COUNT; i++) {
        PC.axis[i] = clampi(PC.axis[i], -1, PC_MAX_AXES - 1);
        PC.dead_pct[i] = clampi(PC.dead_pct[i], 0, 40);
        PC.curve_pct[i] = clampi(PC.curve_pct[i], 0, 100);
    }
}

void pc_settings_save(void)
{
    plat_make_data_dir();
    FILE *f = fopen(path(), "w");
    if (!f) return;
    fprintf(f, "# Warthog PC settings (the game's own settings are in its save)\n");
#define WRITE_INT(k) fprintf(f, #k "=%d\n", PC.k);
    INT_KEYS(WRITE_INT)
#undef WRITE_INT
    fprintf(f, "stick=%s\n", PC.stick_name);
    for (int i = 0; i < PA_COUNT; i++)
        fprintf(f, "axis%d=%d %d %d %d\n", i, PC.axis[i], PC.axis_inv[i], PC.dead_pct[i], PC.curve_pct[i]);
    fprintf(f, "buttons=");
    for (int i = 0; i < PC_MAX_BTN; i++) fprintf(f, "%d%s", PC.btn[i], i + 1 < PC_MAX_BTN ? " " : "\n");
    fclose(f);
}
