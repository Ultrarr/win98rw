/* D3D8/D3D9 core: a vertex shader between its parser (vsparse.c), what
 * runs it (vsexec.c) and the draw calls (shade.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_VS_H
#define D3DC_VS_H
#include "core.h"

/* opcodes */
enum {
    OP_NOP, OP_MOV, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX, OP_SLT,
    OP_SGE, OP_EXP, OP_LOG, OP_LIT, OP_DST, OP_LRP, OP_FRC, OP_M4x4, OP_M4x3, OP_M3x4, OP_M3x3, OP_M3x2,
    OP_CALL, OP_CALLNZ, OP_LOOP, OP_RET, OP_ENDLOOP, OP_LABEL, OP_DCL, OP_POW, OP_CRS, OP_SGN, OP_ABS,
    OP_NRM, OP_SINCOS, OP_REP, OP_ENDREP, OP_IF, OP_IFC, OP_ELSE, OP_ENDIF, OP_BREAK, OP_BREAKC, OP_MOVA,
    OP_DEFB, OP_DEFI, OP_EXPP = 78, OP_LOGP = 79, OP_DEF = 81, OP_COMMENT = 0xFFFE, OP_END = 0xFFFF,
};

#define VS_TEMPS 32
#define VS_OUTS 13              /* oPos, oFog, oPts, oD0, oD1, oT0..7 */
enum { O_POS, O_FOG, O_PTS, O_D0, O_D1, O_T0 };

/* registers as an instruction names them: those each vertex has its own
 * of, then the float constants */
enum { R_TEMP = 0, R_IN = R_TEMP + VS_TEMPS, R_OUT = R_IN + VS_INPUTS, R_OWN = R_OUT + VS_OUTS, R_CONST = 64,
       R_END = R_CONST + VS_CONSTS };

struct vs_src {
    WORD reg;                   /* R_*, or the number of an int/bool constant */
    BYTE swz[4];
    BYTE mod;                   /* 0, 1 negate, 2 abs, 3 negated abs */
    BYTE rel;                   /* 0, 1 + a0 component relc, 2 + aL */
    BYTE relc;
    BYTE type;
};
#define DST_A0 0xFFFF
struct vs_ins {
    WORD op;
    BYTE mask, sat;
    WORD dst;                   /* R_* or DST_A0 */
    BYTE dtype;
    BYTE nfetch;                /* sources read before the instruction runs */
    BYTE cmp;
    BYTE need;                  /* the components the result takes from the sources, before their swizzle */
    int jump;                   /* flow control: where to go */
    int step, steps;            /* the first one it became and how many */
    struct vs_src s[3];
};

/* A shader runs for up to VS_LANES vertices at once, one instruction after
 * the other: what an instruction is gets looked at once for all of them.
 * More would push each other's registers out of a Pentium's data cache.
 * A component of a register is next to that of the next vertex, as the
 * loops want it (vsloop.c). */
#define VS_LANES 16
#define VS_CHANGED 32           /* constants a shader wants in another order or with another sign */
typedef float vs_reg[4][VS_LANES];
struct vs_run {
    vs_reg r[R_OWN];
    vs_reg tmp[4];              /* sources that had to be made, and a result */
    float k[VS_CHANGED][4];
    int a0[4][VS_LANES], aL;
    BYTE a0_same[4];            /* the vertices have the same address in this component */
    int a0_low[4], a0_high[4];
    const float *at[4][VS_LANES];       /* the constants a0 leads to */
    int n;                      /* vertices now, 1 for a shader that is alone */
    const struct vs_consts *c;
    /* from draw to draw, as small ones are many */
    DWORD out_used;             /* outputs written since they had their first values */
    BYTE in_type[VS_INPUTS];    /* 1 + the DT_* whose missing components an input has, 0 if none */
} __attribute__((aligned(16)));

/* The loops over the vertices: o from x, y and z, which are components of
 * registers or, where there is a choice, a constant: [0] is for a constant y,
 * [1] for one of each vertex. They go in steps of up to 4 vertices. The dot
 * products read the components after x and y too. */
struct tl_out;
enum { L_MOV, L_NEG, L_ABS, L_NEGABS, L_SAT, L_ADD, L_SUB, L_RSUB /* y - x */, L_MUL, L_MIN, L_MAX, L_SLT, L_SGE, L_FRC, L_RCP, L_RSQ, L_DP3, L_DP4,
       L_MADC /* z is a constant */, L_MAD, L_COUNT };
typedef void vs_loop(float *o, const float *x, const float *y, const float *z, int n);
struct vs_loops {
    vs_loop *f[L_COUNT][2];
    void (*power)(float *o, const float *x, int k, int n);      /* x^k for x > 0, 0 for others */
    /* three and four components: the constant of a vertex is so many bytes after at[] */
    void (*dot_at[2])(float *o, const float *x, const float *const *at, int bytes, int n);
    /* n vertices to transformed and lit ones, there is room for up to 3 more. Returns the
     * planes that any of them is outside of, *common keeps those that all are; with
     * codes it gets those of each vertex. */
    DWORD (*project)(const struct tl_out *t, const vs_reg *r, int n, BYTE *out, WORD *codes, DWORD *common);
    DWORD (*enter)(void);       /* around all of this, or NULL */
    void (*leave)(DWORD);
};
extern const struct vs_loops vs_x87, vs_sse, *vs_loops;       /* vs_loops: the processor's (main.c); vs_sse: the Pentium II build */

/* what a shader is made of when it runs (vscomp.c) */
struct vs_step {
    vs_loop *f;                 /* S_LOOP: to be called with these */
    float *o;
    const float *x, *y, *z;
    const struct vs_ins *in;
    const struct vs_src *s;
    short reg;                  /* a constant, before what is added */
    BYTE kind, what, need;
};
enum { S_LOOP, S_END, S_CONST /* constant x as source s has it */, S_FETCH /* the constants s says for each vertex */,
       S_DOT /* a dot product with them */, S_ADDRESS /* a0 */, S_LIT, S_ONE /* vertex by vertex */ };
/* 0: no memory. The shader runs with these registers and constants then. */
int vs_compile(struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c);
void vs_uncompile(struct dc_vs *vs);

/* a register of a vertex from one place to another */
static inline void vs_put(vs_reg to, int i, const float *from)
{
    const DWORD __attribute__((may_alias)) *f = (const DWORD *)from;
    DWORD __attribute__((may_alias)) *t = (DWORD *)&to[0][i];
    t[0] = f[0];
    t[VS_LANES] = f[1];
    t[2 * VS_LANES] = f[2];
    t[3 * VS_LANES] = f[3];
}

/* what the shader's results become: transformed and lit vertices. The
 * loops read the first six by their place. */
struct tl_out {
    float vx, vy, vw, vh, vz0, vz1;
    DWORD fvf, stride, written, planes;     /* planes: the program's own, in clip */
    const float (*clip)[4];
    int ntex;
    int dims;                   /* numbers in a set: 2, or 3 where a stage has a cube map */
    int each;                   /* 1, 2: every vertex has its own first, second colour; else they are here */
    DWORD colour[2];
};
DWORD vs_project(const struct tl_out *t, const vs_reg *r, int n, BYTE *out, WORD *codes, DWORD *common);     /* vs_x87's */
DWORD vs_own_planes(const struct tl_out *t, const vs_reg p, int n, WORD *codes, DWORD *common);

/* the outputs that are read after the shader but not written by it, for
 * all vertices of a draw, and what is the same for all; the constants are in
 * place. 0: no memory. */
int vs_start(struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c);
/* n vertices: inputs in R->r[R_IN..], results in R->r[R_OUT..] */
void vs_exec(const struct dc_vs *vs, struct vs_run *R, int n);
#endif
