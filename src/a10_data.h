/* a10_data.h - the A-10 model, made by tools/blender/export_a10.py from models/a10/a10.blend.
 * Do not edit by hand: change the .blend in Blender and run the exporter again. */
#ifndef A10_DATA_H
#define A10_DATA_H

#include <stdint.h>

/* one corner: position and normal in plane space (x right, y up, z forward, metres),
 * place in the paint texture (0..1 across, 0..1 down) and colour */
typedef struct { float p[3], n[3], t[2]; uint8_t c[3]; } A10Vert;
/* textured = 1: drawn with the plane's paint, tex/a10_skin.bin */
typedef struct { const A10Vert *v; int nv; const uint16_t *idx; int ni; int textured; } A10Mesh;

enum { A10_BODY, A10_WING, A10_PYLONS, A10_GUN, A10_FLAP_L, A10_FLAP_R, A10_AIL_L, A10_AIL_R, A10_ELEV, A10_RUD_L, A10_RUD_R, A10_CANOPY, A10_GEAR, A10_GLASS, A10_NUM_PARTS };
extern const A10Mesh A10_PARTS[A10_NUM_PARTS];

/* points that moving parts turn about */
enum { A10_H_FLAP_L, A10_H_FLAP_R, A10_H_AIL_L, A10_H_AIL_R, A10_H_ELEV, A10_H_RUD_L, A10_H_RUD_R, A10_H_CANOPY, A10_H_GUN, A10_NUM_HINGES };
extern const float A10_HINGES[A10_NUM_HINGES][3];
enum { A10_L_TIP_L, A10_L_TIP_R, A10_L_TAIL, A10_L_TOP, A10_L_BOTTOM, A10_L_LANDING, A10_NUM_LIGHTS };
extern const float A10_LIGHTS[A10_NUM_LIGHTS][3];

/* weapons and pods ("stores"). Each mesh hangs from its own (0,0,0), pointing forward */
enum { STORE_NONE, STORE_AGM65, STORE_AIM9X2, STORE_ECM, STORE_GBU12, STORE_LAU68, STORE_MK82, STORE_TGP, NUM_STORES };
typedef struct { const char *name, *full_name; int mass_kg; A10Mesh mesh; } A10Store;
extern const A10Store A10_STORES[NUM_STORES];

/* the 11 hardpoints, numbered from the left wing tip (1) to the right wing tip (11);
 * 6 is under the middle of the body. The point is the bottom of the pylon. */
#define A10_NUM_STATIONS 11
extern const float A10_STATIONS[A10_NUM_STATIONS][3];
extern const uint8_t A10_DEFAULT_LOADOUT[A10_NUM_STATIONS];

#endif
