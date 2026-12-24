/* Output and checks of a test program with the C library: TEST, its name,
 * comes first. With /T the lines go to the debug console too.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TEST_CRT_H
#define TEST_CRT_H
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int testmode;

static void dbgcon(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void __attribute__((unused)) fail(int n, const char *what, long got)
{
    char b[256];
    DWORD err = GetLastError();
    snprintf(b, sizeof b, TEST ": FAIL %d: %s (got %ld = %lxh, error %lu)\r\n", n, what, got, got, err);
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}
#define CHECK(n, cond, what, got) do { if (!(cond)) fail(n, what, (long)(got)); } while (0)

#endif
