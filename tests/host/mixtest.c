/* mixtest: the DirectSound mixer's kernels (w32/dsound/mixk.c, mixmmx.c)
 * on the build machine. Both the integer and the MMX kernels must give
 * exactly what the plain one-frame-at-a-time mixer gives (written out
 * again below), for random buffers, formats, positions, rates, gains and
 * lengths, and both clipping loops the same bytes.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../w32/dsound/mixk.h"

static uint32_t seed = 12345;
static uint32_t rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static int smp(const uint8_t *p, int bits) { return bits == 8 ? (p[0] - 128) * 256 : *(const int16_t *)p; }

static void sample(const struct mixsrc *s, uint32_t i, int *l, int *r)
{
    const uint8_t *p = s->mem + i * (s->bits / 8 * s->ch);
    *l = smp(p, s->bits);
    *r = s->ch == 2 ? smp(p + s->bits / 8, s->bits) : *l;
}

/* the mixer as it was written first: one frame, then the checks */
static uint32_t reference(struct mixsrc *s, int32_t *acc, uint32_t n)
{
    uint32_t idx = s->idx, frac = s->frac, nf = s->frames;
    s->ended = 0;
    for (uint32_t i = 0; i < n; i++) {
        int l, r;
        sample(s, idx, &l, &r);
        if (s->lerp) {
            uint32_t j = idx + 1 < nf ? idx + 1 : s->looping ? 0 : idx;
            int l2, r2;
            sample(s, j, &l2, &r2);
            l += (l2 - l) * (int)(frac >> 2) >> 14;
            r += (r2 - r) * (int)(frac >> 2) >> 14;
        }
        acc[2 * i] += l * s->gl >> 15;
        acc[2 * i + 1] += r * s->gr >> 15;
        frac += s->step;
        idx += frac >> 16;
        frac &= 0xFFFF;
        if (idx >= nf) {
            if (!s->looping) {
                s->ended = 1;
                s->idx = s->frac = 0;
                return i + 1;
            }
            idx %= nf;
        }
    }
    s->idx = idx;
    s->frac = frac;
    return n;
}

static void put_reference(const int32_t *acc, uint8_t *d, uint32_t n, int bits, int ch)
{
    for (uint32_t i = 0; i < n; i++) {
        int32_t l = acc[2 * i], r = acc[2 * i + 1];
        if (ch == 1)
            l = (l + r) >> 1;
        for (int c = 0; c < ch; c++) {
            int32_t v = c ? r : l;
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            if (bits == 8)
                *d++ = (uint8_t)((v >> 8) + 128);
            else {
                memcpy(d, &(int16_t){ (int16_t)v }, 2);
                d += 2;
            }
        }
    }
}

static int32_t gain(void)
{
    switch (rnd() % 4) {
    case 0: return 16384;
    case 1: return 0;
    case 2: return 32767;
    default: return (int32_t)(rnd() % 32768);
    }
}

#define MAXN 700
#define MAXF 400

int main(void)
{
    static uint8_t mem[MAXF * 4];
    static int32_t a0[2 * MAXN], a1[2 * MAXN], a2[2 * MAXN];
    int bad = 0;
    long cases = 0;
    for (int it = 0; it < 200000 && bad < 10; it++, cases++) {
        struct mixsrc s;
        memset(&s, 0, sizeof s);
        s.bits = rnd() & 1 ? 16 : 8;
        s.ch = rnd() & 1 ? 2 : 1;
        s.frames = 1 + rnd() % (rnd() & 1 ? 8 : MAXF);
        uint32_t bytes = s.frames * s.bits / 8 * s.ch;
        for (uint32_t i = 0; i < bytes; i++)
            mem[i] = (uint8_t)(rnd() & 3 ? rnd() : rnd() & 1 ? 0 : 0xFF);  /* extremes too */
        if (s.bits == 16 && rnd() % 8 == 0)     /* full-scale samples: -32768 and 32767 */
            for (uint32_t i = 0; i < bytes; i += 2) {
                int16_t v = rnd() & 1 ? -32768 : 32767;
                memcpy(mem + i, &v, 2);
            }
        s.mem = mem;
        s.idx = rnd() % s.frames;
        s.frac = rnd() & (rnd() & 1 ? 0xFFFF : 0x8000);
        switch (rnd() % 6) {
        case 0: s.step = 65536; break;
        case 4: s.step = 32768; break;                  /* the MMX kernels' own loop */
        case 5: s.step = 65536 * (1 + rnd() % 4); break;
        case 1: s.step = 32768 + rnd() % 65536; break;
        case 2: s.step = 1 + rnd() % 3000000; break;    /* 100 Hz to 100 kHz against 8 kHz */
        default: s.step = 819 + rnd() % 820000; break;
        }
        s.gl = gain();
        s.gr = gain();
        if (rnd() % 4 == 0)
            s.gl = s.gr = 32768;
        s.looping = rnd() & 1;
        s.lerp = rnd() & 1;
        uint32_t n = 1 + rnd() % MAXN;
        for (uint32_t i = 0; i < 2 * n; i++)
            a0[i] = a1[i] = a2[i] = (int32_t)(rnd() % 200001) - 100000;
        struct mixsrc s0 = s, s1 = s, s2 = s;
        uint32_t r0 = reference(&s0, a0, n), r1 = mixk_c(&s1, a1, n), r2 = mixk_mmx(&s2, a2, n);
        int c_ok = r0 == r1 && s0.idx == s1.idx && s0.frac == s1.frac && s0.ended == s1.ended &&
                   !memcmp(a0, a1, sizeof a0[0] * 2 * n);
        int m_ok = r0 == r2 && s0.idx == s2.idx && s0.frac == s2.frac && s0.ended == s2.ended &&
                   !memcmp(a0, a2, sizeof a0[0] * 2 * n);
        if (!c_ok || !m_ok) {
            printf("mixtest: case %d (%s): bits %u ch %u frames %u idx %u frac %u step %u gl %d gr %d loop %u lerp %u n %u: "
                   "frames %u/%u/%u idx %u/%u/%u ended %u/%u/%u\n",
                   it, !c_ok ? "integer" : "MMX", s.bits, s.ch, s.frames, s.idx, s.frac, s.step, s.gl, s.gr,
                   s.looping, s.lerp, n, r0, r1, r2, s0.idx, s1.idx, s2.idx, s0.ended, s1.ended, s2.ended);
            bad++;
        }
    }
    static uint8_t d0[MAXN * 4 + 8], d1[MAXN * 4 + 8], d2[MAXN * 4 + 8];
    for (int it = 0; it < 50000 && bad < 10; it++, cases++) {
        uint32_t n = 1 + rnd() % MAXN;
        int bits = rnd() & 1 ? 16 : 8, ch = rnd() & 1 ? 2 : 1;
        for (uint32_t i = 0; i < 2 * n; i++)
            a0[i] = rnd() & 1 ? (int32_t)(rnd() % 80001) - 40000 : (int32_t)(rnd() % 2000001) - 1000000;
        memset(d0, 0xAA, sizeof d0);
        memset(d1, 0xAA, sizeof d1);
        memset(d2, 0xAA, sizeof d2);
        put_reference(a0, d0, n, bits, ch);
        putk_c(a0, d1, n, bits, ch);
        putk_mmx(a0, d2, n, bits, ch);
        if (memcmp(d0, d1, sizeof d0) || memcmp(d0, d2, sizeof d0)) {
            printf("mixtest: put case %d: bits %d ch %d n %u: %s differs\n", it, bits, ch, n,
                   memcmp(d0, d1, sizeof d0) ? "integer" : "MMX");
            bad++;
        }
    }
    for (int it = 0; it < 20000 && bad < 10; it++, cases++) {
        uint32_t n = (1 + rnd() % (MAXN / 2)) * 2, lerp = rnd() & 1;
        static int32_t half[MAXN + 2];
        for (uint32_t i = 0; i < n + 2; i++)
            half[i] = (int32_t)(rnd() % 2000001) - 1000000;
        for (uint32_t i = 0; i < 2 * n; i++)
            a0[i] = a1[i] = a2[i] = (int32_t)(rnd() % 200001) - 100000;
        for (uint32_t i = 0; i < 2 * n; i++) {
            int32_t x = half[i / 4 * 2 + i % 2], y = half[i / 4 * 2 + 2 + i % 2];
            a0[i] += !(i & 2) || !lerp ? x : (x + y) >> 1;
        }
        twice_c(half, a1, n, (int)lerp);
        twice_mmx(half, a2, n, (int)lerp);
        if (memcmp(a0, a1, 8 * n) || memcmp(a0, a2, 8 * n)) {
            printf("mixtest: twice case %d: n %u lerp %u differs\n", it, n, lerp);
            bad++;
        }
    }
    printf("mixtest: %ld cases, %s\n", cases, bad ? "FAIL" : "PASS");
    return bad != 0;
}
