/* LOCKPROBE.EXE - the descriptor that Lock and GetSurfaceDesc give back,
 * Windows 98 and win98rw: the primary surface through IDirectDraw and
 * IDirectDraw2, an off-screen surface in system memory through
 * IDirectDraw and IDirectDraw7, and a surface on the caller's memory
 * (SetSurfaceDesc, and CreateSurface with DDSD_LPSURFACE). Each line has dwFlags, the pitch and whether
 * lpSurface is set. The log goes to C:\LOCKPROBE.LOG (appended) and
 * the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

/* the interface IDs, here so that the probe needs no dxguid library */
static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static const GUID iid_dd7 = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };

static HANDLE log_file;
static char line[200];

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void show1(const char *what, IDirectDrawSurface *s)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface_GetSurfaceDesc(s, &d);
    wsprintfA(line, "LOCKPROBE: %s: GetSurfaceDesc %08lx flags %08lx surface %s", what,
              (unsigned long)hr, d.dwFlags, d.lpSurface ? "set" : "NULL");
    note(line);
    memset(&d, 0xCC, sizeof d);
    d.dwSize = sizeof d;
    hr = IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    wsprintfA(line, "LOCKPROBE: %s: Lock %08lx flags %08lx pitch %ld surface %s", what,
              (unsigned long)hr, d.dwFlags, d.lPitch, d.lpSurface ? "set" : "NULL");
    note(line);
    if (!hr)
        IDirectDrawSurface_Unlock(s, NULL);
}

static void show7(const char *what, IDirectDrawSurface7 *s)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_GetSurfaceDesc(s, &d);
    wsprintfA(line, "LOCKPROBE: %s: GetSurfaceDesc %08lx flags %08lx surface %s", what,
              (unsigned long)hr, d.dwFlags, d.lpSurface ? "set" : "NULL");
    note(line);
    memset(&d, 0xCC, sizeof d);
    d.dwSize = sizeof d;
    hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    wsprintfA(line, "LOCKPROBE: %s: Lock %08lx flags %08lx pitch %ld surface %s", what,
              (unsigned long)hr, d.dwFlags, d.lPitch, d.lpSurface ? "set" : "NULL");
    note(line);
    if (!hr)
        IDirectDrawSurface7_Unlock(s, NULL);
}

static BYTE client[64 * 64 * 4];

static void run(void)
{
    IDirectDraw *dd = NULL;
    HRESULT hr = DirectDrawCreate(NULL, &dd, NULL);
    if (hr) {
        wsprintfA(line, "LOCKPROBE: DirectDrawCreate %08lx", (unsigned long)hr);
        note(line);
        return;
    }
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);

    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    IDirectDrawSurface *s = NULL;
    if (!IDirectDraw_CreateSurface(dd, &d, &s, NULL)) {
        show1("primary (DirectDraw)", s);
        IDirectDrawSurface_Release(s);
    }

    IDirectDraw2 *dd2 = NULL;
    if (!IDirectDraw_QueryInterface(dd, &iid_dd2, (void **)&dd2)) {
        s = NULL;
        if (!IDirectDraw2_CreateSurface(dd2, &d, &s, NULL)) {
            show1("primary (DirectDraw2)", s);
            IDirectDrawSurface_Release(s);
        }
        IDirectDraw2_Release(dd2);
    }

    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = 64;
    d.dwHeight = 64;
    s = NULL;
    if (!IDirectDraw_CreateSurface(dd, &d, &s, NULL)) {
        show1("system memory (DirectDraw)", s);
        IDirectDrawSurface_Release(s);
    }
    IDirectDraw_Release(dd);

    IDirectDraw7 *dd7 = NULL;
    hr = DirectDrawCreateEx(NULL, (void **)&dd7, &iid_dd7, NULL);
    if (hr) {
        wsprintfA(line, "LOCKPROBE: DirectDrawCreateEx %08lx", (unsigned long)hr);
        note(line);
        return;
    }
    IDirectDraw7_SetCooperativeLevel(dd7, NULL, DDSCL_NORMAL);
    DDSURFACEDESC2 d2;
    memset(&d2, 0, sizeof d2);
    d2.dwSize = sizeof d2;
    d2.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d2.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    d2.dwWidth = 64;
    d2.dwHeight = 64;
    IDirectDrawSurface7 *s7 = NULL;
    if (!IDirectDraw7_CreateSurface(dd7, &d2, &s7, NULL)) {
        show7("system memory (DirectDraw7)", s7);
        DDSURFACEDESC2 c;
        memset(&c, 0, sizeof c);
        c.dwSize = sizeof c;
        c.dwFlags = DDSD_LPSURFACE | DDSD_PITCH | DDSD_WIDTH | DDSD_HEIGHT;
        c.dwWidth = 64;
        c.dwHeight = 64;
        c.lPitch = 64 * 4;
        c.lpSurface = client;
        hr = IDirectDrawSurface7_SetSurfaceDesc(s7, &c, 0);
        wsprintfA(line, "LOCKPROBE: SetSurfaceDesc %08lx", (unsigned long)hr);
        note(line);
        if (!hr)
            show7("caller's memory (DirectDraw7)", s7);
        IDirectDrawSurface7_Release(s7);
    }
    d2.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_LPSURFACE | DDSD_PITCH;
    d2.lPitch = 64 * 4;
    d2.lpSurface = client;
    s7 = NULL;
    hr = IDirectDraw7_CreateSurface(dd7, &d2, &s7, NULL);
    wsprintfA(line, "LOCKPROBE: CreateSurface on the caller's memory %08lx", (unsigned long)hr);
    note(line);
    if (!hr) {
        show7("created on caller's memory (DirectDraw7)", s7);
        IDirectDrawSurface7_Release(s7);
    }
    IDirectDraw7_Release(dd7);
}

void __stdcall start(void)
{
    log_file = CreateFileA("C:\\LOCKPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    run();
    note("LOCKPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
