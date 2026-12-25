/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* copies, fills and keyed copies into video memory in the mode's own
 * format (the SSE blitters on a Pentium III), with odd starts and tails */
static void t_vram(IDirectDraw *dd, int bytes)
{
    enum { W = 200, H = 4 };
    IDirectDrawSurface *a = mk_surface(dd, W, H, 0, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, W, H, 0, DDSCAPS_VIDEOMEMORY);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &d), DD_OK);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY, "not in video memory");
    DWORD keyv = 0x33, fillv = 0x11;
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            DWORD v = x % 3 == 1 ? keyv : (DWORD)(x + y * 7 + 0x40) & 0xFF;
            BYTE *q = p + y * pitch + x * bytes;
            if (bytes == 1) *q = (BYTE)v; else if (bytes == 2) *(WORD *)q = (WORD)v; else *(DWORD *)q = v;
        }
    unlock(a);
    DDCOLORKEY k = { keyv, keyv };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, fillv);
    RECT sr = { 0, 0, W - 3, H };
    HR(IDirectDrawSurface_BltFast(b, 3, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    int bad = -1;
    for (int y = 0; y < H && bad < 0; y++)
        for (int x = 0; x < W && bad < 0; x++) {
            int sx = x - 3;
            DWORD want = sx < 0 || sx % 3 == 1 ? fillv : (DWORD)(sx + y * 7 + 0x40) & 0xFF;
            if (px(b, x, y, bytes) != want)
                bad = y * W + x;
        }
    CHECK(bad < 0, "keyed copy into video memory, %d bytes a pixel: pixel %d", bytes, bad);
    /* 64 pixels wide (whole 32-byte blocks): rows kept, transparent, and
     * mixed runs of 8 pixels */
#define T_VRAM_KEY(x, y) ((y) == 1 || ((y) >= 2 && ((x) / 8 + (y)) % 4 == 1) || \
                          ((y) >= 2 && ((x) / 8 + (y)) % 4 == 2 && (x) % 3 == 1))
    p = lock(a, &pitch);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < 64; x++) {
            DWORD v = T_VRAM_KEY(x, y) ? keyv : (DWORD)(x + y * 5 + 0x40) & 0xFF;
            BYTE *q = p + y * pitch + x * bytes;
            if (bytes == 1) *q = (BYTE)v; else if (bytes == 2) *(WORD *)q = (WORD)v; else *(DWORD *)q = v;
        }
    unlock(a);
    fill(b, NULL, fillv);
    RECT sr64 = { 0, 0, 64, H };
    HR(IDirectDrawSurface_BltFast(b, 5, 0, a, &sr64, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    for (int y = 0; y < H && bad < 0; y++)
        for (int x = 0; x < 72 && bad < 0; x++) {
            int sx = x - 5;
            DWORD want = sx < 0 || sx >= 64 || T_VRAM_KEY(sx, y) ? fillv : (DWORD)(sx + y * 5 + 0x40) & 0xFF;
            if (px(b, x, y, bytes) != want)
                bad = y * W + x;
        }
    CHECK(bad < 0, "keyed blocks into video memory, %d bytes a pixel: pixel %d", bytes, bad);
    HR(IDirectDrawSurface_BltFast(b, 1, 0, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 0, 2, bytes) == fillv && px(b, 2, 2, bytes) == keyv && px(b, W - 4, 3, bytes) == (DWORD)((W - 5 + 21 + 0x40) & 0xFF),
          "copy into video memory, %d bytes a pixel", bytes);
    RECT fr = { 5, 1, W - 1, 3 };
    fill(b, &fr, 0x22);
    CHECK(px(b, 4, 1, bytes) != 0x22 && px(b, 5, 1, bytes) == 0x22 && px(b, W - 2, 2, bytes) == 0x22 && px(b, W - 1, 2, bytes) != 0x22,
          "fill in video memory, %d bytes a pixel", bytes);
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

/* The video memory heap as Windows 98 SE keeps it (VMPROBE on Cirrus):
 * as many surfaces as fit, best fit into the holes, every byte back on
 * release, and Restore only in the display mode a surface was made in. */
static DWORD heap_free(IDirectDraw *dd)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    return hw.dwVidMemFree;
}

static void t_vram_heap(IDirectDraw *dd)
{
    enum { MAXN = 4096, SLOT = 256 * 64 };
    IDirectDrawSurface **s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAXN * sizeof *s);
    BYTE **at = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAXN * sizeof *at);
    CHECK(s && at, "heap test memory");
    if (!s || !at)
        return;
    DWORD free0 = heap_free(dd), n = 0;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 256;
    d.dwHeight = 64;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    HRESULT hr;
    while (n < MAXN && (hr = IDirectDraw_CreateSurface(dd, &d, &s[n], NULL)) == DD_OK) {
        LONG pitch;
        at[n] = lock(s[n], &pitch);
        unlock(s[n]);
        n++;
    }
    CHECK(n > 64 && n < MAXN && hr == DDERR_OUTOFVIDEOMEMORY && heap_free(dd) < SLOT,
          "filled video memory with %u surfaces, then %x, %u bytes left", (unsigned)n, (unsigned)hr,
          (unsigned)heap_free(dd));
    int packed = 1;
    for (DWORD i = 1; i < n; i++)
        packed &= at[i] == at[i - 1] + SLOT;
    CHECK(packed, "surfaces placed one after another");
    DWORD left = heap_free(dd), holes = 0;
    for (DWORD i = 1; i < n; i += 2, holes++) {
        IDirectDrawSurface_Release(s[i]);
        s[i] = NULL;
    }
    CHECK(heap_free(dd) == left + holes * SLOT, "released holes");
    IDirectDrawSurface *x = NULL;
    d.dwWidth = 512;                     /* two holes apart are not one block */
    HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DDERR_OUTOFVIDEOMEMORY);
    if (n >= 8) {
        IDirectDrawSurface_Release(s[0]);
        IDirectDrawSurface_Release(s[2]);
        s[0] = s[2] = NULL;              /* four slots in one block at the start */
        d.dwWidth = 256;
        HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DD_OK);
        LONG pitch;
        BYTE *p = lock(x, &pitch);
        unlock(x);
        CHECK(p == at[5], "best fit: the hole of surface 5, not the first block (%d slots)",
              (int)((p - at[0]) / SLOT));
        IDirectDrawSurface_Release(x);
        d.dwWidth = 1024;
        HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DD_OK);
        p = lock(x, &pitch);
        unlock(x);
        CHECK(p == at[0], "joined holes");
        IDirectDrawSurface_Release(x);
    }
    for (DWORD i = 0; i < n; i++)
        if (s[i])
            IDirectDrawSurface_Release(s[i]);
    CHECK(heap_free(dd) == free0, "every byte back: %u of %u", (unsigned)heap_free(dd), (unsigned)free0);
    /* odd sizes take whole 4-byte rows, nothing more */
    IDirectDrawSurface *a = mk_surface(dd, 33, 7, 8, DDSCAPS_VIDEOMEMORY);
    CHECK(heap_free(dd) == free0 - 36 * 7, "33x7 costs %u", (unsigned)(free0 - heap_free(dd)));
    IDirectDrawSurface_Release(a);

    /* of two holes of one size the one that has been free longer, not the
     * lower one; a hole larger by less than 16 bytes goes as a whole */
    IDirectDrawSurface *row[5];
    BYTE *place[5];
    LONG pitch;
    for (int i = 0; i < 5; i++) {
        row[i] = mk_surface(dd, 256, 1, 8, DDSCAPS_VIDEOMEMORY);
        place[i] = lock(row[i], &pitch);
        unlock(row[i]);
    }
    IDirectDrawSurface_Release(row[3]);
    IDirectDrawSurface_Release(row[1]);
    DWORD before = heap_free(dd);
    row[3] = mk_surface(dd, 248, 1, 8, DDSCAPS_VIDEOMEMORY);
    BYTE *q = lock(row[3], &pitch);
    unlock(row[3]);
    CHECK(q == place[3] && heap_free(dd) == before - 256, "the older hole, whole: at %d, %u bytes",
          (int)(q - place[0]), (unsigned)(before - heap_free(dd)));
    row[1] = mk_surface(dd, 240, 1, 8, DDSCAPS_VIDEOMEMORY);
    q = lock(row[1], &pitch);
    unlock(row[1]);
    CHECK(q == place[1] && heap_free(dd) == before - 256 - 240, "the other hole, cut: at %d, %u bytes",
          (int)(q - place[0]), (unsigned)(before - heap_free(dd)));
    for (int i = 0; i < 5; i++)
        IDirectDrawSurface_Release(row[i]);
    CHECK(heap_free(dd) == free0, "rows released: %u of %u", (unsigned)heap_free(dd), (unsigned)free0);

    IDirectDrawSurface *v = mk_surface(dd, 64, 64, 8, DDSCAPS_VIDEOMEMORY);
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 8), DD_OK);
    HR(IDirectDrawSurface_IsLost(v), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_Restore(v), DDERR_WRONGMODE);    /* same depth, other size */
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDrawSurface_Restore(v), DD_OK);
    DDSCAPS c;
    HR(IDirectDrawSurface_GetCaps(v, &c), DD_OK);
    CHECK(c.dwCaps & DDSCAPS_VIDEOMEMORY, "restored into video memory");
    IDirectDrawSurface_Release(v);
    CHECK(heap_free(dd) == free0, "restored surface released");
    HeapFree(GetProcessHeap(), 0, s);
    HeapFree(GetProcessHeap(), 0, at);
    note("video memory heap: %u surfaces: PASS", (unsigned)n);
}

/* 24 bpp: three bytes a pixel, fills, copies, keys and GDI */
#define px24(s, x, y) px(s, x, y, 3)

static void t_24(IDirectDraw *dd)
{
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 24), DD_OK);
    IDirectDrawSurface *p = mk_primary(dd, 1);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(p, &d), DD_OK);
    CHECK(d.ddpfPixelFormat.dwRGBBitCount == 24 && d.ddpfPixelFormat.dwRBitMask == 0xFF0000 && d.lPitch >= 640 * 3,
          "24 bpp primary: %u bits, red %x, pitch %d", (unsigned)d.ddpfPixelFormat.dwRGBBitCount,
          (unsigned)d.ddpfPixelFormat.dwRBitMask, (int)d.lPitch);
    RECT r = { 1, 1, 7, 3 };
    fill(p, NULL, 0x102030);
    fill(p, &r, 0x123456);
    CHECK(px24(p, 0, 0) == 0x102030 && px24(p, 1, 1) == 0x123456 && px24(p, 6, 2) == 0x123456 && px24(p, 7, 2) == 0x102030 &&
          px24(p, 639, 479) == 0x102030, "24 bpp fill");
    fill(p, &r, 0x777777);                      /* three equal bytes: the row fill */
    CHECK(px24(p, 3, 2) == 0x777777 && px24(p, 7, 1) == 0x102030, "24 bpp grey fill");
    IDirectDrawSurface *a = mk_surface(dd, 8, 2, 0, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *b = lock(a, &pitch);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 8; x++) {
            DWORD v = x == 2 ? 0x00FF00 : 0x010203u * (DWORD)(x + 1) + (DWORD)y;
            b[y * pitch + x * 3] = (BYTE)v; b[y * pitch + x * 3 + 1] = (BYTE)(v >> 8); b[y * pitch + x * 3 + 2] = (BYTE)(v >> 16);
        }
    unlock(a);
    HR(IDirectDrawSurface_BltFast(p, 20, 10, a, NULL, DDBLTFAST_WAIT), DD_OK);
    CHECK(px24(p, 20, 10) == 0x010203 && px24(p, 27, 11) == 0x081018 + 1 && px24(p, 22, 10) == 0x00FF00, "24 bpp copy");
    DDCOLORKEY k = { 0x00FF00, 0x00FF00 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(p, NULL, 0x102030);
    HR(IDirectDrawSurface_BltFast(p, 20, 10, a, NULL, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    CHECK(px24(p, 22, 10) == 0x102030 && px24(p, 23, 10) == 0x04080C, "24 bpp source key");
    HDC dc;
    HR(IDirectDrawSurface_GetDC(p, &dc), DD_OK);
    SetPixel(dc, 5, 5, RGB(255, 0, 0));
    COLORREF c = GetPixel(dc, 5, 5);
    HR(IDirectDrawSurface_ReleaseDC(p, dc), DD_OK);
    CHECK(px24(p, 5, 5) == 0xFF0000 && c == RGB(255, 0, 0), "GetDC 24 bpp red is %x, GetPixel %x", (unsigned)px24(p, 5, 5), (unsigned)c);
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(p);
    t_flip(dd, 1);
    note("24 bpp checks done");
}
