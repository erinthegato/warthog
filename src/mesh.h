/* mesh.h - building 3D models out of boxes, slabs and tubes, and drawing them lit by the sun */
#ifndef MESH_H
#define MESH_H

#include "r3d.h"
#include "platform.h"

typedef struct {
    float p[3], n[3];
    float u, v;
    uint8_t c[3];
    uint8_t glow;          /* 1 = not shaded (lights, screens) */
} MVert;

typedef struct {
    MVert *v;
    int nv, vcap;
    uint16_t *idx;
    int ni, icap;
    const R3DTex *tex;
    int flags;             /* R3D_* */
} Mesh;

void mesh_init(Mesh *m, const R3DTex *tex, int flags);
void mesh_free(Mesh *m);
void mesh_clear(Mesh *m);
int mesh_vert(Mesh *m, float x, float y, float z, const float *n, float u, float v, u32 col);
void mesh_tri(Mesh *m, int a, int b, int c);
/* a flat four-cornered face. If inside is given, the face is turned to look away from that point;
 * otherwise the corners go anticlockwise as seen from the front. uv may be NULL. */
void mesh_quad(Mesh *m, const float *p0, const float *p1, const float *p2, const float *p3,
               const float *inside, const float *uv, u32 col);
void mesh_tri3(Mesh *m, const float *p0, const float *p1, const float *p2, const float *inside, u32 col);
/* a box from its middle and half sizes */
void mesh_box(Mesh *m, float cx, float cy, float cz, float hx, float hy, float hz, u32 col);
/* a solid between a four-cornered outline and the same outline moved by off */
void mesh_slab(Mesh *m, const float pts[4][3], const float *off, u32 col);
/* a tube along z made of rings; ring i is at z[i], middle (0, y[i]), half sizes rx[i], ry[i].
 * sides is the number of faces round. cols[i*sides + k] colours each face (or NULL for col) */
void mesh_tube(Mesh *m, int rings, const float *z, const float *y, const float *rx, const float *ry,
               int sides, float xoff, u32 col, const u32 *cols, int close_ends);
/* mark the last n corners as glowing (not shaded) */
void mesh_glow_last(Mesh *m, int n);

/* how a mesh is placed: rot holds right, up, forward (3 floats each) */
typedef struct {
    double x, y, z;
    float rot[9];
} Xform;

void xf_identity(Xform *x);
/* place child (given in parent's space) inside parent: out = parent * child */
void xf_mul(Xform *out, const Xform *parent, const Xform *child);
/* rotations about the model's x (right), y (up) and z (forward) axes, in place, at pivot (px, py, pz) */
void xf_local(Xform *out, const Xform *parent, float px, float py, float pz, int axis, float angle);

/* draw lit by the scene's sun; tint multiplies the colours (128 = as is) */
void mesh_draw(const Mesh *m, const Xform *xf);
void mesh_draw_ex(const Mesh *m, const Xform *xf, const R3DTex *tex, int flags, float bright);

#endif
