/* emerg.h - things going wrong in the air: engine fires, hydraulic failures and manual reversion.
 *
 * Two hydraulic systems move the A-10's controls, each driven by a pump on one engine:
 *   left:  half the flight controls, the landing gear, the speed brakes, the nose wheel steering
 *          and the wheel brakes (a small spare tank keeps some braking when it is gone)
 *   right: the other half of the flight controls and the wing slats (the wing stalls a little
 *          sooner without them)
 * A system loses pressure when its engine stops or a hit (or a fire) holes its pipes. With one
 * gone the jet flies on. With both gone the controls stop moving: flip MAN REV (manual reversion,
 * left console) and cables and trim tabs move them again, slowly and only part of the way.
 * Without the left system the gear needs the emergency handle (EMER, by the gear handle): it lets
 * the gear fall down by its own weight, and it can't come up again.
 *
 * Settings > Gameplay > Failures (Off, Rare, Often) lets things break by themselves now and then
 * in flight: an engine fire or a hydraulic leak. Hits can break them too, whatever the setting.
 * Everything is fixed when the ground crew repairs the jet. */
#ifndef EMERG_H
#define EMERG_H

#include "sim.h"

enum { EM_FIRE_L, EM_FIRE_R, EM_HYD_L, EM_HYD_R, EM_KINDS };

void emerg_reset(void);                  /* everything working again (repairs, a new flight) */
void emerg_update(Aircraft *a, float dt);   /* each frame while flying the A-10 */
float emerg_hyd(int s);                  /* pressure 0..1: 0 left, 1 right */
int emerg_hyd_out(void);                 /* bits: 1 the left system is out, 2 the right one */
int emerg_leaking(int s);                /* that system's pipes are holed */
void emerg_fail(int kind);               /* make something go wrong now (EM_*) */
void emerg_hit(float d);                 /* the jet was hit for d points: maybe a hydraulic pipe too */
int emerg_failures(void);                /* things that went wrong this flight (for the tests) */
const char *emerg_advice(void);          /* what to do now, or NULL when all is well */

#endif
