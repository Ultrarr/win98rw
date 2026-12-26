/* DDRAW.DLL for win98rw: the HEL's Blt. It decides which of the blitters in
 * blt.c a call needs, with the rules of Windows 98 SE's HEL for keys,
 * raster operations and FourCC textures, and waits for the card first
 * where it may still draw.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* games call it for every sprite: full optimisation */
#pragma GCC optimize("O2")
#include "dd.h"

/* System memory Blts share the selected formats across DirectDraw
 * objects. See the 32 bpp comparison in docs/cleanroom/ati-base.md. */
DWORD hel_image_depth, hel_selected_depth;

static DWORD key_mask(struct surface *s)
{
    const DDPIXELFORMAT *f = &s->desc.ddpfPixelFormat;
    switch (f->dwRGBBitCount) {
    case 8: return 0xFF;
    case 16: return 0xFFFF;
    case 24: return 0xFFFFFF;
    default: return (f->dwFlags & DDPF_RGB) && f->dwRBitMask ? f->dwRBitMask | f->dwGBitMask | f->dwBBitMask : 0xFFFFFFFF;
    }
}

/* The effective mask on SE depends on offscreen creation, mirrors
 * and overlap, even on another pair. Only an ordinary copy of the
 * entire source reuses or replaces its remembered comparison. */
static DWORD source_mask(struct surface *s, DWORD *key, int whole)
{
    DWORD mask = 0xFFFFFF;
    if (hel_image_depth == 32 && hel_selected_depth != 8) {
        /* On an indexed desktop the observed bits match the first
         * six WORD indices of an identity DIB_PAL_COLORS table read
         * as three DWORD masks. */
        if (dd_mode.dwBPP == 8)
            mask = MAKELONG(0, 1) | MAKELONG(2, 3) | MAKELONG(4, 5);
        else
            mask = dd_mode.dwRBitMask | dd_mode.dwGBitMask | dd_mode.dwBBitMask;
    }
    if (!whole)
        return mask;
    *key &= mask;
    if (s->copy_mask == 0 || s->copy_key != *key) {
        s->copy_key = *key;
        s->copy_mask = mask;
    }
    return s->copy_mask;
}

/* A hosted HAL may return from Blt while the card is still writing.
 * Even an asynchronous software copy must not race those writes. As
 * for Lock, read the clock only on a busy reply and bound the wait. */
static HRESULT wait_for_blt(struct surface *s)
{
    DDHAL_GETBLTSTATUSDATA status = { &dd_gbl, &s->lcl, DDGBS_ISBLTDONE, DD_OK, NULL };
    DWORD handled = ddrv->surf.GetBltStatus((void *)&status);
    UNTIL_DRAWN(handled, status.ddRVal, ddrv->surf.GetBltStatus((void *)&status));
    return status.ddRVal == DDERR_UNSUPPORTED ? DD_OK : status.ddRVal;
}

/* The driver's Lock waits until the chip has drawn everything into the
 * surface, triangles too, which GetBltStatus does not count. A driver may
 * also keep a texture in an order of its own (BASE for the Rage Pro tiles
 * some): its Lock gives rows and its Unlock puts them back, so the CPU
 * reaches the texels only between the two. */
int pixels_open(struct surface *s, struct bsurf *b)
{
    if (!s->in_vram || !native_active())
        return 0;
    DDHAL_LOCKDATA l = { &dd_gbl, &s->lcl, FALSE, { 0, 0, 0, 0 }, NULL, DD_OK, NULL, DDLOCK_WAIT };
    ddrv->surf.Lock(&l);
    if (FAILED(l.ddRVal) || !l.lpSurfData)
        return 0;
    b->bits = l.lpSurfData;
    b->pitch = s->gbl.lPitch;
    return 1;
}

void pixels_close(struct surface *s)
{
    DDHAL_UNLOCKDATA u = { &dd_gbl, &s->lcl, DD_OK, NULL };
    ddrv->surf.Unlock(&u);
}

/* A blit with a FourCC texture in system memory. SE does not fill them.
 * YUV ones are only written whole. S_FALSE: an ordinary copy. */
static HRESULT fourcc_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
                          const DDBLTFX *fx, struct clip_iter *clips)
{
    DWORD mirror = 0;
    if (!s || (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)))
        return DDERR_UNSUPPORTED;
    if ((flags & DDBLT_ROP) && fx->dwROP != SRCCOPY)
        return fx->dwROP == BLACKNESS || fx->dwROP == WHITENESS ? DDERR_UNSUPPORTED : DDERR_NORASTEROPHW;
    if (flags & DDBLT_DDFX) {
        if (fx->dwDDFX & DDBLTFX_ARITHSTRETCHY)
            return DDERR_NOSTRETCHHW;
        mirror = fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN);
    }
    if (!is_dxt(d) && !is_dxt(s)) {
        RECT all = { 0, 0, (LONG)d->desc.dwWidth, (LONG)d->desc.dwHeight };
        if (d->fourcc_tex && (clips || mirror || memcmp(dr, &all, sizeof all) || memcmp(sr, &all, sizeof all) ||
                              s->desc.dwWidth != d->desc.dwWidth || s->desc.dwHeight != d->desc.dwHeight))
            return DDERR_UNSUPPORTED;
        return S_FALSE;
    }
    if (flags & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE))
        return DDERR_UNSUPPORTED;
    return dxt_blt(d, dr, s, sr, mirror, clips);
}

/* the blit itself, on the pixels ds and ss */
static HRESULT cpu_blt(struct surface *d, const struct bsurf *ds, const RECT *dr, struct surface *s,
                       const struct bsurf *ss, const RECT *sr, DWORD flags, const DDBLTFX *fx, struct blt_keys keys,
                       struct clip_iter *clips)
{
    DWORD dw = (DWORD)dr->right - (DWORD)dr->left, dh = (DWORD)dr->bottom - (DWORD)dr->top;
    if (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) {
        blt_fill(ds, dr->left, dr->top, dw, dh, (flags & DDBLT_COLORFILL) ? fx->dwFillColor : fx->dwFillDepth);
        return DD_OK;
    }
    if ((flags & DDBLT_ROP) && fx->dwROP != SRCCOPY) {
        if (fx->dwROP != BLACKNESS && fx->dwROP != WHITENESS)
            return DDERR_NORASTEROPHW;
        blt_fill(ds, dr->left, dr->top, dw, dh, fx->dwROP == BLACKNESS ? 0 : key_mask(d));
        return DD_OK;
    }
    if (!s)
        return DDERR_INVALIDPARAMS;
    DWORD mirror = (flags & DDBLT_DDFX) ? fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN) : 0;
    int stretch = dw != (DWORD)(sr->right - sr->left) || dh != (DWORD)(sr->bottom - sr->top);
    if (stretch && keys.dst && d->in_vram && s->in_vram && native_active() &&
        !(ddrv->caps.dwCaps & DDCAPS_BLTSTRETCH))
        return DDERR_NOSTRETCHHW;
    RECT overlap;
    int shared = ds->bits == ss->bits && (ds->pitch != ss->pitch || rc_and(&overlap, dr, sr));
    int general = clips || mirror || stretch ||
        (keys.src && keys.dst) || key_range(keys.src) || key_range(keys.dst) ||
        ((keys.src || keys.dst) && shared);
    if (!general && !keys.src && !keys.dst) {
        blt_copy(ds, dr->left, dr->top, ss, sr->left, sr->top, dw, dh);
        return DD_OK;
    }
    DWORD mask = key_mask(d);
    DWORD key = keys.src ? keys.src->dwColorSpaceLowValue : 0;
    DWORD caps = DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN;
    int select = mirror || (shared && (keys.src || stretch));
    if ((disp.flags & W98RW_DISP_DRIVER) && (select || (keys.src && ds->bpp == 4)) &&
        (d->desc.ddsCaps.dwCaps & s->desc.ddsCaps.dwCaps & caps) == caps) {
        const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
        if (select)
            hel_image_depth = hel_selected_depth = pf->dwRGBBitCount;
        if (ds->bpp == 4 && keys.src && !keys.dst && !key_range(keys.src) &&
            pf->dwFlags == DDPF_RGB && d->desc.ddpfPixelFormat.dwFlags == DDPF_RGB &&
            pf->dwRBitMask == 0xFF0000 && pf->dwGBitMask == 0xFF00 && pf->dwBBitMask == 0xFF) {
            int whole = !general && dw == s->desc.dwWidth && dh == s->desc.dwHeight;
            mask = source_mask(s, &key, whole);
        }
    }
    if (general)
        return blt_general(ds, dr, ss, sr, flags, mirror, keys, mask, clips);
    if (keys.src)
        blt_srckey(ds, dr->left, dr->top, ss, sr->left, sr->top, dw, dh, key, mask);
    else
        blt_dstkey(ds, dr->left, dr->top, ss, sr->left, sr->top, dw, dh, keys.dst->dwColorSpaceLowValue, mask);
    return DD_OK;
}

/* Both software-only blits and the hardware fallback end up here. */
HRESULT hel_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
                const DDBLTFX *fx, struct blt_keys keys, struct clip_iter *clips)
{
    hel_flip_wait_page(d->bits);        /* not into the page still on the screen */
    if ((d->desc.ddpfPixelFormat.dwFlags | (s ? s->desc.ddpfPixelFormat.dwFlags : 0)) & (DDPF_ALPHA | DDPF_FOURCC)) {
        /* The HEL permits Lock on alpha textures, but cannot draw on them. */
        if (d->desc.ddpfPixelFormat.dwFlags == DDPF_ALPHA)
            return DDERR_UNSUPPORTED;
        if (d->fourcc_tex || (s && s->fourcc_tex)) {
            HRESULT hr = fourcc_blt(d, dr, s, sr, flags, fx, clips);
            if (hr != S_FALSE)
                return hr;
            keys.src = keys.dst = NULL;     /* SE ignores them on YUV */
        }
        /* Nor on planar YUV or a FourCC of unknown layout: only the driver
         * knows where their samples are. Packed YUV copies as 16 bits. */
        if (!yuv_copyable(&d->desc.ddpfPixelFormat) || (s && !yuv_copyable(&s->desc.ddpfPixelFormat)))
            return DDERR_UNSUPPORTED;
    }
    /* SE rejects the arithmetic filter even on a 1:1 copy. A caller
     * can retry without the effect to request nearest sampling. */
    if (s && (flags & DDBLT_DDFX) && (fx->dwDDFX & DDBLTFX_ARITHSTRETCHY))
        return DDERR_NOSTRETCHHW;
    /* Reaching the software path means the driver declined this blit. */
    if (dd_creation == DDCREATE_HARDWAREONLY) {
        if ((flags & DDBLT_DDFX) && (fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN)))
            return DDERR_NOMIRRORHW;
        if (s && ((DWORD)dr->right - (DWORD)dr->left != (DWORD)(sr->right - sr->left) ||
                  (DWORD)dr->bottom - (DWORD)dr->top != (DWORD)(sr->bottom - sr->top)))
            return DDERR_NOSTRETCHHW;
        if (keys.src || keys.dst)
            return DDERR_NOCOLORKEYHW;
        if (flags & DDBLT_ROP)
            return DDERR_NORASTEROPHW;
        return DDERR_UNSUPPORTED;
    }
    if ((d->in_vram || (s && s->in_vram)) && native_active()) {
        HRESULT hr = d->in_vram ? wait_for_blt(d) : DD_OK;
        if (SUCCEEDED(hr) && s && s != d && s->in_vram)
            hr = wait_for_blt(s);
        if (FAILED(hr))
            return hr;
    }
    struct bsurf ds = bits_of(d), ss;
    int dopen = pixels_open(d, &ds), sopen = 0;
    if (s && s != d) {
        ss = bits_of(s);
        sopen = pixels_open(s, &ss);
    }
    HRESULT hr = cpu_blt(d, &ds, dr, s, s == d ? &ds : &ss, sr, flags, fx, keys, clips);
    if (sopen)
        pixels_close(s);
    if (dopen)
        pixels_close(d);
    return hr;
}

DWORD PASCAL hel_Blt(LPDDHAL_BLTDATA d)
{
    struct surface *dst = of_lcl(d->lpDDDestSurface);
    struct surface *src = d->lpDDSrcSurface ? of_lcl(d->lpDDSrcSurface) : NULL;
    RECT dr = { d->rDest.left, d->rDest.top, d->rDest.right, d->rDest.bottom };
    RECT sr = { d->rSrc.left, d->rSrc.top, d->rSrc.right, d->rSrc.bottom };
    d->ddRVal = hel_blt(dst, &dr, src, &sr, d->dwFlags, &d->bltFX,
                       blt_keys(dst, src, d->dwFlags, &d->bltFX), NULL);
    return DDHAL_DRIVER_HANDLED;
}
