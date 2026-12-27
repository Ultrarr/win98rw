/* D3D8/D3D9 core: runs a vertex shader, VS_LANES vertices side by side: goes
 * through the steps vscomp.c made of it. No code is generated at run time
 * (docs/directx/plan.md, principle 3: Crusoe).
 *
 * The instructions games' shaders consist of are loops over the vertices,
 * component by component (vsloop.c, vssse.c). The rest goes through a plain
 * switch, vertex by vertex. The instructions' results are those of the
 * DirectX 8 and 9 SDK shader reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#include "vs.h"

typedef DWORD __attribute__((may_alias)) dword_a;       /* a float as its bits */
typedef int __attribute__((may_alias)) int_a;

/* ------------------------------------------------------------------ maths */

static inline float vabs(float f) { return __builtin_fabsf(f); }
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

/* ----------------------------------------------------- vertex by vertex */

#define EACH for (int i = 0; i < 4; i++)
#define SPLAT d[0] = d[1] = d[2] = d[3]             /* a scalar result */
static void one(const struct dc_vs *vs, int op, const float *a, const float *b, float *d)
{
    switch (op) {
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
    case OP_POW: SPLAT = vpow(a[3], b[3]); break;
    case OP_SGN: EACH d[i] = a[i] > 0 ? 1.0f : a[i] < 0 ? -1.0f : 0.0f; break;
    case OP_SINCOS: d[0] = vcos(a[3]); d[1] = vsin(a[3]); d[2] = d[3] = 0; break;
    }
}

static void one_by_one(const struct dc_vs *vs, const struct vs_step *s, int n)
{
    const float *const from[2] = { s->x, s->y };
    float v[2][4], d[4];
    for (int at = 0; at < n; at++) {
        for (int k = 0; k < s->in->nfetch; k++)
            EACH v[k][i] = from[k][i * VS_LANES + at];
        one(vs, s->in->op, v[0], v[1], d);
        EACH if (s->in->mask & (1 << i)) s->o[i * VS_LANES + at] = d[i];
    }
}

/* lit whose power is a whole number for all vertices, as it is where a
 * constant has it: multiplications do */
static int lit(const struct vs_step *s, struct vs_run *R)
{
    static const float zero, one_ = 1.0f;
    const float *x = s->x, *y = x + VS_LANES, *w = x + 3 * VS_LANES;
    const int n = R->n, mask = s->in->mask;
    for (int i = 1; i < n; i++)
        if (((const dword_a *)w)[i] != *(const dword_a *)w)
            return 0;
    if (!(*w >= 1.0f && *w <= 127.0f))
        return 0;
    const int k = vround(*w);
    if ((float)k != *w)
        return 0;
    float *t = R->tmp[3][0], *o = s->o;
    if (mask & 4) {
        vs_loops->power(t, y, k, n);
        for (int i = 0; i < n; i++)
            if (((const int_a *)x)[i] <= 0)
                t[i] = 0;
    }
    if (mask & 2)
        vs_loops->f[L_MAX][0](o + VS_LANES, x, &zero, NULL, n);
    if (mask & 4)
        vs_loops->f[L_MOV][1](o + 2 * VS_LANES, t, NULL, NULL, n);
    if (mask & 1)
        vs_loops->f[L_MOV][0](o, &one_, NULL, NULL, n);
    if (mask & 8)
        vs_loops->f[L_MOV][0](o + 3 * VS_LANES, &one_, NULL, NULL, n);
    return 1;
}

/* -------------------------------------------------------------- the steps */

const struct vs_loops *vs_loops = &vs_x87;

static const float *constant(const struct vs_run *R, int reg)
{
    static const float zero[4];
    return (unsigned)reg < VS_CONSTS ? R->c->f[reg] : zero;
}

/* the constant source s has for all vertices, or NULL */
static const float *for_all(const struct vs_run *R, const struct vs_step *s)
{
    if (s->s->rel == 2)
        return constant(R, s->reg + R->aL);
    return R->a0_same[s->s->relc] ? constant(R, s->reg + R->a0[s->s->relc][0]) : NULL;
}

static inline DWORD changed(const float *from, int mod)
{
    return (*(const dword_a *)from & (mod & 2 ? 0x7FFFFFFF : ~0u)) ^ (mod & 1 ? 0x80000000 : 0);
}

static void fetch(const struct vs_run *R, const struct vs_step *s, float *o)
{
    const float *all = for_all(R, s);
    const struct vs_src *src = s->s;
    if (all) {
        for (int c = 0; c < 4; c++) {
            union { DWORD u; float f; } v = { changed(all + src->swz[c], src->mod) };
            if (s->need & (1 << c))
                vs_loops->f[L_MOV][0](o + c * VS_LANES, &v.f, NULL, NULL, R->n);
        }
        return;
    }
    for (int i = 0; i < R->n; i++) {
        const float *k = constant(R, s->reg + R->a0[src->relc][i]);
        if (!src->mod && *(const dword_a *)src->swz == 0x03020100) {
            vs_put((float (*)[VS_LANES])o, i, k);
            continue;
        }
        for (int c = 0; c < 4; c++)
            ((dword_a *)o)[c * VS_LANES + i] = changed(k + src->swz[c], src->mod);
    }
}

static void address(struct vs_run *R, const float *x, int c, int n)
{
    int *to = R->a0[c];
    const int first = vround(x[0]);
    int low = first, high = first;
    for (int i = 0; i < R->n; i++) {
        const int a = vround(x[i]);
        to[i] = a;
        if (a < low)
            low = a;
        if (a > high)
            high = a;
        R->at[c][i] = R->c->f[0] + a * 4;
    }
    for (int i = R->n; i < n; i++)      /* the loops look there */
        R->at[c][i] = R->at[c][0];
    R->a0_low[c] = low;
    R->a0_high[c] = high;
    R->a0_same[c] = low == high;
}

static void other(const struct dc_vs *vs, struct vs_run *R, const struct vs_step *s, int n)
{
    switch (s->kind) {
    case S_CONST:
        EACH ((dword_a *)s->o)[i] = changed(s->x + s->s->swz[i], s->s->mod);
        return;
    case S_FETCH:
        fetch(R, s, s->o);
        return;
    case S_DOT: {
        const float *k = for_all(R, s);
        const int c = s->s->relc;
        if (k) {
            vs_loops->f[s->what][0](s->o, s->x, k, NULL, n);
        } else if (s->reg + R->a0_low[c] >= 0 && s->reg + R->a0_high[c] < VS_CONSTS) {
            vs_loops->dot_at[s->what == L_DP4](s->o, s->x, R->at[c], s->reg * 16, n);
        } else {
            fetch(R, s, (float *)s->y);
            vs_loops->f[s->what][1](s->o, s->x, s->y, NULL, n);
        }
        return;
    }
    case S_ADDRESS:
        address(R, s->x, s->what, n);
        return;
    case S_LIT:
        if (lit(s, R))
            return;
        /* fall through */
    case S_ONE:
        one_by_one(vs, s, R->n);
    }
}

/* the steps up to the end of the list, or count */
static inline __attribute__((always_inline)) void steps(const struct dc_vs *vs, struct vs_run *R, const struct vs_step *s, int count)
{
    const int n = (R->n + 3) & ~3;
    for (; count; s++, count--) {
        if (s->f)
            s->f(s->o, s->x, s->y, s->z, n);
        else if (s->kind == S_END)
            return;
        else
            other(vs, R, s, n);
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
        vs_put(out[r], i, first[r]);
}

/* a comparison's source */
static float first_of(const struct vs_run *R, const struct vs_src *s)
{
    const int c = s->swz[0];
    union { DWORD u; float f; } v;
    if (s->reg < R_OWN)
        v.u = changed(R->r[s->reg][c], s->mod);
    else
        v.u = changed(constant(R, s->reg - R_CONST + (s->rel == 1 ? R->a0[s->relc][0] : s->rel ? R->aL : 0)) + c, s->mod);
    return v.f;
}

int vs_start(struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c)
{
    if (vs->for_run != R && !vs_compile(vs, R, c))
        return 0;
    R->c = c;
    R->n = VS_LANES;
    if (!R->out_used)                   /* new */
        R->out_used = (1u << VS_OUTS) - 1;
    DWORD again = R->out_used & ~vs->out_written;
    for (int r = 0; again; r++, again >>= 1)
        if (again & 1)
            preset(R->r + R_OUT, r, VS_LANES);
    R->out_used = vs->out_written | 1u << O_POS;
    /* before the steps: of an output that is the same for all they may only write a part */
    for (DWORD r = 0, partly = vs->out_same & ~vs->out_whole; partly; r++, partly >>= 1)
        if (partly & 1)
            preset(R->r + R_OUT, (int)r, VS_LANES);
    if (vs->addressed) {
        memset(R->a0, 0, sizeof R->a0);
        memset(R->a0_same, 1, sizeof R->a0_same);
    }
    steps(vs, R, vs->once, -1);
    return 1;
}

void vs_exec(const struct dc_vs *vs, struct vs_run *R, int n)
{
    struct { int count, aL, step; } turns[8];
    int nl = 0, calls[8], nc = 0, count = 0, pc = 0;
    const struct vs_ins *code = vs->ins;
    R->n = n;
    for (DWORD r = 0, partly = vs->out_written & ~(vs->out_whole | vs->out_same); partly; r++, partly >>= 1)
        if (partly & 1)
            preset(R->r + R_OUT, (int)r, n);
    if (vs->straight) {
        steps(vs, R, vs->each, -1);
        return;
    }
    if (vs->addressed) {
        memset(R->a0, 0, sizeof R->a0);
        memset(R->a0_same, 1, sizeof R->a0_same);
    }
    for (;;) {
        const struct vs_ins *in = &code[pc++];
        if (++count > 65536)
            return;                     /* a runaway loop: give up on the vertex */
        switch (in->op) {
        case OP_END:
            return;
        case OP_NOP: case OP_LABEL: case OP_ENDIF:
            continue;
        default:
            steps(vs, R, vs->each + in->step, in->steps);
            continue;
        /* flow control */
        case OP_IF:
            if (!R->c->b[in->s[0].reg])
                pc = in->jump;
            continue;
        case OP_IFC: case OP_BREAKC: {  /* a shader with these runs for one vertex */
            int yes = compare(in->cmp, first_of(R, &in->s[0]), first_of(R, &in->s[1]));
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
                    R->aL = turns[nl - 1].aL;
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
            turns[nl].count = ic[0];
            turns[nl].aL = R->aL;
            turns[nl].step = ic[2];
            if (in->op == OP_LOOP)
                R->aL = ic[1];
            nl++;
            continue;
        }
        case OP_ENDLOOP: case OP_ENDREP:
            if (!nl)
                return;
            if (--turns[nl - 1].count > 0) {
                if (in->op == OP_ENDLOOP)
                    R->aL += turns[nl - 1].step;
                pc = in->jump;
            } else {
                if (in->op == OP_ENDLOOP)
                    R->aL = turns[nl - 1].aL;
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
