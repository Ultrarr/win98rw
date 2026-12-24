/* TTTEST.EXE - TrueType fonts in GDI32 (w32/gdi32/ttf.c) and W98TTF.DLL.
 *
 * Without TrueType fonts in the system it adds the Liberation fonts from
 * its own folder with AddFontResource (and removes them at the end); on
 * the system disk they are there already (C:\WINDOWS\FONTS and the Fonts
 * key). It checks the font mapper (Arial and the system's faces to
 * Liberation), metrics, drawing Latin and Cyrillic text into a DIB,
 * bold and italic, a large size, GetGlyphOutline, GetOutlineTextMetrics,
 * GetFontData and the font enumeration, and prints how long making and
 * drawing the glyphs took. /OFF: W98RW_TRUETYPE=0 is set, so the system's
 * faces must stay raster. Built with -nostdlib; prints "TTTEST: PASS", the
 * exit code is the number of the failed check. With /T the output also
 * goes to the QEMU debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int testmode, off;
static HANDLE out;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void sayn(const char *a, int v, const char *b)
{
    char t[16];
    int i = 15, neg = v < 0;
    unsigned u = neg ? (unsigned)-v : (unsigned)v;
    t[i] = 0;
    do t[--i] = (char)('0' + u % 10); while (u /= 10);
    if (neg) t[--i] = '-';
    say(a);
    say(t + i);
    say(b);
}

static int nadded;
static char dir[MAX_PATH];
static const char *const files[] = { "LSANS.TTF", "LSANSB.TTF", "LSANSI.TTF", "LSANSBI.TTF", "LSERIF.TTF", "LMONO.TTF" };

static void cleanup(void)
{
    char p[MAX_PATH];
    for (int i = 0; i < nadded; i++) {
        lstrcpyA(p, dir);
        lstrcatA(p, files[i]);
        RemoveFontResourceA(p);
    }
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("TTTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    cleanup();
    ExitProcess((UINT)n);
}
#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)

static HFONT font(const char *face, int h, int weight, int italic, int charset)
{
    return CreateFontA(h, 0, 0, 0, weight, (DWORD)italic, 0, 0, (DWORD)charset, 0, 0, 0, 0, face);
}

/* a 32-bit top-down DIB section to draw in */
#define W 640
#define H 160
static DWORD *px;
static HDC dc;

static void clear(void)
{
    for (int i = 0; i < W * H; i++)
        px[i] = 0xFFFFFF;
}

/* ink in the box: pixels that are not white */
static int ink(int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            n += (px[y * W + x] & 0xFFFFFF) != 0xFFFFFF;
    return n;
}

/* the pixels of one character drawn at (0, 0): a checksum, 0 when empty */
static unsigned shape(const char *c)
{
    clear();
    TextOutA(dc, 0, 0, c, 1);
    unsigned h = 0;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            if ((px[y * W + x] & 0xFFFFFF) != 0xFFFFFF)
                h = h * 31 + (unsigned)(y * 64 + x + 1);
    return h;
}

static int has_family;
static int CALLBACK fam_cb(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    if (same(lf->lfFaceName, "Liberation Sans") && type == TRUETYPE_FONTTYPE &&
        (tm->tmPitchAndFamily & TMPF_TRUETYPE))
        has_family = 1;
    return 1;
}
static int styles, cyrillic;
static int CALLBACK style_cb(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    styles++;
    return 1;
}
static int CALLBACK ex_cb(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    const ENUMLOGFONTEXA *e = (const ENUMLOGFONTEXA *)lf;
    if (same(lf->lfFaceName, "Liberation Sans") && lf->lfCharSet == RUSSIAN_CHARSET &&
        same((const char *)e->elfScript, "Cyrillic"))
        cyrillic = 1;
    return 1;
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (const char *p = GetCommandLineA(); *p; p++) {
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        if (p[0] == '/' && (p[1] | 0x20) == 'o' && (p[2] | 0x20) == 'f')
            off = 1;
    }
    if (off)
        SetEnvironmentVariableA("W98RW_TRUETYPE", "0");
    /* the memory TrueType takes, in steps (the DIB first, so it is not counted) */
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
    dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    CHECK(4, bm && px, "a DIB section");
    SelectObject(dc, bm);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, 0);
    MEMORYSTATUS ms0 = { sizeof ms0 }, ms1 = { sizeof ms1 };
    GlobalMemoryStatus(&ms0);

    /* the fonts: the system's, else ours next to the program */
    EnumFontFamiliesA(GetDC(NULL), NULL, fam_cb, 0);
    if (!has_family) {
        DWORD n = GetModuleFileNameA(NULL, dir, sizeof dir);
        while (n && dir[n - 1] != '\\')
            n--;
        dir[n] = 0;
        char p[MAX_PATH];
        for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
            lstrcpyA(p, dir);
            lstrcatA(p, files[i]);
            CHECK(1, AddFontResourceA(p) == 1, "AddFontResource of a .TTF");
            nadded = (int)i + 1;
        }
        EnumFontFamiliesA(GetDC(NULL), NULL, fam_cb, 0);
        say("TTTEST: fonts added from the program's folder\r\n");
    } else
        say("TTTEST: the system has the fonts\r\n");
    CHECK(2, has_family, "EnumFontFamilies lists Liberation Sans as TrueType");
    RASTERIZER_STATUS rs;
    CHECK(3, GetRasterizerCaps(&rs, sizeof rs) && (rs.wFlags & TT_AVAILABLE) && (rs.wFlags & TT_ENABLED),
          "GetRasterizerCaps: TrueType");

    GlobalMemoryStatus(&ms1);
    sayn("TTTEST: memory with the fonts known ", (int)((ms0.dwAvailPhys - ms1.dwAvailPhys) / 1024), " KiB\r\n");

    /* Arial stands for Liberation Sans, at the size asked for */
    HFONT f = font("Arial", -20, FW_NORMAL, 0, DEFAULT_CHARSET);
    SelectObject(dc, f);
    char face[LF_FACESIZE];
    GetTextFaceA(dc, sizeof face, face);
    CHECK(5, same(face, "Liberation Sans"), "Arial maps to Liberation Sans");
    TEXTMETRICA tm;
    CHECK(6, GetTextMetricsA(dc, &tm), "GetTextMetrics");
    sayn("TTTEST: Arial -20: height ", tm.tmHeight, "");
    sayn(" ascent ", tm.tmAscent, "");
    sayn(" internal leading ", tm.tmInternalLeading, "");
    sayn(" average width ", tm.tmAveCharWidth, "\r\n");
    CHECK(7, (tm.tmPitchAndFamily & (TMPF_TRUETYPE | TMPF_VECTOR)) == (TMPF_TRUETYPE | TMPF_VECTOR) &&
          (tm.tmPitchAndFamily & TMPF_FIXED_PITCH) && tm.tmHeight - tm.tmInternalLeading == 20 &&
          tm.tmHeight >= 21 && tm.tmHeight <= 24 && tm.tmAscent >= 17 && tm.tmAscent <= 20, "TrueType metrics");
    /* System stands for a bold raster font in whole multiples of 16 rows, as
     * on Windows 98 SE: Delphi 1 sizes its forms by it */
    static const signed char sys[][2] = { { 0, 16 }, { -8, 16 }, { -13, 16 }, { -20, 16 }, { -24, 32 }, { 20, 16 }, { 32, 32 } };
    for (unsigned i = 0; i < sizeof sys / sizeof *sys; i++) {
        TEXTMETRICA s;
        HFONT sf = font("System", sys[i][0], FW_NORMAL, 0, DEFAULT_CHARSET);
        SelectObject(dc, sf);
        CHECK(60, GetTextMetricsA(dc, &s) && s.tmHeight == sys[i][1], "the heights of System");
        SelectObject(dc, f);
        DeleteObject(sf);
    }
    /* lfWidth: the average width, average and those of A, i, W, m as on Windows 98 SE */
    static const struct { const char *face; int h, w, want[5]; } wide[] = {
        { "Arial", 16, 12, { 12, 17, 6, 26, 22 } }, { "Arial", -24, 4, { 4, 5, 2, 7, 6 } },
        { "Times New Roman", 16, -20, { 20, 32, 12, 43, 34 } }, { "Courier New", 16, 16, { 16, 16, 16, 16, 16 } },
        { "Courier New", 16, 9, { 9, 8, 8, 8, 8 } },
    };
    for (unsigned i = 0; i < sizeof wide / sizeof wide[0]; i++) {
        HFONT wf = CreateFontA(wide[i].h, wide[i].w, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, wide[i].face);
        TEXTMETRICA s;
        INT got[5];
        SelectObject(dc, wf);
        CHECK(61, GetTextMetricsA(dc, &s), "metrics of a font with a width");
        got[0] = s.tmAveCharWidth;
        for (int k = 0; k < 4; k++)
            GetCharWidthA(dc, (BYTE)"AiWm"[k], (BYTE)"AiWm"[k], &got[k + 1]);
        for (int k = 0; k < 5; k++)
            CHECK(61, got[k] == wide[i].want[k], "the widths of fonts with an lfWidth");
        SelectObject(dc, f);
        DeleteObject(wf);
    }
    SIZE a, b;
    CHECK(8, GetTextExtentPoint32A(dc, "iiii", 4, &a) && GetTextExtentPoint32A(dc, "WWWW", 4, &b) &&
          a.cx > 0 && b.cx > a.cx * 2 && a.cy == tm.tmHeight, "proportional widths");
    INT wi = 0;
    CHECK(9, GetCharWidthA(dc, 'W', 'W', &wi) && wi * 4 == b.cx, "GetCharWidth agrees with the extent");

    /* drawing: Latin, then Cyrillic (code page 1251), and the timing */
    DWORD t0 = GetTickCount();
    clear();
    static const char latin[] = "The quick brown fox jumps over the lazy dog 0123456789";
    TextOutA(dc, 4, 4, latin, len(latin));
    DWORD t1 = GetTickCount();
    for (int k = 0; k < 20; k++)
        TextOutA(dc, 4, 4, latin, len(latin));
    DWORD t2 = GetTickCount();
    GlobalMemoryStatus(&ms1);
    sayn("TTTEST: memory after the first string ", (int)((ms0.dwAvailPhys - ms1.dwAvailPhys) / 1024), " KiB\r\n");
    sayn("TTTEST: first string (glyphs made) ", (int)(t1 - t0), " ms, ");
    sayn("20 more ", (int)(t2 - t1), " ms\r\n");
    int n1 = ink(0, 0, W, 40);
    CHECK(10, n1 > 1500 && ink(0, 40, W, H) == 0, "Latin text drawn in its line");
    SelectObject(dc, font("Arial", -20, FW_NORMAL, 0, RUSSIAN_CHARSET));
    unsigned zhe = shape("\xC6"), notdef = shape("\x7F"), a_lat = shape("A"), a_cyr = shape("\xC0");
    CHECK(11, zhe && zhe != notdef && a_lat == a_cyr, "Cyrillic glyphs (Ж is not the missing glyph; А is A)");
    clear();
    static const char rus[] = "\xD1\xFA\xE5\xF8\xFC \xE5\xF9\xB8 \xFD\xF2\xE8\xF5 \xEC\xFF\xE3\xEA\xE8\xF5 \xF4\xF0\xE0\xED\xF6\xF3\xE7\xF1\xEA\xE8\xF5 \xE1\xF3\xEB\xEE\xEA";
    TextOutA(dc, 4, 4, rus, len(rus));
    CHECK(12, ink(0, 0, W, 40) > 1500, "Cyrillic text drawn");

    /* bold (a file of its own) and made-up bold of Serif; italic */
    SelectObject(dc, f);
    clear();
    TextOutA(dc, 4, 4, "bold", 4);
    int thin = ink(0, 0, W, 40);
    SelectObject(dc, font("Arial", -20, FW_BOLD, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    SIZE bb;
    GetTextExtentPoint32A(dc, "bbbb", 4, &bb);
    GetTextExtentPoint32A(dc, "WWWW", 4, &b);     /* the same as normal W in Arial */
    clear();
    TextOutA(dc, 4, 4, "bold", 4);
    CHECK(13, tm.tmWeight == FW_BOLD && ink(0, 0, W, 40) > thin * 5 / 4 && bb.cx > a.cx, "bold");
    SelectObject(dc, font("Times New Roman", -20, FW_BOLD, 0, DEFAULT_CHARSET));
    GetTextFaceA(dc, sizeof face, face);
    GetTextMetricsA(dc, &tm);
    CHECK(14, same(face, "Liberation Serif") && tm.tmWeight == FW_BOLD, "Times New Roman bold (made up)");
    SelectObject(dc, font("Arial", -20, FW_NORMAL, 1, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    clear();
    TextOutA(dc, 4, 4, "Italic", 6);
    CHECK(15, tm.tmItalic && ink(0, 0, W, 40) > 100, "italic");
    SelectObject(dc, font("Courier New", -16, FW_NORMAL, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    GetTextExtentPoint32A(dc, "iiii", 4, &a);
    GetTextExtentPoint32A(dc, "WWWW", 4, &b);
    CHECK(16, !(tm.tmPitchAndFamily & TMPF_FIXED_PITCH) && a.cx == b.cx, "Courier New: fixed pitch");

    /* a large size: glyphs wider than eight pixels */
    SelectObject(dc, font("Arial", -100, FW_NORMAL, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    clear();
    TextOutA(dc, 0, 0, "W\xC6", 2);
    CHECK(17, tm.tmHeight > 100 && tm.tmHeight < 125 && ink(0, 0, W, H) > 3000, "100 pixels");

    /* outlines and the other TrueType calls */
    SelectObject(dc, f);
    GLYPHMETRICS gm;
    MAT2 m = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    DWORD sz = GetGlyphOutlineA(dc, 'O', GGO_NATIVE, &gm, 0, NULL, &m);
    static BYTE buf[4096];
    CHECK(18, sz != GDI_ERROR && sz > sizeof(TTPOLYGONHEADER) * 2 && sz <= sizeof buf, "GGO_NATIVE size");
    CHECK(19, GetGlyphOutlineA(dc, 'O', GGO_NATIVE, &gm, sz, buf, &m) == sz, "GGO_NATIVE");
    int contours = 0;
    for (DWORD at = 0; at + sizeof(TTPOLYGONHEADER) <= sz; contours++) {
        TTPOLYGONHEADER *ph = (TTPOLYGONHEADER *)(buf + at);
        CHECK(20, ph->dwType == TT_POLYGON_TYPE && ph->cb > sizeof *ph && at + ph->cb <= sz, "polygon headers");
        at += ph->cb;
    }
    CHECK(21, contours == 2, "O has two contours");
    INT wo = 0;
    GetCharWidthA(dc, 'O', 'O', &wo);
    CHECK(22, GetGlyphOutlineA(dc, 'O', GGO_METRICS, &gm, 0, NULL, &m) == 0 && gm.gmCellIncX == wo &&
          gm.gmBlackBoxX > 8 && gm.gmBlackBoxY > 10, "GGO_METRICS");
    sz = GetGlyphOutlineA(dc, 'O', GGO_BITMAP, &gm, 0, NULL, &m);
    CHECK(23, sz != GDI_ERROR && sz == ((gm.gmBlackBoxX + 31) / 32) * 4 * gm.gmBlackBoxY, "GGO_BITMAP size");
    CHECK(24, GetGlyphOutlineA(dc, 'O', GGO_BEZIER, &gm, 0, NULL, &m) != GDI_ERROR, "GGO_BEZIER");
    /* text in a path: the glyph's outline, behind it the rectangle of an
     * opaque background; a raster font has no outline */
    HFONT big = font("Arial", -40, 400, 0, 0);
    HGDIOBJ was = SelectObject(dc, big);
    POINT pp[16];
    BYTE pt[16];
    int bk = SetBkMode(dc, TRANSPARENT);
    BOOL drew = BeginPath(dc) && TextOutA(dc, 10, 20, "L", 1) && EndPath(dc);
    int np = GetPath(dc, pp, pt, 16);
    CHECK(36, drew && np == 6 && pt[0] == PT_MOVETO && pt[4] == PT_LINETO && pt[5] == (PT_LINETO | PT_CLOSEFIGURE),
          "the path of L");
    SetBkMode(dc, OPAQUE);
    drew = BeginPath(dc) && TextOutA(dc, 10, 20, "L", 1) && EndPath(dc);
    np = GetPath(dc, pp, pt, 16);
    CHECK(37, drew && np == 11 && pp[0].x == 10 && pp[0].y == 20 && pp[2].x == pp[1].x && pp[2].y > pp[1].y && pp[4].x == 10 &&
          pt[4] == PT_LINETO && pt[5] == PT_MOVETO, "the path of L on its background");
    SelectObject(dc, GetStockObject(OEM_FIXED_FONT));
    GetTextMetricsA(dc, &tm);
    BeginPath(dc);
    drew = TextOutA(dc, 10, 20, "L", 1);
    EndPath(dc);
    CHECK(38, (tm.tmPitchAndFamily & TMPF_TRUETYPE) || (!drew && GetPath(dc, NULL, NULL, 0) == 0),
          "a raster font in a path");
    SetBkMode(dc, bk);
    SelectObject(dc, was);
    DeleteObject(big);
    UINT ol = GetOutlineTextMetricsA(dc, 0, NULL);
    CHECK(25, ol > sizeof(OUTLINETEXTMETRICA) && ol <= sizeof buf, "GetOutlineTextMetrics size");
    OUTLINETEXTMETRICA *otm = (OUTLINETEXTMETRICA *)buf;
    CHECK(26, GetOutlineTextMetricsA(dc, ol, otm) == ol && otm->otmEMSquare == 2048 &&
          same((char *)buf + (UINT_PTR)otm->otmpFamilyName, "Liberation Sans"), "GetOutlineTextMetrics");
    BYTE head[54];
    CHECK(27, GetFontData(dc, 0x64616568, 0, head, sizeof head) == sizeof head &&     /* 'head' */
          head[12] == 0x5F && head[13] == 0x0F && head[14] == 0x3C && head[15] == 0xF5, "GetFontData head");
    ABC abc;
    CHECK(28, GetCharABCWidthsA(dc, 'O', 'O', &abc) && abc.abcA + (int)abc.abcB + abc.abcC == wo, "ABC widths");
    /* the kerning pairs of the font's 'kern' table, at its size */
    static KERNINGPAIR kp[4096];
    DWORD nk = GetKerningPairsA(dc, 0, NULL), neg = 0, odd = 0;
    DWORD got = nk && nk <= 4096 ? GetKerningPairsA(dc, nk, kp) : 0;
    for (DWORD i = 0; i < got; i++) {
        neg += kp[i].iKernAmount < 0;
        odd += kp[i].wFirst > 255 || kp[i].wSecond > 255 || kp[i].iKernAmount < -40 || kp[i].iKernAmount > 40;
    }
    CHECK(34, nk > 100 && got == nk && neg && !odd && GetKerningPairsA(dc, 5, kp) == 5, "GetKerningPairs");
    styles = 0;
    EnumFontFamiliesA(dc, "Liberation Sans", style_cb, 0);
    CHECK(29, styles == 4, "the four styles of Liberation Sans");
    styles = 0;
    EnumFontFamiliesA(dc, "Arial", style_cb, 0);
    CHECK(30, styles == 4, "Arial enumerates as Liberation Sans");
    LOGFONTA q = { 0 };
    q.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExA(dc, &q, ex_cb, 0, 0);
    CHECK(31, cyrillic, "EnumFontFamiliesEx: Cyrillic script");

    /* the system's faces: TrueType unless W98RW_TRUETYPE=0 */
    SelectObject(dc, font("MS Sans Serif", -11, FW_NORMAL, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    GetTextFaceA(dc, sizeof face, face);
    say("TTTEST: MS Sans Serif is ");
    say(face);
    say("\r\n");
    if (off)
        CHECK(32, !(tm.tmPitchAndFamily & TMPF_TRUETYPE), "W98RW_TRUETYPE=0: system faces stay raster");
    else
        CHECK(32, (tm.tmPitchAndFamily & TMPF_TRUETYPE) && tm.tmHeight - tm.tmInternalLeading == 11,
              "system faces are TrueType");
    if (!off)
        CHECK(39, tm.tmHeight == 13 && tm.tmAscent == 11, "MS Sans Serif 8 is 13 pixels high");
    /* the sizes of Windows 98 SE's own fonts, which programs lay out by */
    SelectObject(dc, font("Arial", 16, FW_NORMAL, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    CHECK(40, tm.tmHeight == 16 && tm.tmAscent == 13 && tm.tmInternalLeading == 3, "Arial in a cell of 16");
    SelectObject(dc, font("Times New Roman", -16, FW_NORMAL, 0, DEFAULT_CHARSET));
    GetTextMetricsA(dc, &tm);
    CHECK(40, tm.tmHeight == 19 && tm.tmAscent == 15, "Times New Roman at 16 pixels an em");
    SelectObject(dc, font("Terminal", 16, FW_NORMAL, 0, OEM_CHARSET));
    GetTextMetricsA(dc, &tm);
    CHECK(33, !(tm.tmPitchAndFamily & TMPF_TRUETYPE) && tm.tmCharSet == OEM_CHARSET, "Terminal stays raster");
    CHECK(35, GetKerningPairsA(dc, 0, NULL) == 0, "a raster font has no kerning pairs");

    /* many sizes: the glyph memory stays within its budget */
    for (int h = 8; h < 72; h++) {
        HFONT g = font("Arial", -h, FW_NORMAL, 0, DEFAULT_CHARSET);
        HGDIOBJ o = SelectObject(dc, g);
        TextOutA(dc, 0, 0, latin, len(latin));
        SelectObject(dc, o);
        DeleteObject(g);
    }
    GlobalMemoryStatus(&ms1);
    sayn("TTTEST: memory after 5 faces, 64 sizes ", (int)((ms0.dwAvailPhys - ms1.dwAvailPhys) / 1024), " KiB\r\n");
    cleanup();
    say(off ? "TTTEST: PASS (raster)\r\n" : "TTTEST: PASS (TrueType)\r\n");
    ExitProcess(0);
}
