/* The frame counter's arithmetic (framerate.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "framerate.h"

void fr_begin(struct framerate *f, unsigned freq)
{
    f->freq = freq ? freq : 1;
    f->started = 0;
    f->n = f->shown = f->frames = f->ms = 0;
    f->lowest = f->highest = 0;
    f->pauses = f->pause_ms = 0;
    f->nsamples = 0;
}

static unsigned ms_of(const struct framerate *f, unsigned ticks)
{
    return (unsigned)(ticks * 1000ull / f->freq);
}

int fr_frame(struct framerate *f, unsigned now)
{
    unsigned gap = now - f->last;
    f->last = now;
    if (!f->started || gap > f->freq) {
        /* the first frame, or one after a pause (loading, a menu that
         * waits): the second that was running is dropped */
        if (f->started) {
            f->pauses++;
            f->pause_ms += ms_of(f, gap);
        }
        f->started = 1;
        f->start = now;
        f->n = 0;
        return 0;
    }
    f->n++;
    unsigned t = now - f->start;
    if (t < f->freq)
        return 0;
    unsigned rate = (unsigned)((f->n * 10ull * f->freq + t / 2) / t);
    f->frames += f->n;
    f->ms += ms_of(f, t);
    if (!f->highest || rate < f->lowest)
        f->lowest = rate;
    if (rate > f->highest)
        f->highest = rate;
    if (f->nsamples < FR_SAMPLES)
        f->sample[f->nsamples++] = rate;
    f->shown = rate;
    f->start = now;
    f->n = 0;
    return 1;
}

unsigned fr_average(const struct framerate *f)
{
    return f->ms ? (unsigned)((f->frames * 10000ull + f->ms / 2) / f->ms) : 0;
}

static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }
static unsigned area(int w, int h) { return w > 0 && h > 0 ? (unsigned)w * (unsigned)h : 0; }

int fr_update(struct fr_updates *u, const struct fr_rect *r, unsigned ms)
{
    const struct fr_rect *l = &u->largest;
    unsigned size = area(r->right - r->left, r->bottom - r->top);
    unsigned most = area(l->right - l->left, l->bottom - l->top);
    unsigned common = area(min(r->right, l->right) - max(r->left, l->left),
                           min(r->bottom, l->bottom) - max(r->top, l->top));
    int frame = !u->any || ms - u->last_ms > FR_REST || (common && common * 2 >= most);
    u->any = 1;
    u->last_ms = ms;
    if (frame || size > most)
        u->largest = *r;
    return frame;
}
