/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

static BYTE dac_read(int i, int c)
{
    BYTE v[3];
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)i), "d"(0x3C7));
    for (int j = 0; j < 3; j++)
        __asm__ volatile("inb %w1, %0" : "=a"(v[j]) : "d"(0x3C9));
    return v[c];
}

/* Observe the stamps the texture cache uses without loading D3DIM. */
static void t_palette_changes(IDirectDraw *dd, IDirectDrawSurface *p, IDirectDrawPalette *pal, PALETTEENTRY *e)
{
    HMODULE lib = GetModuleHandleA("DDRAW.DLL");
    W98RW_DDSURFACELCL lcl = (W98RW_DDSURFACELCL)(void *)GetProcAddress(lib, "W98RW_DDSurfaceLcl");
    W98RW_DDSURFACESTAMP stamp = (W98RW_DDSURFACESTAMP)(void *)GetProcAddress(lib, "W98RW_DDSurfaceStamp");
    CHECK(lcl && stamp, "palette stamp exports");
    LPDDRAWI_DDRAWSURFACE_LCL l = lcl(p);
    DWORD before = stamp(l);
    HR(IDirectDrawPalette_SetEntries(pal, 0, 0, 256, e), DD_OK);
    HR(IDirectDrawPalette_SetEntries(pal, 0, 10, 0, e), DD_OK);
    CHECK(stamp(l) == before, "unchanged palette invalidated a surface");
    IDirectDrawPalette *other = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT, e, &other, NULL), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 0, 256, e), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 10, 1, &e[1]), DD_OK);
    PALETTEENTRY entry;
    HR(IDirectDrawPalette_GetEntries(other, 0, 0, 1, &entry), DD_OK);
    CHECK(entry.peGreen == 0, "reserved black changed");
    HR(IDirectDrawPalette_GetEntries(other, 0, 255, 1, &entry), DD_OK);
    CHECK(entry.peGreen == 255, "reserved white changed");
    CHECK(stamp(l) == before && dac_read(10, 0) == 200 >> 2, "unrelated palette changed the primary");
    IDirectDrawPalette_Release(other);

    BYTE indices[16] = { 0 }, changes[2] = { 17, 89 };
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_4BIT | DDPCAPS_8BITENTRIES, (PALETTEENTRY *)indices, &other, NULL), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 7, 2, (PALETTEENTRY *)changes), DD_OK);
    HR(IDirectDrawPalette_GetEntries(other, 0, 0, 16, (PALETTEENTRY *)indices), DD_OK);
    CHECK(!indices[6] && indices[7] == 17 && indices[8] == 89 && !indices[9], "byte palette entries");
    IDirectDrawPalette_Release(other);

    e[11].peRed = 244;
    e[19].peBlue = 120;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 0, 256, e), DD_OK);
    CHECK(stamp(l) != before && dac_read(11, 0) == 61 && dac_read(19, 2) == 30 && dac_read(10, 0) == 50,
          "sparse palette animation");
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
    HR(IDirectDraw_SetDisplayMode(dd, 320, 200, 8), DD_OK);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    CHECK(dac_read(11, 0) == 61 && dac_read(19, 2) == 30, "restoring the primary lost its palette");

    /* The HEL still applies gamma through the 8-bit palette. */
    IDirectDrawGammaControl *gc = NULL;
    static DDGAMMARAMP ramp;
    HR(IDirectDrawSurface_QueryInterface(p, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &ramp), DD_OK);
    WORD saved = ramp.red[244];
    ramp.red[244] = 0x7800;
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &ramp), DD_OK);
    CHECK(dac_read(11, 0) == 30 && dac_read(19, 2) == 30, "gamma through the palette");
    ramp.red[244] = saved;
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &ramp), DD_OK);
    CHECK(dac_read(11, 0) == 61, "restoring the gamma ramp");
    IDirectDrawGammaControl_Release(gc);

    /* A palette realized in the background takes no place from the
     * DirectDraw palette: SMACKW32 realizes a black one so before a film
     * (StarCraft: Brood War's briefings), as on Windows 98 SE. */
    struct { WORD ver, n; PALETTEENTRY e[256]; } lp = { 0x300, 256, { { 0 } } };
    for (int i = 0; i < 256; i++)
        lp.e[i].peFlags = PC_NOCOLLAPSE;
    HPALETTE black = CreatePalette((LOGPALETTE *)&lp);
    HDC dc = GetDC(GetActiveWindow());
    HPALETTE old = SelectPalette(dc, black, TRUE);
    UINT n = RealizePalette(dc);
    CHECK(n == 0 && dac_read(11, 0) == 61 && dac_read(19, 2) == 30,
          "a background palette over the DirectDraw one: %u entries, DAC %u %u", n, dac_read(11, 0), dac_read(19, 2));
    SelectPalette(dc, old, FALSE);
    ReleaseDC(GetActiveWindow(), dc);
    DeleteObject(black);
}

static void t_palette(IDirectDraw *dd)
{
    PALETTEENTRY e[256], g[256];
    for (int i = 0; i < 256; i++) {
        e[i].peRed = (BYTE)i; e[i].peGreen = (BYTE)(255 - i); e[i].peBlue = (BYTE)(i * 3); e[i].peFlags = 0;
    }
    IDirectDrawPalette *pal = NULL, *p2 = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT, e, &p2, NULL), DD_OK);
    HR(IDirectDrawPalette_GetEntries(p2, 0, 0, 256, g), DD_OK);
    CHECK(g[0].peRed == 0 && g[0].peGreen == 0 && g[255].peBlue == 255 && g[255].peGreen == 255 && g[1].peGreen == 254,
          "palette without ALLOW256: entries 0 and 255");
    IDirectDrawPalette_Release(p2);
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL), DD_OK);
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_4BIT, e, &p2, NULL), DDERR_INVALIDPARAMS);
    IDirectDrawSurface *p = mk_primary(dd, 1);
    HR(IDirectDrawSurface_SetPalette(p, pal), DD_OK);
    CHECK(refs(pal) == 2, "palette references %u", (unsigned)refs(pal));
    /* in exclusive mode the colours reach only the DAC: GDI's system
     * palette keeps what it had, as on Windows 98 SE (PALPROBE) */
    PALETTEENTRY sys0[256], sys1[256];
    HDC sdc = GetDC(NULL);
    UINT nsys = GetSystemPaletteEntries(sdc, 0, 256, sys0);
    e[10].peRed = 200; e[10].peGreen = 100; e[10].peBlue = 40;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 10, 1, &e[10]), DD_OK);
    int same = nsys == 256 && GetSystemPaletteEntries(sdc, 0, 256, sys1) == 256;
    for (int i = 0; same && i < 256; i++)
        same = sys0[i].peRed == sys1[i].peRed && sys0[i].peGreen == sys1[i].peGreen && sys0[i].peBlue == sys1[i].peBlue;
    CHECK(same,
          "an exclusive DirectDraw palette changed GDI's system palette (entry 10 %u %u %u)",
          sys1[10].peRed, sys1[10].peGreen, sys1[10].peBlue);
    ReleaseDC(NULL, sdc);
    if (on_w98rw)
        CHECK(dac_read(10, 0) == 200 >> 2 && dac_read(10, 1) == 100 >> 2 && dac_read(10, 2) == 40 >> 2,
              "DAC entry 10 is %u %u %u", dac_read(10, 0), dac_read(10, 1), dac_read(10, 2));
    if (on_w98rw)
        t_palette_changes(dd, p, pal, e);
    LONG pitch;
    BYTE *b = lock(p, &pitch);
    b[0] = 10;
    b[pitch * 199 + 319] = 11;
    unlock(p);
    CHECK(px(p, 0, 0, 1) == 10 && px(p, 319, 199, 1) == 11, "8 bit primary pixels");
    IDirectDrawSurface *second = NULL;
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HR(IDirectDraw_CreateSurface(dd, &d, &second, NULL), DDERR_PRIMARYSURFACEALREADYEXISTS);
    IDirectDrawSurface_Release(p);
    t_flip(dd, 1);
    CHECK(IDirectDrawPalette_Release(pal) == 0, "palette still referenced");
    /* Dungeon Keeper releases the palette set on its primary once more
     * than it owns, then the primary: the palette has to stay until the
     * primary lets go of it (on Windows 98 the freed memory goes unnoticed) */
    if (on_w98rw) {
        HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL), DD_OK);
        p = mk_primary(dd, 1);
        HR(IDirectDrawSurface_SetPalette(p, pal), DD_OK);
        IDirectDrawPalette_Release(pal);
        CHECK(IDirectDrawPalette_Release(pal) == 0, "palette released once too often");
        IDirectDrawPalette *got = NULL;
        HR(IDirectDrawSurface_GetPalette(p, &got), DD_OK);
        CHECK(got == pal, "the primary keeps its palette");
        IDirectDrawSurface_Release(p);  /* frees the palette; must not crash */
    }
}

/* GDI's colours on the 8-bit desktop, as Windows 98 SE gives them
 * (PALPROBE /D): an RGB colour takes the nearest of the 16 VGA colours and
 * light grey, PALETTEINDEX with the default palette a static colour or
 * black, and a solid RGB brush is dithered with static colours in an 8 by
 * 8 tile. */
static void t_static_colours(void)
{
    static const COLORREF st[20] = { 0x000000, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000,
                                     0xc0c0c0, 0xc0dcc0, 0xf0caa6, 0xf0fbff, 0xa4a0a0, 0x808080, 0x0000ff,
                                     0x00ff00, 0x00ffff, 0xff0000, 0xff00ff, 0xffff00, 0xffffff };
    HDC sdc = GetDC(NULL);
    if (GetDeviceCaps(sdc, BITSPIXEL) != 8) {
        ReleaseDC(NULL, sdc);
        return;
    }
    static const struct { COLORREF c, want; } nc[] = {
        { 0xe829cd, 0xff00ff }, { 0x749d19, 0x808000 }, { 0xa0a0a0, 0xc0c0c0 }, { 0x400000, 0 },
        { 0xc0dcc0, 0xc0dcc0 }, { 0x20a060, 0x008080 }, { PALETTEINDEX(11), 0xa4a0a0 },
        { PALETTEINDEX(100), 0 }, { PALETTEINDEX(7), 0xc0c0c0 }, { 0x02646464, 0x808080 },
    };
    for (int i = 0; i < (int)(sizeof nc / sizeof nc[0]); i++) {
        COLORREF got = GetNearestColor(sdc, nc[i].c);
        CHECK(got == nc[i].want, "GetNearestColor(%06lx) on the 8-bit desktop: %06lx, not %06lx",
              (unsigned long)nc[i].c, (unsigned long)got, (unsigned long)nc[i].want);
    }
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, 16, 16);
    HBITMAP old = SelectObject(mdc, bmp);
    static const struct { COLORREF c; const char *pat; } br[] = {
        { 0xe829cd, "mrmrmrmrrqrrrqrrqrmrqrmrtrrrtrrrmrmrmrmrrrrrrqrrqrmrqrmrtrrrtrrr" },
        { 0x749d19, "gggmgggmmgogogoggmgggmgmsgogsgoggggmgggmogogmgoggmgmgmggsgogsgog" },
        { 0x602020, "aeaeaeaememememeaeaeaeaememememeaeaeaeaememememeaeaeaeaememememe" },
    };
    for (int i = 0; i < (int)(sizeof br / sizeof br[0]); i++) {
        HBRUSH b = CreateSolidBrush(br[i].c);
        RECT r = { 0, 0, 8, 8 };
        FillRect(mdc, &r, b);
        DeleteObject(b);
        int same = 1, at = -1;
        COLORREF px = 0;
        for (int k = 0; k < 64 && same; k++) {
            px = GetPixel(mdc, k & 7, k >> 3);
            same = px == st[br[i].pat[k] - 'a'];
            at = k;
        }
        CHECK(same, "brush %06lx on the 8-bit desktop: pixel %d,%d is %06lx, not %06lx", (unsigned long)br[i].c,
              at & 7, at >> 3, (unsigned long)px, (unsigned long)st[br[i].pat[at] - 'a']);
    }
    /* bitmaps are not dithered: a 24-bit pixel and a colour table entry
     * take a static colour each by their own rule (PALPROBE /B) */
    static const struct { COLORREF c, px24, table; } bm[] = {
        { RGB(0, 0, 64), 0x800000, 0 },             /* a tie: 000080 from 24 bits, black from a table */
        { RGB(0, 128, 255), 0x808000, 0x808000 },
        { RGB(192, 224, 255), 0xffffff, 0xf0caa6 },
        { RGB(64, 160, 224), 0xffff00, 0xf0caa6 },
    };
    for (int i = 0; i < (int)(sizeof bm / sizeof bm[0]); i++) {
        struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
        memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = 1;
        bi.h.biHeight = 1;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 24;
        BYTE px[4] = { GetBValue(bm[i].c), GetGValue(bm[i].c), GetRValue(bm[i].c), 0 };
        StretchDIBits(mdc, 0, 0, 1, 1, 0, 0, 1, 1, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
        COLORREF got = GetPixel(mdc, 0, 0);
        CHECK(got == bm[i].px24, "24-bit pixel %06lx on the 8-bit desktop: %06lx, not %06lx", (unsigned long)bm[i].c,
              (unsigned long)got, (unsigned long)bm[i].px24);
        bi.h.biBitCount = 8;
        bi.h.biClrUsed = 1;
        bi.c[0].rgbRed = GetRValue(bm[i].c); bi.c[0].rgbGreen = GetGValue(bm[i].c); bi.c[0].rgbBlue = GetBValue(bm[i].c);
        BYTE zero[4] = { 0 };
        StretchDIBits(mdc, 0, 0, 1, 1, 0, 0, 1, 1, zero, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
        got = GetPixel(mdc, 0, 0);
        CHECK(got == bm[i].table, "colour table %06lx on the 8-bit desktop: %06lx, not %06lx", (unsigned long)bm[i].c,
              (unsigned long)got, (unsigned long)bm[i].table);
    }
    SelectObject(mdc, old);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
}

/* A palette on the primary of a program in normal mode on an 8-bit
 * desktop puts its entries 0-235 into GDI's system palette at 10-245:
 * the 20 static colours stay, as on Windows 98 SE (PALPROBE). */
static void t_normal_palette(IDirectDraw *dd)
{
    HDC sdc = GetDC(NULL);
    PALETTEENTRY sys0[256], sys1[256], e[256];
    if (GetDeviceCaps(sdc, BITSPIXEL) != 8 || GetSystemPaletteEntries(sdc, 0, 256, sys0) != 256) {
        ReleaseDC(NULL, sdc);
        return;
    }
    for (int i = 0; i < 256; i++) {
        e[i].peRed = (BYTE)i; e[i].peGreen = (BYTE)(255 - i); e[i].peBlue = 7; e[i].peFlags = 0;
    }
    IDirectDrawPalette *pal = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL), DD_OK);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    HR(IDirectDrawSurface_SetPalette(p, pal), DD_OK);
    HR(IDirectDrawPalette_SetEntries(pal, 0, 0, 256, e), DD_OK);
    CHECK(GetSystemPaletteEntries(sdc, 0, 256, sys1) == 256, "system palette");
    int statics = 1, colours = 1;
    for (int i = 0; i < 256; i++) {
        const PALETTEENTRY *want = i < 10 || i > 245 ? &sys0[i] : &e[i - 10];
        if (sys1[i].peRed != want->peRed || sys1[i].peGreen != want->peGreen || sys1[i].peBlue != want->peBlue)
            *(i < 10 || i > 245 ? &statics : &colours) = 0;
    }
    CHECK(statics, "a DirectDraw palette in normal mode changed the static colours (0: %u %u %u)",
          sys1[0].peRed, sys1[0].peGreen, sys1[0].peBlue);
    CHECK(colours, "a DirectDraw palette in normal mode: entry 100 is %u %u %u",
          sys1[100].peRed, sys1[100].peGreen, sys1[100].peBlue);
    IDirectDrawSurface_Release(p);
    IDirectDrawPalette_Release(pal);
    ReleaseDC(NULL, sdc);
}

/* An exclusive program in an 8-bit mode that draws with GDI and has no
 * DirectDraw palette on a primary (MechWarrior 2's menus at 640x480x8,
 * even when the desktop already is 640x480x8) realizes its logical
 * palette: the colours reach the system palette and the DAC, as on
 * Windows 98. */
static void t_gdi_palette8(void)
{
    struct { WORD ver, n; PALETTEENTRY e[2]; } lp = { 0x300, 2, { { 12, 200, 36, PC_NOCOLLAPSE }, { 240, 64, 8, PC_NOCOLLAPSE } } };
    HPALETTE hp = CreatePalette((LOGPALETTE *)&lp);
    HDC dc = GetDC(win);
    HPALETTE old = SelectPalette(dc, hp, FALSE);
    UINT mapped = RealizePalette(dc);
    CHECK(mapped == 2, "RealizePalette in DirectDraw's 8-bit mode: %u", mapped);
    PALETTEENTRY sys[256];
    UINT got = GetSystemPaletteEntries(dc, 0, 256, sys);
    int at = -1;
    for (UINT i = 0; i < got && at < 0; i++)
        if (sys[i].peRed == 12 && sys[i].peGreen == 200 && sys[i].peBlue == 36)
            at = (int)i;
    CHECK(at >= 0, "realized colour not in the system palette (%u entries)", got);
    if (on_w98rw && at >= 0)
        CHECK(dac_read(at, 0) == 12 >> 2 && dac_read(at, 1) == 200 >> 2 && dac_read(at, 2) == 36 >> 2,
              "DAC entry %d is %u %u %u, not the realized colour", at, dac_read(at, 0), dac_read(at, 1),
              dac_read(at, 2));
    /* every entry of a full logical palette counts, as on Windows 98 SE */
    static struct { WORD ver, n; PALETTEENTRY e[256]; } full = { 0x300, 256, { { 0 } } };
    for (int i = 0; i < 256; i++) {
        full.e[i].peRed = (BYTE)i; full.e[i].peGreen = (BYTE)(i ^ 0x55); full.e[i].peBlue = (BYTE)(255 - i);
    }
    HPALETTE hf = CreatePalette((LOGPALETTE *)&full);
    SelectPalette(dc, hf, FALSE);
    mapped = RealizePalette(dc);
    CHECK(mapped == 256, "RealizePalette of 256 colours: %u", mapped);
    got = GetSystemPaletteEntries(dc, 0, 256, sys);
    CHECK(got == 256 && sys[0].peRed == 0 && sys[0].peGreen == 0 && sys[255].peRed == 255 && sys[255].peBlue == 255,
          "the static colours changed: %u %u %u / %u %u %u", sys[0].peRed, sys[0].peGreen, sys[0].peBlue,
          sys[255].peRed, sys[255].peGreen, sys[255].peBlue);
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    ReleaseDC(win, dc);
    DeleteObject(hp);
    DeleteObject(hf);
}

static void t_32(IDirectDraw *dd)
{
    IDirectDrawSurface *a = mk_surface(dd, 16, 16, 32, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 16, 16, 32, DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    DWORD *p = (DWORD *)lock(a, &pitch);
    for (int i = 0; i < 16; i++)
        p[i] = i & 1 ? 0xFF00FF00u : 0x12345678u;   /* green with junk in the X byte, and colour */
    unlock(a);
    DDCOLORKEY k = { 0x00FF00, 0x00FF00 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 0x111111);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(px(b, 1, 0, 4) == 0x111111 && px(b, 2, 0, 4) == 0x12345678u, "32 bit key ignores the X byte");
    if (on_w98rw) {
        DDCOLORKEY range = { 0xAA00FEFFu, 0xAA00FF01u };
        HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &range), DD_OK);
        fill(b, NULL, 0x222222);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 1, 0, 4) == 0x222222 && px(b, 2, 0, 4) == 0x12345678u, "32 bit range ignores X");
    }
    HDC dc;
    HR(IDirectDrawSurface_GetDC(b, &dc), DD_OK);
    SetPixel(dc, 5, 5, RGB(255, 0, 0));
    HR(IDirectDrawSurface_ReleaseDC(b, dc), DD_OK);
    CHECK((px(b, 5, 5, 4) & 0xFFFFFF) == 0xFF0000, "GetDC 32 bit red is %x", (unsigned)px(b, 5, 5, 4));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

static int mx_n, mx_360, mx_wh[8][2];
static HRESULT WINAPI modex_cb(DDSURFACEDESC *d, void *ctx __attribute__((unused)))
{
    int w = (int)d->dwWidth, h = (int)d->dwHeight;
    if (d->ddpfPixelFormat.dwRGBBitCount == 8 && (w == 320 || w == 360) && (h == 240 || h == 400 || h == 480)) {
        if (w == 360 && h == 240)
            mx_360 = 1;
        if (mx_n < 8) {
            mx_wh[mx_n][0] = w;
            mx_wh[mx_n++][1] = h;
        }
    }
    return DDENUMRET_OK;
}

static BYTE plane_read(int x, int y, int w)
{
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)4), "d"(0x3CE));
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)(x & 3)), "d"(0x3CF));
    return ((volatile BYTE *)0xA0000)[y * (w / 4) + x / 4];
}

static void t_modex1(IDirectDraw *dd, int w, int h)
{
    HR(IDirectDraw_SetDisplayMode(dd, (DWORD)w, (DWORD)h, 8), DD_OK);
    CHECK(GetSystemMetrics(SM_CXSCREEN) == w, "screen width %d in %dx%d", GetSystemMetrics(SM_CXSCREEN), w, h);
    IDirectDrawSurface *f = mk_primary(dd, 1), *b = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(f, &d), DD_OK);
    int modex = on_w98rw && (d.ddsCaps.dwCaps & DDSCAPS_MODEX);
    note("%dx%dx8 %s", w, h, d.ddsCaps.dwCaps & DDSCAPS_MODEX ? "Mode X" : "linear");
    LONG pitch;
    BYTE *p = lock(f, &pitch);
    CHECK(pitch >= w, "pitch %d", (int)pitch);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            p[y * pitch + x] = (BYTE)(x + y * 3);
    unlock(f);
    if (modex) {
        int ok = 1;
        for (int i = 0; i < 64 && ok; i++) {
            int x = (i * 37) % w, y = (i * 53) % h;
            ok = plane_read(x, y, w) == (BYTE)(x + y * 3);
        }
        CHECK(ok, "Mode X planes do not match the locked copy");
        RECT part = { 7, 9, 12, 11 };
        HR(IDirectDrawSurface_Lock(f, &part, &d, DDLOCK_WRITEONLY | DDLOCK_WAIT, NULL), DD_OK);
        BYTE *q = d.lpSurface;
        q[0] = 101;
        q[d.lPitch + 4] = 102;
        HR(IDirectDrawSurface_Unlock(f, q), DD_OK);
        CHECK(plane_read(7, 9, w) == 101 && plane_read(11, 10, w) == 102 && plane_read(12, 10, w) == 42,
              "Mode X partial unlock");
    }
    fill(b, NULL, 7);
    RECT r = { 10, 10, 30, 20 };
    fill(b, &r, 9);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, 1) == 7 && px(f, 12, 12, 1) == 9, "Mode X flip shows %u %u",
          (unsigned)px(f, 5, 5, 1), (unsigned)px(f, 12, 12, 1));
    if (modex)
        CHECK(plane_read(5, 5, w) == 7 && plane_read(13, 12, w) == 9 && plane_read(w - 1, h - 1, w) == 7,
              "Mode X planes after the flip: %u %u", plane_read(5, 5, w), plane_read(13, 12, w));
    fill(f, &r, 11);
    if (modex)
        CHECK(plane_read(10, 10, w) == 11 && plane_read(29, 19, w) == 11 && plane_read(30, 19, w) == 7,
              "Mode X Blt on the primary");
    HDC dc;
    HR(IDirectDrawSurface_GetDC(f, &dc), DD_OK);
    SetPixel(dc, 2, 2, PALETTEINDEX(0));
    HR(IDirectDrawSurface_ReleaseDC(f, dc), DD_OK);
    if (modex)
        CHECK(plane_read(2, 2, w) == px(f, 2, 2, 1), "Mode X GetDC");
    IDirectDrawSurface_Release(b);
    CHECK(IDirectDrawSurface_Release(f) == 0, "Mode X front buffer still referenced");
}

/* Mode X: the unchained VGA modes. A program sees them only with
 * DDSCL_ALLOWMODEX; the primary is a linear copy that Unlock shows. */
static void t_modex(IDirectDraw *dd)
{
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, NULL, modex_cb), DD_OK);
    if (!mx_360)        /* a Mode X mode is not there without DDSCL_ALLOWMODEX */
        HR(IDirectDraw_SetDisplayMode(dd, 360, 240, 8), DDERR_INVALIDMODE);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX), DD_OK);
    mx_n = 0;
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, NULL, modex_cb), DD_OK);
    for (int i = 0; i < mx_n; i++)
        t_modex1(dd, mx_wh[i][0], mx_wh[i][1]);
    note(mx_n ? "Mode X checks done" : "no Mode X modes");
}
