/* The software rasterizer of win98rw's Direct3D: a DrawPrimitives2 driver
 * like a hardware one would be (docs/directx/d3d.md).
 *
 *   sw.c    the driver: caps, contexts, surfaces by handle, the DP2
 *           command parser, clears
 *   tex.c   texture surfaces converted to 32-bit ARGB when their pixels
 *           change (DDRAW's stamp), sampling for the general path
 *   tri.c   triangle setup, scanlines (stepped in fixed point when the
 *           values stay in range), perspective in 16-pixel steps, lines
 *           and points
 *   span.c  the pixel loops: one general loop for every state, loops
 *           specialised for the common states (generated with macros),
 *           and Gouraud loops in assembly (per span, and per triangle
 *           with its scanlines)
 *   cube.c  cube maps: their six faces converted, addresses
 *   mix.c   the loop for nearly everything else: specular colour, fog,
 *           other blend factors, comparisons and texture addresses, all
 *           channels at once (filter.h)
 *   pass.c  the pixels in passes: several texture stages, stencil and
 *           whatever else the loops leave out
 *
 * Fixed point in the pixel loops: colours 8.16, texture coordinates in
 * texels 16.16, depth z * 2^30. No run-time code generation (Crusoe).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef RAST_H
#define RAST_H
#include "../d3di.h"

/* Pixel, depth and stencil channel masks. */
static inline int mask_shift(DWORD m) { return m ? __builtin_ctz(m) : 0; }

static inline int mask_bits(DWORD m)
{
    int n = 0;
    for (; m; m &= m - 1)
        n++;
    return n;
}

/* one mipmap level of a texture, converted */
struct swlevel {
    const DWORD *argb;                  /* w * h texels */
    int w, h;
    int wmask, hmask;                   /* w - 1, h - 1 when powers of two, else 0 */
    int lw;                             /* log2(w) when w and h are powers of two, else -1 */
};

#define MAXLEV 12                       /* 2048 x 2048 down to 1 x 1 */

struct swtex {
    DWORD shared_stamp;                 /* top-level key or palette used by sublevels */
    int valid;
    int nlev;                           /* levels: the top one and its mipmap sublevels */
    struct swlevel lev[MAXLEV];
    LPDDRAWI_DDRAWSURFACE_LCL llcl[MAXLEV];
    DWORD stamp[MAXLEV];                /* dd_stamp of each level when converted */
    DWORD *mem;                         /* all levels */
    unsigned memsize;                   /* texels allocated */
    int pow2;                           /* every level has lw >= 0 */
    unsigned dirty16;                   /* levels updated since the last 16-bit copy */
    int keyed;                          /* converted with the colour key */
    int skip;                           /* top levels left out (SetLOD of a managed texture) */
    WORD *mem16;                        /* the levels in a 16-bit target's format, or NULL */
    int fmt16;                          /* what mem16 holds: 0 nothing yet, 1 565, 2 555 */
    DWORD used;                         /* sw_tick when last drawn with */
};

/* one surface the runtime told us about (CreateSurfaceEx) */
struct swsurf {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    struct swtex tex;
    struct swtex *cube;                 /* a cube map: its six faces, once it was drawn with */
};
struct swsurf *sw_surf(DWORD handle);
#define FACES 6                         /* in Direct3D's order: +x -x +y -y +z -z */

/* an 8-bit target's palette: its entries as ARGB and, filled as colours
 * are asked for, the nearest entry of each 15-bit colour */
struct pal8 {
    PALETTEENTRY pe[256];               /* the entries the tables were made from */
    DWORD argb[256];
    WORD inv[32768];                    /* 0xFFFF: not looked up yet */
};
WORD pal8_find(struct pal8 *p, DWORD rgb15);
static inline BYTE pal8_index(struct pal8 *p, int r, int g, int b)
{
    DWORD k = (DWORD)(r >> 3) << 10 | (DWORD)(g >> 3) << 5 | (DWORD)(b >> 3);
    WORD i = p->inv[k];
    return (BYTE)(i < 256 ? i : pal8_find(p, k));
}

/* the render target as the pixel loops see it */
struct target {
    BYTE *bits;
    LONG pitch;
    int bpp;                            /* bytes: 1 (palettized), 2, 3 or 4 */
    struct pal8 *pal;                   /* 8 bits: the palette */
    int w, h;
    int r_sh, g_sh, b_sh;               /* left shifts of the 8-bit values after cutting */
    int r_bits, g_bits, b_bits;
    int is565, is555, is32, is8;        /* 32: 8888 with red at bit 16 */
    DWORD amask;
};

/* a colour as the target stores it */
static inline DWORD pack_color(const struct target *t, int r, int g, int b)
{
    if (t->is8)
        return pal8_index(t->pal, r, g, b);
    return (DWORD)(r >> (8 - t->r_bits)) << t->r_sh | (DWORD)(g >> (8 - t->g_bits)) << t->g_sh |
           (DWORD)(b >> (8 - t->b_bits)) << t->b_sh | t->amask;
}

/* the depth buffer and its stencil bits */
struct depth {
    BYTE *bits;
    LONG pitch;
    int w, h;
    int bytes;                          /* of a depth word: 2 or 4; 0: no depth buffer in use */
    DWORD mask, smask;                  /* the depth and the stencil bits in the word */
    int nbits, lo, slo;                 /* depth bits; the lowest depth and stencil bit's position */
};

/* a depth (z * 2^30) at its place in the depth word */
static inline DWORD depth_word(const struct depth *d, DWORD z30)
{
    if (d->nbits <= 30)
        return (z30 >> (30 - d->nbits)) << d->lo;
    return (z30 << (d->nbits - 30)) & d->mask;
}

struct swctx;

struct span {
    struct swctx *c;
    BYTE *dst;
    BYTE *zp;
    int n;
    DWORD z;
    int dz;
    int r, g, b, a, dr, dg, db, da;
    int sr, sg, sb, f, dsr, dsg, dsb, df;
    int u[2], v[2], du[2], dv[2];       /* texels of lv[], 16.16 */
    const struct swlevel *lv[2];        /* the level each texture is sampled from */
    const struct swlevel *lv2[2];       /* linear mipmap filter: the next smaller level, or NULL */
    int mipf[2];                        /* its weight, 0..256 */
    int lin[2];                         /* bilinear (the magnification or minification filter) */
};
typedef void (*span_fn)(struct span *s);

/* A Gouraud triangle with 16-bit depth on a 16-bit target, all its
 * scanlines in one loop (span.c, gtri_*): built by tri.c. Edges in 16.16
 * pixels, z in 16.16 depth units, colours in 8.24; the values are those
 * at x = 0 of the current scanline (modulo 2^32). The layout is used by
 * assembly. */
struct gtri {
    int lx, ldx, rx, rdx, n;            /* the first half: edges and scanlines */
    int lx2, ldx2, rx2, rdx2, n2;       /* the second half */
    BYTE *row;
    LONG pitch;
    LONG zoff, dzoff;                   /* depth buffer minus target address on the scanline; its step */
    int cl, cr;                         /* clip: first and last + 1 pixel */
    DWORD bz, br, bg, bb;
    int xz, xr, xg, xb;
    int yz, yr, yg, yb;
    DWORD z;                            /* used by the loop */
    BYTE *end;
};
typedef void (*gtri_fn)(const struct gtri *g);

/* What pass.c works out of the states (pass_pick). */
enum { TEX_NONE, TEX_WRAP, TEX_MODES, TEX_ODD };    /* how a texture is read: not; wrapped; mirrored or clamped; the rest */
enum { USE_DIF = 1, USE_SPC = 2, USE_FACTOR = 4, USE_TEX = 8 };     /* colours that the stages take */
struct pass_stage {
    DWORD cop, ca1, ca2, aop, aa1, aa2; /* D3DTOP_*, D3DTA_* */
    BYTE kind;                          /* TEX_* */
    BYTE need;                          /* what is wanted of the result */
    BYTE same;                          /* one operation gives colour and alpha */
};
struct passes {
    /* tests before and after the colours; they return how many pixels are left */
    int (*first)(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m);
    int (*last)(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m);
    void (*blend)(DWORD *o, const DWORD *q, const DWORD *t, int n, DWORD sb, DWORD db);
    int zlate;                          /* the depth is written after the colours */
    int zcmp, scmp, acmp;               /* comparisons: less 1, equal 2, greater 4 */
    DWORD sref, smask, swrite;          /* stencil, in its place in the depth word */
    DWORD sop[3];                       /* it fails, the depth fails, both pass */
    DWORD sb, db;                       /* blend factors */
    DWORD factor;
    int colour;                         /* the target changes */
    int use;                            /* USE_* */
    int spec, fog;                      /* the triangle has them */
    int simple;                         /* the vertex colour and a 24-bit depth, nothing else */
    int nst;
    struct pass_stage st[STAGES];
};

struct swctx {
    LPDDRAWI_DDRAWSURFACE_LCL rt, zb;
    DWORD rs[RS_MAX];
    DWORD tss[STAGES][TSS_MAX];
    RECT vp;                            /* viewport */
    int dirty;
    struct swctx *next;

    /* derived before drawing (sw.c: validate) */
    struct target t;
    struct depth z;
    int ztest, zwrite;
    int wbuf;                           /* the depth is w (D3DZB_USEW) */
    float wnear, wfar, wscale;          /* D3DDP2OP_WINFO; wscale = 1 / (wfar - wnear) */
    int stencil;                        /* stencil test and operations */
    RECT clip;                          /* viewport and target */
    struct swtex *tex[2];               /* the textures of stages 0 and 1 (NULL: none) */
    struct swtex *cube[2];              /* of a cube map its six faces; tex is one of them */
    int cubes;                          /* a bit for each stage with a cube map */
    DWORD cube_wrap[2][2];              /* the stage's own addresses, while a face is clamped */
    int texset[2];                      /* their coordinate sets */
    DWORD wrap[2];                      /* D3DWRAP_U/V of those sets (D3DRENDERSTATE_WRAPn) */
    int mip[2];                         /* MIPFILTER: 0 none, 1 point, 2 linear */
    int base[2];                        /* MAXMIPLEVEL: the largest level used */
    float lodbias[2];
    int maglin[2], minlin[2];           /* the magnification and minification filters are bilinear */
    int nstages;                        /* stages before the first COLOROP DISABLE */
    int uses_tex[STAGES];               /* the stage reads its texture (stage_uses_tex) */
    int persp;
    int gouraud;
    int spec, fog, tablefog;
    int ck;                             /* colour key: discard keyed texels */
    int atest;
    DWORD aref, afunc;
    DWORD fogcolor;
    int blend;
    DWORD srcblend, dstblend;
    int cull;
    int fill;
    span_fn span;                       /* the loop for these states */
    int fast;                           /* span is a specialised loop, without specular colour and fog */
    span_fn (*mixes)(struct swctx *c, int spec, int fog); /* mix.c or pass.c: the loop for these states */
    int mixf;                           /* its flags */
    double mix[13];                     /* what it worked out (struct mix) */
    struct passes pass;                 /* pass.c's */
    int one_colour;                     /* no pixel looks at the vertices' diffuse colour */
    span_fn span_white;                 /* the loop for white triangles (texture alone), or NULL */
    gtri_fn gtri;                       /* span's states as a whole-triangle loop (struct gtri), or NULL */
    int fp_zless, fp_amode, fp_amin;    /* its parameters (span.c) */
    const WORD *tex16;                  /* stage 0's texture in the target's format (span.c) */
    int ok;                             /* drawable (target known and not lost) */
    struct pal8 *pal;                   /* for an 8-bit target (allocated when first needed) */
};

/* tex.c */
/* converted (with the colour key when usekey and the surface has one),
 * NULL if the format is unknown */
struct swtex *tex_get(struct swsurf *s, int usekey);
struct swtex *tex_convert(struct swtex *t, LPDDRAWI_DDRAWSURFACE_LCL l, int usekey);
void tex_drop(struct swtex *t);
const WORD *tex_get16(struct swtex *t, int f555);  /* the levels as 565 or 555, NULL if no memory */
extern DWORD sw_tick;                   /* counts validations: textures used now have used == sw_tick */
extern unsigned sw_texbytes;            /* converted texels held, in bytes */
void sw_room(unsigned bytes, const struct swtex *keep);
void sw_evict_managed(void);
/* one texel (point or bilinear) of a level at u, v (16.16 texels) as
 * r g b a; a is -1 for a keyed texel */
void tex_sample(const struct swlevel *l, const DWORD *tss, int keyed, int lin, int u, int v, int out[4]);
/* the bilinear mix of four texels, two channels at a time (0x00RR00BB and
 * 0x00AA00GG); fx, fy: the weights of c10/c11 and c01/c11, 0..255 */
static inline DWORD lerp4(DWORD c00, DWORD c10, DWORD c01, DWORD c11, DWORD fx, DWORD fy)
{
    const DWORD m = 0xFF00FF, ifx = 256 - fx, ify = 256 - fy;
    DWORD rbt = ((c00 & m) * ifx + (c10 & m) * fx) >> 8 & m;
    DWORD rbb = ((c01 & m) * ifx + (c11 & m) * fx) >> 8 & m;
    DWORD agt = (((c00 >> 8) & m) * ifx + ((c10 >> 8) & m) * fx) >> 8 & m;
    DWORD agb = (((c01 >> 8) & m) * ifx + ((c11 >> 8) & m) * fx) >> 8 & m;
    return ((rbt * ify + rbb * fy) >> 8 & m) | ((agt * ify + agb * fy) >> 8 & m) << 8;
}
/* log2 of a positive float, roughly (mipmap level selection) */
static inline float log2_approx(float f)
{
    union { float f; DWORD i; } x = { f };
    return (float)(int)((x.i >> 23) & 255) - 127.0f + (float)(int)(x.i & 0x7FFFFF) * (1.0f / 8388608.0f);
}

/* cube.c */
/* the six faces of a cube map, converted; NULL: not one, or not complete */
struct swtex *cube_get(struct swsurf *s, int usekey);
void cube_drop(struct swsurf *s);
void cube_clamp(struct swctx *c);       /* a face ends at its edges, whatever the stage's addresses are */
void cube_unclamp(struct swctx *c);     /* the stage's own again, before a command changes them */

/* span.c */
void span_generic(struct span *s);
span_fn span_pick(struct swctx *c, int *fast);
void span_init(void);                   /* once, before the first span */
int stage_uses_tex(const DWORD *tss);
/* where a colour or alpha of stage 0 comes from: the texture, the vertex, their product */
enum source { SRC_TEX, SRC_DIF, SRC_BOTH };

/* mix.c */
int mix_pick(struct swctx *c, int col, int alpha);
int mix_hot(const struct swctx *c);       /* it has a loop of its own for them */
span_fn mix_span(struct swctx *c, int spec, int fog);

/* pass.c */
void pass_pick(struct swctx *c);
span_fn pass_span(struct swctx *c, int spec, int fog);

/* tri.c */
/* a vertex decoded for drawing */
struct rv {
    float x, y, z, w;                   /* w: rhw */
    float col[4];                       /* r g b a, 0..255 */
    float spc[4];                       /* r g b fog, 0..255 */
    float u[2], v[2];                   /* the coordinates of stages 0 and 1 (normalised) */
    float s[2];                         /* the third one, where the stage has a cube map */
};
void tri_draw(struct swctx *c, const struct rv *a, const struct rv *b, const struct rv *cc, const struct rv *flat);
void line_draw(struct swctx *c, const struct rv *a, const struct rv *b, int last);
void point_draw(struct swctx *c, const struct rv *a);
#endif
