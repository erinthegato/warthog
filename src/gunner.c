/* gunner.c - the Apache's gunner in the front seat (see gunner.h) */
#include "gunner.h"
#include "game.h"
#include "weapons.h"
#include "radio.h"
#include "audio.h"
#include "scene.h"
#include "migs.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define WHO "Front seat"
#define SCAN_RANGE 6000.0f      /* he calls enemies this far out */
#define GUN_RANGE 1800.0f       /* and shoots the gun inside this */
#define HF_MIN 500.0f
#define HF_MAX 8000.0f
#define AZ_LIM 1.92f            /* the turret turns 110 degrees each way */
#define EL_UP 0.19f             /* 11 degrees up */
#define EL_DOWN -1.05f          /* 60 degrees down */
#define SLEW 1.4f               /* radians a second */

static struct {
    int mode, target, kills;
    float scan_t, burst_t, pause_t, said_t, safe_said, shot_at_t, hit_t;
    int called[64];             /* targets already called out (by number) */
    int last_hits;
    float az, el;
    int was_alive;
    int air;                    /* the MiG or enemy helicopter his gun is on (migs.c slot), or -1 */
    int air_called[MAX_MIGS];   /* bandits already called out (cleared when the slot empties) */
} GN;

void gunner_reset(void)
{
    memset(&GN, 0, sizeof GN);
    GN.target = -1;
    GN.air = -1;
    GN.mode = GN_HOLD;
}

int gunner_mode(void) { return GN.mode; }
int gunner_target(void) { return GN.target; }
int gunner_kills(void) { return GN.kills; }
const char *gunner_mode_name(void) { return GN.mode == GN_FREE ? "FREE" : GN.mode == GN_ENGAGE ? "ENGAGE" : "HOLD"; }

static const char *NAMES[GO_COUNT] = {"Weapons free", "Hold fire", "Engage my target with the gun", "Fire a Hellfire", "Say targets"};
const char *gunner_order_name(int o) { return o >= 0 && o < GO_COUNT ? NAMES[o] : ""; }

static int apache(void) { return G.ac.type == PLANE_AH64; }

/* a point as seen from the helicopter: distance, turret angles, and the clock bearing */
static void bearing_at(double x, double y, double z, float *dist, float *az, float *el, int *clock)
{
    const Aircraft *a = &G.ac;
    double dx = x - a->x, dy = y - a->y, dz = z - a->z;
    float r = (float)(dx * a->rot[0] + dy * a->rot[1] + dz * a->rot[2]);
    float u = (float)(dx * a->rot[3] + dy * a->rot[4] + dz * a->rot[5]);
    float f = (float)(dx * a->rot[6] + dy * a->rot[7] + dz * a->rot[8]);
    *dist = sqrtf((float)(dx * dx + dy * dy + dz * dz));
    *az = atan2f(r, f);
    *el = atan2f(u, sqrtf(r * r + f * f));
    /* the clock by the ground track: 12 is the nose */
    float h = atan2f(a->rot[6], a->rot[8]);
    float b = atan2f((float)dx, (float)dz) - h;
    while (b < 0) b += 6.2831853f;
    while (b >= 6.2831853f) b -= 6.2831853f;
    int c = (int)floorf(b / 0.5235988f + 0.5f) % 12;
    *clock = c == 0 ? 12 : c;
}

static void bearing(const Target *t, float *dist, float *az, float *el, int *clock)
{
    bearing_at(t->x, t->y + 1.2, t->z, dist, az, el, clock);
}

/* nothing but sky or air between the gunner and a point */
static int clear_to(double x, double y, double z)
{
    const Aircraft *a = &G.ac;
    for (int k = 1; k < 10; k++) {
        double f = k / 10.0;
        double px = a->x + (x - a->x) * f, pz = a->z + (z - a->z) * f, py = a->y + (y - a->y) * f;
        if (scene_ground(px, pz) > py + 1) return 0;
    }
    return 1;
}

static int air_live(int i) { int s = migs_state(i); return s > 0 && s < 6; }   /* flying, even turning for home; not falling */

/* the nearest MiG or enemy helicopter the turret can reach (110 degrees each side, 11 up), or -1 */
static int nearest_air(float range)
{
    int best = -1;
    float bd = range;
    for (int i = 0; i < MAX_MIGS; i++) {
        double p[3];
        if (!air_live(i) || !migs_info(i, p, NULL)) continue;
        float d, az, el; int c;
        bearing_at(p[0], p[1], p[2], &d, &az, &el, &c);
        if (d > bd || fabsf(az) > AZ_LIM || el > EL_UP + 0.03f || el < EL_DOWN) continue;
        if (!clear_to(p[0], p[1], p[2])) continue;
        bd = d; best = i;
    }
    return best;
}

/* can he see it? a few looks at the ground along the way */
static int in_sight(const Target *t)
{
    const Aircraft *a = &G.ac;
    for (int k = 1; k < 10; k++) {
        double f = k / 10.0;
        double x = a->x + (t->x - a->x) * f, z = a->z + (t->z - a->z) * f;
        double y = a->y + (t->y + 1.5 - a->y) * f;
        if (scene_ground(x, z) > y + 1) return 0;
    }
    return 1;
}

static const char *CLOCK[13] = {"", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve"};

static void dist_words(float d, char *out, int n)
{
    if (G.set.units == 0) snprintf(out, n, "%.1f miles", d / 1852.0f);
    else if (d < 1000) snprintf(out, n, "%d metres", (int)(d / 50) * 50);
    else snprintf(out, n, "%.1f kilometres", d / 1000.0f);
}

/* the nearest enemy he can see in the turret's reach, or -1 */
static int nearest(float range, int need_sight)
{
    const Target *list;
    int n = weapons_targets(&list), best = -1;
    float bd = range;
    for (int i = 0; i < n; i++) {
        const Target *t = &list[i];
        if (!t->alive || t->side || t->hidden) continue;
        float d, az, el; int c;
        bearing(t, &d, &az, &el, &c);
        if (d > bd || fabsf(az) > AZ_LIM) continue;
        if (need_sight && !in_sight(t)) continue;
        bd = d; best = i;
    }
    return best;
}

static int target_ok(int i)
{
    const Target *list;
    int n = weapons_targets(&list);
    return i >= 0 && i < n && list[i].alive && !list[i].side && !list[i].hidden;
}

int gunner_order_ok(int o, const char **why)
{
    const char *w = NULL;
    const Aircraft *a = &G.ac;
    if (!apache()) w = "Only the Apache has a gunner";
    else if (a->crashed) w = "";
    else switch (o) {
    case GO_FREE: if (GN.mode == GN_FREE) w = "He is already weapons free"; break;
    case GO_HOLD: if (GN.mode == GN_HOLD) w = "He is already holding fire"; break;
    case GO_ENGAGE: if (!target_ok(weapons_lock()) && nearest(GUN_RANGE * 1.5f, 1) < 0) w = "No target in gun range (1.8 km)"; break;
    case GO_HELLFIRE:
        if (weapons_count(WPN_MAVERICK) == 0) w = "No Hellfires left";
        else if (a->on_ground) w = "Only in the air";
        else if (!target_ok(weapons_lock()) && nearest(HF_MAX, 1) < 0) w = "No target in his sight (8 km)";
        break;
    }
    if (why) *why = w;
    return w == NULL;
}

int gunner_order(int o)
{
    if (!gunner_order_ok(o, NULL)) return 0;
    char dw[32];
    switch (o) {
    case GO_FREE:
        GN.mode = GN_FREE;
        radio_answer(0.6f, WHO, weapons_armed() ? "Weapons free, copy. I'll take anything in gun range." : "Weapons free, copy. Master arm is still safe back there.");
        break;
    case GO_HOLD:
        GN.mode = GN_HOLD;
        weapons_gunner_trigger(0);
        radio_answer(0.6f, WHO, "Holding fire.");
        break;
    case GO_ENGAGE: {
        int t = target_ok(weapons_lock()) ? weapons_lock() : nearest(GUN_RANGE * 1.5f, 1);
        GN.target = t;
        GN.mode = GN_ENGAGE;
        GN.was_alive = 1;
        const Target *list;
        weapons_targets(&list);
        float d, az, el; int c;
        bearing(&list[t], &d, &az, &el, &c);
        dist_words(d, dw, sizeof dw);
        radio_answer(0.6f, WHO, "%s, %s o'clock, %s. Engaging with the gun.%s", weapons_target_name(list[t].kind), CLOCK[c], dw,
                     weapons_armed() ? "" : " Master arm, please.");
        break;
    }
    case GO_HELLFIRE: {
        int t = target_ok(weapons_lock()) ? weapons_lock() : nearest(HF_MAX, 1);
        const Target *list;
        weapons_targets(&list);
        float d, az, el; int c;
        bearing(&list[t], &d, &az, &el, &c);
        if (!weapons_armed()) { radio_answer(0.5f, WHO, "Master arm is safe. Arm it and I'll send one."); return 1; }
        if (d < HF_MIN) { radio_answer(0.5f, WHO, "Too close for a Hellfire. Gun or rockets."); return 1; }
        if (d > HF_MAX) { radio_answer(0.5f, WHO, "Out of range. Get me inside 8 kilometres."); return 1; }
        if (!weapons_fire_hellfire(t)) { radio_answer(0.5f, WHO, "Can't get a shot off."); return 1; }
        weapons_set_lock(t);
        GN.target = t;
        GN.was_alive = 1;
        GN.shot_at_t = 12;
        dist_words(d, dw, sizeof dw);
        radio_answer(0.3f, WHO, "Lasing. Hellfire away, %s, %s.", weapons_target_name(list[t].kind), dw);
        break;
    }
    case GO_REPORT: {
        const Target *list;
        int n = weapons_targets(&list), cnt = 0;
        for (int i = 0; i < n; i++) {
            if (!list[i].alive || list[i].side || list[i].hidden) continue;
            float d, az, el; int c;
            bearing(&list[i], &d, &az, &el, &c);
            if (d < SCAN_RANGE) cnt++;
        }
        int t = nearest(SCAN_RANGE, 0);
        if (t < 0) { radio_answer(0.6f, WHO, "Nothing out front. Hellfires %d, gun %d.", weapons_count(WPN_MAVERICK), weapons_gun_rounds()); break; }
        float d, az, el; int c;
        bearing(&list[t], &d, &az, &el, &c);
        dist_words(d, dw, sizeof dw);
        radio_answer(0.6f, WHO, "%d enemies within 6 kilometres. Nearest a %s, %s o'clock, %s. Hellfires %d, gun %d.",
                     cnt, weapons_target_name(list[t].kind), CLOCK[c], dw, weapons_count(WPN_MAVERICK), weapons_gun_rounds());
        break;
    }
    }
    audio_play(SND_CLICK, 0.4f, 1.2f);
    return 1;
}

void gunner_update(float dt)
{
    if (!apache() || G.mode != M_FLY) { if (apache()) weapons_gunner_trigger(0); return; }
    const Aircraft *a = &G.ac;
    const Target *list;
    int n = weapons_targets(&list);
    GN.said_t -= dt; GN.safe_said -= dt; GN.shot_at_t -= dt;

    /* his target died: was it his? */
    if (GN.target >= 0 && GN.target < n && GN.was_alive && !list[GN.target].alive) {
        if (GN.shot_at_t > 0) { GN.kills++; radio_answer(0.4f, WHO, "Good hits, %s is down.", weapons_target_name(list[GN.target].kind)); }
        GN.target = -1;
        GN.was_alive = 0;
        if (GN.mode == GN_ENGAGE) GN.mode = GN_HOLD;
    }
    if (GN.target >= 0 && !target_ok(GN.target)) GN.target = -1;

    /* look around every second and a half: call out new contacts */
    GN.scan_t -= dt;
    if (GN.scan_t <= 0 && !a->crashed) {
        GN.scan_t = 1.5f;
        int t = nearest(SCAN_RANGE, 1);
        if (t >= 0 && t < 64 && !GN.called[t] && GN.said_t <= 0) {
            GN.called[t] = 1;
            GN.said_t = 4;
            float d, az, el; int c;
            bearing(&list[t], &d, &az, &el, &c);
            char dw[32];
            dist_words(d, dw, sizeof dw);
            radio_answer(0.2f, WHO, "Contact, %s, %s o'clock, %s.", weapons_target_name(list[t].kind), CLOCK[c], dw);
        }
        /* what he watches: your lock, his engage target, or the nearest he can shoot */
        if (GN.mode != GN_ENGAGE) {
            if (target_ok(weapons_lock())) GN.target = weapons_lock();
            else if (t >= 0) GN.target = t;
            else GN.target = -1;
            GN.was_alive = GN.target >= 0;
        }
        /* bandits: he calls each MiG or enemy helicopter once, as soon as it is inside 8 km */
        for (int i = 0; i < MAX_MIGS; i++) {
            double p[3];
            int st = migs_info(i, p, NULL);
            if (st == 0) { GN.air_called[i] = 0; continue; }
            if (GN.air_called[i] || !air_live(i) || GN.said_t > 0) continue;
            float d, az, el; int c;
            bearing_at(p[0], p[1], p[2], &d, &az, &el, &c);
            if (d > 8000) continue;
            GN.air_called[i] = 1;
            GN.said_t = 4;
            char dw[32];
            dist_words(d, dw, sizeof dw);
            if (migs_is_helo(i)) radio_answer(0.1f, WHO, "Enemy helicopter, %s o'clock, %s! I can take him with the gun.", CLOCK[c], dw);
            else radio_answer(0.1f, WHO, "Bandit! MiG, %s o'clock %s, %s. Get us low, behind something!", CLOCK[c], el > 0.15f ? "high" : "level", dw);
            break;
        }
        /* weapons free, a MiG or helicopter in the turret's reach comes first: it can shoot back */
        GN.air = GN.mode == GN_FREE ? nearest_air(GUN_RANGE) : -1;
        /* taking fire */
        int hits = weapons_hits_taken();
        if (hits > GN.last_hits && GN.said_t <= 0) { radio_answer(0.1f, WHO, "We're taking hits! Break, get us low!"); GN.said_t = 5; }
        GN.last_hits = hits;
    }

    /* the turret: on his target, or where your helmet looks, or straight ahead */
    float want_az = 0, want_el = -0.05f, dist = 1e9f;
    if (GN.air >= 0 && !air_live(GN.air)) GN.air = -1;
    if (GN.air >= 0) {
        /* lead it: where it will be when the rounds get there, against our own speed */
        double p[3];
        float v[3];
        migs_info(GN.air, p, v);
        float d0 = (float)sqrt((p[0] - a->x) * (p[0] - a->x) + (p[1] - a->y) * (p[1] - a->y) + (p[2] - a->z) * (p[2] - a->z));
        float tof = d0 / 700.0f;
        int c;
        bearing_at(p[0] + (v[0] - a->vel[0]) * tof, p[1] + (v[1] - a->vel[1]) * tof, p[2] + (v[2] - a->vel[2]) * tof, &dist, &want_az, &want_el, &c);
        want_el += dist * 0.000012f + dist * dist * 0.0000000035f;
        if (fabsf(want_az) > AZ_LIM || want_el > EL_UP + 0.05f) GN.air = -1;   /* the lead is past the turret's stops */
    }
    if (GN.air < 0) {
        want_az = 0; want_el = -0.05f; dist = 1e9f;
        if (GN.target >= 0) {
            int c;
            bearing(&list[GN.target], &dist, &want_az, &want_el, &c);
            /* lead it a little for the rounds' fall: aim higher with distance */
            want_el += dist * 0.000012f + dist * dist * 0.0000000035f;
        } else if (view_in_cockpit()) {
            want_az = G.look_yaw;
            want_el = G.look_pitch;
            if (want_az > AZ_LIM) want_az = AZ_LIM;
            if (want_az < -AZ_LIM) want_az = -AZ_LIM;
        }
    }
    if (a->on_ground) { want_az = 0; want_el = -0.1f; }   /* stowed on the ground */
    if (want_el > EL_UP) want_el = EL_UP;
    if (want_el < EL_DOWN) want_el = EL_DOWN;
    if (want_az > AZ_LIM) want_az = AZ_LIM;
    if (want_az < -AZ_LIM) want_az = -AZ_LIM;
    float da = want_az - GN.az, de = want_el - GN.el, step = SLEW * dt;
    GN.az += da > step ? step : da < -step ? -step : da;
    GN.el += de > step ? step : de < -step ? -step : de;
    weapons_set_turret(GN.az, GN.el);

    /* shooting: in bursts, when he is allowed to and the turret is on */
    int may = GN.mode != GN_HOLD && (GN.target >= 0 || GN.air >= 0) && dist < GUN_RANGE && !a->on_ground && !a->crashed;
    if (may && !weapons_armed()) {
        if (GN.safe_said <= 0) { radio_answer(0.2f, WHO, "I've got a shot but master arm is safe."); GN.safe_said = 10; }
        may = 0;
    }
    int on = may && fabsf(da) < 0.03f && fabsf(de) < 0.03f && weapons_gun_rounds() > 0;
    if (GN.burst_t > 0) {
        GN.burst_t -= dt;
        if (!on || GN.burst_t <= 0) { weapons_gunner_trigger(0); GN.pause_t = 1.2f; GN.burst_t = 0; }
        else weapons_gunner_trigger(1);
    } else {
        GN.pause_t -= dt;
        if (on && GN.pause_t <= 0) {
            GN.burst_t = GN.air >= 0 ? 1.2f : 1.9f;   /* about 20 rounds; shorter at something flying */
            GN.shot_at_t = 8;
            weapons_gunner_trigger(1);
        }
    }
    if (weapons_gun_rounds() <= 0 && GN.mode != GN_HOLD && GN.said_t <= 0 && GN.target >= 0) {
        radio_answer(0.2f, WHO, "Gun's dry. Rockets or Hellfires from here.");
        GN.said_t = 30;
    }
}
