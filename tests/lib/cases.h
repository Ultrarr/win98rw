/* A drawing probe's cases against what Windows 98 did (/C). Each logs a
 * line with a CRC-32; the header with the references is made from the
 * lines of Windows 98 and has, for the known differences, ours.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"
#include "crc.h"

static int all, check;          /* /A: pictures as well; /C */
static int same, known, bad;    /* cases as on Windows 98, that differ as we know, others */

/* The switches. The log goes to port E9h, without /T also to
 * C:\NAME.LOG (how: probe.h). 1: with /T. */
static inline int case_switches(const char *name, DWORD how)
{
    const char *c = GetCommandLineA();
    all = has(c, 'a');
    check = has(c, 'c');
    if (has(c, 't'))
        return 1;
    log_open(name, how);
    return 0;
}

/* the last lines, and the end of the program; complete: no case is missing */
static void __attribute__((noreturn)) cases_end(const char *name, int complete)
{
    char b[120];
    if (check) {
        bad += !complete;
        wsprintfA(b, "%s: %d as Windows 98, %d known differences, %d changed", name, same, known, bad);
        note(b);
        wsprintfA(b, "%s: %s", name, bad ? "FAIL" : "PASS");
        note(b);
    }
    wsprintfA(b, "%s: done", name);
    note(b);
    ExitProcess(bad != 0);
}

#ifdef CASE_TEXT                /* the longest text of a case */
static char text[CASE_TEXT];    /* what its calls returned */
static int len;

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
#endif

#ifdef CASE_NUMBERS
/* The next case's sum c against the references in their order, se[], and
 * the known differences, ours[]. Is it to be logged? */
static int ncase;
static int case_logged(DWORD c)
{
    const int i = ncase++;
    if (!check)
        return 1;
    if (i < (int)(sizeof se / sizeof se[0]) && se[i] == c) {
        same++;
        return 0;
    }
    for (int k = 0; k < (int)(sizeof ours / sizeof ours[0]); k++)
        if (ours[k].i == i && ours[k].crc == c) {
            known++;
            return 0;
        }
    return ++bad <= 40;
}
#endif
