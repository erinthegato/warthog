/* fob.c - Anvil Strip, the forward airstrip (see fob.h).
 *
 * The strip itself is an ordinary AP_STRIP airport (a dirt runway, a brick hut, a small hangar and
 * a fuel tank), so landing, the tower, the ground crew, refuelling and loading weapons all work
 * there as they do at any airfield. This file adds what makes it a field camp: three tents behind
 * sandbags, a radio mast and a jeep, a rubber fuel bladder past the runway's end, an ammo dump under
 * a camouflage net, orange panels along the runway edges, and dim amber lights at night.
 * All of it is one low-poly mesh in the airport's own frame (about 500 triangles). */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "fob.h"
#include "towns.h"
#include "mesh.h"
#include "model.h"
#include "scene.h"

#define PI_F 3.14159265f

static Airport g_ap;
static int g_on;
static Mesh g_mesh;
static int g_built;

int fob_on(void) { return g_on; }

int fob_get(Airport *ap)
{
    if (!g_on) return 0;
    if (ap) *ap = g_ap;
    return 1;
}

int fob_is(const Airport *ap) { return g_on && ap && ap->cell == g_ap.cell && !strcmp(ap->code, FOB_CODE); }

void fob_set(int on, double x, double z, float hdg)
{
    g_on = 0;
    if (on) {
        Airport a;
        memset(&a, 0, sizeof a);
        a.x = x; a.z = z;
        while (hdg < 0) hdg += 2 * PI_F;
        while (hdg >= 2 * PI_F) hdg -= 2 * PI_F;
        a.hdg = hdg;
        a.size = AP_STRIP;
        a.len = FOB_LEN;
        a.width = FOB_WIDTH;
        snprintf(a.name, sizeof a.name, "%s", FOB_NAME);
        snprintf(a.code, sizeof a.code, "%s", FOB_CODE);
        if (world_set_extra_airport(&a) && world_extra_airport(&g_ap)) g_on = 1;
    } else {
        world_set_extra_airport(NULL);
    }
    scene_reset();   /* the ground under it changed */
}

/* how bumpy the ground is under a strip placed like a: highest minus lowest point */
static float roughness(const Airport *a)
{
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 3; j++) {
            double al = -a->len / 2 - 150 + (a->len + 300) * i / 5.0;
            double ac = -50 + (airport_apron_far(a) + 80) * j / 2.0;
            double x, z;
            airport_point(a, al, ac, &x, &z);
            float h = (float)world_height_raw(x, z);
            if (h < lo) lo = h;
            if (h > hi) hi = h;
        }
    return hi - lo;
}

int fob_find(double cx, double cz, float dir, double bx, double bz, double *x, double *z, float *hdg)
{
    Airport a;
    memset(&a, 0, sizeof a);
    a.size = AP_STRIP;
    a.len = FOB_LEN;
    a.width = FOB_WIDTH;
    float s = sinf(dir), c = cosf(dir);
    float best = 1e30f;
    int found = 0;
    for (int i = -2; i <= 2; i++)            /* toward the front and back, 1.5 km apart */
        for (int j = -3; j <= 3; j++)        /* and sideways, 2 km apart */
            for (int k = 0; k < 4; k++) {    /* the runway along the way to the front, or turned 45, 90, 135 degrees */
                double px = cx + s * i * 1500 + c * j * 2000, pz = cz + c * i * 1500 - s * j * 2000;
                if (world_dist(px, pz, bx, bz) < 15000) continue;   /* clear of the main base's ground */
                int32_t qx, qz;
                world_cell_of(px, pz, &qx, &qz);
                if (qx == 0 && qz == 0) continue;
                if (town_near(px, pz, FOB_LEN / 2 + 500, NULL)) continue;   /* not on top of a town */
                float h = dir + k * 0.7854f;
                a.x = px; a.z = pz; a.hdg = h;
                float score = roughness(&a) + (fabsf((float)i) * 1.5f + fabsf((float)j) * 2.0f) * 4.0f + k * 3.0f;
                if (score < best) { best = score; *x = px; *z = pz; *hdg = h; found = 1; }
            }
    while (found && *hdg >= 2 * PI_F) *hdg -= 2 * PI_F;
    return found;
}

/* ---------------------------------------------------------------- the props */

/* a ridge tent: low walls and a pitched roof, w across, l along, at (ac, al) */
static void tent(Mesh *m, float ac, float al, float w, float l, u32 col, u32 roof)
{
    float hw = w / 2, hl = l / 2, wall = 1.1f, top = 3.0f;
    mesh_box(m, ac, wall / 2, al, hw, wall / 2, hl, col);
    float in[3] = {ac, 0.5f, al};
    float a0[3] = {ac - hw, wall, al - hl}, a1[3] = {ac - hw, wall, al + hl}, r0[3] = {ac, top, al - hl}, r1[3] = {ac, top, al + hl};
    float b0[3] = {ac + hw, wall, al - hl}, b1[3] = {ac + hw, wall, al + hl};
    mesh_quad(m, a0, a1, r1, r0, in, NULL, roof);
    mesh_quad(m, b0, b1, r1, r0, in, NULL, roof);
    mesh_tri3(m, a0, b0, r0, in, col);
    mesh_tri3(m, a1, b1, r1, in, col);
}

/* a flat panel lying on the ground */
static void panel(Mesh *m, float ac, float al, float hw, float hl, u32 col)
{
    float y = 0.14f;
    float p0[3] = {ac - hw, y, al - hl}, p1[3] = {ac + hw, y, al - hl}, p2[3] = {ac + hw, y, al + hl}, p3[3] = {ac - hw, y, al + hl};
    float below[3] = {ac, -1, al};
    mesh_quad(m, p0, p1, p2, p3, below, NULL, col);
}

static void build(void)
{
    const u32 olive = RGB(92, 98, 66), olive_d = RGB(70, 76, 50), sand = RGB(150, 136, 98), dark = RGB(38, 40, 36);
    const u32 crate = RGB(78, 92, 58), steel = RGB(140, 142, 140), rubber = RGB(34, 34, 32), net = RGB(84, 90, 60);
    const u32 orange = RGB(230, 120, 40), white = RGB(225, 225, 215);
    mesh_init(&g_mesh, NULL, 0);
    Mesh *m = &g_mesh;
    float L = (float)FOB_LEN, W = FOB_WIDTH;
    float a0 = -L / 2;   /* the apron end of the runway */
    /* the camp past the apron: three tents behind an L of sandbags */
    for (int i = 0; i < 3; i++) tent(m, 174, a0 + 20 + i * 13, 5.5f, 9, olive, olive_d);
    mesh_box(m, 165, 0.45f, a0 + 33, 0.45f, 0.45f, 22, sand);
    mesh_box(m, 174, 0.45f, a0 + 9.5f, 9, 0.45f, 0.45f, sand);
    /* the radio mast with its cross bar, and a generator */
    mesh_box(m, 182, 6, a0 + 62, 0.12f, 6, 0.12f, steel);
    mesh_box(m, 182, 11.2f, a0 + 62, 1.2f, 0.06f, 0.06f, steel);
    mesh_box(m, 178, 0.55f, a0 + 62, 0.8f, 0.55f, 1.1f, olive_d);
    /* a jeep */
    mesh_box(m, 162, 0.9f, a0 + 80, 1.05f, 0.45f, 2.3f, olive);
    mesh_box(m, 162, 1.6f, a0 + 79.6f, 0.95f, 0.3f, 1.1f, olive_d);
    for (int i = -1; i <= 1; i += 2) {
        mesh_box(m, 162 + i * 1.1f, 0.42f, a0 + 81.4f, 0.16f, 0.42f, 0.42f, rubber);
        mesh_box(m, 162 + i * 1.1f, 0.42f, a0 + 78.4f, 0.16f, 0.42f, 0.42f, rubber);
    }
    /* the fuel bladder past the runway's end, in a low earth berm */
    mesh_box(m, 70, 0.55f, a0 - 60, 5, 0.55f, 8, rubber);
    mesh_box(m, 70, 1.12f, a0 - 60, 4, 0.05f, 7, RGB(48, 48, 44));
    mesh_box(m, 63.5f, 0.4f, a0 - 60, 0.6f, 0.4f, 10, sand);
    mesh_box(m, 76.5f, 0.4f, a0 - 60, 0.6f, 0.4f, 10, sand);
    mesh_box(m, 70, 0.4f, a0 - 70.5f, 7, 0.4f, 0.6f, sand);
    mesh_box(m, 61, 0.7f, a0 - 49, 0.5f, 0.7f, 0.5f, steel);   /* the pump */
    /* the ammo dump past the hangar: crates under a camouflage net, sandbags round three sides */
    float dx = 138, dz = a0 + 290;
    for (int r = 0; r < 2; r++)
        for (int k = 0; k < 3; k++) mesh_box(m, dx - 3 + r * 6, 0.6f, dz - 4 + k * 4, 1.8f, 0.6f, 1.2f, crate);
    mesh_box(m, dx - 3, 1.5f, dz, 1.6f, 0.3f, 1.0f, crate);
    mesh_box(m, dx, 0.5f, dz - 8.5f, 8, 0.5f, 0.5f, sand);
    mesh_box(m, dx, 0.5f, dz + 8.5f, 8, 0.5f, 0.5f, sand);
    mesh_box(m, dx + 8, 0.5f, dz, 0.5f, 0.5f, 8, sand);
    for (int i = -1; i <= 1; i += 2)
        for (int k = -1; k <= 1; k += 2) mesh_box(m, dx + i * 6.5f, 1.8f, dz + k * 6.5f, 0.1f, 1.8f, 0.1f, dark);
    mesh_box(m, dx, 3.65f, dz, 7.5f, 0.06f, 7.5f, net);
    /* orange panels down both edges of the runway every 100 m, and white ones across each end */
    for (float z = -L / 2; z <= L / 2 + 1; z += 100) {
        panel(m, -W / 2 - 2, z, 0.9f, 1.5f, orange);
        panel(m, W / 2 + 2, z, 0.9f, 1.5f, orange);
    }
    for (int k = -3; k <= 3; k++) {
        panel(m, k * 3.8f, -L / 2 - 3, 1.2f, 0.6f, (k & 1) ? orange : white);
        panel(m, k * 3.8f, L / 2 + 3, 1.2f, 0.6f, (k & 1) ? orange : white);
    }
    g_built = 1;
}

int fob_tris(void)
{
    if (!g_built) build();
    return g_mesh.ni / 3;
}

void fob_draw(void)
{
    if (!g_on) return;
    const R3DCam *cam = r3d_camera();
    float d = (float)world_dist(cam->x, cam->z, g_ap.x, g_ap.z);
    if (d > 6000) return;
    if (!g_built) build();
    Xform xf;
    xf_identity(&xf);
    xf.x = g_ap.x; xf.y = g_ap.elev; xf.z = g_ap.z;
    rot_from_hpb(xf.rot, g_ap.hdg, 0, 0);
    mesh_draw(&g_mesh, &xf);
    /* blacked-out lights at night: dim amber at the corners and every 200 m down the edges */
    if (SL.night > 0.3f) {
        int k = (int)(200 * SL.night);
        float L = (float)FOB_LEN, W = FOB_WIDTH;
        for (float z = -L / 2; z <= L / 2 + 1; z += 200)
            for (int s = -1; s <= 1; s += 2) {
                double px, pz;
                airport_point(&g_ap, z, s * (W / 2 + 2), &px, &pz);
                model_glow(px, g_ap.elev + 0.5, pz, 0.7f, k, k * 6 / 10, k / 6);
            }
    }
}
