/* The DirectSound mixer's inner loops ("kernels"): one sound buffer
 * resampled and scaled into a stereo 32-bit accumulator, and the
 * accumulator clipped into the card's ring. Two versions of each: plain
 * integer C (every CPU) and MMX (Pentium MMX, Pentium II/III, Crusoe),
 * picked when DSOUND loads. Both give the same bits: the MMX loops use
 * the same fixed-point steps (pmaddwd computes the same sums of products
 * the C code does), so tests/host/mixtest.c compares them byte for byte.
 *
 * No Windows headers here, so the host test builds these files as they
 * are.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MIXK_H
#define MIXK_H
#include <stdint.h>

/* One buffer being mixed. Position: frame idx and 1/65536 frac; step is
 * buffer frames per output frame in 16.16. Gains are Q15: both 32768 (the
 * sound as it is), or both 0 to 32767, which fit a signed word. */
/* mixsrc.bits of 32-bit float samples: 33, so that bits / 8 is still
 * the sample's 4 bytes */
#define MIXK_FLOAT 33

struct mixsrc {
    const uint8_t *mem;
    uint32_t frames;                    /* frames in the buffer */
    uint32_t idx, frac, step;
    int32_t gl, gr;
    uint8_t bits, ch;                   /* 8, 16, 24, 32 or MIXK_FLOAT; 1 to 8 */
    uint8_t looping;
    uint8_t lerp;                       /* linear interpolation (else nearest) */
    uint8_t ended;                      /* out: a one-shot buffer reached its end */
};

/* Mixes up to n frames of s into acc (n stereo pairs) and moves s on.
 * Returns the frames mixed: n, or fewer when a buffer that does not loop
 * ends (s->ended is then 1 and idx/frac are 0). */
typedef uint32_t (*mixk_fn)(struct mixsrc *s, int32_t *acc, uint32_t n);
uint32_t mixk_c(struct mixsrc *s, int32_t *acc, uint32_t n);
uint32_t mixk_mmx(struct mixsrc *s, int32_t *acc, uint32_t n);
/* 1 for a format only the C kernel mixes (more than 16 bits or 2 channels) */
static inline int mixk_wide(const struct mixsrc *s) { return s->bits > 16 || s->ch > 2; }

/* Sound at half the rate (n / 2 + 1 stereo pairs, n even) added to acc (n
 * pairs): each frame, and between two of them their mean, rounded down
 * (lerp) or the first again. */
typedef void (*twice_fn)(const int32_t *half, int32_t *acc, uint32_t n, int lerp);
void twice_c(const int32_t *half, int32_t *acc, uint32_t n, int lerp);
void twice_mmx(const int32_t *half, int32_t *acc, uint32_t n, int lerp);

/* The accumulator (n stereo pairs, master gain already applied) clipped
 * to 16 bits into dst as 8 or 16 bits, mono or stereo. */
typedef void (*putk_fn)(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch);
void putk_c(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch);
void putk_mmx(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch);

/* shared by both: frames that can be mixed before the buffer's end needs
 * a look (wrap, end, the interpolation's next frame), and one frame done
 * the careful way */
uint32_t mixk_safe(const struct mixsrc *s, uint32_t n);
int mixk_after(struct mixsrc *s, uint32_t k);  /* position moved by k frames; 0 if the buffer ended */
void mixk_one(const struct mixsrc *s, int32_t *acc);
#endif
