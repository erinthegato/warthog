#include <math.h>
#include <stddef.h>
#include "backswipe.h"

/* the rear touchpad reports about 1920 x 890 units. A swipe must travel this far up or down,
 * at least twice as far as it goes sideways, within the first part of a second after the finger
 * comes down. After that the finger is taken as resting and is ignored until it lifts. */
#define BS_START   90.0f
#define BS_WINDOW  0.45f
#define BS_PER_UNIT 0.0015f   /* a swipe most of the way up the pad zooms about 2.2 times */

void backswipe_reset(BackSwipe *s)
{
    for (int i = 0; i < BS_FINGERS; i++) s->f[i].id = -1;
}

float backswipe_update(BackSwipe *s, int n, const int *id, const float *x, const float *y, float dt)
{
    for (int i = 0; i < BS_FINGERS; i++) s->f[i].seen = 0;
    float move = 0;   /* how far the swiping fingers went up this frame, in pad units */
    for (int k = 0; k < n; k++) {
        BsFinger *f = NULL;
        for (int i = 0; i < BS_FINGERS; i++) if (s->f[i].id == id[k]) { f = &s->f[i]; break; }
        if (!f) {   /* a new finger */
            for (int i = 0; i < BS_FINGERS; i++) if (s->f[i].id < 0) { f = &s->f[i]; break; }
            if (!f) continue;
            f->id = id[k]; f->x0 = x[k]; f->y0 = y[k]; f->y_last = y[k]; f->age = 0; f->state = 0;
        } else f->age += dt;
        f->seen = 1;
        if (f->state == 0) {
            float dx = fabsf(x[k] - f->x0), dy = fabsf(y[k] - f->y0);
            if (dy > BS_START && dy > 2 * dx) {
                f->state = 1;
                f->y_last = f->y0 + (y[k] > f->y0 ? BS_START : -BS_START);   /* the dead start doesn't jump the zoom */
            } else if (f->age > BS_WINDOW || dx > BS_START) f->state = 2;
        }
        if (f->state == 1) { move += f->y_last - y[k]; }
        f->y_last = y[k];
    }
    for (int i = 0; i < BS_FINGERS; i++) if (!s->f[i].seen) s->f[i].id = -1;
    if (move == 0) return 0;
    return expf(move * BS_PER_UNIT);
}
