#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include "backswipe.h"

/* The rear touchpad reports about 1920 x 780 units (y from about 108 to 889 on a real Vita).
 * A finger starts a swipe when it travels BS_START up or down, at least twice as far as sideways,
 * within BS_WINDOW seconds: that is a quick stroke, about 200 units a second or more. Slower
 * movement starts the measuring again, so a resting hand or a creeping finger never adds up to a
 * swipe. A swiping finger that stops for BS_STOP seconds is back to resting, and can swipe again
 * without lifting. Four or more fingers at once is a hand gripping the back: nothing zooms. */
#define BS_START   50.0f
#define BS_WINDOW  0.25f
#define BS_STOP    0.2f
#define BS_PER_UNIT 0.0025f   /* a stroke of 300 units (a fingertip's reach) zooms about 2 times */

BackSwipeStats bs_stats = {0, 0, 0, 0, 0, 1e9f, -1e9f, 1e9f, -1e9f, "nothing yet"};

void backswipe_reset(BackSwipe *s)
{
    for (int i = 0; i < BS_FINGERS; i++) s->f[i].id = -1;
}

float backswipe_update(BackSwipe *s, int n, const int *id, const float *x, const float *y, float dt)
{
    BackSwipeStats *st = &bs_stats;
    if (n > st->most) st->most = n;
    for (int i = 0; i < BS_FINGERS; i++) s->f[i].seen = 0;
    float move = 0;   /* how far the swiping fingers went up this frame, in pad units */
    for (int k = 0; k < n; k++) {
        if (x[k] < st->x_lo) st->x_lo = x[k];
        if (x[k] > st->x_hi) st->x_hi = x[k];
        if (y[k] < st->y_lo) st->y_lo = y[k];
        if (y[k] > st->y_hi) st->y_hi = y[k];
        BsFinger *f = NULL;
        for (int i = 0; i < BS_FINGERS; i++) if (s->f[i].id == id[k]) { f = &s->f[i]; break; }
        if (!f) {   /* a new finger */
            for (int i = 0; i < BS_FINGERS; i++) if (s->f[i].id < 0) { f = &s->f[i]; break; }
            if (!f) continue;
            f->id = id[k]; f->ax = x[k]; f->ay = y[k]; f->at = 0; f->y_last = y[k];
            f->still = 0; f->state = 0; f->swiped = 0;
            st->touches++;
            snprintf(st->last, sizeof st->last, "finger down at %.0f, %.0f", x[k], y[k]);
        } else f->at += dt;
        f->seen = 1;
        float step = y[k] - f->y_last;
        if (f->state == 0) {
            float dx = fabsf(x[k] - f->ax), dy = fabsf(y[k] - f->ay);
            if (dy > BS_START && dy > 2 * dx && n < 4) {
                f->state = 1; f->swiped = 1; f->still = 0;
                st->swipes++;
                snprintf(st->last, sizeof st->last, "swipe %s from y %.0f", y[k] < f->ay ? "up" : "down", f->ay);
                /* the movement that started it counts, less the dead start, so a short stroke still zooms */
                step = y[k] - (f->ay + (y[k] > f->ay ? BS_START : -BS_START));
            } else if (f->at > BS_WINDOW || dx > BS_START) {
                /* too slow or sideways: judge again from here */
                f->ax = x[k]; f->ay = y[k]; f->at = 0;
            }
        } else {
            if (fabsf(step) < 3.0f) f->still += dt; else f->still = 0;
            if (f->still > BS_STOP || n >= 4) {   /* it stopped: resting again until it moves quickly */
                f->state = 0; f->ax = x[k]; f->ay = y[k]; f->at = 0;
            }
        }
        if (f->state == 1) move -= step;
        f->y_last = y[k];
    }
    for (int i = 0; i < BS_FINGERS; i++)
        if (s->f[i].id >= 0 && !s->f[i].seen) {
            if (!s->f[i].swiped) snprintf(st->last, sizeof st->last, "finger up without a swipe");
            s->f[i].id = -1;
        }
    if (move == 0) return 0;
    return expf(move * BS_PER_UNIT);
}
