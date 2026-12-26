/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* Unequal pitches, unaligned starts and widths on either side of each
 * MMX block boundary. Check the entire destination including the border. */
static void t_sprite(IDirectDraw *dd, int bytes)
{
    IDirectDrawSurface *src = mk_surface(dd, 39, 6, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 45, 8, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY key = { 0x55, 0x55 };
    HR(IDirectDrawSurface_SetColorKey(src, DDCKEY_SRCBLT, &key), DD_OK);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 39; x++) {
            DWORD v = (x + y) % 3 ? (DWORD)(x + 2 * y) : 0x55u;
            if (bytes == 4) v |= 0xAB000000u;
            memcpy(p + y * pitch + x * bytes, &v, (unsigned)bytes);
        }
    unlock(src);
    for (int w = 1; w <= 37; w++) {
        RECT r = { 1, 0, 1 + w, 6 };
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_BltFast(dst, 3, 1, src, &r, DDBLTFAST_SRCCOLORKEY), DD_OK);
        p = lock(dst, &pitch);
        int bad = -1;
        for (int y = 0; y < 8 && bad < 0; y++)
            for (int x = 0; x < 45; x++) {
                int sx = x - 2, sy = y - 1;
                DWORD want = 0xEE, got = 0;
                if (sx >= 1 && sx <= w && sy >= 0 && sy < 6 && (sx + sy) % 3)
                    want = (DWORD)(sx + 2 * sy) | (bytes == 4 ? 0xAB000000u : 0);
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                if (got != want) {
                    bad = y * 45 + x;
                    break;
                }
            }
        unlock(dst);
        CHECK(bad < 0, "keyed sprite: %d bytes/pixel, width %d, pixel %d", bytes, w, bad);
    }
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}

/* Every width around the doublewords, quadwords and 32-byte blocks of the
 * copy and fill loops, at every alignment, with the border around it; then
 * pictures that grow, where the loops shift whole quadwords. */
static void t_widths(IDirectDraw *dd, int bytes, DWORD mem)
{
    enum { SW = 90, SH = 5, DW = 150, DH = 9 };
    IDirectDrawSurface *src = mk_surface(dd, SW, SH, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, DW, DH, 8 * bytes, mem);
    DWORD all = bytes == 4 ? 0xFFFFFFFF : (1u << (8 * bytes)) - 1;
#define TEXEL(x, y) (((DWORD)(x) * 0x01030507u + (DWORD)(y) * 0x2B2D3135u + 1) & all)
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            DWORD v = TEXEL(x, y);
            memcpy(p + y * pitch + x * bytes, &v, (unsigned)bytes);
        }
    unlock(src);
    /* 0: copy, 1: fill, 2: stretch */
    for (int what = 0; what < 3; what++)
        for (int w = 1; w <= (what == 2 ? 140 : 80); w++) {
            int at = 1 + w % 7, from = w % 5, h = what == 2 ? 7 : SH;
            int sw = what == 2 ? (w * 3 + 3) / 4 - (w / 3) % 7 : w;     /* up to about twice the size */
            if (sw > SW - 4)
                sw = SW - 4;
            if (what == 2 && (sw < 2 || sw >= w || w == 2 * sw || at + w > DW))
                continue;               /* other rules (t_double), or no room */
            RECT sr = { from, 0, from + sw, SH }, dr = { at, 1, at + w, 1 + h };
            fill(dst, NULL, 0x11111111 & all);
            if (what == 1)
                fill(dst, &dr, 0xA1B2C3D4 & all);
            else
                HR(IDirectDrawSurface_Blt(dst, &dr, src, &sr, DDBLT_WAIT, NULL), DD_OK);
            p = lock(dst, &pitch);
            int bad = -1;
            for (int y = 0; y < DH && bad < 0; y++)
                for (int x = 0; x < DW && bad < 0; x++) {
                    DWORD want = 0x11111111 & all, got = 0;
                    int i = x - at, j = y - 1;
                    if (i >= 0 && i < w && j >= 0 && j < h) {
                        int u = i, v = j;
                        if (what == 2) {
                            /* an odd left edge at 16 bits in system memory repeats the first pixel */
                            u = bytes == 2 && mem == DDSCAPS_SYSTEMMEMORY && (at & 1) && i ? i - 1 : i;
                            u = (u * sw + sw / 2 - 1) / w;
                            v = (j * SH + SH / 2) / h;
                        }
                        want = what == 1 ? 0xA1B2C3D4 & all : TEXEL(from + u, v);
                    }
                    memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                    if (got != want)
                        bad = y * DW + x;
                }
            unlock(dst);
            CHECK(bad < 0, "%s at %d bpp, memory %x: width %d from %d, wrong at %d,%d",
                  what == 0 ? "copy" : what == 1 ? "fill" : "stretch", 8 * bytes, (unsigned)mem, w, sw,
                  bad % DW, bad / DW);
        }
#undef TEXEL
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}

/* blits in system memory, 8 bits */
/* mem: DDSCAPS_SYSTEMMEMORY (the HEL) or DDSCAPS_VIDEOMEMORY (a chip
 * driver's blitter, where there is one) */
static void t_blits8(IDirectDraw *dd, DWORD mem)
{
    IDirectDrawSurface *a = mk_surface(dd, 64, 32, 8, mem);
    IDirectDrawSurface *b = mk_surface(dd, 64, 32, 8, mem);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
    CHECK(d.lPitch >= 64 && (d.ddsCaps.dwCaps & mem), "pitch %d caps %x", (int)d.lPitch, (unsigned)d.ddsCaps.dwCaps);
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    HR(IDirectDrawSurface_Lock(a, NULL, &d, DDLOCK_WAIT, NULL), DDERR_SURFACEBUSY);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            p[y * pitch + x] = (BYTE)(x + y * 3);
    unlock(a);
    HR(IDirectDrawSurface_Unlock(a, NULL), DDERR_NOTLOCKED);
    if (on_w98rw) {
        /* A read through the old interface must leave the surface stamp
         * alone. A later write must advance it even with zero flags. */
        IDirectDrawSurface4 *a4 = NULL;
        HR(IDirectDrawSurface_QueryInterface(a, &IID_IDirectDrawSurface4, (void **)&a4), DD_OK);
        DWORD before, after;
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &before), DD_OK);
        RECT area = { 1, 2, 7, 4 };
        HR(IDirectDrawSurface_Lock(a, &area, &d, DDLOCK_READONLY | DDLOCK_WAIT, NULL), DD_OK);
        CHECK(*(BYTE *)d.lpSurface == 7 && d.lPitch == pitch, "read-only subrectangle");
        HR(IDirectDrawSurface_Unlock(a, d.lpSurface), DD_OK);
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &after), DD_OK);
        CHECK(before == after, "read-only lock changed the surface");
        HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
        CHECK(!(d.dwFlags & DDSD_LPSURFACE), "lock address leaked into GetSurfaceDesc");
        HR(IDirectDrawSurface_Lock(a, NULL, &d, 0, NULL), DD_OK);
        unlock(a);
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &after), DD_OK);
        CHECK(before != after, "write lock left a stale stamp");
        IDirectDrawSurface4_Release(a4);
    }
    RECT r = { 8, 4, 24, 12 };
    fill(b, NULL, 7);
    fill(b, &r, 5);
    CHECK(px(b, 8, 4, 1) == 5 && px(b, 23, 11, 1) == 5 && px(b, 24, 11, 1) == 7 && px(b, 7, 4, 1) == 7, "colour fill");
    /* copy */
    RECT sr = { 0, 0, 16, 8 };
    HR(IDirectDrawSurface_BltFast(b, 40, 20, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 40, 20, 1) == 0 && px(b, 45, 22, 1) == 5 + 6 && px(b, 55, 27, 1) == 15 + 21, "BltFast copy");
    HR(IDirectDrawSurface_BltFast(b, 50, 30, a, &sr, DDBLTFAST_WAIT), DDERR_INVALIDRECT);
    /* source colour key: value 3 is transparent */
    DDCOLORKEY k = { 3, 3 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 200);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(px(b, 3, 0, 1) == 200 && px(b, 0, 1, 1) == 200 && px(b, 4, 0, 1) == 4 && px(b, 2, 0, 1) == 2, "source colour key");
    /* stretch 16x8 -> 32x16, nearest */
    fill(b, NULL, 0);
    RECT dr = { 0, 0, 32, 16 };
    HR(IDirectDrawSurface_Blt(b, &dr, a, &sr, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(b, 0, 0, 1) == 0 && px(b, 1, 1, 1) == 0 && px(b, 2, 0, 1) == 1 && px(b, 31, 15, 1) == 15 + 21, "stretch");
    /* mirror left-right */
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
    RECT d2 = { 0, 0, 16, 8 };
    HR(IDirectDrawSurface_Blt(b, &d2, a, &sr, DDBLT_DDFX | DDBLT_WAIT, &fx), DD_OK);
    CHECK(px(b, 0, 0, 1) == 15 && px(b, 15, 0, 1) == 0, "mirror");
    if (on_w98rw) {
        HR(IDirectDrawSurface_BltFast(b, 0x7FFFFFFFu, 0, a, &sr, 0), DDERR_INVALIDRECT);
        HR(IDirectDrawSurface_BltFast(b, 0, ~0u, a, &sr, 0), DDERR_INVALIDRECT);
        DDCOLORKEY src = { 3, 5 }, dst = { 100, 102 };
        HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &src), DD_OK);
        HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT | DDCKEY_COLORSPACE, &dst), DD_OK);
        p = lock(b, NULL);
        for (int x = 0; x < 16; x++)
            p[x] = (BYTE)(99 + x % 5);
        unlock(b);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY), DD_OK);
        CHECK(px(b, 0, 0, 1) == 99 && px(b, 1, 0, 1) == 1 && px(b, 2, 0, 1) == 2 &&
              px(b, 3, 0, 1) == 102 && px(b, 8, 0, 1) == 8 && px(b, 9, 0, 1) == 103, "combined key ranges");
        fill(b, NULL, 200);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 2, 0, 1) == 2 && px(b, 3, 0, 1) == 200 && px(b, 4, 0, 1) == 200 &&
              px(b, 5, 0, 1) == 200 && px(b, 6, 0, 1) == 6, "source key range endpoints");
        fx.ddckSrcColorkey.dwColorSpaceLowValue = 10;
        fx.ddckSrcColorkey.dwColorSpaceHighValue = 12;
        fx.ddckDestColorkey.dwColorSpaceLowValue = 199;
        fx.ddckDestColorkey.dwColorSpaceHighValue = 201;
        fill(b, NULL, 200);
        HR(IDirectDrawSurface_Blt(b, &dr, a, &sr, DDBLT_DDFX | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDESTOVERRIDE, &fx), DD_OK);
        CHECK(px(b, 5, 0, 1) == 13 && px(b, 6, 0, 1) == 200 && px(b, 11, 0, 1) == 200 &&
              px(b, 12, 0, 1) == 9 && px(b, 22, 0, 1) == 4, "mirrored key overrides");
        HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &src), DD_OK);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, 0), DD_OK);
        HR(IDirectDrawSurface_BltFast(b, 2, 0, b, &sr, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 4, 0, 1) == 2 && px(b, 5, 0, 1) == 5 && px(b, 7, 0, 1) == 7 &&
              px(b, 8, 0, 1) == 6, "overlapping keyed sprite");
    }
    /* overlapping copy inside one surface */
    RECT o = { 0, 0, 32, 8 };
    HR(IDirectDrawSurface_BltFast(a, 4, 2, a, &o, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 4, 2, 1) == 0 && px(a, 35, 9, 1) == 31 + 21, "overlapping copy");
    RECT o2 = { 8, 4, 40, 12 };     /* and the other way: the destination before the source */
    HR(IDirectDrawSurface_BltFast(a, 2, 1, a, &o2, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 2, 1, 1) == 4 + 6 && px(a, 33, 8, 1) == 39 + 33, "overlapping copy backwards gave %u %u",
          (unsigned)px(a, 2, 1, 1), (unsigned)px(a, 33, 8, 1));
    RECT bad = { 0, 0, 65, 8 };
    HR(IDirectDrawSurface_Blt(b, &bad, a, &sr, DDBLT_WAIT, NULL), DDERR_INVALIDRECT);
    /* GDI on the surface: red is 249 in the system palette */
    HDC dc;
    HR(IDirectDrawSurface_GetDC(b, &dc), DD_OK);
    HR(IDirectDrawSurface_Lock(b, NULL, &d, DDLOCK_WAIT, NULL), DDERR_SURFACEBUSY);
    HBRUSH br = CreateSolidBrush(RGB(255, 0, 0));
    RECT gr = { 2, 2, 10, 6 };
    FillRect(dc, &gr, br);
    DeleteObject(br);
    HR(IDirectDrawSurface_ReleaseDC(b, dc), DD_OK);
    CHECK(px(b, 2, 2, 1) == 249 && px(b, 10, 6, 1) != 249, "GetDC FillRect gave %u", (unsigned)px(b, 2, 2, 1));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

static void t_missing_keys(IDirectDraw *dd)
{
    IDirectDrawSurface *a = mk_surface(dd, 8, 2, 8, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 8, 2, 8, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY key = { 3, 3 };
    fill(a, NULL, 3);
    fill(b, NULL, 9);
    for (int i = 0; i < 2; i++) {
        IDirectDrawSurface *s = i ? b : a;
        DWORD which = i ? DDCKEY_DESTBLT : DDCKEY_SRCBLT;
        DWORD blt = i ? DDBLT_KEYDEST : DDBLT_KEYSRC;
        DWORD fast = i ? DDBLTFAST_DESTCOLORKEY : DDBLTFAST_SRCCOLORKEY;
        for (int j = 0; j < 2; j++) {
            if (j) {
                HR(IDirectDrawSurface_SetColorKey(s, which, &key), DD_OK);
                HR(IDirectDrawSurface_SetColorKey(s, which, NULL), DD_OK);
            }
            DDCOLORKEY read;
            HR(IDirectDrawSurface_GetColorKey(s, which, &read), DDERR_NOCOLORKEY);
            HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT | blt, NULL), DDERR_INVALIDPARAMS);
            HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_WAIT | fast), DDERR_INVALIDPARAMS);
            CHECK(px(b, 0, 0, 1) == 9 && px(b, 7, 1, 1) == 9, "missing key wrote pixels");
        }
    }
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.ddckSrcColorkey = key;
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT | DDBLT_KEYSRCOVERRIDE, &fx), DD_OK);
    CHECK(px(b, 0, 0, 1) == 9, "source override without stored key");
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &key), DD_OK);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYSRC | DDBLT_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    CHECK(px(b, 0, 0, 1) == 9, "invalid combination wrote pixels");
    DWORD both = DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY | DDBLTFAST_WAIT;
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, both), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "BltFast with both flags and only a source key");
    fill(b, NULL, 9);
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, &key), DD_OK);
    fx.ddckDestColorkey = key;
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, both), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "BltFast with both flags and both single keys");
    fill(b, NULL, 9);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "plain copy ignored stored keys");
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
}

/* Source coordinates observed on the Windows 98 SE HEL. In particular
 * a 6-to-4 reduction starts at column zero but ends at column five. */
static void t_stretch_samples(IDirectDraw *dd, int bytes)
{
    static const struct {
        int side, key;
        DWORD mirror;
        const char *columns, *rows;
    } cases[] = {
        { 8, 0, 0, "7", "7" },
        { 8, 1, 0, "4", "4" },
        { 6, 0, 0, "0245", "0235" },
        { 8, 0, 0, "12467", "12457" },
        { 8, 1, 0, "02356", "02356" },
        { 8, 1, 0, "146", "146" },
        { 7, 0, 0, "0012334556", "0112334556" },
        { 7, 1, 0, "0112334556", "0112334556" },
        { 8, 0, 0, "0011223344556677", "0246" },
        { 8, 0, DDBLTFX_MIRRORLEFTRIGHT, "64310", "0246" },
        { 8, 0, DDBLTFX_MIRRORUPDOWN, "01346", "6420" },
        { 8, 1, DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN, "64310", "64310" }
    };
    IDirectDrawSurface *src = mk_surface(dd, 10, 10, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 20, 14, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            DWORD v = 1 + x + 8 * y;
            memcpy(p + (y + 1) * pitch + (x + 1) * bytes, &v, (unsigned)bytes);
        }
    unlock(src);
    DDCOLORKEY key = { 19, 19 };
    HR(IDirectDrawSurface_SetColorKey(src, DDCKEY_SRCBLT, &key), DD_OK);
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int side = cases[i].side;
        RECT sr = { 1, 1, 1 + side, 1 + side };
        RECT dr = { 2, 2, 2 + lstrlenA(cases[i].columns), 2 + lstrlenA(cases[i].rows) };
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwDDFX = cases[i].mirror;
        DWORD flags = DDBLT_WAIT | (cases[i].key ? DDBLT_KEYSRC : 0) | (fx.dwDDFX ? DDBLT_DDFX : 0);
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_Blt(dst, &dr, src, &sr, flags, &fx), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 14; y++)
            for (int x = 0; x < 20; x++) {
                DWORD want = 0xEE, got = 0;
                if (x >= 2 && x < dr.right && y >= 2 && y < dr.bottom) {
                    want = 1 + (cases[i].columns[x - 2] - '0') + 8 * (cases[i].rows[y - 2] - '0');
                    if (cases[i].key && want == key.dwColorSpaceLowValue)
                        want = 0xEE;
                }
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "stretch case %u at %d bpp changed %d wrong pixels", i, 8 * bytes, bad);
    }
    RECT from = { 1, 1, 9, 9 }, odd = { 3, 1, 8, 6 };
    HR(IDirectDrawSurface_Blt(dst, &odd, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 1, bytes) == 10 && px(dst, 4, 1, bytes) == (bytes == 2 ? 10u : 11u) &&
          px(dst, 7, 1, bytes) == (bytes == 2 ? 15u : 16u), "odd stretch origin at %d bpp", 8 * bytes);

    /* Project [1,9) from an 11-pixel destination onto five source
     * pixels. SE stretches [0,4), or [1,5) with both axes reversed. */
    struct { RGNDATAHEADER h; RECT r; } region = { 0 };
    region.h.dwSize = sizeof region.h;
    region.h.iType = RDH_RECTANGLES;
    region.h.nCount = 1;
    region.h.nRgnSize = sizeof region.r;
    region.h.rcBound = region.r = (RECT){ 3, 3, 11, 11 };
    IDirectDrawClipper *clip = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &clip, NULL), DD_OK);
    HR(IDirectDrawClipper_SetClipList(clip, (RGNDATA *)&region, 0), DD_OK);
    RECT five = { 1, 1, 6, 6 }, eleven = { 2, 2, 13, 13 };
    for (int mirror = 0; mirror <= 1; mirror++) {
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN;
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_SetClipper(dst, clip), DD_OK);
        DWORD flags = DDBLT_WAIT | DDBLT_KEYSRC | (mirror ? DDBLT_DDFX : 0);
        HR(IDirectDrawSurface_Blt(dst, &eleven, src, &five, flags, &fx), DD_OK);
        HR(IDirectDrawSurface_SetClipper(dst, NULL), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 14; y++)
            for (int x = 0; x < 20; x++) {
                DWORD want = 0xEE, got = 0;
                if (x >= 3 && x < 11 && y >= 3 && y < 11) {
                    int u = (x - 3) / 2, v = (y - 3) / 2;
                    want = mirror ? 1 + (4 - u) + 8 * (4 - v) : 1 + u + 8 * v;
                    if (want == key.dwColorSpaceLowValue)
                        want = 0xEE;
                }
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "clipped stretch at %d bpp, mirror %d: %d wrong pixels", 8 * bytes, mirror, bad);
    }
    IDirectDrawClipper_Release(clip);
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);

    /* Cross a column table boundary. A new strip must keep the same
     * source origin and rounding as the first strip. */
    if (bytes == 2) {
        src = mk_surface(dd, 2053, 1, 16, DDSCAPS_SYSTEMMEMORY);
        dst = mk_surface(dd, 1031, 1, 16, DDSCAPS_SYSTEMMEMORY);
        WORD *row = (WORD *)lock(src, NULL);
        for (int x = 0; x < 2053; x++)
            row[x] = (WORD)x;
        unlock(src);
        HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
        row = (WORD *)lock(dst, NULL);
        int bad = -1;
        for (int x = 0; x < 1031 && bad < 0; x++)
            if (row[x] != (x * 2053 + 2053 - 1031 / 2 - !x) / 1031)
                bad = x;
        unlock(dst);
        CHECK(bad < 0, "wide stretch: pixel %d", bad);
        IDirectDrawSurface_Release(dst);
        IDirectDrawSurface_Release(src);
    }
}

/* Unaligned starts, complete MMX blocks and scalar tails. Check both
 * output rows of every input row, including the untouched border. */
static void t_double(IDirectDraw *dd, int bytes)
{
    IDirectDrawSurface *src = mk_surface(dd, 21, 5, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 41, 9, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 21; x++) {
            int v = y * 21 + x;
            if (bytes == 1) p[y * pitch + x] = (BYTE)v;
            else ((WORD *)(p + y * pitch))[x] = (WORD)(0xA500 + v);
        }
    unlock(src);
    for (int w = 1; w <= 19; w++) {
        RECT sr = { 1, 1, 1 + w, 4 }, dr = { 1, 1, 1 + 2*w, 7 };
        fill(dst, NULL, 0);
        HR(IDirectDrawSurface_Blt(dst, &dr, src, &sr, DDBLT_WAIT, NULL), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 9; y++)
            for (int x = 0; x < 41; x++) {
                int want = 0;
                if (x >= 1 && x < dr.right && y >= 1 && y < dr.bottom)
                    want = (bytes == 1 ? 0 : 0xA500) + (1 + (y - 1) / 2) * 21 + 1 + (x - 1) / 2;
                int got = bytes == 1 ? p[y * pitch + x] : ((WORD *)(p + y * pitch))[x];
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "2x stretch at %d bpp width %d changed %d wrong pixels", bytes * 8, w, bad);
    }
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}
