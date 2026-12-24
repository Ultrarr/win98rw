/* ROTPRB.EXE - turned text (lfEscapement) on Windows 98 and win98rw: the
 * metrics, extents and pixels of a made-up TrueType font (mkfont.py) at
 * many angles, sizes, widths and styles, with every alignment, background,
 * line, mapping mode and colour depth, upright text in scaled mapping modes
 * and metafiles played into other sizes, and a raster font, which does not
 * turn. Each case logs
 *   ROT <case> <crc32> <text>
 * The log goes to C:\ROTPRB.LOG and to port E9h, the emulator's debug
 * console; with /T to port E9h alone; /A adds the pictures. With /C every
 * case is checked against rotref.h, the checksums of Windows 98 SE (and
 * for the known differences those of win98rw), and only the changed ones
 * are logged; it ends "ROTPRB: PASS" or "ROTPRB: FAIL"
 * (docs/cleanroom/rotated-text.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#include "rotprb.h"
#include "fontprb.h"
#include "rotref.h"
#define CASE_TEXT 1024
#define CASE_NUMBERS
#include "../../tests/lib/cases.h"
#define COUNT(a) ((int)(sizeof a / sizeof *a))

#define W 320
#define H 320

static HDC dc;
static BYTE *bits;
static int stride;
static DWORD used;              /* the bits of a dword that are colours */

/* row y of the bitmap in 32 bits */
static const DWORD *pixels(int y)
{
    static HDC to;
    static void *p;
    if (!to) {
        BITMAPINFO b = { { sizeof b.bmiHeader, W, -1, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
        to = CreateCompatibleDC(NULL);
        SelectObject(to, CreateDIBSection(NULL, &b, DIB_RGB_COLORS, &p, NULL, 0));
    }
    BitBlt(to, 0, 0, W, 1, dc, 0, y, SRCCOPY);
    GdiFlush();
    return p;
}

/* ends the case: its text and, if pic, the bitmap */
static void done(const char *name, int pic)
{
    static char out[1200];
    GdiFlush();
    DWORD c = crc(0xFFFFFFFF, text, len);
    for (int k = 0; pic && k < stride * H; k += 4) {
        DWORD v = *(DWORD *)(bits + k) & used;
        c = crc(c, &v, 4);
    }
    c = ~c;
    if (!case_logged(c))
        goto end;
    wsprintfA(out, "ROT %s %08lx ", name, c);
    lstrcatA(out, text);
    note(out);
    if (all && pic)
        for (int y = 0; y < H; y++) {
            const DWORD *row = pixels(y);
            int from = W, e = 0;
            for (int x = 0; x < W; x++)
                if ((row[x] & 0xFFFFFF) != 0xFFFFFF) {
                    from = min(from, x);
                    e = x + 1;
                }
            if (!e)
                continue;
            int n = wsprintfA(out, "%d %d ", y, from);
            for (int x = from; x < e; x++) {
                COLORREF v = row[x] & 0xFFFFFF;
                out[n++] = v == 0xFFFFFF ? '.' : v == 0 ? '#' : v == 0xFF0000 ? 'r' : 'o';
            }
            out[n] = 0;
            note(out);
        }
end:
    len = 0;
    text[0] = 0;
}

static void clear(void)
{
    PatBlt(dc, 0, 0, W, H, WHITENESS);
}

struct want { int h, w, esc, ori, wt, it, ul, so; };
static const char *face = "Rotprb";

static HFONT font(const struct want *f)
{
    return CreateFontA(f->h, f->w, f->esc, f->ori, f->wt ? f->wt : 400, (DWORD)f->it, (DWORD)f->ul, (DWORD)f->so, 0, 0, 0, 0, 0, face);
}

static const char str[] = "AB DEiOV";
#define SL ((int)sizeof str - 1)

static void metrics(void)
{
    TEXTMETRICA t;
    SIZE s;
    ABC a = { 0 };
    int w[2] = { -1, -1 };
    GetTextMetricsA(dc, &t);
    GetTextExtentPoint32A(dc, str, SL, &s);
    GetCharABCWidthsA(dc, 'E', 'E', &a);
    GetCharWidthA(dc, 'A', 'B', w);
    say("h%d a%d d%d i%d e%d av%d x%dx%d abc%d,%d,%d w%d,%d", (int)t.tmHeight, (int)t.tmAscent, (int)t.tmDescent, (int)t.tmInternalLeading,
        (int)t.tmExternalLeading, (int)t.tmAveCharWidth, (int)s.cx, (int)s.cy, a.abcA, (int)a.abcB, a.abcC, w[0], w[1]);
}

static void where(void)
{
    POINT p;
    GetCurrentPositionEx(dc, &p);
    say(" p%d,%d", (int)p.x, (int)p.y);
}

/* a font selected, the text drawn from the middle of the bitmap */
static void draw(const char *name, const struct want *f, int transparent)
{
    HFONT h = font(f), o = SelectObject(dc, h);
    metrics();
    clear();
    SetBkMode(dc, transparent ? TRANSPARENT : OPAQUE);
    SetBkColor(dc, RGB(255, 0, 0));
    TextOutA(dc, W / 2, H / 2, str, SL);
    SelectObject(dc, o);
    DeleteObject(h);
    done(name, 1);
}

static const short few[] = { 0, 450, 900, 1230, 1800, 2700, 3300 };

static void angles(void)
{
    static const short e[] = { 1, 5, 9, 10, 15, 100, 123, 300, 450, 600, 899, 900, 901, 1100, 1350, 1799, 1800, 1801, 2000, 2250, 2566, 2700,
                               2701, 3000, 3150, 3300, 3555, 3599, 3600, 3900, 7200, 32000, -1, -450, -900, -1234, -3599, -3601, -32000 };
    static const short hs[] = { -9, -16, 21, -27, 40 };
    char n[60];
    for (int i = 0; i < COUNT(e); i++)
        for (int k = 0; k < COUNT(hs); k++) {
            struct want f = { hs[k], 0, e[i], e[i], 0, 0, 0, 0 };
            wsprintfA(n, "angle%d-%d", e[i], hs[k]);
            draw(n, &f, 1);
        }
    static const short eo[][2] = { { 0, 900 }, { 900, 0 }, { 450, 900 }, { 0, 300 }, { 300, 0 } };
    for (int i = 0; i < COUNT(eo); i++) {
        struct want f = { -20, 0, eo[i][0], eo[i][1], 0, 0, 0, 0 };
        wsprintfA(n, "orient%d-%d", eo[i][0], eo[i][1]);
        draw(n, &f, 0);
    }
    for (int h = -48; h <= 48; h += 3) {
        struct want f = { h, 0, 310, 310, 0, 0, 0, 0 };
        wsprintfA(n, "size%d", h);
        draw(n, &f, 0);
    }
}

static void styles(void)
{
    static const short ws[][2] = { { -20, 6 }, { -20, 14 }, { -20, 30 }, { -32, 9 }, { 24, 24 }, { -12, 12 } };
    char n[60];
    for (int i = 0; i < COUNT(few); i++) {
        for (int s = 1; s < 16; s++)
            for (int k = 0; k < 3; k++) {
                struct want f = { k == 0 ? -13 : k == 1 ? -20 : 36, 0, few[i], few[i], s & 1 ? 700 : 400, s >> 1 & 1, s >> 2 & 1, s >> 3 & 1 };
                wsprintfA(n, "style%d-%d-%s%s%s%s", few[i], f.h, s & 1 ? "b" : "", s & 2 ? "i" : "", s & 4 ? "u" : "", s & 8 ? "s" : "");
                draw(n, &f, s > 3);
            }
        for (int k = 0; k < COUNT(ws); k++)
            for (int s = 0; s < 4; s++) {
                struct want f = { ws[k][0], ws[k][1], few[i], few[i], s & 1 ? 700 : 400, s >> 1, s == 0, s == 3 };
                wsprintfA(n, "width%d-%dx%d-%d", few[i], ws[k][0], ws[k][1], s);
                draw(n, &f, 0);
            }
    }
}

/* the calls that draw and measure */
static void calls(void)
{
    static const INT dx[SL] = { 20, 9, 30, 12, 25, 40, 3, 31 };
    MAT2 unit = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    static POINT pt[2000];
    static BYTE kind[2000];
    static BYTE buf[8192];
    char n[60];
    for (int i = 0; i < COUNT(few); i++)
        for (int b = 0; b < 2; b++) {
            struct want f = { b ? -26 : -14, 0, few[i], few[i], 0, 0, 1, 0 };
            HFONT h = font(&f), o = SelectObject(dc, h);
            for (int a = 0; a < 18; a++) {
                static const UINT v[] = { TA_TOP, TA_BASELINE, TA_BOTTOM }, u[] = { TA_LEFT, TA_CENTER, TA_RIGHT };
                clear();
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, RGB(255, 0, 0));
                SetTextAlign(dc, v[a % 3] | u[a / 3 % 3] | (a >= 9 ? TA_UPDATECP : 0));
                MoveToEx(dc, W / 2, H / 2, NULL);
                TextOutA(dc, W / 2, H / 2, "EB", 2);
                if (a >= 9)
                    TextOutA(dc, 0, 0, "A", 1);
                where();
                SetTextAlign(dc, 0);
                wsprintfA(n, "align%d-%d-%d", few[i], b, a);
                done(n, 1);
            }
            for (int c = 0; c < 12; c++) {
                RECT r = { 130, 140, 190, 170 };
                SIZE s = { 0, 0 };
                GLYPHMETRICS g = { 0 };
                HRGN rg;
                int fit = -1, w[SL], k;
                clear();
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, RGB(255, 0, 0));
                MoveToEx(dc, 0, 0, NULL);
                switch (c) {
                case 0: ExtTextOutA(dc, W / 2, H / 2, 0, NULL, str, SL, dx); break;
                case 1: ExtTextOutA(dc, W / 2, H / 2, ETO_CLIPPED, &r, str, SL, NULL); break;
                case 2: ExtTextOutA(dc, W / 2, H / 2, ETO_CLIPPED | ETO_OPAQUE, &r, str, SL, NULL); break;
                case 3: SetBkMode(dc, TRANSPARENT); ExtTextOutA(dc, W / 2, H / 2, ETO_OPAQUE, &r, str, SL, NULL); break;
                case 4: SetTextCharacterExtra(dc, 3); GetTextExtentPoint32A(dc, str, SL, &s); TextOutA(dc, W / 2, H / 2, str, SL); break;
                case 5: SetTextCharacterExtra(dc, -2); GetTextExtentPoint32A(dc, str, SL, &s); TextOutA(dc, W / 2, H / 2, str, SL); break;
                case 6: SetTextJustification(dc, 9, 2); GetTextExtentPoint32A(dc, "A E D", 5, &s); TextOutA(dc, W / 2, H / 2, "A E D", 5); break;
                case 7:
                    GetTextExtentExPointA(dc, str, SL, 40, &fit, w, &s);
                    for (k = 0; k < fit; k++)
                        say("%d,", w[k]);
                    break;
                case 8: case 9:
                    s.cx = (LONG)GetGlyphOutlineA(dc, c == 8 ? 'E' : 'V', GGO_BITMAP, &g, sizeof buf, buf, &unit);
                    say("g%dx%d at %d,%d inc %d,%d", (int)g.gmBlackBoxX, (int)g.gmBlackBoxY, (int)g.gmptGlyphOrigin.x, (int)g.gmptGlyphOrigin.y,
                        g.gmCellIncX, g.gmCellIncY);
                    if (s.cx > 0 && s.cx < (LONG)sizeof buf)
                        say(" %08lx", crc(0, buf, s.cx));
                    break;
                case 10:
                    BeginPath(dc);
                    SetBkMode(dc, TRANSPARENT);
                    TextOutA(dc, W / 2, H / 2, "EiD", 3);
                    EndPath(dc);
                    k = GetPath(dc, pt, kind, 2000);
                    say("n%d %d,%d", k, (int)pt[0].x, (int)pt[0].y);
                    FillPath(dc);
                    break;
                case 11:
                    rg = CreateEllipticRgn(120, 120, 220, 200);
                    SelectClipRgn(dc, rg);
                    SetROP2(dc, R2_XORPEN);
                    TextOutA(dc, W / 2, H / 2, str, SL);
                    SetROP2(dc, R2_COPYPEN);
                    SelectClipRgn(dc, NULL);
                    DeleteObject(rg);
                    break;
                }
                SetTextCharacterExtra(dc, 0);
                SetTextJustification(dc, 0, 0);
                say(" s%d,%d f%d", (int)s.cx, (int)s.cy, fit);
                wsprintfA(n, "call%d-%d-%d", few[i], b, c);
                done(n, 1);
            }
            /* a glyph left of its origin */
            clear();
            TextOutA(dc, W / 2, H / 2, "CC", 2);
            wsprintfA(n, "left%d-%d", few[i], b);
            done(n, 1);
            SelectObject(dc, o);
            DeleteObject(h);
        }
}

/* logical units */
static void mapped(void)
{
    static const short e[][4] = { { 1, 1, 2, 2 }, { 1, 1, 1, -1 }, { 1, 1, -1, 1 }, { 1, 1, -1, -1 }, { 1, 1, 2, 1 }, { 2, 2, 3, 3 } };
    char n[60];
    for (int m = 0; m < COUNT(e); m++)
        for (int i = 0; i < COUNT(few); i++) {
            struct want f = { -14, 0, few[i], few[i], 0, 0, 0, 1 };
            clear();
            SetMapMode(dc, MM_ANISOTROPIC);
            SetWindowExtEx(dc, e[m][0], e[m][1], NULL);
            SetViewportExtEx(dc, e[m][2], e[m][3], NULL);
            SetViewportOrgEx(dc, W / 2, H / 2, NULL);
            HFONT h = font(&f), o = SelectObject(dc, h);
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, RGB(255, 0, 0));
            SetTextAlign(dc, TA_UPDATECP);
            MoveToEx(dc, 0, 0, NULL);
            TextOutA(dc, 0, 0, "EiA", 3);
            where();
            SetTextAlign(dc, 0);
            SelectObject(dc, o);
            DeleteObject(h);
            SetViewportOrgEx(dc, 0, 0, NULL);
            SetMapMode(dc, MM_TEXT);
            wsprintfA(n, "map%d-%d", m, few[i]);
            done(n, 1);
        }
}

static int CALLBACK play(HDC to, HANDLETABLE *t, const ENHMETARECORD *r, int n, LPARAM lp)
{
    (void)lp;
    return PlayEnhMetaFileRecord(to, t, r, (UINT)n);
}

/* recorded and played: a font keeps its angle in a metafile */
static void recorded(void)
{
    char n[60];
    for (int i = 0; i < COUNT(few); i++)
        for (int k = 0; k < 2; k++) {
            struct want f = { -18, 0, few[i], few[i], 0, 0, 0, 0 };
            HFONT h = font(&f);
            HDC m = k ? CreateMetaFileA(NULL) : CreateEnhMetaFileA(NULL, NULL, NULL, NULL);
            SelectObject(m, h);
            SetBkMode(m, TRANSPARENT);
            TextOutA(m, W / 2, H / 2, "EAD", 3);
            clear();
            SetBkMode(dc, TRANSPARENT);
            if (k) {
                HMETAFILE mf = CloseMetaFile(m);
                PlayMetaFile(dc, mf);
                DeleteMetaFile(mf);
            } else {
                HENHMETAFILE mf = CloseEnhMetaFile(m);
                ENHMETAHEADER eh;
                GetEnhMetaFileHeader(mf, sizeof eh, &eh);
                RECT r = { eh.rclBounds.left, eh.rclBounds.top, eh.rclBounds.right, eh.rclBounds.bottom };
                say("%d,%d,%d,%d", (int)r.left, (int)r.top, (int)r.right, (int)r.bottom);
                SetRect(&r, 0, 0, 100, 100);
                EnumEnhMetaFile(dc, mf, play, NULL, &r);
                DeleteEnhMetaFile(mf);
            }
            DeleteObject(h);
            wsprintfA(n, "%s-%d", k ? "wmf" : "emf", few[i]);
            done(n, 1);
        }
}

/* a raster font stays upright */
static void raster(void)
{
    static const char path[] = "C:\\ROTPRB.FON";
    char n[60];
    DWORD k;
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, fon[0].d, (DWORD)fon[0].n, &k, NULL);
    CloseHandle(h);
    AddFontResourceA(path);
    face = "Fprb0000";
    for (int i = 0; i < COUNT(few); i++)
        for (int s = 0; s < 2; s++) {
            struct want f = { 16, 0, few[i], few[i], 0, 0, s, s };
            wsprintfA(n, "raster%d-%d", few[i], s);
            draw(n, &f, 0);
        }
    face = "Rotprb";
    RemoveFontResourceA(path);
    DeleteFileA(path);
}

/* upright text in other units */
static const struct { int mode; short wx, wy, vx, vy; } maps[] = {
    { MM_TEXT, 0, 0, 0, 0 }, { MM_LOMETRIC, 0, 0, 0, 0 }, { MM_HIMETRIC, 0, 0, 0, 0 }, { MM_LOENGLISH, 0, 0, 0, 0 }, { MM_HIENGLISH, 0, 0, 0, 0 },
    { MM_TWIPS, 0, 0, 0, 0 }, { MM_ISOTROPIC, 3, 3, 2, 2 }, { MM_ANISOTROPIC, 3, 3, 2, 2 }, { MM_ANISOTROPIC, 4, 4, 7, 7 }, { MM_ANISOTROPIC, 3, 2, 10, 3 },
};

static void set_map(HDC d, int m)
{
    SetMapMode(d, maps[m].mode);
    if (maps[m].wx) {
        SetWindowExtEx(d, maps[m].wx, maps[m].wy, NULL);
        SetViewportExtEx(d, maps[m].vx, maps[m].vy, NULL);
    }
}

/* h pixels in the units of the DC */
static int units(HDC d, int h)
{
    SIZE w, v;
    GetWindowExtEx(d, &w);
    GetViewportExtEx(d, &v);
    return MulDiv(h, w.cy < 0 ? -w.cy : w.cy, v.cy < 0 ? -v.cy : v.cy);
}

static void scales(void)
{
    static const short hs[] = { -10, -23, 31 };
    static const INT dx[] = { 7, 3, 9, 5 };
    char n[60];
    SetBkMode(dc, OPAQUE);
    SetBkColor(dc, RGB(255, 0, 0));
    for (int m = 0; m < COUNT(maps); m++)
        for (int k = 0; k < COUNT(hs) * 4; k++) {   /* plain, bold, italic, with a width */
            const int s = k / COUNT(hs);
            clear();
            set_map(dc, m);
            SetViewportOrgEx(dc, W / 2, H / 2, NULL);
            struct want f = { units(dc, hs[k % COUNT(hs)]), s == 3 ? units(dc, 9) : 0, 0, 0, s == 1 ? 700 : 0, s == 2, 0, 0 };
            HFONT h = font(&f), o = SelectObject(dc, h);
            TEXTMETRICA t;
            metrics();
            GetTextMetricsA(dc, &t);
            say(" m%d o%d", (int)t.tmMaxCharWidth, (int)t.tmOverhang);
            SetTextAlign(dc, TA_UPDATECP);
            MoveToEx(dc, 0, 0, NULL);
            TextOutA(dc, 0, 0, "CEiAC", 5);     /* C starts left of its origin */
            where();
            INT to[4];
            for (int i = 0; i < 4; i++)
                to[i] = units(dc, dx[i] * 2);
            MoveToEx(dc, 0, units(dc, maps[m].mode > MM_TEXT && maps[m].mode < MM_ISOTROPIC ? 60 : -60), NULL);
            ExtTextOutA(dc, 0, 0, 0, NULL, "CABE", 4, to);
            where();
            SetTextAlign(dc, 0);
            SelectObject(dc, o);
            DeleteObject(h);
            SetViewportOrgEx(dc, 0, 0, NULL);
            SetMapMode(dc, MM_TEXT);
            wsprintfA(n, "scale%d-%d-%d", m, hs[k % COUNT(hs)], s);
            done(n, 1);
        }
    /* every cell height and average width: the size it picks */
    for (int v = 1; v < 250; v++) {
        struct want f = { v, 0, 0, 0, 0, 0, 0, 0 }, g = { -v / 4 - 6, v % 41 + 1, 0, 0, 0, 0, 0, 0 };
        HFONT h = font(&f), o = SelectObject(dc, h);
        SIZE z;
        GetTextExtentPoint32A(dc, "EEEEEEEEEE", 10, &z);
        say("%d %d ", (int)z.cx, (int)z.cy);
        SelectObject(dc, h = font(&g));
        GetTextExtentPoint32A(dc, "EEEEEEEEEE", 10, &z);
        say("%d,", (int)z.cx);
        DeleteObject(SelectObject(dc, o));
        if (v % 25 == 24) {
            wsprintfA(n, "sizes%d", v);
            done(n, 0);
        }
    }
}

static int CALLBACK steps(HDC to, HANDLETABLE *t, const ENHMETARECORD *r, int n, LPARAM lp)
{
    (void)to, (void)t, (void)n, (void)lp;
    if (r->iType == EMR_EXTTEXTOUTA || r->iType == EMR_EXTTEXTOUTW) {
        const EMREXTTEXTOUTA *e = (const EMREXTTEXTOUTA *)r;
        const INT *dx = (const INT *)((const char *)r + e->emrtext.offDx);
        say(" b%d,%d,%d,%d d", (int)e->rclBounds.left, (int)e->rclBounds.top, (int)e->rclBounds.right, (int)e->rclBounds.bottom);
        for (DWORD i = 0; i < e->emrtext.nChars; i++)
            say(" %d", dx[i]);
    }
    return 1;
}

/* text recorded in other units and played into other shapes */
static void replayed(void)
{
    static const RECT to[] = { { 0, 0, 100, 100 }, { 20, 10, 300, 120 }, { 5, 5, 60, 160 } };
    static const short hs[][2] = { { -18, 0 }, { 33, 0 }, { -30, 9 } };
    char n[60];
    for (int m = 0; m < COUNT(maps); m++)
        for (int k = 0; k < COUNT(hs) * 2; k++) {
            HDC e = CreateEnhMetaFileA(NULL, NULL, NULL, NULL);
            set_map(e, m);
            struct want f = { units(e, hs[k / 2][0]), units(e, hs[k / 2][1]), 0, 0, k & 1 ? 700 : 0, 0, 0, 0 };
            HFONT h = font(&f);
            HGDIOBJ o = SelectObject(e, h);
            SetBkMode(e, OPAQUE);
            SetBkColor(e, RGB(255, 0, 0));
            TextOutA(e, units(e, 40), units(e, maps[m].mode > MM_TEXT && maps[m].mode < MM_ISOTROPIC ? -30 : 30), "EADBi", 5);
            SelectObject(e, o);
            HENHMETAFILE mf = CloseEnhMetaFile(e);
            ENHMETAHEADER eh;
            GetEnhMetaFileHeader(mf, sizeof eh, &eh);
            say("%d,%d,%d,%d", (int)eh.rclFrame.left, (int)eh.rclFrame.top, (int)eh.rclFrame.right, (int)eh.rclFrame.bottom);
            EnumEnhMetaFile(dc, mf, steps, NULL, &to[0]);
            for (int i = 0; i < COUNT(to); i++) {
                clear();
                PlayEnhMetaFile(dc, mf, &to[i]);
                wsprintfA(n, "replay%d-%d-%d", m, k, i);
                done(n, 1);
            }
            DeleteEnhMetaFile(mf);
            DeleteObject(h);
        }
}

static HBITMAP dib(int bpp)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } b;
    void *p;
    memset(&b, 0, sizeof b);
    b.h.biSize = sizeof b.h;
    b.h.biWidth = W;
    b.h.biHeight = -H;
    b.h.biPlanes = 1;
    b.h.biBitCount = (WORD)bpp;
    int top = bpp < 8 ? (1 << bpp) - 1 : 255;
    for (int i = 1; i < top; i++)
        b.c[i].rgbBlue = (BYTE)i;
    if (bpp > 1)
        b.c[1].rgbBlue = 0, b.c[1].rgbRed = 255;
    b.c[top].rgbRed = b.c[top].rgbGreen = b.c[top].rgbBlue = 255;
    HBITMAP h = CreateDIBSection(NULL, (BITMAPINFO *)&b, DIB_RGB_COLORS, &p, NULL, 0);
    bits = p;
    used = bpp == 16 ? 0x7FFF7FFF : bpp == 32 ? 0xFFFFFF : 0xFFFFFFFF;
    stride = (W * bpp + 31) / 32 * 4;
    return h;
}

static void depths(HBITMAP b8)
{
    static const BYTE bpp[] = { 1, 4, 16, 24, 32 };
    char n[60];
    for (int k = 0; k < COUNT(bpp); k++) {
        HBITMAP b = dib(bpp[k]);
        SelectObject(dc, b);
        for (int i = 0; i < COUNT(few); i++)
            for (int s = 0; s < 2; s++) {
                struct want f = { -22, 0, few[i], few[i], 0, 0, s, s };
                wsprintfA(n, "bpp%d-%d-%d", bpp[k], few[i], s);
                draw(n, &f, s);
            }
        struct want f = { -300, 0, 0, 0, 0, 0, 1, 0 };
        wsprintfA(n, "bpp%d-large", bpp[k]);
        draw(n, &f, 0);
        SelectObject(dc, b8);
        DeleteObject(b);
    }
}

/* Characters pushed together: what is seen of them and of the background
 * (docs/cleanroom/rotated-text.md) */
static void crowded(void)
{
    static const char path[] = "C:\\ROTPRB.FON", *const tx[] = { "EiD", "E", "EE", "B B" };
    static const signed char extra[] = { -3, -8, -10, -12, -15, -18, -20, -21, -22, -30, -60 };
    static const BYTE align[] = { TA_RIGHT, TA_CENTER, TA_RIGHT | TA_UPDATECP };
    char n[60];
    DWORD k;
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(file, fon[0].d, (DWORD)fon[0].n, &k, NULL);
    CloseHandle(file);
    AddFontResourceA(path);
    SetBkColor(dc, RGB(255, 0, 0));
    SetBkMode(dc, OPAQUE);
    for (int i = 0; i < 11; i++) {      /* upright in four styles, turned, a raster font in two */
        const int fixed = i > 8;
        struct want f = { fixed ? 16 : -24, 0, i > 3 && !fixed ? (i - 3) * 450 : 0, 0, i & 1 && (i < 4 || fixed) ? 700 : 400, i < 4 && i & 2, 0, 0 };
        f.ori = f.esc;
        face = fixed ? "Fprb0000" : "Rotprb";
        HFONT h = font(&f), o = SelectObject(dc, h);
        for (int t = 0; t < COUNT(tx); t++)
            for (int e = 0; e < COUNT(extra); e++)
                for (int a = -2; a < COUNT(align); a++) {
                    INT dx[3] = { 20, extra[e], extra[e] };
                    SIZE z;
                    if (a && (i & 1 || t))
                        continue;
                    clear();
                    SetTextAlign(dc, a < 0 ? 0 : align[a]);
                    MoveToEx(dc, W / 2, H / 2, NULL);
                    if (a > -2)
                        SetTextCharacterExtra(dc, extra[e]);
                    GetTextExtentPoint32A(dc, tx[t], lstrlenA(tx[t]), &z);
                    ExtTextOutA(dc, W / 2, H / 2, 0, NULL, tx[t], (UINT)lstrlenA(tx[t]), a > -2 ? NULL : dx);
                    SetTextCharacterExtra(dc, 0);
                    say("s%d,%d", (int)z.cx, (int)z.cy);
                    where();
                    wsprintfA(n, "crowd%d-%d-%d-%d", i, t, extra[e], a);
                    done(n, 1);
                }
        SetTextAlign(dc, 0);
        SelectObject(dc, o);
        DeleteObject(h);
    }
    face = "Rotprb";
    RemoveFontResourceA(path);
    DeleteFileA(path);
}

/* the points of the characters' outlines, from GetGlyphOutline and from a path */
static void outlines(void)
{
    static BYTE buf[4000];
    static POINT at[400];
    static BYTE type[400];
    MAT2 unit = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };     /* not const: Windows 98 fails with one it cannot write to */
    char n[60];
    for (int i = 0; i < 12; i++) {
        struct want f = { i % 3 == 0 ? -11 : i % 3 == 1 ? -24 : -90, 0, i > 5 ? 300 : 0, i > 5 ? 300 : 0, 400, i / 3 & 1, 0, 0 };
        HFONT h = font(&f), o = SelectObject(dc, h);
        for (int c = 0; c < SL; c++) {
            GLYPHMETRICS g = { 0 };
            DWORD size = GetGlyphOutlineA(dc, (BYTE)str[c], GGO_NATIVE, &g, sizeof buf, buf, &unit);
            say("%d %dx%d at %d,%d ", (int)size, (int)g.gmBlackBoxX, (int)g.gmBlackBoxY, (int)g.gmptGlyphOrigin.x, (int)g.gmptGlyphOrigin.y);
            if (size <= sizeof buf)
                say("%08lx", crc(0, buf, (int)size));
            wsprintfA(n, "outline%d-%c", i, str[c]);
            done(n, 0);
        }
        SetBkMode(dc, TRANSPARENT);
        BeginPath(dc);
        TextOutA(dc, 20, 20, str, SL);
        EndPath(dc);
        int k = GetPath(dc, at, type, COUNT(at));
        AbortPath(dc);
        say("%d", k);
        if (k > 0 && k <= COUNT(at))
            say(" %08lx %08lx", crc(0, at, k * (int)sizeof at[0]), crc(0, type, k));
        wsprintfA(n, "outline%d-path", i);
        done(n, 0);
        SelectObject(dc, o);
        DeleteObject(h);
    }
}

/* GetGlyphOutline with a matrix (docs/cleanroom/glyph-outlines.md) */
static void matrices(void)
{
    /* eM11, eM12, eM21, eM22 in 16.16 */
    static const int m[][4] = {
        { 131072, 0, 0, 65536 }, { 32768, 0, 0, 32768 }, { 65536, 0, 0, -65536 }, { -65536, 0, 0, 65536 },
        { 0, 65536, -65536, 0 }, { 56756, 32768, -32768, 56756 }, { 46341, 46341, -46341, 46341 }, { 65536, 0, 16384, 65536 },
        { 65536, 0, 65536, 65536 }, { 65536, 65536, 0, 65536 }, { 100000, 0, 0, 77777 }, { 70000, 12345, -23456, 50000 },
        { 655360, 0, 0, 655360 }, { 2000, 0, 0, 2000 }, { 65536, 0, 0, 2700 }, { 0, 0, 0, 0 }, { 65536, 65536, 65536, 65536 },
    };
    static const struct want fs[] = {
        { -24, 0, 0, 0, 400, 0, 0, 0 }, { -37, 0, 0, 0, 700, 0, 0, 0 }, { -24, 0, 300, 300, 400, 0, 0, 0 },
        { -24, 0, 0, 0, 400, 1, 0, 0 }, { -24, 20, 300, 300, 700, 1, 0, 0 }, { -24, 0, 450, 450, 400, 0, 0, 0 },
        { -300, 0, 0, 0, 400, 0, 0, 0 },
    };
    static BYTE buf[40000];
    char n[60];
    for (int i = 0; i < COUNT(fs); i++) {
        HFONT h = font(&fs[i]), o = SelectObject(dc, h);
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < COUNT(m); k++) {
                for (int f = GGO_METRICS; f <= GGO_NATIVE; f++) {
                    GLYPHMETRICS g = { 0 };
                    MAT2 a;
                    memcpy(&a, m[k], sizeof a);
                    DWORD size = GetGlyphOutlineA(dc, "EC "[c], (UINT)f, &g, 0, NULL, &a);
                    say("%d %dx%d at %d,%d inc %d,%d ", (int)size, (int)g.gmBlackBoxX, (int)g.gmBlackBoxY, (int)g.gmptGlyphOrigin.x,
                        (int)g.gmptGlyphOrigin.y, g.gmCellIncX, g.gmCellIncY);
                    if (size && size <= sizeof buf && GetGlyphOutlineA(dc, "EC "[c], (UINT)f, &g, size, buf, &a) == size)
                        say("%08lx ", crc(0, buf, (int)size));
                }
                wsprintfA(n, "matrix%d-%d-%d", i, c, k);
                done(n, 0);
            }
        SelectObject(dc, o);
        DeleteObject(h);
    }
}

/* SetTextJustification (docs/cleanroom/justification.md): the extents, the
 * places the first ones leave to the text drawn after them, the text */
static void justified(void)
{
    static const short js[][2] = {
        { -1, 1 }, { -1, 2 }, { -3, 2 }, { -5, 2 }, { -4, 3 }, { -5, 3 }, { -10, 3 }, { -20, 3 }, { -60, 3 }, { -150, 3 },
        { -9, 4 }, { -3, 8 }, { 3, 2 }, { 10, 3 }, { 7, 4 },
    };
    static const char *const tx[] = { "i i i i", "i  iE i", "EiE", " i i " };
    static const short extra[] = { 0, -2, 3 };
    static const char path[] = "C:\\ROTPRB.FON";
    char n[60];
    DWORD k;
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(file, fon[0].d, (DWORD)fon[0].n, &k, NULL);
    CloseHandle(file);
    AddFontResourceA(path);
    for (int i = 0; i < 4; i++) {
        struct want f = { i == 3 ? 16 : -24, 0, i == 2 ? 300 : 0, i == 2 ? 300 : 0, i == 1 ? 700 : 400, 0, 0, 0 };
        face = i == 3 ? "Fprb0000" : "Rotprb";
        HFONT h = font(&f), o = SelectObject(dc, h);
        for (int t = 0; t < COUNT(tx); t++)
            for (int j = 0; j < COUNT(js); j++)
                for (int e = 0; e < (i == 0 || i == 3 ? COUNT(extra) : 1); e++) {
                    const int len = lstrlenA(tx[t]);
                    INT w[8] = { 0 };
                    int fit = 0;
                    SIZE z, all;
                    clear();
                    MoveToEx(dc, W / 2, H / 2, NULL);
                    SetTextAlign(dc, TA_UPDATECP);
                    SetTextCharacterExtra(dc, extra[e]);
                    SetTextJustification(dc, js[j][0], js[j][1]);
                    GetTextExtentPoint32A(dc, tx[t], len, &z);
                    GetTextExtentExPointA(dc, tx[t], len, 1000, &fit, w, &all);
                    ExtTextOutA(dc, 0, 0, 0, NULL, tx[t], (UINT)len, NULL);
                    SetTextJustification(dc, 0, 0);
                    SetTextCharacterExtra(dc, 0);
                    SetTextAlign(dc, 0);
                    say("s%d,%d all %d fit %d", (int)z.cx, (int)z.cy, (int)all.cx, fit);
                    for (int c = 0; c < len; c++)
                        say(" %d", w[c]);
                    where();
                    wsprintfA(n, "just%d-%d-%d,%d-%d", i, t, js[j][0], js[j][1], extra[e]);
                    done(n, 1);
                }
        SelectObject(dc, o);
        DeleteObject(h);
    }
    face = "Rotprb";
    RemoveFontResourceA(path);
    DeleteFileA(path);
}

/* Characters of more than 255 pixels: a part of the text is on the bitmap
 * (docs/cleanroom/large-text.md) */
static void large(void)
{
    static const short hs[] = { -230, -251, 256, -400, 700, -1000 }, es[] = { 0, 300, 900, 2000 };
    static const short ws[][2] = { { -20, 200 }, { -60, 400 }, { -400, 20 }, { 300, 300 }, { -10, 3000 }, { -300, 2000 } };
    static BYTE buf[70000];
    static const INT dx[] = { 90, 60, 0, 120 };
    MAT2 unit = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    char n[60];
    for (int i = 0; i < COUNT(hs) + COUNT(ws); i++)
        for (int k = 0; k < COUNT(es) * 4; k++) {
            const int s = k & 3, e = es[k >> 2], wide = i - COUNT(hs), h = wide < 0 ? hs[i] : ws[wide][0], m = h < 0 ? -h : h;
            struct want f = { h, wide < 0 ? 0 : ws[wide][1], e, e, s & 1 ? 700 : 400, s >> 1, s == 0, s == 3 };
            if (wide >= 0 && s)
                continue;
            HFONT t = font(&f), o = SelectObject(dc, t);
            metrics();
            clear();
            SetBkColor(dc, RGB(255, 0, 0));
            SetBkMode(dc, s < 2 ? OPAQUE : TRANSPARENT);
            SetTextAlign(dc, TA_BASELINE);
            TextOutA(dc, W / 2 - (k & 7) * m / 9, H / 2 + (e == 2000 ? -m / 4 : m / 4), "CEiD", 4);
            SetTextAlign(dc, 0);
            SelectObject(dc, o);
            DeleteObject(t);
            wsprintfA(n, "large%dx%d-%d-%d", h, f.w, e, s);
            done(n, 1);
        }
    for (int i = 0; i < 2; i++) {
        struct want f = { i ? -600 : -300, 0, i ? 300 : 0, i ? 300 : 0, 0, 0, 0, 0 };
        HFONT t = font(&f), o = SelectObject(dc, t);
        for (int c = 0; c < 9; c++) {
            RECT q = { 60, 90, 200, 230 };
            GLYPHMETRICS g = { 0 };
            SIZE z = { 0, 0 };
            DWORD size;
            int fit = 0, w[4] = { 0 };
            clear();
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, RGB(255, 0, 0));
            switch (c) {
            case 0: ExtTextOutA(dc, 10, 10, ETO_CLIPPED, &q, "EiD", 3, NULL); break;
            case 1: ExtTextOutA(dc, 10, 10, ETO_CLIPPED | ETO_OPAQUE, &q, "EiD", 3, dx); break;
            case 2: SetBkMode(dc, TRANSPARENT); ExtTextOutA(dc, 10, 40, 0, NULL, "iEiD", 4, dx); break;
            case 3: SetTextCharacterExtra(dc, -100); GetTextExtentPoint32A(dc, "EiD", 3, &z); TextOutA(dc, 10, 10, "EiD", 3); break;
            case 4: GetTextExtentExPointA(dc, "EiD", 3, 400, &fit, w, &z); break;
            case 5: case 6: case 7:
                size = GetGlyphOutlineA(dc, 'E', c == 5 ? GGO_BITMAP : c == 6 ? GGO_NATIVE : GGO_METRICS, &g, sizeof buf, buf, &unit);
                say("%d %dx%d at %d,%d inc %d,%d", (int)size, (int)g.gmBlackBoxX, (int)g.gmBlackBoxY, (int)g.gmptGlyphOrigin.x,
                    (int)g.gmptGlyphOrigin.y, g.gmCellIncX, g.gmCellIncY);
                if (c < 7 && size <= sizeof buf)
                    say(" %08lx", crc(0, buf, (int)size));
                break;
            case 8:
                for (int k = 0; k < 3; k++) {       /* a region of parts */
                    HRGN rg = CreateRectRgn(20 + 90 * k, 30 + 50 * k, 80 + 90 * k, 180 + 50 * k);
                    ExtSelectClipRgn(dc, rg, k ? RGN_OR : RGN_COPY);
                    DeleteObject(rg);
                }
                TextOutA(dc, 10, 10, "ED", 2);
                SelectClipRgn(dc, NULL);
                break;
            }
            SetTextCharacterExtra(dc, 0);
            say(" s%d,%d f%d %d,%d,%d", (int)z.cx, (int)z.cy, fit, w[0], w[1], w[2]);
            wsprintfA(n, "largecall%d-%d", i, c);
            done(n, 1);
        }
        SelectObject(dc, o);
        DeleteObject(t);
    }
}

void __stdcall start(void)
{
    static const char path[] = "C:\\ROTPRB.TTF";
    DWORD k;
    case_switches("ROTPRB", OPEN_ALWAYS);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, ttf, sizeof ttf, &k, NULL);
    CloseHandle(h);
    if (!AddFontResourceA(path))
        note("ROTPRB: the font is not added");
    dc = CreateCompatibleDC(NULL);
    HBITMAP b8 = dib(8);
    HGDIOBJ old = SelectObject(dc, b8);
    angles();
    styles();
    calls();
    mapped();
    recorded();
    raster();
    scales();
    replayed();
    large();
    crowded();
    outlines();
    matrices();
    justified();
    depths(b8);
    SelectObject(dc, old);
    DeleteObject(b8);
    DeleteDC(dc);
    RemoveFontResourceA(path);
    DeleteFileA(path);
    cases_end("ROTPRB", ncase == (int)(sizeof se / sizeof se[0]));
}
