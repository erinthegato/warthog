/* platform.h - the small layer between the game and the machine it runs on.
 * plat_vita.c implements it on the PS Vita (vita2d), tests/plat_soft.c implements it
 * on a normal computer for automatic tests (draws into an image file). */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>

#ifdef WARTHOG_PC
/* the PC can make the HUD and menus smaller by giving them a bigger screen to lay out on
   (960x544 at 100 %, 1200x680 at 80 %) */
extern int g_screen_w, g_screen_h;
#define SCREEN_W g_screen_w
#define SCREEN_H g_screen_h
void pc_menu_open(int page);   /* the PC's own settings: 0 display, 1 flight stick and gamepad */
#else
#define SCREEN_W 960
#define SCREEN_H 544
#endif

typedef uint32_t u32;

/* colours are stored the way vita2d wants them: 0xAABBGGRR */
#define RGBA(r, g, b, a) ((u32)((((u32)(a) & 255u) << 24) | (((u32)(b) & 255u) << 16) | (((u32)(g) & 255u) << 8) | ((u32)(r) & 255u)))
#define RGB(r, g, b) RGBA(r, g, b, 255)
#define COL_R(c) ((int)((c) & 255u))
#define COL_G(c) ((int)(((c) >> 8) & 255u))
#define COL_B(c) ((int)(((c) >> 16) & 255u))
#define COL_A(c) ((int)(((c) >> 24) & 255u))

/* buttons */
enum {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L = 1 << 8, BTN_R = 1 << 9, BTN_START = 1 << 10, BTN_SELECT = 1 << 11
};

typedef struct {
    unsigned held;      /* buttons held down now */
    unsigned pressed;   /* buttons that went down this frame */
    float lx, ly;       /* left stick, -1..1 (up is negative y) */
    float rx, ry;       /* right stick */
    int touching;       /* finger on the front screen */
    int tapped;         /* finger went down this frame */
    float tx, ty;       /* touch position in screen pixels */
    float pinch;        /* two fingers pinching on the rear touchpad (the mouse wheel on the PC): how much
                           further apart they are than last frame (1.1 = 10 % wider), 0 when nobody pinches */
    /* ---- the PC only (plat_pc.c): a flight stick such as the X52, and the keyboard's flying keys.
     * The Vita leaves all of these at 0. ---- */
    int ext_axes;               /* which of the stick's own axes are in use: EXT_AX_* */
    float ext_pitch, ext_roll;  /* -1..1, like ly and lx (pull back is +) */
    float ext_yaw;              /* -1..1, + is right rudder (the X52's twist) */
    float ext_throttle;         /* 0..1, the throttle lever */
    unsigned ext_held, ext_pressed; /* EXT_* commands held down now, and those that started this frame */
} Input;

enum { EXT_AX_STICK = 1, EXT_AX_RUDDER = 2, EXT_AX_THROTTLE = 4 };
/* commands a stick button or a key can be given (the PC's controls screen lists them in this order) */
enum {
    EXT_GUN = 1u << 0,        /* the gun (held); on the ground or with master arm off: wheel brakes */
    EXT_RELEASE = 1u << 1,    /* release the picked weapon */
    EXT_WPN_NEXT = 1u << 2,
    EXT_LOCK = 1u << 3,       /* lock the next target */
    EXT_ARM = 1u << 4,        /* master arm on/off */
    EXT_GEAR = 1u << 5,
    EXT_FLAPS_UP = 1u << 6,
    EXT_FLAPS_DOWN = 1u << 7,
    EXT_SPDBRK = 1u << 8,     /* speed brakes (held); on the ground the wheel brakes */
    EXT_AP = 1u << 9,
    EXT_CANOPY = 1u << 10,
    EXT_PARK = 1u << 11,
    EXT_CAM = 1u << 12,
    EXT_RADIO = 1u << 13,
    EXT_NVG = 1u << 14,
    EXT_EJECT = 1u << 15,
    EXT_MAP = 1u << 16,
    EXT_TIME = 1u << 17,      /* time faster */
    EXT_LOOK_CENTER = 1u << 18,
    EXT_PAUSE = 1u << 19,
    EXT_WING = 1u << 20,      /* wingman: attack / rejoin */
    EXT_WALK = 1u << 21,
    EXT_THR_UP = 1u << 22,    /* throttle forward (held) */
    EXT_THR_DOWN = 1u << 23
};
#define EXT_COUNT 24

/* drawing: everything is made of flat-coloured triangles plus text */
void gfx_begin(u32 clear_color);
void gfx_end(void);
void gfx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c);
void gfx_tri3(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2);
/* text: (x, y) is the top-left corner, size is roughly the letter height in pixels */
void gfx_text(float x, float y, float size, u32 color, const char *s);
float gfx_text_width(float size, const char *s);

/* show the 3D picture: 480x272 pixels of 15-bit colour (see r3d.h), stretched over the whole screen.
 * Call it first in the frame, before any other drawing. */
void gfx_image(const uint16_t *pix, int w, int h);

/* run fn(0) .. fn(count-1), spread over the CPU cores, and wait for all of them */
void plat_parallel(int count, void (*fn)(int index, void *user), void *user);
/* the same, but returns at once: the other cores work while this one goes on.
   plat_parallel_wait helps with what is left and returns when all of it is done.
   Only one job at a time: wait before starting the next. */
void plat_parallel_start(int count, void (*fn)(int index, void *user), void *user);
void plat_parallel_wait(void);
int plat_cores(void);
/* run fn(user) on a thread of its own, for slow loading that should not hold up the screen.
   The test build runs it at once, so the pictures come out the same every time. */
void plat_thread(void (*fn)(void *), void *user);
/* a clock in seconds, for measuring how long a frame's work takes */
double plat_seconds(void);
/* 0 = skip drawing this frame (the automatic test runs faster that way); the Vita always draws */
int plat_want_picture(void);

/* files go here (ends with a slash) */
const char *plat_data_dir(void);
void plat_make_data_dir(void);
/* where the game's own files (the snd folder) are, ends with a slash */
const char *plat_asset_dir(void);
/* sound: the mixer runs on its own thread, these keep it from reading half-changed values */
void plat_audio_lock(void);
void plat_audio_unlock(void);
/* memory, in bytes (-1 = can't tell here): free system memory, free graphics memory (CDRAM),
   free physically joined memory, and the game's own heap (in use, its biggest so far, its size) */
typedef struct { long long free_user, free_cdram, free_phycont, heap_used, heap_peak, heap_size; } PlatMem;
void plat_memory(PlatMem *m);
/* crash dumps the Vita has written (the .psp2dmp files in ux0:data): how many, and the newest one's name
   and date in newest (may be NULL) */
int plat_crash_dumps(char *newest, int n);
/* the platform's last word on the 3D drawing options, after the game set them from its Settings
   (the PC turns the Vita's pixel snapping off, since it draws at the screen's full size) */
void plat_render_options(void);

/* ---- shape helpers (gfx.c), built from gfx_tri ---- */
void gfx_rect(float x, float y, float w, float h, u32 c);
void gfx_rect_vgrad(float x, float y, float w, float h, u32 top, u32 bottom);
void gfx_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, u32 c);
void gfx_poly(const float *xy, int n, u32 c);          /* convex polygon, n points */
void gfx_line(float x0, float y0, float x1, float y1, float w, u32 c);
void gfx_circle(float x, float y, float r, u32 c);
void gfx_ellipse(float x, float y, float rx, float ry, float ang, u32 c);
void gfx_ring(float x, float y, float r, float w, u32 c);
void gfx_frame(float x, float y, float w, float h, float t, u32 c); /* rectangle outline */
void gfx_text_c(float cx, float y, float size, u32 color, const char *s); /* centred */
void gfx_text_r(float rx, float y, float size, u32 color, const char *s); /* right aligned */
void gfx_panel(float x, float y, float w, float h);   /* dark see-through box with a border */

u32 col_lerp(u32 a, u32 b, float t);
u32 col_mul(u32 c, float r, float g, float b);
u32 col_alpha(u32 c, int a);

#endif
