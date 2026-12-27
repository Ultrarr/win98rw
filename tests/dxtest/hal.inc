/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* The hosted driver has no stretch callback. A video source changes
 * how SE samples the pixels, even on a copy without a colour key. */
static void t_video_samples(IDirectDrawSurface *src, IDirectDrawSurface *dst)
{
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 12; y++)
        for (int x = 0; x < 6; x++)
            p[y * pitch + x] = 1 + x + 16 * y;
    unlock(src);
    RECT from = { 0, 0, 3, 3 }, one = { 2, 2, 3, 3 }, four = { 2, 2, 6, 6 };
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 0x12, "video reduction to centre pixel");
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwAlphaSrcConstBitDepth = 8;
    fx.dwAlphaSrcConst = 128;
    fx.ddckSrcColorkey.dwColorSpaceLowValue = fx.ddckSrcColorkey.dwColorSpaceHighValue = 254;
    DWORD alpha = DDBLT_ALPHASRCCONSTOVERRIDE;
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, alpha, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 0x23, "plain reduction with alpha");
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, alpha | DDBLT_KEYSRCOVERRIDE, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 1, "leading edge with alpha and key");
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, DDBLT_DDFX, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 1, "leading edge with empty DDFX");
    HR(IDirectDrawSurface_Blt(dst, &four, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 2, 1) == 2 && px(dst, 4, 2, 1) == 2, "video expansion 0 1 1 2");
    RECT tall = { 0, 0, 6, 12 }, wide = { 3, 2, 15, 8 };
    HR(IDirectDrawSurface_Blt(dst, &wide, src, &tall, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 2, 1) == 1 && px(dst, 14, 7, 1) == 0xA6, "video rows at double width");
}

static void t_hal_alpha(HMODULE th, IDirectDrawSurface *src, IDirectDrawSurface *dst, int rect_heap)
{
    halcounts_fn alpha = (halcounts_fn)(void *)GetProcAddress(th, "W16THAL_Alpha");
    CHECK(alpha != NULL, "missing W16THAL_Alpha");
    DWORD flags = DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHADESTCONSTOVERRIDE;
    DDBLTFX fx = { 0 };
    fx.dwAlphaSrcConstBitDepth = fx.dwAlphaDestConstBitDepth = 8;
    fx.dwAlphaSrcConst = 127;
    fx.dwAlphaDestConst = 128;
    fill(dst, NULL, 0x35);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHASRCCONSTOVERRIDE, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHADESTCONSTOVERRIDE, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, flags, &fx), DDERR_INVALIDPARAMS);
    CHECK(px(dst, 0, 0, 1) == 0x35, "invalid alpha changed destination");
    fx.dwSize = sizeof fx;
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, flags, &fx), DD_OK);
    DWORD got[5];
    alpha(got);
    CHECK((got[0] & flags) == flags, "missing constant alpha flags");
    CHECK(got[1] == (rect_heap ? 8 : 0) && got[2] == (rect_heap ? 127 : 0) &&
          got[3] == (rect_heap ? 8 : 0) && got[4] == (rect_heap ? 128 : 0), "HAL alpha constants");
    CHECK(fx.dwAlphaSrcConstBitDepth == 8 && fx.dwAlphaDestConstBitDepth == 8 &&
          fx.dwAlphaSrcConst == 127 && fx.dwAlphaDestConst == 128, "changed caller's alpha constants");
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHASRC, NULL), DD_OK);
    alpha(got);
    CHECK(got[0] & DDBLT_ALPHASRC, "pixel alpha did not reach the driver");
    RECT small = { 0, 0, 8, 8 };
    /* Both fixtures accept a single video destination key. Neither
     * driver can stretch it. */
    HR(IDirectDrawSurface_Blt(dst, &small, src, NULL, DDBLT_KEYDESTOVERRIDE, &fx), DDERR_NOSTRETCHHW);
}

/* HALTEST /N on wdm.img: W16AGP.DRV lists a 1 MiB nonlocal heap and
 * DDCAPS2_NONLOCALVIDMEM, the kernel's GART reserves the heap through
 * the test miniport. DirectDraw tells the driver where the heap is
 * (UpdateNonLocalHeap), places DDSCAPS_NONLOCALVIDMEM surfaces in it
 * and gives them the card's address. */
typedef DWORD (WINAPI *nonlocal_fn)(DWORD *);

static DWORD nl_free(IDirectDraw2 *dd2, DWORD *total)
{
    DDSCAPS q = { DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
    DWORD t = 0, f = 0;
    HR(IDirectDraw2_GetAvailableVidMem(dd2, &q, &t, &f), DD_OK);
    if (total)
        *total = t;
    return f;
}

static HRESULT WINAPI bank_mode(DDSURFACEDESC *d, void *ctx)
{
    const DDPIXELFORMAT *f = &d->ddpfPixelFormat;
    if (f->dwRGBBitCount == 24) {
        CHECK(f->dwRBitMask == ~0u && f->dwGBitMask == ~0u && f->dwBBitMask == ~0u,
              "driver's 24 bpp masks: %x %x %x", (unsigned)f->dwRBitMask,
              (unsigned)f->dwGBitMask, (unsigned)f->dwBBitMask);
        (*(int *)ctx)++;
    }
    return DDENUMRET_OK;
}

/* W16BANK.DRV, as CIRRUSMM.DRV on the GD5429 VLB (E05): Windows 98 SE
 * adds DDCAPS_BANKSWITCHED for a primary behind VFlatD and, with Flip
 * but no CreateSurface in the HAL, places the back buffers of the
 * primary chain in the driver's heap itself. */
static void t_banked(IDirectDraw *dd)
{
    HMODULE th = GetModuleHandleA("W16THAL.DLL");
    typedef DWORD (WINAPI *calls_fn)(void);
    calls_fn calls = th ? (calls_fn)(void *)GetProcAddress(th, "W16THAL_Calls") : NULL;
    CHECK(calls != NULL, "W16THAL.DLL is not loaded (W98RW_DISPLAY=W16BANK.DRV)");
    struct w98rw_disp display;
    BOOL (WINAPI *info)(struct w98rw_disp *) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    CHECK(info && info(&display) && (display.flags & (W98RW_DISP_DRIVER | W98RW_DISP_BANKED)) ==
          (W98RW_DISP_DRIVER | W98RW_DISP_BANKED), "the banked driver's desktop: flags %x", (unsigned)display.flags);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK((hw.dwCaps & DDCAPS_BANKSWITCHED) && !(emu.dwCaps & DDCAPS_BANKSWITCHED),
          "bank switched: driver %x, HEL %x", (unsigned)hw.dwCaps, (unsigned)emu.dwCaps);
    /* W16BANK.DRV puts its heap where VDD_DRIVER_REGISTER says. With /A,
     * TESTVXD's GET_VDD_BANK gives the VGA 4-plane area the 64 KiB bank
     * after the 4B000h-byte screen (50000h-5FFFFh), so the heap starts at
     * 60000h of the 4B000h + 512 KiB "video memory", as CIRRUSMM's does on
     * Windows 98 SE. Without a mini-VDD the VDD keeps nothing. */
    DWORD heap_from = plane_area ? 0x60000 : 640 * 480;
    CHECK(hw.dwVidMemTotal == 640 * 480 + 512 * 1024 - heap_from,
          "heap after VDD_DRIVER_REGISTER's answer: %u bytes, not %u", (unsigned)hw.dwVidMemTotal,
          (unsigned)(640 * 480 + 512 * 1024 - heap_from));
    note("heap from %x after VDD_DRIVER_REGISTER: PASS", (unsigned)heap_from);
    DWORD before = calls();
    t_hal_primary(dd, th, 1);
    CHECK(((calls() - before) & 0xFF) == 0, "CreateSurface called without being published");
    note("banked driver pages: PASS");
    int count = 0;
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, &count, bank_mode), DD_OK);
    CHECK(count == 1, "expected one 24 bpp driver mode, got %d", count);
    note("banked driver mode masks: PASS");
    t_file_vram(dd);
}

static void t_nonlocal(IDirectDraw *dd)
{
    HMODULE th = GetModuleHandleA("W16THAL.DLL");
    nonlocal_fn told = th ? (nonlocal_fn)(void *)GetProcAddress(th, "W16THAL_NonLocal") : NULL;
    CHECK(told != NULL, "W16THAL.DLL is not loaded (W98RW_DISPLAY=W16AGP.DRV)");
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK((hw.dwCaps2 & DDCAPS2_NONLOCALVIDMEM) && (hw.ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM),
          "no nonlocal caps: dwCaps2 %x, ddsCaps %x (is the GART on?)", (unsigned)hw.dwCaps2,
          (unsigned)hw.ddsCaps.dwCaps);
    CHECK(!(emu.dwCaps2 & DDCAPS2_NONLOCALVIDMEM), "HEL caps2 %x", (unsigned)emu.dwCaps2);

    DWORD st[5];
    DWORD heap = told(st);
    CHECK(heap == 1 && st[0] >= 1 && st[3] >= 0xE0000000u && st[4] && !st[2],
          "UpdateNonLocalHeap: heap %d, %u calls, %u bad, linear %x, device %x",
          (int)heap, (unsigned)st[0], (unsigned)st[2], (unsigned)st[3], (unsigned)st[4]);
    DWORD lin = st[3];

    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DWORD total, free0 = nl_free(dd2, &total);
    CHECK(total == 0x100000 && free0 == total, "nonlocal memory %u total, %u free", (unsigned)total, (unsigned)free0);

    IDirectDrawSurface *plain = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    IDirectDrawSurface *tex = mk_surface(dd, 64, 32, 8, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    IDirectDrawSurface *local = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(plain, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM | DDSCAPS_SYSTEMMEMORY)) ==
          (DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM), "nonlocal plain caps %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(tex, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) ==
          (DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM), "nonlocal texture caps %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(local, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_LOCALVIDMEM,
          "local surface caps %x", (unsigned)d.ddsCaps.dwCaps);
    /* A texture that names no memory kind goes to local memory first
     * with a driver without the DirectX 7 callbacks, as on Windows 98 SE
     * (VMPROBE /A, ATIR3), and to the AGP heap when local memory is full.
     * Plain surfaces reach the AGP heap only by name. */
    DWORD nl_before = nl_free(dd2, NULL);
    IDirectDrawSurface *tex_any = mk_surface(dd, 64, 32, 8, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *tex_local = mk_surface(dd, 64, 32, 8, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    IDirectDrawSurface *plain_any = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    HR(IDirectDrawSurface_GetSurfaceDesc(tex_any, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_LOCALVIDMEM,
          "video texture caps %x, want local", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(tex_local, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_LOCALVIDMEM,
          "local texture caps %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(plain_any, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_LOCALVIDMEM,
          "video plain caps %x, want local", (unsigned)d.ddsCaps.dwCaps);
    CHECK(nl_free(dd2, NULL) == nl_before, "nonlocal free %u after local ones (was %u)", (unsigned)nl_free(dd2, NULL),
          (unsigned)nl_before);
    IDirectDrawSurface_Release(tex_any);
    static IDirectDrawSurface *most[1500];
    int n = 0;
    DDSURFACEDESC fill = { 0 };
    fill.dwSize = sizeof fill;
    fill.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    fill.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    fill.dwWidth = 512;
    for (fill.dwHeight = 256; fill.dwHeight; fill.dwHeight /= 4)
        while (n < 1500 && IDirectDraw_CreateSurface(dd, &fill, &most[n], NULL) == DD_OK)
            n++;
    tex_any = mk_surface(dd, 64, 32, 8, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY);
    HR(IDirectDrawSurface_GetSurfaceDesc(tex_any, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_NONLOCALVIDMEM,
          "video texture caps %x with local memory full, want nonlocal", (unsigned)d.ddsCaps.dwCaps);
    IDirectDrawSurface_Release(tex_any);
    while (n)
        IDirectDrawSurface_Release(most[n - 1]), n--;
    IDirectDrawSurface_Release(tex_local);
    IDirectDrawSurface_Release(plain_any);
    CHECK(nl_free(dd2, NULL) == nl_before, "nonlocal free %u after the video texture went, want %u",
          (unsigned)nl_free(dd2, NULL), (unsigned)nl_before);
    /* blits between system and video memory are described by the driver
     * (W16AGP.DRV lists none), not by the HEL */
    CHECK(!hw.dwSVBCaps && !hw.dwVSBCaps && !hw.dwSSBCaps && !hw.dwSVBRops[0] && !hw.dwSSBRops[0],
          "SVB %x VSB %x SSB %x caps, SVB rops %x: want the driver's (0)", (unsigned)hw.dwSVBCaps,
          (unsigned)hw.dwVSBCaps, (unsigned)hw.dwSSBCaps, (unsigned)hw.dwSVBRops[0]);

    DWORD free1 = nl_free(dd2, NULL);
    CHECK(free1 <= free0 - 2 * 64 * 32 && free1 >= free0 - 4 * 4096, "nonlocal free %u after two surfaces (was %u)",
          (unsigned)free1, (unsigned)free0);

    /* the CPU writes the heap through its linear address */
    LONG pitch;
    BYTE *p = lock(plain, &pitch);
    CHECK((DWORD)p >= lin && (DWORD)p < lin + total && pitch >= 64, "nonlocal surface at %x, pitch %d",
          (unsigned)(DWORD)p, (int)pitch);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            p[y * pitch + x] = (BYTE)(x + 3 * y);
    unlock(plain);
    p = lock(plain, &pitch);
    int same = 1;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            same &= p[y * pitch + x] == (BYTE)(x + 3 * y);
    unlock(plain);
    CHECK(same, "nonlocal pattern not read back");
    BYTE *t = lock(tex, NULL);
    CHECK((DWORD)t >= lin && (DWORD)t < lin + total && t != p, "nonlocal texture at %x", (unsigned)(DWORD)t);
    unlock(tex);

    /* local to nonlocal and back */
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x5A;
    HR(IDirectDrawSurface_Blt(local, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DD_OK);
    HR(IDirectDrawSurface_Blt(tex, NULL, local, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(tex, 5, 7, 1) == 0x5A && px(tex, 63, 31, 1) == 0x5A, "local to nonlocal copy");
    HR(IDirectDrawSurface_Blt(local, NULL, plain, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(local, 5, 7, 1) == (BYTE)(5 + 21) && px(local, 63, 31, 1) == (BYTE)(63 + 93), "nonlocal to local copy");

    /* more than the heap holds */
    DDSURFACEDESC big = { 0 };
    big.dwSize = sizeof big;
    big.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    big.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
    big.dwWidth = 512;                  /* no wider than the screen: W16AGP.DRV has no wide surfaces */
    big.dwHeight = 2200;
    IDirectDrawSurface *none = NULL;
    HR(IDirectDraw_CreateSurface(dd, &big, &none, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(none == NULL, "surface returned on failure");
    big.dwHeight = 1800;                /* what is left still fits */
    HR(IDirectDraw_CreateSurface(dd, &big, &none, NULL), DD_OK);
    if (none)
        IDirectDrawSurface_Release(none);

    /* of equal holes the one free the longest is taken (VMPROBE /A) */
    IDirectDrawSurface *row[7];
    BYTE *at[7];
    const DWORD nl_plain = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
    for (int i = 0; i < 7; i++) {
        row[i] = mk_surface(dd, 128, 64, 8, nl_plain);
        at[i] = lock(row[i], NULL);
        unlock(row[i]);
    }
    static const int gone[] = { 5, 1, 3 };
    for (int i = 0; i < 3; i++)
        IDirectDrawSurface_Release(row[gone[i]]);
    for (int i = 0; i < 3; i++) {
        row[gone[i]] = mk_surface(dd, 128, 64, 8, nl_plain);
        BYTE *now = lock(row[gone[i]], NULL);
        unlock(row[gone[i]]);
        CHECK(now == at[gone[i]], "hole %d: %x, want %x", i, (unsigned)(DWORD)now, (unsigned)(DWORD)at[gone[i]]);
    }
    for (int i = 0; i < 7; i++)
        IDirectDrawSurface_Release(row[i]);

    /* lost with the other surfaces in video memory, the bytes free */
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    HR(IDirectDrawSurface_IsLost(local), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_IsLost(plain), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_IsLost(tex), DDERR_SURFACELOST);
    CHECK(nl_free(dd2, NULL) == free0, "nonlocal free %u with lost surfaces, want %u", (unsigned)nl_free(dd2, NULL), (unsigned)free0);
    HR(IDirectDrawSurface_Restore(plain), DD_OK);
    HR(IDirectDrawSurface_Restore(tex), DD_OK);
    CHECK(nl_free(dd2, NULL) == free1, "nonlocal free %u after Restore, want %u", (unsigned)nl_free(dd2, NULL), (unsigned)free1);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);

    told(st);
    CHECK(st[1] > 0 && !st[2], "the driver saw %u nonlocal surfaces, %u bad", (unsigned)st[1], (unsigned)st[2]);
    IDirectDrawSurface_Release(plain);
    IDirectDrawSurface_Release(tex);
    IDirectDrawSurface_Release(local);
    DWORD free2 = nl_free(dd2, NULL);
    CHECK(free2 == free0, "nonlocal free %u after release, want %u", (unsigned)free2, (unsigned)free0);
    IDirectDraw2_Release(dd2);
    note("nonlocal heap at %x, card address %x", (unsigned)lin, (unsigned)st[4]);
}

/* W16RECT.DRV describes 786 rows and then the 14 before them, like
 * S3MM.DRV its memory around the VDD's area (E02). As on Windows 98 SE a
 * surface goes to the first heap that has room, and fewer than four rows
 * left over stay with the surface above them. */
static void t_two_heaps(IDirectDraw *dd, DWORD all)
{
    IDirectDrawSurface *s[8];
    DWORD at[8];
    static const WORD rows[8] = { 700, 78, 8, 8, 1, 1, 1, 1 };
    static const WORD left[8] = { 100, 22, 14, 6, 5, 4, 0, 0 };
    DDCAPS hw = { 0 };
    int n = 0;
    for (; n < 8; n++) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        d.dwWidth = 640;
        d.dwHeight = rows[n];
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
        HRESULT hr = IDirectDraw_CreateSurface(dd, &d, &s[n], NULL);
        if (hr) {
            CHECK(n == 7 && hr == DDERR_OUTOFVIDEOMEMORY, "surface %d in two heaps: %x", n, (unsigned)hr);
            break;
        }
        fill(s[n], NULL, 0x30 + n);
        HR(IDirectDrawSurface_Lock(s[n], NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
        at[n] = (DWORD)d.lpSurface;
        IDirectDrawSurface_Unlock(s[n], NULL);
        hw.dwSize = sizeof hw;
        HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
        CHECK(hw.dwVidMemTotal == all && hw.dwVidMemFree == left[n] * 640u, "surface %d leaves %u of %u bytes", n,
              (unsigned)hw.dwVidMemFree, (unsigned)hw.dwVidMemTotal);
    }
    CHECK(n == 7 && at[1] == at[0] + 700 * 640 && at[2] == at[1] + 78 * 640 && at[3] == at[0] - 14 * 640 &&
          at[4] == at[3] + 8 * 640 && at[6] == at[4] + 2 * 640, "places in two heaps: %x %x %x %x",
          (unsigned)at[0], (unsigned)at[2], (unsigned)at[3], (unsigned)at[4]);
    for (int i = 0; i < n; i++)
        CHECK(px(s[i], 0, 0, 1) == 0x30u + i && px(s[i], 639, rows[i] - 1, 1) == 0x30u + i, "pixels of surface %d", i);
    for (int k = 1; k >= 0; k--)        /* the free blocks join within a heap */
        for (int i = k; i < n; i += 2)
            IDirectDrawSurface_Release(s[i]);
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(hw.dwVidMemFree == all, "two heaps released: %u of %u bytes", (unsigned)hw.dwVidMemFree, (unsigned)all);
    note("two heaps of the driver: PASS");
}

/* W16RECT.DRV's heaps again: narrow surfaces lie side by side, their
 * widths rounded up to 8 bytes, with the heap's pitch. No kind of access
 * may touch the pixels of a neighbour. The order of the places is checked
 * against Windows 98 SE's in tests/host/recttest.c. */
static void t_side_by_side(IDirectDraw *dd, DWORD all)
{
    IDirectDrawSurface *s[10];
    DWORD at[10];
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    for (int i = 0; i < 10; i++) {
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        s[i] = mk_surface(dd, 60, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
        HR(IDirectDrawSurface_Lock(s[i], NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
        at[i] = (DWORD)d.lpSurface;
        IDirectDrawSurface_Unlock(s[i], NULL);
        CHECK(d.lPitch == 640 && at[i] == at[0] + (DWORD)i * 64, "surface %d of a row at %x, pitch %d; the first at %x", i,
              (unsigned)at[i], (int)d.lPitch, (unsigned)at[0]);
        fill(s[i], NULL, 0x40 + i);
    }
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(hw.dwVidMemFree == all - 640 * 32, "ten surfaces in a row leave %u of %u bytes", (unsigned)hw.dwVidMemFree,
          (unsigned)all);

    /* the middle one: a copy, a source key, a copy from system memory, Lock, GDI */
    IDirectDrawSurface *m = mk_surface(dd, 60, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    RECT left = { 0, 0, 30, 32 };
    DDCOLORKEY k = { 0x71, 0x71 };
    fill(m, NULL, 0x70);
    fill(m, &left, 0x71);
    HR(IDirectDrawSurface_Blt(s[5], NULL, s[6], NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(s[5], 0, 0, 1) == 0x46 && px(s[5], 59, 31, 1) == 0x46, "copy of a neighbour");
    HR(IDirectDrawSurface_Blt(s[5], NULL, m, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(s[5], 29, 31, 1) == 0x71 && px(s[5], 59, 31, 1) == 0x70, "copy from system memory");
    HR(IDirectDrawSurface_SetColorKey(s[5], DDCKEY_SRCBLT, &k), DD_OK);
    HR(IDirectDrawSurface_Blt(s[4], NULL, s[5], NULL, DDBLT_KEYSRC | DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(s[4], 29, 31, 1) == 0x44 && px(s[4], 30, 0, 1) == 0x70 && px(s[4], 59, 31, 1) == 0x70, "source key");
    LONG pitch;
    BYTE *p = lock(s[5], &pitch);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 60; x++)
            p[y * pitch + x] = 0x45;
    unlock(s[5]);
    fill(s[4], NULL, 0x44);
    HDC dc;
    HR(IDirectDrawSurface_GetDC(s[5], &dc), DD_OK);
    PatBlt(dc, -100, -100, 1000, 1000, BLACKNESS);
    HR(IDirectDrawSurface_ReleaseDC(s[5], dc), DD_OK);
    CHECK(px(s[5], 0, 0, 1) == 0 && px(s[5], 59, 31, 1) == 0, "GDI on a surface among others");
    fill(s[5], NULL, 0x45);
    for (int i = 0; i < 10; i++) {
        int bad = 0;
        p = lock(s[i], &pitch);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 60; x++)
                bad += p[y * pitch + x] != 0x40 + i;
        unlock(s[i]);
        CHECK(!bad, "%d pixels of surface %d changed by its neighbours", bad, i);
    }

    /* a place is taken again */
    IDirectDrawSurface_Release(s[3]);
    s[3] = mk_surface(dd, 57, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    CHECK((DWORD)lock(s[3], &pitch) == at[3], "a released place is not taken again");
    unlock(s[3]);
    IDirectDrawSurface_Release(m);
    for (int odd = 1; odd >= 0; odd--)
        for (int i = odd; i < 10; i += 2)
            IDirectDrawSurface_Release(s[i]);
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(hw.dwVidMemFree == all, "surfaces side by side released: %u of %u bytes", (unsigned)hw.dwVidMemFree, (unsigned)all);
    note("surfaces side by side: PASS");
}

/* A display driver without a DirectDraw HAL (W98RW_DDHAL=0 with a hosted
 * test driver, boxv9x, MGA.DRV on the Impression Plus). Windows 98 SE
 * (NOHAL.EXE, 24.12): the default device has no hardware, video memory
 * is refused, the primary counts as system memory, and a flip copies. */
static void t_no_hal(IDirectDraw *dd, const DDCAPS *hw)
{
    CHECK(!(hw->dwCaps & ~(DDCAPS_NOHARDWARE | DDCAPS_BANKSWITCHED)) && !hw->dwVidMemTotal && !hw->dwVidMemFree,
          "caps without a HAL: %x, %u bytes", (unsigned)hw->dwCaps, (unsigned)hw->dwVidMemTotal);
    IDirectDraw *other = NULL;
    HR(DirectDrawCreate((GUID *)DDCREATE_EMULATIONONLY, &other, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(other, win, DDSCL_NORMAL), DD_OK);
    IDirectDraw_Release(other);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    d.dwWidth = d.dwHeight = 64;
    IDirectDrawSurface *s = NULL, *back = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NODIRECTDRAWHW);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY)) == DDSCAPS_SYSTEMMEMORY,
          "surface caps without a HAL: %x", (unsigned)d.ddsCaps.dwCaps);
    IDirectDrawSurface_Release(s);
    IDirectDrawSurface *p = mk_primary(dd, 2);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(p, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY)) == DDSCAPS_SYSTEMMEMORY,
          "primary caps without a HAL: %x", (unsigned)d.ddsCaps.dwCaps);
    DDSCAPS want = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(p, &want, &back), DD_OK);
    int bpp = (int)d.ddpfPixelFormat.dwRGBBitCount / 8;
    for (DWORD v = 1; v < 4; v++) {     /* the first back buffer is shown each time */
        fill(back, NULL, v * 0x11);
        HR(IDirectDrawSurface_Flip(p, NULL, 0), DD_OK);
        CHECK((px(p, 5, 5, bpp) & 0xFF) == v * 0x11, "flip %u shows %x", (unsigned)v, (unsigned)px(p, 5, 5, bpp));
        CHECK((px(back, 5, 5, bpp) & 0xFF) == v * 0x11, "flip %u turned the back buffers", (unsigned)v);
    }
    IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(p);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
}

static void t_hal(IDirectDraw *dd)
{
    halcalls_fn ddcalls = (halcalls_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDHalCalls");
    HMODULE th = GetModuleHandleA("W16THAL.DLL");
    halcounts_fn counts = th ? (halcounts_fn)(void *)GetProcAddress(th, "W16THAL_Counts") : NULL;
    int on = ddcalls && ddcalls() != (DWORD)-1;
    hal_seen = ddcalls ? on : -1;
    if (gamma_only) {
        t_gamma(dd);
        return;
    }
    if (nonlocal_only) {
        t_nonlocal(dd);
        return;
    }
    if (banked_only) {
        t_banked(dd);
        return;
    }
    DDCAPS none = { 0 };
    none.dwSize = sizeof none;
    HR(IDirectDraw_GetCaps(dd, &none, NULL), DD_OK);
    if (none.dwCaps & DDCAPS_NOHARDWARE) {
        t_no_hal(dd, &none);
        return;
    }
    if (video_only) {
        /* The stock Windows 98 runtime has no win98rw counter. Compare
         * the public caps and pixel readback at the current depth. */
        DDCAPS hw = { 0 }, emu = { 0 };
        hw.dwSize = emu.dwSize = sizeof hw;
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
        note("device caps %x, video memory %u total, %u free, HEL caps %x",
             (unsigned)hw.dwCaps, (unsigned)hw.dwVidMemTotal, (unsigned)hw.dwVidMemFree, (unsigned)emu.dwCaps);
        t_hal_vram(dd, on);
        return;
    }
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 32) == 'm' && (!p[2] || p[2] == ' ')) {
            t_hal_return(dd, ddcalls);
            return;
        }
    if (!counts) {                      /* another driver (by hand) */
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        if (ddcalls)
            note("device display driver HAL %s", on ? "active" : "inactive");
        IDirectDrawSurface *primary = mk_primary(dd, 0);
        LONG pitch;
        BYTE *fb = lock(primary, &pitch);
        unlock(primary);
        note("device primary %lx, pitch %d", (DWORD)fb, (int)pitch);
        IDirectDrawSurface_Release(primary);
        t_hal_vram(dd, on);
        if (on)
            note("device display driver handled %u calls", (unsigned)ddcalls());
        return;
    }
    CHECK(on, "the display driver's HAL is not in use");
    struct w98rw_disp display;
    BOOL (WINAPI *info)(struct w98rw_disp *) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    CHECK(info && info(&display) && (display.flags & W98RW_DISP_DRIVER) && display.bpp == 8,
          "the Win16 display driver owns the 8-bit desktop");
    DDCAPS hw, emu;
    memset(&hw, 0, sizeof hw);
    memset(&emu, 0, sizeof emu);
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    int rect_heap = hw.dwVidMemTotal == 640 * 800;
    DWORD heap_bytes = rect_heap ? 640 * 800 : 512 * 1024;
    CHECK((hw.dwCaps & (DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_CANCLIP | DDCAPS_BLTSTRETCH)) ==
          (DDCAPS_BLT | DDCAPS_BLTCOLORFILL) && (emu.dwCaps & DDCAPS_CANCLIP),
          "separate driver %x and HEL %x caps", (unsigned)hw.dwCaps, (unsigned)emu.dwCaps);
    CHECK((hw.dwCaps & DDCAPS_COLORKEY) &&
          hw.dwCKeyCaps == (rect_heap ? DDCKEYCAPS_SRCBLT | DDCKEYCAPS_DESTBLT :
                                        DDCKEYCAPS_SRCOVERLAY | DDCKEYCAPS_DESTOVERLAY) &&
          !hw.dwSSBCKeyCaps && !hw.dwSVBCKeyCaps && !hw.dwVSBCKeyCaps, "driver colour key flags");
    CHECK(!hw.dwFXCaps && !hw.dwPalCaps, "HEL flags in driver result");
    CHECK(!(hw.dwCaps & DDCAPS_BANKSWITCHED), "a linear driver reported as bank switched");
    CHECK(hw.dwZBufferBitDepths == (rect_heap ? 0 : DDBD_16) && emu.dwZBufferBitDepths == DDBD_16 &&
          !!(hw.ddsCaps.dwCaps & DDSCAPS_ZBUFFER) == !rect_heap, "driver and software depth masks");
    CHECK(!hw.dwSSBFXCaps && !hw.dwSVBFXCaps && !hw.dwVSBFXCaps, "HEL effects in driver result");
    CHECK(!!(hw.dwCaps & DDCAPS_ALPHA) == rect_heap &&
          hw.dwAlphaBltConstBitDepths == (rect_heap ? DDBD_8 : 0) && !emu.dwAlphaBltConstBitDepths,
          "HAL constant alpha caps");
    check_hel_stretch(&emu);
    CHECK(hw.dwVidMemTotal == heap_bytes && hw.dwVidMemFree == heap_bytes &&
          !emu.dwVidMemTotal && !emu.dwVidMemFree, "driver heap %u/%u, HEL %u/%u",
          (unsigned)hw.dwVidMemFree, (unsigned)hw.dwVidMemTotal, (unsigned)emu.dwVidMemFree, (unsigned)emu.dwVidMemTotal);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);

    t_hel_palettes(dd);
    t_system_pitch(dd);
    IDirectDrawSurface *a = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *m = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    CHECK(!(hw.dwCaps2 & DDCAPS2_PRIMARYGAMMA), "unexpected primary gamma");
    CHECK((hw.dwCaps2 & DDCAPS2_CERTIFIED) && (emu.dwCaps2 & DDCAPS2_CERTIFIED),
          "HAL and HEL certification");
    CHECK((hw.dwCaps2 & DDCAPS2_CANRENDERWINDOWED) && emu.dwCaps2 == DDCAPS2_CERTIFIED,
          "HAL and HEL dwCaps2 %x/%x", (unsigned)hw.dwCaps2, (unsigned)emu.dwCaps2);
    IDirectDraw7 *dd7 = NULL;
    DDDEVICEIDENTIFIER2 id = { 0 };
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7), DD_OK);
    HR(IDirectDraw7_GetDeviceIdentifier(dd7, &id, 0), DD_OK);
    CHECK(id.dwWHQLLevel == 1, "DD7 certification level");
    halcalls_fn caps2 = (halcalls_fn)(void *)GetProcAddress(th, "W16THAL_Caps2");
    if (caps2 && !rect_heap) {
        /* BASE copies a DDSCAPS2_HINTSTATIC texture by bus master */
        DDSURFACEDESC2 hint = { .dwSize = sizeof hint, .dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT,
                                .dwWidth = 65, .dwHeight = 32 };
        hint.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
        hint.ddsCaps.dwCaps2 = DDSCAPS2_HINTSTATIC;
        IDirectDrawSurface7 *s = NULL;
        HR(IDirectDraw7_CreateSurface(dd7, &hint, &s, NULL), DD_OK);
        CHECK(caps2() == DDSCAPS2_HINTSTATIC, "the driver sees dwCaps2 %x", (unsigned)caps2());
        if (s)
            IDirectDrawSurface7_Release(s);
    }
    IDirectDraw7_Release(dd7);
    t_no_gamma(a);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    t_no_gamma(p);
    IDirectDrawSurface_Release(p);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY, "surface caps %x", (unsigned)d.ddsCaps.dwCaps);
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(d.lPitch == (rect_heap ? 640 : 64) && hw.dwVidMemTotal == heap_bytes &&
          hw.dwVidMemFree == heap_bytes - 2 * 64 * 32,
          "pitch %d, %u bytes of video memory free", (int)d.lPitch, (unsigned)hw.dwVidMemFree);
    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DDSCAPS offscreen = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY };
    DWORD total = 0, avail = 0;
    HR(IDirectDraw2_GetAvailableVidMem(dd2, &offscreen, &total, &avail), DD_OK);
    CHECK(total == heap_bytes && avail == hw.dwVidMemFree, "DD2 heap %u/%u", (unsigned)avail, (unsigned)total);
    t_memory_location(dd2, heap_bytes, avail);
    t_driver_takes(dd2);
    t_kinds(dd2);
    IDirectDraw2_Release(dd2);

    DWORD c0[5], c[5], n0 = ddcalls();
    counts(c0);
    RECT r = { 8, 4, 40, 20 };
    fill(a, NULL, 0x11);
    fill(a, &r, 0x5A);
    counts(c);
    CHECK(c[0] == c0[0] + 2 && ddcalls() == n0 + 2, "fills by the driver: %u, HAL calls %u", (unsigned)(c[0] - c0[0]),
          (unsigned)(ddcalls() - n0));
    CHECK(c[2] == c0[2], "Lock before the check");
    HR(IDirectDrawSurface_Lock(a, NULL, &d, DDLOCK_DONOTWAIT, NULL), DDERR_WASSTILLDRAWING);
    counts(c);
    CHECK(c[2] == c0[2] + 1, "DDLOCK_DONOTWAIT retried");
    CHECK(px(a, 8, 4, 1) == 0x5A && px(a, 39, 19, 1) == 0x5A && px(a, 7, 4, 1) == 0x11 && px(a, 40, 19, 1) == 0x11 &&
          px(a, 63, 31, 1) == 0x11, "fill: %x %x %x", (unsigned)px(a, 8, 4, 1), (unsigned)px(a, 7, 4, 1),
          (unsigned)px(a, 40, 19, 1));
    counts(c);
    CHECK(c[2] > c0[2], "Lock of video memory does not reach the driver");

    /* a copy between video memory surfaces, then a part onto itself */
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
    RECT s1 = { 0, 0, 32, 16 }, d1 = { 16, 8, 48, 24 };
    HR(IDirectDrawSurface_Blt(b, &d1, b, &s1, DDBLT_WAIT, NULL), DD_OK);
    counts(c);
    CHECK(c[1] == c0[1] + 2, "copies by the driver: %u", (unsigned)(c[1] - c0[1]));
    CHECK(px(b, 8, 4, 1) == 0x5A && px(b, 7, 4, 1) == 0x11 && px(b, 16, 8, 1) == 0x11 && px(b, 24, 12, 1) == 0x5A &&
          px(b, 47, 23, 1) == 0x5A && px(b, 48, 23, 1) == 0x11, "copy: %x %x %x", (unsigned)px(b, 16, 8, 1),
          (unsigned)px(b, 24, 12, 1), (unsigned)px(b, 47, 23, 1));

    /* A busy blitter: with DDBLT_WAIT DirectDraw asks the driver again
     * (BASE's Rage Pro HAL, Worms' menus), without it the program gets
     * the busy answer. */
    halbusy_fn bltbusy = (halbusy_fn)(void *)GetProcAddress(th, "W16THAL_SetBltBusy");
    CHECK(bltbusy != NULL, "missing W16THAL_SetBltBusy");
    counts(c0);
    bltbusy(2);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
    bltbusy(3);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_WAIT), DD_OK);
    bltbusy(1);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, 0, NULL), DDERR_WASSTILLDRAWING);
    bltbusy(1);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_NOCOLORKEY), DDERR_WASSTILLDRAWING);
    bltbusy(0);
    counts(c);
    CHECK(c[1] == c0[1] + 2 && px(b, 8, 4, 1) == 0x5A, "busy blitter: %u copies", (unsigned)(c[1] - c0[1]));

    /* System memory always uses the HEL. Only W16RECT takes colour
     * keys, and its Blt callback requires an explicit key in bltFX. */
    DWORD before = ddcalls();
    halbusy_fn busy = (halbusy_fn)(void *)GetProcAddress(th, "W16THAL_SetBusy");
    CHECK(busy != NULL, "missing W16THAL_SetBusy");
    counts(c0);
    busy(2);
    fill(m, NULL, 0x22);
    counts(c);
    CHECK(c[4] == c0[4], "status poll on system memory");
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_WAIT, NULL), DD_OK);
    counts(c);
    CHECK(c[4] == c0[4] + 3, "completion polls on video destination: %u", (unsigned)(c[4] - c0[4]));
    busy(1);
    HR(IDirectDrawSurface_Blt(m, NULL, b, NULL, DDBLT_ASYNC, NULL), DD_OK);
    counts(c);
    CHECK(c[4] == c0[4] + 5 && px(m, 8, 4, 1) == 0x5A, "software read of busy video source");
    fill(m, NULL, 0x22);
    CHECK(ddcalls() == before, "HAL called for a system memory blit");
    DDCOLORKEY k = { 0x5A, 0x5A };
    CHECK(emu.dwCKeyCaps == DDCKEYCAPS_SRCBLT && emu.dwSSBCKeyCaps == emu.dwCKeyCaps &&
          emu.dwSVBCKeyCaps == emu.dwCKeyCaps && emu.dwVSBCKeyCaps == emu.dwCKeyCaps, "hosted HEL colour keys");
    HR(IDirectDrawSurface_SetColorKey(m, DDCKEY_DESTBLT, &k), DDERR_NOCOLORKEYHW);
    DDBLTFX missing = { 0 };
    missing.dwSize = sizeof missing;
    missing.ddckDestColorkey = k;
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYSRC | DDBLT_KEYDESTOVERRIDE, &missing), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYSRC | DDBLT_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    CHECK(ddcalls() == before && px(a, 0, 0, 1) == 0x22, "mixed-memory invalid keys");
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_SRCBLT, &k), DD_OK);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYSRC, NULL), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for keyed Blt: %u", (unsigned)(ddcalls() - before));
    CHECK(px(a, 0, 0, 1) == 0x11 && px(a, 24, 12, 1) == 0x22, "source key: %x %x", (unsigned)px(a, 0, 0, 1),
          (unsigned)px(a, 24, 12, 1));
    fill(a, NULL, 0x33);
    before = ddcalls();
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for keyed BltFast");
    CHECK(px(a, 0, 0, 1) == 0x11 && px(a, 24, 12, 1) == 0x33, "BltFast source key");
    DDBLTFX override = { 0 };
    override.dwSize = sizeof override;
    override.ddckSrcColorkey.dwColorSpaceLowValue = override.ddckSrcColorkey.dwColorSpaceHighValue = 0x11;
    fill(a, NULL, 0x44);
    before = ddcalls();
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYSRCOVERRIDE, &override), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for overridden key");
    CHECK(px(a, 0, 0, 1) == 0x44 && px(a, 24, 12, 1) == 0x5A, "Blt override");
    HR(IDirectDrawSurface_GetColorKey(b, DDCKEY_SRCBLT, &k), DD_OK);
    CHECK(k.dwColorSpaceLowValue == 0x5A, "override changed surface key");
    /* A stored destination key on the hosted HAL goes through two
     * different paths on SE. The HEL always uses the destination. */
    k.dwColorSpaceLowValue = k.dwColorSpaceHighValue = 0x44;
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_DESTBLT, &k), DD_OK);
    before = ddcalls();
    HR(IDirectDrawSurface_BltFast(a, 0, 0, m, NULL, DDBLTFAST_DESTCOLORKEY), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYDEST, NULL), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYDEST, NULL), DD_OK);
    CHECK(px(a, 0, 0, 1) == (rect_heap ? 0x44 : 0x11), "Blt destination key");
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, DDBLTFAST_DESTCOLORKEY), DD_OK);
    CHECK(px(a, 0, 0, 1) == 0x11, "BltFast destination key");
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYDEST | DDBLT_KEYSRC, NULL), DD_OK);
    CHECK(ddcalls() == before + 3 * rect_heap && px(a, 24, 12, 1) == 0x5A, "HAL calls for destination keys");
    k.dwColorSpaceLowValue = k.dwColorSpaceHighValue = 0x33;
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, &k), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, NULL), DD_OK);
    fill(a, NULL, 0x33);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_KEYDEST, NULL), DD_OK);
    CHECK(px(a, 0, 0, 1) == (rect_heap ? 0x11 : 0x33), "last destination key on source");
    fill(a, NULL, 0x33);
    before = ddcalls();
    DWORD both = DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY;
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, both), DDERR_UNSUPPORTED);
    CHECK(ddcalls() == before && px(a, 24, 12, 1) == 0x33, "rejected BltFast changed video surface");
    t_video_samples(a, m);
    t_hal_alpha(th, a, b, rect_heap);

    /* vertical blank and blit status */
    counts(c0);
    HR(IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL), DD_OK);
    HR(IDirectDrawSurface_GetBltStatus(a, DDGBS_CANBLT), DD_OK);
    HR(IDirectDrawSurface_GetBltStatus(m, DDGBS_ISBLTDONE), DD_OK);
    counts(c);
    CHECK(c[3] == c0[3] + 1 && c[4] == c0[4] + 1, "WaitForVerticalBlank %u, GetBltStatus %u",
          (unsigned)(c[3] - c0[3]), (unsigned)(c[4] - c0[4]));
    note("HAL of the display driver: %u calls", (unsigned)ddcalls());
    t_hal_vram(dd, on);
    IDirectDrawSurface_Release(m);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
    counts(c0);
    t_depth(dd, !rect_heap);
    counts(c);
    CHECK(c[0] == c0[0] + !rect_heap, "depth fills by the driver");
    t_alpha_surfaces(dd, !rect_heap, 0);
    t_fourcc_textures(dd, 1);
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(hw.dwVidMemFree == heap_bytes, "video memory after release: %u", (unsigned)hw.dwVidMemFree);
    if (rect_heap) {
        t_side_by_side(dd, heap_bytes);
        t_two_heaps(dd, heap_bytes);
        t_hal_return(dd, ddcalls);
        note("rectangular heap: PASS");
    } else {
        t_hal_alloc(dd, th);
        t_hal_overlay(dd);
        t_hal_primary(dd, th, 0);
    }
}
