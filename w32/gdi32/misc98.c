/* GDI32.DLL for win98rw: Windows 98 calls that programs of the time
 * import and we did not have (tools/apigap.py lists what is still
 * missing): character sets, character placement, float widths, regions
 * and object enumeration, LineDDA, PolyTextOut and small DC calls.
 * Written from the Win32 SDK reference; the miter limit, DrawEscape and
 * GetCharWidthW measured with tools/apiprobe (group "gdi").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* ------------------------------------------------------ character sets
 * The charset, ANSI code page and font signature bit of each Windows 98
 * character set, as the SDK's FONTSIGNATURE and TranslateCharsetInfo
 * describe them. */
static const struct { BYTE cs; UINT cp; int bit; } csets[] = {
    { ANSI_CHARSET, 1252, 0 }, { EASTEUROPE_CHARSET, 1250, 1 }, { RUSSIAN_CHARSET, 1251, 2 },
    { GREEK_CHARSET, 1253, 3 }, { TURKISH_CHARSET, 1254, 4 }, { HEBREW_CHARSET, 1255, 5 },
    { ARABIC_CHARSET, 1256, 6 }, { BALTIC_CHARSET, 1257, 7 }, { VIETNAMESE_CHARSET, 1258, 8 },
    { THAI_CHARSET, 874, 16 }, { SHIFTJIS_CHARSET, 932, 17 }, { GB2312_CHARSET, 936, 18 },
    { HANGEUL_CHARSET, 949, 19 }, { CHINESEBIG5_CHARSET, 950, 20 }, { JOHAB_CHARSET, 1361, 21 },
    { SYMBOL_CHARSET, CP_SYMBOL, 31 },
};
#define NCSETS (int)(sizeof csets / sizeof csets[0])

static void fill_csi(LPCHARSETINFO ci, int i)
{
    ci->ciCharset = csets[i].cs;
    ci->ciACP = csets[i].cp;
    memset(&ci->fs, 0, sizeof ci->fs);
    ci->fs.fsCsb[0] = 1u << csets[i].bit;
}

EXPORT BOOL WINAPI TranslateCharsetInfo(DWORD *src, LPCHARSETINFO ci, DWORD flags)
{
    if (!ci)
        return FALSE;
    for (int i = 0; i < NCSETS; i++) {
        int hit = 0;
        switch (flags) {
        case TCI_SRCCHARSET: hit = (DWORD)(UINT_PTR)src == csets[i].cs; break;
        case TCI_SRCCODEPAGE: hit = (DWORD)(UINT_PTR)src == csets[i].cp; break;
        case TCI_SRCFONTSIG: hit = src && (src[0] & (1u << csets[i].bit)); break;
        default: return FALSE;
        }
        if (hit) {
            fill_csi(ci, i);
            return TRUE;
        }
    }
    return FALSE;
}

EXPORT int WINAPI GetTextCharsetInfo(HDC h, LPFONTSIGNATURE fs, DWORD flags)
{
    (void)flags;
    int cs = GetTextCharset(h);
    if (fs) {
        memset(fs, 0, sizeof *fs);
        for (int i = 0; i < NCSETS; i++)
            if (csets[i].cs == cs)
                fs->fsCsb[0] = 1u << csets[i].bit;
    }
    return cs;
}

/* -------------------------------------------------- Windows 9x leftovers */

/* Windows 9x: hands a GDI object to another process (so it outlives
 * its maker). Our objects belong to no process: nothing to do. */
EXPORT BOOL WINAPI SetObjectOwner(HGDIOBJ h, HANDLE owner) { (void)owner; return GetObjectType(h) != 0; }
/* Windows 9x: display drivers' "magic colours" (20 reserved entries at
 * 8 bpp). Ours keep the static colours where they are. */
EXPORT BOOL WINAPI SetMagicColors(HDC h, COLORREF c, UINT i) { (void)c; (void)i; return dc_get(h) != NULL; }
EXPORT DWORD WINAPI GdiGetBatchLimit(void) { return 1; }   /* calls are not batched */
EXPORT BOOL WINAPI GdiComment(HDC h, UINT n, const BYTE *p)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (MF_IS_WMF(d)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    MF(d, mf_comment(d, n, p));
    return TRUE;
}
/* nothing draws in the background, so there is nothing to cancel */
EXPORT BOOL WINAPI CancelDC(HDC h) { return dc_get(h) != NULL; }

/* our fonts are not filtered by aspect ratio (SetMapperFlags): 0, 0 */
EXPORT BOOL WINAPI GetAspectRatioFilterEx(HDC h, LPSIZE s)
{
    if (!dc_get(h))
        return FALSE;
    if (s)
        s->cx = s->cy = 0;
    return TRUE;
}

EXPORT BOOL WINAPI FixBrushOrgEx(HDC h, int x, int y, LPPOINT old)
{
    return SetBrushOrgEx(h, x, y, old);
}

/* Windows 98 has only the compatible graphics mode: GM_ADVANCED (world
 * transforms) is refused there too */
EXPORT int WINAPI GetGraphicsMode(HDC h) { return dc_get(h) ? GM_COMPATIBLE : 0; }
EXPORT int WINAPI SetGraphicsMode(HDC h, int m)
{
    if (!dc_get(h) || m != GM_COMPATIBLE) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return GM_COMPATIBLE;
}

EXPORT BOOL WINAPI GetColorAdjustment(HDC h, LPCOLORADJUSTMENT c)
{
    if (!dc_get(h) || !c)
        return FALSE;
    memset(c, 0, sizeof *c);
    c->caSize = sizeof *c;
    c->caIlluminantIndex = ILLUMINANT_DEVICE_DEFAULT;
    c->caRedGamma = c->caGreenGamma = c->caBlueGamma = 10000;
    c->caReferenceBlack = REFERENCE_BLACK_MIN;
    c->caReferenceWhite = REFERENCE_WHITE_MAX;
    return TRUE;
}

#undef GetGlyphOutline
EXPORT DWORD WINAPI GetGlyphOutline(HDC h, UINT c, UINT f, LPGLYPHMETRICS gm, DWORD n, LPVOID b, const MAT2 *m)
{
    return GetGlyphOutlineA(h, c, f, gm, n, b, m);
}

/* How much longer than the pen's width the point of a mitred corner may be
 * (WidenPath and StrokePath, widen.c). Below 1: refused, without an error;
 * an enhanced metafile gets a record all the same. A Windows metafile
 * knows no limit. */
EXPORT BOOL WINAPI SetMiterLimit(HDC h, FLOAT limit, PFLOAT old)
{
    struct dc *d = dc_get(h);
    if (!d || mf_is_wmf(d))
        return FALSE;
    int bits;
    memcpy(&bits, &limit, sizeof bits);
    MF1(d, MFO_SETMITERLIMIT, bits);
    if (!(limit >= 1))
        return FALSE;
    if (old)
        *old = d->miter;
    d->miter = limit;
    return TRUE;
}
EXPORT BOOL WINAPI GetMiterLimit(HDC h, PFLOAT limit)
{
    struct dc *d = dc_get(h);
    if (!d || mf_is_wmf(d))
        return FALSE;
    if (limit)
        *limit = d->miter;
    return TRUE;
}

/* no display driver has escapes that draw */
EXPORT int WINAPI DrawEscape(HDC h, int code, int n, LPCSTR in) { return dc_get(h) ? 0 : -1; }

/* ----------------------------------------------------- character widths */

/* the widths of the ANSI characters that these are; unlike the other wide
 * calls for widths this one works on Windows 98 */
EXPORT BOOL WINAPI GetCharWidthW(HDC h, UINT a, UINT b, LPINT w)
{
    if (!w || b < a)
        return FALSE;
    for (UINT c = a; c <= b; c++) {
        WCHAR u = (WCHAR)c;
        char s[4] = "";
        WideCharToMultiByte(CP_ACP, 0, &u, 1, s, sizeof s, NULL, NULL);
        if (!GetCharWidthA(h, (u8)s[0], (u8)s[0], &w[c - a]))
            return FALSE;
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetCharWidthFloatA(HDC h, UINT a, UINT b, PFLOAT out)
{
    if (!out || b < a)
        return FALSE;
    for (UINT c = a; c <= b; c++) {
        INT w;
        if (!GetCharWidthA(h, c, c, &w))
            return FALSE;
        out[c - a] = (FLOAT)w;
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetCharABCWidthsFloatA(HDC h, UINT a, UINT b, LPABCFLOAT out)
{
    if (!out || b < a)
        return FALSE;
    for (UINT c = a; c <= b; c++) {
        ABC w;
        if (!GetCharABCWidthsA(h, c, c, &w)) {
            INT cw;
            if (!GetCharWidthA(h, c, c, &cw))
                return FALSE;
            w.abcA = 0;
            w.abcB = (UINT)cw;
            w.abcC = 0;
        }
        out[c - a].abcfA = (FLOAT)w.abcA;
        out[c - a].abcfB = (FLOAT)w.abcB;
        out[c - a].abcfC = (FLOAT)w.abcC;
    }
    return TRUE;
}

/* GetCharacterPlacementA for left-to-right single-byte text, as Windows
 * 98 does it for such scripts: the string as it is, widths and positions
 * from the font, GCP_MAXEXTENT stopping where the next character would
 * pass nMaxExtent. Returns the extent (height in the high word). */
EXPORT DWORD WINAPI GetCharacterPlacementA(HDC h, LPCSTR s, int n, int maxext, LPGCP_RESULTSA r, DWORD flags)
{
    SIZE sz;
    if (!s || n < 0 || !GetTextExtentPoint32A(h, "", 0, &sz))
        return 0;
    int x = 0, k = 0;
    if (r && r->nGlyphs < (UINT)n)
        n = (int)r->nGlyphs;
    for (; k < n; k++) {
        INT w;
        if (!GetCharWidthA(h, (u8)s[k], (u8)s[k], &w))
            return 0;
        if ((flags & GCP_MAXEXTENT) && maxext >= 0 && x + w > maxext)
            break;
        if (r) {
            if (r->lpDx)
                r->lpDx[k] = w;
            if (r->lpCaretPos)
                r->lpCaretPos[k] = x;
            if (r->lpOrder)
                r->lpOrder[k] = (UINT)k;
            if (r->lpClass)
                r->lpClass[k] = GCPCLASS_LATIN;
            if (r->lpGlyphs)
                r->lpGlyphs[k] = (WCHAR)(u8)s[k];
        }
        x += w;
    }
    if (r) {
        if (r->lpOutString) {
            memcpy(r->lpOutString, s, (unsigned)k);
            if (k < (int)r->nGlyphs)
                r->lpOutString[k] = 0;
        }
        r->nGlyphs = (UINT)k;
        r->nMaxFit = k;
    }
    GetTextExtentPoint32A(h, s, k, &sz);
    return (DWORD)(sz.cx & 0xFFFF) | (DWORD)sz.cy << 16;
}

EXPORT_TURN BOOL WINAPI PolyTextOutA(HDC h, const POLYTEXTA *t, int n)
{
    GDI_TURN;
    for (int i = 0; i < n; i++)
        if (!ExtTextOutA(h, t[i].x, t[i].y, t[i].uiFlags, &t[i].rcl, t[i].lpstr, t[i].n, t[i].pdx))
            return FALSE;
    return TRUE;
}

/* ------------------------------------------------------------ objects */

/* EnumObjects: the pens and brushes a DC can make, as LOGPEN / LOGBRUSH:
 * the solid ones in each of its basic colours, the hatched brushes and
 * the pen styles, as a display driver lists them. */
EXPORT int WINAPI EnumObjects(HDC h, int type, GOBJENUMPROC fn, LPARAM lp)
{
    static const COLORREF col[16] = {
        0x000000, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000, 0xC0C0C0,
        0x808080, 0x0000FF, 0x00FF00, 0x00FFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF };
    int r = 0;
    if (!dc_get(h) || !fn || (type != OBJ_PEN && type != OBJ_BRUSH)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (type == OBJ_PEN) {
        for (int s = PS_SOLID; s <= PS_DASHDOTDOT; s++)
            for (int c = 0; c < 16; c++) {
                LOGPEN p = { (UINT)s, { 1, 0 }, col[c] };
                if (!(r = fn(&p, lp)))
                    return 0;
            }
        return r;
    }
    for (int c = 0; c < 16; c++) {
        LOGBRUSH b = { BS_SOLID, col[c], 0 };
        if (!(r = fn(&b, lp)))
            return 0;
    }
    for (int hs = HS_HORIZONTAL; hs <= HS_DIAGCROSS; hs++)
        for (int c = 0; c < 16; c++) {
            LOGBRUSH b = { BS_HATCHED, col[c], (ULONG_PTR)hs };
            if (!(r = fn(&b, lp)))
                return 0;
        }
    return r;
}

/* the points of a line from (x1,y1) up to, not including, (x2,y2), as
 * LineTo draws them (Bresenham) */
EXPORT BOOL WINAPI LineDDA(int x1, int y1, int x2, int y2, LINEDDAPROC fn, LPARAM lp)
{
    if (!fn)
        return FALSE;
    int dx = iabs(x2 - x1), dy = iabs(y2 - y1);
    int sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
    int err = (dx > dy ? dx : -dy) / 2;
    while (x1 != x2 || y1 != y2) {
        fn(x1, y1, lp);
        int e = err;
        if (e > -dx) { err -= dy; x1 += sx; }
        if (e < dy) { err += dx; y1 += sy; }
    }
    return TRUE;
}
