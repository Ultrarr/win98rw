/* The frame counter: rates from the times of frames, the text shown on the
 * screen and the report in C:\FPS.TXT (docs/directx/framerate.md). It knows
 * nothing about DirectDraw, so that a stand-in DLL on Windows 95 and 98
 * can count the same way.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FRAMERATE_H
#define FRAMERATE_H

/* Rates are in tenths of a frame a second, times in ticks of the clock
 * that fr_begin was given the frequency of (below 2^32 an hour). */
#define FR_SAMPLES 60
struct framerate {
    unsigned freq;
    unsigned last, start;               /* the last frame, the current second's first */
    unsigned n;                         /* frames since start */
    int started;
    unsigned shown;                     /* the last whole second's rate */
    unsigned frames, ms;                /* counted, and the time they took */
    unsigned lowest, highest;
    unsigned pauses, pause_ms;          /* gaps of more than a second, not in ms */
    unsigned sample[FR_SAMPLES];        /* rates not written to the report yet */
    int nsamples;
};

void fr_begin(struct framerate *f, unsigned freq);
/* A frame at the time now. 1: there is a new rate to show. */
int fr_frame(struct framerate *f, unsigned now);
/* the average over all counted seconds */
unsigned fr_average(const struct framerate *f);

/* What programs that draw straight on the screen, without page flips, do
 * for a frame can only be guessed: it begins when an update covers at least
 * half of the largest one so far again, or comes after a rest. */
struct fr_rect { int left, top, right, bottom; };
struct fr_updates {
    struct fr_rect largest;
    unsigned last_ms;
    int any;
};
#define FR_REST 100                     /* ms */
int fr_update(struct fr_updates *u, const struct fr_rect *r, unsigned ms);

#endif
