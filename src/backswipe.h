/* the Vita's rear touchpad zooms the cockpit view when a finger swipes up or down on it.
 * Hands rest on the back while holding the Vita, so a finger only counts once it moves quickly
 * and mostly up or down soon after it touches; a finger that just sits there, or creeps, never
 * zooms, however long it stays. Kept apart from the Vita code so the tests can drive it. */
#ifndef BACKSWIPE_H
#define BACKSWIPE_H

#define BS_FINGERS 6

typedef struct {
    int id;            /* the touch's id from the touchpad, -1 for a free slot */
    float x0, y0;      /* where it came down */
    float y_last;      /* where it was last frame */
    float age;         /* seconds since it came down */
    int state;         /* 0 not decided yet, 1 swiping (zooms), 2 resting (never zooms) */
    int seen;
} BsFinger;

typedef struct { BsFinger f[BS_FINGERS]; } BackSwipe;

void backswipe_reset(BackSwipe *s);
/* n touches this frame (ids and positions in the touchpad's own units, y grows downward);
 * returns how much to zoom this frame (1.1 = 10 % closer), or 0 when nothing swipes */
float backswipe_update(BackSwipe *s, int n, const int *id, const float *x, const float *y, float dt);

#endif
