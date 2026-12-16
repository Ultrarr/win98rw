/* NLPROBE.EXE - nonlocal (AGP) video memory as DirectDraw reports and
 * allocates it, Windows 98 and win98rw: HAL caps, local and nonlocal
 * free and total counts, surfaces created in each heap and without a
 * location (caps, pitch, a pattern written and read back), and the GART
 * values the ATI drivers record under
 * HKLM\Software\ATI Technologies\Driver\NNNN\3DHAL. Normal cooperative
 * level on the current desktop. The log goes to C:\NLPROBE.LOG (appended)
 * and the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0500
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static HANDLE log_file;
static char line[320];
static IDirectDraw2 *dd;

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

/* GARTAddress and GARTPhysAddress of each ATI driver instance */
static void gart_values(const char *when)
{
    HKEY root;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\ATI Technologies\\Driver", 0, KEY_READ, &root)) {
        wsprintfA(line, "NLPROBE: %s: no ATI driver key", when);
        note(line);
        return;
    }
    char name[64];
    for (DWORD i = 0; !RegEnumKeyA(root, i, name, sizeof name); i++) {
        char sub[96];
        HKEY k;
        wsprintfA(sub, "%s\\3DHAL", name);
        if (RegOpenKeyExA(root, sub, 0, KEY_READ, &k))
            continue;
        DWORD v[2] = { 0, 0 };
        LONG r[2];
        const char *vn[2] = { "GARTAddress", "GARTPhysAddress" };
        for (int j = 0; j < 2; j++) {
            DWORD n = sizeof v[j], t;
            r[j] = RegQueryValueExA(k, vn[j], NULL, &t, (BYTE *)&v[j], &n);
        }
        RegCloseKey(k);
        char a[16], b[16];
        if (r[0]) lstrcpyA(a, "absent"); else wsprintfA(a, "%lx", v[0]);
        if (r[1]) lstrcpyA(b, "absent"); else wsprintfA(b, "%lx", v[1]);
        wsprintfA(line, "NLPROBE: %s: %s GARTAddress %s GARTPhysAddress %s", when, name, a, b);
        note(line);
    }
    RegCloseKey(root);
}

static void avail(const char *name, DWORD caps)
{
    DDSCAPS c = { caps };
    DWORD t = 0x12121212, f = 0x34343434;
    HRESULT hr = IDirectDraw2_GetAvailableVidMem(dd, &c, &t, &f);
    wsprintfA(line, "NLPROBE: avail %s (%lx): %08lx total %lu free %lu", name, caps, hr, t, f);
    note(line);
}

static void surface(const char *name, DWORD caps, DWORD w, DWORD h)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    IDirectDrawSurface *s = NULL;
    HRESULT hr = IDirectDraw2_CreateSurface(dd, &d, &s, NULL);
    if (hr) {
        wsprintfA(line, "NLPROBE: %s (%lx) %lux%lu: %08lx", name, caps, w, h, hr);
        note(line);
        return;
    }
    DDSCAPS got;
    IDirectDrawSurface_GetCaps(s, &got);
    DDSURFACEDESC l = { 0 };
    l.dwSize = sizeof l;
    HRESULT lk = IDirectDrawSurface_Lock(s, NULL, &l, DDLOCK_WAIT, NULL);
    DWORD bad = 0;
    if (!lk) {
        for (DWORD y = 0; y < h; y++)
            for (DWORD x = 0; x < w; x++)
                ((BYTE *)l.lpSurface)[y * l.lPitch + x] = (BYTE)(x + 3 * y);
        IDirectDrawSurface_Unlock(s, NULL);
        lk = IDirectDrawSurface_Lock(s, NULL, &l, DDLOCK_WAIT, NULL);
        if (!lk) {
            for (DWORD y = 0; y < h; y++)
                for (DWORD x = 0; x < w; x++)
                    bad += ((BYTE *)l.lpSurface)[y * l.lPitch + x] != (BYTE)(x + 3 * y);
            IDirectDrawSurface_Unlock(s, NULL);
        }
    }
    DWORD tl = 0, fl = 0, tn = 0, fn = 0;
    DDSCAPS cl = { DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM }, cn = { DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
    IDirectDraw2_GetAvailableVidMem(dd, &cl, &tl, &fl);
    IDirectDraw2_GetAvailableVidMem(dd, &cn, &tn, &fn);
    wsprintfA(line, "NLPROBE: %s (%lx) %lux%lu: caps %lx, lock %08lx pitch %ld at %lx, %lu bytes differ, free local %lu nonlocal %lu",
              name, caps, w, h, got.dwCaps, lk, l.lPitch, (DWORD)l.lpSurface, bad, fl, fn);
    note(line);
    IDirectDrawSurface_Release(s);
}

void WINAPI start(void)
{
    log_file = CreateFileA("C:\\NLPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    gart_values("before");
    IDirectDraw *d1;
    HRESULT hr = DirectDrawCreate(NULL, &d1, NULL);
    if (hr) {
        wsprintfA(line, "NLPROBE: DirectDrawCreate %08lx", hr);
        note(line);
        ExitProcess(1);
    }
    IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd);
    IDirectDraw_Release(d1);
    IDirectDraw2_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    gart_values("created");
    DDCAPS hw = { 0 }, em = { 0 };
    hw.dwSize = em.dwSize = sizeof hw;
    IDirectDraw2_GetCaps(dd, &hw, &em);
    wsprintfA(line, "NLPROBE: HAL caps %lx caps2 %lx ddscaps %lx, %lu of %lu bytes; HEL caps2 %lx ddscaps %lx",
              hw.dwCaps, hw.dwCaps2, hw.ddsCaps.dwCaps, hw.dwVidMemFree, hw.dwVidMemTotal, em.dwCaps2, em.ddsCaps.dwCaps);
    note(line);
    DDSURFACEDESC m = { 0 };
    m.dwSize = sizeof m;
    IDirectDraw2_GetDisplayMode(dd, &m);
    wsprintfA(line, "NLPROBE: desktop %lux%lux%lu", m.dwWidth, m.dwHeight, m.ddpfPixelFormat.dwRGBBitCount);
    note(line);
    avail("video", DDSCAPS_VIDEOMEMORY);
    avail("local", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    avail("nonlocal", DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    avail("nonlocal texture", DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    avail("offscreen nonlocal", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    surface("plain nonlocal", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 64, 32);
    surface("texture nonlocal", DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 64, 32);
    surface("plain local", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 64, 32);
    surface("texture video", DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY, 64, 32);
    surface("texture", DDSCAPS_TEXTURE, 64, 32);
    surface("plain nonlocal big", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 1024, 1024);
    IDirectDraw2_Release(dd);
    gart_values("released");
    note("NLPROBE: done");
    ExitProcess(0);
}
