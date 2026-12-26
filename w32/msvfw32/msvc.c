/* Microsoft Video 1 decompressor ('MSVC', 'CRAM', 'WHAM'), written from
 * the public description of the format (the MultimediaWiki "Microsoft
 * Video 1" page; FFmpeg's decoder, LGPL-2.1-or-later, as a reference).
 *
 * The picture is cut into 4x4 blocks, coded from the bottom left corner,
 * left to right and upwards, the rows of a block from its bottom row up.
 * Each block starts with two bytes A and B:
 *   A = B = 0 after the last block: the end;
 *   B = 84h..87h: skip ((B - 84h) * 256 + A) blocks, the old pixels stay;
 *   B < 80h: 16 flag bits (A is the low byte), then 2 colours, or with
 *     16-bit video and bit 15 of the first colour set, 8 colours (two per
 *     2x2 quarter); a set bit picks the first colour of a pair;
 *   otherwise one colour for the whole block (8-bit video: A; 16-bit
 *     video: the word BA). 8-bit video starts 8-colour blocks with
 *     B >= 90h instead.
 * Colours are palette indices (8 bits) or RGB 5-5-5 (16 bits).
 *
 * A row of a block is 4 pixels, one to four dwords in the output: it is
 * made whole, as the second colours ^ ((first ^ second) & the mask of its
 * four flag bits).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

static int accepts(const BITMAPINFOHEADER *in)
{
    DWORD f = fcc_lower(in->biCompression);
    return (f == FCC('c', 'r', 'a', 'm') || f == FCC('m', 's', 'v', 'c') || f == FCC('w', 'h', 'a', 'm')) &&
           in->biWidth > 0 && in->biHeight && (in->biBitCount == 8 || in->biBitCount == 16);
}
static int native_bpp(const BITMAPINFOHEADER *in) { return in->biBitCount; }
static u32 outputs(const BITMAPINFOHEADER *in) { return OUTF_ALL; }

#define MAX_BLOCK 18            /* bytes: flags and 8 colours of 16 bits */

/* the 4 pixels of a row (as many dwords as bytes in a pixel) */
struct row4 {
    u32 d[4] __attribute__((aligned(8)));
};
struct msvc {
    u32 color[256];             /* 8-bit video: a palette entry's pixel; at 8 and 16 bits as often as a dword has room */
    u32 part[3][32];            /* 16-bit video to 8 bits: what R, G, B give at the four places of the dither, to add up */
    struct row4 mask[16];       /* by the flags of a row: ones where the first colour goes */
};

static void started(struct cinst *ci)
{
    struct msvc *st = (struct msvc *)ci->state;
    const struct vout *o = &ci->o;
    for (int i = 0; i < 256; i++)
        st->color[i] = o->pal[i] * (o->bpp == 8 ? 0x01010101u : o->bpp == 16 ? 0x10001 : 1);
    for (int i = 0; i < 16; i++) {
        memset(&st->mask[i], 0, sizeof st->mask[i]);
        for (int x = 0; x < 4; x++)
            if (i >> x & 1)
                vput((u8 *)st->mask[i].d, o->bpp, x, ~0u);
    }
    for (int i = 0; i < 32; i++)
        dither_parts(i << 3 | i >> 2, &st->part[0][i], &st->part[1][i], &st->part[2][i]);
}

/* a 5-5-5 colour as `color` has them; to 8 bits the four places of the dither */
static inline __attribute__((always_inline)) u32 c555(const struct msvc *st, int bpp, int r565, u32 v)
{
    if (bpp == 16) {
        v = r565 ? (v & 0x7FE0) << 1 | (v & 0x200) >> 4 | (v & 0x1F) : v & 0x7FFF;
        return v | v << 16;
    }
    if (bpp == 8)
        return st->part[0][v >> 10 & 31] + st->part[1][v >> 5 & 31] + st->part[2][v & 31];
    return (v & 0x7C00) << 9 | (v & 0x7000) << 4 | (v & 0x3E0) << 6 | (v & 0x380) << 1 | (v & 0x1F) << 3 | (v & 0x1C) >> 2;
}

/* two pixels of the colour l and two of r; places: of the dither in l and r,
 * the row above has the upper two */
static inline __attribute__((always_inline)) void fill(int bpp, struct row4 *p, u32 l, u32 r, int places, int up)
{
    if (bpp == 8 && !places)
        p->d[0] = (l & 0xFFFF) | (r & 0xFFFF0000);
    else if (bpp == 8)
        p->d[0] = up ? l >> 16 | (r & 0xFFFF0000) : (l & 0xFFFF) | r << 16;
    else if (bpp == 16)
        p->d[0] = l, p->d[1] = r;
    else if (bpp == 24)
        p->d[0] = l | l << 24, p->d[1] = l >> 8 | r << 16, p->d[2] = r >> 16 | r << 8;
    else
        p->d[0] = p->d[1] = l, p->d[2] = p->d[3] = r;
}

/* the pixels c ^ (x & mask), or only c with x NULL */
static inline __attribute__((always_inline)) void put_row(int bpp, u8 *p, const struct row4 *c, const struct row4 *x, const struct row4 *mask)
{
#ifdef __MMX__
    for (int i = 0; i < bpp / 16; i++) {
        __m64 m = get_mmx(c->d + 2 * i);
        if (x)
            m = _mm_xor_si64(m, _mm_and_si64(get_mmx(mask->d + 2 * i), get_mmx(x->d + 2 * i)));
        *(__m64 *)(p + 8 * i) = m;
    }
    for (int i = bpp / 16 * 2; i < bpp / 8; i++)
#else
    for (int i = 0; i < bpp / 8; i++)
#endif
        put32(p + 4 * i, x ? c->d[i] ^ (x->d[i] & mask->d[i]) : c->d[i]);
}

/* two rows of a block upwards from p, of the first and second colour of the
 * left and the right quarter each */
static inline __attribute__((always_inline)) void two_rows(int bpp, int dithered, const struct msvc *st, u8 *p, int up, u32 flags,
                                                           u32 l1, u32 l2, u32 r1, u32 r2)
{
    struct row4 c, x, c_up, x_up;
    fill(bpp, &c, l2, r2, dithered, 0);
    fill(bpp, &x, l1 ^ l2, r1 ^ r2, dithered, 0);
    put_row(bpp, p, &c, &x, &st->mask[flags & 15]);
    if (dithered) {
        fill(bpp, &c_up, l2, r2, 1, 1);
        fill(bpp, &x_up, l1 ^ l2, r1 ^ r2, 1, 1);
    }
    put_row(bpp, p + up, dithered ? &c_up : &c, dithered ? &x_up : &x, &st->mask[flags >> 4 & 15]);
}

/* the frame, made once for each kind of video and depth of the output */
static inline __attribute__((always_inline)) void frame(int deep, int bpp, int r565, const struct cinst *ci, const u8 *s, const u8 *end, u8 *bits)
{
    const struct msvc *st = (const struct msvc *)ci->state;
    const struct vout *o = &ci->o;
    const int bw = o->w / 4, up = o->topdown ? -o->pitch : o->pitch, dithered = deep && bpp == 8, size = deep ? 2 : 1;
    u32 skip = 0;
#define COLOR(i) (deep ? c555(st, bpp, r565, *(const u16 *)(s + 2 * (i))) : st->color[s[i]])
    for (int by = 0; by < o->h / 4; by++) {
        u8 *row = vrow(o, bits, o->h - 1 - by * 4), *p = row, *stop = row + bw * (bpp / 2);
        for (; p != stop; p += bpp / 2) {
            if (skip) {
                u32 left = (u32)(stop - p) / (u32)(bpp / 2);
                if (skip >= left) {
                    skip -= left;
                    break;
                }
                p += skip * (u32)(bpp / 2);
                skip = 0;
            }
            int tight = end - s < MAX_BLOCK;    /* the end of the data: look at each step */
            if (tight && end - s < 2)
                return;
            u32 flags = *(const u16 *)s, b = flags >> 8;
            s += 2;
            if ((b & 0xFC) == 0x84) {
                skip = flags - 0x8400 - 1;
                continue;
            }
            if (deep ? b >= 0x80 : b >= 0x80 && b < 0x90) {     /* one colour */
                u32 c = deep ? c555(st, bpp, r565, flags) : st->color[flags & 0xFF];
                struct row4 all, above;
                fill(bpp, &all, c, c, dithered, 0);
                if (dithered)
                    fill(bpp, &above, c, c, 1, 1);
                put_row(bpp, p, &all, NULL, NULL);
                put_row(bpp, p + up, dithered ? &above : &all, NULL, NULL);
                put_row(bpp, p + 2 * up, &all, NULL, NULL);
                put_row(bpp, p + 3 * up, dithered ? &above : &all, NULL, NULL);
                continue;
            }
            if (tight && end - s < 2 * size)
                return;
            int quads = deep ? s[1] >= 0x80 : b >= 0x90;
            u32 c0 = COLOR(0), c1 = COLOR(1);
            if (!quads) {
                two_rows(bpp, dithered, st, p, up, flags, c0, c1, c0, c1);
                two_rows(bpp, dithered, st, p + 2 * up, up, flags >> 8, c0, c1, c0, c1);
                s += 2 * size;
                continue;
            }
            if (tight && end - s < 8 * size)
                return;
            two_rows(bpp, dithered, st, p, up, flags, c0, c1, COLOR(2), COLOR(3));
            two_rows(bpp, dithered, st, p + 2 * up, up, flags >> 8, COLOR(4), COLOR(5), COLOR(6), COLOR(7));
            s += 8 * size;
        }
    }
#undef COLOR
}

static LRESULT decode(struct cinst *ci, const u8 *s, u32 n, u8 *bits, int key)
{
    const struct vout *o = &ci->o;
    const u8 *end = s + n;
#define FRAME(bpp, r565) \
    do { \
        if (ci->in.biBitCount == 8) \
            frame(0, bpp, r565, ci, s, end, bits); \
        else \
            frame(1, bpp, r565, ci, s, end, bits); \
    } while (0)
    switch (o->bpp) {
    case 8: FRAME(8, 0); break;
    case 16: FRAME(16, o->r565); break;
    case 24: FRAME(24, 0); break;
    default: FRAME(32, 0); break;
    }
#undef FRAME
#ifdef __MMX__
    _mm_empty();
#endif
    (void)key;
    return ICERR_OK;
}

const struct vcodec codec_msvc = {
    FCC('m', 's', 'v', 'c'), "MSVC", "Microsoft Video 1",
    accepts, native_bpp, outputs, decode, started, NULL, sizeof(struct msvc),
};
