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
    int jump;                   /* flow control: where to go */
    struct vs_src s[3];
};

/* A shader runs for up to VS_LANES vertices at once, one instruction after
 * the other: what an instruction is gets looked at once for all of them.
 * More would push each other's registers out of a Pentium's data cache. */
#define VS_LANES 16
typedef float vs_reg[VS_LANES][4];
struct vs_run {
    vs_reg r[R_OWN];
    vs_reg tmp[4];              /* sources with a modifier, an address or a swizzle, and a result */
    int a0[VS_LANES][4], aL;
    int n;                      /* vertices now, 1 for a shader that is alone */
    const struct vs_consts *c;
    /* from draw to draw, as small ones are many */
    DWORD out_used;             /* outputs written since they had their first values */
    BYTE in_type[VS_INPUTS];    /* 1 + the DT_* whose missing components an input has, 0 if none */
};
/* a register from one place to another */
struct vs_vec { DWORD v[4]; } __attribute__((may_alias, aligned(4)));
static inline void vs_copy(void *to, const void *from) { *(struct vs_vec *)to = *(const struct vs_vec *)from; }

/* the outputs that are read after the shader but not written by it, for
 * all vertices of a draw */
void vs_start(const struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c);
/* n vertices: inputs in R->r[R_IN..], results in R->r[R_OUT..] */
void vs_exec(const struct dc_vs *vs, struct vs_run *R, int n);
#endif
