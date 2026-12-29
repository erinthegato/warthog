/* gunner.h - the Apache's gunner (CPG), in the front seat. The computer flies him.
 *
 * He works the 30 mm turret and the Hellfires; the pilot (you, in the back) flies and fires the
 * rockets. He looks for enemies ahead and calls them out ("Contact, tank, two o'clock, 1.8
 * kilometres"), keeps the turret on what he is watching, or where your helmet looks when he has
 * nothing, and shoots when you let him:
 *   HOLD FIRE      he calls targets but never shoots (the start)
 *   WEAPONS FREE   he shoots the gun at enemies in reach on his own
 *   ENGAGE         he works your locked target (or the nearest one) with the gun until it is dead
 * and on your word he fires a Hellfire at the target in his sight. Orders go by the radio menu's
 * "Front seat" page or the thumb menu. Master arm must be on for him to shoot. */
#ifndef GUNNER_H
#define GUNNER_H

enum { GN_HOLD, GN_FREE, GN_ENGAGE };
/* orders */
enum { GO_FREE, GO_HOLD, GO_ENGAGE, GO_HELLFIRE, GO_REPORT, GO_COUNT };

void gunner_reset(void);
void gunner_update(float dt);          /* every frame while flying (does nothing outside the Apache) */
int gunner_mode(void);                 /* GN_* */
int gunner_target(void);               /* the target he is watching, or -1 */
const char *gunner_order_name(int o);
int gunner_order_ok(int o, const char **why);
int gunner_order(int o);               /* give an order; 0 if it can't be done now */
const char *gunner_mode_name(void);    /* "HOLD", "FREE", "ENGAGE" (for the HUD) */
int gunner_kills(void);                /* enemies his gun and Hellfires have destroyed this sortie */

#endif
