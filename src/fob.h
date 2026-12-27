/* fob.h - Anvil Strip, the forward airstrip: a rough dirt runway a short way behind the front line.
 * Land there to refuel and rearm without flying all the way home. The campaign decides where it is
 * (it moves up or back with the front, and closes when the front gets too close to the base); this
 * file puts it in the world as one more airport and draws its tents, sandbags, fuel bladder and
 * ammo dump. */
#ifndef FOB_H
#define FOB_H

#include "world.h"

#define FOB_NAME "Anvil Strip"
#define FOB_CODE "ANVL"
#define FOB_LEN 1200.0
#define FOB_WIDTH 30.0f

/* put the strip at x, z with its runway along hdg (on = 0 takes it away). Resets the terrain cache */
void fob_set(int on, double x, double z, float hdg);
int fob_on(void);
int fob_get(Airport *ap);             /* the strip as an airport; 0 if there is none */
int fob_is(const Airport *ap);        /* is this airport the forward strip? */
/* the flattest place for a strip within a few km of (cx, cz), its runway along dir or near it; 1 if found */
int fob_find(double cx, double cz, float dir, double bx, double bz, double *x, double *z, float *hdg);
void fob_draw(void);                  /* the tents, sandbags, fuel bladder and ammo dump */
int fob_tris(void);                   /* triangles in its props (the tests check the budget) */

#endif
