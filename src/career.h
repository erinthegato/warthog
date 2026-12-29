/* career.h - your pilot's career across wars: the rank, the medals and the logbook.
 *
 * A war's score is banked into the career when the next war starts, so your rank goes on from war to
 * war. Medals are won once in a career. The logbook keeps a line for each sortie (the newest
 * CAREER_LOG of them). Kept in career.bin, apart from the war, so a new war never clears it. */
#ifndef CAREER_H
#define CAREER_H

#include "platform.h"

#define CAREER_LOG 150
#define CAREER_MEDALS 12          /* the same as CAMP_MEDALS */

/* how a sortie's wingman came out of it */
enum { LW_NONE, LW_HOME, LW_HURT, LW_LOST };

typedef struct {
    short war, day;               /* war number (from 1) and day of that war */
    unsigned char type, result, when, sky;   /* MIS_*, 0 failed .. 2 done, WHEN_*, SKY_* */
    unsigned char wing_state, crashed, rescue, pad;
    short kills, migs, score, damage, mins;
    char wing[12];                /* the wingman's callsign ("" for none) */
} LogEntry;

typedef struct {
    int wars, won, lost;          /* wars finished before this one */
    int score;                    /* the banked score of those wars */
    unsigned medals;              /* a bit for each medal won in the career */
    short medal_war[CAREER_MEDALS], medal_day[CAREER_MEDALS];   /* when each was won */
    int sorties;                  /* of the wars before this one */
    float flight_secs;
    int kills;
    short medal_count[CAREER_MEDALS];   /* how many times each was won (once a war at most) */
    int log_n;                    /* sorties logged in all (entry i is at log[i % CAREER_LOG]) */
    LogEntry log[CAREER_LOG];
} Career;

extern Career CAREER;

void career_load(void);           /* at start-up (a new career if there is no file or it is damaged) */
void career_save(void);
void career_clear(void);          /* a new career (tests) */
int career_war(void);             /* the number of the war now being fought */
/* a war is over or given up: what it came to goes into the career. won: 1 won, -1 lost, 0 neither */
void career_bank(int score, int won, int sorties, float flight_secs, int kills);
/* a sortie goes into the logbook */
void career_log(const LogEntry *e);
/* medals in 'bits' were won today (war day 'day'); the first time each is won is kept */
void career_medals(unsigned bits, int day);
int career_log_count(void);       /* entries kept */
const LogEntry *career_log_get(int i);   /* 0 = the newest */

#endif
