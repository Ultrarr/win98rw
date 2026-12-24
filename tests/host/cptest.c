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

/* the first and last letters of the ranges that have case, a neighbour that
 * has none, and types: written down here, not worked out */
static void check_classes(void)
{
    static const unsigned pairs[][2] = {            /* upper, lower */
        { 'A', 'a' }, { 'Z', 'z' }, { 0xC0, 0xE0 }, { 0xDE, 0xFE }, { 0x178, 0xFF }, { 0x100, 0x101 }, { 0x139, 0x13A },
        { 0x147, 0x148 }, { 0x14A, 0x14B }, { 0x176, 0x177 }, { 0x179, 0x17A }, { 0x17D, 0x17E }, { 0x391, 0x3B1 },
        { 0x3AB, 0x3CB }, { 0x400, 0x450 }, { 0x401, 0x451 }, { 0x40F, 0x45F }, { 0x410, 0x430 }, { 0x42F, 0x44F },
        { 0x460, 0x461 }, { 0x480, 0x481 }, { 0x490, 0x491 }, { 0x4BE, 0x4BF } };
    static const unsigned plain[] = { '@', '[', '`', '{', 0xD7, 0xF7, 0xDF, 0x138, 0x149, 0x17F, 0x3A2, 0x3C2, 0x482, 0x48F };
    static const unsigned types[][2] = {
        { 0, 0x20 }, { 9, 0x68 }, { 13, 0x28 }, { ' ', 0x48 }, { '0', 0x84 }, { 'F', 0x181 }, { 'G', 0x101 },
        { 'f', 0x182 }, { 'g', 0x102 }, { '.', 0x10 }, { 0x7F, 0x20 }, { 0x9F, 0x20 }, { 0xA0, 0x48 }, { 0xDF, 0x102 },
        { 0x416, 0x101 }, { 0x436, 0x102 }, { 0x482, 0x10 } };
#define CLASS(c) cp_classes[cp_class[c]]
    for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        unsigned u = pairs[i][0], l = pairs[i][1];
        assert(u + CLASS(u).lower == l && l + CLASS(l).upper == u && !CLASS(u).upper && !CLASS(l).lower);
    }
    for (unsigned i = 0; i < sizeof plain / sizeof *plain; i++)
        assert(!CLASS(plain[i]).upper && !CLASS(plain[i]).lower);
    for (unsigned i = 0; i < sizeof types / sizeof *types; i++)
        assert(CLASS(types[i][0]).type == types[i][1]);
    for (unsigned c = 0; c < CP_CLASS_END; c++) {   /* case goes there and back, but for the micro sign */
        unsigned u = c + CLASS(c).upper, l = c + CLASS(c).lower;
        assert(u < CP_CLASS_END && l < CP_CLASS_END && (c == 0xB5 || u == c || u + CLASS(u).lower == c));
        assert(l == c || l + CLASS(l).upper == c || c == 0x130);
    }
    assert(cp_classes[CP_CLASS_SPACE].type == 8 && cp_classes[CP_CLASS_OTHER].type == 0x10);
}

int main(void)
{
    check_classes();
#define X(n, o) check(n, o, cp_hi_##n, cp_to_##n, sizeof cp_to_##n);
    CP_TABLES(X)
#undef X
    puts("cptest: PASS");
    return 0;
}
