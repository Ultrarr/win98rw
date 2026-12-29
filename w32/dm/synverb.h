/* Small feedback delay network for the DirectMusic synth. All four
 * delay lines share one allocation, made outside the render loop.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SYNVERB_H
#define SYNVERB_H
#include <stdint.h>

struct synverb {
    uint32_t pos[4], len[4], pending;
    int16_t line[][4];
};

static inline unsigned verb_size(unsigned rate)
{
    return sizeof(struct synverb) + (rate * 533 / 10000) * 4 * sizeof(int16_t);
}

/* Start with zeroed storage. Delays are in tenths of a millisecond. */
static inline void verb_init(struct synverb *r, unsigned rate)
{
    static const unsigned time[4] = { 293, 371, 439, 533 };
    for (unsigned i = 0; i < 4; i++)
        r->len[i] = rate * time[i] / 10000;
}

static inline int16_t verb_limit(int x)
{
    return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

/* A Hadamard transform (divide by two to preserve energy), then
 * feedback at 3/4. Round toward zero so quiet echoes die out. */
static inline void verb_step(struct synverb *r, int x, int32_t *out, unsigned ch)
{
    int16_t *a = &r->line[r->pos[0]][0], *b = &r->line[r->pos[1]][1];
    int16_t *c = &r->line[r->pos[2]][2], *d = &r->line[r->pos[3]][3];
    int ab = *a + *b, cd = *c + *d, u = *a - *b, v = *c - *d;
    if (x || ab || cd || u || v)
        r->pending = r->len[3];
    else if (r->pending)
        r->pending--;
    if (ch == 2) {
        out[0] += (*a + *c) / 2;
        out[1] += (*b + *d) / 2;
    } else
        out[0] += (ab + cd) / 4;
    *a = verb_limit(x + (ab + cd) * 3 / 8);
    *b = verb_limit(x + (u + v) * 3 / 8);
    *c = verb_limit(x + (ab - cd) * 3 / 8);
    *d = verb_limit(x + (u - v) * 3 / 8);
    for (unsigned i = 0; i < 4; i++)
        if (++r->pos[i] == r->len[i])
            r->pos[i] = 0;
}
#endif
