/* cockpit.h - the 3D cockpits: instruments that move, and switches, knobs, buttons and levers
 * that can be touched and animate when used (by touch or by the buttons) */
#ifndef COCKPIT_H
#define COCKPIT_H

#include "sim.h"
#include "mesh.h"

/* things a control (or a button on the pad) can do */
enum {
    ACT_NONE, ACT_THROTTLE, ACT_FLAPS, ACT_GEAR, ACT_PARK, ACT_ENGINE,
    ACT_LT_NAV, ACT_LT_BCN, ACT_LT_STROBE, ACT_LT_LAND,
    ACT_AP, ACT_AP_NAV, ACT_HDG, ACT_ALT, ACT_SPD,
    ACT_APU, ACT_PUMP_L, ACT_PUMP_R, ACT_START_L, ACT_START_R, ACT_CUT_L, ACT_CUT_R, ACT_CANOPY,
    ACT_COUNT
};

typedef struct {
    int metric;              /* 0 knots and feet, 1 km/h and metres */
    int has_dest;
    double dest_x, dest_z;
    char dest_code[5];
    float tc;                /* time compression */
    float daylight;          /* 0 night .. 1 day */
    int autostart;           /* the auto start is running */
} CockpitInfo;

/* where the pilot's eye is in the plane */
void cockpit_eye(int type, float *eye);
/* draw the cockpit of plane a (call after the world, with depth cleared) */
void cockpit_draw(const Aircraft *a, const Xform *plane, const CockpitInfo *info, float dt);
/* a finger on the screen (960 x 544 pixels). Returns the action to do now (ACT_NONE for nothing)
 * and how: *delta is +1 or -1 for knobs and levers, 0 for switches and buttons (toggle). */
int cockpit_touch(int tapped, int touching, float tx, float ty, float dt, int *delta);
/* the name and setting of the control under the finger, or NULL */
const char *cockpit_label(const Aircraft *a);
/* labels for the controls on screen: where, what and how lit (0 off, 1 on, 2 working, 3 warning) */
typedef struct { float x, y; const char *text; int state; } CockpitTag;
int cockpit_tags(const Aircraft *a, CockpitTag *out, int max);
/* make a control look pressed (when its pad button is used) */
void cockpit_pressed(int action);

#endif
