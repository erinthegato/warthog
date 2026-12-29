/* emerg.c - engine fires, hydraulic failures and manual reversion (see emerg.h) */
#include <math.h>
#include <string.h>
#include "emerg.h"
#include "game.h"
#include "panels.h"
#include "weapons.h"
#include "training.h"
#include "audio.h"
#include "replay.h"

static struct {
    float hyd[2];            /* pressure 0..1 */
    int leak[2];             /* pipes holed: the pressure drains away and won't come back */
    int out_said[2];         /* the toast for that system going out was shown */
    int both_said, mr_said;
    float both_t;            /* how long both have been out */
    int fails;               /* things gone wrong this flight */
    int random_done;         /* one failure by itself per flight at most */
    float bell_t;            /* the fire warning tone */
    unsigned rng;
    int primed;              /* the pressures were set from the engines once */
} E = {{0, 0}, {0, 0}, {0, 0}, 0, 0, 0, 0, 0, 0, 0x2545F491u, 0};

static float rnd(void) { E.rng = E.rng * 1664525u + 1013904223u; return (E.rng >> 8) * (1.0f / 16777216.0f); }

void emerg_reset(void)
{
    unsigned r = E.rng;
    memset(&E, 0, sizeof E);
    E.rng = r ? r : 0x2545F491u;
}

float emerg_hyd(int s) { return s >= 0 && s < 2 ? E.hyd[s] : 0; }
int emerg_leaking(int s) { return s >= 0 && s < 2 && E.leak[s]; }
int emerg_failures(void) { return E.fails; }

int emerg_hyd_out(void)
{
    if (!E.primed) return 0;   /* not read from the engines yet (the first frame after a repair) */
    return (E.hyd[0] < 0.3f ? 1 : 0) | (E.hyd[1] < 0.3f ? 2 : 0);
}

void emerg_fail(int kind)
{
    switch (kind) {
    case EM_FIRE_L: case EM_FIRE_R: {
        int e = kind == EM_FIRE_R;
        if (weapons_engine_fire(e)) return;
        weapons_engine_fire_start(e);
        toast(RGB(255, 90, 70), "%s ENGINE FIRE! Pull the %s fire handle (glareshield)", e ? "RIGHT" : "LEFT", e ? "right" : "left");
        break;
    }
    case EM_HYD_L: case EM_HYD_R: {
        int s = kind == EM_HYD_R;
        if (E.leak[s]) return;
        E.leak[s] = 1;
        toast(RGB(255, 170, 70), "%s hydraulic pressure falling: a leak", s ? "Right" : "Left");
        break;
    }
    default: return;
    }
    E.fails++;
}

/* a hit can hole a pipe: likelier the harder the hit and the worse the jet already is */
void emerg_hit(float d)
{
    if (d <= 0 || weapons_damage() < 15) return;
    if (rnd() < fminf(0.6f, d / 30.0f)) {
        int s = rnd() < 0.5f;
        if (E.leak[s]) s = !s;
        if (!E.leak[s]) emerg_fail(s ? EM_HYD_R : EM_HYD_L);
    }
}

const char *emerg_advice(void)
{
    if (weapons_engine_fire(0) && !panels_get(SW_FIRE_L)) return "Left engine fire: pull the left fire handle";
    if (weapons_engine_fire(1) && !panels_get(SW_FIRE_R)) return "Right engine fire: pull the right fire handle";
    int out = emerg_hyd_out();
    if (out == 3 && !panels_get(SW_MRFCS)) return "Both hydraulics out: flip MAN REV (left console)";
    if ((out & 1) && !panels_get(SW_GEAR_EMER) && G.ac.gear < 0.99f && !G.ac.on_ground) return "No left hydraulics: pull EMER by the gear handle to drop the gear";
    return NULL;
}

void emerg_update(Aircraft *a, float dt)
{
    if (a->type != PLANE_A10) return;
    for (int s = 0; s < 2; s++) {
        /* the pump turns with its engine: running, or still spinning fast enough after a stop */
        int pump = a->eng_n[s] >= 0.45f && !E.leak[s];
        float want = pump ? 1.0f : 0.0f;
        if (!E.primed) E.hyd[s] = want;
        else if (E.hyd[s] < want) E.hyd[s] = fminf(want, E.hyd[s] + dt * 0.5f);
        else if (E.hyd[s] > want) E.hyd[s] = fmaxf(want, E.hyd[s] - dt / (E.leak[s] ? 10.0f : 4.0f));
    }
    E.primed = 1;
    int out = emerg_hyd_out();
    int flying = !a->on_ground && !a->crashed && G.mode == M_FLY;
    for (int s = 0; s < 2; s++) {
        int o = out >> s & 1;
        if (o && !E.out_said[s] && flying) {
            E.out_said[s] = 1;
            if (out != 3) toast(RGB(255, 170, 70), s ? "Right hydraulics out: the controls still work on the left system"
                                                     : "Left hydraulics out: no speed brakes or nose steering, weak brakes. Gear: EMER handle");
        }
        if (!o) E.out_said[s] = 0;
    }
    /* both gone: the controls are stuck where they were */
    if (out == 3 && flying) {
        E.both_t += dt;
        if (!E.both_said && !panels_get(SW_MRFCS)) {
            E.both_said = 1;
            toast(RGB(255, 90, 70), "BOTH HYDRAULICS OUT: the controls are stuck! Flip MAN REV (left console)");
            audio_play(SND_CAUTION, 0.6f, 1.25f);
        }
        /* Easy flying flips it for you */
        if (a->assist && E.both_t > 2 && !panels_get(SW_MRFCS)) {
            panels_set(SW_MRFCS, 1);
            toast(RGB(150, 220, 255), "Easy flying switched MAN REV on for you: the controls answer slowly");
        }
    } else { E.both_t = 0; if (out != 3) E.both_said = 0; }
    if (panels_get(SW_MRFCS) && !E.mr_said && flying) {
        E.mr_said = 1;
        toast(RGB(150, 220, 255), "Manual reversion: cables and trim tabs. Gentle moves, plan the landing early");
    }
    if (!panels_get(SW_MRFCS)) E.mr_said = 0;

    /* the fire warning tone, until the handle is pulled */
    int bell = (weapons_engine_fire(0) && !panels_get(SW_FIRE_L)) || (weapons_engine_fire(1) && !panels_get(SW_FIRE_R));
    if (bell && flying) {
        E.bell_t -= dt;
        if (E.bell_t <= 0) { E.bell_t = 1.4f; audio_play(SND_CAUTION, 0.55f, 0.75f); }
    } else E.bell_t = 0;

    /* Settings > Failures: now and then, something breaks by itself (once a flight at most) */
    if (G.set.failures && flying && !E.random_done && !training_active() && a->agl > 150 && !replay_watching()) {
        float per_min = G.set.failures >= 2 ? 1.0f / 15.0f : 1.0f / 120.0f;
        if (rnd() < per_min * dt / 60.0f) {
            E.random_done = 1;
            float r = rnd();
            emerg_fail(r < 0.2f ? EM_FIRE_L : r < 0.4f ? EM_FIRE_R : r < 0.7f ? EM_HYD_L : EM_HYD_R);
        }
    }
}
