/* GDI32.DLL for win98rw: the printing calls, which find no printers, escapes,
 * RLE compressed DIBs, the gamma ramp and other small calls.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")        /* rarely called: small rather than fast */

/* ------------------------------------------------------ printing: none */

/* No DC is a printer's. The answers for the screen's, a memory one and
 * for no DC at all are Windows 98 SE's (docs/cleanroom/no-printer.md). */
static int no_job(int r, DWORD e)
{
    if (e)
        SetLastError(e);
    return r;
}

EXPORT int WINAPI StartDocA(HDC dc, const DOCINFOA *di)
{
    return no_job(SP_ERROR, dc_get(dc) ? ERROR_INVALID_PARAMETER : 0);
}
EXPORT int WINAPI EndDoc(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI StartPage(HDC dc) { return dc_get(dc) ? SP_ERROR : 0; }
EXPORT int WINAPI EndPage(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI AbortDoc(HDC dc) { return SP_ERROR; }
EXPORT int WINAPI SetAbortProc(HDC dc, ABORTPROC p)
{
    return dc_get(dc) ? 1 : no_job(SP_ERROR, ERROR_INVALID_PARAMETER);
}
EXPORT HDC WINAPI ResetDCA(HDC dc, const DEVMODEA *dm)
{
    const struct gobj *o = obj_get(dc, O_DC);
    if (!o || o->type != O_DC)
        return NULL;
    return dm ? dc : (HDC)1;
}

/* Escapes go to the display driver's Control when one is loaded (the
 * DirectDraw escapes, docs/cleanroom/ddhal.md); otherwise none is known.
 * Those of printers never reach it. `ext`: ExtEscape, which says less often
 * that a code is not supported (-1) and more often that a parameter is bad. */
static int bad_escape(void) { return no_job(SP_ERROR, ERROR_INVALID_PARAMETER); }

/* the codes that Escape itself refuses without a DC */
static int needs_dc(int code)
{
    return code == NEXTBAND || code == GETCOLORTABLE || (code >= GETPHYSPAGESIZE && code <= GETSCALINGFACTOR) ||
           code == PASSTHROUGH || code == POSTSCRIPT_IGNORE || code == BEGIN_PATH || code == BEGIN_PATH + 1;
}

static int escape(HDC h, int code, int n, LPCSTR in, int no, LPSTR out, int ext)
{
    int dc = dc_get(h) != NULL;
    if (code == QUERYESCSUPPORT && !dc && !ext)
        return in && needs_dc(*(const WORD *)in) ? bad_escape() : 0;
    switch (code) {
    case NEWFRAME: case ABORTDOC: case SETABORTPROC: case STARTDOC: case ENDDOC: case SETCOPYCOUNT:
        return SP_ERROR;
    case FLUSHOUTPUT: case DRAFTMODE: case MFCOMMENT: case GETPENWIDTH: case SELECTPAPERSOURCE:
    case DRAWPATTERNRECT: case GETSETPRINTORIENT:
        return ext ? bad_escape() : SP_ERROR;
    case NEXTBAND: case PASSTHROUGH: case POSTSCRIPT_IGNORE: case BEGIN_PATH: case BEGIN_PATH + 1:
        return bad_escape();
    case GETPHYSPAGESIZE: case GETPRINTINGOFFSET: case GETSCALINGFACTOR:
        return dc ? 0 : bad_escape();
    case SETCOLORTABLE: case GETTECHNOLOGY: case SETLINECAP:
        return ext ? (dc ? 0 : bad_escape()) : SP_ERROR;
    }
    if (!dc)
        return ext || needs_dc(code) ? bad_escape() : SP_ERROR;
    int r = drv_on ? drv_escape(code, n, in, no, out) : 0;
    return r || ext || code == GETCOLORTABLE || code == QUERYESCSUPPORT ? r : SP_ERROR;
}
EXPORT int WINAPI ExtEscape(HDC h, int code, int n, LPCSTR in, int no, LPSTR out)
{
    return escape(h, code, n, in, no, out, 1);
}
EXPORT int WINAPI Escape(HDC h, int code, int n, LPCSTR in, void *out) { return escape(h, code, n, in, 0, out, 0); }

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

EXPORT int WINAPI SetArcDirection(HDC h, int dir)
{
    struct dc *d = dc_get(h);
    if (!d || (dir != AD_COUNTERCLOCKWISE && dir != AD_CLOCKWISE)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    MF1(d, MFO_SETARCDIRECTION, dir);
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
/* the extra space goes to the break characters (spaces) of the next
 * text output and extent: extra / breaks each, the rest one unit each to
 * the first ones */
EXPORT BOOL WINAPI SetTextJustification(HDC h, int extra, int breaks)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF2(d, MFO_SETTEXTJUSTIFICATION, extra, breaks);
    d->jextra = breaks > 0 ? lwx(d, extra) : 0;
    d->jbreaks = breaks > 0 ? breaks : 0;
    d->jat = 0;
    return TRUE;
}

/* ------------------------------------------------------ the gamma ramp */

/* Only a hosted driver with DDIGammaRamp has a ramp. Windows 98 SE
 * fails both calls on a driver without gamma support, so the built-in
 * display path, which cannot apply one, fails them too. */
EXPORT BOOL WINAPI GetDeviceGammaRamp(HDC dc, LPVOID r)
{
    struct dc *d = dc_get(dc);
    if (!d || d->s != &screen || !r || !disp_hosted())
        return FALSE;
    return W98RW_DispGamma(FALSE, r);
}

EXPORT BOOL WINAPI SetDeviceGammaRamp(HDC dc, LPVOID r)
{
    struct dc *d = dc_get(dc);
    if (!d || d->s != &screen || !r || !disp_hosted())
        return FALSE;
    return W98RW_DispGamma(TRUE, r);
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
