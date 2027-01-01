/* campaign.c - the dynamic campaign: missions, the radio, the front line and the debrief.
 * See campaign.h for how it fits together. The Kessar Pact and every name here are made up. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "campaign.h"
#include "exchange.h"
#include "crew.h"
#include "game.h"
#include "weapons.h"
#include "migs.h"
#include "training.h"
#include "world.h"
#include "audio.h"
#include "radio_voice.h"
#include "r3d.h"
#include "noise.h"
#include "fob.h"
#include "sim.h"
#include "replay.h"
#include "roster.h"
#include "career.h"
#include "war.h"

Campaign CAMP;
#define C CAMP

#define CAMP_MAGIC 0x434d5031u   /* "CMP1" */
#define CAMP_VERSION 9   /* 2: the front in sectors, the pilot record, the wingman setting; 3: time of day and weather; 4: the forward strip;
                            5: the war can end (won or lost); 6: the day you last slept; 7: the squadron; 8: sectors; 9: bases, fields, factories, routes. 1-8 still load */

static const char *TYPE_NAME[MIS_TYPES] = {"Close air support", "Deep strike", "Convoy hunt", "SAM hunt", "Helicopter escort", "Combat rescue", "Airborne spotter",
                                           "Airfield strike", "Factory strike", "Supply line strike"};
static const char *LAB[MIS_TYPES] = {"CAS", "STRIKE", "CONVOY", "SAM", "LZ", "CSAR", "SPOT", "AF", "FAC", "SUP"};
static const char *JTAC = "Hammer (JTAC)", *AWACS = "Magic (AWACS)";

const char *campaign_type_name(int type) { return type >= 0 && type < MIS_TYPES ? TYPE_NAME[type] : ""; }

/* ------------------------------------------------------------------ small helpers */

static uint32_t g_rng = 12345;
static float rnd(void) { g_rng = hash32(g_rng + 0x9e3779b9u); return (g_rng & 0xffffff) / 16777216.0f; }
static float rnd2(void) { return rnd() * 2 - 1; }

const char *campaign_dir_word(float ang)
{
    static const char *w[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    float a = fmodf(ang, 6.2832f);
    if (a < 0) a += 6.2832f;
    return w[(int)floorf(a / 0.7854f + 0.5f) % 8];
}

static void path(char *out, int n) { snprintf(out, n, "%scampaign.bin", plat_data_dir()); }

static int base_airport(Airport *ap)
{
    if (C.base_cell && airport_by_id(C.base_cell, ap)) return 1;
    return world_start_airport(ap);
}

static int clip_ready;   /* audio_init() has run: the radio voice clips can be loaded and played */
static int clip_spoken[CAMP_RADIO];   /* message i has a recorded voice line (no chatter loop under it) */

/* the last call from the people on the mission (not you, Magic or your wingman), for "say again" */
static struct { char who[24]; char text[120]; } last_call;

/* the A-10 flies as Warthog, the Super Hornet as Rhino and the Apache as Gunfighter: every call to
 * you, and your own, uses the callsign of what you fly. Warthog 2 (the A-10 wingman) keeps his. */
static void own_callsign(const char *in, char *out, size_t n)
{
    const char *cs = migs_callsign();
    size_t o = 0;
    while (*in && o + 1 < n) {
        int word = strncmp(in, "Warthog", 7) == 0;   /* only then is in[7] still inside the text */
        char e = word ? in[7] : 0;
        if (word && strncmp(in, "Warthog 2", 9) != 0 &&
            (e == 0 || e == ' ' || e == ',' || e == '.' || e == '!' || e == '?')) {
            for (const char *c = cs; *c && o + 1 < n; c++) out[o++] = *c;
            in += 7;
        } else out[o++] = *in++;
    }
    out[o] = 0;
}

/* the text with your own callsign written as "Warthog 1", which is how the recorded lines are written
 * (the Hornet and Apache say "Rhino 1" and "Gunfighter 1" on the radio box, but use the same clips) */
static void match_callsign(const char *in, char *out, size_t n)
{
    const char *cs = migs_callsign();
    if (strcmp(cs, "Warthog") == 0) { snprintf(out, n, "%s", in); return; }
    size_t cl = strlen(cs), o = 0;
    while (*in && o + 1 < n) {
        int hit = strncmp(in, cs, cl) == 0;
        char e = in[cl];
        if (hit && (e == 0 || e == ' ' || e == ',' || e == '.' || e == '!' || e == '?')) {
            static const char *const w = "Warthog";
            for (const char *c = w; *c && o + 1 < n; c++) out[o++] = *c;
            in += cl;
        } else out[o++] = *in++;
    }
    out[o] = 0;
}

static void radio_line_voice(const char *who_in, const char *text_in, int keep, const char *clip_name)
{
    char who[24], text[128], match[128], clip[64];
    int spoken = 0;
    own_callsign(who_in, who, sizeof who);
    own_callsign(text_in, text, sizeof text);
    match_callsign(text, match, sizeof match);
    for (int i = CAMP_RADIO - 1; i > 0; i--) C.radio[i] = C.radio[i - 1];
    snprintf(C.radio[0].who, sizeof C.radio[0].who, "%s", who);
    snprintf(C.radio[0].text, sizeof C.radio[0].text, "%s", text);
    C.radio[0].t = 14;
    for (int i = CAMP_RADIO - 1; i > 0; i--) clip_spoken[i] = clip_spoken[i - 1];
    clip_spoken[0] = 0;
    audio_play(SND_RADIO_ON, 0.6f, 1.0f);   /* the squelch opens */
    /* the recorded voice line for this message (settings: Radio voices). A message without a
     * recorded line keeps the made-up chatter loop (SND_VOICE_*). */
    if (clip_name && clip_name[0] && clip_ready && G.set.voices) {
        /* a recorded clip chosen by the caller (the ATIS): no matching, the clip is named */
        snprintf(clip, sizeof clip, "%s", clip_name);
        spoken = audio_clip_play(clip, 1.0f);
        clip_spoken[0] = spoken;
    } else if (clip_ready && G.set.voices) {
        RadioParts vp;
        int line = radio_voice(match, &vp);
        if (line >= 0) { radio_voice_play(line, &vp, clip, sizeof clip); spoken = audio_clip_play(clip, 1.0f); }
        clip_spoken[0] = spoken;
    }
    const char *cs = migs_callsign();
    if (keep && C.state != CS_NONE && strncmp(who, "Warthog", 7) != 0 && strncmp(who, cs, strlen(cs)) != 0) {
        snprintf(last_call.who, sizeof last_call.who, "%s", who);
        snprintf(last_call.text, sizeof last_call.text, "%s", text);
    }
}

static void radio_line(const char *who_in, const char *text_in, int keep) { radio_line_voice(who_in, text_in, keep, NULL); }

static void radio(const char *who, const char *fmt, ...)
{
    char text[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    radio_line(who, text, 1);
}

void campaign_say(const char *who, const char *text) { radio_line_voice(who, text, 0, NULL); }
void campaign_say_voice(const char *who, const char *text, const char *clip) { radio_line_voice(who, text, 0, clip); }

void campaign_radio_settle(void) { clip_ready = 1; }   /* audio_init() has run */

int campaign_radio_spoken(int i) { return i >= 0 && i < CAMP_RADIO && clip_spoken[i]; }

/* a message takes about a second for every 16 letters to say, after the squelch opens */
int campaign_talking(void)
{
    float age = 14.0f - C.radio[0].t;
    float len = fminf(5.0f, fmaxf(1.2f, (float)strlen(C.radio[0].text) / 16.0f));
    return C.radio[0].t > 0 && age >= 0.12f && age < len;
}

/* each speaker always has the same radio voice: the tower is steady, the JTAC and the helicopters
 * are quick with the battle behind them, Magic is low and smooth. Anyone else gets one picked from
 * their name, so they sound the same every time too. */
int campaign_voice(const char *who, float *pitch)
{
    static const struct { const char *name; int voice; float pitch; } V[] = {
        {"Warthog 1", SND_VOICE_DEEP, 1.12f}, {"Rhino 1", SND_VOICE_DEEP, 1.12f}, {"Gunfighter 1", SND_VOICE_DEEP, 1.12f},
        {"Magic", SND_VOICE_DEEP, 1.0f},
        {"Hammer", SND_VOICE_URGENT, 1.0f}, {"Lift", SND_VOICE_URGENT, 0.9f},
        {"Jolly", SND_VOICE_URGENT, 0.95f}, {"Saber", SND_VOICE_URGENT, 1.1f},
        {"Warthog 2", SND_VOICE_CALM, 1.15f}, {"Hawg", SND_VOICE_CALM, 1.08f},
        {"Shell", SND_VOICE_CALM, 0.88f}, {"Anvil", SND_VOICE_CALM, 0.94f},
    };
    if (!who) who = "";
    for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++)
        if (strncmp(who, V[i].name, strlen(V[i].name)) == 0) { *pitch = V[i].pitch; return V[i].voice; }
    size_t n = strlen(who);
    if (n >= 5 && strcmp(who + n - 5, "Tower") == 0) { *pitch = 1.0f; return SND_VOICE_CALM; }
    unsigned h = 2166136261u;
    for (const char *c = who; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
    *pitch = 0.9f + (float)(h % 26) / 100.0f;
    return SND_VOICE_CALM + (int)((h >> 8) % 3);
}

const char *campaign_last_caller(void) { return C.state != CS_NONE && last_call.text[0] ? last_call.who : NULL; }

int campaign_say_again(void)
{
    if (!campaign_last_caller()) return 0;
    char t[120];
    snprintf(t, sizeof t, "I say again: %s", last_call.text);
    radio_line(last_call.who, t, 0);
    return 1;
}

const char *campaign_prompt(void) { return C.state != CS_NONE && C.prompt[0] ? C.prompt : NULL; }

static void prompt(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(C.prompt, sizeof C.prompt, fmt, ap);
    va_end(ap);
}

/* a point 'along' km toward the enemy and 'across' km sideways from the base */
static void front_point(double along, double across, double *x, double *z)
{
    Airport ap;
    double bx = 0, bz = 0;
    if (base_airport(&ap)) { bx = ap.x; bz = ap.z; }
    float s = sinf(C.axis), c = cosf(C.axis);
    *x = bx + s * along * 1000 + c * across * 1000;
    *z = bz + c * along * 1000 - s * across * 1000;
}

/* the front's distance from base at 'across' km sideways (between the sectors' middles) */
float campaign_front_at(float across)
{
    float f = (across + (CAMP_SECTORS - 1) * CAMP_SECTOR_KM * 0.5f) / CAMP_SECTOR_KM;
    if (f <= 0) return C.sector[0];
    if (f >= CAMP_SECTORS - 1) return C.sector[CAMP_SECTORS - 1];
    int i = (int)f;
    float u = f - i;
    return C.sector[i] * (1 - u) + C.sector[i + 1] * u;
}
static float front_at_after(float across)
{
    float keep[CAMP_SECTORS];
    memcpy(keep, C.sector, sizeof keep);
    memcpy(C.sector, C.front_after, sizeof keep);
    float r = campaign_front_at(across);
    memcpy(C.sector, keep, sizeof keep);
    return r;
}
static float sector_across(int k) { return (k - (CAMP_SECTORS - 1) * 0.5f) * CAMP_SECTOR_KM; }

/* the Pact headquarters sits CAMP_HQ_KM out toward the enemy, a little to one side. It comes from the
 * base itself, so an old war gets the same one without anything new in its file */
float campaign_hq_across(void)
{
    uint32_t h = hash32((uint32_t)C.base_cell ^ (uint32_t)(C.base_cell >> 32) ^ 0x48513151u);
    return (float)((int)(h % 33u) - 16);   /* -16 .. 16 km */
}
float campaign_hq_to_go(void) { return CAMP_HQ_KM - campaign_front_at(campaign_hq_across()); }
float campaign_base_margin(void) { return campaign_front_at(0) - CAMP_BASE_FALLS; }
int campaign_kills(void)
{
    long long n = 0;
    for (int k = 0; k < 8; k++) n += C.rec.kills[k];
    return n > 100000000 ? 100000000 : (int)n;
}

/* how far sideways (km) a point is from the line from the base toward the enemy */
static float across_of(double x, double z)
{
    Airport ap;
    double bx = 0, bz = 0;
    if (base_airport(&ap)) { bx = ap.x; bz = ap.z; }
    float s = sinf(C.axis), c = cosf(C.axis);
    return (float)((c * (x - bx) - s * (z - bz)) / 1000.0);
}

/* ---- the sectors, and the Pact's attacks where we are weak ---- */
static int sector_at(float across)
{
    int k = (int)floorf(across / CAMP_SECTOR_KM + CAMP_SECTORS * 0.5f);
    return k < 0 ? 0 : k >= CAMP_SECTORS ? CAMP_SECTORS - 1 : k;
}
int campaign_sector_of(const Mission *m) { return sector_at(across_of(m->x, m->z)); }
const char *campaign_sector_name(int k)
{
    static const char *n[CAMP_SECTORS] = {"A", "B", "C", "D", "E", "F", "G", "H", "I"};
    return k >= 0 && k < CAMP_SECTORS ? n[k] : "?";
}
int campaign_attack_soon(void)
{
    if (C.over || C.atk_sector < 0) return 0;
    return C.day >= C.atk_day ? 2 : C.day + 1 == C.atk_day ? 1 : 0;
}
/* missions that fight the armour at the front: these can stop an attack */
static int stops_attack(int type) { return type == MIS_CAS || type == MIS_ESCORT || type == MIS_SPOTTER || type == MIS_CONVOY; }

static void front_mean(void);
/* the Pact picks where to attack: where our line is furthest back, and where you have not flown lately */
static void plan_attack(void)
{
    C.atk_sector = -1;
    if (C.over) return;
    float best = -1e9f;
    for (int k = 1; k < CAMP_SECTORS - 1; k++) {
        int since = C.day - C.flown_day[k];
        float w = (C.front_km - C.sector[k]) * 0.8f + (since > 5 ? 5 : since) + rnd() * 1.5f;
        if (w > best) { best = w; C.atk_sector = k; }
    }
    C.atk_day = C.day + 1 + (rnd() < 0.4f);
    C.atk_power = 5 + rnd() * 3 + (C.day < 20 ? C.day : 20) * 0.1f;
}

/* the attack goes ahead with nobody there to stop it (a day off): the line falls back */
static void attack_unopposed(void)
{
    float lost = 0;
    for (int k = 0; k < CAMP_SECTORS; k++) {
        int d = k - C.atk_sector;
        float f = d == 0 ? 1.0f : (d == 1 || d == -1) ? 0.4f : 0.0f;
        float v = C.sector[k] - C.atk_power * f;
        float floor_km = CAMP_BASE_FALLS + 1.5f;   /* a day off never loses the base by itself */
        float lowest = C.sector[k] < floor_km ? C.sector[k] : floor_km;
        if (v < lowest) v = lowest;
        if (d == 0) lost = C.sector[k] - v;
        C.sector[k] = v;
    }
    front_mean();
    if (lost > 0.05f) toast(RGB(255, 120, 100), "The Pact attacked in sector %s: our line fell back %.1f km", campaign_sector_name(C.atk_sector), lost);
}

static float along_of(double x, double z)
{
    Airport ap;
    double bx = 0, bz = 0;
    if (base_airport(&ap)) { bx = ap.x; bz = ap.z; }
    float s = sinf(C.axis), c = cosf(C.axis);
    return (float)((s * (x - bx) + c * (z - bz)) / 1000.0);
}

static void front_mean(void)
{
    float t = 0;
    for (int k = 0; k < CAMP_SECTORS; k++) t += C.sector[k];
    C.front_km = t / CAMP_SECTORS;
}

/* the way toward the enemy: the direction with the most dry land between 15 and 90 km out */
static float pick_axis(void)
{
    Airport ap;
    if (!base_airport(&ap)) return 0.8f;
    float best = 0, best_a = 0.8f;
    for (int k = 0; k < 12; k++) {
        float a = k * 0.5236f + 0.26f;
        float land = 0;
        for (int d = 15; d <= 90; d += 5)
            for (int s = -2; s <= 2; s++) {
                double x = ap.x + sin(a) * d * 1000 + cos(a) * s * 8000, z = ap.z + cos(a) * d * 1000 - sin(a) * s * 8000;
                land += !world_is_water(x, z);
            }
        land += rnd() * 0.5f;
        if (land > best) { best = land; best_a = a; }
    }
    return best_a;
}

/* ------------------------------------------------------------------ missions */

static int g_offer_sector = -1;   /* make_offer puts the mission in this sector (-1: anywhere) */

static void make_offer(Mission *m, int type)
{
    memset(m, 0, sizeof *m);
    m->type = type;
    double along, across = rnd2() * 24;
    if (type == MIS_STRIKE) across *= 1.3;
    if (g_offer_sector >= 0) across = sector_across(g_offer_sector) + rnd2() * CAMP_SECTOR_KM * 0.35;   /* in the sector asked for */
    float fr = campaign_front_at((float)across);
    switch (type) {
    case MIS_CAS:    along = fr - 0.3; m->loadout = LO_STANDARD; m->threat = 0; m->need = 0; break;
    case MIS_STRIKE: along = fr + 28 + rnd() * 18; m->loadout = LO_DEEP; m->threat = 2; m->need = 3; break;
    case MIS_SAMHUNT: along = fr + 14 + rnd() * 14; m->loadout = LO_TANK; m->threat = 2; m->need = 3; break;
    case MIS_ESCORT: along = fr + 4; m->loadout = LO_ROCKETS; m->threat = 1; m->need = 0; break;
    case MIS_CSAR:   along = fr + 9 + rnd() * 7; m->loadout = LO_STANDARD; m->threat = 1; m->need = 0; break;
    case MIS_SPOTTER: along = fr + 5 + rnd() * 6; m->loadout = LO_ROCKETS; m->threat = 1; m->need = 6; break;
    default:         along = fr + 8 + rnd() * 12; m->loadout = LO_ROCKETS; m->threat = 1; m->need = 6; break;
    }
    front_point(along, across, &m->x, &m->z);
    weapons_find_site(&m->x, &m->z, 3000);
    Airport ap;
    m->axis = C.axis;
    if (base_airport(&ap)) {   /* the enemy side faces back toward the base from where the target really is */
        float b = world_bearing(ap.x, ap.z, m->x, m->z);
        float d = b - C.axis;
        while (d > 3.14159f) d -= 6.28318f;
        while (d < -3.14159f) d += 6.28318f;
        m->axis = C.axis + d * 0.5f;
    }
    m->road = m->axis + 1.5708f + rnd2() * 0.5f;
    /* a made-up map grid: two letters and two numbers */
    int gx = (int)floor(m->x / 10000.0), gz = (int)floor(m->z / 10000.0);
    snprintf(m->grid, sizeof m->grid, "%c%c %02d-%02d", 'K' + (((gx / 10) % 6) + 6) % 6, 'N' + (((gz / 10) % 6) + 6) % 6, ((gx % 100) + 100) % 100, ((gz % 100) + 100) % 100);
}

/* ---- time of day and weather ---- */

const char *campaign_when_name(int w)
{
    static const char *n[WHEN_COUNT] = {"Day", "Dawn", "Dusk", "Night"};
    return w >= 0 && w < WHEN_COUNT ? n[w] : n[0];
}

const char *campaign_sky_name(int k)
{
    static const char *n[SKY_COUNT] = {"Clear", "Cloudy", "Rain", "Fog"};
    return k >= 0 && k < SKY_COUNT ? n[k] : n[0];
}

float campaign_when_hour(int w)
{
    static const float h[WHEN_COUNT] = {11.0f, 6.1f, 18.4f, 22.5f};
    return w >= 0 && w < WHEN_COUNT ? h[w] : h[0];
}

static void pick_conditions(int i)
{
    float r = rnd();
    int w = r < 0.5f ? WHEN_DAY : r < 0.67f ? WHEN_DAWN : r < 0.84f ? WHEN_DUSK : WHEN_NIGHT;
    r = rnd();
    int k = r < 0.45f ? SKY_CLEAR : r < 0.7f ? SKY_CLOUDY : r < 0.85f ? SKY_RAIN : SKY_FOG;
    if (k == SKY_FOG && w == WHEN_DUSK) k = SKY_CLOUDY;   /* fog lies in the morning and at night */
    C.offer_when[i] = (unsigned char)w;
    C.offer_sky[i] = (unsigned char)k;
}

void campaign_set_conditions(int i, int when, int sky)
{
    if (i < 0 || i >= CAMP_OFFERS || when < 0 || when >= WHEN_COUNT || sky < 0 || sky >= SKY_COUNT) return;
    C.offer_when[i] = (unsigned char)when;
    C.offer_sky[i] = (unsigned char)sky;
}

/* the weather the sky shows: the sortie's while one is on, else the Settings one */
int campaign_weather(int setting)
{
    static const int wx[SKY_COUNT] = {WX_CLEAR, WX_CLOUDY, WX_RAIN, WX_FOG};
    if (C.state == CS_NONE) return setting;
    return wx[C.m_sky >= 0 && C.m_sky < SKY_COUNT ? C.m_sky : 0];
}

/* the sortie takes off at its time of day (the next one coming), in its weather */
static void apply_conditions(void)
{
    G.env.mode = campaign_weather(G.set.weather);
    double day = floor(G.env.time / 86400.0);
    double now = G.env.time - day * 86400.0, want = campaign_when_hour(C.m_when) * 3600.0;
    if (C.m_when == WHEN_DAY && now > 8.5 * 3600 && now < 15.5 * 3600) return;   /* already daytime: go now */
    if (want <= now) day += 1;
    G.env.time = day * 86400.0 + want;
}

static void make_offers(void)
{
    g_rng = hash32((uint32_t)G.seed * 31u + (uint32_t)C.sorties * 977u + 7u + (C.focus >= 0 ? (uint32_t)(C.focus + 1) * 7919u : 0u));
    /* close air support is always on; the other two are picked from the rest */
    int a = MIS_STRIKE + (int)(rnd() * (MIS_RANDOM - 1)) % (MIS_RANDOM - 1);
    int b = MIS_STRIKE + (int)(rnd() * (MIS_RANDOM - 2)) % (MIS_RANDOM - 2);
    if (b >= a) b++;
    /* the close air support goes where the Pact attacks next, once it is near; the rest where you asked */
    g_offer_sector = campaign_attack_soon() ? C.atk_sector : C.focus;
    make_offer(&C.offer[0], MIS_CAS);
    g_offer_sector = C.focus;
    make_offer(&C.offer[1], a < b ? a : b);
    make_offer(&C.offer[2], a < b ? b : a);
    g_offer_sector = -1;
    for (int i = 0; i < CAMP_OFFERS; i++) pick_conditions(i);
    if (C.sorties == 0) { C.offer_when[0] = WHEN_DAY; C.offer_sky[0] = SKY_CLEAR; }   /* the first sortie of the war: easy */
    /* one of your squadron is down behind the lines: a combat rescue for them takes the last slot */
    roster_clear_rescues();
    for (int tries = 0; tries < ROSTER_N; tries++) {
        int w = roster_missing();
        if (w < 0) break;
        const RPilot *rp = roster_get(w);
        if (along_of(rp->x, rp->z) < campaign_front_at(across_of(rp->x, rp->z)) - 1) {
            /* the front has moved past them: they walk back to our lines */
            roster_walked_home(w, C.day);
            toast(RGB(140, 240, 160), "%s walked back to our lines and is resting", rp->call);
            continue;
        }
        int slot = CAMP_OFFERS - 1;
        make_offer(&C.offer[slot], MIS_CSAR);
        double x = rp->x, z = rp->z;
        weapons_find_site(&x, &z, 2000);
        C.offer[slot].x = x; C.offer[slot].z = z;
        int gx = (int)floor(x / 10000.0), gz = (int)floor(z / 10000.0);
        snprintf(C.offer[slot].grid, sizeof C.offer[slot].grid, "%c%c %02d-%02d", 'K' + (((gx / 10) % 6) + 6) % 6, 'N' + (((gz / 10) % 6) + 6) % 6,
                 ((gx % 100) + 100) % 100, ((gz % 100) + 100) % 100);
        roster_set_rescue(slot, w);
        break;
    }
}

void campaign_set_focus(int k)
{
    if (k < -1 || k >= CAMP_SECTORS || C.over) return;
    C.focus = k;
    make_offers();
    campaign_save();
}

int campaign_offer_index(const Mission *m)
{
    for (int i = 0; i < CAMP_OFFERS; i++) if (m == &C.offer[i]) return i;
    return -1;
}

/* who is down on a combat rescue: one of your squadron, or Saber 2 from another squadron */
const char *campaign_downed_name(const Mission *m)
{
    int who = m == &C.m ? C.rescue_who : roster_rescue_for(campaign_offer_index(m));
    const RPilot *rp = roster_get(who);
    return rp ? rp->call : "Saber 2";
}

void campaign_set_offer(int i, int type)
{
    if (i >= 0 && i < CAMP_OFFERS && type >= 0 && type < MIS_TYPES) {
        make_offer(&C.offer[i], type);
        C.offer_when[i] = WHEN_DAY;
        C.offer_sky[i] = SKY_CLEAR;
    }
}

int campaign_brief(const Mission *m, char out[][96], int max)
{
    int n = 0;
    Airport ap;
    char dist[24] = "";
    if (base_airport(&ap)) {
        double d = world_dist(ap.x, ap.z, m->x, m->z);
        int deg = (int)lroundf(world_bearing(ap.x, ap.z, m->x, m->z) * 57.29578f) % 360;
        if (G.set.units == 0) snprintf(dist, sizeof dist, "%03d, %d NM", deg ? deg : 360, (int)(d / 1852 + 0.5));
        else snprintf(dist, sizeof dist, "%03d, %d km", deg ? deg : 360, (int)(d / 1000 + 0.5));
    }
    #define L(...) do { if (n < max) snprintf(out[n++], 96, __VA_ARGS__); } while (0)
    switch (m->type) {
    case MIS_CAS:
        L("Our tanks are fighting Pact armour at grid %s.", m->grid);
        L("Heading %s from base.", dist);
        L("The JTAC, callsign Hammer, talks you on by radio.");
        L("Friendlies: green smoke, orange roof panels.");
        L("Hammer marks the enemy with red smoke.");
        L("Threat light. Destroy the tanks and the AA gun.");
        break;
    case MIS_STRIKE:
        L("Three Pact command bunkers at grid %s,", m->grid);
        L("deep behind the front. Heading %s.", dist);
        L("Take the fuel tanks: it is a long way.");
        L("Bombs work best on bunkers.");
        L("Threat heavy: two AA guns guard them.");
        L("Destroy all three bunkers, then come home.");
        break;
    case MIS_SAMHUNT:
        L("A Pact SAM site at grid %s is shooting", m->grid);
        L("down our planes. Heading %s.", dist);
        L("Three launchers, an AA gun and a missile team.");
        L("Its radar can't see you below 100 m (330 ft).");
        L("Fly in low, pop up to fire Mavericks, go low.");
        L("Threat heavy. Destroy all three launchers.");
        break;
    case MIS_ESCORT:
        L("Two transport helicopters, Lift 1 and Lift 2,");
        L("carry troops to a landing zone at grid %s.", m->grid);
        L("Heading %s. Meet them behind our lines.", dist);
        L("Missile teams and an AA gun guard the LZ.");
        L("Kill them before the helicopters get there.");
        L("Lose both helicopters and the mission fails.");
        break;
    case MIS_CSAR:
        if (strcmp(campaign_downed_name(m), "Saber 2") != 0) L("%s from your squadron was shot down", campaign_downed_name(m));
        else L("Saber 2, one of our pilots, was shot down");
        L("at grid %s. Heading %s.", m->grid, dist);
        L("Pact trucks are hunting the pilot. Get there fast.");
        L("Orange smoke marks where the pilot is hiding.");
        L("Clear the area so Jolly 1 can land.");
        L("If the Pact get there first, the mission fails.");
        break;
    case MIS_SPOTTER:
        L("You are the airborne spotter today. Pact");
        L("armour is hiding near grid %s.", m->grid);
        L("Heading %s. Find it and mark it", dist);
        L("with a rocket: Hawg flight bombs your mark.");
        L("Our troops are at the green smoke. Never");
        L("mark near them. Destroy at least six.");
        break;
    case MIS_AIRFIELD:
        L("A Pact airfield at grid %s, its MiGs", m->grid);
        L("and defences. Heading %s.", dist);
        L("Hit the runway, the parked aircraft and the AA guns.");
        L("Every good strike damages the field. Enough");
        L("damage and it is captured for our side.");
        L("Then it becomes a friendly base you can use.");
        break;
    case MIS_FACTORY:
        L("A Pact tank factory at grid %s.", m->grid);
        L("Heading %s.", dist);
        L("It builds tanks for the front every day.");
        L("Destroy the halls and the AA gun to stop it.");
        L("A destroyed factory makes no more tanks.");
        L("Threat medium. Bombs work best on the halls.");
        break;
    case MIS_SUPPLY:
        L("A Pact supply convoy on a route at grid %s.", m->grid);
        L("Heading %s.", dist);
        L("It carries fuel, ammo or tanks to the front.");
        L("Destroy at least six vehicles to cut the route.");
        L("A cut route stops what it carries for a few days.");
        L("You can also sabotage a route from the ground.");
        break;
    default:
        L("A Pact supply convoy on a road at grid %s.", m->grid);
        L("Heading %s from base.", dist);
        L("Eight vehicles, two of them AA guns.");
        L("Rockets and the gun are good for trucks.");
        L("Threat medium. Destroy at least six.");
        break;
    }
    {
        int i = (int)(m - C.offer), w = C.m_when, k = C.m_sky;
        if (i >= 0 && i < CAMP_OFFERS) { w = C.offer_when[i]; k = C.offer_sky[i]; }
        if (k == SKY_FOG) L("Fog: their gunners see you late. Use the pod to find them.");
        else if (w == WHEN_NIGHT) L("Night: tap NVG to see the ground.");
        else if (k == SKY_RAIN) L("Rain: low cloud and a wet runway. Brake early.");
        else if (w == WHEN_DUSK) L("Dusk: it gets dark while you fly. NVG helps.");
        else if (w == WHEN_DAWN) L("Dawn: the sun comes up while you fly.");
    }
    L("Suggested loadout: %s", loadout_name(m->loadout));
    #undef L
    return n;
}

/* put the mission's units on the ground */
static void spawn(const Mission *m)
{
    weapons_clear_group(1);
    weapons_clear_smoke();
    float s = sinf(m->axis), c = cosf(m->axis);     /* toward the enemy */
    float rs = c, rc = -s;                          /* to the right of that */
    #define AT(f, r, X, Z) do { X = m->x + s * (f) + rs * (r); Z = m->z + c * (f) + rc * (r); } while (0)
    double x, z;
    int k;
    switch (m->type) {
    case MIS_CAS:
        /* friendlies 300 m on our side of the middle, facing the enemy */
        for (int i = 0; i < 4; i++) {
            AT(-300 - (i & 1) * 30, (i - 1.5f) * 45, x, z);
            weapons_add_target_ex(i < 3 ? TGT_TANK : TGT_TRUCK, x, z, m->axis + rnd2() * 0.2f, 1, 1);
        }
        AT(-300, 0, x, z);
        weapons_smoke(x, z, SMOKE_GREEN, 900);
        /* the enemy 500..800 m beyond, facing back */
        {
            float off = 500 + rnd() * 300, side = rnd2() * 150;
            static const int kinds[6] = {TGT_TANK, TGT_TANK, TGT_TANK, TGT_AAA, TGT_TRUCK, TGT_TRUCK};
            for (int i = 0; i < 6; i++) {
                AT(off + (i % 3) * 40 + rnd2() * 15, side + (i - 2.5f) * 50, x, z);
                weapons_add_target_ex(kinds[i], x, z, m->axis + 3.14159f + rnd2() * 0.3f, 0, 1);
            }
        }
        C.enemies = 6; C.friendlies = 4;
        break;
    case MIS_STRIKE:
        for (int i = 0; i < 3; i++) {
            AT(rnd2() * 40, (i - 1) * 130, x, z);
            k = weapons_add_target_ex(TGT_BUNKER, x, z, m->axis + 3.14159f, 0, 1);
            if (k >= 0) weapons_target(k)->marked = 1;   /* the intelligence people know where these are */
        }
        AT(260, 120, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(-240, -150, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis, 0, 1);
        AT(60, -260, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road, 0, 1);
        AT(-70, 250, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road, 0, 1);
        AT(-150, 40, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        C.enemies = 8; C.friendlies = 0;
        break;
    case MIS_SAMHUNT:
        for (int i = 0; i < 3; i++) {   /* the launchers in a triangle round the radar trucks */
            float a = m->axis + i * 2.094f;
            weapons_add_target_ex(TGT_SAM, m->x + sinf(a) * 260, m->z + cosf(a) * 260, a, 0, 1);
        }
        AT(0, 0, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road, 0, 1);
        AT(30, 20, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road + 0.4f, 0, 1);
        AT(-120, 60, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(-420, -90, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        C.enemies = 7; C.friendlies = 0;
        break;
    case MIS_ESCORT: {
        /* the helicopters wait 14 km back; the LZ is the mission's middle */
        double hx, hz, wx[3], wz[3];
        AT(-14000, 0, C.hx, C.hz);
        static const char *names[2] = {"Lift 1", "Lift 2"};
        for (int i = 0; i < 2; i++) {
            float side = i * 70.0f;
            AT(-14000 - i * 60, side, hx, hz);
            AT(-5000 - i * 60, side, wx[0], wz[0]);   /* hold here while the LZ is hot */
            AT(-i * 40, side * 0.8f, wx[1], wz[1]);    /* the LZ */
            AT(-9000, side, wx[2], wz[2]);            /* home */
            k = weapons_add_helo(names[i], hx, hz, m->axis);
            weapons_helo_route(k, wx, wz, 3, 1, 0, 20);
        }
        C.helos_total = 2;
        /* a missile team on the way in, more guarding the LZ */
        AT(-8200, 380, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        AT(-600, 320, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        AT(500, -250, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(320, 100, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road, 0, 1);
        AT(360, 150, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->road, 0, 1);
        AT(450, -80, x, z); weapons_add_target_ex(TGT_TANK, x, z, m->axis + 3.14159f, 0, 1);
        C.enemies = 6; C.friendlies = 0;
        break;
    }
    case MIS_CSAR: {
        C.pilot = weapons_add_target_ex(TGT_PILOT, m->x, m->z, m->axis + 3.14159f, 1, 1);
        /* the hunters come from the enemy side; they start moving once you are on the way */
        static const int hk[3] = {TGT_TRUCK, TGT_TRUCK, TGT_TANK};
        for (int i = 0; i < 3; i++) {
            AT(2200 + i * 200, (i - 1) * 320.0f, x, z);
            k = weapons_add_target_ex(hk[i], x, z, m->axis + 3.14159f, 0, 1);
            if (k < 0) continue;
            Target *t = weapons_target(k);
            t->seek = 1; t->speed = 0;
            t->goal_x = m->x + rnd2() * 15; t->goal_z = m->z + rnd2() * 15;
        }
        AT(900, 500, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(1300, -350, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        C.enemies = 5; C.friendlies = 1;
        /* the rescue helicopter waits behind our lines */
        double wx[3], wz[3];
        AT(-16000, 0, C.hx, C.hz);
        AT(-2500, 0, wx[0], wz[0]);
        AT(-30, 20, wx[1], wz[1]);
        AT(-16000, 0, wx[2], wz[2]);
        k = weapons_add_helo("Jolly 1", C.hx, C.hz, m->axis);
        weapons_helo_route(k, wx, wz, 3, 1, 0, 15);
        C.helos_total = 1;
        break;
    }
    case MIS_SPOTTER: {
        /* two groups of armour hiding past the marker, guarded by an AA gun and a missile team */
        static const int ka[6] = {TGT_TANK, TGT_TANK, TGT_TANK, TGT_TANK, TGT_TANK, TGT_TRUCK};
        float side = rnd() < 0.5f ? -1.0f : 1.0f;
        for (int g = 0; g < 2; g++) {
            double gf = g ? 700 + rnd() * 200 : 250 + rnd() * 200;
            double gr = (g ? 420 : -480) * side + rnd2() * 120;
            for (int i = 0; i < 3; i++) {
                AT(gf + (i - 1) * 22 + rnd2() * 6, gr + (i - 1) * 26 + rnd2() * 6, x, z);
                weapons_add_target_ex(ka[g * 3 + i], x, z, m->axis + 3.14159f + rnd2() * 0.4f, 0, 1);
            }
        }
        AT(480, -40 * side, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(950, 160 * side, x, z); weapons_add_target_ex(TGT_MANPADS, x, z, m->axis + 3.14159f, 0, 1);
        /* our troops behind the green smoke */
        for (int i = 0; i < 2; i++) {
            AT(-1100 - i * 25, (i - 0.5f) * 50, x, z);
            weapons_add_target_ex(TGT_TANK, x, z, m->axis + rnd2() * 0.2f, 1, 1);
        }
        AT(-1080, 0, x, z); weapons_smoke(x, z, SMOKE_GREEN, 1800);
        C.enemies = 8; C.friendlies = 2;
        C.runs_left = 3;
        break;
    }
    case MIS_AIRFIELD: {
        /* the runway ends, parked aircraft and defences round the airfield's middle */
        AT(-140, 0, x, z); weapons_add_target_ex(TGT_BUNKER, x, z, m->axis, 0, 1);
        AT(140, 0, x, z); weapons_add_target_ex(TGT_BUNKER, x, z, m->axis, 0, 1);
        AT(40, 170, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->axis + 1.5708f, 0, 1);
        AT(-40, -170, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->axis + 1.5708f, 0, 1);
        AT(170, 110, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(-170, -110, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        C.enemies = 6; C.friendlies = 0;
        break;
    }
    case MIS_FACTORY: {
        AT(-70, 0, x, z); weapons_add_target_ex(TGT_BUNKER, x, z, m->axis, 0, 1);
        AT(70, 0, x, z); weapons_add_target_ex(TGT_BUNKER, x, z, m->axis, 0, 1);
        AT(150, 90, x, z); weapons_add_target_ex(TGT_AAA, x, z, m->axis + 3.14159f, 0, 1);
        AT(-120, -100, x, z); weapons_add_target_ex(TGT_TRUCK, x, z, m->axis, 0, 1);
        C.enemies = 4; C.friendlies = 0;
        break;
    }
    case MIS_SUPPLY: {
        /* a convoy on the route, moving up and down 2 km of it */
        float rs2 = sinf(m->road), rc2 = cosf(m->road);
        for (int i = 0; i < 8; i++) {
            int kind = (i == 2 || i == 6) ? TGT_AAA : TGT_TRUCK;
            double s0 = i * 45 - 500;
            k = weapons_add_target_ex(kind, m->x + rs2 * s0, m->z + rc2 * s0, m->road, 0, 1);
            if (k < 0) break;
            Target *t = weapons_target(k);
            t->speed = 8;
            t->road_x = m->x; t->road_z = m->z;
            t->road_len = 2000;
            t->road_s = (float)s0;
            t->road_dir = 1;
        }
        C.enemies = 8; C.friendlies = 0;
        break;
    }
    default: {
        /* a column on a straight road; it drives up and down 3 km of it */
        float rs2 = sinf(m->road), rc2 = cosf(m->road);
        for (int i = 0; i < 8; i++) {
            int kind = (i == 2 || i == 6) ? TGT_AAA : TGT_TRUCK;
            double s0 = i * 40 - 600;
            k = weapons_add_target_ex(kind, m->x + rs2 * s0, m->z + rc2 * s0, m->road, 0, 1);
            if (k < 0) break;
            Target *t = weapons_target(k);
            t->speed = 8;
            t->road_x = m->x; t->road_z = m->z;
            t->road_len = 3000;
            t->road_s = (float)s0;
            t->road_dir = 1;
        }
        C.enemies = 8; C.friendlies = 0;
        break;
    }
    }
    #undef AT
}

/* ------------------------------------------------------------------ the forward strip */

/* how far toward the enemy and sideways (km) a point is from the base */
static void base_frame(double x, double z, float *along, float *across)
{
    Airport ap;
    double bx = 0, bz = 0;
    if (base_airport(&ap)) { bx = ap.x; bz = ap.z; }
    float s = sinf(C.axis), c = cosf(C.axis);
    *along = (float)((s * (x - bx) + c * (z - bz)) / 1000.0);
    *across = (float)((c * (x - bx) - s * (z - bz)) / 1000.0);
}

#define STRIP_BEHIND 11.0f    /* km behind the front, where a new strip goes */
#define STRIP_NEAR 6.0f       /* closer to the front than this, and it moves back */
#define STRIP_FAR 18.0f       /* further behind than this, and it moves up */

int campaign_place_strip(int force)
{
    int was = C.strip_on;
    float al, ac;
    if (C.strip_on && !force) {
        base_frame(C.strip_x, C.strip_z, &al, &ac);
        float gap = campaign_front_at(ac) - al;
        if (gap >= STRIP_NEAR && gap <= STRIP_FAR) return 0;
    }
    float want = campaign_front_at(0) - STRIP_BEHIND;
    int ok = 0;
    double x = 0, z = 0;
    float h = 0;
    Airport ap;
    double bx = 0, bz = 0;
    if (base_airport(&ap)) { bx = ap.x; bz = ap.z; }
    if (want >= 12) {
        static const float AC_TRY[5] = {0, 8, -8, 16, -16};
        static const float AL_TRY[3] = {0, 6, -6};
        for (int t = 0; t < 15 && !ok; t++) {
            float da = AC_TRY[t % 5], dl = AL_TRY[t / 5];
            double cx, cz;
            front_point(want + dl, da, &cx, &cz);
            double tx = 0, tz = 0;
            float th = 0;
            if (!fob_find(cx, cz, C.axis, bx, bz, &tx, &tz, &th)) continue;
            base_frame(tx, tz, &al, &ac);
            if (campaign_front_at(ac) - al < STRIP_NEAR - 1) continue;
            int32_t qx, qz;
            world_cell_of(tx, tz, &qx, &qz);
            if (war_cell_used(world_cell_id(qx, qz))) continue;   /* a campaign airfield is in that square */
            x = tx; z = tz; h = th; ok = 1;
        }
    }
    C.strip_on = ok;
    if (ok) { C.strip_x = x; C.strip_z = z; C.strip_hdg = h; }
    fob_set(C.strip_on, C.strip_x, C.strip_z, C.strip_hdg);
    if (C.strip_on && !fob_on()) C.strip_on = 0;
    if (!C.strip_on) return was ? 2 : 0;
    return was ? 1 : 3;
}

void campaign_mark_strip(void) { if (C.state != CS_NONE && fob_on()) C.strip_mark = 1; }

/* what you take on (or swap) while parked at an airfield in the middle of a sortie is not "used"
 * in the debrief: the starting counts move with it */
static int g_track_rounds, g_track[8];
static void stores_track_reset(void)
{
    g_track_rounds = weapons_gun_rounds();
    for (int w = 0; w < WPN_COUNT && w < 8; w++) g_track[w] = weapons_count(w);
}
static void stores_track(void)
{
    Airport ap;
    int parked = game_at_airport(&ap);
    int r = weapons_gun_rounds();
    if (parked) C.rounds0 += r - g_track_rounds;
    g_track_rounds = r;
    for (int w = 0; w < WPN_COUNT && w < 8; w++) {
        int n = weapons_count(w);
        if (parked) C.count0[w] += n - g_track[w];
        g_track[w] = n;
    }
}

/* "bearing 214 for 13 km" to the strip */
static void strip_vector(char *out, int n)
{
    Airport fs;
    if (!fob_get(&fs)) { snprintf(out, n, "nowhere"); return; }
    const Aircraft *a = &G.ac;
    int brg = (int)lroundf(world_bearing(a->x, a->z, fs.x, fs.z) * 57.29578f) % 360;
    int km = (int)lround(world_dist(a->x, a->z, fs.x, fs.z) / 1000.0);
    if (km < 1) km = 1;
    snprintf(out, n, "bearing %03d for %d km", brg, km);
}

/* Magic sends you to the strip when you run out of weapons or fuel; Anvil talks you in, and once
 * you're off again it's back to the job */
static void strip_calls(void)
{
    Aircraft *a = &G.ac;
    if (a->crashed) return;
    Airport ap;
    int parked = game_at_airport(&ap) && fob_is(&ap);
    if (parked && !C.strip_landed) {
        C.strip_landed = 1;
        C.strip_mark = 0;
        C.strip_stops++;
        radio("Anvil", "Warthog 1, Anvil. Welcome to the strip. Fuel and bombs are on the pad, help yourself.");
        prompt("Refuel and load weapons from the pause menu, then take off and finish the job");
    }
    if (C.strip_landed && !a->on_ground && a->agl > 40) {
        C.strip_landed = 0;
        if (C.state == CS_ACTIVE) {
            radio("Anvil", "Warthog 1, Anvil. Good luck out there.");
            prompt("Fly back to the %s marker and finish the job", LAB[C.m.type]);
        }
    }
    if (C.state != CS_ACTIVE || a->on_ground || !fob_on()) return;
    int stores = 0;
    for (int w = 0; w < WPN_COUNT; w++) if (w != WPN_AIM9) stores += weapons_count(w);
    int rounds = weapons_gun_rounds();
    char v[40];
    if (stores > 0 || rounds > 300) C.winch_called = 0;
    if (stores == 0 && rounds < 150 && !C.winch_called) {
        C.winch_called = 1;
        C.strip_mark = 1;
        strip_vector(v, sizeof v);
        radio(AWACS, "Warthog 1, Magic, copy Winchester. %s is open, %s. Land there to rearm.", FOB_NAME, v);
        prompt("Out of weapons: land at %s (%s) to rearm", FOB_NAME, FOB_CODE);
    }
    float fmax = ac_fuel_max(a);
    if (a->fuel > fmax * 0.3f) C.bingo_called = 0;
    if (a->fuel < fmax * 0.18f && !C.bingo_called) {
        C.bingo_called = 1;
        C.strip_mark = 1;
        strip_vector(v, sizeof v);
        radio(AWACS, "Warthog 1, Magic, copy bingo fuel. %s is %s, or call for the tanker.", FOB_NAME, v);
        prompt("Low on fuel: land at %s (%s) or join the tanker", FOB_NAME, FOB_CODE);
    }
}

/* ------------------------------------------------------------------ state */

static void clear_sortie(void)
{
    C.state = CS_NONE;
    last_call.text[0] = 0;
    G.env.mode = G.set.weather;   /* the sortie's weather is over: back to the setting */
    C.airborne = 0;
    C.step = 0; C.step_t = C.quiet_t = 0;
    C.fr_lost = 0;
    C.why[0] = 0;
    C.prompt[0] = 0;
    memset(C.radio, 0, sizeof C.radio);
    C.helos_total = C.helos_lost = 0;
    memset(C.hhits, 0, sizeof C.hhits); memset(C.hlaunch, 0, sizeof C.hlaunch); memset(C.hdown, 0, sizeof C.hdown);
    C.hcall_t = 99;
    C.pilot = -1; C.rescued = 0; C.pilot_taken = 0;
    C.wing_pilot = -1; C.wing_level_up = -1; C.wing_xp = C.wing_rest = 0; C.wing_x = C.wing_z = 0;
    C.runs_left = C.runs_called = C.found = C.bad_marks = 0;
    C.blasts0 = weapons_blasts(); C.mark_t = 99;
    weapons_clear_helos();
    weapons_clear_strike();
    weapons_wing_clear();
    C.wing_called = C.wing_kills = C.wing_lost = C.crashed = 0;
    C.sortie_secs = 0;
    C.winch_called = C.bingo_called = C.strip_mark = C.strip_landed = C.strip_stops = 0;
    C.rank_up = -1; C.medal_new = 0;
    C.war_kind = -1; C.war_id = -1;
    C.end_now = WAR_ON;
    weapons_clear_group(1);
    weapons_clear_smoke();
    weapons_set_area(0, 0, 0, NULL);
}

static void new_war(int keep_squadron)
{
    /* the war that ends goes into the career: its score, sorties and kills */
    if (!G.practice && C.sorties > 0)
        career_bank(C.score, C.over == WAR_WON ? 1 : C.over == WAR_LOST ? -1 : 0, C.sorties, C.rec.flight_secs, campaign_kills());
    memset(&C, 0, sizeof C);
    fob_set(0, 0, 0, 0);   /* the last war's strip goes */
    Airport ap;
    if (world_start_airport(&ap)) C.base_cell = ap.cell;
    g_rng = hash32((uint32_t)G.seed + 4242u);
    C.day = 1;
    C.axis = pick_axis();
    for (int k = 0; k < CAMP_SECTORS; k++) C.sector[k] = 30 + rnd2() * 3;
    front_mean();
    war_new();
    campaign_place_strip(1);
    C.rescue_who = -1;
    C.focus = -1;
    plan_attack();
    if (keep_squadron) roster_war_over();   /* the captured come home */
    else roster_new((uint32_t)G.seed);
    make_offers();
    clear_sortie();
}

void campaign_new(void) { new_war(0); }
void campaign_next_war(void) { new_war(1); }

void campaign_save(void)
{
    if (G.practice) return;   /* Training and Free flight never change the war */
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p);
    FILE *f = save_open(p);
    if (!f) return;
    unsigned head[2] = {CAMP_MAGIC, CAMP_VERSION};
    fwrite(head, sizeof head, 1, f);
    fwrite(&C.day, sizeof C.day, 1, f);
    fwrite(&C.axis, sizeof C.axis, 1, f);
    fwrite(&C.front_km, sizeof C.front_km, 1, f);
    fwrite(&C.sorties, sizeof(int), 3, f);   /* sorties, wins, losses */
    fwrite(&C.score, sizeof C.score, 1, f);
    fwrite(&C.base_cell, sizeof C.base_cell, 1, f);
    fwrite(C.offer, sizeof C.offer, 1, f);
    fwrite(C.sector, sizeof C.sector, 1, f);
    fwrite(&C.rec, sizeof C.rec, 1, f);
    C.wing_off = roster_pick() < 0;   /* older builds read this */
    fwrite(&C.wing_off, sizeof C.wing_off, 1, f);
    fwrite(C.offer_when, sizeof C.offer_when, 1, f);
    fwrite(C.offer_sky, sizeof C.offer_sky, 1, f);
    fwrite(&C.strip_on, sizeof C.strip_on, 1, f);
    fwrite(&C.strip_hdg, sizeof C.strip_hdg, 1, f);
    fwrite(&C.strip_x, sizeof C.strip_x, 1, f);
    fwrite(&C.strip_z, sizeof C.strip_z, 1, f);
    fwrite(&C.over, sizeof C.over, 1, f);
    fwrite(&C.slept_day, sizeof C.slept_day, 1, f);
    roster_save(f);
    fwrite(&C.focus, sizeof C.focus, 1, f);   /* 8: the sectors */
    fwrite(&C.atk_sector, sizeof C.atk_sector, 1, f);
    fwrite(&C.atk_day, sizeof C.atk_day, 1, f);
    fwrite(&C.atk_power, sizeof C.atk_power, 1, f);
    fwrite(C.flown_day, sizeof C.flown_day, 1, f);
    war_save(f);   /* 9: bases, enemy airfields, factories and supply lines */
    save_close(f, p);
}

/* a mission that could only come from a damaged file: a type, loadout or place the game never makes */
static int offer_ok(const Mission *m)
{
    return m->type >= 0 && m->type < MIS_TYPES && m->loadout >= 0 && m->loadout < NUM_LOADOUTS &&
           m->threat >= 0 && m->threat <= 2 && m->need >= 0 && m->need < 100 &&
           isfinite(m->x) && isfinite(m->z) && fabs(m->x) < 1e8 && fabs(m->z) < 1e8 &&
           isfinite(m->axis) && isfinite(m->road) && memchr(m->grid, 0, sizeof m->grid) != NULL;
}

/* checks a war read from campaign.bin. A front or a day that makes no sense means the file is
 * damaged: 0, and a new war starts. Smaller damage (an offer, the pilot record) is repaired. */
static int war_ok(void)
{
    if (C.day < 1 || C.day > 1000000 || !isfinite(C.axis) || fabsf(C.axis) > 100) return 0;
    for (int k = 0; k < CAMP_SECTORS; k++)
        if (!isfinite(C.sector[k]) || C.sector[k] < 11 || C.sector[k] > 81) return 0;
    if (C.sorties < 0) C.sorties = 0;
    if (C.wins < 0) C.wins = 0;
    if (C.losses < 0) C.losses = 0;
    if (C.score < -100000000 || C.score > 100000000) C.score = 0;
    int offers = 1;
    for (int i = 0; i < CAMP_OFFERS; i++) offers &= offer_ok(&C.offer[i]);
    if (!offers) make_offers();
    Pilot *p = &C.rec;
    if (!isfinite(p->flight_secs) || p->flight_secs < 0) p->flight_secs = 0;
    for (int k = 0; k < 8; k++) if (p->kills[k] < 0 || p->kills[k] > 1000000) p->kills[k] = 0;
    p->medals &= (1u << CAMP_MEDALS) - 1;
    C.wing_off = C.wing_off != 0;
    return 1;
}

void campaign_load(void)
{
    char p[256];
    path(p, sizeof p);
    FILE *f = load_open(p);
    unsigned head[2] = {0, 0};
    int ok = 0, strip = 0, squad = 0, secs = 0, warok = 0;
    if (f) {
        ok = fread(head, sizeof head, 1, f) == 1 && head[0] == CAMP_MAGIC && (head[1] >= 1 && head[1] <= CAMP_VERSION) &&
             fread(&C.day, sizeof C.day, 1, f) == 1 && fread(&C.axis, sizeof C.axis, 1, f) == 1 &&
             fread(&C.front_km, sizeof C.front_km, 1, f) == 1 && fread(&C.sorties, sizeof(int), 3, f) == 3 &&
             fread(&C.score, sizeof C.score, 1, f) == 1 && fread(&C.base_cell, sizeof C.base_cell, 1, f) == 1 &&
             fread(C.offer, sizeof C.offer, 1, f) == 1;
        if (ok && head[1] >= 2)
            ok = fread(C.sector, sizeof C.sector, 1, f) == 1 && fread(&C.rec, sizeof C.rec, 1, f) == 1 &&
                 fread(&C.wing_off, sizeof C.wing_off, 1, f) == 1;
        else if (ok) {   /* an older war: a straight front, a new pilot record */
            for (int k = 0; k < CAMP_SECTORS; k++) C.sector[k] = C.front_km;
            memset(&C.rec, 0, sizeof C.rec);
            C.rec.landings = C.sorties;
            C.wing_off = 0;
        }
        int conds = 0;
        if (ok && head[1] >= 3)
            conds = fread(C.offer_when, sizeof C.offer_when, 1, f) == 1 && fread(C.offer_sky, sizeof C.offer_sky, 1, f) == 1;
        for (int i = 0; i < CAMP_OFFERS; i++)
            if (C.offer_when[i] >= WHEN_COUNT || C.offer_sky[i] >= SKY_COUNT) conds = 0;
        if (ok && !conds) {   /* an older war: daylight and clear skies for the missions already offered */
            memset(C.offer_when, WHEN_DAY, sizeof C.offer_when);
            memset(C.offer_sky, SKY_CLEAR, sizeof C.offer_sky);
        }
        strip = ok && conds && head[1] >= 4 && fread(&C.strip_on, sizeof C.strip_on, 1, f) == 1 &&
                fread(&C.strip_hdg, sizeof C.strip_hdg, 1, f) == 1 && fread(&C.strip_x, sizeof C.strip_x, 1, f) == 1 &&
                fread(&C.strip_z, sizeof C.strip_z, 1, f) == 1;
        if (strip && (!isfinite(C.strip_hdg) || !isfinite(C.strip_x) || !isfinite(C.strip_z) || fabs(C.strip_x) > 1e7 ||
                      fabs(C.strip_z) > 1e7 || (C.strip_on != 0 && C.strip_on != 1))) strip = 0;
        /* 5: whether the war is over (older wars are still going on) */
        int over = 0;
        int got_over = strip && head[1] >= 5 && fread(&over, sizeof over, 1, f) == 1 && over >= WAR_ON && over <= WAR_LOST;
        C.over = got_over ? over : WAR_ON;
        /* 6: the day you last slept (older wars: not yet) */
        int slept = 0;
        int got_slept = got_over && head[1] >= 6 && fread(&slept, sizeof slept, 1, f) == 1 && slept >= 0 && slept <= C.day;
        C.slept_day = got_slept ? slept : 0;
        /* 7: the squadron (older wars: a new one, with or without the wingman as before) */
        squad = got_slept && head[1] >= 7 && roster_load(f);
        /* 8: the sector you asked for, and the Pact's next attack (older wars: one is planned now) */
        secs = squad && head[1] >= 8 && fread(&C.focus, sizeof C.focus, 1, f) == 1 && fread(&C.atk_sector, sizeof C.atk_sector, 1, f) == 1 &&
               fread(&C.atk_day, sizeof C.atk_day, 1, f) == 1 && fread(&C.atk_power, sizeof C.atk_power, 1, f) == 1 &&
               fread(C.flown_day, sizeof C.flown_day, 1, f) == 1;
        if (secs && (C.focus < -1 || C.focus >= CAMP_SECTORS || C.atk_sector < -1 || C.atk_sector >= CAMP_SECTORS ||
                     !isfinite(C.atk_power) || C.atk_power < 0 || C.atk_power > 30 || C.atk_day < 0 || C.atk_day > C.day + 5)) secs = 0;
        for (int k = 0; secs && k < CAMP_SECTORS; k++) if (C.flown_day[k] < 0 || C.flown_day[k] > C.day) secs = 0;
        /* 9: the campaign's airbases, airfields, factories and supply routes */
        warok = secs && head[1] >= 9 && war_load(f);
        fclose(f);
    }
    if (!ok) { C.sorties = 0; campaign_new(); return; }   /* a damaged war is not banked */
    C.rescue_who = -1;
    if (!squad) {
        roster_new((uint32_t)G.seed);
        if (C.wing_off) roster_set_pick(-1);
    }
    if (!war_ok()) { C.sorties = 0; campaign_new(); return; }   /* a damaged war is not banked */
    front_mean();
    if (!secs) {
        C.focus = -1;
        memset(C.flown_day, 0, sizeof C.flown_day);
        plan_attack();
    }
    if (!warok) war_new();   /* a war from before the bases, or damaged war data: place them */
    if (strip) fob_set(C.strip_on, C.strip_x, C.strip_z, C.strip_hdg);
    else campaign_place_strip(1);   /* a war from before the strip: put one in */
    clear_sortie();
}

int campaign_sleep(void)
{
    int rest = 0;
    if (!G.practice && !C.over && C.state == CS_NONE) {
        if (C.slept_day == C.day) {   /* slept again without flying: a day off, and ops plans new missions */
            if (C.atk_sector >= 0 && C.day >= C.atk_day) {   /* the Pact attacked today and nobody was there */
                attack_unopposed();
                C.day++;
                plan_attack();
            } else C.day++;
            if (!G.practice) war_advance_day();
            char what[96];
            if (roster_new_day(C.day, what, sizeof what)) toast(RGB(140, 200, 255), "%s", what);
            make_offers();
            rest = 1;
        }
        C.slept_day = C.day;
    }
    return rest;
}

int campaign_at_base(void)
{
    Airport ap;
    if (!game_at_airport(&ap) || fob_is(&ap)) return 0;   /* the strip is never home; all three aircraft fly from the base */
    return war_friendly_base(&ap);   /* the main base, the other friendly bases and captured fields */
}

void campaign_pick(int i)
{
    if (i < 0 || i >= CAMP_OFFERS) return;
    C.m = C.offer[i];
    C.rescue_who = C.m.type == MIS_CSAR ? roster_rescue_for(i) : -1;
    C.m_when = C.offer_when[i];
    C.m_sky = C.offer_sky[i];
    C.war_kind = -1;
    C.war_id = -1;
}

/* choose a strategic target (war.c) for the next sortie: an enemy airfield, a factory or a supply line */
void campaign_pick_target(int kind, int id)
{
    Mission *m = &C.m;
    memset(m, 0, sizeof *m);
    double x = 0, z = 0;
    float ax = C.axis, road;
    if (kind == 0) {
        const WarField *f = war_field(WAR_ENEMY0 + id);
        if (!f || !f->active || !f->enemy) return;
        m->type = MIS_AIRFIELD; x = f->x; z = f->z; ax = f->hdg; m->loadout = LO_DEEP; m->threat = 2; m->need = 6;
    } else if (kind == 1) {
        const WarFactory *wf = war_factory(id);
        if (!wf || !wf->active || wf->destroyed) return;
        m->type = MIS_FACTORY; x = wf->x; z = wf->z; m->loadout = LO_STANDARD; m->threat = 1; m->need = 4;
    } else if (kind == 2) {
        const WarRoute *r = war_route(id);
        if (!r || !war_route_can_strike(id)) return;
        m->type = MIS_SUPPLY; x = r->x; z = r->z; m->loadout = LO_ROCKETS; m->threat = 1; m->need = 6;
    } else return;
    m->x = x; m->z = z; m->axis = ax;
    road = ax + 1.5708f;
    if (kind == 2) { const WarRoute *r = war_route(id); road = r->road; }
    m->road = road;
    int gx = (int)floor(m->x / 10000.0), gz = (int)floor(m->z / 10000.0);
    snprintf(m->grid, sizeof m->grid, "%c%c %02d-%02d", 'K' + (((gx / 10) % 6) + 6) % 6, 'N' + (((gz / 10) % 6) + 6) % 6,
             ((gx % 100) + 100) % 100, ((gz % 100) + 100) % 100);
    C.m_when = WHEN_DAY;
    C.m_sky = SKY_CLEAR;
    C.war_kind = kind;
    C.war_id = id;
    C.rescue_who = -1;
}

void campaign_start(void)
{
    int wk = C.war_kind, wi = C.war_id;
    clear_sortie();
    C.war_kind = wk; C.war_id = wi;
    C.state = CS_ACTIVE;
    apply_conditions();
    C.rounds0 = weapons_gun_rounds();
    weapons_kills_reset();
    migs_kills_reset();
    for (int w = 0; w < WPN_COUNT && w < 8; w++) C.count0[w] = weapons_count(w);
    stores_track_reset();
    g_rng = hash32((uint32_t)G.seed + (uint32_t)C.sorties * 131u + 99u);
    spawn(&C.m);
    {
        /* enemy fighters some days: likelier deep in their country and where the threat is heavy */
        static const float CHANCE[MIS_TYPES] = {[MIS_CAS] = 0.25f, [MIS_STRIKE] = 0.55f, [MIS_CONVOY] = 0.3f, [MIS_SAMHUNT] = 0.45f,
                                                [MIS_ESCORT] = 0.4f, [MIS_CSAR] = 0.45f, [MIS_SPOTTER] = 0.25f};
        float ch = CHANCE[C.m.type] + 0.12f * C.m.threat + game_enemy(-0.1f, 0, 0.12f);
        if (G.ac.type == PLANE_F18) ch += 0.3f;   /* the Hornet is a fighter: the Pact sends MiGs up to meet it more often */
        float roll = rnd(), when = rnd();
        C.mig_at = roll < ch ? 60 + when * 180 : -1;
        C.mig_called = 0;
        /* enemy attack helicopters over the battle: on close-in missions, where the friendlies are */
        static const float HCH[MIS_TYPES] = {[MIS_CAS] = 0.4f, [MIS_CONVOY] = 0.3f, [MIS_ESCORT] = 0.45f, [MIS_CSAR] = 0.4f, [MIS_SPOTTER] = 0.3f};
        float hc = HCH[C.m.type] + 0.1f * C.m.threat + game_enemy(-0.15f, 0, 0.15f);
        /* its own dice, so the rest of the sortie comes out as it did before helicopters were added */
        uint32_t hh = hash32((uint32_t)G.seed + (uint32_t)C.sorties * 977u + 5u);
        float hroll = (hh & 0xffff) / 65536.0f, hwhen = (hh >> 16) / 65536.0f;
        C.ehelo_at = hroll < hc ? 40 + hwhen * 160 : -1;
        C.ehelo_called = 0;
    }
    if (C.m.type == MIS_ESCORT) weapons_set_area(1, C.hx, C.hz, "LIFT");
    else weapons_set_area(1, C.m.x, C.m.z, LAB[C.m.type]);
    C.launch_t = 99;
    C.last_enemies = C.enemies;
    C.last_friendlies = C.friendlies;
    if (C.m.type == MIS_CAS) radio(JTAC, "Hammer standing by. Check in with me when you're close.");
    else if (C.m.type == MIS_STRIKE) radio(AWACS, "Warthog, Magic. Bunkers at grid %s. Expect AA guns. Good hunting.", C.m.grid);
    else if (C.m.type == MIS_SAMHUNT) radio(AWACS, "Warthog, Magic. SAM site active near grid %s. Come in low, under its radar.", C.m.grid);
    else if (C.m.type == MIS_ESCORT) radio("Lift 1", "Warthog, Lift flight. Two helicopters loaded with troops. We go when you're with us.");
    else if (C.m.type == MIS_CSAR) radio(AWACS, "Warthog, Magic. %s is down near grid %s. Jolly 1 is ready to go in.", campaign_downed_name(&C.m), C.m.grid);
    else if (C.m.type == MIS_SPOTTER) radio("Hawg 2", "Warthog, Hawg flight. Three jets with laser bombs, waiting on your marks.");
    else if (C.m.type == MIS_AIRFIELD) radio(AWACS, "Warthog, Magic. Pact airfield at grid %s. Hit the runway, the aircraft and the guns. Expect AA.", C.m.grid);
    else if (C.m.type == MIS_FACTORY) radio(AWACS, "Warthog, Magic. Tank factory at grid %s. Two halls and an AA gun. Destroy them.", C.m.grid);
    else if (C.m.type == MIS_SUPPLY) radio(AWACS, "Warthog, Magic. Supply convoy near grid %s. Destroy six vehicles to cut the route.", C.m.grid);
    else radio(AWACS, "Warthog, Magic. Convoy on the move near grid %s, eight vehicles.", C.m.grid);
    replay_begin();   /* from here the sortie is written down for the replay */
    if (C.m.type == MIS_ESCORT) prompt("Take off and fly to the LIFT marker to meet the helicopters");
    else prompt("Take off and fly to the %s marker on the HUD", LAB[C.m.type]);
    toast(RGB(255, 210, 120), "Sortie: %s at grid %s", TYPE_NAME[C.m.type], C.m.grid);
}

void campaign_abort(void)
{
    replay_end();
    clear_sortie();
    toast(RGB(200, 230, 255), "Sortie called off");
}

int campaign_want_debrief(void)
{
    if (C.state == CS_NONE || !C.airborne) return 0;
    return campaign_at_base() && !G.ac.crashed;
}

/* ------------------------------------------------------------------ flying the sortie */

static void cas_radio(float dt, double dist)
{
    const char *dir = campaign_dir_word(C.m.axis);
    C.step_t += dt;
    switch (C.step) {
    case 0:
        if (dist < 25000) {
            radio(JTAC, "Warthog, Hammer. Troops in contact, we need you overhead now.");
            C.step = 1; C.step_t = 0;
        }
        break;
    case 1:
        if (C.step_t > 6) {
            radio(JTAC, "Friendly armour is marked with green smoke. Orange panels on the roofs.");
            prompt("Look for the green smoke near the CAS marker");
            C.step = 2; C.step_t = 0;
        }
        break;
    case 2:
        if (C.step_t > 6) {
            radio(JTAC, "Enemy tanks are about 600 metres %s of the green smoke.", dir);
            C.step = 3; C.step_t = 0;
        }
        break;
    case 3:
        if (dist < 6000) {
            /* the JTAC's mortar puts red smoke on the enemy */
            const Target *t;
            int n = weapons_targets(&t);
            double ex = 0, ez = 0;
            int ne = 0;
            for (int i = 0; i < n; i++) {
                Target *w = weapons_target(i);
                if (w->group == 1 && w->side == 0 && w->alive) { ex += w->x; ez += w->z; ne++; w->marked = 1; }
            }
            if (ne) weapons_smoke(ex / ne, ez / ne, SMOKE_RED, 600);
            radio(JTAC, "Marking the target with red smoke. From the red smoke, enemy armour. Cleared hot!");
            prompt("Attack the vehicles at the red smoke, not the green");
            C.step = 4; C.step_t = 0; C.quiet_t = 0;
        }
        break;
    default:
        C.quiet_t += dt;
        if (C.quiet_t > 100) {
            radio(JTAC, "Hammer: targets are still %s of the green smoke, 600 metres. Cleared hot.", dir);
            C.quiet_t = 0;
        }
        break;
    }
}

/* any Pact unit still standing within r metres of (x, z) */
static int enemies_near(double x, double z, double r)
{
    const Target *t;
    int n = weapons_targets(&t), k = 0;
    for (int i = 0; i < n; i++)
        if (t[i].group == 1 && t[i].side == 0 && t[i].alive && world_dist(t[i].x, t[i].z, x, z) < r) k++;
    return k;
}

static void mark_near(double x, double z, double r)
{
    const Target *t;
    int n = weapons_targets(&t);
    for (int i = 0; i < n; i++)
        if (t[i].group == 1 && t[i].side == 0 && world_dist(t[i].x, t[i].z, x, z) < r) weapons_target(i)->marked = 1;
}

/* the helicopters call out what is happening to them; returns how many are still flying */
static int helo_calls(float dt)
{
    C.hcall_t += dt;
    int live = 0;
    for (int i = 0; i < weapons_helo_count() && i < 3; i++) {
        Helo *h = weapons_helo(i);
        if (h->state == HS_DOWN) {
            if (!C.hdown[i]) {
                C.hdown[i] = 1;
                C.helos_lost++;
                radio(C.m.type == MIS_CSAR ? AWACS : (i ? "Lift 1" : "Lift 2"), "%s is down! %s is down!", h->name, h->name);
            }
            continue;
        }
        live++;
        if (h->launches > C.hlaunch[i]) {
            C.hlaunch[i] = h->launches;
            radio(h->name, "Missile! Missile! Flares, flares!");
            C.hcall_t = 0;
        } else if (h->hits > C.hhits[i] && C.hcall_t > 12) {
            radio(h->name, h->hp < 50 ? "We're hit bad! Get those guns off us!" : "Taking fire! Taking fire!");
            C.hcall_t = 0;
        }
        C.hhits[i] = h->hits;
    }
    return live;
}

static void lose(const char *why)
{
    snprintf(C.why, sizeof C.why, "%s", why);
    C.state = CS_LOST;
}

static void escort_update(float dt, Aircraft *a)
{
    Helo *h0 = weapons_helo(0);
    if (!h0) return;
    double to_lift = world_dist(a->x, a->z, C.hx, C.hz);
    int hot = enemies_near(C.m.x, C.m.z, 2000);
    for (int i = 0; i < weapons_helo_count(); i++) weapons_helo(i)->hold = hot > 0;
    int live = helo_calls(dt);
    if (live == 0) { lose("Both helicopters were shot down"); return; }
    C.step_t += dt;
    switch (C.step) {
    case 0:
        if (to_lift < 5000) {
            for (int i = 0; i < weapons_helo_count(); i++) weapons_helo(i)->state = HS_FLY;
            radio("Lift 1", "Lift flight lifting now. Stay ahead of us and clear the way, Warthog.");
            weapons_set_area(1, C.m.x, C.m.z, "LZ");
            prompt("Fly ahead of the helicopters and clear the way to the LZ");
            C.step = 1; C.step_t = 0;
        }
        break;
    case 1:
        if (C.step_t > 8) {
            /* the missile team on the way in */
            float s = sinf(C.m.axis), c = cosf(C.m.axis);
            double mx = C.m.x - s * 8200, mz = C.m.z - c * 8200;
            mark_near(mx, mz, 1200);
            radio(AWACS, "Magic: a missile team was seen near the route, about halfway there. Marked on your HUD.");
            C.step = 2; C.step_t = 0;
        }
        break;
    case 2:
        if (world_dist(a->x, a->z, C.m.x, C.m.z) < 8000 || world_dist(h0->x, h0->z, C.m.x, C.m.z) < 7000) {
            mark_near(C.m.x, C.m.z, 2000);
            if (hot) {
                radio("Lift 1", "The LZ is hot! AA gun and missile teams. We'll hold short until you clear it.");
                prompt("Destroy the enemy at the LZ so the helicopters can land");
            }
            C.step = 3; C.step_t = 0; C.quiet_t = 0;
        }
        break;
    case 3:
        C.quiet_t += dt;
        if (hot && h0->state == HS_HOLD && C.quiet_t > 60) {
            radio("Lift 1", "Lift is holding short. The LZ is still hot, %d left down there.", hot);
            C.quiet_t = 0;
        }
        if (!hot) {
            radio("Lift 1", "LZ looks clear. Lift flight going in.");
            prompt("Cover the helicopters while they land");
            C.step = 4; C.step_t = 0;
        }
        break;
    case 4:
        for (int i = 0; i < weapons_helo_count(); i++)
            if (weapons_helo(i)->state == HS_GROUND) {
                radio(weapons_helo(i)->name, "Touchdown. Troops are out, go, go, go!");
                C.step = 5; C.step_t = 0;
                break;
            }
        break;
    default: {
        /* done once every flying helicopter has left the LZ well behind */
        int away = 1;
        for (int i = 0; i < weapons_helo_count(); i++) {
            Helo *h = weapons_helo(i);
            if (h->state == HS_DOWN) continue;
            if (h->state != HS_DONE && (h->wi <= h->land_at || world_dist(h->x, h->z, C.m.x, C.m.z) < 6000)) away = 0;
        }
        if (away) {
            radio("Lift 1", "Lift flight is clear and heading home. Thanks for the cover, Warthog!");
            C.state = CS_DONE;
        }
        break;
    }
    }
}

static void csar_update(float dt, double dist)
{
    Helo *j = weapons_helo(0);
    Target *p = weapons_target(C.pilot);
    if (!j || !p) return;
    const char *who = campaign_downed_name(&C.m);
    int hot = enemies_near(C.m.x, C.m.z, 1500);
    j->hold = hot > 0;
    if (helo_calls(dt) == 0) { lose("Jolly 1 was shot down"); return; }
    if (!C.rescued) {
        if (!p->alive) { C.pilot_taken = 1; lose(C.rescue_who >= 0 ? "The pilot was lost" : "Saber 2 was killed"); return; }
        const Target *t;
        int n = weapons_targets(&t);
        for (int i = 0; i < n; i++)
            if (t[i].group == 1 && t[i].seek && t[i].alive && world_dist(t[i].x, t[i].z, p->x, p->z) < 45) {
                radio(who, "They've found me! They've...");
                C.pilot_taken = 1;
                char why[64];
                snprintf(why, sizeof why, "The Pact captured %s", who);
                lose(why);
                return;
            }
    }
    C.step_t += dt;
    switch (C.step) {
    case 0:
        if (dist < 25000) {
            const Target *t;
            int n = weapons_targets(&t);
            for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].seek) weapons_target(i)->speed = t[i].kind == TGT_TANK ? 3.2f : 4.0f;
            radio(AWACS, "Magic: Pact trucks are closing on %s. Hurry, Warthog.", who);
            C.step = 1; C.step_t = 0;
        }
        break;
    case 1:
        if (dist < 8000) {
            weapons_smoke(p->x, p->z, SMOKE_ORANGE, 900);
            mark_near(p->x, p->z, 4000);
            j->state = HS_FLY;
            radio(who, "Warthog, %s! Orange smoke is me. Trucks coming from the %s!", who, campaign_dir_word(C.m.axis));
            prompt("Protect the pilot at the orange smoke: stop the trucks coming that way");
            C.step = 2; C.step_t = 0; C.quiet_t = 0;
        }
        break;
    case 2:
        if (C.step_t > 7 && C.step_t - dt <= 7) radio("Jolly 1", "Jolly 1 on the way. We'll hold short until you clear the area.");
        C.quiet_t += dt;
        if (hot && j->state == HS_HOLD && C.quiet_t > 50) {
            radio("Jolly 1", "Jolly holding short. Too hot to go in, %d enemy near the pilot.", hot);
            C.quiet_t = 0;
        }
        if (!hot && C.step_t > 8) {
            radio("Jolly 1", "Area looks clear. Jolly going in for the pickup.");
            prompt("Cover Jolly 1 while it picks up the pilot");
            C.step = 3; C.step_t = 0;
        }
        break;
    case 3:
        if (j->state != HS_GROUND && j->wi > j->land_at) {
            /* the pilot climbed aboard while it was on the ground */
            p->hidden = 1; p->alive = 0; p->burn_t = 999;
            C.rescued = 1;
            C.last_friendlies--;
            radio("Jolly 1", "%s is on board! Jolly heading home.", who);
            C.step = 4; C.step_t = 0;
        }
        break;
    default:
        if (j->state == HS_DONE || world_dist(j->x, j->z, C.m.x, C.m.z) > 5000) {
            radio(who, "We're clear. Thanks, Warthog, I owe you one!");
            C.state = CS_DONE;
        }
        break;
    }
}

/* the airborne spotter: find the armour, mark it with a rocket, Hawg flight bombs the mark */
static const char *HAWG[3] = {"Hawg 2", "Hawg 3", "Hawg 4"};

static void spotter_update(float dt, Aircraft *a, double dist)
{
    const Target *t;
    int n = weapons_targets(&t);
    C.mark_t += dt;
    if (C.step == 0 && dist < 12000) {
        radio(AWACS, "Magic: the armour is somewhere past the SPOT marker. Our troops are at the green smoke.");
        prompt("Search past the SPOT marker for Pact vehicles (fly within 2.5 km)");
        C.step = 1;
    }
    /* you spot what you fly near */
    int newly = 0;
    for (int i = 0; i < n; i++) {
        if (t[i].group != 1 || t[i].side || t[i].marked || !t[i].alive) continue;
        if (world_dist(a->x, a->z, t[i].x, t[i].z) < 2500) { weapons_target(i)->marked = 1; newly++; }
    }
    if (!C.found)   /* (the targeting pod may have found them first) */
        for (int i = 0; i < n && !newly; i++) if (t[i].group == 1 && !t[i].side && t[i].marked && t[i].alive) newly = 1;
    if (newly && !C.found) {
        C.found = 1;
        radio(HAWG[0], "You have eyes on them? Put a rocket right on them and we'll bomb your smoke.");
        prompt("Mark the vehicles: fire a rocket so it lands within 300 m of them");
    }
    /* a new blast of yours is a mark */
    int nb = weapons_blasts();
    if (nb == C.blasts0) return;
    C.blasts0 = nb;
    if (weapons_strike_busy() || C.runs_left <= 0) return;
    double b[3];
    weapons_last_blast(b);
    int best = -1, near_fr = 0;
    double bd = 300;
    for (int i = 0; i < n; i++) {
        if (t[i].group != 1 || !t[i].alive || t[i].hidden) continue;
        double d = world_dist(b[0], b[2], t[i].x, t[i].z);
        if (t[i].side) { if (d < 450) near_fr = 1; continue; }
        if (t[i].kind == TGT_MANPADS) continue;   /* too small to be worth a bomb */
        if (d < bd) { bd = d; best = i; }
    }
    const char *who = HAWG[C.runs_called % 3];
    if (near_fr) {
        if (C.mark_t > 8) radio(who, "Negative! That smoke is right next to our troops. Mark again, further from them.");
        C.mark_t = 0;
        C.bad_marks++;
        return;
    }
    if (best < 0) {
        if (C.mark_t > 15 && C.found) radio(who, "Nothing near your smoke, Warthog. Put the rocket closer to the vehicles.");
        C.mark_t = 0;
        return;
    }
    weapons_smoke(b[0], b[2], SMOKE_WHITE, 90);
    weapons_strike(who, t[best].x, t[best].z, C.m.axis);
    float br = world_bearing(b[0], b[2], t[best].x, t[best].z);
    if (bd < 40) radio(who, "%s has your smoke. Target is right on it. In hot!", who);
    else radio(who, "%s has your smoke. Target %d metres %s of it. In hot!", who, (int)(bd / 10) * 10, campaign_dir_word(br));
    C.runs_left--; C.runs_called++;
    C.mark_t = 0;
    if (C.runs_left > 0) prompt("Bombs on the way. Mark the next group (%d bomb run%s left)", C.runs_left, C.runs_left == 1 ? "" : "s");
    else prompt("That was Hawg flight's last bomb run: finish the rest with your gun and rockets");
}

void campaign_update(float dt)
{
    for (int i = 0; i < CAMP_RADIO; i++) if (C.radio[i].t > 0) C.radio[i].t -= dt;
    const char *mm = migs_msg();
    if (mm) radio(AWACS, "%s", mm);
    if (C.state == CS_NONE) return;
    Aircraft *a = &G.ac;
    if (!a->on_ground) C.airborne = 1;
    if (!a->on_ground && !a->crashed) C.sortie_secs += dt;
    /* your wingman takes off behind you and joins up once you are clear of the ground */
    if (!C.wing_called && roster_pick() >= 0 && C.state == CS_ACTIVE && C.airborne && !a->crashed && a->agl > 150 && G.ac.type == PLANE_A10) {
        Airport ap;
        double hx = a->x, hz = a->z;
        if (base_airport(&ap)) { hx = ap.x; hz = ap.z; }
        C.wing_pilot = roster_pick();
        weapons_wing_skill(roster_skill(C.wing_pilot));
        weapons_wing_spawn(hx, hz);
        C.wing_called = 1;
        radio("Warthog 2", "Warthog 2, %s, is up, joining on your right wing. Tap WING to send me after targets.", roster_get(C.wing_pilot)->call);
    }
    /* enemy fighters come in from their side: at a jet once it is up, at the Apache once it is off the ground */
    int heli = G.ac.type == PLANE_AH64;
    int up = heli ? C.airborne && a->agl > 8 : a->agl > 150;
    if (C.state == CS_ACTIVE && !C.mig_called && C.mig_at >= 0 && C.sortie_secs > C.mig_at && !a->crashed && up &&
        G.mode == M_FLY) {
        C.mig_called = 1;
        int n = C.m.threat >= 1 ? 2 : 1;
        float h = C.m.axis + rnd2() * 0.6f;
        double x = a->x + sinf(h) * 22000, z = a->z + cosf(h) * 22000;
        float spawn_h = h + 3.14159f;
        const char *fname = NULL;
        /* they fly out from the nearest enemy airfield whose supply line is open */
        if (war_mig_site(a->x, a->z, &x, &z, &spawn_h, &fname)) {
            if (migs_spawn(n, x, z, spawn_h)) {
                const char *cs = migs_callsign();
                if (heli)
                    radio(AWACS, "%s, Magic. %s out of %s, hunting helicopters! Get low and keep a hill between you.",
                          cs, n == 2 ? "Two bandits, MiGs" : "A bandit, a MiG", fname);
                else if (n == 2) radio(AWACS, "%s, Magic. Two bandits, MiGs, up from %s! Choose your AIM-9s.", cs, fname);
                else radio(AWACS, "%s, Magic. A bandit, a MiG, up from %s! Choose your AIM-9s.", cs, fname);
            }
        } else if (migs_spawn(n, x, z, spawn_h)) {
            const char *cs = migs_callsign();
            if (n == 2) radio(AWACS, "%s, Magic. Two bandits, MiGs, %s of you, 22 km and closing fast! Choose your AIM-9s.", cs, campaign_dir_word(h));
            else radio(AWACS, "%s, Magic. A bandit, a MiG, %s of you, 22 km and closing fast! Choose your AIM-9s.", cs, campaign_dir_word(h));
        }
    }
    /* enemy attack helicopters come over the battle from their side, low */
    if (C.state == CS_ACTIVE && !C.ehelo_called && C.ehelo_at >= 0 && C.sortie_secs > C.ehelo_at && !a->crashed &&
        G.mode == M_FLY && C.airborne) {
        C.ehelo_called = 1;
        double tx = C.m.type == MIS_ESCORT ? C.hx : C.m.x, tz = C.m.type == MIS_ESCORT ? C.hz : C.m.z;
        float h = C.m.axis + rnd2() * 0.5f;
        double x = tx + sinf(h) * 7000, z = tz + cosf(h) * 7000;
        int n = C.m.threat >= 1 || G.set.enemy >= 2 ? 2 : 1;
        if (migs_spawn_helos(n, x, z, tx, tz)) {
            if (heli)
                radio(AWACS, n == 2 ? "%s, Magic. Two enemy attack helicopters, low, coming in from the %s toward %s. Weapons free your gunner; his 30 mm will take them."
                                    : "%s, Magic. An enemy attack helicopter, low, coming in from the %s toward %s. Weapons free your gunner; his 30 mm will take it.",
                      migs_callsign(), campaign_dir_word(h), C.m.grid);
            else
                radio(AWACS, n == 2 ? "Warthog, Magic. Two enemy attack helicopters, low, coming in from the %s toward %s. Your gun or AIM-9s will take them."
                                    : "Warthog, Magic. An enemy attack helicopter, low, coming in from the %s toward %s. Your gun or AIM-9s will take it.",
                      campaign_dir_word(h), C.m.grid);
        }
    }
    if (weapons_sam_moved() && C.state == CS_ACTIVE)
        radio(AWACS, "Warthog, Magic. That SAM launcher just packed up and is moving. Look for it again.");
    const char *wm = weapons_wing_msg();
    if (wm) radio("Warthog 2", "%s", wm);
    if (a->crashed && a->crashed != CRASH_SLIDE && C.state != CS_FAILED) {
        C.crashed = 1;
        C.state = CS_FAILED;
        snprintf(C.why, sizeof C.why, "%s", a->crash_reason[0] ? a->crash_reason : "The jet was lost");
        weapons_set_area(0, 0, 0, NULL);
        /* remember what hit us now: the new jet comes repaired */
        C.damage = (int)weapons_damage();
        C.hits_taken = weapons_hits_taken();
        C.launches = weapons_launches();
        return;
    }
    stores_track();
    strip_calls();
    if (C.state != CS_ACTIVE && C.state != CS_DONE) return;
    if (C.state == CS_DONE && C.helos_total) helo_calls(dt);   /* the helicopters still call out on the way home */
    /* someone calls out missiles fired at you */
    C.launch_t += dt;
    if (weapons_threat() == 2 && C.launch_t > 20) {
        radio(C.m.type == MIS_CAS ? JTAC : AWACS, "Missile launch! Break hard and get low, flares are going!");
        C.launch_t = 0;
    }
    if (C.state != CS_ACTIVE) return;
    double dist = world_dist(a->x, a->z, C.m.x, C.m.z);
    int en = weapons_alive(1, 0), fr = weapons_alive(1, 1);
    /* friendlies lost to your weapons */
    if (fr < C.last_friendlies) {
        C.fr_lost += C.last_friendlies - fr;
        radio(C.m.type == MIS_CAS ? JTAC : AWACS, "Cease fire! Cease fire! You hit friendlies!");
        prompt("Check your aim: green smoke and orange panels are friendly");
    }
    C.last_friendlies = fr;
    if (en < C.last_enemies) {
        static const char *good[4] = {"Good hits!", "Shack! Target destroyed.", "Good effects. Keep it coming.", "That one's burning. Nice work."};
        const char *who = C.m.type == MIS_CAS ? JTAC : AWACS;
        if (C.m.type == MIS_SPOTTER && weapons_strike_busy()) who = weapons_strike_name();   /* the bombs were Hawg flight's */
        if (en > 0) radio(who, "%s %d left.", good[(C.enemies - en) & 3], en);
        C.quiet_t = 0;
    }
    C.last_enemies = en;
    switch (C.m.type) {
    case MIS_CAS:
        cas_radio(dt, dist);
        if (en == 0) {
            radio(JTAC, "All targets destroyed. Thanks Warthog, you saved us. Cleared to return to base.");
            C.state = CS_DONE;
        }
        break;
    case MIS_STRIKE: {
        int bunkers = 0;
        const Target *t;
        int n = weapons_targets(&t);
        for (int i = 0; i < n; i++) bunkers += t[i].group == 1 && t[i].kind == TGT_BUNKER && t[i].alive;
        if (C.step == 0 && dist < 9000) {
            for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->marked = 1;
            radio(AWACS, "Your targeting pod has the bunkers now. Cleared to attack.");
            prompt("Destroy the three bunkers (bombs work best)");
            C.step = 1;
        }
        if (bunkers == 0) {
            radio(AWACS, "Good effects on all three bunkers. Head home, Warthog.");
            C.state = CS_DONE;
        }
        break;
    }
    case MIS_ESCORT:
        escort_update(dt, a);
        break;
    case MIS_CSAR:
        csar_update(dt, dist);
        break;
    case MIS_SPOTTER:
        spotter_update(dt, a, dist);
        if (C.enemies - en >= C.m.need) {
            radio(AWACS, "Great spotting, Warthog. That armour is finished. Head home.");
            C.state = CS_DONE;
        }
        break;
    case MIS_AIRFIELD:
    case MIS_FACTORY: {
        if (C.step == 0 && dist < 12000) {
            const Target *t;
            int n = weapons_targets(&t);
            for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->marked = 1;
            radio(AWACS, C.m.type == MIS_AIRFIELD ? "Your pod has the airfield. Hit the runway cuts, the aircraft and the guns."
                                                  : "Your pod has the factory. Bombs on the two halls, and watch the AA gun.");
            prompt(C.m.type == MIS_AIRFIELD ? "Destroy the runway cuts, parked aircraft and AA guns" : "Destroy the two factory halls and the AA gun");
            C.step = 1;
        }
        if (en == 0) {
            radio(AWACS, C.m.type == MIS_AIRFIELD ? "Good hits on the airfield. Head home, Warthog." : "The factory is wrecked. Head home, Warthog.");
            C.state = CS_DONE;
        }
        break;
    }
    case MIS_SUPPLY: {
        const Target *t;
        int n = weapons_targets(&t);
        if (C.step == 0 && dist < 8000) {
            for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->marked = 1;
            radio(AWACS, "You have the supply convoy on the route. Weapons free.");
            prompt("Destroy at least six vehicles to cut the supply line");
            C.step = 1;
        }
        if (C.enemies - en >= C.m.need) {
            radio(AWACS, "That supply line is cut for a few days. Good work, return to base.");
            C.state = CS_DONE;
        }
        break;
    }
    case MIS_SAMHUNT: {
        const Target *t;
        int n = weapons_targets(&t), sams = 0;
        for (int i = 0; i < n; i++) sams += t[i].group == 1 && t[i].kind == TGT_SAM && t[i].alive;
        if (C.step == 0 && dist < 22000) {
            radio(AWACS, "Magic: their radar can't see you below 100 metres. Stay low until you're ready to shoot.");
            prompt("Fly low (under 100 m) toward the SAM marker");
            C.step = 1;
        }
        if (C.step == 1 && dist < 12000) {
            for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->marked = 1;
            radio(AWACS, "Your pod has the three launchers. Pop up, fire a Maverick, then get low again.");
            prompt("Destroy the three SAM launchers (lock with Square, fire with Circle)");
            C.step = 2;
        }
        if (sams == 0) {
            radio(AWACS, "SAM site destroyed! The sky is ours again over there. Head home, Warthog.");
            C.state = CS_DONE;
        }
        break;
    }
    default: {
        const Target *t;
        int n = weapons_targets(&t);
        if (C.step == 0 && dist < 8000) {
            for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->marked = 1;
            radio(AWACS, "You should see the convoy on the road now. Weapons free.");
            prompt("Destroy at least six vehicles in the convoy");
            C.step = 1;
        }
        if (C.enemies - en >= C.m.need) {
            radio(AWACS, "That convoy isn't going anywhere. Good work, return to base.");
            C.state = CS_DONE;
        }
        break;
    }
    }
    if (C.state == CS_DONE) {
        weapons_set_area(0, 0, 0, NULL);
        Airport ap;
        if (base_airport(&ap)) prompt("Mission done. Fly back to %s and land", ap.code);
        toast(RGB(140, 240, 160), "Objective done: return to base");
    }
    if (C.state == CS_LOST) {
        weapons_set_area(0, 0, 0, NULL);
        radio(AWACS, "Magic: %s. Nothing more to do there, Warthog. Return to base.", C.why);
        Airport ap;
        if (base_airport(&ap)) prompt("Mission lost. Fly back to %s and land", ap.code);
        toast(RGB(255, 120, 100), "Mission lost: %s", C.why);
    }
}

/* the jet is parked back at base (or was lost): work out how the sortie went, for the debrief */
void campaign_debrief_begin(void)
{
    replay_end();
    C.killed = C.enemies - weapons_alive(1, 0);
    int done = C.state == CS_DONE;
    C.result = C.state == CS_FAILED || C.state == CS_LOST ? 0 : done ? (C.helos_lost ? 1 : 2) : C.killed > 0 ? 1 : 0;
    C.wing_kills = weapons_wing_kills();
    C.wing_lost = weapons_wing_state() == WG_DOWN;
    /* what the squadron makes of it: experience for your wingman, a day or two off if it came home hurt */
    if (C.wing_called && roster_get(C.wing_pilot)) {
        const RPilot *rp = roster_get(C.wing_pilot);
        double wp[4];
        if (C.wing_lost && weapons_wing_where(wp)) { C.wing_x = wp[0]; C.wing_z = wp[2]; }
        else if (C.wing_lost) { C.wing_x = C.m.x; C.wing_z = C.m.z; }
        C.wing_xp = roster_sortie_xp(C.wing_kills, C.state == CS_DONE, C.wing_lost);
        int l1 = roster_level_for(rp->xp + C.wing_xp);
        C.wing_level_up = l1 > rp->level ? l1 : -1;
        float hp = weapons_wing_hp();
        C.wing_rest = C.wing_lost ? 0 : hp < 35 ? 2 : hp < 70 ? 1 : 0;
    }
    float ch = C.result == 2 ? 4.0f : C.result == 1 ? 1.0f : -3.0f;
    ch -= C.fr_lost * 1.5f;
    if (C.wing_lost) ch -= 1.0f;
    /* the front moves most where the mission was, less further along it */
    float mac = across_of(C.m.x, C.m.z);
    for (int k = 0; k < CAMP_SECTORS; k++) {
        float d = (sector_across(k) - mac) / 13.0f;
        float v = C.sector[k] + ch * expf(-d * d);
        C.front_after[k] = v;
    }
    /* and the ground war goes on by itself somewhere else */
    C.war_sector = (int)(rnd() * CAMP_SECTORS) % CAMP_SECTORS;
    C.war_change = rnd2() * 2.0f;
    C.front_after[C.war_sector] += C.war_change;
    /* the Pact attack, if it is today: a done mission at the front in that sector stops it */
    C.atk_result = 0; C.atk_km = 0;
    if (campaign_attack_soon() == 2) {
        int there = sector_at(mac) == C.atk_sector && stops_attack(C.m.type);
        float f = !there ? 1.0f : C.result == 2 ? 0.0f : C.result == 1 ? 0.5f : 1.0f;
        C.atk_km = C.atk_power * f;
        C.atk_result = f <= 0 ? 1 : f < 1 ? 2 : 3;
        for (int k = 0; k < CAMP_SECTORS; k++) {
            int d = k - C.atk_sector;
            C.front_after[k] -= C.atk_km * (d == 0 ? 1.0f : (d == 1 || d == -1) ? 0.4f : 0.0f);
        }
    }
    for (int k = 0; k < CAMP_SECTORS; k++) {
        if (C.front_after[k] < 12) C.front_after[k] = 12;
        if (C.front_after[k] > 80) C.front_after[k] = 80;
    }
    C.front_change = front_at_after(mac) - campaign_front_at(mac);
    /* does this sortie end the war? our side reaches the Pact headquarters, or theirs reaches the base */
    C.end_now = WAR_ON;
    if (!G.practice) {
        if (front_at_after(campaign_hq_across()) >= CAMP_HQ_KM) C.end_now = WAR_WON;
        else if (front_at_after(0) <= CAMP_BASE_FALLS) C.end_now = WAR_LOST;
    }
    for (int k = 0; k < 8 && k < TGT_COUNT; k++) C.my_kills[k] = weapons_kills_of(k);
    C.mig_kills = C.my_kills[CAMP_MIG_KILLS] = migs_kills();   /* the slot after the ground kinds */
    C.gained = C.killed * 100 + C.mig_kills * 150 + (C.result == 2 ? 500 : 0) + C.rescued * 300 + weapons_strike_kills() * 50 - C.fr_lost * 400 - C.helos_lost * 200
             - C.wing_lost * 300 + (C.atk_result == 1 ? 300 : 0);
    C.rounds_used = C.rounds0 - weapons_gun_rounds();
    if (C.rounds_used < 0) C.rounds_used = 0;
    C.stores_used = 0;
    for (int w = 0; w < WPN_COUNT && w < 8; w++) {
        int u = C.count0[w] - weapons_count(w);
        if (u > 0) C.stores_used += u;
    }
    if (C.state != CS_FAILED) {
        C.damage = (int)weapons_damage();
        C.hits_taken = weapons_hits_taken();
        C.launches = weapons_launches();
    }
    weapons_set_area(0, 0, 0, NULL);
    /* medals and promotions */
    int r0 = campaign_rank(campaign_career_score()), r1 = campaign_rank(campaign_career_score() + C.gained);
    C.rank_up = r1 > r0 ? r1 : -1;
    const Pilot *p = &C.rec;
    int tanks = p->kills[TGT_TANK] + C.my_kills[TGT_TANK];
    unsigned m = 0;
    if (C.sorties + 1 >= 5) m |= 1u << 0;
    if (C.result == 2 && C.m.threat == 2) m |= 1u << 1;
    if (!C.crashed && C.damage >= 40) m |= 1u << 2;
    if (C.rescued) m |= 1u << 3;
    if (tanks >= 20) m |= 1u << 4;
    if (C.wins + (C.result == 2) >= 10) m |= 1u << 5;
    if (C.mig_kills > 0) m |= 1u << 6;
    if (C.result == 2 && C.m_when == WHEN_NIGHT) m |= 1u << 7;
    if (C.result == 2 && (C.m_sky == SKY_FOG || C.m_sky == SKY_RAIN)) m |= 1u << 8;
    if (C.end_now == WAR_WON) m |= 1u << 9;
    C.medal_new = m & ~p->medals;
}

/* the debrief has been read: move the front, make new missions and save */
void campaign_finish(void)
{
    memcpy(C.sector, C.front_after, sizeof C.sector);
    front_mean();
    Pilot *p = &C.rec;
    p->flight_secs += C.sortie_secs;
    for (int k = 0; k < 8; k++) p->kills[k] += C.my_kills[k];
    p->wing_kills += C.wing_kills;
    p->wing_lost += C.wing_lost;
    p->rescues += C.rescued;
    p->fr_hits += C.fr_lost;
    p->helos_home += C.helos_total - C.helos_lost;
    if (C.crashed) p->crashes++; else p->landings++;
    p->rounds += C.rounds_used;
    p->stores += C.stores_used;
    p->medals |= C.medal_new;
    if (!G.practice) {   /* the logbook and the career's medals */
        LogEntry e;
        memset(&e, 0, sizeof e);
        e.war = (short)career_war();
        e.day = (short)C.day;
        e.type = (unsigned char)C.m.type;
        e.result = (unsigned char)C.result;
        e.when = (unsigned char)C.m_when;
        e.sky = (unsigned char)C.m_sky;
        e.crashed = (unsigned char)(C.crashed != 0);
        e.rescue = (unsigned char)(C.rescued > 0);
        int kills = 0;
        for (int k = 0; k < 8; k++) kills += C.my_kills[k];
        e.kills = (short)kills;
        e.migs = (short)C.mig_kills;
        e.score = (short)(C.gained > 32000 ? 32000 : C.gained < -32000 ? -32000 : C.gained);
        e.damage = (short)C.damage;
        e.mins = (short)(C.sortie_secs / 60 > 32000 ? 32000 : C.sortie_secs / 60);
        if (C.wing_called && roster_get(C.wing_pilot)) {
            snprintf(e.wing, sizeof e.wing, "%s", roster_get(C.wing_pilot)->call);
            e.wing_state = C.wing_lost ? LW_LOST : C.wing_rest > 0 ? LW_HURT : LW_HOME;
        }
        career_log(&e);
        career_medals(C.medal_new, C.day);
        career_save();
    }
    C.score += C.gained;
    if (!G.practice) bx_earn(C.gained);   /* mission points to spend at the Base Exchange */
    C.sorties++;
    if (C.result == 2) C.wins++;
    if (C.result == 0) C.losses++;
    C.flown_day[sector_at(across_of(C.m.x, C.m.z))] = C.day;
    C.day++;
    if (!G.practice && C.war_kind >= 0) {   /* damage a strategic target: airfield, factory or supply line */
        char wm[96];
        war_apply_sortie(C.war_kind, C.war_id, C.result, wm, sizeof wm);
        if (wm[0]) toast(C.result == 2 ? RGB(140, 240, 160) : RGB(255, 210, 120), "%s", wm);
    }
    if (!G.practice) war_advance_day();   /* factories build tanks, cut routes heal a little */
    if (C.end_now) C.over = C.end_now;
    if (C.atk_result || C.over) plan_attack();   /* the attack is over: the Pact plans the next one */
    /* the squadron: your wingman's sortie, and the pilot you went to rescue */
    if (C.wing_called && roster_get(C.wing_pilot))
        roster_sortie(C.wing_pilot, C.wing_kills, C.state == CS_DONE, C.wing_lost, C.wing_rest, C.wing_x, C.wing_z, C.day);
    if (C.m.type == MIS_CSAR && roster_get(C.rescue_who)) {
        if (C.rescued) roster_rescued(C.rescue_who, C.day);
        else if (C.pilot_taken) roster_captured(C.rescue_who);
    }
    {
        char what[96];
        if (roster_new_day(C.day, what, sizeof what) && !C.over) toast(RGB(140, 200, 255), "%s", what);
    }
    make_offers();
    clear_sortie();
    if (C.over) {   /* the end screen says the rest */
        weapons_repair();
        campaign_save();
        return;
    }
    /* how close the end is: a word when it gets near */
    float to_go = campaign_hq_to_go(), margin = campaign_base_margin();
    if (to_go < 10) toast(RGB(140, 240, 160), "The Pact headquarters is only %.0f km behind the front", to_go < 1 ? 1 : to_go);
    if (margin < 6) toast(RGB(255, 120, 100), "The Pact is %.0f km from taking the base", margin < 1 ? 1 : margin);
    /* the forward strip follows the front */
    int moved = campaign_place_strip(0);
    if (moved == 1) toast(RGB(140, 200, 255), "%s moved to stay behind the new front line", FOB_NAME);
    if (moved == 2) toast(RGB(255, 180, 120), "%s is closed: the front is too close to the base", FOB_NAME);
    if (moved == 3) toast(RGB(140, 240, 160), "%s is open again, behind the front", FOB_NAME);
    /* the ground crew patch the jet up: you can watch the crew chief at work, or it's done at once */
    if (!(G.set.crew && crew_jet_hurt() && crew_start(CREW_FIX, NULL, 0))) weapons_repair();
    campaign_save();
}

/* ------------------------------------------------------------------ drawing */

/* draws s in lines no wider than maxw (or only counts them when draw is 0); returns how many lines */
static int wrap_text(float x, float y, float size, float maxw, u32 col, const char *s, int max_lines, int draw)
{
    char line[128];
    int lines = 0;
    const char *p = s;
    while (*p && lines < max_lines) {
        const char *q = p, *cut = NULL;
        int n = 0;
        while (*q) {
            while (*q && *q != ' ') q++;
            int len = (int)(q - p);
            if (len >= (int)sizeof line) break;
            memcpy(line, p, len); line[len] = 0;
            if (cut && gfx_text_width(size, line) > maxw) break;
            cut = q; n = len;
            while (*q == ' ') q++;
        }
        if (!cut) break;
        memcpy(line, p, n); line[n] = 0;
        if (draw) gfx_text(x, y + lines * (size + 3), size, col, line);
        lines++;
        p = cut;
        while (*p == ' ') p++;
    }
    return lines;
}

void campaign_hud(int cockpit)
{
    if (C.state == CS_NONE && C.radio[0].t <= 0) return;
    Aircraft *a = &G.ac;
    /* the target area on the HUD: a diamond with the distance */
    if (C.state == CS_ACTIVE && !a->crashed) {
        float sx, sy, d;
        double gy = world_height(C.m.x, C.m.z) + 30;
        if (r3d_project(C.m.x, gy, C.m.z, &sx, &sy, &d) && d > 1) {
            sx *= SCREEN_W / (float)R3D_W;
            sy *= SCREEN_H / (float)R3D_H;
            if (sx > 0 && sx < SCREEN_W && sy > 50 && sy < SCREEN_H) {
                u32 col = RGBA(255, 210, 120, 230);
                float r = 9;
                gfx_line(sx, sy - r, sx + r, sy, 2, col); gfx_line(sx + r, sy, sx, sy + r, 2, col);
                gfx_line(sx, sy + r, sx - r, sy, 2, col); gfx_line(sx - r, sy, sx, sy - r, 2, col);
                char buf[24];
                double m = world_dist(a->x, a->z, C.m.x, C.m.z);
                if (G.set.units == 0) snprintf(buf, sizeof buf, "%.1f NM", m / 1852);
                else snprintf(buf, sizeof buf, "%.1f KM", m / 1000);
                gfx_text_c(sx, sy + 12, 11, col, buf);
            }
        }
    }
    /* the forward strip, once Magic has sent you there: a blue diamond with its code and distance */
    Airport fs;
    if (C.state != CS_NONE && C.strip_mark && !a->crashed && fob_get(&fs)) {
        float sx, sy, d;
        if (r3d_project(fs.x, fs.elev + 20, fs.z, &sx, &sy, &d) && d > 1) {
            sx *= SCREEN_W / (float)R3D_W;
            sy *= SCREEN_H / (float)R3D_H;
            if (sx > 0 && sx < SCREEN_W && sy > 50 && sy < SCREEN_H) {
                u32 col = RGBA(130, 200, 255, 230);
                float r = 8;
                gfx_line(sx, sy - r, sx + r, sy, 2, col); gfx_line(sx + r, sy, sx, sy + r, 2, col);
                gfx_line(sx, sy + r, sx - r, sy, 2, col); gfx_line(sx - r, sy, sx, sy - r, 2, col);
                char buf[32];
                double m = world_dist(a->x, a->z, fs.x, fs.z);
                if (G.set.units == 0) snprintf(buf, sizeof buf, "%s %.1f NM", FOB_CODE, m / 1852);
                else snprintf(buf, sizeof buf, "%s %.1f KM", FOB_CODE, m / 1000);
                gfx_text_c(sx, sy + 11, 11, col, buf);
            }
        }
    }
    /* the radio, under the top-left panel: newest call first, older ones dimmer.
     * A flying lesson's box says it all, so the radio stays out of its way */
    float ty0, ty1;
    if (training_box(&ty0, &ty1)) return;
    float x = 10, w = 440, y = cockpit ? 56 : 178;
    const float ts = 13, head = 14;
    int shown[CAMP_RADIO], nl[CAMP_RADIO], ns = 0;
    float h = 6;
    for (int i = 0; i < 2; i++) {          /* the newest two calls */
        if (C.radio[i].t <= 0) break;
        nl[ns] = wrap_text(0, 0, ts, w - 20, 0, C.radio[i].text, 3, 0);
        h += head + nl[ns] * (ts + 3) + 5;
        shown[ns++] = i;
    }
    if (C.prompt[0] && C.state != CS_NONE) h += 20;
    if (h <= 6) return;
    gfx_rect(x, y, w, h, RGBA(6, 12, 20, 170));
    gfx_frame(x, y, w, h, 1, RGBA(120, 200, 255, 90));
    float ly = y + 5;
    for (int k = 0; k < ns; k++) {
        int i = shown[k];
        u32 al = k == 0 ? 255 : 150;
        char hd[40];
        snprintf(hd, sizeof hd, "RADIO  %s", C.radio[i].who);
        gfx_text(x + 10, ly, 11, RGBA(120, 210, 255, al), hd);
        if (k == 0 && i == 0 && campaign_talking()) {
            /* a little level meter beside the name while they're talking */
            float bx = x + 18 + gfx_text_width(11, hd), t = G.time_real;
            for (int b = 0; b < 4; b++) {
                float lv = 0.35f + 0.65f * fabsf(sinf(t * (9.0f + b * 3.7f) + b * 1.3f));
                float bh = 2 + 8 * lv;
                gfx_rect(bx + b * 4, ly + 11 - bh, 3, bh, RGBA(120, 210, 255, 230));
            }
        }
        wrap_text(x + 10, ly + head, ts, w - 20, RGBA(235, 242, 250, al), C.radio[i].text, 3, 1);
        ly += head + nl[k] * (ts + 3) + 5;
    }
    if (C.prompt[0] && C.state != CS_NONE) gfx_text(x + 10, ly + 1, 13, RGB(255, 210, 120), C.prompt);
    (void)cockpit;
}

void campaign_map(void (*to_screen)(double x, double z, float *px, float *py))
{
    /* the front line: a red dashed line across the way to the enemy */
    double x0, z0;
    float pxa = 0, pya = 0, px0 = 0, py0 = 0;
    for (int i = -12; i <= 12; i++) {
        front_point(campaign_front_at(i * 5.0f), i * 5.0, &x0, &z0);
        float px, py;
        to_screen(x0, z0, &px, &py);
        if (i > -12 && (i & 1)) gfx_line(pxa, pya, px, py, 3, RGBA(255, 80, 70, 210));
        if (i == -12) { px0 = px; py0 = py; }
        pxa = px; pya = py;
    }
    if (hypotf(pxa - px0, pya - py0) > 220) {   /* names only when zoomed in enough to read them */
    float lx, ly;
    front_point(campaign_front_at(0) + 6, 0, &x0, &z0);
    to_screen(x0, z0, &lx, &ly);
    gfx_text_c(lx, ly, 13, RGBA(255, 120, 110, 230), "KESSAR PACT");
    front_point(campaign_front_at(0) - 6, 0, &x0, &z0);
    to_screen(x0, z0, &lx, &ly);
    gfx_text_c(lx, ly, 13, RGBA(140, 200, 255, 230), "ALLIED LINES");
    }
    /* friendly helicopters */
    for (int i = 0; i < weapons_helo_count(); i++) {
        const Helo *h = weapons_helo(i);
        if (!h->on || h->state == HS_DOWN) continue;
        float px, py;
        to_screen(h->x, h->z, &px, &py);
        gfx_circle(px, py, 5, RGB(120, 200, 255));
        gfx_text_c(px, py + 8, 12, RGB(120, 200, 255), h->name);
    }
    /* the strike flight */
    double sp[4];
    if (weapons_strike_where(sp)) {
        float px, py;
        to_screen(sp[0], sp[2], &px, &py);
        gfx_circle(px, py, 5, RGB(120, 200, 255));
        gfx_text_c(px, py + 8, 12, RGB(120, 200, 255), weapons_strike_name());
    }
    /* your wingman */
    double wp[4];
    if (weapons_wing_where(wp) && weapons_wing_state() != WG_DOWN) {
        float px, py;
        to_screen(wp[0], wp[2], &px, &py);
        gfx_circle(px, py, 4, RGB(120, 200, 255));
        gfx_text_c(px, py + 7, 11, RGB(120, 200, 255), "Warthog 2");
    }
    /* the target of this sortie */
    if (C.state == CS_ACTIVE) {
        float px, py;
        to_screen(C.m.x, C.m.z, &px, &py);
        gfx_ring(px, py, 10, 3, RGB(255, 210, 120));
        gfx_text_c(px, py - 28, 13, RGB(255, 210, 120), C.m.grid);
    }
    war_map_draw(to_screen);   /* friendly bases, enemy airfields, factories and supply lines */
}

/* ------------------------------------------------------------------ the war map, ranks and medals */

/* a small map of the front: the base at the bottom, the enemy at the top, the offers numbered.
 * after: also draw where the front will be after this debrief (the old line goes grey) */
void campaign_war_map(float x, float y, float w, float h, int after, int sel)
{
    gfx_rect(x, y, w, h, RGBA(10, 20, 14, 200));
    gfx_frame(x, y, w, h, 1, RGBA(140, 200, 160, 120));
    float span = (CAMP_SECTORS - 1) * CAMP_SECTOR_KM + 10;   /* km across the map */
    float kx = (w - 16) / span, top = 75;                     /* km from base at the top edge */
    float ky = (h - 26) / top;
    float bx = x + w / 2, by = y + h - 12;
    #define WX(across) (bx + (across) * kx)
    #define WY(along) (by - (along) * ky)
    /* enemy side tinted red above the front */
    for (int i = 0; i < 40; i++) {
        float a0 = -span / 2 + span * i / 40, a1 = -span / 2 + span * (i + 1) / 40;
        float f = campaign_front_at((a0 + a1) / 2);
        float yt = y + 2, yb = WY(f);
        float xa = floorf(WX(a0)), xb = floorf(WX(a1));
        if (yb > yt) gfx_rect(xa, yt, xb - xa, yb - yt, RGBA(120, 30, 24, 70));
    }
    /* the sector ops plans in: a blue column */
    if (!after && C.focus >= 0) {
        float a0 = sector_across(C.focus) - CAMP_SECTOR_KM / 2, a1 = a0 + CAMP_SECTOR_KM;
        gfx_rect(WX(a0), y + 1, (a1 - a0) * kx, h - 2, RGBA(80, 160, 230, 50));
        gfx_frame(WX(a0), y + 1, (a1 - a0) * kx, h - 2, 1, RGBA(120, 200, 255, 130));
    }
    /* the sectors' letters, just on our side of the line */
    for (int k = 0; k < CAMP_SECTORS; k++) {
        float ac = sector_across(k), f = after ? front_at_after(ac) : campaign_front_at(ac);
        if (k) gfx_rect(WX(ac - CAMP_SECTOR_KM / 2), WY(f) + 2, 1, 7, RGBA(200, 220, 200, 70));
        u32 lc = k == C.focus && !after ? RGB(140, 210, 255) : RGBA(200, 220, 200, 130);
        gfx_text_c(WX(ac), WY(f) + 5, 10, lc, campaign_sector_name(k));
    }
    /* where the Pact attacks next: a red arrow toward our line, with the day */
    if (C.atk_sector >= 0 && !C.over && (!after || C.atk_result)) {
        float ac = sector_across(C.atk_sector), f = after ? front_at_after(ac) : campaign_front_at(ac);
        float ax = WX(ac), ay0 = WY(f + 16), ay1 = WY(f + 2);
        if (ay0 < y + 16) ay0 = y + 16;
        u32 rc = after && C.atk_result == 1 ? RGBA(200, 200, 200, 160) : RGB(255, 70, 60);
        gfx_line(ax, ay0, ax, ay1 - 4, 4, rc);
        gfx_tri(ax - 7, ay1 - 7, ax + 7, ay1 - 7, ax, ay1 + 2, rc);
        char t[16];
        if (after) snprintf(t, sizeof t, C.atk_result == 1 ? "stopped" : "attack");
        else snprintf(t, sizeof t, "day %d", C.atk_day);
        gfx_text_c(ax, ay0 - 12, 10, rc, t);
    }
    for (int pass = 0; pass < 1 + (after != 0); pass++) {
        int newer = pass == 1;
        u32 col = after && !newer ? RGBA(170, 170, 170, 150) : RGB(255, 90, 80);
        float px = 0, py = 0;
        for (int i = 0; i <= 32; i++) {
            float ac = -span / 2 + span * i / 32;
            float f = newer ? front_at_after(ac) : campaign_front_at(ac);
            float qx = WX(ac), qy = WY(f);
            if (i) gfx_line(px, py, qx, qy, newer || !after ? 2.5f : 1.5f, col);
            px = qx; py = qy;
        }
    }
    /* the base and the missions on offer (or this sortie's target) */
    gfx_rect(bx - 4, by - 4, 8, 8, RGB(140, 200, 255));
    gfx_text_c(bx, by - 18, 11, RGB(140, 200, 255), "BASE");
    Airport ap;
    double bxx = 0, bzz = 0;
    if (base_airport(&ap)) { bxx = ap.x; bzz = ap.z; }
    float sn = sinf(C.axis), cs = cosf(C.axis);
    int n = after ? 1 : C.over ? 0 : CAMP_OFFERS;   /* a war that is over has no missions */
    for (int i = 0; i < n; i++) {
        const Mission *m = after ? &C.m : &C.offer[i];
        double dx = m->x - bxx, dz = m->z - bzz;
        float along = (float)((sn * dx + cs * dz) / 1000.0), ac = (float)((cs * dx - sn * dz) / 1000.0);
        if (along > top) along = top;
        float mx = WX(ac), my = WY(along);
        if (mx < x + 6) mx = x + 6;
        if (mx > x + w - 6) mx = x + w - 6;
        int on = after || i == sel;
        gfx_ring(mx, my, on ? 7 : 5, 2, on ? RGB(255, 210, 120) : RGBA(255, 220, 160, 150));
        if (!after) {
            char t[4];
            snprintf(t, sizeof t, "%d", i + 1);
            gfx_text_c(mx + 11, my - 7, 12, on ? RGB(255, 210, 120) : RGBA(255, 220, 160, 170), t);
        }
    }
    /* the forward strip: a small blue triangle */
    if (C.strip_on) {
        float sal, sac;
        base_frame(C.strip_x, C.strip_z, &sal, &sac);
        float sx = WX(sac), sy = WY(sal);
        if (sx > x + 6 && sx < x + w - 6 && sy > y + 4) {
            gfx_quad(sx - 5, sy + 4, sx + 5, sy + 4, sx, sy - 5, sx, sy - 5, RGB(140, 200, 255));
            gfx_text(sx + 8, sy - 6, 10, RGB(140, 200, 255), FOB_CODE);
        }
    }
    /* the Pact headquarters: a red star, green once it is taken */
    {
        float hx = WX(campaign_hq_across()), hy = WY(CAMP_HQ_KM);
        u32 hc = C.over == WAR_WON ? RGB(140, 240, 160) : RGB(255, 200, 90);
        float r0 = 7, r1 = 3;
        for (int i = 0; i < 5; i++) {
            float a0 = -1.5708f + i * 1.2566f, a1 = a0 + 0.6283f, a2 = a0 + 1.2566f;
            gfx_quad(hx, hy, hx + cosf(a0) * r0, hy + sinf(a0) * r0, hx + cosf(a1) * r1, hy + sinf(a1) * r1, hx + cosf(a2) * r0, hy + sinf(a2) * r0, hc);
        }
        gfx_text(hx + 10, hy - 7, 10, hc, "HQ");
    }
    gfx_text(x + 6, y + 4, 11, RGBA(255, 130, 120, 200), "KESSAR PACT");
    #undef WX
    #undef WY
}

static const char *RANK_NAME[CAMP_RANKS] = {"Second Lieutenant", "First Lieutenant", "Captain", "Major", "Lieutenant Colonel", "Colonel",
                                             "Brigadier General", "Major General"};
static const char *RANK_SHORT[CAMP_RANKS] = {"2nd Lt.", "1st Lt.", "Capt.", "Maj.", "Lt. Col.", "Col.", "Brig. Gen.", "Maj. Gen."};
static const int RANK_SCORE[CAMP_RANKS] = {0, 1500, 4000, 8000, 14000, 22000, 32000, 45000};

/* your rank goes on from war to war: the wars before this one, and this one so far */
int campaign_career_score(void)
{
    long long v = (long long)CAREER.score + C.score;
    return v > 200000000 ? 200000000 : v < -200000000 ? -200000000 : (int)v;
}

int campaign_rank(int score)
{
    int r = 0;
    while (r + 1 < CAMP_RANKS && score >= RANK_SCORE[r + 1]) r++;
    return r;
}
const char *campaign_rank_name(int r) { return RANK_NAME[r < 0 ? 0 : r >= CAMP_RANKS ? CAMP_RANKS - 1 : r]; }
const char *campaign_rank_short(int r) { return RANK_SHORT[r < 0 ? 0 : r >= CAMP_RANKS ? CAMP_RANKS - 1 : r]; }
int campaign_rank_score(int r) { return RANK_SCORE[r < 0 ? 0 : r >= CAMP_RANKS ? CAMP_RANKS - 1 : r]; }

static const struct { const char *name, *why; u32 col; } MEDAL[CAMP_MEDALS] = {
    {"Air Medal", "Fly 5 sorties", 0},
    {"Flying Cross", "Win a heavy mission", 0},
    {"Purple Heart", "Get home 40% damaged", 0},
    {"Silver Star", "Rescue a downed pilot", 0},
    {"Tank Killer", "Destroy 20 tanks", 0},
    {"Gold Wings", "Finish 10 missions", 0},
    {"MiG Killer", "Shoot down a MiG", 0},
    {"Night Hawk", "Finish a mission at night", 0},
    {"All Weather", "Finish a mission in rain or fog", 0},
    {"Victory Medal", "Fly the sortie that wins the war", 0},
};
const char *campaign_medal_name(int i) { return i >= 0 && i < CAMP_MEDALS ? MEDAL[i].name : ""; }
const char *campaign_medal_why(int i) { return i >= 0 && i < CAMP_MEDALS ? MEDAL[i].why : ""; }
u32 campaign_medal_colour(int i)
{
    static const u32 c[CAMP_MEDALS] = {RGB(230, 150, 40), RGB(70, 110, 200), RGB(150, 60, 170), RGB(200, 200, 210), RGB(90, 140, 70), RGB(235, 200, 70),
                                     RGB(200, 45, 45), RGB(35, 35, 85), RGB(60, 160, 170), RGB(120, 70, 30)};
    return i >= 0 && i < CAMP_MEDALS ? c[i] : RGB(128, 128, 128);
}

/* a five-pointed star, r its outer radius (made of triangles, as gfx_poly only fills convex shapes) */
static void insignia_star(float cx, float cy, float r, u32 c)
{
    float in = r * 0.42f, px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.6283185f, rr = (i & 1) ? in : r;
        px[i] = cx + cosf(a) * rr; py[i] = cy + sinf(a) * rr;
    }
    for (int i = 0; i < 10; i += 2) {
        int a = (i + 9) % 10, b = (i + 1) % 10;
        gfx_tri(px[a], py[a], px[i], py[i], px[b], py[b], c);
        gfx_tri(cx, cy, px[a], py[a], px[b], py[b], c);
    }
}

/* an oak leaf: a pointed oval with lobes and a stem */
static void insignia_leaf(float cx, float cy, float h, u32 c, u32 dark)
{
    gfx_ellipse(cx, cy, h * 0.27f, h * 0.42f, 0, c);
    for (int i = 0; i < 3; i++) {
        float ly = cy - h * 0.22f + i * h * 0.2f;
        gfx_circle(cx - h * 0.25f, ly, h * 0.11f, c);
        gfx_circle(cx + h * 0.25f, ly, h * 0.11f, c);
    }
    gfx_line(cx, cy - h * 0.3f, cx, cy + h * 0.5f, h * 0.05f + 1, dark);
}

void campaign_insignia(float x, float y, float h, int r)
{
    const u32 gold = RGB(225, 180, 60), silver = RGB(205, 210, 220), dark = RGBA(0, 0, 0, 140);
    float bw = h * 0.28f;
    switch (r < 0 ? 0 : r >= CAMP_RANKS ? CAMP_RANKS - 1 : r) {
    case 0: case 1:   /* a gold bar, then a silver one */
        gfx_rect(x + h * 0.36f, y, bw, h, r ? silver : gold);
        gfx_frame(x + h * 0.36f, y, bw, h, 1, dark);
        break;
    case 2:           /* two silver bars */
        for (int i = 0; i < 2; i++) { gfx_rect(x + h * 0.14f + i * h * 0.44f, y, bw, h, silver); gfx_frame(x + h * 0.14f + i * h * 0.44f, y, bw, h, 1, dark); }
        break;
    case 3: case 4:   /* a gold oak leaf, then a silver one */
        insignia_leaf(x + h * 0.5f, y + h * 0.48f, h, r == 3 ? gold : silver, dark);
        break;
    case 5: {         /* the eagle: wings spread, a head, a tail */
        float cx = x + h * 0.5f, cy = y + h * 0.5f;
        gfx_quad(cx, cy - h * 0.1f, cx - h * 0.55f, cy - h * 0.38f, cx - h * 0.42f, cy + h * 0.05f, cx, cy + h * 0.15f, silver);
        gfx_quad(cx, cy - h * 0.1f, cx + h * 0.55f, cy - h * 0.38f, cx + h * 0.42f, cy + h * 0.05f, cx, cy + h * 0.15f, silver);
        gfx_ellipse(cx, cy + h * 0.05f, h * 0.13f, h * 0.3f, 0, silver);
        gfx_circle(cx + h * 0.04f, cy - h * 0.3f, h * 0.1f, silver);
        gfx_tri(cx - h * 0.14f, cy + h * 0.32f, cx + h * 0.14f, cy + h * 0.32f, cx, cy + h * 0.5f, silver);
        break;
    }
    default:          /* one silver star, then two */
        if (r == 6) insignia_star(x + h * 0.5f, y + h * 0.52f, h * 0.5f, silver);
        else { insignia_star(x + h * 0.05f, y + h * 0.52f, h * 0.46f, silver); insignia_star(x + h * 0.95f, y + h * 0.52f, h * 0.46f, silver); }
        break;
    }
}
