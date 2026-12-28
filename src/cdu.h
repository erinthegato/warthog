/* cdu.h - the CDU, the keypad screen on the A-10's centre pedestal.
 * It has three pages: WP (steerpoints: pick where the map's mark points), NAV (where the jet is
 * and where it goes) and SYS (BINGO fuel, typed on the keypad, and the navigation switches).
 * Its screen is 8 rows of 24 letters: the title on row 0, five rows with a line select key (LSK)
 * on each side (rows 1-5), and the scratchpad (what was typed) on row 7. A key typed on the
 * keypad goes to the scratchpad, and pressing the LSK beside a field puts it there.
 * cockpit.c draws it (on the pedestal, zoomed, and on a side screen's CDU page). */
#ifndef CDU_H
#define CDU_H

#include "sim.h"

#define CDU_ROWS 8
#define CDU_COLS 24

enum { CDU_WP, CDU_NAV, CDU_SYS, CDU_PAGES };

/* the keys: LSK left 0-4 and right 5-9 (rows 1-5), the page keys, the digits, clear */
enum {
    CDU_LSK_L = 0, CDU_LSK_R = 5,
    CDU_KEY_WP = 10, CDU_KEY_NAV, CDU_KEY_SYS,
    CDU_KEY_0 = 20,                 /* 20..29: the digits 0..9 */
    CDU_KEY_CLR = 30,
    CDU_KEY_COUNT
};

/* steerpoints */
enum { ST_AUTO, ST_MSN, ST_HOME, ST_FOB, ST_NRST, ST_MARK, ST_COUNT };

void cdu_reset(void);            /* a new flight: back to the WP page, AUTO steerpoint, no mark */
int cdu_on(const Aircraft *a);   /* switched on (right console) with DC power */
int cdu_page(void);
const char *cdu_page_name(int pg);
/* press a key; metric picks kg/lb for BINGO. Returns 1 if it did something */
int cdu_press(Aircraft *a, int key, int metric);
/* the screen as it is now: each row has words on the left and on the right; lit marks the
 * picked steerpoint's row. Row 0 is the title, 1-5 sit beside the line select keys, 6 is the
 * answer to the last key ("NO MISSION") and 7 the scratchpad (left) and the page (right) */
typedef struct { char l[CDU_COLS + 1], r[CDU_COLS + 1]; int lit; } CduRow;
void cdu_lines(const Aircraft *a, int metric, CduRow out[CDU_ROWS]);
const char *cdu_scratch(void);   /* what has been typed */

/* where the map points: the picked steerpoint (AUTO: the job's airport, else the nearest field).
 * hdg is the runway's direction, or -1 for a point. 0 if there is none */
int cdu_steer(const Aircraft *a, double *x, double *z, float *hdg, char code[6]);
int cdu_steer_kind(void);        /* ST_* picked */
const char *cdu_steer_name(int kind);   /* "HOME" */
/* a job's airport, for ST_MSN (view.c sets it each frame from the job, like CockpitInfo) */
void cdu_set_mission(int has, double x, double z, const char *code);
/* the MARK steerpoint: a spot the helmet sight marked */
void cdu_set_mark(double x, double z);

#endif
