/* D3D8/D3D9 core: vertex shaders 1.0, 1.1, 2.0 and 2.x in software.
 * vs_create checks the bytecode and turns it into a compact list of
 * instructions with resolved register offsets and jump targets; vs_exec
 * interprets that list for one vertex with the x87. No code is generated
 * at run time (docs/directx/plan.md, principle 3: Crusoe).
 *
 * The bytecode format (version token, instruction and parameter tokens,
 * register types, swizzles, modifiers) and the instructions' results are
 * those of the DirectX 8 and 9 SDK shader reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3dc.h"

/* opcodes */
enum {
    OP_NOP, OP_MOV, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX, OP_SLT,
    OP_SGE, OP_EXP, OP_LOG, OP_LIT, OP_DST, OP_LRP, OP_FRC, OP_M4x4, OP_M4x3, OP_M3x4, OP_M3x3, OP_M3x2,
    OP_CALL, OP_CALLNZ, OP_LOOP, OP_RET, OP_ENDLOOP, OP_LABEL, OP_DCL, OP_POW, OP_CRS, OP_SGN, OP_ABS,
    OP_NRM, OP_SINCOS, OP_REP, OP_ENDREP, OP_IF, OP_IFC, OP_ELSE, OP_ENDIF, OP_BREAK, OP_BREAKC, OP_MOVA,
    OP_DEFB, OP_DEFI, OP_EXPP = 78, OP_LOGP = 79, OP_DEF = 81, OP_COMMENT = 0xFFFE, OP_END = 0xFFFF,
};
/* register types */
enum { RT_TEMP, RT_INPUT, RT_CONST, RT_ADDR, RT_RASTOUT, RT_ATTROUT, RT_TEXCRDOUT, RT_CONSTINT, RT_COLOROUT,
       RT_DEPTHOUT, RT_SAMPLER, RT_CONST2, RT_CONST3, RT_CONST4, RT_CONSTBOOL, RT_LOOP, RT_TEMPF16,
       RT_MISC, RT_LABEL, RT_PREDICATE };

struct vs_src {
    WORD reg;                   /* index into the register file, or of an int/bool constant */
    BYTE swz[4];
    BYTE mod;                   /* 0, 1 negate, 2 abs, 3 negated abs */
    BYTE rel;                   /* 0, 1 + a0 component relc, 2 + aL */
    BYTE relc;
    BYTE type;
};
struct vs_ins {
    WORD op;
    BYTE mask, sat;
    WORD dst;                   /* register file index; for a0 R_FILE */
    BYTE dtype, nsrc, cmp, pad;
    int jump;                   /* flow control: where to go */
    struct vs_src s[3];
};

#define DST_A0 0xFFFF

static const signed char nsrc_tab[] = {
    /* NOP */ 0, 1, 2, 2, 3, 2, 1, 1, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 3, 1, 2, 2, 2, 2, 2,
    /* CALL */ 1, 2, 2, 0, 0, 1, -1, 2, 2, 3, 1, 1, 3, 1, 0, 1, 2, 0, 0, 0, 2, 1,
};
static const BYTE has_dst_tab[] = {
    0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1,
};

static int reg_type(DWORD t) { return (int)(((t >> 28) & 7) | ((t >> 8) & 0x18)); }

/* ------------------------------------------------------------- the parser */

struct parse {
    const DWORD *p, *end;
    int major, minor;
    const char *err;
    struct dc_vs *vs;
};

static int reg_index(struct parse *ps, int type, int num, int is_dst, WORD *out)
{
    switch (type) {
    case RT_TEMP:
        if (num >= (ps->major >= 2 ? VS_TEMPS : 12)) break;
        *out = (WORD)(R_TEMP + num);
        return 1;
    case RT_INPUT:
        if (is_dst || num >= VS_INPUTS) break;
        *out = (WORD)(R_IN + num);
        return 1;
    case RT_CONST:
        if (is_dst || num >= VS_CONSTS) break;
        *out = (WORD)(R_CONST + num);
        return 1;
    case RT_ADDR:
        if (!is_dst || num) break;
        *out = DST_A0;
        return 1;
    case RT_RASTOUT:
        if (!is_dst || num > 2) break;
        *out = (WORD)(R_OUT + O_POS + num);
        return 1;
    case RT_ATTROUT:
        if (!is_dst || num > 1) break;
        *out = (WORD)(R_OUT + O_D0 + num);
        return 1;
    case RT_TEXCRDOUT:
        if (!is_dst || num > 7) break;
        *out = (WORD)(R_OUT + O_T0 + num);
        return 1;
    case RT_CONSTINT: case RT_CONSTBOOL:
        if (is_dst || num > 15) break;
        *out = (WORD)num;
        return 1;
    case RT_LOOP: case RT_LABEL:
        *out = (WORD)num;
        return 1;
    }
    ps->err = "bad register";
    return 0;
}

static int parse_dst(struct parse *ps, struct vs_ins *in)
{
    if (ps->p >= ps->end) { ps->err = "truncated"; return 0; }
    DWORD t = *ps->p++;
    in->dtype = (BYTE)reg_type(t);
    in->mask = (BYTE)((t >> 16) & 15);
    in->sat = (BYTE)(((t >> 20) & 1) != 0);
    if (t & 0x2000) { ps->err = "relative destination"; return 0; }
    if (!reg_index(ps, in->dtype, (int)(t & 0x7FF), 1, &in->dst))
        return 0;
    if (in->dst < R_FILE && in->dst >= R_OUT)
        ps->vs->out_written |= 1u << (in->dst - R_OUT);
    return 1;
}

static int parse_src(struct parse *ps, struct vs_src *s)
{
    if (ps->p >= ps->end) { ps->err = "truncated"; return 0; }
    DWORD t = *ps->p++;
    s->type = (BYTE)reg_type(t);
    for (int i = 0; i < 4; i++)
        s->swz[i] = (BYTE)((t >> (16 + 2 * i)) & 3);
    DWORD m = (t >> 24) & 15;
    s->mod = m == 0 ? 0 : m == 1 ? 1 : m == 11 ? 2 : m == 12 ? 3 : 0xFF;
    if (s->mod == 0xFF) { ps->err = "source modifier"; return 0; }
    s->rel = 0;
    if (t & 0x2000) {
        if (s->type != RT_CONST) { ps->err = "relative register"; return 0; }
        if (ps->major >= 2) {
            if (ps->p >= ps->end) { ps->err = "truncated"; return 0; }
            DWORD a = *ps->p++;
            int at = reg_type(a);
            s->rel = at == RT_LOOP ? 2 : 1;
            s->relc = (BYTE)((a >> 16) & 3);
        } else {
            s->rel = 1;
            s->relc = 0;
        }
    }
    return reg_index(ps, s->type, (int)(t & 0x7FF), 0, &s->reg);
}

static float tok_float(DWORD t) { union { DWORD u; float f; } v; v.u = t; return v.f; }

static int add_def(struct dc_vs *vs, int kind, WORD reg, const DWORD *v)
{
    struct vs_def *n = mem_alloc(sizeof *n * (unsigned)(vs->ndef + 1));
    if (!n)
        return 0;
    if (vs->defs) {
        memcpy(n, vs->defs, sizeof *n * (unsigned)vs->ndef);
        mem_free(vs->defs);
    }
    vs->defs = n;
    struct vs_def *d = &n[vs->ndef++];
    d->reg = reg;
    d->kind = (BYTE)kind;
    for (int i = 0; i < 4; i++)
        d->v[i] = kind == 0 ? tok_float(v[i]) : kind == 1 ? (float)(int)v[i] : (float)(i ? 0 : v[0] != 0);
    return 1;
}

int vs_create(struct dc_vs *vs, const DWORD *code, DWORD maxver, const char **err)
{
    struct parse ps;
    memset(&ps, 0, sizeof ps);
    ps.vs = vs;
    if (err)
        *err = NULL;
    if (!code)
        return -1;
    DWORD ver = code[0];
    if ((ver >> 16) != 0xFFFE || (ver & 0xFFFF) > (maxver & 0xFFFF) ||
        !((ver & 0xFFFF) == 0x100 || (ver & 0xFFFF) == 0x101 || (ver & 0xFFFF) == 0x200 || (ver & 0xFFFF) == 0x201)) {
        if (err)
            *err = "version";
        return -1;
    }
    ps.major = (int)((ver >> 8) & 255);
    ps.minor = (int)(ver & 255);
    /* length: up to the end token */
    DWORD n = 1;
    while (n < 65536 && code[n] != 0x0000FFFF) {
        if ((code[n] & 0xFFFF) == OP_COMMENT)
            n += (code[n] >> 16) & 0x7FFF;
        n++;
    }
    if (n >= 65536) {
        if (err)
            *err = "no end token";
        return -1;
    }
    memset(vs->in_usage, 0xFF, sizeof vs->in_usage);
    memset(vs->in_index, 0xFF, sizeof vs->in_index);
    vs->version = ver;
    vs->code_len = n + 1;
    vs->code = mem_alloc(vs->code_len * 4);
    vs->ins = mem_alloc(sizeof(struct vs_ins) * (n + 1));
    if (!vs->code || !vs->ins) {
        vs_free(vs);
        return -1;
    }
    memcpy(vs->code, code, vs->code_len * 4);
    ps.p = code + 1;
    ps.end = code + n;
    int stack[16], sp = 0;      /* open IF/ELSE/LOOP/REP: instruction numbers */
    int labels[16];
    for (int i = 0; i < 16; i++)
        labels[i] = -1;
    int ni = 0;
    while (ps.p < ps.end && !ps.err) {
        DWORD t = *ps.p++;
        DWORD op = t & 0xFFFF;
        const DWORD *next = ps.major >= 2 ? ps.p + ((t >> 24) & 15) : NULL;
        if (op == OP_COMMENT) {
            ps.p += (t >> 16) & 0x7FFF;
            continue;
        }
        if (t & 0x10000000) { ps.err = "predication"; break; }
        struct vs_ins *in = &vs->ins[ni];
        memset(in, 0, sizeof *in);
        in->op = (WORD)op;
        in->cmp = (BYTE)((t >> 16) & 7);
        if (op == OP_DCL) {
            if (ps.p + 2 > ps.end) { ps.err = "truncated"; break; }
            DWORD u = *ps.p++, r = *ps.p++;
            if (reg_type(r) == RT_INPUT && (r & 0x7FF) < VS_INPUTS) {
                vs->in_usage[r & 0x7FF] = (BYTE)(u & 31);
                vs->in_index[r & 0x7FF] = (BYTE)((u >> 16) & 15);
            } else if (reg_type(r) != RT_SAMPLER) {
                ps.err = "dcl";
            }
            continue;
        }
        if (op == OP_DEF || op == OP_DEFI || op == OP_DEFB) {
            int cnt = op == OP_DEFB ? 1 : 4;
            if (ps.p + 1 + cnt > ps.end) { ps.err = "truncated"; break; }
            DWORD r = *ps.p++;
            int ty = reg_type(r), num = (int)(r & 0x7FF);
            if ((op == OP_DEF && (ty != RT_CONST || num >= VS_CONSTS)) || (op != OP_DEF && num > 15)) {
                ps.err = "def";
                break;
            }
            if (!add_def(vs, op == OP_DEF ? 0 : op == OP_DEFI ? 1 : 2, (WORD)num, ps.p)) {
                ps.err = "memory";
                break;
            }
            ps.p += cnt;
            continue;
        }
        if (op > OP_MOVA && op != OP_EXPP && op != OP_LOGP) { ps.err = "unknown instruction"; break; }
        if (op == OP_EXPP || op == OP_LOGP) {
            if (!parse_dst(&ps, in) || !parse_src(&ps, &in->s[0]))
                break;
            in->nsrc = 1;
        } else {
            if (ps.major < 2 && op > OP_M3x2 && op != OP_NOP) { ps.err = "instruction needs vs_2_0"; break; }
            if (op == OP_DCL) continue;
            int nsrc = nsrc_tab[op];
            if (op == OP_SINCOS && ps.major >= 3)
                nsrc = 1;
            if (has_dst_tab[op] && !parse_dst(&ps, in))
                break;
            for (int k = 0; k < nsrc && !ps.err; k++)
                parse_src(&ps, &in->s[k]);
            in->nsrc = (BYTE)nsrc;
        }
        if (ps.err)
            break;
        if (next && ps.p != next) { ps.err = "instruction length"; break; }
        if (in->dst == DST_A0 && op != OP_MOV && op != OP_MOVA) { ps.err = "a0 written by arithmetic"; break; }
        /* flow control: link the blocks */
        switch (op) {
        case OP_IF: case OP_IFC: case OP_LOOP: case OP_REP:
            if (sp >= 16) { ps.err = "nesting"; break; }
            stack[sp++] = ni;
            break;
        case OP_ELSE:
            if (!sp || (vs->ins[stack[sp - 1]].op != OP_IF && vs->ins[stack[sp - 1]].op != OP_IFC)) { ps.err = "else"; break; }
            vs->ins[stack[sp - 1]].jump = ni + 1;
            stack[sp - 1] = ni;
            break;
        case OP_ENDIF:
            if (!sp) { ps.err = "endif"; break; }
            {
                struct vs_ins *o = &vs->ins[stack[--sp]];
                if (o->op != OP_IF && o->op != OP_IFC && o->op != OP_ELSE) { ps.err = "endif"; break; }
                o->jump = ni + 1;
            }
            break;
        case OP_ENDLOOP: case OP_ENDREP:
            if (!sp) { ps.err = "endloop"; break; }
            {
                int o = stack[--sp];
                if (vs->ins[o].op != (op == OP_ENDLOOP ? OP_LOOP : OP_REP)) { ps.err = "endloop"; break; }
                vs->ins[o].jump = ni + 1;   /* past the end: taken when the count is 0 */
                in->jump = o + 1;           /* the first instruction of the body */
            }
            break;
        case OP_LABEL:
            if (in->s[0].reg < 16)
                labels[in->s[0].reg] = ni + 1;
            break;
        }
        ni++;
    }
    if (!ps.err && sp)
        ps.err = "open block";
    /* breaks: to the end of the innermost loop; calls: to their label */
    for (int i = 0; i < ni && !ps.err; i++) {
        struct vs_ins *in = &vs->ins[i];
        if (in->op == OP_BREAK || in->op == OP_BREAKC) {
            int depth = 0, j;
            for (j = i + 1; j < ni; j++) {
                WORD o = vs->ins[j].op;
                if (o == OP_LOOP || o == OP_REP)
                    depth++;
                else if (o == OP_ENDLOOP || o == OP_ENDREP) {
                    if (!depth)
                        break;
                    depth--;
                }
            }
            if (j >= ni)
                ps.err = "break outside a loop";
            in->jump = j;               /* the ENDLOOP/ENDREP: the loop's own exit is after it */
        } else if (in->op == OP_CALL || in->op == OP_CALLNZ) {
            int l = in->s[0].reg < 16 ? labels[in->s[0].reg] : -1;
            if (l < 0)
                ps.err = "call without label";
            in->jump = l;
        }
    }
    vs->ins[ni].op = OP_END;
    vs->nins = ni;
    if (ps.err) {
        if (err)
            *err = ps.err;
        vs_free(vs);
        return -1;
    }
    return 0;
}

void vs_free(struct dc_vs *vs)
{
    mem_free(vs->code);
    mem_free(vs->ins);
    mem_free(vs->defs);
    vs->code = NULL;
    vs->ins = NULL;
    vs->defs = NULL;
    vs->ndef = 0;
}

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

/* -------------------------------------------------------------- execution */

void vs_prepare(const struct dc_vs *vs, const struct vs_consts *c, struct vs_regs *R)
{
    memcpy(R->r[R_CONST], c->f, sizeof c->f);
    memcpy(R->ci, c->i, sizeof c->i);
    memcpy(R->cb, c->b, sizeof c->b);
    for (int i = 0; i < vs->ndef; i++) {
        const struct vs_def *d = &vs->defs[i];
        if (d->kind == 0)
            memcpy(R->r[R_CONST + d->reg], d->v, 16);
        else if (d->kind == 1)
            for (int k = 0; k < 4; k++)
                R->ci[d->reg][k] = (int)d->v[k];
        else
            R->cb[d->reg] = d->v[0] != 0;
    }
    memset(R->r[R_ZERO], 0, 16);
    memset(R->r[R_TEMP], 0, sizeof(float) * 4 * VS_TEMPS);
}

static inline const float *src_reg(const struct vs_src *s, const struct vs_regs *R)
{
    int r = s->reg;
    if (s->rel) {
        r += s->rel == 1 ? R->a0[s->relc] : R->aL;
        if (r < R_CONST || r >= R_CONST + VS_CONSTS)
            r = R_ZERO;
    }
    return R->r[r];
}

static inline void fetch(const struct vs_src *s, const struct vs_regs *R, float *o)
{
    const float *v = src_reg(s, R);
    o[0] = v[s->swz[0]];
    o[1] = v[s->swz[1]];
    o[2] = v[s->swz[2]];
    o[3] = v[s->swz[3]];
    if (s->mod) {
        for (int i = 0; i < 4; i++) {
            float f = o[i];
            if (s->mod & 2)
                f = vabs(f);
            if (s->mod & 1)
                f = -f;
            o[i] = f;
        }
    }
}

/* the k-th register after a source (matrix instructions) */
static inline void fetch_row(const struct vs_src *s, int k, const struct vs_regs *R, float *o)
{
    struct vs_src t = *s;
    t.reg = (WORD)(t.reg + k);
    fetch(&t, R, o);
}

static inline float dp3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline float dp4(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }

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

void vs_exec(const struct dc_vs *vs, struct vs_regs *R)
{
    static const float out_default[VS_OUTS][4] = {
        { 0, 0, 0, 1 }, { 1, 0, 0, 0 }, { 1, 0, 0, 0 }, { 1, 1, 1, 1 }, { 0, 0, 0, 0 },
        { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
        { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
    };
    memcpy(R->r[R_OUT], out_default, sizeof out_default);
    struct { int pc, count, aL, step; } loops[8];
    int nl = 0, calls[8], nc = 0, steps = 0;
    R->a0[0] = R->a0[1] = R->a0[2] = R->a0[3] = 0;
    const struct vs_ins *code = vs->ins;
    int pc = 0;
    float a[4], b[4], c[4], d[4];
    for (;;) {
        const struct vs_ins *in = &code[pc++];
        if (++steps > 65536)
            return;                     /* a runaway loop: give up on the vertex */
        int op = in->op;
        if (in->nsrc > 0 && op < OP_CALL)
            fetch(&in->s[0], R, a);
        if (in->nsrc > 1 && op != OP_M4x4 && op != OP_M4x3 && op != OP_M3x4 && op != OP_M3x3 && op != OP_M3x2 &&
            op < OP_CALL)
            fetch(&in->s[1], R, b);
        switch (op) {
        case OP_END:
            return;
        case OP_NOP: case OP_LABEL: case OP_ENDIF:
            continue;
        case OP_MOV: case OP_MOVA:
            if (in->dst == DST_A0) {
                for (int i = 0; i < 4; i++)
                    if (in->mask & (1 << i))
                        R->a0[i] = vround(a[i]);
                continue;
            }
            d[0] = a[0]; d[1] = a[1]; d[2] = a[2]; d[3] = a[3];
            break;
        case OP_ADD: for (int i = 0; i < 4; i++) d[i] = a[i] + b[i]; break;
        case OP_SUB: for (int i = 0; i < 4; i++) d[i] = a[i] - b[i]; break;
        case OP_MUL: for (int i = 0; i < 4; i++) d[i] = a[i] * b[i]; break;
        case OP_MAD:
            fetch(&in->s[2], R, c);
            for (int i = 0; i < 4; i++) d[i] = a[i] * b[i] + c[i];
            break;
        case OP_LRP:
            fetch(&in->s[2], R, c);
            for (int i = 0; i < 4; i++) d[i] = a[i] * (b[i] - c[i]) + c[i];
            break;
        case OP_RCP: d[0] = d[1] = d[2] = d[3] = vrcp(a[3]); break;
        case OP_RSQ: d[0] = d[1] = d[2] = d[3] = vrsq(a[3]); break;
        case OP_DP3: d[0] = d[1] = d[2] = d[3] = dp3(a, b); break;
        case OP_DP4: d[0] = d[1] = d[2] = d[3] = dp4(a, b); break;
        case OP_MIN: for (int i = 0; i < 4; i++) d[i] = a[i] < b[i] ? a[i] : b[i]; break;
        case OP_MAX: for (int i = 0; i < 4; i++) d[i] = a[i] > b[i] ? a[i] : b[i]; break;
        case OP_SLT: for (int i = 0; i < 4; i++) d[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
        case OP_SGE: for (int i = 0; i < 4; i++) d[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
        case OP_EXP: d[0] = d[1] = d[2] = d[3] = vexp2(a[3]); break;
        case OP_LOG: d[0] = d[1] = d[2] = d[3] = vlog2(a[3]); break;
        case OP_EXPP:
            if ((vs->version & 0xFFFF) >= 0x200) {
                d[0] = d[1] = d[2] = d[3] = vexp2(a[3]);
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
                d[0] = d[1] = d[2] = d[3] = vlog2(a[3]);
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
        case OP_FRC: for (int i = 0; i < 4; i++) d[i] = a[i] - vfloor(a[i]); break;
        case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2: {
            int rows = op == OP_M4x4 || op == OP_M3x4 ? 4 : op == OP_M3x2 ? 2 : 3;
            int four = op == OP_M4x4 || op == OP_M4x3;
            d[0] = d[1] = d[2] = d[3] = 0;
            for (int k = 0; k < rows; k++) {
                fetch_row(&in->s[1], k, R, b);
                d[k] = four ? dp4(a, b) : dp3(a, b);
            }
            break;
        }
        case OP_POW: d[0] = d[1] = d[2] = d[3] = vpow(a[3], b[3]); break;
        case OP_CRS:
            d[0] = a[1] * b[2] - a[2] * b[1];
            d[1] = a[2] * b[0] - a[0] * b[2];
            d[2] = a[0] * b[1] - a[1] * b[0];
            d[3] = 0;
            break;
        case OP_SGN: for (int i = 0; i < 4; i++) d[i] = a[i] > 0 ? 1.0f : a[i] < 0 ? -1.0f : 0.0f; break;
        case OP_ABS: for (int i = 0; i < 4; i++) d[i] = vabs(a[i]); break;
        case OP_NRM: {
            float f = vrsq(dp3(a, a));
            for (int i = 0; i < 4; i++) d[i] = a[i] * f;
            break;
        }
        case OP_SINCOS: d[0] = vcos(a[3]); d[1] = vsin(a[3]); d[2] = d[3] = 0; break;
        /* flow control */
        case OP_IF:
            if (!R->cb[in->s[0].reg])
                pc = in->jump;
            continue;
        case OP_IFC:
            fetch(&in->s[0], R, a);
            fetch(&in->s[1], R, b);
            if (!compare(in->cmp, a[0], b[0]))
                pc = in->jump;
            continue;
        case OP_ELSE:
            pc = in->jump;
            continue;
        case OP_REP: case OP_LOOP: {
            const int *ic = R->ci[in->s[op == OP_LOOP ? 1 : 0].reg];
            if (ic[0] <= 0 || nl >= 8) {
                pc = in->jump;
                continue;
            }
            loops[nl].count = ic[0];
            loops[nl].aL = R->aL;
            loops[nl].step = ic[2];
            if (op == OP_LOOP)
                R->aL = ic[1];
            nl++;
            continue;
        }
        case OP_ENDLOOP: case OP_ENDREP:
            if (!nl)
                return;
            if (--loops[nl - 1].count > 0) {
                if (op == OP_ENDLOOP)
                    R->aL += loops[nl - 1].step;
                pc = in->jump;
            } else {
                if (op == OP_ENDLOOP)
                    R->aL = loops[nl - 1].aL;
                nl--;
            }
            continue;
        case OP_BREAKC:
            fetch(&in->s[0], R, a);
            fetch(&in->s[1], R, b);
            if (!compare(in->cmp, a[0], b[0]))
                continue;
            /* fall through */
        case OP_BREAK:
            if (nl) {
                if (code[in->jump].op == OP_ENDLOOP)
                    R->aL = loops[nl - 1].aL;
                nl--;
            }
            pc = in->jump + 1;
            continue;
        case OP_CALLNZ:
            if (!R->cb[in->s[1].reg])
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
        default:
            return;
        }
        /* write the result */
        float *o = R->r[in->dst];
        if (in->sat)
            for (int i = 0; i < 4; i++)
                d[i] = d[i] < 0 ? 0 : d[i] > 1 ? 1 : d[i];
        if (in->mask == 15) {
            o[0] = d[0]; o[1] = d[1]; o[2] = d[2]; o[3] = d[3];
        } else {
            for (int i = 0; i < 4; i++)
                if (in->mask & (1 << i))
                    o[i] = d[i];
        }
    }
}
