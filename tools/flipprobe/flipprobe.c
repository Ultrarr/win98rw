/* FLIPPROBE.EXE - what DirectDraw answers around Flip, Windows 98 and
 * win98rw: FlipToGDISurface with and without a primary surface,
 * GetScanLine and GetVerticalBlankStatus, and a Flip without
 * DDFLIP_WAIT while the previous flip may still be pending (with
 * GetFlipStatus, Lock and Blt of the new back buffer meanwhile). Each
 * part runs on the default device and on an emulation-only one
 * (DDCREATE_EMULATIONONLY), full screen at 640x480x8 and 320x200x8.
 * The log goes to C:\FLIPPROBE.LOG (appended) and the emulator debug
 * console, or the console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static HWND win;
static char line[320];
static IDirectDraw *dd;
static const char *dev;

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

static char what_buf[96];

static void say(const char *what, HRESULT hr)
{
    if (what == what_buf) {
        static char copy[96];
        lstrcpyA(copy, what);
        what = copy;
    }
    wsprintfA(line, "FLIPPROBE: %s: %s %08lx", dev, what, (unsigned long)hr);
    note(line);
}

static IDirectDrawSurface *chain(int backs, HRESULT *res)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = (DWORD)backs;
    IDirectDrawSurface *s = NULL;
    *res = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    return *res ? NULL : s;
}

static IDirectDrawSurface *single(HRESULT *res)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    IDirectDrawSurface *s = NULL;
    *res = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    return *res ? NULL : s;
}

static IDirectDrawSurface *back_of(IDirectDrawSurface *p)
{
    DDSCAPS c = { DDSCAPS_BACKBUFFER };
    IDirectDrawSurface *b = NULL;
    IDirectDrawSurface_GetAttachedSurface(p, &c, &b);
    return b;
}

static void scanlines(const char *what)
{
    DWORD l = 0, lo = 0xFFFFFFFF, hi = 0;
    int ok = 0, vb = 0, other = 0, invb = 0;
    HRESULT first = IDirectDraw_GetScanLine(dd, &l), oth = 0;
    DWORD firstl = l;
    for (int i = 0; i < 400; i++) {
        l = 0xDEAD;
        HRESULT hr = IDirectDraw_GetScanLine(dd, &l);
        if (hr == DD_OK) {
            ok++;
            if (l < lo) lo = l;
            if (l > hi) hi = l;
        } else if (hr == DDERR_VERTICALBLANKINPROGRESS)
            vb++;
        else {
            other++;
            oth = hr;
        }
        BOOL in = FALSE;
        IDirectDraw_GetVerticalBlankStatus(dd, &in);
        invb += in != 0;
    }
    wsprintfA(line, "FLIPPROBE: %s: GetScanLine %s: first %08lx line %lu; of 400: ok %d (%lu-%lu) vblank %d other %d (%08lx); "
              "in vblank %d", dev, what, (unsigned long)first, firstl, ok, ok ? lo : 0, hi, vb, other, (unsigned long)oth, invb);
    note(line);
}

/* Flips paced like a game's frames (X-COM: about 70 ms apart): is the
 * first Flip(0) of a frame refused although the last flip is long done,
 * alone and with a Lock of the back buffer before it; and how long a
 * Lock(back, WAIT) takes right after a flip. */
static unsigned long us_since(LARGE_INTEGER a)
{
    LARGE_INTEGER f, z;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&z);
    return (unsigned long)((z.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
}

static int flip_retry(IDirectDrawSurface *p, int *tries)
{
    HRESULT hr = IDirectDrawSurface_Flip(p, NULL, 0);
    int n = 1;
    while (hr == DDERR_WASSTILLDRAWING && n < 100000) {
        hr = IDirectDrawSurface_Flip(p, NULL, 0);
        n++;
    }
    if (n > *tries)
        *tries = n;
    return n > 1;
}

static void lock_back(IDirectDrawSurface *b, DWORD flags)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    if (b && IDirectDrawSurface_Lock(b, NULL, &d, flags, NULL) == DD_OK)
        IDirectDrawSurface_Unlock(b, NULL);
}

static void paced(IDirectDrawSurface *p, IDirectDrawSurface *b, const char *what)
{
    int alone = 0, locked = 0, nowait = 0, status = 0, t1 = 0, t2 = 0, t3 = 0;
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    for (int i = 0; i < 20; i++) {
        Sleep(70);
        if (IDirectDrawSurface_GetFlipStatus(p, DDGFS_ISFLIPDONE) == DDERR_WASSTILLDRAWING)
            status++;
        Sleep(1);
        alone += flip_retry(p, &t1);
    }
    for (int i = 0; i < 20; i++) {
        Sleep(70);
        lock_back(b, DDLOCK_WAIT);
        locked += flip_retry(p, &t2);
    }
    for (int i = 0; i < 20; i++) {
        Sleep(70);
        lock_back(b, 0);
        nowait += flip_retry(p, &t3);
    }
    /* right after an accepted Flip(0): the Lock of the back buffer */
    unsigned long lk = 0, lk0 = 0;
    int after = 0;
    for (int i = 0; i < 20; i++) {
        Sleep(70);
        flip_retry(p, &(int){ 0 });
        LARGE_INTEGER a;
        QueryPerformanceCounter(&a);
        lock_back(b, DDLOCK_WAIT);
        lk += us_since(a);
        after += IDirectDrawSurface_Flip(p, NULL, 0) == DDERR_WASSTILLDRAWING;
        flip_retry(p, &(int){ 0 });
        QueryPerformanceCounter(&a);
        lock_back(b, 0);
        lk0 += us_since(a);
        flip_retry(p, &(int){ 0 });
    }
    wsprintfA(line, "FLIPPROBE: %s: %s: 20 frames 70 ms apart: first Flip(0) refused alone %d (most tries %d, ISFLIPDONE busy %d), "
              "after Lock(back, WAIT) %d (%d), after Lock(back) %d (%d); right after a flip Lock(back, WAIT) %lu us, "
              "Lock(back) %lu us, Flip(0) after that Lock(back, WAIT) refused %d",
              dev, what, alone, t1, status, locked, t2, nowait, t3, lk / 20, lk0 / 20, after);
    note(line);
}

/* Flips without DDFLIP_WAIT: how often the previous one is still
 * pending, and what else reports it. */
static void pending(IDirectDrawSurface *p, const char *what)
{
    IDirectDrawSurface *b = back_of(p);
    HRESULT hr = IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    HRESULT again = IDirectDrawSurface_Flip(p, NULL, 0);
    HRESULT done = IDirectDrawSurface_GetFlipStatus(p, DDGFS_ISFLIPDONE);
    HRESULT can = IDirectDrawSurface_GetFlipStatus(p, DDGFS_CANFLIP);
    HRESULT bdone = b ? IDirectDrawSurface_GetFlipStatus(b, DDGFS_ISFLIPDONE) : 0;
    wsprintfA(line, "FLIPPROBE: %s: %s: Flip(WAIT) %08lx, then Flip(0) %08lx, ISFLIPDONE %08lx, CANFLIP %08lx, back ISFLIPDONE %08lx",
              dev, what, (unsigned long)hr, (unsigned long)again, (unsigned long)done, (unsigned long)can,
              (unsigned long)bdone);
    note(line);
    /* right after a flip that was accepted: the back buffer */
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    hr = IDirectDrawSurface_Flip(p, NULL, 0);
    HRESULT lk = DDERR_GENERIC, bl = DDERR_GENERIC, lkw = DDERR_GENERIC, dc = DDERR_GENERIC;
    if (b) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        lk = IDirectDrawSurface_Lock(b, NULL, &d, 0, NULL);
        if (lk == DD_OK)
            IDirectDrawSurface_Unlock(b, NULL);
        IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
        IDirectDrawSurface_Flip(p, NULL, 0);
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        bl = IDirectDrawSurface_Blt(b, NULL, NULL, NULL, DDBLT_COLORFILL, &fx);
        IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
        IDirectDrawSurface_Flip(p, NULL, 0);
        HDC h = NULL;
        dc = IDirectDrawSurface_GetDC(b, &h);
        if (dc == DD_OK)
            IDirectDrawSurface_ReleaseDC(b, h);
        IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
        IDirectDrawSurface_Flip(p, NULL, 0);
        d.dwSize = sizeof d;
        lkw = IDirectDrawSurface_Lock(b, NULL, &d, DDLOCK_WAIT, NULL);
        if (lkw == DD_OK)
            IDirectDrawSurface_Unlock(b, NULL);
    }
    wsprintfA(line, "FLIPPROBE: %s: %s: after Flip(0) %08lx: Lock(back) %08lx, Blt(back) %08lx, GetDC(back) %08lx, Lock(back, WAIT) %08lx",
              dev, what, (unsigned long)hr, (unsigned long)lk, (unsigned long)bl, (unsigned long)dc, (unsigned long)lkw);
    note(line);
    /* back to back Flip(0): how many are refused, and how long one stays pending */
    int ok = 0, busy = 0, other = 0;
    HRESULT oth = 0;
    for (int i = 0; i < 200; i++) {
        hr = IDirectDrawSurface_Flip(p, NULL, 0);
        if (hr == DD_OK) ok++;
        else if (hr == DDERR_WASSTILLDRAWING) busy++;
        else { other++; oth = hr; }
    }
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    IDirectDrawSurface_Flip(p, NULL, 0);
    LARGE_INTEGER f, a, z;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    int tries = 0;
    do {
        hr = IDirectDrawSurface_GetFlipStatus(p, DDGFS_ISFLIPDONE);
        tries++;
    } while (hr == DDERR_WASSTILLDRAWING && tries < 1000000);
    QueryPerformanceCounter(&z);
    unsigned long us = (unsigned long)((z.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    /* after WaitForVerticalBlank the flip has happened */
    IDirectDrawSurface_Flip(p, NULL, 0);
    IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
    HRESULT vb = IDirectDrawSurface_Flip(p, NULL, 0);
    wsprintfA(line, "FLIPPROBE: %s: %s: 200 x Flip(0): ok %d busy %d other %d (%08lx); ISFLIPDONE polls until done %d (%lu us, %08lx); "
              "Flip(0) after WaitForVerticalBlank %08lx", dev, what, ok, busy, other, (unsigned long)oth, tries, us,
              (unsigned long)hr, (unsigned long)vb);
    note(line);
    paced(p, b, what);
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    if (b)
        IDirectDrawSurface_Release(b);
}

static void with_mode(DWORD w, DWORD h)
{
    char what[32];
    HRESULT hr = IDirectDraw_SetDisplayMode(dd, w, h, 8);
    wsprintfA(what, "%lux%lux8", w, h);
    say(what, hr);
    if (hr)
        return;
    pump();
    hr = IDirectDraw_FlipToGDISurface(dd);
    wsprintfA(what_buf, "FlipToGDISurface %s, no surface", what);
    say(what_buf, hr);
    scanlines(what);
    IDirectDrawSurface *s = single(&hr);
    wsprintfA(what_buf, "single primary %s", what);
    say(what_buf, hr);
    if (s) {
        say("FlipToGDISurface, single primary", IDirectDraw_FlipToGDISurface(dd));
        say("Flip of a single primary", IDirectDrawSurface_Flip(s, NULL, 0));
        IDirectDrawSurface_Release(s);
    }
    say("FlipToGDISurface, primary released", IDirectDraw_FlipToGDISurface(dd));
    for (int backs = 1; backs <= 2; backs++) {
        IDirectDrawSurface *p = chain(backs, &hr);
        wsprintfA(what_buf, "chain %s, %d back", what, backs);
        say(what_buf, hr);
        if (!p)
            continue;
        say("FlipToGDISurface, chain not flipped", IDirectDraw_FlipToGDISurface(dd));
        say("Flip(WAIT)", IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT));
        say("FlipToGDISurface, after a flip", IDirectDraw_FlipToGDISurface(dd));
        say("FlipToGDISurface, again", IDirectDraw_FlipToGDISurface(dd));
        IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
        say("Flip(0) then FlipToGDISurface", (IDirectDrawSurface_Flip(p, NULL, 0), IDirectDraw_FlipToGDISurface(dd)));
        char tag[48];
        wsprintfA(tag, "%s, %d back", what, backs);
        pending(p, tag);
        IDirectDrawSurface_Release(p);
        say("FlipToGDISurface, chain released", IDirectDraw_FlipToGDISurface(dd));
    }
    scanlines("after the chains");
}

static void device(GUID *guid, const char *name)
{
    dev = name;
    win = CreateWindowExA(WS_EX_TOPMOST, "flipprobe", name, WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL,
                          GetModuleHandleA(NULL), NULL);
    pump();
    HRESULT hr = DirectDrawCreate(guid, &dd, NULL);
    say("DirectDrawCreate", hr);
    if (hr)
        return;
    DDCAPS hw = { 0 }, em = { 0 };
    hw.dwSize = em.dwSize = sizeof hw;
    IDirectDraw_GetCaps(dd, &hw, &em);
    wsprintfA(line, "FLIPPROBE: %s: caps %08lx caps2 %08lx, ddscaps %08lx", dev, hw.dwCaps, hw.dwCaps2, hw.ddsCaps.dwCaps);
    note(line);
    say("FlipToGDISurface, no cooperative level", IDirectDraw_FlipToGDISurface(dd));
    say("GetScanLine, no cooperative level", (IDirectDraw_GetScanLine(dd, &(DWORD){ 0 })));
    hr = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    say("normal", hr);
    say("FlipToGDISurface, normal", IDirectDraw_FlipToGDISurface(dd));
    scanlines("normal");
    IDirectDrawSurface *s = single(&hr);
    say("single primary, normal", hr);
    if (s) {
        say("FlipToGDISurface, normal with a primary", IDirectDraw_FlipToGDISurface(dd));
        IDirectDrawSurface_Release(s);
    }
    hr = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX);
    say("exclusive", hr);
    say("FlipToGDISurface, exclusive, no mode set", IDirectDraw_FlipToGDISurface(dd));
    with_mode(640, 480);
    with_mode(320, 200);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    say("FlipToGDISurface, after exclusive", IDirectDraw_FlipToGDISurface(dd));
    IDirectDraw_Release(dd);
    dd = NULL;
    DestroyWindow(win);
    pump();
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
        log_file = CreateFileA("C:\\FLIPPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("FLIPPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "flipprobe";
    RegisterClassA(&wc);
    device(NULL, "default");
    device((GUID *)DDCREATE_EMULATIONONLY, "emulation");
    note("FLIPPROBE: done");
    ExitProcess(0);
}
