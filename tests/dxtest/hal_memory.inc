/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

static int hal_seen;

/* "HALTEST /T": the display driver's own HAL (stage DX-10, step 6),
 * with W98RW_DISPLAY=W16DISP.DRV (a 640x480x8 screen and 512 KiB of
 * video memory after it, all of the card's memory as dwVidMemTotal, as
 * the HEL counts it): the hand-made driver's 32-bit half
 * W16THAL.DLL fills and copies 8-bit video memory and counts its calls;
 * what it does not do (system memory, colour keys) stays with the HEL */
typedef DWORD (WINAPI *halcalls_fn)(void);
typedef void (WINAPI *halcounts_fn)(DWORD *);
typedef void (WINAPI *halbusy_fn)(DWORD);

/* blits between two surfaces in video memory at the desktop's mode, by
 * the driver's HAL or (W98RW_DDHAL=0) by the HEL */
static void t_vram_speed(IDirectDrawSurface *a, IDirectDrawSurface *b, int bytes, int hal);

/* Programs read their pictures from the disk straight into a locked
 * surface (Worms Armageddon the 640x157 city behind the land) and save
 * them straight from one. Video memory is mapped where the
 * kernel's own memory is. */
static BYTE file_byte(DWORD i)
{
    return (BYTE)(1 + (i * 7 + i / 640 * 13) % 250);
}

static void t_file_vram(IDirectDraw *dd)
{
    enum { SIZE = 640 * 157, SKIP = 5 };
    static const char name[] = "VRAMFILE.TMP";
    static BYTE mem[SIZE + SKIP];
    DWORD n, bad = 0;
    IDirectDrawSurface *s = mk_surface(dd, 640, 157, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    BYTE *p = lock(s, &pitch);
    CHECK(pitch >= 640, "pitch %d", (int)pitch);
    for (DWORD i = 0; i < SIZE + SKIP; i++)
        mem[i] = file_byte(i);
    HANDLE f = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE, "create %s: %u", name, (unsigned)GetLastError());
    CHECK(WriteFile(f, mem, sizeof mem, &n, NULL) && n == sizeof mem, "write from memory");

    memset(p, 0, SIZE);
    SetFilePointer(f, SKIP, NULL, FILE_BEGIN);
    n = 1;
    BOOL ok = ReadFile(f, p, SIZE, &n, NULL);
    CHECK(ok && n == SIZE, "ReadFile into video memory: %d, %u bytes, error %u", ok, (unsigned)n, (unsigned)GetLastError());
    for (DWORD i = 0; i < SIZE; i++)
        bad += p[i] != file_byte(i + SKIP);
    CHECK(!bad, "ReadFile into video memory: %u bytes differ", (unsigned)bad);
    /* the end of the file inside the buffer */
    SetFilePointer(f, SIZE + SKIP - 100, NULL, FILE_BEGIN);
    ok = ReadFile(f, p, 50000, &n, NULL);
    CHECK(ok && n == 100 && p[99] == file_byte(SIZE + SKIP - 1) && p[100] == file_byte(100 + SKIP),
          "ReadFile past the end: %d, %u bytes", ok, (unsigned)n);

    for (DWORD i = 0; i < SIZE; i++)
        p[i] = file_byte(SIZE - i);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    ok = WriteFile(f, p, SIZE, &n, NULL);
    CHECK(ok && n == SIZE, "WriteFile from video memory: %d, %u bytes, error %u", ok, (unsigned)n, (unsigned)GetLastError());
    unlock(s);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(f, mem, SIZE, &n, NULL) && n == SIZE, "read back");
    for (DWORD i = 0; i < SIZE; i++)
        bad += mem[i] != file_byte(SIZE - i);
    CHECK(!bad, "WriteFile from video memory: %u bytes differ", (unsigned)bad);
    CloseHandle(f);
    DeleteFileA(name);
    IDirectDrawSurface_Release(s);
    note("files into and out of video memory: PASS");
}

static void t_hal_vram(IDirectDraw *dd, int hal)
{
    IDirectDrawSurface *a = mk_surface(dd, 256, 256, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 256, 256, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    lock(b, &pitch);
    unlock(b);
    DDSURFACEDESC desc = { 0 };
    desc.dwSize = sizeof desc;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &desc), DD_OK);
    int bytes = (int)(desc.ddpfPixelFormat.dwRGBBitCount + 7) / 8;
    CHECK(pitch == desc.lPitch && pitch >= bytes * 256, "video pitch %d", (int)pitch);
    note("device video surface pitch %d, %d bytes/pixel", (int)pitch, bytes);
    fill(a, NULL, 0x25);
    CHECK(px(a, 0, 0, bytes) == 0x25 && px(a, 255, 255, bytes) == 0x25,
          "first and last pixel of the video fill");
    fill(b, NULL, 0x19);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(b, 0, 0, bytes) == 0x25 && px(b, 255, 255, bytes) == 0x25,
          "first and last pixel of the video copy");
    if (!video_only)
        t_vram_speed(a, b, bytes, hal);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
    if (bytes == 1)
        t_file_vram(dd);
}

static void t_vram_speed(IDirectDrawSurface *a, IDirectDrawSurface *b, int bytes, int hal)
{
    const int ms = test_mode ? 300 : 1000;
    /* Drain each batch before sampling the time. Otherwise this can
     * count a long queue of submissions as completed copies. */
    DWORD t0 = now(), n = 0;
    do {
        for (int i = 0; i < 8; i++)
            HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
        lock(b, NULL);
        unlock(b);
        n += 8;
    } while (now() - t0 < (DWORD)ms);
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    do {
        for (int i = 0; i < 8; i++)
            fill(b, NULL, n++ & 255);
        lock(b, NULL);
        unlock(b);
    } while (now() - t0 < (DWORD)ms);
    DWORD fills = n * 1000 / (now() - t0);
    CHECK(px(b, 255, 255, bytes) == ((n - 1) & 255), "last video fill");
    note("speed video memory 256x256 by the %s: %u copies/s, %u fills/s",
         !on_w98rw ? "runtime" : hal ? "HAL" : "HEL", (unsigned)copies, (unsigned)fills);
}

static DWORD hal_free(IDirectDraw *dd)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    return hw.dwVidMemFree;
}

/* The display driver's current page, the surface returned by GDI and
 * the addresses seen through Lock must agree even after a busy Flip. */
static void t_hal_primary(IDirectDraw *dd, HMODULE th, DWORD first)
{
    typedef DWORD (WINAPI *page_fn)(DWORD);
    page_fn page = (page_fn)(void *)GetProcAddress(th, "W16THAL_Page");
    CHECK(page != NULL, "primary page probe");
    DWORD excl = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    HR(IDirectDraw_SetCooperativeLevel(dd, win, excl), DD_OK);
    DWORD free0 = hal_free(dd);
    for (DWORD runtime = first; runtime <= 2; runtime++) {     /* 2: the driver leaves the pitch 0 */
        page(runtime);
        DWORD left = free0 - 640 * 480 - (runtime ? 0 : 64);
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_VIDEOMEMORY;
        d.dwBackBufferCount = 2;
        IDirectDrawSurface *f = NULL, *b = NULL, *g = NULL;
        HR(IDirectDraw_CreateSurface(dd, &d, &f, NULL), DDERR_OUTOFVIDEOMEMORY);
        CHECK(!f && hal_free(dd) == free0, "partial primary allocation leaked");
        f = mk_primary(dd, 2);
        DDSCAPS caps = { 0 };
        HR(IDirectDrawSurface_GetCaps(f, &caps), DD_OK);
        CHECK((caps.dwCaps & DDSCAPS_SYSTEMMEMORY) && hal_free(dd) == free0, "primary fallback");
        IDirectDrawSurface_Release(f);

        d.dwBackBufferCount = 1;
        HR(IDirectDraw_CreateSurface(dd, &d, &f, NULL), DD_OK);
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
        HR(IDirectDrawSurface_GetCaps(b, &caps), DD_OK);
        CHECK((caps.dwCaps & DDSCAPS_VIDEOMEMORY) && hal_free(dd) == left, "primary page cost");
        BYTE *front = lock(f, NULL);
        front[64 * 640 + 64] = 34;
        unlock(f);
        BYTE *back = lock(b, NULL);
        back[64 * 640 + 64] = 85;
        unlock(b);
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_DONOTWAIT), DDERR_WASSTILLDRAWING);
        CHECK(page(runtime) == (DWORD)front && px(f, 64, 64, 1) == 34, "busy flip moved the front");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        CHECK(page(runtime) == (DWORD)back && px(f, 64, 64, 1) == 85 && px(b, 64, 64, 1) == 34,
              "primary pages did not exchange");
        HR(IDirectDraw_GetGDISurface(dd, &g), DD_OK);
        CHECK(g == b, "GDI page did not move to the back");
        IDirectDrawSurface_Release(g);
        HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
        CHECK(page(runtime) == (DWORD)front && px(f, 64, 64, 1) == 34 && px(b, 64, 64, 1) == 85,
              "return to GDI");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        CHECK(page(runtime) == (DWORD)front, "desktop page on leaving exclusive mode");
        HR(IDirectDraw_SetCooperativeLevel(dd, win, excl), DD_OK);
        HR(IDirectDrawSurface_IsLost(f), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_IsLost(b), DDERR_SURFACELOST);
        CHECK(hal_free(dd) == free0, "lost primary retained its pages");
        HR(IDirectDrawSurface_Restore(f), DD_OK);
        CHECK(hal_free(dd) == left, "restored primary page cost");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        IDirectDrawSurface_Release(b);
        IDirectDrawSurface_Release(f);
        CHECK(page(runtime) == (DWORD)front && hal_free(dd) == free0, "rotated primary release");
    }
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    note("driver primary pages: PASS");
}

/* One overlay, two or three buffers. Release the three-buffer chain
 * after a partial rotation, as in the Rage Pro comparison. */
static void t_hal_overlay_chain(IDirectDraw *dd, IDirectDrawSurface *p, DDSURFACEDESC d)
{
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *s = NULL;
    d.dwFlags |= DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps |= DDSCAPS_COMPLEX | DDSCAPS_FLIP;
    d.dwBackBufferCount = 3;            /* failed after allocation */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!s && hal_free(dd) == free0, "partial chain leaked");
    d.dwBackBufferCount = 4;            /* overlapping driver buffers */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    CHECK(!s && hal_free(dd) == free0, "aliased chain leaked");
    for (DWORD n = 2; n <= 3; n++) {
        d.dwBackBufferCount = n - 1;
        d.ddpfPixelFormat.dwFourCC = n == 2 ? MAKEFOURCC('U', 'Y', 'V', 'Y') : MAKEFOURCC('Y', 'U', 'Y', '2');
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
        CHECK(hal_free(dd) == free0 - n * 4160, "chain cost");
        IDirectDrawSurface *buf[3] = { s };
        for (DWORD i = 0; i < n; i++) {
            if (i) {
                DDSCAPS c = { i == 1 ? DDSCAPS_BACKBUFFER : DDSCAPS_FLIP };
                HR(IDirectDrawSurface_GetAttachedSurface(buf[i - 1], &c, &buf[i]), DD_OK);
            }
            LONG pitch;
            BYTE *bits = lock(buf[i], &pitch);
            CHECK(pitch == 128, "overlay pitch");
            bits[0] = (BYTE)(0x80 + i);
            unlock(buf[i]);
        }
        RECT dst = { 32, 48, 224, 144 };
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_DONOTWAIT), DDERR_WASSTILLDRAWING);
        for (DWORD i = 0; i <= n + 1; i++) {
            if (i)
                HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_WAIT), DD_OK);
            CHECK(*lock(s, NULL) == 0x80 + i % n, "overlay front after %u flips", (unsigned)i);
            unlock(s);
        }
        LONG x, y;
        HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
        CHECK(x == 32 && y == 48, "flip moved overlay");
        if (n == 3) {
            HR(IDirectDrawSurface_Flip(s, buf[2], DDFLIP_WAIT), DD_OK);
            CHECK(*lock(s, NULL) == 0x80, "targeted flip front");
            unlock(s);
            CHECK(*lock(buf[1], NULL) == 0x82, "targeted flip moved the other back");
            unlock(buf[1]);
        }
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_NOVSYNC), DD_OK);
        BYTE current = *lock(s, NULL);
        unlock(s);
        CHECK(current == (n == 2 ? 0x80 : 0x82), "UpdateOverlay fallback");
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
        dst.top = 52;
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_NOVSYNC), DDERR_INVALIDPARAMS);
        CHECK(*lock(s, NULL) == current, "failed flip changed the front");
        unlock(s);
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
        for (DWORD i = n; i; i--)
            IDirectDrawSurface_Release(buf[i - 1]);
        CHECK(hal_free(dd) == free0, "rotated chain leaked");
    }
}

/* Codes missing from the driver's list go to the driver all the same, and
 * a request for video memory gets its answer (VBID with BASE, A05). */
static void t_hal_unlisted(IDirectDraw *dd, DDSURFACEDESC d)
{
    static const DWORD kinds[] = { DDSCAPS_OFFSCREENPLAIN, 0 };
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *s = NULL;
    d.dwWidth = 64;
    d.dwHeight = 32;
    for (int i = 0; i < 2; i++) {
        d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('V', 'B', 'I', 'D');
        d.ddpfPixelFormat.dwYUVBitCount = 16;
        d.ddsCaps.dwCaps = kinds[i] | DDSCAPS_VIDEOMEMORY;
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), E_NOTIMPL);
        d.ddsCaps.dwCaps = kinds[i];     /* system memory is tried last */
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        d.ddpfPixelFormat.dwYUVBitCount = 8;
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
        IDirectDrawSurface_Release(s);
        d.ddsCaps.dwCaps = kinds[i] | DDSCAPS_SYSTEMMEMORY;
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('Z', 'Z', 'Z', 'Z');
        d.ddsCaps.dwCaps = kinds[i] | DDSCAPS_VIDEOMEMORY;
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    }
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    CHECK(hal_free(dd) == free0, "unlisted FourCC surfaces leaked");
}

/* Planar YUV and a code of unknown layout, as the driver allocates
 * them (W16THAL: pitch on 16 bytes in a block of the packed size). */
static void t_hal_planar(IDirectDraw *dd, IDirectDrawSurface *p)
{
    const DWORD yv12 = MAKEFOURCC('Y', 'V', '1', '2'), yvu9 = MAKEFOURCC('Y', 'V', 'U', '9');
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *s = NULL, *t = NULL;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = yv12;
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    DDSURFACEDESC got = { 0 };
    got.dwSize = sizeof got;
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &got), DD_OK);
    CHECK(got.lPitch == 64 && got.ddpfPixelFormat.dwFlags == DDPF_FOURCC && got.ddpfPixelFormat.dwFourCC == yv12 &&
          got.ddpfPixelFormat.dwYUVBitCount == 12 && hal_free(dd) == free0 - 4160,
          "YV12 overlay pitch %d bits %u", (int)got.lPitch, (unsigned)got.ddpfPixelFormat.dwYUVBitCount);
    LONG pitch;
    BYTE *bits = lock(s, &pitch);
    bits[0] = 0x10;                      /* Y */
    bits[64 * 32] = 0x20;                /* V */
    bits[64 * 32 + 32 * 16 + 32 * 16 - 1] = 0x30;   /* the last U byte */
    unlock(s);
    RECT r = { 8, 4, 16, 8 };
    DDSURFACEDESC l = { 0 };
    l.dwSize = sizeof l;
    HR(IDirectDrawSurface_Lock(s, &r, &l, DDLOCK_WAIT, NULL), DD_OK);
    CHECK((BYTE *)l.lpSurface == bits + 4 * 64 + 8, "planar rectangle in the Y plane");
    unlock(s);
    bits = lock(s, NULL);
    CHECK(bits[0] == 0x10 && bits[64 * 32] == 0x20 && bits[64 * 32 + 1023] == 0x30, "planar readback");
    unlock(s);
    RECT dst = { 32, 48, 160, 112 };
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    /* the HEL does not know where the planes' samples go */
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    HR(IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
    d.ddpfPixelFormat.dwFourCC = yvu9;
    HR(IDirectDraw_CreateSurface(dd, &d, &t, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(t, &got), DD_OK);
    CHECK(got.lPitch == 64 && got.ddpfPixelFormat.dwYUVBitCount == 9, "YVU9 overlay");
    HR(IDirectDrawSurface_Blt(s, NULL, t, NULL, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(t);
    t = NULL;
    HR(IDirectDrawSurface_Blt(s, NULL, s, NULL, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(s);
    s = NULL;
    CHECK(hal_free(dd) == free0, "planar overlays leaked");
    d.dwWidth = 68;                      /* the driver's block is short */
    d.ddpfPixelFormat.dwFourCC = yv12;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.dwWidth = 64;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.ddpfPixelFormat.dwFourCC = yvu9;   /* refused by the driver, then by system memory */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;    /* the driver's own refusal */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!s && hal_free(dd) == free0, "refused planar leaked");
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY;  /* no location: system memory is tried last */
    d.dwHeight = 16;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.dwWidth = 70;                      /* the runtime places all three planes */
    d.ddpfPixelFormat.dwFourCC = yv12;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    bits = lock(s, &pitch);
    CHECK(pitch == 72 && hal_free(dd) == free0 - 72 * 48, "runtime planar allocation %d", (int)pitch);
    bits[72 * 32 + 36 * 16 * 2 - 1] = 0x5a;
    unlock(s);
    IDirectDrawSurface_Release(s);
    s = NULL;
    d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('T', 'E', 'S', 'T');
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 64;                      /* unknown layout: the driver's word */
    d.ddpfPixelFormat.dwYUVBitCount = 7;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &got), DD_OK);
    CHECK(got.lPitch == 128 && got.ddpfPixelFormat.dwYUVBitCount == 7, "unknown FourCC kept");
    HR(IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(s);
    s = NULL;
    d.dwHeight = 24;                     /* the driver chooses only the pitch */
    d.ddpfPixelFormat.dwFourCC = yv12;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    lock(s, &pitch);
    CHECK(pitch == 64 && hal_free(dd) == free0 - 64 * 36, "YV12 without a driver buffer, pitch %d", (int)pitch);
    unlock(s);
    IDirectDrawSurface_Release(s);
    CHECK(hal_free(dd) == free0, "FourCC surfaces leaked");
    t_hal_unlisted(dd, d);
    note("driver planar YUV: PASS");
}

/* W16DISP supplies a duplicate, an unknown format, two packed and two
 * planar ones. All but the duplicate are listed, in driver order. */
static void t_hal_overlay(IDirectDraw *dd)
{
    const DWORD uyvy = MAKEFOURCC('U', 'Y', 'V', 'Y'), yuy2 = MAKEFOURCC('Y', 'U', 'Y', '2');
    const DWORD want[5] = { uyvy, MAKEFOURCC('T', 'E', 'S', 'T'), MAKEFOURCC('Y', 'V', '1', '2'), yuy2,
                            MAKEFOURCC('Y', 'V', 'U', '9') };
    DWORD codes[6] = { 0 }, n = 0;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, NULL), DD_OK);
    CHECK(n == 5, "FourCC count %u", (unsigned)n);
    n = 1;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, codes), DD_OK);
    CHECK(n == 1 && codes[0] == uyvy && !codes[1], "short FourCC list");
    n = 6;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, codes), DD_OK);
    int order = n == 5 && !codes[5];
    for (DWORD i = 0; i < 5; i++)
        order &= codes[i] == want[i];
    CHECK(order, "FourCC order");

    IDirectDrawSurface *p = mk_primary(dd, 0), *s = NULL;
    DWORD free0 = hal_free(dd);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = uyvy;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    LONG pitch;
    lock(s, &pitch);
    unlock(s);
    CHECK(pitch == 128 && hal_free(dd) == free0 - 4160, "packed offscreen allocation");
    DDCOLORKEY single = { 0x1c, 0x1c };
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_DESTOVERLAY, &single), DDERR_NOTAOVERLAYSURFACE);
    IDirectDrawSurface_Release(s);
    d.dwWidth = 68;                      /* short driver buffer, no fallback */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 70;                      /* accepted format, no driver allocation */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    BYTE *row = lock(s, &pitch);
    CHECK(pitch == 144 && hal_free(dd) == free0 - 144 * 32, "runtime YUV allocation");
    row[31 * pitch + 139] = 0x7b;
    unlock(s);
    row = lock(s, &pitch);
    CHECK(row[31 * pitch + 139] == 0x7b, "last packed YUV byte");
    unlock(s);
    IDirectDrawSurface_Release(s);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddpfPixelFormat.dwFourCC = yuy2;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    d.dwWidth = 68;                      /* driver pitch too short */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    CHECK(!s && hal_free(dd) == free0, "short YUV allocation leaked");
    d.dwWidth = 64;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    RECT dst = { 32, 48, 224, 144 };
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK(hw.dwNumFourCCCodes == 5 && !emu.dwNumFourCCCodes &&
          hw.dwMaxVisibleOverlays == 1 && !hw.dwCurrVisibleOverlays, "overlay caps");
    DDSCAPS caps;
    HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
    CHECK(caps.dwCaps & DDSCAPS_VISIBLE, "overlay is visible");
    HR(IDirectDrawSurface_SetOverlayPosition(s, 208, 240), DD_OK);
    HR(IDirectDrawSurface_SetOverlayPosition(s, 1, 1), DDERR_INVALIDPOSITION);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, NULL, NULL, DDOVER_HIDE, NULL), DDERR_INVALIDPARAMS);
    LONG x, y;
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
    CHECK(x == 208 && y == 240, "failed move changed position");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DDERR_OVERLAYNOTVISIBLE);
    HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
    CHECK(!x && !y && !(caps.dwCaps & DDSCAPS_VISIBLE), "hidden overlay state");
    dst.top += 2;                        /* W16THAL expects both keys here */
    dst.bottom += 2;
    DDCOLORKEY dest = { 0x1c, 0x2d }, src = { 0x37, 0x37 }, read = { 0x55, 0x77 };
    DWORD show = DDOVER_SHOW | DDOVER_KEYDEST | DDOVER_KEYSRC;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW | DDOVER_KEYSRC, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_DESTOVERLAY, &dest), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_SRCOVERLAY, &src), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_SRCOVERLAY, &read), DDERR_INVALIDPARAMS);
    CHECK(read.dwColorSpaceLowValue == 0x55 && read.dwColorSpaceHighValue == 0x77, "failed key read");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY | DDCKEY_COLORSPACE, &src), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY | DDCKEY_COLORSPACE, &dest), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_DESTOVERLAY | DDCKEY_COLORSPACE, &dest), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DD_OK);
    DDOVERLAYFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dckSrcColorkey = src;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show | DDOVER_KEYSRCOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show | DDOVER_KEYDESTOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
    CHECK(x == 32 && y == 50, "failed key change moved overlay");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY, NULL), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCOVERLAY, &read), DDERR_NOCOLORKEY);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DDERR_INVALIDPARAMS);
    DWORD mixed = DDOVER_SHOW | DDOVER_KEYDEST | DDOVER_KEYSRCOVERRIDE;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, mixed, &fx), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCOVERLAY, &read), DDERR_NOCOLORKEY);
    HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_DESTOVERLAY, &read), DD_OK);
    CHECK(read.dwColorSpaceLowValue == 0x1c && read.dwColorSpaceHighValue == 0x1c, "stored overlay key");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    t_hal_overlay_chain(dd, p, d);
    t_hal_planar(dd, p);
    d.dwFlags |= DDSD_CKSRCOVERLAY;
    d.ddckCKSrcOverlay = dest;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOCOLORKEYHW);
    CHECK(!s && hal_free(dd) == free0, "unsupported overlay range leaked");
    d.ddckCKSrcOverlay = src;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    IDirectDrawSurface_Release(p);
    CHECK(hal_free(dd) == free0, "overlay allocation leaked");
    note("driver FourCC overlays: PASS");
}

/* W16THAL returns an address inside a larger block. Check rollback
 * and runtime placement while a second request could alias that block. */
static void t_hal_alloc(IDirectDraw *dd, HMODULE th)
{
    halcalls_fn count = (halcalls_fn)(void *)GetProcAddress(th, "W16THAL_Allocations");
    CHECK(count != NULL, "allocation counters");
    DWORD initial = count(), free0 = hal_free(dd);
    DWORD caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    IDirectDrawSurface *a = mk_surface(dd, 65, 32, 0, caps);
    LONG pitch;
    lock(a, &pitch);
    unlock(a);
    CHECK(pitch == 128 && count() == initial + 1 && hal_free(dd) == free0 - (128 * 32 + 64),
          "driver allocation and pitch %d", (int)pitch);
    fill(a, NULL, 0x37);
    DWORD left = hal_free(dd);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = caps;
    d.dwHeight = 32;
    IDirectDrawSurface *b = NULL;
    d.dwWidth = 66;
    HR(IDirectDraw_CreateSurface(dd, &d, &b, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 67;
    HR(IDirectDraw_CreateSurface(dd, &d, &b, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!b && hal_free(dd) == left, "failed request leaked video memory");
    for (int w = 68; w <= 70; w++) {
        b = mk_surface(dd, w, 32, 0, caps);
        lock(b, &pitch);
        unlock(b);
        CHECK(pitch == ((w + 3) & ~3), "runtime pitch %d for width %d", (int)pitch, w);
        fill(b, NULL, 0x61);
        IDirectDrawSurface_Release(b);
        CHECK(hal_free(dd) == left && px(a, 64, 31, 1) == 0x37, "fallback changed live surface");
    }
    IDirectDrawSurface_Release(a);
    CHECK(count() == initial + 0x10001 && hal_free(dd) == free0, "unbalanced driver allocation");

    /* A plain surface lets the runtime choose. Use the same driver
     * pitch as for explicit video memory, then fall back on failure. */
    DDSCAPS got;
    a = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(a, &got), DD_OK);
    lock(a, &pitch);
    unlock(a);
    CHECK(got.dwCaps == (caps | DDSCAPS_LOCALVIDMEM) && pitch == 128 &&
          hal_free(dd) == free0 - (128 * 32 + 64), "default driver placement");
    b = mk_surface(dd, 67, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(b, &got), DD_OK);
    CHECK(got.dwCaps == (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY) &&
          hal_free(dd) == free0 - (128 * 32 + 64), "default placement after driver failure");
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);

    /* Another format than the screen's needs the driver's word. */
    a = mk_surface(dd, 67, 32, 16, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(a, &got), DD_OK);
    CHECK(got.dwCaps == (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY) && hal_free(dd) == free0,
          "other format in %x", (unsigned)got.dwCaps);
    IDirectDrawSurface_Release(a);

    /* The driver returns 128 bytes even for 65 16-bit pixels. Reject
     * that pitch against the requested format on the 8-bit desktop. */
    a = mk_surface(dd, 65, 32, 16, DDSCAPS_OFFSCREENPLAIN);
    lock(a, &pitch);
    unlock(a);
    CHECK(pitch >= 130 && count() == initial + 0x30003, "short driver pitch %d", (int)pitch);
    IDirectDrawSurface_Release(a);
    CHECK(hal_free(dd) == free0, "default placement leaked video memory");
    note("driver surface allocation and fallback: PASS");
}

/* What any program sees of the current mode: the depth, the device's
 * blit caps, free video memory and the primary's address and pitch.
 * The same line on Windows 98 SE and win98rw (HALTEST /M). */
struct mode_view { DWORD bpp, caps, free; BYTE *fb; LONG pitch; };

static void view_mode(IDirectDraw *dd, const char *when, struct mode_view *v)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    v->fb = lock(p, &v->pitch);
    unlock(p);
    IDirectDrawSurface_Release(p);
    v->bpp = d.ddpfPixelFormat.dwRGBBitCount;
    v->caps = hw.dwCaps;
    v->free = hw.dwVidMemFree;
    note("mode %s: %ux%ux%u, device caps %x, video memory %u total, %u free, primary %x, pitch %d", when,
         (unsigned)d.dwWidth, (unsigned)d.dwHeight, (unsigned)v->bpp, (unsigned)hw.dwCaps,
         (unsigned)hw.dwVidMemTotal, (unsigned)v->free, (unsigned)(DWORD)v->fb, (int)v->pitch);
}

/* Borrow the display for a movie at the other depth and request the
 * original mode again, without releasing exclusive access in between.
 * On Windows 98 SE (no W98RW_DispInfo, no HAL counter) the public
 * results alone are checked and logged for comparison. */
static void t_hal_return(IDirectDraw *dd, halcalls_fn calls)
{
    BOOL (WINAPI *info)(struct w98rw_disp *) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    struct w98rw_disp desk, mode;
    struct mode_view v0, v1, v2;
    memset(&desk, 0, sizeof desk);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    view_mode(dd, "desktop", &v0);
    if (info)
        CHECK(info(&desk) && (desk.flags & W98RW_DISP_DRIVER) && desk.w == 640 && desk.h == 480 &&
              (desk.bpp == 8 || desk.bpp == 16) && calls && calls() != (DWORD)-1, "expected a 640x480 driver desktop");
    else {
        desk.bpp = (int)v0.bpp; desk.fb = v0.fb; desk.pitch = (int)v0.pitch;
        CHECK((desk.bpp == 8 || desk.bpp == 16) && (v0.caps & DDCAPS_BLT), "expected a driver desktop with blits");
    }
    DWORD other = desk.bpp == 8 ? 16 : 8;
    DWORD local = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *stale = mk_surface(dd, 65, 32, 0, local);
    IDirectDrawSurface *keep = mk_surface(dd, 65, 32, 0, local);
    DWORD two = hal_free(dd);
    CHECK(two < free0, "two surfaces use video memory");
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, other), DD_OK);
    HR(IDirectDrawSurface_IsLost(stale), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_IsLost(keep), DDERR_SURFACELOST);
    view_mode(dd, "other depth", &v1);
    CHECK(v1.bpp == other, "other depth: bpp %u", (unsigned)v1.bpp);
    /* A driver that lists the other depth among its modes (ATIR3, S3)
     * keeps the screen and its HAL there, as on Windows 98 SE
     * (docs/directx/ddraw.md); otherwise the mode is VBE's and
     * the driver is suspended. */
    int driver_other = (v1.caps & DDCAPS_BLT) != 0;
    if (info) {
        CHECK(info(&mode) && mode.bpp == (int)other, "other depth: bpp %d", info(&mode) ? mode.bpp : -1);
        driver_other = (mode.flags & W98RW_DISP_DRIVER) != 0;
        if (driver_other)
            CHECK(calls() != (DWORD)-1, "driver at the other depth without its HAL");
        else
            CHECK(calls() == (DWORD)-1, "HAL still active on VBE");
    }
    if (driver_other) {
        /* the driver's heap at the new depth: allocate, fill, read back */
        IDirectDrawSurface *t = mk_surface(dd, 64, 32, 0, local);
        fill(t, NULL, 0x2A);
        CHECK(px(t, 63, 31, (int)other / 8) == 0x2A && hal_free(dd) < v1.free, "video fill at the other depth");
        IDirectDrawSurface_Release(t);
        CHECK(hal_free(dd) == v1.free, "heap at the other depth after release");
    }
    if (info && other == 16 && (mode.flags & W98RW_DISP_PAN) && mode.vram_size >= 2u * mode.pitch * mode.h) {
        IDirectDrawSurface *front = mk_primary(dd, 1), *back = NULL;
        DDSCAPS caps = { DDSCAPS_BACKBUFFER };
        HR(IDirectDrawSurface_GetAttachedSurface(front, &caps, &back), DD_OK);
        fill(front, NULL, 0);
        fill(back, NULL, 0x1F);
        HR(IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT), DD_OK);
        HDC dc = GetDC(NULL);
        COLORREF color = GetPixel(dc, 20, 20);
        ReleaseDC(NULL, dc);
        /* GDI keeps the original page, the back buffer now (SE) */
        CHECK(color == 0, "GDI pixel after flip: %lx", color);
        HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
        IDirectDrawSurface_Release(back);
        IDirectDrawSurface_Release(front);
    }
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, desk.bpp), DD_OK);
    if (info)
        CHECK(info(&mode) && (mode.flags & W98RW_DISP_DRIVER) && mode.fb == desk.fb &&
              mode.bpp == desk.bpp && mode.pitch == desk.pitch && calls() != (DWORD)-1,
              "driver after mode change: flags %lx, fb %lx, initial %lx", mode.flags, (DWORD)mode.fb, (DWORD)desk.fb);
    CHECK(hal_free(dd) == free0, "heap did not return with the desktop");
    IDirectDrawSurface *fresh = mk_surface(dd, 65, 32, 0, local);
    fill(fresh, NULL, 0x17);
    DWORD one = hal_free(dd);
    IDirectDrawSurface_Release(stale);
    CHECK(hal_free(dd) == one, "late release freed memory in the new mode");
    HR(IDirectDrawSurface_Restore(keep), DD_OK);
    HR(IDirectDrawSurface_IsLost(keep), DD_OK);
    CHECK(hal_free(dd) == two, "Restore did not repeat driver placement");
    fill(keep, NULL, 0x35);
    CHECK(px(fresh, 64, 31, desk.bpp / 8) == 0x17 && px(keep, 64, 31, desk.bpp / 8) == 0x35,
          "new and restored surfaces overlap");
    IDirectDrawSurface_Release(fresh);
    IDirectDrawSurface_Release(keep);
    CHECK(hal_free(dd) == free0, "heap after final release");
    view_mode(dd, "returned", &v2);
    /* 3dfx's Banshee driver takes DDCAPS_BLTFOURCC back at 8 bpp and does
     * not give it again, on Windows 98 SE too */
    CHECK(v2.fb == desk.fb && v2.pitch == desk.pitch && v2.bpp == (DWORD)desk.bpp && !((v2.caps ^ v0.caps) & ~DDCAPS_BLTFOURCC),
          "primary after mode change");
    IDirectDrawSurface *tile = mk_surface(dd, 64, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    DWORD before = calls ? calls() : 0;
    fill(tile, NULL, 0x25);
    CHECK((!calls || calls() > before) && px(tile, 63, 31, desk.bpp / 8) == 0x25, "HAL fill after mode change");
    IDirectDrawSurface_Release(tile);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    note("device mode return %d -> %d (%s) -> %d, primary %lx: PASS", desk.bpp, (int)other,
         driver_other ? "driver" : "VBE", desk.bpp, (DWORD)v2.fb);
}
