/* damage.h - what a hurt jet looks like: bullet holes and torn metal in its skin, and cracks
 * spreading from the hits on the canopy glass (the smoke and engine fire come out of weapons.c) */
#ifndef DAMAGE_H
#define DAMAGE_H

#include "sim.h"
#include "mesh.h"

/* the jet was hit for d points; at is where (world metres) or NULL; burst = a missile going off near it */
void damage_hit(const Aircraft *a, float d, const double *at, int burst);
/* the ground crew patched it up */
void damage_clear(void);
/* the holes in the jet's skin: call right after model_draw_plane (inside = from the cockpit,
 * where only the wings are drawn) */
void damage_draw_plane(const Aircraft *a, const Xform *plane, int inside);
/* the cracks in the windscreen and canopy: call after the cockpit is drawn */
void damage_draw_glass(const Aircraft *a, const Xform *plane);

/* for the robot test */
int damage_holes(void);
int damage_cracks(void);
void damage_test_crack(const Aircraft *a);   /* put a crack in the glass */

#endif
