/* SPDX-License-Identifier: GPL-2.0-or-later
 * Checks that write down what a control does as records of text, one for
 * each case: GUITEST compares a checksum of the records of a group with the
 * one of Windows 98 SE, a program of its own (RECORDS_ALONE, with
 * RECORDS_MAIN) prints them there and here. RECORDS_CHECK is the check's
 * number in GUITEST. */
#ifndef RECORDS_H
#define RECORDS_H

static void __attribute__((unused)) zero(void *p, size_t n)
{
    for (volatile BYTE *b = p; n--;)
        *b++ = 0;
}
#ifdef RECORDS_ALONE
#include "alone.h"
#endif

static char rec[8000];
static int nrec;
static DWORD sum;

static void put(const char *s)
{
    while (*s && nrec < (int)sizeof rec - 1)
        rec[nrec++] = *s++;
    rec[nrec] = 0;
}
static void put_d(const char *fmt, int a, int b, int c, int d)
{
    char t[128];
    wsprintfA(t, fmt, a, b, c, d);
    put(t);
}
/* the arguments are evaluated in their order */
#define P1(f, a) put_d(f, (int)(a), 0, 0, 0)
#define P2(f, a, b) do { int a_ = (int)(a), b_ = (int)(b); put_d(f, a_, b_, 0, 0); } while (0)
#define P4(f, a, b, c, d) do { int a_ = (int)(a), b_ = (int)(b), c_ = (int)(c), d_ = (int)(d); put_d(f, a_, b_, c_, d_); } while (0)
static void __attribute__((unused)) put_rect(const RECT *r)
{
    P4("(%d,%d,%d,%d)", r->left, r->top, r->right, r->bottom);
}
static void __attribute__((unused)) put_region(HRGN g)
{
    static struct { RGNDATAHEADER h; RECT r[64]; } d;
    if (!GetRegionData(g, sizeof d, (RGNDATA *)&d)) {
        put("(?)");
        return;
    }
    for (DWORD i = 0; i < d.h.nCount; i++)
        put_rect(&d.r[i]);
}
static void end_rec(void)
{
    for (int i = 0; i < nrec; i++)
        sum = (sum << 5 | sum >> 27) ^ (BYTE)rec[i];
#ifdef RECORDS_ALONE
    note(rec);
#endif
    nrec = 0;
    rec[0] = 0;
}
static int __attribute__((unused)) screen_bits(void)
{
    HDC dc = GetDC(NULL);
    int n = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return n;
}
/* the sum of a group that shows the window texts' font: the system disk's
 * is higher */
static DWORD __attribute__((unused)) in_font(DWORD want)
{
    TEXTMETRICA tm;
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return tm.tmHeight == 13 ? want : 0;
}
/* want: the sum on Windows 98 SE, 0 where there is none to compare with */
static void group(const char *name, DWORD want)
{
    char t[100];
    if (nrec)
        end_rec();
    wsprintfA(t, "%s: sum %08lX", name, sum);
#ifdef RECORDS_ALONE
    note(t);
#else
    if (want && sum != want)
        fail(RECORDS_CHECK, t);
#endif
    (void)want;
    sum = 0;
}

/* A program that is only these checks. "NAME 16" runs with the desktop at
 * that many bits a pixel. */
#define RECORDS_MAIN(name, test) \
static void run(void) \
{ \
    const char *c = GetCommandLineA(); \
    int bpp = 0; \
    while (*c) \
        c++; \
    for (int k = 1; c[-1] >= '0' && c[-1] <= '9'; k *= 10) \
        bpp += (*--c - '0') * k; \
    if (bpp && *--c == ' ') { \
        DEVMODEA m; \
        zero(&m, sizeof m); \
        m.dmSize = sizeof m; \
        m.dmBitsPerPel = (DWORD)bpp; \
        m.dmPelsWidth = 640; \
        m.dmPelsHeight = 480; \
        m.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT; \
        ChangeDisplaySettingsA(&m, 0); \
    } \
    P1("%d bits", screen_bits()); \
    note(rec); \
    nrec = 0; \
    test(); \
} \
ALONE_MAIN(name, run())

#endif
