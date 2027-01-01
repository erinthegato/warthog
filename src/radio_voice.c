/* radio_voice.c - matches the text on the radio box to one of the spoken radio lines.
 *
 * Every line the game says on the radio has a recorded voice line (snd/rv_<name>.ogg, made by
 * tools/make_radio_tts.py from the list in tools/radio_lines.py, which also writes radio_voices_gen.h).
 * radio_voice() looks for the line that fits the text; radio_voice_say() turns that line into the words
 * that are spoken (the parts that change in the text, such as a bearing or a grid, are filled in).
 *
 * A pattern is the radio text with its changeable parts written as markers: a byte 0x80+N starts part N and
 * the byte after it (0x90+kind) says what the part matches:
 *   kind 0  a number: digits, and the marks inside one (45.2, 2,000, 02/20, and "12-07" in a grid)
 *   kind 1  anything up to the next fixed words (at least one character)
 *   kind 2  one of the eight compass words ("north", "north-east" ...); spoken as "north east"
 *   kind 3  a callsign or name: anything without a comma ("Warthog 2", "Maj. Gen. Smith")
 * The fixed text between the parts must match exactly. The first pattern that matches the whole text wins,
 * so the list has the exact lines before the ones with parts, and within those the more specific first. */
#include <stdio.h>
#include <string.h>
#include "radio_voice.h"
#include "radio_voices_gen.h"

static const char *const DIR_WORD[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
/* (ends_word() stops "north" matching the start of "north-east") */
static const char *const DIR_SPEECH[8] = {"north", "north east", "east", "south east", "south", "south west", "west", "north west"};

static const char *const pats[RV_COUNT] = {
#define X(name, voice, pat, say) pat,
    RV_LINES(X)
#undef X
};

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int ends_word(char c) { return c == 0 || c == ' ' || c == ',' || c == '.' || c == '!' || c == '?' || c == ')' || c == ':'; }

/* "2.5 km" is spoken "2.5 kilometres", "1 km" as "1 kilometre" */
static void say_km(char *out, int n)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s", out);
    out[0] = 0;
    for (char *q = buf; *q; ) {
        char *km = strstr(q, " km");
        int k = km ? (int)(km - q) : -1;
        int unit = k >= 1 && k <= 5 && (km[3] == 0 || km[3] == '.' || km[3] == ',' || km[3] == ' ' || km[3] == ')' || km[3] == ':');
        size_t l = strlen(out);
        if (unit) {
            snprintf(out + l, (size_t)n - l, "%.*s %s", k, q, k == 1 && q[0] == '1' ? "kilometre" : "kilometres");
            q = km + 3;
        } else {
            if (l + 1 < (size_t)n) { out[l] = *q; out[l + 1] = 0; }
            q++;
        }
    }
}

/* Matching: the pattern is walked from the start against the text.
 *  - fixed text must match exactly
 *  - at a part, the fixed piece that follows the part in the pattern is looked for; earlier positions are
 *    the candidates for the part's words: every word end (a space or the end), or the end of the number /
 *    compass word for the kinds that have one.
 *  - the words of the part are tried shortest first; if the rest of the line does not fit from there, the
 *    next longer run is tried. A text position that already failed at a part place is not tried again. */
#define RV_FAIL 2048
static int fail_ti[RV_FAIL], fail_pi[RV_FAIL], fail_n;   /* text and pattern places that already failed */


/* returns the lengths the part from text[ti] can take, shortest first */
static int part_runs(int kind, const char *text, int ti, int *lens, int max)
{
    const char *t = text + ti;
    int n = 0;
    if (kind == 0) {
        /* a number: digits, and the marks inside one (4.2, 2,000, 08/26, 12-07) */
        int k = 0;
        while (is_digit(t[k])) k++;
        if (!k) return 0;
        while (1) {
            char c = t[k];
            if ((c == '.' || c == ',' || c == '/' || c == '-') && is_digit(t[k + 1])) {
                k++;
                while (is_digit(t[k])) k++;
            } else break;
        }
        lens[n++] = k;
    } else if (kind == 2) {
        /* a compass word */
        for (int k = 0; k < 8; k++) {
            int l = (int)strlen(DIR_WORD[k]);
            if (strncmp(t, DIR_WORD[k], (size_t)l) == 0 && ends_word(t[l])) { lens[n++] = l; break; }
        }
    } else if (kind == 3 && ti == 0) {
        /* the speaker's callsign: everything up to the first comma, or a word of it */
        const char *cm = strchr(t, ',');
        int k = cm ? (int)(cm - t) : (int)strlen(t);
        for (int r = 1; r < k && n < max; r++) if (t[r] == ' ') lens[n++] = r;
        if (k > 0 && n < max) lens[n++] = k;
    } else {
        /* words: the part ends at a space, a full stop, "!" or "?" (shortest first). It may take a comma
         * inside it ("Anvil Strip (ANVL)" is one part), but never ends at a comma: the comma and space that
         * follow the part in the line are its fixed text. */
        for (int k = 1; t[k]; k++) {
            /* a part may end right before a comma: the comma and space that follow it in the line
             * are its fixed text ("Runway 36, wind ...") */
            if (t[k] == ',') { if (n < max) lens[n++] = k; continue; }
            if (!(t[k] == ' ' || t[k] == '.' || t[k] == '!' || t[k] == '?')) continue;
            if (n < max) lens[n++] = k;
            int j = k;
            while (t[j] && t[j] != ' ' && t[j] != '.' && t[j] != '!' && t[j] != '?' && t[j] != ')' && j < k + 40) j++;
            if (j > k && t[j] == ' ' && n < max) lens[n++] = j;
        }
        int len = (int)strlen(t);
        if (len > 0 && (n == 0 || lens[n - 1] != len) && n < max) lens[n++] = len;
    }
    return n;
}

static int match_from(const char *pat, const char *text, int pi, int ti, RadioParts *p)
{
    unsigned char c;
    while (1) {
        c = (unsigned char)pat[pi];
        if (!c) return !text[ti];
        if (c >= 0x80 && c < 0x90 && pat[pi + 1]) break;
        if (text[ti] != pat[pi]) return 0;
        pi++; ti++;
    }
    int id = c - 0x80, kind = (unsigned char)pat[pi + 1] - 0x90;
    if (id >= RV_PARTS || ti > 511 || pi > 511) return 0;
    int q = pi + 2;
    /* the fixed text after the part, up to the next part or the end */
    int lit = q;
    while (pat[lit] && !((unsigned char)pat[lit] >= 0x80 && (unsigned char)pat[lit] < 0x90 && pat[lit + 1])) lit++;
    int llen = lit - q;
    for (int k = 0; k < fail_n; k++) if (fail_ti[k] == ti && fail_pi[k] == pi) return 0;
    int lens[512], n = part_runs(kind, text, ti, lens, 512);
    for (int k = 0; k < n; k++) {
        int l = lens[k];
        const char *nxt = text + ti + l;
        if (strncmp(nxt, pat + q, (size_t)llen) != 0) continue;
        RadioParts save = *p;
        int l2 = l > 47 ? 47 : l;
        memcpy(p->w[id], text + ti, (size_t)l2);
        p->w[id][l2] = 0;
        p->kind[id] = kind + 1;
        p->dsw[id] = 0;
        if (kind == 2) for (int d = 0; d < 8; d++) if ((int)strlen(DIR_WORD[d]) == l && strncmp(text + ti, DIR_WORD[d], (size_t)l) == 0) p->dsw[id] = d;
        if (id + 1 > p->n) p->n = id + 1;
        if (match_from(pat, text, q + llen, ti + l + llen, p)) return 1;
        *p = save;
    }
    if (fail_n < RV_FAIL) { fail_ti[fail_n] = ti; fail_pi[fail_n] = pi; fail_n++; }
    return 0;
}

int radio_voice(const char *text, RadioParts *parts)
{
    if (!text || !text[0]) return -1;
    for (int i = 0; i < RV_COUNT; i++) {
        RadioParts p;
        memset(&p, 0, sizeof p);
        p.line = i;
        fail_n = 0;   /* the memo is cleared for each line: the pattern differs */
        if (match_from(pats[i], text, 0, 0, &p)) {
            if (parts) *parts = p;
            return i;
        }
    }
    return -1;
}

const char *radio_line_name(int line)
{
    static const char *const names[RV_COUNT] = {
#define X(name, voice, pat, say) name,
        RV_LINES(X)
#undef X
    };
    return line >= 0 && line < RV_COUNT ? names[line] : "";
}

int radio_voice_of(int line)
{
    static const int voice[RV_COUNT] = {
#define X(name, voice, pat, say) voice,
        RV_LINES(X)
#undef X
    };
    return line >= 0 && line < RV_COUNT ? voice[line] : -1;
}

void radio_voice_file(int line, char *out, int n)
{
    if (n <= 0) return;
    if (line < 0 || line >= RV_COUNT) { out[0] = 0; return; }
    snprintf(out, (size_t)n, "rv_%s", radio_line_name(line));
}

void radio_voice_play(int line, const RadioParts *p, char *out, int n)
{
    if (n <= 0) return;
    if (p && p->play && p->play[0]) { snprintf(out, (size_t)n, "%s", p->play); return; }
    radio_voice_file(line, out, n);
}

const char *radio_voice_say(int line, const RadioParts *p, char *out, int n)
{
    static const char *const say[RV_COUNT] = {
#define X(name, voice, pat, text) text,
        RV_LINES(X)
#undef X
    };
    if (!out || n <= 0) return "";
    out[0] = 0;
    if (line < 0 || line >= RV_COUNT) return out;
    int o = 0;
    for (const char *q = say[line]; *q; ) {
        if (*q == '<' && is_digit(q[1]) && q[2] == '>') {
            int k = q[1] - '0';
            q += 3;
            const char *w = "";
            if (p && k < RV_PARTS && p->kind[k]) w = p->kind[k] == 3 ? DIR_SPEECH[p->dsw[k] & 7] : p->w[k];
            int l = (int)strlen(w);
            if (l > n - 1 - o) l = n - 1 - o;
            memcpy(out + o, w, (size_t)l);
            o += l;
        } else {
            if (o < n - 1) out[o++] = *q;
            q++;
        }
    }
    out[o] = 0;
    say_km(out, n);
    return out;
}
