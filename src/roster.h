/* roster.h - your squadron: the named pilots who fly as your wingman (Warthog 2).
 *
 * Each pilot has a callsign, a name and a level (Rookie, Wingman, Veteran, Ace) that grows with the
 * sorties flown home, the enemies destroyed and the missions done. A better pilot shoots straighter and
 * gets hit less. A wingman who is shot down goes missing: for the next two days a combat rescue for
 * them is on the missions board. Rescued, they rest a couple of days; not rescued, the Pact captures
 * them until the war ends. New rookies join when the squadron runs short. Kept in campaign.bin. */
#ifndef ROSTER_H
#define ROSTER_H

#include <stdio.h>

#define ROSTER_N 8
#define ROSTER_OFFERS 3          /* the same as CAMP_OFFERS */
#define ROSTER_MISSING_DAYS 2    /* days a rescue stays on the board before the Pact takes the pilot */
#define ROSTER_REST_RESCUED 2    /* days off after being rescued */

enum { RS_EMPTY, RS_READY, RS_REST, RS_MISSING, RS_CAPTURED };
enum { RL_ROOKIE, RL_WINGMAN, RL_VETERAN, RL_ACE, RL_COUNT };

typedef struct {
    int state;                   /* RS_* */
    char name[24];               /* "Dana Reyes" */
    char call[12];               /* "Hex" */
    int level, xp, sorties, kills, downs;
    int day;                     /* RS_REST: back on this day; RS_MISSING: the day they went down */
    double x, z;                 /* RS_MISSING: where they came down */
} RPilot;

/* what roster_new_day() saw happen */
enum { RN_CAPTURED = 1, RN_BACK = 2, RN_JOINED = 4 };

void roster_new(unsigned seed);         /* a new squadron (a new game) */
void roster_war_over(void);             /* the war ended: the captured come home, everyone rests up */
void roster_save(FILE *f);
int roster_load(FILE *f);               /* 0 if what was read makes no sense (then a new squadron) */

const RPilot *roster_get(int i);        /* NULL for an empty slot */
const char *roster_level_name(int level);
int roster_level_for(int xp);           /* the level that much experience gives */
int roster_xp_for(int level);           /* experience needed for a level */
int roster_count(int state);            /* pilots in that state */

/* who flies with you: -1 for nobody */
int roster_pick(void);
int roster_set_pick(int i);             /* 0 if that pilot can't fly today */
void roster_cycle(void);                /* the next ready pilot, then nobody, then the first again */

/* a new day of the war: rests end, missing pilots are captured after two days, rookies join.
 * Returns RN_* flags; who is the pilot it is about (the last one), name what happened in words. */
int roster_new_day(int day, char *what, int n);

/* the missions board: a missing pilot waiting for a rescue (-1 if nobody) */
int roster_missing(void);
void roster_clear_rescues(void);
void roster_set_rescue(int offer, int pilot);
int roster_rescue_for(int offer);       /* the pilot a combat rescue offer is for, or -1 */

/* after a sortie with a wingman: experience and kills, or shot down at x, z (missing from today).
 * rest_days > 0: came home hurt. Returns the new level if they went up one, else -1. */
int roster_sortie(int pilot, int kills, int done, int lost, int rest_days, double x, double z, int day);
int roster_sortie_xp(int kills, int done, int lost);   /* the experience a sortie gives */
void roster_rescued(int pilot, int day);   /* back home, resting */
void roster_captured(int pilot);
void roster_walked_home(int pilot, int day);   /* the front moved past them: back to our lines */

/* the wingman's skill for the pilot (0 rookie .. 3 ace), for weapons_wing_skill() */
int roster_skill(int pilot);

#endif
