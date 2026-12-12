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
};
struct swsurf *sw_surf(DWORD handle);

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

struct swctx {
    LPDDRAWI_DDRAWSURFACE_LCL rt, zb;
    DWORD rs[RS_MAX];
    DWORD tss[STAGES][TSS_MAX];
    RECT vp;                            /* viewport */
    int dirty;
    struct swctx *next;

    /* derived before drawing (sw.c: validate) */
    struct target t;
    BYTE *zbits;
    LONG zpitch;
    int zbytes;                         /* 0 (no depth test or write), 2 or 4 */
    DWORD zmask;
    int zdepth, zlo;                    /* depth bits and the lowest one's position */
    int ztest, zwrite;
    int wbuf;                           /* the depth is w (D3DZB_USEW) */
    float wnear, wfar, wscale;          /* D3DDP2OP_WINFO; wscale = 1 / (wfar - wnear) */
    int stencil;                        /* stencil test and operations */
    DWORD smask;                        /* the stencil bits in the depth word */
    int slo;                            /* the lowest one's position */
    RECT clip;                          /* viewport and target */
    struct swtex *tex[2];               /* the textures of stages 0 and 1 (NULL: none) */
    int texset[2];                      /* their coordinate sets */
    DWORD wrap[2];                      /* D3DWRAP_U/V of those sets (D3DRENDERSTATE_WRAPn) */
    int mip[2];                         /* MIPFILTER: 0 none, 1 point, 2 linear */
    int base[2];                        /* MAXMIPLEVEL: the largest level used */
    float lodbias[2];
    int maglin[2], minlin[2];           /* the magnification and minification filters are bilinear */
    int nstages;                        /* stages before the first COLOROP DISABLE */
    int ntex;                           /* textures to interpolate: 0, 1 or 2 */
    int persp;
    int gouraud;
    int spec, fog, tablefog;
    int need_color;
    int ck;                             /* colour key: discard keyed texels */
    int atest;
    DWORD aref, afunc;
    DWORD fogcolor;
    int blend;
    DWORD srcblend, dstblend;
    int cull;
    int fill;
    span_fn span;                       /* the loop for these states */
    int fast;                           /* span is a specialised loop */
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
void tex_drop(struct swtex *t);
const WORD *tex_get16(struct swtex *t, int f555);  /* the levels as 565 or 555, NULL if no memory */
extern DWORD sw_tick;                   /* counts validations: textures used now have used == sw_tick */
extern unsigned sw_texbytes;            /* converted texels held, in bytes */
void sw_room(unsigned bytes, const struct swtex *keep);
void sw_evict_managed(void);
/* one texel (point or bilinear) of a level at u, v (16.16 texels) as
 * r g b a; a is -1 for a keyed texel */
void tex_sample(const struct swlevel *l, const DWORD *tss, int keyed, int lin, int u, int v, int out[4]);
/* log2 of a positive float, roughly (mipmap level selection) */
static inline float log2_approx(float f)
{
    union { float f; DWORD i; } x = { f };
    return (float)(int)((x.i >> 23) & 255) - 127.0f + (float)(int)(x.i & 0x7FFFFF) * (1.0f / 8388608.0f);
}

/* span.c */
void span_generic(struct span *s);
span_fn span_pick(struct swctx *c, int *fast);
void span_init(void);                   /* once, before the first span */
void pixel_write(struct swctx *c, BYTE *p, const int col[4]);
DWORD pack_color(const struct target *t, DWORD argb);
DWORD z_value(const struct swctx *c, DWORD z30);

/* tri.c */
/* a vertex decoded for drawing */
struct rv {
    float x, y, z, w;                   /* w: rhw */
    float col[4];                       /* r g b a, 0..255 */
    float spc[4];                       /* r g b fog, 0..255 */
    float u[2], v[2];                   /* the coordinates of stages 0 and 1 (normalised) */
};
void tri_draw(struct swctx *c, const struct rv *a, const struct rv *b, const struct rv *cc, const struct rv *flat);
void line_draw(struct swctx *c, const struct rv *a, const struct rv *b, int last);
void point_draw(struct swctx *c, const struct rv *a);
#endif
