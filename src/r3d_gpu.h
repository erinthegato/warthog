/* r3d_gpu.h - lets r3d.c hand finished triangles to the Vita's graphics chip (r3d_gxm.c).
 *
 * r3d.c still turns the models into screen triangles on the CPU (placing, clipping, snapping), exactly
 * as before. In GPU mode it does not fill in the pixels itself: it writes the 3 corners of each triangle
 * here, and r3d_gxm.c has the graphics chip draw them into a 480x272 picture with the same PS1 look
 * (blocky textures, dithering, 15-bit colour, fog). Only built for the Vita (R3D_GPU is defined there). */
#ifndef R3D_GPU_H
#define R3D_GPU_H

#include <stdint.h>
#include "r3d.h"

/* one corner as the graphics chip reads it (32 bytes) */
typedef struct {
    float x, y, z, w;          /* clip-space position */
    float u, v;                /* texture position in repeats */
    uint8_t r, g, b, a;        /* colour; a = how solid (255, or 128 for half see-through) */
    uint8_t fr, fg, fb, ff;    /* fog colour and how much fog (0..255) */
} R3DGVert;

/* how a triangle is drawn */
enum {
    G_BLEND_MASK = 3,          /* 0 solid, 1 half see-through, 2 add light */
    G_ZTEST = 4,
    G_ZWRITE = 8,
    G_DEPTH_ONLY = 16          /* only the depth is written (the second half of a ground marking) */
};

extern int r3d_gpu;            /* 1 = the graphics chip draws the 3D picture */

int r3dg_init(void);           /* 1 if the graphics chip is ready; otherwise the CPU keeps drawing */
const char *r3dg_status(void); /* a short note on why it is or isn't used */
int r3dg_ready(void);          /* 1 if r3dg_init worked */
void r3dg_skip(const char *why);   /* not starting it (status says why) */
void r3dg_retry(void);         /* forget that it crashed before, so the next start tries again */
void r3dg_begin(px16 clear, int dither);
/* room for 3 corners of one triangle (NULL if the frame is full) */
R3DGVert *r3dg_tri(const R3DTex *tex, int state);
/* room for n corners (a whole number of triangles) drawn the same way; NULL if the frame is full */
R3DGVert *r3dg_tris(const R3DTex *tex, int state, int n);
void r3dg_clear_depth(void);
void r3dg_finish(void);        /* sends the frame's 3D to the graphics chip */
int r3dg_has_picture(void);    /* a picture was drawn this frame and is waiting to be shown */
void r3dg_show(float sx, float sy);   /* draws it on the screen, sx/sy times bigger */
void r3dg_forget(R3DTex *t);   /* a texture is being freed */

#endif
