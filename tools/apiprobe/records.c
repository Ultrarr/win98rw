/* APIPROBE, group records: what a metafile holds after a call, and what a
 * metafile's DC answers (docs/cleanroom/metafile-dc.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static const POINT pts[7] = { { 10, 10 }, { 50, 20 }, { 30, 70 }, { 12, 80 }, { 60, 90 }, { 70, 70 }, { 65, 20 } };
static const INT counts[2] = { 3, 4 };

/* the records of an old metafile, word by word */
static void words(const char *call, HMETAFILE h)
{
    static WORD w[2048];
    char line[900];
    UINT n = GetMetaFileBitsEx(h, sizeof w, w) / 2, at = 0;
    for (UINT i = 9, k; i + 3 <= n && at < 800; i += k) {
        k = w[i] | (UINT)w[i + 1] << 16;
        at += wsprintfA(line + at, " %x", w[i + 2]);
        UINT end = w[i + 2] == META_CREATEPENINDIRECT ? 7 : w[i + 2] == META_CREATEREGION ? k - 4 : k;
        /* a pen's colour is cut in half and a region's last words are
         * padding: what was in memory */
        for (UINT j = 3; j < end && i + j < n && at < 800; j++)
            at += wsprintfA(line + at, "%c%x", j == 3 ? '(' : ',', w[i + 2] == META_CREATEREGION && j == 5 ? 0 : w[i + j]);
        if (k > 3)
            line[at++] = ')';
        line[at] = 0;
        if (k < 3)
            break;
    }
    say("API wmf %s: objects %u largest %u:%s", call, w[5], w[6], line);
    DeleteMetaFile(h);
}

static int CALLBACK one_record(HDC d, HANDLETABLE *t, const ENHMETARECORD *r, int n, LPARAM to)
{
    char *line = (char *)to;
    int at = lstrlenA(line);
    (void)d; (void)t; (void)n;
    if (r->iType == EMR_HEADER) {
        const ENHMETAHEADER *h = (const void *)r;
        wsprintfA(line, "bounds %ld,%ld,%ld,%ld objects %u", h->rclBounds.left, h->rclBounds.top, h->rclBounds.right,
                  h->rclBounds.bottom, h->nHandles);
        return 1;
    }
    if (at > 700 || r->iType == EMR_EOF)
        return 1;
    at += wsprintfA(line + at, " %lu", r->iType);
    for (DWORD i = 0; i < r->nSize / 4 - 2 && i < 16; i++)
        at += wsprintfA(line + at, "%c%lx", i ? ',' : '(', r->dParm[i]);
    lstrcpyA(line + at, r->nSize > 8 ? ")" : "");
    return 1;
}

static void enhanced(const char *call, HENHMETAFILE h)
{
    char line[1000] = "";
    EnumEnhMetaFile(0, h, one_record, line, 0);
    say("API emf %s: %s", call, line);
    DeleteEnhMetaFile(h);
}

#define BOTH(...) OLD(__VA_ARGS__) NEW(__VA_ARGS__)
#define OLD(...) { HDC m = CreateMetaFileA(0); __VA_ARGS__; words(#__VA_ARGS__, CloseMetaFile(m)); }
#define NEW(...) { HDC m = CreateEnhMetaFileA(0, 0, 0, 0); __VA_ARGS__; enhanced(#__VA_ARGS__, CloseEnhMetaFile(m)); }

static void answers(void)
{
    HDC m = CreateMetaFileA(0);
    POINT p = { 77, 77 };
    SIZE z = { 77, 77 };
    RECT r = { 0, 0, 9, 9 };
#define SAYS(call) { CLR; long v = (long)(call); const char *e = err(); say("API wmfdc " #call ": %ld %s", v, e); }
    SAYS(GetObjectType(m))
    SAYS(GetDeviceCaps(m, TECHNOLOGY))
    SAYS(GetDeviceCaps(m, HORZRES))
    SAYS(GetDeviceCaps(m, BITSPIXEL))
    SAYS(GetMapMode(m))
    SAYS(GetBkColor(m))
    SAYS(GetViewportOrgEx(m, &p))
    SAYS(GetWindowExtEx(m, &z))
    SAYS(GetCurrentPositionEx(m, &p))
    SAYS(GetClipBox(m, &r))
    SAYS(GetCurrentObject(m, OBJ_PEN) != 0)
    SAYS(GetPixel(m, 1, 1))
    SAYS(SetMapMode(m, MM_ANISOTROPIC))
    SAYS(SetBkMode(m, TRANSPARENT))
    SAYS(SetBkColor(m, 0x123456))
    SAYS(SetTextAlign(m, TA_RIGHT))
    SAYS(SetROP2(m, R2_XORPEN))
    SAYS(SetWindowOrgEx(m, 1, 2, &p))
    SAYS(MoveToEx(m, 5, 6, &p))
    SAYS(SelectObject(m, GetStockObject(WHITE_PEN)) != 0)
    SAYS(SaveDC(m))
    SAYS(RestoreDC(m, -1))
    SAYS(RestoreDC(m, 5))
    SAYS(IntersectClipRect(m, 0, 0, 9, 9))
    SAYS(BeginPath(m))
    SAYS(Polyline(m, pts, 1))
    SAYS(PolyBezier(m, pts, 4))
    SAYS(TextOutA(m, 1, 1, "ab", 2))
    SAYS(CreateCompatibleDC(m) != 0)
    SAYS(DeleteDC(m))
#undef SAYS
    HMETAFILE h = CloseMetaFile(m);
    say("API wmfdc closed after it: %d", h != 0);
    if (h)
        DeleteMetaFile(h);
    m = CreateEnhMetaFileA(0, 0, 0, 0);
    BOOL k = DeleteDC(m);
    HENHMETAFILE e = CloseEnhMetaFile(m);
    say("API emfdc DeleteDC: %d closed after it %d", k, e != 0);
    if (e)
        DeleteEnhMetaFile(e);
}

void mfrecords(void)
{
    RECT r = { 5, 6, 90, 80 };
    HRGN g = CreateRectRgn(5, 6, 20, 21);
    HPEN pen = CreatePen(PS_DASH, 1, 0x334455);
    HBRUSH brush = CreateSolidBrush(0x112233);
    static const INT dx[5] = { 10, 11, 12, 13, 14 };

    BOTH((MoveToEx(m, 1, 2, 0), LineTo(m, 3, 4)))
    BOTH(Rectangle(m, 10, 11, 30, 31))
    BOTH(RoundRect(m, 1, 2, 30, 40, 5, 6))
    BOTH(Arc(m, 1, 2, 30, 40, 5, 6, 7, 8))
    BOTH(Polyline(m, pts, 3))
    BOTH(Polygon(m, pts, 3))
    BOTH(PolyPolygon(m, pts, counts, 2))
    OLD(PolyBezier(m, pts, 4))
    BOTH(SetPixel(m, 3, 4, 255))
    OLD(ExtTextOutA(m, 10, 11, ETO_OPAQUE, &r, "Hello", 5, 0))
    OLD(ExtTextOutA(m, 10, 11, ETO_CLIPPED, &r, "Hello", 5, dx))
    NEW(ExtTextOutA(m, 10, 11, ETO_OPAQUE, &r, "", 0, 0))
    BOTH(PatBlt(m, 10, 11, 30, 31, PATCOPY))
    BOTH(InvertRect(m, &r))
    BOTH((SaveDC(m), SaveDC(m), RestoreDC(m, 1), SaveDC(m), RestoreDC(m, -1)))
    BOTH((SelectObject(m, pen), SelectObject(m, brush), SelectObject(m, pen)))
    BOTH((SelectObject(m, pen), LineTo(m, 9, 9), SelectObject(m, GetStockObject(BLACK_PEN)), LineTo(m, 1, 9)))
    BOTH((SelectObject(m, pen), SaveDC(m), RestoreDC(m, -1), LineTo(m, 1, 1)))
    BOTH(FillRgn(m, g, brush))
    BOTH(PaintRgn(m, g))
    BOTH(SelectClipRgn(m, g))
    BOTH((IntersectClipRect(m, 1, 2, 3, 4), OffsetClipRgn(m, 1, 2)))
    BOTH((SetBkMode(m, 1), SetBkColor(m, 255), SetTextColor(m, 255), SetTextAlign(m, TA_CENTER), SetROP2(m, 7)))
    BOTH((SetMapMode(m, MM_ANISOTROPIC), SetWindowExtEx(m, 100, 100, 0), ScaleWindowExtEx(m, 1, 2, 3, 4, 0)))
    NEW((BeginPath(m), Rectangle(m, 3, 4, 30, 40), EndPath(m), FillPath(m)))
    NEW((IntersectClipRect(m, 1, 2, 30, 40), Rectangle(m, 0, 0, 50, 50)))
    BOTH(GdiComment(m, 4, (const BYTE *)"abcd"))
    answers();

    DeleteObject(g);
    DeleteObject(pen);
    DeleteObject(brush);
}
