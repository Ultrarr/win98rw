/* DDRAW.DLL for win98rw: Blt and BltFast. The checks and the clipping are
 * here; the chip, a hosted driver (hal_blt) or the HEL (hel_blt) copies.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* games call it for every sprite: full optimisation */
#pragma GCC optimize("O2")
#include "surf.h"

static HRESULT hal_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr,
                       DWORD flags, const DDBLTFX *fx)
{
    DDHAL_BLTDATA b;
    blt_packet(&b, d, dr, s, sr, flags, fx);
    ddrv->surf.Blt(&b);
    return b.ddRVal;
}

/* A stored key and an override are alternatives on each side. Check
 * them before clipping or handing any pixels to the HAL. SE rejects
 * an unsupported destination override even before looking up keys. */
static HRESULT check_blt_keys(const struct surface *d, const struct surface *s, DWORD flags)
{
    int no_dest = (flags & (DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE)) &&
                  !(blt_key_caps(s ? s->lcl.ddsCaps.dwCaps & d->lcl.ddsCaps.dwCaps : 0) & DDCKEYCAPS_DESTBLT);
    if (no_dest && (flags & DDBLT_KEYDESTOVERRIDE))
        return DDERR_NOCOLORKEYHW;
    if ((flags & DDBLT_KEYSRC) && ((flags & DDBLT_KEYSRCOVERRIDE) || !s || !(s->desc.dwFlags & DDSD_CKSRCBLT)))
        return DDERR_INVALIDPARAMS;
    if ((flags & DDBLT_KEYDEST) && ((flags & DDBLT_KEYDESTOVERRIDE) || !(d->desc.dwFlags & DDSD_CKDESTBLT)))
        return DDERR_INVALIDPARAMS;
    return no_dest ? DDERR_NOCOLORKEYHW : DD_OK;
}

/* The card may draw on it or read it: not so with our system memory. */
static int cards_reach(const struct surface *s)
{
    return s && (s->in_vram || s->is_primary || s->client_mem || (s->lcl.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY));
}

/* GDI's pointer is off the part of the screen that a copy touches */
static inline int pointer_hold(const struct surface *d, const RECT *dr, const struct surface *s, const RECT *sr)
{
    int to = gdi_page(d), from = gdi_page(s);
    if (to || from)
        hel_pointer(to && from ? NULL : to ? dr : sr);
    return to || from;
}

/* after a copy or fill, whose result is hr */
static inline HRESULT finish(struct surface *d, const RECT *dr, HRESULT hr, int held, int how)
{
    if (SUCCEEDED(hr)) {
        d->copy_mask = 0;
        TOUCH(d);
        SHOWN(d, dr);
        if (d->ovl_on)
            ovl_changed(d, 0);
    }
    if (held)
        hel_pointer_back();
    if (dd_fps && SUCCEEDED(hr))
        fps_updated(d, dr, how);
    return hr;
}

/* The chip can decline a request even on two video surfaces. Wait for
 * its previous operation before letting the CPU touch either surface. */
static inline HRESULT chip_or_hel(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr,
                                  DWORD flags, const DDBLTFX *fx, struct blt_keys keys)
{
    if (chip_blt(d, dr, s, sr, flags, fx, keys))
        return DD_OK;
    dd_sync();
    return hel_blt(d, dr, s, sr, flags, fx, keys, NULL);
}

static HRESULT do_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr,
                      DWORD flags, const DDBLTFX *fx, struct clip_iter *clips)
{
    struct blt_keys keys = blt_keys(d, s, flags, fx);
    /* An inline key on a single-colour device compares the low
     * value. Leave stored ranges and the caller's DDBLTFX untouched. */
    DDBLTFX single;
    if (((flags & DDBLT_KEYSRCOVERRIDE) && key_range(keys.src)) ||
        ((flags & DDBLT_KEYDESTOVERRIDE) && key_range(keys.dst))) {
        DWORD caps = blt_key_caps(s ? s->lcl.ddsCaps.dwCaps & d->lcl.ddsCaps.dwCaps : 0);
        single = *fx;
        if ((flags & DDBLT_KEYSRCOVERRIDE) && !(caps & DDCKEYCAPS_SRCBLTCLRSPACE))
            single.ddckSrcColorkey.dwColorSpaceHighValue = single.ddckSrcColorkey.dwColorSpaceLowValue;
        if ((flags & DDBLT_KEYDESTOVERRIDE) && !(caps & DDCKEYCAPS_DESTBLTCLRSPACE))
            single.ddckDestColorkey.dwColorSpaceHighValue = single.ddckDestColorkey.dwColorSpaceLowValue;
        fx = &single;
        keys = blt_keys(d, s, flags, fx);
    }
    HRESULT hr;
    int held = pointer_hold(d, dr, s, sr);
    /* No driver draws into system memory, and a single hardware
     * comparison cannot represent a colour range. */
    if (ddrv == &hel || !(d->lcl.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) || clips ||
        key_range(keys.src) || key_range(keys.dst)) {
        if (ddrv != &hel && (cards_reach(d) || cards_reach(s)))
            dd_sync();
        hr = hel_blt(d, dr, s, sr, flags, fx, keys, clips);
    } else if (ddrv == &chip)
        hr = chip_or_hel(d, dr, s, sr, flags, fx, keys);
    else
        hr = hal_blt(d, dr, s, sr, flags, fx);
    return finish(d, dr, hr, held, s ? FPS_DRAWN : FPS_CLEARED);
}

/* The GDI pixel converters understand these packed RGB layouts. */
static int dib_rgb(const DDPIXELFORMAT *f)
{
    if (!(f->dwFlags & DDPF_RGB) || (f->dwFlags & (DDPF_FOURCC | DDPF_ZBUFFER)))
        return 0;
    switch (f->dwRGBBitCount) {
    case 8: return 1;
    case 16: return f->dwBBitMask == 0x1F && ((f->dwRBitMask == 0xF800 && f->dwGBitMask == 0x7E0) ||
                                               (f->dwRBitMask == 0x7C00 && f->dwGBitMask == 0x3E0));
    case 24: case 32: return f->dwRBitMask == 0xFF0000 && f->dwGBitMask == 0xFF00 && f->dwBBitMask == 0xFF;
    default: return 0;
    }
}

/* a windowed program blits to the primary through its window's clipper:
 * GDI draws, so the parts of the window that others cover stay covered.
 * A picture in video memory that the chip can copy as it is goes piece by
 * piece instead (OpenGL drivers show every frame so). */
static int chip_copies(const struct surface *d, const RECT *dr, const struct surface *s, const RECT *sr)
{
    return ddrv != &hel && s->in_vram && (d->lcl.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) &&
           same_format(&d->desc.ddpfPixelFormat, &s->desc.ddpfPixelFormat) &&
           dr->right - dr->left == sr->right - sr->left && dr->bottom - dr->top == sr->bottom - sr->top;
}

static int gdi_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr)
{
    HWND hwnd = d->clip->hwnd;
    POINT o = { 0, 0 };
    if (!ClientToScreen(hwnd, &o))
        return 0;
    HDC wdc = GetDC(hwnd);
    if (!wdc)
        return 0;
    struct surface_dib bi;
    describe_dib(s, &bi);
    int x = dr->left - o.x, y = dr->top - o.y, w = dr->right - dr->left, h = dr->bottom - dr->top;
    int sw = sr->right - sr->left, sh = sr->bottom - sr->top;
    int ok = 0;
    LONG pitch = ((bi.h.biWidth * bi.h.biBitCount + 31) / 32) * 4;
    struct bsurf px = bits_of(s);
    int open = pixels_open(s, &px);
    if (!bi.screen_pal && pitch == px.pitch) {
        /* The usual case needs neither a temporary DC nor a bitmap handle. */
        ok = StretchDIBits(wdc, x, y, w, h, sr->left, sr->top, sw, sh, px.bits,
                           (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) > 0;
    } else {
        HBITMAP bmp, old;
        HDC sdc = make_dc(&px, &bi, &bmp, &old);
        if (sdc) {
            ok = StretchBlt(wdc, x, y, w, h, sdc, sr->left, sr->top, sw, sh, SRCCOPY) != 0;
            free_dc(sdc, bmp, old);
        }
    }
    if (open)
        pixels_close(s);
    ReleaseDC(hwnd, wdc);
    return ok;
}

#define BLT_KNOWN (DDBLT_ALPHADEST | DDBLT_ALPHASRC | DDBLT_ASYNC | DDBLT_COLORFILL | DDBLT_DDFX | \
                   DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHADESTCONSTOVERRIDE | \
                   DDBLT_DDROPS | DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE | DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE | \
                   DDBLT_ROP | DDBLT_ROTATIONANGLE | DDBLT_ZBUFFER | DDBLT_WAIT | DDBLT_DEPTHFILL | \
                   DDBLT_DONOTWAIT | 0x00000000)

HRESULT WINAPI s_Blt(void *This, RECT *drect, void *src_iface, RECT *srect, DWORD flags, DDBLTFX *fx)
{
    DD_LOCK();
    struct surface *d = surf_quick(This);
    struct surface *s = surf_quick(src_iface);
    ALIVE(d);
    if (src_iface && !s)
        return DDERR_INVALIDPARAMS;
    if (s && !s->dd)
        return DDERR_SURFACELOST;
    if ((flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL | DDBLT_ROP | DDBLT_DDFX | DDBLT_KEYSRCOVERRIDE |
                  DDBLT_KEYDESTOVERRIDE | DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHADESTCONSTOVERRIDE)) &&
        (!fx || fx->dwSize != sizeof *fx))
        return DDERR_INVALIDPARAMS;
    if ((flags & DDBLT_COLORFILL) && (flags & DDBLT_DEPTHFILL))
        return DDERR_INVALIDPARAMS;
    if ((flags & DDBLT_DDFX) && (fx->dwDDFX & (DDBLTFX_ROTATE90 | DDBLTFX_ROTATE180 | DDBLTFX_ROTATE270)))
        return DDERR_NOROTATIONHW;
    if (surf_lost(d) || (s && surf_lost(s)))
        return DDERR_SURFACELOST;
    if (d->locked || d->dc || (s && (s->locked || s->dc)))
        return DDERR_SURFACEBUSY;
    d3d_sync(d);
    if (s)
        d3d_sync(s);
    int fill = (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) ||
               ((flags & DDBLT_ROP) && (fx->dwROP == BLACKNESS || fx->dwROP == WHITENESS));
    if (!fill && !s)
        return DDERR_INVALIDPARAMS;
    if (d->desc.ddpfPixelFormat.dwRGBBitCount < 8 && !is_dxt(d)) {
        if (!d->in_vram || d->desc.ddpfPixelFormat.dwFlags != DDPF_ALPHA)
            return DDERR_UNSUPPORTED;
        /* SE returns this error for a packed alpha copy and leaves the
         * pixels alone. Only the driver can fill these surfaces. */
        if (!fill && s->in_vram && same_format(&d->desc.ddpfPixelFormat, &s->desc.ddpfPixelFormat))
            return DDERR_EXCEPTION;
        if (!(flags & DDBLT_COLORFILL))
            return DDERR_UNSUPPORTED;
    }
    RECT dr = drect ? *drect : whole(d), sr = { 0, 0, 0, 0 };
    if (!fill) {
        sr = srect ? *srect : whole(s);
        if (!rect_ok(&sr, s))
            return DDERR_INVALIDRECT;
    }
    if (dr.left >= dr.right || dr.top >= dr.bottom)
        return DDERR_INVALIDRECT;
    if (flags & (DDBLT_KEYSRC | DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE)) {
        HRESULT hr = check_blt_keys(d, s, flags);
        if (FAILED(hr))
            return hr;
    }
    flags &= BLT_KNOWN;
    if (!fill && dd_creation != DDCREATE_HARDWAREONLY && d->clip && d->is_primary &&
        !disp_owned && d->clip->hwnd && !d->clip->list && !chip_copies(d, &dr, s, &sr) &&
        !(flags & ~(DDBLT_WAIT | DDBLT_DONOTWAIT | DDBLT_ASYNC | DDBLT_ROP | DDBLT_DDFX)) &&
        (!(flags & DDBLT_ROP) || fx->dwROP == SRCCOPY) && (!(flags & DDBLT_DDFX) || !fx->dwDDFX) &&
        dib_rgb(&s->desc.ddpfPixelFormat) && dib_rgb(&d->desc.ddpfPixelFormat)) {
        if (!gdi_blt(d, &dr, s, &sr))
            return DDERR_GENERIC;
        TOUCH(d);
        return DD_OK;
    }
    /* the HEL converts only from and to DXTn */
    if (!fill && !same_format(&d->desc.ddpfPixelFormat, &s->desc.ddpfPixelFormat) && !dxt_converts(d, s))
        return DDERR_UNSUPPORTED;
    if (!d->clip) {
        if (!rect_ok(&dr, d))
            return DDERR_INVALIDRECT;
        return do_blt(d, &dr, s, &sr, flags, fx, NULL);
    }
    /* clip: each piece of the destination with its part of the source */
    if (!d->clip->hwnd && !d->clip->list)
        return DDERR_NOCLIPLIST;        /* as Windows 98 SE */
    RECT bound = whole(d), p;
    if (!rc_and(&bound, &bound, &dr))
        return DD_OK;
    struct clip_iter it;
    clip_begin(&it, d->clip, &bound);
    /* Project each visible piece from the original rectangles. Overlapping
     * copies also need one stable source image across all pieces. */
    if (!fill) {
        RECT overlap;
        if ((DWORD)dr.right - (DWORD)dr.left != (DWORD)(sr.right - sr.left) ||
            (DWORD)dr.bottom - (DWORD)dr.top != (DWORD)(sr.bottom - sr.top) ||
            ((flags & DDBLT_DDFX) && (fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN))) ||
            (s->bits == d->bits && rc_and(&overlap, &sr, &bound)))
            return do_blt(d, &dr, s, &sr, flags, fx, &it);
    }
    while (clip_next(&it, &p)) {
        RECT q = sr;
        if (!fill) {
            q = p;
            rc_off(&q, sr.left - dr.left, sr.top - dr.top);
        }
        HRESULT hr = do_blt(d, &p, s, &q, flags, fx, NULL);
        if (FAILED(hr))
            return hr;
    }
    return DD_OK;
}

HRESULT WINAPI s_BltFast(void *This, DWORD x, DWORD y, void *src_iface, RECT *srect, DWORD trans)
{
    DD_LOCK();
    struct surface *d = surf_quick(This);
    struct surface *s = surf_quick(src_iface);
    ALIVE(d);
    if (!s)
        return DDERR_INVALIDPARAMS;
    if (!s->dd)
        return DDERR_SURFACELOST;
    if (trans & ~(DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY | DDBLTFAST_WAIT | DDBLTFAST_DONOTWAIT))
        return DDERR_INVALIDPARAMS;
    if (surf_lost(d) || surf_lost(s))
        return DDERR_SURFACELOST;
    if (d->locked || d->dc || s->locked || s->dc)
        return DDERR_SURFACEBUSY;
    d3d_sync(d);
    d3d_sync(s);
    if ((!same_format(&d->desc.ddpfPixelFormat, &s->desc.ddpfPixelFormat) || d->desc.ddpfPixelFormat.dwRGBBitCount < 8) &&
        !dxt_converts(d, s))
        return DDERR_UNSUPPORTED;
    RECT sr = srect ? *srect : whole(s);
    if (!rect_ok(&sr, s))
        return DDERR_INVALIDRECT;
    if (d->clip)
        return DDERR_BLTFASTCANTCLIP;   /* as Windows 98 SE */
    DWORD w = (DWORD)(sr.right - sr.left), h = (DWORD)(sr.bottom - sr.top);
    if (x >= d->desc.dwWidth || y >= d->desc.dwHeight || w > d->desc.dwWidth - x || h > d->desc.dwHeight - y)
        return DDERR_INVALIDRECT;
    RECT dr = { (LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h) };
    DWORD flags = (trans & DDBLTFAST_WAIT) ? DDBLT_WAIT : (trans & DDBLTFAST_DONOTWAIT) ? DDBLT_DONOTWAIT : 0;
    switch (trans & (DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY)) {
    case DDBLTFAST_SRCCOLORKEY:
        flags |= DDBLT_KEYSRC;
        break;
    case DDBLTFAST_DESTCOLORKEY:
        flags |= DDBLT_KEYDEST;
        break;
    case DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY:
        /* SE treats this as a plain copy in system memory and rejects
         * it between video surfaces. Keep the HEL range extension. */
        if ((s->desc.dwFlags & DDSD_CKSRCBLT) && (d->desc.dwFlags & DDSD_CKDESTBLT) &&
            (key_range(&s->desc.ddckCKSrcBlt) || key_range(&d->desc.ddckCKDestBlt)))
            flags |= DDBLT_KEYSRC | DDBLT_KEYDEST;
        else if (s->lcl.ddsCaps.dwCaps & d->lcl.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY)
            return DDERR_UNSUPPORTED;
        break;
    }
    if (flags & (DDBLT_KEYSRC | DDBLT_KEYDEST)) {
        HRESULT hr = check_blt_keys(d, s, flags);
        if (FAILED(hr))
            return hr;
        /* Unlike Blt, BltFast sends the destination's own key to the HAL. */
        if ((flags & DDBLT_KEYDEST) && native_active()) {
            DDBLTFX fx = { 0 };
            fx.dwSize = sizeof fx;
            fx.ddckDestColorkey = d->desc.ddckCKDestBlt;
            return do_blt(d, &dr, s, &sr, (flags & ~DDBLT_KEYDEST) | DDBLT_KEYDESTOVERRIDE, &fx, NULL);
        }
    }
    /* Games that keep their pictures in video memory make a hundred or
     * more of these a frame (Worms Armageddon). */
    if (d->lcl.ddsCaps.dwCaps & s->lcl.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) {
        if (ddrv == &chip) {
            struct blt_keys keys = blt_keys(d, s, flags, NULL);
            if (!keys.dst && !key_range(keys.src)) {
                int held = pointer_hold(d, &dr, s, &sr);
                HRESULT hr = chip_or_hel(d, &dr, s, &sr, flags, NULL, keys);
                return finish(d, &dr, hr, held, FPS_DRAWN);
            }
        } else if (native_copies(s, flags)) {
            int held = pointer_hold(d, &dr, s, &sr);
            HRESULT hr;
            if (native_copy(d, &dr, s, &sr, flags, &hr))
                return finish(d, &dr, hr, held, FPS_DRAWN);
            if (held)
                hel_pointer_back();
        }
    }
    return do_blt(d, &dr, s, &sr, flags, NULL, NULL);
}

HRESULT WINAPI s_BltBatch(void *This, DDBLTBATCH *b, DWORD n, DWORD flags) { return DDERR_UNSUPPORTED; }
