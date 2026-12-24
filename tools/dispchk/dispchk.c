/* DISPCHK.EXE - temporary desktop mode and GDI readback, Windows 98 and
 * win98rw. Log in C:\DISPCHK.LOG, or the emulator debug console with /T.
 * Request 640x480x16 by default, 8 bpp with /8 or 32 bpp with /32.
 * /I reads back the initial desktop without requesting a mode change.
 * /D checks a live DirectDraw object across the GDI changes. It follows
 * them, or keeps its first mode if the driver has no DirectDraw HAL, as
 * on Windows 98 SE with boxv9x. /G checks
 * drivers with an 8-bit-per-channel gamma ramp only at 16 bpp.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0500
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>
#include "../../w32/lib/w98disp.h"

static HANDLE log_file;
static DEVMODEA original, requested;
static char line[320];
static BOOL (WINAPI *disp_info)(struct w98rw_disp *);
static int require_driver, check_gamma, no_hal;

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    } else {
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
        __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
    }
}

static void mode(DEVMODEA *d, int w, int h, int bpp)
{
    /* Only the Windows 95 fields are needed here. */
    d->dmSize = offsetof(DEVMODEA, dmDisplayFrequency) + sizeof(DWORD);
    d->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    d->dmPelsWidth = w;
    d->dmPelsHeight = h;
    d->dmBitsPerPel = bpp;
}

/* Exercise all three channels, including the low bits the driver
 * drops. Restore the original curve even on a readback mismatch. */
static int gamma_test(HDC dc, int bpp)
{
    static WORD saved[768], trial[768], got[768];
    HDC mem = CreateCompatibleDC(dc);
    if (!mem)
        return 0;
    for (int i = 0; i < 768; i++) {
        int x = i % 256;
        trial[i] = (WORD)((x - x * (255 - x) / (1024 * (1 + i / 256))) * 257);
        got[i] = 0xA5A5;
    }
    int have = GetDeviceGammaRamp(dc, saved) != 0;
    int ok = !GetDeviceGammaRamp(mem, got) && !SetDeviceGammaRamp(mem, trial);
    DeleteDC(mem);
    if (!have && bpp == 8) {
        if (GetDeviceGammaRamp(dc, got) || SetDeviceGammaRamp(dc, trial))
            ok = 0;
        for (int i = 0; i < 768; i++)
            if (got[i] != 0xA5A5)
                ok = 0;
    } else if (have && bpp == 16) {
        if (!SetDeviceGammaRamp(dc, trial) || !GetDeviceGammaRamp(dc, got))
            ok = 0;
        for (int i = 0; i < 768; i++)
            if (got[i] != (trial[i] & 0xFF00))
                ok = 0;
        if (!SetDeviceGammaRamp(dc, saved) || !GetDeviceGammaRamp(dc, got))
            ok = 0;
        for (int i = 0; i < 768; i++)
            if (got[i] != saved[i])
                ok = 0;
    } else
        ok = 0;
    wsprintfA(line, "DISPCHK: gamma %d bpp, get %d, %s", bpp, have, ok ? "PASS" : "FAIL");
    note(line);
    return ok;
}

/* Measure each desktop with a fresh DC. */
static int observe(const char *label, DEVMODEA *expect, LPDIRECTDRAW dd)
{
    HDC dc = GetDC(NULL);
    if (!dc)
        return 0;
    int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES);
    int bpp = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
    int gamma_ok = !check_gamma || gamma_test(dc, bpp);
    ReleaseDC(NULL, dc);
    if (!gamma_ok)
        return 0;
    wsprintfA(line, "DISPCHK: %s %dx%dx%d", label, w, h, bpp);
    note(line);
    if (dd) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        HRESULT hr = IDirectDraw_GetDisplayMode(dd, &d);
        wsprintfA(line, "DISPCHK: GetDisplayMode %08lx %lux%lux%lu pitch %ld",
                  (DWORD)hr, d.dwWidth, d.dwHeight, d.ddpfPixelFormat.dwRGBBitCount, d.lPitch);
        note(line);
        int kept = no_hal && expect;
        if (hr != DD_OK || d.dwWidth != (kept ? original.dmPelsWidth : (DWORD)w) ||
            d.dwHeight != (kept ? original.dmPelsHeight : (DWORD)h) ||
            d.ddpfPixelFormat.dwRGBBitCount != (kept ? original.dmBitsPerPel : (DWORD)bpp))
            return 0;
    }
    if (disp_info) {
        struct w98rw_disp d;
        if (!disp_info(&d))
            return 0;
        int native = (d.flags & W98RW_DISP_DRIVER) != 0;
        wsprintfA(line, "DISPCHK: Win16 driver %d, frame buffer %08lx, pitch %d, red mask %08lx",
                  native, (DWORD)d.fb, d.pitch, d.rmask);
        note(line);
        if (require_driver && !native) {
            note("DISPCHK: requested Win16 driver does not own the screen");
            return 0;
        }
    }
    if (!expect) {
        mode(&original, w, h, bpp);
        return w > 0 && h > 0 && bpp > 0;
    }
    return (int)expect->dmPelsWidth == w && (int)expect->dmPelsHeight == h && (int)expect->dmBitsPerPel == bpp;
}

static int readback(void)
{
    HDC dc = GetDC(NULL);
    if (!dc)
        return 0;
    static const COLORREF colors[] = { RGB(255, 0, 0), RGB(0, 255, 0) };
    static const RECT r[] = { { 40, 40, 240, 160 }, { 300, 200, 500, 320 } };
    int ok = 1;
    for (unsigned i = 0; i < 2; i++) {
        HBRUSH brush = CreateSolidBrush(colors[i]);
        if (!brush || !FillRect(dc, &r[i], brush))
            ok = 0;
        GdiFlush();
        COLORREF got = GetPixel(dc, r[i].left + 4, r[i].top + 4);
        if (brush)
            DeleteObject(brush);
        wsprintfA(line, "DISPCHK: wrote %08lx read %08lx", (DWORD)colors[i], (DWORD)got);
        note(line);
        if (got != colors[i])
            ok = 0;
    }
    /* A nonzero result can still leave every destination pixel unchanged. */
    BOOL copied = BitBlt(dc, r[1].left, r[1].top, 200, 120, dc, r[0].left, r[0].top, SRCCOPY);
    GdiFlush();
    COLORREF src = GetPixel(dc, r[0].left + 4, r[0].top + 4);
    COLORREF dst = GetPixel(dc, r[1].left + 4, r[1].top + 4);
    wsprintfA(line, "DISPCHK: SRCCOPY source %08lx destination %08lx", (DWORD)src, (DWORD)dst);
    note(line);
    if (!copied || src != colors[0] || dst != colors[0])
        ok = 0;
    ReleaseDC(NULL, dc);
    return ok;
}

static int check(int depth, LPDIRECTDRAW dd)
{
    if (!depth)
        note("DISPCHK: opening initial desktop");
    disp_info = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    char driver[64];
    require_driver = GetEnvironmentVariableA("W98RW_DISPLAY", driver, sizeof driver) &&
                     lstrcmpiA(driver, "OFF") && lstrcmpiA(driver, "AUTO");
    if (require_driver && !disp_info)
        return 0;
    if (!observe("initial", NULL, dd))
        return 0;
    if (!depth)
        return readback();
    mode(&requested, 640, 480, depth);
    LONG rc = ChangeDisplaySettingsA(&requested, CDS_TEST);
    wsprintfA(line, "DISPCHK: CDS_TEST %ld", rc);
    note(line);
    if (rc != DISP_CHANGE_SUCCESSFUL || !observe("after CDS_TEST", &original, dd))
        return 0;
    rc = ChangeDisplaySettingsA(&requested, 0);
    wsprintfA(line, "DISPCHK: change %ld", rc);
    note(line);
    if (rc != DISP_CHANGE_SUCCESSFUL)
        return 0;
    int ok = observe("active", &requested, dd) && readback();
    rc = ChangeDisplaySettingsA(&original, 0);
    wsprintfA(line, "DISPCHK: restore %ld", rc);
    note(line);
    return observe("restored", &original, dd) && rc == DISP_CHANGE_SUCCESSFUL && ok && readback();
}

/* Load DirectDraw only for /D so the ordinary test still isolates GDI.
 * No exclusive mode or DirectDraw surface is needed for this check. */
static int check_with_ddraw(int depth)
{
    HMODULE dll = LoadLibraryA("DDRAW.DLL");
    HRESULT (WINAPI *create)(GUID *, LPDIRECTDRAW *, IUnknown *) =
        dll ? (void *)GetProcAddress(dll, "DirectDrawCreate") : NULL;
    if (!create) {
        note("DISPCHK: DirectDrawCreate unavailable");
        if (dll)
            FreeLibrary(dll);
        return 0;
    }
    LPDIRECTDRAW dd = NULL;
    note("DISPCHK: calling DirectDrawCreate");
    HRESULT hr = create(NULL, &dd, NULL);
    wsprintfA(line, "DISPCHK: DirectDrawCreate %08lx", (DWORD)hr);
    note(line);
    int ok = hr == DD_OK && dd;
    if (ok) {
        DWORD (WINAPI *calls)(void) = (void *)GetProcAddress(dll, "W98RW_DDHalCalls");
        if (calls) {
            int active = calls() != (DWORD)-1;
            wsprintfA(line, "DISPCHK: display HAL %d", active);
            note(line);
            char v[8];
            if (GetEnvironmentVariableA("W98RW_DDHAL", v, sizeof v) == 1 &&
                ((v[0] == '1' && !active) || (v[0] == '0' && active))) {
                note("DISPCHK: unexpected display HAL state");
                ok = 0;
            }
        }
        DDCAPS caps = { 0 };
        caps.dwSize = sizeof caps;
        no_hal = IDirectDraw_GetCaps(dd, &caps, NULL) == DD_OK && (caps.dwCaps & DDCAPS_NOHARDWARE);
        if (ok)
            ok = check(depth, dd);
        IDirectDraw_Release(dd);
        note("DISPCHK: DirectDraw released");
    }
    FreeLibrary(dll);
    return ok;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd), depth = 16, debug = 0, hold_dd = 0, initial = 0;
    while (n >= 3) {
        if (n >= 4 && cmd[n - 4] == ' ' && cmd[n - 3] == '/' && cmd[n - 2] == '3' && cmd[n - 1] == '2') {
            depth = 32;
            n -= 4;
            continue;
        }
        if (cmd[n - 3] != ' ' || cmd[n - 2] != '/')
            break;
        if (cmd[n - 1] == 'T' || cmd[n - 1] == 't')
            debug = 1;
        else if (cmd[n - 1] == 'D' || cmd[n - 1] == 'd')
            hold_dd = 1;
        else if (cmd[n - 1] == 'G' || cmd[n - 1] == 'g')
            check_gamma = 1;
        else if (cmd[n - 1] == 'I' || cmd[n - 1] == 'i')
            initial = 1;
        else if (cmd[n - 1] == '8')
            depth = 8;
        else
            break;
        n -= 3;
    }
    if (!debug) {
        log_file = CreateFileA("C:\\DISPCHK.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        char name[256];
        GetPrivateProfileStringA("boot.description", "display.drv", "unknown", name, sizeof name, "SYSTEM.INI");
        wsprintfA(line, "DISPCHK: SYSTEM.INI display.drv %s", name);
        note(line);
        Sleep(2500);            /* let the shell finish Startup */
    }
    if (initial)
        depth = 0;
    int ok = hold_dd ? check_with_ddraw(depth) : check(depth, NULL);
    note(ok ? "DISPCHK: PASS" : "DISPCHK: FAIL");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(ok ? 0 : 1);
}
