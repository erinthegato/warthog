/* roster.c - your squadron's pilots (see roster.h) */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "roster.h"
#include "noise.h"

#define ROSTER_MAGIC 0x52535452u   /* "RTSR" */
#define ROSTER_VERSION 1

static struct {
    RPilot p[ROSTER_N];
    int pick;
    int rescue[ROSTER_OFFERS];
    int next_name;               /* the next name from the list for a new pilot */
    uint32_t rng;
} R;

/* a callsign and a name for each pilot who can join */
static const struct { const char *name, *call; } POOL[] = {
    {"Dana Reyes", "Hex"},     {"Sam Okafor", "Torch"},   {"Riley Chen", "Mako"},    {"Jordan Hale", "Rook"},
    {"Casey Brandt", "Dozer"}, {"Alex Moreau", "Sparks"}, {"Morgan Ruiz", "Tank"},   {"Taylor Sato", "Ghost"},
    {"Jamie Novak", "Buzz"},   {"Quinn Adler", "Viper"},  {"Robin Kowal", "Scout"},  {"Avery Lund", "Kettle"},
    {"Drew Mensah", "Bolt"},   {"Kim Haddad", "Rocket"},  {"Lee Varga", "Smudge"},   {"Pat Dunn", "Moose"},
};
#define POOL_N ((int)(sizeof POOL / sizeof POOL[0]))

static const char *LEVEL[RL_COUNT] = {"Rookie", "Wingman", "Veteran", "Ace"};
static const int XP_AT[RL_COUNT] = {0, 5, 14, 28};

const char *roster_level_name(int level) { return LEVEL[level < 0 ? 0 : level >= RL_COUNT ? RL_COUNT - 1 : level]; }
int roster_xp_for(int level) { return XP_AT[level < 0 ? 0 : level >= RL_COUNT ? RL_COUNT - 1 : level]; }
int roster_level_for(int xp)
{
    int l = 0;
    while (l + 1 < RL_COUNT && xp >= XP_AT[l + 1]) l++;
    return l;
}

const RPilot *roster_get(int i) { return i >= 0 && i < ROSTER_N && R.p[i].state != RS_EMPTY ? &R.p[i] : NULL; }

int roster_count(int state)
{
    int n = 0;
    for (int i = 0; i < ROSTER_N; i++) n += R.p[i].state == state;
    return n;
}

/* a new pilot in slot i */
static void join(int i, int level)
{
    RPilot *p = &R.p[i];
    memset(p, 0, sizeof *p);
    int k = R.next_name % POOL_N;
    R.next_name++;
    snprintf(p->name, sizeof p->name, "%s", POOL[k].name);
    snprintf(p->call, sizeof p->call, "%s", POOL[k].call);
    p->state = RS_READY;
    p->level = level;
    p->xp = XP_AT[level];
}

/* the best pilot ready to fly, or -1 */
static int best_ready(void)
{
    int b = -1;
    for (int i = 0; i < ROSTER_N; i++)
        if (R.p[i].state == RS_READY && (b < 0 || R.p[i].level > R.p[b].level)) b = i;
    return b;
}

void roster_new(unsigned seed)
{
    memset(&R, 0, sizeof R);
    R.rng = hash32(seed + 0x5157u);
    R.next_name = (int)(R.rng % POOL_N);
    /* a veteran, two wingmen and three rookies */
    static const int LV[6] = {RL_VETERAN, RL_WINGMAN, RL_WINGMAN, RL_ROOKIE, RL_ROOKIE, RL_ROOKIE};
    for (int i = 0; i < 6; i++) join(i, LV[i]);
    R.pick = best_ready();
    roster_clear_rescues();
}

void roster_war_over(void)
{
    for (int i = 0; i < ROSTER_N; i++)
        if (R.p[i].state == RS_REST || R.p[i].state == RS_MISSING || R.p[i].state == RS_CAPTURED) R.p[i].state = RS_READY;
    roster_clear_rescues();
    if (R.pick < 0 || R.p[R.pick].state != RS_READY) R.pick = best_ready();
}

void roster_save(FILE *f)
{
    unsigned head[2] = {ROSTER_MAGIC, ROSTER_VERSION};
    fwrite(head, sizeof head, 1, f);
    fwrite(&R, sizeof R, 1, f);
}

int roster_load(FILE *f)
{
    unsigned head[2] = {0, 0};
    if (fread(head, sizeof head, 1, f) != 1 || head[0] != ROSTER_MAGIC || head[1] != ROSTER_VERSION) return 0;
    if (fread(&R, sizeof R, 1, f) != 1) return 0;
    /* a damaged file: anything the game never writes */
    int any = 0;
    for (int i = 0; i < ROSTER_N; i++) {
        RPilot *p = &R.p[i];
        if (p->state < RS_EMPTY || p->state > RS_CAPTURED) return 0;
        if (p->state == RS_EMPTY) continue;
        any = 1;
        if (!memchr(p->name, 0, sizeof p->name) || !memchr(p->call, 0, sizeof p->call) || !p->call[0]) return 0;
        if (p->level < 0 || p->level >= RL_COUNT || p->xp < 0 || p->xp > 100000) return 0;
        if (p->sorties < 0 || p->kills < 0 || p->downs < 0) return 0;
        if (!isfinite(p->x) || !isfinite(p->z) || fabs(p->x) > 1e8 || fabs(p->z) > 1e8) return 0;
    }
    if (!any) return 0;
    for (int k = 0; k < ROSTER_OFFERS; k++)
        if (R.rescue[k] < -1 || R.rescue[k] >= ROSTER_N || (R.rescue[k] >= 0 && R.p[R.rescue[k]].state != RS_MISSING)) R.rescue[k] = -1;
    if (R.pick < -1 || R.pick >= ROSTER_N || (R.pick >= 0 && R.p[R.pick].state != RS_READY)) R.pick = best_ready();
    if (R.next_name < 0) R.next_name = 0;
    return 1;
}

int roster_pick(void) { return R.pick >= 0 && R.pick < ROSTER_N && R.p[R.pick].state == RS_READY ? R.pick : -1; }

int roster_set_pick(int i)
{
    if (i < 0) { R.pick = -1; return 1; }
    if (i >= ROSTER_N || R.p[i].state != RS_READY) return 0;
    R.pick = i;
    return 1;
}

void roster_cycle(void)
{
    int from = roster_pick();
    for (int k = from + 1; k < ROSTER_N; k++)
        if (R.p[k].state == RS_READY) { R.pick = k; return; }
    if (from >= 0) { R.pick = -1; return; }   /* after the last one: nobody */
    for (int k = 0; k < ROSTER_N; k++)
        if (R.p[k].state == RS_READY) { R.pick = k; return; }
    R.pick = -1;
}

int roster_new_day(int day, char *what, int n)
{
    int ev = 0;
    if (what && n > 0) what[0] = 0;
    for (int i = 0; i < ROSTER_N; i++) {
        RPilot *p = &R.p[i];
        if (p->state == RS_REST && day >= p->day) {
            p->state = RS_READY;
            ev |= RN_BACK;
            if (what) snprintf(what, n, "%s is back on the flying roster", p->call);
        } else if (p->state == RS_MISSING && day > p->day + ROSTER_MISSING_DAYS) {
            p->state = RS_CAPTURED;
            ev |= RN_CAPTURED;
            for (int k = 0; k < ROSTER_OFFERS; k++) if (R.rescue[k] == i) R.rescue[k] = -1;
            if (what) snprintf(what, n, "No rescue came in time: the Pact captured %s", p->call);
        }
    }
    /* fewer than four pilots who can fly soon: a rookie joins (in a free seat, or a captured pilot's) */
    int able = roster_count(RS_READY) + roster_count(RS_REST);
    if (able < 4) {
        int slot = -1;
        for (int i = 0; i < ROSTER_N && slot < 0; i++) if (R.p[i].state == RS_EMPTY) slot = i;
        for (int i = 0; i < ROSTER_N && slot < 0; i++) if (R.p[i].state == RS_CAPTURED) slot = i;
        if (slot >= 0) {
            join(slot, RL_ROOKIE);
            ev |= RN_JOINED;
            if (what) snprintf(what, n, "%s (%s) joined the squadron as a rookie", R.p[slot].call, R.p[slot].name);
        }
    }
    if (R.pick >= 0 && R.p[R.pick].state != RS_READY) R.pick = best_ready();
    return ev;
}

int roster_missing(void)
{
    int b = -1;
    for (int i = 0; i < ROSTER_N; i++)
        if (R.p[i].state == RS_MISSING && (b < 0 || R.p[i].day < R.p[b].day)) b = i;   /* the longest down first */
    return b;
}

void roster_clear_rescues(void) { for (int k = 0; k < ROSTER_OFFERS; k++) R.rescue[k] = -1; }
void roster_set_rescue(int offer, int pilot) { if (offer >= 0 && offer < ROSTER_OFFERS) R.rescue[offer] = pilot; }
int roster_rescue_for(int offer)
{
    if (offer < 0 || offer >= ROSTER_OFFERS) return -1;
    int i = R.rescue[offer];
    return i >= 0 && i < ROSTER_N && R.p[i].state == RS_MISSING ? i : -1;
}

int roster_sortie_xp(int kills, int done, int lost)
{
    if (kills > 4) kills = 4;
    return (lost ? 0 : 2) + kills + (done ? 2 : 0);
}

int roster_sortie(int pilot, int kills, int done, int lost, int rest_days, double x, double z, int day)
{
    if (pilot < 0 || pilot >= ROSTER_N || R.p[pilot].state == RS_EMPTY) return -1;
    RPilot *p = &R.p[pilot];
    int l0 = p->level;
    p->sorties++;
    p->kills += kills;
    p->xp += roster_sortie_xp(kills, done, lost);
    p->level = roster_level_for(p->xp);
    if (lost) {
        p->downs++;
        p->state = RS_MISSING;
        p->day = day;
        p->x = x; p->z = z;
    } else if (rest_days > 0) {
        p->state = RS_REST;
        p->day = day + rest_days;
    }
    if (R.pick == pilot && p->state != RS_READY) R.pick = best_ready();
    return p->level > l0 ? p->level : -1;
}

void roster_rescued(int pilot, int day)
{
    if (pilot < 0 || pilot >= ROSTER_N || R.p[pilot].state != RS_MISSING) return;
    R.p[pilot].state = RS_REST;
    R.p[pilot].day = day + ROSTER_REST_RESCUED;
    for (int k = 0; k < ROSTER_OFFERS; k++) if (R.rescue[k] == pilot) R.rescue[k] = -1;
}

void roster_captured(int pilot)
{
    if (pilot < 0 || pilot >= ROSTER_N || R.p[pilot].state != RS_MISSING) return;
    R.p[pilot].state = RS_CAPTURED;
    for (int k = 0; k < ROSTER_OFFERS; k++) if (R.rescue[k] == pilot) R.rescue[k] = -1;
}

void roster_walked_home(int pilot, int day)
{
    if (pilot < 0 || pilot >= ROSTER_N || R.p[pilot].state != RS_MISSING) return;
    R.p[pilot].state = RS_REST;
    R.p[pilot].day = day + 1;
    for (int k = 0; k < ROSTER_OFFERS; k++) if (R.rescue[k] == pilot) R.rescue[k] = -1;
}

int roster_skill(int pilot) { return pilot >= 0 && pilot < ROSTER_N && R.p[pilot].state != RS_EMPTY ? R.p[pilot].level : RL_WINGMAN; }
