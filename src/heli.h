/* heli.h - flying the AH-64D Apache: the main rotor, the collective, hovering and landing.
 *
 * The controls work like this:
 *   left stick   the cyclic: tilts the rotor (and the helicopter) the way you push it
 *   D-pad up/dn  the collective (Aircraft.throttle): more or less lift from the rotor
 *   L / R        the pedals: swing the nose left or right (the tail rotor)
 * With easy flying on (Settings > Gameplay), the helicopter helps a lot: the collective asks for a
 * climb or a descent and springs back to the middle (hold height), the stick asks for a pitch and
 * a bank and levels off when you let go, and with the stick let go at low speed it stops and hovers
 * by itself. With easy flying off, the stick turns it, the collective stays where you put it and the
 * pedals have to catch the rotor's twist. */
#ifndef HELI_H
#define HELI_H
#include "sim.h"

/* the rotor's state is set back: turning (engines running) or stopped (cold) */
void heli_reset(const Aircraft *a);
/* one step of flight for a helicopter (sim.c calls this from ac_step) */
void heli_step(Aircraft *a, float dt, const Controls *c, const Env *env, float rho, float wx, float wz);

float heli_nr(void);          /* main rotor speed, 1 = 100% */
float heli_torque(void);      /* engine torque, 1 = 100% (both engines together) */
float heli_coll(void);        /* where the collective pitch is now, 0..1 */
float heli_power_frac(void);  /* the share of full power the engines give now (for the fuel burn) */
int heli_warn(void);          /* HW_* bits: what the cockpit should warn about */
enum { HW_LOW_RPM = 1, HW_HIGH_RPM = 2, HW_TORQUE = 4, HW_VRS = 8, HW_RBS = 16, HW_ALT_HOLD = 32, HW_HOVER = 64 };
/* the easy-flying hover hold is holding the helicopter still (for the HUD) */
int heli_hovering(void);
#endif
