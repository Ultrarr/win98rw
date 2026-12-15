/* GAMPROBE.EXE - which DirectDraw objects report and accept a primary
 * gamma ramp, Windows 98 and win98rw. For normal, emulation-only and
 * hardware-only creation it logs both GetCaps dwCaps2 values and the
 * IDirectDrawGammaControl results on a primary and an offscreen surface
 * in normal and exclusive mode. /8 or /16 first switches the desktop to
 * 640x480 at that depth; without switches it runs /8, then /16. The log goes to C:\GAMPROBE.LOG (appended) and
 * the emulator debug console, or the console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static const GUID gamma_iid = { 0x69C11C3E, 0xB46B, 0x11D1, { 0xAD, 0x7A, 0x00, 0xC0, 0x4F, 0xC2, 0x9B, 0x4E } };
static HANDLE log_file;
static HWND win;
static char line[320];
/* -nostdlib: the compiler may still emit memset for zeroed structs */
void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static HRESULT (WINAPI *create)(GUID *, LPDIRECTDRAW *, IUnknown *);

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

/* QueryInterface, a read, then a write of what was read (identity
 * when the read failed). Nothing visible changes on the screen. */
static void gamma(const char *what, IDirectDrawSurface *s)
{
    static DDGAMMARAMP r;
    IDirectDrawGammaControl *gc = NULL;
    HRESULT qi = IDirectDrawSurface_QueryInterface(s, &gamma_iid, (void **)&gc);
    if (FAILED(qi) || !gc) {
        wsprintfA(line, "GAMPROBE:   %s QI %08lx", what, (DWORD)qi);
        note(line);
        return;
    }
    for (int i = 0; i < 256; i++)
        r.red[i] = r.green[i] = r.blue[i] = 0xA5A5;
    HRESULT get = IDirectDrawGammaControl_GetGammaRamp(gc, 0, &r);
    WORD r1 = r.red[1], r128 = r.red[128];
    if (FAILED(get))
        for (int i = 0; i < 256; i++)
            r.red[i] = r.green[i] = r.blue[i] = (WORD)(i * 257);
    HRESULT set = IDirectDrawGammaControl_SetGammaRamp(gc, 0, &r);
    wsprintfA(line, "GAMPROBE:   %s QI %08lx Get %08lx (red 1 %04x, 128 %04x) Set %08lx",
              what, (DWORD)qi, (DWORD)get, r1, r128, (DWORD)set);
    note(line);
    IDirectDrawGammaControl_Release(gc);
}

static void surfaces(LPDIRECTDRAW dd, const char *level)
{
    DDSURFACEDESC d = { 0 };
    IDirectDrawSurface *s = NULL;
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HRESULT hr = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    wsprintfA(line, "GAMPROBE:  %s primary %08lx", level, (DWORD)hr);
    note(line);
    if (SUCCEEDED(hr)) {
        gamma("primary", s);
        IDirectDrawSurface_Release(s);
    }
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    s = NULL;
    hr = IDirectDraw_CreateSurface(dd, &d, &s, NULL);
    if (SUCCEEDED(hr)) {
        gamma("offscreen", s);
        IDirectDrawSurface_Release(s);
    } else {
        wsprintfA(line, "GAMPROBE:   offscreen %08lx", (DWORD)hr);
        note(line);
    }
}

static void probe(const char *name, GUID *how)
{
    LPDIRECTDRAW dd = NULL;
    HRESULT hr = create(how, &dd, NULL);
    wsprintfA(line, "GAMPROBE: %s DirectDrawCreate %08lx", name, (DWORD)hr);
    note(line);
    if (FAILED(hr) || !dd)
        return;
    DDCAPS hw, hel;
    memset(&hw, 0, sizeof hw);
    memset(&hel, 0, sizeof hel);
    hw.dwSize = hel.dwSize = sizeof hw;
    hr = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    HRESULT caps = IDirectDraw_GetCaps(dd, &hw, &hel);
    wsprintfA(line, "GAMPROBE:  normal %08lx GetCaps %08lx device dwCaps %08lx dwCaps2 %08lx, HEL dwCaps2 %08lx",
              (DWORD)hr, (DWORD)caps, hw.dwCaps, hw.dwCaps2, hel.dwCaps2);
    note(line);
    surfaces(dd, "normal");
    hr = IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    wsprintfA(line, "GAMPROBE:  exclusive %08lx", (DWORD)hr);
    note(line);
    if (SUCCEEDED(hr)) {
        surfaces(dd, "exclusive");
        IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    }
    IDirectDraw_Release(dd);
}

static void mode(DEVMODEA *d, int bpp)
{
    memset(d, 0, sizeof *d);
    d->dmSize = offsetof(DEVMODEA, dmDisplayFrequency) + sizeof(DWORD);
    d->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    d->dmPelsWidth = 640;
    d->dmPelsHeight = 480;
    d->dmBitsPerPel = bpp;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd), depth = 0, debug = 0;
    for (;;) {
        if (n >= 4 && cmd[n - 4] == ' ' && cmd[n - 3] == '/' && cmd[n - 2] == '1' && cmd[n - 1] == '6') {
            depth = 16;
            n -= 4;
        } else if (n >= 3 && cmd[n - 3] == ' ' && cmd[n - 2] == '/' && cmd[n - 1] == '8') {
            depth = 8;
            n -= 3;
        } else if (n >= 3 && cmd[n - 3] == ' ' && cmd[n - 2] == '/' && (cmd[n - 1] | 0x20) == 't') {
            debug = 1;
            n -= 3;
        } else
            break;
    }
    if (!depth && !debug && n == lstrlenA(cmd)) {
        /* No switches (the StartUp folder): run /8, then /16, each in
         * a fresh process so DirectDraw starts at the new depth. */
        static const char *const sw[] = { " /8", " /16" };
        char self[MAX_PATH + 8];
        for (int i = 0; i < 2; i++) {
            STARTUPINFOA si = { 0 };
            PROCESS_INFORMATION pi;
            si.cb = sizeof si;
            GetModuleFileNameA(NULL, self, MAX_PATH);
            lstrcatA(self, sw[i]);
            if (CreateProcessA(NULL, self, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                WaitForSingleObject(pi.hProcess, 120000);
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
        }
        ExitProcess(0);
    }
    if (!debug) {
        log_file = CreateFileA("C:\\GAMPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);            /* let the shell finish Startup */
    }
    if (depth) {
        DEVMODEA d;
        mode(&d, depth);
        LONG rc = ChangeDisplaySettingsA(&d, 0);
        wsprintfA(line, "GAMPROBE: change to %d bpp %ld", depth, rc);
        note(line);
    }
    HDC dc = GetDC(NULL);
    static WORD ramp[768];
    for (int i = 0; i < 768; i++)
        ramp[i] = 0xA5A5;
    BOOL gdi = GetDeviceGammaRamp(dc, ramp);
    wsprintfA(line, "GAMPROBE: desktop %dx%dx%d, GetDeviceGammaRamp %d (red 128 %04x)",
              GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES),
              GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES), gdi, ramp[128]);
    note(line);
    ReleaseDC(NULL, dc);
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "GAMPROBE";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "GAMPROBE", "GAMPROBE", WS_POPUP | WS_VISIBLE,
                          0, 0, 640, 480, NULL, NULL, wc.hInstance, NULL);
    pump();
    HMODULE dll = LoadLibraryA("DDRAW.DLL");
    create = dll ? (void *)GetProcAddress(dll, "DirectDrawCreate") : NULL;
    if (create && win) {
        probe("normal", NULL);
        pump();
        probe("emulation-only", (GUID *)DDCREATE_EMULATIONONLY);
        pump();
        probe("hardware-only", (GUID *)DDCREATE_HARDWAREONLY);
        pump();
    } else
        note("GAMPROBE: no DirectDraw or window");
    note("GAMPROBE: done");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
