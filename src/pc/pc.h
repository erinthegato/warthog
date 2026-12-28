/* pc.h - things only the PC version has: its own settings (screen, picture quality, flight stick),
 * shared by plat_pc.c (window, keys, sound), r3d_gl.c (3D on the graphics card) and hotas.c (the stick). */
#ifndef PC_H
#define PC_H

#include "platform.h"

#define PC_MAX_BTN 64
#define PC_MAX_AXES 12

/* the stick's axes the game uses */
enum { PA_ROLL, PA_PITCH, PA_YAW, PA_THROTTLE, PA_COUNT };

typedef struct {
    /* screen */
    int win_w, win_h;      /* window size when not full screen */
    int fullscreen;        /* 0 window, 1 full screen at the desktop's size */
    int vsync;             /* 0/1 */
    int render_pct;        /* 3D picture size, % of the screen's pixels across: 50..200 (over 100 = smoother edges) */
    int msaa;              /* smooth edges: 0, 2, 4 or 8 samples */
    int smooth_tex;        /* 1 = smooth textures, 0 = blocky like the Vita */
    int retro;             /* 1 = the Vita's PS1 look (wobble, snapping, dither) at low resolution */
    int hud_pct;           /* size of the HUD, buttons and menus: 60..140 % */
    int view_far;          /* 1 = see further than the Vita can (PC only) */
    int plane_hi;          /* 1 = the PC's finer A-10 close by, 0 = the Vita's low-poly one */
    /* flight stick: which axis does what (-1 = none), turned round, dead zone and curve in % */
    int axis[PA_COUNT];
    int axis_inv[PA_COUNT];
    int dead_pct[PA_COUNT];
    int curve_pct[PA_COUNT];   /* 0 = straight, 100 = very soft round the middle */
    signed char btn[PC_MAX_BTN];   /* for each stick button the command it gives (bit number of EXT_*), -1 none */
    int hat_look;          /* 1 = the stick's first hat looks around */
    char stick_name[64];   /* the stick these were made for */
    int integrated;        /* not saved: 1 = the graphics are built into the processor (most laptops) */
} PcSettings;

extern PcSettings PC;

void pc_settings_defaults(void);
void pc_stick_defaults(const char *name);   /* button and axis defaults for this stick (X52 or any other) */
void pc_settings_load(void);
void pc_settings_save(void);
int pc_settings_existed(void);   /* 0 = first run: no pc.ini yet */
void pc_apply_hud(void);   /* sets the game's screen size from PC.hud_pct */

/* window size in pixels, and where the game's 960x544 screen sits in it */
extern int pc_win_w, pc_win_h;
extern float pc_view_x, pc_view_y, pc_view_w, pc_view_h;

/* r3d_gl.c */
int r3dgl_init(void);          /* after the window's OpenGL is made; 0 if it can't draw */
const char *r3dgl_info(void);   /* the graphics card's name and the OpenGL version */
int r3dgl_integrated(void);   /* 1 = graphics built into the processor (Intel, AMD Radeon Graphics...) */

/* hotas.c: flight sticks */
void hotas_init(void);
void hotas_event(const void *sdl_event);         /* SDL_Event: sticks plugged in or out */
void hotas_read(Input *in);                      /* adds the stick to this frame's input */
int hotas_count(void);                            /* sticks plugged in */
const char *hotas_name(void);                     /* the one in use, or "" */
int hotas_axes(void), hotas_buttons(void), hotas_hats(void);
float hotas_axis_raw(int i);                     /* -1..1 as the stick reports it */
int hotas_button_raw(int i);
int hotas_hat_raw(int i);                        /* SDL_HAT_* bits */
const char *ext_cmd_name(int bit);                /* "Gun", "Gear" ... */
float pc_axis_value(int which);                   /* PA_*: after turning round, dead zone and curve */

/* plat_pc.c: changes the settings menu makes */
void pc_set_fullscreen(int on);
void pc_set_window_size(int w, int h);
void pc_set_vsync(int on);
extern float pc_fps;            /* frames a second, smoothed */

/* pc_menu.c: the PC settings screens (display, flight stick, stick buttons) drawn over the game */
int pc_menu_active(void);
void pc_menu_input(const Input *in);
void pc_menu_draw(void);

/* font.c */
int font_init(void);
void font_draw(float x, float y, float size, u32 color, const char *s);
float font_width(float size, const char *s);

#endif
