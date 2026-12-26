/* The synthesizer's inner loops in C (synk.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "synk.h"

#define AI __attribute__((always_inline)) static inline

AI int32_t between(int32_t a, int32_t b, uint32_t frac) { return a + ((b - a) * (int32_t)(frac >> 2) >> 14); }

/* sample x goes into acc and the voice moves on */
AI void step(struct synk *k, int32_t *acc, int32_t x, const int ch)
{
    acc[0] += x * (k->gl >> 8) >> 15;
    if (ch == 2)
        acc[1] += x * (k->gr >> 8) >> 15;
    k->gl += k->dgl;
    k->gr += k->dgr;
    k->frac += k->inc;
    k->pos += k->frac >> 16;
    k->frac &= 0xFFFF;
}

AI void run(struct synk *k, int32_t *acc, uint32_t n, const int ch, const int lerp)
{
    struct synk s = *k;
    for (; n; n--, acc += ch) {
        const int16_t *d = s.data + s.pos;
        step(&s, acc, lerp ? between(d[0], d[1], s.frac) : d[0], ch);
    }
    *k = s;
}

void synk_run_c(struct synk *k, int32_t *acc, uint32_t n) { run(k, acc, n, 2, 1); }
void synk_run_near(struct synk *k, int32_t *acc, uint32_t n) { run(k, acc, n, 2, 0); }
void synk_run_mono(struct synk *k, int32_t *acc, uint32_t n) { run(k, acc, n, 1, 1); }
void synk_run_mono_near(struct synk *k, int32_t *acc, uint32_t n) { run(k, acc, n, 1, 0); }

/* past the end: back into the loop, or 0 */
static int wrap(struct synk *k)
{
    if (k->pos < k->end)
        return 1;
    if (!k->looping)
        return 0;
    k->pos = k->loop_start + (k->pos - k->end) % (k->end - k->loop_start);
    return 1;
}

int synk_voice(struct synk *k, int32_t *acc, uint32_t n, synk_run run)
{
    int ch = run == synk_run_mono || run == synk_run_mono_near ? 1 : 2;
    int lerp = run != synk_run_near && run != synk_run_mono_near;
    while (n) {
        /* most often the end is far enough: no division */
        uint64_t all = k->frac + (uint64_t)n * k->inc;
        if (k->pos + 1 < k->end && all >> 16 < k->end - 1 - k->pos) {
            run(k, acc, n);
            return 1;
        }
        if (k->pos + 1 < k->end) {
            uint64_t left = ((uint64_t)(k->end - 1 - k->pos) << 16) - k->frac;
            uint64_t m = (left + k->inc - 1) / k->inc;
            uint32_t c = m < n ? (uint32_t)m : n;
            run(k, acc, c);
            acc += c * (uint32_t)ch;
            n -= c;
            if (!wrap(k))
                return 0;
            continue;
        }
        if (!wrap(k))
            return 0;
        if (k->pos + 1 < k->end)
            continue;
        /* the last sample, and what follows it */
        int32_t a = k->data[k->pos], b = k->looping ? k->data[k->loop_start] : 0;
        step(k, acc, lerp ? between(a, b, k->frac) : a, ch);
        acc += ch;
        n--;
        if (!wrap(k))
            return 0;
    }
    return 1;
}

void synk_clip_c(const int32_t *acc, int16_t *out, uint32_t n)
{
    for (; n; n--) {
        int32_t x = *acc++;
        *out++ = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
    }
}
