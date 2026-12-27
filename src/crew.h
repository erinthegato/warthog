/* The ground crew: when the A-10 is parked at an airfield they walk out and do the work you asked for
 * while you watch. A fuel truck drives up and fills the tanks, two weapons loaders bring a lift cart
 * under the wings and hang each new store on its pylon (and reload the gun), and the crew chief fixes
 * the damage. Moving the jet or tapping SKIP finishes the rest at once. */
#ifndef CREW_H
#define CREW_H

enum { CREW_FUEL = 1, CREW_ARM = 2, CREW_FIX = 4 };

void crew_reset(void);                 /* a new game, a new jet: nobody out there */
int crew_can_work(void);               /* the A-10, stopped at an airfield, not crashed */
/* starts (or adds to) the work: CREW_FUEL fills to fuel_to kg, CREW_ARM hangs want[] on the stations
 * (want may be NULL to keep them and just reload), CREW_FIX mends the jet. Returns 0 when the crew
 * can't come out (then do it at once yourself) */
int crew_start(int jobs, const unsigned char *want, float fuel_to);
int crew_busy(void);
int crew_jet_hurt(void);                 /* damage or a broken engine for the crew chief to fix */
int crew_jobs(void);                   /* the jobs still going */
void crew_finish(void);                /* the rest at once */
void crew_update(float dt);
void crew_draw(void);                  /* the people, the truck and the cart, in the 3D scene */
void crew_hud(int cockpit);            /* the crew's panel with SKIP */
int crew_touch(float x, float y);      /* 1 if the tap was on the panel (SKIP) */
void crew_sounds(float *want, float *pitch);
/* for the robot test: where the truck and the lift cart are, and stores still to hang */
float crew_lift(void);                  /* for the tests: how far up a store rides on the lift, or -1 */
int crew_debug(double *tx, double *tz, double *cx, double *cz);

#endif
