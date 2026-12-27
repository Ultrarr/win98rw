/* Our MSVFW32.DLL: Video for Windows' installable compression manager
 * (ICM), DrawDib, and the built-in video decompressors (Cinepak,
 * Microsoft Video 1, Microsoft RLE, Intel Indeo 3). A private DLL at 70000000h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MSVFW_H
#define MSVFW_H
#include <windows.h>
#include <mmsystem.h>
#include <vfw.h>
#include "../lib/dib.h"
#include "../lib/hold.h"

typedef signed int s32;
typedef signed char s8;

#define FCC_VIDC FCC('v', 'i', 'd', 'c')
#define FCC_VIDS FCC('v', 'i', 'd', 's')
DWORD fcc_lower(DWORD f);

/* --- built-in decompressors (codec.c) ---------------------------------- */

/* The output format a decompressor writes, worked out once at
 * ICM_DECOMPRESS_BEGIN: */
struct vout {
    int bpp;                     /* 8, 16, 24, 32 */
    int w, h;
    int pitch;                   /* bytes from one row to the next in memory order */
    int topdown;
    int r565;                    /* 16 bpp: 5-6-5 instead of 5-5-5 */
    u32 pal[256];                /* 8-bit input: each entry in the output format */
    int npal;
};

#define OUTF(bpp) (1u << ((bpp) / 8))
#define OUTF_ALL (OUTF(8) | OUTF(16) | OUTF(24) | OUTF(32))
struct cinst;
struct vcodec {
    DWORD fcc;                   /* our handler, lower case */
    const char *name, *desc;     /* ICINFO szName, szDescription */
    /* nonzero if this codec decompresses the format */
    int (*accepts)(const BITMAPINFOHEADER *in);
    /* the output it prefers for the input: bit count */
    int (*native_bpp)(const BITMAPINFOHEADER *in);
    /* which output bit counts it writes for this input (OUTF(8) | OUTF(16) ...) */
    u32 (*outputs)(const BITMAPINFOHEADER *in);
    /* decode one frame into out (rows in memory order: row y of the
     * picture at row(o, bits, y)); returns ICERR_* */
    LRESULT (*decode)(struct cinst *ci, const u8 *src, u32 n, u8 *bits, int key);
    void (*started)(struct cinst *ci);  /* the output format was (re)set, or NULL */
    void (*cleanup)(struct cinst *ci);  /* frees what decode allocated, or NULL */
    unsigned state;              /* bytes of private state in cinst */
};

struct cinst {
    const struct vcodec *c;
    DWORD mode;                  /* ICMODE_* */
    int begun;
    BITMAPINFOHEADER in;
    RGBQUAD inpal[256];          /* palette of 8/4-bit input */
    int ninpal;
    struct vout o;
    u8 state[];
};

extern const struct vcodec codec_cvid, codec_msvc, codec_mrle, codec_iv32;
extern const struct vcodec *const builtin_codecs[];
extern const int n_builtin_codecs;
DRIVERPROC builtin_proc(const struct vcodec *c);
int codec_rows(HIC h, int topdown, int pitch);

/* address of picture row y (0 = top) */
static inline u8 *vrow(const struct vout *o, u8 *bits, int y)
{
    return bits + (o->topdown ? y : o->h - 1 - y) * o->pitch;
}
/* a dword of pixels, at any address */
static inline u32 get32(const u8 *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }
static inline void put32(u8 *p, u32 v) { __builtin_memcpy(p, &v, 4); }
#ifdef __MMX__
#include <mmintrin.h>
/* a load that stays one: gcc may make it two through the CPU's registers */
static inline __m64 get_mmx(const void *p)
{
    __m64 m;
    __asm__("movq %1, %0" : "=y"(m) : "m"(*(const __m64 *)p));
    return m;
}
#endif
/* pixel x of the row p */
static inline void vput(u8 *p, int bpp, int x, u32 v)
{
    switch (bpp) {
    case 8: p[x] = (u8)v; break;
    case 16: ((u16 *)p)[x] = (u16)v; break;
    case 24: p += x * 3; p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); break;
    default: ((u32 *)p)[x] = v;
    }
}
static inline int clip8(int v) { return v & ~255 ? v < 0 ? 0 : 255 : v; }
/* an RGB colour in the output format */
u32 vout_rgb(const struct vout *o, int r, int g, int b, int x, int y);
/* the fixed 8-bit palette our decompressors dither true-colour video to */
extern const RGBQUAD dither_pal[256];
extern const u8 dither_bias[4];
static inline int dith(int c, int t) { return (c * 5 + t) / 255; }
#define DITHER_INDEX(r, g, b) (10 + (r) * 36 + (g) * 6 + (b))
/* what a red, green or blue of c gives the palette index, for all four
 * places of the dither at once (a byte each, x + 2y): to add up */
void dither_parts(int c, u32 *r, u32 *g, u32 *b);

/* --- ICM (icm.c) ------------------------------------------------------- */
struct ic {
    DWORD magic;
    DWORD type, handler;
    DRIVERPROC proc;
    DWORD_PTR id;                /* the driver's instance */
    HMODULE mod;                 /* an installable codec DLL we loaded */
    struct ic *next;
};
#define IC_MAGIC 0x31434956u    /* 'VIC1' */
struct ic *ic_get(HIC h);
/* --- DrawDib's picture in video memory (vidmem.c) ---------------------- */
struct vid;
struct vid *vid_open(int w, int h, int bpp);
void vid_close(struct vid *v);
u8 *vid_lock(struct vid *v, int *pitch);
void vid_unlock(struct vid *v);
int vid_show(struct vid *v, HDC dc, int x, int y, int xs, int ys, int w, int h);
int screen_bpp(HDC dc);          /* bits per pixel of dc, or of the screen (NULL) */

#endif
