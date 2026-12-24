/* SPDX-License-Identifier: GPL-2.0-or-later
 * The end of a group of GUITEST's checks (-DALONE): a program that is only
 * these checks, for Windows 98 too. It has what they need of guitest.c, and
 * start(). The checks call either fail(), which ends the program, or with
 * ALONE_GOES_ON defined print what differs and go on. */
#include "../../apps/app.h"

static const char *test_name;

static void line(const char *mark, const char *what)
{
    debug_out(test_name);
    debug_out(mark);
    debug_out(what);
    debug_out("\r\n");
}
int len(const char *s) { return lstrlenA(s); }
int same(const char *a, const char *b) { return !lstrcmpA(a, b); }
void note(const char *what) { line(": ", what); }
void fail(int n, const char *what)
{
#ifdef ALONE_GOES_ON
    (void)n;
    line(": differs: ", what);
#else
    line(": FAIL: ", what);
    ExitProcess((UINT)n);
#endif
}
void pump(void)
{
    MSG m;
    for (int i = 0; i < 1000 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

#define ALONE_MAIN(name, ...) \
void WINAPI start(void) \
{ \
    test_name = name; \
    __VA_ARGS__; \
    note("done"); \
    ExitProcess(0); \
}
