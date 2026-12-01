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
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

static int accepts(const BITMAPINFOHEADER *in)
{
    DWORD f = fcc_lower(in->biCompression);
    return (f == FCC('c', 'r', 'a', 'm') || f == FCC('m', 's', 'v', 'c') || f == FCC('w', 'h', 'a', 'm')) &&
           in->biWidth > 0 && in->biHeight && (in->biBitCount == 8 || in->biBitCount == 16);
}
static int native_bpp(const BITMAPINFOHEADER *in) { return in->biBitCount; }
static u32 outputs(const BITMAPINFOHEADER *in) { return in->biBitCount == 8 ? OUTF_ALL : OUTF_ALL & ~OUTF(8); }

/* a 5-5-5 colour in the output format */
static u32 c555(const struct vout *o, u32 v)
{
    v &= 0x7FFF;
    if (o->bpp == 16)
        return o->r565 ? (v & 0x7FE0) << 1 | (v & 0x200) >> 4 | (v & 0x1F) : v;
    u32 r = v >> 10 & 31, g = v >> 5 & 31, b = v & 31;
    return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

static void put(u8 *p, int bpp, int x, u32 v)
{
    switch (bpp) {
    case 8: p[x] = (u8)v; break;
    case 16: ((u16 *)p)[x] = (u16)v; break;
    case 24: p += x * 3; p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); break;
    default: ((u32 *)p)[x] = v;
    }
}

static LRESULT decode(struct cinst *ci, const u8 *s, u32 n, u8 *bits, int key)
{
    const struct vout *o = &ci->o;
    int deep = ci->in.biBitCount == 16, bw = o->w / 4, bh = o->h / 4;
    const u8 *end = s + n;
    u32 skip = 0, left = (u32)(bw * bh);
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++, left--) {
            if (skip) {
                skip--;
                continue;
            }
            if (end - s < 2)
                return ICERR_OK;
            u32 a = s[0], b = s[1], flags = b << 8 | a;
            s += 2;
            if (!a && !b && !left)
                return ICERR_OK;
            u32 c[8];
            int quads = 0, two = 0;
            if ((b & 0xFC) == 0x84) {
                skip = ((b - 0x84) << 8) + a - 1;
                continue;
            } else if (deep && b < 0x80) {
                if (end - s < 4)
                    return ICERR_OK;
                u32 c0 = (u32)(s[0] | s[1] << 8);
                quads = (c0 & 0x8000) != 0;
                int k = quads ? 8 : 2;
                if (end - s < 2 * k)
                    return ICERR_OK;
                for (int i = 0; i < k; i++, s += 2)
                    c[i] = c555(o, (u32)(s[0] | s[1] << 8));
                two = 1;
            } else if (!deep && (b < 0x80 || b >= 0x90)) {
                quads = b >= 0x90;
                int k = quads ? 8 : 2;
                if (end - s < k)
                    return ICERR_OK;
                for (int i = 0; i < k; i++)
                    c[i] = o->pal[s[i]];
                s += k;
                two = 1;
            } else
                c[0] = deep ? c555(o, flags) : o->pal[a];
            /* rows of the block bottom up, from picture row bottom - 4 * by */
            for (int r = 0; r < 4; r++) {
                u8 *p = vrow(o, bits, o->h - 1 - (by * 4 + r));
                for (int x = 0; x < 4; x++, flags >>= 1) {
                    u32 v = c[0];
                    if (two)
                        v = c[(quads ? (r & 2) << 1 | (x & 2) : 0) + (~flags & 1)];
                    put(p, o->bpp, bx * 4 + x, v);
                }
            }
        }
    (void)key;
    return ICERR_OK;
}

const struct vcodec codec_msvc = {
    FCC('m', 's', 'v', 'c'), "MSVC", "Microsoft Video 1",
    accepts, native_bpp, outputs, decode, NULL, NULL, 0,
};
