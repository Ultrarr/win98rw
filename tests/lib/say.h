/* Output and numbered checks of a test that needs no USER32, so no
 * wsprintf. TEST, its name, comes first; the exit code is the failed
 * check's number, 0 = pass. With /T the lines go to the debug console too.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SAY_H
#define SAY_H
#include "guest.h"

static int testmode;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)len(s), &w, NULL);
    if (testmode)
        debug_out(s);
}

/* v in decimal, at least width digits */
static void say_num(long v, int width)
{
    char t[16], *p = t + sizeof t - 1;
    unsigned long u = v < 0 ? -(unsigned long)v : (unsigned long)v;
    *p = 0;
    do
        *--p = (char)('0' + u % 10);
    while ((u /= 10) || t + sizeof t - 1 - p < width);
    if (v < 0)
        *--p = '-';
    say(p);
}

/* the line "TEST: what v" */
static inline void num(const char *what, long v)
{
    say(TEST ": ");
    say(what);
    say(" ");
    say_num(v, 1);
    say("\r\n");
}

static void fail(int n, const char *what)
{
    say(TEST ": FAIL ");
    say_num(n, 2);
    say(": ");
    say(what);
    say("\r\n");
#ifdef TEST_CLEANUP
    TEST_CLEANUP;
#endif
    ExitProcess((UINT)n);
}
#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)

#endif
