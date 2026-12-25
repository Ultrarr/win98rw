/* APIPROBE /G:mfpen - the miter limit and ExtCreatePen's pens in metafiles
 * (docs/cleanroom/pens.md, "Metafiles"): which records are written, what a
 * SETMITERLIMIT record does while it plays, and the corners that come out.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include "probe.h"

#define W 320
#define SIDE 160                /* the metafiles' frame: this many pixels a side */

static BYTE *px;
static HDC screen, mem;

static DWORD bits(FLOAT f)
{
    union { FLOAT f; DWORD d; } v = { f };
    return v.d;
}
static FLOAT number(DWORD d)
{
    union { DWORD d; FLOAT f; } v = { d };
    return v.f;
}
static DWORD limit(HDC dc)
{
    FLOAT f = 0;
    return GetMiterLimit(dc, &f) ? bits(f) : 0xBAD;
}

/* ------------------------------------------------------- recording */

static HDC record(void)
{
    RECT f = { 0, 0, MulDiv(SIDE, GetDeviceCaps(screen, HORZSIZE) * 100, GetDeviceCaps(screen, HORZRES)),
               MulDiv(SIDE, GetDeviceCaps(screen, VERTSIZE) * 100, GetDeviceCaps(screen, VERTRES)) };
    return CreateEnhMetaFileA(screen, 0, &f, 0);
}

static HPEN geometric(DWORD style, int w)
{
    LOGBRUSH lb = { BS_SOLID, RGB(0, 0, 0), 0 };
    return ExtCreatePen(PS_GEOMETRIC | style, (DWORD)w, &lb, 0, 0);
}

/* corners of 25, 53 and 90 degrees and a closed triangle */
static void corners(HDC dc, int path)
{
    static const POINT a[] = { { 10, 50 }, { 100, 30 }, { 10, 10 } }, b[] = { { 10, 110 }, { 60, 85 }, { 10, 60 } },
                       c[] = { { 80, 60 }, { 80, 110 }, { 130, 110 } }, d[] = { { 20, 125 }, { 140, 135 }, { 20, 145 } };
    if (path)
        BeginPath(dc);
    Polyline(dc, a, 3);
    Polyline(dc, b, 3);
    Polyline(dc, c, 3);
    if (!path)
        return;
    MoveToEx(dc, d[0].x, d[0].y, 0);
    LineTo(dc, d[1].x, d[1].y);
    LineTo(dc, d[2].x, d[2].y);
    CloseFigure(dc);
    EndPath(dc);
    StrokePath(dc);
}

static const char *what;
static int nth;

/* the records about pens and the limit, all their fields */
static int CALLBACK list(HDC dc, HANDLETABLE *t, const ENHMETARECORD *r, int n, LPARAM lp)
{
    char b[300];
    int at = 0;
    if (r->iType == EMR_SETMITERLIMIT || r->iType == EMR_CREATEPEN || r->iType == EMR_EXTCREATEPEN ) {
        for (DWORD i = 0; i < (r->nSize - 8) / 4 && i < 20; i++)
            at += wsprintfA(b + at, " %lx", r->dParm[i]);
        b[at] = 0;
        say("API mfpen %s record %d: %lu size %lu%s", what, nth++, r->iType, r->nSize, b);
    }
    return 1;
}
static void records(const char *name, HENHMETAFILE m)
{
    RECT rc = { 0, 0, SIDE, SIDE };
    what = name;
    nth = 0;
    EnumEnhMetaFile(mem, m, list, 0, &rc);
}

/* m with the record rec after its header */
static HENHMETAFILE with_record(HENHMETAFILE m, const DWORD *rec)
{
    const DWORD add = rec[1];
    UINT n = GetEnhMetaFileBits(m, 0, 0);
    BYTE *p = HeapAlloc(GetProcessHeap(), 0, n + add);
    GetEnhMetaFileBits(m, n, p);
    const DWORD head = ((ENHMETARECORD *)p)->nSize;
    for (UINT i = n; i-- > head;)
        p[i + add] = p[i];
    for (DWORD i = 0; i < add; i++)
        p[head + i] = ((const BYTE *)rec)[i];
    ((ENHMETAHEADER *)p)->nBytes += add;
    ((ENHMETAHEADER *)p)->nRecords++;
    HENHMETAFILE r = SetEnhMetaFileBits(n + add, p);
    HeapFree(GetProcessHeap(), 0, p);
    return r;
}
static HENHMETAFILE with_limit(HENHMETAFILE m, DWORD raw)
{
    const DWORD rec[3] = { EMR_SETMITERLIMIT, 12, raw };
    return with_record(m, rec);
}

/* --------------------------------------------------------- playing */

static void clear(void)
{
    PatBlt(mem, 0, 0, W, W, WHITENESS);
    GdiFlush();
}

static void picture(const char *name, const char *part)
{
    DWORD sum = 2166136261u;
    int l = W, t = W, r = -1, b = -1, k = 0;
    GdiFlush();
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            int ink = !px[(y * W + x) * 4];
            sum = (sum ^ (DWORD)ink) * 16777619u;
            if (!ink)
                continue;
            k++;
            if (x < l) l = x;
            if (x > r) r = x;
            if (y < t) t = y;
            if (y > b) b = y;
        }
    say("API mfpen %s %s: %d pixels %d,%d,%d,%d sum %lx", name, part, k, l, t, r, b, sum);
}

static void play(const char *name, const char *part, HENHMETAFILE m, int w, int h)
{
    RECT rc = { 0, 0, w, h };
    clear();
    BOOL ok = PlayEnhMetaFile(mem, m, &rc);
    if (!ok)
        say("API mfpen %s %s play: failed", name, part);
    picture(name, part);
}

static int CALLBACK follow(HDC dc, HANDLETABLE *t, const ENHMETARECORD *r, int n, LPARAM lp)
{
    if (r->iType == EMR_HEADER)
        say("API mfpen %s before: %lx", what, limit(dc));
    CLR;
    BOOL ok = PlayEnhMetaFileRecord(dc, t, r, (UINT)n);
    const char *e = err();
    if (r->iType == EMR_SETMITERLIMIT)
        say("API mfpen %s played: %d %s limit %lx", what, ok, e, limit(dc));
    if (r->iType == EMR_CREATEPEN || r->iType == EMR_EXTCREATEPEN) {
        LOGPEN lp1 = { 0 };
        HGDIOBJ pen = n > 1 ? t->objectHandle[r->dParm[0]] : 0;
        int got = GetObjectA(pen, sizeof lp1, &lp1);
        say("API mfpen %s pen: %d %s type %lu size %d style %x width %ld,%ld colour %lx", what, ok, e, GetObjectType(pen), got,
            lp1.lopnStyle, lp1.lopnWidth.x, lp1.lopnWidth.y, lp1.lopnColor);
    }
    return 1;
}

static void limits_played(void)
{
    static const struct { const char *name; DWORD raw; } t[] = {
        { "float-1", 0x3F800000 }, { "float-3", 0x40400000 }, { "float-5", 0x40A00000 }, { "float-10", 0x41200000 },
        { "float-half", 0x3F000000 }, { "float-minus", 0xC0400000 }, { "int-1", 1 }, { "int-3", 3 }, { "int-5", 5 }, { "zero", 0 },
    };
    HDC dc = record();
    HPEN pen = geometric(PS_JOIN_MITER | PS_ENDCAP_FLAT, 6);
    HGDIOBJ old = SelectObject(dc, pen);
    corners(dc, 1);
    SelectObject(dc, old);
    HENHMETAFILE m = CloseEnhMetaFile(dc);
    DeleteObject(pen);
    RECT rc = { 0, 0, SIDE, SIDE };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        HENHMETAFILE k = with_limit(m, t[i].raw);
        what = t[i].name;
        SetMiterLimit(mem, 4, 0);
        EnumEnhMetaFile(mem, k, follow, 0, &rc);
        say("API mfpen %s after: %lx", what, limit(mem));
        play(what, "corners", k, SIDE, SIDE);
        say("API mfpen %s after play: %lx", what, limit(mem));
        DeleteEnhMetaFile(k);
    }
    /* no record: is it the target's limit or the default? */
    for (int i = 0; i < 2; i++) {
        SetMiterLimit(mem, i ? 1 : 10, 0);
        play(i ? "target-1" : "target-10", "corners", m, SIDE, SIDE);
    }
    SetMiterLimit(mem, 10, 0);
    /* into another metafile, and into a Windows metafile */
    HENHMETAFILE k = with_limit(m, bits(3));
    dc = record();
    PlayEnhMetaFile(dc, k, &rc);
    say("API mfpen again limit: %lx", limit(dc));
    HENHMETAFILE again = CloseEnhMetaFile(dc);
    records("again", again);
    play("again", "corners", again, SIDE, SIDE);
    DeleteEnhMetaFile(again);
    dc = record();
    SetMiterLimit(dc, 5, 0);
    PlayEnhMetaFile(dc, m, &rc);
    say("API mfpen again-5 limit: %lx", limit(dc));
    again = CloseEnhMetaFile(dc);
    records("again-5", again);
    DeleteEnhMetaFile(again);
    DeleteEnhMetaFile(k);
    DeleteEnhMetaFile(m);
}

/* EXTCREATEPEN records, which Windows NT writes: here in place of the
 * CREATEPEN record of a metafile that draws the corners. SE takes the
 * width for the brush's style (1: no pen at all, of a random colour). */
static void nt_pens(void)
{
    static const struct { const char *name; DWORD style, width, brush, hatch, n, limit; } t[] = {
        { "nt-miter", PS_GEOMETRIC | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0 },
        { "nt-miter-1", PS_GEOMETRIC | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0x3F800000 },
        { "nt-miter-3", PS_GEOMETRIC | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0x40400000 },
        { "nt-miter-20", PS_GEOMETRIC | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0x41A00000 },
        { "nt-bevel", PS_GEOMETRIC | PS_JOIN_BEVEL | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0 },
        { "nt-square", PS_GEOMETRIC | PS_JOIN_MITER | PS_ENDCAP_SQUARE, 6, BS_SOLID, 0, 0, 0 },
        { "nt-round", PS_GEOMETRIC, 6, BS_SOLID, 0, 0, 0 },
        { "nt-dash", PS_GEOMETRIC | PS_DASH | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6, BS_SOLID, 0, 0, 0 },
        { "nt-cosmetic", PS_COSMETIC | PS_DASH, 0, BS_SOLID, 0, 0, 0 },
        { "nt-cosmetic-6", PS_COSMETIC, 6, BS_SOLID, 0, 0, 0 },
        { "nt-null", PS_NULL, 0, BS_SOLID, 0, 0, 0 },
        { "nt-hatched", PS_GEOMETRIC | PS_JOIN_MITER, 6, BS_HATCHED, HS_CROSS, 0, 0 },
        { "nt-user", PS_GEOMETRIC | PS_USERSTYLE | PS_JOIN_MITER, 6, BS_SOLID, 0, 2, 0 },
        { "nt-alternate", PS_COSMETIC | PS_ALTERNATE, 0, BS_SOLID, 0, 0, 0 },
    };
    RECT rc = { 0, 0, SIDE, SIDE };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        /* the CREATEPEN record becomes a comment */
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(0, 0, 1));
        HDC dc = record();
        HGDIOBJ old = SelectObject(dc, pen);
        corners(dc, 1);
        SelectObject(dc, old);
        HENHMETAFILE m = CloseEnhMetaFile(dc);
        DeleteObject(pen);
        UINT n = GetEnhMetaFileBits(m, 0, 0);
        BYTE *p = HeapAlloc(GetProcessHeap(), 0, n);
        GetEnhMetaFileBits(m, n, p);
        DeleteEnhMetaFile(m);
        for (UINT at = 0; at + 8 <= n;) {
            ENHMETARECORD *r = (ENHMETARECORD *)(p + at);
            if (r->iType == EMR_CREATEPEN) {
                r->iType = EMR_GDICOMMENT;
                r->dParm[0] = r->nSize - 12;
            }
            at += r->nSize;
        }
        m = SetEnhMetaFileBits(n, p);
        HeapFree(GetProcessHeap(), 0, p);
        const DWORD size = 52 + 4 * t[i].n;
        const DWORD rec[15] = { EMR_EXTCREATEPEN, size, 1, size, 0, size, 0, t[i].style, t[i].width, t[i].brush, RGB(0, 0, 0),
                                t[i].hatch, t[i].n, 12, 6 };
        HENHMETAFILE k = with_record(m, rec);
        DeleteEnhMetaFile(m);
        if (t[i].limit) {
            m = with_limit(k, t[i].limit);
            DeleteEnhMetaFile(k);
            k = m;
        }
        what = t[i].name;
        EnumEnhMetaFile(mem, k, follow, 0, &rc);
        play(what, "corners", k, SIDE, SIDE);
        play(what, "twice", k, SIDE * 2, SIDE * 2);
        dc = record();
        PlayEnhMetaFile(dc, k, &rc);
        m = CloseEnhMetaFile(dc);
        records(what, m);
        DeleteEnhMetaFile(m);
        DeleteEnhMetaFile(k);
    }
}

/* ---------------------------------------------- what SetMiterLimit records */

static void limits_recorded(void)
{
    static const FLOAT t[] = { 3, 3, 2.5f, 1, 0.5f, -3, 0 };
    HDC dc = record();
    say("API mfpen recorder default: %lx", limit(dc));
    for (int i = 0; i < 7; i++) {
        FLOAT old = number(1);
        CLR;
        BOOL r = SetMiterLimit(dc, t[i], &old);
        say("API mfpen recorder set %d: %d %s old %lx now %lx", i, r, err(), bits(old), limit(dc));
    }
    SaveDC(dc);
    SetMiterLimit(dc, 7, 0);
    RestoreDC(dc, -1);
    say("API mfpen recorder restored: %lx", limit(dc));
    HENHMETAFILE m = CloseEnhMetaFile(dc);
    records("recorder", m);
    DeleteEnhMetaFile(m);

    dc = CreateMetaFileA(0);
    FLOAT old = number(1);
    CLR;
    BOOL r = SetMiterLimit(dc, 3, &old);
    say("API mfpen wmf set: %d %s old %lx", r, err(), bits(old));
    CLR;
    old = number(1);
    r = GetMiterLimit(dc, &old);
    say("API mfpen wmf get: %d %s %lx", r, err(), bits(old));
    HMETAFILE w = CloseMetaFile(dc);
    say("API mfpen wmf size: %u", GetMetaFileBitsEx(w, 0, 0));
    DeleteMetaFile(w);
}

/* ------------------------------------------------------------ pens */

static void pens(void)
{
    static const struct { const char *name; DWORD style; int w; } t[] = {
        { "miter-flat", PS_JOIN_MITER | PS_ENDCAP_FLAT, 6 }, { "bevel-flat", PS_JOIN_BEVEL | PS_ENDCAP_FLAT, 6 },
        { "miter-square", PS_JOIN_MITER | PS_ENDCAP_SQUARE, 6 }, { "round-round", PS_JOIN_ROUND | PS_ENDCAP_ROUND, 6 },
        { "miter-dash", PS_DASH | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6 }, { "miter-inside", PS_INSIDEFRAME | PS_JOIN_MITER | PS_ENDCAP_FLAT, 6 },
        { "miter-1", PS_JOIN_MITER | PS_ENDCAP_FLAT, 1 }, { "miter-12", PS_JOIN_MITER | PS_ENDCAP_FLAT, 12 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0] + 2; i++) {
        const int ext = i < sizeof t / sizeof t[0];
        LOGBRUSH lb = { BS_SOLID, RGB(0, 0, 0), 0 };
        HPEN pen = ext ? geometric(t[i].style, t[i].w) : i & 1 ? CreatePen(PS_SOLID, 6, 0) : ExtCreatePen(PS_COSMETIC | PS_DASH, 1, &lb, 0, 0);
        const char *name = ext ? t[i].name : i & 1 ? "plain" : "cosmetic";
        HDC dc = record();
        SetMiterLimit(dc, 3, 0);
        HGDIOBJ old = SelectObject(dc, pen);        /* SE writes the pen when it first draws */
        corners(dc, 1);
        SelectObject(dc, old);
        HENHMETAFILE m = CloseEnhMetaFile(dc);
        records(name, m);
        RECT rc = { 0, 0, SIDE, SIDE };
        what = name;
        EnumEnhMetaFile(mem, m, follow, 0, &rc);
        SetMiterLimit(mem, 10, 0);
        clear();
        old = SelectObject(mem, pen);
        SetMiterLimit(mem, 3, 0);
        corners(mem, 1);
        SetMiterLimit(mem, 10, 0);
        SelectObject(mem, old);
        picture(name, "direct");
        old = SelectObject(mem, pen);
        SetMapMode(mem, MM_ANISOTROPIC);
        SetViewportExtEx(mem, 2, 1, 0);
        clear();
        corners(mem, 1);
        SetMapMode(mem, MM_TEXT);
        SelectObject(mem, old);
        picture(name, "direct wider");
        play(name, "same size", m, SIDE, SIDE);
        play(name, "twice", m, SIDE * 2, SIDE * 2);
        play(name, "wider", m, SIDE * 2, SIDE);
        play(name, "higher", m, SIDE, SIDE * 2);
        play(name, "8:5 by 4:5", m, SIDE * 8 / 5, SIDE * 4 / 5);
        play(name, "6:5 by 9:5", m, SIDE * 6 / 5, SIDE * 9 / 5);
        DeleteEnhMetaFile(m);

        dc = record();
        old = SelectObject(dc, pen);
        corners(dc, 0);
        SelectObject(dc, old);
        m = CloseEnhMetaFile(dc);
        play(name, "lines", m, SIDE, SIDE);
        DeleteEnhMetaFile(m);
        DeleteObject(pen);
    }
}

void mfpens(void)
{
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -W, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    screen = CreateDCA("DISPLAY", 0, 0, 0);
    mem = CreateCompatibleDC(screen);
    HBITMAP bm = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, (void **)&px, 0, 0);
    HGDIOBJ old = SelectObject(mem, bm);
    limits_recorded();
    limits_played();
    nt_pens();
    pens();
    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
    DeleteDC(screen);
}
