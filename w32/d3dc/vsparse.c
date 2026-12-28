/* D3D8/D3D9 core: the parser of vertex shaders 1.0, 1.1, 2.0 and 2.x.
 * vs_create checks the bytecode and turns it into a compact list of
 * instructions with resolved registers and jump targets, which vsexec.c
 * runs.
 *
 * The bytecode format (version token, instruction and parameter tokens,
 * register types, swizzles, modifiers) is that of the DirectX 8 and 9 SDK
 * shader reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vs.h"

/* register types */
enum { RT_TEMP, RT_INPUT, RT_CONST, RT_ADDR, RT_RASTOUT, RT_ATTROUT, RT_TEXCRDOUT, RT_CONSTINT, RT_COLOROUT,
       RT_DEPTHOUT, RT_SAMPLER, RT_CONST2, RT_CONST3, RT_CONST4, RT_CONSTBOOL, RT_LOOP, RT_TEMPF16,
       RT_MISC, RT_LABEL, RT_PREDICATE };

/* what follows the instruction token, and how many of the sources
 * vs_exec reads the same way for all: the matrix instructions read the
 * second one row by row, sgn and sincos have scratch registers in the
 * bytecode, and flow control names constants and labels */
static const struct { BYTE dst, src, fetch; } ops[] = {
    [OP_MOV] = { 1, 1, 1 }, [OP_ADD] = { 1, 2, 2 }, [OP_SUB] = { 1, 2, 2 }, [OP_MAD] = { 1, 3, 3 },
    [OP_MUL] = { 1, 2, 2 }, [OP_RCP] = { 1, 1, 1 }, [OP_RSQ] = { 1, 1, 1 }, [OP_DP3] = { 1, 2, 2 },
    [OP_DP4] = { 1, 2, 2 }, [OP_MIN] = { 1, 2, 2 }, [OP_MAX] = { 1, 2, 2 }, [OP_SLT] = { 1, 2, 2 },
    [OP_SGE] = { 1, 2, 2 }, [OP_EXP] = { 1, 1, 1 }, [OP_LOG] = { 1, 1, 1 }, [OP_LIT] = { 1, 1, 1 },
    [OP_DST] = { 1, 2, 2 }, [OP_LRP] = { 1, 3, 3 }, [OP_FRC] = { 1, 1, 1 }, [OP_M4x4] = { 1, 2, 1 },
    [OP_M4x3] = { 1, 2, 1 }, [OP_M3x4] = { 1, 2, 1 }, [OP_M3x3] = { 1, 2, 1 }, [OP_M3x2] = { 1, 2, 1 },
    [OP_CALL] = { 0, 1, 0 }, [OP_CALLNZ] = { 0, 2, 0 }, [OP_LOOP] = { 0, 2, 0 }, [OP_LABEL] = { 0, 1, 0 },
    [OP_POW] = { 1, 2, 2 }, [OP_CRS] = { 1, 2, 2 }, [OP_SGN] = { 1, 3, 1 }, [OP_ABS] = { 1, 1, 1 },
    [OP_NRM] = { 1, 1, 1 }, [OP_SINCOS] = { 1, 3, 1 }, [OP_REP] = { 0, 1, 0 }, [OP_IF] = { 0, 1, 0 },
    [OP_IFC] = { 0, 2, 2 }, [OP_BREAKC] = { 0, 2, 2 }, [OP_MOVA] = { 1, 1, 1 }, [OP_EXPP] = { 1, 1, 1 },
    [OP_LOGP] = { 1, 1, 1 },
};

static int reg_type(DWORD t) { return (int)(((t >> 28) & 7) | ((t >> 8) & 0x18)); }

/* does a component of the result need only that of the sources? */
static int by_component(DWORD op)
{
    return op == OP_MOV || op == OP_MOVA || (op >= OP_ADD && op <= OP_MUL) || (op >= OP_MIN && op <= OP_SGE);
}

/* ------------------------------------------------------------- the parser */

struct parse {
    const DWORD *p, *end;
    int major, consts;          /* consts: the device's MaxVertexShaderConst */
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
        ps->vs->in_read |= 1u << num;
        return 1;
    case RT_CONST:
        if (is_dst || num >= ps->consts) break;
        if (num >= ps->vs->consts)
            ps->vs->consts = num + 1;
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
    if (in->dst >= R_OUT && in->dst < R_OWN)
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
    if (kind == 2)
        d->v.i[0] = v[0] != 0;
    else
        memcpy(&d->v, v, sizeof d->v);
    return 1;
}

/* the outputs no vertex is left without, and whether the vertices can run
 * side by side */
static void survey(struct dc_vs *vs)
{
    BYTE mask[VS_OUTS] = { 0 };
    int straight = 1;
    vs->alone = 0;
    for (int i = 0; i < vs->nins; i++) {
        const struct vs_ins *in = &vs->ins[i];
        if (in->op == OP_IFC || in->op == OP_BREAKC)
            vs->alone = 1;
        if (!ops[in->op].dst && in->op != OP_NOP)
            straight = 0;
        else if (ops[in->op].dst && in->dst >= R_OUT && in->dst < R_OWN)
            mask[in->dst - R_OUT] |= in->mask;
    }
    vs->out_whole = 0;
    for (int i = 0; i < VS_OUTS && straight; i++) {
        int all = i == O_FOG || i == O_PTS ? 1 : 15;
        if ((mask[i] & all) == all)
            vs->out_whole |= 1u << i;
    }
}

int vs_create(struct dc_vs *vs, const DWORD *code, DWORD maxver, const char **err)
{
    struct parse ps;
    memset(&ps, 0, sizeof ps);
    ps.vs = vs;
    const char *unused;
    if (!err)
        err = &unused;
    *err = NULL;
    if (!code)
        return -1;
    DWORD ver = code[0];
    if ((ver >> 16) != 0xFFFE || (ver & 0xFFFF) > (maxver & 0xFFFF) ||
        !((ver & 0xFFFF) == 0x100 || (ver & 0xFFFF) == 0x101 || (ver & 0xFFFF) == 0x200 || (ver & 0xFFFF) == 0x201)) {
        *err = "version";
        return -1;
    }
    ps.major = (int)((ver >> 8) & 255);
    ps.consts = (maxver & 0xFFFF) < 0x200 ? 96 : VS_CONSTS;     /* Direct3D 8 has fewer (get_caps) */
    /* length: up to the end token */
    DWORD n = 1;
    while (n < 65536 && code[n] != 0x0000FFFF) {
        if ((code[n] & 0xFFFF) == OP_COMMENT)
            n += (code[n] >> 16) & 0x7FFF;
        n++;
    }
    if (n >= 65536) {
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
            if ((op == OP_DEF && (ty != RT_CONST || num >= ps.consts)) || (op != OP_DEF && num > 15)) {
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
        if (op > OP_LOGP || (op > OP_MOVA && op < OP_EXPP)) { ps.err = "unknown instruction"; break; }
        if (ps.major < 2 && op > OP_M3x2 && op < OP_EXPP) { ps.err = "instruction needs vs_2_0"; break; }
        if (ops[op].dst && !parse_dst(&ps, in))
            break;
        for (int k = 0; k < ops[op].src && !ps.err; k++)
            parse_src(&ps, &in->s[k]);
        if (ps.err)
            break;
        in->nfetch = ops[op].fetch;
        in->need = op == OP_DP3 || op == OP_M3x4 || op == OP_M3x3 || op == OP_M3x2 ? 7 : by_component(op) ? in->mask : 15;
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
        *err = ps.err;
        vs_free(vs);
        return -1;
    }
    survey(vs);
    return 0;
}

void vs_free(struct dc_vs *vs)
{
    vs_uncompile(vs);
    mem_free(vs->code);
    mem_free(vs->ins);
    mem_free(vs->defs);
    vs->code = NULL;
    vs->ins = NULL;
    vs->defs = NULL;
    vs->ndef = 0;
}
