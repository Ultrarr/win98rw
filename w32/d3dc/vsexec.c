/* D3D8/D3D9 core: runs a vertex shader with the x87, VS_LANES vertices
 * side by side. No code is generated at run time (docs/directx/plan.md,
 * principle 3: Crusoe).
 *
 * The instructions games' shaders consist of have loops of their own over
 * the vertices, component by component; a source is an address, the step
 * to the next vertex (0 for a constant) and the components to read. The
 * rest goes through a plain switch, vertex by vertex. The instructions'
 * results are those of the DirectX 8 and 9 SDK shader reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#include "vs.h"

typedef DWORD __attribute__((may_alias)) dword_a;       /* a float as its bits */

/* ------------------------------------------------------------------ maths */

static inline float vabs(float f) { return __builtin_fabsf(f); }
static inline float vsqrt(float f) { float r; __asm__("fsqrt" : "=t"(r) : "0"(f)); return r; }
static inline int vround(float f) { int i; __asm__("fistpl %0" : "=m"(i) : "t"(f) : "st"); return i; }

static float vfloor(float f)
{
    if (vabs(f) >= 8388608.0f)
        return f;
    int i = vround(f);
    return (float)i > f ? (float)(i - 1) : (float)i;
}

static float vexp2(float x)
{
    if (x > 127.0f)
        return 3.4e38f;
    if (x < -126.0f)
        return 0;
    float r;
    __asm__("fld %%st(0)\n\tfrndint\n\tfsubr %%st, %%st(1)\n\tfxch\n\tf2xm1\n\tfld1\n\tfaddp\n\tfscale\n\tfstp %%st(1)"
            : "=t"(r) : "0"(x));
    return r;
}

static float vlog2(float x)
{
    x = vabs(x);
    if (x == 0)
        return -3.4e38f;
    float r;
    __asm__("fld1\n\tfxch\n\tfyl2x" : "=t"(r) : "0"(x));
    return r;
}

static float vsin(float x) { float r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static float vcos(float x) { float r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }

static float vrcp(float x)
{
    if (x == 0)
        return 3.4e38f;
    return 1.0f / x;
}

static float vrsq(float x)
{
    x = vabs(x);
    if (x == 0)
        return 3.4e38f;
    return 1.0f / vsqrt(x);
}

static float vpow(float x, float y)
{
    x = vabs(x);
    if (x == 0)
        return y == 0 ? 1.0f : 0;
    return vexp2(y * vlog2(x));
}

static int compare(int cmp, float a, float b)
{
    switch (cmp) {
    case 1: return a > b;
    case 2: return a == b;
    case 3: return a >= b;
    case 4: return a < b;
    case 5: return a != b;
    case 6: return a <= b;
    }
    return 0;
}

/* ---------------------------------------------------------------- sources */

struct arg {
    const float *p;             /* the first vertex's register */
    int step;                   /* floats to the next one's: 4, or 0 for a constant */
    const BYTE *swz;
};
static const BYTE as_is[4] = { 0, 1, 2, 3 };

static const float *constant(const struct vs_run *R, int reg)
{
    static const float zero[4];
    return reg >= R_CONST && reg < R_END ? R->c->f[reg - R_CONST] : zero;
}

/* source s, or the register row after it (matrix instructions); tmp is
 * where it goes if it must be made */
static void load(struct vs_run *R, const struct vs_src *s, int row, float (*tmp)[4], struct arg *a)
{
    int reg = s->reg + row, n = R->n;
    a->swz = s->swz;
    if (s->reg < R_OWN) {
        a->p = reg < R_OWN ? R->r[reg][0] : constant(R, 0);
        a->step = reg < R_OWN ? 4 : 0;
    } else if (s->rel != 1) {
        a->p = constant(R, reg + (s->rel ? R->aL : 0));
        a->step = 0;
    } else {
        for (int i = 0; i < n; i++)
            vs_copy(tmp[i], constant(R, reg + R->a0[i][s->relc]));
        a->p = tmp[0];
        a->step = 4;
    }
    if (s->mod) {
        const DWORD keep = s->mod & 2 ? 0x7FFFFFFF : ~0u, flip = s->mod & 1 ? 0x80000000 : 0;
        const dword_a *from = (const dword_a *)a->p;
        dword_a *to = (dword_a *)tmp;
        for (int i = a->step ? n * 4 : 4; i; i--)
            *to++ = (*from++ & keep) ^ flip;
        a->p = tmp[0];
    }
}

/* a with its components in their own order, for the loops over whole
 * vectors. It may be in one of tmp already, as the other source may. */
static void in_order(struct vs_run *R, struct arg *a, const struct arg *other)
{
    if (*(const dword_a *)a->swz == 0x03020100)
        return;
    int n = R->n, at = 0;
    while (at < 4 && a->p != R->tmp[at][0])
        at++;
    if (at == 4)
        at = other->p == R->tmp[0][0];
    float (*tmp)[4] = R->tmp[at];
    const dword_a *x = (const dword_a *)a->p + a->swz[0], *y = (const dword_a *)a->p + a->swz[1];
    const dword_a *z = (const dword_a *)a->p + a->swz[2], *w = (const dword_a *)a->p + a->swz[3];
    dword_a *to = (dword_a *)tmp;
    for (int i = a->step ? n * 4 : 4, k = 0; k < i; k += 4) {
        DWORD x_ = x[k], y_ = y[k], z_ = z[k], w_ = w[k];       /* it may be tmp itself */
        to[k] = x_;
        to[k + 1] = y_;
        to[k + 2] = z_;
        to[k + 3] = w_;
    }
    a->p = tmp[0];
    a->swz = as_is;
}

static void swap(struct arg *a, struct arg *b)
{
    struct arg t = *a;
    *a = *b;
    *b = t;
}

/* ------------------------------------------------------------------ loops */

/* one component of a result: o, x, y and z are 4 floats apart from vertex
 * to vertex, a constant is k or m */
#define LANES(result) for (int i = 0, e = n * 4; i < e; i += 4) o[i] = result

static void mov_v(float *o_, const float *x_, int n)
{
    dword_a *o = (dword_a *)o_;
    const dword_a *x = (const dword_a *)x_;
    LANES(x[i]);
}
static void set(float *o_, float k_, int n)
{
    dword_a *o = (dword_a *)o_;
    const DWORD k = *(const dword_a *)&k_;
    LANES(k);
}
static void add_vv(float *o, const float *x, const float *y, int n) { LANES(x[i] + y[i]); }
static void add_vc(float *o, const float *x, const float k, int n) { LANES(x[i] + k); }
static void sub_vv(float *o, const float *x, const float *y, int n) { LANES(x[i] - y[i]); }
static void sub_cv(float *o, const float k, const float *y, int n) { LANES(k - y[i]); }
static void mul_vv(float *o, const float *x, const float *y, int n) { LANES(x[i] * y[i]); }
static void mul_vc(float *o, const float *x, const float k, int n) { LANES(x[i] * k); }
static void mad_vvv(float *o, const float *x, const float *y, const float *z, int n) { LANES(x[i] * y[i] + z[i]); }
static void mad_vvc(float *o, const float *x, const float *y, const float k, int n) { LANES(x[i] * y[i] + k); }
static void mad_vcv(float *o, const float *x, const float k, const float *z, int n) { LANES(x[i] * k + z[i]); }
static void mad_vcc(float *o, const float *x, const float k, const float m, int n) { LANES(x[i] * k + m); }

/* one component of the instruction in, from its sources */
static void component(int op, float *o, const struct arg *a, int c, int n)
{
    const float *x = a[0].p + a[0].swz[c], *y = a[1].p + a[1].swz[c], *z = a[2].p + a[2].swz[c];
    const int sx = a[0].step, sy = a[1].step;
    switch (op) {
    case OP_ADD:
        if (sy) add_vv(o, x, y, n);
        else add_vc(o, x, *y, n);
        return;
    case OP_SUB:
        if (!sy) add_vc(o, x, -*y, n);
        else if (sx) sub_vv(o, x, y, n);
        else sub_cv(o, *x, y, n);
        return;
    case OP_MUL:
        if (sy) mul_vv(o, x, y, n);
        else mul_vc(o, x, *y, n);
        return;
    case OP_MAD:
        if (sy && a[2].step) mad_vvv(o, x, y, z, n);
        else if (sy) mad_vvc(o, x, y, *z, n);
        else if (a[2].step) mad_vcv(o, x, *y, z, n);
        else mad_vcc(o, x, *y, *z, n);
        return;
#define STEPS(result) for (int i = 0; i < n; i++, x += sx, y += sy) o[i * 4] = result
    case OP_MIN: STEPS(*x < *y ? *x : *y); return;
    case OP_MAX: STEPS(*x > *y ? *x : *y); return;
    case OP_SLT: STEPS(*x < *y ? 1.0f : 0.0f); return;
    case OP_SGE: STEPS(*x >= *y ? 1.0f : 0.0f); return;
#undef STEPS
    default:                            /* mov */
        if (sx) mov_v(o, x, n);
        else set(o, *x, n);
    }
}

/* the dot products of n vectors a with b, a constant or another n, 4 floats apart from o on */
static void dot(float *o, const struct arg *a, const struct arg *b, int four, int n)
{
    const float *x = a->p, *y = b->p;
    if (b->step) {
        if (four)
            LANES(x[i] * y[i] + x[i + 1] * y[i + 1] + x[i + 2] * y[i + 2] + x[i + 3] * y[i + 3]);
        else
            LANES(x[i] * y[i] + x[i + 1] * y[i + 1] + x[i + 2] * y[i + 2]);
    } else {
        if (four)
            LANES(x[i] * y[0] + x[i + 1] * y[1] + x[i + 2] * y[2] + x[i + 3] * y[3]);
        else
            LANES(x[i] * y[0] + x[i + 1] * y[1] + x[i + 2] * y[2]);
    }
}

/* one value per vertex, 4 floats apart, to the components of the mask */
static void splat(float *o, const float *from, int mask, int n)
{
    for (int c = 0; c < 4; c++)
        if (mask & (1 << c))
            mov_v(o + c, from, n);
}

/* ----------------------------------------------------- vertex by vertex */

static inline float dp3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

#define EACH for (int i = 0; i < 4; i++)
#define SPLAT d[0] = d[1] = d[2] = d[3]             /* a scalar result */
static void one(const struct dc_vs *vs, int op, const float *a, const float *b, const float *c, float *d)
{
    switch (op) {
    case OP_LRP: EACH d[i] = a[i] * (b[i] - c[i]) + c[i]; break;
    case OP_EXP: SPLAT = vexp2(a[3]); break;
    case OP_LOG: SPLAT = vlog2(a[3]); break;
    case OP_EXPP:
        if ((vs->version & 0xFFFF) >= 0x200) {
            SPLAT = vexp2(a[3]);
        } else {
            float f = vfloor(a[3]);
            d[0] = vexp2(f);
            d[1] = a[3] - f;
            d[2] = vexp2(a[3]);
            d[3] = 1;
        }
        break;
    case OP_LOGP:
        if ((vs->version & 0xFFFF) >= 0x200) {
            SPLAT = vlog2(a[3]);
        } else {
            float v = vabs(a[3]);
            if (v == 0) {
                d[0] = d[2] = -3.4e38f;
                d[1] = 1;
            } else {
                float l = vlog2(v), e = vfloor(l);
                d[0] = e;
                d[1] = v / vexp2(e);
                d[2] = l;
            }
            d[3] = 1;
        }
        break;
    case OP_LIT: {
        float p = a[3] < -127.9961f ? -127.9961f : a[3] > 127.9961f ? 127.9961f : a[3];
        d[0] = 1;
        d[1] = a[0] > 0 ? a[0] : 0;
        d[2] = a[0] > 0 && a[1] > 0 ? vpow(a[1], p) : 0;
        d[3] = 1;
        break;
    }
    case OP_DST: d[0] = 1; d[1] = a[1] * b[1]; d[2] = a[2]; d[3] = b[3]; break;
    case OP_FRC: EACH d[i] = a[i] - vfloor(a[i]); break;
    case OP_POW: SPLAT = vpow(a[3], b[3]); break;
    case OP_CRS:
        d[0] = a[1] * b[2] - a[2] * b[1];
        d[1] = a[2] * b[0] - a[0] * b[2];
        d[2] = a[0] * b[1] - a[1] * b[0];
        d[3] = 0;
        break;
    case OP_SGN: EACH d[i] = a[i] > 0 ? 1.0f : a[i] < 0 ? -1.0f : 0.0f; break;
    case OP_ABS: EACH d[i] = vabs(a[i]); break;
    case OP_NRM: {
        float f = vrsq(dp3(a, a));
        EACH d[i] = a[i] * f;
        break;
    }
    case OP_SINCOS: d[0] = vcos(a[3]); d[1] = vsin(a[3]); d[2] = d[3] = 0; break;
    }
}

static void one_by_one(const struct dc_vs *vs, const struct vs_ins *in, const struct arg *a, float *o, int n)
{
    static const struct arg none = { NULL, 0, as_is };
    static const float zero[4];
    float v[3][4], d[4];
    for (int i = 0; i < n; i++, o += 4) {
        for (int k = 0; k < 3; k++) {
            const struct arg *s = k < in->nfetch ? &a[k] : &none;
            const float *p = s->p ? s->p + i * s->step : zero;
            EACH v[k][i] = p[s->swz[i]];
        }
        one(vs, in->op, v[0], v[1], v[2], d);
        EACH if (in->mask & (1 << i)) o[i] = d[i];
    }
}

/* -------------------------------------------------------------- execution */

/* does a component of the result change one that a later component still
 * needs of the same register? */
static int in_its_way(const struct vs_ins *in, const float *o, const struct arg *a)
{
    for (int k = 0; k < in->nfetch; k++)
        if (a[k].p == o)
            for (int c = 1; c < 4; c++)
                if ((in->mask & (1 << c)) && a[k].swz[c] < c && (in->mask & (1 << a[k].swz[c])))
                    return 1;
    return 0;
}

/* the arithmetic: everything but flow control and a0 */
static void compute(const struct dc_vs *vs, const struct vs_ins *in, struct vs_run *R)
{
    struct arg a[3];
    const int n = R->n, mask = in->mask;
    float *o = R->r[in->dst][0], *t = R->tmp[3][0];
    for (int k = 0; k < in->nfetch; k++)
        load(R, &in->s[k], 0, R->tmp[k], &a[k]);
    switch (in->op) {
    case OP_MOV: case OP_MOVA:
        if (mask == 15 && a[0].step && *(const dword_a *)a[0].swz == 0x03020100) {
            if (a[0].p != o)
                memcpy(o, a[0].p, (unsigned)n * 16);
            break;
        }
        a[1] = a[2] = a[0];
        goto by_component;
    case OP_MAD:
        if (!a[0].step)
            swap(&a[0], &a[1]);
        if (!a[0].step)
            goto spread;
        goto by_component;
    case OP_ADD: case OP_MUL:
        if (!a[0].step)
            swap(&a[0], &a[1]);
        /* fall through */
    case OP_SUB:
        a[2] = a[1];
        if (!a[0].step && !a[1].step)
            goto spread;
        goto by_component;
    case OP_MIN: case OP_MAX: case OP_SLT: case OP_SGE:
        a[2] = a[1];
        goto by_component;
    spread:                             /* constants only: rare, so the first as if of the vertices */
        for (int i = 0; i < n; i++)
            vs_copy(t + i * 4, a[0].p);
        a[0].p = t;
        a[0].step = 4;
    by_component: {
        float *to = in_its_way(in, o, a) ? t : o;
        for (int c = 0; c < 4; c++)
            if (mask & (1 << c))
                component(in->op, to + c, a, c, n);
        for (int c = 0; c < 4 && to != o; c++)
            if (mask & (1 << c))
                mov_v(o + c, to + c, n);
        break;
    }
    case OP_DP3: case OP_DP4: {
        if (!a[0].step)
            swap(&a[0], &a[1]);
        if (!a[0].step) {
            for (int i = 0; i < n; i++)
                vs_copy(t + i * 4, a[0].p);
            a[0].p = t;
            a[0].step = 4;
        }
        in_order(R, &a[0], &a[1]);
        in_order(R, &a[1], &a[0]);
        /* a vertex's sources are read before its result is there */
        float *to = mask & (mask - 1) ? t : o + __builtin_ctz((unsigned)mask | 16);
        if (!mask)
            break;
        dot(to, &a[0], &a[1], in->op == OP_DP4, n);
        if (to == t)
            splat(o, t, mask, n);
        break;
    }
    case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2: {
        const int op = in->op, rows = op == OP_M4x4 || op == OP_M3x4 ? 4 : op == OP_M3x2 ? 2 : 3;
        if (!a[0].step) {
            for (int i = 0; i < n; i++)
                vs_copy(t + i * 4, a[0].p);
            a[0].p = t;
            a[0].step = 4;
        }
        in_order(R, &a[0], &a[0]);
        if (a[0].p == o) {              /* every row needs all of it */
            memcpy(R->tmp[0], o, (unsigned)n * 16);
            a[0].p = R->tmp[0][0];
        }
        for (int c = 0; c < 4; c++) {
            if (!(mask & (1 << c)))
                continue;
            if (c >= rows) {
                set(o + c, 0, n);
                continue;
            }
            load(R, &in->s[1], c, R->tmp[1], &a[1]);
            in_order(R, &a[1], &a[0]);
            dot(o + c, &a[0], &a[1], op == OP_M4x4 || op == OP_M4x3, n);
        }
        break;
    }
    case OP_RCP: case OP_RSQ: {
        const float *x = a[0].p + a[0].swz[3];
        for (int i = 0; i < n; i++, x += a[0].step)
            t[i * 4] = in->op == OP_RCP ? vrcp(*x) : vrsq(*x);
        splat(o, t, mask, n);
        break;
    }
    default:
        one_by_one(vs, in, a, o, n);
    }
    if (in->sat)
        for (int c = 0; c < 4; c++)
            for (int i = 0; (mask & (1 << c)) && i < n; i++) {
                float f = o[i * 4 + c];
                o[i * 4 + c] = f < 0 ? 0 : f > 1 ? 1 : f;
            }
}

/* what an output is that the shader does not write */
static void preset(vs_reg *out, int r, int n)
{
    static const float first[VS_OUTS][4] = {
        { 0, 0, 0, 1 }, { 1, 0, 0, 0 }, { 1, 0, 0, 0 }, { 1, 1, 1, 1 }, { 0, 0, 0, 0 },
        { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
        { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
    };
    for (int i = 0; i < n; i++)
        vs_copy(out[r][i], first[r]);
}

void vs_start(const struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c)
{
    R->c = c;
    if (!R->out_used)                   /* new */
        R->out_used = (1u << VS_OUTS) - 1;
    DWORD again = R->out_used & ~vs->out_written;
    for (int r = 0; again; r++, again >>= 1)
        if (again & 1)
            preset(R->r + R_OUT, r, VS_LANES);
    R->out_used = vs->out_written | 1u << O_POS;
}

void vs_exec(const struct dc_vs *vs, struct vs_run *R, int n)
{
    struct { int count, aL, step; } loops[8];
    int nl = 0, calls[8], nc = 0, steps = 0, pc = 0;
    const struct vs_ins *code = vs->ins;
    R->n = n;
    for (DWORD r = 0, partly = vs->out_written & ~vs->out_whole; partly; r++, partly >>= 1)
        if (partly & 1)
            preset(R->r + R_OUT, (int)r, n);
    memset(R->a0, 0, (unsigned)n * sizeof R->a0[0]);
    for (;;) {
        const struct vs_ins *in = &code[pc++];
        if (++steps > 65536)
            return;                     /* a runaway loop: give up on the vertex */
        switch (in->op) {
        case OP_END:
            return;
        case OP_NOP: case OP_LABEL: case OP_ENDIF:
            continue;
        default:
            if (in->dst != DST_A0) {
                compute(vs, in, R);
                continue;
            }
            /* a0, by mov or mova */
            {
                struct arg a;
                load(R, &in->s[0], 0, R->tmp[0], &a);
                for (int i = 0; i < n; i++, a.p += a.step)
                    for (int c = 0; c < 4; c++)
                        if (in->mask & (1 << c))
                            R->a0[i][c] = vround(a.p[a.swz[c]]);
            }
            continue;
        /* flow control */
        case OP_IF:
            if (!R->c->b[in->s[0].reg])
                pc = in->jump;
            continue;
        case OP_IFC: case OP_BREAKC: {  /* a shader with these runs for one vertex */
            struct arg a, b;
            load(R, &in->s[0], 0, R->tmp[0], &a);
            load(R, &in->s[1], 0, R->tmp[1], &b);
            int yes = compare(in->cmp, a.p[a.swz[0]], b.p[b.swz[0]]);
            if (in->op == OP_IFC) {
                if (!yes)
                    pc = in->jump;
                continue;
            }
            if (!yes)
                continue;
        }
            /* fall through */
        case OP_BREAK:
            if (nl) {
                if (code[in->jump].op == OP_ENDLOOP)
                    R->aL = loops[nl - 1].aL;
                nl--;
            }
            pc = in->jump + 1;
            continue;
        case OP_ELSE:
            pc = in->jump;
            continue;
        case OP_REP: case OP_LOOP: {
            const int *ic = R->c->i[in->s[in->op == OP_LOOP ? 1 : 0].reg];
            if (ic[0] <= 0 || nl >= 8) {
                pc = in->jump;
                continue;
            }
            loops[nl].count = ic[0];
            loops[nl].aL = R->aL;
            loops[nl].step = ic[2];
            if (in->op == OP_LOOP)
                R->aL = ic[1];
            nl++;
            continue;
        }
        case OP_ENDLOOP: case OP_ENDREP:
            if (!nl)
                return;
            if (--loops[nl - 1].count > 0) {
                if (in->op == OP_ENDLOOP)
                    R->aL += loops[nl - 1].step;
                pc = in->jump;
            } else {
                if (in->op == OP_ENDLOOP)
                    R->aL = loops[nl - 1].aL;
                nl--;
            }
            continue;
        case OP_CALLNZ:
            if (!R->c->b[in->s[1].reg])
                continue;
            /* fall through */
        case OP_CALL:
            if (nc >= 8)
                return;
            calls[nc++] = pc;
            pc = in->jump;
            continue;
        case OP_RET:
            if (!nc)
                return;
            pc = calls[--nc];
            continue;
        }
    }
}
