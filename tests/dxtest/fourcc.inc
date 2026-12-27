/* FourCC textures in system memory, as Windows 98 SE makes them with any
 * driver (docs/directx/ddraw.md "FourCC textures in system memory"). */

static DDSURFACEDESC2 texture_desc(DWORD code, DWORD w, DWORD h)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = code;
    return d;
}

/* a plain system memory surface of 16 bits with the masks given */
static IDirectDrawSurface7 *plain16(IDirectDraw7 *dd, DWORD a, DWORD r, DWORD g, DWORD b)
{
    DDSURFACEDESC2 d = texture_desc(0, 8, 8);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    d.ddpfPixelFormat.dwFlags = DDPF_RGB | (a ? DDPF_ALPHAPIXELS : 0);
    d.ddpfPixelFormat.dwFourCC = 0;
    d.ddpfPixelFormat.dwRGBBitCount = 16;
    d.ddpfPixelFormat.dwRBitMask = r;
    d.ddpfPixelFormat.dwGBitMask = g;
    d.ddpfPixelFormat.dwBBitMask = b;
    d.ddpfPixelFormat.dwRGBAlphaBitMask = a;
    IDirectDrawSurface7 *s = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

static int same16(const WORD *p, const WORD *want, int n)
{
    while (n && *p == *want)
        p++, want++, n--;
    return !n;
}

static void *bits7(IDirectDrawSurface7 *s, LONG *pitch)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    if (pitch)
        *pitch = d.lPitch;
    return d.lpSurface;
}

static void t_dxt_pixels(IDirectDraw7 *dd)
{
    static const BYTE colours[8] = { 0x00, 0xF8, 0xE0, 0x07, 0xE4, 0xE4, 0xE4, 0xE4 };   /* red, green, two between */
    static const BYTE alphas[8] = { 0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE };
    static const WORD want565[4] = { 0xF800, 0x07E0, 0xAAA0, 0x5540 };
    static const WORD want4444[4] = { 0x0F00, 0x10F0, 0x2A50, 0x35A0 };
    DDSURFACEDESC2 d = texture_desc(MAKEFOURCC('D', 'X', 'T', '1'), 8, 8);
    IDirectDrawSurface7 *dxt1 = NULL, *dxt3 = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &dxt1, NULL), DD_OK);
    d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('D', 'X', 'T', '3');
    HR(IDirectDraw7_CreateSurface(dd, &d, &dxt3, NULL), DD_OK);
    IDirectDrawSurface7 *rgb = plain16(dd, 0, 0xF800, 0x07E0, 0x001F);
    IDirectDrawSurface7 *argb = plain16(dd, 0xF000, 0x0F00, 0x00F0, 0x000F);
    LONG pitch;
    BYTE *p = bits7(dxt1, NULL);
    for (int i = 0; i < 4; i++)
        memcpy(p + i * 8, colours, 8);
    HR(IDirectDrawSurface7_Unlock(dxt1, NULL), DD_OK);
    p = bits7(dxt3, NULL);
    for (int i = 0; i < 4; i++) {
        memcpy(p + i * 16, alphas, 8);
        memcpy(p + i * 16 + 8, colours, 8);
    }
    HR(IDirectDrawSurface7_Unlock(dxt3, NULL), DD_OK);

    HR(IDirectDrawSurface7_Blt(rgb, NULL, dxt1, NULL, DDBLT_WAIT, NULL), DD_OK);
    WORD *w = bits7(rgb, &pitch);
    CHECK(same16(w, want565, 4) && same16((WORD *)((BYTE *)w + 7 * pitch) + 4, want565, 4), "DXT1 to 565: %04x %04x %04x %04x",
          w[0], w[1], w[2], w[3]);
    HR(IDirectDrawSurface7_Unlock(rgb, NULL), DD_OK);
    HR(IDirectDrawSurface7_BltFast(argb, 0, 0, dxt3, NULL, DDBLTFAST_WAIT), DD_OK);
    w = bits7(argb, NULL);
    CHECK(same16(w, want4444, 4), "DXT3 to 4444: %04x %04x %04x %04x", w[0], w[1], w[2], w[3]);
    HR(IDirectDrawSurface7_Unlock(argb, NULL), DD_OK);
    /* a part of a block, enlarged twice */
    RECT from = { 1, 1, 3, 3 }, to = { 2, 2, 6, 6 };
    HR(IDirectDrawSurface7_Blt(rgb, &to, dxt1, &from, DDBLT_WAIT, NULL), DD_OK);
    w = bits7(rgb, &pitch);
    w = (WORD *)((BYTE *)w + 2 * pitch);
    CHECK(w[1] == want565[1] && w[2] == want565[1] && w[3] == want565[1] && w[4] == want565[2] && w[5] == want565[2] &&
          w[6] == want565[2], "part of a DXT1 block stretched: %04x %04x %04x", w[2], w[4], w[6]);
    HR(IDirectDrawSurface7_Unlock(rgb, NULL), DD_OK);

    /* and back: a block of one colour loses nothing */
    w = bits7(rgb, &pitch);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((WORD *)((BYTE *)w + y * pitch))[x] = 0xFABC;
    HR(IDirectDrawSurface7_Unlock(rgb, NULL), DD_OK);
    HR(IDirectDrawSurface7_Blt(dxt3, NULL, rgb, NULL, DDBLT_WAIT, NULL), DD_OK);
    HR(IDirectDrawSurface7_Blt(dxt1, NULL, dxt3, NULL, DDBLT_WAIT, NULL), DD_OK);
    w = bits7(rgb, &pitch);
    memset(w, 0, (size_t)pitch * 8);
    HR(IDirectDrawSurface7_Unlock(rgb, NULL), DD_OK);
    HR(IDirectDrawSurface7_Blt(rgb, NULL, dxt1, NULL, DDBLT_WAIT, NULL), DD_OK);
    w = bits7(rgb, NULL);
    CHECK(w[0] == 0xFABC && w[7] == 0xFABC, "565 to DXT3 to DXT1 to 565: %04x %04x", w[0], w[7]);
    HR(IDirectDrawSurface7_Unlock(rgb, NULL), DD_OK);

    DDCOLORKEY key = { 0, 0 };
    HR(IDirectDrawSurface7_SetColorKey(dxt1, DDCKEY_SRCBLT, &key), DD_OK);
    HR(IDirectDrawSurface7_Blt(rgb, NULL, dxt1, NULL, DDBLT_WAIT | DDBLT_KEYSRC, NULL), DDERR_UNSUPPORTED);
    IDirectDrawSurface7_Release(argb);
    IDirectDrawSurface7_Release(rgb);
    IDirectDrawSurface7_Release(dxt3);
    IDirectDrawSurface7_Release(dxt1);
}

/* narrow: a chain stops where one side is 1 (no driver, or one older than
 * DirectX 7; docs/directx/ddraw.md, "Video memory heap") */
static void t_fourcc_textures(IDirectDraw *dd1, int narrow)
{
    static const struct { const char *name; DWORD block; } f[] = {
        { "YUY2", 0 }, { "UYVY", 0 }, { "DXT1", 8 }, { "DXT2", 16 }, { "DXT3", 16 }, { "DXT4", 16 }, { "DXT5", 16 } };
    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *s = NULL, *t = NULL;
    HR(IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw7, (void **)&dd), DD_OK);
    for (int i = 0; i < 7; i++) {
        const DWORD block = f[i].block, code = *(const DWORD *)f[i].name;
        DDSURFACEDESC2 d = texture_desc(code, 36, 12), g = { 0 };
        DDSCAPS2 below = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0, 0, { 0 } };
        g.dwSize = sizeof g;
        d.ddpfPixelFormat.dwYUVBitCount = 5;        /* the program's number stays in reports */
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DD_OK);
        HR(IDirectDrawSurface7_GetSurfaceDesc(s, &g), DD_OK);
        CHECK(g.dwFlags == (DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (block ? DDSD_LINEARSIZE : DDSD_PITCH)) &&
              g.dwLinearSize == (block ? 27 * block : 72) && g.ddsCaps.dwCaps == d.ddsCaps.dwCaps &&
              g.ddpfPixelFormat.dwFourCC == code && g.ddpfPixelFormat.dwYUVBitCount == 5,
              "%s texture: flags %x size %u caps %x", f[i].name, (unsigned)g.dwFlags, (unsigned)g.dwLinearSize,
              (unsigned)g.ddsCaps.dwCaps);
        BYTE *all = bits7(s, NULL);
        if (all)
            memset(all, 0x5A, block ? 27 * block : 72 * 12);
        HR(IDirectDrawSurface7_Unlock(s, NULL), DD_OK);
        DDSURFACEDESC2 locked = { 0 };              /* Lock fills an empty description too */
        locked.dwSize = sizeof locked;
        HR(IDirectDrawSurface7_Lock(s, NULL, &locked, DDLOCK_WAIT, NULL), DD_OK);
        CHECK(locked.dwFlags == g.dwFlags && locked.lpSurface == all, "%s: Lock gives flags %x", f[i].name,
              (unsigned)locked.dwFlags);
        HR(IDirectDrawSurface7_Unlock(s, NULL), DD_OK);
        if (block && on_w98rw) {        /* SE's address of a rectangle is no use */
            RECT r = { 8, 4, 16, 8 };
            HR(IDirectDrawSurface7_Lock(s, &r, &g, DDLOCK_WAIT, NULL), DD_OK);
            CHECK((BYTE *)g.lpSurface == all + 11 * block, "%s: rectangle at %d", f[i].name, (int)((BYTE *)g.lpSurface - all));
            HR(IDirectDrawSurface7_Unlock(s, &r), DD_OK);
        }
        HR(IDirectDraw7_CreateSurface(dd, &d, &t, NULL), DD_OK);
        HR(IDirectDrawSurface7_Blt(t, NULL, s, NULL, DDBLT_WAIT, NULL), DD_OK);
        all = bits7(t, NULL);
        CHECK(all && all[0] == 0x5A && all[(block ? 27 * block : 72 * 12) - 1] == 0x5A, "%s: whole copy", f[i].name);
        HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
        IDirectDrawSurface7_Release(t);
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        HR(IDirectDrawSurface7_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
        HDC dc = NULL;
        HR(IDirectDrawSurface7_GetDC(s, &dc), DDERR_INVALIDPIXELFORMAT);
        IDirectDrawSurface7_Release(s);

        /* only whole blocks at the top; smaller levels below it */
        d.dwWidth = 6;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), block ? DDERR_INVALIDPARAMS : DD_OK);
        if (!block)
            IDirectDrawSurface7_Release(s);
        d.dwWidth = 16;
        d.dwHeight = 8;
        d.ddsCaps.dwCaps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DD_OK);
        HR(IDirectDrawSurface7_GetSurfaceDesc(s, &g), DD_OK);
        CHECK(g.dwMipMapCount == (narrow ? 4 : 5), "%s: %u levels", f[i].name, (unsigned)g.dwMipMapCount);
        IDirectDrawSurface7 *level = s;             /* the chain goes with its top level */
        IDirectDrawSurface7_AddRef(level);
        for (int n = 0; n < 3; n++) {               /* down to 2x1 */
            HR(IDirectDrawSurface7_GetAttachedSurface(level, &below, &t), DD_OK);
            IDirectDrawSurface7_Release(level);
            level = t;
        }
        HR(IDirectDrawSurface7_GetSurfaceDesc(level, &g), DD_OK);
        IDirectDrawSurface7_Release(level);
        CHECK(g.dwWidth == 2 && g.dwHeight == 1 && g.dwLinearSize == (block ? block : 8), "%s: the 2x1 level has %u",
              f[i].name, (unsigned)g.dwLinearSize);
        IDirectDrawSurface7_Release(s);

        /* other kinds, other flags and the program's own memory */
        d = texture_desc(code, 16, 8);
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        d.ddpfPixelFormat.dwFlags |= DDPF_ALPHAPIXELS;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        static BYTE own[256];
        d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
        d.dwFlags |= DDSD_LPSURFACE | DDSD_LINEARSIZE;
        d.lpSurface = own;
        d.dwLinearSize = 8 * block - 1;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), block ? DDERR_INVALIDPARAMS : DDERR_UNSUPPORTED);
        d.dwLinearSize = 8 * block;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), block ? DD_OK : DDERR_UNSUPPORTED);
        if (block) {
            CHECK(bits7(s, NULL) == own, "%s: the program's memory", f[i].name);
            HR(IDirectDrawSurface7_Unlock(s, NULL), DD_OK);
            IDirectDrawSurface7_Release(s);
        }
    }
    t_dxt_pixels(dd);

    /* kinds that no format saves */
    static const struct { DWORD caps; HRESULT hr; } bad[] = {
        { DDSCAPS_MIPMAP, DDERR_INVALIDCAPS }, { DDSCAPS_TEXTURE | DDSCAPS_WRITEONLY, DDERR_INVALIDCAPS },
        { DDSCAPS_TEXTURE | DDSCAPS_COMPLEX, DDERR_INVALIDCAPS }, { DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER, DDERR_INVALIDPARAMS } };
    for (int i = 0; i < 4; i++) {
        DDSURFACEDESC2 d = texture_desc(MAKEFOURCC('D', 'X', 'T', '1'), 8, 8);
        d.ddsCaps.dwCaps = bad[i].caps | DDSCAPS_SYSTEMMEMORY;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), bad[i].hr);
    }
    /* a place in a flipping chain without a chain: IDirectDraw's
     * CreateSurface makes some, as ATI's OpenGL driver asks for its back
     * buffer; IDirectDraw7's makes none */
    static const struct { DWORD caps; int old; } role[] = {
        { DDSCAPS_BACKBUFFER, 1 }, { DDSCAPS_FRONTBUFFER, 1 }, { DDSCAPS_BACKBUFFER | DDSCAPS_3DDEVICE, 1 },
        { DDSCAPS_FRONTBUFFER | DDSCAPS_OFFSCREENPLAIN, 1 }, { DDSCAPS_BACKBUFFER | DDSCAPS_OFFSCREENPLAIN, 0 },
        { DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER, 0 }, { DDSCAPS_VISIBLE, 0 }, { DDSCAPS_COMPLEX, 0 },
        { DDSCAPS_COMPLEX | DDSCAPS_OFFSCREENPLAIN, 0 }, { DDSCAPS_COMPLEX | DDSCAPS_BACKBUFFER, 0 } };
    IDirectDraw *old_dd;
    IDirectDrawSurface *s1;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirectDraw, (void **)&old_dd), S_OK);
    for (int i = 0; i < 10; i++) {
        DDSURFACEDESC d = { .dwSize = sizeof d, .dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT, .dwWidth = 32, .dwHeight = 16,
                            .ddsCaps = { role[i].caps | DDSCAPS_SYSTEMMEMORY } };
        DDSURFACEDESC2 d2 = { .dwSize = sizeof d2, .dwFlags = d.dwFlags, .dwWidth = 32, .dwHeight = 16, .ddsCaps = { .dwCaps = d.ddsCaps.dwCaps } };
        HR(IDirectDraw7_CreateSurface(dd, &d2, &s, NULL), DDERR_INVALIDCAPS);
        HR(IDirectDraw_CreateSurface(old_dd, &d, &s1, NULL), role[i].old ? DD_OK : DDERR_INVALIDCAPS);
        if (role[i].old) {
            DDSCAPS c;
            HR(IDirectDrawSurface_GetCaps(s1, &c), DD_OK);
            CHECK(c.dwCaps == d.ddsCaps.dwCaps, "caps %lx, want %lx", c.dwCaps, d.ddsCaps.dwCaps);
            IDirectDrawSurface_Release(s1);
        }
    }
    IDirectDraw_Release(old_dd);
    IDirectDraw7_Release(dd);
}
