/* GDI32.DLL for win98rw: polygon regions, region data, and the metafile
 * and printing calls, which find no metafiles and no printers.
 *
 * A polygon region is cut into scan lines: on each line the polygon's
 * edges cross it at some x, and the spans between crossings are inside
 * (every other span for ALTERNATE, a non-zero winding count for WINDING).
 * Lines with the same spans are merged into one band of rectangles.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")        /* rarely called: small rather than fast */

static HRGN rgn_from_rl(const struct rl *l)
{
    HRGN h = CreateRectRgn(0, 0, 0, 0);
    struct gobj *o = h ? obj_get(h, O_RGN) : NULL;
    if (o)
        rl_copy(o->u.rgn, l);
    return h;
}

#define MAXX 64     /* crossings on one scan line */

static int spans(const POINT *pts, const INT *counts, int npoly, int mode, int y, int *xs)
{
    /* crossings of the line through the middle of row y */
    int xc[MAXX], dir[MAXX], n = 0;
    const POINT *p = pts;
    for (int k = 0; k < npoly; k++) {
        int c = counts[k];
        for (int i = 0; i < c; i++) {
            POINT a = p[i], b = p[(i + 1) % c];
            if (a.y == b.y)
                continue;
            int up = a.y < b.y;
            int y0 = up ? a.y : b.y, y1 = up ? b.y : a.y;
            if (y < y0 || y >= y1)
                continue;
            /* x at y + 0.5, rounded */
            int num = (2 * y + 1 - 2 * a.y) * (b.x - a.x);
            int den = 2 * (b.y - a.y);
            int x = a.x + (num + (num >= 0 ? den / 2 : -den / 2)) / den;
            if (n < MAXX) {
                xc[n] = x;
                dir[n] = up ? 1 : -1;
                n++;
            }
        }
        p += c;
    }
    /* sort by x */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && xc[j - 1] > xc[j]; j--) {
            int t = xc[j]; xc[j] = xc[j - 1]; xc[j - 1] = t;
            t = dir[j]; dir[j] = dir[j - 1]; dir[j - 1] = t;
        }
    int m = 0;
    if (mode == WINDING) {
        int w = 0, start = 0;
        for (int i = 0; i < n; i++) {
            int was = w != 0;
            w += dir[i];
            if (!was && w)
                start = xc[i];
            else if (was && !w && xc[i] > start)
                xs[m++] = start, xs[m++] = xc[i];
        }
    } else {
        for (int i = 0; i + 1 < n; i += 2)
            if (xc[i + 1] > xc[i])
                xs[m++] = xc[i], xs[m++] = xc[i + 1];
    }
    return m;
}

EXPORT HRGN WINAPI CreatePolyPolygonRgn(const POINT *pts, const INT *counts, int npoly, int mode)
{
    struct rl l;
    rl_set(&l, NULL);
    if (!pts || !counts || npoly <= 0)
        return rgn_from_rl(&l);
    int total = 0, top = 0x7FFFFFFF, bottom = -0x7FFFFFFF;
    for (int k = 0; k < npoly; k++) {
        if (counts[k] < 2)
            return NULL;
        total += counts[k];
    }
    for (int i = 0; i < total; i++) {
        top = imin(top, pts[i].y);
        bottom = imax(bottom, pts[i].y);
    }
    int prev[MAXX], np = -1, band = top;
    for (int y = top; y <= bottom; y++) {
        int xs[MAXX], n = y < bottom ? spans(pts, counts, npoly, mode, y, xs) : 0;
        if (np >= 0 && (n != np || memcmp(xs, prev, (unsigned)n * sizeof *xs))) {
            /* the band from 'band' to y ends: add its rectangles */
            for (int i = 0; i < np; i += 2) {
                struct rl r;
                RECT rc;
                rc_set(&rc, prev[i], band, prev[i + 1], y);
                rl_set(&r, &rc);
                rl_add(&l, &r);
            }
            np = -1;
        }
        if (np < 0 && n) {
            memcpy(prev, xs, (unsigned)n * sizeof *xs);
            np = n;
            band = y;
        }
    }
    return rgn_from_rl(&l);
}

EXPORT HRGN WINAPI CreatePolygonRgn(const POINT *pts, int n, int mode)
{
    return CreatePolyPolygonRgn(pts, &n, 1, mode);
}

/* RGNDATA: a header and the rectangles */
EXPORT DWORD WINAPI GetRegionData(HRGN h, DWORD size, LPRGNDATA d)
{
    struct gobj *o = obj_get(h, O_RGN);
    if (!o)
        return 0;
    struct rl *l = o->u.rgn;
    DWORD need = sizeof(RGNDATAHEADER) + (DWORD)l->n * sizeof(RECT);
    if (!d)
        return need;
    if (size < need)
        return 0;
    d->rdh.dwSize = sizeof(RGNDATAHEADER);
    d->rdh.iType = RDH_RECTANGLES;
    d->rdh.nCount = (DWORD)l->n;
    d->rdh.nRgnSize = (DWORD)l->n * sizeof(RECT);
    rl_box(l, &d->rdh.rcBound);
    memcpy(d->Buffer, l->r, (unsigned)l->n * sizeof(RECT));
    return need;
}

EXPORT HRGN WINAPI ExtCreateRegion(const XFORM *x, DWORD size, const RGNDATA *d)
{
    if (!d || d->rdh.iType != RDH_RECTANGLES)
        return NULL;
    struct rl l;
    rl_set(&l, NULL);
    const RECT *r = (const RECT *)d->Buffer;
    for (DWORD i = 0; i < d->rdh.nCount; i++) {
        struct rl one;
        rl_set(&one, &r[i]);
        rl_add(&l, &one);
    }
    return rgn_from_rl(&l);
}

/* ----------------------------------------------------- metafiles: none */

EXPORT HDC WINAPI CreateEnhMetaFileA(HDC ref, LPCSTR file, const RECT *r, LPCSTR desc) { return NULL; }
EXPORT HENHMETAFILE WINAPI CloseEnhMetaFile(HDC dc) { return NULL; }
EXPORT BOOL WINAPI DeleteEnhMetaFile(HENHMETAFILE m) { return m != NULL; }
EXPORT HENHMETAFILE WINAPI GetEnhMetaFileA(LPCSTR file) { return NULL; }
EXPORT HENHMETAFILE WINAPI GetEnhMetaFileW(LPCWSTR file) { return NULL; }
EXPORT UINT WINAPI GetEnhMetaFileHeader(HENHMETAFILE m, UINT n, LPENHMETAHEADER h) { return 0; }
EXPORT UINT WINAPI GetEnhMetaFilePaletteEntries(HENHMETAFILE m, UINT n, LPPALETTEENTRY e) { return 0; }
EXPORT UINT WINAPI GetEnhMetaFileBits(HENHMETAFILE m, UINT n, LPBYTE b) { return 0; }
EXPORT HENHMETAFILE WINAPI SetEnhMetaFileBits(UINT n, const BYTE *b) { return NULL; }
EXPORT BOOL WINAPI PlayEnhMetaFile(HDC dc, HENHMETAFILE m, const RECT *r) { return FALSE; }
EXPORT HENHMETAFILE WINAPI CopyEnhMetaFileA(HENHMETAFILE m, LPCSTR file) { return NULL; }
EXPORT UINT WINAPI GetEnhMetaFileDescriptionA(HENHMETAFILE m, UINT n, LPSTR d) { return GDI_ERROR; }
EXPORT HENHMETAFILE WINAPI SetWinMetaFileBits(UINT n, const BYTE *b, HDC ref, const METAFILEPICT *mp) { return NULL; }
EXPORT UINT WINAPI GetWinMetaFileBits(HENHMETAFILE m, UINT n, LPBYTE b, INT mode, HDC ref) { return 0; }
EXPORT HMETAFILE WINAPI GetMetaFileA(LPCSTR file) { return NULL; }
EXPORT UINT WINAPI GetMetaFileBitsEx(HMETAFILE m, UINT n, LPVOID b) { return 0; }
EXPORT HMETAFILE WINAPI SetMetaFileBitsEx(UINT n, const BYTE *b) { return NULL; }
EXPORT BOOL WINAPI DeleteMetaFile(HMETAFILE m) { return m != NULL; }
EXPORT BOOL WINAPI PlayMetaFile(HDC dc, HMETAFILE m) { return FALSE; }
EXPORT HDC WINAPI CreateMetaFileA(LPCSTR file) { return NULL; }
EXPORT HMETAFILE WINAPI CloseMetaFile(HDC dc) { return NULL; }

/* ------------------------------------------------------ printing: none */

EXPORT int WINAPI StartDocA(HDC dc, const DOCINFOA *di) { SetLastError(ERROR_NOT_SUPPORTED); return SP_ERROR; }
EXPORT int WINAPI EndDoc(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI StartPage(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI EndPage(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI AbortDoc(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI SetAbortProc(HDC dc, ABORTPROC p) { return SP_ERROR; }
EXPORT HDC WINAPI ResetDCA(HDC dc, const DEVMODEA *dm) { return NULL; }

/* ------------------------------------------------- RLE compressed DIBs
 * The encoding the SDK documents for BI_RLE8 and BI_RLE4: pairs of a
 * count and a colour (RLE4: two colours taken in turn), or after a zero
 * count an escape: 0 end of line, 1 end of bitmap, 2 a move right and
 * up by the next two bytes, 3 or more that many literal pixels padded
 * to a word. Lines run from the bottom of the picture. Pixels the codes
 * skip are colour 0. */
int rle_expand(struct rle_dib *r, const BITMAPINFO *bmi, const void *bits, UINT usage)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    r->bits = NULL;
    int rle4 = h->biCompression == BI_RLE4;
    int w = h->biWidth, ht = h->biHeight;
    if (w <= 0 || ht <= 0 || !bits || h->biBitCount != (rle4 ? 4 : 8))
        return 0;
    int ncol = h->biClrUsed ? (int)h->biClrUsed : 1 << h->biBitCount;
    if (ncol > 256)
        ncol = 256;
    memcpy(&r->bi.h, h, sizeof r->bi.h);
    memcpy(r->bi.c, bmi->bmiColors, (unsigned)ncol * (usage == DIB_PAL_COLORS ? 2 : 4));
    r->bi.h.biSize = sizeof r->bi.h;
    r->bi.h.biCompression = BI_RGB;
    r->bi.h.biBitCount = 8;
    r->bi.h.biClrUsed = (DWORD)ncol;
    int pitch = (w + 3) & ~3;
    r->bi.h.biSizeImage = (DWORD)(pitch * ht);
    r->bits = mem_alloc((unsigned)(pitch * ht));
    if (!r->bits)
        return 0;
    /* a malformed stream stops at the end of the declared size */
    const u8 *p = bits, *end = h->biSizeImage ? p + h->biSizeImage : p + 4 * pitch * ht + 2;
    int x = 0, y = 0;
#define PUT(v) do { if (x < w && y < ht) r->bits[y * pitch + x] = (u8)(v); x++; } while (0)
    while (p + 1 < end && y < ht) {
        int n = p[0], c = p[1];
        p += 2;
        if (n) {
            for (int i = 0; i < n; i++)
                PUT(rle4 ? ((i & 1) ? c & 15 : c >> 4) : c);
        } else if (c == 0) {
            x = 0;
            y++;
        } else if (c == 1) {
            break;
        } else if (c == 2) {
            if (p + 1 >= end)
                break;
            x += p[0];
            y += p[1];
            p += 2;
        } else {
            int bytes = rle4 ? (c + 1) / 2 : c;
            if (p + bytes > end)
                break;
            for (int i = 0; i < c; i++)
                PUT(rle4 ? ((i & 1) ? p[i / 2] & 15 : p[i / 2] >> 4) : p[i]);
            p += (bytes + 1) & ~1;
        }
    }
#undef PUT
    return 1;
}

void rle_free(struct rle_dib *r)
{
    mem_free(r->bits);
    r->bits = NULL;
}

/* --------------------------------- MFC 4.2's CDC wrappers: not drawn */

EXPORT BOOL WINAPI ArcTo(HDC dc, int l, int t, int r, int b, int x1, int y1, int x2, int y2) { return FALSE; }
EXPORT BOOL WINAPI PolyBezierTo(HDC dc, const POINT *p, DWORD n) { return FALSE; }
EXPORT BOOL WINAPI PolyDraw(HDC dc, const POINT *p, const BYTE *t, int n) { return FALSE; }
EXPORT BOOL WINAPI SelectClipPath(HDC dc, int mode) { return FALSE; }
EXPORT int WINAPI SetArcDirection(HDC h, int dir)
{
    struct dc *d = dc_get(h);
    if (!d || (dir != AD_COUNTERCLOCKWISE && dir != AD_CLOCKWISE)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int o = d->arcdir ? d->arcdir : AD_COUNTERCLOCKWISE;
    d->arcdir = dir;
    return o;
}
EXPORT int WINAPI GetArcDirection(HDC h)
{
    struct dc *d = dc_get(h);
    return d ? (d->arcdir ? d->arcdir : AD_COUNTERCLOCKWISE) : 0;
}
EXPORT BOOL WINAPI SetColorAdjustment(HDC dc, const COLORADJUSTMENT *c) { return TRUE; }
EXPORT BOOL WINAPI SetTextJustification(HDC dc, int extra, int breaks) { return TRUE; }
/* mapping modes are not kept: extents stay 1:1 */
EXPORT BOOL WINAPI ScaleViewportExtEx(HDC dc, int xn, int xd, int yn, int yd, SIZE *o) { if (o) o->cx = o->cy = 1; return TRUE; }
EXPORT BOOL WINAPI ScaleWindowExtEx(HDC dc, int xn, int xd, int yn, int yd, SIZE *o) { if (o) o->cx = o->cy = 1; return TRUE; }
EXPORT HMETAFILE WINAPI CopyMetaFileA(HMETAFILE m, LPCSTR file) { return NULL; }
EXPORT BOOL WINAPI EnumMetaFile(HDC dc, HMETAFILE m, MFENUMPROC p, LPARAM lp) { return FALSE; }
EXPORT BOOL WINAPI PlayMetaFileRecord(HDC dc, LPHANDLETABLE t, LPMETARECORD r, UINT n) { return FALSE; }

/* ------------------------------------------------------ the gamma ramp */

/* Kept for the screen, not applied: our display drivers have no gamma
 * hardware path (our choice; DirectDraw's gamma control does put the
 * ramp into the DAC on an 8 bpp screen). Starts as the identity. */
static WORD gamma[3][256];
static int gamma_set;

EXPORT BOOL WINAPI GetDeviceGammaRamp(HDC dc, LPVOID r)
{
    WORD *o = r;
    if (!dc || !o)
        return FALSE;
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 256; i++)
            o[c * 256 + i] = gamma_set ? gamma[c][i] : (WORD)(i * 0x101);
    return TRUE;
}

EXPORT BOOL WINAPI SetDeviceGammaRamp(HDC dc, LPVOID r)
{
    const WORD *s = r;
    if (!dc || !s)
        return FALSE;
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 256; i++)
            gamma[c][i] = s[c * 256 + i];
    gamma_set = 1;
    return TRUE;
}

/* Bounds accumulation: never on here, so the bounds are always empty;
 * GetBoundsRect answers DCB_RESET (an empty rectangle), SetBoundsRect
 * the state before (reset, disabled). Half-Life's HL.EXE imports them. */
EXPORT UINT WINAPI GetBoundsRect(HDC dc, LPRECT r, UINT flags)
{
    if (!dc || !r)
        return 0;
    r->left = r->top = r->right = r->bottom = 0;
    return DCB_RESET;
}

EXPORT UINT WINAPI SetBoundsRect(HDC dc, const RECT *r, UINT flags)
{
    return dc ? DCB_RESET | DCB_DISABLE : 0;
}
