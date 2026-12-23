/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* A temporary GDI mode, a game mode and the original desktop must be
 * distinguishable. W16RECT has a usable HAL only on the last of these. */
static void t_desktop_return(DWORD available)
{
    DEVMODEA dm = { 0 };
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = 16;
    CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "temporary desktop");
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    DWORD exclusive = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    DDSURFACEDESC mode = { 0 };
    mode.dwSize = sizeof mode;
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 16, "restore without mode change");

    /* Return to the temporary desktop ourselves. A later switch away
     * from it must still restore the saved 8-bit desktop. */
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "round trip reference");
    HDC screen = GetDC(NULL);
    CHECK(GetDeviceCaps(screen, BITSPIXEL) == 16, "release after explicit mode return");
    ReleaseDC(NULL, screen);

    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 16), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.dwWidth == 640 && mode.dwHeight == 480 && mode.ddpfPixelFormat.dwRGBBitCount == 16 &&
          mode.ddpfPixelFormat.dwGBitMask == 0x3E0, "restore after explicit mode return");
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.dwWidth == 800 && mode.dwHeight == 600, "v1 NORMAL restored the desktop early");
    watch_display = dd;
    notified_depth = 0;
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    watch_display = NULL;
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(notified_depth == 8 && mode.ddpfPixelFormat.dwRGBBitCount == 8 &&
          mode.dwWidth == 640 && mode.dwHeight == 480 && hal_free(dd) == available,
          "desktop, notification or HAL heap after explicit restore");

    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    HR(IDirectDraw2_SetCooperativeLevel(dd2, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw2_SetCooperativeLevel(dd2, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 8, "v2 NORMAL did not restore the desktop");
    IDirectDraw2_Release(dd2);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "desktop return reference");
    HDC dc = GetDC(NULL);
    CHECK(GetDeviceCaps(dc, BITSPIXEL) == 8, "final release did not restore the desktop");
    ReleaseDC(NULL, dc);
    note("DirectDraw desktop return: PASS");
}

/* ChangeDisplaySettings while DirectDraw is open, then between two
 * opens in the same process. W16RECT supports RGB555 and XRGB8888 but its
 * test HAL still describes an 8-bit heap. W16DISP refuses the mode. */
static void t_gdi_change(void)
{
    halcalls_fn calls = (halcalls_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDHalCalls");
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DWORD available = hal_free(dd);
    int rect_heap = available == 640 * 800;
    t_source_mask(dd, 0x70006);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    IDirectDrawSurface *v = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *s = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    fill(s, NULL, 0x35);
    DDCOLORKEY key = { 0x1c, 0x1c }, read = { 0x55, 0x77 };
    HR(IDirectDrawSurface_SetColorKey(v, DDCKEY_SRCBLT, &key), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &key), DD_OK);
    LONG x = -1, y = -2;
    HR(IDirectDrawSurface_GetOverlayPosition(v, &x, &y), DDERR_NOTAOVERLAYSURFACE);
    CHECK(!x && !y, "position on an offscreen");
    DWORD used = hal_free(dd);
    DEVMODEA dm = { 0 };
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = 16;
    watch_display = dd;
    notified_depth = 0;
    LONG expect = rect_heap ? DISP_CHANGE_SUCCESSFUL : DISP_CHANGE_BADMODE;
    CHECK(ChangeDisplaySettingsA(&dm, CDS_TEST) == expect, "test desktop depth");
    HR(IDirectDrawSurface_IsLost(p), DD_OK);
    HR(IDirectDrawSurface_IsLost(v), DD_OK);
    CHECK(!notified_depth && hal_free(dd) == used, "CDS_TEST changed desktop");
    CHECK(ChangeDisplaySettingsA(&dm, 0) == expect, "set desktop depth");
    if (rect_heap) {
        CHECK(notified_depth == 16 && calls() == (DWORD)-1, "stale mode or HAL in WM_DISPLAYCHANGE");
        t_driver_brushes();
        HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_IsLost(v), DDERR_SURFACELOST);
        x = y = -1;
        HR(IDirectDrawSurface_GetOverlayPosition(v, &x, &y), DDERR_SURFACELOST);
        CHECK(!x && !y, "lost position");
        HR(IDirectDrawSurface_GetColorKey(v, DDCKEY_SRCBLT, &read), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_DESTOVERLAY, &read), DDERR_SURFACELOST);
        CHECK(read.dwColorSpaceLowValue == 0x55 && read.dwColorSpaceHighValue == 0x77, "lost key read");
        HR(IDirectDrawSurface_SetColorKey(v, DDCKEY_SRCBLT, &read), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCBLT, &read), DD_OK);
        CHECK(read.dwColorSpaceLowValue == 0x1c, "system key after GDI change");
        HR(IDirectDrawSurface_Restore(p), DDERR_WRONGMODE);
        HR(IDirectDrawSurface_Restore(v), DDERR_WRONGMODE);
        HR(IDirectDrawSurface_IsLost(s), DD_OK);
        CHECK(px(s, 64, 31, 1) == 0x35, "GDI switch changed system memory");
        IDirectDraw *second = NULL;
        HR(DirectDrawCreate(NULL, &second, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(second, win, DDSCL_NORMAL), DD_OK);
        DDSURFACEDESC mode = { 0 };
        mode.dwSize = sizeof mode;
        HR(IDirectDraw_GetDisplayMode(second, &mode), DD_OK);
        CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 16 && mode.lPitch == 1280 &&
              mode.ddpfPixelFormat.dwGBitMask == 0x3E0, "second object missed RGB555");
        t_source_mask(second, 0x7FFF);
        IDirectDraw_Release(second);
        dm.dmBitsPerPel = 8;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL && notified_depth == 8,
              "restore desktop depth");
        CHECK(hal_free(dd) == available && calls() != (DWORD)-1, "HAL heap after GDI change");
        HR(IDirectDrawSurface_Restore(p), DD_OK);
        HR(IDirectDrawSurface_Restore(v), DD_OK);
        HR(IDirectDrawSurface_GetColorKey(v, DDCKEY_SRCBLT, &read), DD_OK);
        CHECK(read.dwColorSpaceLowValue == 0x1c, "lost surface accepted a new key");
        DWORD before = calls();
        fill(v, NULL, 0x29);
        CHECK(calls() == before + 1 && px(v, 64, 31, 1) == 0x29, "HAL fill after GDI change");
    } else {
        CHECK(!notified_depth && hal_free(dd) == used, "failed change discarded the heap");
        HR(IDirectDrawSurface_IsLost(p), DD_OK);
        HR(IDirectDrawSurface_IsLost(v), DD_OK);
    }
    watch_display = NULL;
    IDirectDrawSurface_Release(p);
    IDirectDrawSurface_Release(v);
    IDirectDrawSurface_Release(s);
    CHECK(hal_free(dd) == available, "heap after desktop change");
    CHECK(IDirectDraw_Release(dd) == 0, "desktop change kept DirectDraw alive");
    if (rect_heap) {
        /* No initialized objects at either switch. Open the HEL first,
         * then require the real heap back in t_hardware_only. */
        dm.dmBitsPerPel = 16;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "16 bpp between opens");
        HR(DirectDrawCreate((GUID *)DDCREATE_EMULATIONONLY, &dd, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        p = mk_primary(dd, 0);
        DDSURFACEDESC desc = { 0 };
        desc.dwSize = sizeof desc;
        HR(IDirectDrawSurface_GetSurfaceDesc(p, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16 && desc.lPitch == 1280 &&
              desc.ddpfPixelFormat.dwGBitMask == 0x3E0 && calls() == (DWORD)-1, "reopened HEL primary");
        IDirectDrawSurface_Release(p);
        dm.dmBitsPerPel = 32;
        CHECK(ChangeDisplaySettingsA(&dm, CDS_TEST) == DISP_CHANGE_SUCCESSFUL, "test 32 bpp desktop");
        HR(IDirectDraw_GetDisplayMode(dd, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16, "CDS_TEST changed RGB555");
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "set 32 bpp desktop");
        HR(IDirectDraw_GetDisplayMode(dd, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16 && desc.lPitch == 1280,
              "emulation-only session changed its reported mode");
        t_source_mask(dd, 0x7FFF);
        p = mk_primary(dd, 0);
        HR(IDirectDrawSurface_GetSurfaceDesc(p, &desc), DD_OK);
        DDPIXELFORMAT *pf = &desc.ddpfPixelFormat;
        CHECK(pf->dwRGBBitCount == 32 && desc.lPitch == 2560 && pf->dwRBitMask == 0xFF0000 &&
              pf->dwGBitMask == 0xFF00 && pf->dwBBitMask == 0xFF && calls() == (DWORD)-1,
              "32 bpp desktop format");
        HDC dc = GetDC(NULL);
        CHECK(dc && GetDeviceCaps(dc, BITSPIXEL) == 32, "32 bpp screen DC");
        CHECK(SetPixel(dc, 639, 479, RGB(0x2B, 0xC4, 0x56)) == RGB(0x2B, 0xC4, 0x56), "32 bpp SetPixel");
        CHECK(px(p, 639, 479, 4) == 0x2BC456, "32 bpp primary last pixel");
        RECT last = { 639, 479, 640, 480 };
        fill(p, &last, 0x1177BB);
        CHECK(GetPixel(dc, 639, 479) == RGB(0x11, 0x77, 0xBB), "32 bpp GetPixel");
        ReleaseDC(NULL, dc);
        IDirectDrawSurface_Release(p);
        CHECK(IDirectDraw_Release(dd) == 0, "reopened HEL reference");
        dm.dmBitsPerPel = 8;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "8 bpp between opens");
        t_desktop_return(available);
    }
    note("GDI desktop change: PASS");
}
