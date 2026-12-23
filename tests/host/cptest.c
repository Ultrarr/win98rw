/* The generated reverse map of WideCharToMultiByte (tools/mkcp.py, cp_to)
 * against a search of the code page itself: every UTF-16 unit, every code
 * page, with best fits and without.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "cptab.h"

/* our choice of stand-ins, the same as in mkcp.py */
static int best_fit(unsigned c)
{
    static const char latin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    switch (c) {
    case 0xA0: case 0x2002: case 0x2003: case 0x2009: return ' ';
    case 0xAB: case 0xBB: case 0x201C: case 0x201D: case 0x201E: return '"';
    case 0x2018: case 0x2019: case 0x201A: case 0xB4: return '\'';
    case 0x2013: case 0x2014: case 0xAD: case 0x2212: return '-';
    case 0x2026: return '.';
    case 0x2022: case 0xB7: return '*';
    case 0x2116: return 'N';
    case 0xA9: return 'c';
    case 0xAE: return 'R';
    case 0xA6: return '|';
    case 0xD7: case 0xF7: return 0;
    }
    return c >= 0xC0 && c <= 0xFF ? latin1[c - 0xC0] : 0;
}

static int exact(const unsigned short *hi, int oem, unsigned c)
{
    for (int i = 0; i < 128; i++)
        if (hi[i] == c)
            return 0x80 + i;
    for (int i = 1; oem && i < 32; i++)
        if (cp_glyphs[i] == c)
            return i;
    return oem && c == CP_GLYPH_7F ? 0x7F : 0;
}

static void check(int cp, int oem, const unsigned short *hi, const unsigned char *to, unsigned size)
{
    assert(size == CP_TO_END >> 5);
    for (unsigned c = 0x80; c < 0x10000; c++) {
        int b = c < CP_TO_END ? cp_to[to[c >> 5]][c & 31] : 0;
        int want = exact(hi, oem, c), fits = b >= 0x20 && b < 0x7F;
        /* what nls.c takes for a best fit is one */
        if ((fits ? 0 : b) != want || (!want && b != best_fit(c))) {
            printf("cptest: code page %d, U+%04X: %02X\n", cp, c, b);
            assert(0);
        }
    }
}

int main(void)
{
#define X(n, o) check(n, o, cp_hi_##n, cp_to_##n, sizeof cp_to_##n);
    CP_TABLES(X)
#undef X
    puts("cptest: PASS");
    return 0;
}
