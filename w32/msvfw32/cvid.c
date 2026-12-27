/* Cinepak decompressor ('cvid'), written from the public description of
 * the format (the MultimediaWiki "Cinepak" page; FFmpeg's decoder,
 * LGPL-2.1-or-later, as a reference for the details).
 *
 * A frame is a 10-byte header (flags, size, width, height, number of
 * strips) and horizontal strips. Each strip has its own two codebooks of
 * up to 256 entries: an entry is four luma values (a 2x2 block) and one
 * pair of chroma values, or just luma. A 4x4 block of the picture is
 * either one entry of the V1 book scaled up to 4x4, or four entries of
 * the V4 book, one per 2x2 quarter; inter frames can skip blocks.
 * Entries are kept as decoded (luma and chroma) and made into dwords of
 * ready pixels in the output format whenever they change, so a block is a
 * copy of dwords. YUV to RGB is the format's own: R = Y + 2V,
 * G = Y - U/2 - V, B = Y + 2U, through tables of the clipped sums already
 * in place in the pixel. Video stored with 8 bits per pixel (palettized
 * Cinepak) keeps palette indices in the luma values.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "msvfw.h"

#define MAX_STRIPS 32

/* An entry as the dwords its block is copied from (row 0 of the 2x2
 * pixels, then row 1):
 *   bits  V4 book, 2x2 pixels     V1 book, each pixel 2x2 of the 4x4 block
 *    8    2 words (dword 0, 1)    4 dwords, a row each (the dither differs)
 *   16    2 dwords                4 dwords: pixel 0, 1, 2, 3 twice
 *   24    2 x (4 + 2 bytes)       4 dwords: a pixel each
 *   32    4 dwords                4 dwords: a pixel each
 * An entry takes ENTRY_DWORDS: where two are enough the CPU finds it by its
 * number without a shift. */
enum { V4, V1 };
#define ENTRY_DWORDS(bpp, book) ((book) == V4 && (bpp) <= 16 ? 2u : 4u)
struct strip {
    u32 raw[2][256 * 4];        /* by book: the bytes Y0 Y1 Y2 Y3 U V, as far from each other as in cv */
    u32 cv[2][256 * 4] __attribute__((aligned(8)));
};
_Static_assert(offsetof(struct strip, cv) - offsetof(struct strip, raw) == sizeof(((struct strip *)0)->raw), "CV");
/* the sums Y + 2V and so on go from -256 to 509 */
#define SUM_LOW 256
#define SUMS 768
struct cvid {
    struct strip *s[MAX_STRIPS];
    int bpp;                    /* the output's when raw was laid out */
    u32 part[3][SUMS];          /* what R, G, B give the pixel, to add up (8 bits: the
                                 * four places in the dither a byte each; 16 bits: the pixel twice) */
#ifdef __MMX__
    __m64 v_r[256], u_g[256], v_g[256], u_b[256];   /* by U or V: what it adds to R, G, B, four times */
    __m64 rg_mask, rg_down;     /* 16 bits: what of red and green is kept, and 1 to shift them for 5-5-5 */
#else
    const u32 *v_r[256], *u_g[256], *u_b[256];      /* by U or V: where in part[] luma 0 is */
    int v_g[256];                                   /* and V's share for G, in bytes */
#endif
};

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 be24(const u8 *p) { return (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | be24(p + 1); }

/* The flag bits in front of the data they are about, 32 at a time. */
struct flags {
    const u8 *d, *end;
    u32 bits;                   /* the next one on top, a 1 below the last */
};
#define NO_FLAGS 0x80000000u
static inline __attribute__((always_inline)) int flag(struct flags *f, int checked)
{                               /* the next one; checked: -1 at the end of the data */
    u32 b = f->bits;
    f->bits = b << 1;
    if ((s32)b >= 0)
        return 0;
    if (b != NO_FLAGS)
        return 1;
    if (checked && f->end - f->d < 4)
        return -1;
    b = be32(f->d);
    f->d += 4;
    f->bits = b << 1 | 1;
    return b >> 31;
}

static int accepts(const BITMAPINFOHEADER *in)
{
    return fcc_lower(in->biCompression) == FCC('c', 'v', 'i', 'd') && in->biWidth > 0 && in->biHeight &&
           (in->biBitCount == 24 || in->biBitCount == 32 || in->biBitCount == 8 || in->biBitCount == 16);
}
static int native_bpp(const BITMAPINFOHEADER *in) { return in->biBitCount == 8 ? 8 : 24; }
static u32 outputs(const BITMAPINFOHEADER *in) { return OUTF_ALL; }

static void make_tables(struct cinst *ci)
{
    struct cvid *st = (struct cvid *)ci->state;
    const struct vout *o = &ci->o;
    for (int i = 0; i < SUMS; i++) {
        int c = clip8(i - SUM_LOW);
        if (o->bpp == 8)
            dither_parts(c, &st->part[0][i], &st->part[1][i], &st->part[2][i]);
        else {
            st->part[0][i] = vout_rgb(o, c, 0, 0, 0, 0);
            st->part[1][i] = vout_rgb(o, 0, c, 0, 0, 0);
            st->part[2][i] = vout_rgb(o, 0, 0, c, 0, 0);
        }
        if (o->bpp == 16)
            for (int k = 0; k < 3; k++)
                st->part[k][i] *= 0x10001;
    }
#ifdef __MMX__
    for (int i = 0; i < 256; i++) {
        short c = (s8)i;
        st->v_r[i] = st->u_b[i] = _mm_set1_pi16((short)(c * 2));
        st->u_g[i] = _mm_set1_pi16((short)-(c / 2));
        st->v_g[i] = _mm_set1_pi16((short)-c);
    }
    st->rg_mask = _mm_set_pi32(o->r565 ? (int)0xFCFCFCFC : (int)0xF8F8F8F8, (int)0xF8F8F8F8);
    st->rg_down = _mm_cvtsi32_si64(!o->r565);
#else
    for (int i = 0; i < 256; i++) {
        int c = (s8)i;
        st->v_r[i] = st->part[0] + SUM_LOW + c * 2;
        st->u_g[i] = st->part[1] + SUM_LOW - c / 2;
        st->v_g[i] = -c * 4;
        st->u_b[i] = st->part[2] + SUM_LOW + c * 2;
    }
#endif
}

/* four pixels as the dwords cv of the book's entry; made once for each depth */
static inline __attribute__((always_inline)) void entry(int bpp, int book, u32 a, u32 b, u32 c, u32 d, u32 *cv)
{
    if (bpp == 8 && book == V1) {
        cv[0] = (a & 0xFFFF) | b << 16; cv[1] = a >> 16 | (b & 0xFFFF0000);
        cv[2] = (c & 0xFFFF) | d << 16; cv[3] = c >> 16 | (d & 0xFFFF0000);
    } else if (bpp == 8) {
        cv[0] = (a & 0xFF) | (b & 0xFF00);
        cv[1] = (c >> 16 & 0xFF) | (d >> 16 & 0xFF00);
    } else if (bpp == 16 && book == V4) {
        cv[0] = a | b << 16;
        cv[1] = c | d << 16;
    } else if (bpp == 16) {
        cv[0] = a | a << 16; cv[1] = b | b << 16;
        cv[2] = c | c << 16; cv[3] = d | d << 16;
    } else if (bpp == 24 && book == V4) {
        cv[0] = a | b << 24; cv[1] = b >> 8;
        cv[2] = c | d << 24; cv[3] = d >> 8;
    } else {
        cv[0] = a; cv[1] = b;
        cv[2] = c; cv[3] = d;
    }
}

/* what a loop over a book keeps in registers */
struct consts {
#ifdef __MMX__
    __m64 zero, rg_mask, rg_down, top5;
#endif
};
static inline __attribute__((always_inline)) struct consts consts_of(int bpp, const struct cvid *st)
{
#ifdef __MMX__
    if (bpp > 8)
        return (struct consts){ _mm_setzero_si64(), st->rg_mask, st->rg_down, _mm_set1_pi8((char)0xF8) };
#endif
    return (struct consts){ };
}

/* the raw entry e of a book as the dwords cv */
static inline __attribute__((always_inline)) void convert_yuv(int bpp, const struct cvid *st, const struct consts *k, int book, const u8 *e, u32 *cv)
{
#ifdef __MMX__
    if (bpp > 8) {
        const __m64 zero = k->zero;
        __m64 *to = (__m64 *)cv;
        __m64 y = _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)get32(e)), zero);
        __m64 r = _mm_add_pi16(y, st->v_r[e[5]]);
        __m64 g = _mm_add_pi16(_mm_add_pi16(y, st->u_g[e[4]]), st->v_g[e[5]]);
        __m64 b = _mm_add_pi16(y, st->u_b[e[4]]);
        if (bpp == 16) {                        /* each pixel a word */
            r = _mm_srl_pi16(_mm_and_si64(_mm_packs_pu16(r, g), k->rg_mask), k->rg_down);   /* clipped to 0..255 */
            b = _mm_srli_pi16(_mm_and_si64(_mm_packs_pu16(b, b), k->top5), 3);
            g = _mm_slli_pi16(_mm_unpackhi_pi8(r, zero), 3);
            b = _mm_or_si64(_mm_unpacklo_pi8(b, r), g);
            to[0] = book == V4 ? b : _mm_unpacklo_pi16(b, b);
            if (book == V1)
                to[1] = _mm_unpackhi_pi16(b, b);
            return;
        }
        r = _mm_packs_pu16(r, r);
        g = _mm_packs_pu16(g, g);
        b = _mm_packs_pu16(b, b);
        b = _mm_unpacklo_pi8(b, g);             /* each pixel a dword */
        r = _mm_unpacklo_pi8(r, zero);
        y = _mm_unpacklo_pi16(b, r);
        b = _mm_unpackhi_pi16(b, r);
        if (bpp == 24 && book == V4) {          /* two pixels in 6 bytes */
            const __m64 low = _mm_cvtsi32_si64(0xFFFFFF);
            y = _mm_or_si64(_mm_and_si64(y, low), _mm_srli_si64(_mm_andnot_si64(low, y), 8));
            b = _mm_or_si64(_mm_and_si64(b, low), _mm_srli_si64(_mm_andnot_si64(low, b), 8));
        }
        to[0] = y;
        to[1] = b;
        return;
    }
#endif
#ifdef __MMX__
    const int u = (s8)e[4], v = (s8)e[5];       /* 8 bits */
    const u32 *r = st->part[0] + SUM_LOW + v * 2, *g = st->part[1] + SUM_LOW - u / 2 - v, *b = st->part[2] + SUM_LOW + u * 2;
#else
    const u32 *r = st->v_r[e[5]], *g = (const u32 *)((const u8 *)st->u_g[e[4]] + st->v_g[e[5]]), *b = st->u_b[e[4]];
#endif
#ifdef __MMX__
#define PIXEL(k) (r[e[k]] + g[e[k]] + b[e[k]])
#else
/* gcc shifts the number and adds it to each pointer */
#define PIXEL(k) ({ u32 at_, v_; \
        __asm__("xorl %0, %0\n\tmovb %2, %b0\n\tmovl (%3,%0,4), %1\n\taddl (%4,%0,4), %1\n\taddl (%5,%0,4), %1" \
                : "=&q"(at_), "=&r"(v_) : "m"(e[k]), "r"(r), "r"(g), "r"(b), "m"(st->part) : "cc"); \
        v_; })
#endif
    if (bpp == 16 && book == V4) {              /* a word of each, one by one: registers are few */
        typedef u16 at16 __attribute__((may_alias));
        ((at16 *)cv)[0] = (u16)PIXEL(0);
        ((at16 *)cv)[1] = (u16)PIXEL(1);
        ((at16 *)cv)[2] = (u16)PIXEL(2);
        ((at16 *)cv)[3] = (u16)PIXEL(3);
    } else if (bpp == 16 || bpp == 32 || (bpp == 24 && book == V1)) {
        cv[0] = PIXEL(0);
        cv[1] = PIXEL(1);
        cv[2] = PIXEL(2);
        cv[3] = PIXEL(3);
    } else
        entry(bpp, book, PIXEL(0), PIXEL(1), PIXEL(2), PIXEL(3), cv);
#undef PIXEL
}

/* the same for palettized video: Y is an index */
static void convert_index(const struct vout *o, int book, const u8 *e, u32 *cv)
{
    u32 px[4];
    for (int k = 0; k < 4; k++)
        px[k] = o->bpp == 8 ? e[k] * 0x01010101u : e[k] < o->npal ? o->pal[e[k]] : 0;
    entry(o->bpp, book, px[0], px[1], px[2], px[3], cv);
}

static void convert(const struct cinst *ci, int book, const u8 *e, u32 *cv)
{
    if (ci->in.biBitCount == 8)
        convert_index(&ci->o, book, e, cv);
    else {
        const struct consts k = consts_of(ci->o.bpp, (const struct cvid *)ci->state);
        convert_yuv(ci->o.bpp, (const struct cvid *)ci->state, &k, book, e, cv);
    }
}

static void started(struct cinst *ci)
{
    struct cvid *st = (struct cvid *)ci->state;
    const int now = ci->o.bpp;
    make_tables(ci);
    for (int i = 0; i < MAX_STRIPS; i++) {
        struct strip *s = st->s[i];
        if (!s)
            continue;
        const unsigned was = ENTRY_DWORDS(st->bpp, V4), is = ENTRY_DWORDS(now, V4);
        for (unsigned k = 0; k < 256 && was != is; k++) {
            const unsigned n = is < was ? k : 255 - k;
            u32 y = s->raw[V4][n * was], uv = s->raw[V4][n * was + 1];
            s->raw[V4][n * is] = y;
            s->raw[V4][n * is + 1] = uv;
        }
        for (int b = 0; b < 2; b++)
            for (unsigned n = 0; n < 256; n++)
                convert(ci, b, (const u8 *)(s->raw[b] + n * ENTRY_DWORDS(now, b)), s->cv[b] + n * ENTRY_DWORDS(now, b));
    }
    st->bpp = now;
#ifdef __MMX__
    _mm_empty();
#endif
}

static void cleanup(struct cinst *ci)
{
    struct cvid *st = (struct cvid *)ci->state;
    for (int i = 0; i < MAX_STRIPS; i++)
        mem_free(st->s[i]);
}

#ifndef __MMX__
/* An entry with chroma at d goes to e as it is and to where cv is behind e
 * as four dwords, or for the V4 book at 16 bits four words. It wants all
 * seven registers, which gcc shares out badly. */
#define QUICK_ENTRY (n == 6 && (depth == 16 || depth == 32 || (depth == 24 && book == V1)))
static inline __attribute__((always_inline)) void new_entry(int depth, int book, const struct cvid *st, const u8 *d, u32 *e)
{
    const u32 *r, *g, *b;
    u32 y, v;
#define PUT(k, size, to) "xorl %[y], %[y]\n\tmovb " k "(%[d]), %b[y]\n\tmovl (%[r],%[y],4), %[v]\n\t" \
        "addl (%[g],%[y],4), %[v]\n\taddl (%[b],%[y],4), %[v]\n\tmov" size "[v], " to "+%c[cv](%[e])\n\t"
#define ENTRY(p0, p1, p2, p3) \
        "movl %[st], %[b]\n\tmovl (%[d]), %[y]\n\tmovl %[y], (%[e])\n\txorl %[y], %[y]\n\txorl %[v], %[v]\n\t" \
        "movb 4(%[d]), %b[y]\n\tmovb 5(%[d]), %b[v]\n\tmovb %b[y], 4(%[e])\n\tmovb %b[v], 5(%[e])\n\t" \
        "movl %c[v_r](%[b],%[v],4), %[r]\n\tmovl %c[u_g](%[b],%[y],4), %[g]\n\taddl %c[v_g](%[b],%[v],4), %[g]\n\t" \
        "movl %c[u_b](%[b],%[y],4), %[b]\n\t" p0 p1 p2 p3
#define OPERANDS : [r] "=&r"(r), [g] "=&r"(g), [b] "=&r"(b), [y] "=&q"(y), [v] "=&q"(v) \
        : [d] "r"(d), [e] "r"(e), [st] "m"(st), [cv] "i"(sizeof(((struct strip *)0)->raw)), [v_r] "i"(offsetof(struct cvid, v_r)), \
          [u_g] "i"(offsetof(struct cvid, u_g)), [v_g] "i"(offsetof(struct cvid, v_g)), [u_b] "i"(offsetof(struct cvid, u_b)) \
        : "cc", "memory"
    if (depth == 16 && book == V4)
        __asm__ volatile(ENTRY(PUT("0", "w %w", "0"), PUT("1", "w %w", "2"), PUT("2", "w %w", "4"), PUT("3", "w %w", "6")) OPERANDS);
    else
        __asm__ volatile(ENTRY(PUT("0", "l %", "0"), PUT("1", "l %", "4"), PUT("2", "l %", "8"), PUT("3", "l %", "12")) OPERANDS);
#undef PUT
#undef ENTRY
#undef OPERANDS
}
#else
#define QUICK_ENTRY 0
static inline void new_entry(int depth, int book, const struct cvid *st, const u8 *d, u32 *e) { }
#endif

/* the entries of a codebook chunk; depth: the output's if the video is not
 * palettized, or 0 */
static inline __attribute__((always_inline)) void entries(int depth, struct cinst *ci, struct strip *s, int book, int id, const int n,
                                                          const u8 *d, const u8 *end)
{                                               /* n: 4, luma only, or 6 with chroma */
    const struct consts k = consts_of(depth, (const struct cvid *)ci->state);
    struct flags f = { d, end, NO_FLAGS };
    int count = 256;
    if (!(id & 1))                              /* all of them, as far as the data goes */
        count = imin(count, (end - d) / n);
    u32 *e = s->raw[book];                      /* cv is as far behind it for every entry */
#define CV(e) ((u32 *)((u8 *)(e) + sizeof s->raw))
    const unsigned next = ENTRY_DWORDS(depth ? depth : ci->o.bpp, book);
#define NEW_ENTRY() do { \
        if (QUICK_ENTRY) { \
            new_entry(depth, book, (const struct cvid *)ci->state, f.d, e); \
            f.d += n; \
            break; \
        } \
        e[0] = get32(f.d); \
        ((u8 *)e)[4] = n == 6 ? f.d[4] : 0; \
        ((u8 *)e)[5] = n == 6 ? f.d[5] : 0; \
        f.d += n; \
        if (depth) \
            convert_yuv(depth, (const struct cvid *)ci->state, &k, book, (const u8 *)e, CV(e)); \
        else \
            convert(ci, book, (const u8 *)e, CV(e)); } while (0)
    if (id & 1)                                 /* partial update: a bit per entry */
        for (; count > 0; count--, e += next) {
            int new = flag(&f, 1);
            if (!new)
                continue;
            if (new < 0 || f.end - f.d < n)
                return;
            NEW_ENTRY();
        }
    else
        for (; count > 0; count--, e += next)
            NEW_ENTRY();
#undef NEW_ENTRY
#undef CV
}

static void codebook(struct cinst *ci, struct strip *s, int id, const u8 *d, const u8 *end)
{
    int book = id & 2 ? V1 : V4;
#define ENTRIES(bpp) (id & 4 ? entries(bpp, ci, s, book, id, 4, d, end) : \
                      book == V1 ? entries(bpp, ci, s, V1, id, 6, d, end) : entries(bpp, ci, s, V4, id, 6, d, end))
    switch (ci->in.biBitCount == 8 ? 0 : ci->o.bpp) {
    case 8: ENTRIES(8); break;
    case 16: ENTRIES(16); break;
    case 24: ENTRIES(24); break;
    case 32: ENTRIES(32); break;
    default: ENTRIES(0); break;
    }
#undef ENTRIES
}

/* Rows 0 and 1 of a 4x4 block at p, its rows `step` bytes apart, from the
 * two dwords at e of a V1 entry (rows 2 and 3 are from the next two). */
static inline __attribute__((always_inline)) void half_v1(int bpp, u8 *p, int step, const u32 *e)
{
    u8 *q = p + step;
    if (bpp == 8) {
        put32(p, e[0]);
        put32(q, e[1]);
        return;
    }
#ifdef __MMX__
    __m64 m = get_mmx(e);
    if (bpp == 16) {
        *(__m64 *)p = m;
        *(__m64 *)q = m;
    } else if (bpp == 32) {
        __m64 n = _mm_unpackhi_pi32(m, m);
        m = _mm_unpacklo_pi32(m, m);
        *(__m64 *)p = m; *(__m64 *)(p + 8) = n;
        *(__m64 *)q = m; *(__m64 *)(q + 8) = n;
    } else if (bpp == 24) {
        __m64 n = _mm_srli_si64(m, 32);         /* each pixel twice in 6 bytes */
        m = _mm_cvtsi32_si64((int)e[0]);
        m = _mm_or_si64(m, _mm_slli_si64(m, 24));
        n = _mm_or_si64(n, _mm_slli_si64(n, 24));
        m = _mm_or_si64(m, _mm_slli_si64(n, 48));
        u32 z = (u32)_mm_cvtsi64_si32(_mm_srli_si64(n, 16));
        *(__m64 *)p = m; put32(p + 8, z);
        *(__m64 *)q = m; put32(q + 8, z);
    }
#else
    u32 a = e[0], b = e[1];
    if (bpp == 16) {
        put32(p, a); put32(p + 4, b);
        put32(q, a); put32(q + 4, b);
    } else if (bpp == 24) {
        u32 x = a | a << 24, y = a >> 8 | b << 16, z = b >> 16 | b << 8;
        put32(p, x); put32(p + 4, y); put32(p + 8, z);
        put32(q, x); put32(q + 4, y); put32(q + 8, z);
    } else {
        put32(p, a); put32(p + 4, a); put32(p + 8, b); put32(p + 12, b);
        put32(q, a); put32(q + 4, a); put32(q + 8, b); put32(q + 12, b);
    }
#endif
}

/* the same from two V4 entries, the left and the right one */
static inline __attribute__((always_inline)) void half_v4(int bpp, u8 *p, int step, const u32 *a, const u32 *b)
{
    u8 *q = p + step;
#ifdef __MMX__
    __m64 l = get_mmx(a), r = get_mmx(b);
    if (bpp == 8) {
        l = _mm_or_si64(l, _mm_slli_si64(r, 16));
        put32(p, (u32)_mm_cvtsi64_si32(l));
        put32(q, (u32)_mm_cvtsi64_si32(_mm_srli_si64(l, 32)));
        return;
    } else if (bpp == 16) {
        *(__m64 *)p = _mm_unpacklo_pi32(l, r);
        *(__m64 *)q = _mm_unpackhi_pi32(l, r);
        return;
    }
    __m64 r2 = get_mmx(b + 2);
    if (bpp == 24) {
        put32(p, a[0]);
        *(__m64 *)(p + 4) = _mm_or_si64(_mm_cvtsi32_si64((int)a[1]), _mm_slli_si64(r, 16));
        put32(q, a[2]);
        *(__m64 *)(q + 4) = _mm_or_si64(_mm_cvtsi32_si64((int)a[3]), _mm_slli_si64(r2, 16));
    } else {
        __m64 l2 = get_mmx(a + 2);
        *(__m64 *)p = l; *(__m64 *)(p + 8) = r;
        *(__m64 *)q = l2; *(__m64 *)(q + 8) = r2;
    }
#else
    if (bpp == 8) {
        put32(p, a[0] | b[0] << 16);
        put32(q, a[1] | b[1] << 16);
    } else if (bpp == 16) {
        put32(p, a[0]); put32(p + 4, b[0]);
        put32(q, a[1]); put32(q + 4, b[1]);
    } else if (bpp == 24) {
        u32 x = b[0], y = b[2];
        put32(p, a[0]); put32(p + 4, a[1] | x << 16); put32(p + 8, x >> 16 | b[1] << 16);
        put32(q, a[2]); put32(q + 4, a[3] | y << 16); put32(q + 8, y >> 16 | b[3] << 16);
    } else {
        put32(p, a[0]); put32(p + 4, a[1]); put32(p + 8, b[0]); put32(p + 12, b[1]);
        put32(q, a[2]); put32(q + 4, a[3]); put32(q + 8, b[2]); put32(q + 12, b[3]);
    }
#endif
}

/* p goes on as it is: gcc makes a pointer for each row of it otherwise */
#define ONE_POINTER(p) __asm__("" : "+r"(p))

/* the 4x4 block at p: one entry of the V1 book, or four of the V4 book.
 * Returns p + 2 * step: one pointer goes down and back, registers are few. */
static inline __attribute__((always_inline)) u8 *block_v1(int bpp, u8 *p, int step, const struct strip *s, const u8 *d)
{
    const u32 *e = s->cv[V1] + d[0] * ENTRY_DWORDS(bpp, V1);
    half_v1(bpp, p, step, e);
    p += 2 * step;
    ONE_POINTER(p);
    half_v1(bpp, p, step, e + 2);
    return p;
}
static inline __attribute__((always_inline)) u8 *block_v4(int bpp, u8 *p, int step, const struct strip *s, const u8 *d)
{
#define AT(k) (s->cv[V4] + d[k] * ENTRY_DWORDS(bpp, V4))
    half_v4(bpp, p, step, AT(0), AT(1));
    p += 2 * step;
    ONE_POINTER(p);
    half_v4(bpp, p, step, AT(2), AT(3));
#undef AT
    return p;
}

/* Whole blocks side by side with all of their data there; made for each depth
 * and for frames that can skip blocks (inter). The flag comes out of the top
 * of bits: if nothing is left then, it was the 1 below the last one. */
#define NEXT_FLAG(refill, is_0) \
    __asm__ goto("addl %0, %0\n\tjz %l[" #refill "]\n\tjnc %l[" #is_0 "]" : "+r"(bits) : : "cc" : refill, is_0)
#define REFILL(is_0) do { \
        u32 b_ = be32(d); \
        d += 4; \
        bits = b_ << 1 | 1; \
        if (!(b_ >> 31)) \
            goto is_0; } while (0)
#ifndef __MMX__
/* The same for 16 bits and a CPU without MMX: seven registers are just
 * enough, and what gcc keeps on the stack is needed at every block. */
static inline __attribute__((always_inline)) void row16_asm(int inter, const struct strip *s, struct flags *fl, u8 *p, int step, int n)
{
    const u8 *d = fl->d, *end = p + n * 8;
    const int back = 8 - 2 * step;
    u32 bits = fl->bits, a, v;
#define ENTRY_NO(k) "xorl %[a], %[a]\n\tmovb " k "(%[d]), %b[a]\n\t"
#define QUARTER(k, to) ENTRY_NO(k) "movl (%[b],%[a],8), %[v]\n\tmovl 4(%[b],%[a],8), %[a]\n\t" \
        "movl %[v], " to "(%[p])\n\tmovl %[a], " to "(%[p],%[step])\n\t"
#define TWICE(from, to) "movl " from "+%c[v1](%[b],%[a],8), %[v]\n\t" \
        "movl %[v], " to "(%[p])\n\tmovl %[v], " to "(%[p],%[step])\n\t"
#define HALF_DOWN "leal (%[p],%[step],2), %[p]\n\t"
#define FLAG(refill, is_0) "addl %[bits], %[bits]\n\tjz " refill "\n\tjnc " is_0 "\n"
#define NEW_FLAGS "movl (%[d]), %[bits]\n\taddl $4, %[d]\n\tbswap %[bits]\n\tstc\n\tadcl %[bits], %[bits]\n\t"
#define NEXT(first) "cmpl %[end], %[p]\n\tjne " first "b\n\tjmp 9f\n"
#define BLOCKS(first) \
        "2:\t" FLAG("6f", "3f") \
        "7:\t" QUARTER("0", "0") QUARTER("1", "4") HALF_DOWN QUARTER("2", "0") QUARTER("3", "4") \
        "addl $4, %[d]\n\taddl %[back], %[p]\n\t" NEXT(first) \
        "3:\t" ENTRY_NO("0") "addl %[a], %[a]\n\t" TWICE("0", "0") TWICE("4", "4") HALF_DOWN TWICE("8", "0") TWICE("12", "4") \
        "incl %[d]\n\taddl %[back], %[p]\n\t" NEXT(first) \
        "6:\t" NEW_FLAGS "jc 7b\n\tjmp 3b\n"
#define OPERANDS : [p] "+&r"(p), [d] "+&r"(d), [bits] "+&r"(bits), [a] "=&q"(a), [v] "=&r"(v) \
        : [b] "r"(s->cv[V4]), [step] "r"(step), [end] "m"(end), [back] "m"(back), [v1] "i"(sizeof s->cv[V4]) : "cc", "memory"
    if (inter)
        __asm__ volatile("1:\t" FLAG("5f", "4f") BLOCKS("1")
                "5:\t" NEW_FLAGS "jc 2b\n"
                "4:\taddl $8, %[p]\n\t" NEXT("1") "9:" OPERANDS);
    else
        __asm__ volatile(BLOCKS("2") "9:" OPERANDS);
    fl->d = d;
    fl->bits = bits;
#undef ENTRY_NO
#undef QUARTER
#undef TWICE
#undef HALF_DOWN
#undef FLAG
#undef NEW_FLAGS
#undef NEXT
#undef BLOCKS
#undef OPERANDS
}
#endif

static inline __attribute__((always_inline)) void row(int bpp, int inter, const struct strip *s, struct flags *fl, u8 *p, int step, int n)
{
#ifndef __MMX__
    if (bpp == 16) {
        row16_asm(inter, s, fl, p, step, n);
        return;
    }
#endif
    const u8 *d = fl->d, *const end = p + n * (bpp / 2);
    const int back = bpp / 2 - 2 * step;        /* from half way down a block to the next one */
    u32 bits = fl->bits;
    do {
        if (inter) {
            NEXT_FLAG(more_coded, skipped);
            goto coded;
more_coded:
            REFILL(skipped);
        }
coded:
        NEXT_FLAG(more_v4, v1);
        goto v4;
more_v4:
        REFILL(v1);
v4:
        p = block_v4(bpp, p, step, s, d) + back;
        d += 4;
        continue;
v1:
        p = block_v1(bpp, p, step, s, d) + back;
        d++;
        continue;
skipped:                                        /* the old pixels stay */
        p += bpp / 2;
        ONE_POINTER(p);
    } while (p != end);
    fl->d = d;
    fl->bits = bits;
}
#define ROW(bpp) \
    static void row##bpp(const struct strip *s, struct flags *f, u8 *p, int step, int n) { row(bpp, 0, s, f, p, step, n); } \
    static void row##bpp##_inter(const struct strip *s, struct flags *f, u8 *p, int step, int n) { row(bpp, 1, s, f, p, step, n); }
ROW(8)
ROW(16)
ROW(24)
ROW(32)
#undef ROW

/* any blocks: they can lie over the picture's edge, and the data can
 * end; 0 if it did */
static int careful(const struct vout *o, const struct strip *s, int id, struct flags *f, u8 *bits, int x, int y, int x2)
{
    const int px = o->bpp / 8, step = o->topdown ? o->pitch : -o->pitch;
    for (; x < x2; x += 4) {
        int coded = id & 1 ? flag(f, 1) : 1;
        if (!coded)
            continue;
        int v4 = coded < 0 || id & 2 ? 0 : flag(f, 1);
        if (coded < 0 || v4 < 0 || f->end - f->d < (v4 ? 4 : 1))
            return 0;
        u8 tmp[4 * 4 * 4];
        if (v4)
            block_v4(o->bpp, tmp, 4 * px, s, f->d);
        else
            block_v1(o->bpp, tmp, 4 * px, s, f->d);
        f->d += v4 ? 4 : 1;
        for (int r = 0; r < 4 && y + r < o->h; r++)
            memcpy(vrow(o, bits, y) + r * step + x * px, tmp + r * 4 * px, (unsigned)(imin(o->w - x, 4) * px));
    }
    return 1;
}

static void vectors(const struct cinst *ci, const struct strip *s, int id, const u8 *d, const u8 *end,
                    u8 *bits, int x1, int y1, int x2, int y2)
{
    static void (*const rows[][2])(const struct strip *, struct flags *, u8 *, int, int) = {
        { row8, row8_inter }, { row16, row16_inter }, { row24, row24_inter }, { row32, row32_inter },
    };
    const struct vout *o = &ci->o;
    void (*quick)(const struct strip *, struct flags *, u8 *, int, int) = rows[o->bpp / 8 - 1][id & 1];
    struct flags f = { d, end, NO_FLAGS };
    const int px = o->bpp / 8, step = o->topdown ? o->pitch : -o->pitch;
    const int whole = id & 2 ? 0 : x2 & ~3;     /* where the quick way ends */
    for (int y = y1; y < y2; y += 4) {
        int x = x1;
        while (x < whole && y + 4 <= o->h) {    /* as many as there is data for if each is of the longest kind */
            int n = imin((whole - x) / 4, (int)(f.end - f.d - 8) * 4 / 17);
            if (n <= 0)
                break;
            quick(s, &f, vrow(o, bits, y) + x * px, step, n);
            x += n * 4;
        }
        if (!careful(o, s, id, &f, bits, x, y, x2))
            break;
    }
}

static LRESULT frame(struct cinst *ci, const u8 *src, u32 n, u8 *bits)
{
    struct cvid *st = (struct cvid *)ci->state;
    const struct vout *o = &ci->o;
    if (n < 10)
        return ICERR_OK;
    const u8 *end = src + n;
    u32 fsize = be24(src + 1);
    if (fsize >= 10 && fsize < n)
        end = src + fsize;
    int flags = src[0], strips = (int)be16(src + 8), y0 = 0;
    const u8 *p = src + 10;
    for (int i = 0; i < strips && i < MAX_STRIPS && end - p >= 12; i++) {
        u32 size = be24(p + 1);
        int y1 = (int)be16(p + 4), x1 = (int)be16(p + 6), y2 = (int)be16(p + 8), x2 = (int)be16(p + 10);
        if (!y1) {                              /* placed below the previous strip */
            y1 = y0;
            y2 = y1 + (int)be16(p + 8);
        }
        if (size < 12)
            return ICERR_BADFORMAT;
        if (!st->s[i] && !(st->s[i] = mem_alloc(sizeof(struct strip))))
            return ICERR_MEMORY;
        struct strip *s = st->s[i];
        if (i > 0 && !(flags & 1))              /* strips start from the books above */
            memcpy(s, st->s[i - 1], sizeof *s);
        const u8 *d = p + 12, *se = (u32)(end - p) < size ? end : p + size;
        if (x2 > o->w) x2 = o->w;
        if (y2 > o->h) y2 = o->h;
        while (se - d >= 4) {
            int id = d[0];
            u32 cs = be24(d + 1);
            if (cs < 4)
                break;
            const u8 *ce = (u32)(se - d) < cs ? se : d + cs;
            if (id >= 0x20 && id <= 0x27)
                codebook(ci, s, id, d + 4, ce);
            else if (id >= 0x30 && id <= 0x32) {
                vectors(ci, s, id, d + 4, ce, bits, x1, y1, x2, y2);
                break;
            }
            d = ce;
        }
        p = (u32)(end - p) < size ? end : p + size;
        y0 = y2;
    }
    return ICERR_OK;
}

static LRESULT decode(struct cinst *ci, const u8 *src, u32 n, u8 *bits, int key)
{
    LRESULT r = frame(ci, src, n, bits);
#ifdef __MMX__
    _mm_empty();
#endif
    return r;
}

const struct vcodec codec_cvid = {
    FCC('c', 'v', 'i', 'd'), "cvid", "Cinepak Codec by Radius",
    accepts, native_bpp, outputs, decode, started, cleanup, sizeof(struct cvid),
};
