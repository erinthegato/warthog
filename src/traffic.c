/* traffic.c - the busier main base: see traffic.h.
 *
 * The jets: each one has a parking spot on the apron, in a row facing the buildings. To leave, a tug
 * pushes it back until it points along the runway, then it taxis along the lane beside the runway to
 * the end it takes off from (into the wind), waits at the hold line, lines up and rolls. After take-off
 * it climbs away and is gone for a while, then comes back on a long final, lands, rolls out, turns off
 * onto the lane and taxis back to its spot. Only one jet moves on the runway and the lane at a time,
 * so they never meet. The trucks and people follow loops of points. Everything is in the airport's own
 * frame: "al" along the runway, "ac" across it (to the right), and "la" a heading in that frame
 * (0 = along +, pi/2 = across +), which is the world heading minus the runway's. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "traffic.h"
#include "game.h"
#include "model.h"
#include "mesh.h"
#include "scene.h"
#include "audio.h"
#include "planes.h"
#include "weapons.h"
#include "sim.h"

#define PI_F 3.14159265f
#define TAXI_V 9.0f          /* m/s, about 17 knots */
#define TURN_R 18.0f         /* tightest taxi turn (m) */
#define GLIDE 0.0524f        /* 3 degrees */
#define FINAL_D 9000.0f      /* arrivals start this far out (m) */
#define APP_V 70.0f          /* final approach speed (m/s) */
#define ROT_V 62.0f          /* lift-off speed */
#define PUSH_V 1.3f          /* pushback speed */
#define PUSH_R 22.0f         /* pushback turn (m) */
#define GONE_R 9500.0        /* far enough from the field to vanish */
#define MAX_WP 10
#define NSPOT 6
#define NVEH 5
#define NPEOPLE 16

static const char *CALLS[TRAFFIC_JETS] = {"Hawg 31", "Hawg 32", "Tusk 41", "Tusk 42", "Boar 51"};

typedef struct {
    int st, spot, dir, ga, hold;
    double al, ac, y;            /* y: wheels above the runway (0 on the ground) */
    float la, spd, pitch, bank, gear;
    float t;                      /* timer: how long to stay parked or away */
    float d;                      /* on final: metres to touchdown */
    float turned;                 /* climbing away: how far it has turned */
    float wp[MAX_WP][2];
    int nwp, iwp, hold_at;        /* hold_at: wait at this waypoint for the runway (-1 none) */
    int lineup;                   /* waypoints after the hold line lead onto the runway */
    Aircraft look;
} Jet;

enum { V_PICKUP, V_BOWSER, V_JEEP, V_CARGO, V_TUG };
typedef struct { float al, ac, stop; } RPt;
typedef struct {
    int kind, on;
    const RPt *r; int nr, seg;
    double al, ac;
    float la, spd, wait, steer;
    float vmax;
} Veh;

/* people */
enum { P_BASE, P_CHIEF, P_PILOT };
typedef struct {
    int kind, on, jet;           /* P_CHIEF: whose jet */
    double al, ac;
    float la, walk, wait;
    int at, to, via_hub;         /* base walkers: the spot they are at and going to */
    u32 shirt;
} Person;

static struct {
    int have;                     /* set up at a base */
    int64_t cell;
    unsigned gen;
    Airport ap;
    double L, W, A, lane;         /* runway length, width, its near end (along), the taxi lane (across) */
    double sa[NSPOT];             /* parking spots, along (all at across SPOT_AC) */
    Jet j[TRAFFIC_JETS];
    int lock;                     /* the jet moving on the runway or the lane, or -1 */
    int next_dep;                 /* take turns: a departure, then an arrival */
    float give_way;               /* the tower gave the player the runway */
    float look_t;
    Veh v[NVEH];
    Person p[NPEOPLE];
    int np;
    /* the base square's walking spots: 0 is the middle, then the building doors */
    double spot_al[8], spot_ac[8];
    int nspots;
    int tug_jet;                  /* the jet the tug is pushing, or -1 */
    unsigned rnd;
    float run_t;
} T;

#define SPOT_AC 140.0

static float frand(void)
{
    T.rnd = T.rnd * 1103515245u + 12345u;
    return ((T.rnd >> 8) & 0xffff) / 65535.0f;
}

static float wrapf(float a) { return remainderf(a, 2 * PI_F); }

/* ---------------------------------------------------------------- frames */

static void to_world(double al, double ac, double *x, double *z) { airport_point(&T.ap, al, ac, x, z); }
static float world_hdg(float la) { return T.ap.hdg + la; }

static void player_spot(int *kind, double *al, double *ac, double *agl, float *speed)
{
    /* where you are, as something the traffic should not run into: 0 nothing, 1 the jet, 2 on foot, 3 the car */
    *kind = 0; *al = *ac = 0; *agl = 0; *speed = 0;
    int m = G.mode;
    if (m == M_WALK) { airport_local(&T.ap, G.walk_x, G.walk_z, al, ac); *kind = 2; return; }
    if (m == M_DRIVE) { airport_local(&T.ap, G.car_x, G.car_z, al, ac); *kind = 3; return; }
    const Aircraft *a = &G.ac;
    if (a->crashed == CRASH_DEAD) return;
    airport_local(&T.ap, a->x, a->z, al, ac);
    *agl = a->on_ground ? 0 : a->y - T.ap.elev;
    *speed = a->gs;
    *kind = 1;
}

/* is (al, ac) in front of something at (fa, fc) heading la, within dist and half width? */
static int ahead(double fa, double fc, float la, double al, double ac, float dist, float half)
{
    double da = al - fa, dc = ac - fc;
    float f = (float)(da * cosf(la) + dc * sinf(la));
    float s = (float)(-da * sinf(la) + dc * cosf(la));
    return f > 0 && f < dist && fabsf(s) < half;
}

/* the runway is yours: you are on it, or low and close in the air, or the tower gave it to you */
static int runway_blocked(void)
{
    if (T.give_way > 0) return 1;
    int k; double al, ac, agl; float sp;
    player_spot(&k, &al, &ac, &agl, &sp);
    if (k == 0) return 0;
    double half = T.L / 2;
    if (k == 1 && agl > 3) {
        double d = sqrt(al * al + ac * ac);
        return d < 5000 && agl < 450;
    }
    int on = fabs(ac) < T.W / 2 + 8 && fabs(al) < half + 40;
    if (!on) return 0;
    if (k == 1 && sp > 4) return 1;
    /* parked or slow: only the part of the runway the traffic needs (your jet waits at the near end) */
    return al > -half + 90;
}

/* something of yours right in front of a moving jet or truck */
static int player_ahead(double fa, double fc, float la, float dist, float half)
{
    int k; double al, ac, agl; float sp;
    player_spot(&k, &al, &ac, &agl, &sp);
    if (k == 0 || agl > 5) return 0;
    return ahead(fa, fc, la, al, ac, dist, half);
}

/* ---------------------------------------------------------------- setting up at a base */

static void jet_park(Jet *j, int spot)
{
    j->st = TJ_PARKED;
    j->spot = spot;
    j->al = T.sa[spot]; j->ac = SPOT_AC; j->y = 0;
    j->la = PI_F / 2;   /* nose toward the buildings */
    j->spd = 0; j->pitch = 0; j->bank = 0; j->gear = 1;
    j->nwp = j->iwp = 0; j->hold_at = -1; j->hold = 0; j->ga = 0;
}

static void add_wp(Jet *j, double al, double ac)
{
    if (j->nwp < MAX_WP) { j->wp[j->nwp][0] = (float)al; j->wp[j->nwp][1] = (float)ac; j->nwp++; }
}

static int runway_dir_now(void) { return traffic_runway_dir(&T.ap); }

/* the vehicles' loops, worked out from the base's own size */
static RPt R_PICK[10], R_BOWSER[8], R_JEEP[2], R_CARGO[10];
static int nR_PICK, nR_BOWSER, nR_JEEP, nR_CARGO;

static void veh_start(Veh *v, int kind, const RPt *r, int nr, int seg, float vmax)
{
    memset(v, 0, sizeof *v);
    v->kind = kind; v->on = 1; v->r = r; v->nr = nr; v->seg = seg % nr; v->vmax = vmax;
    int prev = (v->seg + nr - 1) % nr;
    v->al = r[prev].al; v->ac = r[prev].ac;
    v->la = atan2f(r[v->seg].ac - r[prev].ac, r[v->seg].al - r[prev].al);
}

static void people_spots(void)
{
    /* the middle of the square, then a spot just outside each building, on the side facing the middle */
    double sq[4];
    airport_base_square(&T.ap, sq);
    double c = (sq[0] + sq[1]) / 2;
    T.spot_al[0] = c + 12; T.spot_ac[0] = sq[2] + 60;
    T.nspots = 1;
    AirportBuilding b[20];
    int n = airport_buildings(&T.ap, b, 20);
    for (int i = 0; i < n && T.nspots < 8; i++) {
        int k = b[i].kind;
        if (k == BB_HQ) {
            AirportSpot d = airport_spot_hq_door(&T.ap);
            T.spot_al[T.nspots] = d.along; T.spot_ac[T.nspots] = d.across; T.nspots++;
            continue;
        }
        if (k != BB_BARRACKS && k != BB_BARRACKS_B && k != BB_MESS && k != BB_MOTOR_POOL && k != BB_STORE) continue;
        double da = T.spot_al[0] - b[i].along, dc = T.spot_ac[0] - b[i].across;
        double ha = b[i].len / 2, hc = b[i].wide / 2;
        if (fabs(da) / ha > fabs(dc) / hc) { T.spot_al[T.nspots] = b[i].along + (da > 0 ? ha + 3 : -ha - 3); T.spot_ac[T.nspots] = b[i].across; }
        else { T.spot_al[T.nspots] = b[i].along; T.spot_ac[T.nspots] = b[i].across + (dc > 0 ? hc + 3 : -hc - 3); }
        T.nspots++;
    }
}

static void setup(const Airport *ap)
{
    memset(&T, 0, sizeof T);
    T.have = 1;
    T.ap = *ap;
    T.cell = ap->cell;
    T.gen = world_gen();
    T.rnd = (unsigned)(ap->cell * 2654435761u) ^ 0x5bd1e995u;
    T.L = ap->len; T.W = ap->width; T.A = -ap->len / 2;
    T.lane = T.W / 2 + 40;
    T.lock = -1; T.tug_jet = -1;
    for (int s = 0; s < NSPOT; s++) T.sa[s] = T.A + 190 + 36 * s;
    double A = T.A, F = airport_apron_far(ap), sq[4], rd[4];
    airport_base_square(ap, sq);
    airport_base_road(ap, rd);
    double c = (rd[0] + rd[1]) / 2;
    (void)F;
    AirportSpot term = airport_spot_terminal(ap), hang = airport_spot_hangar(ap), fuel = airport_spot_fuel(ap);
    double t_front = term.across - 18, h_front = hang.across - 22;
    /* the base pickup: terminal, up the road, round the square, back down */
    nR_PICK = 0;
    #define P(R, N, A_, C_, S_) do { R[N].al = (float)(A_); R[N].ac = (float)(C_); R[N].stop = (float)(S_); N++; } while (0)
    P(R_PICK, nR_PICK, term.along, t_front, 18);
    P(R_PICK, nR_PICK, c + 3, t_front + 4, 0);
    P(R_PICK, nR_PICK, c + 3, sq[2] + 10, 0);
    P(R_PICK, nR_PICK, c + 35, sq[2] + 50, 0);
    P(R_PICK, nR_PICK, c + 35, sq[2] + 130, 0);
    P(R_PICK, nR_PICK, c - 30, sq[2] + 130, 20);
    P(R_PICK, nR_PICK, c - 30, sq[2] + 60, 0);
    P(R_PICK, nR_PICK, c - 3, sq[2] + 10, 0);
    P(R_PICK, nR_PICK, c - 3, t_front + 4, 0);
    /* the fuel bowser: from the fuel hut out behind the parked jets and back */
    nR_BOWSER = 0;
    P(R_BOWSER, nR_BOWSER, fuel.along + 25, fuel.across + 32, 25);
    P(R_BOWSER, nR_BOWSER, T.sa[0] - 30, SPOT_AC + 45, 0);
    P(R_BOWSER, nR_BOWSER, T.sa[NSPOT - 1] + 40, SPOT_AC + 45, 30);
    P(R_BOWSER, nR_BOWSER, T.sa[NSPOT - 1] + 55, SPOT_AC + 62, 0);
    P(R_BOWSER, nR_BOWSER, T.sa[0] - 40, SPOT_AC + 62, 0);
    /* the patrol jeep: along the far side of the runway and back */
    nR_JEEP = 0;
    P(R_JEEP, nR_JEEP, A - 120, -(T.W / 2 + 50), 30);
    P(R_JEEP, nR_JEEP, -A + 120, -(T.W / 2 + 50), 30);
    /* the cargo truck: motor pool down the road to the hangar and back */
    nR_CARGO = 0;
    {
        AirportBuilding b[20];
        int n = airport_buildings(ap, b, 20);
        double mp_al = c - 70, mp_ac = sq[2] + 30;
        for (int i = 0; i < n; i++) if (b[i].kind == BB_MOTOR_POOL) { mp_al = b[i].along + b[i].len / 2 + 6; mp_ac = b[i].across; }
        P(R_CARGO, nR_CARGO, mp_al, mp_ac, 40);
        P(R_CARGO, nR_CARGO, c + 3, sq[2] + 22, 0);
        P(R_CARGO, nR_CARGO, c + 3, t_front + 4, 0);
        P(R_CARGO, nR_CARGO, hang.along - 40, h_front, 0);
        P(R_CARGO, nR_CARGO, hang.along + 10, h_front, 40);
        P(R_CARGO, nR_CARGO, hang.along - 60, h_front - 4, 0);
        P(R_CARGO, nR_CARGO, c - 3, t_front + 8, 0);
        P(R_CARGO, nR_CARGO, c - 3, sq[2] + 22, 0);
    }
    #undef P
    veh_start(&T.v[0], V_PICKUP, R_PICK, nR_PICK, 2, 9);
    veh_start(&T.v[1], V_BOWSER, R_BOWSER, nR_BOWSER, 2, 6);
    veh_start(&T.v[2], V_JEEP, R_JEEP, nR_JEEP, 1, 8);
    veh_start(&T.v[3], V_CARGO, R_CARGO, nR_CARGO, 3, 7);
    /* the tug waits by the parking row until a jet wants pushing */
    memset(&T.v[4], 0, sizeof T.v[4]);
    T.v[4].kind = V_TUG; T.v[4].on = 1;
    T.v[4].al = T.sa[NSPOT - 1] + 30; T.v[4].ac = SPOT_AC + 28; T.v[4].la = PI_F;

    /* the jets: two parked, one coming in on final, one away, one parked and nearly ready to go */
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        Jet *j = &T.j[i];
        j->look.type = PLANE_A10;
        loadout_apply(&j->look, i & 1 ? LO_ROCKETS : LO_STANDARD);
        jet_park(j, i);
        j->t = 40 + 70 * i;
    }
    T.j[0].t = 25;
    T.j[2].st = TJ_AWAY; T.j[2].t = 1;      /* the first arrival */
    T.j[3].st = TJ_AWAY; T.j[3].t = 150;
    T.next_dep = 0;

    /* people: walkers in the base square, a crew chief by each parked jet, two pilots on the apron */
    people_spots();
    static const u32 SH[4] = {RGB(200, 60, 50), RGB(50, 90, 170), RGB(60, 140, 80), RGB(220, 200, 80)};
    T.np = 0;
    for (int i = 0; i < 8 && T.nspots > 1; i++) {
        Person *p = &T.p[T.np++];
        p->kind = P_BASE; p->on = 1;
        p->at = 1 + i % (T.nspots - 1);
        p->to = p->at;
        p->al = T.spot_al[p->at] + frand() * 4 - 2; p->ac = T.spot_ac[p->at] + frand() * 4 - 2;
        p->wait = 2 + frand() * 25;
        p->la = frand() * 6.28f;
        p->shirt = SH[(i + 1) & 3] == SH[3] ? SH[2] : SH[(i + 1) & 3];
        if (i % 3 == 0) p->shirt = SH[2];
    }
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        Person *p = &T.p[T.np++];
        p->kind = P_CHIEF; p->jet = i; p->on = 1;
        p->al = T.sa[T.j[i].spot] - 7; p->ac = SPOT_AC + 12;
        p->la = -PI_F / 2;
        p->shirt = SH[1];
        if (T.j[i].st != TJ_PARKED) p->on = 0;
    }
    for (int i = 0; i < 2; i++) {
        Person *p = &T.p[T.np++];
        p->kind = P_PILOT; p->on = 1;
        p->al = term.along + 30 + i * 1.2; p->ac = t_front + 2 + i * 1.4;
        p->at = 0; p->wait = 5 + i;
        p->shirt = SH[2];
    }
}

/* ---------------------------------------------------------------- the jets */

static void plan_departure(Jet *j)
{
    /* after the pushback: along the lane to the end of the runway the wind wants, then onto it */
    j->nwp = j->iwp = 0;
    double A = T.A, E = -T.A, lane = T.lane;
    if (j->dir > 0) {
        add_wp(j, j->al - 12, 78);
        add_wp(j, A + 178, lane);
        j->hold_at = j->nwp - 1;
        add_wp(j, A + 128, lane * 0.5);
        add_wp(j, A + 165, 2);
        add_wp(j, A + 205, 0);
    } else {
        add_wp(j, j->al + 12, 78);
        add_wp(j, j->al + 45, lane);
        add_wp(j, E - 125, lane);
        j->hold_at = j->nwp - 1;
        add_wp(j, E - 78, lane * 0.5);
        add_wp(j, E - 118, -2);
        add_wp(j, E - 160, 0);
    }
    j->lineup = j->hold_at + 1;
    j->st = TJ_TAXI_OUT;
}

static void plan_taxi_in(Jet *j, double ex)
{
    /* off the runway at the exit, onto the taxiway, back along it to the apron and into the spot */
    j->nwp = j->iwp = 0;
    double lane = T.lane;
    add_wp(j, ex, T.W / 2 + 14);
    add_wp(j, ex - 14, lane);
    double s = T.sa[j->spot];
    if (ex - 14 > s + 45) add_wp(j, s + 45, lane);
    add_wp(j, s + 7, 100);
    add_wp(j, s, SPOT_AC - 6);
    add_wp(j, s, SPOT_AC);
    j->hold_at = -1;
    j->st = TJ_TAXI_IN;
}

int traffic_exits(float len, float *out, int max)
{
    float A = -len / 2, E = len / 2;
    float ex[5] = {A + 150, A + 0.29f * len, A + 0.5f * len, A + 0.71f * len, E - 100};
    int n = 0;
    for (int i = 0; i < 5 && n < max; i++) out[n++] = ex[i];
    return n;
}

static void start_pushback(Jet *j)
{
    j->dir = runway_dir_now();
    j->st = TJ_PUSH;
    j->spd = 0;
    T.lock = (int)(j - T.j);
    T.tug_jet = T.lock;
}

static void start_final(Jet *j)
{
    j->dir = runway_dir_now();
    j->st = TJ_FINAL;
    j->d = FINAL_D;
    j->spd = APP_V + 12;
    j->gear = 1;
    j->ga = 0;
    j->la = j->dir > 0 ? 0 : PI_F;
    T.lock = (int)(j - T.j);
}

static double touchdown_al(int dir) { return dir > 0 ? T.A + 400 : -T.A - 400; }

static void go_away(Jet *j)
{
    j->st = TJ_AWAY;
    j->t = 70 + frand() * 120;
    if (T.lock == (int)(j - T.j)) T.lock = -1;
}

/* steer along the waypoints on the ground; 1 when the last one is reached */
static int follow(Jet *j, float dt, float vmax)
{
    if (j->iwp >= j->nwp) return 1;
    float ta = j->wp[j->iwp][0], tc = j->wp[j->iwp][1];
    double da = ta - j->al, dc = tc - j->ac, d = sqrt(da * da + dc * dc);
    int last = j->iwp == j->nwp - 1;
    if (d < (last ? 1.0 : 7.0)) { j->iwp++; return j->iwp >= j->nwp; }
    float want = atan2f((float)dc, (float)da);
    float err = wrapf(want - j->la);
    float rate = fmaxf(j->spd / TURN_R, 0.4f);   /* slow: tighter turns */
    float step = rate * dt;
    j->la = wrapf(j->la + (fabsf(err) < step ? err : (err > 0 ? step : -step)));
    /* slow for the turns, and to stop at the end */
    float v = vmax * fmaxf(0.25f, cosf(fminf(fabsf(err), 1.5f)));
    if (last) v = fminf(v, (float)d * 0.4f + 0.6f);
    if (j->hold_at >= 0 && j->iwp == j->hold_at && !j->hold) v = fminf(v, (float)d * 0.35f + 0.5f);
    float acc = v > j->spd ? 1.0f : 2.5f;
    j->spd += fmaxf(-acc * dt, fminf(acc * dt, v - j->spd));
    j->al += cosf(j->la) * j->spd * dt;
    j->ac += sinf(j->la) * j->spd * dt;
    return 0;
}

static void jet_update(Jet *j, float dt)
{
    int me = (int)(j - T.j);
    switch (j->st) {
    case TJ_AWAY:
        j->t -= dt;
        break;
    case TJ_PARKED:
        j->t -= dt;
        j->gear = 1;
        break;
    case TJ_PUSH: {
        /* the tug pushes it back, turning, until it points along the runway */
        float target = j->dir > 0 ? PI_F : 0;
        float err = wrapf(target - j->la);
        if (fabsf(err) < 0.01f) {
            j->la = target; j->spd = 0;
            T.tug_jet = -1;
            plan_departure(j);
            break;
        }
        j->spd = -PUSH_V;
        float step = PUSH_V / PUSH_R * dt;
        j->la = wrapf(j->la + (err > 0 ? fminf(step, err) : fmaxf(-step, err)));
        j->al += cosf(j->la) * j->spd * dt;
        j->ac += sinf(j->la) * j->spd * dt;
        break;
    }
    case TJ_TAXI_OUT:
    case TJ_TAXI_IN:
    case TJ_HOLD: {
        if (j->st == TJ_HOLD) {
            j->spd = 0;
            if (!runway_blocked()) { j->hold = 1; j->st = TJ_TAXI_OUT; }
            break;
        }
        /* at the hold line: wait while the runway is yours */
        if (j->st == TJ_TAXI_OUT && j->hold_at >= 0 && j->iwp == j->hold_at && !j->hold) {
            double da = j->wp[j->iwp][0] - j->al, dc = j->wp[j->iwp][1] - j->ac;
            if (da * da + dc * dc < 8.5 * 8.5) {   /* before follow() moves on at 7 m */
                if (runway_blocked()) { j->st = TJ_HOLD; j->spd = 0; break; }
                j->hold = 1;
            }
        }
        float vmax = TAXI_V;
        if (player_ahead(j->al, j->ac, j->la, 45, 15)) vmax = 0;
        if (j->st == TJ_TAXI_OUT && j->iwp >= j->lineup) vmax = 6;
        if (follow(j, dt, vmax)) {
            if (j->st == TJ_TAXI_OUT) { j->st = TJ_ROLL; j->spd = fmaxf(j->spd, 2); }
            else {
                jet_park(j, j->spot);
                j->t = 90 + frand() * 150;
                if (T.lock == me) T.lock = -1;
            }
        }
        break;
    }
    case TJ_ROLL: {
        /* down the middle of the runway at full power */
        float target = j->dir > 0 ? 0 : PI_F;
        float back = (float)(-j->ac * 0.02);   /* drift back to the middle */
        if (j->dir < 0) back = -back;
        float want = target + fmaxf(-0.1f, fminf(0.1f, back));
        j->la = wrapf(j->la + fmaxf(-0.3f * dt, fminf(0.3f * dt, wrapf(want - j->la))));
        if (player_ahead(j->al, j->ac, j->la, 300, 20) && j->spd < 30) j->spd = fmaxf(0, j->spd - 4 * dt);
        else j->spd += 2.6f * dt;
        j->al += cosf(j->la) * j->spd * dt;
        j->ac += sinf(j->la) * j->spd * dt;
        if (j->spd > ROT_V - 10) j->pitch = fminf(0.12f, j->pitch + 0.08f * dt);
        if (j->spd >= ROT_V) {
            j->st = TJ_CLIMB; j->turned = 0; j->ga = 0;
            if (T.lock == me) T.lock = -1;
        }
        break;
    }
    case TJ_CLIMB: {
        j->pitch += (0.15f - j->pitch) * fminf(1, dt);
        float vs = j->spd * 0.10f;
        j->y += vs * dt;
        if (j->y > 12) j->gear = fmaxf(0, j->gear - dt / 6);
        j->spd = fminf(115, j->spd + 1.4f * dt);
        /* past the end of the runway: a gentle turn away */
        double past = j->dir > 0 ? j->al + T.A : -T.A - j->al;
        float bank_want = 0;
        if (past > 2200 && j->turned < 0.7f) bank_want = 0.45f;
        j->bank += (bank_want - j->bank) * fminf(1, dt * 1.2f);
        float rate = 9.81f * tanf(j->bank) / fmaxf(j->spd, 30);
        j->la = wrapf(j->la + rate * dt * (float)j->dir);
        j->turned += rate * dt;
        j->al += cosf(j->la) * cosf(j->pitch) * j->spd * dt;
        j->ac += sinf(j->la) * cosf(j->pitch) * j->spd * dt;
        if (sqrt(j->al * j->al + j->ac * j->ac) > GONE_R) go_away(j);
        break;
    }
    case TJ_FINAL: {
        /* down the glide slope: 3 degrees to the touchdown point */
        j->spd += (APP_V - j->spd) * fminf(1, dt * 0.15f);
        j->d -= j->spd * dt;
        double td = touchdown_al(j->dir);
        j->al = td - j->dir * (double)j->d;
        j->ac = 0;
        j->y = fmax(0.0, j->d * GLIDE);
        j->pitch = 0.07f;
        j->bank = 0;
        j->la = j->dir > 0 ? 0 : PI_F;
        if (j->d < 2600 && j->d > 300 && runway_blocked() && T.give_way <= 0) {
            /* you're on the runway: go around */
            j->st = TJ_CLIMB; j->ga = 1; j->turned = 0;
            if (T.lock == me) T.lock = -1;
        } else if (j->d < 2600 && j->d > 300 && T.give_way > 0) {
            j->st = TJ_CLIMB; j->ga = 1; j->turned = 0;
            if (T.lock == me) T.lock = -1;
        }
        if (j->d <= 0) { j->st = TJ_ROLLOUT; j->y = 0; }
        break;
    }
    case TJ_ROLLOUT: {
        /* slow down, then turn off at the first exit it can take at taxi speed */
        j->pitch = fmaxf(0, j->pitch - 0.1f * dt);
        float dec = player_ahead(j->al, j->ac, j->la, 250, 20) ? 4.5f : 2.3f;
        j->spd = fmaxf(12, j->spd - dec * dt);
        j->al += cosf(j->la) * j->spd * dt;
        if (j->spd <= 12.5f) {
            float ex[6];
            int n = traffic_exits((float)T.L, ex, 6);
            for (int k = 0; k < n; k++) {
                double ahead_m = (ex[k] - j->al) * j->dir;
                if (ahead_m > 25 && ahead_m < 45) { plan_taxi_in(j, ex[k]); break; }
            }
        }
        break;
    }
    }
}

/* draw a jet: its world place and the look for the model */
static void jet_xform(const Jet *j, Xform *xf)
{
    double x, z;
    to_world(j->al, j->ac, &x, &z);
    double gh = PLANES[PLANE_A10].gear_h;
    double y;
    if (j->y > 0.01) {
        y = T.ap.elev + gh + j->y;
        double g = world_height(x, z);
        if (y < g + 30 && j->y > 60) y = g + 30;
    } else y = scene_ground(x, z) + gh;
    xf->x = x; xf->y = y; xf->z = z;
    rot_from_hpb(xf->rot, world_hdg(j->la), j->pitch, j->bank * (float)(j->st == TJ_CLIMB ? j->dir : 1));
}

/* ---------------------------------------------------------------- trucks */

static int jet_moving_ahead(double al, double ac, float la, float dist, float half)
{
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        const Jet *j = &T.j[i];
        if (j->st == TJ_AWAY || j->st == TJ_CLIMB || j->st == TJ_FINAL) continue;
        if (j->st == TJ_PARKED) { if (ahead(al, ac, la, j->al, j->ac, 14, 9)) return 1; continue; }
        if (ahead(al, ac, la, j->al, j->ac, dist, half)) return 1;
    }
    return 0;
}

static void veh_update(Veh *v, float dt)
{
    if (!v->on) return;
    if (v->kind == V_TUG) {
        /* the tug: hooked to the nose while it pushes, else back to its corner */
        if (T.tug_jet >= 0) {
            const Jet *j = &T.j[T.tug_jet];
            double na = j->al + cosf(j->la) * 10.5, nc = j->ac + sinf(j->la) * 10.5;
            if (j->st == TJ_PUSH && j->spd < 0) { v->al = na; v->ac = nc; v->la = wrapf(j->la + PI_F); v->spd = PUSH_V; return; }
            /* drive to the jet's nose first */
            double da = na - v->al, dc = nc - v->ac, d = sqrt(da * da + dc * dc);
            if (d > 1) {
                v->la = atan2f((float)dc, (float)da);
                float s = fminf(5.0f, (float)d) * dt;
                v->al += cosf(v->la) * s; v->ac += sinf(v->la) * s;
            }
            v->spd = 4;
            return;
        }
        double ha = T.sa[NSPOT - 1] + 30, hc = SPOT_AC + 28;
        double da = ha - v->al, dc = hc - v->ac, d = sqrt(da * da + dc * dc);
        if (d > 1) {
            v->la = atan2f((float)dc, (float)da);
            float s = fminf(4.0f, (float)d) * dt;
            v->al += cosf(v->la) * s; v->ac += sinf(v->la) * s;
            v->spd = 4;
        } else v->spd = 0;
        return;
    }
    if (v->wait > 0) { v->wait -= dt; v->spd = 0; return; }
    const RPt *p = &v->r[v->seg];
    double da = p->al - v->al, dc = p->ac - v->ac, d = sqrt(da * da + dc * dc);
    if (d < 2.5) {
        if (p->stop > 0) v->wait = p->stop * (0.6f + frand() * 0.8f);
        v->seg = (v->seg + 1) % v->nr;
        return;
    }
    float want = atan2f((float)dc, (float)da);
    float err = wrapf(want - v->la);
    float rate = fmaxf(v->spd, 1.5f) / 6.0f * dt;
    v->la = wrapf(v->la + (fabsf(err) < rate ? err : err > 0 ? rate : -rate));
    v->steer = fmaxf(-0.5f, fminf(0.5f, err));
    float vmax = v->vmax * fmaxf(0.3f, cosf(fminf(fabsf(err), 1.4f)));
    if (p->stop > 0) vmax = fminf(vmax, (float)d * 0.5f + 1);
    if (player_ahead(v->al, v->ac, v->la, 16, 4) || jet_moving_ahead(v->al, v->ac, v->la, 40, 14)) vmax = 0;
    float acc = vmax > v->spd ? 1.8f : 4.0f;
    v->spd += fmaxf(-acc * dt, fminf(acc * dt, vmax - v->spd));
    v->al += cosf(v->la) * v->spd * dt;
    v->ac += sinf(v->la) * v->spd * dt;
}

/* ---------------------------------------------------------------- people */

static int walk_to(Person *p, double al, double ac, float dt)
{
    double da = al - p->al, dc = ac - p->ac, d = sqrt(da * da + dc * dc);
    if (d < 0.4) { p->walk = 0; return 1; }
    float s = fminf(1.35f * dt, (float)d);
    p->la = atan2f((float)dc, (float)da);
    p->al += da / d * s; p->ac += dc / d * s;
    p->walk += s * 3.2f;
    return 0;
}

static void person_update(Person *p, float dt)
{
    if (p->kind == P_BASE) {
        if (p->wait > 0) {
            p->wait -= dt;
            if (p->wait <= 0) {
                /* off to another building, by way of the middle of the square */
                int to = 1 + (int)(frand() * (T.nspots - 1));
                if (to >= T.nspots) to = T.nspots - 1;
                if (to == p->at) to = p->at == 1 ? 2 : 1;
                if (to >= T.nspots) to = 0;
                p->to = to;
                p->via_hub = 1;
                p->on = 1;
            }
            return;
        }
        int tgt = p->via_hub ? 0 : p->to;
        double ta = T.spot_al[tgt] + (tgt == 0 ? ((p - T.p) % 3 - 1) * 2.0 : 0);
        double tc = T.spot_ac[tgt] + (tgt == 0 ? ((p - T.p) % 2) * 2.0 : 0);
        if (walk_to(p, ta, tc, dt)) {
            if (p->via_hub) { p->via_hub = 0; return; }
            p->at = p->to;
            /* most go inside for a while; some stand and talk at the door */
            if (frand() < 0.6f) { p->on = 0; p->wait = 15 + frand() * 45; }
            else p->wait = 6 + frand() * 20;
        }
        return;
    }
    if (p->kind == P_PILOT) {
        /* two pilots walking between the terminal and the hangar */
        AirportSpot term = airport_spot_terminal(&T.ap), hang = airport_spot_hangar(&T.ap);
        if (p->wait > 0) { p->wait -= dt; p->walk = 0; return; }
        int i = (int)(p - T.p) & 1;
        double ta = p->at ? hang.along - 15 + i * 1.2 : term.along + 30 + i * 1.2;
        double tc = p->at ? hang.across - 24 + i * 1.4 : term.across - 16 + i * 1.4;
        if (walk_to(p, ta, tc, dt)) { p->at = !p->at; p->wait = 20 + frand() * 20; }
        return;
    }
    /* the crew chief of jet p->jet */
    const Jet *j = &T.j[p->jet];
    AirportSpot term = airport_spot_terminal(&T.ap);
    double door_a = term.along + 40, door_c = term.across - 16;
    double s = T.sa[j->spot];
    int home = j->st == TJ_PARKED || j->st == TJ_PUSH;
    int coming = j->st == TJ_TAXI_IN && j->iwp >= 1;
    if (home || coming) {
        p->on = 1;
        double ta = home ? s - 7 : s + 2, tc = home ? SPOT_AC + 12 : SPOT_AC + 16;
        if (j->st == TJ_PUSH) { ta = s - 14; tc = SPOT_AC + 2; }
        if (walk_to(p, ta, tc, dt)) {
            /* face the jet (or the one coming in, marshalling it) */
            p->la = atan2f((float)(j->ac - p->ac), (float)(j->al - p->al));
        }
        return;
    }
    if (!p->on) { p->al = door_a; p->ac = door_c; return; }
    if (walk_to(p, door_a, door_c, dt)) p->on = 0;
}

/* ---------------------------------------------------------------- the public part */

int traffic_runway_dir(const Airport *ap)
{
    float wx, wz;
    env_wind(&G.env, ap->x, ap->z, 10, 10, &wx, &wz);
    return sinf(ap->hdg) * wx + cosf(ap->hdg) * wz > 0 ? -1 : 1;
}

void traffic_reset(void)
{
    memset(&T, 0, sizeof T);
    T.lock = -1; T.tug_jet = -1;
}

/* the main base near you (within about 15 km) */
static int find_base(Airport *out)
{
    double x = G.ac.x, z = G.ac.z;
    if (G.mode == M_WALK) { x = G.walk_x; z = G.walk_z; }
    else if (G.mode == M_DRIVE) { x = G.car_x; z = G.car_z; }
    Airport ap;
    if (!airport_nearest(x, z, 1, &ap) || !airport_has_base(&ap)) return 0;
    if (world_dist(x, z, ap.x, ap.z) > 15000) return 0;
    *out = ap;
    return 1;
}

int traffic_base(Airport *out)
{
    if (!T.have) return 0;
    if (out) *out = T.ap;
    return 1;
}

static void step(float dt)
{
    T.run_t += dt;
    if (T.give_way > 0) T.give_way = fmaxf(0, T.give_way - dt);
    for (int i = 0; i < TRAFFIC_JETS; i++) jet_update(&T.j[i], dt);
    /* start the next movement: a pushback or an arrival, taking turns, one at a time */
    if (T.lock < 0 && !runway_blocked()) {
        int dep = -1, arr = -1;
        for (int i = 0; i < TRAFFIC_JETS; i++) {
            const Jet *j = &T.j[i];
            if (j->st == TJ_PARKED && j->t <= 0 && (dep < 0 || j->t < T.j[dep].t)) dep = i;
            if (j->st == TJ_AWAY && j->t <= 0 && (arr < 0 || j->t < T.j[arr].t)) arr = i;
        }
        if (dep >= 0 && (arr < 0 || T.next_dep)) { start_pushback(&T.j[dep]); T.next_dep = 0; }
        else if (arr >= 0) { start_final(&T.j[arr]); T.next_dep = 1; }
    }
    for (int i = 0; i < NVEH; i++) veh_update(&T.v[i], dt);
    for (int i = 0; i < T.np; i++) person_update(&T.p[i], dt);
}

void traffic_update(float dt)
{
    if (!G.set.traffic || G.mode == M_TITLE) { if (T.have) traffic_reset(); return; }
    T.look_t -= dt;
    if (T.look_t <= 0 || !T.have) {
        T.look_t = 1.0f;
        Airport ap;
        if (!find_base(&ap)) { if (T.have) traffic_reset(); return; }
        if (!T.have || ap.cell != T.cell || world_gen() != T.gen) setup(&ap);
    }
    if (!T.have) return;
    float t = dt * game_tc();
    /* big time steps (time compression) in smaller pieces */
    int n = (int)ceilf(t / 0.1f);
    if (n < 1) n = 1;
    if (n > 40) { n = 40; t = 4.0f; }
    for (int i = 0; i < n; i++) step(t / n);
}

void traffic_skip(float secs)
{
    if (!T.have) { Airport ap; if (find_base(&ap)) setup(&ap); else return; }
    for (float s = 0; s < secs; s += 0.05f) step(0.05f);
}

void traffic_force(int i, int state)
{
    if (!T.have || i < 0 || i >= TRAFFIC_JETS) return;
    Jet *j = &T.j[i];
    if (T.lock >= 0 && T.lock != i) {
        /* whoever had the runway is put away */
        Jet *o = &T.j[T.lock];
        if (o->st != TJ_PARKED && o->st != TJ_AWAY) { jet_park(o, o->spot); o->t = 200; }
        T.lock = -1;
    }
    if (T.tug_jet >= 0 && T.tug_jet != i) T.tug_jet = -1;
    jet_park(j, j->spot);
    j->t = 0;
    switch (state) {
    case TJ_PUSH: start_pushback(j); break;
    case TJ_FINAL: start_final(j); break;
    case TJ_AWAY: go_away(j); break;
    case TJ_PARKED: j->t = 300; if (T.lock == i) T.lock = -1; break;
    default: break;
    }
}

void traffic_give_way(float secs) { T.give_way = fmaxf(T.give_way, secs); }
float traffic_giving_way(void) { return T.give_way; }

int traffic_runway_user(void)
{
    if (!T.have) return -1;
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        int s = T.j[i].st;
        if (s == TJ_ROLL || s == TJ_FINAL || s == TJ_ROLLOUT) return i;
        if (s == TJ_TAXI_OUT && T.j[i].iwp >= T.j[i].lineup) return i;
    }
    return -1;
}

int traffic_jet(int i, TrafficJet *out)
{
    if (!T.have || i < 0 || i >= TRAFFIC_JETS) return 0;
    const Jet *j = &T.j[i];
    if (j->st == TJ_AWAY) return 0;
    memset(out, 0, sizeof *out);
    out->state = j->st;
    snprintf(out->call, sizeof out->call, "%s", CALLS[i]);
    Xform xf;
    jet_xform(j, &xf);
    out->x = xf.x; out->y = xf.y; out->z = xf.z;
    out->hdg = world_hdg(j->la);
    out->speed = fabsf(j->spd);
    out->dist_td = j->st == TJ_FINAL ? j->d : 0;
    out->go_around = j->ga;
    return 1;
}

int traffic_count_jets(int state)
{
    if (!T.have) return 0;
    int n = 0;
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        if (T.j[i].st == TJ_AWAY) continue;
        if (state < 0 || T.j[i].st == state) n++;
    }
    return n;
}

int traffic_count_trucks(void)
{
    int n = 0;
    if (T.have) for (int i = 0; i < NVEH; i++) n += T.v[i].on;
    return n;
}

int traffic_count_people(void)
{
    int n = 0;
    if (T.have) for (int i = 0; i < T.np; i++) n += T.p[i].on;
    return n;
}

int traffic_truck(int i, double *x, double *z, float *speed)
{
    if (!T.have || i < 0 || i >= NVEH || !T.v[i].on) return 0;
    to_world(T.v[i].al, T.v[i].ac, x, z);
    *speed = T.v[i].spd;
    return 1;
}

/* ---------------------------------------------------------------- drawing */

static Mesh g_bowser, g_jeep, g_cargo, g_tug;
static int g_built;

static void build(void)
{
    const u32 olive = RGB(98, 106, 74), dark = RGB(40, 42, 38), glass = RGB(60, 80, 96), steel = RGB(150, 152, 150);
    const u32 tyre = RGB(20, 20, 20), canvas = RGB(120, 118, 90), yel = RGB(206, 172, 52);
    /* the fuel bowser, like the ground crew's, 8 m long, front along +z */
    mesh_init(&g_bowser, NULL, 0);
    mesh_box(&g_bowser, 0, 0.75f, 0, 1.15f, 0.2f, 4.0f, dark);
    mesh_box(&g_bowser, 0, 1.65f, 3.1f, 1.2f, 0.85f, 0.9f, olive);
    mesh_box(&g_bowser, 0, 2.05f, 3.95f, 1.0f, 0.38f, 0.06f, glass);
    mesh_box(&g_bowser, 0, 1.95f, -0.9f, 1.2f, 1.0f, 2.9f, olive);
    for (int i = 0; i < 3; i++) {
        float z = i == 0 ? 3.0f : (i == 1 ? -1.6f : -3.0f);
        mesh_box(&g_bowser, -1.15f, 0.5f, z, 0.18f, 0.5f, 0.5f, tyre);
        mesh_box(&g_bowser, 1.15f, 0.5f, z, 0.18f, 0.5f, 0.5f, tyre);
    }
    /* the patrol jeep: small and open, with a light bar */
    mesh_init(&g_jeep, NULL, 0);
    mesh_box(&g_jeep, 0, 0.7f, 0, 0.85f, 0.3f, 1.9f, RGB(86, 96, 62));
    mesh_box(&g_jeep, 0, 1.2f, 0.75f, 0.8f, 0.2f, 0.06f, glass);
    mesh_box(&g_jeep, 0, 1.6f, -0.2f, 0.7f, 0.05f, 0.08f, RGB(200, 140, 40));
    mesh_box(&g_jeep, -0.3f, 1.25f, -0.3f, 0.18f, 0.28f, 0.15f, RGB(80, 90, 70));    /* the driver */
    mesh_box(&g_jeep, -0.3f, 1.65f, -0.3f, 0.12f, 0.13f, 0.12f, RGB(200, 160, 130));
    for (int i = 0; i < 4; i++)
        mesh_box(&g_jeep, i & 1 ? 0.85f : -0.85f, 0.38f, i < 2 ? 1.25f : -1.25f, 0.14f, 0.38f, 0.38f, tyre);
    /* the cargo truck: a cab and a canvas-covered bed */
    mesh_init(&g_cargo, NULL, 0);
    mesh_box(&g_cargo, 0, 0.8f, 0, 1.2f, 0.2f, 3.8f, dark);
    mesh_box(&g_cargo, 0, 1.75f, 2.8f, 1.2f, 0.9f, 1.0f, olive);
    mesh_box(&g_cargo, 0, 2.15f, 3.82f, 1.0f, 0.38f, 0.06f, glass);
    mesh_box(&g_cargo, 0, 2.2f, -1.1f, 1.25f, 1.2f, 2.7f, canvas);
    for (int i = 0; i < 3; i++) {
        float z = i == 0 ? 2.7f : (i == 1 ? -1.4f : -2.9f);
        mesh_box(&g_cargo, -1.2f, 0.55f, z, 0.2f, 0.55f, 0.55f, tyre);
        mesh_box(&g_cargo, 1.2f, 0.55f, z, 0.2f, 0.55f, 0.55f, tyre);
    }
    /* the tug: low, yellow, with a tow bar out the front */
    mesh_init(&g_tug, NULL, 0);
    mesh_box(&g_tug, 0, 0.55f, 0, 1.1f, 0.4f, 1.8f, yel);
    mesh_box(&g_tug, -0.4f, 1.25f, -0.9f, 0.5f, 0.3f, 0.5f, dark);
    mesh_box(&g_tug, -0.4f, 1.6f, -0.9f, 0.18f, 0.28f, 0.15f, RGB(200, 60, 50));   /* the driver */
    mesh_box(&g_tug, -0.4f, 2.0f, -0.9f, 0.12f, 0.13f, 0.12f, RGB(200, 160, 130));
    mesh_box(&g_tug, 0, 0.45f, 2.6f, 0.08f, 0.08f, 0.9f, steel);
    for (int i = 0; i < 4; i++)
        mesh_box(&g_tug, i & 1 ? 1.1f : -1.1f, 0.4f, i < 2 ? 1.1f : -1.1f, 0.18f, 0.4f, 0.4f, tyre);
    g_built = 1;
}

static void draw_mesh(const Mesh *m, double al, double ac, float la)
{
    double x, z;
    to_world(al, ac, &x, &z);
    Xform xf;
    xf_identity(&xf);
    xf.x = x; xf.y = scene_ground(x, z); xf.z = z;
    rot_from_hpb(xf.rot, world_hdg(la), 0, 0);
    mesh_draw(m, &xf);
}

void traffic_draw(void)
{
    if (!T.have || !G.set.traffic) return;
    const R3DCam *cam = r3d_camera();
    double cal, cac;
    airport_local(&T.ap, cam->x, cam->z, &cal, &cac);
    double cd = sqrt(cal * cal + cac * cac);
    if (!g_built) build();
    int night = SL.night > 0.3f;
    /* only the nearest one gets the full model, and only close up: keeps 60 fps on the Vita */
    int nearest = -1;
    double nd = 70.0 * 70.0;
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        if (T.j[i].st == TJ_AWAY) continue;
        Xform xf;
        jet_xform(&T.j[i], &xf);
        double dx = xf.x - cam->x, dy = xf.y - cam->y, dz = xf.z - cam->z, d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < nd) { nd = d2; nearest = i; }
    }
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        Jet *j = &T.j[i];
        if (j->st == TJ_AWAY) continue;
        Xform xf;
        jet_xform(j, &xf);
        double dx = xf.x - cam->x, dz = xf.z - cam->z;
        if (dx * dx + dz * dz > 14000.0 * 14000.0) continue;
        /* wholly outside the view: no need to draw it (behind you, or off to the side) */
        if (scene_hidden_box(xf.x - 12, xf.y - 5, xf.z - 12, xf.x + 12, xf.y + 6, xf.z + 12)) continue;
        model_set_far_dist(i == nearest ? 70.0f : 0.01f);
        Aircraft *a = &j->look;
        a->gear = j->gear;
        a->gear_down = j->gear > 0.5f;
        a->canopy = j->st == TJ_PARKED ? 1.0f : 0.0f;
        a->canopy_open = j->st == TJ_PARKED;
        int moving = j->st != TJ_PARKED;
        a->lights = moving ? LT_NAV | LT_BEACON | LT_STROBE : 0;
        if (j->st == TJ_FINAL || j->st == TJ_ROLL || j->st == TJ_ROLLOUT) a->lights |= LT_LANDING;
        if (j->st == TJ_TAXI_OUT || j->st == TJ_TAXI_IN || j->st == TJ_HOLD) a->lights |= LT_TAXI;
        a->x = xf.x; a->y = xf.y; a->z = xf.z;
        memcpy(a->rot, xf.rot, sizeof a->rot);
        model_draw_plane(a, &xf, 0, G.time_real);
        if (night || moving) model_draw_lights(a, &xf, G.time_real);
    }
    model_set_far_dist(0);
    if (cd > 3500) return;
    for (int i = 0; i < NVEH; i++) {
        const Veh *v = &T.v[i];
        if (!v->on) continue;
        double da = v->al - cal, dc = v->ac - cac;
        if (da * da + dc * dc > 2500.0 * 2500.0) continue;
        {
            double vx, vz;
            to_world(v->al, v->ac, &vx, &vz);
            double vy = scene_ground(vx, vz);
            if (scene_hidden_box(vx - 5, vy - 1, vz - 5, vx + 5, vy + 5, vz + 5)) continue;
        }
        switch (v->kind) {
        case V_PICKUP: {
            double x, z;
            to_world(v->al, v->ac, &x, &z);
            CarPose cp = {x, scene_ground(x, z), z, world_hdg(v->la), 0, 0, v->steer, 1, night};
            scene_draw_car(&cp);
            break;
        }
        case V_BOWSER: draw_mesh(&g_bowser, v->al, v->ac, v->la); break;
        case V_JEEP: draw_mesh(&g_jeep, v->al, v->ac, v->la); break;
        case V_CARGO: draw_mesh(&g_cargo, v->al, v->ac, v->la); break;
        case V_TUG: draw_mesh(&g_tug, v->al, v->ac, v->la); break;
        }
        if (night && v->spd > 0.5f) {
            /* headlights */
            double x, z;
            to_world(v->al + cosf(v->la) * 2.3, v->ac + sinf(v->la) * 2.3, &x, &z);
            model_glow(x, scene_ground(x, z) + 1.0, z, 0.35f, 255, 240, 200);
        }
    }
    for (int i = 0; i < T.np; i++) {
        const Person *p = &T.p[i];
        if (!p->on) continue;
        double da = p->al - cal, dc = p->ac - cac;
        if (da * da + dc * dc > 900.0 * 900.0) continue;
        double x, z;
        to_world(p->al, p->ac, &x, &z);
        double py = scene_ground(x, z);
        if (scene_hidden_box(x - 1.5, py - 0.5, z - 1.5, x + 1.5, py + 2.3, z + 1.5)) continue;
        model_draw_person(x, py, z, world_hdg(p->la), p->walk, p->shirt);
    }
}

void traffic_sounds(float *want, float *pitch)
{
    if (!T.have || !G.set.traffic || G.mode == M_PAUSE) return;
    const R3DCam *cam = r3d_camera();
    float inside = G.mode == M_FLY && G.cam_shown == CAM_COCKPIT ? 0.6f : 1.0f;
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        const Jet *j = &T.j[i];
        if (j->st == TJ_AWAY || j->st == TJ_PARKED) continue;
        Xform xf;
        jet_xform(j, &xf);
        double dx = xf.x - cam->x, dy = xf.y - cam->y, dz = xf.z - cam->z;
        float d = (float)sqrt(dx * dx + dy * dy + dz * dz);
        int loud = j->st == TJ_ROLL || j->st == TJ_CLIMB;
        float range = loud ? 2600 : 1200;
        if (d > range) continue;
        float base = loud ? 0.55f : j->st == TJ_FINAL || j->st == TJ_ROLLOUT ? 0.35f : 0.22f;
        float v = base * (1 - d / range) * (1 - d / range) * inside;
        /* coming toward you: a little higher */
        float vx = cosf(world_hdg(j->la)), vz = sinf(world_hdg(j->la));
        float sx = sinf(world_hdg(j->la)), sz = vx;
        (void)vz;
        float toward = d > 1 ? -(float)((dx * sx + dz * sz) / d) * j->spd : 0;
        if (v > want[SND_MIG]) {
            want[SND_MIG] = v;
            pitch[SND_MIG] = (loud ? 0.95f : 0.72f) * sound_doppler(toward);
        }
    }
    if (G.mode != M_DRIVE) {
        float best = 0, bp = 1;
        for (int i = 0; i < NVEH; i++) {
            const Veh *v = &T.v[i];
            if (!v->on || v->spd < 0.3f) continue;
            double x, z;
            to_world(v->al, v->ac, &x, &z);
            float d = (float)world_dist(x, z, cam->x, cam->z);
            if (d > 70) continue;
            float lv = 0.22f * (1 - d / 70) * inside;
            if (lv > best) { best = lv; bp = 0.75f + v->spd / 25; }
        }
        if (best > want[SND_CAR]) { want[SND_CAR] = best; pitch[SND_CAR] = bp; }
    }
}
