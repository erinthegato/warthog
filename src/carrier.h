/* carrier.h - the supercarrier: a Nimitz-class ship at sea for the F/A-18E.
 *
 * The ship sits still on deep water. Its flight deck is solid ground (planes roll, land and stop on
 * it, and you can walk on it), 18.5 m above the sea. Two catapults run up the bow; the landing area
 * is angled 9 degrees to the left with four arresting wires across it. The jet's tailhook and the
 * catapult's state are kept here (not in the saved game): carrier flying is a practice mode. */
#ifndef CARRIER_H
#define CARRIER_H

#include "sim.h"

#define CARRIER_DECK_Y 18.5      /* the flight deck's height above the sea (m) */
#define CARRIER_WIRES 4

enum { CAT_NONE, CAT_HOLD, CAT_STROKE };    /* hooked to the catapult / being thrown */
enum { TRAP_NONE, TRAP_PULLING, TRAP_HELD };  /* caught by a wire / stopped, the wire still on */

void carrier_reset(void);                     /* no ship (a new game, the A-10) */
/* put the ship on deep water somewhere near (x, z); 1 if a place was found */
int carrier_place(double x, double z);
int carrier_active(void);
void carrier_pos(double *x, double *z, float *hdg);
/* is (x, z) on the flight deck? */
int carrier_on_deck(double x, double z);
/* the height of the deck under (x, z), if there is deck there */
int carrier_ground(double x, double z, double *h);

/* put the jet on catapult 1, its launch bar down, ready to go */
void carrier_spawn(Aircraft *a);
/* the jet parked cold and dark on the deck behind catapult 1, nose to the bow (taxi onto the
 * catapult and it hooks up by itself) */
void carrier_spawn_deck(Aircraft *a);
/* on the deck and free to taxi: how far it is to catapult 1 (m); 0 if not */
int carrier_cat_distance(const Aircraft *a, float *dist);
/* after each step of the flight model: the catapult and the wires */
void carrier_step(Aircraft *a, float dt);
void carrier_launch(Aircraft *a);             /* the LAUNCH button: fire the catapult (full power first) */
/* put the jet on the glide path, dist metres short of the target wire, hook down */
void carrier_set_approach(Aircraft *a, float dist);
int carrier_cat(void);                        /* CAT_* */
int carrier_trap(void);                       /* TRAP_* */
int carrier_last_wire(void);                  /* the wire caught last (1..4), 0 = none yet */
int carrier_traps(void);                      /* landings on the deck, this time out */
int carrier_bolters(void);

/* the tailhook */
void carrier_hook_toggle(void);
int carrier_hook_down(void);
float carrier_hook(void);                     /* how far it is down: 0 stowed .. 1 down */
/* the hook's angle for the drawing (radians), for the player's jet; 0 for others */
float carrier_hook_angle(const Aircraft *a);

/* the landing aid: where the jet is on the glide path to the wires.
 * ball: + above, - below (about -1..1 is on the lens), lineup: + right of the centre line (m),
 * dist: metres to go to the wires. 0 if the jet is not on an approach to the ship */
int carrier_approach(const Aircraft *a, float *ball, float *lineup, float *dist);

void carrier_draw(void);
int carrier_tris(void);                       /* triangles in the ship (the tests check the budget) */
void carrier_hud(int cockpit);                /* the landing aid and the trap results */

#endif
