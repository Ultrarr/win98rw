/* D3D8/D3D9 core: the loops of vertex shaders for processors with SSE
 * (Pentium III on), four vertices at a time: the same steps as vsloop.c's and
 * shade.c's in the same order, so the same results to the last bit, but for
 * L_RSQ, where either may be off by one or two.
 *
 * Only vs_loops leads here. The registers are aligned to 16 bytes, constants
 * are not. A function whose values may not all fit the eight registers aligns
 * the stack, which Windows 98 programs do not keep at 16 bytes. Nothing uses
 * the FPU between the first MMX instruction and _mm_empty.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef __i686__         /* only the Pentium II build has it */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#pragma GCC target("mmx,sse,fpmath=sse")
#include "vs.h"
#include <xmmintrin.h>

#define ALIGNS __attribute__((force_align_arg_pointer))
typedef __m128 four;
typedef DWORD __attribute__((may_alias)) dword_a;
#define ALL(x) _mm_set1_ps(x)
#define EACH_FOUR for (int i = 0; i < n; i += 4)
#define AT(p) _mm_load_ps((p) + i)
#define PUT(v) _mm_store_ps(o + i, v)

static const DWORD __attribute__((aligned(16))) sign_bits[4] = { 0x80000000, 0x80000000, 0x80000000, 0x80000000 };
#define SIGN (*(const four *)sign_bits)

/* o from x and y, a constant or not */
#define TWO(name, result)                                                                                              \
    static void name##_v(float *o, const float *x, const float *y, const float *z, int n)                              \
    {                                                                                                                  \
        EACH_FOUR { const four a = AT(x), b = AT(y); PUT(result); }                                                    \
    }                                                                                                                  \
    static void name##_c(float *o, const float *x, const float *y, const float *z, int n)                              \
    {                                                                                                                  \
        const four b = ALL(*y);                                                                                        \
        EACH_FOUR { const four a = AT(x); PUT(result); }                                                               \
    }
TWO(add, _mm_add_ps(a, b))
TWO(sub, _mm_sub_ps(a, b))
TWO(rsub, _mm_sub_ps(b, a))
TWO(mul, _mm_mul_ps(a, b))
TWO(min, _mm_min_ps(a, b))
TWO(max, _mm_max_ps(a, b))
TWO(slt, _mm_and_ps(_mm_cmplt_ps(a, b), ALL(1.0f)))
TWO(sge, _mm_and_ps(_mm_cmpge_ps(a, b), ALL(1.0f)))

#define THREE(name, Y, Z)                                                                                              \
    static void name(float *o, const float *x, const float *y, const float *z, int n)                                  \
    {                                                                                                                  \
        const four ky = ALL(*y), kz = ALL(*z);                                                                         \
        (void)ky;                                                                                                      \
        (void)kz;                                                                                                      \
        EACH_FOUR PUT(_mm_add_ps(_mm_mul_ps(AT(x), Y), Z));                                                            \
    }
THREE(mad_vv, AT(y), AT(z))
THREE(mad_vc, AT(y), kz)
THREE(mad_cv, ky, AT(z))
THREE(mad_cc, ky, kz)

#define ONE(name, result)                                                                                              \
    static void name(float *o, const float *x, const float *y, const float *z, int n)                                  \
    {                                                                                                                  \
        EACH_FOUR { const four a = AT(x); PUT(result); }                                                               \
    }
ONE(mov_v, a)
ONE(neg, _mm_xor_ps(a, SIGN))
ONE(abs_, _mm_andnot_ps(SIGN, a))
ONE(negabs, _mm_or_ps(a, SIGN))
ONE(sat, _mm_min_ps(_mm_max_ps(a, _mm_setzero_ps()), ALL(1.0f)))
static void mov_c(float *o, const float *x, const float *y, const float *z, int n)
{
    const four k = ALL(*x);
    EACH_FOUR PUT(k);
}

/* a component of x is VS_LANES after the one before, of y too or in the next float */
#define DOT(name, times)                                                                                               \
    static void name##_v(float *o, const float *x, const float *y, const float *z, int n)                              \
    {                                                                                                                  \
        EACH_FOUR PUT(times(AT(y + VS_LANES * 0), AT(y + VS_LANES * 1), AT(y + VS_LANES * 2), AT(y + VS_LANES * 3)));  \
    }                                                                                                                  \
    static void name##_c(float *o, const float *x, const float *y, const float *z, int n)                              \
    {                                                                                                                  \
        const four a = ALL(y[0]), b = ALL(y[1]), c = ALL(y[2]), d = ALL(y[3]);                                         \
        (void)d;                                                                                                       \
        EACH_FOUR PUT(times(a, b, c, d));                                                                              \
    }
#define PART(c, k) _mm_mul_ps(AT(x + VS_LANES * c), k)
#define THREE_OF(a, b, c, d) _mm_add_ps(_mm_add_ps(PART(0, a), PART(1, b)), PART(2, c))
#define FOUR_OF(a, b, c, d) _mm_add_ps(THREE_OF(a, b, c, d), PART(3, d))
DOT(dp3, THREE_OF)
DOT(dp4, FOUR_OF)

/* with a constant of each vertex */
#define DOT_AT(name, times)                                                                                            \
    static void ALIGNS name(float *o, const float *x, const float *const *at, int bytes, int n)                        \
    {                                                                                                                  \
        EACH_FOUR {                                                                                                    \
            four a = _mm_loadu_ps((const float *)((const BYTE *)at[i] + bytes));                                       \
            four b = _mm_loadu_ps((const float *)((const BYTE *)at[i + 1] + bytes));                                   \
            four c = _mm_loadu_ps((const float *)((const BYTE *)at[i + 2] + bytes));                                   \
            four d = _mm_loadu_ps((const float *)((const BYTE *)at[i + 3] + bytes));                                   \
            _MM_TRANSPOSE4_PS(a, b, c, d);                                                                             \
            PUT(times(a, b, c, d));                                                                                    \
        }                                                                                                              \
    }
DOT_AT(dp3_at, THREE_OF)
DOT_AT(dp4_at, FOUR_OF)

static void rcp(float *o, const float *x, const float *y, const float *z, int n)
{
    EACH_FOUR {
        const four a = AT(x), none = _mm_cmpeq_ps(a, _mm_setzero_ps());
        PUT(_mm_or_ps(_mm_andnot_ps(none, _mm_div_ps(ALL(1.0f), a)), _mm_and_ps(none, ALL(3.4e38f))));
    }
}

/* The processor's guess has 12 bits, one step of Newton's method makes them
 * 23. 1 stays 1, and what the guess is not made for goes the exact way. */
static void ALIGNS rsq(float *o, const float *x, const float *y, const float *z, int n)
{
    EACH_FOUR {
        const four a = _mm_andnot_ps(SIGN, AT(x));
        const four odd = _mm_or_ps(_mm_cmpnge_ps(a, ALL(1.17549435e-38f)), _mm_cmpnle_ps(a, ALL(1e38f)));
        if (_mm_movemask_ps(odd)) {
            const four none = _mm_cmpeq_ps(a, _mm_setzero_ps()), r = _mm_div_ps(ALL(1.0f), _mm_sqrt_ps(a));
            PUT(_mm_or_ps(_mm_andnot_ps(none, r), _mm_and_ps(none, ALL(3.4e38f))));
            continue;
        }
        const four one = ALL(1.0f), is_one = _mm_cmpeq_ps(a, one), g = _mm_rsqrt_ps(a);
        const four r = _mm_mul_ps(_mm_mul_ps(ALL(0.5f), g), _mm_sub_ps(ALL(3.0f), _mm_mul_ps(_mm_mul_ps(a, g), g)));
        PUT(_mm_or_ps(_mm_andnot_ps(is_one, r), _mm_and_ps(is_one, one)));
    }
}

static void ALIGNS frc(float *o, const float *x, const float *y, const float *z, int n)
{
    EACH_FOUR {
        const four a = AT(x), up = ALL(12582912.0f);
        if (_mm_movemask_ps(_mm_cmpnlt_ps(_mm_andnot_ps(SIGN, a), ALL(2097152.0f)))) {
            vs_x87.f[L_FRC][1](o + i, x + i, NULL, NULL, 4);
            continue;
        }
        const four r = _mm_sub_ps(a, _mm_sub_ps(_mm_add_ps(a, up), up));
        PUT(_mm_add_ps(r, _mm_and_ps(_mm_cmplt_ps(r, _mm_setzero_ps()), ALL(1.0f))));
    }
}

static void power(float *o, const float *x, int k, int n)
{
    EACH_FOUR {
        four s = _mm_max_ps(AT(x), _mm_setzero_ps()), r = ALL(1.0f);
        for (int b = k;;) {
            if (b & 1)
                r = _mm_mul_ps(r, s);
            if (!(b >>= 1))
                break;
            s = _mm_mul_ps(s, s);
        }
        PUT(r);
    }
}

/* ------------------------------------------------------------- vertices out */

/* colours of four vertices as in shade.c: the byte is in the low bits */
static inline __attribute__((always_inline)) void colours(four r, four g, four b, four a, BYTE *to, DWORD stride)
{
    const four none = _mm_setzero_ps(), one = ALL(1.0f), full = ALL(255.0f), whole = ALL(8388608.0f);
    float __attribute__((aligned(16))) v[4][4];
#define BYTE_OF(x) _mm_add_ps(_mm_mul_ps(_mm_min_ps(_mm_max_ps(x, none), one), full), whole)
    _mm_store_ps(v[0], BYTE_OF(r));
    _mm_store_ps(v[1], BYTE_OF(g));
    _mm_store_ps(v[2], BYTE_OF(b));
    _mm_store_ps(v[3], BYTE_OF(a));
    const __m64 *m = (const __m64 *)v, low = _mm_set1_pi32(255);
    for (int k = 0; k < 2; k++, m++, to += 2 * stride) {
        const __m64 p = _mm_or_si64(_mm_or_si64(_mm_slli_pi32(m[0], 16), _mm_slli_pi32(m[2], 8)),
                                    _mm_or_si64(_mm_and_si64(m[4], low), _mm_slli_pi32(m[6], 24)));
        *(int *)to = _mm_cvtsi64_si32(p);
        *(int *)(to + stride) = _mm_cvtsi64_si32(_mm_srli_si64(p, 32));
    }
}

static DWORD ALIGNS project(const struct tl_out *t, const vs_reg *r, int n, BYTE *out, WORD *codes, DWORD *common)
{
    const DWORD stride = t->stride;
    const four one = ALL(1.0f), none = _mm_setzero_ps();
    DWORD any = 0, all = ~0u;
    BYTE *to = out;
    for (int i = 0; i < n; i += 4, to += 4 * stride) {
        const four x = AT(r[O_POS][0]), y = AT(r[O_POS][1]), z = AT(r[O_POS][2]), w = AT(r[O_POS][3]);
        const four zero = _mm_cmpeq_ps(w, none);
        four rhw = _mm_or_ps(_mm_andnot_ps(zero, _mm_div_ps(one, w)), _mm_and_ps(zero, one));
        four X = _mm_add_ps(_mm_mul_ps(_mm_add_ps(_mm_mul_ps(x, rhw), one), ALL(t->vw)), ALL(t->vx));
        four Y = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(y, rhw)), ALL(t->vh)), ALL(t->vy));
        four Z = _mm_add_ps(_mm_mul_ps(_mm_mul_ps(z, rhw), ALL(t->vz1)), ALL(t->vz0));
        _MM_TRANSPOSE4_PS(X, Y, Z, rhw);
        _mm_storeu_ps((float *)to, X);
        _mm_storeu_ps((float *)(to + stride), Y);
        _mm_storeu_ps((float *)(to + 2 * stride), Z);
        _mm_storeu_ps((float *)(to + 3 * stride), rhw);
        if (!codes)
            continue;
        const four size = _mm_max_ps(_mm_max_ps(_mm_andnot_ps(SIGN, x), _mm_andnot_ps(SIGN, y)), z);
        DWORD part[4] = { 0, 0, 0, 0 };
        if (_mm_movemask_ps(_mm_or_ps(_mm_cmpnle_ps(size, w), _mm_cmpnge_ps(z, none)))) {
            const DWORD bits[6] = {
                (DWORD)_mm_movemask_ps(_mm_cmplt_ps(_mm_add_ps(w, x), none)), (DWORD)_mm_movemask_ps(_mm_cmplt_ps(_mm_sub_ps(w, x), none)),
                (DWORD)_mm_movemask_ps(_mm_cmplt_ps(_mm_add_ps(w, y), none)), (DWORD)_mm_movemask_ps(_mm_cmplt_ps(_mm_sub_ps(w, y), none)),
                (DWORD)_mm_movemask_ps(_mm_cmplt_ps(z, none)), (DWORD)_mm_movemask_ps(_mm_cmplt_ps(_mm_sub_ps(w, z), none)),
            };
            for (int k = 0; k < 4; k++)
                for (int b = 0; b < 6; b++)
                    part[k] |= (bits[b] >> k & 1) << b;
        }
        for (int k = 0; k < 4 && i + k < n; k++) {
            codes[i + k] = (WORD)part[k];
            any |= part[k];
            all &= part[k];
        }
    }
    to = out + 16;
    if (t->each & 1)
        for (int i = 0; i < n; i += 4, to += 4 * stride)
            colours(AT(r[O_D0][0]), AT(r[O_D0][1]), AT(r[O_D0][2]), AT(r[O_D0][3]), to, stride);
    else
        for (int i = 0; i < n; i++, to += stride)
            *(DWORD *)to = t->colour[0];
    /* the fog goes where the back end takes it from, in the second colour */
    to = out + 20;
    if (t->each & 2)
        for (int i = 0; i < n; i += 4, to += 4 * stride)
            colours(AT(r[O_D1][0]), AT(r[O_D1][1]), AT(r[O_D1][2]), t->written & (1u << O_FOG) ? AT(r[O_FOG][0]) : one, to, stride);
    else
        for (int i = 0; i < n; i++, to += stride)
            *(DWORD *)to = t->colour[1];
    if (t->each)
        _mm_empty();
    for (int k = 0; k < t->ntex; k++) {
        to = out + 24 + 8 * k;
        for (int i = 0; i < n; i += 4, to += 4 * stride) {
            const four u = AT(r[O_T0 + k][0]), v = AT(r[O_T0 + k][1]), low = _mm_unpacklo_ps(u, v), high = _mm_unpackhi_ps(u, v);
            _mm_storel_pi((__m64 *)to, low);
            _mm_storeh_pi((__m64 *)(to + stride), low);
            _mm_storel_pi((__m64 *)(to + 2 * stride), high);
            _mm_storeh_pi((__m64 *)(to + 3 * stride), high);
        }
    }
    if (!codes)
        return 0;
    if (t->planes)
        any |= vs_own_planes(t, r[O_POS], n, codes, &all);
    *common &= all;
    return any;
}

/* A program can have changed how its thread rounds, or let errors stop it */
static DWORD enter(void)
{
    const DWORD was = _mm_getcsr();
    if ((was ^ 0x1F80) & 0xFFC0)
        _mm_setcsr(0x1F80);
    return was;
}
static void leave(DWORD was)
{
    if ((was ^ 0x1F80) & 0xFFC0)
        _mm_setcsr(was);
}

const struct vs_loops vs_sse = {
    .f = {
        [L_MOV] = { mov_c, mov_v }, [L_NEG] = { NULL, neg }, [L_ABS] = { NULL, abs_ }, [L_NEGABS] = { NULL, negabs },
        [L_SAT] = { NULL, sat }, [L_ADD] = { add_c, add_v }, [L_SUB] = { sub_c, sub_v }, [L_RSUB] = { rsub_c, rsub_v },
        [L_MUL] = { mul_c, mul_v }, [L_MIN] = { min_c, min_v }, [L_MAX] = { max_c, max_v }, [L_SLT] = { slt_c, slt_v },
        [L_SGE] = { sge_c, sge_v }, [L_FRC] = { NULL, frc }, [L_RCP] = { NULL, rcp }, [L_RSQ] = { NULL, rsq },
        [L_DP3] = { dp3_c, dp3_v }, [L_DP4] = { dp4_c, dp4_v }, [L_MADC] = { mad_cc, mad_vc }, [L_MAD] = { mad_cv, mad_vv },
    },
    .power = power,
    .dot_at = { dp3_at, dp4_at },
    .project = project,
    .enter = enter,
    .leave = leave,
};
#endif
