/* radio.c - the radio menu (see radio.h).
 *
 * Five stations: the tower at the nearest airfield, your wingman Warthog 2, Magic the AWACS, the
 * people on your mission (the JTAC, the helicopters, the downed pilot) and the other friendly flights
 * (the Bronco spotter Nail 21 and the Hornets of Lion flight). Each call is a line you say
 * on the radio box, then an answer a second or two later. Everything in the answers comes from the
 * world as it is: the wind and runway, where the MiGs are, how far home is. */
#include "radio.h"
#include "game.h"
#include "campaign.h"
#include "weapons.h"
#include "migs.h"
#include "world.h"
#include "audio.h"
#include "eject.h"
#include "training.h"
#include "env.h"
#include "tanker.h"
#include "fob.h"
#include "panels.h"
#include "flyers.h"
#include "tower.h"
#include "gunner.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define ME "Warthog 1"
#define MAGIC "Magic (AWACS)"
#define WING "Warthog 2"
#define TOWER_RANGE 80000.0      /* the tower hears you this far out (m) */

#define MAX_WAIT 3
static struct {
    int open, page;
    struct { char who[24]; char text[120]; float t; } wait[MAX_WAIT];
} R = {0, -1, {{{0}, {0}, 0}}};

/* where the list sits: it opens from the round menu button in the bottom right corner, one row
 * above the other, curving out to the right edge like the menu's rings. The corner button
 * goes back or closes it. */
#define RW 300.0f
#define RH 42.0f
#define ROW 48.0f
#define MAX_ROWS 6

void radio_reset(void)
{
    R.open = 0;
    R.page = -1;
    for (int i = 0; i < MAX_WAIT; i++) R.wait[i].t = 0, R.wait[i].text[0] = 0;
    tower_reset();
}

int radio_open(void) { return R.open; }
int radio_page(void) { return R.open ? R.page : -1; }

static int can_use(void)
{
    const Aircraft *a = &G.ac;
    return G.mode == M_FLY && !a->crashed && !eject_active();
}

void radio_toggle(void)
{
    if (R.open) { R.open = 0; audio_play(SND_CLICK, 0.5f, 0.9f); return; }
    if (!can_use()) return;
    R.open = 1;
    R.page = -1;
    audio_play(SND_CLICK, 0.5f, 1.1f);
}

int radio_waiting(void)
{
    int n = 0;
    for (int i = 0; i < MAX_WAIT; i++) if (R.wait[i].text[0]) n++;
    return n;
}

static void answer_v(float delay, const char *who, const char *fmt, va_list ap)
{
    int k = 0;
    for (int i = 0; i < MAX_WAIT; i++) if (!R.wait[i].text[0]) { k = i; break; }
    snprintf(R.wait[k].who, sizeof R.wait[k].who, "%s", who);
    vsnprintf(R.wait[k].text, sizeof R.wait[k].text, fmt, ap);
    R.wait[k].t = delay;
}

static void answer(float delay, const char *who, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void answer(float delay, const char *who, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    answer_v(delay, who, fmt, ap);
    va_end(ap);
}

void radio_answer(float delay, const char *who, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    answer_v(delay, who, fmt, ap);
    va_end(ap);
}

void radio_update(float dt)
{
    if (R.open && !can_use()) R.open = 0;
    for (int i = 0; i < MAX_WAIT; i++) {
        if (!R.wait[i].text[0]) continue;
        R.wait[i].t -= dt;
        if (R.wait[i].t > 0) continue;
        if (G.mode == M_FLY || G.mode == M_PAUSE) {
            if (R.wait[i].text[0] == 1) campaign_say_again();   /* "say again": they repeat their last call */
            else campaign_say(R.wait[i].who, R.wait[i].text);
        }
        R.wait[i].text[0] = 0;
    }
}

/* ---- what the answers are made of ---- */

static int tower_airport(Airport *ap)
{
    const Aircraft *a = &G.ac;
    if (tower_held(ap)) return 1;
    return airport_nearest(a->x, a->z, 3, ap) && world_dist(a->x, a->z, ap->x, ap->z) < TOWER_RANGE;
}

static void tower_name(const Airport *ap, char *out, int n)
{
    char nm[32];
    snprintf(nm, sizeof nm, "%s", ap->name);
    static const char *drop[] = {" Strip", " Air Base", " International", " Regional", " Airport", " Airfield", " Field"};
    for (unsigned k = 0; k < sizeof drop / sizeof drop[0]; k++) {
        char *p = strstr(nm, drop[k]);
        if (p) *p = 0;
    }
    snprintf(out, n, "%.15s Tower", nm);
}

/* the wind where the jet is, as a tower says it: where it blows from (degrees) and knots */
static void wind_words(double x, double z, int *from, int *kt)
{
    float wx, wz;
    env_wind(&G.env, x, z, 10, 10, &wx, &wz);
    float sp = sqrtf(wx * wx + wz * wz);
    int d = (int)lroundf(atan2f(-wx, -wz) * 57.29578f / 10.0f) * 10;
    d = ((d % 360) + 360) % 360;
    if (d == 0) d = 360;
    *from = d;
    *kt = (int)lroundf(sp * 1.94384f);
}

/* the runway end you land and take off on: into the wind */
static int runway_number(const Airport *ap)
{
    float wx, wz;
    env_wind(&G.env, ap->x, ap->z, 10, 10, &wx, &wz);
    float h = ap->hdg;
    /* landing along h means flying toward (sin h, cos h): the wind should blow against it */
    if (sinf(h) * wx + cosf(h) * wz > 0) h += 3.14159265f;
    int n = (int)lroundf(fmodf(h * 57.29578f + 360.0f, 360.0f) / 10.0f);
    if (n <= 0) n += 36;
    if (n > 36) n -= 36;
    return n;
}

static void dist_words(double m, char *out, int n)
{
    if (G.set.units == 0) {
        double nm = m / 1852;
        if (nm < 9.5) snprintf(out, n, "%.1f miles", nm);
        else snprintf(out, n, "%d miles", (int)lround(nm));
    } else {
        double km = m / 1000;
        if (km < 9.5) snprintf(out, n, "%.1f km", km);
        else snprintf(out, n, "%d km", (int)lround(km));
    }
}

int radio_tower(Airport *ap, char *name, int n)
{
    Airport a;
    if (!tower_airport(&a)) return 0;
    if (ap) *ap = a;
    if (name) tower_name(&a, name, n);
    return 1;
}
void radio_tower_name(const Airport *ap, char *out, int n) { tower_name(ap, out, n); }
void radio_wind_words(const Airport *ap, char *out, int n)
{
    int from, kt;
    wind_words(ap->x, ap->z, &from, &kt);
    if (kt < 3) snprintf(out, n, "wind calm");
    else snprintf(out, n, "wind %03d at %d", from, kt);
}
int radio_runway_number(const Airport *ap) { return runway_number(ap); }
void radio_dist_words(double m, char *out, int n) { dist_words(m, out, n); }

static int bearing_deg(double x0, double z0, double x1, double z1)
{
    int b = (int)lroundf(world_bearing(x0, z0, x1, z1) * 57.29578f) % 360;
    if (b < 0) b += 360;
    return b == 0 ? 360 : b;
}

static int engines_running(const Aircraft *a)
{
    return a->eng_state[0] == SYS_RUN || a->eng_state[1] == SYS_RUN;
}

static int on_runway(const Aircraft *a, const Airport *ap)
{
    double along, across;
    airport_local(ap, a->x, a->z, &along, &across);
    return fabs(across) < ap->width * 0.5 + 5 && fabs(along) < ap->len * 0.5 + 30;
}

static int in_trouble(const Aircraft *a)
{
    return weapons_damage() >= 25 || a->eng_broken[0] || a->eng_broken[1] ||
           (!a->on_ground && !engines_running(a));
}

/* the campaign base, else the nearest airfield */
static int home_airport(Airport *ap)
{
    if (CAMP.base_cell && airport_by_id(CAMP.base_cell, ap)) return 1;
    return airport_nearest(G.ac.x, G.ac.z, 6, ap);
}

static int mission_on(void) { return CAMP.state == CS_ACTIVE || CAMP.state == CS_LOST; }

/* ---- the stations and their calls ---- */

enum { T_START, T_TAXI, T_TAKEOFF, T_INBOUND, T_EMERG, T_N };
static const char *T_NAMES[T_N] = {"Request start-up", "Request taxi", "Ready for take-off", "Inbound for landing", "Declare an emergency"};
/* after "inbound" the same row asks for a guided approach, and on one it calls it off */
static int guided_row(void)
{
    int c = tower_clearance();
    if (G.ac.on_ground) return 0;
    return c == TC_INBOUND || c == TC_GOAROUND || c == TC_GUIDED || c == TC_LAND ? (c == TC_GUIDED ? 2 : 1) : 0;
}
enum { W_ATTACK, W_REJOIN, W_STATUS, W_N };
static const char *W_NAMES[W_N] = {"Attack my target", "Rejoin on my wing", "Say your status"};
enum { A_PICTURE, A_HOME, A_TARGET, A_TANKER, A_STRIP, A_N };
static const char *A_NAMES[A_N] = {"Request picture", "Vector to home base", "Vector to the target", "Request tanker", "Vector to forward strip"};
enum { M_AGAIN, M_NEXT, M_N };
static const char *M_NAMES[M_N] = {"Say again", "What's next?"};
enum { F_WHO, F_SPOT, F_COVER, F_N };
static const char *F_NAMES[F_N] = {"Magic: who else is up?", "Nail 21: find me a target", "Lion 11: cover me"};
/* the ATIS: the recorded airfield information (snd/rv_atis_*.ogg, made by tools/make_atis_tts.py).
 * The recording is long (about ten seconds), so it goes out on the radio box straight away and
 * plays as a message, not as a short answer. */
enum { ATIS_INFO, ATIS_RUNWAY, ATIS_N };
static const char *ATIS_NAMES[ATIS_N] = {"Request ATIS", "Runway in use"};
static const char *atis_place(void) { return "Anvil"; }
/* the runway clip says runway 08, the way the wind at the field has it (the tower's runway_number) */
static const char *atis_clip(int i)
{
    if (i == ATIS_RUNWAY) return "rv_atis_runway";
    if (env_fog(&G.env, G.ac.x, G.ac.z) > 0.35f) return "rv_atis_weather_fog";
    if (env_rain(&G.env, G.ac.x, G.ac.z) > 0.3f) return "rv_atis_weather_rain";
    return "rv_atis_weather_clear";
}

const char *radio_station_name(int st)
{
    static char buf[24];
    Airport ap;
    switch (st) {
    case RS_TOWER:
        if (tower_airport(&ap)) { tower_name(&ap, buf, sizeof buf); return buf; }
        return "Tower";
    case RS_WING: return G.ac.type == PLANE_AH64 ? "Front seat (gunner)" : "Warthog 2 (wingman)";
    case RS_AWACS: return "Magic (AWACS)";
    case RS_MISSION: {
        const char *w = campaign_last_caller();
        if (w) { snprintf(buf, sizeof buf, "%s", w); return buf; }
        return "Mission";
    }
    case RS_FLIGHTS: return "Other flights";
    case RS_ATIS: return "ATIS";
    }
    return "";
}

static const char *station_why(int st)
{
    Airport ap;
    /* the radio and IFF switches on the right console */
    if (G.ac.type == PLANE_A10) {
        if (!panels_get(SW_UHF)) return "The radio is OFF (UHF, right console)";
        if (!panels_dc(&G.ac)) return "No power for the radio";
        if ((st == RS_AWACS || st == RS_MISSION || st == RS_FLIGHTS) && !panels_get(SW_IFF)) return "IFF is OFF: they can't tell who you are";
        if (st == RS_ATIS && !panels_get(SW_UHF)) return "The radio is OFF (UHF, right console)";
    }
    switch (st) {
    case RS_TOWER: return tower_airport(&ap) ? NULL : "Too far from an airfield";
    case RS_WING: return G.ac.type == PLANE_AH64 ? NULL : weapons_wing_up() ? NULL : "No wingman with you";
    case RS_MISSION: return mission_on() ? NULL : "Not on a mission";
    case RS_FLIGHTS: return flyers_on() ? NULL : G.set.flyers ? "Nobody else up near here" : "Other aircraft are off (Settings)";
    case RS_ATIS: return NULL;   /* the ATIS is a recording: it plays from anywhere */
    }
    return NULL;
}

int radio_station_ok(int st) { return st >= 0 && st < RS_COUNT && !station_why(st); }

int radio_calls(int st)
{
    switch (st) {
    case RS_TOWER: return T_N;
    case RS_WING: return G.ac.type == PLANE_AH64 ? GO_COUNT : W_N;
    case RS_AWACS: return A_N;
    case RS_MISSION: return M_N;
    case RS_FLIGHTS: return F_N;
    case RS_ATIS: return ATIS_N;
    }
    return 0;
}

const char *radio_call_name(int st, int i)
{
    if (i < 0 || i >= radio_calls(st)) return "";
    switch (st) {
    case RS_TOWER:
        if (i == T_INBOUND && guided_row()) return guided_row() == 2 ? "Stop the guided approach" : "Request guided approach";
        return T_NAMES[i];
    case RS_WING: return G.ac.type == PLANE_AH64 ? gunner_order_name(i) : W_NAMES[i];
    case RS_AWACS: return A_NAMES[i];
    case RS_MISSION: return M_NAMES[i];
    case RS_FLIGHTS: return F_NAMES[i];
    case RS_ATIS: return ATIS_NAMES[i];
    }
    return "";
}

int radio_call_ok(int st, int i, const char **why)
{
    const char *w = NULL;
    const Aircraft *a = &G.ac;
    Airport ap;
    if (i < 0 || i >= radio_calls(st)) w = "";
    else if ((w = station_why(st))) {}
    else if (st == RS_TOWER) {
        tower_airport(&ap);
        switch (i) {
        case T_START: if (!a->on_ground) w = "Only on the ground"; else if (engines_running(a)) w = "Your engines are running"; break;
        case T_TAXI: if (!a->on_ground) w = "Only on the ground"; else if (!engines_running(a)) w = "Start an engine first"; else if (on_runway(a, &ap)) w = "You are on the runway"; break;
        case T_TAKEOFF: if (!a->on_ground) w = "Only on the ground"; else if (!engines_running(a)) w = "Start an engine first"; break;
        case T_INBOUND: if (a->on_ground) w = "Only in the air"; break;
        case T_EMERG: if (a->on_ground) w = "Only in the air"; else if (!in_trouble(a)) w = "When you are hit or lose an engine"; break;
        }
    } else if (st == RS_WING && G.ac.type == PLANE_AH64) {
        gunner_order_ok(i, &w);
    } else if (st == RS_WING) {
        int s = weapons_wing_state();
        if (i == W_ATTACK && weapons_lock() < 0) w = "Lock a target with the pod first";
        if (i == W_REJOIN && s != WG_ATTACK) w = "Already on your wing";
    } else if (st == RS_AWACS) {
        if (i == A_TARGET && !mission_on()) w = "Not on a mission";
        if (i == A_TANKER && a->on_ground) w = "Only in the air";
        if (i == A_STRIP && !fob_on()) w = "Anvil Strip is closed";
    } else if (st == RS_MISSION) {
        if (i == M_AGAIN && !campaign_last_caller()) w = "Nothing to repeat yet";
        if (i == M_NEXT && !campaign_prompt()) w = "Nothing new";
    } else if (st == RS_FLIGHTS) {
        if (i == F_COVER && a->on_ground) w = "Only in the air";
        if (i == F_COVER && flyers_cover_left() > 0) w = "Lion flight is already with you";
    }
    if (why) *why = w;
    return w == NULL;
}

static void tower_call(int i)
{
    Airport ap;
    if (!tower_airport(&ap)) return;
    char tw[24], line[120], wind[24];
    tower_name(&ap, tw, sizeof tw);
    radio_wind_words(&ap, wind, sizeof wind);
    int rw = runway_number(&ap);
    switch (i) {
    case T_START:
        snprintf(line, sizeof line, "%s, Warthog 1, request start-up.", tw);
        campaign_say(ME, line);
        tower_call_start();
        break;
    case T_TAXI:
        snprintf(line, sizeof line, "%s, Warthog 1, ready to taxi.", tw);
        campaign_say(ME, line);
        tower_call_taxi();
        break;
    case T_TAKEOFF:
        snprintf(line, sizeof line, "%s, Warthog 1, ready for take-off.", tw);
        campaign_say(ME, line);
        tower_call_takeoff();
        break;
    case T_INBOUND:
        if (guided_row()) { tower_call_guided(); break; }
        snprintf(line, sizeof line, "%s, Warthog 1, inbound for landing.", tw);
        campaign_say(ME, line);
        tower_call_inbound();
        break;
    case T_EMERG:
        snprintf(line, sizeof line, "Mayday, mayday, Warthog 1 is hit, coming straight in!");
        campaign_say(ME, line);
        answer(1.5f, tw, "Warthog 1, roger your mayday. Runway %02d is yours, %s. Fire crews are standing by.", rw, wind);
        tower_mayday();
        break;
    }
}

static void wing_call(int i)
{
    switch (i) {
    case W_ATTACK:
        campaign_say(ME, "Warthog 2, attack my target.");
        weapons_wing_order(1);    /* Warthog 2 answers on its own */
        break;
    case W_REJOIN:
        campaign_say(ME, "Warthog 2, rejoin on my wing.");
        weapons_wing_order(0);
        break;
    case W_STATUS: {
        campaign_say(ME, "Warthog 2, say status.");
        float hp = weapons_wing_hp();
        int r = weapons_wing_rounds(), k = weapons_wing_kills();
        const char *jet = hp >= 90 ? "jet is fine" : hp >= 50 ? "took a few hits but flying fine" : "badly shot up, still flying";
        if (r <= 0) answer(1.6f, WING, "Winchester, no rounds left, %s. %d kill%s so far.", jet, k, k == 1 ? "" : "s");
        else answer(1.6f, WING, "%d rounds left, %s. %d kill%s so far.", r, jet, k, k == 1 ? "" : "s");
        break;
    }
    }
}

static void awacs_call(int i)
{
    const Aircraft *a = &G.ac;
    char d[24];
    switch (i) {
    case A_PICTURE: {
        campaign_say(ME, "Magic, Warthog 1, request picture.");
        int n = 0, best = -1;
        double bd = 1e18, bp[3] = {0};
        float bv[3] = {0};
        for (int m = 0; m < MAX_MIGS; m++) {
            double p[3];
            float v[3];
            int s = migs_info(m, p, v);
            if (s == 0 || s == 5) continue;   /* off, or leaving */
            n++;
            double dd = world_dist(a->x, a->z, p[0], p[2]);
            if (dd < bd) { bd = dd; best = m; memcpy(bp, p, sizeof bp); memcpy(bv, v, sizeof bv); }
        }
        if (best < 0) { answer(1.8f, MAGIC, "Warthog 1, Magic, picture clean. No bandits."); break; }
        dist_words(bd, d, sizeof d);
        int angels = (int)lround(bp[1] * 3.28084 / 1000.0);
        if (angels < 1) angels = 1;
        /* closing if it moves toward you */
        float dx = (float)(a->x - bp[0]), dz = (float)(a->z - bp[2]);
        const char *how = bv[0] * dx + bv[2] * dz > 0 ? "hot, closing on you" : "cold, moving away";
        if (n > 1) answer(1.8f, MAGIC, "Warthog 1, Magic, %d bandits, nearest bearing %03d, %s, angels %d, %s.", n, bearing_deg(a->x, a->z, bp[0], bp[2]), d, angels, how);
        else answer(1.8f, MAGIC, "Warthog 1, Magic, one bandit, bearing %03d, %s, angels %d, %s.", bearing_deg(a->x, a->z, bp[0], bp[2]), d, angels, how);
        break;
    }
    case A_HOME: {
        campaign_say(ME, "Magic, Warthog 1, vector to home base.");
        Airport ap;
        if (!home_airport(&ap)) { answer(1.8f, MAGIC, "Warthog 1, Magic, unable, no airfield on my scope."); break; }
        dist_words(world_dist(a->x, a->z, ap.x, ap.z), d, sizeof d);
        char nm[32];
        snprintf(nm, sizeof nm, "%s", ap.name);
        answer(1.8f, MAGIC, "Warthog 1, Magic, %s is bearing %03d for %s.", nm, bearing_deg(a->x, a->z, ap.x, ap.z), d);
        break;
    }
    case A_STRIP: {
        campaign_say(ME, "Magic, Warthog 1, vector to the forward strip.");
        Airport ap;
        if (!fob_get(&ap)) { answer(1.8f, MAGIC, "Warthog 1, Magic, negative, %s is closed.", FOB_NAME); break; }
        dist_words(world_dist(a->x, a->z, ap.x, ap.z), d, sizeof d);
        int rw = runway_number(&ap);
        answer(1.8f, MAGIC, "Warthog 1, Magic, %s is bearing %03d for %s. Dirt runway %02d/%02d, %d m.", FOB_NAME,
               bearing_deg(a->x, a->z, ap.x, ap.z), d, rw, (rw + 17) % 36 + 1, (int)ap.len);
        campaign_mark_strip();
        break;
    }
    case A_TARGET:
        campaign_say(ME, "Magic, Warthog 1, vector to the target area.");
        dist_words(world_dist(a->x, a->z, CAMP.m.x, CAMP.m.z), d, sizeof d);
        answer(1.8f, MAGIC, "Warthog 1, Magic, target area grid %s, bearing %03d for %s.", CAMP.m.grid, bearing_deg(a->x, a->z, CAMP.m.x, CAMP.m.z), d);
        break;
    case A_TANKER: {
        campaign_say(ME, "Magic, Warthog 1, request tanker.");
        int r = tanker_call();
        double p[3];
        if (!r || !tanker_info(p, NULL, NULL)) { answer(1.8f, MAGIC, "Warthog 1, Magic, unable, no tanker for you on the ground."); break; }
        dist_words(world_dist(a->x, a->z, p[0], p[2]), d, sizeof d);
        int angels = (int)lround(p[1] * 3.28084 / 1000.0);
        if (angels < 1) angels = 1;
        answer(1.8f, MAGIC, "Warthog 1, Magic, %s is bearing %03d for %s, angels %d. Join on the boom.",
               r == 2 ? "Shell 1 is still up. It" : "Shell 1, a KC-135,", bearing_deg(a->x, a->z, p[0], p[2]), d, angels);
        break;
    }
    }
}

static void mission_call(int i)
{
    const char *who = campaign_last_caller();
    char line[120];
    switch (i) {
    case M_AGAIN:
        snprintf(line, sizeof line, "%.40s, Warthog 1, say again your last.", who ? who : "Control");
        campaign_say(ME, line);
        /* they repeat it in a moment: queue a marker the update turns into their repeat */
        answer(1.5f, "", "%s", "\x01");
        break;
    case M_NEXT: {
        const char *p = campaign_prompt();
        snprintf(line, sizeof line, "%.40s, Warthog 1, what's next?", who ? who : "Control");
        campaign_say(ME, line);
        if (p) answer(1.5f, who ? who : MAGIC, "Warthog 1, %s.", p);
        break;
    }
    }
}

static void atis_call(int i)
{
    char line[60];
    switch (i) {
    case ATIS_INFO:
        snprintf(line, sizeof line, "%s information, request ATIS.", atis_place());
        break;
    case ATIS_RUNWAY: {
        Airport ap;
        int rw = tower_airport(&ap) ? runway_number(&ap) : 8;   /* the strip's runway is 08 */
        snprintf(line, sizeof line, "%s information, runway in use %02d.", atis_place(), rw);
        break;
    }
    default: return;
    }
    campaign_say_voice(ME, line, atis_clip(i));
}

static void flights_call(int i)
{
    const Aircraft *a = &G.ac;
    double px = a->x, pz = a->z;
    if (G.mode == M_WALK) { px = G.walk_x; pz = G.walk_z; }
    char d[24];
    FlyerInfo f;
    switch (i) {
    case F_WHO: {
        campaign_say(ME, "Magic, Warthog 1, who else is up?");
        /* one line each for Lion flight, Nail 21 and Dustoff flight, then the rest */
        char line[120];
        if (flyers_info(FL_LION1, &f)) {
            dist_words(world_dist(px, pz, f.x, f.z), d, sizeof d);
            snprintf(line, sizeof line, "Lion 11, two Hornets, %s, bearing %03d for %s, angels %d.",
                     f.state == FS_COVER ? "covering you" : "on patrol", bearing_deg(px, pz, f.x, f.z), d, (int)lround(f.y * 3.28084 / 1000.0));
            answer(1.8f, MAGIC, "%s", line);
        }
        if (flyers_info(FL_NAIL, &f)) {
            dist_words(world_dist(px, pz, f.x, f.z), d, sizeof d);
            answer(3.4f, MAGIC, "Nail 21, a Bronco spotter over the front, bearing %03d for %s.", bearing_deg(px, pz, f.x, f.z), d);
        }
        if (flyers_info(FL_DUSTOFF1, &f)) {
            dist_words(world_dist(px, pz, f.x, f.z), d, sizeof d);
            const char *what = f.state == FS_GROUND ? (f.at_base ? "on the pads at base" : "down at their landing zone")
                             : f.at_base ? "two Black Hawks heading home" : "two Black Hawks heading to the front";
            answer(5.0f, MAGIC, "Dustoff 1, %s, bearing %03d for %s. Herky 61 and Magic are behind the base.", what, bearing_deg(px, pz, f.x, f.z), d);
        }
        break;
    }
    case F_SPOT: {
        campaign_say(ME, "Nail 21, Warthog 1, find me a target.");
        int k = flyers_spot();
        if (k < 0) { answer(2.0f, "Nail 21", "Warthog 1, Nail 21, nothing moving within 12 km of you. Keep looking."); break; }
        const Target *t = weapons_target(k);
        dist_words(world_dist(px, pz, t->x, t->z), d, sizeof d);
        answer(2.2f, "Nail 21", "Warthog 1, Nail 21, smoke is down! %s at the white smoke, bearing %03d for %s from you. It's marked.",
               weapons_target_name(t->kind), bearing_deg(px, pz, t->x, t->z), d);
        break;
    }
    case F_COVER: {
        campaign_say(ME, "Lion 11, Warthog 1, request cover.");
        int r = flyers_cover();
        if (!r || !flyers_info(FL_LION1, &f)) { answer(1.8f, "Lion 11", "Warthog 1, Lion 11, unable right now."); break; }
        dist_words(world_dist(px, pz, f.x, f.z), d, sizeof d);
        answer(1.8f, "Lion 11", "Warthog 1, Lion 11, two Hornets on the way, %s out. We'll keep the MiGs off you for a few minutes.", d);
        break;
    }
    }
}

int radio_send(int st, int i)
{
    if (!can_use() || !radio_call_ok(st, i, NULL)) return 0;
    switch (st) {
    case RS_TOWER: tower_call(i); break;
    case RS_WING: if (G.ac.type == PLANE_AH64) gunner_order(i); else wing_call(i); break;
    case RS_AWACS: awacs_call(i); break;
    case RS_MISSION: mission_call(i); break;
    case RS_FLIGHTS: flights_call(i); break;
    case RS_ATIS: atis_call(i); break;
    }
    R.open = 0;
    return 1;
}

/* ---- the menu on screen ---- */

static int rows(void) { return R.page < 0 ? RS_COUNT : radio_calls(R.page); }

/* row r (0 nearest the thumb, at the corner button's height and left of it) */
static void row_rect(int r, float *x, float *y)
{
    float hx, hy;
    ui_hub_pos(&hx, &hy);
    float right_low = hx - 46, right_high = SCREEN_W - 10;
    float a = r * (1.5707963f / (MAX_ROWS - 1));
    float xr = right_high - (right_high - right_low) * cosf(a);
    *x = xr - RW;
    *y = hy - r * ROW - RH / 2;
}

int radio_row_pos(int r, float *x, float *y)
{
    if (!R.open || r < 0 || r >= rows()) return 0;
    row_rect(r, x, y);
    *x += RW / 2; *y += RH / 2;
    return 1;
}

int radio_touch(float x, float y)
{
    if (!R.open) return 0;
    if (ui_hub_hit(x, y)) {                              /* the corner button: back, or close */
        audio_play(SND_CLICK, 0.5f, 0.9f);
        if (R.page < 0) R.open = 0;
        else R.page = -1;
        return 1;
    }
    int n = rows();
    for (int r = 0; r < n; r++) {
        float rx, ry;
        row_rect(r, &rx, &ry);
        if (x < rx - 6 || x > rx + RW + 6 || y < ry - 3 || y > ry + RH + 3) continue;
        if (R.page < 0) {
            if (radio_station_ok(r)) { R.page = r; audio_play(SND_CLICK, 0.5f, 1.1f); }
            else audio_play(SND_CLICK, 0.4f, 0.6f);
            return 1;
        }
        if (!radio_send(R.page, r)) audio_play(SND_CLICK, 0.4f, 0.6f);
        return 1;
    }
    float tx, ty;                                        /* the title over the rows: nothing */
    row_rect(n - 1, &tx, &ty);
    if (y > ty - 26 && y < ty && x > tx - 6 && x < tx + RW + 6) return 1;
    return 0;
}

void radio_draw(int cockpit)
{
    if (!R.open) return;
    (void)cockpit;
    int n = rows();
    float tx, ty;
    row_rect(n - 1, &tx, &ty);
    char title[48];
    if (R.page < 0) snprintf(title, sizeof title, "RADIO: who to call?");
    else snprintf(title, sizeof title, "RADIO: %s", radio_station_name(R.page));
    gfx_rect(tx, ty - 26, RW, 22, RGBA(6, 12, 20, 230));
    gfx_text(tx + 12, ty - 23, 15, RGB(120, 210, 255), title);
    for (int r = 0; r < n; r++) {
        float x, y;
        row_rect(r, &x, &y);
        const char *label, *why = NULL;
        int ok;
        if (R.page < 0) {
            label = radio_station_name(r);
            why = station_why(r);
            ok = why == NULL;
        } else {
            label = radio_call_name(R.page, r);
            ok = radio_call_ok(R.page, r, &why);
        }
        gfx_rect(x, y, RW, RH, ok ? RGBA(8, 18, 30, 240) : RGBA(8, 12, 18, 220));
        gfx_frame(x, y, RW, RH, 2, ok ? RGBA(120, 200, 255, 200) : RGBA(120, 140, 160, 90));
        u32 c = ok ? RGB(235, 242, 250) : RGBA(150, 160, 170, 140);
        float ly = why && why[0] ? y + 5 : y + 12;
        gfx_text(x + 14, ly, 16, c, label);
        if (why && why[0]) gfx_text(x + 14, y + 25, 11, RGBA(255, 190, 120, 190), why);
        if (ok && R.page < 0) gfx_text_r(x + RW - 14, y + 12, 16, RGBA(120, 200, 255, 200), ">");
    }
}
