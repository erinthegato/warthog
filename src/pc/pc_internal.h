/* pc_internal.h - how the PC's own files talk to each other (not used by the game code) */
#ifndef PC_INTERNAL_H
#define PC_INTERNAL_H

#include "platform.h"

/* plat_pc.c */
float pc_text_scale(void);   /* screen pixels per game pixel for text */
void pc_quad_tex(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, u32 c);
void pc_batch_flush(void);

/* font.c */
extern int font_atlas_dirty, font_atlas_gen;
const unsigned char *font_atlas(int *w, int *h);

#endif
