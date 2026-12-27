/* eject.h - getting out of a jet that is going down: the ACES II seat, the parachute, coming
 * down, and the rescue helicopter "Jolly 1" that lands next to you. Also the fire and smoke
 * of a crashed jet, and the sparks of a belly landing.
 *
 * How it plays: pull the yellow handle on the seat twice (or tap EJECT twice, or Eject in the
 * pause menu). The canopy blows off, the seat's rocket fires and you go up and away from the
 * jet, which flies on without you and crashes. The chute opens after about two seconds; the
 * left stick steers it. Once you're down you're on foot: walk to the helicopter when it lands
 * and press X to climb aboard. It flies you home to a new jet. */
#ifndef EJECT_H
#define EJECT_H
#include "platform.h"

/* nothing happening (a new game, a new jet) */
void eject_reset(void);
/* the handle: the first pull only arms it, a second within two seconds fires the seat */
void eject_pull(void);
/* fire the seat now (if the jet is one you can eject from and you're in it) */
int eject_start(void);
/* 1 = an ejection is going on (in the seat, under the chute, or down waiting for the helicopter) */
int eject_active(void);
/* 1 = you're on the ground after ejecting */
int eject_down(void);
/* 1 = the pilot is in the seat or under the chute (the M_EJECT picture) */
int eject_in_air(void);
/* moves it all on: the seat, the chute, the empty jet, the helicopter, a wreck's fire */
void eject_update(const Input *in, float dt);
/* where the pilot is (the feet), for the camera */
void eject_pos(double *x, double *y, double *z);
float eject_cam_dist(void);
/* 3D: the canopy flying off, the seat, the pilot under the chute, the helicopter */
void eject_draw(void);
/* 2D: what's going on, in the corner (height, chute, helicopter) */
void eject_hud(void);
/* walking after landing: stay near where you came down, not near the jet */
int eject_walk_anchor(double *x, double *z);
/* close to the landed helicopter: fills in the prompt and returns 1 */
int eject_walk_target(char *prompt, int n);
/* climb aboard (or "get picked up now" in the pause menu) */
void eject_board(void);
/* the rescue helicopter: 0 none, 1 on its way, 2 landed (or hovering over you in the water) */
int eject_helo(double *x, double *y, double *z);
/* the helicopter's blades and the slide's scrape, for the sound mixer (SND_NUM_LOOPS each) */
void eject_sounds(float *want, float *pitch);

#endif
