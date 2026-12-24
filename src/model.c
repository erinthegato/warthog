/* model.c - builds each plane's 3D model from its numbers in planes.c, plus cabins and people */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "model.h"
#include "tex.h"
#include "scene.h"
#include "a10_data.h"

static PlaneModel g_models[NUM_PLANES];   /* the detailed model, made in Blender (models/a10.blend) */
static PlaneModel g_far[NUM_PLANES];      /* the simple model built from shapes in code, for far away */
static Mesh g_stores[NUM_STORES];
static int g_stores_built;

/* beyond this distance from the camera the simple model is drawn (metres) */
#define FAR_MODEL_DIST 140.0f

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

/* the detailed A-10 from src/a10_data.c (made by tools/blender/export_a10.py) */
static void build_a10_blender(PlaneModel *pm, const PlaneSpec *s)
{
    mesh_from_data(&pm->fus, &A10_PARTS[A10_BODY]);
    mesh_from_data(&pm->wing, &A10_PARTS[A10_WING]);
    mesh_from_data(&pm->pylons, &A10_PARTS[A10_PYLONS]);
    mesh_from_data(&pm->gun, &A10_PARTS[A10_GUN]);
    mesh_from_data(&pm->flap[0], &A10_PARTS[A10_FLAP_L]);
    mesh_from_data(&pm->flap[1], &A10_PARTS[A10_FLAP_R]);
    mesh_from_data(&pm->ail[0], &A10_PARTS[A10_AIL_L]);
    mesh_from_data(&pm->ail[1], &A10_PARTS[A10_AIL_R]);
    mesh_from_data(&pm->elev, &A10_PARTS[A10_ELEV]);
    mesh_from_data(&pm->rud, &A10_PARTS[A10_RUD_L]);
    mesh_from_data(&pm->rud2, &A10_PARTS[A10_RUD_R]);
    /* clear glass: its faint colour is added to what is behind, so the cockpit shows through */
    mesh_init(&pm->canopy, NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_from_data(&pm->canopy, &A10_PARTS[A10_CANOPY]);
    mesh_from_data(&pm->gear, &A10_PARTS[A10_GEAR]);
    /* the windscreen in front of the canopy: clear glass too */
    mesh_init(&pm->glass, NULL, R3D_ADD | R3D_TWO_SIDED | R3D_NO_ZWRITE);
    mesh_from_data(&pm->glass, &A10_PARTS[A10_GLASS]);
    copy3(pm->flap_hinge[0], A10_HINGES[A10_H_FLAP_L]);
    copy3(pm->flap_hinge[1], A10_HINGES[A10_H_FLAP_R]);
    copy3(pm->ail_hinge[0], A10_HINGES[A10_H_AIL_L]);
    copy3(pm->ail_hinge[1], A10_HINGES[A10_H_AIL_R]);
    copy3(pm->elev_hinge, A10_HINGES[A10_H_ELEV]);
    copy3(pm->rud_hinge, A10_HINGES[A10_H_RUD_L]);
    copy3(pm->rud2_hinge, A10_HINGES[A10_H_RUD_R]);
    copy3(pm->canopy_hinge, A10_HINGES[A10_H_CANOPY]);
    copy3(pm->gun_hinge, A10_HINGES[A10_H_GUN]);
    copy3(pm->light_tip[0], A10_LIGHTS[A10_L_TIP_L]);
    copy3(pm->light_tip[1], A10_LIGHTS[A10_L_TIP_R]);
    copy3(pm->light_tail, A10_LIGHTS[A10_L_TAIL]);
    copy3(pm->light_top, A10_LIGHTS[A10_L_TOP]);
    copy3(pm->light_bottom, A10_LIGHTS[A10_L_BOTTOM]);
    copy3(pm->light_land, A10_LIGHTS[A10_L_LANDING]);
    pm->span = s->wing_area / s->chord;
    pm->wing_y = -0.5f;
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
}

static void build(PlaneModel *pm, int type)
{
    const PlaneSpec *s = &PLANES[type];
    tex_init();
    init_meshes(pm);
    if (s->engines == ENG_REAR_PODS) {
        build_a10_blender(pm, s);
        build_cabin(pm, s);
        pm->built = 1;
        /* and the simple one for far away */
        PlaneModel *fm = &g_far[type];
        init_meshes(fm);
        build_a10(fm, s);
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
    if (store <= STORE_NONE || store >= NUM_STORES) return NULL;
    if (!g_stores_built) {
        for (int i = 1; i < NUM_STORES; i++) {
            mesh_init(&g_stores[i], NULL, 0);
            mesh_from_data(&g_stores[i], &A10_STORES[i].mesh);
        }
        g_stores_built = 1;
    }
    return &g_stores[store];
}

/* pylons and the weapons hanging on them (also seen from the cockpit, under the wings) */
static void draw_stores(const PlaneModel *pm, const Aircraft *a, const Xform *xf)
{
    if (!pm->has_stores) return;
    mesh_draw(&pm->pylons, xf);
    for (int i = 0; i < A10_NUM_STATIONS; i++) {
        const Mesh *m = model_store(a->stores[i]);
        if (!m) continue;
        const float *p = A10_STATIONS[i];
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

void model_draw_plane(const Aircraft *a, const Xform *xf, int inside, float time)
{
    const PlaneModel *pm = model_plane(a->type);
    const PlaneSpec *s = &PLANES[a->type];
    (void)time;
    if (!inside) {
        const R3DCam *cam = r3d_camera();
        double dx = xf->x - cam->x, dy = xf->y - cam->y, dz = xf->z - cam->z;
        if (dx * dx + dy * dy + dz * dz > (double)FAR_MODEL_DIST * FAR_MODEL_DIST) pm = model_plane_far(a->type);
    }
    if (!inside) {
        mesh_draw(&pm->fus, xf);
        mesh_draw(&pm->glass, xf);
        if (pm->gun.nv) mesh_draw(&pm->gun, xf);
        Xform t;
        xf_local(&t, xf, pm->elev_hinge[0], pm->elev_hinge[1], pm->elev_hinge[2], 0, -a->elev * 0.35f);
        mesh_draw(&pm->elev, &t);
        xf_local(&t, xf, pm->rud_hinge[0], pm->rud_hinge[1], pm->rud_hinge[2], 1, a->rud * 0.4f);
        mesh_draw(&pm->rud, &t);
        if (pm->rud2.nv) {
            xf_local(&t, xf, pm->rud2_hinge[0], pm->rud2_hinge[1], pm->rud2_hinge[2], 1, a->rud * 0.4f);
            mesh_draw(&pm->rud2, &t);
        }
        if (pm->canopy.nv) {
            xf_local(&t, xf, pm->canopy_hinge[0], pm->canopy_hinge[1], pm->canopy_hinge[2], 0, a->canopy * 0.5f);
            mesh_draw(&pm->canopy, &t);
        }
        if (s->retract && a->gear > 0.02f) {
            Xform g = *xf;
            float up = (1 - a->gear) * s->gear_h * 0.85f;
            g.x += xf->rot[3] * up; g.y += xf->rot[4] * up; g.z += xf->rot[5] * up;
            mesh_draw(&pm->gear, &g);
        }
    }
    mesh_draw(&pm->wing, xf);
    draw_stores(pm, a, xf);
    for (int side = 0; side < 2; side++) {
        Xform t;
        float sg = side ? 1.0f : -1.0f;
        xf_local(&t, xf, pm->ail_hinge[side][0], pm->ail_hinge[side][1], pm->ail_hinge[side][2], 0, sg * a->ail * 0.35f);
        mesh_draw(&pm->ail[side], &t);
        xf_local(&t, xf, pm->flap_hinge[side][0], pm->flap_hinge[side][1], pm->flap_hinge[side][2], 0, -a->flaps * 0.26f);
        mesh_draw(&pm->flap[side], &t);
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
    if (a->lights & LT_LANDING) {
        WORLD(pm->light_land);
        float d = SIZE(0.5f);
        model_glow(wx, wy, wz, d, (int)(200 * k + 40), (int)(200 * k + 40), (int)(180 * k + 30));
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
