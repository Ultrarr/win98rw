/* D3DIM.DLL: what geom.c and light.c share: vectors and matrices in x87.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_D3DIM_GEOM_H
#define W98RW_D3DIM_GEOM_H
#include "d3di.h"

/* A vector times a matrix, in the order of ROW. In assembler because the
 * Pentium starts an addition or multiplication every cycle but needs three
 * for the result, and GCC computes one coordinate after the other. */
#define FPU_CLOBBER "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)"
#define MUL(v, m) "flds " v "(%0)\n\tfmuls " m "(%1)\n\t"

#define ADD3 "fxch %%st(2)\n\tfaddp %%st, %%st(5)\n\tfaddp %%st, %%st(3)\n\tfaddp %%st, %%st(1)\n\t"
static inline void mul_row3(const float *p, const float (*m)[4], float *o)
{
    __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8")
                     MUL("4", "16") MUL("4", "20") MUL("4", "24") ADD3
                     MUL("8", "32") MUL("8", "36") MUL("8", "40") ADD3
                     "fadds 56(%1)\n\tfxch %%st(1)\n\tfadds 52(%1)\n\tfxch %%st(2)\n\tfadds 48(%1)\n\t"
                     "fxch %%st(1)\n\tfstps 8(%2)\n\tfstps (%2)\n\tfstps 4(%2)"
                     :: "r"(p), "r"(m), "r"(o) : FPU_CLOBBER);
}

/* a normal: a matrix of three rows of three */
static inline void mul_normal(const float *p, const float (*m)[3], float *o)
{
    __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8")
                     MUL("4", "12") MUL("4", "16") MUL("4", "20") ADD3
                     MUL("8", "24") MUL("8", "28") MUL("8", "32") ADD3
                     "fxch %%st(2)\n\tfstps (%2)\n\tfstps 4(%2)\n\tfstps 8(%2)"
                     :: "r"(p), "r"(m), "r"(o) : FPU_CLOBBER);
}

/* the bits of a float: its sign and its size against another one of the
 * same sign compare as whole numbers, without the FPU's flags */
static inline int bits(float f) { return ((union { float f; int i; }){ f }).i; }

/* v scaled to the length len into o (may be v); a zero v leaves o alone */
static inline void to_length(float o[3], const float v[3], float len)
{
    float l2 = dot3(v, v);
    if (bits(l2) > 0) {
        float k = len / sqrtf_(l2);
        o[0] = v[0] * k; o[1] = v[1] * k; o[2] = v[2] * k;
    }
}

/* Windows 98 SE computes with the FPU in single precision, and the last
 * digits decide about colours and edges (D3DPROBE, "plain side"). A device
 * sets that mode for the program (fpu_for_device), but it can come back
 * from it, or draw in another thread. */
static inline WORD fpu_single(void)
{
    WORD cw, now;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    if (cw & 0x300) {
        now = cw & ~0x300;
        __asm__ volatile("fldcw %0" :: "m"(now));
    }
    return cw;
}

static inline void fpu_back(WORD cw)
{
    if (cw & 0x300)
        __asm__ volatile("fldcw %0" :: "m"(cw));
}

/* sse.c: the same four at a time */
DWORD transform_sse(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, WORD *codes,
                    const struct xform *x, int carry);
void light_sse(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, struct shading *q);
void fog_sse(const BYTE *p, DWORD step, DWORD n, struct tlv *t, const float *k);
/* geom.c: a vertex in clip space that is not plainly inside */
DWORD place_edge(const struct device *d, struct tlv *t, const struct xform *x);

#define AT_ONCE 32                      /* vertices that the lights go through together */
/* light.c: x to a power, by the square of x between cut2 and 1; below nothing shows */
#define GLOSS 128
struct gloss {
    float power, half;                  /* half of it, for the square */
    float cut2, per, low;               /* entry = square * per - low (highlight counts on the order) */
    int steep;                          /* not from the table */
    float t[GLOSS + 1][2];              /* the value and the slope */
};
/* what stands behind q for a draw with these vertices; returns q->carried */
int geom_shading(struct device *d, const struct vsrc *s, int light);
/* geom.c: the matrix for normals, which only light and some coordinates need */
void normals_update(struct device *d);
/* light.c: the enabled lights in camera space */
void lights_update(struct device *d);
/* geom.c: the position in camera space of a vertex with several matrices, and the weight of each */
void blend_position(const struct device *d, const struct vsrc *s, const float *p, float pc[3], float bw[4]);
#endif
