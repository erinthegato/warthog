/* cockpit.h - the 3D cockpits: instruments that move, and switches, knobs, buttons and levers
 * that can be touched and animate when used (by touch or by the buttons) */
#ifndef COCKPIT_H
#define COCKPIT_H

#include "sim.h"
#include "mesh.h"
#include "panels.h"

/* things a control (or a button on the pad) can do */
enum {
    ACT_NONE, ACT_THROTTLE, ACT_FLAPS, ACT_GEAR, ACT_PARK, ACT_ENGINE,
    ACT_LT_NAV, ACT_LT_BCN, ACT_LT_STROBE, ACT_LT_LAND,
    ACT_AP, ACT_AP_NAV, ACT_HDG, ACT_ALT, ACT_SPD,
    ACT_APU, ACT_PUMP_L, ACT_PUMP_R, ACT_START_L, ACT_START_R, ACT_CUT_L, ACT_CUT_R, ACT_CANOPY,
    /* added in v0.25 */
    ACT_LT_TAXI, ACT_LT_CKPT,          /* taxi light, cockpit lights knob */
    ACT_EXT_FEED, ACT_XFEED, ACT_BINGO, /* fuel panel */
    ACT_MCAUTION,                      /* master caution light: press to reset */
    ACT_MFD_L, ACT_MFD_R,              /* tap a side screen to zoom it */
    ACT_MFD_OSB,                       /* a button round the zoomed screen (delta = which, 0..19) */
    ACT_WPN_NEXT, ACT_MASTER_ARM,      /* from the weapons page */
    ACT_EJECT,                         /* the yellow handle on the seat: pull it twice to eject */
    /* added in v0.61: the full cockpit */
    ACT_LASER,                         /* armament panel: laser arm */
    ACT_FLARE,                         /* countermeasures panel: drop a pair of flares now */
    ACT_TOTRIM,                        /* take-off trim button */
    /* added in v0.65 */
    ACT_CDU,                           /* tap the CDU (centre pedestal) to bring it up big */
    ACT_CDU_KEY,                       /* a CDU key (delta = which, CDU_KEY_* of cdu.h) */
    ACT_HOOK,                          /* the F/A-18E's tailhook handle */
    ACT_LAUNCH,                        /* fire the carrier's catapult (full power first) */
    ACT_LAD,                           /* the F/A-18E's big centre screen (delta = which half): next page */
    /* the B-1B Lancer */
    ACT_B1_SWEEP,                      /* swing wing sweep lever: 15..67.5 degrees */
    ACT_B1_BAY,                        /* weapon bay doors: open or closed */
    ACT_B1_CPFLY,                      /* the copilot's panel: hand him flight control, or take it back */
    ACT_B1_CPFIND,                     /* the copilot finds and marks ground targets */
    ACT_B1_CPMARK,                     /* the copilot marks the target in your view */
    ACT_PANEL0,                        /* ACT_PANEL0 + SW_...: a switch, knob or handle of panels.h */
    ACT_COUNT = ACT_PANEL0 + SW_COUNT
};

typedef struct {
    int metric;              /* 0 knots and feet, 1 km/h and metres */
    int has_dest;
    double dest_x, dest_z;
    char dest_code[5];
    float tc;                /* time compression */
    float daylight;          /* 0 night .. 1 day */
    int autostart;           /* the auto start is running */
    int master_caution;      /* the master caution light is on */
    int armed;               /* master arm */
} CockpitInfo;

/* the caution panel's lights (one bit each) */
enum {
    CAU_L_ENG, CAU_R_ENG, CAU_L_PUMP, CAU_R_PUMP, CAU_FUEL_LOW, CAU_BINGO, CAU_EXT_OFF,
    CAU_L_HYD, CAU_R_HYD, CAU_GEAR, CAU_SPD_BRK, CAU_PARK, CAU_CANOPY, CAU_APU, CAU_DAMAGE,
    CAU_COUNT
};
/* which caution lights are lit now */
unsigned cockpit_cautions(const Aircraft *a);

/* the two side screens (MFCDs): pages, zoom and the 20 buttons round a zoomed screen */
enum { PG_TAD, PG_WPN, PG_ENG, PG_TGP, PG_CDU, PG_COUNT };
#define ZOOM_CDU 2                       /* cockpit_mfd_zoom(ZOOM_CDU): the CDU instead of a screen */
void cockpit_lad_next(int half);         /* the F/A-18E's centre screen: that half's next page */
void cockpit_mfd_zoom(int side);         /* 0 left, 1 right, ZOOM_CDU the CDU, -1 close */
int cockpit_mfd_zoomed(void);            /* which is zoomed, or -1 */
/* the zoomed screen is the pod's, showing its live picture (a Maverick or a GBU-12 picked):
 * the 3D view is then drawn from the pod, and the picture fills this square of the screen */
int cockpit_tgp_live(float *x, float *y, float *w);
int cockpit_mfd_page(int side);
/* a tap while zoomed: returns ACT_MFD_OSB with *osb set, ACT_CDU_KEY with *osb the key (the CDU
 * zoomed), or ACT_NONE (a tap outside closes it) */
int cockpit_mfd_touch(float tx, float ty, int *osb);
/* a zoomed screen's button was pressed: does the screen's own part (pages, range) and returns
 * an action for the game to do (with *delta), or ACT_NONE */
int cockpit_mfd_osb(int osb, int *delta);
/* draw the zoomed screen over everything (2D, after the HUD) */
void cockpit_mfd_draw_zoom(const Aircraft *a);
/* where a control for an action is on the screen (the robot test taps it); 0 if not seen */
int cockpit_find_action(int action, float *x, float *y);
/* for the tests: every control of the cockpit drawn last frame (where it was on the screen, sy < 0 if not
 * seen, and how far in front of the eye in metres); returns how many there are */
int cockpit_ctl_count(void);
extern int cockpit_test_no_ctls;   /* the tests: 1 leaves the controls' own parts out of the picture */
const char *cockpit_action_name(int act);   /* "Gun arm", "Landing gear" */
int cockpit_ctl_info(int i, int *action, int *kind, float *sx, float *sy, float *depth);

/* the cockpit's glass as four-cornered panels (bilinear patches) in plane space: the windscreen,
 * its two small side panels, then the canopy's left, top and right panels. Corners go p00, p10, p11, p01.
 * The canopy's panels (on_canopy) are in the canopy's space: turn them about *hinge by a->canopy * 0.5
 * round the x axis, as cockpit_draw does with the canopy's frame */
#define GLASS_MAX 6
typedef struct {
    int n;
    float p[GLASS_MAX][4][3];
    int on_canopy[GLASS_MAX];
} CockpitGlass;
const CockpitGlass *cockpit_glass(int type, float *hinge);

/* where the pilot's eye is in the plane */
void cockpit_eye(int type, float *eye);
/* draw the cockpit of plane a (call after the world, with depth cleared) */
/* zoomed in: swap to textures with twice the pixels each way (the Vita; the PC's are sharp already) */
void cockpit_set_sharp(int on);
int cockpit_sharp(void);
void cockpit_draw(const Aircraft *a, const Xform *plane, const CockpitInfo *info, float dt);
/* a finger on the screen (960 x 544 pixels). Returns the action to do now (ACT_NONE for nothing)
 * and how: *delta is +1 or -1 for knobs and levers, 0 for switches and buttons (toggle). */
/* a finger is holding one of the cockpit's controls */
int cockpit_touch_held(void);
int cockpit_touch(int tapped, int touching, float tx, float ty, float dt, int *delta);
/* the name and setting of the control under the finger, or NULL */
const char *cockpit_label(const Aircraft *a);
/* labels for the controls on screen: where, what and how lit (0 off, 1 on, 2 working, 3 warning) */
typedef struct { float x, y; const char *text; int state; } CockpitTag;
int cockpit_tags(const Aircraft *a, CockpitTag *out, int max);
/* make a control look pressed (when its pad button is used) */
void cockpit_pressed(int action);

#endif
