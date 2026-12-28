/* the Vita's rear touchpad zooms the cockpit view when a finger swipes up or down on it.
 * Hands rest on the back while holding the Vita, so a finger only counts while it moves quickly
 * and mostly up or down. A finger that just sits there, or creeps, never zooms, but the same finger
 * can rest and then swipe without lifting first. Kept apart from the Vita code so the tests can drive it. */
#ifndef BACKSWIPE_H
#define BACKSWIPE_H

#define BS_FINGERS 6

typedef struct {
    int id;            /* the touch's id from the touchpad, -1 for a free slot */
    float ax, ay;      /* where it was a moment ago (the start of the movement being judged) */
    float at;          /* seconds since then */
    float y_last;      /* where it was last frame */
    float still;       /* seconds it has hardly moved while swiping */
    int state;         /* 0 resting or not decided, 1 swiping (zooms) */
    int swiped;        /* it swiped at least once since it came down */
    int seen;
} BsFinger;

typedef struct { BsFinger f[BS_FINGERS]; } BackSwipe;

/* what the rear touchpad did since the game started, for the Vita test log */
typedef struct {
    int touches;       /* fingers that came down */
    int swipes;        /* swipes that started */
    int zoomed;        /* frames the cockpit view zoomed from a swipe */
    int ignored;       /* frames a swipe could not zoom (not in the cockpit view, a side screen up, ...) */
    int most;          /* most fingers at once */
    float x_lo, x_hi, y_lo, y_hi;   /* the range of positions the pad reported */
    char last[64];     /* the last thing that happened, in words */
} BackSwipeStats;
extern BackSwipeStats bs_stats;

void backswipe_reset(BackSwipe *s);
/* n touches this frame (ids and positions in the touchpad's own units, y grows downward);
 * returns how much to zoom this frame (1.1 = 10 % closer), or 0 when nothing swipes */
float backswipe_update(BackSwipe *s, int n, const int *id, const float *x, const float *y, float dt);

#endif
