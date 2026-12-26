/* The synthesizer's inner loops: one voice, a stretch of samples, into
 * the 32-bit mix. synk.c has them in C and the way round the end of a
 * loop or a sample, synmmx.c the loop most voices spend their time in.
 * Both give the same to the bit; tests/host/syntest.c checks that.
 *   sample  a + ((b - a) * f >> 14), f = frac >> 2 below 16384
 *   gain    x * (g >> 8) >> 15, g: Q15 << 8, 0 to 32767 << 8, one step on
 *           after every sample
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SYNK_H
#define SYNK_H
#include <stdint.h>

struct synk {
    const int16_t *data;
    uint32_t end;                       /* of the loop, or of the sample */
    uint32_t loop_start;
    uint32_t pos, frac, inc;            /* sample, 1/65536, Q16 step */
    int32_t gl, gr, dgl, dgr;           /* gains and their steps; mono: gl */
    uint8_t looping;
};

/* n samples of k from its position on, none of which looks at a sample
 * behind the end, into acc (stereo pairs), moving pos, frac and the gains */
typedef void (*synk_run)(struct synk *k, int32_t *acc, uint32_t n);
void synk_run_c(struct synk *k, int32_t *acc, uint32_t n);
void synk_run_mmx(struct synk *k, int32_t *acc, uint32_t n);
void synk_run_near(struct synk *k, int32_t *acc, uint32_t n);      /* without interpolation */
void synk_run_mono(struct synk *k, int32_t *acc, uint32_t n);      /* one channel */
void synk_run_mono_near(struct synk *k, int32_t *acc, uint32_t n);

/* n samples of k with a loop from above; 0: the sample ended */
int synk_voice(struct synk *k, int32_t *acc, uint32_t n, synk_run run);

/* n words of the mix, clipped to 16 bits */
typedef void (*synk_clip)(const int32_t *acc, int16_t *out, uint32_t n);
void synk_clip_c(const int32_t *acc, int16_t *out, uint32_t n);
void synk_clip_mmx(const int32_t *acc, int16_t *out, uint32_t n);

void synk_end_mmx(void);                /* after the MMX loops, before anything else computes with floats */
#endif
