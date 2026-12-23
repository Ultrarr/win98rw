/* APPYDRV.DRV: a 16-bit installable driver for APPYTEST: SYSTEM.INI's
 * [boot] drivers= can load it, and APPYTST.VXD calls its functions at
 * application time. It writes what it is asked to the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

#ifdef REFUSE                           /* APPYREF.DRV answers DRV_LOAD with 0 */
#define NAME "APPYREF"
#define LOADED 0
#else
#define NAME "APPYDRV"
#define LOADED 1
#endif

static WORD enabled;                    /* DRV_ENABLEs since it was loaded */

void debug_byte(char c);
#pragma aux debug_byte = "out 0E9h, al" parm [al];

static void out(LPCSTR s)
{
    while (*s)
        debug_byte(*s++);
}

LRESULT WINAPI __loadds DriverProc(DWORD id, HDRVR h, UINT msg, LPARAM l1, LPARAM l2)
{
    char b[128];
    wsprintf(b, NAME ": message %u, id %lx, %s handle, %lx, %lx\r\n", msg, id, (LPCSTR)(h ? "a" : "no"), l1, l2);
    out(b);
    switch (msg) {
    case DRV_ENABLE:
        enabled++;
        return 1;
    case DRV_LOAD:
        return LOADED;
    case DRV_OPEN:
        return 0x1234;
    case DRV_CLOSE:
    case DRV_DISABLE:
    case DRV_FREE:
        return 1;
    }
    return DefDriverProc(id, h, msg, l1, l2);
}

DWORD WINAPI __loadds AppyAdd(WORD a, DWORD b)
{
    return b + a;
}

/* the length and the first letter */
DWORD WINAPI __loadds AppyStr(LPCSTR s)
{
    return MAKELONG((BYTE)s[0], lstrlen(s));
}

/* ms go by, others may run as 16-bit programs let them; how long it was */
DWORD WINAPI __loadds AppyWait(WORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (GetTickCount() - t < ms)
        PeekMessage(&m, NULL, 0, 0, PM_NOREMOVE);
    return GetTickCount() - t;
}

DWORD WINAPI __loadds AppyEnabled(void)
{
    return enabled;
}

/* the module handle of the driver that refused to load: 0 */
DWORD WINAPI __loadds AppyRefused(void)
{
    return GetModuleHandle("APPYREF.DRV");
}

int WINAPI LibMain(HINSTANCE h, WORD ds, WORD heap, LPSTR cmd)
{
    return 1;
}
