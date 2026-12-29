/* syntest: the synthesizer's inner loops (w32/dm/synk.c, synmmx.c) on the
 * build machine: both must give exactly what the formulas of synk.h give,
 * one sample at a time, for random samples, loops, pitches and gains.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include "../../w32/dm/synverb.h"
#include <string.h>
#include "../../w32/dm/synk.h"

#define MAXN 32                         /* the engine's block */
#define LEN 300

static uint32_t seed = 4711;
static uint32_t rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static int reference(struct synk *k, int32_t *acc, uint32_t n, int ch, int lerp)
{
    for (; n; n--, acc += ch) {
        if (k->pos >= k->end) {
            if (!k->looping)
                return 0;
            while (k->pos >= k->end)
                k->pos -= k->end - k->loop_start;
        }
        int32_t a = k->data[k->pos];
        int32_t b = k->pos + 1 < k->end ? k->data[k->pos + 1] : k->looping ? k->data[k->loop_start] : 0;
        int32_t x = lerp ? a + ((b - a) * (int32_t)(k->frac >> 2) >> 14) : a;
        acc[0] += x * (k->gl >> 8) >> 15;
        if (ch == 2)
            acc[1] += x * (k->gr >> 8) >> 15;
        k->gl += k->dgl;
        k->gr += k->dgr;
        uint64_t p = ((uint64_t)k->pos << 16 | k->frac) + k->inc;
        k->pos = (uint32_t)(p >> 16);
        k->frac = (uint32_t)p & 0xFFFF;
    }
    return 1;
}

/* A loud impulse must reach both stereo outputs, then die away.
 * Exercise the saturating input at the extremes of a 64-voice mix. */
static void check_reverb(unsigned rate, unsigned ch)
{
    struct synverb *r = calloc(1, verb_size(rate));
    assert(r);
    verb_init(r, rate);
    int left = 0, right = 0;
    for (unsigned i = 0; i < 3 * rate; i++) {
        int32_t out[2] = { 7, -5 };
        int pulse = i == 0 ? 655360 : i == 1 ? -655360 : 0;
        verb_step(r, pulse, out, ch);
        if (i < r->len[0] || i >= 5 * rate / 2)
            assert(out[0] == 7 && out[1] == -5);
        if (ch == 1)
            assert(out[1] == -5);
        left |= out[0] != 7;
        right |= out[1] != -5;
    }
    assert(left && right == (ch == 2) && !r->pending);
    free(r);
}

int main(void)
{
    for (unsigned ch = 1; ch <= 2; ch++) {
        check_reverb(8000, ch);
        check_reverb(22050, ch);
        check_reverb(48000, ch);
    }
    static const struct { const char *name; synk_run run; int ch, lerp; } r[] = {
        { "stereo", synk_run_c, 2, 1 }, { "MMX", synk_run_mmx, 2, 1 }, { "near", synk_run_near, 2, 0 },
        { "mono", synk_run_mono, 1, 1 }, { "mono near", synk_run_mono_near, 1, 0 },
    };
    int bad = 0;
    long cases = 0;
    for (int it = 0; it < 300000 && bad < 10; it++, cases++) {
        static int16_t data[LEN];
        if (it % 16 == 0)
            for (int i = 0; i < LEN; i++)
                data[i] = (int16_t)(rnd() % 8 ? (int32_t)rnd() : rnd() & 1 ? -32768 : 32767);
        struct synk k;
        memset(&k, 0, sizeof k);
        k.data = data;
        k.end = 2 + rnd() % (LEN - 2);
        k.looping = rnd() & 1;
        k.loop_start = rnd() % k.end;
        k.pos = rnd() % k.end;
        k.frac = rnd() & 0xFFFF;
        switch (rnd() % 4) {
        case 0: k.inc = 65536; break;
        case 1: k.inc = 1 + rnd() % 65536; break;
        case 2: k.inc = rnd() % 0x400000; break;
        default: k.inc = rnd() % 0x20000; break;
        }
        if (rnd() % 64 == 0)
            k.inc = 0x7FFFFFFF - rnd() % 5;
        /* from one gain to another in 32 steps, as the engine does */
        k.gl = (int32_t)(rnd() % 32768) << 8;
        k.gr = (int32_t)(rnd() % 32768) << 8;
        k.dgl = (((int32_t)(rnd() % 32768) << 8) - k.gl) / 32;
        k.dgr = (((int32_t)(rnd() % 32768) << 8) - k.gr) / 32;
        uint32_t n = 1 + rnd() % MAXN;
        int32_t base[2 * MAXN];
        for (int i = 0; i < 2 * MAXN; i++)
            base[i] = (int32_t)(rnd() % 200001) - 100000;
        for (unsigned i = 0; i < sizeof r / sizeof r[0]; i++) {
            struct synk k0 = k, k1 = k;
            int32_t a0[2 * MAXN], a1[2 * MAXN];
            memcpy(a0, base, sizeof base);
            memcpy(a1, base, sizeof base);
            int e0 = reference(&k0, a0, n, r[i].ch, r[i].lerp), e1 = synk_voice(&k1, a1, n, r[i].run);
            /* the reference finds the end one sample later */
            if (e0 && !k0.looping && k0.pos >= k0.end)
                e0 = 0;
            if (e0 && k0.pos >= k0.end)
                k0.pos = k0.loop_start + (k0.pos - k0.end) % (k0.end - k0.loop_start);
            if (e1 && k1.pos >= k1.end)
                k1.pos = k1.loop_start + (k1.pos - k1.end) % (k1.end - k1.loop_start);
            if (e0 != e1 || memcmp(a0, a1, sizeof a0) ||
                (e0 && (k0.pos != k1.pos || k0.frac != k1.frac || k0.gl != k1.gl || k0.gr != k1.gr))) {
                printf("syntest: case %d, %s: end %u loop %u from %u pos %u frac %u inc %u n %u: goes on %d/%d\n", it,
                       r[i].name, k.end, k.looping, k.loop_start, k.pos, k.frac, k.inc, n, e0, e1);
                bad++;
            }
        }
    }
    for (int it = 0; it < 20000 && bad < 10; it++, cases++) {
        int32_t a[70];
        int16_t c[72], m[72];
        uint32_t n = rnd() % 70;
        for (int i = 0; i < 70; i++)
            a[i] = (int32_t)(rnd() % 200001) - 100000;
        memset(c, 0x55, sizeof c);
        memset(m, 0x55, sizeof m);
        synk_clip_c(a, c, n);
        synk_clip_mmx(a, m, n);
        for (uint32_t i = 0; i < n; i++)
            if (c[i] != (a[i] > 32767 ? 32767 : a[i] < -32768 ? -32768 : a[i]))
                bad++;
        if (memcmp(c, m, sizeof c)) {
            printf("syntest: clip, %u words: MMX differs\n", n);
            bad++;
        }
    }
    synk_end_mmx();
    printf("syntest: %ld cases, %s\n", cases, bad ? "FAIL" : "PASS");
    return bad != 0;
}
