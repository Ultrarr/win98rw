/* The sizes of device-independent bitmaps, for the video DLLs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DIB_H
#define DIB_H
#include "mini.h"

#define FCC(a, b, c, d) ((DWORD)(u8)(a) | (DWORD)(u8)(b) << 8 | (DWORD)(u8)(c) << 16 | (DWORD)(u8)(d) << 24)

/* bytes from one row to the next */
static inline int dib_pitch(int width, int bpp) { return (width * bpp + 31) / 32 * 4; }
/* bytes of the pixels */
static inline DWORD dib_size(const BITMAPINFOHEADER *h)
{
    return (DWORD)dib_pitch(h->biWidth, h->biBitCount) * (DWORD)iabs(h->biHeight);
}
/* entries of four bytes between the header and the pixels: the colours, or the masks of BI_BITFIELDS */
static inline DWORD dib_colours(const BITMAPINFOHEADER *h)
{
    if (h->biBitCount > 8)
        return h->biCompression == BI_BITFIELDS ? 3 : 0;
    DWORD n = h->biClrUsed ? h->biClrUsed : 1u << h->biBitCount;
    return n > 256 ? 256 : n;
}
/* the header of an uncompressed bitmap as large as `like` */
static inline void dib_header(BITMAPINFOHEADER *h, const BITMAPINFOHEADER *like, int bpp)
{
    memset(h, 0, sizeof *h);
    h->biSize = sizeof *h;
    h->biWidth = like->biWidth;
    h->biHeight = iabs(like->biHeight);
    h->biPlanes = 1;
    h->biBitCount = (WORD)bpp;
    h->biCompression = BI_RGB;
    h->biSizeImage = dib_size(h);
}
#endif
