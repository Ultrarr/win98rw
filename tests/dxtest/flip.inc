/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

static DWORD counts(void)
{
    LARGE_INTEGER c;
    return QueryPerformanceCounter(&c) ? c.LowPart : 0;
}

/* The page of a flip is on the screen after one refresh, also when nobody
 * looked at the retrace meanwhile: Half-Life's frames of 17 ms waited
 * until 20 ms for it. Needs a card that shows the retrace (QEMU:
 * -vga std,retrace=precise). */
static void t_flip_unseen(IDirectDraw *dd, IDirectDrawSurface *f)
{
    LARGE_INTEGER freq;
    if (!QueryPerformanceFrequency(&freq) || !freq.LowPart)
        return;
    DWORD ms = freq.LowPart / 1000, refresh = 0;
    IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
    for (int i = 0; i < 3; i++) {
        DWORD t = counts();
        IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
        t = counts() - t;
        if (!i || t < refresh)
            refresh = t;
    }
    if (refresh < 3 * ms || refresh > 18 * ms) {
        note("no refresh to measure: %u us", (unsigned)(refresh * 1000 / ms));
        return;
    }
    int late = 0;
    for (int i = 0; i < 10; i++) {
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        DWORD t = counts();
        while (counts() - t < refresh + ms) ;
        late += IDirectDrawSurface_GetFlipStatus(f, DDGFS_ISFLIPDONE) != DD_OK;
    }
    note("refresh %u us, %d of 10 flips late", (unsigned)(refresh * 1000 / ms), late);
    CHECK(late <= 1, "%d of 10 flips not done after a refresh", late);
}

static void t_flip(IDirectDraw *dd, int backs)
{
    IDirectDrawSurface *f = mk_primary(dd, backs), *b = NULL, *b2 = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    caps.dwCaps = DDSCAPS_FLIP;
    if (backs > 1)
        HR(IDirectDrawSurface_GetAttachedSurface(b, &caps, &b2), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &d), DD_OK);
    int bytes = (int)d.ddpfPixelFormat.dwRGBBitCount / 8;
    note("flip chain with %d back buffers in %s memory", backs,
         d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY ? "video" : "system");
    fill(f, NULL, 1);
    fill(b, NULL, 2);
    if (b2)
        fill(b2, NULL, 3);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, bytes) == 2, "after a flip the front shows %u", (unsigned)px(f, 5, 5, bytes));
    if (b2 && (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
        CHECK(px(b, 5, 5, bytes) == 3 && px(b2, 5, 5, bytes) == 1, "the chain turns");
    /* The page that was on the screen is in video memory as the back
     * buffer too (Worms Armageddon's log on Windows 98 SE), or no chip
     * draws every other frame. */
    DWORD mem = d.ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_SYSTEMMEMORY);
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_SYSTEMMEMORY)) == mem,
          "the back buffer's caps after a flip are %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_Flip(b, NULL, DDFLIP_WAIT), DDERR_NOTFLIPPABLE);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, bytes) == (backs > 1 ? 3u : (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) ? 1u : 2u),
          "second flip shows %u", (unsigned)px(f, 5, 5, bytes));
    if (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) {
        /* The first Flip without DDFLIP_WAIT after an accepted flip is
         * refused, however long ago that flip was and whatever came
         * between, as Windows 98's Cirrus Logic driver answers in QEMU
         * (FLIPPROBE, "70 ms apart"); X-COM tries again at once. */
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, 0), DDERR_WASSTILLDRAWING);
        HR(IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL), DD_OK);
        HR(IDirectDrawSurface_GetFlipStatus(f, DDGFS_ISFLIPDONE), DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, 0), DD_OK);
        Sleep(70);
        HR(IDirectDrawSurface_GetFlipStatus(f, DDGFS_ISFLIPDONE), DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, 0), DDERR_WASSTILLDRAWING);
        HRESULT retry = DDERR_WASSTILLDRAWING;
        for (int tries = 0; tries < 100000 && retry == DDERR_WASSTILLDRAWING; tries++)
            retry = IDirectDrawSurface_Flip(f, NULL, 0);
        HR(retry, DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        t_flip_unseen(dd, f);
    }
    HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
    if (b2)
        IDirectDrawSurface_Release(b2);
    IDirectDrawSurface_Release(b);
    CHECK(IDirectDrawSurface_Release(f) == 0, "front buffer still referenced");
}

/* FlipToGDISurface and GetScanLine as Windows 98 SE answers them
 * (FLIPPROBE): without a primary surface DDERR_NOTFOUND (Half-Life
 * calls it so), with a primary that is no flip chain
 * DDERR_NOTFLIPPABLE; GetScanLine without a display driver's HAL is
 * DDERR_UNSUPPORTED, in the vertical blank as well. */
static void t_flip_gdi(IDirectDraw *dd)
{
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFOUND);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFLIPPABLE);
    HR(IDirectDrawSurface_Flip(p, NULL, 0), DDERR_NOTFLIPPABLE);
    CHECK(IDirectDrawSurface_Release(p) == 0, "primary still referenced");
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFOUND);
    DWORD line = 0;
    for (int i = 0; i < 4; i++)
        HR(IDirectDraw_GetScanLine(dd, &line), DDERR_UNSUPPORTED);
}

static int rgb16(int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; }

/* milliseconds for the speed loops: the performance counter where there
 * is one (Windows 98's GetTickCount lags under QEMU -icount while
 * DirectDraw works the card hard, then jumps) */
static DWORD now(void)
{
    static LONGLONG freq = -1;
    LARGE_INTEGER c;
    if (freq < 0) {
        LARGE_INTEGER f;
        freq = QueryPerformanceFrequency(&f) && f.QuadPart >= 1000 ? f.QuadPart : 0;
    }
    if (!freq || !QueryPerformanceCounter(&c))
        return GetTickCount();
    return (DWORD)(c.QuadPart * 1000 / freq);
}

/* IDirectDraw2 returns the original surface interface. A software game
 * can lock the primary many times per frame, without a flip. Time the
 * calls in groups of twenty, separately from any rendering or scaling. */
static void t_primary2(IDirectDraw *dd)
{
    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    IDirectDrawSurface *front = NULL;
    HR(IDirectDraw2_CreateSurface(dd2, &d, &front, NULL), DD_OK);
    if (!front) {
        IDirectDraw2_Release(dd2);
        return;
    }

    RECT area = { 17, 23, 49, 39 };
    HR(IDirectDrawSurface_Lock(front, &area, &d, DDLOCK_WAIT, NULL), DD_OK);
    CHECK(d.dwSize == sizeof d && !(d.dwFlags & DDSD_LPSURFACE) && d.lpSurface && d.lPitch >= 1280 &&
          d.ddpfPixelFormat.dwRGBBitCount == 16, "DirectDraw2 primary lock descriptor");
    *(WORD *)d.lpSurface = 0x1234;
    HR(IDirectDrawSurface_Unlock(front, d.lpSurface), DD_OK);
    CHECK(px(front, area.left, area.top, 2) == 0x1234, "DirectDraw2 rectangle origin");

    DWORD ms = test_mode ? 150 : 1000;
    DWORD rate[2];
    for (int part = 0; part < 2; part++) {
        DWORD start = now(), elapsed, n = 0;
        do {
            for (int i = 0; i < 20; i++) {
                HR(IDirectDrawSurface_Lock(front, part ? &area : NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
                HR(IDirectDrawSurface_Unlock(front, d.lpSurface), DD_OK);
            }
            n += 20;
            elapsed = now() - start;
        } while (elapsed < ms);
        rate[part] = (DWORD)((ULONGLONG)n * 1000 / elapsed);
    }
    IDirectDrawSurface *src = mk_surface(dd, 320, 240, 0, DDSCAPS_SYSTEMMEMORY);
    fill(src, NULL, 0x07E0);
    DWORD start = now(), elapsed, n = 0;
    do {
        HR(IDirectDrawSurface_Blt(front, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
        n++;
        elapsed = now() - start;
    } while (elapsed < ms);
    CHECK(px(front, 639, 479, 2) == 0x07E0, "DirectDraw2 scaled primary corner");
    note("speed DD2 primary 640x480x16: %u full and %u partial lock pairs/s, %u 2x blits/s",
         (unsigned)rate[0], (unsigned)rate[1], (unsigned)(n * 1000 / elapsed));
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(front);
    IDirectDraw2_Release(dd2);
}

/* speed: whole-screen copies, fills, 32x32 keyed sprites and flips */
static void t_speed(IDirectDraw *dd, int w, int h, int bpp)
{
    IDirectDrawSurface *f = mk_primary(dd, 1), *b = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    IDirectDrawSurface *src = mk_surface(dd, w, h, 0, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *spr = mk_surface(dd, 32, 32, 0, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY k = { 0, 0 };
    HR(IDirectDrawSurface_SetColorKey(spr, DDCKEY_SRCBLT, &k), DD_OK);
    RECT half = { 0, 0, 32, 16 };
    fill(spr, NULL, 0);
    fill(spr, &half, 0x1234);
    const int ms = test_mode ? 300 : 1000;
    DWORD t0 = now(), n = 0;
    while (now() - t0 < (DWORD)ms) {
        HR(IDirectDrawSurface_BltFast(b, 0, 0, src, NULL, DDBLTFAST_WAIT), DD_OK);
        n++;
    }
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        fill(b, NULL, n);
        n++;
    }
    DWORD fills = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        for (int i = 0; i < 100; i++)
            HR(IDirectDrawSurface_BltFast(b, (DWORD)((i * 37) % (w - 32)), (DWORD)((i * 23) % (h - 32)), spr, NULL,
                                          DDBLTFAST_SRCCOLORKEY), DD_OK);
        n += 100;
    }
    DWORD sprites = n * 1000 / (now() - t0);
    /* Keep the same total time and rate. Show variation within the
     * 640x480x16 run without extending the boot test. */
    int samples = test_mode && bpp == 16 ? 3 : 1;
    DWORD rates[3] = { 0 }, elapsed = 0;
    n = 0;
    for (int i = 0; i < samples; i++) {
        t0 = now();
        DWORD count = 0, dt;
        do {
            HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
            count++;
            dt = now() - t0;
        } while (dt < (DWORD)(ms / samples));
        rates[i] = count * 1000 / dt;
        n += count;
        elapsed += dt;
    }
    DWORD flips = n * 1000 / elapsed;
    if (samples == 3)
        note("speed flip samples 640x480x16: %u, %u, %u flips/s", (unsigned)rates[0], (unsigned)rates[1], (unsigned)rates[2]);
    note("speed %dx%dx%d: %u copies/s (%u KiB/s), %u fills/s, %u sprites 32x32 keyed/s, %u flips/s",
         w, h, bpp, (unsigned)copies, (unsigned)(copies * (DWORD)(w * h * bpp / 8) >> 10),
         (unsigned)fills, (unsigned)sprites, (unsigned)flips);
    IDirectDrawSurface_Release(spr);
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(f);
}

/* 16 bits in video memory (the chip's blitter, where there is one):
 * fill, copy, both directions of overlap, a 16-bit source colour key,
 * a fill of a rectangle in the middle; then the same copies from
 * video memory at speed */
static void t_vram16(IDirectDraw *dd)
{
    /* the mode's own 16-bit format: 5-5-5 on some cards (Windows 98's Cirrus driver) */
    IDirectDrawSurface *a = mk_surface(dd, 96, 40, 0, DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 96, 40, 0, DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 96; x++)
            ((WORD *)(p + y * pitch))[x] = (WORD)(x * 0x101 + y * 7);
    unlock(a);
    fill(b, NULL, 0xF00F);
    RECT r = { 10, 5, 50, 25 };
    fill(b, &r, 0x07E0);
    CHECK(px(b, 10, 5, 2) == 0x7E0 && px(b, 49, 24, 2) == 0x7E0 && px(b, 50, 24, 2) == 0xF00F &&
          px(b, 10, 25, 2) == 0xF00F, "16-bit fill");
    RECT sr = { 0, 0, 40, 20 };
    HR(IDirectDrawSurface_BltFast(b, 50, 18, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 50, 18, 2) == 0 && px(b, 89, 37, 2) == (39 * 0x101 + 19 * 7), "16-bit copy");
    DDCOLORKEY k = { 0x0A0A + 7, 0x0A0A + 7 };      /* the pixel at (10, 1) */
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 0x1111);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 10, 1, 2) == 0x1111 && px(b, 11, 1, 2) == 0x0B0B + 7 && px(b, 9, 1, 2) == 0x0909 + 7,
          "16-bit source colour key gave %x %x", (unsigned)px(b, 10, 1, 2), (unsigned)px(b, 11, 1, 2));
    RECT o = { 0, 0, 60, 30 };
    HR(IDirectDrawSurface_BltFast(a, 5, 3, a, &o, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 5, 3, 2) == 0 && px(a, 64, 32, 2) == (59 * 0x101 + 29 * 7), "16-bit overlapping copy");
    RECT o2 = { 20, 10, 80, 40 };
    HR(IDirectDrawSurface_BltFast(a, 0, 0, a, &o2, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 0, 0, 2) == (15 * 0x101 + 7 * 7) && px(a, 59, 29, 2) == (79 * 0x101 + 39 * 7),
          "16-bit overlapping copy backwards gave %x %x", (unsigned)px(a, 0, 0, 2), (unsigned)px(a, 59, 29, 2));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);

    /* speed: a whole screen and 32x32 keyed sprites from video memory */
    IDirectDrawSurface *f = mk_primary(dd, 1), *back = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &back), DD_OK);
    IDirectDrawSurface *src = mk_surface(dd, 640, 480, 0, DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *spr = mk_surface(dd, 32, 32, 0, DDSCAPS_VIDEOMEMORY);
    DDCOLORKEY z = { 0, 0 };
    HR(IDirectDrawSurface_SetColorKey(spr, DDCKEY_SRCBLT, &z), DD_OK);
    RECT half = { 0, 0, 32, 16 };
    fill(spr, NULL, 0);
    fill(spr, &half, 0x1234);
    const int ms = test_mode ? 300 : 1000;
    DWORD t0 = now(), n = 0;
    while (now() - t0 < (DWORD)ms) {
        HR(IDirectDrawSurface_BltFast(back, 0, 0, src, NULL, DDBLTFAST_WAIT), DD_OK);
        n++;
    }
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        for (int i = 0; i < 100; i++)
            HR(IDirectDrawSurface_BltFast(back, (DWORD)((i * 37) % 608), (DWORD)((i * 23) % 448), spr, NULL,
                                          DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
        n += 100;
    }
    DWORD sprites = n * 1000 / (now() - t0);
    CHECK(px(back, 0, 0, 2) == 0x1234 || px(back, 0, 0, 2) == 0, "sprites drawn");
    note("speed 640x480x16 from video memory: %u copies/s (%u KiB/s), %u sprites 32x32 keyed/s",
         (unsigned)copies, (unsigned)(copies * 600), (unsigned)sprites);
    IDirectDrawSurface_Release(spr);
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(f);
}
