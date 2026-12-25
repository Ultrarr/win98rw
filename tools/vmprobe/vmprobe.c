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
 * /L makes and releases surfaces of every kind (plain, texture, mipmaps,
 * depth buffer, chain, overlay) in random order and logs their places and
 * the free bytes, then releases late: lost surfaces while a new mode's
 * surfaces are there, a chain by its back buffer, surfaces that are
 * flipped, drawn on or still held when DirectDraw goes, with /K also
 * locked ones and ones with a DC. /Ln takes
 * other random sequences. 640x480x8, or 16 with /D.
 *
 * /C asks CreateSurface for many kinds of surface, each with several
 * locations, formats, widths and heights, through IDirectDraw2 and
 * IDirectDraw7, and logs the result, the caps, the pitch and whether
 * free video memory changed; then surfaces wider than a new mode are
 * restored. 640x480x8, or 16 with /D. /H and /E open the hardware or
 * the emulation alone.
 *
 * /A does /R's kind of log for the nonlocal (AGP) heap: hand-made holes of
 * equal and nearly equal size, then random sequences with much and with
 * little memory left, then lost surfaces. The second place is the offset
 * from the heap's first surface. /An takes other random sequences, /D is
 * 16 bpp.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>
#include "../../tests/lib/probe.h"

static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static const GUID iid_dd4 = { 0x9C59509A, 0x39BD, 0x11D1, { 0x8C, 0x4A, 0x00, 0xC0, 0x4F, 0xD9, 0x30, 0xC5 } };
static const GUID iid_dd7 = { 0x15E65EC0, 0x3B9C, 0x11D2, { 0xB9, 0x2F, 0x00, 0x60, 0x97, 0x97, 0xEA, 0x5B } };
static HWND win;
static char line[320];
static IDirectDraw2 *dd;
static IDirectDraw7 *dd7;
static BYTE *base;                      /* the primary's first byte */
static DWORD counted = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;

static DWORD vfree(DWORD *total)
{
    DDSCAPS c = { counted };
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
    debug_out(out);
    nout = 0;
}

static void put(void)
{
    int n = lstrlenA(line);
    if (nout + (DWORD)n >= sizeof out)
        flush_out();
    for (int i = 0; i < n; i++)
        out[nout++] = line[i];
    out[nout] = 0;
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

/* ------------------------------------------------ the nonlocal heap, /A */

#define NLPLAIN (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM)
#define NLTEX (DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM)

static DWORD nlkind = NLPLAIN;          /* or NLTEX: ATIR3 has only textures there */
static int amake(int i, DWORD w, DWORD h) { return rmake_caps(i, w, h, nlkind); }

static void random_agp(const char *name, DWORD start, int steps, DWORD wmax, DWORD hmax, DWORD keep, DWORD left)
{
    rtitle(name);
    /* all but `left` bytes taken by surfaces 2048 bytes wide */
    for (int i = SLOTS - 1; left && vfree(NULL) > left + (2048u << 10) && i >= (int)keep; i--)
        if (!amake(i, 1024, 1024))
            break;
    seed = start;
    for (int k = 0; k < steps; k++) {
        int i = (int)rnd(keep);
        if (slot[i])
            rfree(i);
        else {
            DWORD h = 1 + rnd(hmax), w = 1 + rnd(wmax);
            if (rnd(3))
                amake(i, w, h);
            else
                rmake_caps(i, 8u << rnd(5), 8u << rnd(5), NLTEX);
        }
    }
}

/* textures and mipmaps by the kind of memory they name: where they go */
static void kinds_of_memory(void)
{
    static const DWORD mem[] = { 0, DDSCAPS_VIDEOMEMORY, DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM,
                                 DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
    static const DWORD kind[] = { DDSCAPS_TEXTURE, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX, DDSCAPS_OFFSCREENPLAIN };
    for (int k = 0; k < 3; k++)
        for (int m = 0; m < 4; m++) {
            IDirectDrawSurface *s;
            DDSCAPS c = { 0 };
            HRESULT hr = make(64, 64, kind[k] | mem[m], &s);
            if (s)
                IDirectDrawSurface_GetCaps(s, &c);
            DWORD nonlocal = vfree(NULL), was = counted;
            counted = DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
            wsprintfA(line, "texture %lx: %lx caps %lx, %lu, local %lu\r\n", kind[k] | mem[m], hr, c.dwCaps, nonlocal, vfree(NULL));
            counted = was;
            put();
            if (s)
                IDirectDrawSurface_Release(s);
        }
}

static void agp(DWORD run)
{
    IDirectDrawSurface *p = prim();
    DWORD t = 0, f = 0;
    counted = DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
    f = vfree(&t);
    wsprintfA(line, "== nonlocal: free %lu of %lu\r\n", f, t);
    put();
    if (!t || f == 0xFFFFFFFF || (make(64, 1, NLPLAIN, &slot[0]) && make(64, 1, nlkind = NLTEX, &slot[0]))) {
        flush_out();
        return;
    }
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    IDirectDrawSurface_Lock(slot[0], NULL, &d, DDLOCK_WAIT, NULL);
    IDirectDrawSurface_Unlock(slot[0], NULL);
    base = d.lpSurface;
    row = 1;
    rtitle("widths");
    static const DWORD ws[] = { 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 33, 63, 65 };
    for (int i = 0; i < 15; i++)
        amake(i, ws[i], 3);
    for (int i = 0; i < 15; i++)
        rmake_caps(15 + i, ws[i], 3, NLTEX);
    rtitle("mipmaps and chains");
    for (int i = 0; i < 6; i++)
        rmake_caps(i, 16u << i % 4, 32, NLTEX | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX);
    rfree(1); rfree(3); rfree(2);
    rmake_caps(6, 32, 32, NLTEX | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX);
    for (int i = 10; i < 13; i++) {
        DDSURFACEDESC c = { 0 };
        c.dwSize = sizeof c;
        c.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_BACKBUFFERCOUNT;
        c.dwWidth = 100;
        c.dwHeight = 20;
        c.dwBackBufferCount = 2;
        c.ddsCaps.dwCaps = NLPLAIN | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
        HRESULT hr = IDirectDraw2_CreateSurface(dd, &c, &slot[i], NULL);
        wsprintfA(line, "c %d chain %lx, %lu\r\n", i, hr, vfree(NULL));
        put();
    }
    rfree(11); amake(13, 100, 20); rfree(12); rfree(10);
    for (int k = 0; k < 4; k++) {       /* equal holes: oldest, newest, lowest or highest */
        static const BYTE order[4][4] = { { 1, 3, 5, 7 }, { 7, 5, 3, 1 }, { 5, 1, 7, 3 }, { 3, 7, 1, 5 } };
        rtitle("equal holes");
        for (int i = 0; i < 10; i++)
            amake(i, 128, 64);
        for (int i = 0; i < 4; i++)
            rfree(order[k][i]);
        for (int i = 0; i < 5; i++)
            amake(20 + i, 128, 64);
        rfree(21); rfree(23); rfree(20);
        for (int i = 0; i < 3; i++)
            amake(30 + i, 128, 60);
    }
    rtitle("holes made by a split and by a merge");
    for (int i = 0; i < 12; i++)
        amake(i, 128, 32);
    rfree(1); rfree(5); amake(20, 128, 16); rfree(8); rfree(9); amake(21, 128, 48); rfree(3);
    for (int i = 0; i < 5; i++)
        amake(22 + i, 128, 16);
    rtitle("small rests");
    for (int i = 0; i < 8; i++) {
        amake(20, 256, 8); amake(21, 64, 1);
        rfree(20);
        amake(22, 256 * 8 - 8 * (DWORD)i, 1);
        amake(23, 8, 1); amake(24, 8, 1);
        rfree(21); rfree(22); rfree(23); rfree(24);
    }
    random_agp("random large", 10 * run + 1, 300, 500, 300, 40, 0);
    random_agp("random middle", 10 * run + 2, 600, 200, 100, 120, 0);
    random_agp("random small", 10 * run + 3, 800, 64, 64, 300, 0);
    random_agp("little left, large", 10 * run + 4, 400, 500, 300, 60, 1u << 20);
    random_agp("little left, small", 10 * run + 5, 800, 200, 60, 300, 1u << 18);
    rtitle("kinds of memory");
    kinds_of_memory();
    rtitle("kinds of memory when local memory is full");
    static IDirectDrawSurface *most[MAXS];
    DWORD n = 0;
    while (n < MAXS && !make(256, 256, VID | DDSCAPS_LOCALVIDMEM, &most[n]))
        n++;
    while (n < MAXS && !make(64, 16, VID | DDSCAPS_LOCALVIDMEM, &most[n]))
        n++;
    kinds_of_memory();
    while (n) {
        n--;
        IDirectDrawSurface_Release(most[n]);
    }
    rtitle("kinds of memory when the heap is full");
    for (int i = SLOTS - 1; i > 300 && amake(i, 1024, 1024); i--)
        ;
    for (int i = 0; i < 8; i++) {
        HRESULT hr = make(256, 256, i & 1 ? DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY : DDSCAPS_TEXTURE, &slot[i]);
        DDSCAPS c = { 0 };
        if (!hr)
            IDirectDrawSurface_GetCaps(slot[i], &c);
        wsprintfA(line, "texture %d: %lx caps %lx, %lu\r\n", i, hr, c.dwCaps, vfree(NULL));
        put();
    }
    kinds_of_memory();
    for (int i = 0; i < 8; i++)
        if (slot[i]) {
            IDirectDrawSurface_Release(slot[i]);
            slot[i] = NULL;
        }
    rfree(SLOTS - 1);
    amake(SLOTS - 1, 1024, 1019);       /* the first level alone would fit */
    kinds_of_memory();
    rtitle("lost surfaces");
    for (int i = 0; i < 6; i++)
        amake(i, 128, 64);
    rmake_caps(7, 64, 32, NLTEX | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX);
    DWORD bpp = d.ddpfPixelFormat.dwRGBBitCount;
    mode(640, 480, bpp == 8 ? 16 : 8);
    for (int i = 0; i < 6; i++) {
        wsprintfA(line, "lost %d: %lx, %lu\r\n", i, IDirectDrawSurface_IsLost(slot[i]), vfree(NULL));
        put();
    }
    rmake_caps(6, 64, 32, NLTEX | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX);
    amake(10, 128, 64);
    rfree(1);
    amake(11, 128, 64);
    mode(640, 480, bpp);
    for (int i = 0; i < 12; i++)
        if (slot[i]) {
            HRESULT hr = IDirectDrawSurface_Restore(slot[i]);
            wsprintfA(line, "restore %d: %lx, %lu\r\n", i, hr, vfree(NULL));
            put();
        }
    amake(12, 128, 64);
    rtitle("end");
    if (p)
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

/* ------------------------------------------- every kind, late releases, /L */

static struct { const char *name; DWORD caps; int backs; } made_of[] = {
    { "plain", VID, 0 },
    { "texture", DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 },
    { "mipmaps", DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 },
    { "depth", DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, 0 },
    { "target", VID | DDSCAPS_3DDEVICE, 0 },
    { "chain", VID | DDSCAPS_FLIP | DDSCAPS_COMPLEX, 1 },
    { "triple", VID | DDSCAPS_FLIP | DDSCAPS_COMPLEX, 2 },
    { "overlay", DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY, 0 },
    { "any", DDSCAPS_OFFSCREENPLAIN, 0 },
    { "bare", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 },
};
enum { PLAIN, TEXTURE, MIPMAPS, DEPTH, TARGET, CHAIN, TRIPLE, OVERLAY, ANY, BARE };

static void outline(void)
{
    nout += (DWORD)wsprintfA(out + nout, ", free %lu\r\n", vfree(NULL));
    if (nout > sizeof out - 4096)
        flush_out();
}

static IDirectDrawSurface *kmake(int id, int k, DWORD w, DWORD h)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = made_of[k].caps;
    if (k == TEXTURE || k == MIPMAPS) {         /* powers of two */
        DWORD a = 8, b = 8;
        while (a < w && a < 256)
            a *= 2;
        while (b < h && b < 256)
            b *= 2;
        w = a;
        h = b;
    }
    d.dwWidth = w;
    d.dwHeight = h;
    if (made_of[k].backs) {
        d.dwFlags |= DDSD_BACKBUFFERCOUNT;
        d.dwBackBufferCount = (DWORD)made_of[k].backs;
    }
    if (k == DEPTH) {
        d.dwFlags |= DDSD_ZBUFFERBITDEPTH;
        d.dwZBufferBitDepth = 16;
    }
    if (k == OVERLAY) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat = (DDPIXELFORMAT){ 32, DDPF_FOURCC, MAKEFOURCC('Y', 'U', 'Y', '2'), { 0 }, { 0 }, { 0 }, { 0 }, { 0 } };
    }
    IDirectDrawSurface *s = NULL;
    HRESULT hr = IDirectDraw2_CreateSurface(dd, &d, &s, NULL);
    nout += (DWORD)wsprintfA(out + nout, "c %d %s %lux%lu", id, made_of[k].name, w, h);
    if (hr) {
        nout += (DWORD)wsprintfA(out + nout, " %08lx", hr);
        s = NULL;
    } else {
        char at[48];
        where(s, at);
        nout += (DWORD)wsprintfA(out + nout, " %s", at);
        if (k == MIPMAPS || made_of[k].backs) {
            DDSCAPS want = { k == MIPMAPS ? DDSCAPS_MIPMAP : DDSCAPS_FLIP };
            IDirectDrawSurface *l = s, *n;
            IDirectDrawSurface_AddRef(l);
            while (!IDirectDrawSurface_GetAttachedSurface(l, &want, &n)) {
                IDirectDrawSurface_Release(l);
                l = n;
                if (n == s)
                    break;
                where(n, at);
                nout += (DWORD)wsprintfA(out + nout, " | %s", at);
            }
            IDirectDrawSurface_Release(l);
        }
    }
    outline();
    return s;
}

static void kdrop(const char *what, int id, IDirectDrawSurface **s)
{
    if (!*s)
        return;
    ULONG n = IDirectDrawSurface_Release(*s);
    *s = NULL;
    nout += (DWORD)wsprintfA(out + nout, "r %s %d: %lu left", what, id, n);
    outline();
}

static void said(const char *what, HRESULT hr)
{
    nout += (DWORD)wsprintfA(out + nout, "%s: %08lx", what, hr);
    outline();
}

static IDirectDrawSurface *back_of(IDirectDrawSurface *s)
{
    DDSCAPS c = { DDSCAPS_BACKBUFFER };
    IDirectDrawSurface *b = NULL;
    if (IDirectDrawSurface_GetAttachedSurface(s, &c, &b)) {
        c.dwCaps = DDSCAPS_FLIP;
        IDirectDrawSurface_GetAttachedSurface(s, &c, &b);
    }
    return b;
}

static void random_kinds(DWORD start, int steps, int first, int last, DWORD wmax, DWORD hmax, DWORD keep)
{
    nout += (DWORD)wsprintfA(out + nout, "== random %lu, kinds %d to %d, up to %lux%lu", start, first, last, wmax, hmax);
    outline();
    seed = start;
    for (int k = 0; k < steps; k++) {
        int i = (int)rnd(keep);
        if (slot[i])
            kdrop("slot", i, &slot[i]);
        else {
            int kind = first + (int)rnd((DWORD)(last - first + 1));
            DWORD w = 8 + rnd(wmax), h = 1 + rnd(hmax);
            slot[i] = kmake(i, kind, w, h);
        }
    }
    for (DWORD i = 0; i < keep; i++)
        if (slot[i]) {
            IDirectDrawSurface_Release(slot[i]);
            slot[i] = NULL;
        }
    said("all released", 0);
}

/* held: also surfaces that are locked or have a DC */
static void late(DWORD bpp, int held)
{
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x5A5A;
    IDirectDrawSurface *p = prim(), *a[16] = { 0 };
    /* surfaces of the old mode released among the new mode's */
    said("== lost surfaces released in another mode", 0);
    for (int i = 0; i < 8; i++)
        a[i] = kmake(i, i % 2 ? CHAIN : PLAIN, 100 + (DWORD)i * 9, 40);
    mode(800, 600, bpp);
    said("mode", 0);
    for (int i = 8; i < 13; i++)
        a[i] = kmake(i, PLAIN, 90, 50);
    for (int i = 0; i < 4; i++)
        kdrop("lost", i, &a[i]);
    a[0] = kmake(0, PLAIN, 90, 20);
    kdrop("new", 9, &a[9]);
    kdrop("lost", 4, &a[4]);
    a[1] = kmake(1, PLAIN, 60, 50);
    /* and in their own mode, some restored */
    mode(640, 480, bpp);
    said("mode", 0);
    kdrop("lost", 5, &a[5]);
    said("restore 6", a[6] ? IDirectDrawSurface_Restore(a[6]) : 1);
    said("restore 7", a[7] ? IDirectDrawSurface_Restore(a[7]) : 1);
    kdrop("restored", 6, &a[6]);
    for (int i = 0; i < 16; i++)
        kdrop("rest", i, &a[i]);
    /* restore in another order, with one more in between */
    said("== restore in another order", 0);
    for (int i = 0; i < 6; i++)
        a[i] = kmake(i, PLAIN, 100, 20 + (DWORD)i * 7);
    mode(800, 600, bpp);
    mode(640, 480, bpp);
    a[6] = kmake(6, PLAIN, 100, 35);
    for (int i = 5; i >= 0; i--) {
        char at[48] = "-";
        HRESULT hr = IDirectDrawSurface_Restore(a[i]);
        if (!hr)
            where(a[i], at);
        nout += (DWORD)wsprintfA(out + nout, "restore %d %s", i, at);
        said("", hr);
    }
    for (int i = 0; i < 7; i++)
        kdrop("again", i, &a[i]);
    if (p)
        IDirectDrawSurface_Release(p);
    p = prim();
    said("primary again", 0);
    /* a chain whose back buffer is still held: on SE it goes with the
     * front, its interface is not touched again */
    said("== back buffer held", 0);
    a[0] = kmake(0, CHAIN, 120, 60);
    if (a[0]) {
        back_of(a[0]);
        kdrop("front", 0, &a[0]);
        a[2] = kmake(2, PLAIN, 120, 60);
        kdrop("plain", 2, &a[2]);
    }
    /* flipped pages change places before the release */
    said("== flipped", 0);
    a[0] = kmake(0, CHAIN, 120, 60);
    a[1] = kmake(1, PLAIN, 50, 9);
    if (a[0]) {
        said("flip", IDirectDrawSurface_Flip(a[0], NULL, DDFLIP_WAIT));
        kdrop("front", 0, &a[0]);
        a[2] = kmake(2, PLAIN, 120, 60);
    }
    kdrop("plain", 1, &a[1]);
    kdrop("plain", 2, &a[2]);
    /* busy in some way */
    said("== busy", 0);
    a[0] = kmake(0, PLAIN, 600, 300);
    a[1] = kmake(1, PLAIN, 600, 300);
    if (a[0] && a[1]) {
        for (int i = 0; i < 6; i++)
            IDirectDrawSurface_Blt(a[i & 1], NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_ASYNC, &fx);
        said("copy", IDirectDrawSurface_Blt(a[0], NULL, a[1], NULL, DDBLT_WAIT, NULL));
        kdrop("drawn on", 1, &a[1]);
        kdrop("drawn on", 0, &a[0]);
    }
    a[0] = held ? kmake(0, PLAIN, 100, 50) : NULL;
    if (a[0]) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        said("lock", IDirectDrawSurface_Lock(a[0], NULL, &d, DDLOCK_WAIT, NULL));
        kdrop("locked", 0, &a[0]);
    }
    a[0] = held ? kmake(0, PLAIN, 100, 50) : NULL;
    if (a[0]) {
        HDC dc;
        said("GetDC", IDirectDrawSurface_GetDC(a[0], &dc));
        kdrop("with a DC", 0, &a[0]);
    }
    a[0] = kmake(0, PLAIN, 100, 50);
    if (a[0]) {
        IDirectDrawSurface2 *s2 = NULL;
        static const GUID iid_s2 = { 0x57805885, 0x6eec, 0x11cf, { 0x94, 0x41, 0xa8, 0x23, 0x03, 0xc1, 0x0e, 0x27 } };
        said("second interface", IDirectDrawSurface_QueryInterface(a[0], &iid_s2, (void **)&s2));
        kdrop("first", 0, &a[0]);
        a[0] = (IDirectDrawSurface *)s2;
        kdrop("second", 0, &a[0]);
    }
    /* attached by hand */
    a[0] = kmake(0, TARGET, 200, 100);
    a[1] = kmake(1, DEPTH, 200, 100);
    if (a[0] && a[1]) {
        said("attach", IDirectDrawSurface_AddAttachedSurface(a[0], a[1]));
        kdrop("depth", 1, &a[1]);
        kdrop("target", 0, &a[0]);
    }
    kdrop("depth", 1, &a[1]);
    kdrop("target", 0, &a[0]);
    /* the primary's chain */
    if (p)
        IDirectDrawSurface_Release(p);
    for (DWORD n = 1; n < 3; n++) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        d.dwBackBufferCount = n;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
        p = NULL;
        said("== primary chain", IDirectDraw2_CreateSurface(dd, &d, &p, NULL));
        if (!p)
            continue;
        a[0] = kmake(0, PLAIN, 77, 33);
        said("flip", IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT));
        a[1] = back_of(p);
        char at[48] = "-";
        if (a[1])
            where(a[1], at);
        said(at, 0);
        kdrop("primary", 0, &p);
        a[2] = kmake(2, PLAIN, 77, 33);
        a[1] = NULL;                    /* gone with the front, as above */
        kdrop("plain", 0, &a[0]);
        kdrop("plain", 2, &a[2]);
    }
    /* no location given, and how many levels a chain has */
    said("== no location", 0);
    static const DWORD sides[][2] = { { 64, 64 }, { 64, 16 }, { 16, 64 }, { 256, 8 }, { 8, 1 }, { 32, 4 } };
    for (int k = PLAIN; k <= OVERLAY; k++) {
        made_of[k].caps &= ~(DWORD)(DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
        a[0] = kmake(0, k, 100, 50);
        kdrop("any", 0, &a[0]);
        made_of[k].caps |= DDSCAPS_VIDEOMEMORY;
    }
    for (int i = 0; dd7 && i < 6; i++) {
        DDSURFACEDESC2 d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        d.ddsCaps.dwCaps = made_of[MIPMAPS].caps;
        d.dwWidth = sides[i][0];
        d.dwHeight = sides[i][1];
        static const char *const by[] = { "7", "old", "4" };
        for (int v = 0; v < 3; v++) {
            IDirectDrawSurface7 *m = NULL;
            IDirectDraw4 *dd4 = NULL;
            d.dwSize = v == 1 ? sizeof(DDSURFACEDESC) : sizeof d;
            if (v == 2 && IDirectDraw2_QueryInterface(dd, &iid_dd4, (void **)&dd4))
                break;
            HRESULT hr = v == 1 ? IDirectDraw2_CreateSurface(dd, (DDSURFACEDESC *)&d, (IDirectDrawSurface **)&m, NULL) :
                         v == 2 ? IDirectDraw4_CreateSurface(dd4, &d, (IDirectDrawSurface4 **)&m, NULL)
                                : IDirectDraw7_CreateSurface(dd7, &d, &m, NULL);
            DDSURFACEDESC2 g = { 0 };
            g.dwSize = d.dwSize;
            if (m)
                IDirectDrawSurface7_GetSurfaceDesc(m, &g);
            nout += (DWORD)wsprintfA(out + nout, "levels %lux%lu %s: flags %lx, %lu", d.dwWidth, d.dwHeight,
                                     by[v], g.dwFlags & DDSD_MIPMAPCOUNT, g.dwMipMapCount);
            said("", hr);
            if (m)
                IDirectDrawSurface7_Release(m);
            if (dd4)
                IDirectDraw4_Release(dd4);
        }
    }
    /* what is left of a hole that is a little too large */
    said("== leftovers", 0);
    for (int left = 4; left <= 24; left += 4) {
        a[0] = kmake(0, BARE, 256, 1);
        a[1] = kmake(1, BARE, 256, 1);
        kdrop("bare", 0, &a[0]);
        a[0] = kmake(left, BARE, 256 - (DWORD)left, 1);
        a[2] = kmake(2, BARE, 4, 1);
        kdrop("bare", 0, &a[0]);
        kdrop("bare", 2, &a[2]);
        kdrop("bare", 1, &a[1]);
    }
    /* exclusive mode begins again in the desktop's mode with surfaces there */
    said("== exclusive again", 0);
    a[0] = kmake(0, PLAIN, 100, 50);
    a[1] = kmake(1, CHAIN, 100, 50);
    IDirectDraw2_RestoreDisplayMode(dd);
    said("normal", IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    if (a[0])
        said("lost", IDirectDrawSurface_IsLost(a[0]));
    said("exclusive", IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    if (a[0])
        said("lost", IDirectDrawSurface_IsLost(a[0]));
    a[2] = kmake(2, PLAIN, 100, 50);
    if (a[0])
        said("restore 0", IDirectDrawSurface_Restore(a[0]));
    kdrop("lost", 1, &a[1]);
    kdrop("restored", 0, &a[0]);
    kdrop("new", 2, &a[2]);
    mode(640, 480, bpp);
    /* released after the screen went back, and after another DirectDraw object began */
    said("== normal mode", 0);
    a[0] = kmake(0, PLAIN, 100, 50);
    a[1] = kmake(1, PLAIN, 100, 50);
    a[2] = kmake(2, PLAIN, 100, 50);
    IDirectDraw2_RestoreDisplayMode(dd);
    pump();
    said("restored", 0);
    kdrop("late", 0, &a[0]);
    IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    said("normal", 0);
    kdrop("late", 1, &a[1]);
    a[3] = kmake(3, PLAIN, 100, 50);
    if (dd7)
        IDirectDraw7_Release(dd7);
    dd7 = NULL;
    IDirectDraw *d1;
    IDirectDraw2 *old = dd;
    if (!DirectDrawCreate(NULL, &d1, NULL)) {
        IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd);
        IDirectDraw_Release(d1);
        IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
        said("second object", 0);
        a[4] = kmake(4, PLAIN, 100, 50);
        nout += (DWORD)wsprintfA(out + nout, "first object: %lu left", IDirectDraw2_Release(old));
        outline();
        a[5] = kmake(5, PLAIN, 100, 50);
        kdrop("of the second", 4, &a[4]);
        kdrop("of the second", 5, &a[5]);
    }
    flush_out();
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

/* the number after /c in the command line, 0: none */
static DWORD number(const char *cmd, char c)
{
    DWORD n = 0;
    while (*cmd && !(*cmd == '/' && (cmd[1] | 32) == c))
        cmd++;
    for (cmd += *cmd ? 2 : 0; *cmd >= '0' && *cmd <= '9'; cmd++)
        n = n * 10 + (DWORD)(*cmd - '0');
    return n;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, 't')) {
        if (!log_open("VMPROBE", OPEN_ALWAYS))
            ExitProcess(2);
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
    GUID *which = has(cmd, 'h') ? (GUID *)DDCREATE_HARDWAREONLY : has(cmd, 'e') ? (GUID *)DDCREATE_EMULATIONONLY : NULL;
    if (DirectDrawCreate(which, &d1, NULL) || IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd)) {
        note("VMPROBE: no DirectDraw");
        ExitProcess(1);
    }
    IDirectDraw_Release(d1);
    if (has(cmd, 'r')) {
        IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
        if (has(cmd, 'd')) {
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
        rects(number(cmd, 'r'));
        IDirectDraw2_Release(dd);
        note("VMPROBE: done");
        ExitProcess(0);
    }
    HRESULT hr = IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    wsprintfA(line, "VMPROBE: exclusive %08lx", hr);
    note(line);
    if (has(cmd, 'n') || has(cmd, 'c') || has(cmd, 'l') || has(cmd, 'a')) {
        DWORD bpp = has(cmd, 'd') ? 16 : 8;
        mode(640, 480, bpp);
        if (has(cmd, 'n'))
            neighbours(bpp);
        else if (has(cmd, 'a'))
            agp(number(cmd, 'a'));
        else if (has(cmd, 'l')) {
            DWORD run = 10 * number(cmd, 'l');
            IDirectDrawSurface *p = prim();
            random_kinds(run + 1, 300, PLAIN, PLAIN, 300, 200, 40);
            random_kinds(run + 2, 500, PLAIN, OVERLAY, 200, 120, 60);
            random_kinds(run + 3, 500, PLAIN, ANY, 300, 250, 60);
            random_kinds(run + 4, 400, PLAIN, PLAIN, 90, 60, 300);
            if (p)
                IDirectDrawSurface_Release(p);
            IDirectDraw2_QueryInterface(dd, &iid_dd7, (void **)&dd7);
            late(bpp, has(cmd, 'k'));
            if (dd7)
                IDirectDraw7_Release(dd7);
        }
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
