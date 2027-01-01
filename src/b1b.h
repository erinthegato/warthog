/* b1b.h - the B-1B Lancer's own bits: the swing wing sweep, the weapon bay doors, the walkable
 * cockpit and cabin bounds, and where its weapon bays are. (Kept out of Aircraft so old saves load.) */
#ifndef B1B_H
#define B1B_H

#include "sim.h"

/* the pilot's eye (left seat) and the cockpit/cabin box, plane space (metres) */
#define B1B_EYE_X -0.42f
#define B1B_EYE_Y 0.92f
#define B1B_EYE_Z 16.0f
#define B1B_CAB_BACK 11.4f      /* back wall of the cabin behind the seats */
#define B1B_CAB_FRONT 16.35f    /* just short of the instrument panel */
#define B1B_CAB_HALF_W 0.95f
#define B1B_WALK_EYE 1.30f      /* the walking eye height in plane space */

/* wing sweep: 15 degrees forward (take-off) to 67.5 degrees swept back */
#define B1B_SWEEP_STEPS 5
#define B1B_SWEEP_MIN_DEG 15.0f
#define B1B_SWEEP_MAX_DEG 67.5f

void b1b_reset(void);                    /* wings forward, bay closed (a new aircraft) */
float b1b_sweep_frac(void);              /* 0 wings forward .. 1 fully swept */
float b1b_sweep_rad(void);               /* actual sweep in radians (15..67.5 degrees) */
float b1b_sweep_deg(void);
void b1b_sweep_step(int delta);          /* move the cockpit sweep lever a step (delta +1 back, -1 forward) */
int b1b_bay_open(void);                  /* weapon bay doors open */
void b1b_bay_toggle(void);
void b1b_bay_set(int on);
/* where weapon station i hangs on the B-1B (plane space, 11 stations along the three bays) */
const float *b1b_station(int i);

/* the AI copilot in the right seat: he can fly the plane and mark ground targets */
int b1b_copilot_flying(void);            /* 1 while the copilot has flight control */
void b1b_copilot_set_fly(int on);        /* hand flight control to the copilot (1) or take it back (0) */
void b1b_copilot_update(Aircraft *a, float dt);   /* each frame while he flies: hold height and keep clear of the ground */
int b1b_copilot_find_targets(void);      /* mark up to 3 useful ground targets (mission targets first); lock the nearest; returns how many */
int b1b_copilot_mark_look(void);         /* mark and lock the enemy nearest the middle of the player's view; -1 if none */

#endif
