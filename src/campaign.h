/* campaign.h - the dynamic campaign: a Cold War gone hot.
 *
 * The (made-up) Kessar Pact has crossed the border. A front line runs across the map some way from
 * your base; each sortie you pick a mission from the briefing, load the jet, fly it and land back at
 * base for the debrief. Good sorties push the front back, bad ones let it come closer, and the next
 * missions are made from where the front is now. Kept in its own file (campaign.bin) next to the save. */
#ifndef CAMPAIGN_H
#define CAMPAIGN_H

#include "platform.h"

enum { MIS_CAS, MIS_STRIKE, MIS_CONVOY, MIS_SAMHUNT, MIS_ESCORT, MIS_CSAR, MIS_SPOTTER,
       MIS_RANDOM,   /* first strategic type: the daily offers pick from MIS_STRIKE..MIS_RANDOM-1 */
       MIS_AIRFIELD = MIS_RANDOM, MIS_FACTORY, MIS_SUPPLY, MIS_TYPES };
/* where the current sortie stands */
/* CS_LOST: the mission went wrong (helicopters down, pilot taken) but you are still flying home */
enum { CS_NONE, CS_ACTIVE, CS_DONE, CS_FAILED, CS_LOST };

#define CAMP_OFFERS 3
/* when a sortie flies and in what weather */
enum { WHEN_DAY, WHEN_DAWN, WHEN_DUSK, WHEN_NIGHT, WHEN_COUNT };
enum { SKY_CLEAR, SKY_CLOUDY, SKY_RAIN, SKY_FOG, SKY_COUNT };
/* how the war ends: take the Pact headquarters, or lose the base */
enum { WAR_ON, WAR_WON, WAR_LOST };
#define CAMP_HQ_KM 58.0f      /* the Pact headquarters: this far from the base toward the enemy */
#define CAMP_BASE_FALLS 15.0f /* the Pact takes the base once the front is this close to it */
#define CAMP_RADIO 3          /* radio lines kept on screen */

typedef struct {
    int type;                 /* MIS_* */
    double x, z;              /* middle of the target area */
    float axis;               /* toward the enemy here (radians, 0 = north) */
    float road;               /* the convoy's road */
    char grid[12];            /* "NK 12-07" */
    int loadout;              /* the suggested loadout (LO_*) */
    int threat;               /* 0 light .. 2 heavy */
    int need;                 /* how many targets to destroy */
} Mission;

/* the front is kept in sectors 10 km wide, across the way to the enemy: each one moves on its own */
#define CAMP_SECTORS 9
#define CAMP_SECTOR_KM 10.0f
#define CAMP_RANKS 8
#define CAMP_MEDALS 10
#define CAMP_MIG_KILLS 7     /* Pilot.kills[7]: enemy fighters (0..6 are the ground TGT_* kinds) */
/* your pilot record, kept across the war */
typedef struct {
    float flight_secs;
    int kills[8];             /* enemies you destroyed yourself, by TGT_* kind */
    int wing_kills, wing_lost, rescues, fr_hits, helos_home, landings, crashes, rounds, stores;
    unsigned medals;          /* a bit for each medal won */
} Pilot;

typedef struct {
    /* ---- kept in campaign.bin ---- */
    int day;                  /* day of the war (starts at 1) */
    float axis;               /* from the base toward the enemy */
    float front_km;           /* how far the front line is from the base */
    int sorties, wins, losses;
    int score;
    int64_t base_cell;        /* the base you fly from */
    Mission offer[CAMP_OFFERS];
    float sector[CAMP_SECTORS];   /* how far the front is from the base in each sector (km) */
    Pilot rec;                
    int wing_off;             /* fly without a wingman */
    unsigned char offer_when[CAMP_OFFERS], offer_sky[CAMP_OFFERS];   /* each offer's time of day and weather */
    int strip_on;             /* the forward strip (Anvil) is open */
    float strip_hdg;          /* its runway */
    double strip_x, strip_z;  /* its middle */
    int over;                 /* the war is over: WAR_WON or WAR_LOST (WAR_ON while it goes on) */
    int slept_day;            /* the day you last went to bed in the barracks (0: not yet) */
    int focus;                /* the sector you asked ops for missions in (-1: anywhere on the front) */
    int atk_sector, atk_day;  /* the Pact's next attack: in which sector (-1: none planned) and on which day */
    float atk_power;          /* how far it pushes the front back if nobody stops it (km) */
    int flown_day[CAMP_SECTORS];   /* the last day you flew a sortie in each sector (0: never) */
    /* ---- this sortie (not kept) ---- */
    int end_now;              /* this debrief ends the war: WAR_WON or WAR_LOST */
    int atk_result;           /* the Pact attacked today: 1 you stopped it, 2 you slowed it, 3 it broke through (0: no attack) */
    float atk_km;             /* how far it pushed the front back */
    float front_after[CAMP_SECTORS];  /* where the front will be after this debrief */
    int war_sector;           /* where the ground war moved the front by itself today */
    float war_change;
    float sortie_secs;
    int wing_called, wing_kills, wing_lost, crashed;
    int my_kills[8];
    int rank_up;              /* the new rank, or -1 */
    unsigned medal_new;
    int state;                /* CS_* */
    Mission m;
    int m_when, m_sky;        /* this sortie's time of day and weather */
    int airborne;             /* took off since the sortie started */
    int enemies, friendlies;  /* how many were put down */
    int fr_lost;              /* friendlies hit by you */
    int rounds0, count0[8];   /* ammo when the sortie started */
    int step;                 /* where the radio story is */
    float step_t, quiet_t;
    int last_enemies, last_friendlies;
    char why[64];             /* why it failed */
    struct { char who[24]; char text[120]; float t; } radio[CAMP_RADIO];
    char prompt[80];          /* what to do next */
    /* the debrief */
    int result;               /* 0 failed, 1 partly done, 2 done */
    float front_change;
    int killed, gained, rounds_used, stores_used;
    int damage, hits_taken, launches;   /* what the enemy did to you */
    float launch_t;                     /* time since the last "missile launch" call */
    /* helicopters (escort and rescue) */
    int helos_total, helos_lost;
    int hhits[3], hlaunch[3], hdown[3];
    float hcall_t;
    int pilot, rescued;                 /* the downed pilot's target, and whether they were picked up */
    int rescue_who;                     /* a combat rescue for one of your squadron (roster.h), or -1 */
    int pilot_taken;                    /* the downed pilot was captured or killed on this rescue */
    /* your wingman on this sortie (roster.h): who, and what the debrief will give them */
    int wing_pilot, wing_level_up, wing_xp, wing_rest;
    double wing_x, wing_z;              /* where it came down, if it did */
    double hx, hz;                      /* where the helicopters start */
    /* airborne spotter: you mark targets with rockets, Hawg flight bombs them */
    int runs_left, runs_called, blasts0, found, bad_marks;
    float mark_t;                       /* since the last "can't use that mark" call */
    /* enemy fighters: when in the sortie they come (sortie seconds, or -1 not today) */
    float mig_at;
    int mig_called, mig_kills;
    /* enemy attack helicopters: when they come over the battle (sortie seconds, or -1 not today) */
    float ehelo_at;
    int ehelo_called;
    /* the forward strip on this sortie */
    int winch_called, bingo_called;     /* Magic sent you to the strip: out of weapons, low on fuel */
    int strip_mark;                     /* the strip's marker is on the HUD */
    int strip_landed;                   /* parked there now (until you take off again) */
    int strip_stops;                    /* times you landed there */
    /* the strategic target of this sortie (war.c): kind 0 airfield 1 factory 2 route, and its id */
    int war_kind, war_id;
} Campaign;

extern Campaign CAMP;

void campaign_new(void);       /* a new war (new game) */
/* the front's sectors, A to I across it from left to right */
const char *campaign_sector_name(int k);
int campaign_sector_of(const Mission *m);
void campaign_set_focus(int k);   /* ops plans the missions in sector k (-1: anywhere); new offers */
int campaign_attack_soon(void);   /* the Pact attack is today (2) or tomorrow (1), or not soon (0) */
void campaign_next_war(void);  /* the last war ended: a new one, with the same squadron */
const char *campaign_downed_name(const Mission *m);   /* the downed pilot on a combat rescue */
int campaign_offer_index(const Mission *m);           /* which offer m is (-1 for none) */
void campaign_load(void);      /* after a save is loaded (or a fresh one if there is none) */
void campaign_save(void);
void campaign_update(float dt);    /* every frame while flying */
void campaign_hud(int cockpit);    /* the radio, the prompt and the marker on the HUD */
void campaign_say(const char *who, const char *text);   /* a call on the radio box (the radio menu uses it) */
/* the same, with a recorded clip named by the caller (snd/<clip>.ogg), e.g. the ATIS */
void campaign_say_voice(const char *who, const char *text, const char *clip);
const char *campaign_last_caller(void);   /* who on the mission spoke last, or NULL */
int campaign_talking(void);   /* the newest radio message is being spoken now */
int campaign_voice(const char *who, float *pitch);   /* the radio voice (SND_VOICE_*) and its pitch for a speaker */
/* called once audio_init() has run (the game calls it at start-up): messages with a recorded clip play it */
void campaign_radio_settle(void);
/* 1 if radio message i (0 is the newest) is playing a recorded voice line, so the chatter loop is not played under it */
int campaign_radio_spoken(int i);
int campaign_say_again(void);             /* they repeat their last call; 0 if there is none */
const char *campaign_prompt(void);        /* what to do next on this sortie, or NULL */
int campaign_at_base(void);
/* you went to bed in the barracks: 1 if it was a day off (you slept again without flying), which
 * moves the war on a day with new missions. Saving is up to the caller. */
int campaign_sleep(void);        /* parked at the campaign base (the briefing is open here) */
const char *campaign_type_name(int type);
/* the briefing lines for an offer (n lines into out, returns how many) */
int campaign_brief(const Mission *m, char out[][96], int max);
void campaign_pick(int i);         /* chose a mission: the loadout screen comes next */
void campaign_start(void);         /* the loadout is done: fly */
void campaign_abort(void);         /* give up this sortie (no debrief) */
int campaign_want_debrief(void);   /* the sortie is over and the jet is parked at base */
void campaign_debrief_begin(void); /* work out the results for the debrief screen */
void campaign_finish(void);        /* after the debrief: move the front, new offers, save */
void campaign_set_offer(int i, int type);   /* make offer i a mission of this type (the tests use it): day, clear */
/* choose a strategic target (kind 0 enemy airfield 1 factory 2 supply line, id) for the next sortie */
void campaign_pick_target(int kind, int id);
void campaign_set_conditions(int i, int when, int sky);   /* the tests: offer i's time of day and weather */
const char *campaign_when_name(int when);  /* "Dusk" */
const char *campaign_sky_name(int sky);    /* "Rain" */
float campaign_when_hour(int when);
int campaign_weather(int setting);         /* the sky's weather mode: the sortie's while one is on, else setting */        /* the hour a sortie at that time of day takes off */
/* the front line and the target on the world map */
void campaign_map(void (*to_screen)(double x, double z, float *px, float *py));
const char *campaign_dir_word(float ang);   /* "north-east" */
/* the forward strip: put it where the front is now (force), or move it if the front left it too
 * close or too far behind; 0 kept, 1 moved, 2 closed, 3 opened again */
int campaign_place_strip(int force);
void campaign_mark_strip(void);             /* show the strip's marker on the HUD (Magic gave a vector) */
float campaign_front_at(float across_km);   /* the front's distance from base this far sideways */
/* the war map: the front line (and where it will be after the debrief), the base and the offers */
void campaign_war_map(float x, float y, float w, float h, int after, int sel);
float campaign_hq_across(void);             /* the Pact headquarters: km sideways from the line to the enemy */
float campaign_hq_to_go(void);              /* km the front still has to move to reach the headquarters */
float campaign_base_margin(void);           /* km between the front and the point where the base falls */
int campaign_kills(void);                   /* everything you destroyed in this war, MiGs included */
int campaign_rank(int score);
const char *campaign_rank_name(int rank);
const char *campaign_rank_short(int rank);
int campaign_rank_score(int rank);          /* the score that rank needs */
int campaign_career_score(void);            /* the score of every war so far: what your rank goes by */
void campaign_insignia(float x, float y, float h, int rank);   /* the rank's insignia, h high, (x, y) its top left */
const char *campaign_medal_name(int i);
const char *campaign_medal_why(int i);
u32 campaign_medal_colour(int i);

#endif
