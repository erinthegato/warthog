/* gunner.c - the Apache's gunner in the front seat (see gunner.h) */
#include "gunner.h"
#include "game.h"
#include "weapons.h"
#include "radio.h"
#include "audio.h"
#include "scene.h"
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
} GN;

void gunner_reset(void)
{
    memset(&GN, 0, sizeof GN);
    GN.target = -1;
    GN.mode = GN_HOLD;
}

int gunner_mode(void) { return GN.mode; }
int gunner_target(void) { return GN.target; }
int gunner_kills(void) { return GN.kills; }
const char *gunner_mode_name(void) { return GN.mode == GN_FREE ? "FREE" : GN.mode == GN_ENGAGE ? "ENGAGE" : "HOLD"; }

static const char *NAMES[GO_COUNT] = {"Weapons free", "Hold fire", "Engage my target with the gun", "Fire a Hellfire", "Say targets"};
const char *gunner_order_name(int o) { return o >= 0 && o < GO_COUNT ? NAMES[o] : ""; }

static int apache(void) { return G.ac.type == PLANE_AH64; }

/* the target as seen from the helicopter: distance, turret angles, and the clock bearing */
static void bearing(const Target *t, float *dist, float *az, float *el, int *clock)
{
    const Aircraft *a = &G.ac;
    double dx = t->x - a->x, dy = t->y + 1.2 - a->y, dz = t->z - a->z;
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
        /* taking fire */
        int hits = weapons_hits_taken();
        if (hits > GN.last_hits && GN.said_t <= 0) { radio_answer(0.1f, WHO, "We're taking hits! Break, get us low!"); GN.said_t = 5; }
        GN.last_hits = hits;
    }

    /* the turret: on his target, or where your helmet looks, or straight ahead */
    float want_az = 0, want_el = -0.05f, dist = 1e9f;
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
    int may = GN.mode != GN_HOLD && GN.target >= 0 && dist < GUN_RANGE && !a->on_ground && !a->crashed;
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
            GN.burst_t = 1.9f;   /* about 20 rounds */
            GN.shot_at_t = 8;
            weapons_gunner_trigger(1);
        }
    }
    if (weapons_gun_rounds() <= 0 && GN.mode != GN_HOLD && GN.said_t <= 0 && GN.target >= 0) {
        radio_answer(0.2f, WHO, "Gun's dry. Rockets or Hellfires from here.");
        GN.said_t = 30;
    }
}
