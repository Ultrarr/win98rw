/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the lab's guest programs share: the log on port E9h, a check that
 * ends the program, and calls of a driver. TAG, which starts a program's
 * lines, is defined before the include. */
#include <windows.h>
#include "../../../apps/app.h"

static __attribute__((unused)) volatile int busy;   /* the driver may have a wait, a caller or a timer */

#define note debug_out
static __attribute__((unused)) void number(DWORD n)
{
    char buf[11], *p = buf + sizeof buf;
    *--p = 0;
    do {
        *--p = '0' + n % 10;
    } while ((n /= 10));
    note(p);
}
static __attribute__((unused)) void field(const char *s, DWORD n)
{
    note(s);
    number(n);
}

#ifdef TAG
static void check(int ok, DWORD line)
{
    DWORD error = GetLastError();
    if (ok)
        return;
    field("\r\n" TAG " FAIL line=", line);
    field(" error=", error);
    note("\r\n");
    while (busy)                    /* never unload a driver that is in use */
        Sleep(1000);
    ExitProcess(1);
}
#define REQUIRE(x) check(!!(x), __LINE__)

/* a device's function, with n input DWORDs */
static __attribute__((unused)) BOOL call_vxd(HANDLE h, DWORD code, void *in, DWORD n)
{
    DWORD got;
    return DeviceIoControl(h, code, in, n * sizeof(DWORD), NULL, 0, &got, NULL);
}
/* the service that makes a driver's handle of an event */
static __attribute__((unused)) void *event_opener(void)
{
    void *f = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    REQUIRE(f);
    return f;
}
/* the driver's counters */
static __attribute__((unused)) void read_counts(HANDLE h, DWORD code, void *r, DWORD size)
{
    DWORD n = 0;
    REQUIRE(DeviceIoControl(h, code, NULL, 0, r, size, &n, NULL) && n == size);
}
/* "\\\\.\\C:\\NAME.VXD" loads the driver, which goes when its last handle is
 * closed; "\\\\.\\NAME" opens the loaded one again */
static __attribute__((unused)) HANDLE open_vxd(const char *path)
{
    DWORD how = path[5] == ':' ? FILE_FLAG_DELETE_ON_CLOSE : 0;
    HANDLE h = CreateFileA(path, 0, 0, NULL, OPEN_EXISTING, how, NULL);
    if (h == INVALID_HANDLE_VALUE)
        field(" open_error=", GetLastError());
    REQUIRE(h != INVALID_HANDLE_VALUE);
    return h;
}
static __attribute__((unused)) HANDLE new_event(const char *name)
{
    HANDLE h = CreateEventA(NULL, TRUE, FALSE, name);
    REQUIRE(h && GetLastError() != ERROR_ALREADY_EXISTS);
    return h;
}
#endif
