/* FONTPRB.EXE - raster fonts on Windows 98 and win98rw: which size a
 * request gets, how it is enlarged, its metrics and widths, and the
 * pixels of the text. The fonts are its own (mkfont.py), the same on both
 * systems. Each case logs
 *   FONT <case> <crc32> <text>
 * The log goes to C:\FONTPRB.LOG and to port E9h, the emulator's debug
 * console; with /T to port E9h alone; /A adds the pictures and the
 * system's own fonts. With /C every case is checked against fontref.h,
 * the checksums of Windows 98 SE (and for the known differences those of
 * win98rw), and only the changed ones are logged; it ends
 * "FONTPRB: PASS" or "FONTPRB: FAIL" (docs/cleanroom/raster-fonts.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#include "fontprb.h"
#include "rotprb.h"
#include "fontref.h"
#define REFS ((int)(sizeof se / sizeof se[0]))

#define W 400
#define H 160

static HANDLE log_file;
static int all, check, same, known, bad, ncase;
static char text[4096];
static int len;
static HDC dc;
static DWORD *px;
static BYTE *px8;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    char *p = d;
    const char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static DWORD tab[256];
static DWORD crc(DWORD c, const void *data, int n)
{
    const BYTE *p = data;
    if (!tab[1])
        for (DWORD i = 0; i < 256; i++) {
            tab[i] = i;
            for (int k = 0; k < 8; k++)
                tab[i] = tab[i] >> 1 ^ (tab[i] & 1 ? 0xEDB88320 : 0);
        }
    while (n--)
        c = c >> 8 ^ tab[(c ^ *p++) & 0xFF];
    return c;
}

/* adds to the case's text */
static void say(const char *f, ...)
{
    char t[512];
    va_list a;
    va_start(a, f);
    wvsprintfA(t, f, a);
    va_end(a);
    int n = lstrlenA(t);
    if (len + n < (int)sizeof text - 1) {
        lstrcpyA(text + len, t);
        len += n;
    }
}

/* ends the case: its text and, if pic, the bitmap's w x h pixels */
static void done(const char *name, int pic, int w, int h)
{
    static char out[4300];
    DWORD c = crc(0xFFFFFFFF, text, len);
    for (int y = 0; pic && y < h; y++)
        c = px ? crc(c, px + y * W, w * 4) : crc(c, px8 + y * W, w);
    c = ~c;
    const int i = ncase++;
    if (check) {
        DWORD want = i < REFS ? se[i] : ~c;
        for (int k = 0; want != c && k < (int)(sizeof ours / sizeof ours[0]); k++)
            if (ours[k].i == i && ours[k].crc == c) {
                known++;
                goto end;
            }
        if (want == c) {
            same++;
            goto end;
        }
        if (++bad > 40)
            goto end;
    }
    wsprintfA(out, "FONT %s %08lx ", name, c);
    lstrcatA(out, text);
    note(out);
    if (all && pic)
        for (int y = 0; y < h; y++) {
            int e = 0;
            for (int x = 0; x < w; x++) {
                DWORD v = px ? px[y * W + x] & 0xFFFFFF : px8[y * W + x];
                out[x] = v == (px ? 0xFFFFFF : 255) ? '.' : v == 0 ? '#' : v == (px ? 0x00FF00u : 2u) ? 'g' : 'o';
                if (out[x] != '.')
                    e = x + 1;
            }
            out[e] = 0;
            note(out);
        }
end:
    len = 0;
    text[0] = 0;
}

static void clear(void)
{
    RECT r = { 0, 0, W, H };
    FillRect(dc, &r, GetStockObject(WHITE_BRUSH));
}

/* Windows 98 prefers an enlarged font it still has in memory, so each case
 * gets a font of its own: the file of fonts f with another name in it */
static char cur[12] = "Fprb0000", path[24];
static void add(int f)
{
    static BYTE b[65536];
    static int serial;
    DWORD k;
    wsprintfA(cur, "Fprb%04d", ++serial);
    memcpy(b, fon[f].d, (size_t)fon[f].n);
    for (int i = 0; i + 8 <= fon[f].n; i++)
        if (b[i] == 'F' && b[i + 1] == 'p' && b[i + 2] == 'r' && b[i + 3] == 'b' && b[i + 4] == '0')
            memcpy(b + i, cur, 8);
    wsprintfA(path, "C:\\%s.FON", cur);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    WriteFile(h, b, (DWORD)fon[f].n, &k, NULL);
    CloseHandle(h);
    if (!AddFontResourceA(path))
        say("not added ");
}
static void drop(void)
{
    RemoveFontResourceA(path);
    DeleteFileA(path);
}

struct want { int f, h, w, wt, it, ul, so, cs, op, q, pf; const char *face; };

static HFONT font(const struct want *f)
{
    add(f->f);
    return CreateFontA(f->h, f->w, 0, 0, f->wt, (DWORD)f->it, (DWORD)f->ul, (DWORD)f->so, (DWORD)f->cs, (DWORD)f->op, 0,
                       (DWORD)f->q, (DWORD)f->pf, f->face ? f->face : cur);
}

static const char str[] = "! 0A9@/BC";
#define SL ((int)sizeof str - 1)

static void metrics(void)
{
    TEXTMETRICA t;
    SIZE s;
    int w[4];
    char f[40] = "?";
    GetTextMetricsA(dc, &t);
    GetTextFaceA(dc, sizeof f, f);
    say("%s h%d a%d d%d i%d e%d av%d mx%d w%d ov%d %d%d%d", lstrcmpA(f, cur) ? f : "ok", (int)t.tmHeight, (int)t.tmAscent, (int)t.tmDescent, (int)t.tmInternalLeading,
        (int)t.tmExternalLeading, (int)t.tmAveCharWidth, (int)t.tmMaxCharWidth, (int)t.tmWeight, (int)t.tmOverhang,
        t.tmItalic != 0, t.tmUnderlined != 0, t.tmStruckOut != 0);
    say(" c%x-%x,%x,%x p%x s%d %dx%d", (BYTE)t.tmFirstChar, (BYTE)t.tmLastChar, (BYTE)t.tmDefaultChar, (BYTE)t.tmBreakChar,
        t.tmPitchAndFamily, t.tmCharSet, (int)t.tmDigitizedAspectX, (int)t.tmDigitizedAspectY);
    GetTextExtentPoint32A(dc, str, SL, &s);
    say(" x%dx%d", (int)s.cx, (int)s.cy);
    GetTextExtentPoint32A(dc, "A", 1, &s);
    w[0] = w[1] = w[2] = w[3] = -1;
    GetCharWidthA(dc, '!', '!', w);
    GetCharWidthA(dc, 'A', 'B', w + 1);
    GetCharWidthA(dc, 'z', 'z', w + 3);
    say(" A%d !%d A%d B%d z%d", (int)s.cx, w[0], w[1], w[2], w[3]);
}

static void one(const char *name, const struct want *f)
{
    HFONT h = font(f), o = SelectObject(dc, h);
    metrics();
    SelectObject(dc, o);
    DeleteObject(h);
    drop();
    done(name, 0, 0, 0);
}

/* the text drawn; the size of the picture follows the font */
static void draw(const char *name, const struct want *f)
{
    HFONT h = font(f), o = SelectObject(dc, h);
    TEXTMETRICA t;
    metrics();
    GetTextMetricsA(dc, &t);
    clear();
    TextOutA(dc, 5, 3, str, SL);
    SelectObject(dc, o);
    DeleteObject(h);
    drop();
    done(name, 1, W, min(H, t.tmHeight + 8));
}

enum { ONE, MANY, FIX, BOLD, DOS, ITALIC, REVERSE, FONTS, TALL = FONTS, HIGH, NATURAL };    /* fon */
static const BYTE own_cs[FONTS] = { [DOS] = OEM_CHARSET };

static void sizes(void)
{
    char n[60];
    for (int k = 0; k < FONTS; k++)
        for (int h = k < 2 ? -110 : -50; h <= (k < 2 ? 140 : 62); h += k < 4 ? 1 : 4) {
            struct want f = { k, h, 0, 400, k == ITALIC, 0, 0, own_cs[k], 0, 0, 0, NULL };
            wsprintfA(n, "h-%c%d", fon[k].id, h);
            one(n, &f);
        }
    static const short hs[][5] = { { 0, 16, 32, 50, 0 }, { 0, 13, 26, -30, 50 }, { 0, 30, 0, 0, 0 } };
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 5 && (!i || hs[k][i]); i++)
            for (int w = 1; w <= 62; w += w < 32 ? 1 : 3) {
                struct want f = { k, hs[k][i], w, 400, 0, 0, 0, 0, 0, 0, 0, NULL };
                wsprintfA(n, "w-%c%d-%d", fon[k].id, hs[k][i], w);
                one(n, &f);
            }
    static const short neg[] = { -1, -7, -14, -21, -40 };
    for (int i = 0; i < 5; i++) {
        struct want f = { ONE, 32, neg[i], 400, 0, 0, 0, 0, 0, 0, 0, NULL };
        wsprintfA(n, "w-O32-%d", neg[i]);
        one(n, &f);
    }
}

/* what the quality, precision, character set, pitch and weight change */
static void choice(void)
{
    char n[60];
    static const short hs[] = { 12, 16, 24, 32, 48, -13, -26, -39 };
    for (int q = 0; q < 4; q++)
        for (int i = 0; i < 8; i++)
            for (int k = 0; k < 2; k++)
                for (int w = 0; w < 40; w += 21) {
                    struct want f = { k, hs[i], w, 400, 0, 0, 0, 0, 0, q, 0, NULL };
                    wsprintfA(n, "q%d-%c%d-%d", q, fon[k].id, hs[i], w);
                    one(n, &f);
                }
    for (int p = 1; p < 9; p++)
        for (int i = 2; i < 5; i++) {
            struct want f = { i & 1, hs[i], 0, 400, 0, 0, 0, 0, p, 0, 0, NULL };
            if (p == OUT_TT_ONLY_PRECIS)        /* the system's own TrueType fonts */
                continue;
            wsprintfA(n, "prec%d-%c%d", p, fon[i & 1].id, hs[i]);
            one(n, &f);
        }
    for (int k = 0; k < REVERSE; k++)
        for (int c = 0; c < 2; c++)
            for (int wt = 0; wt <= 900; wt += 100)
                for (int h = 16; h <= 32; h += 16) {
                    struct want f = { k, h, 0, wt, 0, 0, 0, c ? DEFAULT_CHARSET : own_cs[k], 0, 0, 0, NULL };
                    if ((c || k > BOLD) && wt % 400)
                        continue;
                    wsprintfA(n, "wt%d-%c%d-%d", wt, fon[k].id, h, c);
                    one(n, &f);
                }
}

static void styles(const char *pre, int few)
{
    char n[60];
    static const short sz[][2] = { { 16, 0 }, { 32, 0 }, { 32, 21 }, { 48, 0 }, { 16, 14 }, { 16, 21 }, { 48, 7 }, { 13, 0 }, { 26, 0 },
                                   { 39, 0 }, { 20, 18 }, { 64, 0 }, { 26, 18 } };
    for (int k = 0; k < (few ? 2 : REVERSE); k++)
        for (int i = 0; i < (k == ONE && !few ? 13 : 3); i++)
            for (int s = 0; s < (k == ONE && !few ? 16 : 11); s++) {
                struct want f = { k, sz[i][0], sz[i][1], s & 1 ? 700 : 400, s >> 1 & 1, s >> 2 & 1, s >> 3 & 1, own_cs[k], 0, 0, 0, NULL };
                wsprintfA(n, "%s-%c%dx%d-%s%s%s%s", pre, fon[k].id, sz[i][0], sz[i][1], s & 1 ? "b" : "", s & 2 ? "i" : "",
                          s & 4 ? "u" : "", s & 8 ? "s" : "");
                draw(n, &f);
            }
}

/* the calls that draw and measure */
static void calls(void)
{
    char n[60];
    static const INT dx[SL] = { 20, 9, 30, 12, 25, 40, 3, 31, 17 };
    static const short sz[][2] = { { 16, 0 }, { 32, 0 }, { 48, 0 }, { 32, 21 } };
    for (int i = 0; i < 4; i++)
        for (int b = 0; b < 4; b++) {
            struct want f = { ONE, sz[i][0], sz[i][1], b & 1 ? 700 : 400, b >> 1, 0, 0, 0, 0, 0, 0, NULL };
            HFONT h = font(&f), o = SelectObject(dc, h);
            RECT r = { 30, 10, 111, 35 };
            for (int c = 0; c < 14; c++) {
                int w[4] = { -7, -7, -7, -7 }, fit = -7;
                SIZE s = { 0, 0 };
                ABC abc[2] = { { 0 } };
                clear();
                SetTextColor(dc, c & 1 ? RGB(0, 255, 0) : 0);
                SetBkColor(dc, RGB(255, 255, 0));
                SetBkMode(dc, OPAQUE);
                switch (c) {
                case 0: ExtTextOutA(dc, 5, 5, 0, NULL, str, SL, dx); break;
                case 1: SetBkMode(dc, TRANSPARENT); ExtTextOutA(dc, 5, 5, 0, NULL, str, SL, dx); break;
                case 2: ExtTextOutA(dc, 5, 5, ETO_CLIPPED, &r, str, SL, NULL); break;
                case 3: ExtTextOutA(dc, 5, 5, ETO_CLIPPED | ETO_OPAQUE, &r, str, SL, NULL); break;
                case 4: SetTextAlign(dc, TA_RIGHT | TA_BOTTOM); TextOutA(dc, 300, 70, str, SL); break;
                case 5: SetTextAlign(dc, TA_CENTER | TA_BASELINE); TextOutA(dc, 200, 70, str, SL); break;
                case 6: SetTextCharacterExtra(dc, 3); GetTextExtentPoint32A(dc, str, SL, &s); TextOutA(dc, 5, 5, str, SL); break;
                case 7: SetTextCharacterExtra(dc, -2); GetTextExtentPoint32A(dc, str, SL, &s); TextOutA(dc, 5, 5, str, SL); break;
                case 8: SetTextJustification(dc, 9, 2); GetTextExtentPoint32A(dc, "A B C", 5, &s); TextOutA(dc, 5, 5, "A B C", 5); break;
                case 9: SetTextAlign(dc, TA_UPDATECP); MoveToEx(dc, 7, 5, NULL); TextOutA(dc, 0, 0, "A@", 2); TextOutA(dc, 0, 0, "/B", 2); break;
                case 10: GetCharABCWidthsA(dc, 'A', 'B', abc); break;
                case 11: GetTextExtentExPointA(dc, str, 4, 50, &fit, w, &s); break;
                case 12: { MAT2 m = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } }; GLYPHMETRICS g = { 0 };
                    s.cx = (LONG)GetGlyphOutlineA(dc, 'A', GGO_METRICS, &g, 0, NULL, &m);
                    s.cy = (LONG)GetGlyphOutlineA(dc, 'A', GGO_BITMAP, &g, 0, NULL, &m);
                    break; }
                case 13: SetBkMode(dc, TRANSPARENT); SetROP2(dc, R2_XORPEN); TextOutA(dc, 5, 5, str, SL); break;
                }
                POINT p;
                GetCurrentPositionEx(dc, &p);
                say("s%d,%d f%d w%d,%d,%d,%d p%d abc%d,%d,%d,%d", (int)s.cx, (int)s.cy, fit, w[0], w[1], w[2], w[3], (int)p.x, abc[0].abcA,
                    (int)abc[0].abcB, abc[0].abcC, (int)abc[1].abcB);
                SetROP2(dc, R2_COPYPEN);
                SetBkMode(dc, OPAQUE);
                SetTextColor(dc, 0);
                SetBkColor(dc, RGB(255, 255, 255));
                SetTextAlign(dc, 0);
                SetTextCharacterExtra(dc, 0);
                SetTextJustification(dc, 0, 0);
                MoveToEx(dc, 0, 0, NULL);
                wsprintfA(n, "call%d-%dx%d-%d", c, sz[i][0], sz[i][1], b);
                done(n, 1, W, H);
            }
            SelectObject(dc, o);
            DeleteObject(h);
            drop();
        }
}

/* logical units */
static void mapped(void)
{
    char n[60];
    static const short e[][4] = { { 1, 1, 2, 2 }, { 1, 1, 3, 3 }, { 2, 2, 1, 1 }, { 1, 1, 2, 1 }, { 1, 1, 1, 2 }, { 3, 3, 4, 4 }, { 1, 1, 3, 2 },
                                  { 100, 100, 250, 250 }, { 1, 1, 1, -1 }, { 1, 1, -1, 1 } };
    static const short hw[][2] = { { 16, 0 }, { -13, 0 }, { 32, 0 }, { 16, 14 }, { 0, 0 }, { 24, 7 } };
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 10; i++)
            for (int j = 0; j < 6; j++) {
                struct want f = { k, hw[j][0], hw[j][1], 400, 0, 0, 0, 0, 0, 0, 0, NULL };
                SetMapMode(dc, MM_ANISOTROPIC);
                SetWindowExtEx(dc, e[i][0], e[i][1], NULL);
                SetViewportExtEx(dc, e[i][2], e[i][3], NULL);
                HFONT h = font(&f), o = SelectObject(dc, h);
                metrics();
                SetMapMode(dc, MM_TEXT);
                clear();
                SetMapMode(dc, MM_ANISOTROPIC);
                SetViewportOrgEx(dc, 20, 60, NULL);
                SetBkMode(dc, TRANSPARENT);
                TextOutA(dc, 1, 1, str, SL);
                SetBkMode(dc, OPAQUE);
                SetViewportOrgEx(dc, 0, 0, NULL);
                SetMapMode(dc, MM_TEXT);
                SelectObject(dc, o);
                DeleteObject(h);
                drop();
                wsprintfA(n, "map%d-%c%dx%d", i, fon[k].id, hw[j][0], hw[j][1]);
                done(n, 1, W, H);
            }
}

static int CALLBACK listed(const LOGFONTA *l, const TEXTMETRICA *t, DWORD type, LPARAM lp)
{
    say("[%d %d %d i%d cs%d o%d c%d q%d p%x %s h%d t%d]", (int)l->lfHeight, (int)l->lfWidth, (int)l->lfWeight, l->lfItalic, l->lfCharSet,
        l->lfOutPrecision, l->lfClipPrecision, l->lfQuality, l->lfPitchAndFamily, lstrcmpA(l->lfFaceName, cur) ? l->lfFaceName : "ok", (int)t->tmHeight, (int)type);
    return 1;
}

static void lists(void)
{
    char n[60];
    for (int k = 0; k < FONTS; k++) {
        add(k);
        EnumFontFamiliesA(dc, cur, listed, 0);
        drop();
        wsprintfA(n, "enum-%c", fon[k].id);
        done(n, 0, 0, 0);
    }
}

/* the system's own: they differ, so this is only to read */
static void own(void)
{
    static const char *const f[] = { "System", "MS Sans Serif", "MS Serif", "Courier", "Fixedsys", "Terminal", "Small Fonts" };
    char n[60];
    for (int k = 0; k < 7; k++)
        for (int h = -40; h <= 100; h += h < 40 ? 1 : 5) {
            struct want w = { ONE, h, 0, 400, 0, 0, 0, k == 5 ? 255 : 0, 0, 0, 0, f[k] };
            wsprintfA(n, "own-%c%d", k == 6 ? 's' : k == 2 ? 'R' : f[k][0], h);
            one(n, &w);
        }
}

/* Characters of more than 255 pixels: a part of the text is on the bitmap.
 * The system's TrueType font, which takes over at some size, is another on
 * each system: that it does is all that is logged. */
static void part(int k, int h, int w, int s)
{
    struct want f = { TALL + k, h, w, s & 1 ? 700 : 400, s >> 1 & 1, s >> 2 & 1, s >> 3 & 1, 0, 0, 0, 0, NULL };
    HFONT t = font(&f), o = SelectObject(dc, t);
    char n[60];
    clear();
    GetTextFaceA(dc, sizeof n, n);
    if (!lstrcmpA(n, cur)) {
        TEXTMETRICA m;
        metrics();
        GetTextMetricsA(dc, &m);
        SetBkColor(dc, RGB(255, 255, 0));
        SetTextAlign(dc, s & 1 ? TA_BOTTOM : 0);
        TextOutA(dc, 5 - (s & 3) * (int)m.tmAveCharWidth, s & 1 ? H - 10 : -(int)m.tmHeight / 4, "A9@/BC", 6);
        SetTextAlign(dc, 0);
        SetBkColor(dc, RGB(255, 255, 255));
    } else
        say("TrueType");
    SelectObject(dc, o);
    DeleteObject(t);
    drop();
    wsprintfA(n, "large-%c%dx%d-%d", fon[TALL + k].id, h, w, s);
    done(n, 1, W, H);
}

static void large(void)
{
    static const short hs[3][14] = { { 36, 108, 180, 220, 252, 254, 288, 300, 340, 342, 400, -240, -330 },
                                     { 100, 130, 200, 260, 390, 520, 900, 1100, -110, -330 },
                                     { 100, 237, 238, 300, 380, 600, 900, 2400, -260, -520 } };
    static const short ws[] = { 10, 40, 60, 90, 150, 300 };
    static const char tt[] = "C:\\FONTPRB.TTF";     /* a disk of win98rw may have no other TrueType font */
    DWORD z;
    HANDLE h = CreateFileA(tt, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, ttf, sizeof ttf, &z, NULL);
    CloseHandle(h);
    if (!AddFontResourceA(tt))
        note("FONTPRB: the TrueType font is not added");
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 14 && hs[k][i]; i++)
            for (int s = 0; s < 16; s += s < 4 ? 1 : 5)
                part(k, hs[k][i], 0, s);
        for (int i = 0; i < 6; i++)
            part(k, k == 2 ? 300 : 130, ws[i], i & 3);
    }
    RemoveFontResourceA(tt);
    DeleteFileA(tt);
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
    for (int i = 1; i < 255; i++)
        b.c[i].rgbBlue = (BYTE)i;
    b.c[1].rgbBlue = 0, b.c[1].rgbRed = b.c[1].rgbGreen = 255;
    b.c[2].rgbBlue = 0, b.c[2].rgbGreen = 255;
    b.c[255].rgbRed = b.c[255].rgbGreen = b.c[255].rgbBlue = 255;
    HBITMAP h = CreateDIBSection(NULL, (BITMAPINFO *)&b, DIB_RGB_COLORS, &p, NULL, 0);
    px = bpp == 32 ? p : NULL;
    px8 = p;
    return h;
}

void __stdcall start(void)
{
    int port = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (*p == '/') {
            if (p[1] == 'A') all = 1;
            if (p[1] == 'C') check = 1;
            if (p[1] == 'T') port = 1;
        }
    if (!port) {
        log_file = CreateFileA("C:\\FONTPRB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = NULL;
        else
            SetFilePointer(log_file, 0, NULL, FILE_END);
    }
    dc = CreateCompatibleDC(NULL);
    HBITMAP b32 = dib(32);
    HGDIOBJ old = SelectObject(dc, b32);
    lists();
    sizes();
    choice();
    styles("st", 0);
    calls();
    mapped();
    HBITMAP b8 = dib(8);
    SelectObject(dc, b8);
    styles("st8", 1);
    large();
    if (all && !check && !port)
        own();
    SelectObject(dc, old);
    DeleteObject(b32);
    DeleteObject(b8);
    DeleteDC(dc);
    if (check) {
        if (ncase != REFS)
            bad++;                      /* the cases are others */
        wsprintfA(text, "FONTPRB: %d as Windows 98, %d known differences, %d changed", same, known, bad);
        note(text);
        note(bad ? "FONTPRB: FAIL" : "FONTPRB: PASS");
    }
    note("FONTPRB: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(bad != 0);
}
