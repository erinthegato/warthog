/* view.c - the 3D cameras (cockpit, chase, wing, tower, fly-by, orbit, cinematic, walking, cabin)
 * and drawing the 3D picture for each frame */
#include <math.h>
#include <string.h>
#include "b1b.h"
#include "game.h"
#include "weapons.h"
#include "eject.h"
#include "crew.h"
#include "rooms.h"
#include "tanker.h"
#include "replay.h"
#include "fob.h"
#include "carrier.h"
#include "rain.h"
#include "damage.h"
#include "scene.h"
#include "model.h"
#include "cockpit.h"
#include "tgp.h"
#include "tex.h"
#include "noise.h"
#include "backswipe.h"
#include "traffic.h"
#include "flyers.h"
#include <stdio.h>

#define PI_V 3.14159265f
#define SETTLE_LEN 0.8f
#define BOARD_PIT_FROM 0.55f   /* seconds into stepping in when you are over the cockpit */   /* SETTLE_TIME in game.c */

static float smoothf(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }

static float g_dt = 1.0f / 30.0f;
static int g_view_mode = M_FLY;   /* which kind of picture: M_FLY, M_WALK, M_CABIN, M_TITLE, M_CRASH */
static float g_fov = 1.05f;

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float deadz(float v, float d) { return fabsf(v) < d ? 0 : (v - (v > 0 ? d : -d)) / (1 - d); }

/* a finger that lands on nothing in particular drags the view around */

static float wrap(float a)
{
    while (a > PI_V) a -= 2 * PI_V;
    while (a < -PI_V) a += 2 * PI_V;
    return a;
}

static void plane_xf(const Aircraft *a, Xform *xf)
{
    xf->x = a->x; xf->y = a->y; xf->z = a->z;
    memcpy(xf->rot, a->rot, sizeof xf->rot);
}

/* the camera from a placement (right, up, forward) */
static void cam_from_xf(const Xform *xf, double x, double y, double z, float fov, float znear)
{
    R3DCam *c = &G.view;
    c->x = x; c->y = y; c->z = z;
    memcpy(c->right, xf->rot, 12);
    memcpy(c->up, xf->rot + 3, 12);
    memcpy(c->fwd, xf->rot + 6, 12);
    c->fov_y = fov;
    c->znear = znear;
}

/* the camera at eye, looking at a target, with "up" roughly upv */
static void cam_look_at(double ex, double ey, double ez, double tx, double ty, double tz, const float *upv, float fov)
{
    R3DCam *c = &G.view;
    float f[3] = {(float)(tx - ex), (float)(ty - ey), (float)(tz - ez)};
    if (v3_dot(f, f) < 1e-6f) f[2] = 1;
    v3_norm(f);
    float r[3];
    v3_cross(r, upv, f);
    if (v3_dot(r, r) < 1e-6f) v3_set(r, 1, 0, 0);
    v3_norm(r);
    float u[3];
    v3_cross(u, f, r);
    c->x = ex; c->y = ey; c->z = ez;
    memcpy(c->right, r, 12);
    memcpy(c->up, u, 12);
    memcpy(c->fwd, f, 12);
    c->fov_y = fov;
    c->znear = 0.3f;
}

static void cam_yaw_pitch(double x, double y, double z, float yaw, float pitch, float fov, float znear)
{
    Xform xf;
    xf.x = x; xf.y = y; xf.z = z;
    rot_from_hpb(xf.rot, yaw, pitch, 0);
    cam_from_xf(&xf, x, y, z, fov, znear);
}

/* keep outside cameras above the ground and the sea */
static void keep_above_ground(double *x, double *y, double *z)
{
    double g = scene_ground(*x, *z);
    if (*y < g + 1.5) *y = g + 1.5;
}

static float plane_size(const Aircraft *a)
{
    const PlaneSpec *s = &PLANES[a->type];
    const PlaneModel *pm = model_plane(a->type);
    return fmaxf(s->length, pm->span);
}

/* ------------------------------------------------------------------ the cameras */

static void cam_cockpit(const Aircraft *a)
{
    Xform xf, v1, v2;
    plane_xf(a, &xf);
    float eye[3];
    cockpit_eye(a->type, eye);
    double x, y, z;
    ac_to_world(a, eye[0], eye[1], eye[2], &x, &y, &z);
    xf_local(&v1, &xf, 0, 0, 0, 1, G.look_yaw);
    /* the airframe shakes in the buffet near the stall, at high speed and with the speed brakes out */
    static float ph;
    float sh = 0;
    if (a->buffet > 0.02f && !a->crashed) {
        ph += 1.7f;
        sh = a->buffet * 0.006f * (sinf(ph) + 0.6f * sinf(ph * 2.3f + 1.0f));
    }
    xf_local(&v2, &v1, 0, 0, 0, 0, -0.3f + G.look_pitch + sh);
    /* zoomed in (rear touchpad swipe, mouse wheel): a narrower view */
    float zm = G.cock_zoom_shown < 1 ? 1 : G.cock_zoom_shown;
    cam_from_xf(&v2, x, y, z, 2.0f * atanf(tanf(0.525f) / zm), 0.05f);
}

/* your own body when you look down while walking: drawn just behind the camera, without the head */
static void draw_walker(void)
{
    Xform w;
    w.x = G.walk_x; w.y = G.walk_y + G.walk_jump; w.z = G.walk_z;
    float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(w.rot, id, sizeof id);
    PilotPose p;
    memset(&p, 0, sizeof p);
    p.first_person = 1;
    p.yaw = G.walk_yaw;
    float back = 0.08f;          /* eyes just ahead of the chest, so looking down shows your body */
    p.pos[0] = -sinf(p.yaw) * back;
    p.pos[2] = -cosf(p.yaw) * back;
    p.pos[1] = 1.62f - 1.65f;   /* line the eyes up with the walking camera */
    float sw = sinf(G.walk_phase) * 0.5f;
    if (G.walk_jump > 0) sw = 0.25f;
    p.leg[0] = sw; p.leg[1] = -sw;
    p.arm[0] = -sw * 0.6f; p.arm[1] = sw * 0.6f;
    model_draw_pilot(&w, &p);
}

/* driving the base car: from behind it (the right stick swings round), or from the driver's seat */
static void cam_drive(float dt)
{
    static float chase = 0;
    static int was_driving;
    float rot[9];
    rot_from_hpb(rot, G.car_yaw, G.car_pitch, G.car_roll);
    if (G.car_cam == 1) {
        float ex = -0.42f, ey = 1.62f, ez = -0.3f;
        double x = G.car_x + rot[0] * ex + rot[3] * ey + rot[6] * ez;
        double y = G.car_y + rot[1] * ex + rot[4] * ey + rot[7] * ez;
        double z = G.car_z + rot[2] * ex + rot[5] * ey + rot[8] * ez;
        Xform xf;
        rot_from_hpb(xf.rot, G.car_yaw + G.car_look, G.car_pitch + G.look_pitch, G.car_roll);
        cam_from_xf(&xf, x, y, z, 1.1f, 0.05f);
        was_driving = 1;
        return;
    }
    /* the camera trails the way the car points, a little late, so turns show */
    if (!was_driving) chase = G.car_yaw;
    was_driving = 1;
    float d = wrap(G.car_yaw - chase);
    chase = wrap(chase + d * fminf(1, dt * 3));
    float yaw = chase + G.car_look;
    float dist = 7.5f, up = 2.6f + G.look_pitch * -3.0f;
    /* come in closer rather than through a wall */
    for (float d = 1.5f; d <= dist; d += 0.5f)
        if (game_in_building(G.car_x - sinf(yaw) * (d + 0.5f), G.car_z - cosf(yaw) * (d + 0.5f))) {
            up *= d / dist;
            dist = d;
            break;
        }
    double ex = G.car_x - sinf(yaw) * dist, ez = G.car_z - cosf(yaw) * dist, ey = G.car_y + up;
    keep_above_ground(&ex, &ey, &ez);
    float upv[3] = {0, 1, 0};
    cam_look_at(ex, ey, ez, G.car_x, G.car_y + 1.2, G.car_z, upv, 1.05f);
    G.view.znear = 0.2f;
}

/* boarding, seen from your own eyes the whole way: open the ladder, climb, step in, strap in */
float view_test_board_outside[3];

static void cam_board(const Aircraft *a)
{
    static float look_y;
    Xform xf, v1, v2;
    plane_xf(a, &xf);
    const PilotPose *p = &G.pilot;
    if (G.board_phase >= B_STRAP) {
        float down = G.board_phase == B_STRAP ? smoothf(G.board_t / 0.5f) : 1.0f - smoothf(G.board_t / SETTLE_LEN);
        /* turn a little toward the strap being done: left, right, left, right */
        float st = game_strap_t();
        int i = (int)(st * 4);
        float want = st > 0 && st < 1 ? ((i & 1) ? 0.16f : -0.16f) : 0;
        look_y += (want - look_y) * fminf(1.0f, g_dt * 3);
        float eye[3];
        cockpit_eye(a->type, eye);
        double x, y, z;
        /* lean the head forward a little to see the buckle */
        ac_to_world(a, eye[0], eye[1] - 0.04f * down, eye[2] + 0.13f * down, &x, &y, &z);
        xf_local(&v1, &xf, 0, 0, 0, 1, look_y * down);
        xf_local(&v2, &v1, 0, 0, 0, 0, -0.3f - 1.05f * down);
        cam_from_xf(&v2, x, y, z, 1.05f, 0.04f);
        return;
    }
    look_y = 0;
    if (view_test_board_outside[0] != 0 || view_test_board_outside[2] != 0) {
        /* (the tests' pictures of the climb, from beside the plane) */
        const float *o = view_test_board_outside;
        double ex, ey, ez, tx, ty, tz;
        ac_to_world(a, o[0], o[1], o[2], &ex, &ey, &ez);
        ac_to_world(a, p->pos[0], p->pos[1] + 0.9f, p->pos[2], &tx, &ty, &tz);
        float upv[3] = {0, 1, 0};
        cam_look_at(ex, ey, ez, tx, ty, tz, upv, 1.0f);
        return;
    }
    /* from your own eyes: the head follows the body, and looks where each step needs */
    float k, head = 0, fwd = PILOT_EYE_FWD;
    float t_climb, t_walk, t_step;
    game_board_times(&t_climb, &t_walk, &t_step);
    /* the part of stepping in that is over the cockpit's side (after the F-18's walk along the LEX) */
    float kin = fminf(1.0f, fmaxf(0.0f, (G.board_t - t_walk) / fmaxf(0.1f, t_step - t_walk)));
    switch (G.board_phase) {
    case B_APPROACH:
        /* look up toward the ladder door as you get close */
        k = G.board_len > 0 ? fminf(1.0f, G.board_t / G.board_len) : 1.0f;
        head = 0.75f * smoothf((k - 0.3f) / 0.7f);
        break;
    case B_LADDER:
        /* up at the door, then follow the ladder down */
        head = 0.75f - 0.45f * smoothf((G.ladder - 0.3f) / 0.7f);
        break;
    case B_CLIMB:
        /* up the ladder, past your hands */
        k = fminf(1.0f, G.board_t / t_climb);
        head = 0.35f + 0.25f * smoothf(k / 0.2f) - 0.8f * smoothf((k - 0.6f) / 0.4f);
        fwd = 0.08f;   /* your face is close to the ladder */
        break;
    case B_STEPIN:
        /* down into the cockpit, then up to the panel */
        if (G.board_t < t_walk) { head = -0.45f; break; }   /* watch your feet on the LEX */
        k = kin;
        head = -0.2f - 0.6f * smoothf(k / 0.4f) + 0.5f * smoothf((k - 0.7f) / 0.3f);
        break;
    }
    float eye[3];
    model_pilot_eye(p, fwd, eye);
    float yaw = p->yaw, pitch = p->lean + head;
    if (G.board_phase == B_STEPIN) {
        /* the last moment lines up with the seat's view, so strapping in follows on smoothly */
        float ce[3];
        cockpit_eye(a->type, ce);
        float u = smoothf((kin - 0.6f) / 0.4f);
        for (int i = 0; i < 3; i++) eye[i] += (ce[i] - eye[i]) * u;
        yaw += (0 - yaw) * u;
        pitch += (-0.3f - pitch) * u;
    }
    double x, y, z;
    ac_to_world(a, eye[0], eye[1], eye[2], &x, &y, &z);
    xf_local(&v1, &xf, 0, 0, 0, 1, yaw + G.look_yaw);
    xf_local(&v2, &v1, 0, 0, 0, 0, fmaxf(-1.4f, fminf(1.4f, pitch + G.look_pitch)));
    cam_from_xf(&v2, x, y, z, 1.1f, 0.04f);
}

/* stepping in: over the cockpit's side (and so the cockpit is drawn) */
static int board_over_pit(void)
{
    float t_walk;
    if (view_test_board_outside[0] != 0 || view_test_board_outside[2] != 0) return 0;
    game_board_times(NULL, &t_walk, NULL);
    return G.board_t > t_walk + BOARD_PIT_FROM;
}

static void cam_chase(const Aircraft *a)
{
    float size = plane_size(a);
    float dist = size * 1.25f + 8.0f;
    float h = G.chase_hdg + PI_V + G.look_yaw;
    float p = 0.16f + G.look_pitch;
    double cx = a->x + sinf(h) * cosf(p) * dist;
    double cz = a->z + cosf(h) * cosf(p) * dist;
    double cy = a->y + sinf(p) * dist;
    keep_above_ground(&cx, &cy, &cz);
    float up[3] = {0, 1, 0};
    cam_look_at(cx, cy, cz, a->x + a->rot[6] * size * 0.3f, a->y + size * 0.08f, a->z + a->rot[8] * size * 0.3f, up, 1.0f);
}

static void cam_wing(const Aircraft *a)
{
    const PlaneModel *pm = model_plane(a->type);
    const PlaneSpec *s = &PLANES[a->type];
    double ex, ey, ez, tx, ty, tz;
    float wx = -pm->span * 0.48f;
    float wz = s->length * (s->wing_x - 0.08f);
    ac_to_world(a, wx, pm->wing_y + 0.5f + pm->span * 0.03f, wz, &ex, &ey, &ez);
    ac_to_world(a, 0, s->fus_h * 0.3f, s->length * 0.45f, &tx, &ty, &tz);
    cam_look_at(ex, ey, ez, tx, ty, tz, a->rot + 3, 1.0f);
}

static void place_tower(const Aircraft *a)
{
    Airport ap;
    if (airport_nearest(a->x, a->z, 1, &ap) && world_dist(ap.x, ap.z, a->x, a->z) < 6000) {
        AirportSpot t = airport_spot_tower(&ap);
        airport_point(&ap, t.along, t.across, &G.spot_x, &G.spot_z);
        G.spot_y = ap.elev + 30;
    } else {
        /* no airport near: stand on a hill ahead, off to one side */
        float sp = fmaxf(ac_speed(a), 20.0f);
        float vx = a->vel[0] / sp, vz = a->vel[2] / sp;
        if (ac_speed(a) < 5) { vx = a->rot[6]; vz = a->rot[8]; }
        G.spot_x = a->x + vx * 1500 + vz * 400;
        G.spot_z = a->z + vz * 1500 - vx * 400;
        G.spot_y = scene_ground(G.spot_x, G.spot_z) + 15;
    }
    G.spot_ok = 1;
}

static void cam_tower(const Aircraft *a)
{
    if (!G.spot_ok || world_dist(G.spot_x, G.spot_z, a->x, a->z) > 7000) place_tower(a);
    double x = G.spot_x, y = G.spot_y, z = G.spot_z;
    keep_above_ground(&x, &y, &z);
    double d = sqrt((a->x - x) * (a->x - x) + (a->y - y) * (a->y - y) + (a->z - z) * (a->z - z));
    /* zoom in so the plane stays a good size */
    float fov = clampf(2.0f * atanf(plane_size(a) * 1.3f / (float)fmax(d, 1.0)), 0.08f, 1.0f);
    float up[3] = {0, 1, 0};
    cam_look_at(x, y, z, a->x, a->y, a->z, up, fov);
}

static void cam_flyby(const Aircraft *a)
{
    float sp = ac_speed(a);
    float vx = a->rot[6], vy = 0, vz = a->rot[8];
    if (sp > 5) { vx = a->vel[0] / sp; vy = a->vel[1] / sp; vz = a->vel[2] / sp; }
    float size = plane_size(a);
    /* how far ahead of the plane the spot is (negative = the plane has gone past) */
    double ahead = (G.spot_x - a->x) * vx + (G.spot_y - a->y) * vy + (G.spot_z - a->z) * vz;
    if (!G.spot_ok || ahead < -(sp * 3 + size * 4) || ahead > sp * 15 + 2000) {
        double d = sp * 5 + size * 5;
        float side = (hash32((uint32_t)(G.time_real * 10)) & 1) ? 1.0f : -1.0f;
        G.spot_x = a->x + vx * d + vz * side * (size * 1.2f + 12);
        G.spot_z = a->z + vz * d - vx * side * (size * 1.2f + 12);
        G.spot_y = a->y + vy * d + size * 0.3f + 3;
        double g = scene_ground(G.spot_x, G.spot_z);
        if (G.spot_y < g + 2) G.spot_y = g + 2;
        G.spot_ok = 1;
    }
    double x = G.spot_x, y = G.spot_y, z = G.spot_z;
    keep_above_ground(&x, &y, &z);
    float up[3] = {0, 1, 0};
    cam_look_at(x, y, z, a->x, a->y, a->z, up, 0.9f);
}

static void cam_orbit(const Aircraft *a)
{
    float size = plane_size(a);
    float dist = G.orbit_dist > 0 ? G.orbit_dist : size * 1.6f + 10;
    float h = G.orbit_yaw, p = G.orbit_pitch;
    double cx = a->x + sinf(h) * cosf(p) * dist;
    double cz = a->z + cosf(h) * cosf(p) * dist;
    double cy = a->y + sinf(p) * dist;
    keep_above_ground(&cx, &cy, &cz);
    float up[3] = {0, 1, 0};
    cam_look_at(cx, cy, cz, a->x, a->y, a->z, up, 1.0f);
}

/* cinematic: change between the outside shots every 8 to 12 seconds */
static void cinema_pick(void)
{
    static const int SHOTS[] = {CAM_CHASE, CAM_FLYBY, CAM_WING, CAM_ORBIT, CAM_TOWER, CAM_FLYBY, CAM_CHASE, CAM_ORBIT};
    static int n;
    int next = SHOTS[n++ % (int)(sizeof SHOTS / sizeof SHOTS[0])];
    if (next == G.cam_shown) next = SHOTS[n++ % (int)(sizeof SHOTS / sizeof SHOTS[0])];
    G.cam_shown = next;
    G.cam_t = 0;
    G.spot_ok = 0;
    G.orbit_yaw = G.ac.heading + 0.5f + (float)(hash32((uint32_t)n * 77u) % 100) * 0.05f;
    G.orbit_pitch = 0.1f + (float)(hash32((uint32_t)n * 31u) % 100) * 0.003f;
}

static int picture_mode(void)
{
    int m = G.mode;
    if (m == M_REPLAY) return M_FLY;   /* the replay's jet, from outside */
    if (m == M_TITLE || m == M_FLY || m == M_WALK || m == M_CABIN || m == M_CRASH || m == M_BOARD || m == M_DRIVE || m == M_EJECT) return m;
    int b = G.back_mode;
    if (b == M_WALK || b == M_CABIN || b == M_DRIVE || b == M_EJECT) return b;
    return M_FLY;
}

/* the test log says whether each zoom swipe zoomed, and if not, why */
static void note_zoom(const Input *in, int live, int m)
{
    if (!in || in->zoom <= 0) return;
    const char *why = NULL;
    if (!live || m != M_FLY) why = "not flying (it zooms the cockpit view)";
    else if (G.cam_shown != CAM_COCKPIT) why = "outside view (it zooms the cockpit view)";
    else if (cockpit_mfd_zoomed() >= 0) why = "a side screen is zoomed";
    if (!why) { bs_stats.zoomed++; return; }
    bs_stats.ignored++;
    snprintf(bs_stats.last, sizeof bs_stats.last, "swipe did not zoom: %s", why);
}

void view_update(const Input *in, float dt)
{
    g_dt = dt;
    Aircraft *a = replay_watching() ? replay_plane() : &G.ac;
    int m = picture_mode();
    g_view_mode = m;
    int live = G.mode == m;   /* not under a menu */
    note_zoom(in, live, m);
    rain_update(a, live && m != M_TITLE ? dt : 0);
    rain_tick(live ? dt : 0);

    /* the chase camera follows the way the plane goes, smoothly */
    float target = a->heading;
    if (ac_speed(a) > 8) target = atan2f(a->vel[0], a->vel[2]);
    float k = 1.0f - expf(-dt * 2.5f);
    G.chase_hdg = wrap(G.chase_hdg + wrap(target - G.chase_hdg) * k);

    if (m == M_WALK) {
        float bob = G.walk_jump > 0 ? 0 : sinf(G.walk_phase * 2) * 0.035f;
        /* looking down bends your neck, which carries your eyes forward past your chest */
        float nod = G.look_pitch < 0 ? -sinf(G.look_pitch) : 0;
        float ex = sinf(G.walk_yaw) * nod * 0.18f, ez = cosf(G.walk_yaw) * nod * 0.18f;
        cam_yaw_pitch(G.walk_x + ex, G.walk_y + 1.62 - nod * 0.06f + G.walk_jump + bob, G.walk_z + ez,
                      G.walk_yaw, G.look_pitch, 1.1f, 0.05f);
        g_fov = G.view.fov_y;
        return;
    }
    if (m == M_DRIVE) {
        cam_drive(dt);
        g_fov = G.view.fov_y;
        return;
    }
    if (m == M_BOARD) {
        cam_board(a);
        g_fov = G.view.fov_y;
        return;
    }
    if (m == M_CABIN) {
        const PlaneModel *pm = model_plane(a->type);
        Xform xf, v1, v2;
        plane_xf(a, &xf);
        float bob = sinf(G.walk_phase) * 0.03f;
        double x, y, z;
        float eye_h = pm->cab_eye_h;
        if (a->type == PLANE_B1B) {
            /* in the cockpit part you are in a seat; further back you stand and walk */
            float k = clampf((15.6f - G.cab_z) / 0.4f, 0.0f, 1.0f);
            eye_h = B1B_EYE_Y + (B1B_WALK_EYE - B1B_EYE_Y) * k;
        }
        ac_to_world(a, G.cab_x, pm->cab_floor_y + eye_h + bob, G.cab_z, &x, &y, &z);
        xf_local(&v1, &xf, 0, 0, 0, 1, G.cab_yaw);
        xf_local(&v2, &v1, 0, 0, 0, 0, G.look_pitch);
        cam_from_xf(&v2, x, y, z, 1.15f, 0.05f);
        g_fov = G.view.fov_y;
        return;
    }

    if (m == M_EJECT) {
        /* swing round the pilot with the right stick; the camera hangs back as you go up */
        if (live) {
            G.orbit_yaw += (fabsf(in->rx) > 0.12f ? in->rx : 0) * 1.8f * dt;
            G.orbit_pitch = fmaxf(-0.6f, fminf(1.2f, G.orbit_pitch - (fabsf(in->ry) > 0.12f ? in->ry : 0) * 1.2f * dt));
        }
        double px, py, pz;
        eject_pos(&px, &py, &pz);
        py += 3.0;
        float dist = eject_cam_dist();
        float h = G.orbit_yaw, p = G.orbit_pitch;
        double cx = px + sinf(h) * cosf(p) * dist, cz = pz + cosf(h) * cosf(p) * dist, cy = py + sinf(p) * dist;
        keep_above_ground(&cx, &cy, &cz);
        float up[3] = {0, 1, 0};
        cam_look_at(cx, cy, cz, px, py, pz, up, 1.0f);
        g_fov = G.view.fov_y;
        return;
    }
    if (m == M_CRASH) {
        if (G.orbit_dist <= 0) G.orbit_dist = plane_size(a) * 2 + 20;
        G.orbit_yaw += dt * 0.2f;
        G.orbit_pitch = 0.3f;
        cam_orbit(a);
        g_fov = G.view.fov_y;
        return;
    }

    /* flying (or the title screen) */
    if (G.cam == CAM_CINEMA || m == M_TITLE) {
        G.cam_t += dt;
        float len = 8.0f + (float)(hash32((uint32_t)G.cam_shown * 13u + 7u) % 5);
        if (G.cam_shown == CAM_COCKPIT || G.cam_shown == CAM_CINEMA || G.cam_t > len) cinema_pick();
    } else {
        G.cam_shown = G.cam;
    }

    /* the right stick looks around (cockpit), or turns the camera (chase, orbit). A finger on the
     * screen doesn't move the view: the touch screen is only for the switches and buttons. */
    if (live && m == M_FLY && in) {
        float rx = deadz(in->rx, 0.15f), ry = deadz(in->ry, 0.15f);
        int cs = G.cam_shown;
        int zs = cockpit_mfd_zoomed();
        /* a swipe up or down on the rear touchpad (the mouse wheel on the PC) zooms the cockpit view */
        if (cs == CAM_COCKPIT && in->zoom > 0 && zs < 0)
            G.cock_zoom = clampf(G.cock_zoom * in->zoom, 1.0f, 3.0f);
        if (cs != CAM_COCKPIT) G.cock_zoom = 1;
        float zk = G.cock_zoom_shown > 1 ? 1.0f / G.cock_zoom_shown : 1.0f;   /* look slower when zoomed */
        rx *= zk; ry *= zk;
        if (cs == CAM_COCKPIT && (zs == 0 || zs == 1) && cockpit_mfd_page(zs) == PG_TGP) {
            /* the pod's screen is up: the right stick turns the pod */
            tgp_slew(rx * dt * 0.5f, ry * dt * 0.5f);
        } else if (cs == CAM_COCKPIT || cs == CAM_CHASE) {
            G.look_yaw += rx * 2.2f * dt;
            G.look_pitch -= ry * 1.6f * dt;
            if (cs == CAM_COCKPIT) {
                G.look_yaw = clampf(G.look_yaw, -2.6f, 2.6f);
                G.look_pitch = clampf(G.look_pitch, -0.9f, 1.3f);
            } else {
                G.look_yaw = wrap(G.look_yaw);
                G.look_pitch = clampf(G.look_pitch, -0.12f, 1.2f);
            }
            if (G.set.look_spring && rx == 0 && ry == 0) {
                float back = 1.0f - expf(-dt * 3.0f);
                G.look_yaw -= G.look_yaw * back;
                G.look_pitch -= G.look_pitch * back;
            }
        } else if (cs == CAM_ORBIT) {
            G.orbit_yaw += rx * 1.5f * dt;
            G.orbit_pitch = clampf(G.orbit_pitch - ry * 1.0f * dt, -0.3f, 1.3f);
        }
    }

    if (G.cock_zoom < 1) G.cock_zoom = 1;
    if (G.cock_zoom_shown < 1) G.cock_zoom_shown = 1;
    G.cock_zoom_shown += (G.cock_zoom - G.cock_zoom_shown) * (1.0f - expf(-dt * 14.0f));
    if (fabsf(G.cock_zoom - G.cock_zoom_shown) < 0.002f) G.cock_zoom_shown = G.cock_zoom;
    switch (G.cam_shown) {
    case CAM_COCKPIT: cam_cockpit(a); break;
    case CAM_CHASE: cam_chase(a); break;
    case CAM_WING: cam_wing(a); break;
    case CAM_TOWER: cam_tower(a); break;
    case CAM_FLYBY: cam_flyby(a); break;
    default:
        if (live || m == M_TITLE) G.orbit_yaw += dt * 0.12f;
        cam_orbit(a);
        break;
    }
    g_fov = G.view.fov_y;
}

int view_in_cockpit(void)
{
    if (G.mode == M_CABIN && G.ac.type == PLANE_B1B)
        return !G.ac.crashed || G.ac.crashed == CRASH_SLIDE;   /* walking the B-1B: its switches still work */
    return G.mode == M_FLY && G.cam != CAM_CINEMA && G.cam_shown == CAM_COCKPIT && (!G.ac.crashed || G.ac.crashed == CRASH_SLIDE);
}

void view_cockpit_input(const Input *in, float dt)
{
    int delta = 0, act;
    if (!view_in_cockpit()) cockpit_mfd_zoom(-1);
    if (cockpit_mfd_zoomed() >= 0) {
        /* a zoomed side screen takes the taps: its buttons, or a tap off it to close it */
        cockpit_touch(0, 0, 0, 0, dt, &delta);
        act = in->tapped ? cockpit_mfd_touch(in->tx, in->ty, &delta) : ACT_NONE;
    } else if (view_in_cockpit()) act = cockpit_touch(in->tapped, in->touching, in->tx, in->ty, dt, &delta);
    else act = cockpit_touch(0, 0, 0, 0, dt, &delta);
    if (act != ACT_NONE) game_action(act, delta);
}

/* ------------------------------------------------------------------ drawing */

void view_draw(void)
{
    int rp = replay_watching();
    Aircraft *a = rp ? replay_plane() : &G.ac;
    int m = g_view_mode;
    const R3DCam *c = &G.view;
    /* nobody in the Apache's back seat while you're outside it or climbing in */
    model_set_empty_seat(!rp && (m == M_WALK || m == M_DRIVE || m == M_BOARD) ? &G.ac : NULL);

    r3d_opt.affine = G.set.wobble;
    r3d_opt.snap = G.set.jitter;
    r3d_opt.dither = G.set.dither;
    r3d_opt.gpu = G.set.gpu;
    plat_render_options();
    SceneOptions so;
    so.view_dist = G.set.view_dist;
    so.trees = G.set.trees;
    so.clouds = G.set.clouds;
    so.stars = G.set.stars;
    so.lights = G.set.lights;

    /* the pod's live picture (zoomed pod screen, a Maverick or a GBU-12 picked): the 3D view is drawn
     * from the pod instead, in the grey of its heat camera; the zoomed screen covers the rest */
    R3DCam pod;
    float lx, ly, lw;
    int live = m == M_FLY && !rp && cockpit_tgp_live(&lx, &ly, &lw);
    r3d_opt.nvg_grey = 0;
    if (live) {
        tgp_camera(&pod, lw / SCREEN_W);
        c = &pod;
        double fx, fz;
        float fog_add;
        tgp_focus(&fx, &fz, &fog_add);
        scene_set_focus(fx, fz, fog_add);
    }
    scene_light(&G.env, c->x, c->z, c->y);
    /* night vision: brighter the darker it is; on the title screen it stays off */
    r3d_opt.nvg = (G.nvg && m != M_TITLE) ? 1.1f + 2.8f * SL.night : 0;
    if (live) { r3d_opt.nvg = 0.8f + 2.4f * SL.night; r3d_opt.nvg_grey = 1; }
    r3d_begin(0);
    r3d_set_camera(c);
    if (live) tex_thermal(1);
    rooms_prepare(m == M_TITLE ? 1e9 : c->x, m == M_TITLE ? 1e9 : c->z);   /* near a room: draw it with its inside */
    scene_draw(&G.env, &so, G.time_real);
    rooms_draw(G.time_real);
    if (m != M_TITLE) weapons_draw();   /* targets, bullets, bombs, fire and smoke */
    if (rp) replay_draw();              /* what flew then: bombs, missiles, MiGs, the blasts */
    if (m != M_TITLE && !rp) eject_draw();     /* the seat, the chute and the rescue helicopter */
    if (m != M_TITLE) traffic_draw();   /* other jets, trucks and people at the main base */
    if (m != M_TITLE && !rp) game_draw_parked();   /* the A-10 or the Apache you're not flying, on the ramp */
    if (m != M_TITLE) flyers_draw();    /* other friendly aircraft in the sky */
    if (m != M_TITLE) crew_draw();      /* the fuel truck, the weapons cart and their crew */
    if (m != M_TITLE && !rp) tanker_draw();    /* Shell 1 and its boom */
    if (m != M_TITLE) carrier_draw();   /* the supercarrier (Carrier mode) */
    if (m != M_TITLE) fob_draw();       /* the forward strip's tents, fuel and ammo */
    if (m != M_TITLE && G.car_placed && world_dist(c->x, c->z, G.car_x, G.car_z) < 2500) {
        CarPose cp = {G.car_x, G.car_y, G.car_z, G.car_yaw, G.car_pitch, G.car_roll, G.car_steer,
                      m == M_DRIVE && G.car_cam == 0, m == M_DRIVE && G.car_lights};
        scene_draw_car(&cp);
    }

    Xform xf;
    plane_xf(a, &xf);
    if (live) {
        /* no jet and no cockpit in the pod's picture */
        tex_thermal(0);
        scene_clear_focus();
    } else if (m == M_CABIN) {
        r3d_flush();
        model_draw_plane(a, &xf, 1, G.time_real);
        r3d_flush();
        r3d_clear_depth();
        if (a->type == PLANE_B1B) {
            /* the B-1B's walkable cockpit and cabin: the same cockpit as from the seat, seen from
             * wherever you have walked to */
            CockpitInfo ci;
            memset(&ci, 0, sizeof ci);
            ci.metric = G.set.units;
            ci.tc = game_tc();
            ci.daylight = env_light(&G.env, a->x, a->z);
            ci.autostart = G.autostart;
            ci.master_caution = G.master_caution;
            ci.armed = weapons_armed();
            cockpit_draw(a, &xf, &ci, g_dt);
            rain_draw_glass(a, &xf);
        } else {
            int pax = G.job.active && G.job.kind == JOB_PAX ? G.job.pax : 0;
            model_draw_cabin(a, &xf, pax, G.cab_z);
        }
    } else if ((m == M_FLY && G.cam_shown == CAM_COCKPIT && (!a->crashed || a->crashed == CRASH_SLIDE)) || (m == M_BOARD && G.board_phase >= B_STRAP) ||
               (m == M_BOARD && G.board_phase == B_STEPIN && board_over_pit())) {
        /* stepping over the sill you look down into the cockpit from above: the whole jet first,
         * then the cockpit's inside over it, then your own arms and legs */
        int stepin = m == M_BOARD && G.board_phase == B_STEPIN;
        r3d_flush();
        model_draw_plane(a, &xf, !stepin, G.time_real);
        damage_draw_plane(a, &xf, !stepin);   /* holes in the wings */

        if (stepin) model_draw_lights(a, &xf, G.time_real);
        rain_draw_world(c);   /* the rain outside, seen through the glass */
        r3d_flush();
        r3d_clear_depth();
        CockpitInfo ci;
        memset(&ci, 0, sizeof ci);
        ci.metric = G.set.units;
        if (G.job.active) {
            ci.has_dest = 1;
            ci.dest_x = G.job.to_x;
            ci.dest_z = G.job.to_z;
            memcpy(ci.dest_code, G.job.to_code, sizeof ci.dest_code);
            ci.dest_code[4] = 0;
        }
        ci.tc = game_tc();
        ci.daylight = env_light(&G.env, a->x, a->z);
        ci.autostart = G.autostart;
        ci.master_caution = G.master_caution;
        ci.armed = weapons_armed();
        /* zoomed well in: the instruments' sharper textures (back to the usual ones a bit lower, so
           they don't swap back and forth) */
        if (G.cock_zoom_shown >= 1.6f) cockpit_set_sharp(1);
        else if (G.cock_zoom_shown < 1.3f) cockpit_set_sharp(0);
        cockpit_draw(a, &xf, &ci, g_dt);
        if (!stepin) rain_draw_glass(a, &xf);   /* the drops on the windscreen and canopy */
        if (!stepin) damage_draw_glass(a, &xf); /* cracks from the hits */
        if (stepin) {
            PilotPose pp = G.pilot;
            pp.first_person = view_test_board_outside[0] == 0 && view_test_board_outside[2] == 0;
            model_draw_pilot(&xf, &pp);
        } else if (m == M_BOARD) model_draw_harness(&xf, game_strap_t());
    } else {
        /* on foot or in the car the other aircraft on the ramp is often close too: yours in full
           detail only once you're near it (60 fps on the Vita) */
        if (m == M_WALK || m == M_DRIVE) model_set_far_dist(30.0f);
        model_draw_plane(a, &xf, 0, G.time_real);
        model_set_far_dist(0);
        model_draw_nose_art(a, &xf);   /* from the Base Exchange: only on your own jet */
        damage_draw_plane(a, &xf, 0);
        model_draw_lights(a, &xf, G.time_real);
        /* you in the seat, seen through the canopy (with the helmet you chose at the Base Exchange) */
        if (m == M_FLY && !model_canopy_gone() && !eject_active() && a->type != PLANE_AH64 &&
            (!a->crashed || a->crashed == CRASH_SLIDE)) {
            PilotPose pp;
            if (a->type == PLANE_A10) model_seated_pose(&pp);
            else {
                float e[3];
                ac_eye(a->type, e);
                model_seated_pose_at(&pp, e);
            }
            model_draw_pilot(&xf, &pp);
        }
        /* (the Apache's crew are part of its model) */
        if (m == M_BOARD) {
            PilotPose pp = G.pilot;
            pp.first_person = view_test_board_outside[0] == 0 && view_test_board_outside[2] == 0;
            model_draw_pilot(&xf, &pp);
        }
        if (m == M_WALK) draw_walker();
        if (m != M_TITLE) rain_draw_world(c);   /* falling in the world: the jet and buildings hide it */
    }
    r3d_finish();
    gfx_image(r3d_pixels(), R3D_W, R3D_H);
    (void)g_fov;
}
