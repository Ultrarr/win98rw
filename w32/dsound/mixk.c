/* The mixer's integer kernels (mixk.h): every CPU, and the reference the
 * MMX kernels (mixmmx.c) must match bit for bit.
 *
 * A buffer is mixed in runs: mixk_safe() says how many output frames can
 * go before the buffer's end needs a look (the frame after the current
 * one for the interpolation, a wrap, the end of a one-shot buffer). Such
 * a run goes through a loop made for the buffer's format with no checks
 * inside; the frames at the end go one at a time through mixk_one().
 *
 * The arithmetic (the same as before the kernels were split out):
 *   sample  8 bit: (b - 128) * 256, 16 bit: as is
 *   lerp    s + ((s' - s) * (frac >> 2) >> 14)      frac: 1/65536 of a frame
 *   gain    s * g >> 15                             g: Q15, 0..32768
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mixk.h"

#define AI __attribute__((always_inline)) static inline

/* One sample of channel c as 16 bits. 24- and 32-bit samples keep their
 * top 16 bits (little endian, so the last two bytes of the sample);
 * MIXK_FLOAT samples (32-bit IEEE float, -1 to 1) are scaled and clipped. */
AI int smp(const uint8_t *p, int bits, int c)
{
    if (bits == 8)
        return (p[c] - 128) * 256;
    if (bits == 16)
        return ((const int16_t *)p)[c];
    if (bits == MIXK_FLOAT) {
        float v = ((const float *)p)[c] * 32768.0f;
        return v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : v == v ? (int)v : 0;
    }
    p += (uint32_t)c * (uint32_t)(bits / 8) + (uint32_t)(bits / 8) - 2;
    return (int16_t)(p[0] | p[1] << 8);
}

/* Left and right of one frame: mono goes to both; with more than two
 * channels the first two are front left and right (the WAVEFORMATEXTENSIBLE
 * order) and the rest are left out. */
AI void fetch(const uint8_t *p, int bits, int ch, int *l, int *r)
{
    *l = smp(p, bits, 0);
    *r = ch >= 2 ? smp(p, bits, 1) : *l;
}

uint32_t mixk_safe(const struct mixsrc *s, uint32_t n)
{
    /* frames k with idx + ((frac + k * step) >> 16) <= last */
    uint32_t last = s->frames - (s->lerp ? 2 : 1);
    if (s->frames < (s->lerp ? 2u : 1u) || s->idx > last)
        return 0;
    /* most often all of them do: no division */
    uint64_t rel = s->frac + (uint64_t)n * s->step;
    if (rel <= 0xFFFFFFFFu && (uint32_t)rel >> 16 <= last - s->idx)
        return n;
    uint64_t room = ((uint64_t)(last - s->idx + 1) << 16) - s->frac - 1;
    uint64_t k = room / s->step + 1;
    /* and frac + k * step stays within 32 bits for the loops */
    uint64_t k2 = (0xFFFFFFFFull - s->frac) / s->step;
    if (k > k2)
        k = k2;
    return k < n ? (uint32_t)k : n;
}

int mixk_after(struct mixsrc *s, uint32_t k)
{
    uint64_t rel = (uint64_t)s->frac + (uint64_t)k * s->step;
    uint64_t idx = s->idx + (rel >> 16);
    s->frac = (uint32_t)rel & 0xFFFF;
    if (idx >= s->frames) {
        if (!s->looping) {
            s->ended = 1;
            s->idx = s->frac = 0;
            return 0;
        }
        idx -= s->frames;
        if (idx >= s->frames)
            idx %= s->frames;
    }
    s->idx = (uint32_t)idx;
    return 1;
}

void mixk_one(const struct mixsrc *s, int32_t *acc)
{
    uint32_t fb = (uint32_t)s->bits / 8 * s->ch, nf = s->frames, i = s->idx;
    int l, r;
    fetch(s->mem + i * fb, s->bits, s->ch, &l, &r);
    if (s->lerp) {
        uint32_t j = i + 1 < nf ? i + 1 : s->looping ? 0 : i;
        int l2, r2, f = (int)(s->frac >> 2);
        fetch(s->mem + j * fb, s->bits, s->ch, &l2, &r2);
        l += (l2 - l) * f >> 14;
        r += (r2 - r) * f >> 14;
    }
    acc[0] += l * s->gl >> 15;
    acc[1] += r * s->gr >> 15;
}

/* k frames with no checks: every frame read lies in the buffer */
AI void run(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch, const int lerp,
            const int unity)
{
    const int fb = bits / 8 * ch;
    const uint8_t *m = s->mem + s->idx * (uint32_t)fb;
    uint32_t rel = s->frac, step = s->step;
    int32_t gl = s->gl, gr = s->gr;
    for (uint32_t t = 0; t < k; t++, rel += step, acc += 2) {
        const uint8_t *p = m + (rel >> 16) * fb;
        int l, r;
        fetch(p, bits, ch, &l, &r);
        if (lerp) {
            int l2, r2, f = (int)((rel & 0xFFFF) >> 2);
            fetch(p + fb, bits, ch, &l2, &r2);
            l += (l2 - l) * f >> 14;
            if (ch >= 2)
                r += (r2 - r) * f >> 14;
            else
                r = l;
        }
        if (unity) {
            acc[0] += l;
            acc[1] += r;
        } else {
            acc[0] += l * gl >> 15;
            acc[1] += r * gr >> 15;
        }
    }
}

#define RUN(b, c, li, u)                                                                                     \
    static void run_##b##_##c##_##li##_##u(const struct mixsrc *s, int32_t *acc, uint32_t k)                 \
    {                                                                                                        \
        run(s, acc, k, b, c, li, u);                                                                         \
    }
#define RUNS(b, c) RUN(b, c, 0, 0) RUN(b, c, 0, 1) RUN(b, c, 1, 0) RUN(b, c, 1, 1)
RUNS(8, 1) RUNS(8, 2) RUNS(16, 1) RUNS(16, 2)

typedef void (*run_fn)(const struct mixsrc *, int32_t *, uint32_t);
#define ROW(b, c) { run_##b##_##c##_0_0, run_##b##_##c##_0_1, run_##b##_##c##_1_0, run_##b##_##c##_1_1 }
static const run_fn runs[4][4] = { ROW(8, 1), ROW(8, 2), ROW(16, 1), ROW(16, 2) };

/* Any other format (24 or 32 bits, float, more than two channels): one loop with
 * the format read at run time. */
static void run_wide(const struct mixsrc *s, int32_t *acc, uint32_t k)
{
    if (s->lerp)
        run(s, acc, k, s->bits, s->ch, 1, 0);
    else
        run(s, acc, k, s->bits, s->ch, 0, 0);
}

uint32_t mixk_c(struct mixsrc *s, int32_t *acc, uint32_t n)
{
    s->ended = 0;
    run_fn f = mixk_wide(s) ? run_wide
             : runs[(s->bits == 16) * 2 + (s->ch == 2)][s->lerp * 2 + (s->gl == 32768 && s->gr == 32768)];
    uint32_t done = 0;
    while (done < n) {
        uint32_t k = mixk_safe(s, n - done);
        if (k) {
            f(s, acc + 2 * done, k);
        } else {
            mixk_one(s, acc + 2 * done);
            k = 1;
        }
        done += k;
        if (!mixk_after(s, k))
            break;
    }
    return done;
}

void twice_c(const int32_t *half, int32_t *acc, uint32_t n, int lerp)
{
    for (uint32_t i = 0; i < n; i += 2, half += 2, acc += 4)
        for (int c = 0; c < 2; c++) {
            acc[c] += half[c];
            acc[2 + c] += lerp ? (half[c] + half[2 + c]) >> 1 : half[c];
        }
}

void putk_c(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch)
{
    for (uint32_t i = 0; i < n; i++, acc += 2) {
        int32_t l = acc[0], r = acc[1];
        if (ch == 1)
            l = (l + r) >> 1;
        for (int c = 0; c < ch; c++) {
            int32_t v = c ? r : l;
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            if (bits == 8)
                *dst++ = (uint8_t)((v >> 8) + 128);
            else {
                *(int16_t *)dst = (int16_t)v;
                dst += 2;
            }
        }
    }
}
