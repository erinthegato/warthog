/* tower.c - the tower controller (see tower.h). */
#include "tower.h"
#include "radio.h"
#include "game.h"
#include "campaign.h"
#include "traffic.h"
#include "world.h"
#include "env.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define PI_F 3.14159265f
#define ME "Warthog 1"
#define GLIDE_TAN 0.05241f          /* a 3 degree glide path */
#define LEVEL_AGL 760.0             /* 2,500 feet: the height to hold until the glide path */
#define ENTRY_R 12000.0f            /* the guided approach starts 12 km out on the centre line */
#define NM 1852.0f

static struct {
    int st;
    Airport ap;                     /* the airfield that gave the clearance */
    int have_ap;
    int dir;                        /* the way you land, fixed when the tower takes you: +1 along its heading */
    char tw[24];                    /* "Fort Talon Tower" */
    float talk_t;                   /* the next talk-down line */
    float wait_t;                   /* a timer for the state (lining up, holding, climbing out) */
    int est;                        /* established on the final course */
    int said;                       /* flags: lines already said this approach */
    int was_off, warned;            /* been off the runway since the game started; warned about being on it */
    int rw_ok;                      /* allowed on the runway now */
    float chat_t;                   /* the tower talking to the other jets: not too often */
    int tj_state[TRAFFIC_JETS], tj_ga[TRAFFIC_JETS], tj_seen;
} W;

enum { S_GEAR = 1, S_SHORT = 2, S_DH = 4, S_DESCEND = 8, S_BUSY = 16, S_CLEARED = 32 };

static float wrapf(float a) { return remainderf(a, 2 * PI_F); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static int hdg_deg(float h)
{
    int d = (int)lroundf(fmodf(h * 57.29578f + 720.0f, 360.0f));
    d = (d + 2) / 5 * 5 % 360;          /* the nearest 5 degrees */
    return d == 0 ? 360 : d;
}

void tower_reset(void) { memset(&W, 0, sizeof W); }
int tower_clearance(void) { return W.st; }
int tower_dir(void) { return W.have_ap ? W.dir : 0; }

static int engines_running(const Aircraft *a)
{
    return a->eng_state[0] == SYS_RUN || a->eng_state[1] == SYS_RUN;
}

static int on_runway(const Airport *ap, double x, double z)
{
    double along, across;
    airport_local(ap, x, z, &along, &across);
    return fabs(across) < ap->width * 0.5 + 5 && fabs(along) < ap->len * 0.5 + 30;
}

static int heard_by_tower(Airport *ap)
{
    if (!radio_tower(ap, NULL, 0)) return 0;
    return 1;
}

/* once a tower is bringing you in, you stay with it even when another field is nearer */
int tower_held(Airport *out)
{
    if (!W.have_ap || G.ac.on_ground) return 0;
    if (W.st != TC_INBOUND && W.st != TC_GUIDED && W.st != TC_LAND && W.st != TC_GOAROUND) return 0;
    if (world_dist(G.ac.x, G.ac.z, W.ap.x, W.ap.z) > 80000) return 0;
    if (out) *out = W.ap;
    return 1;
}

/* take the airfield the tower talks for now */
static int grab(void)
{
    Airport ap;
    int same = tower_held(NULL);
    if (!radio_tower(&ap, W.tw, sizeof W.tw)) return 0;
    if (!same || ap.cell != W.ap.cell) W.dir = traffic_runway_dir(&ap);
    W.ap = ap; W.have_ap = 1;
    return 1;
}

/* is this airfield the main base the other jets fly from? */
static int traffic_here(const Airport *ap)
{
    Airport tb;
    return traffic_base(&tb) && tb.cell == ap->cell;
}

/* another jet using the runway: taking off, rolling out, or on final within 8 km. Its call in who */
static int runway_busy(const Airport *ap, const char **who, int *landing)
{
    static char call[12];
    if (!traffic_here(ap)) return 0;
    int i = traffic_runway_user();
    if (i < 0) return 0;
    TrafficJet t;
    if (!traffic_jet(i, &t)) return 0;
    if (t.state == TJ_FINAL && (t.dist_td > 8000 || t.go_around)) return 0;
    snprintf(call, sizeof call, "%s", t.call);
    if (who) *who = call;
    if (landing) *landing = t.state == TJ_FINAL || t.state == TJ_ROLLOUT;
    return 1;
}

/* the final course: metres before touchdown (r), metres right of the centre line (c) and the
   runway heading you land on. Touchdown is 300 m in from the end you come over first */
static void approach_geo(const Airport *ap, double x, double z, float *r, float *c, float *land_hdg)
{
    int dir = W.dir ? W.dir : traffic_runway_dir(ap);
    double in = fmin(300.0, ap->len * 0.15);
    double td = -dir * (ap->len * 0.5 - in);
    double al, ac;
    airport_local(ap, x, z, &al, &ac);
    *r = (float)((td - al) * dir);
    *c = (float)(ac * dir);
    *land_hdg = wrapf(ap->hdg + (dir < 0 ? PI_F : 0));
}

static void entry_point(const Airport *ap, double *x, double *z)
{
    int dir = W.dir ? W.dir : traffic_runway_dir(ap);
    double in = fmin(300.0, ap->len * 0.15);
    double td = -dir * (ap->len * 0.5 - in);
    airport_point(ap, td - dir * ENTRY_R, 0, x, z);
}

/* the runway you land on, as painted on its end */
static int rw_number(void)
{
    if (!W.dir) return radio_runway_number(&W.ap);
    float h = W.ap.hdg + (W.dir < 0 ? PI_F : 0);
    int n = (int)lroundf(fmodf(h * 57.29578f + 720.0f, 360.0f) / 10.0f);
    if (n <= 0) n += 36;
    if (n > 36) n -= 36;
    return n;
}

static void height_words(double m, char *out, int n)
{
    if (G.set.units == 0) {
        int ft = (int)lround(m * 3.28084 / 100.0) * 100;
        if (ft >= 1000) snprintf(out, n, "%d,%03d feet", ft / 1000, ft % 1000);
        else snprintf(out, n, "%d feet", ft);
    } else snprintf(out, n, "%d metres", (int)lround(m / 10.0) * 10);
}

int tower_bad_weather(void)
{
    const Aircraft *a = &G.ac;
    return env_fog(&G.env, a->x, a->z) > 0.3f || env_rain(&G.env, a->x, a->z) > 0.4f ||
           env_cover(&G.env, a->x, a->z) > 0.75f || env_light(&G.env, a->x, a->z) < 0.35f;
}

static const char *weather_words(void)
{
    const Aircraft *a = &G.ac;
    if (env_fog(&G.env, a->x, a->z) > 0.3f) return "fog on the field";
    if (env_rain(&G.env, a->x, a->z) > 0.4f) return "heavy rain on the field";
    if (env_cover(&G.env, a->x, a->z) > 0.75f) return "low cloud over the field";
    return "it's dark out";
}

/* ---- the guided approach ---- */

static int compute(TowerGuide *g)
{
    if (!W.have_ap) return 0;
    const Aircraft *a = &G.ac;
    float r, c, h;
    approach_geo(&W.ap, a->x, a->z, &r, &c, &h);
    g->dist_td = r; g->course = c; g->land_hdg = h;
    double level = W.ap.elev + LEVEL_AGL;
    double gp = W.ap.elev + fmax(r, 0) * GLIDE_TAN;
    if (!W.est && r > 3500 && fabsf(c) < r * 0.5f && fabsf(c) < 6000) W.est = 1;
    if (W.est) {
        /* aim at a point on the centre line a little ahead: the closer you are, the nearer the point */
        float look = fmaxf(r * 0.15f, 600);
        g->hdg_want = wrapf(h + clampf(atan2f(-c, look), -0.8f, 0.8f));
    } else {
        double ex, ez;
        entry_point(&W.ap, &ex, &ez);
        g->hdg_want = world_bearing(a->x, a->z, ex, ez);
    }
    g->alt_want = W.est ? fmin(level, gp) : level;
    g->glide = (float)(a->y - g->alt_want);
    g->on_final = W.est && gp < level + 30;
    return 1;
}

int tower_guide(TowerGuide *g)
{
    if (W.st != TC_GUIDED) return 0;
    return compute(g);
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char line[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    campaign_say(W.tw, line);
}

static void go_around(const char *why)
{
    char h[24];
    height_words(LEVEL_AGL, h, sizeof h);
    say("Warthog 1, go around! %s Climb runway heading to %s.", why, h);
    W.st = TC_GOAROUND;
    W.wait_t = 0;
    W.est = 0;
}

/* one talk-down line: the heading, the height and the distance */
static void talk(const TowerGuide *g)
{
    const Aircraft *a = &G.ac;
    char line[120], part[64];
    line[0] = 0;
    float track = hypotf(a->vel[0], a->vel[2]) > 20 ? atan2f(a->vel[0], a->vel[2]) : a->heading;
    float err = wrapf(g->hdg_want - track);
    float tol_c = 12 + fmaxf(g->dist_td, 0) * 0.008f;
    if (fabsf(err) > 0.07f) snprintf(part, sizeof part, "Turn %s heading %03d. ", err < 0 ? "left" : "right", hdg_deg(g->hdg_want));
    else if (W.est && fabsf(g->course) < tol_c) snprintf(part, sizeof part, "On course. ");
    else if (W.est) snprintf(part, sizeof part, "%s of course, heading %03d is good. ", g->course > 0 ? "Right" : "Left", hdg_deg(g->hdg_want));
    else snprintf(part, sizeof part, "Heading %03d is good. ", hdg_deg(g->hdg_want));
    strcat(line, part);

    if (!g->on_final) {
        char hw[24];
        height_words(LEVEL_AGL, hw, sizeof hw);
        if (g->glide > 90) snprintf(part, sizeof part, "Descend and maintain %s. ", hw);
        else if (g->glide < -90) snprintf(part, sizeof part, "Climb and maintain %s. ", hw);
        else snprintf(part, sizeof part, "Maintain %s. ", hw);
    } else if (!(W.said & S_DESCEND)) {
        W.said |= S_DESCEND;
        snprintf(part, sizeof part, "On the glide path, begin descent. ");
    } else {
        float tol = 10 + fmaxf(g->dist_td, 0) * 0.006f;
        float d = g->glide;
        if (fabsf(d) < tol) snprintf(part, sizeof part, "On glide path. ");
        else if (d > 0 && d < tol * 3) snprintf(part, sizeof part, "Slightly above glide path. ");
        else if (d < 0 && d > -tol * 3) snprintf(part, sizeof part, "Slightly below glide path. ");
        else if (d > 0) snprintf(part, sizeof part, "Well above glide path, increase your descent. ");
        else snprintf(part, sizeof part, "Well below glide path, level off. ");
    }
    strcat(line, part);

    if (g->dist_td > NM * 1.5f) {
        if (G.set.units == 0) snprintf(part, sizeof part, "%d miles from touchdown.", (int)lroundf(g->dist_td / NM));
        else snprintf(part, sizeof part, "%d km from touchdown.", (int)lroundf(g->dist_td / 1000));
        strcat(line, part);
    }
    campaign_say(W.tw, line);
}

static void guided_update(float dt)
{
    const Aircraft *a = &G.ac;
    TowerGuide g;
    if (!compute(&g)) { W.st = TC_NONE; return; }
    if (a->on_ground) { W.st = TC_LAND; return; }
    const char *who;
    int landing;
    int busy = runway_busy(&W.ap, &who, &landing);
    float r = g.dist_td;

    /* four miles out: the gear, then cleared to land */
    if (W.est && r < 4 * NM && r > 2500 && !(W.said & S_GEAR)) {
        W.said |= S_GEAR;
        char wind[24];
        radio_wind_words(&W.ap, wind, sizeof wind);
        if (!a->gear_down) say("Warthog 1, four miles. Check your gear is down.");
        else if (busy) { say("Warthog 1, four miles, continue. Traffic on the runway."); W.said |= S_BUSY; }
        else { say("Warthog 1, four miles, gear down. Runway %02d, %s, cleared to land.", rw_number(), wind); W.said |= S_CLEARED; }
        W.talk_t = 3.5f;
        return;
    }
    if (W.est && r < 2 * NM && r > 1000 && !(W.said & S_SHORT)) {
        W.said |= S_SHORT;
        if (busy) { go_around("The runway is busy."); return; }
        if (!a->gear_down) { go_around("Your gear is up!"); return; }
        if (!(W.said & S_CLEARED)) {
            char wind[24];
            radio_wind_words(&W.ap, wind, sizeof wind);
            say("Warthog 1, runway %02d, %s, cleared to land.", rw_number(), wind);
            W.said |= S_CLEARED;
            W.talk_t = 3.5f;
            return;
        }
    }
    /* the decision height: you see the runway and land, or go round again */
    if ((a->agl < 65 || r < 1000) && r > -300 && !(W.said & S_DH)) {
        W.said |= S_DH;
        float tol = 50;
        if (fabsf(g.course) < tol && fabsf(g.glide) < tol && W.est && a->gear_down) {
            say("Warthog 1, at decision height, runway dead ahead. Continue visual, cleared to land.");
            W.st = TC_LAND;
            W.rw_ok = 1;
        } else if (!a->gear_down) go_around("Your gear is up!");
        else go_around(fabsf(g.course) >= tol ? "Too far off the centre line." : g.glide > 0 ? "Too high." : "Too low.");
        return;
    }
    if (r < -1500 || r > 60000) { go_around("Lost you on radar."); return; }

    W.talk_t -= dt;
    if (W.talk_t <= 0) {
        talk(&g);
        W.talk_t = r < 9000 ? 4.5f : 7.0f;
    }
}

/* ---- the tower's own calls to you ---- */

static void ground_update(float dt)
{
    const Aircraft *a = &G.ac;
    Airport ap;
    if (!heard_by_tower(&ap)) return;
    int on = on_runway(&ap, a->x, a->z);
    if (!on) { W.was_off = 1; W.warned = 0; if (W.st != TC_LINEUP && W.st != TC_TAKEOFF) W.rw_ok = 0; }
    const char *who;
    int landing;
    int busy = runway_busy(&ap, &who, &landing);
    /* rolling onto the runway without a clearance */
    if (on && W.was_off && !W.rw_ok && !W.warned && a->gs > 2) {
        if (busy) {
            if (!W.have_ap) grab();
            say("Warthog 1, stop! You're on the runway without clearance, %s is %s!", who, landing ? "on final" : "taking off");
            W.warned = 1;
        } else if (W.st == TC_TAXI || W.st == TC_HOLD) {
            say("Warthog 1, you're on the runway without clearance. Call ready for take-off.");
            W.warned = 1;
        }
    }
    switch (W.st) {
    case TC_HOLD:
        if (busy) { W.wait_t = 0; break; }
        W.wait_t += dt;
        if (W.wait_t > 2) {
            char wind[24];
            radio_wind_words(&W.ap, wind, sizeof wind);
            say("Warthog 1, runway %02d, %s, line up, cleared for take-off.", rw_number(), wind);
            W.st = TC_TAKEOFF; W.rw_ok = 1;
            traffic_give_way(150);
        }
        break;
    case TC_LINEUP:
        W.wait_t += dt;
        if (W.wait_t > 6 && !busy) {
            say("Warthog 1, runway %02d, cleared for take-off.", rw_number());
            W.st = TC_TAKEOFF;
            traffic_give_way(150);
        }
        break;
    case TC_LAND:
        if (on && a->ias < 30 * 0.5144f * 2) {   /* slowed to a taxi on the runway after landing */
            say("Warthog 1, welcome home. Turn off at the next taxiway and taxi to parking.");
            W.st = TC_NONE; W.rw_ok = 1;
        }
        break;
    }
}

static void air_update(float dt)
{
    const Aircraft *a = &G.ac;
    switch (W.st) {
    case TC_TAKEOFF:
    case TC_LINEUP:
        if (a->agl > 150 && W.have_ap && world_dist(a->x, a->z, W.ap.x, W.ap.z) > 2500) {
            say("Warthog 1, airborne. Contact Magic. Good hunting.");
            W.st = TC_NONE; W.rw_ok = 0;
        }
        break;
    case TC_GUIDED: guided_update(dt); break;
    case TC_GOAROUND:
        W.wait_t += dt;
        if (a->agl > 250 && W.wait_t > 8) {
            say("Warthog 1, climbing out. Ask for another guided approach when you're ready.");
            W.st = TC_INBOUND; W.said = 0;
        }
        break;
    case TC_INBOUND:
    case TC_LAND: {
        if (!W.have_ap) break;
        float r, c, h;
        approach_geo(&W.ap, a->x, a->z, &r, &c, &h);
        float track = atan2f(a->vel[0], a->vel[2]);
        int lined_up = r > 1200 && r < 10000 && fabsf(c) < fmaxf(150, r * 0.08f) && fabsf(wrapf(track - h)) < 0.35f;
        const char *who;
        int busy = runway_busy(&W.ap, &who, NULL);
        char wind[24];
        radio_wind_words(&W.ap, wind, sizeof wind);
        if (W.st == TC_INBOUND && lined_up) {
            if (!a->gear_down) { if (r < 4 * NM && !(W.said & S_GEAR)) { W.said |= S_GEAR; say("Warthog 1, check your gear is down."); } }
            else if (busy) { if (!(W.said & S_BUSY)) { W.said |= S_BUSY; say("Warthog 1, continue. %s is on the runway.", who); } }
            else { say("Warthog 1, runway %02d, %s, cleared to land.", rw_number(), wind); W.st = TC_LAND; W.rw_ok = 1; }
        }
        if (lined_up && r < 2200 && busy && (W.said & S_BUSY) && !(W.said & S_SHORT)) { W.said |= S_SHORT; go_around("The runway is busy."); }
        if (W.st == TC_LAND && lined_up && r < 1500 && a->agl < 150 && !a->gear_down && !(W.said & S_SHORT)) { W.said |= S_SHORT; go_around("Your gear is up!"); }
        break;
    }
    }
}

/* ---- the tower talking to the other jets at the main base ---- */

static void chatter(float dt)
{
    W.chat_t -= dt;
    Airport tb;
    const Aircraft *a = &G.ac;
    if (!traffic_base(&tb) || G.mode != M_FLY || world_dist(a->x, a->z, tb.x, tb.z) > 20000) { W.tj_seen = 0; return; }
    char tw[24];
    radio_tower_name(&tb, tw, sizeof tw);
    int rw = radio_runway_number(&tb);
    for (int i = 0; i < TRAFFIC_JETS; i++) {
        TrafficJet t;
        int s = traffic_jet(i, &t) ? t.state : -1, ga = s >= 0 && t.go_around;
        if (W.tj_seen && s >= 0) {
            char line[120];
            line[0] = 0;
            if (ga && !W.tj_ga[i]) snprintf(line, sizeof line, "%s, go around, the runway is occupied.", t.call);
            else if (W.chat_t <= 0 && W.st != TC_GUIDED) {
                if (s == TJ_ROLL && W.tj_state[i] == TJ_HOLD) snprintf(line, sizeof line, "%s, runway %02d, cleared for take-off.", t.call, rw);
                else if (s == TJ_FINAL && W.tj_state[i] != TJ_FINAL && !ga) snprintf(line, sizeof line, "%s, runway %02d, cleared to land.", t.call, rw);
                else if (s == TJ_PUSH && W.tj_state[i] == TJ_PARKED) snprintf(line, sizeof line, "%s, push-back approved.", t.call);
            }
            if (line[0]) { campaign_say(tw, line); W.chat_t = 15; }
        }
        W.tj_state[i] = s;
        W.tj_ga[i] = ga;
    }
    W.tj_seen = 1;
}

void tower_update(float dt)
{
    const Aircraft *a = &G.ac;
    if (G.mode != M_FLY && G.mode != M_PAUSE) { if (W.st == TC_GUIDED) W.st = TC_NONE; return; }
    if (G.mode == M_PAUSE) return;
    if (a->crashed) { W.st = TC_NONE; return; }
    if (a->on_ground) ground_update(dt);
    else air_update(dt);
    chatter(dt);
}

/* ---- the radio's calls ---- */

void tower_call_start(void)
{
    if (!grab()) return;
    char wind[24];
    radio_wind_words(&W.ap, wind, sizeof wind);
    radio_answer(1.8f, W.tw, "Warthog 1, %s, start-up approved, %s.", W.tw, wind);
    W.st = TC_START;
}

void tower_call_taxi(void)
{
    if (!grab()) return;
    const char *who;
    int landing;
    int rw = rw_number();
    if (runway_busy(&W.ap, &who, &landing))
        radio_answer(1.8f, W.tw, "Warthog 1, taxi to runway %02d and hold short. %s is %s.", rw, who, landing ? "on final" : "taking off");
    else radio_answer(1.8f, W.tw, "Warthog 1, taxi to runway %02d and hold short. Call when ready.", rw);
    W.st = TC_TAXI;
}

void tower_call_takeoff(void)
{
    if (!grab()) return;
    const Aircraft *a = &G.ac;
    char wind[24];
    radio_wind_words(&W.ap, wind, sizeof wind);
    int rw = rw_number();
    const char *who;
    int landing;
    if (on_runway(&W.ap, a->x, a->z)) {
        radio_answer(1.8f, W.tw, "Warthog 1, %s, runway %02d, cleared for take-off. Good hunting.", wind, rw);
        W.st = TC_TAKEOFF; W.rw_ok = 1;
        traffic_give_way(150);
    } else if (runway_busy(&W.ap, &who, &landing)) {
        radio_answer(1.8f, W.tw, "Warthog 1, hold short runway %02d, %s is %s. I'll call you.", rw, who, landing ? "landing" : "taking off");
        W.st = TC_HOLD; W.wait_t = 0;
    } else {
        radio_answer(1.8f, W.tw, "Warthog 1, line up on runway %02d and wait. %s.", rw, wind);
        W.st = TC_LINEUP; W.wait_t = 0; W.rw_ok = 1;
        traffic_give_way(150);
    }
    (void)engines_running;
}

void tower_call_inbound(void)
{
    if (!grab()) return;
    const Aircraft *a = &G.ac;
    char d[24], wind[24];
    double m = world_dist(W.ap.x, W.ap.z, a->x, a->z);
    radio_dist_words(m, d, sizeof d);
    radio_wind_words(&W.ap, wind, sizeof wind);
    const char *dir = campaign_dir_word(world_bearing(W.ap.x, W.ap.z, a->x, a->z));
    radio_answer(2.0f, W.tw, "Warthog 1, you're %s %s of the field. Runway %02d, %s. Gear down and report final.", d, dir, rw_number(), wind);
    if (tower_bad_weather())
        radio_answer(4.5f, W.tw, "Warthog 1, %s. Ask for a guided approach and I'll talk you down.", weather_words());
    W.st = TC_INBOUND; W.said = 0; W.est = 0;
}

void tower_call_guided(void)
{
    if (W.st == TC_GUIDED) {
        campaign_say(ME, "Tower, Warthog 1, cancel the guided approach, I'll land visually.");
        radio_answer(1.6f, W.tw, "Warthog 1, roger, guided approach cancelled. Report final.");
        W.st = TC_INBOUND;
        return;
    }
    if (!grab()) return;
    char line[80];
    snprintf(line, sizeof line, "%s, Warthog 1, request a guided approach.", W.tw);
    campaign_say(ME, line);
    W.st = TC_GUIDED; W.said = 0; W.est = 0;
    W.talk_t = 2.0f;
    radio_answer(1.6f, W.tw, "Warthog 1, radar contact. Guided approach to runway %02d, I'll talk you down.", rw_number());
}

void tower_mayday(void)
{
    if (!grab()) return;
    W.st = TC_LAND; W.rw_ok = 1;
    traffic_give_way(240);
}

/* ---- the box on the screen ---- */

void tower_draw(int cockpit)
{
    TowerGuide g;
    if (!tower_guide(&g)) return;
    const Aircraft *a = &G.ac;
    /* in the cockpit under the weapons box; outside, under the engine and weapons boxes */
    float w = 230, h = 150, x = SCREEN_W - w - 10, y = cockpit ? 100 : 300;
    gfx_rect(x, y, w, h, RGBA(6, 12, 20, 215));
    gfx_frame(x, y, w, h, 2, RGBA(120, 200, 255, 160));
    char buf[48];
    gfx_text(x + 8, y + 6, 13, RGB(120, 210, 255), "GUIDED APPROACH");
    snprintf(buf, sizeof buf, "RWY %02d", rw_number());
    gfx_text_r(x + w - 8, y + 6, 13, RGB(120, 210, 255), buf);
    /* the needles: the centre line left or right of you, the glide path above or below */
    float bx = x + 12, by = y + 28, bs = 108, cx = bx + bs / 2, cy = by + bs / 2;
    gfx_frame(bx, by, bs, bs, 1, RGBA(160, 180, 200, 120));
    for (int k = -2; k <= 2; k++) {
        if (!k) continue;
        gfx_circle(cx + k * bs * 0.2f, cy, 2, RGBA(200, 210, 220, 150));
        gfx_circle(cx, cy + k * bs * 0.2f, 2, RGBA(200, 210, 220, 150));
    }
    float cs = fmaxf(60, fmaxf(g.dist_td, 0) * 0.04f), gsz = fmaxf(30, fmaxf(g.dist_td, 0) * 0.02f);
    float nx = cx - clampf(g.course / cs, -1, 1) * bs * 0.42f;
    float ny = cy + clampf(g.glide / gsz, -1, 1) * bs * 0.42f;
    u32 col = g.on_final ? RGB(140, 240, 160) : RGB(255, 210, 120);
    gfx_line(nx, by + 4, nx, by + bs - 4, 3, col);
    if (g.on_final) gfx_line(bx + 4, ny, bx + bs - 4, ny, 3, col);
    gfx_ring(cx, cy, 6, 2, RGB(235, 242, 250));
    /* the words */
    float tx = bx + bs + 12;
    char d[24];
    if (g.dist_td > 0) {
        if (G.set.units == 0) snprintf(d, sizeof d, "%.1f NM", g.dist_td / NM);
        else snprintf(d, sizeof d, "%.1f KM", g.dist_td / 1000);
    } else snprintf(d, sizeof d, "--");
    gfx_text(tx, by, 16, RGB(235, 242, 250), d);
    snprintf(buf, sizeof buf, "HDG %03d", hdg_deg(g.hdg_want));
    gfx_text(tx, by + 24, 16, RGB(235, 242, 250), buf);
    const char *cw = fabsf(g.course) < 12 + fmaxf(g.dist_td, 0) * 0.008f ? "ON COURSE" : g.course > 0 ? "GO LEFT" : "GO RIGHT";
    gfx_text(tx, by + 48, 13, col, W.est ? cw : "TO FINAL");
    const char *gw;
    float tol = 10 + fmaxf(g.dist_td, 0) * 0.006f;
    if (!g.on_final) gw = g.glide > 90 ? "DESCEND" : g.glide < -90 ? "CLIMB" : "LEVEL";
    else gw = fabsf(g.glide) < tol ? "ON GLIDE" : g.glide > 0 ? "HIGH" : "LOW";
    gfx_text(tx, by + 66, 13, col, gw);
    if (!a->gear_down && g.dist_td < 4 * NM) gfx_text(tx, by + 88, 15, RGB(255, 120, 100), "GEAR!");
}
