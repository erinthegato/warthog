/* tower.h - the tower talks to you, not only back to you.
 *
 * On the ground it clears you to taxi, makes you hold short while another jet lands or takes off and
 * calls you when the runway is yours, and warns you if you roll onto the runway without clearance.
 * In the air it clears you to land once you are lined up on final, and sends you around if the
 * runway is busy. In bad weather (fog, rain, cloud, night) you can ask for a guided approach:
 * the controller watches you on radar and talks you down, with headings to fly, how you are on the
 * glide path and how far you are from touchdown, and a small box on the screen shows the same. At
 * the decision height you either see the runway and land, or go around and try again.
 * The tower also talks to the other jets at the main base, so you hear the base at work.
 * The calls are made from the radio menu (radio.c); the lines go on the radio box. */
#ifndef TOWER_H
#define TOWER_H

#include "world.h"

/* what the tower has told you */
enum { TC_NONE,
       TC_START,      /* start-up approved */
       TC_TAXI,       /* taxi to the runway and hold short */
       TC_HOLD,       /* holding short for traffic: the tower calls you when the runway is free */
       TC_LINEUP,     /* line up and wait (cleared onto the runway) */
       TC_TAKEOFF,    /* cleared for take-off */
       TC_INBOUND,    /* inbound: report on final */
       TC_GUIDED,     /* on a guided approach */
       TC_LAND,       /* cleared to land */
       TC_GOAROUND }; /* sent around: climb out and try again */

void tower_reset(void);
void tower_update(float dt);           /* game time */
void tower_draw(int cockpit);          /* the guided approach box */
int tower_clearance(void);             /* TC_* */
/* the airfield bringing you in: you stay with its tower until you land or it lets you go */
int tower_held(Airport *out);
int tower_dir(void);                   /* the way it brings you in: +1 along the runway's heading, -1 the other, 0 none yet */

/* the radio's tower calls (radio.c checks they make sense first) */
void tower_call_start(void);
void tower_call_taxi(void);
void tower_call_takeoff(void);
void tower_call_inbound(void);
void tower_call_guided(void);          /* ask for a guided approach, or call it off while on one */
void tower_mayday(void);              /* a mayday: the runway is yours, the others wait */
int tower_bad_weather(void);           /* the tower suggests a guided approach */

/* the guided approach as the controller sees it, for the box on screen and the tests */
typedef struct {
    float dist_td;        /* metres to touchdown along the final course (negative past it) */
    float course;         /* metres right (+) or left (-) of the runway's centre line */
    float glide;          /* metres above (+) or below (-) the glide path (or the height to hold) */
    float hdg_want;       /* the heading the controller wants you on (radians) */
    double alt_want;      /* the height it wants you at now (m above sea level) */
    float land_hdg;       /* the runway's heading you land on (radians) */
    int on_final;         /* established on the final course, coming down the glide path */
} TowerGuide;
int tower_guide(TowerGuide *g);        /* 0 when not on a guided approach */

#endif
