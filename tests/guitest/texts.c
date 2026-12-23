/* SPDX-License-Identifier: GPL-2.0-or-later
 * DrawText: where the lines break, the height, the flags. Every case is
 * measured with DT_CALCRECT, drawn into a bitmap and read back from its
 * pixels, so the record holds what is on the screen, in characters of the
 * fixed font. GUITEST compares a checksum of the records of a group with
 * the one of Windows 98 SE. DRAWTEST.EXE (TEXTS_MAIN) is only this, for
 * Windows 98 too, where GUITEST does not load, and prints the records. */
#include "guitest.h"

#define CX 1280                         /* room left and right of the box for lines wider than it */
#define CY 448                          /* 26 lines are read, and none below may be half in it */
#ifndef MORE
#define MORE 1                          /* so many times the random texts */
#endif

static HDC mem;
static BYTE *bits;                      /* CX x CY, one byte a pixel, top row first */
static int cw, lh, asc, ulrow;          /* the font's cell; the underline's row in it */

/* the glyphs the texts use */
static const char alphabet[] = "abcdefhiklmnorstuvwxz&.\\/:\t\r\n";
#define NGLYPH ((int)sizeof alphabet - 1)
static struct { BYTE px[24][16]; int left, top; } glyph[sizeof alphabet];

static char rec[1000];
static int nrec;
static DWORD sum, seed;

static int rnd(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16) % (DWORD)n);
}

static void put(const char *s)
{
    while (*s && nrec < (int)sizeof rec - 1)
        rec[nrec++] = *s++;
    rec[nrec] = 0;
}
static void put_n(const char *fmt, int a, int b)
{
    char t[64];
    wsprintfA(t, fmt, a, b);
    put(t);
}
/* pixels as characters and the rest */
static void put_x(int x)
{
    int q = x >= 0 ? x / cw : -((-x + cw - 1) / cw);
    put_n(x - q * cw ? "%d+%d" : "%d", q, x - q * cw);
}
static void put_y(int y)
{
    int q = y >= 0 ? y / lh : -((-y + lh - 1) / lh);
    put_n(y - q * lh ? "%d+%d" : "%d", q, y - q * lh);
}
/* the text of a case, readable */
static void put_text(const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        char t[2] = { s[i], 0 };
        put(s[i] == '\r' ? "^r" : s[i] == '\n' ? "^n" : s[i] == '\t' ? "^t" : s[i] == ' ' ? "_" : t);
    }
}
static void end_rec(void)
{
    for (int i = 0; i < nrec; i++)
        sum = (sum << 5 | sum >> 27) ^ (BYTE)rec[i];
#ifdef TEXTS_MAIN
    note(rec);
#endif
    nrec = 0;
}

static void clear(void)
{
    GdiFlush();
    DWORD *p = (DWORD *)bits;
    for (int i = 0; i < CX * CY / 4; i++)
        p[i] = 0;
}

static int row_ink(int y)
{
    const DWORD *p = (const DWORD *)(bits + y * CX);
    for (int i = 0; i < CX / 4; i++)
        if (p[i])
            return 1;
    return 0;
}

/* the glyph whose leftmost ink is column c of the line at y, -1 if none */
static int glyph_at(int c, int y, int *x)
{
    for (int g = 0; g < NGLYPH; g++) {
        int x0 = c - glyph[g].left, ok = glyph[g].left < cw && x0 >= 0 && x0 + cw <= CX;
        for (int r = 0; r < lh && ok; r++)
            for (int k = 0; k < cw && r != ulrow && ok; k++)
                ok = bits[(y + r) * CX + x0 + k] == glyph[g].px[r][k];
        if (ok) {
            *x = x0;
            return g;
        }
    }
    return -1;
}

/* the line whose cells start at y; 0 if there is ink that is no glyph */
static int read_line(int y, int record)
{
    int next = -1;
    for (int c = 0; c < CX; c++) {
        int ink = 0;
        for (int r = 0; r < lh && !ink; r++)
            ink = r != ulrow && bits[(y + r) * CX + c];
        if (!ink)
            continue;
        int x, g = glyph_at(c, y, &x);
        if (g < 0)
            return 0;
        if (record) {
            if (x != next) {
                put(" ");
                put_x(x);
                put(":");
            }
            put_text(alphabet + g, 1);
        }
        next = x + cw;
        c = x + cw - 1;
    }
    if (record && ulrow >= 0)
        for (int c = 0; c < CX; c++)
            if (bits[(y + ulrow) * CX + c]) {
                int a = c;
                while (c < CX && bits[(y + ulrow) * CX + c])
                    c++;
                put(" u");
                put_x(a);
                put("*");
                put_x(c - a);
            }
    return 1;
}

/* what the bitmap shows, line by line */
static void read_back(void)
{
    GdiFlush();
    for (int y = 0; y < 26 * lh; y++) {
        if (!row_ink(y))
            continue;
        int at = -1;
        for (int g = 0; g < NGLYPH && at < 0; g++)
            if (glyph[g].left < cw && y >= glyph[g].top && read_line(y - glyph[g].top, 0))
                at = y - glyph[g].top;
        if (at < 0 && ulrow >= 0 && read_line(y - ulrow, 0))    /* an underline alone */
            at = y - ulrow;
        if (at < 0) {
            put(" | ?");
            put_y(y);
            return;
        }
        put(" | ");
        put_y(at);
        read_line(at, 1);
        y = at + lh - 1;
    }
}

static void learn_glyphs(void)
{
    for (int g = 0; g < NGLYPH; g++) {
        clear();
        TextOutA(mem, 0, 0, alphabet + g, 1);
        GdiFlush();
        glyph[g].left = cw;
        for (int r = lh - 1; r >= 0; r--)
            for (int k = 0; k < cw; k++) {
                glyph[g].px[r][k] = bits[r * CX + k];
                if (bits[r * CX + k]) {
                    glyph[g].top = r;
                    if (k < glyph[g].left)
                        glyph[g].left = k;
                }
            }
    }
    /* the underline: what "&a" has more than "a" */
    RECT r = { 0, 0, CX, CY };
    clear();
    DrawTextA(mem, "&a", 2, &r, DT_NOCLIP);
    GdiFlush();
    ulrow = -1;
    for (int y = 0; y < lh; y++)
        if (bits[y * CX] != glyph[0].px[y][0] || bits[y * CX + 1] != glyph[0].px[y][1])
            ulrow = y;
}

#define AT_X (40 * cw)
#define AT_Y (2 * lh)

/* one text in a box of so many pixels; par->cbSize 1: DrawText, not DrawTextEx */
static void one(const char *text, int n, int width, int height, UINT f, const DRAWTEXTPARAMS *par)
{
    char b[600];
    DRAWTEXTPARAMS p = { sizeof p, 0, 0, 0, 0 };
    int l = n < 0 ? len(text) : n;
    for (int pass = 0; pass < 2; pass++) {
        RECT r = { AT_X, AT_Y, AT_X + width, AT_Y + height };
        for (int i = 0; i <= l && i < (int)sizeof b; i++)
            b[i] = i < l ? text[i] : 0;
        for (int i = l + 1; i < l + 8; i++)
            b[i] = '#';
        int plain = par && par->cbSize == 1;
        if (par && !plain)
            p = *par;
        if (!pass) {
            int h = plain ? DrawTextA(mem, b, n, &r, f | DT_CALCRECT) : DrawTextExA(mem, b, n, &r, f | DT_CALCRECT, par ? &p : NULL);
            put("= ");
            put_y(h);
            put(" ");
            put_x(r.right - r.left);
            put(" ");
            put_y(r.bottom - r.top);
            if (r.left != AT_X || r.top != AT_Y)
                put(" moved");
        } else {
            clear();
            int h = plain ? DrawTextA(mem, b, n, &r, f) : DrawTextExA(mem, b, n, &r, f, par ? &p : NULL);
            put(" ; ");
            put_y(h);
            if (r.left != AT_X || r.top != AT_Y || r.right != AT_X + width || r.bottom != AT_Y + height)
                put(" rect");
            read_back();
        }
        if (par && !plain)
            put_n(" d%d", (int)p.uiLengthDrawn, 0);
        if (f & DT_MODIFYSTRING) {
            put(" <");
            put_text(b, len(b));
            put(">");
        }
    }
    end_rec();
}

static void group(const char *name, DWORD want)
{
    char t[100];
#ifdef TEXTS_MAIN
    wsprintfA(t, "%s sum %lX", name, sum);
    note(t);
    (void)want;
#else
    if (sum != want) {
        wsprintfA(t, "DrawText %s: sum %lX, not %lX (DRAWTEST prints the cases)", name, sum, want);
        fail(214, t);
    }
#endif
    sum = 0;
}

/* words, blanks, tabs, prefixes and line ends */
static int some_text(char *b, int n, int kinds)
{
    int k = 0;
    while (k < n) {
        int r = rnd(40);
        if (r < 3 && (kinds & 1)) {
            if (r < 2)
                b[k++] = '\r';
            if (r != 1)
                b[k++] = '\n';
        } else if (r < 10)
            b[k++] = ' ';
        else if (r == 10 && (kinds & 2))
            b[k++] = '\t';
        else if (r < 13 && (kinds & 4))
            b[k++] = '&';
        else if (r < 17 && (kinds & 8))
            b[k++] = '\\';
        else
            b[k++] = alphabet[r % 21];
    }
    b[k] = 0;
    return k;
}

static void show(const char *s, int n, UINT f, int width)
{
    put_n("%05X w", (int)f, 0);
    put_x(width);
    put(" ");
    put_text(s, n);
    put(" ");
}

static void random_texts(void)
{
    static const struct { UINT f; int kinds, count, most, left, right; DWORD want; const char *name; } g[] = {
        { DT_NOPREFIX, 1, 20, 40, 0, 0, 0xB210A015ul, "lines" },
        { DT_WORDBREAK | DT_NOPREFIX, 1, 120, 60, 0, 0, 0xEF3FF0ACul, "word breaks" },
        { DT_WORDBREAK, 5, 60, 50, 0, 0, 0xDB3ADDC4ul, "prefixes" },
        { DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS, 3, 60, 50, 0, 0, 0x82410F1Ful, "tabs" },
        { DT_WORDBREAK | DT_NOPREFIX, 3, 30, 50, 0, 0, 0xEB823C3Dul, "tabs not expanded" },
        { DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL, 1, 60, 60, 0, 0, 0xE61846A5ul, "as an EDIT control" },
        { DT_WORDBREAK | DT_EDITCONTROL | DT_EXPANDTABS, 7, 40, 60, 0, 0, 0x29B62336ul, "as an EDIT control, tabs" },
        { DT_WORDBREAK | DT_CENTER | DT_NOPREFIX, 1, 30, 40, 0, 0, 0xE8D1159Ful, "centred" },
        { DT_WORDBREAK | DT_CENTER | DT_EXPANDTABS, 7, 30, 40, 0, 0, 0xDE8364CDul, "centred, tabs" },
        { DT_WORDBREAK | DT_RIGHT | DT_NOPREFIX, 1, 30, 40, 0, 0, 0xADA05412ul, "right" },
        { DT_WORDBREAK | DT_RIGHT | DT_EXPANDTABS, 7, 40, 40, 0, 0, 0x94C1DB6Cul, "right, tabs" },
        { DT_SINGLELINE, 7, 30, 30, 0, 0, 0xB5C9BFF3ul, "single line" },
        { DT_SINGLELINE | DT_EXPANDTABS | DT_CENTER, 7, 20, 30, 0, 0, 0x4663C1EAul, "single line centred" },
        { DT_SINGLELINE | DT_EXPANDTABS | DT_RIGHT, 7, 20, 30, 0, 0, 0x989C4DD5ul, "single line right" },
        { DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS, 3, 30, 50, 11, 5, 0xB5CE3D4Cul, "margins" },
        { DT_WORDBREAK | DT_RIGHT, 1, 30, 50, 5, 11, 0x3A787C16ul, "margins, right" },
        { DT_WORDBREAK | DT_CENTER, 1, 20, 50, 5, 11, 0xEEC5104ul, "margins, centred" },
        { DT_SINGLELINE | DT_END_ELLIPSIS | DT_MODIFYSTRING, 4, 40, 30, 0, 0, 0xBEFD891Bul, "end ellipsis" },
        { DT_SINGLELINE | DT_END_ELLIPSIS | DT_EXPANDTABS | DT_RIGHT, 6, 40, 30, 0, 0, 0x3405F453ul, "end ellipsis, right, tabs" },
        { DT_END_ELLIPSIS | DT_NOPREFIX | DT_MODIFYSTRING, 1, 30, 40, 0, 0, 0x940FB7B9ul, "end ellipsis, lines" },
        { DT_WORDBREAK | DT_END_ELLIPSIS, 5, 40, 40, 0, 0, 0x8A2B804Ful, "end ellipsis, word breaks" },
        { DT_SINGLELINE | DT_WORD_ELLIPSIS | DT_NOPREFIX | DT_MODIFYSTRING, 0, 20, 30, 0, 0, 0x9D53EADFul, "word ellipsis" },
        { DT_WORDBREAK | DT_WORD_ELLIPSIS | DT_NOPREFIX, 1, 40, 50, 0, 0, 0x14410D0Dul, "word ellipsis, word breaks" },
        { DT_WORD_ELLIPSIS | DT_NOPREFIX, 1, 20, 50, 0, 0, 0x3F3B2677ul, "word ellipsis, lines" },
        { DT_PATH_ELLIPSIS | DT_WORDBREAK | DT_NOPREFIX, 9, 20, 50, 0, 0, 0xBE5A552ul, "path ellipsis, word breaks" },
        { DT_WORDBREAK | DT_WORD_ELLIPSIS | DT_EXPANDTABS | DT_RIGHT, 7, 20, 50, 0, 0, 0x64B23C3Eul, "word ellipsis, right, tabs" },
        { DT_WORDBREAK | DT_WORD_ELLIPSIS | DT_CENTER, 5, 30, 50, 0, 0, 0x906B4745ul, "word ellipsis, centred" },
        { DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX | DT_MODIFYSTRING, 8, 40, 30, 0, 0, 0xDA2742FDul, "path ellipsis" },
        { DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_END_ELLIPSIS, 12, 40, 30, 0, 0, 0xD3B2F03Cul, "path and end ellipsis" },
    };
    char b[100];
    for (int i = 0; i < (int)(sizeof g / sizeof *g); i++) {
        seed = 98 + (DWORD)i;
        for (int k = 0; k < g[i].count * MORE; k++) {
            DRAWTEXTPARAMS p = { sizeof p, 0, g[i].left, g[i].right, 0 };
            int n = some_text(b, 1 + rnd(g[i].most), g[i].kinds);
            /* the box a third of a character wider sometimes, sometimes too small for a word */
            int width = rnd(20) * cw + (rnd(3) ? 0 : cw / 3 + 1);
            show(b, n, g[i].f, width);
            one(b, n, width, 24 * lh, g[i].f | DT_NOCLIP, g[i].left ? &p : NULL);
        }
        group(g[i].name, g[i].want);
    }
}

static void chosen(void)
{
    static const struct { const char *s; int n, width, height; UINT f; DRAWTEXTPARAMS p; } t[] = {
        { "", -1, 10, 5, 0, { 0 } }, { "", 0, 10, 5, DT_WORDBREAK, { 0 } }, { "", 0, 10, 5, DT_SINGLELINE, { 0 } },
        { "abc", 0, 10, 5, 0, { 0 } }, { "abc", 2, 10, 5, 0, { 0 } },
        { "abc\r\n", -1, 10, 5, 0, { 0 } }, { "abc\n\n", -1, 10, 5, 0, { 0 } }, { "\n", -1, 10, 5, 0, { 0 } },
        { "abc\n\rdef", -1, 10, 5, 0, { 0 } }, { "abc\r\r\ndef", -1, 10, 5, 0, { 0 } },
        { "abc def", -1, 0, 5, DT_WORDBREAK, { 0 } }, { "abc def", -1, -3, 5, DT_WORDBREAK, { 0 } },
        { "abc def", -1, 0, 0, DT_WORDBREAK | DT_EDITCONTROL, { 0 } },
        /* one line in a taller and a lower box */
        { "abc", -1, 10, 3, DT_SINGLELINE | DT_VCENTER, { 0 } }, { "abc", -1, 10, 5, DT_SINGLELINE | DT_VCENTER, { 0 } },
        { "abc", -1, 10, 3, DT_SINGLELINE | DT_BOTTOM, { 0 } }, { "abc", -1, 10, 1, DT_SINGLELINE | DT_VCENTER, { 0 } },
        { "abc", -1, 10, 0, DT_SINGLELINE | DT_BOTTOM, { 0 } }, { "abc", -1, 10, 3, DT_VCENTER, { 0 } },
        { "abc", -1, 10, 3, DT_BOTTOM, { 0 } }, { "abc", -1, 10, 3, DT_SINGLELINE | DT_VCENTER | DT_BOTTOM, { 0 } },
        { "abc", -1, 10, 3, DT_SINGLELINE | DT_CENTER | DT_RIGHT, { 0 } },
        { "abc\nde", -1, 10, 3, DT_EXTERNALLEADING, { 0 } }, { "abc", -1, 10, 3, DT_SINGLELINE | DT_EXTERNALLEADING, { 0 } },
        { "abc", -1, 10, 3, DT_SINGLELINE | DT_WORDBREAK, { 0 } },
        { "abc def hik lmn", -1, 6, 3, DT_SINGLELINE | DT_WORDBREAK, { 0 } },
        /* prefixes */
        { "a&bc", -1, 10, 3, 0, { 0 } }, { "&a&b", -1, 10, 3, 0, { 0 } }, { "a&&b", -1, 10, 3, 0, { 0 } },
        { "a&&&b", -1, 10, 3, 0, { 0 } }, { "ab&", -1, 10, 3, 0, { 0 } }, { "ab& c", -1, 10, 3, 0, { 0 } },
        { "&ab\n&cd", -1, 10, 3, 0, { 0 } }, { "a&\nb", -1, 10, 3, 0, { 0 } }, { "a&bc", -1, 10, 3, DT_HIDEPREFIX, { 0 } },
        { "a&bc", -1, 10, 3, DT_PREFIXONLY, { 0 } }, { "a&\tb", -1, 20, 3, DT_EXPANDTABS, { 0 } },
        /* tabs: a stop of 3 in the flags, of 5 and none in the structure */
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS, { 0 } }, { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP | 3 << 8, { 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP | 3 << 8, { 1, 0, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP | 10 << 8, { 1, 0, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP, { 1, 0, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_TABSTOP | 3 << 8, { 1, 0, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_TABSTOP | 3 << 8, { 0 } }, { "a\tb\tc", -1, 30, 3, 0, { 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP, { sizeof(DRAWTEXTPARAMS), 5, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS | DT_TABSTOP, { sizeof(DRAWTEXTPARAMS), 0, 0, 0, 0 } },
        { "a\tb\tc", -1, 30, 3, DT_EXPANDTABS, { sizeof(DRAWTEXTPARAMS), 5, 0, 0, 0 } },
        { "aaaaaaaa\tb", -1, 30, 3, DT_EXPANDTABS, { 0 } }, { "a\tb", -1, 30, 3, DT_EXPANDTABS | DT_RIGHT, { 0 } },
        /* margins, in average characters or in pixels, and the length drawn */
        { "abc def hik", -1, 10, 3, 0, { sizeof(DRAWTEXTPARAMS), 0, 2, 1, 0 } },
        { "abc def hik", -1, 10, 3, DT_WORDBREAK, { sizeof(DRAWTEXTPARAMS), 0, 2, 1, 0 } },
        { "abc def hik", -1, 14, 3, DT_WORDBREAK | DT_RIGHT, { sizeof(DRAWTEXTPARAMS), 0, 2, 1, 0 } },
        { "abc", -1, 10, 3, DT_SINGLELINE | DT_CENTER, { sizeof(DRAWTEXTPARAMS), 0, 2, 0, 0 } },
        { "abc", -1, 10, 3, 0, { 0, 0, 2, 1, 0 } },
        { "abc\ndef\nhik\nlmn", -1, 10, 2, 0, { sizeof(DRAWTEXTPARAMS), 0, 0, 0, 0 } },
        { "abc\ndef\nhik\nlmn", -1, 10, 2, DT_EDITCONTROL, { sizeof(DRAWTEXTPARAMS), 0, 0, 0, 0 } },
        { "abcdefhiklmnorstu", -1, 10, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { sizeof(DRAWTEXTPARAMS), 0, 0, 0, 0 } },
        /* paths */
        { "c:\\abc\\def\\hik\\lmn", -1, 14, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 14, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 11, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 7, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 6, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 2, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmnorstu", -1, 10, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmnorstu", -1, 10, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_END_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "abcdefhiklmnor", -1, 10, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c/abc/def/hik/lmn", -1, 11, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\lmn", -1, 11, 2, DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        { "c\\abc\\def\\hik\\", -1, 9, 2, DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING, { 0 } },
        /* dots in the narrowest boxes */
        { "abcdef", -1, 4, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { 0 } }, { "abcdef", -1, 3, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { 0 } },
        { "abcdef", -1, 2, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { 0 } }, { "abcdef", -1, 0, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { 0 } },
        { "abcdef", -1, 6, 2, DT_SINGLELINE | DT_END_ELLIPSIS, { 0 } },
        { "abc\ndef\nhik", -1, 10, 2, DT_END_ELLIPSIS, { 0 } }, { "abc def hik lmn", -1, 4, 2, DT_WORDBREAK | DT_END_ELLIPSIS, { 0 } },
        { "abc def hik lmn", -1, 8, 2, DT_WORDBREAK | DT_END_ELLIPSIS, { 0 } },
    };
    for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) {
        int n = t[i].n < 0 ? len(t[i].s) : t[i].n;
        const DRAWTEXTPARAMS *p = t[i].p.cbSize || t[i].p.iLeftMargin ? &t[i].p : NULL;
        show(t[i].s, n, t[i].f, t[i].width * cw);
        one(t[i].s, t[i].n, t[i].width * cw, t[i].height * lh, t[i].f | DT_NOCLIP, p);
    }
    /* boxes that end after the second line and inside the third or second one */
    for (int i = 0; i < 9; i++) {
        static const UINT f[] = { 0, DT_EDITCONTROL, DT_WORDBREAK, DT_END_ELLIPSIS, DT_WORDBREAK | DT_EDITCONTROL, DT_WORD_ELLIPSIS,
                                  DT_WORDBREAK | DT_END_ELLIPSIS, DT_WORDBREAK | DT_WORD_ELLIPSIS, DT_EDITCONTROL | DT_END_ELLIPSIS };
        DRAWTEXTPARAMS p = { sizeof p, 0, 0, 0, 0 };
        show("abc\ndef\nhik\nlmn\nabc", 19, f[i], 10 * cw);
        one("abc\ndef\nhik\nlmn\nabc", 19, 10 * cw, 2 * lh, f[i], &p);
        one("abc\ndef\nhik\nlmn\nabc", 19, 10 * cw, 2 * lh, f[i] | DT_NOCLIP, &p);
        one("abc\ndef\nhik\nlmn\nabc", 19, 10 * cw, 3 * lh - 1, f[i], &p);
        one("abc\ndef\nhik\nlmn\nabc", 19, 10 * cw, 2 * lh - 1, f[i], &p);
        one("abc\ndef\nhik", 11, 10 * cw, 3 * lh - 1, f[i], &p);
        one("abc def hik lmn abc", 19, 5 * cw, 3 * lh - 1, f[i], &p);
        one("abc\ndef\nhik\nlmn\nabc", 19, 10 * cw, 0, f[i], &p);
    }
    group("chosen texts", 0x1DE2C752ul);
}

/* NULL and "" with a length of -1 or 0: a single line has its height */
static void no_text(void)
{
    static const UINT f[] = { 0, DT_WORDBREAK, DT_EDITCONTROL, DT_SINGLELINE, DT_SINGLELINE | DT_VCENTER, DT_SINGLELINE | DT_BOTTOM,
                              DT_SINGLELINE | DT_END_ELLIPSIS, DT_SINGLELINE | DT_WORDBREAK | DT_RIGHT, DT_END_ELLIPSIS };
    for (int i = 0; i < (int)(sizeof f / sizeof *f) * 16; i++) {
        char none[8] = "";
        DRAWTEXTPARAMS p = { sizeof p, 0, 3, 2, 99 };
        RECT r = { 0, 0, 10 * cw, 5 * lh };
        UINT how = f[i / 16] | (i & 4 ? DT_CALCRECT : 0);
        put_n("%05X no text, way %d: ", (int)how, i & 11);
        put_y(DrawTextExA(mem, i & 1 ? none : NULL, i & 2 ? 0 : -1, &r, how, i & 8 ? &p : NULL));
        put(" ");
        put_x(r.right);
        put(" ");
        put_y(r.bottom);
        put_n(" %d", (int)p.uiLengthDrawn, 0);
        end_rec();
    }
    group("no text", 0xE2D3709ul);
}

/* many lines and many characters: only the numbers. SE's coordinates have
 * 16 bits, so its answers are compared up to 32767 pixels. */
static void long_texts(void)
{
    static char big[70010];
    static const int lines[] = { 127, 128, 129, 130, 500, 1000, 2000 };
    for (int i = 0; i < (int)(sizeof lines / sizeof *lines); i++) {
        for (int k = 0; k < lines[i]; k++)
            big[k * 3] = 'a', big[k * 3 + 1] = '\r', big[k * 3 + 2] = '\n';
        big[lines[i] * 3] = 0;
        RECT r = { 0, 0, 100, 10 };
        put_n("%d lines: ", lines[i], 0);
        put_y(DrawTextA(mem, big, -1, &r, DT_CALCRECT));
        put(" ");
        put_x(r.right);
        put(" ");
        put_y(r.bottom);
        end_rec();
    }
    static const int chars[] = { 511, 512, 513, 1023, 1024, 1025, 2048, 4000, 5000, 30000, 32767, 32768, 40000 };
    for (int i = 0; i < (int)(sizeof chars / sizeof *chars); i++) {
        for (int k = 0; k < chars[i]; k++)
            big[k] = k % 7 == 6 ? ' ' : (char)('a' + k % 7);
        big[chars[i]] = 0;
        for (int k = 0; k < 4; k++) {
            if (chars[i] > (k == 0 ? 4000 : k == 3 ? 2048 : 65536))
                continue;
            RECT r = { 0, 0, k == 3 ? cw / 2 : 40 * cw, 10 };
            UINT f = k == 0 ? 0 : k == 3 ? DT_WORDBREAK | DT_EDITCONTROL : DT_WORDBREAK;
            put_n("%d characters, way %d: ", chars[i], k);
            put_y(DrawTextA(mem, big, k == 2 ? chars[i] : -1, &r, f | DT_CALCRECT));
            put(" ");
            put_x(r.right);
            put(" ");
            put_y(r.bottom);
            end_rec();
        }
    }
#ifndef TEXTS_MAIN
    /* past SE's 16 bits, and DrawTextW, which SE does not have */
    static WCHAR wide[70010];
    for (int k = 0; k < 70000; k++)
        wide[k] = (WCHAR)(big[k] = k % 2 ? '\n' : 'a');
    big[70000] = 0;
    wide[70000] = 0;
    RECT ra = { 0, 0, 100, 10 }, rw = ra;
    int ha = DrawTextA(mem, big, -1, &ra, DT_CALCRECT), hw = DrawTextW(mem, wide, -1, &rw, DT_CALCRECT);
    if (ha != 35001 * lh || ra.bottom != ha || ra.right != cw || hw != ha || rw.bottom != ha || rw.right != cw)
        fail(214, "DrawText, 35001 lines");
#endif
    /* the last lines of a long text drawn, the rest above the bitmap */
    for (int i = 0; i < 2; i++) {
        int n = 0;
        for (int k = 0; k < 300; k++)
            n += wsprintfA(big + n, "%c%c%c\r\n", alphabet[k % 20], alphabet[k / 20], alphabet[k % 7]);
        RECT r = { 0, -295 * lh, CX, CY };
        clear();
        put_y(i ? DrawTextA(mem, big, n, &r, DT_WORDBREAK) : DrawTextA(mem, big, n, &r, DT_NOCLIP));
        read_back();
        end_rec();
    }
    group("long texts", 0x4A01E0F6ul);
}

/* a mapping mode whose y grows upwards */
static void mapped(void)
{
    static const char s[] = "abc def hik\nlmn";
    RECT r = { 0, 0, 7 * cw, 0 };
    SetMapMode(mem, MM_ANISOTROPIC);
    SetWindowExtEx(mem, 1, 1, NULL);
    SetViewportExtEx(mem, 1, -1, NULL);
    put("upwards: ");
    put_y(DrawTextA(mem, s, -1, &r, DT_CALCRECT | DT_WORDBREAK));
    put(" ");
    put_x(r.right);
    put(" ");
    put_y(r.bottom);
    end_rec();
    SetMapMode(mem, MM_TEXT);
    group("upwards", 0xC86EA70ul);
}

void test_texts(void)
{
    static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = { { sizeof bi.h, CX, -CY, 1, 8, BI_RGB, 0, 0, 0, 256, 0 }, { { 0, 0, 0, 0 } } };
    for (int i = 0; i < 256; i++)
        bi.c[i].rgbRed = bi.c[i].rgbGreen = bi.c[i].rgbBlue = (BYTE)i;
    mem = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(mem, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!bm)
        fail(214, "a bitmap for DrawText");
    HGDIOBJ ob = SelectObject(mem, bm), of = SelectObject(mem, GetStockObject(ANSI_FIXED_FONT));
    TEXTMETRICA tm;
    GetTextMetricsA(mem, &tm);
    cw = tm.tmAveCharWidth;
    lh = tm.tmHeight;
    asc = tm.tmAscent;
    if (cw > 16 || lh > 24)
        fail(214, "the fixed font's size");
    SetTextColor(mem, RGB(255, 255, 255));
    SetBkMode(mem, TRANSPARENT);
    learn_glyphs();
#ifdef TEXTS_MAIN
    char t[100];
    wsprintfA(t, "cell %d x %d, ascent %d, leading %d, underline %d", cw, lh, asc, (int)tm.tmExternalLeading, ulrow);
    note(t);
#endif
    chosen();
    no_text();
    random_texts();
    long_texts();
    mapped();
    SelectObject(mem, of);
    SelectObject(mem, ob);
    DeleteObject(bm);
    DeleteDC(mem);
}

#ifdef TEXTS_MAIN
static void say(const char *a)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
}
int len(const char *s) { return lstrlenA(s); }
void note(const char *what) { say("DRAWTEST: "); say(what); say("\r\n"); }
void fail(int n, const char *what)
{
    note("FAIL");
    note(what);
    ExitProcess((UINT)n);
}
void WINAPI start(void)
{
    test_texts();
    note("done");
    ExitProcess(0);
}
#endif
