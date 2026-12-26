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

/* n pixels of the colours a and b in turn (both the same but for RLE4) */
static inline __attribute__((always_inline)) void run(int bpp, u8 *p, int n, u32 a, u32 b)
{
    if (bpp == 24) {
        for (; n > 0; n -= 2, p += 6) {
            vput(p, 24, 0, a);
            if (n > 1)
                vput(p, 24, 1, b);
        }
        return;
    }
    /* a dword at a time: 4, 2 or 1 pixels */
    u32 v = bpp == 8 ? (a | b << 8) * 0x10001 : bpp == 16 ? a | b << 16 : a, w = bpp == 32 ? b : v;
    int bytes = n * (bpp / 8);
    for (; bytes >= 8; bytes -= 8, p += 8) {
        put32(p, v);
        put32(p + 4, w);
    }
    if (bytes & 4) {
        put32(p, v);
        p += 4;
    }
    if (bpp <= 16 && bytes & 2) {
        *(u16 *)p = (u16)v;
        p += 2;
    }
    if (bpp == 8 && bytes & 1)
        *p = (u8)v;
}

/* the frame, made once for each kind of video and depth of the output */
static inline __attribute__((always_inline)) void frame(int four, int bpp, const struct vout *o, const u8 *s, const u8 *end, u8 *bits)
{
    const int px = bpp / 8, up = o->topdown ? -o->pitch : o->pitch;
    int x = 0, y = 0;                           /* y counts rows from the bottom */
    u8 *row = vrow(o, bits, o->h - 1);
    while (end - s >= 2) {
        int a = s[0], b = s[1];
        s += 2;
        if (a) {
            int n = imin(a, o->w - x);          /* what is inside the picture */
            if (n > 0)
                run(bpp, row + x * px, n, o->pal[four ? b >> 4 : b], o->pal[four ? b & 15 : b]);
            x += a;
        } else if (b > 2) {
            int bytes = four ? (b + 1) / 2 : b, n = imin(b, o->w - x);
            if (end - s < bytes)
                return;
            u8 *p = row + x * px;
            if (bpp == 8 && !four) {
                if (n > 0)
                    memcpy(p, s, (unsigned)n);
            } else
                for (int i = 0; i < n; i++)
                    vput(p, bpp, i, o->pal[four ? i & 1 ? s[i / 2] & 15 : s[i / 2] >> 4 : s[i]]);
            s += (bytes + 1) & ~1;
            x += b;
        } else if (b == 1)
            return;
        else {                                  /* on to another row: 0 the next, 2 by a distance */
            int dy = 1;
            if (b == 0)
                x = 0;
            else if (end - s < 2)
                return;
            else {
                x += s[0];
                dy = s[1];
                s += 2;
            }
            y += dy;
            if (y >= o->h)
                return;
            row += dy * up;
        }
    }
}

static LRESULT decode(struct cinst *ci, const u8 *s, u32 n, u8 *bits, int key)
{
    const struct vout *o = &ci->o;
#define FRAME(bpp) (ci->in.biBitCount == 4 ? frame(1, bpp, o, s, s + n, bits) : frame(0, bpp, o, s, s + n, bits))
    switch (o->bpp) {
    case 8: FRAME(8); break;
    case 16: FRAME(16); break;
    case 24: FRAME(24); break;
    default: FRAME(32); break;
    }
#undef FRAME
    (void)key;
    return ICERR_OK;
}

const struct vcodec codec_mrle = {
    FCC('m', 'r', 'l', 'e'), "MRLE", "Microsoft RLE",
    accepts, native_bpp, outputs, decode, NULL, NULL, 0,
};
