/* VSPROBE.EXE - how pixels drawn into an off-screen video memory surface
 * reach the primary, Windows 98 and win98rw: full screen at 640x480x8
 * with a palette, a 240x150 off-screen surface in video memory, and
 * each way a program fills it (Lock, colour fill Blt, GetDC + FillRect,
 * GetDC + StretchDIBits) followed by each way to the screen (Blt,
 * BltFast, GDI BitBlt into the primary's DC). The surface byte and the
 * primary byte are read back through Lock. Then the way Worms
 * Armageddon's menus draw: a flip chain (with and without
 * DDSCAPS_3DDEVICE), BltFast(WAIT) from video memory into the back
 * buffer with and without a source colour key, Flip(WAIT) with the back
 * buffer as the target override, and the front buffer read back. Runs on the default device
 * and on an emulation-only one (DDCREATE_EMULATIONONLY). The log goes
 * to C:\VSPROBE.LOG (appended) and the emulator debug console, or the
 * console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static HWND win;
static char line[320];
static IDirectDraw *dd;
static IDirectDrawSurface *prim;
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
    OutputDebugStringA(s);
    OutputDebugStringA("\n");
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

/* entry k: a colour no other entry has */
static COLORREF colour(int k)
{
    return RGB((k * 37) & 255, (k * 91 + 17) & 255, (k * 53 + 101) & 255);
}

/* one byte of a surface through Lock; -1 and the result if it fails */
static int peek(IDirectDrawSurface *s, int x, int y, HRESULT *res)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (res)
        *res = hr;
    if (hr)
        return -1;
    int v = ((BYTE *)d.lpSurface)[y * d.lPitch + x];
    IDirectDrawSurface_Unlock(s, NULL);
    return v;
}

static void report(const char *fill, const char *how, int want, IDirectDrawSurface *off, HRESULT fhr,
                   HRESULT bhr, int px, int py)
{
    HRESULT h1, h2;
    int sv = peek(off, 20, 20, &h1), pv = peek(prim, px + 20, py + 20, &h2);
    HDC dc = GetDC(NULL);
    COLORREF scr = GetPixel(dc, px + 20, py + 20);
    ReleaseDC(NULL, dc);
    wsprintfA(line, "VSPROBE: %s: %s -> %s: want %d, fill %08lx, surface %d (%08lx), to screen %08lx, "
              "primary %d (%08lx), GDI screen %06lx",
              dev, fill, how, want, (unsigned long)fhr, sv, (unsigned long)h1, (unsigned long)bhr, pv,
              (unsigned long)h2, (unsigned long)(scr & 0xFFFFFF));
    note(line);
}

static IDirectDrawSurface *offscreen(DWORD mem, HRESULT *res)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 240;
    d.dwHeight = 150;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | mem;
    IDirectDrawSurface *s = NULL;
    *res = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    return *res ? NULL : s;
}

/* fill ways: 0 Lock, 1 colour fill, 2 GetDC + FillRect, 3 GetDC + StretchDIBits */
static HRESULT fill(IDirectDrawSurface *s, int way, int k)
{
    if (way == 0) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        HRESULT hr = IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
        if (hr)
            return hr;
        for (DWORD y = 0; y < d.dwHeight; y++)
            memset((BYTE *)d.lpSurface + y * d.lPitch, k, d.dwWidth);
        return IDirectDrawSurface_Unlock(s, NULL);
    }
    if (way == 1) {
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwFillColor = (DWORD)k;
        return IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    }
    HDC dc;
    HRESULT hr = IDirectDrawSurface_GetDC(s, &dc);
    if (hr)
        return hr;
    if (way == 2) {
        HBRUSH b = CreateSolidBrush(colour(k));
        RECT r = { 0, 0, 240, 150 };
        FillRect(dc, &r, b);
        DeleteObject(b);
    } else {
        static struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
        static BYTE bits[16 * 16];
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = 16;
        bi.h.biHeight = 16;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 8;
        bi.h.biClrUsed = 256;
        for (int i = 0; i < 256; i++) {
            COLORREF c = colour(i);
            bi.c[i].rgbRed = GetRValue(c);
            bi.c[i].rgbGreen = GetGValue(c);
            bi.c[i].rgbBlue = GetBValue(c);
        }
        memset(bits, k, sizeof bits);
        StretchDIBits(dc, 0, 0, 240, 150, 0, 0, 16, 16, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    }
    return IDirectDrawSurface_ReleaseDC(s, dc);
}

/* to-screen ways: 0 Blt, 1 BltFast, 2 GDI BitBlt between the surfaces' DCs */
static HRESULT show(IDirectDrawSurface *s, int how, int x, int y)
{
    RECT dst = { x, y, x + 240, y + 150 }, src = { 0, 0, 240, 150 };
    if (how == 0)
        return IDirectDrawSurface_Blt(prim, &dst, s, NULL, DDBLT_WAIT, NULL);
    if (how == 1)
        return IDirectDrawSurface_BltFast(prim, (DWORD)x, (DWORD)y, s, &src, DDBLTFAST_WAIT | DDBLTFAST_NOCOLORKEY);
    HDC sdc, pdc;
    HRESULT hr = IDirectDrawSurface_GetDC(s, &sdc);
    if (hr)
        return hr;
    hr = IDirectDrawSurface_GetDC(prim, &pdc);
    if (!hr) {
        if (!BitBlt(pdc, x, y, 240, 150, sdc, 0, 0, SRCCOPY))
            hr = DDERR_GENERIC;
        IDirectDrawSurface_ReleaseDC(prim, pdc);
    }
    IDirectDrawSurface_ReleaseDC(s, sdc);
    return hr;
}

/* the menus' path: BltFast into the back buffer, Flip with the back
 * buffer as target */
static void flips(DWORD extra, const char *what, IDirectDrawPalette *pal)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | extra;
    d.dwBackBufferCount = 1;
    IDirectDrawSurface *front = NULL, *back = NULL;
    HRESULT hr = IDirectDraw_CreateSurface(dd, &d, &front, NULL);
    DDSCAPS bc = { DDSCAPS_BACKBUFFER }, fc = { 0 };
    if (!hr)
        IDirectDrawSurface_GetAttachedSurface(front, &bc, &back);
    if (front)
        IDirectDrawSurface_GetCaps(front, &fc);
    wsprintfA(line, "VSPROBE: %s: flip chain %s: %08lx, caps %08lx, back %p", dev, what, (unsigned long)hr,
              (unsigned long)fc.dwCaps, back);
    note(line);
    if (!back) {
        if (front)
            IDirectDrawSurface_Release(front);
        return;
    }
    if (pal)
        IDirectDrawSurface_SetPalette(front, pal);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    IDirectDrawSurface_Blt(front, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    HRESULT f0 = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    static const int ws[] = { 240, 640 }, hs[] = { 150, 480 };
    int k = extra ? 60 : 40;
    for (int big = 0; big < 2; big++)
        for (int key = 0; key < 2; key++, k++) {
            DDSURFACEDESC o = { 0 };
            o.dwSize = sizeof o;
            o.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
            o.dwWidth = (DWORD)ws[big];
            o.dwHeight = (DWORD)hs[big];
            o.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
            IDirectDrawSurface *s = NULL;
            HRESULT ch = IDirectDraw_CreateSurface(dd, &o, &s, NULL);
            DDSCAPS sc = { 0 };
            if (!s) {
                wsprintfA(line, "VSPROBE: %s: %s %dx%d off-screen: %08lx", dev, what, ws[big], hs[big],
                          (unsigned long)ch);
                note(line);
                continue;
            }
            IDirectDrawSurface_GetCaps(s, &sc);
            IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
            DDSURFACEDESC l = { 0 };
            l.dwSize = sizeof l;
            HRESULT fh = IDirectDrawSurface_Lock(s, NULL, &l, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
            if (!fh) {
                /* k inside, the key colour 0 around a 4-pixel border */
                for (DWORD y = 4; y + 4 < l.dwHeight; y++)
                    memset((BYTE *)l.lpSurface + y * l.lPitch + 4, k, l.dwWidth - 8);
                fh = IDirectDrawSurface_Unlock(s, NULL);
            }
            DDCOLORKEY ck = { 0, 0 };
            HRESULT kh = IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &ck);
            int x = big ? 0 : 200, y = big ? 0 : 100;
            RECT r = { 0, 0, ws[big], hs[big] };
            HRESULT bh = IDirectDrawSurface_BltFast(back, (DWORD)x, (DWORD)y, s, &r,
                                                    DDBLTFAST_WAIT | (key ? DDBLTFAST_SRCCOLORKEY : 0));
            HRESULT b1;
            int bv = peek(back, x + 20, y + 20, &b1);
            HRESULT fl = IDirectDrawSurface_Flip(front, back, DDFLIP_WAIT);
            HRESULT p1;
            int pv = peek(front, x + 20, y + 20, &p1);
            HDC dc = GetDC(NULL);
            COLORREF scr = GetPixel(dc, x + 20, y + 20);
            ReleaseDC(NULL, dc);
            wsprintfA(line, "VSPROBE: %s: %s %dx%d caps %08lx, BltFast%s -> back, Flip(back): want %d, fill %08lx, "
                      "key %08lx, BltFast %08lx, back %d (%08lx), Flip %08lx, front %d (%08lx), GDI screen %06lx "
                      "(want %06lx)",
                      dev, what, ws[big], hs[big], (unsigned long)sc.dwCaps, key ? " SRCCOLORKEY" : "", k,
                      (unsigned long)fh, (unsigned long)kh, (unsigned long)bh, bv, (unsigned long)b1,
                      (unsigned long)fl, pv, (unsigned long)p1, (unsigned long)(scr & 0xFFFFFF),
                      (unsigned long)colour(k));
            note(line);
            IDirectDrawSurface_Release(s);
        }
    wsprintfA(line, "VSPROBE: %s: %s first Flip(NULL) %08lx", dev, what, (unsigned long)f0);
    note(line);
    IDirectDrawSurface_Release(front);
}

static void device(GUID *guid, const char *name)
{
    static const char *const fills[] = { "Lock", "colour fill", "GetDC FillRect", "GetDC StretchDIBits" };
    static const char *const hows[] = { "Blt", "BltFast", "GDI BitBlt" };
    dev = name;
    win = CreateWindowExA(WS_EX_TOPMOST, "vsprobe", "VSPROBE", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480,
                          NULL, NULL, GetModuleHandleA(NULL), NULL);
    pump();
    HRESULT hr = DirectDrawCreate(guid, &dd, NULL);
    if (hr) {
        wsprintfA(line, "VSPROBE: %s: DirectDrawCreate %08lx", dev, (unsigned long)hr);
        note(line);
        return;
    }
    DDCAPS hw = { 0 }, em = { 0 };
    hw.dwSize = em.dwSize = sizeof hw;
    IDirectDraw_GetCaps(dd, &hw, &em);
    HRESULT c = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    HRESULT m = IDirectDraw_SetDisplayMode(dd, 640, 480, 8);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HRESULT p = IDirectDraw_CreateSurface(dd, &d, &prim, NULL);
    wsprintfA(line, "VSPROBE: %s: caps %08lx caps2 %08lx, video memory %lu KiB; cooperative %08lx, mode %08lx, primary %08lx",
              dev, hw.dwCaps, hw.dwCaps2, hw.dwVidMemTotal >> 10, (unsigned long)c, (unsigned long)m,
              (unsigned long)p);
    note(line);
    if (p)
        goto out;
    PALETTEENTRY pe[256];
    for (int i = 0; i < 256; i++) {
        COLORREF k = colour(i);
        pe[i].peRed = GetRValue(k);
        pe[i].peGreen = GetGValue(k);
        pe[i].peBlue = GetBValue(k);
        pe[i].peFlags = 0;
    }
    IDirectDrawPalette *pal = NULL;
    hr = IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pe, &pal, NULL);
    HRESULT sp = pal ? IDirectDrawSurface_SetPalette(prim, pal) : hr;
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    IDirectDrawSurface_Blt(prim, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    for (int mem = 0; mem < 2; mem++) {
        IDirectDrawSurface *s = offscreen(mem ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY, &hr);
        DDSCAPS sc = { 0 };
        if (s)
            IDirectDrawSurface_GetCaps(s, &sc);
        wsprintfA(line, "VSPROBE: %s: palette %08lx/%08lx; off-screen in %s memory: %08lx, caps %08lx", dev,
                  (unsigned long)hr, (unsigned long)sp, mem ? "system" : "video", (unsigned long)hr,
                  (unsigned long)sc.dwCaps);
        note(line);
        if (!s)
            continue;
        int k = mem ? 100 : 10;
        for (int f = 0; f < 4; f++)
            for (int h = 0; h < 3; h++, k++) {
                int x = (h * 200) % 400, y = f * 110 % 330;
                HRESULT fh = fill(s, f, k);
                HRESULT bh = show(s, h, x, y);
                char what[48];
                wsprintfA(what, "%s memory %s", mem ? "system" : "video", fills[f]);
                report(what, hows[h], k, s, fh, bh, x, y);
            }
        IDirectDrawSurface_Release(s);
    }
    IDirectDrawSurface_Release(prim);
    prim = NULL;
    flips(0, "plain", pal);
    flips(DDSCAPS_3DDEVICE, "3DDEVICE", pal);
    if (pal)
        IDirectDrawPalette_Release(pal);
out:
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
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
        log_file = CreateFileA("C:\\VSPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("VSPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "vsprobe";
    RegisterClassA(&wc);
    device(NULL, "default");
    device((GUID *)DDCREATE_EMULATIONONLY, "emulation");
    note("VSPROBE: done");
    ExitProcess(0);
}
