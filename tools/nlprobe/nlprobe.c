/* NLPROBE.EXE - nonlocal (AGP) video memory as DirectDraw reports and
 * allocates it, Windows 98 and win98rw: HAL caps, local and nonlocal
 * free and total counts, surfaces created in each heap and without a
 * location (caps, pitch, a pattern written and read back), and the GART
 * values the ATI drivers record under
 * HKLM\Software\ATI Technologies\Driver\NNNN\3DHAL. Normal cooperative
 * level on the current desktop. The log goes to C:\NLPROBE.LOG (appended)
 * and the emulator debug console. /R also lists the display class keys
 * and the ATI keys with their values before DirectDrawCreate, and the
 * heap list DirectDraw keeps for the driver (VIDMEMINFO in the global
 * object, found by the display size; layout from the DDK's ddrawi.h).
 * /P dumps the configuration space of every PCI function on buses 0
 * and 1 (mechanism 1, ports CF8h/CFCh) before and after DirectDrawCreate:
 * the AGP bridge's aperture registers and both AGP capability blocks.
 * /E sends the ATI display driver the escapes its own DLLs use to read
 * the driver's state (7302h, 73F0h, 7306h function 14000Bh, 7313h), with
 * the inputs seen on win98rw (W98RW_ESCTRACE), before and after
 * DirectDrawCreate, and dumps the replies. /D saves the driver's data
 * segment (the 32 KiB around the shared block that escape 73F0h names)
 * to C:\NLDS-BEFORE.BIN and C:\NLDS-CREATED.BIN, to compare driver state.
 * /B (C06c) logs the blit caps per direction (system, video, nonlocal),
 * blits a pattern in each direction between nonlocal, local and system
 * memory with Blt and BltFast and reads it back, and shows where
 * surfaces without a location go, also once local video memory is full.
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

/* every value under a key, then its subkeys (depth-limited) */
static void dump_key(HKEY parent, const char *path, int depth)
{
    HKEY k;
    if (RegOpenKeyExA(parent, path, 0, KEY_READ, &k))
        return;
    char name[128];
    BYTE data[64];
    for (DWORD i = 0;; i++) {
        DWORD nn = sizeof name, nd = sizeof data, t = 0;
        LONG r = RegEnumValueA(k, i, name, &nn, NULL, &t, data, &nd);
        if (r == ERROR_NO_MORE_ITEMS || i > 200)
            break;
        if (r && r != ERROR_MORE_DATA)
            continue;
        int n = wsprintfA(line, "NLPROBE: reg %s\\%s =", path, name);
        if (t == REG_SZ && !r) {
            data[sizeof data - 1] = 0;
            wsprintfA(line + n, " \"%s\"", (char *)data);
        } else {
            n += wsprintfA(line + n, " t%lu n%lu", t, nd);
            for (DWORD j = 0; !r && j < nd && j < 16 && n < (int)sizeof line - 4; j++)
                n += wsprintfA(line + n, " %02x", data[j]);
        }
        note(line);
    }
    for (DWORD i = 0; depth > 0 && i < 64 && !RegEnumKeyA(k, i, name, sizeof name); i++) {
        char sub[300];
        if (lstrlenA(path) + lstrlenA(name) + 2 < (int)sizeof sub) {
            wsprintfA(sub, "%s\\%s", path, name);
            dump_key(parent, sub, depth - 1);
        }
    }
    RegCloseKey(k);
}

/* DDRAWI_DIRECTDRAW_INT -> lpLcl (+4) -> lpGbl (+4); in the global object
 * VIDMEMINFO holds fpPrimary, dwFlags, dwDisplayWidth, dwDisplayHeight,
 * lDisplayPitch, a 32-byte DDPIXELFORMAT, five alignments, dwNumHeaps and
 * pvmList (VIDMEM: dwFlags, fpStart, fpEnd or dwWidth, ddsCaps,
 * ddsCapsAlt, lpHeap or dwHeight). */
static void heap_list(IDirectDraw2 *obj, DWORD w, DWORD h)
{
    DWORD *in = (DWORD *)obj;
    if (IsBadReadPtr(in, 8) || IsBadReadPtr((void *)in[1], 8))
        return;
    DWORD *gbl = (DWORD *)((DWORD *)in[1])[1];
    if (IsBadReadPtr(gbl, 4096)) {
        note("NLPROBE: heaps: no global object");
        return;
    }
    for (int i = 1; i < 1000; i++) {
        if (gbl[i + 1] != w || gbl[i + 2] != h || gbl[i + 4] != 32)
            continue;
        DWORD n = gbl[i + 4 + 8 + 5], *v = (DWORD *)gbl[i + 4 + 8 + 6];
        wsprintfA(line, "NLPROBE: heaps at +%x: primary %lx flags %lx pitch %ld, %lu heaps", i * 4, gbl[i - 1],
                  gbl[i], (LONG)gbl[i + 3], n);
        note(line);
        for (DWORD j = 0; j < n && j < 8 && !IsBadReadPtr(v, 24); j++, v += 6) {
            wsprintfA(line, "NLPROBE: heap %lu: flags %lx start %lx end %lx caps %lx alt %lx heap %lx", j, v[0], v[1],
                      v[2], v[3], v[4], v[5]);
            note(line);
        }
        return;
    }
    note("NLPROBE: heaps: VIDMEMINFO not found");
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

/* C06c: a 64x32 surface in the given memory, filled with a pattern
 * (seed) or zero */
static IDirectDrawSurface *mk(DWORD where, BYTE seed)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | where;
    IDirectDrawSurface *s = NULL;
    if (IDirectDraw2_CreateSurface(dd, &d, &s, NULL))
        return NULL;
    DDSURFACEDESC l = { 0 };
    l.dwSize = sizeof l;
    if (!IDirectDrawSurface_Lock(s, NULL, &l, DDLOCK_WAIT, NULL)) {
        for (DWORD y = 0; y < 32; y++)
            for (DWORD x = 0; x < (DWORD)l.lPitch; x++)
                ((BYTE *)l.lpSurface)[y * l.lPitch + x] = seed ? (BYTE)(x * 7 + y * 13 + seed) : 0;
        IDirectDrawSurface_Unlock(s, NULL);
    }
    return s;
}

/* bytes of the 64x32 area (at the surface's depth) that differ */
static DWORD differ(IDirectDrawSurface *a, IDirectDrawSurface *b, DWORD bpp)
{
    DDSURFACEDESC la = { 0 }, lb = { 0 };
    la.dwSize = lb.dwSize = sizeof la;
    DWORD bad = 0;
    if (IDirectDrawSurface_Lock(a, NULL, &la, DDLOCK_WAIT, NULL))
        return 0xFFFFFFFF;
    if (IDirectDrawSurface_Lock(b, NULL, &lb, DDLOCK_WAIT, NULL)) {
        IDirectDrawSurface_Unlock(a, NULL);
        return 0xFFFFFFFF;
    }
    for (DWORD y = 0; y < 32; y++)
        for (DWORD x = 0; x < 64 * bpp / 8; x++)
            bad += ((BYTE *)la.lpSurface)[y * la.lPitch + x] != ((BYTE *)lb.lpSurface)[y * lb.lPitch + x];
    IDirectDrawSurface_Unlock(b, NULL);
    IDirectDrawSurface_Unlock(a, NULL);
    return bad;
}

static void blits(DWORD bpp)
{
    static const struct { const char *name; DWORD caps; } mem[] = {
        { "nonlocal", DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM },
        { "local", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM },
        { "system", DDSCAPS_SYSTEMMEMORY },
    };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            if (i == 2 && j == 2)
                continue;
            for (int fast = 0; fast < 2; fast++) {
                IDirectDrawSurface *src = mk(mem[i].caps, (BYTE)(17 + i)), *dst = mk(mem[j].caps, 0);
                HRESULT hr = 0x7FFFFFFF;
                DWORD bad = 0xFFFFFFFF, sc = 0, dc = 0;
                if (src && dst) {
                    DDSCAPS c;
                    IDirectDrawSurface_GetCaps(src, &c);
                    sc = c.dwCaps;
                    IDirectDrawSurface_GetCaps(dst, &c);
                    dc = c.dwCaps;
                    if (fast)
                        hr = IDirectDrawSurface_BltFast(dst, 0, 0, src, NULL, DDBLTFAST_WAIT);
                    else
                        hr = IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_WAIT, NULL);
                    if (!hr)
                        bad = differ(src, dst, bpp);
                }
                wsprintfA(line, "NLPROBE: blit %s %s -> %s: %08lx, %ld bytes differ (caps %lx -> %lx)",
                          fast ? "BltFast" : "Blt", mem[i].name, mem[j].name, hr, (long)bad, sc, dc);
                note(line);
                if (src)
                    IDirectDrawSurface_Release(src);
                if (dst)
                    IDirectDrawSurface_Release(dst);
            }
        }
}

/* where a surface without a location goes; then the same with local
 * video memory taken up by 256x256 surfaces */
static void placement(void)
{
    static const struct { const char *name; DWORD caps; } k[] = {
        { "plain", DDSCAPS_OFFSCREENPLAIN }, { "texture", DDSCAPS_TEXTURE },
        { "plain video", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY },
        { "texture video", DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY },
    };
    IDirectDrawSurface *fill[256];
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass)
            for (; n < 256; n++) {
                DDSURFACEDESC d = { 0 };
                d.dwSize = sizeof d;
                d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
                d.dwWidth = d.dwHeight = 256;
                d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
                if (IDirectDraw2_CreateSurface(dd, &d, &fill[n], NULL))
                    break;
            }
        for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
            DDSURFACEDESC d = { 0 };
            d.dwSize = sizeof d;
            d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
            d.dwWidth = 256;
            d.dwHeight = 256;
            d.ddsCaps.dwCaps = k[i].caps;
            IDirectDrawSurface *s = NULL;
            HRESULT hr = IDirectDraw2_CreateSurface(dd, &d, &s, NULL);
            DDSCAPS c = { 0 };
            if (!hr)
                IDirectDrawSurface_GetCaps(s, &c);
            DWORD tl = 0, fl = 0, tn = 0, fn = 0;
            DDSCAPS cl = { DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM }, cn = { DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
            IDirectDraw2_GetAvailableVidMem(dd, &cl, &tl, &fl);
            IDirectDraw2_GetAvailableVidMem(dd, &cn, &tn, &fn);
            wsprintfA(line, "NLPROBE: place %s%s 256x256 (%lx): %08lx caps %lx, free local %lu nonlocal %lu",
                      pass ? "full " : "", k[i].name, k[i].caps, hr, c.dwCaps, fl, fn);
            note(line);
            if (s)
                IDirectDrawSurface_Release(s);
        }
        if (pass) {
            wsprintfA(line, "NLPROBE: place: %d local 256x256 surfaces filled video memory", n);
            note(line);
        }
    }
    while (n--)
        IDirectDrawSurface_Release(fill[n]);
}

static DWORD pci_read(int bus, int dev, int fn, int reg)
{
    DWORD a = 0x80000000u | (DWORD)bus << 16 | (DWORD)dev << 11 | (DWORD)fn << 8 | (DWORD)reg, v;
    __asm__ volatile("outl %0, %w1" :: "a"(a), "Nd"(0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"(0xCFC));
    return v;
}

static void pci_dump(const char *when)
{
    for (int bus = 0; bus < 2; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                DWORD id = pci_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) {
                    if (!fn)
                        break;
                    continue;
                }
                for (int r = 0; r < 256; r += 32) {
                    DWORD v[8];
                    for (int i = 0; i < 8; i++)
                        v[i] = pci_read(bus, dev, fn, r + i * 4);
                    wsprintfA(line, "NLPROBE: pci %s %d:%d.%d %02x: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx",
                              when, bus, dev, fn, r, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
                    note(line);
                }
                if (!fn && !(pci_read(bus, dev, 0, 12) & 0x800000))
                    break;                  /* single function */
            }
}

static void hexdump(const char *what, const BYTE *b, int n)
{
    for (int o = 0; o < n; o += 32) {
        char *q = line + wsprintfA(line, "NLPROBE: %s +%02x:", what, o);
        for (int i = o; i < n && i < o + 32; i += 4)
            q += wsprintfA(q, " %08lx", *(const DWORD *)(b + i));
        note(line);
    }
}

/* the driver's replies to the escapes of its own DLLs */
static void escapes(const char *when)
{
    HDC dc = CreateDCA("DISPLAY", NULL, NULL, NULL);
    static BYTE out[256];
    static const struct { int code, nin, nout; DWORD in[4]; } e[] = {
        { 0x7302, 4, 152, { 0x98 } },
        { 0x73F0, 4, 92, { 0x5C } },
        { 0x7306, 16, 8, { 0x10, 0x14000B, 0, 0 } },
        { 0x7313, 0, 4, { 0 } },
    };
    for (unsigned i = 0; i < sizeof e / sizeof e[0]; i++) {
        memset(out, 0, sizeof out);
        int r = ExtEscape(dc, e[i].code, e[i].nin, e[i].nin ? (LPCSTR)e[i].in : NULL, e[i].nout, (LPSTR)out);
        wsprintfA(line, "NLPROBE: escape %x %s -> %d", e[i].code, when, r);
        note(line);
        char what[16];
        wsprintfA(what, "%x", e[i].code);
        hexdump(what, out, e[i].nout);
    }
    /* DDVERSIONINFO as DirectDraw sends it (DCICOMMAND 3075, DCICMD
     * with DD_VERSION 200h), for three runtime versions */
    static const DWORD vers[] = { 0x500, 0x600, 0x700 };
    for (unsigned i = 0; i < 3; i++) {
        DWORD cmd[5] = { 13, vers[i], 0, 0x200, 0 }, v[3] = { 0x11111111, 0x22222222, 0x33333333 };
        int r = ExtEscape(dc, 3075, sizeof cmd, (LPCSTR)cmd, sizeof v, (LPSTR)v);
        wsprintfA(line, "NLPROBE: DDVERSIONINFO %lx %s -> %d: %08lx %08lx %08lx", vers[i], when, r, v[0], v[1], v[2]);
        note(line);
    }
    DeleteDC(dc);
}

/* the display driver's data as its DLLs see it: the page the shared
 * block of escape 73F0h lies in, 32 KiB */
static void save_ds(const char *when)
{
    HDC dc = CreateDCA("DISPLAY", NULL, NULL, NULL);
    DWORD in = 0x5C, out[23] = { 0 };
    int r = ExtEscape(dc, 0x73F0, 4, (LPCSTR)&in, sizeof out, (LPSTR)out);
    DeleteDC(dc);
    DWORD base = out[2] & ~0xFFFu;
    wsprintfA(line, "NLPROBE: data %s: escape %d, shared block %lx, base %lx", when, r, out[2], base);
    note(line);
    if (r <= 0 || !base || IsBadReadPtr((void *)base, 0x7F00))
        return;
    char name[40];
    wsprintfA(name, "C:\\NLDS-%s.BIN", when);
    HANDLE f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    /* through a buffer of our own: WriteFile from the driver's pages
     * reached the disk empty on win98rw */
    static BYTE copy[0x7F00];
    for (DWORD i = 0; i < sizeof copy; i++)
        copy[i] = ((const BYTE *)base)[i];
    DWORD n;
    WriteFile(f, copy, sizeof copy, &n, NULL);
    CloseHandle(f);
    wsprintfA(line, "NLPROBE: data %s: %lu bytes in %s", when, n, name);
    note(line);
}

void WINAPI start(void)
{
    log_file = CreateFileA("C:\\NLPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        log_file = NULL;
    else
        SetFilePointer(log_file, 0, NULL, FILE_END);
    const char *cmd = GetCommandLineA();
    int regs = 0, pci = 0, esc = 0, ds = 0, blt = 0;
    for (const char *c = cmd; *c; c++)
        if (c[0] == '/' && (c[1] == 'R' || c[1] == 'r'))
            regs = 1;
        else if (c[0] == '/' && (c[1] == 'P' || c[1] == 'p'))
            pci = 1;
        else if (c[0] == '/' && (c[1] == 'E' || c[1] == 'e'))
            esc = 1;
        else if (c[0] == '/' && (c[1] == 'D' || c[1] == 'd'))
            ds = 1;
        else if (c[0] == '/' && (c[1] == 'B' || c[1] == 'b'))
            blt = 1;
    if (ds)
        save_ds("BEFORE");
    if (esc)
        escapes("before");
    if (pci)
        pci_dump("before");
    if (regs) {
        dump_key(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Class\\Display", 3);
        dump_key(HKEY_LOCAL_MACHINE, "Software\\ATI Technologies", 4);
    }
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
    if (esc)
        escapes("created");
    if (ds)
        save_ds("CREATED");
    if (pci)
        pci_dump("created");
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
    heap_list(dd, m.dwWidth, m.dwHeight);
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
    if (blt) {
        wsprintfA(line, "NLPROBE: blit caps HAL caps %lx ckey %lx fx %lx; SVB %lx/%lx/%lx/%lx VSB %lx/%lx/%lx/%lx "
                  "SSB %lx/%lx/%lx/%lx NLVB %lx/%lx/%lx/%lx",
                  hw.dwCaps, hw.dwCKeyCaps, hw.dwFXCaps, hw.dwSVBCaps, hw.dwSVBCKeyCaps, hw.dwSVBFXCaps, hw.dwSVBRops[0],
                  hw.dwVSBCaps, hw.dwVSBCKeyCaps, hw.dwVSBFXCaps, hw.dwVSBRops[0], hw.dwSSBCaps, hw.dwSSBCKeyCaps,
                  hw.dwSSBFXCaps, hw.dwSSBRops[0], hw.dwNLVBCaps, hw.dwNLVBCaps2, hw.dwNLVBCKeyCaps, hw.dwNLVBFXCaps);
        note(line);
        wsprintfA(line, "NLPROBE: blit caps NLVB rops %lx %lx %lx %lx %lx %lx %lx %lx; HAL caps2 %lx",
                  hw.dwNLVBRops[0], hw.dwNLVBRops[1], hw.dwNLVBRops[2], hw.dwNLVBRops[3], hw.dwNLVBRops[4],
                  hw.dwNLVBRops[5], hw.dwNLVBRops[6], hw.dwNLVBRops[7], hw.dwCaps2);
        note(line);
        blits(m.ddpfPixelFormat.dwRGBBitCount);
        placement();
    }
    IDirectDraw2_Release(dd);
    gart_values("released");
    note("NLPROBE: done");
    ExitProcess(0);
}
