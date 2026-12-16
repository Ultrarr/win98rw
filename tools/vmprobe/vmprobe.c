/* VMPROBE.EXE - how DirectDraw manages video memory, Windows 98 and
 * win98rw: free and total counts, filling video memory with equal
 * surfaces, holes left by releases and what a larger request does with
 * them, where each surface is placed (offset from the primary), what
 * happens without a location once video memory is full, and lost
 * surfaces, Restore and the counts across display mode changes.
 * Exclusive mode at 640x480x8. The log goes to C:\VMPROBE.LOG (appended)
 * and the emulator debug console, or the console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0500
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static HANDLE log_file;
static HWND win;
static char line[320];
static IDirectDraw2 *dd;
static BYTE *base;                      /* the primary's first byte */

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

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static DWORD vfree(DWORD *total)
{
    DDSCAPS c = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY };
    DWORD t = 0, f = 0;
    HRESULT hr = IDirectDraw2_GetAvailableVidMem(dd, &c, &t, &f);
    if (total)
        *total = t;
    return hr ? 0xFFFFFFFF : f;
}

static void counts(const char *what)
{
    DWORD t, f = vfree(&t);
    DDCAPS hw = { 0 }, em = { 0 };
    hw.dwSize = em.dwSize = sizeof hw;
    IDirectDraw2_GetCaps(dd, &hw, &em);
    wsprintfA(line, "VMPROBE: %s: avail %lu of %lu, caps %lu of %lu", what, f, t, hw.dwVidMemFree, hw.dwVidMemTotal);
    note(line);
}

/* Offset from the primary, or a mark for system memory and failures. */
static void where(IDirectDrawSurface *s, char *out)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    if (hr) {
        wsprintfA(out, "lock %08lx", hr);
        return;
    }
    IDirectDrawSurface_Unlock(s, NULL);
    DDSCAPS c;
    IDirectDrawSurface_GetCaps(s, &c);
    if (c.dwCaps & DDSCAPS_SYSTEMMEMORY)
        wsprintfA(out, "sys pitch %ld", d.lPitch);
    else
        wsprintfA(out, "+%lx pitch %ld", (DWORD)((BYTE *)d.lpSurface - base), d.lPitch);
}

static HRESULT make(DWORD w, DWORD h, DWORD caps, IDirectDrawSurface **s)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    *s = NULL;
    return IDirectDraw2_CreateSurface(dd, &d, s, NULL);
}

static IDirectDrawSurface *one(const char *name, DWORD w, DWORD h, DWORD caps)
{
    IDirectDrawSurface *s;
    HRESULT hr = make(w, h, caps, &s);
    char at[48] = "-";
    if (!hr)
        where(s, at);
    wsprintfA(line, "VMPROBE: %s %lux%lu caps %lx: %08lx %s, free %lu", name, w, h, caps, hr, at, vfree(NULL));
    note(line);
    return s;
}

static void drop(const char *name, IDirectDrawSurface *s)
{
    if (!s)
        return;
    IDirectDrawSurface_Release(s);
    wsprintfA(line, "VMPROBE: release %s, free %lu", name, vfree(NULL));
    note(line);
}

static IDirectDrawSurface *prim(void)
{
    IDirectDrawSurface *p;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (IDirectDraw2_CreateSurface(dd, &d, &p, NULL))
        return NULL;
    if (!IDirectDrawSurface_Lock(p, NULL, &d, DDLOCK_WAIT, NULL)) {
        base = d.lpSurface;
        IDirectDrawSurface_Unlock(p, NULL);
    }
    return p;
}

#define VID (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY)
#define MAXS 1500

/* equal surfaces until video memory is full, then holes */
static void fill(void)
{
    static IDirectDrawSurface *s[MAXS];
    DWORD n = 0, free0 = vfree(NULL);
    HRESULT hr = 0;
    char at[48], first[48] = "-", last[48] = "-";
    while (n < MAXS && !(hr = make(64, 64, VID, &s[n]))) {
        where(s[n], at);
        if (!n)
            lstrcpyA(first, at);
        lstrcpyA(last, at);
        n++;
    }
    wsprintfA(line, "VMPROBE: fill 64x64: %lu surfaces, then %08lx, first %s, last %s, free %lu -> %lu", n, hr,
              first, last, free0, vfree(NULL));
    note(line);
    /* offsets of the first eight show the order */
    for (DWORD i = 0; i < n && i < 8; i++) {
        where(s[i], at);
        wsprintfA(line, "VMPROBE: fill %lu at %s", i, at);
        note(line);
    }
    IDirectDrawSurface *x;
    hr = make(64, 64, DDSCAPS_OFFSCREENPLAIN, &x);
    at[0] = '-'; at[1] = 0;
    if (!hr)
        where(x, at);
    wsprintfA(line, "VMPROBE: full, no location: %08lx %s", hr, at);
    note(line);
    if (!hr)
        IDirectDrawSurface_Release(x);
    for (DWORD i = 1; i < n; i += 2) {
        IDirectDrawSurface_Release(s[i]);
        s[i] = NULL;
    }
    counts("every second released");
    x = one("hole-sized", 64, 64, VID);
    if (x) {
        IDirectDrawSurface_Release(x);
        x = NULL;
    }
    x = one("two holes", 128, 64, VID);
    if (x)
        IDirectDrawSurface_Release(x);
    x = one("one row longer", 64, 65, VID);
    if (x)
        IDirectDrawSurface_Release(x);
    /* release the even ones from the start: neighbours join */
    if (n > 4) {
        IDirectDrawSurface_Release(s[0]);
        s[0] = NULL;
        IDirectDrawSurface_Release(s[2]);
        s[2] = NULL;
        counts("first three slots free");
        x = one("three slots", 64, 192, VID);
        if (x)
            IDirectDrawSurface_Release(x);
        x = one("first fit 64x32", 64, 32, VID);
        IDirectDrawSurface *y = one("next 64x32", 64, 32, VID);
        if (x)
            IDirectDrawSurface_Release(x);
        if (y)
            IDirectDrawSurface_Release(y);
    }
    for (DWORD i = 0; i < n; i++)
        if (s[i])
            IDirectDrawSurface_Release(s[i]);
    counts("all released");
}

/* placement among mixed sizes */
static void mixed(void)
{
    IDirectDrawSurface *a = one("A", 64, 64, VID), *b = one("B", 256, 64, VID), *c = one("C", 64, 64, VID);
    drop("B", b);
    IDirectDrawSurface *d = one("D after B released", 128, 64, VID);
    IDirectDrawSurface *e = one("E", 64, 32, VID);
    IDirectDrawSurface *f = one("F", 512, 64, VID);
    drop("A", a);
    drop("C", c);
    drop("D", d);
    drop("E", e);
    drop("F", f);
    counts("mixed released");
    /* the widths change pitches: odd sizes */
    IDirectDrawSurface *g = one("odd", 33, 7, VID), *h = one("odd", 1, 1, VID), *k = one("wide", 640, 1, VID);
    drop("odd 33x7", g);
    drop("odd 1x1", h);
    drop("wide", k);
}

static HRESULT mode(DWORD w, DWORD h, DWORD bpp)
{
    HRESULT hr = IDirectDraw2_SetDisplayMode(dd, w, h, bpp, 0, 0);
    pump();
    wsprintfA(line, "VMPROBE: mode %lux%lux%lu: %08lx", w, h, bpp, hr);
    note(line);
    counts("after mode");
    return hr;
}

static void lost(const char *name, IDirectDrawSurface *s)
{
    if (!s)
        return;
    char at[48] = "-";
    HRESULT hr = IDirectDrawSurface_IsLost(s);
    if (!hr)
        where(s, at);
    wsprintfA(line, "VMPROBE: %s lost %08lx %s", name, hr, at);
    note(line);
}

static void restore(const char *name, IDirectDrawSurface *s)
{
    if (!s)
        return;
    HRESULT hr = IDirectDrawSurface_Restore(s);
    char at[48] = "-";
    if (!hr)
        where(s, at);
    wsprintfA(line, "VMPROBE: %s restore %08lx %s, free %lu", name, hr, at, vfree(NULL));
    note(line);
}

static void modes(void)
{
    IDirectDrawSurface *p = prim();
    IDirectDrawSurface *v = one("V", 64, 64, VID), *s = one("S", 64, 64, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *big = one("big", 640, 200, VID);
    mode(800, 600, 8);
    lost("V", v);
    lost("S", s);
    lost("big", big);
    lost("primary", p);
    restore("V", v);
    restore("big", big);
    restore("primary", p);
    IDirectDrawSurface *n = one("new at 800x600", 64, 64, VID);
    mode(640, 480, 16);
    lost("V", v);
    restore("V", v);
    restore("big", big);
    drop("new", n);
    drop("big", big);
    IDirectDrawSurface *m = one("at 16 bpp", 64, 64, VID);
    mode(640, 480, 8);
    lost("V", v);
    restore("V", v);
    lost("16 bpp one", m);
    restore("16 bpp one", m);
    drop("V", v);
    drop("S", s);
    drop("16 bpp one", m);
    if (p)
        IDirectDrawSurface_Release(p);
    counts("modes released");
    IDirectDraw2_RestoreDisplayMode(dd);
    pump();
    counts("restored display mode");
}

static int has(const char *cmd, const char *sw)
{
    for (const char *p = cmd; *p; p++)
        if ((*p == '/' || *p == '-') && (p[1] | 32) == *sw)
            return 1;
    return 0;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, "t")) {
        log_file = CreateFileA("C:\\VMPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("VMPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "vmprobe";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "vmprobe", "vmprobe", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL,
                          wc.hInstance, NULL);
    pump();
    IDirectDraw *d1;
    if (DirectDrawCreate(NULL, &d1, NULL) || IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd)) {
        note("VMPROBE: no DirectDraw");
        ExitProcess(1);
    }
    IDirectDraw_Release(d1);
    HRESULT hr = IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    wsprintfA(line, "VMPROBE: exclusive %08lx", hr);
    note(line);
    mode(640, 480, 8);
    counts("start");
    IDirectDrawSurface *p = prim();
    char at[48] = "-";
    if (p)
        where(p, at);
    wsprintfA(line, "VMPROBE: primary %s", at);
    note(line);
    fill();
    mixed();
    if (p)
        IDirectDrawSurface_Release(p);
    counts("before modes");
    modes();
    IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    IDirectDraw2_Release(dd);
    pump();
    note("VMPROBE: done");
    ExitProcess(0);
}
