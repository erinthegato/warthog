/* flyers.h - the other friendly aircraft in the sky over the main base and the front.
 *
 * Seven of them fly their own sorties while you play:
 *   Magic       an E-3 AWACS with its turning radar dish, on a long racetrack high up behind the base
 *   Lion 11/12  two F/A-18 Hornets on a fighter patrol (CAP) between the base and the front
 *   Nail 21     an OV-10 Bronco spotter circling just behind the front
 *   Dustoff 1/2 two UH-60 Black Hawks shuttling between the pads on the main base's apron and a
 *               landing zone behind the front: they land, wait, lift off and fly back
 *   Herky 61    a C-130 on a slow loop behind the base
 * You can talk to them on the radio (RADIO > Other flights): Magic tells you who is up and where,
 * Nail 21 finds you a target and marks it with smoke, and Lion flight comes over to cover you from
 * MiGs for a few minutes. Settings > Gameplay > Other aircraft turns them off. Nothing is saved. */
#ifndef FLYERS_H
#define FLYERS_H

enum { FK_AWACS, FK_HORNET, FK_BRONCO, FK_HAWK, FK_HERC, FK_KINDS };
#define FLYERS_N 7
enum { FL_MAGIC, FL_LION1, FL_LION2, FL_NAIL, FL_DUSTOFF1, FL_DUSTOFF2, FL_HERKY };

/* what a flyer is doing */
enum { FS_FLY,            /* on its route */
       FS_GROUND,         /* a Black Hawk sitting on a pad or at the landing zone */
       FS_LIFT, FS_CRUISE, FS_LAND,   /* a Black Hawk lifting off, on its way, setting down */
       FS_COVER };        /* Lion flight over you */

typedef struct {
    int kind, state;
    const char *call;     /* "Lion 11" */
    const char *type;     /* "F/A-18 Hornet" */
    double x, y, z;
    float hdg, speed;
    int at_base;          /* a Black Hawk: on (or going to) the main base's pads rather than the landing zone */
} FlyerInfo;

void flyers_reset(void);
void flyers_update(float dt);
void flyers_draw(void);
void flyers_sounds(float *want, float *pitch);

int flyers_on(void);                  /* they are up (the setting is on and you are near the base or front) */
int flyers_info(int i, FlyerInfo *out);
/* the main base and the way to the enemy they fly from; 0 if they are not up */
int flyers_anchor(double *x, double *z, float *axis);
/* where the Black Hawk pads are on the main base, along/across its runway (k 0 or 1) */
void flyers_pad(int k, double *along, double *across);

/* the radio: Lion flight comes to cover you. 0 none up, 1 on their way, 2 already with you */
int flyers_cover(void);
float flyers_cover_left(void);        /* seconds Lion flight will stay with you (0 not covering) */
int flyers_lion_kills(void);          /* MiGs Lion flight has shot down since they came up */
/* the radio: Nail 21 looks for enemies near you (within 12 km) and marks the nearest one with white
   smoke; returns the target's index (weapons_targets) or -1 if it found none */
int flyers_spot(void);

/* the tests */
void flyers_skip(float secs);         /* move only the flyers on, in small steps */
void flyers_place(int i, double x, double y, double z, float hdg);

#endif
