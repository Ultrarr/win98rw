/* DDRAW.DLL for win98rw: the surface methods that give a program the pixels:
 * Lock, Unlock, GetDC and ReleaseDC.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* a game locks a surface every frame, some once for each sprite */
#pragma GCC optimize("O2")
#include "surf.h"

/* A driver that keeps textures tiled gives Lock a linear copy and changes
 * the surface's pitch to that of the copy (Savage4). */
static void take_pitch(struct surface *s)
{
    if (s->native_mem)
        s->desc.lPitch = s->gbl.lPitch;
}

HRESULT WINAPI s_Lock(void *This, RECT *rect, void *desc, DWORD flags, HANDLE ev)
{
    S_METHOD();
    if (!desc_ok(slot_desc2(slot), desc))
        return DDERR_INVALIDPARAMS;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    if (rect && !rect_ok(rect, s))
        return DDERR_INVALIDPARAMS;
    if (s->locked || s->dc)
        return DDERR_SURFACEBUSY;
    d3d_sync(s);
    if (s->desc.ddpfPixelFormat.dwRGBBitCount < 8 && !is_dxt(s) && rect && rect->left)
        return DDERR_INVALIDPARAMS;
    DDHAL_LOCKDATA l = { &dd_gbl, &s->lcl, rect != NULL, { 0, 0, 0, 0 }, NULL, DD_OK, NULL, flags };
    if (rect)
        l.rArea = rectl(rect);
    if (gdi_page(s)) {
        hel_pointer(rect);
        s->pointer_off = 1;
    }
    ddrv->surf.Lock(&l);
    if (FAILED(l.ddRVal)) {
        pointer_release(s);
        return l.ddRVal;
    }
    take_pitch(s);
    s->copy_mask = 0;               /* even a read-only Lock invalidates the comparison */
    if ((flags & (DDLOCK_READONLY | DDLOCK_WRITEONLY)) == DDLOCK_READONLY)
        s->locked = SURF_READ;
    else if (rect && s->is_primary && (disp.flags & W98RW_DISP_SHADOW)) {
        s->locked = SURF_WRITE_RECT;
        s->lock_rect = *rect;
    } else
        s->locked = SURF_WRITE;
    if (dd_fps)
        fps_locked(s, rect);
    describe(s, slot, desc, &l);
    return DD_OK;
}

HRESULT WINAPI s_Unlock(void *This, void *p)
{
    S_METHOD();
    ALIVE(s);
    if (!s->locked)
        return DDERR_NOTLOCKED;
    DDHAL_UNLOCKDATA u = { &dd_gbl, &s->lcl, DD_OK, NULL };
    ddrv->surf.Unlock(&u);
    take_pitch(s);
    int how = s->locked;
    s->locked = SURF_UNLOCKED;
    if (how != SURF_READ) {
        TOUCH(s);
        SHOWN(s, how == SURF_WRITE_RECT ? &s->lock_rect : NULL);
        if (s->ovl_on)
            ovl_changed(s, 0);
    }
    pointer_release(s);
    if (dd_fps && how != SURF_READ)
        fps_updated(s, NULL, FPS_DRAWN);
    return u.ddRVal;
}

typedef HBITMAP (WINAPI *WRAPBITS)(const BITMAPINFO *, void *, LONG, BOOL);

/* Top-down for both GetDC and windowed copies. Only indexed formats
 * need a colour table. Rebuild it from the current palette. */
void describe_dib(struct surface *s, struct surface_dib *bi)
{
    dd_sync();                          /* GDI draws (or reads) with the CPU */
    memset(&bi->h, 0, sizeof bi->h);
    const DDPIXELFORMAT *f = &s->desc.ddpfPixelFormat;
    bi->h.biSize = sizeof bi->h;
    bi->h.biWidth = (LONG)s->desc.dwWidth;
    bi->h.biHeight = -(LONG)s->desc.dwHeight;
    bi->h.biPlanes = 1;
    bi->h.biBitCount = (WORD)f->dwRGBBitCount;
    bi->h.biCompression = BI_RGB;
    bi->screen_pal = FALSE;
    if (f->dwRGBBitCount <= 8) {
        struct palette *p = s->pal ? s->pal : chain_root(s)->pal;
        if (!p) {
            struct surface *pr = surf_primary();
            if (pr && pr->pal && f->dwRGBBitCount == 8)
                p = pr->pal;
        }
        int n = 1 << f->dwRGBBitCount;
        memset(bi->c, 0, (unsigned)n * sizeof bi->c[0]);
        if (p) {
            for (int i = 0; i < n && i < p->n; i++) {
                bi->c[i].rgbRed = p->e[i].peRed;
                bi->c[i].rgbGreen = p->e[i].peGreen;
                bi->c[i].rgbBlue = p->e[i].peBlue;
            }
            bi->h.biClrUsed = (DWORD)n;
        } else
            bi->screen_pal = f->dwRGBBitCount == 8;
    } else if (f->dwRGBBitCount == 16 || f->dwRGBBitCount == 32) {
        bi->h.biCompression = BI_BITFIELDS;
        DWORD *m = (DWORD *)bi->c;
        m[0] = f->dwRBitMask; m[1] = f->dwGBitMask; m[2] = f->dwBBitMask;
    }
}

/* a DC on the surface memory, through GDI32's W98RW_GdiWrapBits */
HDC make_dc(const struct bsurf *px, const struct surface_dib *bi, HBITMAP *bmp, HBITMAP *old)
{
    static WRAPBITS wrap;
    if (!wrap)
        wrap = (WRAPBITS)(void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiWrapBits");
    if (!wrap)
        return NULL;
    HBITMAP b = wrap((const BITMAPINFO *)bi, px->bits, px->pitch, bi->screen_pal);
    if (!b)
        return NULL;
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) {
        DeleteObject(b);
        return NULL;
    }
    *old = SelectObject(dc, b);
    *bmp = b;
    return dc;
}

void free_dc(HDC dc, HBITMAP bmp, HBITMAP old)
{
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(bmp);
}

static void dc_close(struct surface *s)
{
    if (s->dc_open && !surf_is_lost(s))
        pixels_close(s);
    s->dc_open = 0;
}

void dc_release(struct surface *s)
{
    free_dc(s->dc, s->dc_bmp, s->dc_old);
    dc_close(s);
    pointer_release(s);
    s->dc = NULL;
    s->lcl.hDC = 0;
}

HRESULT WINAPI s_GetDC(void *This, HDC *out)
{
    S_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    ALIVE(s);
    if (s->dc)
        return DDERR_DCALREADYCREATED;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    if (s->locked)
        return DDERR_SURFACEBUSY;
    if (s->desc.ddpfPixelFormat.dwFlags == DDPF_ALPHA || (s->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC))
        return DDERR_INVALIDPIXELFORMAT;
    if (s->desc.ddpfPixelFormat.dwFlags & DDPF_ZBUFFER)
        return DDERR_CANTCREATEDC;
    d3d_sync(s);
    struct surface_dib bi;
    describe_dib(s, &bi);
    struct bsurf px = bits_of(s);
    s->dc_open = pixels_open(s, &px);
    if (!(s->desc.ddsCaps.dwCaps & DDSCAPS_TEXTURE))
        dc_close(s);                    /* only waited for the chip */
    s->dc = make_dc(&px, &bi, &s->dc_bmp, &s->dc_old);
    if (!s->dc) {
        dc_close(s);
        return DDERR_CANTCREATEDC;
    }
    if (gdi_page(s)) {
        hel_pointer(NULL);
        s->pointer_off = 1;
    }
    s->lcl.hDC = (ULONG_PTR)s->dc;
    s->lcl.dwFlags |= DDRAWISURF_HASDC;
    *out = s->dc;
    return DD_OK;
}

HRESULT WINAPI s_ReleaseDC(void *This, HDC dc)
{
    S_METHOD();
    ALIVE(s);
    if (!s->dc)
        return DDERR_NODC;
    if (dc != s->dc)
        return DDERR_INVALIDPARAMS;
    dc_release(s);
    s->lcl.dwFlags &= ~DDRAWISURF_HASDC;
    s->copy_mask = 0;
    TOUCH(s);
    SHOWN(s, NULL);
    if (dd_fps) {
        RECT r = whole(s);
        fps_updated(s, &r, FPS_BY_DC);
    }
    return DD_OK;
}
