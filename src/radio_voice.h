/* radio_voice.h - the spoken radio lines: matching the text on the radio box to its recorded voice line. */
#ifndef RADIO_VOICE_H
#define RADIO_VOICE_H

#define RV_PARTS 5          /* the most changeable parts one line has ("{0}, Magic. {1}, {2} of you ... {3}") */

typedef struct {
    int line;               /* which line (RV_LINES in radio_voices_gen.h), -1 none */
    int n;                  /* how many parts the line has */
    char w[RV_PARTS][48];   /* each part as it is written on the radio box */
    int kind[RV_PARTS];     /* 1 number, 2 compass word, 3 name or other words (0 = part not there) */
    int dsw[RV_PARTS];      /* for kind 2: which compass word (0...7) */
    const char *play;       /* the clip to play (the line's own, or a different one when its text is not voiced) */
} RadioParts;

/* the line that fits the text (the whole text must match), or -1 when no line fits */
int radio_voice(const char *text, RadioParts *parts);
const char *radio_line_name(int line);                 /* the line's name ("magic_clean") */
int radio_voice_of(int line);                          /* the voice (V_*) of a line */
const char *radio_voice_name(int line);                /* the line's name ("magic_clean") */
void radio_voice_file(int line, char *out, int n);     /* the clip's name in snd: "rv_magic_clean" */
/* the words the voice says for a line: its text with the parts filled in */
const char *radio_voice_say(int line, const RadioParts *parts, char *out, int n);
/* the clip to play for a line: radio_voice_file() of the line, or the clip the line chose (parts->play) */
void radio_voice_play(int line, const RadioParts *parts, char *out, int n);

#endif
