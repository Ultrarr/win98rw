/* Microsoft RLE decompressor ('mrle'): the run-length encodings of
 * device-independent bitmaps (BI_RLE8, BI_RLE4) as the Win32 SDK's
 * "Bitmap Compression" page describes them, read as AVI frames: rows go
 * from the bottom of the picture up, pixels a delta jumps over or a frame
 * does not reach keep their previous value (delta frames).
 *   n, c    a run of n pixels (RLE4: the two nibbles of c in turn);
 *   0, 0    end of the row;  0, 1  end of the picture;
 *   0, 2, dx, dy   move right dx and up dy;
 *   0, n    (n >= 3) n literal pixels, padded to a whole word.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

static int accepts(const BITMAPINFOHEADER *in)
{
    return in->biWidth > 0 && in->biHeight > 0 &&
           ((in->biCompression == BI_RLE8 && in->biBitCount == 8) ||
            (in->biCompression == BI_RLE4 && in->biBitCount == 4) ||
            (fcc_lower(in->biCompression) == FCC('m', 'r', 'l', 'e') && (in->biBitCount == 8 || in->biBitCount == 4)));
}
static int native_bpp(const BITMAPINFOHEADER *in) { return 8; }
static u32 outputs(const BITMAPINFOHEADER *in) { return OUTF_ALL; }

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
    const u8 *end = s + n;
    int four = ci->in.biBitCount == 4, x = 0, y = 0;   /* y counts rows from the bottom */
    u8 *row = vrow(o, bits, o->h - 1);
#define PIX(c) do { if (x < o->w) put(row, o->bpp, x, o->pal[(c) & 0xFF]); x++; } while (0)
    while (end - s >= 2 && y < o->h) {
        u32 a = s[0], b = s[1];
        s += 2;
        if (a) {
            for (u32 i = 0; i < a; i++)
                PIX(four ? (i & 1 ? b & 15 : b >> 4) : b);
        } else if (b == 0) {
            x = 0;
            if (++y < o->h)
                row = vrow(o, bits, o->h - 1 - y);
        } else if (b == 1)
            break;
        else if (b == 2) {
            if (end - s < 2)
                break;
            x += s[0];
            y += s[1];
            s += 2;
            if (y < o->h)
                row = vrow(o, bits, o->h - 1 - y);
        } else {
            u32 bytes = four ? (b + 1) / 2 : b;
            if ((u32)(end - s) < bytes)
                break;
            for (u32 i = 0; i < b; i++)
                PIX(four ? (i & 1 ? s[i / 2] & 15 : s[i / 2] >> 4) : s[i]);
            s += (bytes + 1) & ~1u;
        }
    }
#undef PIX
    (void)key;
    return ICERR_OK;
}

const struct vcodec codec_mrle = {
    FCC('m', 'r', 'l', 'e'), "MRLE", "Microsoft RLE",
    accepts, native_bpp, outputs, decode, NULL, NULL, 0,
};
