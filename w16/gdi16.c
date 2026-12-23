/* The built-in Win16 GDI module: the drawing calls that 16-bit drivers'
 * configuration pages and helper programs make, handed to our GDI32
 * with 16-bit handles (api16.h), 16-bit structures (RECT16, POINT16,
 * LOGFONT16, TEXTMETRIC16, BITMAP16, LOGPEN16, LOGBRUSH16) made into the
 * 32-bit ones and back, and the old functions that return a point as
 * x | y << 16. Death and Resurrection give the screen to a program and
 * take it back. Specification: docs/cleanroom/win16-thunks.md, section 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"

#define DC(f, o) ((HDC)h32(A(f, o)))
#define OBJ(f, o) ((HGDIOBJ)h32(A(f, o)))

static u32 pack(const POINT *p) { return (u16)p->x | (u32)(u16)p->y << 16; }
static u32 packs(const SIZE *s) { return (u16)s->cx | (u32)(u16)s->cy << 16; }

static u32 GetDeviceCaps16(struct w16frame *f) { return (u16)G(int, GetDeviceCaps, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 GetStockObject16(struct w16frame *f) { return h16((u32)G(HGDIOBJ, GetStockObject, (int), S(f, 0))); }

/* Death(hdc): GDI stops drawing on the screen, which is the program's
 * until Resurrection(hdc, ...) gives it back: GDI32 sets the desktop's
 * mode and palette again and USER32 repaints everything */
static u32 Death16(struct w16frame *f)
{
    (void)f;
    if (w16_trace)
        w16_log("Death");
    return (u32)CALL("GDI32.DLL", BOOL, W98RW_GdiDeath, (BOOL), TRUE);
}

static u32 Resurrection16(struct w16frame *f)
{
    (void)f;
    if (w16_trace)
        w16_log("Resurrection");
    return (u32)CALL("GDI32.DLL", BOOL, W98RW_GdiDeath, (BOOL), FALSE);
}

/* ------------------------------------------------------ DC attributes */

static u32 SetBkColor16(struct w16frame *f) { return G(COLORREF, SetBkColor, (HDC, COLORREF), DC(f, 4), D(f, 0)); }
static u32 SetTextColor16(struct w16frame *f) { return G(COLORREF, SetTextColor, (HDC, COLORREF), DC(f, 4), D(f, 0)); }
static u32 GetBkColor16(struct w16frame *f) { return G(COLORREF, GetBkColor, (HDC), DC(f, 0)); }
static u32 GetTextColor16(struct w16frame *f) { return G(COLORREF, GetTextColor, (HDC), DC(f, 0)); }
static u32 SetBkMode16(struct w16frame *f) { return (u16)G(int, SetBkMode, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 SetMapMode16(struct w16frame *f) { return (u16)G(int, SetMapMode, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 GetMapMode16(struct w16frame *f) { return (u16)G(int, GetMapMode, (HDC), DC(f, 0)); }
static u32 SetStretchBltMode16(struct w16frame *f) { return (u16)G(int, SetStretchBltMode, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 SaveDC16(struct w16frame *f) { return (u16)G(int, SaveDC, (HDC), DC(f, 0)); }
static u32 RestoreDC16(struct w16frame *f) { return (u16)G(BOOL, RestoreDC, (HDC, int), DC(f, 2), S(f, 0)); }

/* the coordinate setters of Windows 3.0 return the old value packed */
#define XY(name, fn)                                                                \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        POINT p = { 0, 0 };                                                          \
        G(BOOL, fn, (HDC, int, int, LPPOINT), DC(f, 4), S(f, 2), S(f, 0), &p);       \
        return pack(&p);                                                             \
    }
#define XYS(name, fn)                                                               \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        SIZE s = { 0, 0 };                                                           \
        G(BOOL, fn, (HDC, int, int, LPSIZE), DC(f, 4), S(f, 2), S(f, 0), &s);        \
        return packs(&s);                                                            \
    }
XY(SetWindowOrg16, SetWindowOrgEx)
XY(SetViewportOrg16, SetViewportOrgEx)
XY(OffsetWindowOrg16, OffsetWindowOrgEx)
XY(OffsetViewportOrg16, OffsetViewportOrgEx)
XY(MoveTo16, MoveToEx)
XYS(SetWindowExt16, SetWindowExtEx)
XYS(SetViewportExt16, SetViewportExtEx)

#define SCALE(name, fn)                                                             \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        SIZE s = { 0, 0 };                                                           \
        G(BOOL, fn, (HDC, int, int, int, int, LPSIZE), DC(f, 8), S(f, 6), S(f, 4),   \
          S(f, 2), S(f, 0), &s);                                                     \
        return packs(&s);                                                            \
    }
SCALE(ScaleWindowExt16, ScaleWindowExtEx)
SCALE(ScaleViewportExt16, ScaleViewportExtEx)

#define GETP(name, fn)                                                              \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        POINT p = { 0, 0 };                                                          \
        G(BOOL, fn, (HDC, LPPOINT), DC(f, 0), &p);                                   \
        return pack(&p);                                                             \
    }
#define GETS(name, fn)                                                              \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        SIZE s = { 0, 0 };                                                           \
        G(BOOL, fn, (HDC, LPSIZE), DC(f, 0), &s);                                    \
        return packs(&s);                                                            \
    }
GETP(GetWindowOrg16, GetWindowOrgEx)
GETP(GetViewportOrg16, GetViewportOrgEx)
GETP(GetCurrentPosition16, GetCurrentPositionEx)
GETP(GetDCOrg16, GetDCOrgEx)
GETS(GetWindowExt16, GetWindowExtEx)
GETS(GetViewportExt16, GetViewportExtEx)

static u32 MoveToEx16(struct w16frame *f)      /* (hdc, x, y, POINT16 FAR *old) */
{
    POINT p;
    BOOL ok = G(BOOL, MoveToEx, (HDC, int, int, LPPOINT), DC(f, 8), S(f, 6), S(f, 4), &p);
    s16 *o = (s16 *)P(f, 0);
    if (o) {
        o[0] = (s16)p.x;
        o[1] = (s16)p.y;
    }
    return (u16)ok;
}

/* (hdc, POINT16 FAR *, count) */
static u32 map_points(struct w16frame *f, int to_logical)
{
    s16 *o = (s16 *)P(f, 2);
    int n = S(f, 0);
    if (!o || n <= 0)
        return 0;
    for (int i = 0; i < n; i++) {
        POINT p = { o[2 * i], o[2 * i + 1] };
        BOOL ok = to_logical ? G(BOOL, DPtoLP, (HDC, LPPOINT, int), DC(f, 6), &p, 1)
                             : G(BOOL, LPtoDP, (HDC, LPPOINT, int), DC(f, 6), &p, 1);
        if (!ok)
            return 0;
        o[2 * i] = (s16)p.x;
        o[2 * i + 1] = (s16)p.y;
    }
    return 1;
}
static u32 DPtoLP16(struct w16frame *f) { return map_points(f, 1); }
static u32 LPtoDP16(struct w16frame *f) { return map_points(f, 0); }

/* ------------------------------------------------------------ drawing */

static u32 LineTo16(struct w16frame *f) { return (u16)G(BOOL, LineTo, (HDC, int, int), DC(f, 4), S(f, 2), S(f, 0)); }

#define BOX(name, fn)                                                               \
    static u32 name(struct w16frame *f)                                              \
    {                                                                                \
        return (u16)G(BOOL, fn, (HDC, int, int, int, int), DC(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0)); \
    }
BOX(Rectangle16, Rectangle)
BOX(Ellipse16, Ellipse)
static u32 IntersectClipRect16(struct w16frame *f)
{
    return (u16)G(int, IntersectClipRect, (HDC, int, int, int, int), DC(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
}
static u32 ExcludeClipRect16(struct w16frame *f)
{
    return (u16)G(int, ExcludeClipRect, (HDC, int, int, int, int), DC(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
}

static u32 GetPixel16(struct w16frame *f) { return G(COLORREF, GetPixel, (HDC, int, int), DC(f, 4), S(f, 2), S(f, 0)); }
static u32 SetPixel16(struct w16frame *f)
{
    return G(COLORREF, SetPixel, (HDC, int, int, COLORREF), DC(f, 8), S(f, 6), S(f, 4), D(f, 0));
}

static u32 PtVisible16(struct w16frame *f) { return (u16)G(BOOL, PtVisible, (HDC, int, int), DC(f, 4), S(f, 2), S(f, 0)); }
static u32 RectVisible16(struct w16frame *f)
{
    RECT r;
    void *o = P(f, 0);
    if (!o)
        return 0;
    rect_from16(o, &r);
    return (u16)G(BOOL, RectVisible, (HDC, const RECT *), DC(f, 4), &r);
}

static u32 GetClipBox16(struct w16frame *f)
{
    RECT r = { 0, 0, 0, 0 };
    int k = G(int, GetClipBox, (HDC, LPRECT), DC(f, 4), &r);
    void *o = P(f, 0);
    if (o)
        rect_to16(&r, o);
    return (u16)k;
}

static u32 BitBlt16(struct w16frame *f)    /* (dst, x, y, cx, cy, src, xs, ys, rop) */
{
    return (u16)G(BOOL, BitBlt, (HDC, int, int, int, int, HDC, int, int, DWORD), DC(f, 18), S(f, 16), S(f, 14),
                  S(f, 12), S(f, 10), DC(f, 8), S(f, 6), S(f, 4), D(f, 0));
}

static u32 StretchBlt16(struct w16frame *f)
{
    return (u16)G(BOOL, StretchBlt, (HDC, int, int, int, int, HDC, int, int, int, int, DWORD), DC(f, 22), S(f, 20),
                  S(f, 18), S(f, 16), S(f, 14), DC(f, 12), S(f, 10), S(f, 8), S(f, 6), S(f, 4), D(f, 0));
}

static u32 PatBlt16(struct w16frame *f)    /* (hdc, x, y, cx, cy, rop) */
{
    return (u16)G(BOOL, PatBlt, (HDC, int, int, int, int, DWORD), DC(f, 12), S(f, 10), S(f, 8), S(f, 6), S(f, 4),
                  D(f, 0));
}

static u32 FillRgn16(struct w16frame *f)
{
    return (u16)G(BOOL, FillRgn, (HDC, HRGN, HBRUSH), DC(f, 4), (HRGN)OBJ(f, 2), (HBRUSH)OBJ(f, 0));
}

/* (hdc, POINT16 FAR *, count) */
static u32 poly(struct w16frame *f, int line)
{
    const s16 *o = (const s16 *)P(f, 2);
    int n = A(f, 0);
    if (!o || n <= 0)
        return 0;
    POINT *p = mem_alloc((u32)n * sizeof *p);
    if (!p)
        return 0;
    for (int i = 0; i < n; i++) {
        p[i].x = o[2 * i];
        p[i].y = o[2 * i + 1];
    }
    BOOL ok = line ? G(BOOL, Polyline, (HDC, const POINT *, int), DC(f, 6), p, n)
                   : G(BOOL, Polygon, (HDC, const POINT *, int), DC(f, 6), p, n);
    mem_free(p);
    return (u16)ok;
}
static u32 Polygon16(struct w16frame *f) { return poly(f, 0); }
static u32 Polyline16(struct w16frame *f) { return poly(f, 1); }

/* --------------------------------------------------------------- text */

static u32 TextOut16(struct w16frame *f)   /* (hdc, x, y, string, count) */
{
    return (u16)G(BOOL, TextOutA, (HDC, int, int, LPCSTR, int), DC(f, 10), S(f, 8), S(f, 6), P(f, 2), S(f, 0));
}

/* ExtTextOut(hdc, x, y, options, RECT16 FAR *, string, count, INT16 FAR *dx) */
static u32 ExtTextOut16(struct w16frame *f)
{
    RECT r;
    void *ro = P(f, 10);
    if (ro)
        rect_from16(ro, &r);
    int n = A(f, 4);
    const s16 *dx16 = (const s16 *)P(f, 0);
    int *dx = 0;
    if (dx16 && n > 0 && (dx = mem_alloc((u32)n * sizeof *dx)))
        for (int i = 0; i < n; i++)
            dx[i] = dx16[i];
    BOOL ok = G(BOOL, ExtTextOutA, (HDC, int, int, UINT, const RECT *, LPCSTR, UINT, const INT *), DC(f, 20),
                S(f, 18), S(f, 16), A(f, 14), ro ? &r : NULL, P(f, 6), (UINT)n, dx);
    if (dx)
        mem_free(dx);
    return (u16)ok;
}

static u32 GetTextExtent16(struct w16frame *f)     /* (hdc, string, count): cx | cy << 16 */
{
    SIZE s = { 0, 0 };
    const char *t = P(f, 2);
    if (t)
        G(BOOL, GetTextExtentPoint32A, (HDC, LPCSTR, int, LPSIZE), DC(f, 6), t, S(f, 0), &s);
    return packs(&s);
}

static u32 GetTextFace16(struct w16frame *f)       /* (hdc, size, buffer) */
{
    char *b = P(f, 0);
    return b ? (u16)G(int, GetTextFaceA, (HDC, int, LPSTR), DC(f, 6), S(f, 4), b) : 0;
}

/* TEXTMETRIC16 (Windows 3.1 SDK): eight INTs (height .. weight), nine
 * BYTEs (italic .. charset), then overhang and the digitized aspects */
static void tm_to16(const TEXTMETRICA *t, u8 *o)
{
    s16 *w = (s16 *)o;
    w[0] = (s16)t->tmHeight; w[1] = (s16)t->tmAscent; w[2] = (s16)t->tmDescent;
    w[3] = (s16)t->tmInternalLeading; w[4] = (s16)t->tmExternalLeading; w[5] = (s16)t->tmAveCharWidth;
    w[6] = (s16)t->tmMaxCharWidth; w[7] = (s16)t->tmWeight;
    o[16] = t->tmItalic; o[17] = t->tmUnderlined; o[18] = t->tmStruckOut; o[19] = (u8)t->tmFirstChar;
    o[20] = (u8)t->tmLastChar; o[21] = (u8)t->tmDefaultChar; o[22] = (u8)t->tmBreakChar;
    o[23] = t->tmPitchAndFamily; o[24] = t->tmCharSet;
    *(s16 *)(o + 25) = (s16)t->tmOverhang;
    *(s16 *)(o + 27) = (s16)t->tmDigitizedAspectX;
    *(s16 *)(o + 29) = (s16)t->tmDigitizedAspectY;
}

static u32 GetTextMetrics16(struct w16frame *f)    /* (hdc, TEXTMETRIC16 FAR *) */
{
    TEXTMETRICA t;
    u8 *o = (u8 *)P(f, 0);
    if (!o || !G(BOOL, GetTextMetricsA, (HDC, LPTEXTMETRICA), DC(f, 4), &t))
        return 0;
    tm_to16(&t, o);
    return 1;
}

/* ------------------------------------------------------------ objects */

static u32 SelectObject16(struct w16frame *f) { return h16((u32)G(HGDIOBJ, SelectObject, (HDC, HGDIOBJ), DC(f, 2), OBJ(f, 0))); }

static u32 DeleteObject16(struct w16frame *f)
{
    HGDIOBJ o = OBJ(f, 0);
    BOOL ok = G(BOOL, DeleteObject, (HGDIOBJ), o);
    if (ok)
        h16_drop((u32)o);
    return (u16)ok;
}

static u32 DeleteDC16(struct w16frame *f)
{
    HDC d = DC(f, 0);
    BOOL ok = G(BOOL, DeleteDC, (HDC), d);
    if (ok)
        h16_drop((u32)d);
    return (u16)ok;
}

static u32 CreateCompatibleDC16(struct w16frame *f) { return h16((u32)G(HDC, CreateCompatibleDC, (HDC), DC(f, 0))); }

static u32 CreateDC16(struct w16frame *f)  /* (driver, device, output, DEVMODE FAR *) */
{
    return h16((u32)G(HDC, CreateDCA, (LPCSTR, LPCSTR, LPCSTR, const DEVMODEA *), P(f, 12), P(f, 8), P(f, 4), NULL));
}

static u32 CreateCompatibleBitmap16(struct w16frame *f)
{
    return h16((u32)G(HBITMAP, CreateCompatibleBitmap, (HDC, int, int), DC(f, 4), S(f, 2), S(f, 0)));
}

static u32 CreateBitmap16(struct w16frame *f)  /* (cx, cy, planes, bpp, bits): rows WORD-aligned in both */
{
    return h16((u32)G(HBITMAP, CreateBitmap, (int, int, UINT, UINT, const void *), S(f, 10), S(f, 8), A(f, 6),
                      A(f, 4), P(f, 0)));
}

/* CreateDIBitmap(hdc, header, init, bits, info, usage): the structures
 * are the same in Win16 and Win32; the bits of a huge block are one run
 * of linear memory here */
static u32 CreateDIBitmap16(struct w16frame *f)
{
    return h16((u32)G(HBITMAP, CreateDIBitmap, (HDC, const BITMAPINFOHEADER *, DWORD, const void *, const BITMAPINFO *, UINT),
                      DC(f, 18), (const BITMAPINFOHEADER *)P(f, 14), D(f, 10), P(f, 6), (const BITMAPINFO *)P(f, 2),
                      A(f, 0)));
}

static u32 CreateSolidBrush16(struct w16frame *f) { return h16((u32)G(HBRUSH, CreateSolidBrush, (COLORREF), D(f, 0))); }
static u32 CreateHatchBrush16(struct w16frame *f)
{
    return h16((u32)G(HBRUSH, CreateHatchBrush, (int, COLORREF), S(f, 4), D(f, 0)));
}
static u32 CreatePatternBrush16(struct w16frame *f)
{
    return h16((u32)G(HBRUSH, CreatePatternBrush, (HBITMAP), (HBITMAP)OBJ(f, 0)));
}
static u32 CreatePen16(struct w16frame *f)     /* (style, width, color) */
{
    return h16((u32)G(HPEN, CreatePen, (int, int, COLORREF), S(f, 6), S(f, 4), D(f, 0)));
}

/* LOGBRUSH16: style, color, hatch (a word) */
static u32 CreateBrushIndirect16(struct w16frame *f)
{
    const u8 *o = (const u8 *)P(f, 0);
    if (!o)
        return 0;
    LOGBRUSH b = { *(const u16 *)o, *(const u32 *)(o + 2), (ULONG_PTR)*(const s16 *)(o + 6) };
    if (b.lbStyle == BS_PATTERN)
        b.lbHatch = h32((u16)b.lbHatch);
    return h16((u32)G(HBRUSH, CreateBrushIndirect, (const LOGBRUSH *), &b));
}

/* LOGPEN16: style, width (POINT16), color */
static u32 CreatePenIndirect16(struct w16frame *f)
{
    const u8 *o = (const u8 *)P(f, 0);
    if (!o)
        return 0;
    LOGPEN p = { *(const u16 *)o, { *(const s16 *)(o + 2), *(const s16 *)(o + 4) }, *(const u32 *)(o + 6) };
    return h16((u32)G(HPEN, CreatePenIndirect, (const LOGPEN *), &p));
}

/* LOGFONT16: five INTs (height .. weight), eight BYTEs, a 32-byte face */
static void lf_from16(const u8 *o, LOGFONTA *l)
{
    memset(l, 0, sizeof *l);
    const s16 *w = (const s16 *)o;
    l->lfHeight = w[0]; l->lfWidth = w[1]; l->lfEscapement = w[2]; l->lfOrientation = w[3]; l->lfWeight = w[4];
    l->lfItalic = o[10]; l->lfUnderline = o[11]; l->lfStrikeOut = o[12]; l->lfCharSet = o[13];
    l->lfOutPrecision = o[14]; l->lfClipPrecision = o[15]; l->lfQuality = o[16]; l->lfPitchAndFamily = o[17];
    memcpy(l->lfFaceName, o + 18, 32);
    l->lfFaceName[31] = 0;
}

static void lf_to16(const LOGFONTA *l, u8 *o)
{
    s16 *w = (s16 *)o;
    w[0] = (s16)l->lfHeight; w[1] = (s16)l->lfWidth; w[2] = (s16)l->lfEscapement;
    w[3] = (s16)l->lfOrientation; w[4] = (s16)l->lfWeight;
    o[10] = l->lfItalic; o[11] = l->lfUnderline; o[12] = l->lfStrikeOut; o[13] = l->lfCharSet;
    o[14] = l->lfOutPrecision; o[15] = l->lfClipPrecision; o[16] = l->lfQuality; o[17] = l->lfPitchAndFamily;
    memcpy(o + 18, l->lfFaceName, 32);
}

/* EnumFonts and EnumFontFamilies(hdc, face, proc, lParam): the procedure
 * gets far pointers to a LOGFONT and a TEXTMETRIC (EnumFontFamilies: with
 * the names of the ENUMLOGFONT after the LOGFONT), the type and lParam */
struct enumf16 { segptr proc; u32 lp; int family; };
static int CALLBACK enumf_thunk(const LOGFONTA *l, const TEXTMETRICA *t, DWORD type, LPARAM lp)
{
    struct enumf16 *e = (struct enumf16 *)lp;
    static const u8 zero[256];
    u16 sel = w16_gcopy(zero, sizeof zero);
    if (!sel)
        return 0;
    u8 *o = w16_lin(SEGPTR(sel, 0));
    lf_to16(l, o);
    if (e->family) {
        const ENUMLOGFONTA *x = (const ENUMLOGFONTA *)l;
        memcpy(o + 50, x->elfFullName, LF_FULLFACESIZE);
        memcpy(o + 50 + LF_FULLFACESIZE, x->elfStyle, LF_FACESIZE);
    }
    tm_to16(t, o + 160);
    u16 a[7] = { sel, 0, sel, 160, (u16)type, (u16)(e->lp >> 16), (u16)e->lp };
    int r = (s16)w16_call(e->proc, NULL, a, 7);
    w16_gfree(sel);
    return r;
}

static u32 enum_fonts16(struct w16frame *f, int family)
{
    struct enumf16 e = { D(f, 4), D(f, 0), family };
    if (!e.proc)
        return 0;
    if (family)
        return (u16)G(int, EnumFontFamiliesA, (HDC, LPCSTR, FONTENUMPROCA, LPARAM), DC(f, 12), P(f, 8),
                      (FONTENUMPROCA)enumf_thunk, (LPARAM)&e);
    return (u16)G(int, EnumFontsA, (HDC, LPCSTR, FONTENUMPROCA, LPARAM), DC(f, 12), P(f, 8), (FONTENUMPROCA)enumf_thunk,
                  (LPARAM)&e);
}
static u32 EnumFonts16(struct w16frame *f) { return enum_fonts16(f, 0); }
static u32 EnumFontFamilies16(struct w16frame *f) { return enum_fonts16(f, 1); }

static u32 CreateFontIndirect16(struct w16frame *f)
{
    const u8 *o = (const u8 *)P(f, 0);
    if (!o)
        return 0;
    LOGFONTA l;
    lf_from16(o, &l);
    return h16((u32)G(HFONT, CreateFontIndirectA, (const LOGFONTA *), &l));
}

static u32 CreatePalette16(struct w16frame *f)     /* LOGPALETTE: the same layout */
{
    return h16((u32)G(HPALETTE, CreatePalette, (const LOGPALETTE *), (const LOGPALETTE *)P(f, 0)));
}

static u32 CreateRectRgn16(struct w16frame *f)
{
    return h16((u32)G(HRGN, CreateRectRgn, (int, int, int, int), S(f, 6), S(f, 4), S(f, 2), S(f, 0)));
}

static u32 CreateRectRgnIndirect16(struct w16frame *f)
{
    const s16 *r = (const s16 *)P(f, 0);
    return r ? h16((u32)G(HRGN, CreateRectRgn, (int, int, int, int), r[0], r[1], r[2], r[3])) : 0;
}

static u32 CreateEllipticRgn16(struct w16frame *f)
{
    return h16((u32)G(HRGN, CreateEllipticRgn, (int, int, int, int), S(f, 6), S(f, 4), S(f, 2), S(f, 0)));
}

static u32 CombineRgn16(struct w16frame *f)    /* (dst, a, b, mode) */
{
    return (u16)G(int, CombineRgn, (HRGN, HRGN, HRGN, int), (HRGN)OBJ(f, 6), (HRGN)OBJ(f, 4), (HRGN)OBJ(f, 2), S(f, 0));
}

static u32 SelectClipRgn16(struct w16frame *f)
{
    return (u16)G(int, SelectClipRgn, (HDC, HRGN), DC(f, 2), (HRGN)OBJ(f, 0));
}

/* GetObject(object, size, buffer): the 16-bit form of what GDI32 gives */
static u32 GetObject16(struct w16frame *f)
{
    HGDIOBJ h = OBJ(f, 6);
    int n = S(f, 4);
    u8 *o = (u8 *)P(f, 0);
    u8 t[64];
    union { BITMAP b; LOGPEN p; LOGBRUSH br; LOGFONTA l; WORD pal; } u;
    int got = G(int, GetObjectA, (HGDIOBJ, int, LPVOID), h, sizeof u, &u);
    if (!got)
        return 0;
    int len;
    switch (G(DWORD, GetObjectType, (HGDIOBJ), h)) {
    case OBJ_BITMAP:                    /* BITMAP16: type, cx, cy, width bytes, planes, bpp, bits */
        *(s16 *)t = (s16)u.b.bmType; *(s16 *)(t + 2) = (s16)u.b.bmWidth; *(s16 *)(t + 4) = (s16)u.b.bmHeight;
        *(s16 *)(t + 6) = (s16)u.b.bmWidthBytes; t[8] = (u8)u.b.bmPlanes; t[9] = (u8)u.b.bmBitsPixel;
        *(u32 *)(t + 10) = 0;
        len = 14;
        break;
    case OBJ_PEN:
        *(u16 *)t = (u16)u.p.lopnStyle; *(s16 *)(t + 2) = (s16)u.p.lopnWidth.x; *(s16 *)(t + 4) = (s16)u.p.lopnWidth.y;
        *(u32 *)(t + 6) = u.p.lopnColor;
        len = 10;
        break;
    case OBJ_BRUSH:
        *(u16 *)t = (u16)u.br.lbStyle; *(u32 *)(t + 2) = u.br.lbColor; *(s16 *)(t + 6) = (s16)u.br.lbHatch;
        len = 8;
        break;
    case OBJ_FONT:
        lf_to16(&u.l, t);
        len = 50;
        break;
    case OBJ_PAL:
        *(u16 *)t = u.pal;
        len = 2;
        break;
    default:
        return 0;
    }
    if (!o)
        return (u16)len;
    if (n > len)
        n = len;
    memcpy(o, t, (u32)n);
    return (u16)n;
}

/* Escape(hdc, escape, count, input, output): a private escape can
 * supply two far pointers and a zero count. Control has no lengths. */
static u32 Escape16(struct w16frame *f)
{
    int r = G(int, W98RW_GdiEscape16, (int, u32, u32), A(f, 10), D(f, 4), D(f, 0));
    if (w16_trace)                  /* the code and result, for driver traces */
        w16_log("Escape(%x, count %x, %x, %x) -> %x", A(f, 10), A(f, 8), D(f, 4), D(f, 0), r & 0xFFFF);
    return (u16)r;
}


/* ------------------------------------------------ more of GDI (installers) */

#define HO(f, o) ((HGDIOBJ)h32(A(f, o)))

static u32 GetTextExtentPoint16(struct w16frame *f)    /* (hdc, string, count, SIZE16 *) */
{
    SIZE s = { 0, 0 };
    const char *t = P(f, 6);
    s16 *o = (s16 *)P(f, 0);
    BOOL r = t && G(BOOL, GetTextExtentPoint32A, (HDC, LPCSTR, int, LPSIZE), DC(f, 10), t, S(f, 4), &s);
    if (o) {
        o[0] = (s16)s.cx;
        o[1] = (s16)s.cy;
    }
    return (u16)r;
}

static u32 UnrealizeObject16(struct w16frame *f) { return (u16)G(BOOL, UnrealizeObject, (HGDIOBJ), HO(f, 0)); }

static u32 IsGDIObject16(struct w16frame *f)
{
    return (u16)G(DWORD, GetObjectType, (HGDIOBJ), HO(f, 0));
}

/* (hdc, start, count, PALETTEENTRY *): the same layout */
static u32 GetSystemPaletteEntries16(struct w16frame *f)
{
    return (u16)G(UINT, GetSystemPaletteEntries, (HDC, UINT, UINT, LPPALETTEENTRY), DC(f, 8), A(f, 6), A(f, 4),
                  (LPPALETTEENTRY)P(f, 0));
}

static u32 GetPaletteEntries16(struct w16frame *f)     /* (hpal, start, count, entries) */
{
    return (u16)G(UINT, GetPaletteEntries, (HPALETTE, UINT, UINT, LPPALETTEENTRY), (HPALETTE)HO(f, 8), A(f, 6),
                  A(f, 4), (LPPALETTEENTRY)P(f, 0));
}

static u32 SetPaletteEntries16(struct w16frame *f)
{
    return (u16)G(UINT, SetPaletteEntries, (HPALETTE, UINT, UINT, const PALETTEENTRY *), (HPALETTE)HO(f, 8),
                  A(f, 6), A(f, 4), (const PALETTEENTRY *)P(f, 0));
}

static u32 AnimatePalette16(struct w16frame *f)
{
    G(BOOL, AnimatePalette, (HPALETTE, UINT, UINT, const PALETTEENTRY *), (HPALETTE)HO(f, 8), A(f, 6), A(f, 4),
      (const PALETTEENTRY *)P(f, 0));
    return 0;
}

static u32 GetNearestPaletteIndex16(struct w16frame *f)    /* (hpal, color) */
{
    return (u16)G(UINT, GetNearestPaletteIndex, (HPALETTE, COLORREF), (HPALETTE)HO(f, 4), D(f, 0));
}

static u32 GetNearestColor16(struct w16frame *f) { return G(COLORREF, GetNearestColor, (HDC, COLORREF), DC(f, 4), D(f, 0)); }

/* CreateFont: the BYTE arguments are words on the 16-bit stack */
static u32 CreateFont16(struct w16frame *f)
{
    LOGFONTA l;
    const char *face = P(f, 0);
    memset(&l, 0, sizeof l);
    l.lfHeight = S(f, 28);
    l.lfWidth = S(f, 26);
    l.lfEscapement = S(f, 24);
    l.lfOrientation = S(f, 22);
    l.lfWeight = S(f, 20);
    l.lfItalic = (BYTE)A(f, 18);
    l.lfUnderline = (BYTE)A(f, 16);
    l.lfStrikeOut = (BYTE)A(f, 14);
    l.lfCharSet = (BYTE)A(f, 12);
    l.lfOutPrecision = (BYTE)A(f, 10);
    l.lfClipPrecision = (BYTE)A(f, 8);
    l.lfQuality = (BYTE)A(f, 6);
    l.lfPitchAndFamily = (BYTE)A(f, 4);
    if (face)
        lstrcpynA(l.lfFaceName, face, LF_FACESIZE);
    return h16((u32)G(HFONT, CreateFontIndirectA, (const LOGFONTA *), &l));
}

/* MulDiv(a, b, c): rounded; -32768 when c is 0 or the result does not fit */
static u32 MulDiv16(struct w16frame *f)
{
    int c = S(f, 0);
    if (!c)
        return 0x8000;
    int v = S(f, 4) * S(f, 2);
    int av = v < 0 ? -v : v, ac = c < 0 ? -c : c;
    int q = (av + ac / 2) / ac;             /* rounded half away from zero */
    if ((v < 0) != (c < 0))
        q = -q;
    return q > 32767 || q < -32767 ? 0x8000 : (u16)(s16)q;
}

static u32 GetStretchBltMode16(struct w16frame *f) { return (u16)G(int, GetStretchBltMode, (HDC), DC(f, 0)); }
static u32 GetBkMode16(struct w16frame *f) { return (u16)G(int, GetBkMode, (HDC), DC(f, 0)); }
static u32 GetTextAlign16(struct w16frame *f) { return (u16)G(UINT, GetTextAlign, (HDC), DC(f, 0)); }
static u32 SetTextAlign16(struct w16frame *f) { return (u16)G(UINT, SetTextAlign, (HDC, UINT), DC(f, 2), A(f, 0)); }
static u32 GetROP216(struct w16frame *f) { return (u16)G(int, GetROP2, (HDC), DC(f, 0)); }
static u32 SetROP216(struct w16frame *f) { return (u16)G(int, SetROP2, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 GetPolyFillMode16(struct w16frame *f) { return (u16)G(int, GetPolyFillMode, (HDC), DC(f, 0)); }
static u32 SetPolyFillMode16(struct w16frame *f) { return (u16)G(int, SetPolyFillMode, (HDC, int), DC(f, 2), S(f, 0)); }
static u32 GetTextCharacterExtra16(struct w16frame *f) { return (u16)G(int, GetTextCharacterExtra, (HDC), DC(f, 0)); }
static u32 SetTextCharacterExtra16(struct w16frame *f)
{
    return (u16)G(int, SetTextCharacterExtra, (HDC, int), DC(f, 2), S(f, 0));
}

/* (hdc, xd, yd, wd, hd, xs, ys, ws, hs, bits, BITMAPINFO *, usage, rop) */
static u32 StretchDIBits16(struct w16frame *f)
{
    return (u16)G(int, StretchDIBits, (HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD),
                  DC(f, 30), S(f, 28), S(f, 26), S(f, 24), S(f, 22), S(f, 20), S(f, 18), S(f, 16), S(f, 14),
                  P(f, 10), (const BITMAPINFO *)P(f, 6), A(f, 4), D(f, 0));
}

/* (hdc, xd, yd, cx, cy, xs, ys, start, lines, bits, BITMAPINFO *, usage) */
static u32 SetDIBitsToDevice16(struct w16frame *f)
{
    return (u16)G(int, SetDIBitsToDevice, (HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *, const BITMAPINFO *, UINT),
                  DC(f, 26), S(f, 24), S(f, 22), A(f, 20), A(f, 18), S(f, 16), S(f, 14), A(f, 12), A(f, 10),
                  P(f, 6), (const BITMAPINFO *)P(f, 2), A(f, 0));
}

/* (hdc, bitmap, start, lines, bits, BITMAPINFO *, usage) */
static u32 GetDIBits16(struct w16frame *f)
{
    return (u16)G(int, GetDIBits, (HDC, HBITMAP, UINT, UINT, LPVOID, LPBITMAPINFO, UINT), DC(f, 16),
                  (HBITMAP)HO(f, 14), A(f, 12), A(f, 10), P(f, 6), (LPBITMAPINFO)P(f, 2), A(f, 0));
}

static u32 SetDIBits16(struct w16frame *f)
{
    return (u16)G(int, SetDIBits, (HDC, HBITMAP, UINT, UINT, const void *, const BITMAPINFO *, UINT), DC(f, 16),
                  (HBITMAP)HO(f, 14), A(f, 12), A(f, 10), P(f, 6), (const BITMAPINFO *)P(f, 2), A(f, 0));
}

static u32 GetBitmapBits16(struct w16frame *f)     /* (bitmap, count, bits) */
{
    return (u32)G(LONG, GetBitmapBits, (HBITMAP, LONG, LPVOID), (HBITMAP)HO(f, 8), (LONG)D(f, 4), P(f, 0));
}

static u32 SetBitmapBits16(struct w16frame *f)
{
    return (u32)G(LONG, SetBitmapBits, (HBITMAP, DWORD, const void *), (HBITMAP)HO(f, 8), D(f, 4), P(f, 0));
}

/* regions */
static u32 SetRectRgn16(struct w16frame *f)        /* (rgn, l, t, r, b) */
{
    G(BOOL, SetRectRgn, (HRGN, int, int, int, int), (HRGN)HO(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
    return 0;
}

static u32 GetRgnBox16(struct w16frame *f)         /* (rgn, RECT16 *) */
{
    RECT r = { 0, 0, 0, 0 };
    int k = G(int, GetRgnBox, (HRGN, LPRECT), (HRGN)HO(f, 4), &r);
    void *o = P(f, 0);
    if (o)
        rect_to16(&r, o);
    return (u16)k;
}

static u32 OffsetRgn16(struct w16frame *f) { return (u16)G(int, OffsetRgn, (HRGN, int, int), (HRGN)HO(f, 4), S(f, 2), S(f, 0)); }
static u32 PtInRegion16(struct w16frame *f) { return (u16)G(BOOL, PtInRegion, (HRGN, int, int), (HRGN)HO(f, 4), S(f, 2), S(f, 0)); }
static u32 EqualRgn16(struct w16frame *f) { return (u16)G(BOOL, EqualRgn, (HRGN, HRGN), (HRGN)HO(f, 2), (HRGN)HO(f, 0)); }
static u32 PaintRgn16(struct w16frame *f) { return (u16)G(BOOL, PaintRgn, (HDC, HRGN), DC(f, 2), (HRGN)HO(f, 0)); }
static u32 InvertRgn16(struct w16frame *f) { return (u16)G(BOOL, InvertRgn, (HDC, HRGN), DC(f, 2), (HRGN)HO(f, 0)); }
static u32 FrameRgn16(struct w16frame *f)          /* (hdc, rgn, brush, w, h) */
{
    return (u16)G(BOOL, FrameRgn, (HDC, HRGN, HBRUSH, int, int), DC(f, 8), (HRGN)HO(f, 6), (HBRUSH)HO(f, 4), S(f, 2),
                  S(f, 0));
}

/* curves: (hdc, l, t, r, b, x1, y1, x2, y2) */
static u32 Arc16(struct w16frame *f)
{
    return (u16)G(BOOL, Arc, (HDC, int, int, int, int, int, int, int, int), DC(f, 16), S(f, 14), S(f, 12), S(f, 10),
                  S(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
}
static u32 Pie16(struct w16frame *f)
{
    return (u16)G(BOOL, Pie, (HDC, int, int, int, int, int, int, int, int), DC(f, 16), S(f, 14), S(f, 12), S(f, 10),
                  S(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
}
static u32 Chord16(struct w16frame *f)
{
    return (u16)G(BOOL, Chord, (HDC, int, int, int, int, int, int, int, int), DC(f, 16), S(f, 14), S(f, 12), S(f, 10),
                  S(f, 8), S(f, 6), S(f, 4), S(f, 2), S(f, 0));
}
static u32 RoundRect16(struct w16frame *f)         /* (hdc, l, t, r, b, w, h) */
{
    return (u16)G(BOOL, RoundRect, (HDC, int, int, int, int, int, int), DC(f, 12), S(f, 10), S(f, 8), S(f, 6),
                  S(f, 4), S(f, 2), S(f, 0));
}
static u32 FloodFill16(struct w16frame *f)         /* (hdc, x, y, color) */
{
    return (u16)G(BOOL, FloodFill, (HDC, int, int, COLORREF), DC(f, 8), S(f, 6), S(f, 4), D(f, 0));
}
static u32 ExtFloodFill16(struct w16frame *f)      /* (hdc, x, y, color, type) */
{
    return (u16)G(BOOL, ExtFloodFill, (HDC, int, int, COLORREF, UINT), DC(f, 10), S(f, 8), S(f, 6), D(f, 2), A(f, 0));
}

/* GetCharWidth(hdc, first, last, INT16 *) */
static u32 GetCharWidth16(struct w16frame *f)
{
    u16 first = A(f, 6), last = A(f, 4);
    s16 *o = (s16 *)P(f, 0);
    INT w[256];
    if (!o || last < first || last - first >= 256)
        return 0;
    if (!G(BOOL, GetCharWidthA, (HDC, UINT, UINT, LPINT), DC(f, 8), first, last, w))
        return 0;
    for (u32 i = 0; i <= (u32)(last - first); i++)
        o[i] = (s16)w[i];
    return 1;
}

static const struct w16entry gdi_e[] = {
    { 471, 12, "GetTextExtentPoint", GetTextExtentPoint16, 0 },
    { 150, 2, "UnrealizeObject", UnrealizeObject16, 0 },
    { 462, 2, "IsGDIObject", IsGDIObject16, 0 },
    { 375, 10, "GetSystemPaletteEntries", GetSystemPaletteEntries16, 0 },
    { 363, 10, "GetPaletteEntries", GetPaletteEntries16, 0 },
    { 364, 10, "SetPaletteEntries", SetPaletteEntries16, 0 },
    { 367, 10, "AnimatePalette", AnimatePalette16, 0 },
    { 370, 6, "GetNearestPaletteIndex", GetNearestPaletteIndex16, 0 },
    { 154, 6, "GetNearestColor", GetNearestColor16, 0 },
    { 56, 30, "CreateFont", CreateFont16, 0 },
    { 128, 6, "MulDiv", MulDiv16, 0 },
    { 88, 2, "GetStretchBltMode", GetStretchBltMode16, 0 },
    { 76, 2, "GetBkMode", GetBkMode16, 0 },
    { 345, 2, "GetTextAlign", GetTextAlign16, 0 },
    { 346, 4, "SetTextAlign", SetTextAlign16, 0 },
    { 85, 2, "GetROP2", GetROP216, 0 },
    { 4, 4, "SetROP2", SetROP216, 0 },
    { 84, 2, "GetPolyFillMode", GetPolyFillMode16, 0 },
    { 6, 4, "SetPolyFillMode", SetPolyFillMode16, 0 },
    { 89, 2, "GetTextCharacterExtra", GetTextCharacterExtra16, 0 },
    { 8, 4, "SetTextCharacterExtra", SetTextCharacterExtra16, 0 },
    { 439, 32, "StretchDIBits", StretchDIBits16, 0 },
    { 443, 28, "SetDIBitsToDevice", SetDIBitsToDevice16, 0 },
    { 441, 18, "GetDIBits", GetDIBits16, 0 },
    { 440, 18, "SetDIBits", SetDIBits16, 0 },
    { 74, 10, "GetBitmapBits", GetBitmapBits16, 0 },
    { 106, 10, "SetBitmapBits", SetBitmapBits16, 0 },
    { 172, 10, "SetRectRgn", SetRectRgn16, 0 },
    { 134, 6, "GetRgnBox", GetRgnBox16, 0 },
    { 101, 6, "OffsetRgn", OffsetRgn16, 0 },
    { 161, 6, "PtInRegion", PtInRegion16, 0 },
    { 72, 4, "EqualRgn", EqualRgn16, 0 },
    { 43, 4, "PaintRgn", PaintRgn16, 0 },
    { 42, 4, "InvertRgn", InvertRgn16, 0 },
    { 41, 10, "FrameRgn", FrameRgn16, 0 },
    { 23, 18, "Arc", Arc16, 0 },
    { 26, 18, "Pie", Pie16, 0 },
    { 348, 18, "Chord", Chord16, 0 },
    { 28, 14, "RoundRect", RoundRect16, 0 },
    { 25, 10, "FloodFill", FloodFill16, 0 },
    { 372, 12, "ExtFloodFill", ExtFloodFill16, 0 },
    { 350, 10, "GetCharWidth", GetCharWidth16, 0 },
    { 1, 6, "SetBkColor", SetBkColor16, 0 },
    { 2, 4, "SetBkMode", SetBkMode16, 0 },
    { 3, 4, "SetMapMode", SetMapMode16, 0 },
    { 7, 4, "SetStretchBltMode", SetStretchBltMode16, 0 },
    { 9, 6, "SetTextColor", SetTextColor16, 0 },
    { 11, 6, "SetWindowOrg", SetWindowOrg16, 0 },
    { 12, 6, "SetWindowExt", SetWindowExt16, 0 },
    { 13, 6, "SetViewportOrg", SetViewportOrg16, 0 },
    { 14, 6, "SetViewportExt", SetViewportExt16, 0 },
    { 15, 6, "OffsetWindowOrg", OffsetWindowOrg16, 0 },
    { 16, 10, "ScaleWindowExt", ScaleWindowExt16, 0 },
    { 17, 6, "OffsetViewportOrg", OffsetViewportOrg16, 0 },
    { 18, 10, "ScaleViewportExt", ScaleViewportExt16, 0 },
    { 19, 6, "LineTo", LineTo16, 0 },
    { 20, 6, "MoveTo", MoveTo16, 0 },
    { 21, 10, "ExcludeClipRect", ExcludeClipRect16, 0 },
    { 22, 10, "IntersectClipRect", IntersectClipRect16, 0 },
    { 24, 10, "Ellipse", Ellipse16, 0 },
    { 27, 10, "Rectangle", Rectangle16, 0 },
    { 29, 14, "PatBlt", PatBlt16, 0 },
    { 30, 2, "SaveDC", SaveDC16, 0 },
    { 31, 10, "SetPixel", SetPixel16, 0 },
    { 33, 12, "TextOut", TextOut16, 0 },
    { 34, 20, "BitBlt", BitBlt16, 0 },
    { 35, 24, "StretchBlt", StretchBlt16, 0 },
    { 36, 8, "Polygon", Polygon16, 0 },
    { 37, 8, "Polyline", Polyline16, 0 },
    { 38, 14, "Escape", Escape16, 0 },
    { 39, 4, "RestoreDC", RestoreDC16, 0 },
    { 40, 6, "FillRgn", FillRgn16, 0 },
    { 44, 4, "SelectClipRgn", SelectClipRgn16, 0 },
    { 45, 4, "SelectObject", SelectObject16, 0 },
    { 47, 8, "CombineRgn", CombineRgn16, 0 },
    { 48, 12, "CreateBitmap", CreateBitmap16, 0 },
    { 442, 20, "CreateDIBitmap", CreateDIBitmap16, 0 },
    { 50, 4, "CreateBrushIndirect", CreateBrushIndirect16, 0 },
    { 51, 6, "CreateCompatibleBitmap", CreateCompatibleBitmap16, 0 },
    { 52, 2, "CreateCompatibleDC", CreateCompatibleDC16, 0 },
    { 53, 16, "CreateDC", CreateDC16, 0 },
    { 54, 8, "CreateEllipticRgn", CreateEllipticRgn16, 0 },
    { 57, 4, "CreateFontIndirect", CreateFontIndirect16, 0 },
    { 58, 6, "CreateHatchBrush", CreateHatchBrush16, 0 },
    { 60, 2, "CreatePatternBrush", CreatePatternBrush16, 0 },
    { 61, 8, "CreatePen", CreatePen16, 0 },
    { 62, 4, "CreatePenIndirect", CreatePenIndirect16, 0 },
    { 64, 8, "CreateRectRgn", CreateRectRgn16, 0 },
    { 65, 4, "CreateRectRgnIndirect", CreateRectRgnIndirect16, 0 },
    { 66, 4, "CreateSolidBrush", CreateSolidBrush16, 0 },
    { 67, 8, "DPtoLP", DPtoLP16, 0 },
    { 68, 2, "DeleteDC", DeleteDC16, 0 },
    { 69, 2, "DeleteObject", DeleteObject16, 0 },
    { 75, 2, "GetBkColor", GetBkColor16, 0 },
    { 77, 6, "GetClipBox", GetClipBox16, 0 },
    { 78, 2, "GetCurrentPosition", GetCurrentPosition16, 0 },
    { 79, 2, "GetDCOrg", GetDCOrg16, 0 },
    { 80, 4, "GetDeviceCaps", GetDeviceCaps16, 0 },
    { 81, 2, "GetMapMode", GetMapMode16, 0 },
    { 82, 8, "GetObject", GetObject16, 0 },
    { 83, 6, "GetPixel", GetPixel16, 0 },
    { 87, 2, "GetStockObject", GetStockObject16, 0 },
    { 90, 2, "GetTextColor", GetTextColor16, 0 },
    { 91, 8, "GetTextExtent", GetTextExtent16, 0 },
    { 92, 8, "GetTextFace", GetTextFace16, 0 },
    { 70, 14, "EnumFonts", EnumFonts16, 0 },
    { 330, 14, "EnumFontFamilies", EnumFontFamilies16, 0 },
    { 93, 6, "GetTextMetrics", GetTextMetrics16, 0 },
    { 94, 2, "GetViewportExt", GetViewportExt16, 0 },
    { 95, 2, "GetViewportOrg", GetViewportOrg16, 0 },
    { 96, 2, "GetWindowExt", GetWindowExt16, 0 },
    { 97, 2, "GetWindowOrg", GetWindowOrg16, 0 },
    { 99, 8, "LPtoDP", LPtoDP16, 0 },
    { 103, 6, "PtVisible", PtVisible16, 0 },
    { 104, 6, "RectVisible", RectVisible16, 0 },
    { 121, 2, "Death", Death16, 0 },
    { 122, 14, "Resurrection", Resurrection16, 0 },
    { 351, 22, "ExtTextOut", ExtTextOut16, 0 },
    { 360, 4, "CreatePalette", CreatePalette16, 0 },
    { 483, 10, "MoveToEx", MoveToEx16, 0 },
};
const struct w16builtin w16_gdi = { "GDI", gdi_e, sizeof gdi_e / sizeof gdi_e[0] };
