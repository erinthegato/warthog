/* career.c - the rank, medals and logbook kept across wars (see career.h) */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "career.h"
#include "game.h"
#include "campaign.h"

#define CAREER_MAGIC 0x52524143u   /* "CARR" */
#define CAREER_VERSION 1

Career CAREER;
#define K CAREER

static void path(char *out, int n) { snprintf(out, n, "%scareer.bin", plat_data_dir()); }

void career_clear(void) { memset(&K, 0, sizeof K); }

void career_save(void)
{
    if (G.practice) return;
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p);
    FILE *f = save_open(p);
    if (!f) return;
    unsigned head[2] = {CAREER_MAGIC, CAREER_VERSION};
    fwrite(head, sizeof head, 1, f);
    fwrite(&K, sizeof K, 1, f);
    save_close(f, p);
}

/* anything the game never writes means the file is damaged */
static int career_ok(void)
{
    if (K.wars < 0 || K.won < 0 || K.score < -100000000 || K.score > 100000000 || K.sorties > 100000000 || K.kills > 100000000 || K.lost < 0 || K.won + K.lost > K.wars || K.wars > 100000) return 0;
    if (K.sorties < 0 || K.kills < 0 || K.log_n < 0 || !isfinite(K.flight_secs) || K.flight_secs < 0) return 0;
    K.medals &= (1u << CAREER_MEDALS) - 1;
    for (int i = 0; i < CAREER_MEDALS; i++) {
        if (K.medal_count[i] < 0) return 0;
        if (((K.medals >> i) & 1) != (K.medal_count[i] > 0)) return 0;
    }
    for (int i = 0; i < CAREER_LOG; i++) {
        LogEntry *e = &K.log[i];
        if (i >= K.log_n) continue;
        if (e->result > 2 || e->type >= MIS_TYPES || e->when >= WHEN_COUNT || e->sky >= SKY_COUNT || e->wing_state > LW_LOST || !memchr(e->wing, 0, sizeof e->wing)) return 0;
    }
    return 1;
}

void career_load(void)
{
    char p[256];
    path(p, sizeof p);
    FILE *f = load_open(p);
    unsigned head[2] = {0, 0};
    int ok = 0;
    if (f) {
        ok = fread(head, sizeof head, 1, f) == 1 && head[0] == CAREER_MAGIC && head[1] == CAREER_VERSION && fread(&K, sizeof K, 1, f) == 1;
        fclose(f);
    }
    if (!ok || !career_ok()) career_clear();
}

int career_war(void) { return K.wars + 1; }

static int add_capped(int a, int b)
{
    long long v = (long long)a + b;
    return v > 100000000 ? 100000000 : v < -100000000 ? -100000000 : (int)v;
}

void career_bank(int score, int won, int sorties, float flight_secs, int kills)
{
    if (K.wars < 100000) K.wars++;
    K.score = add_capped(K.score, score);
    K.sorties = add_capped(K.sorties, sorties > 0 ? sorties : 0);
    if (isfinite(flight_secs) && flight_secs > 0 && flight_secs < 1e9f) K.flight_secs += flight_secs;
    K.kills = add_capped(K.kills, kills > 0 ? kills : 0);
    if (won > 0 && K.won < K.wars) K.won++;
    if (won < 0 && K.won + K.lost < K.wars) K.lost++;
    career_save();
}

void career_log(const LogEntry *e)
{
    K.log[K.log_n % CAREER_LOG] = *e;
    K.log[K.log_n % CAREER_LOG].wing[sizeof e->wing - 1] = 0;
    K.log_n++;
    if (K.log_n >= 1000000000) K.log_n = CAREER_LOG + K.log_n % CAREER_LOG;   /* never wraps round */
}

void career_medals(unsigned bits, int day)
{
    for (int i = 0; i < CAREER_MEDALS; i++) {
        if (!((bits >> i) & 1)) continue;
        if (K.medal_count[i] < 30000) K.medal_count[i]++;
        if ((K.medals >> i) & 1) continue;
        K.medals |= 1u << i;
        K.medal_war[i] = (short)career_war();
        K.medal_day[i] = (short)day;
    }
}

int career_log_count(void) { return K.log_n < CAREER_LOG ? K.log_n : CAREER_LOG; }

const LogEntry *career_log_get(int i)
{
    if (i < 0 || i >= career_log_count()) return NULL;
    return &K.log[(K.log_n - 1 - i) % CAREER_LOG];
}
