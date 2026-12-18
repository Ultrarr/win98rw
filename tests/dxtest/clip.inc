/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* Explicit clip lists may contain more rectangles than fit in a small
 * stack buffer. Use separated columns to make dropped and extra writes
 * visible, including a change beyond the first 64 rectangles. */
static void t_clip_list(IDirectDraw *dd)
{
    enum { COUNT = 70 };
    struct { RGNDATAHEADER h; RECT r[COUNT]; } in, out;
    memset(&in, 0, sizeof in);
    in.h.dwSize = sizeof in.h;
    in.h.iType = RDH_RECTANGLES;
    in.h.nCount = COUNT;
    in.h.nRgnSize = sizeof in.r;
    in.h.rcBound = (RECT){ 0, 0, 139, 2 };
    for (int i = 0; i < COUNT; i++)
        in.r[i] = (RECT){ 2*i, 0, 2*i + 1, 2 };
    IDirectDrawClipper *c = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &c, NULL), DD_OK);
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    DWORD size = 0;
    HR(IDirectDrawClipper_GetClipList(c, NULL, NULL, &size), DD_OK);
    CHECK(size == sizeof out, "long clip list size %u", (unsigned)size);
    size = sizeof out - 1;
    HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&out, &size), DDERR_REGIONTOOSMALL);
    CHECK(size == sizeof out, "required clip list size %u", (unsigned)size);
    HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&out, &size), DD_OK);
    CHECK(out.h.nCount == COUNT && out.h.rcBound.right == 139 && out.r[69].left == 138, "clip list tail");
    /* Windows 98 SE always answers TRUE (WCLPROBE) */
    WINBOOL changed = FALSE;
    HR(IDirectDrawClipper_IsClipListChanged(c, &changed), DD_OK);
    CHECK(changed, "fresh clip list not reported as changed");
    in.r[69].bottom = 1;
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    changed = FALSE;
    HR(IDirectDrawClipper_IsClipListChanged(c, &changed), DD_OK);
    CHECK(changed, "change at the end of the clip list missed");
    /* With a rectangle SE writes only the pieces inside it, keeps the
     * whole list's bounds and leaves *size alone. */
    RECT tail = { 126, 1, 140, 2 };
    size = sizeof out + 4;
    HR(IDirectDrawClipper_GetClipList(c, &tail, (RGNDATA *)&out, &size), DD_OK);
    CHECK(out.h.nCount == 6 && out.r[0].left == 126 && out.h.rcBound.left == 0 && out.h.rcBound.right == 139 &&
          size == sizeof out + 4, "filtered clip tail");

    IDirectDrawSurface *dst = mk_surface(dd, 140, 2, 8, DDSCAPS_SYSTEMMEMORY);
    fill(dst, NULL, 1);
    HR(IDirectDrawSurface_SetClipper(dst, c), DD_OK);
    fill(dst, NULL, 9);
    CHECK(px(dst, 0, 0, 1) == 9 && px(dst, 138, 0, 1) == 9 && px(dst, 138, 1, 1) == 1 &&
          px(dst, 137, 0, 1) == 1, "long clipped fill");
    /* Each visible strip is one pixel wide. */
    IDirectDrawSurface *src = mk_surface(dd, 70, 1, 8, DDSCAPS_SYSTEMMEMORY);
    BYTE *pixels = lock(src, NULL);
    for (int x = 0; x < 70; x++)
        pixels[x] = (BYTE)(10 + x);
    unlock(src);
    HR(IDirectDrawSurface_BltFast(dst, 0, 0, src, NULL, DDBLTFAST_WAIT), DDERR_BLTFASTCANTCLIP);
    CHECK(px(dst, 1, 0, 1) == 1, "BltFast wrote outside the clip list");
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 10 && px(dst, 68, 1, 1) == 44 && px(dst, 138, 0, 1) == 79 &&
          px(dst, 137, 0, 1) == 1, "one-pixel clips of a stretch");
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
    RECT shifted = { -2, 0, 138, 2 };
    HR(IDirectDrawSurface_Blt(dst, &shifted, src, NULL, DDBLT_WAIT | DDBLT_DDFX, &fx), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 78 && px(dst, 136, 0, 1) == 10 && px(dst, 138, 0, 1) == 79,
          "mirror axis moved with the clip");
    RECT wide = { -2147483647, 1, 2147483647, 2 };
    HR(IDirectDrawSurface_Blt(dst, &wide, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 0, 1, 1) == 45 && px(dst, 136, 1, 1) == 45 && px(dst, 137, 1, 1) == 1,
          "clipped stretch of a large destination");
    IDirectDrawSurface_Release(src);

    /* A write to column 2 must not change the input for column 4. */
    RECT from = { 0, 0, 138, 1 }, to = { 2, 0, 140, 1 };
    HR(IDirectDrawSurface_Blt(dst, &to, dst, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 2, 0, 1) == 78 && px(dst, 4, 0, 1) == 77, "overlapping clip pieces");
    /* Both edges round to the same source coordinate. At the right
     * edge it would be one past the last valid pixel. */
    in.h.nCount = 2;
    in.h.nRgnSize = 2 * sizeof(RECT);
    in.h.rcBound = (RECT){ 1, 0, 8, 1 };
    in.r[0] = (RECT){ 1, 0, 2, 1 };
    in.r[1] = (RECT){ 7, 0, 8, 1 };
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    src = mk_surface(dd, 4, 1, 8, DDSCAPS_SYSTEMMEMORY);
    pixels = lock(src, NULL);
    memcpy(pixels, "ABCD", 4);
    unlock(src);
    to = (RECT){ 0, 0, 8, 1 };
    HR(IDirectDrawSurface_Blt(dst, &to, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 1, 0, 1) == 'B' && px(dst, 7, 0, 1) == 'D', "rounded clip edges");
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(dst);
    IDirectDrawClipper_Release(c);
}

/* the desktop's primary in a window, with a clipper */
static COLORREF window_pixel(int x, int y)
{
    HDC dc = GetDC(win);
    COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(win, dc);
    return c;
}

/* The destination is a 32x32 square at client (10,10). */
static void t_window_formats(IDirectDraw *dd, IDirectDrawSurface *primary, RECT *dr)
{
    IDirectDrawSurface *indexed = mk_surface(dd, 7, 6, 8, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *rgb = mk_surface(dd, 4, 4, 16, DDSCAPS_SYSTEMMEMORY);
    PALETTEENTRY entries[256];
    memset(entries, 0, sizeof entries);
    entries[7].peRed = 255;
    entries[9].peBlue = 255;
    IDirectDrawPalette *pal = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, NULL), DD_OK);
    HR(IDirectDrawSurface_SetPalette(indexed, pal), DD_OK);
    RECT src = { 1, 1, 5, 5 }, top = { 1, 1, 5, 3 };
    fill(indexed, NULL, 9);
    fill(indexed, &top, 7);
    HR(IDirectDrawSurface_Blt(rgb, NULL, indexed, &src, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    HR(IDirectDrawSurface_Blt(primary, dr, indexed, &src, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(12, 12) == RGB(255, 0, 0) && window_pixel(20, 36) == RGB(0, 0, 255),
          "windowed indexed stretch");
    entries[7].peRed = 0;
    entries[7].peGreen = 255;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 7, 1, entries + 7), DD_OK);
    HR(IDirectDrawSurface_Blt(primary, dr, indexed, &src, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(12, 12) == RGB(0, 255, 0), "stale window palette");
    IDirectDrawSurface_Release(indexed);
    IDirectDrawPalette_Release(pal);

    /* A caller-owned buffer with extra padding cannot be a plain DIB. */
    IDirectDrawSurface4 *rgb4 = NULL;
    HR(IDirectDrawSurface_QueryInterface(rgb, &IID_IDirectDrawSurface4, (void **)&rgb4), DD_OK);
    WORD pixels[4][8];
    memset(pixels, 0, sizeof pixels);
    pixels[3][2] = 0xF800;
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_LPSURFACE | DDSD_PITCH;
    d.lpSurface = pixels;
    d.lPitch = sizeof pixels[0];
    HR(IDirectDrawSurface4_SetSurfaceDesc(rgb4, &d, 0), DD_OK);
    /* Win98 SE (LOCKPROBE): the descriptor never reports the caller's
     * memory; GetSurfaceDesc gives NULL, Lock the address without the flag */
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface4_GetSurfaceDesc(rgb4, &d), DD_OK);
    CHECK(!d.lpSurface && !(d.dwFlags & DDSD_LPSURFACE) && d.lPitch == sizeof pixels[0],
          "caller's memory descriptor %lx", d.dwFlags);
    HR(IDirectDrawSurface4_Lock(rgb4, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    CHECK(d.lpSurface == (void *)pixels && !(d.dwFlags & DDSD_LPSURFACE), "caller's memory lock %lx", d.dwFlags);
    HR(IDirectDrawSurface4_Unlock(rgb4, NULL), DD_OK);
    HR(IDirectDrawSurface_Blt(primary, dr, rgb, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(29, 37) == RGB(255, 0, 0) && window_pixel(29, 29) == 0, "windowed padded RGB565");
    IDirectDrawSurface4_Release(rgb4);
    IDirectDrawSurface_Release(rgb);
}

static void t_system_pitch(IDirectDraw *dd)
{
    for (int bytes = 1; bytes <= 4; bytes *= 2) {
        IDirectDrawSurface *s = mk_surface(dd, 65, 32, bytes * 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
        LONG pitch;
        lock(s, &pitch);
        unlock(s);
        CHECK(pitch == 64 * bytes + 8, "system memory pitch %d for %d bits", (int)pitch, bytes * 8);
        IDirectDrawSurface_Release(s);
    }
}

/* GetCaps reports the palette formats supported by the HEL separately
 * from the primary device's palette. Try each small indexed palette. */
static void t_hel_palettes(IDirectDraw *dd)
{
    static const DWORD sizes[] = { sizeof(DDCAPS_DX3), sizeof(DDCAPS_DX5), sizeof(DDCAPS_DX7) };
    const DWORD formats = DDPCAPS_1BIT | DDPCAPS_2BIT | DDPCAPS_4BIT | DDPCAPS_8BIT |
                          DDPCAPS_ALLOW256 | DDPCAPS_8BITENTRIES;
    for (int i = 0; i < 3; i++) {
        DDCAPS hw = { 0 }, hel = { 0 };
        hw.dwSize = hel.dwSize = sizes[i];
        HR(IDirectDraw_GetCaps(dd, &hw, &hel), DD_OK);
        CHECK(hel.dwPalCaps == formats, "HEL palette caps %x at size %u",
              (unsigned)hel.dwPalCaps, (unsigned)sizes[i]);
        hel.dwPalCaps = 0;
        HR(IDirectDraw_GetCaps(dd, NULL, &hel), DD_OK);
        CHECK(hel.dwPalCaps == formats, "standalone HEL palette caps %x", (unsigned)hel.dwPalCaps);
    }
    static const struct { DWORD flag, count; } palettes[] = {
        { DDPCAPS_1BIT, 2 }, { DDPCAPS_2BIT, 4 }, { DDPCAPS_4BIT, 16 }
    };
    for (int i = 0; i < 3; i++) {
        DWORD n = palettes[i].count;
        for (int indexed = 0; indexed < 2; indexed++) {
            PALETTEENTRY in[16] = { 0 }, out[16] = { 0 };
            DWORD flags = palettes[i].flag | (indexed ? DDPCAPS_8BITENTRIES : 0);
            for (DWORD j = 0; j < n; j++)
                if (indexed)
                    ((BYTE *)in)[j] = (BYTE)(31 + j);
                else
                    in[j].peGreen = (BYTE)(33 + j);
            IDirectDrawPalette *p = NULL;
            HR(IDirectDraw_CreatePalette(dd, flags, in, &p, NULL), DD_OK);
            if (!p)
                continue;
            HR(IDirectDrawPalette_GetEntries(p, 0, 0, n, out), DD_OK);
            for (DWORD j = 0; j < n; j++)
                CHECK(indexed ? ((BYTE *)out)[j] == 31 + j : out[j].peGreen == 33 + j,
                      "palette format %x entry %u", (unsigned)flags, (unsigned)j);
            IDirectDrawPalette_Release(p);
        }
    }
}

static int t_windowed(IDirectDraw *dd)
{
    IDirectDrawSurface *p = mk_primary(dd, 0);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(p, &d), DD_OK);
    CHECK((int)d.dwWidth == GetSystemMetrics(SM_CXSCREEN), "primary width %u", (unsigned)d.dwWidth);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE, "primary caps %x", (unsigned)d.ddsCaps.dwCaps);
    IDirectDrawClipper *c = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &c, NULL), DD_OK);
    HR(IDirectDrawClipper_SetHWnd(c, 0, win), DD_OK);
    HR(IDirectDrawSurface_SetClipper(p, c), DD_OK);
    /* programs that keep a copy of the clip list (Parkan's NGI32) ask
     * IsClipListChanged each frame and copy only into the listed rects */
    {
        WINBOOL ch = FALSE;
        DWORD sz = 0;
        struct { RGNDATAHEADER h; RECT r[16]; } rg;
        HR(IDirectDrawClipper_GetClipList(c, NULL, NULL, &sz), DD_OK);
        sz = sizeof rg;
        HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&rg, &sz), DD_OK);
        CHECK(rg.h.nCount == 1, "clip list of the window: %u rects", (unsigned)rg.h.nCount);
        /* Windows 98 SE answers TRUE even right after GetClipList */
        HR(IDirectDrawClipper_IsClipListChanged(c, &ch), DD_OK);
        CHECK(ch, "clip list not reported as changed after GetClipList");
        /* A window above ours: the list leaves it out, and neither a
         * colour fill nor a copy through the clipper draws on it. */
        POINT co = { 0, 0 };
        ClientToScreen(win, &co);
        HWND cover = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, co.x + 20, co.y + 20, 16, 16,
                                     NULL, NULL, NULL, NULL);
        pump();
        sz = sizeof rg;
        HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&rg, &sz), DD_OK);
        CHECK(rg.h.nCount == 4 && rg.r[1].top == co.y + 20 && rg.r[1].right == co.x + 20 &&
              rg.r[2].left == co.x + 36, "clip list around a covering window: %u rects", (unsigned)rg.h.nCount);
        HDC sdc = GetDC(NULL);
        COLORREF under = GetPixel(sdc, co.x + 28, co.y + 28);
        DDBLTFX cfx;
        memset(&cfx, 0, sizeof cfx);
        cfx.dwSize = sizeof cfx;
        cfx.dwFillColor = 1;
        RECT cr = { co.x, co.y, co.x + 60, co.y + 60 };
        HR(IDirectDrawSurface_Blt(p, &cr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &cfx), DD_OK);
        CHECK(GetPixel(sdc, co.x + 28, co.y + 28) == under, "colour fill drew on the covering window");
        CHECK(GetPixel(sdc, co.x + 5, co.y + 5) != under, "colour fill missed the window");
        ReleaseDC(NULL, sdc);
        DestroyWindow(cover);
        pump();
        IDirectDrawClipper_SetHWnd(c, 0, NULL);
        HR(IDirectDrawSurface_Blt(p, &cr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &cfx), DDERR_NOCLIPLIST);
        IDirectDrawClipper_SetHWnd(c, 0, win);
        InvalidateRect(win, NULL, TRUE);
        UpdateWindow(win);
    }
    int bpp = (int)d.ddpfPixelFormat.dwRGBBitCount;
    IDirectDrawSurface *s = mk_surface(dd, 32, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HDC dc;
    HR(IDirectDrawSurface_GetDC(s, &dc), DD_OK);
    RECT all = { 0, 0, 32, 32 };
    HBRUSH br = CreateSolidBrush(RGB(0, 0, 255));
    FillRect(dc, &all, br);
    DeleteObject(br);
    HR(IDirectDrawSurface_ReleaseDC(s, dc), DD_OK);
    POINT o = { 10, 10 };
    ClientToScreen(win, &o);
    RECT dr = { o.x, o.y, o.x + 32, o.y + 32 };
    HR(IDirectDrawSurface_Blt(p, &dr, s, NULL, DDBLT_WAIT, NULL), DD_OK);
    COLORREF got = window_pixel(20, 20);
    CHECK(got == RGB(0, 0, 255), "windowed Blt: pixel %x (%d bits)", (unsigned)got, bpp);
    IDirectDrawSurface_Release(s);
    if (on_w98rw)
        t_window_formats(dd, p, &dr);
    IDirectDrawSurface_Release(p);
    CHECK(IDirectDrawClipper_Release(c) == 0, "clipper still referenced");
    return bpp;
}
