/* model.c - builds each plane's 3D model from its numbers in planes.c, plus cabins and people */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "model.h"
#include "b1b.h"
#include "tex.h"
#include "scene.h"
#include "a10_data.h"
#include "f18_data.h"
#include "ah64_data.h"
#include "heli.h"
/* where the back cockpit ends and the front one starts (the body is cut there for the back seat) */
#define AH64_BACK_PIT_Z 2.735f  /* just past the clear blast shield between the seats, keeping all of its frame */
#include "carrier.h"
#include "exchange.h"
#ifdef WARTHOG_PC
#include "a10_pc_data.h"
#include "f18_pc_data.h"
#include "ah64_pc_data.h"
#endif

static int g_canopy_gone;   /* the canopy was blown off (an ejection) */

static PlaneModel g_models[NUM_PLANES];   /* the detailed model, made in Blender (models/a10.blend) */
static PlaneModel g_far[NUM_PLANES];      /* the simple model built from shapes in code, for far away */
static Mesh g_stores[STORE_ALL];
static int g_stores_built;

/* beyond this distance from the camera the simple model is drawn (metres) */
#define FAR_MODEL_DIST g_far_dist
static float g_far_dist = 140.0f;
void model_set_far_dist(float d) { g_far_dist = d > 0 ? d : 140.0f; }

#ifdef WARTHOG_PC
/* the PC's higher-detail A-10 (src/pc/a10_pc_data.c), drawn for planes closer than HI_MODEL_DIST */
static PlaneModel g_hi[NUM_PLANES];
static Mesh g_stores_hi[STORE_ALL];
static int g_stores_hi_built;
#define HI_MODEL_DIST 90.0f
int pc_plane_hi(void);   /* plat_pc.c: Settings > PC display > Plane detail */
#endif

typedef char a10_stations_match[(AC_STATIONS == A10_NUM_STATIONS) ? 1 : -1];

static u32 shade_col(u32 c, float k)
{
    int r = (int)(COL_R(c) * k), g = (int)(COL_G(c) * k), b = (int)(COL_B(c) * k);
    return RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

/* an octagon facing forward (+z) or back, for engine intakes and exhausts */
static void disc(Mesh *m, float x, float y, float z, float r, int forward, u32 col)
{
    float c[3] = {x, y, z};
    float in[3] = {x, y, forward ? z - 1 : z + 1};
    for (int k = 0; k < 8; k++) {
        float a0 = (k + 0.5f) / 8 * 6.2831853f, a1 = (k + 1.5f) / 8 * 6.2831853f;
        float p0[3] = {x + cosf(a0) * r, y + sinf(a0) * r, z}, p1[3] = {x + cosf(a1) * r, y + sinf(a1) * r, z};
        mesh_tri3(m, c, p0, p1, in, col);
    }
}

/* a wing-like slab: root and tip leading/trailing edges, thickness up */
static void wing_slab(Mesh *m, float x0, float y0, float le0, float te0, float x1, float y1, float le1, float te1, float t, u32 col)
{
    float p[4][3] = {{x0, y0 - t * 0.5f, le0}, {x1, y1 - t * 0.5f, le1}, {x1, y1 - t * 0.5f, te1}, {x0, y0 - t * 0.5f, te0}};
    float off[3] = {0, t, 0};
    mesh_slab(m, p, off, col);
}

static void pod(Mesh *m, float x, float y, float zf, float len, float r, u32 col, u32 dark)
{
    float z[4] = {zf, zf - len * 0.25f, zf - len * 0.8f, zf - len};
    float yy[4] = {y, y, y, y};
    float rx[4] = {r * 0.92f, r, r * 0.9f, r * 0.62f};
    mesh_tube(m, 4, z, yy, rx, rx, 8, x, col, NULL, 0);
    disc(m, x, y, zf - 0.02f, r * 0.92f, 1, dark);
    disc(m, x, y, zf - len + 0.02f, r * 0.62f, 0, shade_col(dark, 1.4f));
}

static void wheel(Mesh *m, float x, float y, float z, float r, float w)
{
    mesh_box(m, x, y, z, w * 0.5f, r, r * 0.85f, RGB(30, 30, 32));
    mesh_box(m, x, y, z, w * 0.52f, r * 0.45f, r * 0.4f, RGB(170, 170, 175));
}

static void build_cabin(PlaneModel *pm, const PlaneSpec *s);

/* the A-10: straight wing, two engines high on the back, twin tails, bubble canopy, big gun in the nose.
 * Plane space: x right, y up, z forward, middle of the body at 0. */
static void build_a10(PlaneModel *pm, const PlaneSpec *s)
{
    float L = s->length, H = s->fus_h;
    float zn = L * 0.5f, zt = -L * 0.5f;
    u32 body = s->col_body, dark = s->col_stripe, tail = s->col_tail;
    u32 belly = shade_col(body, 1.08f);
    u32 grey = RGB(110, 114, 118), black = RGB(30, 30, 32);

    /* ---- body ---- */
    {
        float z[9]  = {zn,      zn - 0.8f, zn - 1.9f, zn - 4.2f, 0.6f,  -2.8f, -5.2f, zt + 1.1f, zt};
        float y[9]  = {-0.12f, -0.08f,    0.0f,      0.02f,     0.02f, 0.06f, 0.14f, 0.22f,     0.28f};
        float rx[9] = {0.18f,   0.5f,      0.72f,     0.8f,      0.82f, 0.74f, 0.52f, 0.3f,      0.1f};
        float ry[9] = {0.18f,   0.5f,      0.74f,     0.86f,     0.9f,  0.8f,  0.55f, 0.32f,     0.14f};
        u32 cols[8 * 8];
        for (int i = 0; i < 8; i++)
            for (int k = 0; k < 8; k++) cols[i * 8 + k] = (k >= 4 && k <= 6) ? belly : body;
        mesh_tube(&pm->fus, 9, z, y, rx, ry, 8, 0, body, cols, 1);
        /* the dark anti-glare panel in front of the canopy */
        float p[4][3] = {{-0.28f, 0.66f, zn - 2.0f}, {0.28f, 0.66f, zn - 2.0f}, {0.2f, 0.52f, zn - 0.95f}, {-0.2f, 0.52f, zn - 0.95f}};
        float off[3] = {0, 0.04f, 0};
        mesh_slab(&pm->fus, p, off, dark);
    }
    /* the GAU-8 gun barrels poking out under the nose */
    {
        float z[2] = {zn + 0.75f, zn - 0.2f}, y[2] = {-0.2f, -0.2f}, r[2] = {0.09f, 0.11f};
        mesh_tube(&pm->fus, 2, z, y, r, r, 6, -0.04f, black, NULL, 1);
    }
    /* canopy: a bubble, hinged at the back so the front lifts */
    mesh_init(&pm->canopy, NULL, R3D_HALF | R3D_TWO_SIDED);
    {
        float z[5] = {zn - 1.95f, zn - 2.35f, zn - 3.3f, zn - 4.15f, zn - 4.55f};
        float y[5] = {0.7f, 0.78f, 0.84f, 0.8f, 0.72f};
        float rx[5] = {0.3f, 0.52f, 0.58f, 0.52f, 0.3f};
        float ry[5] = {0.12f, 0.42f, 0.5f, 0.42f, 0.14f};
        mesh_tube(&pm->canopy, 5, z, y, rx, ry, 8, 0, RGB(70, 95, 120), NULL, 0);
        pm->canopy_hinge[0] = 0;
        pm->canopy_hinge[1] = 0.86f;
        pm->canopy_hinge[2] = zn - 4.5f;
        /* the frame bow behind the pilot's head stays put */
        float p[4][3] = {{-0.55f, 0.6f, zn - 4.25f}, {0.55f, 0.6f, zn - 4.25f}, {0.45f, 1.18f, zn - 4.25f}, {-0.45f, 1.18f, zn - 4.25f}};
        float off[3] = {0, 0, -0.12f};
        mesh_slab(&pm->fus, p, off, dark);
        /* the hump behind the canopy */
        float q[4][3] = {{-0.4f, 0.62f, zn - 4.35f}, {0.4f, 0.62f, zn - 4.35f}, {0.25f, 0.62f, zn - 6.8f}, {-0.25f, 0.62f, zn - 6.8f}};
        float off2[3] = {0, 0.42f, 0};
        mesh_slab(&pm->fus, q, off2, body);
    }

    /* ---- wing: straight and long, flaps inboard, ailerons out at the tips ---- */
    float b = s->wing_area / s->chord, hb = b * 0.5f;
    pm->span = b;
    float cr = s->chord * 1.15f, ct = s->chord * 0.72f;
    float wy = -H * 0.28f, dih = 0.035f;
    pm->wing_y = wy;
    float zw = s->wing_x * L;
    float le_r = zw + 0.35f * cr;
    float xr = 0.7f, t = cr * 0.13f;
    float xc = 2.4f;   /* end of the flat middle section */
    u32 wingc = shade_col(body, 0.96f);
#define LE(x) (le_r - 0.02f * ((x) - xr))
#define CH(x) (cr + (ct - cr) * ((x) - xr) / (hb - xr))
#define WY(x) (wy + ((x) > xc ? dih * ((x) - xc) : 0))
    for (int side = 0; side < 2; side++) {
        float sg = side ? 1.0f : -1.0f;
        float xm = xr + (hb - xr) * 0.58f;
        /* inner wing: flat middle, then a little dihedral */
        wing_slab(&pm->wing, sg * xr, WY(xr), LE(xr), LE(xr) - CH(xr) * 0.72f, sg * xc, WY(xc), LE(xc), LE(xc) - CH(xc) * 0.72f, t, wingc);
        wing_slab(&pm->wing, sg * xc, WY(xc), LE(xc), LE(xc) - CH(xc) * 0.72f, sg * xm, WY(xm), LE(xm), LE(xm) - CH(xm) * 0.72f, t * 0.9f, wingc);
        wing_slab(&pm->flap[side], sg * xr, WY(xr), LE(xr) - CH(xr) * 0.72f, LE(xr) - CH(xr), sg * xm, WY(xm), LE(xm) - CH(xm) * 0.72f, LE(xm) - CH(xm), t * 0.45f, wingc);
        pm->flap_hinge[side][0] = sg * (xr + xm) * 0.5f;
        pm->flap_hinge[side][1] = WY((xr + xm) * 0.5f);
        pm->flap_hinge[side][2] = (LE(xr) - CH(xr) * 0.72f + LE(xm) - CH(xm) * 0.72f) * 0.5f;
        /* outer wing and aileron, with the drooped wing tip */
        wing_slab(&pm->wing, sg * xm, WY(xm), LE(xm), LE(xm) - CH(xm) * 0.72f, sg * hb, WY(hb), LE(hb), LE(hb) - CH(hb) * 0.72f, t * 0.75f, wingc);
        wing_slab(&pm->ail[side], sg * xm, WY(xm), LE(xm) - CH(xm) * 0.72f, LE(xm) - CH(xm), sg * hb, WY(hb), LE(hb) - CH(hb) * 0.72f, LE(hb) - CH(hb), t * 0.4f, wingc);
        pm->ail_hinge[side][0] = sg * (xm + hb) * 0.5f;
        pm->ail_hinge[side][1] = WY((xm + hb) * 0.5f);
        pm->ail_hinge[side][2] = (LE(xm) - CH(xm) * 0.72f + LE(hb) - CH(hb) * 0.72f) * 0.5f;
        {
            float p[4][3] = {{sg * hb, WY(hb) - t * 0.35f, LE(hb)}, {sg * (hb + 0.35f), WY(hb) - t * 0.9f, LE(hb) - 0.2f},
                             {sg * (hb + 0.35f), WY(hb) - t * 0.9f, LE(hb) - CH(hb) * 0.9f}, {sg * hb, WY(hb) - t * 0.35f, LE(hb) - CH(hb)}};
            float off[3] = {0, t * 0.55f, 0};
            mesh_slab(&pm->wing, p, off, wingc);
        }
        pm->light_tip[side][0] = sg * (hb + 0.4f);
        pm->light_tip[side][1] = WY(hb) - t * 0.4f;
        pm->light_tip[side][2] = LE(hb) - CH(hb) * 0.3f;
        /* the main wheel fairings under the wing */
        {
            float x = sg * 2.25f;
            float z[4] = {LE(2.25f) + 0.6f, LE(2.25f) - 0.2f, LE(2.25f) - 1.8f, LE(2.25f) - 2.6f};
            float yy[4] = {wy - 0.2f, wy - 0.25f, wy - 0.25f, wy - 0.15f};
            float rx[4] = {0.18f, 0.34f, 0.34f, 0.12f}, ry[4] = {0.15f, 0.3f, 0.3f, 0.1f};
            mesh_tube(&pm->wing, 4, z, yy, rx, ry, 8, x, wingc, NULL, 1);
        }
        /* three pylons under each wing */
        for (int k = 0; k < 3; k++) {
            float x = sg * (3.3f + k * 1.35f);
            float xa = fabsf(x);
            float p[4][3] = {{x - 0.05f, WY(xa) - t * 0.5f, LE(xa) - 0.3f}, {x + 0.05f, WY(xa) - t * 0.5f, LE(xa) - 0.3f},
                             {x + 0.05f, WY(xa) - t * 0.5f, LE(xa) - 1.9f}, {x - 0.05f, WY(xa) - t * 0.5f, LE(xa) - 1.9f}};
            float off[3] = {0, -0.22f, 0};
            mesh_slab(&pm->wing, p, off, grey);
        }
    }
    /* wing box through the body, so no gap shows from the cockpit */
    wing_slab(&pm->wing, -xr, wy, le_r, le_r - cr * 0.72f, xr, wy, le_r, le_r - cr * 0.72f, t, wingc);

    /* ---- engines: two big pods high on the back, held up by short pylons ---- */
    {
        float r = 0.64f, len = 3.9f, ex = 1.3f, ey = 0.92f, zf = -1.3f;
        for (int side = 0; side < 2; side++) {
            float sg = side ? 1.0f : -1.0f;
            pod(&pm->fus, sg * ex, ey, zf, len, r, grey, black);
            float p[4][3] = {{sg * 0.4f, 0.55f, zf - 0.9f}, {sg * (ex - 0.3f), ey - 0.25f, zf - 0.9f},
                             {sg * (ex - 0.3f), ey - 0.25f, zf - 2.9f}, {sg * 0.4f, 0.55f, zf - 2.9f}};
            float off[3] = {0, 0.14f, 0};
            mesh_slab(&pm->fus, p, off, body);
        }
    }

    /* ---- tail: a flat tail plane with a fin and rudder at each end ---- */
    float hs = 2.85f, ctr = 1.75f, hy = 0.32f;
    float hle = zt + 0.3f + ctr;
    for (int side = 0; side < 2; side++) {
        float sg = side ? 1.0f : -1.0f;
        wing_slab(&pm->fus, 0, hy, hle, hle - ctr * 0.65f, sg * hs, hy, hle - 0.1f, hle - 0.1f - ctr * 0.65f, ctr * 0.1f, tail);
        wing_slab(&pm->elev, 0, hy, hle - ctr * 0.65f, hle - ctr, sg * hs, hy, hle - 0.1f - ctr * 0.65f, hle - 0.1f - ctr, ctr * 0.05f, tail);
    }
    pm->elev_hinge[0] = 0;
    pm->elev_hinge[1] = hy;
    pm->elev_hinge[2] = hle - ctr * 0.65f;
    {
        float fin_lo = hy - 0.75f, fin_hi = hy + s->fin_h - 0.75f;
        float cf0 = 1.9f, cf1 = 1.4f, ft = 0.12f;
        float le0 = hle + 0.1f, le1 = hle - 0.25f;
        for (int side = 0; side < 2; side++) {
            float sg = side ? 1.0f : -1.0f;
            float x = sg * hs;
            float p[4][3] = {{x - ft * 0.5f, fin_lo, le0}, {x - ft * 0.5f, fin_hi, le1}, {x - ft * 0.5f, fin_hi, le1 - cf1 * 0.62f}, {x - ft * 0.5f, fin_lo, le0 - cf0 * 0.62f}};
            float off[3] = {ft, 0, 0};
            mesh_slab(&pm->fus, p, off, tail);
            Mesh *rm = side ? &pm->rud2 : &pm->rud;
            float q[4][3] = {{x - ft * 0.3f, fin_lo, le0 - cf0 * 0.62f}, {x - ft * 0.3f, fin_hi, le1 - cf1 * 0.62f},
                             {x - ft * 0.3f, fin_hi, le1 - cf1}, {x - ft * 0.3f, fin_lo, le0 - cf0}};
            float off2[3] = {ft * 0.6f, 0, 0};
            mesh_slab(rm, q, off2, tail);
            float *hg = side ? pm->rud2_hinge : pm->rud_hinge;
            hg[0] = x; hg[1] = (fin_lo + fin_hi) * 0.5f; hg[2] = (le0 - cf0 * 0.62f + le1 - cf1 * 0.62f) * 0.5f;
        }
        pm->light_tail[0] = 0;
        pm->light_tail[1] = 0.3f;
        pm->light_tail[2] = zt - 0.05f;
        pm->light_top[0] = 0;
        pm->light_top[1] = 1.08f;
        pm->light_top[2] = -2.0f;
    }

    /* ---- wheels: mains fold forward into the wing fairings, nose wheel is off to the right ---- */
    {
        float gh = s->gear_h, wr = 0.42f;
        float zmain = LE(2.25f) - 0.9f;
        for (int side = 0; side < 2; side++) {
            float sg = side ? 1.0f : -1.0f;
            float x = sg * 2.25f, wy0 = -gh + wr;
            float p[4][3] = {{x - 0.07f, wy - 0.3f, zmain + 0.05f}, {x + 0.07f, wy - 0.3f, zmain + 0.05f}, {x + 0.07f, wy0, zmain}, {x - 0.07f, wy0, zmain}};
            float off[3] = {0, 0, 0.16f};
            mesh_slab(&pm->gear, p, off, grey);
            wheel(&pm->gear, x, wy0, zmain, wr, 0.3f);
        }
        float zg = zn - 2.6f, xg = 0.32f, nwr = 0.34f;
        float p[4][3] = {{xg - 0.05f, -H * 0.4f, zg}, {xg + 0.05f, -H * 0.4f, zg}, {xg + 0.05f, -gh + nwr, zg}, {xg - 0.05f, -gh + nwr, zg}};
        float off[3] = {0, 0, 0.12f};
        mesh_slab(&pm->gear, p, off, grey);
        wheel(&pm->gear, xg, -gh + nwr, zg + 0.05f, nwr, 0.24f);
    }
#undef LE
#undef CH
#undef WY
    pm->light_bottom[0] = 0;
    pm->light_bottom[1] = -H * 0.5f - 0.06f;
    pm->light_bottom[2] = -1.0f;
    pm->light_land[0] = 0.3f;
    pm->light_land[1] = -H * 0.4f;
    pm->light_land[2] = zn - 2.4f;
    pm->nprops = 0;
}

static void mesh_from_data(Mesh *m, const A10Mesh *d)
{
    if (d->textured) {
        /* the plane's paint; a see-through part keeps its own flags */
        m->tex = tex_a10_skin();
        m->flags |= R3D_TEX;
    }
    for (int i = 0; i < d->nv; i++) {
        const A10Vert *v = &d->v[i];
        mesh_vert(m, v->p[0], v->p[1], v->p[2], v->n, v->t[0], v->t[1], RGB(v->c[0], v->c[1], v->c[2]));
    }
    for (int i = 0; i + 2 < d->ni; i += 3) mesh_tri(m, d->idx[i], d->idx[i + 1], d->idx[i + 2]);
}

static void copy3(float *o, const float *p) { o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; }

/* the Super Hornet for far away (past FAR_MODEL_DIST): a few hundred triangles of tubes and slabs,
 * the same size and colours as the Blender model, with its moving parts on the same hinges */
static void build_f18_far(PlaneModel *pm, const PlaneSpec *s)
{
    u32 body = s->col_body, dark = shade_col(body, 0.8f), glass = RGB(40, 50, 62), noz = RGB(70, 70, 74);
    /* the fuselage, nose to tail, wider than tall where the engines sit side by side */
    static const float z[8] = {9.2f, 7.6f, 5.2f, 2.4f, -1.5f, -5.5f, -8.2f, -9.0f};
    static const float y[8] = {0.05f, 0.15f, 0.2f, 0.15f, 0.05f, 0.05f, 0.0f, 0.0f};
    static const float rx[8] = {0.05f, 0.45f, 0.78f, 1.25f, 1.45f, 1.35f, 1.2f, 1.15f};
    static const float ry[8] = {0.05f, 0.45f, 0.7f, 0.8f, 0.78f, 0.7f, 0.6f, 0.55f};
    mesh_tube(&pm->fus, 8, z, y, rx, ry, 8, 0, body, NULL, 1);
    mesh_box(&pm->fus, 0, 0.95f, 3.3f, 0.45f, 0.32f, 1.4f, glass);            /* the canopy */
    mesh_box(&pm->fus, -0.6f, 0, -9.15f, 0.5f, 0.5f, 0.2f, noz);              /* the nozzles */
    mesh_box(&pm->fus, 0.6f, 0, -9.15f, 0.5f, 0.5f, 0.2f, noz);
    float th[3] = {0, 0.12f, 0};
    for (int sd = -1; sd <= 1; sd += 2) {
        float g = (float)sd;
        /* the wing and its leading edge extension */
        float w[4][3] = {{g * 1.3f, -0.05f, 0.9f}, {g * 6.8f, -0.05f, -2.5f}, {g * 6.8f, -0.05f, -3.8f}, {g * 1.3f, -0.05f, -3.6f}};
        mesh_slab(&pm->wing, w, th, body);
        float lx[4][3] = {{g * 0.7f, 0.1f, 5.2f}, {g * 1.5f, 0.0f, 1.2f}, {g * 1.4f, 0.0f, 0.6f}, {g * 0.9f, 0.1f, 2.0f}};
        mesh_slab(&pm->fus, lx, th, dark);
        /* the canted fins */
        float f[4][3] = {{g * 1.0f, 0.6f, -3.8f}, {g * 2.1f, 3.6f, -6.4f}, {g * 2.1f, 3.6f, -7.9f}, {g * 1.0f, 0.6f, -7.4f}};
        float ft[3] = {0.12f, 0, 0};
        mesh_slab(&pm->fus, f, ft, body);
        /* the all-moving tailplanes */
        float t[4][3] = {{g * 1.1f, -0.1f, -5.9f}, {g * 3.4f, -0.1f, -7.6f}, {g * 3.4f, -0.1f, -8.6f}, {g * 1.1f, -0.1f, -8.7f}};
        mesh_slab(&pm->elev, t, th, body);
        /* the main wheels */
        mesh_box(&pm->gear, g * 1.6f, -1.3f, -1.2f, 0.08f, 0.7f, 0.08f, RGB(200, 200, 200));
        mesh_box(&pm->gear, g * 1.7f, -1.7f, -1.2f, 0.15f, 0.33f, 0.33f, RGB(30, 30, 30));
    }
    mesh_box(&pm->gear, 0, -1.3f, 6.3f, 0.06f, 0.7f, 0.06f, RGB(200, 200, 200));   /* the nose wheel */
    mesh_box(&pm->gear, 0, -1.75f, 6.3f, 0.12f, 0.28f, 0.28f, RGB(30, 30, 30));
    copy3(pm->elev_hinge, F18_HINGES[A10_H_ELEV]);
    copy3(pm->rud_hinge, F18_HINGES[A10_H_RUD_L]);
    copy3(pm->rud2_hinge, F18_HINGES[A10_H_RUD_R]);
    copy3(pm->canopy_hinge, F18_HINGES[A10_H_CANOPY]);
    copy3(pm->light_tip[0], F18_LIGHTS[A10_L_TIP_L]);
    copy3(pm->light_tip[1], F18_LIGHTS[A10_L_TIP_R]);
    copy3(pm->light_tail, F18_LIGHTS[A10_L_TAIL]);
    copy3(pm->light_top, F18_LIGHTS[A10_L_TOP]);
    copy3(pm->light_bottom, F18_LIGHTS[A10_L_BOTTOM]);
    copy3(pm->light_land, F18_LIGHTS[A10_L_LANDING]);
    pm->span = s->wing_area / s->chord;
    pm->wing_y = 0.0f;
    pm->nprops = 0;
    pm->has_stores = 0;
}

/* the detailed A-10 from src/a10_data.c (made by tools/blender/export_a10.py); P is A10_PARTS,
   or on the PC the finer A10_PARTS_HI */
static void build_a10_blender(PlaneModel *pm, const PlaneSpec *s, const A10Mesh *P,
                              const float (*HG)[3], const float (*LT)[3])
{
    mesh_from_data(&pm->fus, &P[A10_BODY]);
    mesh_from_data(&pm->wing, &P[A10_WING]);
    mesh_from_data(&pm->pylons, &P[A10_PYLONS]);
    mesh_from_data(&pm->gun, &P[A10_GUN]);
    /* the GAU-8's barrels are black, not the body's grey */
    pm->gun.tex = NULL;
    pm->gun.flags &= ~R3D_TEX;
    for (int i = 0; i < pm->gun.nv; i++) {
        pm->gun.v[i].c[0] = 24; pm->gun.v[i].c[1] = 24; pm->gun.v[i].c[2] = 26;
    }
    mesh_from_data(&pm->flap[0], &P[A10_FLAP_L]);
    mesh_from_data(&pm->flap[1], &P[A10_FLAP_R]);
    mesh_from_data(&pm->ail[0], &P[A10_AIL_L]);
    mesh_from_data(&pm->ail[1], &P[A10_AIL_R]);
    mesh_from_data(&pm->elev, &P[A10_ELEV]);
    mesh_from_data(&pm->rud, &P[A10_RUD_L]);
    mesh_from_data(&pm->rud2, &P[A10_RUD_R]);
    /* clear glass: its faint colour is added to what is behind, so the cockpit shows through */
    mesh_init(&pm->canopy, NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_from_data(&pm->canopy, &P[A10_CANOPY]);
    mesh_from_data(&pm->gear, &P[A10_GEAR]);
    /* the windscreen in front of the canopy: clear glass too */
    mesh_init(&pm->glass, NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_from_data(&pm->glass, &P[A10_GLASS]);
    copy3(pm->flap_hinge[0], HG[A10_H_FLAP_L]);
    copy3(pm->flap_hinge[1], HG[A10_H_FLAP_R]);
    copy3(pm->ail_hinge[0], HG[A10_H_AIL_L]);
    copy3(pm->ail_hinge[1], HG[A10_H_AIL_R]);
    copy3(pm->elev_hinge, HG[A10_H_ELEV]);
    copy3(pm->rud_hinge, HG[A10_H_RUD_L]);
    copy3(pm->rud2_hinge, HG[A10_H_RUD_R]);
    copy3(pm->canopy_hinge, HG[A10_H_CANOPY]);
    copy3(pm->gun_hinge, HG[A10_H_GUN]);
    copy3(pm->light_tip[0], LT[A10_L_TIP_L]);
    copy3(pm->light_tip[1], LT[A10_L_TIP_R]);
    copy3(pm->light_tail, LT[A10_L_TAIL]);
    copy3(pm->light_top, LT[A10_L_TOP]);
    copy3(pm->light_bottom, LT[A10_L_BOTTOM]);
    copy3(pm->light_land, LT[A10_L_LANDING]);
    pm->span = s->wing_area / s->chord;
    /* how high the outer wing sits (the wing camera looks from just above it) */
    {
        const A10Mesh *w = &P[A10_WING];
        float sum = 0;
        int n = 0;
        for (int i = 0; i < w->nv; i++)
            if (fabsf(w->v[i].p[0]) > pm->span * 0.42f) { sum += w->v[i].p[1]; n++; }
        pm->wing_y = n ? sum / n : 1.1f;
    }
    pm->nprops = 0;
    pm->has_stores = 1;
}

static void init_meshes(PlaneModel *pm)
{
    mesh_init(&pm->fus, NULL, 0);
    mesh_init(&pm->glass, TEX[T_WINDOWS], R3D_TEX);
    mesh_init(&pm->wing, NULL, 0);
    mesh_init(&pm->prop, NULL, R3D_TWO_SIDED);
    mesh_init(&pm->disc, NULL, R3D_HALF | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_init(&pm->gear, NULL, 0);
    for (int i = 0; i < 2; i++) { mesh_init(&pm->ail[i], NULL, 0); mesh_init(&pm->flap[i], NULL, 0); }
    mesh_init(&pm->elev, NULL, 0);
    mesh_init(&pm->rud, NULL, 0);
    mesh_init(&pm->rud2, NULL, 0);
    mesh_init(&pm->canopy, NULL, 0);
    mesh_init(&pm->gun, NULL, 0);
    mesh_init(&pm->pylons, NULL, 0);
    mesh_init(&pm->hook, NULL, 0);
    mesh_init(&pm->rotor, NULL, R3D_TWO_SIDED);
    mesh_init(&pm->trotor, NULL, R3D_TWO_SIDED);
    mesh_init(&pm->rotor_disc, NULL, R3D_HALF | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_init(&pm->fus_in, NULL, 0);
    mesh_init(&pm->fus_empty, NULL, 0);
}

/* the Apache: the Blender model, its rotors, and a faint disc where the blades blur */
static void build_ah64(PlaneModel *pm, const PlaneSpec *s, const A10Mesh *P, const A10Mesh *rotor, const A10Mesh *trotor)
{
    build_a10_blender(pm, s, P, AH64_HINGES, AH64_LIGHTS);
    /* the turret is the body's dark green-grey, not the A-10 gun's black */
    mesh_free(&pm->gun);
    mesh_init(&pm->gun, NULL, 0);
    mesh_from_data(&pm->gun, &P[A10_GUN]);
    mesh_from_data(&pm->rotor, rotor);
    mesh_from_data(&pm->trotor, trotor);
    copy3(pm->rotor_hub, AH64_ROTOR_HUB);
    copy3(pm->trotor_hub, AH64_TROTOR_HUB);
    copy3(pm->gun_pivot, AH64_GUN_PIVOT);
    /* the blur: a thin disc, darker towards the tips where the blades sweep the most air */
    const float R = 7.3f, y = AH64_ROTOR_HUB[1] + 0.05f;
    int c0 = mesh_vert(&pm->rotor_disc, 0, y, 0, 0, 0, 0, RGB(40, 42, 40));
    for (int k = 0; k < 24; k++) {
        float a = k * 6.2831853f / 24;
        mesh_vert(&pm->rotor_disc, R * sinf(a), y, R * cosf(a), 0, 0, 0, RGB(70, 72, 68));
    }
    for (int k = 0; k < 24; k++) mesh_tri(&pm->rotor_disc, c0, c0 + 1 + k, c0 + 1 + (k + 1) % 24);
    pm->span = 5.2f;   /* the stub wings */
    /* the body seen from the back seat: all but the back cockpit (its own panel, seat, pilot and
     * frames), which the cockpit draws itself, so the front cockpit, the gunner, the nose and the
     * turret are seen past the panel */
    const Mesh *f = &pm->fus;
    Mesh *fi = &pm->fus_in;
    for (int i = 0; i < f->nv; i++) {
        const MVert *v = &f->v[i];
        int k = mesh_vert(fi, v->p[0], v->p[1], v->p[2], v->n, v->u, v->v, RGB(v->c[0], v->c[1], v->c[2]));
        fi->v[k].glow = v->glow;
    }
    for (int i = 0; i + 2 < f->ni; i += 3) {
        const float *a = f->v[f->idx[i]].p, *b = f->v[f->idx[i + 1]].p, *c = f->v[f->idx[i + 2]].p;
        float mx = (a[0] + b[0] + c[0]) / 3, my = (a[1] + b[1] + c[1]) / 3, mz = (a[2] + b[2] + c[2]) / 3;
        if (fabsf(mx) < 0.62f && my > -0.35f && my < 1.5f && mz > 0.8f && mz < AH64_BACK_PIT_Z) continue;
        mesh_tri(fi, f->idx[i], f->idx[i + 1], f->idx[i + 2]);
    }
    /* and with the back seat empty: all but the pilot's flight suit, helmet and sight */
    Mesh *fe = &pm->fus_empty;
    for (int i = 0; i < f->nv; i++) {
        const MVert *v = &f->v[i];
        int k = mesh_vert(fe, v->p[0], v->p[1], v->p[2], v->n, v->u, v->v, RGB(v->c[0], v->c[1], v->c[2]));
        fe->v[k].glow = v->glow;
    }
    for (int i = 0; i + 2 < f->ni; i += 3) {
        const MVert *va = &f->v[f->idx[i]];
        const float *a = va->p, *b = f->v[f->idx[i + 1]].p, *c = f->v[f->idx[i + 2]].p;
        float mx = (a[0] + b[0] + c[0]) / 3, my = (a[1] + b[1] + c[1]) / 3, mz = (a[2] + b[2] + c[2]) / 3;
        unsigned col = (unsigned)va->c[0] << 16 | (unsigned)va->c[1] << 8 | va->c[2];
        int crew = col == 0x666147 || col == 0x525442 || col == 0x292b24;
        if (crew && fabsf(mx) < 0.3f && my > 0.1f && my < 1.2f && mz > 1.4f && mz < 2.2f) continue;
        mesh_tri(fe, f->idx[i], f->idx[i + 1], f->idx[i + 2]);
    }
}

/* the Apache for far away (past FAR_MODEL_DIST): the rotors, wings, turret and tail as they are, the
 * body as a few tubes and boxes (a few hundred triangles instead of two thousand), now that one can
 * stand parked on the ramp beside the A-10 you fly */
static void build_ah64_far(PlaneModel *pm, const PlaneSpec *s)
{
    build_ah64(pm, s, AH64_PARTS, &AH64_ROTOR, &AH64_TROTOR);
    u32 body = s->col_body, dark = shade_col(body, 0.75f), glass = RGB(40, 50, 62), tyre = RGB(30, 30, 30);
    mesh_free(&pm->fus);  mesh_init(&pm->fus, NULL, 0);
    mesh_free(&pm->fus_in); mesh_init(&pm->fus_in, NULL, 0);
    mesh_free(&pm->fus_empty); mesh_init(&pm->fus_empty, NULL, 0);
    mesh_free(&pm->glass); mesh_init(&pm->glass, NULL, 0);
    mesh_free(&pm->gear); mesh_init(&pm->gear, NULL, 0);
    /* nose sensors, the two cockpits, the engine bay, the tail boom */
    static const float z[8] = {5.4f, 4.4f, 2.5f, 0.0f, -2.0f, -4.0f, -8.6f, -9.7f};
    static const float y[8] = {-0.3f, -0.1f, 0.1f, 0.25f, 0.3f, 0.6f, 0.8f, 1.0f};
    static const float rx[8] = {0.15f, 0.5f, 0.6f, 0.85f, 0.8f, 0.35f, 0.22f, 0.1f};
    static const float ry[8] = {0.15f, 0.55f, 0.85f, 1.0f, 0.9f, 0.45f, 0.3f, 0.2f};
    mesh_tube(&pm->fus, 8, z, y, rx, ry, 6, 0, body, NULL, 1);
    mesh_box(&pm->fus, 0, 0.75f, 2.6f, 0.42f, 0.38f, 1.4f, glass);            /* the canopies */
    mesh_box(&pm->fus, -1.0f, 0.75f, -0.6f, 0.32f, 0.34f, 1.2f, dark);         /* the engines */
    mesh_box(&pm->fus, 1.0f, 0.75f, -0.6f, 0.32f, 0.34f, 1.2f, dark);
    mesh_box(&pm->fus, 0, 1.45f, 0, 0.15f, 0.3f, 0.15f, dark);                 /* the mast */
    float fin[4][3] = {{0, 0.8f, -8.3f}, {0, 2.3f, -9.3f}, {0, 2.3f, -10.0f}, {0, 0.9f, -9.7f}};
    float ft[3] = {0.1f, 0, 0};
    mesh_slab(&pm->fus, fin, ft, body);
    for (int sd = -1; sd <= 1; sd += 2) {   /* the main wheels */
        mesh_box(&pm->gear, sd * 1.05f, -1.1f, 2.4f, 0.06f, 0.55f, 0.06f, dark);
        mesh_box(&pm->gear, sd * 1.12f, -1.6f, 2.4f, 0.12f, 0.3f, 0.3f, tyre);
    }
    mesh_box(&pm->gear, 0, -0.75f, -8.9f, 0.05f, 0.35f, 0.05f, dark);          /* the tail wheel */
    mesh_box(&pm->gear, 0, -1.0f, -9.0f, 0.08f, 0.17f, 0.17f, tyre);
    /* the rotors as plain blades (they turn about the same hubs), no pylons or stores out there */
    u32 blade = RGB(34, 36, 34);
    mesh_free(&pm->rotor); mesh_init(&pm->rotor, NULL, R3D_TWO_SIDED);
    const float hy = AH64_ROTOR_HUB[1] + 0.15f;
    mesh_box(&pm->rotor, 0, hy, 0, 5.3f, 0.03f, 0.25f, blade);
    mesh_box(&pm->rotor, 0, hy, 0, 0.25f, 0.03f, 5.3f, blade);
    mesh_free(&pm->trotor); mesh_init(&pm->trotor, NULL, R3D_TWO_SIDED);
    const float *t = AH64_TROTOR_HUB;
    mesh_box(&pm->trotor, t[0] - 0.05f, t[1], t[2], 0.03f, 1.3f, 0.12f, blade);
    mesh_box(&pm->trotor, t[0] - 0.05f, t[1], t[2], 0.03f, 0.12f, 1.3f, blade);
    mesh_free(&pm->pylons); mesh_init(&pm->pylons, NULL, 0);
    pm->has_stores = 0;
}


/* ---- the B-1B Lancer: a long blended body, four engines in pairs under the wing roots, a tall
 * swept fin, and swing wings (ail[0] left / ail[1] right) that turn about ail_hinge with the
 * wing sweep (b1b.c) ---- */
static const float B1B_LAD_TOP[3] = {-1.55f, 0.25f, 16.2f};
static const float B1B_LAD_FOOT[3] = {-3.55f, -3.40f, 16.0f};
static Mesh g_b1b_lad;
static int g_b1b_lad_built;

static void build_b1b(PlaneModel *pm, const PlaneSpec *s)
{
    u32 body = s->col_body, dark = shade_col(body, 0.80f), light = shade_col(body, 1.12f);
    u32 stripe = s->col_stripe, glass = RGB(38, 50, 62), tire = RGB(28, 28, 30), strut = RGB(150, 154, 158);
    float th[3] = {0, 0.28f, 0};

    /* the fuselage: pointed nose, wide blended middle, long tapered tail cone */
    static const float z[13] = {22.1f, 21.0f, 19.4f, 17.6f, 15.4f, 12.5f, 8.0f, 2.0f, -5.0f, -11.0f, -15.5f, -19.5f, -22.1f};
    static const float y[13] = {0.0f, 0.05f, 0.15f, 0.25f, 0.30f, 0.35f, 0.35f, 0.30f, 0.20f, 0.10f, 0.0f, -0.10f, -0.20f};
    static const float rx[13] = {0.06f, 0.35f, 0.78f, 1.18f, 1.55f, 2.0f, 2.75f, 3.1f, 3.0f, 2.5f, 1.9f, 1.0f, 0.28f};
    static const float ry[13] = {0.06f, 0.38f, 0.72f, 0.95f, 1.15f, 1.35f, 1.65f, 1.8f, 1.7f, 1.45f, 1.1f, 0.65f, 0.22f};
    mesh_tube(&pm->fus, 13, z, y, rx, ry, 10, 0, body, NULL, 1);
    /* the dorsal hump behind the cockpit and the flat belly where the bays sit */
    mesh_box(&pm->fus, 0, 1.72f, 12.2f, 0.72f, 0.36f, 3.2f, body);
    mesh_box(&pm->fus, 0, -1.62f, 0, 1.9f, 0.34f, 8.2f, dark);
    mesh_box(&pm->fus, 0, -1.94f, 0, 1.15f, 0.03f, 7.6f, shade_col(body, 0.58f));   /* the bay door line */
    /* the cockpit glazing: windscreen panes (clear glass) and dark side windows */
    float ws[2][4][3] = {
        {{-1.02f, 1.18f, 17.0f}, {-0.06f, 1.18f, 17.1f}, {-0.06f, 1.80f, 17.8f}, {-0.70f, 1.80f, 17.75f}},
        {{0.06f, 1.18f, 17.1f}, {1.02f, 1.18f, 17.0f}, {0.70f, 1.80f, 17.75f}, {0.06f, 1.80f, 17.8f}}
    };
    u32 wg = RGB(34, 48, 66);
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 2; k++)
            mesh_tri3(&pm->glass, ws[i][0], ws[i][1 + k], ws[i][2 + k], NULL, wg);
    for (int sd = -1; sd <= 1; sd += 2) {
        float g = (float)sd;
        mesh_box(&pm->fus, g * 1.20f, 1.02f, 17.25f, 0.07f, 0.20f, 0.55f, glass);
        /* engine pods, two a side under the wing root */
        float px[2] = {3.9f, 5.9f}, pz[4] = {2.2f, -1.0f, -5.0f, -7.5f};
        float py[4] = {-0.82f, -0.88f, -0.88f, -0.80f};
        float prx[4] = {0.52f, 0.62f, 0.60f, 0.48f}, pry[4] = {0.60f, 0.72f, 0.70f, 0.54f};
        for (int e = 0; e < 2; e++) {
            mesh_tube(&pm->fus, 4, pz, py, prx, pry, 8, g * px[e], body, NULL, 0);
            mesh_box(&pm->fus, g * px[e], -0.82f, 2.28f, 0.38f, 0.42f, 0.06f, RGB(22, 24, 26));
            mesh_box(&pm->fus, g * px[e], -0.80f, -7.62f, 0.32f, 0.36f, 0.10f, RGB(60, 60, 64));
        }
        /* wing glove fairing into the fuselage */
        float gl[4][3] = {{g * 1.2f, 0.62f, 6.4f}, {g * 2.9f, 0.62f, 6.0f}, {g * 2.9f, 0.62f, -2.5f}, {g * 1.2f, 0.62f, -3.6f}};
        mesh_slab(&pm->fus, gl, th, body);
        /* main gear: two struts a side */
        float gx[2] = {3.4f, 4.6f}, gz[2] = {1.9f, -3.4f};
        for (int k = 0; k < 2; k++) {
            mesh_box(&pm->gear, g * gx[k], -2.1f, gz[k], 0.09f, 0.75f, 0.09f, strut);
            mesh_box(&pm->gear, g * gx[k], -2.85f, gz[k], 0.24f, 0.55f, 0.55f, tire);
        }
    }
    /* the tall swept fin and its dark tip band */
    float fin[4][3] = {{-0.11f, 1.6f, -13.0f}, {-0.11f, 9.2f, -20.4f}, {-0.11f, 9.2f, -21.9f}, {-0.11f, 1.4f, -17.6f}};
    float foff[3] = {0.22f, 0, 0};
    mesh_slab(&pm->fus, fin, foff, body);
    mesh_box(&pm->fus, 0, 9.05f, -21.2f, 0.13f, 0.10f, 0.75f, stripe);
    /* tailplanes (the all-moving stabilisers move with pitch) */
    for (int sd = -1; sd <= 1; sd += 2) {
        float g = (float)sd;
        float t[4][3] = {{g * 1.0f, 0.50f, -15.0f}, {g * 7.8f, 0.50f, -19.3f}, {g * 7.8f, 0.50f, -20.6f}, {g * 1.0f, 0.50f, -18.2f}};
        float tth[3] = {0, 0.16f, 0};
        mesh_slab(&pm->elev, t, tth, body);
        /* the swing wing, built extended (15 degrees) about its pivot at the root */
        wing_slab(&pm->ail[sd < 0 ? 0 : 1], g * 2.9f, 0.62f, 6.0f, -2.5f, g * 20.95f, 0.48f, 1.16f, -3.24f, 0.30f, light);
        pm->ail_hinge[sd < 0 ? 0 : 1][0] = g * 2.9f;
        pm->ail_hinge[sd < 0 ? 0 : 1][1] = 0.62f;
        pm->ail_hinge[sd < 0 ? 0 : 1][2] = 2.5f;
        pm->flap_hinge[sd < 0 ? 0 : 1][0] = g * 2.9f;
        pm->flap_hinge[sd < 0 ? 0 : 1][1] = 0.62f;
        pm->flap_hinge[sd < 0 ? 0 : 1][2] = 2.5f;
    }
    /* nose gear: twin wheels */
    mesh_box(&pm->gear, 0, -1.9f, 18.4f, 0.10f, 0.95f, 0.10f, strut);
    mesh_box(&pm->gear, -0.34f, -2.85f, 18.4f, 0.17f, 0.55f, 0.55f, tire);
    mesh_box(&pm->gear, 0.34f, -2.85f, 18.4f, 0.17f, 0.55f, 0.55f, tire);
    /* hinges and lights */
    pm->elev_hinge[0] = 0; pm->elev_hinge[1] = 0.50f; pm->elev_hinge[2] = -16.0f;
    pm->rud_hinge[0] = 0; pm->rud_hinge[1] = 5.0f; pm->rud_hinge[2] = -18.0f;
    pm->canopy_hinge[0] = 0; pm->canopy_hinge[1] = 1.86f; pm->canopy_hinge[2] = 18.1f;
    pm->light_tip[0][0] = -20.9f; pm->light_tip[0][1] = 0.48f; pm->light_tip[0][2] = -1.0f;
    pm->light_tip[1][0] = 20.9f; pm->light_tip[1][1] = 0.48f; pm->light_tip[1][2] = -1.0f;
    pm->light_tail[0] = 0; pm->light_tail[1] = 3.0f; pm->light_tail[2] = -22.0f;
    pm->light_top[0] = 0; pm->light_top[1] = 2.15f; pm->light_top[2] = 2.0f;
    pm->light_bottom[0] = 0; pm->light_bottom[1] = -1.95f; pm->light_bottom[2] = 1.0f;
    pm->light_land[0] = 0; pm->light_land[1] = -2.4f; pm->light_land[2] = 18.8f;
    pm->span = 41.9f;
    pm->wing_y = 0.62f;
    pm->nprops = 0;
    pm->has_stores = 0;
    pm->cab_floor_y = -0.10f;
    pm->cab_eye_h = B1B_WALK_EYE;
    pm->cab_half_w = B1B_CAB_HALF_W;
}

static void build(PlaneModel *pm, int type)
{
    const PlaneSpec *s = &PLANES[type];
    tex_init();
    init_meshes(pm);
    if (s->engines == ENG_REAR_PODS) {
        build_a10_blender(pm, s, A10_PARTS, A10_HINGES, A10_LIGHTS);
        build_cabin(pm, s);
        pm->built = 1;
#ifdef WARTHOG_PC
        PlaneModel *hm = &g_hi[type];
        init_meshes(hm);
        build_a10_blender(hm, s, A10_PARTS_HI, A10_HINGES, A10_LIGHTS);
        build_cabin(hm, s);
        hm->built = 1;
#endif
        /* and the simple one for far away */
        PlaneModel *fm = &g_far[type];
        init_meshes(fm);
        build_a10(fm, s);
        build_cabin(fm, s);
        fm->built = 1;
        return;
    }
    if (type == PLANE_AH64) {
        build_ah64(pm, s, AH64_PARTS, &AH64_ROTOR, &AH64_TROTOR);
        build_cabin(pm, s);
        pm->built = 1;
#ifdef WARTHOG_PC
        PlaneModel *hm = &g_hi[type];
        init_meshes(hm);
        build_ah64(hm, s, AH64_PARTS_HI, &AH64_ROTOR_HI, &AH64_TROTOR_HI);
        build_cabin(hm, s);
        hm->built = 1;
#endif
        PlaneModel *fm = &g_far[type];
        init_meshes(fm);
        build_ah64_far(fm, s);
        build_cabin(fm, s);
        fm->built = 1;
        return;
    }
    if (type == PLANE_B1B) {
        build_b1b(pm, s);
        pm->built = 1;
#ifdef WARTHOG_PC
        PlaneModel *hm = &g_hi[type];
        init_meshes(hm);
        build_b1b(hm, s);
        hm->built = 1;
#endif
        PlaneModel *fm = &g_far[type];
        init_meshes(fm);
        build_b1b(fm, s);
        fm->built = 1;
        return;
    }
    if (type == PLANE_F18) {
        build_a10_blender(pm, s, F18_PARTS, F18_HINGES, F18_LIGHTS);
        mesh_from_data(&pm->hook, &F18_HOOK);
        copy3(pm->hook_hinge, F18_HOOK_HINGE);
        build_cabin(pm, s);
        pm->built = 1;
#ifdef WARTHOG_PC
        PlaneModel *hm = &g_hi[type];
        init_meshes(hm);
        build_a10_blender(hm, s, F18_PARTS_HI, F18_HINGES, F18_LIGHTS);
        mesh_from_data(&hm->hook, &F18_HOOK_HI);
        copy3(hm->hook_hinge, F18_HOOK_HINGE);
        build_cabin(hm, s);
        hm->built = 1;
#endif
        PlaneModel *fm = &g_far[type];
        init_meshes(fm);
        build_f18_far(fm, s);
        build_cabin(fm, s);
        fm->built = 1;
        return;
    }

    float L = s->length, H = s->fus_h, W = H * (s->power > 0 && s->num_engines == 1 ? 0.9f : 0.95f);
    float zn = L * 0.5f, zt = -L * 0.5f, nl = s->nose_len * L, tl = s->tail_len * L;
    int jet = s->engines == ENG_TAIL_JETS || s->engines == ENG_WING_JETS;
    int ga = s->engines == ENG_NOSE_PROP;
    u32 body = s->col_body, stripe = s->col_stripe, tail = s->col_tail;
    u32 belly = jet || s->windows ? shade_col(body, 0.82f) : body;
    u32 glass = RGB(45, 60, 80);
    u32 grey = RGB(150, 152, 158), dark = RGB(35, 35, 40);

    /* ---- fuselage: rings from nose to tail ---- */
    float z[10], y[10], sx[10], sy[10];
    int n = 0;
#define RING(zz, yy, a, b) (z[n] = (zz), y[n] = (yy), sx[n] = (a), sy[n] = (b), n++)
    int glass_seg[3] = {-1, -1, -1};
    if (ga) {
        RING(zn, -0.05f * H, 0.45f, 0.45f);
        RING(zn - nl * 0.45f, -0.02f * H, 0.85f, 0.85f);
        RING(zn - nl, 0, 1, 1);
        glass_seg[0] = n - 1;
        RING(zn - nl - L * 0.24f, 0, 1, 1);
        RING(zt + tl, 0.02f * H, 0.85f, 0.8f);
        RING(zt + 0.12f * L, 0.18f * H, 0.35f, 0.4f);
        RING(zt, 0.28f * H, 0.08f, 0.15f);
    } else if (jet) {
        RING(zn, -0.12f * H, 0.04f, 0.04f);
        RING(zn - nl * 0.22f, -0.07f * H, 0.55f, 0.55f);
        glass_seg[1] = n - 1;
        RING(zn - nl * 0.55f, -0.01f * H, 0.9f, 0.92f);
        glass_seg[2] = n - 1;
        RING(zn - nl, 0, 1, 1);
        RING(zt + tl, 0, 1, 1);
        RING(zt + tl * 0.45f, 0.12f * H, 0.62f, 0.58f);
        RING(zt, 0.3f * H, 0.12f, 0.16f);
    } else {
        RING(zn, -0.1f * H, 0.08f, 0.08f);
        RING(zn - nl * 0.3f, -0.05f * H, 0.62f, 0.64f);
        glass_seg[1] = n - 1;
        RING(zn - nl * 0.7f, 0, 0.94f, 0.96f);
        glass_seg[2] = n - 1;
        RING(zn - nl, 0, 1, 1);
        RING(zt + tl, 0, 1, 1);
        RING(zt + tl * 0.45f, 0.12f * H, 0.6f, 0.56f);
        RING(zt, 0.3f * H, 0.12f, 0.16f);
    }
#undef RING
    float rx[10], ry[10];
    u32 cols[10 * 8];
    for (int i = 0; i < n; i++) { rx[i] = sx[i] * W * 0.5f; ry[i] = sy[i] * H * 0.5f; }
    for (int i = 0; i + 1 < n; i++)
        for (int k = 0; k < 8; k++) {
            u32 c = (k >= 4 && k <= 6) ? belly : body;
            int mid = z[i] <= zn - nl + 0.01f && z[i + 1] >= zt + tl - 0.01f;
            if ((k == 4 || k == 6) && mid && s->windows) c = stripe;
            if (ga && mid && (k == 4 || k == 6)) c = stripe;
            if (i == glass_seg[0] && (k <= 3 || k == 7)) c = glass;
            if (i == glass_seg[1] && k <= 2) c = glass;
            if (i == glass_seg[2] && (k == 0 || k == 2)) c = glass;
            cols[i * 8 + k] = c;
        }
    mesh_tube(&pm->fus, n, z, y, rx, ry, 8, 0, body, cols, 1);
    /* passenger windows along both sides */
    if (s->windows) {
        float za = zn - nl - 0.6f, zb = zt + tl + 0.8f;
        float xw = W * 0.5f * 0.924f + 0.02f, y0 = 0.02f * H, y1 = 0.15f * H;
        float reps = (za - zb) / 3.4f;
        for (int side = -1; side <= 1; side += 2) {
            float p0[3] = {side * xw, y0, zb}, p1[3] = {side * xw, y0, za}, p2[3] = {side * xw, y1, za}, p3[3] = {side * xw, y1, zb};
            float in[3] = {0, (y0 + y1) / 2, (za + zb) / 2};
            float uv[8] = {0, 1, reps, 1, reps, 0, 0, 0};
            mesh_quad(&pm->glass, p0, p1, p2, p3, in, uv, RGB(255, 255, 255));
        }
    }

    /* ---- wings ---- */
    float b = s->wing_area / s->chord, hb = b * 0.5f;
    pm->span = b;
    float cr = s->chord * (jet ? 1.45f : 1.05f), ct = s->chord * (jet ? 0.45f : 0.75f);
    float sweep = jet ? 0.45f : 0.0f;
    float dih = s->high_wing ? 0.02f : 0.08f;
    float wy = s->high_wing ? H * 0.5f : -H * 0.33f;
    pm->wing_y = wy;
    float zw = (s->wing_x) * L;
    float le_r = zw + 0.25f * cr;
    float xr = W * 0.3f;
    float t = cr * 0.12f;
    u32 wingc = s->high_wing && !s->windows ? body : shade_col(body, 0.95f);
    for (int side = 0; side < 2; side++) {
        float sg = side ? 1.0f : -1.0f;
        float xm = xr + (hb - xr) * 0.55f;
#define LE(x) (le_r - tanf(sweep) * ((x) - xr))
#define CH(x) (cr + (ct - cr) * ((x) - xr) / (hb - xr))
#define WY(x) (wy + dih * ((x) - xr))
        /* inner part: to 75% chord, then the flap */
        wing_slab(&pm->wing, sg * xr, WY(xr), LE(xr), LE(xr) - CH(xr) * 0.75f, sg * xm, WY(xm), LE(xm), LE(xm) - CH(xm) * 0.75f, t, wingc);
        wing_slab(&pm->flap[side], sg * xr, WY(xr), LE(xr) - CH(xr) * 0.75f, LE(xr) - CH(xr), sg * xm, WY(xm), LE(xm) - CH(xm) * 0.75f, LE(xm) - CH(xm), t * 0.5f, wingc);
        pm->flap_hinge[side][0] = sg * (xr + xm) * 0.5f;
        pm->flap_hinge[side][1] = WY((xr + xm) * 0.5f);
        pm->flap_hinge[side][2] = (LE(xr) - CH(xr) * 0.75f + LE(xm) - CH(xm) * 0.75f) * 0.5f;
        /* outer part and the aileron */
        wing_slab(&pm->wing, sg * xm, WY(xm), LE(xm), LE(xm) - CH(xm) * 0.75f, sg * hb, WY(hb), LE(hb), LE(hb) - CH(hb) * 0.75f, t * 0.75f, wingc);
        wing_slab(&pm->ail[side], sg * xm, WY(xm), LE(xm) - CH(xm) * 0.75f, LE(xm) - CH(xm), sg * hb, WY(hb), LE(hb) - CH(hb) * 0.75f, LE(hb) - CH(hb), t * 0.4f, wingc);
        pm->ail_hinge[side][0] = sg * (xm + hb) * 0.5f;
        pm->ail_hinge[side][1] = WY((xm + hb) * 0.5f);
        pm->ail_hinge[side][2] = (LE(xm) - CH(xm) * 0.75f + LE(hb) - CH(hb) * 0.75f) * 0.5f;
        pm->light_tip[side][0] = sg * (hb + 0.05f);
        pm->light_tip[side][1] = WY(hb);
        pm->light_tip[side][2] = LE(hb) - CH(hb) * 0.3f;
        /* high-wing GA planes have a strut down to the fuselage */
        if (s->high_wing && !jet) {
            float xs = xr + (hb - xr) * 0.45f;
            float p[4][3] = {{sg * W * 0.45f, -H * 0.3f, LE(xs) - CH(xs) * 0.3f}, {sg * xs, WY(xs) - t * 0.5f, LE(xs) - CH(xs) * 0.3f},
                             {sg * xs, WY(xs) - t * 0.5f, LE(xs) - CH(xs) * 0.3f - 0.12f}, {sg * W * 0.45f, -H * 0.3f, LE(xs) - CH(xs) * 0.3f - 0.12f}};
            float off[3] = {0, 0.07f, 0};
            mesh_slab(&pm->wing, p, off, grey);
        }
    }
    /* the wing box through the fuselage, so no gap shows from the cockpit */
    wing_slab(&pm->wing, -xr, wy, le_r, le_r - cr * 0.75f, xr, wy, le_r, le_r - cr * 0.75f, t, wingc);

    /* ---- tail ---- */
    float fin_base = H * 0.3f;
    float cf = L * (ga ? 0.16f : 0.13f);
    float fin_le0 = zt + 0.02f * L + cf, fin_back = ga ? 0.5f : 0.9f;
    float fin_le1 = fin_le0 - s->fin_h * fin_back, cf1 = cf * 0.62f;
    float ft = 0.1f + H * 0.03f;
    {
        /* fixed front 70%, rudder the back 30% */
        float p[4][3] = {{-ft * 0.5f, fin_base - 0.3f, fin_le0}, {-ft * 0.5f, fin_base + s->fin_h, fin_le1},
                         {-ft * 0.5f, fin_base + s->fin_h, fin_le1 - cf1 * 0.7f}, {-ft * 0.5f, fin_base - 0.3f, fin_le0 - cf * 0.7f}};
        float off[3] = {ft, 0, 0};
        mesh_slab(&pm->fus, p, off, tail);
        float q[4][3] = {{-ft * 0.3f, fin_base - 0.3f, fin_le0 - cf * 0.7f}, {-ft * 0.3f, fin_base + s->fin_h, fin_le1 - cf1 * 0.7f},
                         {-ft * 0.3f, fin_base + s->fin_h, fin_le1 - cf1}, {-ft * 0.3f, fin_base - 0.3f, fin_le0 - cf}};
        float off2[3] = {ft * 0.6f, 0, 0};
        mesh_slab(&pm->rud, q, off2, tail);
        pm->rud_hinge[0] = 0;
        pm->rud_hinge[1] = fin_base;
        pm->rud_hinge[2] = fin_le0 - cf * 0.7f;
        pm->light_tail[0] = 0;
        pm->light_tail[1] = fin_base * 0.6f;
        pm->light_tail[2] = zt - 0.1f;
        pm->light_top[0] = 0;
        pm->light_top[1] = H * 0.5f + 0.06f;
        pm->light_top[2] = 0;
    }
    float ttail = s->engines == ENG_TAIL_JETS;
    float hs = b * (jet ? 0.17f : 0.18f);
    float ctr = s->chord * (jet ? 0.75f : 0.6f);
    float hy = ttail ? fin_base + s->fin_h : (jet ? H * 0.15f : H * 0.12f);
    float hle = ttail ? fin_le1 : zt + 0.04f * L + ctr;
    float hsweep = jet ? 0.5f : 0.0f;
    for (int side = 0; side < 2; side++) {
        float sg = side ? 1.0f : -1.0f;
        float le1 = hle - tanf(hsweep) * hs;
        wing_slab(&pm->fus, 0, hy, hle, hle - ctr * 0.62f, sg * hs, hy + (jet ? 0.08f : 0) * hs, le1, le1 - ctr * 0.62f * 0.7f, ctr * 0.1f, ttail ? tail : body);
        wing_slab(&pm->elev, 0, hy, hle - ctr * 0.62f, hle - ctr, sg * hs, hy + (jet ? 0.08f : 0) * hs, le1 - ctr * 0.62f * 0.7f, le1 - ctr * 0.7f, ctr * 0.05f, ttail ? tail : body);
    }
    pm->elev_hinge[0] = 0;
    pm->elev_hinge[1] = hy;
    pm->elev_hinge[2] = hle - ctr * 0.62f;

    /* ---- engines ---- */
    pm->nprops = 0;
    if (s->engines == ENG_NOSE_PROP) {
        float zz[3] = {zn + 0.35f, zn + 0.05f, zn - 0.05f}, yy[3] = {-0.05f * H, -0.05f * H, -0.05f * H};
        float rr[3] = {0, H * 0.16f, H * 0.18f};
        mesh_tube(&pm->fus, 3, zz, yy, rr, rr, 8, 0, RGB(200, 200, 205), NULL, 0);
        pm->prop_pos[0][0] = 0; pm->prop_pos[0][1] = -0.05f * H; pm->prop_pos[0][2] = zn + 0.12f;
        pm->nprops = 1;
        pm->prop_r = 0.7f * H + 0.1f;
    } else if (s->engines == ENG_WING_PROPS) {
        float r = 0.35f + 0.025f * L, len = 0.28f * L;
        for (int side = 0; side < 2; side++) {
            float sg = side ? 1.0f : -1.0f;
            float x = sg * (W * 0.5f + 0.12f * b);
            float xa = fabsf(x);
            float yc = WY(xa) - (s->high_wing ? r * 0.55f : -r * 0.2f);
            float zf = LE(xa) + len * 0.45f;
            pod(&pm->wing, x, yc, zf, len, r, body, dark);
            pm->prop_pos[pm->nprops][0] = x; pm->prop_pos[pm->nprops][1] = yc; pm->prop_pos[pm->nprops][2] = zf + 0.15f;
            pm->nprops++;
            float zz[3] = {zf + 0.55f, zf + 0.05f, zf - 0.05f}, yy[3] = {yc, yc, yc}, rr[3] = {0, r * 0.4f, r * 0.45f};
            mesh_tube(&pm->wing, 3, zz, yy, rr, rr, 8, x, RGB(200, 200, 205), NULL, 0);
        }
        pm->prop_r = 0.07f * L + 0.4f;
    } else if (s->engines == ENG_TAIL_JETS) {
        float r = 0.022f * L + 0.25f, len = 0.2f * L;
        for (int side = 0; side < 2; side++) {
            float sg = side ? 1.0f : -1.0f;
            float x = sg * (W * 0.5f + r + 0.2f);
            float zc = zt + 0.26f * L;
            pod(&pm->fus, x, H * 0.18f, zc + len * 0.5f, len, r, grey, dark);
            float p[4][3] = {{sg * W * 0.3f, H * 0.15f, zc + len * 0.2f}, {x, H * 0.15f, zc + len * 0.2f}, {x, H * 0.15f, zc - len * 0.25f}, {sg * W * 0.3f, H * 0.15f, zc - len * 0.25f}};
            float off[3] = {0, 0.12f, 0};
            mesh_slab(&pm->fus, p, off, grey);
        }
    } else {
        float r = 0.026f * L + 0.1f, len = 0.12f * L + 1.0f;
        float spots[2] = {0.34f, 0.66f};
        int ne = s->num_engines;
        for (int e = 0; e < ne; e++) {
            float frac = ne == 2 ? 0.34f : (e < 2 ? 0.3f : 0.62f);
            (void)spots;
            float sg = (e & 1) ? 1.0f : -1.0f;
            float xa = xr + (hb - xr) * frac;
            float yc = WY(xa) - r - 0.25f;
            float zf = LE(xa) + len * 0.45f;
            pod(&pm->wing, sg * xa, yc, zf, len, r, grey, dark);
            float p[4][3] = {{sg * xa - 0.12f, yc + r * 0.6f, zf - len * 0.2f}, {sg * xa + 0.12f, yc + r * 0.6f, zf - len * 0.2f},
                             {sg * xa + 0.12f, yc + r * 0.6f, zf - len * 0.75f}, {sg * xa - 0.12f, yc + r * 0.6f, zf - len * 0.75f}};
            float off[3] = {0, WY(xa) - (yc + r * 0.6f), 0};
            mesh_slab(&pm->wing, p, off, grey);
        }
    }
    /* one propeller: blades along x and y, turning about z */
    if (pm->nprops) {
        int blades = s->engines == ENG_NOSE_PROP ? 2 : 4;
        float R = pm->prop_r;
        for (int k = 0; k < blades; k++) {
            float a = k * 6.2831853f / blades;
            float ca = cosf(a), sa = sinf(a), w = R * 0.09f;
            float p0[3] = {ca * 0.1f - sa * w, sa * 0.1f + ca * w, 0}, p1[3] = {ca * R - sa * w * 0.6f, sa * R + ca * w * 0.6f, -0.03f};
            float p2[3] = {ca * R + sa * w * 0.6f, sa * R - ca * w * 0.6f, 0.03f}, p3[3] = {ca * 0.1f + sa * w, sa * 0.1f - ca * w, 0};
            mesh_quad(&pm->prop, p0, p1, p2, p3, NULL, NULL, RGB(40, 40, 42));
        }
        for (int k = 0; k < 12; k++) {
            float a0 = k * 6.2831853f / 12, a1 = (k + 1) * 6.2831853f / 12;
            float c0[3] = {0, 0, 0}, p0[3] = {cosf(a0) * R, sinf(a0) * R, 0}, p1[3] = {cosf(a1) * R, sinf(a1) * R, 0};
            mesh_tri3(&pm->disc, c0, p0, p1, NULL, RGB(120, 120, 125));
        }
    }

    /* ---- wheels ---- */
    Mesh *gm = s->retract ? &pm->gear : &pm->fus;
    float gh = s->gear_h;
    float wr = 0.18f + 0.045f * H;
    float zmain = zw - (jet ? cr * 0.55f : cr * 0.45f);
    float xmain = s->engines == ENG_WING_PROPS && s->retract ? fabsf(pm->prop_pos[0][0]) : (s->high_wing ? W * 0.5f + 0.4f + 0.05f * L : W * 0.38f + 0.04f * L);
    float ytop = s->engines == ENG_WING_PROPS && s->retract ? pm->prop_pos[0][1] - 0.4f : -H * 0.4f;
    for (int side = 0; side < 2; side++) {
        float sg = side ? 1.0f : -1.0f;
        float x = sg * xmain;
        float wy0 = -gh + wr;
        float p[4][3] = {{sg * (W * 0.35f) - 0.05f, ytop, zmain - 0.05f}, {sg * (W * 0.35f) + 0.05f, ytop, zmain - 0.05f},
                         {x + 0.05f, wy0, zmain - 0.05f}, {x - 0.05f, wy0, zmain - 0.05f}};
        if (s->retract) { p[0][0] = x - 0.06f; p[1][0] = x + 0.06f; }
        float off[3] = {0, 0, 0.1f + 0.02f * H};
        mesh_slab(gm, p, off, grey);
        int nw = L > 30 ? 2 : 1;
        for (int w = 0; w < nw; w++) wheel(gm, x + (nw == 2 ? (w ? 0.45f : -0.45f) : 0), wy0, zmain, wr, 0.18f + 0.03f * H);
        if (L > 60) {
            /* the biggest plane has two more sets under the body */
            float xi = sg * W * 0.22f;
            float pi[4][3] = {{xi - 0.06f, -H * 0.4f, zmain - 3.0f}, {xi + 0.06f, -H * 0.4f, zmain - 3.0f}, {xi + 0.06f, wy0, zmain - 3.0f}, {xi - 0.06f, wy0, zmain - 3.0f}};
            mesh_slab(gm, pi, off, grey);
            wheel(gm, xi - 0.45f, wy0, zmain - 3.0f, wr, 0.3f);
            wheel(gm, xi + 0.45f, wy0, zmain - 3.0f, wr, 0.3f);
        }
    }
    {
        float zg = ga ? zn - nl * 0.5f : zn - nl * (jet ? 0.8f : 0.7f);
        float nwr = wr * 0.8f;
        float p[4][3] = {{-0.05f, -H * 0.35f, zg}, {0.05f, -H * 0.35f, zg}, {0.05f, -gh + nwr, zg}, {-0.05f, -gh + nwr, zg}};
        float off[3] = {0, 0, 0.1f};
        mesh_slab(gm, p, off, grey);
        wheel(gm, 0, -gh + nwr, zg + 0.05f, nwr, 0.15f + 0.02f * H);
    }
    pm->light_bottom[0] = 0;
    pm->light_bottom[1] = -H * 0.5f - 0.06f;
    pm->light_bottom[2] = -L * 0.05f;
    pm->light_land[0] = 0;
    pm->light_land[1] = -H * 0.25f;
    pm->light_land[2] = zn - nl * 0.5f;
#undef LE
#undef CH
#undef WY

    build_cabin(pm, s);
    pm->built = 1;
}

/* ---------------------------------------------------------------- the cabin */

static float g_cab_mid[3];
/* cabin faces look inward, toward the middle of the cabin */
static void cab_quad(Mesh *m, const float *p0, const float *p1, const float *p2, const float *p3, const float *unused, const float *uv, u32 col)
{
    (void)unused;
    float c[3], o[3];
    for (int i = 0; i < 3; i++) {
        c[i] = (p0[i] + p1[i] + p2[i] + p3[i]) * 0.25f;
        o[i] = c[i] + (c[i] - g_cab_mid[i]);
    }
    mesh_quad(m, p0, p1, p2, p3, o, uv, col);
}

static void build_cabin(PlaneModel *pm, const PlaneSpec *s)
{
    mesh_init(&pm->cab_floor, TEX[T_CARPET], R3D_TEX);
    mesh_init(&pm->cab_wall, TEX[T_CABIN_WIN], R3D_TEX);
    mesh_init(&pm->cab_plain, NULL, 0);
    mesh_init(&pm->cab_seat, TEX[T_SEAT], R3D_TEX);
    pm->nseats = 0;
    pm->seat = NULL;
    if (!s->cabin) return;
    float H = s->fus_h, W = H * 0.95f;
    float hw = W * 0.5f * 0.9f;           /* inside half width */
    float fy = -H * 0.32f;                /* floor */
    float cy = H * 0.42f;                 /* ceiling */
    float eye = fminf(1.6f, (cy - fy) * 0.86f);
    pm->cab_floor_y = fy;
    pm->cab_eye_h = eye;
    pm->cab_half_w = hw;
    float zf = s->cabin_front, zb = s->cabin_back;
    g_cab_mid[0] = 0; g_cab_mid[1] = (fy + cy) * 0.5f; g_cab_mid[2] = (zf + zb) * 0.5f;
    u32 white = RGB(255, 255, 255);
    /* the floor */
    {
        float p0[3] = {-hw, fy, zb}, p1[3] = {hw, fy, zb}, p2[3] = {hw, fy, zf}, p3[3] = {-hw, fy, zf};
        float in[3] = {0, fy - 1, (zf + zb) / 2};
        float uv[8] = {0, 0, hw * 2, 0, hw * 2, zf - zb, 0, zf - zb};
        cab_quad(&pm->cab_floor, p0, p1, p2, p3, in, uv, white);
    }
    /* walls with windows, leaning in toward the ceiling */
    float wy0 = fy + 0.55f, wy1 = fy + 0.55f + fminf(1.0f, (cy - fy) * 0.5f);
    float pitch = 0.9f;
    int nwin = (int)((zf - zb - 1.0f) / pitch);
    for (int side = -1; side <= 1; side += 2) {
        float x = side * hw;
        float in[3] = {0, (fy + cy) / 2, (zf + zb) / 2};
        /* below and above the window band */
        float a0[3] = {x, fy, zb}, a1[3] = {x, fy, zf}, a2[3] = {x, wy0, zf}, a3[3] = {x, wy0, zb};
        cab_quad(&pm->cab_plain, a0, a1, a2, a3, in, NULL, RGB(205, 200, 192));
        float b0[3] = {x, wy1, zb}, b1[3] = {x, wy1, zf}, b2[3] = {x * 0.8f, cy, zf}, b3[3] = {x * 0.8f, cy, zb};
        cab_quad(&pm->cab_plain, b0, b1, b2, b3, in, NULL, RGB(225, 222, 215));
        /* overhead bins */
        float c0[3] = {x * 0.98f, wy1 + 0.25f, zb}, c1[3] = {x * 0.98f, wy1 + 0.25f, zf}, c2[3] = {x * 0.6f, wy1 + 0.35f, zf}, c3[3] = {x * 0.6f, wy1 + 0.35f, zb};
        if (cy - fy > 1.9f) cab_quad(&pm->cab_plain, c0, c1, c2, c3, in, NULL, RGB(235, 233, 228));
        float zz0 = zb + ((zf - zb) - nwin * pitch) * 0.5f;
        {
            float d0[3] = {x, wy0, zb}, d1[3] = {x, wy0, zz0}, d2[3] = {x, wy1, zz0}, d3[3] = {x, wy1, zb};
            cab_quad(&pm->cab_plain, d0, d1, d2, d3, in, NULL, RGB(215, 212, 205));
            float e0[3] = {x, wy0, zz0 + nwin * pitch}, e1[3] = {x, wy0, zf}, e2[3] = {x, wy1, zf}, e3[3] = {x, wy1, zz0 + nwin * pitch};
            cab_quad(&pm->cab_plain, e0, e1, e2, e3, in, NULL, RGB(215, 212, 205));
        }
        float p0[3] = {x, wy0, zz0}, p1[3] = {x, wy0, zz0 + nwin * pitch}, p2[3] = {x, wy1, zz0 + nwin * pitch}, p3[3] = {x, wy1, zz0};
        float uv[8] = {0, 1, (float)nwin, 1, (float)nwin, 0, 0, 0};
        if (side > 0) { uv[0] = (float)nwin; uv[2] = 0; uv[4] = 0; uv[6] = (float)nwin; }
        cab_quad(&pm->cab_wall, p0, p1, p2, p3, in, uv, white);
    }
    /* ceiling and the two end walls (the front one has the cockpit door) */
    {
        float in[3] = {0, fy, (zf + zb) / 2};
        float p0[3] = {-hw * 0.8f, cy, zb}, p1[3] = {hw * 0.8f, cy, zb}, p2[3] = {hw * 0.8f, cy, zf}, p3[3] = {-hw * 0.8f, cy, zf};
        cab_quad(&pm->cab_plain, p0, p1, p2, p3, in, NULL, RGB(238, 236, 232));
        for (int e = 0; e < 2; e++) {
            float zz = e ? zf : zb;
            float in2[3] = {0, (fy + cy) / 2, e ? zz - 1 : zz + 1};
            float q0[3] = {-hw, fy, zz}, q1[3] = {hw, fy, zz}, q2[3] = {hw * 0.8f, cy, zz}, q3[3] = {-hw * 0.8f, cy, zz};
            cab_quad(&pm->cab_plain, q0, q1, q2, q3, in2, NULL, RGB(200, 196, 188));
            if (e) {
                /* the cockpit door */
                float dz = zz - 0.01f;
                float r0[3] = {-0.38f, fy, dz}, r1[3] = {0.38f, fy, dz}, r2[3] = {0.38f, fy + fminf(1.9f, cy - fy - 0.05f), dz}, r3[3] = {-0.38f, fy + fminf(1.9f, cy - fy - 0.05f), dz};
                cab_quad(&pm->cab_plain, r0, r1, r2, r3, in2, NULL, RGB(120, 115, 110));
                mesh_box(&pm->cab_plain, 0.28f, fy + 1.0f, dz - 0.03f, 0.05f, 0.02f, 0.03f, RGB(200, 190, 120));
            }
        }
    }
    /* seats in rows, with one or two aisles */
    int abreast = W < 2.5f ? 2 : W < 3.6f ? 4 : W < 5.0f ? 6 : 10;
    int rows = (s->seats + abreast - 1) / abreast;
    float len = zf - zb - 1.6f;
    float sp = len / (rows > 0 ? rows : 1);
    if (sp > 1.3f) sp = 1.3f;
    float seat_w = fminf(0.55f, (hw * 2 - (abreast >= 10 ? 1.1f : 0.55f)) / abreast);
    pm->seat = malloc(sizeof(float[3]) * (rows * abreast + 1));
    for (int r = 0; r < rows; r++) {
        float z = zf - 1.2f - r * sp;
        for (int k = 0; k < abreast; k++) {
            if (pm->nseats >= s->seats) break;
            /* place seats across, leaving gaps for the aisles */
            float x;
            if (abreast <= 6) {
                int half = abreast / 2;
                x = (k < half) ? -0.3f - (half - 1 - k + 0.5f) * seat_w : 0.3f + (k - half + 0.5f) * seat_w;
            } else {
                int grp = k < 3 ? 0 : k < 7 ? 1 : 2;
                if (grp == 0) x = -0.55f - seat_w * 2 - (2 - k + 0.5f) * seat_w;
                else if (grp == 1) x = -seat_w * 2 + (k - 3 + 0.5f) * seat_w;
                else x = 0.55f + seat_w * 2 + (k - 7 + 0.5f) * seat_w;
            }
            float sy = fy + 0.45f;
            mesh_box(&pm->cab_seat, x, sy - 0.12f, z, seat_w * 0.45f, 0.08f, 0.24f, white);          /* cushion */
            mesh_box(&pm->cab_seat, x, sy + 0.32f, z - 0.25f, seat_w * 0.45f, 0.38f, 0.06f, white);   /* back */
            mesh_box(&pm->cab_plain, x, fy + 0.15f, z, 0.03f, 0.15f, 0.2f, RGB(90, 90, 95));        /* leg */
            pm->seat[pm->nseats][0] = x;
            pm->seat[pm->nseats][1] = sy;
            pm->seat[pm->nseats][2] = z;
            pm->nseats++;
        }
    }
    /* the cabin has its own lights: no sun shading inside */
    Mesh *ms[4] = {&pm->cab_floor, &pm->cab_wall, &pm->cab_plain, &pm->cab_seat};
    for (int i = 0; i < 4; i++) {
        mesh_glow_last(ms[i], ms[i]->nv);
        for (int k = 0; k < ms[i]->nv; k++) {
            MVert *v = &ms[i]->v[k];
            /* a little darker toward the floor */
            float f = 0.8f + 0.2f * (v->p[1] - fy) / (cy - fy);
            if (ms[i]->tex) f *= 0.5f;
            v->c[0] = (uint8_t)(v->c[0] * f); v->c[1] = (uint8_t)(v->c[1] * f); v->c[2] = (uint8_t)(v->c[2] * f);
        }
    }
}

const PlaneModel *model_plane(int type)
{
    if (type < 0 || type >= NUM_PLANES) type = 0;
    if (!g_models[type].built) build(&g_models[type], type);
    return &g_models[type];
}

const PlaneModel *model_plane_far(int type)
{
    const PlaneModel *pm = model_plane(type);
    if (type < 0 || type >= NUM_PLANES) type = 0;
    return g_far[type].built ? &g_far[type] : pm;
}

const Mesh *model_store(int store)
{
    if (store <= STORE_NONE || store >= STORE_ALL) return NULL;
    if (!g_stores_built) {
        for (int i = 1; i < NUM_STORES; i++) {
            mesh_init(&g_stores[i], NULL, 0);
            mesh_from_data(&g_stores[i], &A10_STORES[i].mesh);
        }
        /* the drop tank: a long grey tube with pointed ends, hanging under its pylon */
        static const float z[7] = {2.9f, 2.4f, 1.6f, -1.4f, -2.2f, -2.75f, -3.0f};
        static const float y[7] = {-0.36f, -0.36f, -0.36f, -0.36f, -0.36f, -0.36f, -0.36f};
        static const float r[7] = {0.02f, 0.2f, 0.33f, 0.33f, 0.26f, 0.12f, 0.02f};
        mesh_init(&g_stores[STORE_FUEL], NULL, 0);
        mesh_tube(&g_stores[STORE_FUEL], 7, z, y, r, r, 8, 0, RGB(150, 154, 156), NULL, 1);
        mesh_box(&g_stores[STORE_FUEL], 0, -0.06f, 0.2f, 0.06f, 0.06f, 0.9f, RGB(120, 124, 126));   /* sway brace */
        mesh_init(&g_stores[STORE_HF4], NULL, 0);
        mesh_from_data(&g_stores[STORE_HF4], &AH64_HF4);
        mesh_init(&g_stores[STORE_M261], NULL, 0);
        mesh_from_data(&g_stores[STORE_M261], &AH64_M261);
        g_stores_built = 1;
    }
    return &g_stores[store];
}

#ifdef WARTHOG_PC
/* the finer weapons for planes close by; the drop tank is the same */
static const Mesh *model_store_hi(int store)
{
    if (store <= STORE_NONE || store >= STORE_ALL) return NULL;
    if (store == STORE_FUEL) return model_store(store);
    if (!g_stores_hi_built) {
        for (int i = 1; i < NUM_STORES; i++) {
            mesh_init(&g_stores_hi[i], NULL, 0);
            mesh_from_data(&g_stores_hi[i], &A10_STORES_HI[i].mesh);
        }
        mesh_init(&g_stores_hi[STORE_HF4], NULL, 0);
        mesh_from_data(&g_stores_hi[STORE_HF4], &AH64_HF4_HI);
        mesh_init(&g_stores_hi[STORE_M261], NULL, 0);
        mesh_from_data(&g_stores_hi[STORE_M261], &AH64_M261_HI);
        g_stores_hi_built = 1;
    }
    return &g_stores_hi[store];
}
#endif

/* pylons and the weapons hanging on them (also seen from the cockpit, under the wings) */
static void draw_stores(const PlaneModel *pm, const Aircraft *a, const Xform *xf, int hi)
{
    (void)hi;
    if (!pm->has_stores) return;
    mesh_draw(&pm->pylons, xf);
    for (int i = 0; i < A10_NUM_STATIONS; i++) {
#ifdef WARTHOG_PC
        const Mesh *m = hi ? model_store_hi(a->stores[i]) : model_store(a->stores[i]);
#else
        const Mesh *m = model_store(a->stores[i]);
#endif
        if (!m) continue;
        const float *p = ac_station(a->type, i);
        Xform t = *xf;
        t.x = xf->x + xf->rot[0] * p[0] + xf->rot[3] * p[1] + xf->rot[6] * p[2];
        t.y = xf->y + xf->rot[1] * p[0] + xf->rot[4] * p[1] + xf->rot[7] * p[2];
        t.z = xf->z + xf->rot[2] * p[0] + xf->rot[5] * p[1] + xf->rot[8] * p[2];
        mesh_draw(m, &t);
    }
}

/* ---------------------------------------------------------------- drawing */

void model_glow(double x, double y, double z, float size, int r, int g, int b)
{
    const R3DCam *cam = r3d_camera();
    r3d_set_model_identity(x, y, z);
    R3DVert v[9];
    v[0] = (R3DVert){0, 0, 0, 0, 0, (uint8_t)r, (uint8_t)g, (uint8_t)b, 255};
    for (int k = 0; k < 8; k++) {
        float a = k * 0.785398f, ca = cosf(a) * size, sa = sinf(a) * size;
        v[k + 1] = (R3DVert){cam->right[0] * ca + cam->up[0] * sa, cam->right[1] * ca + cam->up[1] * sa, cam->right[2] * ca + cam->up[2] * sa,
                             0, 0, 0, 0, 0, 255};
    }
    static const uint16_t idx[24] = {0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5, 0, 5, 6, 0, 6, 7, 0, 7, 8, 0, 8, 1};
    r3d_draw(v, 9, idx, 8, NULL, R3D_ADD | R3D_NO_ZWRITE | R3D_NO_FOG | R3D_TWO_SIDED);
}

static void draw_ladder(const Xform *xf);
static float g_gun_spin;
void model_set_gun_spin(float a) { g_gun_spin = a; }
static float g_turret_az, g_turret_el;
static const Aircraft *g_empty_ac;
static void draw_f18_ladder(const Xform *xf);
static void draw_ah_steps(const Xform *xf);
static void draw_b1b_ladder(const Xform *xf);
void model_set_empty_seat(const Aircraft *a) { g_empty_ac = a; }
const Aircraft *model_empty_seat(void) { return g_empty_ac; }
void model_set_turret(float az, float el) { g_turret_az = az; g_turret_el = el; }

void model_draw_plane(const Aircraft *a, const Xform *xf, int inside, float time)
{
    const PlaneModel *pm = model_plane(a->type);
    const PlaneSpec *s = &PLANES[a->type];
    (void)time;
    int near = 1, hi = 0;
    if (!inside) {
        const R3DCam *cam = r3d_camera();
        double dx = xf->x - cam->x, dy = xf->y - cam->y, dz = xf->z - cam->z;
        double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > (double)FAR_MODEL_DIST * FAR_MODEL_DIST) { pm = model_plane_far(a->type); near = 0; }
#ifdef WARTHOG_PC
        else if (d2 < (double)HI_MODEL_DIST * HI_MODEL_DIST && g_hi[a->type].built && pc_plane_hi()) { pm = &g_hi[a->type]; hi = 1; }
#endif
    }
#ifdef WARTHOG_PC
    else if (g_hi[a->type].built && pc_plane_hi()) { pm = &g_hi[a->type]; hi = 1; }   /* the wings and weapons seen from the cockpit */
#endif
    /* (from the Apache's back seat the front cockpit, the nose and the turret are in view) */
    if (!inside || a->type == PLANE_AH64) {
        const Mesh *fm = inside && pm->fus_in.ni ? &pm->fus_in : &pm->fus;
        if (!inside && a == g_empty_ac && pm->fus_empty.ni) fm = &pm->fus_empty;
        mesh_draw(fm, xf);
        if (!inside) mesh_draw(&pm->glass, xf);
        Xform t;
        if (pm->gun.nv && a->type == PLANE_AH64) {
            /* the Apache's turret turns where the gunner (or the pilot's helmet) looks */
            Xform t1;
            xf_local(&t1, xf, pm->gun_pivot[0], pm->gun_pivot[1], pm->gun_pivot[2], 1, g_turret_az);
            xf_local(&t, &t1, pm->gun_pivot[0], pm->gun_pivot[1], pm->gun_pivot[2], 0, g_turret_el);
            mesh_draw(&pm->gun, &t);
        } else if (pm->gun.nv) {
            /* the barrels turn while the gun fires */
            xf_local(&t, xf, pm->gun_hinge[0], pm->gun_hinge[1], pm->gun_hinge[2], 2, g_gun_spin);
            mesh_draw(&pm->gun, &t);
        }
        xf_local(&t, xf, pm->elev_hinge[0], pm->elev_hinge[1], pm->elev_hinge[2], 0, -a->elev * 0.35f);
        mesh_draw(&pm->elev, &t);
        xf_local(&t, xf, pm->rud_hinge[0], pm->rud_hinge[1], pm->rud_hinge[2], 1, a->rud * 0.4f);
        mesh_draw(&pm->rud, &t);
        if (pm->rud2.nv) {
            xf_local(&t, xf, pm->rud2_hinge[0], pm->rud2_hinge[1], pm->rud2_hinge[2], 1, a->rud * 0.4f);
            mesh_draw(&pm->rud2, &t);
        }
        if (pm->canopy.nv && !g_canopy_gone) {
            /* (the Apache's door is hinged along its top, on the right side, and swings up and out) */
            if (a->type == PLANE_AH64) xf_local(&t, xf, pm->canopy_hinge[0], pm->canopy_hinge[1], pm->canopy_hinge[2], 2, a->canopy * 1.1f);
            else xf_local(&t, xf, pm->canopy_hinge[0], pm->canopy_hinge[1], pm->canopy_hinge[2], 0, a->canopy * 0.5f);
            mesh_draw(&pm->canopy, &t);
        }
        if (s->retract && a->gear > 0.02f) {
            Xform g = *xf;
            float up = (1 - a->gear) * s->gear_h * 0.85f;
            g.x += xf->rot[3] * up; g.y += xf->rot[4] * up; g.z += xf->rot[5] * up;
            mesh_draw(&pm->gear, &g);
        }
        if (pm->hook.nv) {
            /* the tailhook: up under the tail, or swung down to catch a wire */
            xf_local(&t, xf, pm->hook_hinge[0], pm->hook_hinge[1], pm->hook_hinge[2], 0, carrier_hook_angle(a));
            mesh_draw(&pm->hook, &t);
        }
        if (near && a->type == PLANE_A10) draw_ladder(xf);
        if (near && a->type == PLANE_F18) draw_f18_ladder(xf);
        if (near && a->type == PLANE_B1B) draw_b1b_ladder(xf);
        if (near && a->type == PLANE_AH64 && a->on_ground) draw_ah_steps(xf);
    }
    mesh_draw(&pm->wing, xf);
    draw_stores(pm, a, xf, hi);
    for (int side = 0; side < 2; side++) {
        Xform t;
        float sg = side ? 1.0f : -1.0f;
        float ail = sg * a->ail * 0.35f;
        if (a->type == PLANE_B1B) {
            /* the swing wing turns about its root pivot with the sweep lever */
            xf_local(&t, xf, pm->ail_hinge[side][0], pm->ail_hinge[side][1], pm->ail_hinge[side][2], 1,
                     sg * (b1b_sweep_rad() - B1B_SWEEP_MIN_DEG * 0.017453292f));
            mesh_draw(&pm->ail[side], &t);
            continue;
        }
        if (a->spd_brake > 0.01f && a->type == PLANE_A10) {
            /* the A-10's speed brakes are its ailerons splitting open, top half up and bottom half down */
            float sp = a->spd_brake * 0.55f;
            xf_local(&t, xf, pm->ail_hinge[side][0], pm->ail_hinge[side][1], pm->ail_hinge[side][2], 0, ail + sp);
            mesh_draw(&pm->ail[side], &t);
            xf_local(&t, xf, pm->ail_hinge[side][0], pm->ail_hinge[side][1], pm->ail_hinge[side][2], 0, ail - sp);
        } else {
            xf_local(&t, xf, pm->ail_hinge[side][0], pm->ail_hinge[side][1], pm->ail_hinge[side][2], 0, ail);
        }
        mesh_draw(&pm->ail[side], &t);
        xf_local(&t, xf, pm->flap_hinge[side][0], pm->flap_hinge[side][1], pm->flap_hinge[side][2], 0, -a->flaps * 0.26f);
        mesh_draw(&pm->flap[side], &t);
    }
    /* the Apache's rotors: blades turning; once up to speed they blur into a faint disc */
    if (pm->rotor.nv) {
        float nr = a->type == PLANE_AH64 ? heli_nr() : 0;
        Xform r;
        xf_local(&r, xf, pm->rotor_hub[0], pm->rotor_hub[1], pm->rotor_hub[2], 1, a->prop_spin);
        if (nr > 0.55f) {
            mesh_draw_ex(&pm->rotor, &r, NULL, pm->rotor.flags | R3D_HALF | R3D_NO_ZWRITE, 0.7f);
            mesh_draw_ex(&pm->rotor_disc, xf, NULL, pm->rotor_disc.flags, inside ? 0.25f : 0.5f * nr);
        } else mesh_draw(&pm->rotor, &r);
        if (!inside) {
            xf_local(&r, xf, pm->trotor_hub[0], pm->trotor_hub[1], pm->trotor_hub[2], 0, a->prop_spin * 4.6f);
            if (nr > 0.55f) mesh_draw_ex(&pm->trotor, &r, NULL, pm->trotor.flags | R3D_HALF | R3D_NO_ZWRITE, 0.6f);
            else mesh_draw(&pm->trotor, &r);
        }
    }
    /* propellers: blades when slow, a see-through blur when fast */
    for (int i = 0; i < pm->nprops; i++) {
        Xform p = *xf;
        p.x = xf->x + xf->rot[0] * pm->prop_pos[i][0] + xf->rot[3] * pm->prop_pos[i][1] + xf->rot[6] * pm->prop_pos[i][2];
        p.y = xf->y + xf->rot[1] * pm->prop_pos[i][0] + xf->rot[4] * pm->prop_pos[i][1] + xf->rot[7] * pm->prop_pos[i][2];
        p.z = xf->z + xf->rot[2] * pm->prop_pos[i][0] + xf->rot[5] * pm->prop_pos[i][1] + xf->rot[8] * pm->prop_pos[i][2];
        Xform r;
        xf_local(&r, &p, 0, 0, 0, 2, a->prop_spin * (i & 1 ? -1.0f : 1.0f));
        if (a->engine_rpm > 0.35f) {
            /* from the cockpit a fast prop is only a faint haze */
            if (inside) mesh_draw_ex(&pm->disc, &r, NULL, (pm->disc.flags & ~R3D_HALF) | R3D_ADD, 0.18f);
            else mesh_draw_ex(&pm->disc, &r, NULL, pm->disc.flags, 0.8f);
        } else mesh_draw(&pm->prop, &r);
    }
    /* the Hornet's afterburners: a glowing plume out of each nozzle, flickering */
    if (!inside && ac_ab_lit(a)) {
        static const float PL[3][4] = {{-8.95f, 0.62f, 255, 190}, {-9.8f, 0.5f, 255, 120}, {-10.8f, 0.32f, 200, 120}};
        for (int side = -1; side <= 1; side += 2)
            for (int k = 0; k < 3; k++) {
                float fl = 0.85f + 0.15f * sinf(time * 47.0f + k * 2.1f + side);
                float px = side * 0.54f, pz = PL[k][0];
                double wx = xf->x + xf->rot[0] * px + xf->rot[6] * pz;
                double wy = xf->y + xf->rot[1] * px + xf->rot[7] * pz;
                double wz = xf->z + xf->rot[2] * px + xf->rot[8] * pz;
                model_glow(wx, wy, wz, PL[k][1] * fl, (int)PL[k][2], (int)(PL[k][3] * fl), k == 2 ? 255 : 60);
            }
    }
}

void model_draw_lights(const Aircraft *a, const Xform *xf, float time)
{
    const PlaneModel *pm = model_plane(a->type);
    const R3DCam *cam = r3d_camera();
    float night = SL.night;
    double wx, wy, wz;
#define WORLD(p) (wx = xf->x + xf->rot[0] * (p)[0] + xf->rot[3] * (p)[1] + xf->rot[6] * (p)[2], \
                  wy = xf->y + xf->rot[1] * (p)[0] + xf->rot[4] * (p)[1] + xf->rot[7] * (p)[2], \
                  wz = xf->z + xf->rot[2] * (p)[0] + xf->rot[5] * (p)[1] + xf->rot[8] * (p)[2])
#define SIZE(base) ((base) + 0.004f * (float)sqrt((wx - cam->x) * (wx - cam->x) + (wy - cam->y) * (wy - cam->y) + (wz - cam->z) * (wz - cam->z)))
    float k = 0.35f + 0.65f * night;
    if (a->lights & LT_NAV) {
        WORLD(pm->light_tip[0]); model_glow(wx, wy, wz, SIZE(0.25f), (int)(255 * k), (int)(30 * k), (int)(20 * k));
        WORLD(pm->light_tip[1]); model_glow(wx, wy, wz, SIZE(0.25f), (int)(30 * k), (int)(255 * k), (int)(60 * k));
        WORLD(pm->light_tail); model_glow(wx, wy, wz, SIZE(0.2f), (int)(220 * k), (int)(220 * k), (int)(220 * k));
    }
    if (a->lights & LT_BEACON) {
        float ph = fmodf(time, 1.2f);
        if (ph < 0.15f) {
            WORLD(pm->light_top); model_glow(wx, wy, wz, SIZE(0.35f), 255, 40, 20);
        } else if (ph > 0.6f && ph < 0.75f) {
            WORLD(pm->light_bottom); model_glow(wx, wy, wz, SIZE(0.35f), 255, 40, 20);
        }
    }
    if (a->lights & LT_STROBE) {
        float ph = fmodf(time, 1.0f);
        if (ph < 0.06f || (ph > 0.14f && ph < 0.2f)) {
            WORLD(pm->light_tip[0]); model_glow(wx, wy, wz, SIZE(0.6f), 255, 255, 255);
            WORLD(pm->light_tip[1]); model_glow(wx, wy, wz, SIZE(0.6f), 255, 255, 255);
        }
    }
    /* the landing and taxi lights are on the nose gear, so they only shine with the gear down */
    if ((a->lights & LT_LANDING) && a->gear > 0.9f) {
        WORLD(pm->light_land);
        float d = SIZE(0.5f);
        model_glow(wx, wy, wz, d, (int)(200 * k + 40), (int)(200 * k + 40), (int)(180 * k + 30));
    }
    if ((a->lights & LT_TAXI) && a->gear > 0.9f) {
        float p[3] = {pm->light_land[0] + 0.25f, pm->light_land[1], pm->light_land[2] - 0.1f};
        WORLD(p);
        float d = SIZE(0.32f);
        model_glow(wx, wy, wz, d, (int)(170 * k + 40), (int)(170 * k + 40), (int)(150 * k + 30));
    }
#undef WORLD
#undef SIZE
}

/* ---------------------------------------------------------------- people */

static Mesh g_person_body[4], g_person_leg, g_person_head, g_seated[4];
static int g_people_built;
static const u32 SHIRTS[4] = {RGB(200, 60, 50), RGB(50, 90, 170), RGB(60, 140, 80), RGB(220, 200, 80)};

static void build_people(void)
{
    u32 skin = RGB(225, 180, 140), pants = RGB(50, 55, 75), hair = RGB(60, 40, 30);
    for (int i = 0; i < 4; i++) {
        mesh_init(&g_person_body[i], NULL, 0);
        mesh_box(&g_person_body[i], 0, 1.2f, 0, 0.21f, 0.3f, 0.12f, SHIRTS[i]);
        mesh_box(&g_person_body[i], -0.27f, 1.18f, 0, 0.06f, 0.3f, 0.07f, SHIRTS[i]);
        mesh_box(&g_person_body[i], 0.27f, 1.18f, 0, 0.06f, 0.3f, 0.07f, SHIRTS[i]);
        mesh_init(&g_seated[i], NULL, 0);
        mesh_box(&g_seated[i], 0, 0.32f, -0.08f, 0.2f, 0.28f, 0.11f, SHIRTS[i]);
        mesh_box(&g_seated[i], 0, 0.04f, 0.15f, 0.19f, 0.07f, 0.24f, pants);
        mesh_box(&g_seated[i], 0, 0.72f, -0.06f, 0.1f, 0.12f, 0.1f, skin);
        mesh_box(&g_seated[i], 0, 0.84f, -0.08f, 0.11f, 0.04f, 0.11f, (i & 1) ? hair : RGB(200, 170, 90));
    }
    mesh_init(&g_person_leg, NULL, 0);
    mesh_box(&g_person_leg, 0, -0.42f, 0, 0.08f, 0.42f, 0.09f, pants);
    mesh_init(&g_person_head, NULL, 0);
    mesh_box(&g_person_head, 0, 1.64f, 0, 0.11f, 0.13f, 0.11f, skin);
    mesh_box(&g_person_head, 0, 1.78f, -0.01f, 0.12f, 0.04f, 0.12f, hair);
    g_people_built = 1;
}

void model_draw_person(double x, double y, double z, float heading, float walk, u32 shirt)
{
    if (!g_people_built) build_people();
    Xform xf;
    xf_identity(&xf);
    xf.x = x; xf.y = y; xf.z = z;
    rot_from_hpb(xf.rot, heading, 0, 0);
    int si = 0;
    for (int i = 0; i < 4; i++) if (SHIRTS[i] == shirt) si = i;
    mesh_draw(&g_person_body[si], &xf);
    mesh_draw(&g_person_head, &xf);
    float sw = sinf(walk) * 0.5f;
    for (int side = -1; side <= 1; side += 2) {
        Xform hip = xf, l;
        hip.x += xf.rot[0] * side * 0.1f + xf.rot[3] * 0.85f;
        hip.y += xf.rot[1] * side * 0.1f + xf.rot[4] * 0.85f;
        hip.z += xf.rot[2] * side * 0.1f + xf.rot[5] * 0.85f;
        xf_local(&l, &hip, 0, 0, 0, 0, sw * side);
        mesh_draw(&g_person_leg, &l);
    }
}

void model_draw_cabin(const Aircraft *a, const Xform *xf, int pax, double eye_z)
{
    const PlaneModel *pm = model_plane(a->type);
    if (!g_people_built) build_people();
    float lit = 0.75f + 0.2f * (1 - SL.night);
    mesh_draw_ex(&pm->cab_floor, xf, pm->cab_floor.tex, pm->cab_floor.flags, lit);
    mesh_draw_ex(&pm->cab_plain, xf, NULL, 0, lit);
    mesh_draw_ex(&pm->cab_wall, xf, pm->cab_wall.tex, pm->cab_wall.flags, lit);
    mesh_draw_ex(&pm->cab_seat, xf, pm->cab_seat.tex, pm->cab_seat.flags, lit);
    if (pax > pm->nseats) pax = pm->nseats;
    unsigned h = 2166136261u;
    for (int i = 0; i < pm->nseats; i++) {
        h = (h ^ (unsigned)i) * 16777619u;
        /* fill seats spread through the cabin, not just the front rows */
        int filled = (int)((h >> 8) % (unsigned)pm->nseats) < pax;
        if (!filled) continue;
        if (fabs(pm->seat[i][2] - eye_z) > 16) continue;
        Xform p = *xf;
        p.x += xf->rot[0] * pm->seat[i][0] + xf->rot[3] * pm->seat[i][1] + xf->rot[6] * pm->seat[i][2];
        p.y += xf->rot[1] * pm->seat[i][0] + xf->rot[4] * pm->seat[i][1] + xf->rot[7] * pm->seat[i][2];
        p.z += xf->rot[2] * pm->seat[i][0] + xf->rot[5] * pm->seat[i][1] + xf->rot[8] * pm->seat[i][2];
        mesh_draw(&g_seated[(h >> 20) & 3], &p);
    }
}

/* ---------------------------------------------------------------- boarding the A-10 */

/* The A-10's boarding ladder lives in a well in the left side of the nose, under the cockpit.
 * A small door swings open, the folded ladder tips out, and its three sections slide down
 * one inside the other until the bottom one stands on the ground. (Plane space, metres.) */
#define LAD_SECTIONS 3
#define LAD_OVERLAP 0.10f
static const float LAD_TOP[3] = {-0.71f, 1.62f, 5.30f};    /* top of the ladder, out */
static const float LAD_STOW[3] = {-0.56f, 1.62f, 5.30f};   /* top of the ladder, put away inside */
static const float LAD_HINGE_Z = 5.57f;                    /* the door's hinge, at its front edge */
static Mesh g_lad_sec[LAD_SECTIONS], g_lad_door, g_lad_well;
static float g_lad_foot[3], g_lad_up[3], g_lad_out[3], g_lad_len, g_lad_sec_len, g_lad_tilt;
static int g_lad_built;
static float g_ladder;
void model_set_canopy_gone(int gone) { g_canopy_gone = gone; }
int model_canopy_gone(void) { return g_canopy_gone; }

static float smooth01(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return t * t * (3 - 2 * t);
}

static void build_ladder(void)
{
    const PlaneSpec *s = &PLANES[PLANE_A10];
    g_lad_foot[0] = -1.12f; g_lad_foot[1] = -s->gear_h + 0.03f; g_lad_foot[2] = LAD_TOP[2];
    float d[3] = {LAD_TOP[0] - g_lad_foot[0], LAD_TOP[1] - g_lad_foot[1], 0};
    g_lad_len = sqrtf(d[0] * d[0] + d[1] * d[1]);
    g_lad_up[0] = d[0] / g_lad_len; g_lad_up[1] = d[1] / g_lad_len; g_lad_up[2] = 0;
    /* out = forward x up (faces away from the plane) */
    g_lad_out[0] = -g_lad_up[1]; g_lad_out[1] = g_lad_up[0]; g_lad_out[2] = 0;
    g_lad_tilt = asinf(g_lad_up[0]);
    g_lad_sec_len = (g_lad_len + LAD_OVERLAP * (LAD_SECTIONS - 1)) / LAD_SECTIONS;

    /* a section in its own space: x along the plane (rail to rail), y up the ladder, z out.
     * (0,0,0) is the middle of its top end */
    u32 rail = RGB(176, 178, 172), rung = RGB(60, 62, 60), foot = RGB(36, 36, 36);
    float L = g_lad_sec_len;
    for (int i = 0; i < LAD_SECTIONS; i++) {
        Mesh *m = &g_lad_sec[i];
        mesh_init(m, NULL, 0);
        float w = 0.46f - i * 0.05f;
        mesh_box(m, -w / 2, -L / 2, 0, 0.018f, L / 2, 0.014f, rail);
        mesh_box(m, w / 2, -L / 2, 0, 0.018f, L / 2, 0.014f, rail);
        for (float y = -0.12f; y > -L + 0.04f; y -= 0.29f) mesh_box(m, 0, y, 0, w / 2, 0.016f, 0.024f, rung);
        if (i == 0) {
            /* hooks at the top that sit in the well */
            mesh_box(m, -w / 2, 0.02f, -0.05f, 0.02f, 0.02f, 0.06f, rail);
            mesh_box(m, w / 2, 0.02f, -0.05f, 0.02f, 0.02f, 0.06f, rail);
        }
        if (i == LAD_SECTIONS - 1) {
            /* rubber feet */
            mesh_box(m, -w / 2, -L + 0.02f, 0, 0.03f, 0.03f, 0.05f, foot);
            mesh_box(m, w / 2, -L + 0.02f, 0, 0.03f, 0.03f, 0.05f, foot);
        }
    }
    /* the door (hinged at its front edge) and the dark well behind it */
    mesh_init(&g_lad_door, NULL, 0);
    mesh_box(&g_lad_door, -0.682f, 1.04f, LAD_HINGE_Z - 0.27f, 0.008f, 0.6f, 0.26f, RGB(122, 124, 128));
    mesh_box(&g_lad_door, -0.672f, 1.04f, LAD_HINGE_Z - 0.27f, 0.003f, 0.55f, 0.22f, RGB(150, 152, 150));
    mesh_init(&g_lad_well, NULL, 0);
    mesh_box(&g_lad_well, -0.676f, 1.04f, LAD_HINGE_Z - 0.27f, 0.004f, 0.6f, 0.26f, RGB(22, 24, 26));
    g_lad_built = 1;
}

void model_set_ladder(float t) { g_ladder = t < 0 ? 0 : t > 1 ? 1 : t; }

float model_ladder_length(void)
{
    if (!g_lad_built) build_ladder();
    return g_lad_len;
}

void model_ladder_point(float s, float *p)
{
    if (!g_lad_built) build_ladder();
    for (int i = 0; i < 3; i++) p[i] = g_lad_foot[i] + g_lad_up[i] * s;
}

void model_ladder_dirs(float *up, float *out)
{
    if (!g_lad_built) build_ladder();
    for (int i = 0; i < 3; i++) { up[i] = g_lad_up[i]; out[i] = g_lad_out[i]; }
}

/* a placement in plane space: origin o, tipped by tilt about the forward axis (up leans right) */
static void lad_xf(Xform *out, const Xform *plane, const float *o, float tilt)
{
    Xform c;
    float sn = sinf(tilt), cs = cosf(tilt);
    c.x = o[0]; c.y = o[1]; c.z = o[2];
    /* right = plane forward, up = (sin, cos, 0), forward = right x up */
    float r[9] = {0, 0, 1, sn, cs, 0, -cs, sn, 0};
    memcpy(c.rot, r, sizeof r);
    xf_mul(out, plane, &c);
}

static void draw_ladder(const Xform *xf)
{
    if (g_ladder <= 0.001f) return;
    if (!g_lad_built) build_ladder();
    float t = g_ladder;
    /* the door swings open first */
    Xform d;
    xf_local(&d, xf, -0.675f, 0, LAD_HINGE_Z, 1, smooth01(t / 0.2f) * 1.75f);
    mesh_draw(&g_lad_well, xf);
    mesh_draw(&g_lad_door, &d);
    if (t < 0.12f) return;
    /* the folded ladder tips out of the well, then the lower sections slide down */
    float k = smooth01((t - 0.15f) / 0.25f);
    float o[3];
    for (int i = 0; i < 3; i++) o[i] = LAD_STOW[i] + (LAD_TOP[i] - LAD_STOW[i]) * k;
    float tilt = g_lad_tilt * k;
    float step = g_lad_sec_len - LAD_OVERLAP;
    float ext[LAD_SECTIONS] = {0, smooth01((t - 0.4f) / 0.3f) * step, 0};
    ext[2] = ext[1] + smooth01((t - 0.7f) / 0.3f) * step;
    float up[3] = {sinf(tilt), cosf(tilt), 0}, out[3] = {-cosf(tilt), sinf(tilt), 0};
    for (int i = 0; i < LAD_SECTIONS; i++) {
        float p[3];
        for (int j = 0; j < 3; j++) p[j] = o[j] - up[j] * ext[i] + out[j] * 0.032f * i;
        Xform s;
        lad_xf(&s, xf, p, tilt);
        mesh_draw(&g_lad_sec[i], &s);
    }
}

/* The F/A-18E's ladder folds down from under the left LEX, just behind the cockpit: you climb onto
 * the LEX and walk forward to the cockpit. The Apache's pilot climbs footholds on the right side of
 * the fuselage, under the back seat's door. (Plane space, metres.) */
static const float F18_LAD_TOP[3] = {-1.42f, 0.04f, 2.15f};
static const float F18_LAD_FOOT[3] = {-1.70f, -1.97f, 2.15f};
static const float AH_STEP_FOOT[3] = {0.72f, -1.93f, 1.6f};
static const float AH_STEP_TOP[3] = {0.66f, -0.08f, 1.6f};
static Mesh g_f18_lad, g_ah_steps;
static int g_f18_lad_built, g_ah_steps_built;

static void route_line(BoardRoute *r, const float *foot, const float *top, float side)
{
    memset(r, 0, sizeof *r);
    float d[3] = {top[0] - foot[0], top[1] - foot[1], 0};
    r->len = sqrtf(d[0] * d[0] + d[1] * d[1]);
    for (int i = 0; i < 3; i++) { r->foot[i] = foot[i]; r->up[i] = d[i] / r->len; }
    /* out: square to up, away from the plane */
    r->out[0] = side * r->up[1]; r->out[1] = -side * r->up[0]; r->out[2] = 0;
    r->side = side;
}

void model_board_route(int type, BoardRoute *r)
{
    if (type == PLANE_F18) {
        route_line(r, F18_LAD_FOOT, F18_LAD_TOP, -1);
        r->len -= 0.3f;   /* the feet on the top rung but one */
        r->lowered = 1;
        /* up onto the LEX, along it, then onto the spine beside the cockpit */
        r->nwalk = 2;
        r->walk[0][0] = -1.12f; r->walk[0][1] = 0.12f; r->walk[0][2] = 2.25f;
        r->walk[1][0] = -0.86f; r->walk[1][1] = 0.3f; r->walk[1][2] = 2.75f;
        return;
    }
    if (type == PLANE_AH64) {
        route_line(r, AH_STEP_FOOT, AH_STEP_TOP, 1);
        return;
    }
    if (type == PLANE_B1B) {
        route_line(r, B1B_LAD_FOOT, B1B_LAD_TOP, -1);
        r->len -= 0.35f;
        r->lowered = 1;
        return;
    }
    if (!g_lad_built) build_ladder();
    memset(r, 0, sizeof *r);
    for (int i = 0; i < 3; i++) { r->foot[i] = g_lad_foot[i]; r->up[i] = g_lad_up[i]; r->out[i] = g_lad_out[i]; }
    r->len = g_lad_len - 0.62f;   /* the feet on the top rung but one */
    r->side = -1;
    r->lowered = 1;
}

static void build_f18_ladder(void)
{
    /* in its own space: x along the plane (rail to rail), y up the ladder (0 at the top), z out */
    float d[2] = {F18_LAD_TOP[0] - F18_LAD_FOOT[0], F18_LAD_TOP[1] - F18_LAD_FOOT[1]};
    float L = sqrtf(d[0] * d[0] + d[1] * d[1]);
    u32 rail = RGB(150, 154, 156), rung = RGB(64, 66, 66), pad = RGB(36, 36, 36);
    Mesh *m = &g_f18_lad;
    mesh_init(m, NULL, 0);
    for (int e = -1; e <= 1; e += 2) {
        mesh_box(m, e * 0.17f, -L / 2, 0, 0.014f, L / 2, 0.02f, rail);
        mesh_box(m, e * 0.17f, -L + 0.02f, 0, 0.025f, 0.02f, 0.04f, pad);   /* rubber feet */
    }
    for (float y = -0.3f; y > -L + 0.1f; y -= 0.3f) mesh_box(m, 0, y, 0, 0.17f, 0.014f, 0.022f, rung);
    /* the hinge block it swings from, up in the LEX */
    mesh_box(m, 0, 0.02f, -0.04f, 0.2f, 0.025f, 0.05f, RGB(90, 94, 96));
    g_f18_lad_built = 1;
}

/* the F-18's ladder: folded flat under the LEX, it swings down until its feet reach the ground */
static void draw_f18_ladder(const Xform *xf)
{
    if (g_ladder <= 0.001f) return;
    if (!g_f18_lad_built) build_f18_ladder();
    float d[2] = {F18_LAD_TOP[0] - F18_LAD_FOOT[0], F18_LAD_TOP[1] - F18_LAD_FOOT[1]};
    float tilt = atan2f(d[0], d[1]);
    Xform s, sw;
    lad_xf(&s, xf, F18_LAD_TOP, tilt);
    /* folded, it lies along the LEX pointing back; it swings down about its top */
    xf_local(&sw, &s, 0, 0, 0, 2, -(1 - smooth01(g_ladder)) * 1.5707963f);
    mesh_draw(&g_f18_lad, &sw);
}

static void build_b1b_ladder(void)
{
    float d[2] = {B1B_LAD_TOP[0] - B1B_LAD_FOOT[0], B1B_LAD_TOP[1] - B1B_LAD_FOOT[1]};
    float L = sqrtf(d[0] * d[0] + d[1] * d[1]);
    u32 rail = RGB(150, 154, 156), rung = RGB(64, 66, 66), pad = RGB(36, 36, 36);
    Mesh *m = &g_b1b_lad;
    mesh_init(m, NULL, 0);
    for (int e = -1; e <= 1; e += 2) {
        mesh_box(m, e * 0.21f, -L / 2, 0, 0.016f, L / 2, 0.024f, rail);
        mesh_box(m, e * 0.21f, -L + 0.02f, 0, 0.028f, 0.02f, 0.045f, pad);
    }
    for (float y = -0.32f; y > -L + 0.12f; y -= 0.32f) mesh_box(m, 0, y, 0, 0.21f, 0.016f, 0.024f, rung);
    mesh_box(m, 0, 0.02f, -0.04f, 0.24f, 0.03f, 0.05f, RGB(90, 94, 96));
    g_b1b_lad_built = 1;
}

static void draw_b1b_ladder(const Xform *xf)
{
    if (g_ladder <= 0.001f) return;
    if (!g_b1b_lad_built) build_b1b_ladder();
    float d[2] = {B1B_LAD_TOP[0] - B1B_LAD_FOOT[0], B1B_LAD_TOP[1] - B1B_LAD_FOOT[1]};
    float tilt = atan2f(d[0], d[1]);
    Xform s, sw;
    lad_xf(&s, xf, B1B_LAD_TOP, tilt);
    xf_local(&sw, &s, 0, 0, 0, 2, -(1 - smooth01(g_ladder)) * 1.5707963f);
    mesh_draw(&g_b1b_lad, &sw);
}

static void build_ah_steps(void)
{
    Mesh *m = &g_ah_steps;
    mesh_init(m, NULL, 0);
    u32 step = RGB(70, 72, 66), grip = RGB(40, 42, 40);
    /* three footholds up the side, where the feet go, sticking out of the skin */
    for (int i = 0; i < 3; i++) {
        float s = 0.45f + i * 0.5f, k = s / 1.85f;
        float x = AH_STEP_FOOT[0] + (AH_STEP_TOP[0] - AH_STEP_FOOT[0]) * k - 0.1f;
        float y = AH_STEP_FOOT[1] + (AH_STEP_TOP[1] - AH_STEP_FOOT[1]) * k;
        mesh_box(m, x, y - 0.02f, AH_STEP_FOOT[2], 0.07f, 0.012f, 0.09f, step);
    }
    /* a grab handle beside the door, and one under its sill */
    mesh_box(m, 0.55f, 0.85f, 1.38f, 0.02f, 0.14f, 0.015f, grip);
    mesh_box(m, 0.56f, 0.34f, 1.85f, 0.02f, 0.015f, 0.14f, grip);
    g_ah_steps_built = 1;
}

static void draw_ah_steps(const Xform *xf)
{
    if (!g_ah_steps_built) build_ah_steps();
    mesh_draw(&g_ah_steps, xf);
}

/* ---- the pilot ---- */

static Mesh g_pil_body, g_pil_torso, g_pil_arm, g_pil_leg;
static int g_pil_built;
static const u32 SUIT = RGB(92, 98, 66), VEST = RGB(66, 70, 50), GLOVE = RGB(34, 32, 30);
static u32 g_helmet = RGB(204, 206, 200), g_helmet_stripe;   /* from the Base Exchange (store.c) */

static void build_pilot(void)
{
    mesh_init(&g_pil_body, NULL, 0);
    mesh_box(&g_pil_body, 0, 1.17f, 0, 0.2f, 0.3f, 0.12f, SUIT);
    mesh_box(&g_pil_body, 0, 1.3f, 0, 0.21f, 0.18f, 0.135f, VEST);        /* survival vest and harness */
    mesh_box(&g_pil_body, 0, 1.58f, 0, 0.09f, 0.1f, 0.09f, RGB(222, 178, 140));
    mesh_box(&g_pil_body, 0, 1.68f, -0.01f, 0.13f, 0.13f, 0.135f, g_helmet);              /* helmet */
    if (g_helmet_stripe)   /* a band over the top, front to back, standing a little proud of the shell */
        mesh_box(&g_pil_body, 0, 1.68f, -0.012f, 0.036f, 0.134f, 0.139f, g_helmet_stripe);
    mesh_box(&g_pil_body, 0, 1.65f, 0.12f, 0.1f, 0.045f, 0.025f, RGB(34, 36, 46));     /* visor */
    /* the same body without its head, for seeing yourself from your own eyes */
    mesh_init(&g_pil_torso, NULL, 0);
    /* a little slimmer and set back, so looking down shows your legs and boots past your chest */
    mesh_box(&g_pil_torso, 0, 1.17f, -0.05f, 0.19f, 0.3f, 0.08f, SUIT);
    mesh_box(&g_pil_torso, 0, 1.3f, -0.05f, 0.2f, 0.18f, 0.09f, VEST);
    mesh_init(&g_pil_arm, NULL, 0);
    mesh_box(&g_pil_arm, 0, -0.27f, 0, 0.06f, 0.27f, 0.065f, SUIT);
    mesh_box(&g_pil_arm, 0, -0.6f, 0, 0.05f, 0.06f, 0.055f, GLOVE);
    mesh_init(&g_pil_leg, NULL, 0);
    mesh_box(&g_pil_leg, 0, -0.4f, 0, 0.085f, 0.4f, 0.09f, SUIT);
    mesh_box(&g_pil_leg, 0, -0.81f, 0.04f, 0.09f, 0.05f, 0.14f, GLOVE);    /* boots */
    g_pil_built = 1;
}

void model_set_helmet(u32 shell, u32 stripe)
{
    if (shell == g_helmet && stripe == g_helmet_stripe) return;
    g_helmet = shell;
    g_helmet_stripe = stripe;
    if (g_pil_built) {
        mesh_free(&g_pil_body); mesh_free(&g_pil_torso); mesh_free(&g_pil_arm); mesh_free(&g_pil_leg);
        g_pil_built = 0;   /* made again, in the new colours, the next time the pilot is drawn */
    }
}

void model_seated_pose(PilotPose *p)
{
    memset(p, 0, sizeof *p);
    p->pos[1] = 0.52f; p->pos[2] = 5.17f;   /* the last step of strapping in (game.c board_update) */
    p->lean = 0.08f;
    p->arm[0] = p->arm[1] = 0.75f;
    p->leg[0] = p->leg[1] = 1.45f;
}

void model_seated_pose_at(PilotPose *p, const float *eye)
{
    model_seated_pose(p);
    float e[3];
    model_pilot_eye(p, PILOT_EYE_FWD, e);
    for (int i = 0; i < 3; i++) p->pos[i] += eye[i] - e[i];
}

void model_draw_pilot(const Xform *plane, const PilotPose *p)
{
    if (!g_pil_built) build_pilot();
    Xform b0 = *plane, b1, b;
    b0.x = plane->x + plane->rot[0] * p->pos[0] + plane->rot[3] * p->pos[1] + plane->rot[6] * p->pos[2];
    b0.y = plane->y + plane->rot[1] * p->pos[0] + plane->rot[4] * p->pos[1] + plane->rot[7] * p->pos[2];
    b0.z = plane->z + plane->rot[2] * p->pos[0] + plane->rot[5] * p->pos[1] + plane->rot[8] * p->pos[2];
    xf_local(&b1, &b0, 0, 0, 0, 1, p->yaw);
    xf_local(&b, &b1, 0, 0.85f, 0, 0, p->lean);
    mesh_draw(p->first_person ? &g_pil_torso : &g_pil_body, &b);
    for (int side = 0; side < 2; side++) {
        float sx = side ? 1.0f : -1.0f;
        Xform l;
        xf_local(&l, &b, sx * 0.27f, 1.44f, 0, 0, p->arm[side]);
        Xform a = l;
        a.x = l.x + l.rot[0] * sx * 0.27f + l.rot[3] * 1.44f;
        a.y = l.y + l.rot[1] * sx * 0.27f + l.rot[4] * 1.44f;
        a.z = l.z + l.rot[2] * sx * 0.27f + l.rot[5] * 1.44f;
        mesh_draw(&g_pil_arm, &a);
        xf_local(&l, &b, sx * 0.1f, 0.85f, 0, 0, p->leg[side]);
        a = l;
        a.x = l.x + l.rot[0] * sx * 0.1f + l.rot[3] * 0.85f;
        a.y = l.y + l.rot[1] * sx * 0.1f + l.rot[4] * 0.85f;
        a.z = l.z + l.rot[2] * sx * 0.1f + l.rot[5] * 0.85f;
        mesh_draw(&g_pil_leg, &a);
    }
}

void model_pilot_eye(const PilotPose *p, float fwd, float *eye)
{
    /* the eyes from the hips (which the lean turns about), leaned, then turned by the yaw */
    float sl = sinf(p->lean), cl = cosf(p->lean);
    float ry = 0.8f * cl + fwd * sl, rz = -0.8f * sl + fwd * cl;
    eye[0] = p->pos[0] + sinf(p->yaw) * rz;
    eye[1] = p->pos[1] + 0.85f + ry;
    eye[2] = p->pos[2] + cosf(p->yaw) * rz;
}

/* ---- strapping in, seen from the seat ---- */

static Mesh g_harness, g_seat_body;
static int g_harness_built;

/* a flat strap from a to b, w wide, its face turned toward n */
static void strap_seg(Mesh *m, const float *a, const float *b, const float *n, float w, u32 col)
{
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float s[3] = {d[1] * n[2] - d[2] * n[1], d[2] * n[0] - d[0] * n[2], d[0] * n[1] - d[1] * n[0]};
    float l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (l < 1e-5f) return;
    for (int i = 0; i < 3; i++) s[i] *= w * 0.5f / l;
    float p0[3], p1[3], p2[3], p3[3];
    for (int i = 0; i < 3; i++) { p0[i] = a[i] - s[i]; p1[i] = a[i] + s[i]; p2[i] = b[i] + s[i]; p3[i] = b[i] - s[i]; }
    mesh_quad(m, p0, p1, p2, p3, NULL, NULL, col);
}

/* a box from a to b (an arm or a leg), h thick */
static void limb(Mesh *m, const float *a, const float *b, float h, u32 col)
{
    float n[3] = {0, 1, 0};
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    if (fabsf(d[1]) > fabsf(d[0]) + fabsf(d[2])) { n[0] = 0; n[1] = 0; n[2] = 1; }
    /* four sides of a square tube */
    float s1[3] = {d[1] * n[2] - d[2] * n[1], d[2] * n[0] - d[0] * n[2], d[0] * n[1] - d[1] * n[0]};
    float l1 = sqrtf(s1[0] * s1[0] + s1[1] * s1[1] + s1[2] * s1[2]);
    if (l1 < 1e-5f) return;
    for (int i = 0; i < 3; i++) s1[i] *= h / l1;
    float s2[3] = {d[1] * s1[2] - d[2] * s1[1], d[2] * s1[0] - d[0] * s1[2], d[0] * s1[1] - d[1] * s1[0]};
    float l2 = sqrtf(s2[0] * s2[0] + s2[1] * s2[1] + s2[2] * s2[2]);
    for (int i = 0; i < 3; i++) s2[i] *= h / l2;
    float mid[3] = {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
    float c[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    for (int k = 0; k < 4; k++) {
        const float *u = c[k], *v = c[(k + 1) & 3];
        float p0[3], p1[3], p2[3], p3[3];
        for (int i = 0; i < 3; i++) {
            float o0 = s1[i] * u[0] + s2[i] * u[1], o1 = s1[i] * v[0] + s2[i] * v[1];
            p0[i] = a[i] + o0; p1[i] = a[i] + o1; p2[i] = b[i] + o1; p3[i] = b[i] + o0;
        }
        mesh_quad(m, p0, p1, p2, p3, mid, NULL, col);
    }
}

static void lerp3(float *o, const float *a, const float *b, float t)
{
    for (int i = 0; i < 3; i++) o[i] = a[i] + (b[i] - a[i]) * t;
}

void model_draw_harness(const Xform *plane, float t)
{
    float E[3];
    ac_eye(PLANE_A10, E);
    const float ex = E[0], ey = E[1], ez = E[2];
    if (!g_harness_built) {
        mesh_init(&g_harness, NULL, R3D_TWO_SIDED);
        mesh_init(&g_seat_body, NULL, 0);
        /* the body and the seat, which don't move */
        Mesh *m = &g_seat_body;
        mesh_box(m, ex, ey - 0.47f, ez - 0.08f, 0.2f, 0.22f, 0.11f, SUIT);              /* chest */
        mesh_box(m, ex, ey - 0.38f, ez - 0.07f, 0.21f, 0.12f, 0.115f, VEST);           /* vest */
        for (int side = -1; side <= 1; side += 2) {
            float hip[3] = {ex + side * 0.11f, ey - 0.68f, ez + 0.02f};
            float knee[3] = {ex + side * 0.13f, ey - 0.6f, ez + 0.5f};
            float boot[3] = {ex + side * 0.15f, ey - 0.92f, ez + 0.66f};
            limb(m, hip, knee, 0.085f, SUIT);
            limb(m, knee, boot, 0.075f, SUIT);
            /* the seat's side and its yellow and black ejection handle */
            mesh_box(m, ex + side * 0.27f, ey - 0.78f, ez + 0.02f, 0.035f, 0.08f, 0.24f, RGB(40, 42, 44));
            mesh_box(m, ex + side * 0.27f, ey - 0.66f, ez + 0.12f, 0.03f, 0.035f, 0.07f, RGB(232, 196, 40));
            mesh_box(m, ex + side * 0.27f, ey - 0.66f, ez + 0.05f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
            mesh_box(m, ex + side * 0.27f, ey - 0.66f, ez + 0.19f, 0.031f, 0.036f, 0.012f, RGB(20, 20, 20));
        }
        mesh_box(m, ex, ey - 0.8f, ez - 0.02f, 0.24f, 0.05f, 0.22f, RGB(46, 48, 44));   /* seat pan */
        g_harness_built = 1;
    }
    u32 web = RGB(184, 168, 118), metal = RGB(196, 198, 194);
    float buckle[3] = {ex, ey - 0.55f, ez + 0.16f};
    /* each strap: where it is fixed, a bend, where it waits, and where it clips on */
    struct { float fix[3], bend[3], wait[3], on[3]; } st[4] = {
        /* lap belts from the seat's sides */
        {{ex - 0.24f, ey - 0.74f, ez - 0.02f}, {ex - 0.19f, ey - 0.55f, ez + 0.12f}, {ex - 0.31f, ey - 0.9f, ez + 0.1f}, {buckle[0] - 0.035f, buckle[1] - 0.01f, buckle[2]}},
        {{ex + 0.24f, ey - 0.74f, ez - 0.02f}, {ex + 0.19f, ey - 0.55f, ez + 0.12f}, {ex + 0.31f, ey - 0.9f, ez + 0.1f}, {buckle[0] + 0.035f, buckle[1] - 0.01f, buckle[2]}},
        /* shoulder straps from behind the shoulders */
        {{ex - 0.11f, ey - 0.24f, ez - 0.2f}, {ex - 0.11f, ey - 0.25f, ez + 0.06f}, {ex - 0.26f, ey - 0.55f, ez - 0.12f}, {buckle[0] - 0.02f, buckle[1] + 0.03f, buckle[2]}},
        {{ex + 0.11f, ey - 0.24f, ez - 0.2f}, {ex + 0.11f, ey - 0.25f, ez + 0.06f}, {ex + 0.26f, ey - 0.55f, ez - 0.12f}, {buckle[0] + 0.02f, buckle[1] + 0.03f, buckle[2]}},
    };
    Mesh *m = &g_harness;
    mesh_clear(m);
    float hand[2][3] = {{ex - 0.15f, ey - 0.5f, ez + 0.3f}, {ex + 0.15f, ey - 0.5f, ez + 0.3f}};
    for (int i = 0; i < 4; i++) {
        /* strap i has its quarter of t: the hand reaches for it, carries it to the buckle, comes back */
        float q = t * 4 - i;
        float reach = smooth01(q / 0.25f), k = smooth01((q - 0.25f) / 0.55f), ret = smooth01((q - 0.8f) / 0.2f);
        float end[3], bend[3];
        lerp3(end, st[i].wait, st[i].on, k);
        /* while hanging the bend sags toward where it waits */
        float sag[3];
        lerp3(sag, st[i].fix, st[i].wait, 0.5f);
        lerp3(bend, sag, st[i].bend, k);
        float n[3] = {0, 0, 1};
        if (i < 2) { n[0] = 0; n[1] = 1; n[2] = 0.6f; }
        strap_seg(m, st[i].fix, bend, n, 0.05f, web);
        strap_seg(m, bend, end, n, 0.05f, web);
        /* the metal fitting on its end */
        mesh_box(m, end[0], end[1], end[2], 0.022f, 0.018f, 0.008f, metal);
        float grip = reach * (1 - ret);
        if (grip > 0) {
            int side = i & 1;
            float at[3] = {end[0] + (side ? 0.03f : -0.03f), end[1] + sinf(k * 3.14159f) * 0.05f, end[2] + 0.035f};
            float rest[3];
            memcpy(rest, hand[side], sizeof rest);
            lerp3(hand[side], rest, at, grip);
        }
    }
    /* the buckle in the middle, once the first belt is on */
    if (t > 0.2f) mesh_box(m, buckle[0], buckle[1], buckle[2] + 0.006f, 0.045f, 0.04f, 0.012f, metal);
    /* arms from the shoulders to the hands */
    for (int side = 0; side < 2; side++) {
        float sx = side ? 1.0f : -1.0f;
        float sh[3] = {ex + sx * 0.24f, ey - 0.3f, ez - 0.08f};
        float el[3] = {ex + sx * 0.29f, ey - 0.52f, (sh[2] + hand[side][2]) * 0.5f};
        limb(m, sh, el, 0.06f, SUIT);
        limb(m, el, hand[side], 0.055f, SUIT);
        mesh_box(m, hand[side][0], hand[side][1], hand[side][2], 0.045f, 0.035f, 0.05f, GLOVE);
    }
    mesh_draw(&g_seat_body, plane);
    mesh_draw(m, plane);
}

/* ---- nose art (bought at the Base Exchange): painted on both sides of your own jet's nose ----
 * The picture is ART_W x ART_H squares. Each corner of the grid is found on the body by a ray from
 * the side, then each run of squares of one colour (a few at a time) becomes a flat quad a couple of
 * centimetres off the skin. Made again only when the art changes; a few hundred triangles. */

#define ART_Z0 8.50f    /* the front column */
#define ART_DZ 0.055f
#define ART_Y0 1.32f    /* the top row */
#define ART_DY 0.06f
#define ART_LIFT 0.025f

static const char *const *g_art_rows;
static int g_art_gen = 1;
static Mesh g_art_mesh[2];               /* [0] the usual model, [1] the PC's finer one */
static int g_art_built[2];

void model_set_nose_art(const char *const *rows)
{
    if (rows == g_art_rows) return;
    g_art_rows = rows;
    g_art_gen++;
}

/* the outside of the body at (y, z) on one side (sg +1 right, -1 left): 1 and its x, or 0 if none */
static int body_side_x(const Mesh *m, float y, float z, float sg, float *ox)
{
    float best = 0;
    int got = 0;
    for (int i = 0; i + 2 < m->ni; i += 3) {
        const float *a = m->v[m->idx[i]].p, *b = m->v[m->idx[i + 1]].p, *c = m->v[m->idx[i + 2]].p;
        if (a[0] * sg < 0.05f && b[0] * sg < 0.05f && c[0] * sg < 0.05f) continue;
        float d = (b[1] - a[1]) * (c[2] - a[2]) - (c[1] - a[1]) * (b[2] - a[2]);
        if (fabsf(d) < 1e-9f) continue;
        float u = ((y - a[1]) * (c[2] - a[2]) - (c[1] - a[1]) * (z - a[2])) / d;
        float v = ((b[1] - a[1]) * (z - a[2]) - (y - a[1]) * (b[2] - a[2])) / d;
        if (u < 0 || v < 0 || u + v > 1) continue;
        float x = a[0] + u * (b[0] - a[0]) + v * (c[0] - a[0]);
        if (!got || x * sg > best * sg) { best = x; got = 1; }
    }
    *ox = best;
    return got && best * sg > 0.15f;   /* not under or over the nose, where the side runs out */
}

static void build_nose_art(Mesh *out, const Mesh *body)
{
    mesh_free(out);
    mesh_init(out, NULL, 0);
    if (!g_art_rows) return;
    static float cx[2][ART_H + 1][ART_W + 1];
    static unsigned char ok[2][ART_H + 1][ART_W + 1];
    for (int s = 0; s < 2; s++) {
        float sg = s ? 1.0f : -1.0f;
        for (int r = 0; r <= ART_H; r++)
            for (int c = 0; c <= ART_W; c++)
                ok[s][r][c] = (unsigned char)body_side_x(body, ART_Y0 - r * ART_DY, ART_Z0 - c * ART_DZ, sg, &cx[s][r][c]);
    }
    for (int s = 0; s < 2; s++) {
        float sg = s ? 1.0f : -1.0f;
        for (int r = 0; r < ART_H; r++) {
            const char *row = g_art_rows[r];
            for (int c = 0; c < ART_W;) {
                u32 col = bx_art_col(row[c]);
                if (!col || !ok[s][r][c] || !ok[s][r + 1][c] || !ok[s][r][c + 1] || !ok[s][r + 1][c + 1]) { c++; continue; }
                /* a run of the same colour, at most 4 squares, all with the skin under every corner */
                int e = c + 1;
                while (e < ART_W && e - c < 4 && row[e] == row[c] && ok[s][r][e + 1] && ok[s][r + 1][e + 1]) e++;
                float y0 = ART_Y0 - r * ART_DY, y1 = y0 - ART_DY, z0 = ART_Z0 - c * ART_DZ, z1 = ART_Z0 - e * ART_DZ;
                float p0[3] = {cx[s][r][c] + sg * ART_LIFT, y0, z0}, p1[3] = {cx[s][r][e] + sg * ART_LIFT, y0, z1};
                float p2[3] = {cx[s][r + 1][e] + sg * ART_LIFT, y1, z1}, p3[3] = {cx[s][r + 1][c] + sg * ART_LIFT, y1, z0};
                float in[3] = {0, (y0 + y1) / 2, (z0 + z1) / 2};
                mesh_quad(out, p0, p1, p2, p3, in, NULL, col);
                c = e;
            }
        }
    }
}

void model_draw_nose_art(const Aircraft *a, const Xform *xf)
{
    if (!g_art_rows || a->type != PLANE_A10) return;
    const R3DCam *cam = r3d_camera();
    double dx = xf->x - cam->x, dy = xf->y - cam->y, dz = xf->z - cam->z;
    double d2 = dx * dx + dy * dy + dz * dz;
    if (d2 > (double)FAR_MODEL_DIST * FAR_MODEL_DIST) return;   /* too small to see on the simple model */
    int k = 0;
    const PlaneModel *pm = model_plane(a->type);
#ifdef WARTHOG_PC
    if (d2 < (double)HI_MODEL_DIST * HI_MODEL_DIST && g_hi[a->type].built && pc_plane_hi()) { pm = &g_hi[a->type]; k = 1; }
#endif
    if (g_art_built[k] != g_art_gen) {
        build_nose_art(&g_art_mesh[k], &pm->fus);
        g_art_built[k] = g_art_gen;
    }
    mesh_draw(&g_art_mesh[k], xf);
}

int model_nose_art_tris(void) { return g_art_rows && g_art_built[0] == g_art_gen ? g_art_mesh[0].ni / 3 : -1; }
