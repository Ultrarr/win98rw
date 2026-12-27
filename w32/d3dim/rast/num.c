/* Software rasterizer: the few functions of floats that tri.c and those who
 * use it need, with the x87.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

int ifloor(float f)
{
    int i = f2i(f);
    return (float)i > f ? i - 1 : i;
}

/* 2^x with the x87: f2xm1 works on |x| <= 1, fscale adds the integer part */
static float exp2f_(float x)
{
    float r;
    __asm__("fld %%st(0)\n\t"           /* x x */
            "frndint\n\t"               /* n x */
            "fsubr %%st, %%st(1)\n\t"   /* n f */
            "fxch\n\t"                  /* f n */
            "f2xm1\n\t"
            "fld1\n\t"
            "faddp\n\t"                 /* 2^f n */
            "fscale\n\t"
            "fstp %%st(1)"
            : "=t"(r) : "0"(x));
    return r;
}

static float log2f_(float x)
{
    float r;
    __asm__("fld1\n\tfxch\n\tfyl2x" : "=t"(r) : "0"(x));
    return r;
}

float powf_(float x, float y)
{
    if (x <= 0)
        return 0;
    float e = y * log2f_(x);
    if (e < -126)
        return 0;
    return exp2f_(e);
}

float expf_(float x)
{
    float e = x * 1.44269504f;
    if (e < -126)
        return 0;
    if (e > 126)
        return 1e38f;
    return exp2f_(e);
}

float fog_factor(DWORD mode, float start, float end, float density, float dist)
{
    float f = 1;
    switch (mode) {
    case D3DFOG_LINEAR: f = end != start ? (end - dist) / (end - start) : 1; break;
    case D3DFOG_EXP: f = expf_(-density * dist); break;
    case D3DFOG_EXP2: f = expf_(-(density * dist) * (density * dist)); break;
    }
    return clampf(f, 0, 1);
}
