/* flyers.c - the other friendly aircraft (see flyers.h).
 *
 * Each one flies a simple route worked out from the main base and the way to the enemy: "al" is
 * how far a point is toward the enemy from the base and "ac" how far to the side of that line. The
 * jets and the AWACS fly racetracks (out to one end, a gentle banked turn, back to the other), the
 * Bronco circles a point, and the Black Hawks lift off, fly low over the ground, slow down and set
 * down on their pad or landing zone. The second Hornet and the second Black Hawk keep formation on
 * their leaders. The models are a few boxes and tubes each (about 150 to 450 triangles), drawn only
 * when they are close enough to see, so they cost little on the Vita. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "flyers.h"
#include "game.h"
#include "model.h"
#include "mesh.h"
#include "scene.h"
#include "audio.h"
#include "world.h"
#include "weapons.h"
#include "migs.h"
#include "campaign.h"
#include "r3d.h"

#define PI_F 3.14159265f
#define G_ACC 9.81f
#define UP_RANGE 120000.0       /* they fly while you are within this of the base (m) */
#define COVER_SECS 240.0f       /* how long Lion flight stays over you */
#define SPOT_RANGE 12000.0      /* Nail 21 looks for enemies this far round you */
#define PAD_AL0 520.0           /* the Black Hawk pads: metres along from the runway's start */
#define PAD_AL1 470.0
#define PAD_AC 190.0            /* and across, on the apron */
#define HAWK_V 65.0f            /* Black Hawk cruise (m/s, about 125 knots) */
#define HAWK_AGL 120.0f

static const char *CALL[FLYERS_N] = {"Magic", "Lion 11", "Lion 12", "Nail 21", "Dustoff 1", "Dustoff 2", "Herky 61"};
static const int KIND[FLYERS_N] = {FK_AWACS, FK_HORNET, FK_HORNET, FK_BRONCO, FK_HAWK, FK_HAWK, FK_HERC};
static const char *TYPE[FK_KINDS] = {"E-3 AWACS", "F/A-18 Hornet", "OV-10 Bronco", "UH-60 Black Hawk", "C-130 Hercules"};
/* how far away each kind is still drawn (m) */
static const float SEE[FK_KINDS] = {45000, 18000, 12000, 8000, 25000};

typedef struct {
    int kind, state, lead;      /* lead: the flyer it keeps formation on (-1 none) */
    float off_r, off_b;         /* formation: metres right of and behind the leader */
    double x, y, z;
    float hdg, spd, bank, pitch;
    float t;                    /* a Black Hawk: seconds left on the ground */
    int leg;                    /* racetrack: the end it flies to; Black Hawk: 1 going to the landing zone */
    float rotor;                /* blades and props */
} Fl;

static struct {
    int have, up;
    unsigned gen;
    int64_t cell;
    Airport ap;
    double bx, bz;
    float axis, front;          /* the way to the enemy (radians), and how far the front is (m) */
    float look_t;
    unsigned rnd;
    Fl f[FLYERS_N];
    double lz_x, lz_z;          /* the Black Hawks' landing zone behind the front */
    double nail_x, nail_z;      /* the middle of Nail 21's circle */
    float nail_t;               /* seconds left circling a spot you asked about */
    float cover_t;              /* Lion flight over you: seconds left (counts once they are with you) */
    int covering, lion_kills, eng_mig, fox_said;
    float eng_t;
    float dome;                 /* the AWACS dish */
} F;

static Mesh m_hornet, m_awacs, m_dome, m_bronco, m_prop, m_hawk, m_hrotor, m_trotor, m_herc, m_hprop;
static int built;

static float frand(void)
{
    F.rnd = F.rnd * 1664525u + 1013904223u;
    return (F.rnd >> 8) / 16777216.0f;
}

static float wrapf(float a)
{
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static double ground(double x, double z)
{
    double h = world_height(x, z);
    return h > 0 ? h : 0;
}

/* a point given toward the enemy (al) and to the right of that (ac), in the world */
static void loc(double al, double ac, double *x, double *z)
{
    float s = sinf(F.axis), c = cosf(F.axis);
    *x = F.bx + s * al + c * ac;
    *z = F.bz + c * al - s * ac;
}

static void pad_world(int k, double *x, double *z)
{
    double al, ac;
    flyers_pad(k, &al, &ac);
    airport_point(&F.ap, al, ac, x, z);
}

void flyers_pad(int k, double *along, double *across)
{
    double A = F.have ? -F.ap.len / 2 : -1200;
    *along = A + (k ? PAD_AL1 : PAD_AL0);
    *across = PAD_AC;
}

/* ------------------------------------------------------------------ the models */

static void build(void)
{
    built = 1;
    Mesh *m;
    /* F/A-18 Hornet: 17 m long, two canted fins, grey */
    {
        u32 grey = RGB(132, 140, 148), dark = RGB(60, 64, 70), light = RGB(160, 166, 172), glass = RGB(40, 58, 76);
        m = &m_hornet;
        mesh_init(m, NULL, 0);
        static const float z[6] = {8.6f, 7.0f, 3.0f, -3.0f, -7.0f, -8.4f};
        static const float y[6] = {-0.1f, 0, 0.1f, 0.1f, 0.15f, 0.15f};
        static const float rx[6] = {0.25f, 0.6f, 0.95f, 1.35f, 1.25f, 1.05f};
        static const float ry[6] = {0.25f, 0.55f, 0.75f, 0.7f, 0.62f, 0.55f};
        mesh_tube(m, 6, z, y, rx, ry, 6, 0, grey, NULL, 1);
        mesh_box(m, 0, 0.78f, 4.6f, 0.4f, 0.3f, 1.2f, glass);         /* canopy */
        mesh_box(m, 0, -0.55f, -1.0f, 0.9f, 0.18f, 3.6f, light);       /* belly */
        for (int s = -1; s <= 1; s += 2) {
            mesh_box(m, s * 0.65f, 0.15f, -8.45f, 0.38f, 0.38f, 0.1f, dark);   /* two jet pipes */
            /* the long strake by the cockpit, then the wing */
            float lx[4][3] = {{s * 0.5f, 0.05f, 5.4f}, {s * 0.5f, 0.05f, 0.5f}, {s * 1.6f, 0.05f, 0.5f}, {s * 0.9f, 0.05f, 3.0f}};
            float off[3] = {0, 0.1f, 0};
            mesh_slab(m, lx, off, grey);
            float w[4][3] = {{s * 1.3f, 0, 1.0f}, {s * 1.3f, 0, -3.4f}, {s * 5.7f, -0.1f, -3.0f}, {s * 5.7f, -0.1f, -1.5f}};
            mesh_slab(m, w, off, grey);
            float t[4][3] = {{s * 1.1f, 0, -5.8f}, {s * 1.1f, 0, -8.2f}, {s * 3.5f, -0.05f, -8.5f}, {s * 3.5f, -0.05f, -7.4f}};
            mesh_slab(m, t, off, grey);
            /* the fins, leaning out */
            float fn[4][3] = {{s * 1.0f, 0.6f, -4.0f}, {s * 1.0f, 0.6f, -7.0f}, {s * 2.0f, 3.2f, -7.9f}, {s * 2.0f, 3.2f, -6.4f}};
            float fo[3] = {0.12f, 0, 0};
            mesh_slab(m, fn, fo, grey);
            mesh_box(m, s * 5.75f, -0.05f, -2.2f, 0.06f, 0.06f, 1.4f, RGB(225, 225, 220));   /* wingtip missiles */
        }
    }
    /* E-3 AWACS: a 46 m airliner body with a radar dish on two legs */
    {
        u32 grey = RGB(176, 180, 184), dark = RGB(70, 74, 78), glass = RGB(34, 48, 64), eng = RGB(140, 144, 148);
        m = &m_awacs;
        mesh_init(m, NULL, 0);
        static const float z[7] = {23.0f, 21.0f, 17.0f, 0.0f, -14.0f, -20.0f, -23.0f};
        static const float y[7] = {-0.5f, -0.1f, 0, 0, 0.2f, 0.7f, 1.2f};
        static const float rx[7] = {0.4f, 1.5f, 1.95f, 1.95f, 1.85f, 1.0f, 0.3f};
        static const float ry[7] = {0.4f, 1.55f, 2.05f, 2.05f, 1.9f, 1.1f, 0.35f};
        mesh_tube(m, 7, z, y, rx, ry, 8, 0, grey, NULL, 1);
        mesh_box(m, 0, 0.9f, 20.4f, 1.1f, 0.4f, 0.9f, glass);
        for (int s = -1; s <= 1; s += 2) {
            float w[4][3] = {{s * 1.8f, -1.2f, 4.0f}, {s * 1.8f, -1.2f, -5.5f}, {s * 21.0f, 0.2f, -12.0f}, {s * 21.0f, 0.2f, -9.6f}};
            float off[3] = {0, 0.3f, 0};
            mesh_slab(m, w, off, grey);
            for (int e = 0; e < 2; e++) {
                float ex = s * (e ? 14.0f : 7.6f), ez = e ? -3.6f : 0.8f, ey = e ? -1.8f : -2.5f;
                mesh_box(m, ex, ey, ez, 0.8f, 0.8f, 2.4f, eng);
                mesh_box(m, ex, ey, ez + 2.42f, 0.58f, 0.58f, 0.05f, dark);
            }
            float t[4][3] = {{s * 0.8f, 0.8f, -16.5f}, {s * 0.8f, 0.8f, -21.0f}, {s * 7.2f, 1.0f, -22.8f}, {s * 7.2f, 1.0f, -21.0f}};
            float to[3] = {0, 0.22f, 0};
            mesh_slab(m, t, to, grey);
            /* the dish's legs */
            mesh_box(m, s * 0.5f, 3.0f, -7.0f, 0.15f, 1.3f, 0.9f, grey);
        }
        float fin[4][3] = {{-0.12f, 1.3f, -13.6f}, {-0.12f, 1.3f, -21.4f}, {-0.12f, 10.6f, -23.4f}, {-0.12f, 10.6f, -20.2f}};
        float fo[3] = {0.24f, 0, 0};
        mesh_slab(m, fin, fo, grey);
        /* the dish: a flat drum 9 m across, with a dark band */
        m = &m_dome;
        mesh_init(m, NULL, 0);
        for (int k = 0; k < 10; k++) {
            float a0 = k * 0.6283f, a1 = (k + 1) * 0.6283f;
            float p0[3] = {sinf(a0) * 4.6f, 0.75f, cosf(a0) * 4.6f}, p1[3] = {sinf(a1) * 4.6f, 0.75f, cosf(a1) * 4.6f};
            float q0[3] = {sinf(a0) * 4.6f, -0.75f, cosf(a0) * 4.6f}, q1[3] = {sinf(a1) * 4.6f, -0.75f, cosf(a1) * 4.6f};
            float c0[3] = {0, 0.75f, 0}, c1[3] = {0, -0.75f, 0}, in[3] = {0, 0, 0};
            u32 side = k % 5 == 0 ? dark : RGB(210, 212, 214);
            mesh_quad(m, p0, p1, q1, q0, in, NULL, side);
            mesh_tri3(m, c0, p1, p0, in, RGB(196, 198, 200));
            mesh_tri3(m, c1, q0, q1, in, RGB(150, 152, 156));
        }
    }
    /* OV-10 Bronco: a pod with a big canopy, two booms, a high straight wing, two props */
    {
        u32 grey = RGB(112, 122, 108), dark = RGB(48, 52, 48), glass = RGB(70, 96, 120), light = RGB(150, 156, 146);
        m = &m_bronco;
        mesh_init(m, NULL, 0);
        static const float z[5] = {4.4f, 3.4f, 1.0f, -1.6f, -2.6f};
        static const float y[5] = {-0.3f, 0, 0.1f, 0.15f, 0.25f};
        static const float rx[5] = {0.25f, 0.55f, 0.62f, 0.55f, 0.3f};
        static const float ry[5] = {0.3f, 0.6f, 0.75f, 0.65f, 0.35f};
        mesh_tube(m, 5, z, y, rx, ry, 6, 0, grey, NULL, 1);
        mesh_box(m, 0, 0.75f, 1.8f, 0.5f, 0.42f, 1.6f, glass);          /* the long glass canopy */
        float w[4][3] = {{-6.0f, 1.2f, 1.3f}, {-6.0f, 1.2f, -0.3f}, {6.0f, 1.2f, -0.3f}, {6.0f, 1.2f, 1.3f}};
        float wo[3] = {0, 0.14f, 0};
        mesh_slab(m, w, wo, grey);
        for (int s = -1; s <= 1; s += 2) {
            mesh_box(m, s * 1.6f, 0.9f, 0.8f, 0.42f, 0.5f, 1.5f, grey);   /* engine nacelle */
            mesh_box(m, s * 1.6f, 0.95f, -3.4f, 0.16f, 0.2f, 3.0f, grey); /* boom */
            mesh_box(m, s * 1.6f, 1.75f, -5.9f, 0.06f, 0.9f, 0.6f, grey); /* fin */
            mesh_box(m, s * 1.6f, -0.3f, 0.6f, 0.05f, 0.6f, 0.05f, dark); /* gear leg */
            mesh_box(m, s * 4.0f, 1.2f, 0.4f, 0.8f, 0.02f, 0.3f, light);
        }
        mesh_box(m, 0, 2.55f, -6.0f, 1.65f, 0.06f, 0.45f, grey);         /* the tail between the fins */
        m = &m_prop;   /* three blades, 2.6 m across, round the z axis */
        mesh_init(m, NULL, R3D_TWO_SIDED);
        for (int k = 0; k < 3; k++) {
            float a = k * 2.0944f, c = cosf(a), s = sinf(a);
            float p0[3] = {c * 0.1f - s * 0.08f, s * 0.1f + c * 0.08f, 0}, p1[3] = {c * 1.3f - s * 0.08f, s * 1.3f + c * 0.08f, 0};
            float p2[3] = {c * 1.3f + s * 0.08f, s * 1.3f - c * 0.08f, 0}, p3[3] = {c * 0.1f + s * 0.08f, s * 0.1f - c * 0.08f, 0};
            float in[3] = {0, 0, -1};
            mesh_quad(m, p0, p1, p2, p3, in, NULL, dark);
        }
    }
    /* UH-60 Black Hawk: a long low cabin, wheels, four blades */
    {
        u32 drab = RGB(58, 64, 50), drab2 = RGB(48, 52, 42), glass = RGB(60, 80, 96), black = RGB(26, 26, 24);
        m = &m_hawk;
        mesh_init(m, NULL, 0);
        static const float z[5] = {3.6f, 3.0f, 0.5f, -2.2f, -3.0f};
        static const float y[5] = {1.0f, 1.25f, 1.45f, 1.5f, 1.7f};
        static const float rx[5] = {0.45f, 0.9f, 1.15f, 1.1f, 0.6f};
        static const float ry[5] = {0.45f, 0.75f, 0.95f, 0.9f, 0.55f};
        mesh_tube(m, 5, z, y, rx, ry, 6, 0, drab, NULL, 1);
        mesh_box(m, 0, 1.75f, 2.7f, 0.85f, 0.38f, 0.55f, glass);        /* windscreen */
        mesh_box(m, 0, 2.55f, 0.0f, 0.7f, 0.32f, 1.6f, drab2);          /* engines */
        mesh_box(m, 0, 2.95f, 0.3f, 0.12f, 0.15f, 0.12f, black);        /* mast */
        mesh_box(m, 0, 1.9f, -6.2f, 0.25f, 0.3f, 3.4f, drab);           /* tail boom */
        float fin[4][3] = {{-0.08f, 1.8f, -8.6f}, {-0.08f, 1.8f, -9.8f}, {-0.08f, 3.6f, -10.3f}, {-0.08f, 3.6f, -9.4f}};
        float fo[3] = {0.16f, 0, 0};
        mesh_slab(m, fin, fo, drab2);
        mesh_box(m, 0, 2.0f, -9.3f, 1.6f, 0.05f, 0.35f, drab2);         /* stabilator */
        for (int s = -1; s <= 1; s += 2) {
            mesh_box(m, s * 1.12f, 1.4f, 0.3f, 0.02f, 0.55f, 0.75f, black);   /* the cabin doors */
            mesh_box(m, s * 1.0f, 0.3f, 2.2f, 0.12f, 0.3f, 0.3f, black);      /* front wheels */
            mesh_box(m, s * 0.75f, 0.75f, 2.2f, 0.06f, 0.3f, 0.06f, black);
            mesh_box(m, s * 1.6f, 1.9f, -0.4f, 0.5f, 0.05f, 0.25f, drab2);    /* stub wings */
        }
        mesh_box(m, 0, 0.3f, -7.6f, 0.08f, 0.25f, 0.2f, black);         /* tail wheel */
        m = &m_hrotor;   /* four blades, 16 m across, round the y axis */
        mesh_init(m, NULL, R3D_TWO_SIDED);
        for (int k = 0; k < 4; k++) {
            float a = k * 1.5708f, c = cosf(a), s = sinf(a);
            float p0[3] = {c * 0.3f - s * 0.25f, 0, -s * 0.3f - c * 0.25f}, p1[3] = {c * 8.2f - s * 0.25f, 0, -s * 8.2f - c * 0.25f};
            float p2[3] = {c * 8.2f + s * 0.25f, 0, -s * 8.2f + c * 0.25f}, p3[3] = {c * 0.3f + s * 0.25f, 0, -s * 0.3f + c * 0.25f};
            float in[3] = {0, -1, 0};
            mesh_quad(m, p0, p1, p2, p3, in, NULL, black);
        }
        mesh_box(m, 0, 0, 0, 0.35f, 0.12f, 0.35f, drab2);
        m = &m_trotor;   /* the tail rotor, round the x axis */
        mesh_init(m, NULL, R3D_TWO_SIDED);
        mesh_box(m, 0, 0, 0, 0.03f, 1.4f, 0.12f, black);
        mesh_box(m, 0, 0, 0, 0.03f, 0.12f, 1.4f, black);
    }
    /* C-130 Hercules: high wing, four props, a raised tail */
    {
        u32 grey = RGB(104, 112, 104), dark = RGB(46, 50, 46), glass = RGB(40, 56, 70);
        m = &m_herc;
        mesh_init(m, NULL, 0);
        static const float z[6] = {15.0f, 13.6f, 10.0f, -4.0f, -10.0f, -15.0f};
        static const float y[6] = {-0.4f, 0, 0.1f, 0.1f, 0.9f, 2.4f};
        static const float rx[6] = {0.5f, 1.6f, 2.1f, 2.1f, 1.6f, 0.5f};
        static const float ry[6] = {0.5f, 1.8f, 2.2f, 2.2f, 1.4f, 0.5f};
        mesh_tube(m, 6, z, y, rx, ry, 8, 0, grey, NULL, 1);
        mesh_box(m, 0, 1.2f, 13.2f, 1.2f, 0.45f, 0.8f, glass);
        float w[4][3] = {{-20.2f, 2.3f, 3.0f}, {-20.2f, 2.3f, 0.6f}, {20.2f, 2.3f, 0.6f}, {20.2f, 2.3f, 3.0f}};
        float wo[3] = {0, 0.35f, 0};
        mesh_slab(m, w, wo, grey);
        for (int s = -1; s <= 1; s += 2) {
            for (int e = 0; e < 2; e++) mesh_box(m, s * (e ? 10.0f : 5.0f), 2.1f, 3.6f, 0.6f, 0.65f, 2.2f, grey);
            mesh_box(m, s * 2.3f, -1.2f, 1.0f, 0.5f, 0.8f, 3.0f, grey);        /* the gear bulges */
            float t[4][3] = {{s * 0.6f, 2.6f, -11.0f}, {s * 0.6f, 2.6f, -14.6f}, {s * 7.8f, 2.6f, -14.6f}, {s * 7.8f, 2.6f, -12.4f}};
            float to[3] = {0, 0.25f, 0};
            mesh_slab(m, t, to, grey);
        }
        float fin[4][3] = {{-0.12f, 2.6f, -8.8f}, {-0.12f, 2.6f, -14.8f}, {-0.12f, 10.8f, -15.6f}, {-0.12f, 10.8f, -12.8f}};
        float fo[3] = {0.24f, 0, 0};
        mesh_slab(m, fin, fo, grey);
        mesh_box(m, 0, 1.2f, -14.8f, 0.9f, 0.6f, 0.1f, dark);            /* the ramp's edge */
        m = &m_hprop;   /* four blades, 4 m across */
        mesh_init(m, NULL, R3D_TWO_SIDED);
        for (int k = 0; k < 4; k++) {
            float a = k * 1.5708f + 0.4f, c = cosf(a), s = sinf(a);
            float p0[3] = {c * 0.2f - s * 0.12f, s * 0.2f + c * 0.12f, 0}, p1[3] = {c * 2.0f - s * 0.12f, s * 2.0f + c * 0.12f, 0};
            float p2[3] = {c * 2.0f + s * 0.12f, s * 2.0f - c * 0.12f, 0}, p3[3] = {c * 0.2f + s * 0.12f, s * 0.2f - c * 0.12f, 0};
            float in[3] = {0, 0, -1};
            mesh_quad(m, p0, p1, p2, p3, in, NULL, dark);
        }
    }
}

/* ------------------------------------------------------------------ setting up */

void flyers_reset(void)
{
    memset(&F, 0, sizeof F);
    F.eng_mig = -1;
}

/* the second of a pair: placed off its leader's wing */
static void keep_formation(Fl *f, float dt)
{
    const Fl *l = &F.f[f->lead];
    /* Black Hawks sit one behind the other on the pads and at the landing zone */
    float want_r = 140, want_b = 110;
    if (f->kind == FK_HAWK) {
        int near_ground = l->state == FS_GROUND || l->state == FS_LAND || (l->state == FS_LIFT && l->y - ground(l->x, l->z) < 20);
        want_r = near_ground ? 0 : 45;
        want_b = near_ground ? 50 : 60;
    }
    float k = dt > 0 ? fminf(1, dt * 0.5f) : 1;
    f->off_r += (want_r - f->off_r) * k;
    f->off_b += (want_b - f->off_b) * k;
    float s = sinf(l->hdg), c = cosf(l->hdg);
    f->x = l->x + c * f->off_r - s * f->off_b;
    f->z = l->z - s * f->off_r - c * f->off_b;
    if (f->kind == FK_HAWK) f->y = l->y - ground(l->x, l->z) + ground(f->x, f->z);
    else f->y = l->y - 15;
    f->hdg = l->hdg; f->spd = l->spd; f->bank = l->bank; f->pitch = l->pitch;
    f->state = l->state; f->t = l->t; f->leg = l->leg;
}

static void pick_lz(void)
{
    /* behind our lines, a little over half way to the front, off to one side */
    double al = F.front * (0.5f + frand() * 0.12f), ac = (frand() - 0.5f) * 12000;
    loc(al, ac, &F.lz_x, &F.lz_z);
}

static void setup(const Airport *ap)
{
    flyers_reset();
    F.have = 1;
    F.ap = *ap;
    F.cell = ap->cell;
    F.gen = world_gen();
    F.bx = ap->x; F.bz = ap->z;
    F.rnd = (unsigned)(ap->cell * 2246822519u) ^ 0x27d4eb2du;
    int ours = CAMP.base_cell && CAMP.base_cell == ap->cell;
    F.axis = ours ? CAMP.axis : 0;
    F.front = ours ? clampf(campaign_front_at(0) * 1000.0f, 12000, 80000) : 35000;
    loc(F.front - 5000, 0, &F.nail_x, &F.nail_z);
    pick_lz();
    for (int i = 0; i < FLYERS_N; i++) {
        Fl *f = &F.f[i];
        f->kind = KIND[i];
        f->lead = -1;
        f->rotor = frand() * 6;
    }
    Fl *f;
    /* Magic: high on a racetrack across the way, well behind the base */
    f = &F.f[FL_MAGIC];
    loc(-30000, -12000, &f->x, &f->z); f->y = 9000; f->spd = 150; f->leg = 1;
    f->hdg = F.axis + PI_F / 2;
    /* Lion flight: a patrol line across the way, a little under half way to the front */
    f = &F.f[FL_LION1];
    loc(F.front * 0.45f, -6000, &f->x, &f->z); f->y = 6500; f->spd = 210; f->leg = 1;
    f->hdg = F.axis + PI_F / 2;
    F.f[FL_LION2].lead = FL_LION1;
    /* Nail 21: circling just behind the front */
    f = &F.f[FL_NAIL];
    f->x = F.nail_x + 3000; f->z = F.nail_z;
    f->y = ground(f->x, f->z) + 1300; f->spd = 80; f->hdg = PI_F;
    /* Dustoff flight: on their pads, lifting off soon */
    f = &F.f[FL_DUSTOFF1];
    pad_world(0, &f->x, &f->z);
    f->y = ground(f->x, f->z); f->hdg = ap->hdg; f->state = FS_GROUND; f->t = 50; f->leg = 1;
    F.f[FL_DUSTOFF2].lead = FL_DUSTOFF1;
    F.f[FL_DUSTOFF2].off_b = 50;
    /* Herky 61: a slow loop on the far side, behind the base */
    f = &F.f[FL_HERKY];
    loc(-30000, 14000, &f->x, &f->z); f->y = 2400; f->spd = 140; f->leg = 0;
    f->hdg = F.axis;
    for (int i = 0; i < FLYERS_N; i++) if (F.f[i].lead >= 0) keep_formation(&F.f[i], 0);
}

static int find_anchor(Airport *out)
{
    Airport ap;
    if (CAMP.base_cell && airport_by_id(CAMP.base_cell, &ap) && ap.valid && airport_has_base(&ap)) { *out = ap; return 1; }
    if (!world_start_airport(&ap)) return 0;
    *out = ap;
    return 1;
}

static void you_at(double *x, double *y, double *z)
{
    *x = G.ac.x; *y = G.ac.y; *z = G.ac.z;
    if (G.mode == M_WALK) { *x = G.walk_x; *y = G.walk_y; *z = G.walk_z; }
    else if (G.mode == M_DRIVE) { *x = G.car_x; *y = ground(G.car_x, G.car_z); *z = G.car_z; }
}

/* ------------------------------------------------------------------ flying */

/* steer a fixed-wing toward a point and height, banking into turns like an aeroplane */
static void fly_to(Fl *f, double tx, double tz, double ty, float spd, float max_bank, float dt)
{
    float want = world_bearing(f->x, f->z, tx, tz);
    float d = wrapf(want - f->hdg);
    float v = fmaxf(f->spd, 30);
    float rate_max = G_ACC * tanf(max_bank) / v;
    float rate = clampf(d * 0.5f, -rate_max, rate_max);
    float bank_want = atanf(rate * v / G_ACC);
    f->bank += clampf(bank_want - f->bank, -0.4f * dt, 0.4f * dt);
    f->hdg = wrapf(f->hdg + G_ACC * tanf(f->bank) / v * dt);
    f->spd += clampf(spd - f->spd, -3 * dt, 3 * dt);
    /* never lower than 300 m over the ground under it */
    double floor_y = ground(f->x, f->z) + 300;
    if (ty < floor_y) ty = floor_y;
    float vy = clampf((float)(ty - f->y) * 0.05f, -15, 15);
    f->pitch += clampf(atan2f(vy, v) - f->pitch, -0.2f * dt, 0.2f * dt);
    f->y += vy * dt;
    f->x += sinf(f->hdg) * f->spd * dt;
    f->z += cosf(f->hdg) * f->spd * dt;
}

/* back and forth between two points, turning round at each end */
static void racetrack(Fl *f, double al0, double ac0, double al1, double ac1, double y, float spd, float bank, float dt)
{
    double x, z;
    if (f->leg) loc(al1, ac1, &x, &z);
    else loc(al0, ac0, &x, &z);
    if (world_dist(f->x, f->z, x, z) < 2500) f->leg = !f->leg;
    fly_to(f, x, z, y, spd, bank, dt);
}

static void hawk_dest(const Fl *f, double *x, double *z, float *final_hdg)
{
    if (f->leg) { *x = F.lz_x; *z = F.lz_z; *final_hdg = F.axis + PI_F; }
    else { pad_world(0, x, z); *final_hdg = F.ap.hdg; }
}

static void hawk_update(Fl *f, float dt)
{
    double dx, dz;
    float fh;
    hawk_dest(f, &dx, &dz, &fh);
    double gr = ground(f->x, f->z);
    float d = (float)world_dist(f->x, f->z, dx, dz);
    float want_h = world_bearing(f->x, f->z, dx, dz);
    switch (f->state) {
    case FS_GROUND:
        f->spd = 0; f->pitch = 0; f->bank = 0;
        f->y = gr;
        f->t -= dt;
        if (f->t <= 0) { f->state = FS_LIFT; f->t = 0; }
        break;
    case FS_LIFT:
        f->y += 4.0f * dt;
        if (f->y - gr > 15) {     /* nose round toward where it is going, then pick up speed */
            f->hdg = wrapf(f->hdg + clampf(wrapf(want_h - f->hdg), -0.35f * dt, 0.35f * dt));
            if (fabsf(wrapf(want_h - f->hdg)) < 0.5f) f->spd = fminf(f->spd + 3 * dt, 25);
            f->x += sinf(f->hdg) * f->spd * dt;
            f->z += cosf(f->hdg) * f->spd * dt;
        }
        if (f->y - gr > 40) f->state = FS_CRUISE;
        break;
    case FS_CRUISE: {
        float spd = clampf((d - 25) * 0.07f, 3, HAWK_V);
        float acc = clampf(spd - f->spd, -3.5f * dt, 3 * dt);
        f->spd += acc;
        /* a helicopter turns faster the slower it goes, so it never circles round its pad */
        float rate = 0.3f + 0.9f * (1 - f->spd / HAWK_V);
        float turn = d > 15 ? clampf(wrapf(want_h - f->hdg), -rate * dt, rate * dt) : 0;
        f->hdg = wrapf(f->hdg + turn);
        if (d < 120) {   /* slow and close: slide straight over the spot */
            float step = fminf(f->spd * dt, d);
            f->x += (dx - f->x) / fmaxf(d, 0.01f) * step;
            f->z += (dz - f->z) / fmaxf(d, 0.01f) * step;
        } else {
            f->x += sinf(f->hdg) * f->spd * dt;
            f->z += cosf(f->hdg) * f->spd * dt;
        }
        /* low over the ground, looking a little ahead for hills; down to the pad near the end */
        double ax = f->x + sinf(f->hdg) * 400, az = f->z + cosf(f->hdg) * 400;
        double ga = fmax(gr, ground(ax, az));
        float agl = 15 + (HAWK_AGL - 15) * clampf((d - 200) / 1000, 0, 1);
        float vy = clampf((float)(ga + agl - f->y) * 0.4f, -6, 6);
        f->y += vy * dt;
        if (f->y < gr + 2) f->y = gr + 2;
        f->bank = clampf(turn / fmaxf(dt, 1e-3f) * f->spd / G_ACC, -0.4f, 0.4f);
        f->pitch = -0.12f * f->spd / HAWK_V - acc / fmaxf(dt, 1e-3f) * 0.04f;
        if (d < 30 && f->spd < 6) f->state = FS_LAND;
        break;
    }
    case FS_LAND: {
        float step = fminf(3 * dt, d);
        if (d > 0.05f) {
            f->x += (dx - f->x) / d * step;
            f->z += (dz - f->z) / d * step;
        }
        f->spd = fmaxf(0, f->spd - 2 * dt);
        f->hdg = wrapf(f->hdg + clampf(wrapf(fh - f->hdg), -0.4f * dt, 0.4f * dt));
        f->pitch *= 1 - fminf(1, dt);
        f->bank *= 1 - fminf(1, dt);
        float h = (float)(f->y - gr);
        f->y -= (h > 6 ? 2.5f : 1.0f) * dt;
        if (f->y <= gr + 0.02 && d < 1.5f) {
            f->y = gr;
            f->state = FS_GROUND;
            f->t = f->leg ? 50 + frand() * 30 : 100 + frand() * 80;
            f->leg = !f->leg;
            if (f->leg) pick_lz();     /* somewhere new next time */
        } else if (f->y < gr) f->y = gr;
        break;
    }
    }
}

static int mig_live(int m)
{
    int s = migs_info(m, NULL, NULL);
    return s != 0 && s != 6;
}

static void lion_update(Fl *f, float dt)
{
    if (f->state != FS_COVER) {
        racetrack(f, F.front * 0.45f, -14000, F.front * 0.45f, 14000, 6500, 210, 0.5f, dt);
        return;
    }
    double px, py, pz;
    you_at(&px, &py, &pz);
    float d = (float)world_dist(f->x, f->z, px, pz);
    double alt = fmax(py + 1200, ground(px, pz) + 1000);
    /* a MiG near you: go for it */
    int best = -1;
    double bd = 15000, mp[3] = {0};
    for (int m = 0; m < MAX_MIGS; m++) {
        double p[3];
        if (!mig_live(m) || !migs_info(m, p, NULL)) continue;
        double dm = world_dist(px, pz, p[0], p[2]);
        if (dm < bd) { bd = dm; best = m; memcpy(mp, p, sizeof mp); }
    }
    if (best >= 0 && d < 20000) {
        fly_to(f, mp[0], mp[2], mp[1], 250, 1.0f, dt);
        double dm = sqrt((f->x - mp[0]) * (f->x - mp[0]) + (f->y - mp[1]) * (f->y - mp[1]) + (f->z - mp[2]) * (f->z - mp[2]));
        if (best != F.eng_mig) { F.eng_mig = best; F.eng_t = 0; F.fox_said = 0; }
        if (dm < 4000) {
            F.eng_t += dt;
            if (F.eng_t > 1.5f && !F.fox_said) { F.fox_said = 1; campaign_say("Lion 11", "Lion 11, Fox two!"); }
            if (F.eng_t > 6.0f && migs_friend_kill(best, "Lion 11")) {
                F.lion_kills++;
                campaign_say("Lion 11", F.lion_kills > 1 ? "Lion 11, splash another one. Still with you, Warthog." : "Lion 11, splash one MiG! We've got you covered, Warthog.");
                F.eng_mig = -1;
            }
        }
    } else if (d > 5000) {
        fly_to(f, px, pz, alt, 260, 0.9f, dt);
    } else {
        /* circle over you */
        float b = world_bearing(px, pz, f->x, f->z) + 0.45f;
        fly_to(f, px + sinf(b) * 3500, pz + cosf(b) * 3500, alt, 200, 0.8f, dt);
    }
    if (d < 8000 && !F.covering) {
        F.covering = 1;
        campaign_say("Lion 11", "Lion 11 is overhead, Warthog. We have the high cover.");
    }
    if (F.covering) {
        F.cover_t -= dt;
        if (F.cover_t <= 0) {
            f->state = FS_FLY;
            F.covering = 0; F.cover_t = 0;
            campaign_say("Lion 11", "Lion 11, bingo fuel. Heading back to our patrol. Good luck, Warthog.");
        }
    }
}

static void step(float dt)
{
    F.dome += 0.6f * dt;
    if (F.nail_t > 0) {
        F.nail_t -= dt;
        if (F.nail_t <= 0) loc(F.front - 5000, 0, &F.nail_x, &F.nail_z);
    }
    for (int i = 0; i < FLYERS_N; i++) {
        Fl *f = &F.f[i];
        f->rotor += dt * (f->kind == FK_HAWK ? 27 : 40);
        if (f->rotor > 1000) f->rotor -= 1000;
        if (f->lead >= 0) continue;
        switch (f->kind) {
        case FK_AWACS: racetrack(f, -30000, -22000, -30000, 22000, 9000, 150, 0.45f, dt); break;
        case FK_HORNET: lion_update(f, dt); break;
        case FK_BRONCO: {
            float b = world_bearing(F.nail_x, F.nail_z, f->x, f->z) + 0.45f;
            double r = F.nail_t > 0 ? 2500 : 3000;
            double tx = F.nail_x + sinf(b) * r, tz = F.nail_z + cosf(b) * r;
            fly_to(f, tx, tz, ground(f->x, f->z) + 1300, 80, 0.5f, dt);
            break;
        }
        case FK_HAWK: hawk_update(f, dt); break;
        case FK_HERC: racetrack(f, -45000, 14000, -8000, 14000, 2400, 140, 0.45f, dt); break;
        }
    }
    for (int i = 0; i < FLYERS_N; i++) if (F.f[i].lead >= 0) keep_formation(&F.f[i], dt);
}

int flyers_on(void) { return F.have && F.up && G.set.flyers; }

void flyers_update(float dt)
{
    if (!G.set.flyers || G.mode == M_TITLE) { if (F.have) flyers_reset(); return; }
    F.look_t -= dt;
    if (F.look_t <= 0 || !F.have) {
        F.look_t = 2.0f;
        Airport ap;
        if (!find_anchor(&ap)) { if (F.have) flyers_reset(); return; }
        if (!F.have || ap.cell != F.cell || world_gen() != F.gen) setup(&ap);
        double x, y, z;
        you_at(&x, &y, &z);
        F.up = world_dist(x, z, F.bx, F.bz) < UP_RANGE;
    }
    if (!F.have || !F.up) return;
    float t = dt * game_tc();
    int n = (int)ceilf(t / 0.1f);
    if (n < 1) n = 1;
    if (n > 40) { n = 40; t = 4.0f; }
    for (int i = 0; i < n; i++) step(t / n);
}

void flyers_skip(float secs)
{
    while (secs > 0) {
        float d = fminf(secs, 0.05f);
        step(d);
        secs -= d;
    }
}

void flyers_place(int i, double x, double y, double z, float hdg)
{
    if (i < 0 || i >= FLYERS_N) return;
    Fl *f = &F.f[i];
    f->x = x; f->y = y; f->z = z; f->hdg = hdg; f->bank = 0; f->pitch = 0;
    for (int k = 0; k < FLYERS_N; k++) if (F.f[k].lead == i) keep_formation(&F.f[k], 0);
}

int flyers_info(int i, FlyerInfo *out)
{
    if (!F.have || i < 0 || i >= FLYERS_N) return 0;
    const Fl *f = &F.f[i];
    out->kind = f->kind; out->state = f->state;
    out->call = CALL[i]; out->type = TYPE[f->kind];
    out->x = f->x; out->y = f->y; out->z = f->z;
    out->hdg = f->hdg; out->speed = f->spd;
    /* leg 1 = the landing zone is next: sitting on the pads at base, or flying out to the zone */
    out->at_base = f->kind == FK_HAWK && (f->state == FS_GROUND ? f->leg : !f->leg);
    return 1;
}

int flyers_anchor(double *x, double *z, float *axis)
{
    if (!flyers_on()) return 0;
    if (x) *x = F.bx;
    if (z) *z = F.bz;
    if (axis) *axis = F.axis;
    return 1;
}

/* ------------------------------------------------------------------ the radio */

int flyers_cover(void)
{
    if (!flyers_on()) return 0;
    Fl *f = &F.f[FL_LION1];
    if (f->state == FS_COVER) return 2;
    f->state = FS_COVER;
    F.cover_t = COVER_SECS;
    F.covering = 0;
    F.eng_mig = -1;
    return 1;
}

float flyers_cover_left(void) { return F.have && F.f[FL_LION1].state == FS_COVER ? F.cover_t : 0; }
int flyers_lion_kills(void) { return F.lion_kills; }

int flyers_spot(void)
{
    if (!flyers_on()) return -1;
    double px, py, pz;
    you_at(&px, &py, &pz);
    const Target *t;
    int n = weapons_targets(&t), best = -1;
    double bd = SPOT_RANGE;
    for (int pass = 0; pass < 2 && best < 0; pass++) {   /* your mission's targets first, then any */
        for (int i = 0; i < n; i++) {
            if (!t[i].alive || t[i].side != 0 || (pass == 0 && t[i].group != 1)) continue;
            double d = world_dist(px, pz, t[i].x, t[i].z);
            if (d < bd) { bd = d; best = i; }
        }
    }
    if (best < 0) return -1;
    weapons_target(best)->marked = 1;
    weapons_smoke(t[best].x, t[best].z, SMOKE_WHITE, 120);
    /* Nail 21 comes over to circle it for a while */
    F.nail_x = t[best].x; F.nail_z = t[best].z; F.nail_t = 300;
    return best;
}

/* ------------------------------------------------------------------ drawing */

static void at(Xform *out, const Xform *b, float px, float py, float pz)
{
    *out = *b;
    out->x = b->x + b->rot[0] * px + b->rot[3] * py + b->rot[6] * pz;
    out->y = b->y + b->rot[1] * px + b->rot[4] * py + b->rot[7] * pz;
    out->z = b->z + b->rot[2] * px + b->rot[5] * py + b->rot[8] * pz;
}

static void spin(const Mesh *m, const Xform *b, float px, float py, float pz, int axis, float ang)
{
    Xform a, s;
    at(&a, b, px, py, pz);
    xf_local(&s, &a, 0, 0, 0, axis, ang);
    mesh_draw(m, &s);
}

static void light(const Xform *b, float px, float py, float pz, float size, int r, int g, int bl)
{
    Xform a;
    at(&a, b, px, py, pz);
    model_glow(a.x, a.y, a.z, size, r, g, bl);
}

void flyers_draw(void)
{
    if (!flyers_on()) return;
    if (!built) build();
    const R3DCam *cam = r3d_camera();
    int night = SL.night > 0.3f;
    float tr = G.time_real;
    for (int i = 0; i < FLYERS_N; i++) {
        const Fl *f = &F.f[i];
        double dx = f->x - cam->x, dy = f->y - cam->y, dz = f->z - cam->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        if (d > SEE[f->kind]) continue;
        {
            /* wholly outside the view: skip it (the box is a little bigger than the aircraft) */
            float pad = f->kind == FK_AWACS ? 27 : f->kind == FK_HERC ? 22 : 12;
            float vpad = f->kind == FK_AWACS ? 15 : f->kind == FK_HERC ? 12 : 8;
            if (scene_hidden_box(f->x - pad, f->y - vpad, f->z - pad, f->x + pad, f->y + vpad, f->z + pad)) continue;
        }
        Xform b;
        b.x = f->x; b.y = f->y; b.z = f->z;
        rot_from_hpb(b.rot, f->hdg, f->pitch, f->bank);
        float span = 6;
        switch (f->kind) {
        case FK_HORNET: mesh_draw(&m_hornet, &b); span = 5.8f; break;
        case FK_AWACS:
            mesh_draw(&m_awacs, &b);
            spin(&m_dome, &b, 0, 5.0f, -7.0f, 1, F.dome);
            span = 21;
            break;
        case FK_BRONCO:
            mesh_draw(&m_bronco, &b);
            for (int s = -1; s <= 1; s += 2) spin(&m_prop, &b, s * 1.6f, 0.9f, 2.4f, 2, f->rotor * s);
            span = 6;
            break;
        case FK_HAWK:
            mesh_draw(&m_hawk, &b);
            spin(&m_hrotor, &b, 0, 3.1f, 0.3f, 1, f->rotor);
            spin(&m_trotor, &b, 0.3f, 2.6f, -10.0f, 0, f->rotor * 4);
            span = 1.2f;
            break;
        case FK_HERC:
            mesh_draw(&m_herc, &b);
            for (int s = -1; s <= 1; s += 2)
                for (int e = 0; e < 2; e++) spin(&m_hprop, &b, s * (e ? 10.0f : 5.0f), 2.1f, 5.9f, 2, f->rotor + e);
            span = 20.3f;
            break;
        }
        if (night) {
            /* red and green on the wing tips, a white strobe and a red beacon; bigger far away to still show */
            float g = fmaxf(0.35f, d * 0.0035f);
            light(&b, -span, 0.2f, 0, g, 255, 40, 30);
            light(&b, span, 0.2f, 0, g, 40, 255, 80);
            float ph = fmodf(tr + i * 0.37f, 1.2f);
            if (ph < 0.08f) light(&b, 0, f->kind == FK_HAWK ? 3.4f : 1.5f, -2, g * 1.4f, 255, 255, 255);
            if (fmodf(tr + i * 0.21f, 1.6f) < 0.3f) light(&b, 0, f->kind == FK_HAWK ? 0.6f : -1.5f, 0, g, 255, 50, 30);
        }
    }
}

void flyers_sounds(float *want, float *pitch)
{
    if (!flyers_on() || G.mode == M_PAUSE) return;
    const R3DCam *cam = r3d_camera();
    float inside = G.mode == M_FLY && G.cam_shown == CAM_COCKPIT ? 0.6f : 1.0f;
    for (int i = 0; i < FLYERS_N; i++) {
        const Fl *f = &F.f[i];
        double dx = f->x - cam->x, dy = f->y - cam->y, dz = f->z - cam->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        int snd = f->kind == FK_HAWK ? SND_ROTOR : SND_MIG;
        float range = f->kind == FK_HORNET ? 4000 : f->kind == FK_HAWK ? 1500 : f->kind == FK_AWACS ? 6000 : 2500;
        if (d > range) continue;
        float loud = f->kind == FK_HORNET ? 0.6f : f->kind == FK_HAWK ? 0.7f : 0.4f;
        if (f->kind == FK_HAWK && f->state == FS_GROUND) loud *= 0.6f;
        float v = loud * (1 - d / range) * (1 - d / range) * inside;
        float toward = d > 1 ? -(float)((dx * sinf(f->hdg) + dz * cosf(f->hdg)) / d) * f->spd : 0;
        float p = f->kind == FK_HORNET ? 1.05f : f->kind == FK_HAWK ? 1.0f : 0.5f;
        if (v > want[snd]) { want[snd] = v; pitch[snd] = p * sound_doppler(toward); }
    }
}
