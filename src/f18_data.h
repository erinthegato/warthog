/* f18_data.h - the F/A-18E Super Hornet, made by tools/blender/export_f18.py. Do not edit by hand.
 * The parts come in the A-10's order (A10_BODY ... A10_GLASS of a10_data.h); GUN is empty. */
#ifndef F18_DATA_H
#define F18_DATA_H

#include "a10_data.h"

extern const A10Mesh F18_PARTS[A10_NUM_PARTS];
extern const A10Mesh F18_HOOK;                       /* the tailhook, turning about F18_HOOK_HINGE */
extern const float F18_HINGES[A10_NUM_HINGES][3];   /* A10_H_*; ELEV is the tailplanes' pivot, GUN the muzzle */
extern const float F18_HOOK_HINGE[3];
extern const float F18_LIGHTS[A10_NUM_LIGHTS][3];
extern const float F18_EYE[3];                      /* the pilot's eye */
extern const float F18_STATIONS[A10_NUM_STATIONS][3];
extern const uint8_t F18_DEFAULT_LOADOUT[A10_NUM_STATIONS];
#include "sim.h"   /* STORE_FUEL */

#endif
