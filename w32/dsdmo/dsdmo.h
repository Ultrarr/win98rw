/* DSDMO.DLL: DirectSound 8's standard effects as DirectX Media Objects
 * (docs/cleanroom/dsfx.md): gargle, chorus, flanger, echo, distortion,
 * compressor, parametric equalizer, I3DL2 reverb and Waves reverb.
 * dmo.c is the COM side (IMediaObject, IMediaObjectInPlace, IMediaParams,
 * IMediaParamInfo, the IDirectSoundFX* parameter interfaces, the class
 * factory), fx.c the sound processing, in integer fixed point, built for
 * speed.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DSDMO_H
#define DSDMO_H
#include <windows.h>
#include <mmsystem.h>
#include "../lib/com.h"

typedef signed int s32;
static inline s32 sat16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

#define FX_MAXP 12                      /* parameters of one effect (I3DL2 reverb: 12) */
#define FX_BLOCK 256                    /* frames processed at a time */

enum { FX_GARGLE, FX_CHORUS, FX_FLANGER, FX_ECHO, FX_DISTORTION, FX_COMPRESSOR, FX_PARAMEQ,
       FX_I3DL2, FX_WAVES, FX_COUNT };

/* the sound format both streams have (dmo.c checks it) */
struct fxfmt {
    u32 rate, ch, bits;                 /* ch 1 or 2; bits 8, 16, or 32 (float) */
    u8 isfloat;
};

/* One effect's state. p[] are its parameters as the program set them
 * (in the order of its DSFX* structure); dirty: they
 * are to be turned into coefficients before the next block. */
struct fx {
    int kind;
    struct fxfmt f;
    float p[FX_MAXP];
    LONG quality;                       /* I3DL2 reverb */
    u8 dirty, ready;
    void *st;                           /* the kind's own state (fx.c) */
};

/* fx.c */
int fx_alloc(struct fx *x);             /* state for x->f; 0: out of memory */
void fx_free(struct fx *x);
void fx_reset(struct fx *x);            /* silence in the delay lines and filters */
void fx_run(struct fx *x, s32 *s, u32 frames);  /* in place, interleaved, 16-bit range */

/* x87 helpers (every CPU we run on has an FPU: the 486DX and up) */
static inline float fx_sin(float x) { float r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static inline float fx_cos(float x) { float r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static inline float fx_log2(float x)
{
    float r;
    __asm__("fld1\n\tfxch\n\tfyl2x" : "=t"(r) : "0"(x));
    return r;
}
static inline float fx_exp2(float x)
{
    float n, r;
    __asm__("frndint" : "=t"(n) : "0"(x));
    float f = x - n;
    __asm__("f2xm1" : "=t"(r) : "0"(f));
    r += 1.0f;
    __asm__("fscale" : "=t"(r) : "0"(r), "u"(n));
    return r;
}
static inline float fx_exp(float x) { return fx_exp2(x * 1.44269504f); }
static inline float fx_db(float db) { return fx_exp2(db * 0.166096405f); }     /* 10^(dB/20) */
static inline float fx_todb(float a) { return a > 0 ? fx_log2(a) * 6.02059991f : -200.0f; }
#define FX_PI 3.14159265f
#endif
