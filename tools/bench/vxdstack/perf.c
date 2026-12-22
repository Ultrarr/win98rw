/* SPDX-License-Identifier: GPL-2.0-or-later
 * One ordinary DIOCTEST.VXD and one client across all 486 kernels.
 * Measure the complete successful Win32 calls, including result checks.
 * base is an adjacent QPC pair per round, not a per-call deduction.
 */
#include <windows.h>

enum { ROUNDS = 9, BLOCK = 128, WARM = 3, REVERSE = 1, COUNTS = 2 };

static void note(const char *s)
{
    for (; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static void field(const char *name, DWORD value)
{
    char digits[11], *p = digits + sizeof digits;
    *--p = 0;
    do {
        *--p = '0' + value % 10;
    } while ((value /= 10));
    note(name);
    note(p);
}

static int request(HANDLE h, unsigned op)
{
    DWORD n = 0;
    if (op == REVERSE) {
        char output[16] = { 0 };
        if (!DeviceIoControl(h, REVERSE, "abcdef", 6, output, sizeof output, &n, NULL) || n != 6)
            return 0;
        for (unsigned i = 0; i < 6; i++)
            if (output[i] != "fedcba"[i])
                return 0;
        return 1;
    }
    struct {
        DWORD inits, opens, closes, exits, vm, device, overlapped;
    } c = { 0 };
    return DeviceIoControl(h, COUNTS, NULL, 0, &c, sizeof c, &n, NULL) && n == sizeof c &&
           c.inits == 1 && c.opens == 1 && !c.closes && !c.exits &&
           c.vm && c.device == (DWORD)h && !c.overlapped;
}

static int measure(HANDLE h, DWORD ticks[ROUNDS][3])
{
    LARGE_INTEGER start, end;
    for (unsigned i = 0; i < WARM; i++)
        if (!request(h, REVERSE) || !request(h, COUNTS))
            return 0;
    if (!QueryPerformanceCounter(&end))
        return 0;
    for (unsigned r = 0; r < ROUNDS; r++) {
        for (unsigned pos = 0; pos < 3; pos++) {
            unsigned op = (r + pos) % 3;    /* rotate base, reverse, counts */
            if (!QueryPerformanceCounter(&start) || start.QuadPart < end.QuadPart)
                return 0;
            if (op)
                for (unsigned i = 0; i < BLOCK; i++)
                    if (!request(h, op))
                        return 0;
            if (!QueryPerformanceCounter(&end) || end.QuadPart < start.QuadPart)
                return 0;
            ULONGLONG delta = (ULONGLONG)end.QuadPart - (ULONGLONG)start.QuadPart;
            if ((op && !delta) || delta > 0xffffffffULL)
                return 0;
            ticks[r][op] = (DWORD)delta;
        }
    }
    return 1;
}

void WINAPI start(void)
{
    LARGE_INTEGER freq;
    DWORD ticks[ROUNDS][3];
    HANDLE h = CreateFileA("\\\\.\\C:\\DIOCTEST.VXD", 0, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        note("VP FAIL open\r\n");
        ExitProcess(1);
    }
    int ok = QueryPerformanceFrequency(&freq) && freq.QuadPart == 1193182 && measure(h, ticks);
    if (!CloseHandle(h) || !ok) {
        note("VP FAIL measure or close\r\n");
        ExitProcess(2);
    }
    field("VP QPC=", freq.LowPart);
    field(" block=", BLOCK);
    field(" warm=", WARM);
    field(" calls=", ROUNDS * 2 * BLOCK);
    note("\r\n");
    for (unsigned r = 0; r < ROUNDS; r++) {
        field("VP round=", r + 1);
        field(" base=", ticks[r][0]);
        field(" reverse=", ticks[r][REVERSE]);
        field(" counts=", ticks[r][COUNTS]);
        note("\r\n");
    }
    note("VP DONE\r\n");
    ExitProcess(0);
}
