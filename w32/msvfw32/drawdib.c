/* DrawDib: drawing device-independent bitmaps, compressed ones included,
 * as the Video for Windows SDK documents it. DrawDibBegin finds a
 * decompressor and an output format suited to the screen (8 bits per
 * pixel on a palette screen: the video's own palette for palettized
 * video, the decompressor's dither palette for true colour); DrawDibDraw
 * decompresses into a buffer it keeps (inter frames build on it) and
 * draws with StretchDIBits. StretchDIB is the plain stretching copy
 * DrawDib exports.
 * Our choices: halftoning, DDF_BUFFER and DDF_ANIMATE change nothing; a
 * frame drawn with DDF_HURRYUP is decompressed but not drawn.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

#define DD_MAGIC 0x31424444u    /* 'DDB1' */

struct dd {
    DWORD magic;
    int begun;
    HIC hic;
    struct { BITMAPINFOHEADER h; RGBQUAD pal[256]; } src, out;
    u8 *buf;
    int dxd, dyd, dxs, dys;
    UINT flags;
    HPALETTE pal, user_pal;
    int drawn;
};

static struct dd *dd_get(HDRAWDIB h)
{
    struct dd *d = (struct dd *)h;
    return d && d->magic == DD_MAGIC ? d : NULL;
}

int screen_bpp(HDC dc)
{
    HDC s = dc ? dc : GetDC(NULL);
    int b = GetDeviceCaps(s, BITSPIXEL) * GetDeviceCaps(s, PLANES);
    if (!dc)
        ReleaseDC(NULL, s);
    return b;
}

EXPORT BOOL WINAPI DrawDibInit(void) { return TRUE; }

EXPORT HDRAWDIB WINAPI DrawDibOpen(void)
{
    struct dd *d = mem_alloc(sizeof *d);
    if (d)
        d->magic = DD_MAGIC;
    return (HDRAWDIB)d;
}

EXPORT BOOL WINAPI DrawDibEnd(HDRAWDIB h)
{
    struct dd *d = dd_get(h);
    if (!d)
        return FALSE;
    if (d->hic) {
        ICDecompressEnd(d->hic);
        ICClose(d->hic);
        d->hic = NULL;
    }
    mem_free(d->buf);
    d->buf = NULL;
    if (d->pal)
        DeleteObject(d->pal);
    d->pal = NULL;
    d->begun = 0;
    return TRUE;
}

EXPORT BOOL WINAPI DrawDibClose(HDRAWDIB h)
{
    struct dd *d = dd_get(h);
    if (!d)
        return FALSE;
    DrawDibEnd(h);
    d->magic = 0;
    mem_free(d);
    return TRUE;
}

static void make_palette(struct dd *d)
{
    if (d->pal)
        DeleteObject(d->pal);
    d->pal = NULL;
    if (d->out.h.biBitCount != 8)
        return;
    struct { WORD v, n; PALETTEENTRY e[256]; } lp;
    DWORD n = dib_colours(&d->out.h);
    lp.v = 0x300;
    lp.n = (WORD)n;
    for (DWORD i = 0; i < n; i++) {
        lp.e[i].peRed = d->out.pal[i].rgbRed;
        lp.e[i].peGreen = d->out.pal[i].rgbGreen;
        lp.e[i].peBlue = d->out.pal[i].rgbBlue;
        lp.e[i].peFlags = 0;
    }
    d->pal = CreatePalette((LOGPALETTE *)&lp);
}

/* Whether a 16-bit pixel of dc is 5-6-5: the decompressor can make that as
 * well, and GDI then only copies. Seen from a green one in a bitmap of its
 * kind. */
static int is_565(HDC dc)
{
    WORD green = 0;
    HDC s = dc ? dc : GetDC(NULL), m = CreateCompatibleDC(s);
    HBITMAP b = CreateCompatibleBitmap(s, 1, 1);
    if (m && b) {
        HGDIOBJ old = SelectObject(m, b);
        SetPixel(m, 0, 0, RGB(0, 255, 0));
        SelectObject(m, old);
        GetBitmapBits(b, sizeof green, &green);
    }
    if (b)
        DeleteObject(b);
    if (m)
        DeleteDC(m);
    if (!dc)
        ReleaseDC(NULL, s);
    return green == 0x7E0;
}

/* pick the decompressor's output for this screen */
static int choose_output(struct dd *d, HDC dc)
{
    static const DWORD rgb565[3] = { 0xF800, 0x7E0, 0x1F };
    const int sbpp = screen_bpp(dc);
    BITMAPINFOHEADER *o = &d->out.h;
    if (ICDecompressGetFormat(d->hic, &d->src.h, o) != ICERR_OK)
        return 0;
    int native = o->biBitCount;
    int want[3] = { sbpp == 15 ? 16 : sbpp, native, 24 };
    if (sbpp <= 8)                              /* a palette screen: 8 bits if the codec can */
        want[0] = 8;
    for (int i = 0; i < 3; i++) {
        int b = want[i];
        if (b != 8 && b != 16 && b != 24 && b != 32)
            continue;
        if (ICDecompressGetFormat(d->hic, &d->src.h, o) != ICERR_OK)
            return 0;
        if (o->biBitCount != b) {
            o->biBitCount = (WORD)b;
            o->biCompression = BI_RGB;
            o->biClrUsed = 0;
            if (b == 8 && ICDecompressGetPalette(d->hic, &d->src.h, o) != ICERR_OK)
                continue;
        }
        o->biSizeImage = dib_size(o);
        if (b == 16 && o->biCompression == BI_RGB && is_565(dc)) {
            o->biCompression = BI_BITFIELDS;
            memcpy(d->out.pal, rgb565, sizeof rgb565);
            if (ICDecompressQuery(d->hic, &d->src.h, o) == ICERR_OK)
                return 1;
            o->biCompression = BI_RGB;
        }
        if (ICDecompressQuery(d->hic, &d->src.h, o) == ICERR_OK)
            return 1;
    }
    return 0;
}

EXPORT BOOL WINAPI DrawDibBegin(HDRAWDIB h, HDC dc, int dxd, int dyd, LPBITMAPINFOHEADER bi, int dxs, int dys, UINT flags)
{
    struct dd *d = dd_get(h);
    if (!d || !bi || bi->biSize < sizeof(BITMAPINFOHEADER))
        return FALSE;
    DrawDibEnd(h);
    memset(&d->src, 0, sizeof d->src);
    memcpy(&d->src.h, bi, sizeof d->src.h);
    d->src.h.biSize = sizeof d->src.h;
    memcpy(d->src.pal, (const u8 *)bi + bi->biSize, dib_colours(bi) * 4);
    d->dxd = dxd; d->dyd = dyd; d->dxs = dxs; d->dys = dys;
    d->flags = flags;
    d->drawn = 0;
    if (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS) {
        d->out = d->src;
    } else {
        d->hic = ICLocate(FCC_VIDC, 0, &d->src.h, NULL, ICMODE_FASTDECOMPRESS);
        if (!d->hic || !choose_output(d, dc) ||
            ICDecompressBegin(d->hic, &d->src.h, &d->out.h) != ICERR_OK ||
            !(d->buf = mem_alloc(d->out.h.biSizeImage))) {
            DrawDibEnd(h);
            return FALSE;
        }
    }
    make_palette(d);
    d->begun = 1;
    return TRUE;
}

static int same(const struct dd *d, const BITMAPINFOHEADER *bi)
{
    return d->begun && bi->biWidth == d->src.h.biWidth && bi->biHeight == d->src.h.biHeight &&
           bi->biCompression == d->src.h.biCompression && bi->biBitCount == d->src.h.biBitCount;
}

EXPORT UINT WINAPI DrawDibRealize(HDRAWDIB h, HDC dc, BOOL bg)
{
    struct dd *d = dd_get(h);
    HPALETTE p = d ? (d->user_pal ? d->user_pal : d->pal) : NULL;
    if (!p || !dc)
        return 0;
    SelectPalette(dc, p, bg);
    return RealizePalette(dc);
}

EXPORT BOOL WINAPI DrawDibDraw(HDRAWDIB h, HDC dc, int xd, int yd, int dxd, int dyd, LPBITMAPINFOHEADER bi,
                               LPVOID bits, int xs, int ys, int dxs, int dys, UINT flags)
{
    struct dd *d = dd_get(h);
    if (!d)
        return FALSE;
    if (flags & DDF_UPDATE) {
        if (!d->begun || (!d->buf && !bits))
            return FALSE;
        bi = &d->src.h;
    } else if (!bi)
        return FALSE;
    if (!same(d, bi) && !DrawDibBegin(h, dc, dxd, dyd, bi, dxs, dys, flags))
        return FALSE;
    int w = d->src.h.biWidth, ht = iabs(d->src.h.biHeight);
    if (dxs < 0) dxs = w;
    if (dys < 0) dys = ht;
    if (dxd < 0) dxd = dxs;
    if (dyd < 0) dyd = dys;
    const void *pix = bits;
    if (d->hic && !(flags & DDF_UPDATE)) {
        BITMAPINFOHEADER in = *bi;
        if (!in.biSizeImage)
            in.biSizeImage = d->src.h.biSizeImage;
        DWORD r = ICDecompress(d->hic, (flags & DDF_NOTKEYFRAME ? ICDECOMPRESS_NOTKEYFRAME : 0) |
                                       (flags & DDF_HURRYUP ? ICDECOMPRESS_HURRYUP : 0),
                               &in, bits, &d->out.h, d->buf);
        if ((LONG)r < 0)
            return FALSE;
        if (r == ICERR_DONTDRAW)
            return TRUE;
        d->drawn = 1;
    }
    if (d->hic)
        pix = d->buf;
    if (flags & (DDF_PREROLL | DDF_DONTDRAW | DDF_HURRYUP) || !pix)
        return TRUE;
    HPALETTE p = d->user_pal ? d->user_pal : d->pal, old = NULL;
    if (p && screen_bpp(dc) <= 8) {
        old = SelectPalette(dc, p, (flags & DDF_BACKGROUNDPAL) != 0);
        RealizePalette(dc);
    }
    if (dxd == dxs && dyd == dys)
        SetDIBitsToDevice(dc, xd, yd, (DWORD)dxs, (DWORD)dys, xs, ht - ys - dys, 0, (UINT)ht, pix,
                          (const BITMAPINFO *)&d->out, DIB_RGB_COLORS);
    else
        StretchDIBits(dc, xd, yd, dxd, dyd, xs, ht - ys - dys, dxs, dys, pix, (const BITMAPINFO *)&d->out,
                      DIB_RGB_COLORS, SRCCOPY);
    if (old)
        SelectPalette(dc, old, TRUE);
    return TRUE;
}

EXPORT LPVOID WINAPI DrawDibGetBuffer(HDRAWDIB h, LPBITMAPINFOHEADER bi, DWORD size, DWORD flags)
{
    struct dd *d = dd_get(h);
    if (!d || !d->begun)
        return NULL;
    if (bi)
        memcpy(bi, &d->out, size < sizeof d->out ? size : sizeof d->out);
    return d->buf;
}

EXPORT UINT WINAPI DrawDibError(HDRAWDIB h) { return 0; }

EXPORT HPALETTE WINAPI DrawDibGetPalette(HDRAWDIB h)
{
    struct dd *d = dd_get(h);
    return d ? (d->user_pal ? d->user_pal : d->pal) : NULL;
}

EXPORT BOOL WINAPI DrawDibSetPalette(HDRAWDIB h, HPALETTE p)
{
    struct dd *d = dd_get(h);
    if (!d)
        return FALSE;
    d->user_pal = p;
    return TRUE;
}

EXPORT BOOL WINAPI DrawDibChangePalette(HDRAWDIB h, int start, int n, LPPALETTEENTRY e)
{
    struct dd *d = dd_get(h);
    if (!d || !e || start < 0 || start + n > 256)
        return FALSE;
    for (int i = 0; i < n; i++) {
        RGBQUAD q = { e[i].peBlue, e[i].peGreen, e[i].peRed, 0 };
        d->src.pal[start + i] = q;
        if (d->out.h.biBitCount <= 8 && (!d->hic || dib_colours(&d->src.h)))
            d->out.pal[start + i] = q;
    }
    if (d->hic && dib_colours(&d->src.h))           /* the decompressor maps the colours itself */
        ICDecompressBegin(d->hic, &d->src.h, &d->out.h);
    make_palette(d);
    return TRUE;
}

EXPORT BOOL WINAPI DrawDibStart(HDRAWDIB h, DWORD rate) { return dd_get(h) != NULL; }
EXPORT BOOL WINAPI DrawDibStop(HDRAWDIB h) { return dd_get(h) != NULL; }

EXPORT BOOL WINAPI DrawDibTime(HDRAWDIB h, LPDRAWDIBTIME t)
{
    if (!dd_get(h) || !t)
        return FALSE;
    memset(t, 0, sizeof *t);
    return TRUE;
}

/* what DrawDib can do with such a bitmap on this screen: draw it, and
 * stretch it at any ratio (PD_CAN_DRAW_DIB ... PD_STRETCHDIB_1_N_OK) */
EXPORT LRESULT WINAPI DrawDibProfileDisplay(LPBITMAPINFOHEADER bi) { return 0x1F; }

/* copy (and stretch, by repeating or dropping pixels) a rectangle of an
 * uncompressed DIB into another of the same bit count */
EXPORT void WINAPI StretchDIB(LPBITMAPINFOHEADER bd, LPVOID dst, int xd, int yd, int dxd, int dyd,
                              LPBITMAPINFOHEADER bs, LPVOID src, int xs, int ys, int dxs, int dys)
{
    if (!bd || !bs || !dst || !src || bd->biBitCount != bs->biBitCount || bd->biBitCount < 8 || dxd <= 0 || dyd <= 0)
        return;
    int px = bd->biBitCount / 8;
    int pd = dib_pitch(bd->biWidth, bd->biBitCount), ps = dib_pitch(bs->biWidth, bs->biBitCount);
    for (int y = 0; y < dyd; y++) {
        u8 *o = (u8 *)dst + (yd + y) * pd + xd * px;
        const u8 *i = (const u8 *)src + (ys + y * dys / dyd) * ps + xs * px;
        if (dxd == dxs)
            memcpy(o, i, (unsigned)(dxd * px));
        else
            for (int x = 0; x < dxd; x++)
                memcpy(o + x * px, i + (x * dxs / dxd) * px, (unsigned)px);
    }
}
