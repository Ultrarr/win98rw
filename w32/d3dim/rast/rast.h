/* The software rasterizer of win98rw's Direct3D: a DrawPrimitives2 driver
 * like a hardware one would be (docs/directx/d3d.md).
 *
 *   sw.c    the driver: caps, contexts, surfaces by handle, the DP2
 *           command parser, clears
 *   tex.c   texture surfaces converted to 32-bit ARGB when their pixels
 *           change (DDRAW's stamp), sampling for the general path
 *   tri.c   triangle setup, scanlines, perspective in 16-pixel steps,
 *           lines and points
 *   span.c  the pixel loops: one general loop for every state, and loops
 *           specialised for the common states (generated with macros)
 *
 * Fixed point in the pixel loops: colours 8.16, texture coordinates in
 * texels 16.16, depth z * 2^30. No run-time code generation (Crusoe).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef RAST_H
#define RAST_H
#include "../d3di.h"

struct swtex {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    DWORD stamp;                        /* dd_stamp when converted */
    int valid;
    int w, h;
    int wmask, hmask;                   /* w - 1, h - 1 when powers of two, else 0 */
    int lw;                             /* log2(w), -1 if not a power of two */
    DWORD *argb;                        /* w * h texels */
    int alpha;                          /* some texel is not opaque */
    int keyed;                          /* converted with the colour key */
};

/* one surface the runtime told us about (CreateSurfaceEx) */
struct swsurf {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    struct swtex tex;
};
struct swsurf *sw_surf(DWORD handle);

/* the render target as the pixel loops see it */
struct target {
    BYTE *bits;
    LONG pitch;
    int bpp;                            /* bytes: 2, 3 or 4 */
    int w, h;
    int r_sh, g_sh, b_sh;               /* left shifts of the 8-bit values after cutting */
    int r_bits, g_bits, b_bits;
    int is565, is555, is32;             /* 32: 8888 with red at bit 16 */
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
    int u[2], v[2], du[2], dv[2];
};
typedef void (*span_fn)(struct span *s);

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
    RECT clip;                          /* viewport and target */
    struct swtex *tex[2];               /* the textures of stages 0 and 1 (NULL: none) */
    int texset[2];                      /* their coordinate sets */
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
    int fp_zless, fp_amode, fp_amin;    /* its parameters (span.c) */
    int ok;                             /* drawable (target known and not lost) */
};

/* tex.c */
/* converted (with the colour key when usekey and the surface has one),
 * NULL if the format is unknown */
struct swtex *tex_get(struct swsurf *s, int usekey);
void tex_drop(struct swtex *t);
void tex_sample(const struct swtex *t, const DWORD *tss, int u, int v, int out[4]);

/* span.c */
void span_generic(struct span *s);
span_fn span_pick(struct swctx *c, int *fast);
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
