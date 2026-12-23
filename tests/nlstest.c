/* NLSTEST.EXE - national language support of win98rw: the code pages and
 * locales of KERNEL32 (nls.c), resources in the user's language, the
 * character functions and keyboard layouts of USER32 and the Cyrillic screen fonts of GDI32.
 * The test registry (tests/registry/base.reg) makes the system Russian:
 * code pages 1251 and 866, locale 0419h. Built with -nostdlib; prints
 * "NLSTEST: PASS", the exit code is the number of the failed check. With
 * /T the output also goes to the QEMU debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int testmode;
static HANDLE out;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int wsame(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("NLSTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}
#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)

/* "Пуск" in UTF-16, code page 1251 and code page 866 */
static const WCHAR w_pusk[] = { 0x41F, 0x443, 0x441, 0x43A, 0 };
static const char a_pusk[] = "\xCF\xF3\xF1\xEA";
static const char o_pusk[] = "\x8F\xE3\xE1\xAA";

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;

    /* code pages from the registry */
    CHECK(1, GetACP() == 1251 && GetOEMCP() == 866, "code pages 1251/866");
    WCHAR w[300];
    char a[300];
    CHECK(2, MultiByteToWideChar(CP_ACP, 0, a_pusk, -1, w, 300) == 5 && wsame(w, w_pusk), "1251 to Unicode");
    CHECK(3, WideCharToMultiByte(CP_OEMCP, 0, w_pusk, -1, a, 300, NULL, NULL) == 5 && same(a, o_pusk), "Unicode to 866");
    CHECK(4, MultiByteToWideChar(866, 0, o_pusk, 4, NULL, 0) == 4, "length only");
    /* every byte there and back */
    static const UINT cps[] = { 1251, 866, 1252, 437, 1250, 850 };
    for (unsigned k = 0; k < sizeof cps / sizeof cps[0]; k++) {
        char all[256], back[256];
        for (int i = 0; i < 256; i++)
            all[i] = (char)i;
        BOOL used = TRUE;
        int n = MultiByteToWideChar(cps[k], 0, all, 256, w, 300);
        CHECK(5, n == 256 && WideCharToMultiByte(cps[k], 0, w, 256, back, 256, NULL, &used) == 256 && !used,
              "round trip");
        for (int i = 0; i < 256; i++)
            CHECK(6, back[i] == all[i], "round trip bytes");
    }
    CHECK(7, MultiByteToWideChar(866, 0, "\xF0", 1, w, 1) == 1 && w[0] == 0x401, "866: Ё");
    CHECK(8, MultiByteToWideChar(437, MB_USEGLYPHCHARS, "\x01", 1, w, 1) == 1 && w[0] == 0x263A, "glyph chars");
    /* UTF-8 */
    static const char u8[] = "\xD0\x81\xE2\x82\xAC\xF0\x9F\x98\x80";     /* Ё € and a smiley */
    int n = MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, 300);
    CHECK(9, n == 5 && w[0] == 0x401 && w[1] == 0x20AC && w[2] == 0xD83D && w[3] == 0xDE00, "UTF-8 in");
    CHECK(10, WideCharToMultiByte(CP_UTF8, 0, w, -1, a, 300, NULL, NULL) == 10 && same(a, u8), "UTF-8 out");
    /* the best fit, and the default character */
    static const WCHAR quotes[] = { 0xAB, 0xBB, 0x2014, 0 }, han[] = { 0x4E2D, 0 };
    BOOL used = TRUE;
    CHECK(11, WideCharToMultiByte(866, 0, quotes, -1, a, 300, NULL, &used) == 4 && same(a, "\"\"-") && !used, "best fit");
    CHECK(12, WideCharToMultiByte(1251, 0, han, -1, a, 300, "#", &used) == 2 && a[0] == '#' && used, "default char");
    CHECK(13, IsValidCodePage(1251) && IsValidCodePage(65001) && !IsValidCodePage(1255), "IsValidCodePage");
    SetLastError(0);
    CHECK(14, !MultiByteToWideChar(CP_ACP, 0, a_pusk, -1, w, 2) && GetLastError() == ERROR_INSUFFICIENT_BUFFER,
          "small buffer");

    /* the locale */
    CHECK(15, GetUserDefaultLangID() == 0x0419 && GetUserDefaultLCID() == 0x0419, "locale 0419");
    CHECK(16, GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_SDECIMAL, a, 300) == 2 && same(a, ","), "decimal ,");
    CHECK(17, GetLocaleInfoA(0x0419, LOCALE_IDEFAULTANSICODEPAGE, a, 300) && same(a, "1251"), "ANSI code page");
    CHECK(18, GetLocaleInfoA(0x0419, LOCALE_SMONTHNAME11, a, 300) && same(a, "\xCD\xEE\xFF\xE1\xF0\xFC"), "Ноябрь");
    CHECK(19, GetLocaleInfoA(0x0409, LOCALE_SDAYNAME1, a, 300) && same(a, "Monday"), "Monday");
    SYSTEMTIME st = { 2026, 11, 1, 30, 22, 5, 9, 0 };
    CHECK(20, GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, a, 300) && same(a, "30.11.2026"),
          "short date");
    CHECK(21, GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, &st, NULL, a, 300) &&
              same(a, "30 \xED\xEE\xFF\xE1\xF0\xFF 2026 \xE3."), "long date (30 ноября 2026 г.)");
    CHECK(22, GetTimeFormatA(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &st, NULL, a, 300) && same(a, "22:05"), "time");
    CHECK(23, GetTimeFormatA(0x0409, 0, &st, NULL, a, 300) && same(a, "10:05:09 PM"), "US time");
    CHECK(24, GetDateFormatA(0x0409, 0, &st, "dddd, MMM d ''yy", a, 300) && same(a, "Monday, Nov 30 '26"), "picture");

    /* comparing: Ё after Е, case-blind */
    CHECK(25, lstrcmpiA("\xCF\xD3\xD1\xCA", a_pusk) == 0, "lstrcmpi ПУСК пуск");
    CHECK(26, CompareStringA(LOCALE_USER_DEFAULT, 0, "\xE5\xEB\xEA\xE0", -1, "\xB8\xEB\xEA\xE0", -1) == CSTR_LESS_THAN &&
              CompareStringA(LOCALE_USER_DEFAULT, 0, "\xB8\xEB\xEA\xE0", -1, "\xE6\xF3\xEA", -1) == CSTR_LESS_THAN,
          "елка < ёлка < жук");
    CHECK(27, lstrcmpiA("abc", "ABD") < 0 && lstrcmpiA("b", "A") > 0, "lstrcmpi Latin");
    a[0] = 0;
    CHECK(28, LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, a_pusk, -1, a, 300) == 5 && same(a, "\xCF\xD3\xD1\xCA"),
          "LCMapString upper");
    WORD t[4];
    CHECK(29, GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, "\xC6\xFF" "1 ", 4, t) && (t[0] & C1_UPPER) &&
              (t[1] & C1_LOWER) && (t[2] & C1_DIGIT) && (t[3] & C1_SPACE), "string types");
    /* the calls on bytes agree with the ones on UTF-16, byte by byte */
    char all[256];
    WORD ta[256], tw[256];
    for (int i = 0; i < 256; i++)
        all[i] = (char)i;
    CHECK(70, MultiByteToWideChar(CP_ACP, 0, all, 256, w, 256) == 256, "every byte");
    for (DWORD k = CT_CTYPE1; k <= CT_CTYPE2; k++) {
        CHECK(71, GetStringTypeA(LOCALE_USER_DEFAULT, k, all, 256, ta) && GetStringTypeW(k, w, 256, tw), "types of bytes");
        for (int i = 0; i < 256; i++)
            CHECK(72, ta[i] == tw[i], "types of a byte");
    }
    /* strings that part at each place, in case or in the letter, counted and
     * not, one longer than the other */
    for (int i = 0; i < 12 * 4 * 4; i++) {
        static const char base[] = "Aa bB-c\xC0\xE0, z";
        char x[14], y[14];
        WCHAR xw[14], yw[14];
        int at = i / 16, nx = 12 - (i & 1), ny = 12 - (i >> 1 & 1);
        for (int j = 0; j < 14; j++)
            x[j] = y[j] = j < 12 ? base[j] : 0;
        y[at] = (char)(i & 4 && y[at] != ' ' ? y[at] ^ 0x20 : i & 8 ? y[at] + 1 : y[at]);
        x[nx] = y[ny] = 0;
        MultiByteToWideChar(CP_ACP, 0, x, 14, xw, 14);
        MultiByteToWideChar(CP_ACP, 0, y, 14, yw, 14);
        static const DWORD how[] = { 0, NORM_IGNORECASE, NORM_IGNORESYMBOLS };
        for (int k = 0; k < 3; k++) {
            int r = CompareStringW(LOCALE_USER_DEFAULT, how[k], xw, nx, yw, ny);
            CHECK(73, CompareStringA(LOCALE_USER_DEFAULT, how[k], x, nx, y, ny) == r &&
                      CompareStringA(LOCALE_USER_DEFAULT, how[k], x, -1, y, -1) == r &&
                      CompareStringA(LOCALE_USER_DEFAULT, how[k], x, nx, y, -1) == r, "CompareStringA as W");
        }
    }
    CHECK(74, LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_SORTKEY, a_pusk, 4, a, 300) == 9 &&
              LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY, w_pusk, 4, w, 300) == 9, "sort key");
    for (int i = 0; i < 9; i++)
        CHECK(75, a[i] == ((const char *)w)[i], "sort key bytes");

    /* USER32: case and OEM conversion by the code pages */
    char s[] = "\xEF\xF3\xF1\xEA \xB8\xFF";     /* "пуск ёя" */
    CharUpperA(s);
    CHECK(30, same(s, "\xCF\xD3\xD1\xCA \xA8\xDF"), "CharUpper ПУСК ЁЯ");
    CHECK(31, IsCharAlphaA('\xFF') && IsCharUpperA('\xA8') && !IsCharAlphaA('\xB9'), "IsCharAlpha");
    CharToOemA(a_pusk, a);
    CHECK(32, same(a, o_pusk), "CharToOem");
    OemToCharA(o_pusk, a);
    CHECK(33, same(a, a_pusk), "OemToChar");

    /* keyboard layouts: US and Russian from the registry (Preload) */
    HKL kl[4];
    CHECK(44, GetKeyboardLayoutList(4, kl) == 2 && kl[0] == (HKL)0x04090409 && kl[1] == (HKL)0x04190419,
          "layout list");
    CHECK(45, GetKeyboardLayout(0) == (HKL)0x04090409 && VkKeyScanA('\xE9') == -1, "US layout");
    CHECK(46, ActivateKeyboardLayout((HKL)HKL_NEXT, 0) == (HKL)0x04090409 && GetKeyboardLayout(0) == (HKL)0x04190419,
          "switch to Russian");
    CHECK(47, GetKeyboardLayoutNameA(a) && same(a, "00000419"), "layout name");
    CHECK(48, VkKeyScanA('\xE9') == 'Q' && VkKeyScanA('\xC9') == (0x100 | 'Q') && VkKeyScanA('\xB9') == (0x100 | '3'),
          "Russian keys (й Й №)");
    ActivateKeyboardLayout((HKL)HKL_PREV, 0);
    CHECK(49, GetKeyboardLayout(0) == (HKL)0x04090409, "switch back");

    /* resources in the user's language (nlstest.rc) */
    HMODULE me = GetModuleHandleA(NULL);
    CHECK(34, LoadStringA(me, 1, a, 300) && same(a, a_pusk), "Russian string");
    HRSRC r = FindResourceExA(me, (LPCSTR)RT_STRING, MAKEINTRESOURCEA(1), 0x0409);
    const WCHAR *ws = r ? LoadResource(me, r) : NULL;
    CHECK(35, ws && ws[1] == 5 && ws[2] == 'S', "English string");

    /* file names: OEM (866) on the disk, ANSI (1251) for the program. "ПОРТ"
     * has no letters DOS's built-in 437 upper-casing would change. */
    static const char a_name[] = "\xCF\xCE\xD0\xD2.TXT", o_name[] = "\x8F\x8E\x90\x92.TXT";
    HANDLE fh = CreateFileA(a_name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(50, fh != INVALID_HANDLE_VALUE && CloseHandle(fh), "create a Cyrillic file name");
    WIN32_FIND_DATAA fd;
    HANDLE fs = FindFirstFileA(a_name, &fd);
    CHECK(51, fs != INVALID_HANDLE_VALUE && same(fd.cFileName, a_name), "find it in ANSI");
    FindClose(fs);
    SetFileApisToOEM();
    fs = FindFirstFileA(o_name, &fd);
    CHECK(52, !AreFileApisANSI() && fs != INVALID_HANDLE_VALUE && same(fd.cFileName, o_name), "OEM file APIs");
    FindClose(fs);
    SetFileApisToANSI();
    CHECK(53, DeleteFileA(a_name), "delete it");

    /* GDI32: the Cyrillic screen fonts */
    HDC dc = CreateCompatibleDC(NULL);
    CHECK(36, dc != NULL, "CreateCompatibleDC");
    TEXTMETRICA tm;
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    CHECK(37, GetTextFaceA(dc, 300, a) && same(a, "W98RW System"), "system font face");
    CHECK(38, GetTextMetricsA(dc, &tm) && tm.tmHeight == 16 && tm.tmCharSet == RUSSIAN_CHARSET &&
              tm.tmWeight == FW_BOLD, "system font metrics");
    SelectObject(dc, GetStockObject(OEM_FIXED_FONT));
    CHECK(39, GetTextMetricsA(dc, &tm) && tm.tmCharSet == OEM_CHARSET && tm.tmHeight == 16, "OEM font");
    SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    SIZE si, sw;
    CHECK(40, GetTextFaceA(dc, 300, a) && same(a, "W98RW Sans") && GetTextMetricsA(dc, &tm) && tm.tmHeight == 13 &&
              tm.tmAscent == 11 && tm.tmAveCharWidth == 6 && (tm.tmPitchAndFamily & 1) &&
              GetTextExtentPoint32A(dc, "i", 1, &si) && GetTextExtentPoint32A(dc, "W", 1, &sw) && si.cx < sw.cx,
          "GUI font: MS Sans Serif 8 as the proportional W98RW Sans, 13 high");
    HFONT f = CreateFontA(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, OEM_CHARSET, 0, 0, 0, FIXED_PITCH, "Terminal");
    SelectObject(dc, f);
    CHECK(41, GetTextFaceA(dc, 300, a) && same(a, "W98RW Terminal") && GetTextMetricsA(dc, &tm) && tm.tmHeight == 16,
          "Terminal by name");
    SIZE sz;
    CHECK(42, GetTextExtentPoint32A(dc, a_pusk, 4, &sz) && sz.cx == 32 && sz.cy == 16, "text extent");
    /* Ж drawn: some pixels black, and not the box of an undefined byte */
    HBITMAP bm = CreateBitmap(16, 16, 1, 1, NULL);
    SelectObject(dc, bm);
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    int black[2] = { 0, 0 };
    for (int k = 0; k < 2; k++) {
        RECT rc = { 0, 0, 16, 16 };
        FillRect(dc, &rc, GetStockObject(WHITE_BRUSH));
        TextOutA(dc, 0, 0, k ? "\x98" : "\xC6", 1);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 8; x++)
                black[k] = black[k] * 31 + (GetPixel(dc, x, y) == 0) * (y * 8 + x + 1);
    }
    CHECK(43, black[0] && black[0] != black[1], "Cyrillic glyph");
    /* what OpenGL drivers ask of GDI32 (bitmap fonts only) */
    GLYPHMETRICS gm;
    MAT2 m2 = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    INT cw = 0;
    CHECK(54, GetGlyphOutlineA(dc, 'W', GGO_METRICS, &gm, 0, NULL, &m2) != GDI_ERROR && GetCharWidthA(dc, 'W', 'W', &cw) &&
              gm.gmCellIncX == cw && gm.gmBlackBoxY == 16, "glyph metrics");
    DWORD need = GetGlyphOutlineA(dc, 'W', GGO_BITMAP, &gm, 0, NULL, &m2);
    BYTE gb[256] = { 0 };
    int ink = 0;
    CHECK(55, need == ((gm.gmBlackBoxX + 31) / 32) * 4 * 16 && need <= sizeof gb &&
              GetGlyphOutlineA(dc, 'W', GGO_BITMAP, &gm, sizeof gb, gb, &m2) == need, "glyph bitmap");
    for (DWORD k = 0; k < need; k++)
        ink += gb[k] != 0;
    CHECK(56, ink && GetGlyphOutlineA(dc, 'W', GGO_NATIVE, &gm, 0, NULL, &m2) == GDI_ERROR, "ink, and no outlines");
    RASTERIZER_STATUS rs;
    CHECK(57, GetRasterizerCaps(&rs, sizeof rs) && rs.nSize == sizeof rs && !(rs.wFlags & TT_AVAILABLE), "no TrueType");
    HRGN rg = CreateRectRgn(0, 0, 0, 0);
    RECT rb;
    CHECK(58, GetRandomRgn(dc, rg, 1) == 0 && GetRandomRgn(dc, rg, SYSRGN) == 1 && GetRgnBox(rg, &rb) &&
              rb.left == 0 && rb.top == 0 && rb.right == 16 && rb.bottom == 16, "system region of a 16 x 16 bitmap");
    DeleteObject(rg);
    DeleteDC(dc);
    say("NLSTEST: PASS\r\n");
    ExitProcess(0);
}
