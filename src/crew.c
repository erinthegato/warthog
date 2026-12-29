/* The ground crew: see crew.h. Everything here is low-poly boxes: four people, a fuel truck and a
 * weapons lift cart. They work in the jet's own frame, as it was parked when they came out. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "crew.h"
#include "game.h"
#include "weapons.h"
#include "model.h"
#include "mesh.h"
#include "scene.h"
#include "audio.h"
#include "world.h"
#include "sim.h"
#include "a10_data.h"

#define PI_F 3.14159265f
#define WALK 1.6f          /* m/s */
#define DRIVE 5.0f         /* m/s */
#define FLOW 280.0f        /* kg of fuel a second */
#define RAISE_T 2.0f       /* seconds to lift a store up to its pylon */
#define LOWER_T 1.2f       /* and to take an old one down */

typedef struct { double x, z; float hdg, walk; int on; } Actor;
enum { P_CHIEF, P_LOAD1, P_LOAD2, P_FUELER, NUM_P };
static const u32 SHIRT[NUM_P] = {RGB(50, 90, 170), RGB(200, 60, 50), RGB(200, 60, 50), RGB(220, 200, 80)};

/* what the fuel truck is doing */
enum { TR_OFF, TR_IN, TR_HOSE, TR_FLOW, TR_REEL, TR_OUT };
/* and the weapons cart */
enum { CA_OFF, CA_DRIVE, CA_LOWER, CA_RAISE, CA_GUN, CA_OUT };

static struct {
    int jobs;
    double jx, jz;
    float jh, R[2], F[2];          /* the jet's heading, right and forward along the ground */
    Actor p[NUM_P], truck, cart;
    /* fuel */
    int tr;
    float fuel_to, tr_t;
    /* weapons */
    int ca, st;                    /* the cart's job, and the station it is at */
    unsigned char want[AC_STATIONS];
    int carry;                     /* the store on the cart's lift */
    float lift, ca_t;
    /* repairs */
    int fixing;
    float fix_t, fix_len;
    float hyd;                     /* the lift's hydraulics running */
} K;

static Mesh g_truck, g_cart, g_hose;
static int g_built;

/* ---------------------------------------------------------------- the jet's frame */

static void local(float r, float f, double *x, double *z)
{
    *x = K.jx + K.R[0] * r + K.F[0] * f;
    *z = K.jz + K.R[1] * r + K.F[1] * f;
}

static void spot_frame(void)
{
    const Aircraft *a = &G.ac;
    float rx = a->rot[0], rz = a->rot[2], fx = a->rot[6], fz = a->rot[8];
    float rl = sqrtf(rx * rx + rz * rz), fl = sqrtf(fx * fx + fz * fz);
    if (rl < 1e-3f || fl < 1e-3f) { rx = 1; rz = 0; fx = 0; fz = 1; rl = fl = 1; }
    K.R[0] = rx / rl; K.R[1] = rz / rl;
    K.F[0] = fx / fl; K.F[1] = fz / fl;
    K.jx = a->x; K.jz = a->z;
    K.jh = atan2f(K.F[0], K.F[1]);
}

/* walks (or drives) an actor toward a spot in the jet's frame; 1 once it's there */
static int go(Actor *ac, float r, float f, float speed, float dt)
{
    double tx, tz;
    local(r, f, &tx, &tz);
    double dx = tx - ac->x, dz = tz - ac->z, d = sqrt(dx * dx + dz * dz);
    if (d < 0.15) return 1;
    float step = speed * dt;
    if (step > d) step = (float)d;
    ac->x += dx / d * step;
    ac->z += dz / d * step;
    ac->hdg = (float)atan2(dx, dz);
    ac->walk += step * 3.2f;
    return d - step < 0.15;
}

static void face(Actor *ac, float hdg, float dt)
{
    float d = remainderf(hdg - ac->hdg, 2 * PI_F);
    float s = fminf(fabsf(d), dt * 2.5f);
    ac->hdg += d > 0 ? s : -s;
    ac->walk = 0;
}

static void face_jet(Actor *ac, float dt)
{
    face(ac, (float)atan2(K.jx - ac->x, K.jz - ac->z), dt);
}

/* where a station's store hangs, in the world */
static void station_pos(int s, double *x, double *y, double *z)
{
    const Aircraft *a = &G.ac;
    const float *p = ac_station(G.ac.type, s);
    *x = a->x + a->rot[0] * p[0] + a->rot[3] * p[1] + a->rot[6] * p[2];
    *y = a->y + a->rot[1] * p[0] + a->rot[4] * p[1] + a->rot[7] * p[2];
    *z = a->z + a->rot[2] * p[0] + a->rot[5] * p[1] + a->rot[8] * p[2];
}

/* ---------------------------------------------------------------- the work itself */

static void fuel_clamp(void)
{
    Aircraft *a = &G.ac;
    float mx = ac_fuel_max(a);
    if (a->fuel > mx) a->fuel = mx;
}

/* a store comes off a station (a drop tank takes its fuel with it) */
static void take_off(int s)
{
    Aircraft *a = &G.ac;
    a->stores[s] = STORE_NONE;
    fuel_clamp();
}

/* a store goes on (a new drop tank comes full) */
static void hang(int s, int store)
{
    Aircraft *a = &G.ac;
    a->stores[s] = (unsigned char)store;
    if (store == STORE_FUEL) { a->fuel += TANK_FUEL_KG; fuel_clamp(); }
}

static int next_station(int from)
{
    for (int s = from; s < AC_STATIONS; s++) if (G.ac.stores[s] != K.want[s]) return s;
    return -1;
}

static void done_fuel(void)
{
    Aircraft *a = &G.ac;
    if (a->fuel < K.fuel_to) a->fuel = K.fuel_to;
    fuel_clamp();
    a->fuel_out = 0;
    G.low_fuel_warned = 0;
    G.master_caution = 0;
    K.jobs &= ~CREW_FUEL;
}

static void done_arm(void)
{
    for (int s = 0; s < AC_STATIONS; s++)
        if (G.ac.stores[s] != K.want[s]) { take_off(s); if (K.want[s] != STORE_NONE) hang(s, K.want[s]); }
    weapons_reload();
    weapons_refill_flares();
    K.carry = STORE_NONE;
    K.jobs &= ~CREW_ARM;
}

static void done_fix(void)
{
    weapons_repair();
    K.fixing = 0;
    K.jobs &= ~CREW_FIX;
}

/* ---------------------------------------------------------------- the API */

void crew_reset(void)
{
    memset(&K, 0, sizeof K);
    K.carry = STORE_NONE;
}

int crew_can_work(void)
{
    Airport ap;
    const Aircraft *a = &G.ac;
    return a->type == PLANE_A10 && !a->crashed && game_at_airport(&ap);
}

int crew_busy(void) { return K.jobs != 0; }

int crew_jet_hurt(void)
{
    return weapons_damage() > 0.5f || G.ac.eng_broken[0] || G.ac.eng_broken[1];
}
int crew_jobs(void) { return K.jobs; }

int crew_start(int jobs, const unsigned char *want, float fuel_to)
{
    if (!crew_can_work()) return 0;
    if (!K.jobs) {
        int out = K.p[P_CHIEF].on || K.truck.on || K.cart.on;
        if (!out) spot_frame();
        /* the crew come out from the side of the apron, behind the left wing */
        if (!K.p[P_CHIEF].on) {
            for (int i = 0; i < NUM_P; i++) {
                local(-24.0f - i * 1.2f, -20.0f - (i & 1) * 1.5f, &K.p[i].x, &K.p[i].z);
                K.p[i].on = i != P_FUELER;   /* the fuel man rides in the truck */
                K.p[i].hdg = K.jh;
            }
        }
    }
    if (jobs & CREW_FUEL) {
        if (!(K.jobs & CREW_FUEL) || fuel_to > K.fuel_to) K.fuel_to = fuel_to;
        if (K.tr == TR_OFF || K.tr == TR_OUT) {
            if (!K.truck.on) { local(38, 30, &K.truck.x, &K.truck.z); K.truck.hdg = K.jh + PI_F; K.truck.on = 1; }
            K.tr = TR_IN;
        }
    }
    if (jobs & CREW_ARM) {
        if (want) memcpy(K.want, want, sizeof K.want);
        else memcpy(K.want, G.ac.stores, sizeof K.want);
        if (K.ca == CA_OFF || K.ca == CA_OUT) {
            if (!K.cart.on) { local(-22, -24, &K.cart.x, &K.cart.z); K.cart.hdg = K.jh; K.cart.on = 1; }
            K.ca = CA_DRIVE;
            K.st = next_station(0);
            K.carry = STORE_NONE;
        }
    }
    if ((jobs & CREW_FIX) && !(K.jobs & CREW_FIX)) {
        K.fix_t = 0;
        K.fix_len = 7.0f + weapons_damage() * 0.08f;
        K.fixing = 0;
    }
    K.jobs |= jobs;
    return 1;
}

void crew_finish(void)
{
    if (K.jobs & CREW_FUEL) done_fuel();
    if (K.jobs & CREW_ARM) done_arm();
    if (K.jobs & CREW_FIX) done_fix();
    if (K.tr != TR_OFF) K.tr = TR_OUT;
    if (K.ca != CA_OFF) K.ca = CA_OUT;
    K.hyd = 0;
}

void crew_update(float dt)
{
    Aircraft *a = &G.ac;
    if (!K.jobs && !K.p[P_CHIEF].on && !K.truck.on && !K.cart.on) return;
    if (dt > 0.1f) dt = 0.1f;
    /* the jet moved off (or was lost): they hurry through the rest and get out of the way */
    if (K.jobs) {
        double dx = a->x - K.jx, dz = a->z - K.jz;
        if (a->crashed || dx * dx + dz * dz > 4.0 || a->gs > 0.8f) {
            int left = K.jobs;
            crew_finish();
            if (!a->crashed) toast(RGB(255, 210, 120), "The ground crew hurried clear%s", left ? " and finished up" : "");
        }
    }
    K.hyd = 0;

    /* ---- the fuel truck ---- */
    Actor *tk = &K.truck, *fm = &K.p[P_FUELER];
    switch (K.tr) {
    case TR_IN:
        if (go(tk, 8.0f, 6.0f, DRIVE, dt)) {
            face(tk, K.jh + PI_F, dt);
            if (fabsf(remainderf(tk->hdg - (K.jh + PI_F), 2 * PI_F)) < 0.05f) {
                K.tr = TR_HOSE;
                local(6.8f, 4.5f, &fm->x, &fm->z);
                fm->on = 1;
            }
        }
        break;
    case TR_HOSE:   /* the fuel man pulls the hose to the jet's refuel point */
        if (go(fm, 1.9f, 1.4f, WALK, dt)) { face_jet(fm, dt); K.tr_t += dt; if (K.tr_t > 1.2f) { K.tr = TR_FLOW; K.tr_t = 0; } }
        break;
    case TR_FLOW:
        face_jet(fm, dt);
        if (K.jobs & CREW_FUEL) {
            a->fuel += FLOW * dt;
            if (a->fuel >= K.fuel_to || a->fuel >= ac_fuel_max(a)) done_fuel();
        } else { K.tr = TR_REEL; K.tr_t = 0; }
        break;
    case TR_REEL:
        if (go(fm, 6.8f, 4.5f, WALK, dt)) { fm->on = 0; K.tr = TR_OUT; }
        break;
    case TR_OUT:
        fm->on = 0;
        if (go(tk, 40.0f, 32.0f, DRIVE, dt)) { tk->on = 0; K.tr = TR_OFF; }
        break;
    default: break;
    }

    /* ---- the weapons cart and its two loaders ---- */
    Actor *ct = &K.cart, *l1 = &K.p[P_LOAD1], *l2 = &K.p[P_LOAD2];
    float cr = -2.2f, cf = 5.2f;          /* where the cart is headed: the gun's loading door, unless at a wing */
    if (K.ca == CA_DRIVE || K.ca == CA_LOWER || K.ca == CA_RAISE) {
        if (K.st >= 0) { cr = ac_station(G.ac.type, K.st)[0]; cf = ac_station(G.ac.type, K.st)[2] + 2.9f; }
    }
    switch (K.ca) {
    case CA_DRIVE:
        if (K.st < 0) { K.ca = CA_GUN; K.ca_t = 0; break; }
        {
            int there = go(ct, cr, cf, 2.4f, dt);
            int c1 = go(l1, cr - 1.1f, cf + 0.3f, WALK, dt), c2 = go(l2, cr + 1.1f, cf + 0.3f, WALK, dt);
            if (there) face(ct, K.jh + PI_F, dt);
            if (there && c1 && c2 && fabsf(remainderf(ct->hdg - (K.jh + PI_F), 2 * PI_F)) < 0.05f) {
                K.ca_t = 0;
                if (a->stores[K.st] != STORE_NONE) { K.carry = a->stores[K.st]; take_off(K.st); K.lift = 1; K.ca = CA_LOWER; }
                else { K.carry = K.want[K.st]; K.lift = 0; K.ca = CA_RAISE; }
            }
        }
        break;
    case CA_LOWER:
        face_jet(l1, dt); face_jet(l2, dt);
        K.ca_t += dt; K.hyd = 1;
        K.lift = 1 - K.ca_t / LOWER_T;
        if (K.ca_t >= LOWER_T) {
            K.lift = 0;
            K.ca_t = 0;
            if (K.want[K.st] != STORE_NONE) { K.carry = K.want[K.st]; K.ca = CA_RAISE; }
            else { K.carry = STORE_NONE; K.st = next_station(K.st + 1); K.ca = CA_DRIVE; }
        }
        break;
    case CA_RAISE:
        face_jet(l1, dt); face_jet(l2, dt);
        K.ca_t += dt; K.hyd = 1;
        K.lift = K.ca_t / RAISE_T;
        if (K.ca_t >= RAISE_T) {
            hang(K.st, K.carry);
            audio_play(SND_GEAR_LOCK, 0.5f, 1.4f);
            K.carry = STORE_NONE;
            K.lift = 0;
            K.st = next_station(K.st + 1);
            K.ca = CA_DRIVE;
        }
        break;
    case CA_GUN:   /* last, they reload the gun through its door on the left side of the nose */
        {
            int there = go(ct, cr, cf, 2.4f, dt);
            int c1 = go(l1, cr - 1.0f, cf - 1.2f, WALK, dt), c2 = go(l2, cr - 1.0f, cf + 1.2f, WALK, dt);
            if (there) face(ct, K.jh + PI_F * 0.5f, dt);
            if (c1) face_jet(l1, dt);
            if (c2) face_jet(l2, dt);
            if (there && c1 && c2) K.ca_t += dt;
            if (K.ca_t > 3.5f) { done_arm(); K.ca = CA_OUT; }
        }
        break;
    case CA_OUT:
        {
            int c0 = go(ct, -22, -24, 2.4f, dt);
            if (c0) ct->on = 0;
        }
        break;
    default: break;
    }

    /* ---- the crew chief: under the engines while fixing, then by the nose ---- */
    Actor *ch = &K.p[P_CHIEF];
    if (K.jobs & CREW_FIX) {
        if (go(ch, -2.4f, -4.5f, WALK, dt)) {
            face(ch, K.jh + PI_F * 0.5f, dt);
            K.fixing = 1;
            K.fix_t += dt;
            if (K.fix_t >= K.fix_len) { done_fix(); toast(RGB(150, 230, 160), "The crew chief has fixed the jet"); }
        }
    } else if (K.jobs) {
        if (go(ch, -3.0f, 7.5f, WALK, dt)) face_jet(ch, dt);
    }

    /* ---- all done: everyone walks back off the apron ---- */
    if (!K.jobs) {
        int home = 1;
        for (int i = 0; i < NUM_P; i++) {
            if (!K.p[i].on || i == P_FUELER) continue;
            if (K.ca == CA_OUT && (i == P_LOAD1 || i == P_LOAD2) && K.cart.on) { go(&K.p[i], -23.0f - i, -23.0f, WALK, dt); home = 0; continue; }
            if (go(&K.p[i], -24.0f - i * 1.2f, -20.0f - (i & 1) * 1.5f, WALK, dt)) K.p[i].on = 0;
            else home = 0;
        }
        if (home && !K.truck.on && !K.cart.on) { K.ca = CA_OFF; K.tr = TR_OFF; }
    }
}

/* ---------------------------------------------------------------- drawing */

static void build(void)
{
    /* the fuel truck: an olive cab and a big tank, 8 m long, front along +z */
    const u32 olive = RGB(98, 106, 74), dark = RGB(40, 42, 38), glass = RGB(60, 80, 96), steel = RGB(150, 152, 150);
    mesh_init(&g_truck, NULL, 0);
    mesh_box(&g_truck, 0, 0.75f, 0, 1.15f, 0.2f, 4.0f, dark);            /* chassis */
    mesh_box(&g_truck, 0, 1.65f, 3.1f, 1.2f, 0.85f, 0.9f, olive);        /* cab */
    mesh_box(&g_truck, 0, 2.05f, 3.95f, 1.0f, 0.38f, 0.06f, glass);      /* windscreen */
    mesh_box(&g_truck, 0, 1.95f, -0.9f, 1.2f, 1.0f, 2.9f, olive);        /* tank */
    mesh_box(&g_truck, 0, 3.0f, -0.9f, 0.5f, 0.06f, 1.4f, steel);        /* the walkway on top */
    mesh_box(&g_truck, -0.7f, 1.3f, -3.95f, 0.45f, 0.45f, 0.12f, steel); /* hose reel */
    for (int i = 0; i < 3; i++) {
        float z = i == 0 ? 3.0f : (i == 1 ? -1.6f : -3.0f);
        mesh_box(&g_truck, -1.15f, 0.5f, z, 0.18f, 0.5f, 0.5f, RGB(20, 20, 20));
        mesh_box(&g_truck, 1.15f, 0.5f, z, 0.18f, 0.5f, 0.5f, RGB(20, 20, 20));
    }
    /* the weapons lift cart: low and yellow, with a lifting table on arms */
    const u32 yel = RGB(206, 172, 52);
    mesh_init(&g_cart, NULL, 0);
    mesh_box(&g_cart, 0, 0.45f, -0.4f, 0.6f, 0.25f, 1.1f, yel);          /* body */
    mesh_box(&g_cart, 0, 0.95f, -1.2f, 0.32f, 0.25f, 0.3f, dark);        /* seat and engine */
    mesh_box(&g_cart, -0.45f, 0.62f, 0.9f, 0.06f, 0.06f, 0.6f, yel);     /* lift arms */
    mesh_box(&g_cart, 0.45f, 0.62f, 0.9f, 0.06f, 0.06f, 0.6f, yel);
    for (int i = -1; i <= 1; i += 2) {
        mesh_box(&g_cart, i * 0.62f, 0.25f, 0.4f, 0.1f, 0.25f, 0.25f, RGB(20, 20, 20));
        mesh_box(&g_cart, i * 0.62f, 0.25f, -1.1f, 0.1f, 0.25f, 0.25f, RGB(20, 20, 20));
    }
    /* a piece of hose, 1 m long along z, stretched to fit */
    mesh_init(&g_hose, NULL, 0);
    mesh_box(&g_hose, 0, 0, 0.5f, 0.06f, 0.06f, 0.5f, RGB(30, 30, 30));
    g_built = 1;
}

static void draw_at(const Mesh *m, double x, double y, double z, float hdg)
{
    Xform xf;
    xf_identity(&xf);
    xf.x = x; xf.y = y; xf.z = z;
    rot_from_hpb(xf.rot, hdg, 0, 0);
    mesh_draw(m, &xf);
}

/* the cart's lifting table, and where a store rides on it */
static void table_pos(double *x, double *y, double *z)
{
    float s = sinf(K.cart.hdg), c = cosf(K.cart.hdg);
    *x = K.cart.x + s * 1.3f;
    *z = K.cart.z + c * 1.3f;
    *y = scene_ground(*x, *z) + 0.8;
}

void crew_draw(void)
{
    if (!K.p[P_CHIEF].on && !K.truck.on && !K.cart.on && !K.p[P_FUELER].on) return;
    const R3DCam *cam = r3d_camera();
    if (world_dist(cam->x, cam->z, K.jx, K.jz) > 700) return;
    if (!g_built) build();
    for (int i = 0; i < NUM_P; i++) {
        const Actor *p = &K.p[i];
        if (p->on) model_draw_person(p->x, scene_ground(p->x, p->z), p->z, p->hdg, p->walk, SHIRT[i]);
    }
    if (K.truck.on) draw_at(&g_truck, K.truck.x, scene_ground(K.truck.x, K.truck.z), K.truck.z, K.truck.hdg);
    if (K.cart.on) draw_at(&g_cart, K.cart.x, scene_ground(K.cart.x, K.cart.z), K.cart.z, K.cart.hdg);
    /* the hose, from the truck's reel to the fuel man's hands */
    if (K.truck.on && K.p[P_FUELER].on && (K.tr == TR_HOSE || K.tr == TR_FLOW || K.tr == TR_REEL)) {
        float s = sinf(K.truck.hdg), c = cosf(K.truck.hdg);
        double ax = K.truck.x - s * 3.95f - c * 0.7f, az = K.truck.z - c * 3.95f + s * 0.7f;
        double ay = scene_ground(ax, az) + 1.3;
        const Actor *f = &K.p[P_FUELER];
        double bx = f->x + sinf(f->hdg) * 0.35f, bz = f->z + cosf(f->hdg) * 0.35f, by = scene_ground(bx, bz) + 1.0;
        float d[3] = {(float)(bx - ax), (float)(by - ay), (float)(bz - az)};
        float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > 0.1f) {
            float fw[3] = {d[0] / len, d[1] / len, d[2] / len};
            float rt[3] = {fw[2], 0, -fw[0]};
            float rl = sqrtf(rt[0] * rt[0] + rt[2] * rt[2]);
            if (rl < 1e-3f) { rt[0] = 1; rl = 1; }
            rt[0] /= rl; rt[2] /= rl;
            float up[3] = {fw[1] * rt[2] - fw[2] * rt[1], fw[2] * rt[0] - fw[0] * rt[2], fw[0] * rt[1] - fw[1] * rt[0]};
            Xform xf;
            xf.x = ax; xf.y = ay; xf.z = az;
            for (int k = 0; k < 3; k++) { xf.rot[k] = rt[k]; xf.rot[3 + k] = up[k]; xf.rot[6 + k] = d[k]; }
            mesh_draw(&g_hose, &xf);
        }
    }
    /* the store riding up (or down) between the cart's table and its pylon */
    if (K.cart.on && K.carry != STORE_NONE && K.st >= 0) {
        const Mesh *m = model_store(K.carry);
        if (m) {
            double tx, ty, tz, sx, sy, sz;
            table_pos(&tx, &ty, &tz);
            station_pos(K.st, &sx, &sy, &sz);
            float k = K.lift < 0 ? 0 : K.lift > 1 ? 1 : K.lift;
            float kh = k < 0.6f ? k / 0.6f : 1;           /* slides under the pylon first, then rises */
            float kv = k < 0.6f ? 0 : (k - 0.6f) / 0.4f;
            /* the store mesh hangs below its station point, so that point rides 0.6 m over the table */
            Xform xf;
            xf.x = tx + (sx - tx) * kh;
            xf.z = tz + (sz - tz) * kh;
            xf.y = (ty + 0.6) + (sy - (ty + 0.6)) * kv;
            memcpy(xf.rot, G.ac.rot, sizeof xf.rot);
            mesh_draw(m, &xf);
        }
    }
}

/* ---------------------------------------------------------------- the panel */

#define PX (SCREEN_W - 500)   /* left of the round menu button in the corner */
#define PW 390
#define SKIP_W 74

/* where the panel sits: one line for each job, so it is the same for drawing and for taps */
static float panel_top(float *h)
{
    int n = !!(K.jobs & CREW_FUEL) + !!(K.jobs & CREW_ARM) + !!(K.jobs & CREW_FIX);
    *h = 30.0f + n * 20.0f;
    return SCREEN_H - 50 - *h;
}

void crew_hud(int cockpit)
{
    (void)cockpit;
    if (!K.jobs) return;
    const Aircraft *a = &G.ac;
    char lines[3][80];
    int n = 0;
    if (K.jobs & CREW_FUEL) {
        int to = (int)fminf(K.fuel_to, ac_fuel_max(a));
        if (K.tr == TR_FLOW) snprintf(lines[n++], 80, "Fuel truck: %d of %d kg", (int)a->fuel, to);
        else snprintf(lines[n++], 80, K.tr == TR_IN ? "Fuel truck: on the way" : "Fuel truck: hooking up the hose");
    }
    if (K.jobs & CREW_ARM) {
        int left = 0;
        for (int s = 0; s < AC_STATIONS; s++) left += a->stores[s] != K.want[s];
        if (K.ca == CA_GUN) snprintf(lines[n++], 80, "Loaders: filling the gun");
        else if (K.ca == CA_LOWER) snprintf(lines[n++], 80, "Loaders: taking down station %d", K.st + 1);
        else if (K.ca == CA_RAISE) snprintf(lines[n++], 80, "Loaders: hanging station %d (%d left)", K.st + 1, left);
        else snprintf(lines[n++], 80, "Loaders: %d station%s to load", left, left == 1 ? "" : "s");
    }
    if (K.jobs & CREW_FIX) {
        if (K.fixing) snprintf(lines[n++], 80, "Crew chief: fixing the jet, %d%%", (int)(100 * K.fix_t / K.fix_len));
        else snprintf(lines[n++], 80, "Crew chief: walking to the engines");
    }
    float h, y = panel_top(&h);
    gfx_rect(PX, y, PW, h, RGBA(10, 16, 24, 220));
    gfx_frame(PX, y, PW, h, 1.5f, RGBA(230, 200, 90, 220));
    gfx_text(PX + 10, y + 6, 13, RGB(240, 210, 110), "GROUND CREW");
    for (int i = 0; i < n; i++) gfx_text(PX + 10, y + 26 + i * 20, 13, RGB(225, 230, 235), lines[i]);
    gfx_rect(PX + PW - SKIP_W - 4, y + 4, SKIP_W, 22, RGBA(230, 200, 90, 70));
    gfx_frame(PX + PW - SKIP_W - 4, y + 4, SKIP_W, 22, 1, RGBA(230, 200, 90, 220));
    gfx_text_c(PX + PW - SKIP_W / 2 - 4, y + 8, 13, RGB(255, 235, 160), "SKIP");
}

int crew_touch(float x, float y)
{
    if (!K.jobs) return 0;
    float h, top = panel_top(&h);
    if (x < PX || x > PX + PW || y < top || y > top + h) return 0;
    if (x >= PX + PW - SKIP_W - 10 && y <= top + 32) {
        crew_finish();
        toast(RGB(150, 230, 160), "The ground crew finished the work");
    }
    return 1;
}

/* ---------------------------------------------------------------- sounds */

static float near_vol(double x, double z, float loud)
{
    double dx = x - G.view.x, dz = z - G.view.z;
    float d = (float)sqrt(dx * dx + dz * dz);
    return loud / (1.0f + d / 18.0f);
}

void crew_sounds(float *want, float *pitch)
{
    if (K.truck.on) {
        float v = near_vol(K.truck.x, K.truck.z, K.tr == TR_IN || K.tr == TR_OUT ? 0.5f : 0.3f);
        if (v > want[SND_CAR]) { want[SND_CAR] = v; pitch[SND_CAR] = K.tr == TR_IN || K.tr == TR_OUT ? 0.8f : 0.62f; }
    }
    if (K.tr == TR_FLOW) { want[SND_PUMP] = near_vol(K.truck.x, K.truck.z, 0.6f); pitch[SND_PUMP] = 1.0f; }
    if (K.hyd > 0 && K.cart.on) {
        float v = near_vol(K.cart.x, K.cart.z, 0.45f);
        if (v > want[SND_HYDRAULIC]) { want[SND_HYDRAULIC] = v; pitch[SND_HYDRAULIC] = 1.25f; }
    }
}

float crew_lift(void) { return K.cart.on && K.carry != STORE_NONE && (K.ca == CA_RAISE || K.ca == CA_LOWER) ? K.lift : -1; }

int crew_debug(double *tx, double *tz, double *cx, double *cz)
{
    if (tx) *tx = K.truck.x;
    if (tz) *tz = K.truck.z;
    if (cx) *cx = K.cart.x;
    if (cz) *cz = K.cart.z;
    int left = 0;
    for (int s = 0; s < AC_STATIONS; s++) left += G.ac.stores[s] != K.want[s];
    return (K.jobs & CREW_ARM) ? left : 0;
}
