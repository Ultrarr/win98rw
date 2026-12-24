/* VMPROBE.EXE - how DirectDraw manages video memory, Windows 98 and
 * win98rw: free and total counts, filling video memory with equal
 * surfaces, holes left by releases and what a larger request does with
 * them, where each surface is placed (offset from the primary), what
 * happens without a location once video memory is full, and lost
 * surfaces, Restore and the counts across display mode changes.
 * Exclusive mode at 640x480x8. The log goes to C:\VMPROBE.LOG (appended)
 * and the emulator debug console, or the console alone with /T.
 *
 * /R instead tries a rectangular heap (S3MM.DRV) in the desktop's mode:
 * one line for each surface made (width and height, caps, column in bytes
 * and row counted from the primary, pitch, free bytes) or released,
 * hand-made cases first, then long random sequences. /Rn takes other
 * random sequences, /R /D does the same at 640x480x16.
 * tests/host/recttest.c replays such a log with our heap.
 *
 * /N fills 60 surfaces of odd sizes, which lie side by side in such a
 * heap, and logs a checksum of the pixels of all of them after each kind
 * of access: fills, copies, colour keys, Lock, GetDC, a flip chain, a mode
 * change with Restore. A write into a neighbour changes it. At 640x480x8,
 * with /D at 16 bpp.
 *
 * /C asks CreateSurface for many kinds of surface, each with several
 * locations, formats, widths and heights, through IDirectDraw2 and
 * IDirectDraw7, and logs the result, the caps, the pitch and whether
 * free video memory changed; then surfaces wider than a new mode are
 * restored. 640x480x8, or 16 with /D. /H and /E open the hardware or
 * the emulation alone.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static const GUID iid_dd7 = { 0x15E65EC0, 0x3B9C, 0x11D2, { 0xB9, 0x2F, 0x00, 0x60, 0x97, 0x97, 0xEA, 0x5B } };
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

/* ------------------------------------------------ a rectangular heap, /R */

#define SLOTS 400
static IDirectDrawSurface *slot[SLOTS];
static char out[32768];
static DWORD nout;

static void flush_out(void)
{
    DWORD n;
    if (log_file) {
        WriteFile(log_file, out, nout, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (DWORD i = 0; i < nout; i++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(out[i]));
    nout = 0;
}

static void put(void)
{
    int n = lstrlenA(line);
    if (nout + (DWORD)n > sizeof out)
        flush_out();
    for (int i = 0; i < n; i++)
        out[nout++] = line[i];
}

static DWORD row;                       /* bytes from a row to the next */

static int rmake_caps(int i, DWORD w, DWORD h, DWORD caps)
{
    HRESULT hr = make(w, h, caps, &slot[i]);
    if (hr) {
        wsprintfA(line, "c %d %lu %lu %lx fail %lx %lu\r\n", i, w, h, caps, hr, vfree(NULL));
        put();
        return 0;
    }
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    IDirectDrawSurface_Lock(slot[i], NULL, &d, DDLOCK_WAIT, NULL);
    IDirectDrawSurface_Unlock(slot[i], NULL);
    DWORD off = (DWORD)((BYTE *)d.lpSurface - base);
    DDSCAPS c;
    IDirectDrawSurface_GetCaps(slot[i], &c);
    if (c.dwCaps & DDSCAPS_SYSTEMMEMORY)
        wsprintfA(line, "c %d %lu %lu %lx sys %ld %lu\r\n", i, w, h, caps, d.lPitch, vfree(NULL));
    else
        wsprintfA(line, "c %d %lu %lu %lx %lu %lu %ld %lu\r\n", i, w, h, caps, off % row, off / row, d.lPitch, vfree(NULL));
    put();
    return 1;
}

static int rmake(int i, DWORD w, DWORD h) { return rmake_caps(i, w, h, VID); }

static void rfree(int i)
{
    if (!slot[i])
        return;
    IDirectDrawSurface_Release(slot[i]);
    slot[i] = NULL;
    wsprintfA(line, "r %d %lu\r\n", i, vfree(NULL));
    put();
}

static void rtitle(const char *t)
{
    for (int i = 0; i < SLOTS; i++)
        if (slot[i]) {
            IDirectDrawSurface_Release(slot[i]);
            slot[i] = NULL;
        }
    wsprintfA(line, "== %s: free %lu\r\n", t, vfree(NULL));
    put();
}

static DWORD seed = 1;
static DWORD rnd(DWORD n)
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % n;
}

static void random_heap(const char *name, DWORD start, int steps, DWORD wmax, DWORD hmax, DWORD keep)
{
    rtitle(name);
    seed = start;
    for (int k = 0; k < steps; k++) {
        int i = (int)rnd(keep);
        if (slot[i])
            rfree(i);
        else {
            DWORD h = 1 + rnd(hmax), w = 1 + rnd(wmax);
            rmake(i, w, h);
        }
    }
}

static void rects(DWORD run)
{
    static const DWORD ws[] = { 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 33, 63, 65 };
    HDC dc = GetDC(NULL);
    wsprintfA(line, "VMPROBE: rectangles, desktop %dx%dx%d\r\n", GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES),
              GetDeviceCaps(dc, BITSPIXEL));
    ReleaseDC(NULL, dc);
    put();
    IDirectDrawSurface *p = prim();
    if (!p)
        return;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    IDirectDrawSurface_GetSurfaceDesc(p, &d);
    row = (DWORD)d.lPitch;
    wsprintfA(line, "pitch %lu\r\n", row);
    put();
    DWORD full = d.dwWidth;
    rtitle("widths");
    for (int i = 0; i < 15; i++)
        rmake(i, ws[i], 10);
    rtitle("order");                    /* where the second and the next go, and what is left over */
    for (int i = 0; i < 24; i++)
        rmake(i, 100, 30);
    rtitle("taller and lower neighbours");
    rmake(0, 200, 50); rmake(1, 200, 20); rmake(2, 200, 80); rmake(3, 200, 10); rmake(4, 40, 40); rmake(5, 440, 10);
    rtitle("holes");
    for (int i = 0; i < 18; i++)
        rmake(i, full / 6, 40);
    rfree(1); rfree(7); rmake(20, full / 6, 80); rfree(20); rmake(21, full / 6, 40); rfree(21);
    rfree(9); rfree(10); rmake(22, full / 3, 40); rfree(8); rmake(23, full / 2, 40); rmake(24, full / 6, 20);
    rfree(4); rmake(25, 20, 20); rmake(26, full / 6, 30);
    for (int i = 0; i < 27; i++)
        rfree(i);
    rtitle("whole rows");
    rmake(0, full, 10); rmake(1, full - 1, 10); rmake(2, full - 8, 10); rmake(3, full - 40, 10); rmake(4, 32, 10);
    rmake(5, full + 1, 10); rmake(6, full + 64, 10); rmake(7, full, 1); rmake(8, full / 2, 1); rmake(9, full / 2, 1);
    rtitle("small heap");
    for (int i = 0; i < 12; i++)
        rmake(i, 60, 12);
    rtitle("kinds");
    rmake_caps(0, 64, 64, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY);
    rmake_caps(1, 100, 64, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY);
    rmake_caps(2, 100, 64, DDSCAPS_OFFSCREENPLAIN);
    rmake_caps(3, 100, 64, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    rmake_caps(4, 100, 64, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY);
    DWORD ncodes = 0, codes[32];
    IDirectDraw2_GetFourCCCodes(dd, &ncodes, NULL);
    if (ncodes > 32)
        ncodes = 32;
    IDirectDraw2_GetFourCCCodes(dd, &ncodes, codes);
    for (DWORD i = 0; i < ncodes && i < 32; i++) {
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        d.dwWidth = 100;
        d.dwHeight = 64;
        d.ddsCaps.dwCaps = VID;
        memset(&d.ddpfPixelFormat, 0, sizeof d.ddpfPixelFormat);
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
        d.ddpfPixelFormat.dwFourCC = codes[i];
        HRESULT hr = IDirectDraw2_CreateSurface(dd, &d, &slot[5 + i], NULL);
        wsprintfA(line, "code %08lx: %lx", codes[i], hr);
        put();
        if (!hr) {
            d.dwSize = sizeof d;
            IDirectDrawSurface_Lock(slot[5 + i], NULL, &d, DDLOCK_WAIT, NULL);
            IDirectDrawSurface_Unlock(slot[5 + i], NULL);
            DWORD off = (DWORD)((BYTE *)d.lpSurface - base);
            wsprintfA(line, " at %lu %lu pitch %ld", off % row, off / row, d.lPitch);
            put();
        }
        wsprintfA(line, " free %lu\r\n", vfree(NULL));
        put();
    }
    static const DWORD fw[] = { 64, 320, 100, 33 }, fh[] = { 64, 240, 30, 33 };
    for (int k = 0; k < 4; k++) {
        rtitle("fill");
        static IDirectDrawSurface *f[MAXS];
        DWORD n = 0;
        while (n < MAXS && !make(fw[k], fh[k], VID, &f[n]))
            n++;
        wsprintfA(line, "fill %lux%lu: %lu, free %lu\r\n", fw[k], fh[k], n, vfree(NULL));
        put();
        while (n) {
            n--;
            IDirectDrawSurface_Release(f[n]);
        }
    }
    random_heap("random large", 10 * run + 1, 300, full / 2, 200, 40);
    random_heap("random middle", 10 * run + 2, 600, 200, 100, 120);
    random_heap("random small", 10 * run + 3, 800, 64, 64, SLOTS);
    random_heap("random wide", 10 * run + 4, 300, full, 60, 60);
    random_heap("random low", 10 * run + 5, 600, 300, 12, 200);
    rtitle("end");
    IDirectDrawSurface_Release(p);
    flush_out();
}

/* ------------------------------------------------ neighbours, /N */

#define NEARS 60
static DWORD nw[NEARS], nh[NEARS], nbytes;

/* its own pattern into every surface; the bytes between the rows belong to others */
static void paint(void)
{
    for (int i = 0; i < NEARS; i++) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        if (!slot[i] || IDirectDrawSurface_Lock(slot[i], NULL, &d, DDLOCK_WAIT, NULL))
            continue;
        for (DWORD y = 0; y < nh[i]; y++)
            for (DWORD x = 0; x < nw[i] * nbytes; x++)
                ((BYTE *)d.lpSurface)[(LONG)y * d.lPitch + (LONG)x] = (BYTE)((x / nbytes + y) % 5 ? i * 3 + x + y * 7 : 9);
        IDirectDrawSurface_Unlock(slot[i], NULL);
    }
}

/* the checksum of what all surfaces show, then the patterns again */
static void look(const char *what, HRESULT hr)
{
    DWORD sum = 2166136261u;
    for (int i = 0; i < NEARS; i++) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        if (!slot[i] || IDirectDrawSurface_Lock(slot[i], NULL, &d, DDLOCK_WAIT, NULL)) {
            sum++;
            continue;
        }
        for (DWORD y = 0; y < nh[i]; y++)
            for (DWORD x = 0; x < nw[i] * nbytes; x++)
                sum = (sum ^ ((BYTE *)d.lpSurface)[(LONG)y * d.lPitch + (LONG)x]) * 16777619u;
        IDirectDrawSurface_Unlock(slot[i], NULL);
    }
    wsprintfA(line, "VMPROBE: %s: %08lx, pixels %08lx", what, hr, sum);
    note(line);
    paint();
}

static void neighbours(DWORD bpp)
{
    nbytes = bpp / 8;
    seed = 5;
    IDirectDrawSurface *p = prim();
    for (int i = 0; i < NEARS; i++) {
        nh[i] = 20 + rnd(4) * 8;
        nw[i] = 21 + rnd(90);
        make(nw[i], nh[i], VID, &slot[i]);
        char at[48] = "-";
        if (slot[i] && i % 7 == 0) {
            where(slot[i], at);
            wsprintfA(line, "VMPROBE: %d %lux%lu %s", i, nw[i], nh[i], at);
            note(line);
        }
    }
    IDirectDrawSurface *sys;
    make(64, 40, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, &sys);
    paint();
    look("as made", 0);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x5A5A;
    HRESULT hr = 0;
    for (int i = 0; i < NEARS; i += 3)
        hr |= IDirectDrawSurface_Blt(slot[i], NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    look("fill", hr);
    RECT r = { 3, 2, 18, 17 }, q = { 1, 1, 20, 19 }, o = { 4, 3, 19, 18 };
    for (int i = hr = 0; i < NEARS; i += 3)
        hr |= IDirectDrawSurface_Blt(slot[i], &r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    look("fill inside", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2)
        hr |= IDirectDrawSurface_Blt(slot[i], &r, slot[i + 1], &o, DDBLT_WAIT, NULL);
    look("copy", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2) {        /* to the last column and row */
        DWORD w = nw[i] < nw[i + 1] ? nw[i] : nw[i + 1], h = nh[i] < nh[i + 1] ? nh[i] : nh[i + 1];
        RECT a = { (LONG)(nw[i] - w), (LONG)(nh[i] - h), (LONG)nw[i], (LONG)nh[i] };
        RECT b = { (LONG)(nw[i + 1] - w), (LONG)(nh[i + 1] - h), (LONG)nw[i + 1], (LONG)nh[i + 1] };
        hr |= IDirectDrawSurface_Blt(slot[i], &a, slot[i + 1], &b, DDBLT_WAIT, NULL);
    }
    look("copy to the edge", hr);
    for (int i = hr = 0; i < NEARS; i++)
        hr |= IDirectDrawSurface_Blt(slot[i], &r, slot[i], &o, DDBLT_WAIT, NULL);
    look("copy onto itself", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2)
        hr |= IDirectDrawSurface_BltFast(slot[i], 2, 1, slot[i + 1], &q, DDBLTFAST_WAIT);
    look("BltFast", hr);
    DDCOLORKEY key = { nbytes == 1 ? 9 : 0x0909, nbytes == 1 ? 9 : 0x0909 };
    for (int i = hr = 0; i < NEARS; i++)
        hr |= IDirectDrawSurface_SetColorKey(slot[i], DDCKEY_SRCBLT, &key);
    for (int i = 0; i + 1 < NEARS; i += 2)
        hr |= IDirectDrawSurface_Blt(slot[i], &r, slot[i + 1], &o, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
    look("copy with a colour key", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2)
        hr |= IDirectDrawSurface_BltFast(slot[i], 1, 2, slot[i + 1], &q, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT);
    look("BltFast with a colour key", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2) {
        RECT all = { 0, 0, 20, 20 }, part = { 0, 0, 10, 10 };
        hr |= IDirectDrawSurface_Blt(slot[i], &all, slot[i + 1], &part, DDBLT_WAIT, NULL);
    }
    look("twice as large", hr);
    if (sys) {
        RECT all = { 0, 0, 20, 20 };
        hr = IDirectDrawSurface_Blt(sys, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        hr |= IDirectDrawSurface_Blt(sys, &r, slot[1], &r, DDBLT_WAIT, NULL);
        for (int i = 0; i < NEARS; i += 2)
            hr |= IDirectDrawSurface_Blt(slot[i], &all, sys, &all, DDBLT_WAIT, NULL);
        look("through system memory", hr);
        IDirectDrawSurface_SetColorKey(sys, DDCKEY_SRCBLT, &key);
        for (int i = hr = 0; i < NEARS; i += 2)
            hr |= IDirectDrawSurface_Blt(slot[i], &all, sys, &all, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
        look("from system memory with a colour key", hr);
    }
    for (int i = hr = 0; i < NEARS; i += 3) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        hr |= IDirectDrawSurface_Lock(slot[i], &o, &d, DDLOCK_WAIT, NULL);
        for (int y = 0; y < 15; y++)
            for (int x = 0; x < 15 * (int)nbytes; x++)
                ((BYTE *)d.lpSurface)[y * d.lPitch + x] ^= 0xA5;
        hr |= IDirectDrawSurface_Unlock(slot[i], NULL);
    }
    look("Lock of a rectangle", hr);
    for (int i = hr = 0; i < NEARS; i += 3) {
        HDC dc;
        HRESULT h = IDirectDrawSurface_GetDC(slot[i], &dc);
        hr |= h;
        if (h)
            continue;
        PatBlt(dc, -5, 5, 1000, 3, BLACKNESS);
        PatBlt(dc, 5, 0, 2, 1000, WHITENESS);
        PatBlt(dc, (int)nw[i] - 4, 9, 50, 50, DSTINVERT);
        BitBlt(dc, 0, 10, 12, 6, dc, 4, 1, SRCCOPY);
        IDirectDrawSurface_ReleaseDC(slot[i], dc);
    }
    look("GetDC", hr);
    /* a chain whose pages lie among the others */
    DDSURFACEDESC c = { 0 };
    c.dwSize = sizeof c;
    c.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_BACKBUFFERCOUNT;
    c.dwWidth = 90;
    c.dwHeight = 24;
    c.dwBackBufferCount = 1;
    c.ddsCaps.dwCaps = VID | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    IDirectDrawSurface *front = NULL, *back = NULL;
    hr = IDirectDraw2_CreateSurface(dd, &c, &front, NULL);
    look("chain made", hr);
    if (!hr) {
        char at[48];
        DDSCAPS bc = { DDSCAPS_BACKBUFFER };
        if (IDirectDrawSurface_GetAttachedSurface(front, &bc, &back)) {
            bc.dwCaps = DDSCAPS_FLIP;
            IDirectDrawSurface_GetAttachedSurface(front, &bc, &back);
        }
        for (int k = 0; k < 2; k++) {
            where(front, at);
            wsprintfA(line, "VMPROBE: front %s", at);
            note(line);
            if (back) {
                where(back, at);
                wsprintfA(line, "VMPROBE: back %s", at);
                note(line);
                fx.dwFillColor = 0x3333;
                hr = IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
                hr |= IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
            }
            look("flip", hr);
        }
        if (back)
            IDirectDrawSurface_Release(back);
        IDirectDrawSurface_Release(front);
    }
    look("chain released", 0);
    mode(800, 600, bpp);
    for (int i = hr = 0; i < NEARS; i++)
        hr |= IDirectDrawSurface_IsLost(slot[i]);
    look("lost", hr);
    mode(640, 480, bpp);
    for (int i = NEARS - 1; i >= 0; i--) {       /* another order: other places */
        HRESULT h = IDirectDrawSurface_Restore(slot[i]);
        char at[48] = "-";
        hr = i == NEARS - 1 ? h : hr | h;
        if (!h && i % 7 == 0) {
            where(slot[i], at);
            wsprintfA(line, "VMPROBE: %d restored %s", i, at);
            note(line);
        }
    }
    paint();
    look("restored", hr);
    for (int i = hr = 0; i + 1 < NEARS; i += 2)
        hr |= IDirectDrawSurface_Blt(slot[i], &r, slot[i + 1], &o, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
    look("copy with a colour key after Restore", hr);
    for (int i = 0; i < NEARS; i++)
        if (slot[i])
            IDirectDrawSurface_Release(slot[i]);
    if (sys)
        IDirectDrawSurface_Release(sys);
    if (p)
        IDirectDrawSurface_Release(p);
    counts("neighbours released");
}

/* ------------------------------------------- what CreateSurface takes, /C */

struct kind {
    const char *name;
    DWORD caps;
    DWORD levels;                       /* of a mipmap chain, 0: not named */
};

static const struct kind kinds[] = {
    { "plain", DDSCAPS_OFFSCREENPLAIN, 0 },
    { "texture", DDSCAPS_TEXTURE, 0 },
    { "zbuffer", DDSCAPS_ZBUFFER, 0 },
    { "target", DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE, 0 },
    { "3ddevice", DDSCAPS_3DDEVICE, 0 },
    { "tex+plain", DDSCAPS_TEXTURE | DDSCAPS_OFFSCREENPLAIN, 0 },
    { "tex+target", DDSCAPS_TEXTURE | DDSCAPS_3DDEVICE, 0 },
    { "mipmaps", DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX, 0 },
    { "one mipmap", DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX, 1 },
    { "four mipmaps", DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX, 4 },
    { "mipmap alone", DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0 },
    { "alloconload", DDSCAPS_TEXTURE | DDSCAPS_ALLOCONLOAD, 0 },
    { "no kind", 0, 0 },
    { "overlay", DDSCAPS_OVERLAY, 0 },
};

static const struct kind places[] = {
    { "any", 0, 0 },
    { "video", DDSCAPS_VIDEOMEMORY, 0 },
    { "local", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 },
    { "nonlocal", DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 0 },
    { "system", DDSCAPS_SYSTEMMEMORY, 0 },
};

static const struct {
    const char *name;
    DDPIXELFORMAT pf;
} formats[] = {
    { "-", { 0 } },
    { "pal8", { 32, DDPF_RGB | DDPF_PALETTEINDEXED8, 0, { 8 }, { 0 }, { 0 }, { 0 }, { 0 } } },
    { "565", { 32, DDPF_RGB, 0, { 16 }, { 0xF800 }, { 0x7E0 }, { 0x1F }, { 0 } } },
    { "555", { 32, DDPF_RGB, 0, { 16 }, { 0x7C00 }, { 0x3E0 }, { 0x1F }, { 0 } } },
    { "4444", { 32, DDPF_RGB | DDPF_ALPHAPIXELS, 0, { 16 }, { 0xF00 }, { 0xF0 }, { 0xF }, { 0xF000 } } },
    { "888", { 32, DDPF_RGB, 0, { 32 }, { 0xFF0000 }, { 0xFF00 }, { 0xFF }, { 0 } } },
    { "yuy2", { 32, DDPF_FOURCC, MAKEFOURCC('Y', 'U', 'Y', '2'), { 0 }, { 0 }, { 0 }, { 0 }, { 0 } } },
    { "z16", { 32, DDPF_ZBUFFER, 0, { 16 }, { 0 }, { 0xFFFF }, { 0 }, { 0 } } },
    { "z32", { 32, DDPF_ZBUFFER, 0, { 32 }, { 0 }, { 0xFFFFFFFF }, { 0 }, { 0 } } },
};

static IDirectDraw7 *dd7;

/* One request; keeps the surface when keep is given. */
static void ask(int ver, const struct kind *k, const struct kind *m, int f, DWORD w, DWORD h, IDirectDrawSurface **keep)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = ver == 7 ? sizeof d : sizeof(DDSURFACEDESC);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = k->caps | m->caps;
    if ((k->caps & DDSCAPS_ZBUFFER) && ver != 7) {
        d.dwFlags |= DDSD_ZBUFFERBITDEPTH;
        d.dwRefreshRate = formats[f].pf.dwZBufferBitDepth;      /* dwZBufferBitDepth of the old one */
    } else if (f) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat = formats[f].pf;
    }
    if (k->levels) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = k->levels;
    }
    IDirectDrawSurface *s = NULL;
    DWORD f0 = vfree(NULL), caps = 0;
    LONG pitch = 0;
    HRESULT hr = ver == 7 ? IDirectDraw7_CreateSurface(dd7, &d, (IDirectDrawSurface7 **)&s, NULL)
                          : IDirectDraw2_CreateSurface(dd, (DDSURFACEDESC *)&d, &s, NULL);
    if (!hr) {
        DDSURFACEDESC2 g = { 0 };
        g.dwSize = d.dwSize;
        hr = IDirectDrawSurface_GetSurfaceDesc(s, (DDSURFACEDESC *)&g);
        caps = g.ddsCaps.dwCaps;
        pitch = g.lPitch;
    }
    DWORD used = f0 - vfree(NULL);
    nout += (DWORD)wsprintfA(out + nout, "%d %s %s %s %lux%lu: %08lx", ver, k->name, m->name, formats[f].name, w, h, hr);
    if (s)
        nout += (DWORD)wsprintfA(out + nout, " caps %lx pitch %ld took %lu", caps, pitch, used);
    nout += (DWORD)wsprintfA(out + nout, "\r\n");
    if (nout > sizeof out - 512)
        flush_out();
    if (keep)
        *keep = s;
    else if (s)
        IDirectDrawSurface_Release(s);
}

static void requests(DWORD bpp)
{
    static const WORD wide[] = { 632, 640, 641, 648, 800, 1024, 1280, 1281, 2048, 2049, 5000 };
    IDirectDrawSurface *p = prim();
    DDCAPS c = { 0 };
    c.dwSize = sizeof c;
    IDirectDraw2_GetCaps(dd, &c, NULL);
    wsprintfA(line, "VMPROBE: caps %lx caps2 %lx surfaces %lx depths %lx", c.dwCaps, c.dwCaps2, c.ddsCaps.dwCaps,
              c.dwZBufferBitDepths);
    note(line);
    counts("requests");
    for (int ver = 2; ver <= 7; ver += 5) {
        for (int k = 0; k < (int)(sizeof kinds / sizeof *kinds); k++)
            for (int m = 0; m < (int)(sizeof places / sizeof *places); m++) {
                int z = (kinds[k].caps & DDSCAPS_ZBUFFER) != 0, over = kinds[k].caps == DDSCAPS_OVERLAY;
                for (int f = z ? 7 : 0; f < (z ? 9 : 7); f++)
                    ask(ver, &kinds[k], &places[m], f, 64, 64, NULL);
                for (int w = 0; w < (int)(sizeof wide / sizeof *wide); w++)
                    ask(ver, &kinds[k], &places[m], z ? 7 : over ? 6 : 0, wide[w], 4, NULL);
                ask(ver, &kinds[k], &places[m], z ? 7 : over ? 6 : 0, 16, 700, NULL);
                ask(ver, &kinds[k], &places[m], z ? 7 : over ? 6 : 0, 64, 6000, NULL);
                /* wrong in two ways: which error comes first? */
                ask(ver, &kinds[k], &places[m], z ? 7 : over ? 6 : 0, 800, 6000, NULL);
                ask(ver, &kinds[k], &places[m], z ? 8 : over ? 6 : bpp == 8 ? 2 : 1, 800, 4, NULL);
            }
        flush_out();
    }
    /* the width limit follows the mode */
    IDirectDrawSurface *a[4] = { 0 };
    mode(800, 600, bpp);
    ask(2, &kinds[0], &places[1], 0, 800, 4, &a[0]);
    ask(2, &kinds[0], &places[0], 0, 800, 4, &a[1]);
    ask(2, &kinds[0], &places[1], 0, 801, 4, &a[2]);
    ask(2, &kinds[0], &places[0], 0, 801, 4, &a[3]);
    flush_out();
    for (int i = 0; i < 2; i++) {
        mode(i ? 800 : 640, i ? 600 : 480, bpp);
        for (int n = 0; n < 4; n++) {
            char at[8];
            wsprintfA(at, "%d", n);
            lost(at, a[n]);
            restore(at, a[n]);
        }
    }
    for (int n = 0; n < 4; n++)
        if (a[n])
            IDirectDrawSurface_Release(a[n]);
    if (p)
        IDirectDrawSurface_Release(p);
    counts("requests released");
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
    GUID *which = has(cmd, "h") ? (GUID *)DDCREATE_HARDWAREONLY : has(cmd, "e") ? (GUID *)DDCREATE_EMULATIONONLY : NULL;
    if (DirectDrawCreate(which, &d1, NULL) || IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd)) {
        note("VMPROBE: no DirectDraw");
        ExitProcess(1);
    }
    IDirectDraw_Release(d1);
    if (has(cmd, "r")) {
        IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
        if (has(cmd, "d")) {
            DEVMODEA m = { 0 };
            m.dmSize = sizeof m;
            m.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
            m.dmPelsWidth = 640;
            m.dmPelsHeight = 480;
            m.dmBitsPerPel = 16;
            ChangeDisplaySettingsA(&m, 0);
            Sleep(3000);
            pump();
        }
        DWORD run = 0;
        const char *c = cmd;
        while (*c && !(*c == '/' && (c[1] | 32) == 'r'))
            c++;
        for (c += *c ? 2 : 0; *c >= '0' && *c <= '9'; c++)
            run = run * 10 + (DWORD)(*c - '0');
        rects(run);
        IDirectDraw2_Release(dd);
        note("VMPROBE: done");
        ExitProcess(0);
    }
    HRESULT hr = IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    wsprintfA(line, "VMPROBE: exclusive %08lx", hr);
    note(line);
    if (has(cmd, "n") || has(cmd, "c")) {
        DWORD bpp = has(cmd, "d") ? 16 : 8;
        mode(640, 480, bpp);
        if (has(cmd, "n"))
            neighbours(bpp);
        else if (!IDirectDraw2_QueryInterface(dd, &iid_dd7, (void **)&dd7)) {
            requests(bpp);
            IDirectDraw7_Release(dd7);
        }
        IDirectDraw2_RestoreDisplayMode(dd);
        IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
        IDirectDraw2_Release(dd);
        pump();
        note("VMPROBE: done");
        ExitProcess(0);
    }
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
