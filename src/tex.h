/* tex.h - every texture in the game, drawn by code when the game starts */
#ifndef TEX_H
#define TEX_H

#include "r3d.h"

enum {
    T_GROUND,      /* speckled detail, coloured by the terrain's corner colours */
    T_WATER,
    T_RUNWAY,      /* one stretch of runway: edge lines and centre dashes */
    T_PIANO,       /* the white stripes at each runway end */
    T_TAXI,        /* asphalt with a yellow line */
    T_APRON,       /* concrete slabs */
    T_TERMINAL,    /* wall with windows */
    T_HANGAR,      /* ridged metal */
    T_TOWER_CAB,   /* tower windows */
    T_ROOF,
    T_BRICK,       /* small buildings, the fuel hut */
    T_TREE_PINE,   /* see-through tree cards */
    T_TREE_ROUND,
    T_CLOUD,
    T_WINDOWS,     /* a row of passenger windows */
    T_PANEL,       /* cockpit panel */
    T_SEAT,
    T_CARPET,
    T_CABIN_WALL,
    T_CABIN_WIN,   /* cabin wall with a see-through window in the middle */
    T_HOUSES,      /* town blocks seen from above */
    T_FIELDS,      /* farm fields seen from above */
    T_ROAD,        /* a two-lane road: asphalt, pale edges, dashed white middle line (32 across x 32 along) */
    T_BLOCK,       /* city blocks: concrete with rows of windows, one floor every 16 pixels */
    T_A10_SKIN,    /* the A-10's paint (only if the model is textured): see tex_a10_skin() */
    T_COUNT
};

extern R3DTex *TEX[T_COUNT];
void tex_init(void);
R3DTex *tex_a10_skin(void);   /* the A-10 paint texture, loaded on first use */
/* the painted number at the end of a runway, e.g. 9 or 27; made when first needed */
const R3DTex *tex_runway_number(int number);
/* the targeting pod's heat camera: 1 swaps every texture in TEX for a grey copy (made the first time),
 * 0 puts the colour ones back */
void tex_thermal(int on);

#endif
