/* ah64_data.h - the AH-64D Apache, made by tools/blender/export_ah64.py. Do not edit by hand.
 * The parts come in the A-10's order (A10_BODY ... A10_GLASS of a10_data.h); the flaps, ailerons and
 * rudders are empty, ELEV is the stabilator, CANOPY the pilot's door and GUN the 30 mm turret. */
#ifndef AH64_DATA_H
#define AH64_DATA_H

#include "a10_data.h"

extern const A10Mesh AH64_PARTS[A10_NUM_PARTS];
extern const A10Mesh AH64_ROTOR;                     /* main rotor, turning about AH64_ROTOR_HUB (up) */
extern const A10Mesh AH64_TROTOR;                    /* tail rotor, turning about AH64_TROTOR_HUB (sideways) */
extern const A10Mesh AH64_HF4;                       /* M299 rack with four Hellfires (from its own 0,0,0) */
extern const A10Mesh AH64_M261;                      /* M261 pod, 19 Hydra rockets */
extern const float AH64_HINGES[A10_NUM_HINGES][3];  /* A10_H_*; ELEV the stabilator, GUN the muzzle */
extern const float AH64_GUN_PIVOT[3];               /* the turret turns and lifts about here */
extern const float AH64_ROTOR_HUB[3], AH64_TROTOR_HUB[3];
extern const float AH64_LIGHTS[A10_NUM_LIGHTS][3];
extern const float AH64_EYE[3];                     /* the pilot (back seat) */
extern const float AH64_EYE_GUNNER[3];              /* the gunner (front seat) */
/* where the main wheels and the tail wheel touch the ground (the tail wheel is short, so on the
 * ground the Apache sits a little nose-up) */
extern const float AH64_CONTACT_MAIN[3], AH64_CONTACT_TAIL[3];
extern const float AH64_STATIONS[A10_NUM_STATIONS][3];
extern const uint8_t AH64_DEFAULT_LOADOUT[A10_NUM_STATIONS];
#include "sim.h"   /* STORE_HF4, STORE_M261 */

#endif
