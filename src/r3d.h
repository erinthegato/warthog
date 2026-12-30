/* r3d.h - a small software 3D renderer with a PlayStation 1 look.
 *
 * It draws into a 480x272 picture with 15-bit colour (5 bits each for red, green, blue),
 * which the platform then shows at double size. Like the PS1 it uses:
 *  - textures that are not perspective corrected, so they wobble a little (can be turned off)
 *  - corners snapped to whole pixels, so shapes jitter a little as they move (can be turned off)
 *  - dithering when colours are shaded
 *  - point-sampled (blocky) textures with see-through holes
 * Triangles are collected during the frame and drawn in horizontal bands, so several CPU cores
 * can draw at the same time (see plat_parallel). */
#ifndef R3D_H_INCLUDED
#define R3D_H_INCLUDED

#include <stdint.h>

#define R3D_W 480
#define R3D_H 272

typedef uint16_t px16;   /* red bits 0-4, green 5-9, blue 10-14, bit 15 = solid (0 = see-through) */
#define PX16(r, g, b) ((px16)((((unsigned)(r) >> 3) & 31u) | ((((unsigned)(g) >> 3) & 31u) << 5) | ((((unsigned)(b) >> 3) & 31u) << 10) | 0x8000u))
#define PX16_R(p) ((((p) & 31u) << 3) | (((p) & 31u) >> 2))
#define PX16_G(p) (((((p) >> 5) & 31u) << 3) | ((((p) >> 5) & 31u) >> 2))
#define PX16_B(p) (((((p) >> 10) & 31u) << 3) | ((((p) >> 10) & 31u) >> 2))

/* a texture: width and height are powers of two, pixels with bit 15 clear are holes */
typedef struct {
    int w, h, wbits, hbits;
    px16 *pix;
    unsigned rev;   /* goes up whenever the pixels are changed after loading (cv_* below do it) */
    void *gpu;      /* the graphics chip's copy (Vita only) */
    int cs;         /* canvas scale: real pixels per drawing square for the cv_* calls (0 or 1 = the same) */
} R3DTex;

R3DTex *tex_new(int wbits, int hbits);
/* a texture to draw instruments into with cv_*: positions stay in squares of a 2^wbits x 2^hbits
 * picture, but it has r3d_canvas_scale times more pixels each way (the PC sets 4, the Vita keeps 1) */
R3DTex *tex_new_canvas(int wbits, int hbits);
extern int r3d_canvas_scale;
static inline int cv_scale(const R3DTex *t) { return t->cs > 1 ? t->cs : 1; }
static inline int cv_w(const R3DTex *t) { return t->w / cv_scale(t); }
static inline int cv_h(const R3DTex *t) { return t->h / cv_scale(t); }
void tex_free(R3DTex *t);

/* a corner of a triangle. Positions are in the model's own space (metres).
 * u, v are in texture repeats (1.0 = one whole texture).
 * r, g, b: for textured triangles 128 means "texture as it is", 255 almost twice as bright;
 * for plain triangles it is simply the colour. */
typedef struct {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a;
} R3DVert;

enum {
    R3D_TEX = 1,        /* use the texture */
    R3D_TWO_SIDED = 2,  /* draw the back side too */
    R3D_HALF = 4,       /* 50% see-through */
    R3D_ADD = 8,        /* add light (glows, lights at night) */
    R3D_NO_ZWRITE = 16,
    R3D_NO_ZTEST = 32,
    R3D_NO_FOG = 64,
    R3D_SKY = 128,      /* sky: never fogged, drawn behind everything */
    R3D_DECAL = 256     /* painted on the ground (runways): wins against the ground just under it */
};

typedef struct {
    double x, y, z;            /* where the eye is (world metres; x east, y up, z north) */
    float right[3], up[3], fwd[3];
    float fov_y;               /* radians, top to bottom */
    float znear;
} R3DCam;

typedef struct {
    int affine;                /* 1 = PS1 wobbly textures */
    int snap;                  /* 1 = snap corners to whole pixels */
    int dither;                /* 1 = dither */
    int threads;               /* how many bands are drawn at once (set by the platform) */
    int gpu;                   /* 1 = let the graphics chip draw when it is ready */
    float nvg;                 /* night vision: 0 off, otherwise how much brighter (everything turns green) */
    int nvg_grey;              /* 1 = grey instead of green (the targeting pod's heat camera) */
    int fine;                  /* the graphics chip's picture has this many rows per 480x272 row (PC: the
                                  window is much bigger, so thin triangles still show); 0 or 1 on the Vita */
} R3DOptions;

extern R3DOptions r3d_opt;

void r3d_init(void);
/* start a frame: clear colour and depth */
void r3d_begin(px16 clear);
void r3d_set_camera(const R3DCam *cam);
const R3DCam *r3d_camera(void);
/* fog: everything fades to this colour from start to end metres away */
void r3d_set_fog(int r, int g, int b, float start, float end);
/* where models are placed: pos is in world metres, rot holds the model's right, up and forward
 * directions (3 floats each) in world space, scale multiplies the model's size */
void r3d_set_model(double px, double py, double pz, const float rot[9], float scale);
void r3d_set_model_identity(double px, double py, double pz);
/* add triangles: idx holds 3 corner numbers per triangle */
void r3d_draw(const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags);
void r3d_tri(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DTex *tex, int flags);
void r3d_quad(const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags);
/* draw everything collected so far (it is also called by r3d_finish) */
void r3d_flush(void);
/* wait for the triangles the other cores are still drawing, before giving them other work */
void r3d_sync(void);
/* draw the rest and clear the depth, so the next things (the cockpit) are always in front */
void r3d_clear_depth(void);
px16 *r3d_finish(void);       /* draw the rest; returns the picture */
px16 *r3d_pixels(void);

/* screen position of a world point; returns 0 if it is behind the eye.
 * sx, sy are in 480x272 pixels; depth is metres in front of the eye */
int r3d_project(double x, double y, double z, float *sx, float *sy, float *depth);
/* for the tests (drawing on the CPU only): how far in front of the eye the nearest thing drawn at
 * that pixel (480x272) is, in metres; 1e9 if nothing, -1 if it can't be told */
float r3d_depth_at(int x, int y);
/* screen position of a point in the current model's space */
int r3d_project_model(float x, float y, float z, float *sx, float *sy, float *depth);

/* which renderer draws the 3D: "CPU", or "GPU" on the Vita when the graphics chip is used */
const char *r3d_mode(void);
void r3d_gpu_retry(void);   /* the Settings switch was turned on: try the graphics chip again next start */

/* stats from the last frame */
extern int r3d_stat_tris, r3d_stat_drawn;

/* Recording (graphics chip only): pieces of the scene that do not depend on each other can be worked
 * out on all cores at once. Each piece is recorded on whichever core runs it, then this core sends the
 * recordings in order with r3d_rec_send, so the picture is the same as drawing them one by one.
 * r3d_rec_ok says whether recording can be used this frame (otherwise draw the usual way). */
typedef struct {
    float xf[12];             /* the piece's own model placement */
    int lane, seg0, nseg, tris, drawn;
} R3DRec;
int r3d_rec_ok(void);
/* 1 when the graphics chip draws the 3D picture: the other cores are then free between pictures
 * (the software drawing keeps them busy drawing the picture) */
int r3d_uses_gpu(void);
void r3d_rec_reset(void);     /* this core, before a set of pieces (the last set must be sent already) */
void r3d_rec_begin(R3DRec *r);               /* any core: the start of one piece */
void r3d_rec_model(R3DRec *r, double px, double py, double pz, const float rot[9], float scale);
void r3d_rec_model_identity(R3DRec *r, double px, double py, double pz);
void r3d_rec_draw(R3DRec *r, const R3DVert *v, int nv, const uint16_t *idx, int ntri, const R3DTex *tex, int flags);
void r3d_rec_quad(R3DRec *r, const R3DVert *a, const R3DVert *b, const R3DVert *c, const R3DVert *d, const R3DTex *tex, int flags);
void r3d_rec_end(R3DRec *r);
void r3d_rec_send(const R3DRec *r);          /* this core, in drawing order */

/* ---- drawing flat 2D things into a texture (for instrument faces and screens) ---- */
void cv_clear(R3DTex *t, px16 c);
void cv_rect(R3DTex *t, int x, int y, int w, int h, px16 c);
void cv_tri(R3DTex *t, float x0, float y0, float x1, float y1, float x2, float y2, px16 c);
void cv_line(R3DTex *t, float x0, float y0, float x1, float y1, float width, px16 c);
void cv_circle(R3DTex *t, float cx, float cy, float r, px16 c);
void cv_ring(R3DTex *t, float cx, float cy, float r, float width, px16 c);
/* 5x7 pixel letters, scale 1 = 6 pixels per letter */
void cv_text(R3DTex *t, int x, int y, int scale, px16 c, const char *s);
void cv_text_c(R3DTex *t, int cx, int y, int scale, px16 c, const char *s);
int cv_text_w(int scale, const char *s);

/* small vector helpers */
static inline void v3_set(float *o, float x, float y, float z) { o[0] = x; o[1] = y; o[2] = z; }
static inline float v3_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void v3_cross(float *o, const float *a, const float *b)
{
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
void v3_norm(float *v);
/* rotation from heading (0 = north, turning right), pitch (nose up) and bank (right wing down) */
void rot_from_hpb(float *rot9, float heading, float pitch, float bank);

#endif
