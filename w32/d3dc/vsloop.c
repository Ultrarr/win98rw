/* D3D8/D3D9 core: what vertex shaders spend their time in, for the x87: one
 * component of an instruction for all vertices, and dot products.
 *
 * Four vertices (two for the dot products) are on their way through the FPU
 * at once: a Pentium starts an addition or multiplication every cycle, but
 * has the result only three cycles later, and fxch costs it nothing. The
 * order of the steps within a vertex is that of the instruction, so the
 * results are those of the SSE loops (vssse.c) to the last bit.
 *
 * n is rounded up by the caller: the registers have room, and what comes out
 * for vertices there are none of is not looked at.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#include "vs.h"

typedef DWORD __attribute__((may_alias)) dword_a;       /* a float as its bits */
typedef int __attribute__((may_alias)) int_a;

#define LOOP(name, body, stepx, stepy, stepz)                                                                          \
    static void name(float *o, const float *x, const float *y, const float *z, int n)                                  \
    {                                                                                                                  \
        __asm__ volatile("1:\n\t" body "add $16, %[o]\n\t" stepx stepy stepz "sub $4, %[n]\n\tjg 1b"                   \
                         : [o] "+r"(o), [x] "+r"(x), [y] "+r"(y), [z] "+rm"(z), [n] "+rm"(n)                           \
                         : : "memory", "cc", "st", "st(1)", "st(2)", "st(3)");                                         \
    }
#define L(s) s "\n\t"
#define GO(r) L("add $16, %[" r "]")
#define VEC(r, at) #at "(%[" r "])"
#define ONE(r, at) "(%[" r "])"

/* x op y */
#define TWO(op, Y)                                                                                                     \
    L("flds " VEC("x", 0)) L(op " " Y("y", 0)) L("flds " VEC("x", 4)) L(op " " Y("y", 4))                              \
    L("flds " VEC("x", 8)) L(op " " Y("y", 8)) L("flds " VEC("x", 12)) L(op " " Y("y", 12))                            \
    L("fxch %%st(3)") L("fstps (%[o])") L("fxch %%st(1)") L("fstps 4(%[o])") L("fstps 8(%[o])") L("fstps 12(%[o])")
LOOP(add_vv, TWO("fadds", VEC), GO("x"), GO("y"), "")
LOOP(add_vc, TWO("fadds", ONE), GO("x"), "", "")
LOOP(sub_vv, TWO("fsubs", VEC), GO("x"), GO("y"), "")
LOOP(sub_vc, TWO("fsubs", ONE), GO("x"), "", "")
LOOP(rsub_vc, TWO("fsubrs", ONE), GO("x"), "", "")
LOOP(mul_vv, TWO("fmuls", VEC), GO("x"), GO("y"), "")
LOOP(mul_vc, TWO("fmuls", ONE), GO("x"), "", "")

/* x * y + z */
#define THREE(Y, Z)                                                                                                    \
    L("flds " VEC("x", 0)) L("fmuls " Y("y", 0)) L("flds " VEC("x", 4)) L("fmuls " Y("y", 4))                          \
    L("flds " VEC("x", 8)) L("fmuls " Y("y", 8)) L("flds " VEC("x", 12)) L("fmuls " Y("y", 12))                        \
    L("fxch %%st(3)") L("fadds " Z("z", 0)) L("fxch %%st(2)") L("fadds " Z("z", 4))                                    \
    L("fxch %%st(1)") L("fadds " Z("z", 8)) L("fxch %%st(3)") L("fadds " Z("z", 12))                                   \
    L("fxch %%st(2)") L("fstps (%[o])") L("fstps 4(%[o])") L("fxch %%st(1)") L("fstps 8(%[o])") L("fstps 12(%[o])")
#define LOOP3(name, Y, Z, stepy, stepz)                                                                                \
    static void name(float *o, const float *x, const float *y, const float *z, int n)                                  \
    {                                                                                                                  \
        __asm__ volatile("1:\n\t" THREE(Y, Z) "add $16, %[o]\n\t" GO("x") stepy stepz "sub $4, %[n]\n\tjg 1b"          \
                         : [o] "+r"(o), [x] "+r"(x), [y] "+r"(y), [z] "+r"(z), [n] "+rm"(n)                            \
                         : : "memory", "cc", "st", "st(1)", "st(2)", "st(3)");                                         \
    }
LOOP3(mad_vvv, VEC, VEC, GO("y"), GO("z"))
LOOP3(mad_vvc, VEC, ONE, GO("y"), "")
LOOP3(mad_vcv, ONE, VEC, "", GO("z"))
LOOP3(mad_vcc, ONE, ONE, "", "")

/* The dot products of two vertices. A register's component is VS_LANES
 * floats after the one before, a constant's is the next float. */
#define XC(c, at) "64*" #c "+" #at "(%[x])"
#define YV(c, at) "64*" #c "+" #at "(%[y])"
#define YC(c, at) "4*" #c "(%[y])"
#define MORE(Y, c)                                                                                                     \
    L("flds " XC(c, 0)) L("fmuls " Y(c, 0)) L("flds " XC(c, 4)) L("fmuls " Y(c, 4))                                    \
    L("fxch %%st(1)") L("faddp %%st, %%st(3)") L("faddp %%st, %%st(1)")
#define DOT(Y, more)                                                                                                   \
    L("flds " XC(0, 0)) L("fmuls " Y(0, 0)) L("flds " XC(1, 0)) L("fmuls " Y(1, 0))                                    \
    L("flds " XC(0, 4)) L("fmuls " Y(0, 4)) L("flds " XC(1, 4)) L("fmuls " Y(1, 4))                                    \
    L("fxch %%st(2)") L("faddp %%st, %%st(3)") L("faddp %%st, %%st(1)") MORE(Y, 2) more                                \
    L("fxch %%st(1)") L("fstps (%[o])") L("fstps 4(%[o])")
#define DOTS(name, Y, more, stepy)                                                                                     \
    static void name(float *o, const float *x, const float *y, const float *z, int n)                                  \
    {                                                                                                                  \
        __asm__ volatile("1:\n\t" DOT(Y, more) "add $8, %[o]\n\tadd $8, %[x]\n\t" stepy "sub $2, %[n]\n\tjg 1b"        \
                         : [o] "+r"(o), [x] "+r"(x), [y] "+r"(y), [n] "+r"(n)                                          \
                         : : "memory", "cc", "st", "st(1)", "st(2)", "st(3)");                                         \
    }
DOTS(dp3_v, YV, "", L("add $8, %[y]"))
DOTS(dp3_c, YC, "", "")
DOTS(dp4_v, YV, MORE(YV, 3), L("add $8, %[y]"))
DOTS(dp4_c, YC, MORE(YC, 3), "")

/* Comparisons, on the bits: as whole numbers in this order floats compare
 * right, and what is not a number (the FPU makes negative ones) comes below
 * the smallest: for that the second source counts, as with minps. */
static inline int order(int b) { return b ^ (int)((DWORD)(b >> 31) >> 1); }
#define SMALLEST ((int)0x807FFFFF)
#define COMPARE(name, result)                                                                                          \
    static void name(float *o_, const float *x_, const float *y_, const float *z, int n)                               \
    {                                                                                                                  \
        int_a *o = (int_a *)o_;                                                                                        \
        const int_a *x = (const int_a *)x_, *y = (const int_a *)y_;                                                    \
        for (int i = 0; i < n; i++) {                                                                                  \
            const int a = x[i], b = y[i], p = order(a), q = order(b);                                                  \
            o[i] = result;                                                                                             \
        }                                                                                                              \
    }                                                                                                                  \
    static void name##_c(float *o_, const float *x_, const float *y_, const float *z, int n)                           \
    {                                                                                                                  \
        int_a *o = (int_a *)o_;                                                                                        \
        const int_a *x = (const int_a *)x_;                                                                            \
        const int b = *(const int_a *)y_, q = order(b);                                                                \
        for (int i = 0; i < n; i++) {                                                                                  \
            const int a = x[i], p = order(a);                                                                          \
            o[i] = result;                                                                                             \
        }                                                                                                              \
    }
#define ONE_BITS 0x3F800000
COMPARE(min_, p < q && p >= SMALLEST ? a : b)
#define max__c max_any
COMPARE(max_, p > q ? a : b)
#undef max__c
COMPARE(slt_, p < q && p >= SMALLEST ? ONE_BITS : 0)
COMPARE(sge_, p >= q ? ONE_BITS : 0)

/* mostly with 0: what is below has its sign */
static void max__c(float *o_, const float *x_, const float *y, const float *z, int n)
{
    int_a *o = (int_a *)o_;
    const int_a *x = (const int_a *)x_;
    if (*(const dword_a *)y) {
        max_any(o_, x_, y, z, n);
        return;
    }
    for (int i = 0; i < n; i += 2) {
        const int a = x[i], b = x[i + 1];
        o[i] = a & ~(a >> 31);
        o[i + 1] = b & ~(b >> 31);
    }
}

static void mov_v(float *o_, const float *x_, const float *y, const float *z, int n)
{
    dword_a *o = (dword_a *)o_;
    const dword_a *x = (const dword_a *)x_;
    for (; n > 0; n -= 4, o += 4, x += 4) {
        DWORD a = x[0], b = x[1];
        o[0] = a;
        o[1] = b;
        a = x[2];
        b = x[3];
        o[2] = a;
        o[3] = b;
    }
}
static void mov_c(float *o_, const float *x, const float *y, const float *z, int n)
{
    dword_a *o = (dword_a *)o_;
    const DWORD k = *(const dword_a *)x;
    for (; n > 0; n -= 4, o += 4)
        o[0] = o[1] = o[2] = o[3] = k;
}
#define BITS(name, result)                                                                                             \
    static void name(float *o_, const float *x_, const float *y, const float *z, int n)                                \
    {                                                                                                                  \
        dword_a *o = (dword_a *)o_;                                                                                    \
        const dword_a *x = (const dword_a *)x_;                                                                        \
        for (int i = 0; i < n; i++)                                                                                    \
            o[i] = result;                                                                                             \
    }
BITS(neg, x[i] ^ 0x80000000)
BITS(abs_, x[i] & 0x7FFFFFFF)
BITS(negabs, x[i] | 0x80000000)
static void sat(float *o_, const float *x_, const float *y, const float *z, int n)
{
    int_a *o = (int_a *)o_;
    const int_a *x = (const int_a *)x_;
    for (int i = 0; i < n; i++)
        o[i] = x[i] < 0 ? 0 : x[i] > ONE_BITS ? ONE_BITS : x[i];
}

static inline float root(float f) { float r; __asm__("fsqrt" : "=t"(r) : "0"(f)); return r; }
/* x less the whole number below it. Adding and taking away 3 * 2^22 rounds. */
static void frc(float *o, const float *x, const float *y, const float *z, int n)
{
    for (int i = 0; i < n; i++) {
        union { float f; DWORD u; } v;
        if ((((const dword_a *)x)[i] & 0x7FFFFFFF) >= 0x4A000000) {     /* 2^21 */
            const float a = x[i];
            float whole = a;
            if (__builtin_fabsf(a) < 8388608.0f) {
                __asm__("frndint" : "=t"(whole) : "0"(a));
                if (whole > a)
                    whole -= 1.0f;
            }
            o[i] = a - whole;
            continue;
        }
        const float up = x[i] + 12582912.0f;
        v.f = x[i] - (up - 12582912.0f);
        o[i] = v.f;
        if (v.u > 0x80000000)
            o[i] = v.f + 1.0f;
    }
}

static void rcp(float *o, const float *x, const float *y, const float *z, int n)
{
    for (int i = 0; i < n; i++)
        if (*(const dword_a *)&x[i] << 1)
            o[i] = 1.0f / x[i];
        else
            o[i] = 3.4e38f;
}
static float exact_rsq(float f) { return *(const dword_a *)&f << 1 ? 1.0f / root(__builtin_fabsf(f)) : 3.4e38f; }

/* One over the root, which a Pentium takes over a hundred cycles for: a
 * guess of 7 bits by the last bit of the exponent and the first of the
 * mantissa, then Newton's method twice, for two vertices at a time. The last
 * bit or two may be wrong; the shader reference asks for 22 bits, and for 1
 * to stay 1. */
static BYTE guess[256];
static inline int plain(DWORD b) { return b - 0x00800000 < 0x7F000000 && b != ONE_BITS; }
static void rsq(float *o, const float *x, const float *y, const float *z, int n)
{
    static const float half = 0.5f, more = 1.5f;
    if (!guess[255])
        for (int i = 0; i < 256; i++) {
            union { DWORD u; float f; } v = { (0x3F000000u | (DWORD)i << 16) + 0x8000 };
            v.f = exact_rsq(v.f) * 0.5f;
            guess[i] = (BYTE)((v.u - 0x3E800000 + 0x8000) >> 16);
        }
    for (int i = 0; i < n; i += 2) {
        const DWORD a = ((const dword_a *)x)[i] & 0x7FFFFFFF, b = ((const dword_a *)x)[i + 1] & 0x7FFFFFFF;
        if (!plain(a) || !plain(b)) {
            o[i] = exact_rsq(x[i]);
            o[i + 1] = exact_rsq(x[i + 1]);
            continue;
        }
        const DWORD ga = 0x5E800000 + ((DWORD)guess[a >> 16 & 255] << 16) - (a >> 24 << 23);
        const DWORD gb = 0x5E800000 + ((DWORD)guess[b >> 16 & 255] << 16) - (b >> 24 << 23);
        float ha, hb;
        __asm__("flds %[x0]\n\tfabs\n\tflds %[x1]\n\tfabs\n\tfxch %%st(1)\n\tfmuls %[half]\n\tfxch %%st(1)\n\tfmuls %[half]\n\t"
                "fxch %%st(1)\n\tfstps %[ha]\n\tfstps %[hb]\n\t"
                "flds %[ga]\n\tfmuls %[ga]\n\tflds %[gb]\n\tfmuls %[gb]\n\tfxch %%st(1)\n\tfmuls %[ha]\n\tfxch %%st(1)\n\tfmuls %[hb]\n\t"
                "fxch %%st(1)\n\tfsubrs %[more]\n\tfxch %%st(1)\n\tfsubrs %[more]\n\tfxch %%st(1)\n\tfmuls %[ga]\n\tfxch %%st(1)\n\tfmuls %[gb]\n\t"
                "fld %%st(1)\n\tfmul %%st, %%st\n\tfld %%st(1)\n\tfmul %%st, %%st\n\tfxch %%st(1)\n\tfmuls %[ha]\n\tfxch %%st(1)\n\tfmuls %[hb]\n\t"
                "fxch %%st(1)\n\tfsubrs %[more]\n\tfxch %%st(1)\n\tfsubrs %[more]\n\tfxch %%st(1)\n\tfmulp %%st, %%st(3)\n\tfmulp %%st, %%st(1)\n\t"
                "fxch %%st(1)\n\tfstps %[oa]\n\tfstps %[ob]"
                : [oa] "=m"(o[i]), [ob] "=m"(o[i + 1]), [ha] "=&m"(ha), [hb] "=&m"(hb)
                : [x0] "m"(x[i]), [x1] "m"(x[i + 1]), [ga] "m"(ga), [gb] "m"(gb), [half] "m"(half), [more] "m"(more)
                : "st", "st(1)", "st(2)", "st(3)");
    }
}

/* the dot products with a constant of each vertex, at bytes after at[] */
#define YA(c, at) "4*" #c "(%%eax)"
#define YB(c, at) "4*" #c "(%%ecx)"
#define TWO_OF(c)                                                                                                      \
    L("flds " XC(c, 0)) L("fmuls " YA(c, 0)) L("flds " XC(c, 4)) L("fmuls " YB(c, 4))                                  \
    L("fxch %%st(1)") L("faddp %%st, %%st(3)") L("faddp %%st, %%st(1)")
#define DOT_AT(name, more)                                                                                             \
    static void name(float *o, const float *x, const float *const *at, int bytes, int n)                               \
    {                                                                                                                  \
        __asm__ volatile("1:\n\t" L("movl (%[at]), %%eax") L("movl 4(%[at]), %%ecx") L("addl %[by], %%eax")            \
                         L("addl %[by], %%ecx")                                                                        \
                         L("flds " XC(0, 0)) L("fmuls " YA(0, 0)) L("flds " XC(1, 0)) L("fmuls " YA(1, 0))             \
                         L("flds " XC(0, 4)) L("fmuls " YB(0, 4)) L("flds " XC(1, 4)) L("fmuls " YB(1, 4))             \
                         L("fxch %%st(2)") L("faddp %%st, %%st(3)") L("faddp %%st, %%st(1)") TWO_OF(2) more            \
                         L("fxch %%st(1)") L("fstps (%[o])") L("fstps 4(%[o])")                                        \
                         "add $8, %[o]\n\tadd $8, %[x]\n\tadd $8, %[at]\n\tsubl $2, %[n]\n\tjg 1b"                     \
                         : [o] "+r"(o), [x] "+r"(x), [at] "+r"(at), [n] "+m"(n) : [by] "g"(bytes)                      \
                         : "eax", "ecx", "memory", "cc", "st", "st(1)", "st(2)", "st(3)");                             \
    }
DOT_AT(dp3_at, "")
DOT_AT(dp4_at, TWO_OF(3))

/* x to the power of k, a whole number, 0 where x is not over 0 */
static void power(float *o_, const float *x_, int k, int n)
{
    dword_a *o = (dword_a *)o_;
    const int_a *x = (const int_a *)x_;
    for (int i = 0; i < n; i++) {
        if (x[i] <= 0) {
            o[i] = 0;
            continue;
        }
        float s = x_[i], r = 1;
        for (int b = k;;) {
            if (b & 1)
                r *= s;
            if (!(b >>= 1))
                break;
            s *= s;
        }
        o_[i] = r;
    }
}

const struct vs_loops vs_x87 = {
    .f = {
        [L_MOV] = { mov_c, mov_v }, [L_NEG] = { NULL, neg }, [L_ABS] = { NULL, abs_ },
        [L_NEGABS] = { NULL, negabs }, [L_SAT] = { NULL, sat }, [L_ADD] = { add_vc, add_vv }, [L_SUB] = { sub_vc, sub_vv },
        [L_RSUB] = { rsub_vc, NULL }, [L_MUL] = { mul_vc, mul_vv }, [L_MIN] = { min__c, min_ }, [L_MAX] = { max__c, max_ },
        [L_SLT] = { slt__c, slt_ }, [L_SGE] = { sge__c, sge_ }, [L_FRC] = { NULL, frc }, [L_RCP] = { NULL, rcp }, [L_RSQ] = { NULL, rsq },
        [L_DP3] = { dp3_c, dp3_v }, [L_DP4] = { dp4_c, dp4_v }, [L_MADC] = { mad_vcc, mad_vvc }, [L_MAD] = { mad_vcv, mad_vvv },
    },
    .power = power,
    .dot_at = { dp3_at, dp4_at },
    .project = vs_project,
};
