/* rain.h - the rain you see: drops sitting on the cockpit glass and blown along it by the air,
 * and streaks falling through the world round the camera (no flat picture over the screen) */
#ifndef RAIN_H
#define RAIN_H

#include "sim.h"
#include "mesh.h"
#include "r3d.h"

/* each frame: dt is 0 under a menu, so the drops wait */
void rain_update(const Aircraft *a, float dt);
/* the world's falling rain moves on by dt (0 under a menu) */
void rain_tick(float dt);
/* the falling streaks round the camera, in the world: call after everything else outside is drawn,
 * before the depth is cleared for the cockpit */
void rain_draw_world(const R3DCam *cam);
/* the drops on the windscreen and canopy: call after the cockpit is drawn */
void rain_draw_glass(const Aircraft *a, const Xform *plane);

/* for the robot test */
int rain_glass_drops(void);         /* how many drops are on the glass */
float rain_glass_speed(void);       /* how fast they move along it on average (m/s) */
int rain_world_drawn(void);         /* streaks drawn in the world last frame */
void rain_clear(void);              /* wipe the glass */

#endif
