/* MODEPROBE.EXE - the display modes a system offers, Windows 98 and
 * win98rw: the display driver's MODES registry keys, EnumDisplaySettings,
 * CDS_TEST on each of those and on a few sizes no driver lists, and
 * IDirectDraw2::EnumDisplayModes in normal and in exclusive mode with
 * DDSCL_ALLOWMODEX. /S then sets every GDI mode with
 * ChangeDisplaySettings and checks the screen DC; /X sets every
 * DirectDraw mode in exclusive mode and checks GetDisplayMode and the
 * primary's Lock. Without switches (the StartUp folder) it does all of
 * that. The log goes to C:\MODEPROBE.LOG (appended) and the emulator
 * debug console, or the console alone with /T.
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

/* ------------------------------------------------------------ registry */

static void reg_modes(void)
{
    static const char cls[] = "System\\CurrentControlSet\\Services\\Class\\Display";
    HKEY c;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, cls, 0, KEY_READ, &c)) {
        note("MODEPROBE: no display class key");
        return;
    }
    char inst[16], sub[160], drv[64], val[64];
    for (DWORD i = 0; !RegEnumKeyA(c, i, inst, sizeof inst); i++) {
        HKEY k;
        drv[0] = 0;
        wsprintfA(sub, "%s\\DEFAULT", inst);
        if (!RegOpenKeyExA(c, sub, 0, KEY_READ, &k)) {
            DWORD t, n = sizeof drv;
            if (RegQueryValueExA(k, "drv", NULL, &t, (BYTE *)drv, &n))
                drv[0] = 0;
            RegCloseKey(k);
        }
        wsprintfA(line, "MODEPROBE: class %s drv %s", inst, drv[0] ? drv : "-");
        note(line);
        wsprintfA(sub, "%s\\MODES", inst);
        HKEY m;
        if (RegOpenKeyExA(c, sub, 0, KEY_READ, &m))
            continue;
        char bpp[16], res[32];
        for (DWORD b = 0; !RegEnumKeyA(m, b, bpp, sizeof bpp); b++) {
            HKEY bk;
            if (RegOpenKeyExA(m, bpp, 0, KEY_READ, &bk))
                continue;
            for (DWORD r = 0; !RegEnumKeyA(bk, r, res, sizeof res); r++) {
                HKEY rk;
                int at = wsprintfA(line, "MODEPROBE: reg %s %s", bpp, res);
                if (!RegOpenKeyExA(bk, res, 0, KEY_READ, &rk)) {
                    char name[32];
                    for (DWORD v = 0;; v++) {
                        DWORD nn = sizeof name, nv = sizeof val, t;
                        if (RegEnumValueA(rk, v, name, &nn, NULL, &t, (BYTE *)val, &nv))
                            break;
                        if (t != REG_SZ)
                            val[0] = 0;
                        if (at < 240)
                            at += wsprintfA(line + at, " %s=%s", name[0] ? name : "@", val);
                    }
                    RegCloseKey(rk);
                }
                note(line);
            }
            RegCloseKey(bk);
        }
        RegCloseKey(m);
    }
    RegCloseKey(c);
}

/* ------------------------------------------------------------------ GDI */

#define MAXM 128
static struct { DWORD w, h, bpp, hz; } gm[MAXM];
static int ngm;

static void mode(DEVMODEA *d, int w, int h, int bpp)
{
    memset(d, 0, sizeof *d);
    d->dmSize = offsetof(DEVMODEA, dmDisplayFrequency) + sizeof(DWORD);
    d->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    d->dmPelsWidth = w;
    d->dmPelsHeight = h;
    d->dmBitsPerPel = bpp;
}

static void screen(const char *what)
{
    HDC dc = GetDC(NULL);
    wsprintfA(line, "MODEPROBE: %s screen %dx%dx%d", what, GetDeviceCaps(dc, HORZRES),
              GetDeviceCaps(dc, VERTRES), GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES));
    ReleaseDC(NULL, dc);
    note(line);
}

static void gdi_list(void)
{
    DEVMODEA d;
    memset(&d, 0, sizeof d);
    d.dmSize = sizeof d;
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &d)) {
        wsprintfA(line, "MODEPROBE: current %lux%lux%lu %lu Hz", d.dmPelsWidth, d.dmPelsHeight, d.dmBitsPerPel,
                  d.dmDisplayFrequency);
        note(line);
    }
    for (DWORD i = 0; i < 400; i++) {
        memset(&d, 0, sizeof d);
        d.dmSize = sizeof d;
        if (!EnumDisplaySettingsA(NULL, i, &d))
            break;
        wsprintfA(line, "MODEPROBE: gdi %lu %lux%lux%lu %lu Hz fields %08lx", i, d.dmPelsWidth, d.dmPelsHeight,
                  d.dmBitsPerPel, d.dmDisplayFrequency, d.dmFields);
        note(line);
        if (ngm < MAXM) {
            gm[ngm].w = d.dmPelsWidth; gm[ngm].h = d.dmPelsHeight; gm[ngm].bpp = d.dmBitsPerPel;
            gm[ngm].hz = d.dmDisplayFrequency;
            ngm++;
        }
    }
    wsprintfA(line, "MODEPROBE: gdi count %d", ngm);
    note(line);
    static const WORD extra[][3] = {
        { 320, 200, 8 }, { 320, 240, 8 }, { 512, 384, 8 }, { 640, 400, 8 }, { 640, 480, 4 }, { 640, 480, 24 },
        { 800, 600, 24 }, { 1152, 864, 8 }, { 1280, 1024, 16 }, { 1600, 1200, 8 }, { 2048, 1536, 32 },
    };
    for (unsigned i = 0; i < sizeof extra / sizeof extra[0]; i++) {
        mode(&d, extra[i][0], extra[i][1], extra[i][2]);
        wsprintfA(line, "MODEPROBE: test %dx%dx%d %ld", extra[i][0], extra[i][1], extra[i][2],
                  ChangeDisplaySettingsA(&d, CDS_TEST));
        note(line);
    }
    for (int i = 0; i < ngm; i++) {
        mode(&d, gm[i].w, gm[i].h, gm[i].bpp);
        LONG r = ChangeDisplaySettingsA(&d, CDS_TEST);
        if (r) {
            wsprintfA(line, "MODEPROBE: test listed %lux%lux%lu %ld", gm[i].w, gm[i].h, gm[i].bpp, r);
            note(line);
        }
    }
}

static void gdi_switch(void)
{
    DEVMODEA d;
    for (int i = 0; i < ngm; i++) {
        mode(&d, gm[i].w, gm[i].h, gm[i].bpp);
        LONG r = ChangeDisplaySettingsA(&d, 0);
        pump();
        wsprintfA(line, "MODEPROBE: set %lux%lux%lu %ld", gm[i].w, gm[i].h, gm[i].bpp, r);
        note(line);
        screen("  after set");
    }
    LONG r = ChangeDisplaySettingsA(NULL, 0);
    pump();
    wsprintfA(line, "MODEPROBE: restore %ld", r);
    note(line);
    screen("restored");
}

/* ----------------------------------------------------------- DirectDraw */

static struct { DWORD w, h, bpp, caps; } dm[MAXM];
static int ndm;

static HRESULT WINAPI each(LPDDSURFACEDESC s, LPVOID ctx)
{
    wsprintfA(line, "MODEPROBE: dd%s %lux%lux%lu pitch %ld masks %lx %lx %lx %lu Hz caps %08lx flags %08lx",
              (const char *)ctx, s->dwWidth, s->dwHeight, s->ddpfPixelFormat.dwRGBBitCount, s->lPitch,
              s->ddpfPixelFormat.dwRBitMask, s->ddpfPixelFormat.dwGBitMask, s->ddpfPixelFormat.dwBBitMask,
              s->dwRefreshRate, s->ddsCaps.dwCaps, s->dwFlags);
    note(line);
    if (((const char *)ctx)[0] == 'x' && ndm < MAXM) {
        dm[ndm].w = s->dwWidth; dm[ndm].h = s->dwHeight; dm[ndm].bpp = s->ddpfPixelFormat.dwRGBBitCount;
        dm[ndm].caps = s->ddsCaps.dwCaps;
        ndm++;
    }
    return DDENUMRET_OK;
}

static IDirectDraw2 *open_dd(void)
{
    HMODULE m = LoadLibraryA("DDRAW.DLL");
    HRESULT (WINAPI *create)(GUID *, LPDIRECTDRAW *, IUnknown *) =
        m ? (void *)GetProcAddress(m, "DirectDrawCreate") : NULL;
    IDirectDraw *dd = NULL;
    IDirectDraw2 *d2 = NULL;
    if (!create || FAILED(create(NULL, &dd, NULL)) || !dd) {
        note("MODEPROBE: DirectDrawCreate failed");
        return NULL;
    }
    IDirectDraw_QueryInterface(dd, &iid_dd2, (void **)&d2);
    IDirectDraw_Release(dd);
    if (!d2)
        note("MODEPROBE: no IDirectDraw2");
    return d2;
}

static void dd_list(IDirectDraw2 *d2)
{
    HRESULT r = IDirectDraw2_EnumDisplayModes(d2, 0, NULL, (void *)"n", each);
    wsprintfA(line, "MODEPROBE: dd normal EnumDisplayModes %08lx", (DWORD)r);
    note(line);
    r = IDirectDraw2_EnumDisplayModes(d2, DDEDM_REFRESHRATES, NULL, (void *)"r", each);
    wsprintfA(line, "MODEPROBE: dd refresh EnumDisplayModes %08lx", (DWORD)r);
    note(line);
    r = IDirectDraw2_SetCooperativeLevel(d2, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX);
    wsprintfA(line, "MODEPROBE: exclusive %08lx", (DWORD)r);
    note(line);
    r = IDirectDraw2_EnumDisplayModes(d2, 0, NULL, (void *)"x", each);
    wsprintfA(line, "MODEPROBE: dd exclusive EnumDisplayModes %08lx, %d modes", (DWORD)r, ndm);
    note(line);
}

static void dd_switch(IDirectDraw2 *d2)
{
    for (int i = 0; i < ndm; i++) {
        HRESULT r = IDirectDraw2_SetDisplayMode(d2, dm[i].w, dm[i].h, dm[i].bpp, 0, 0);
        DDSURFACEDESC s;
        memset(&s, 0, sizeof s);
        s.dwSize = sizeof s;
        HRESULT g = IDirectDraw2_GetDisplayMode(d2, &s);
        int at = wsprintfA(line, "MODEPROBE: ddset %lux%lux%lu %08lx get %08lx %lux%lux%lu pitch %ld",
                           dm[i].w, dm[i].h, dm[i].bpp, (DWORD)r, (DWORD)g, s.dwWidth, s.dwHeight,
                           s.ddpfPixelFormat.dwRGBBitCount, s.lPitch);
        if (SUCCEEDED(r)) {
            DDSURFACEDESC p;
            memset(&p, 0, sizeof p);
            p.dwSize = sizeof p;
            p.dwFlags = DDSD_CAPS;
            p.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
            IDirectDrawSurface *ps = NULL;
            HRESULT c = IDirectDraw2_CreateSurface(d2, &p, &ps, NULL);
            if (SUCCEEDED(c) && ps) {
                memset(&p, 0, sizeof p);
                p.dwSize = sizeof p;
                HRESULT l = IDirectDrawSurface_Lock(ps, NULL, &p, DDLOCK_WAIT, NULL);
                at += wsprintfA(line + at, " lock %08lx %lux%lu pitch %ld caps %08lx", (DWORD)l, p.dwWidth,
                                p.dwHeight, p.lPitch, p.ddsCaps.dwCaps);
                if (SUCCEEDED(l))
                    IDirectDrawSurface_Unlock(ps, NULL);
                IDirectDrawSurface_Release(ps);
            } else
                at += wsprintfA(line + at, " primary %08lx", (DWORD)c);
        }
        note(line);
        pump();
    }
    HRESULT r = IDirectDraw2_RestoreDisplayMode(d2);
    wsprintfA(line, "MODEPROBE: ddrestore %08lx", (DWORD)r);
    note(line);
}

/* ---------------------------------------------------------------- start */

static int has(const char *cmd, const char *sw)
{
    for (const char *p = cmd; *p; p++)
        if (p[0] == ' ' && p[1] == '/' && (p[2] | 0x20) == sw[0] && (!p[3] || p[3] == ' '))
            return 1;
    return 0;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int debug = has(cmd, "t"), gsw = has(cmd, "s"), dsw = has(cmd, "x");
    if (!debug && !gsw && !dsw)
        gsw = dsw = 1;
    if (!debug) {
        log_file = CreateFileA("C:\\MODEPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("MODEPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "modeprobe";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "modeprobe", "modeprobe", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL,
                          NULL, wc.hInstance, NULL);
    pump();
    reg_modes();
    gdi_list();
    screen("initial");
    IDirectDraw2 *d2 = open_dd();
    if (d2) {
        dd_list(d2);
        if (dsw)
            dd_switch(d2);
        IDirectDraw2_SetCooperativeLevel(d2, win, DDSCL_NORMAL);
        IDirectDraw2_Release(d2);
        pump();
    }
    if (gsw)
        gdi_switch();
    note("MODEPROBE: done");
    ExitProcess(0);
}
