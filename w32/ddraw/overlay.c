/* DDRAW.DLL for win98rw: overlays (stage DX-5). An overlay surface is
 * shown by the display chip over the primary surface, scaled, converted
 * from YUV and limited to where the primary has the destination colour
 * key, without touching the primary's pixels. The front end here checks
 * what the program asks (UpdateOverlay, SetOverlayPosition, ...), keeps
 * the overlay's state in the surface (lcl.rcOverlaySrc, rcOverlayDest)
 * and calls the driver's UpdateOverlay and SetOverlayPosition, as Windows
 * 98's DirectDraw calls a display driver's HAL. When the driver does
 * not handle Flip, show the new front buffer through UpdateOverlay.
 *
 * Which formats a driver's overlays take is in its FourCC list
 * (ddrv->fourcc); its caps say how far they stretch. Without overlay
 * hardware (the HEL, as on Windows 98) CreateSurface answers
 * DDERR_NOOVERLAYHW.
 *
 * W98RW_DDOVERLAY=soft gives a driver without them overlays done by the
 * CPU, for the tests: the overlay is drawn into the primary (converted
 * from YUY2 or UYVY, stretched by nearest pixel, where the primary has the
 * key) each time it is shown, moved, flipped or unlocked, after the
 * primary's pixels under it are put back as they were when it was last
 * drawn (and when it is hidden). What the program draws on the primary
 * under the overlay meanwhile is lost, so it is no substitute for a chip's.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

#define FOURCC_YUY2 MAKEFOURCC('Y', 'U', 'Y', '2')
#define FOURCC_UYVY MAKEFOURCC('U', 'Y', 'V', 'Y')

static int soft;                        /* W98RW_DDOVERLAY=soft */
static struct surface *shown;           /* the visible overlay (one at a time) */

static struct surface *of(LPDDRAWI_DDRAWSURFACE_LCL l) { return CONTAINING_RECORD(l, struct surface, lcl); }

int ovl_format(const DDPIXELFORMAT *pf)
{
    if (!(pf->dwFlags & DDPF_FOURCC))
        return 0;
    for (DWORD i = 0; i < ddrv->nfourcc; i++)
        if (ddrv->fourcc[i] == pf->dwFourCC)
            return 1;
    return 0;
}

/* --------------------------------------------------- the soft overlay */

static BYTE clamp(int v) { return (BYTE)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* BT.601, studio range */
static void yuv_rgb(int y, int u, int v, BYTE *r, BYTE *g, BYTE *b)
{
    int c = 298 * (y - 16), d = u - 128, e = v - 128;
    *r = clamp((c + 409 * e + 128) >> 8);
    *g = clamp((c - 100 * d - 208 * e + 128) >> 8);
    *b = clamp((c + 516 * d + 128) >> 8);
}

static DWORD pack(DWORD mask, BYTE c)
{
    if (!mask)
        return 0;
    int lo = 0, n = 0;
    while (!(mask >> lo & 1))
        lo++;
    while (lo + n < 32 && (mask >> (lo + n) & 1))
        n++;
    return ((DWORD)c >> (8 - (n > 8 ? 8 : n))) << lo & mask;
}

/* the primary's pixels under the soft overlay */
static struct { BYTE *bits; RECT r; int bpp; } under;

static void restore(void)
{
    struct surface *d = surf_primary();
    if (!under.bits)
        return;
    if (d && d->bits && !surf_is_lost(d) && bytes_pp((int)d->desc.ddpfPixelFormat.dwRGBBitCount) == under.bpp) {
        int n = (under.r.right - under.r.left) * under.bpp;
        dd_sync();
        for (int y = under.r.top; y < under.r.bottom; y++)
            memcpy(d->bits + y * d->desc.lPitch + under.r.left * under.bpp,
                   under.bits + (y - under.r.top) * n, (size_t)n);
        SHOWN(d, &under.r);
    }
    HeapFree(GetProcessHeap(), 0, under.bits);
    under.bits = NULL;
}

/* r: on the screen */
static void save(struct surface *d, const RECT *r, int bpp)
{
    under.r = *r;
    under.bpp = bpp;
    int n = (under.r.right - under.r.left) * bpp;
    if (n <= 0 || under.r.bottom <= under.r.top)
        return;
    under.bits = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * (SIZE_T)(under.r.bottom - under.r.top));
    if (!under.bits)
        return;
    dd_sync();
    for (int y = under.r.top; y < under.r.bottom; y++)
        memcpy(under.bits + (y - under.r.top) * n, d->bits + y * d->desc.lPitch + under.r.left * bpp, (size_t)n);
}

static void compose(struct surface *s)
{
    struct surface *d = s->ovl_dest;
    restore();
    if (!d || !s->bits || !d->bits)
        return;
    const DDPIXELFORMAT *pf = &d->desc.ddpfPixelFormat;
    int bpp = bytes_pp((int)pf->dwRGBBitCount);
    if (bpp < 2)
        return;
    int uyvy = s->desc.ddpfPixelFormat.dwFourCC == FOURCC_UYVY;
    RECT sr = s->lcl.rcOverlaySrc, dr = s->lcl.rcOverlayDest;
    int sw = sr.right - sr.left, sh = sr.bottom - sr.top, dw = dr.right - dr.left, dh = dr.bottom - dr.top;
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return;
    DWORD f = s->ovl_flags;
    int keyed = (f & (DDOVER_KEYDEST | DDOVER_KEYDESTOVERRIDE)) != 0;
    DWORD key = (f & DDOVER_KEYDESTOVERRIDE) ? s->ovl_fx.dckDestColorkey.dwColorSpaceLowValue
                                              : d->desc.ddckCKDestOverlay.dwColorSpaceLowValue;
    DWORD mask = bpp == 4 ? 0xFFFFFFu : (1u << (8 * bpp)) - 1;
    RECT c = { dr.left > 0 ? dr.left : 0, dr.top > 0 ? dr.top : 0,
               dr.right < (LONG)d->desc.dwWidth ? dr.right : (LONG)d->desc.dwWidth,
               dr.bottom < (LONG)d->desc.dwHeight ? dr.bottom : (LONG)d->desc.dwHeight };
    if (c.left >= c.right || c.top >= c.bottom)
        return;
    save(d, &c, bpp);
    for (int y = c.top; y < c.bottom; y++) {
        const BYTE *row = s->bits + (sr.top + (y - dr.top) * sh / dh) * s->desc.lPitch;
        BYTE *out = d->bits + y * d->desc.lPitch;
        for (int x = c.left; x < c.right; x++) {
            BYTE *p = out + x * bpp;
            DWORD old = 0;
            memcpy(&old, p, (size_t)bpp);
            if (keyed && (old & mask) != (key & mask))
                continue;
            int sx = sr.left + (x - dr.left) * sw / dw;
            const BYTE *q = row + (sx & ~1) * 2;
            int yy = uyvy ? q[1 + (sx & 1) * 2] : q[(sx & 1) * 2], u = uyvy ? q[0] : q[1], v = uyvy ? q[2] : q[3];
            BYTE r, g, b;
            yuv_rgb(yy, u, v, &r, &g, &b);
            DWORD v32 = pack(pf->dwRBitMask, r) | pack(pf->dwGBitMask, g) | pack(pf->dwBBitMask, b);
            memcpy(p, &v32, (size_t)bpp);
        }
    }
    SHOWN(d, &c);
}

static DWORD PASCAL soft_UpdateOverlay(LPDDHAL_UPDATEOVERLAYDATA d)
{
    d->ddRVal = DD_OK;
    if (d->dwFlags & DDOVER_SHOW)
        compose(of(d->lpDDSrcSurface));
    else if (d->dwFlags & DDOVER_HIDE)
        restore();
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL soft_SetOverlayPosition(LPDDHAL_SETOVERLAYPOSITIONDATA d)
{
    d->ddRVal = DD_OK;
    compose(of(d->lpDDSrcSurface));
    return DDHAL_DRIVER_HANDLED;
}

static const DWORD soft_fourcc[] = { FOURCC_YUY2, FOURCC_UYVY };

/* after hel_init: added to the driver's callbacks, when it has no overlays
 * of its own */
void ovl_soft_init(void)
{
    char v[8];
    if ((ddrv->caps.dwCaps & DDCAPS_OVERLAY) || !GetEnvironmentVariableA("W98RW_DDOVERLAY", v, sizeof v) ||
        lstrcmpiA(v, "soft"))
        return;
    soft = 1;
    DDCORECAPS *c = &ddrv->caps;
    c->dwCaps |= DDCAPS_OVERLAY | DDCAPS_OVERLAYFOURCC | DDCAPS_OVERLAYSTRETCH;
    c->dwCKeyCaps |= DDCKEYCAPS_DESTOVERLAY | DDCKEYCAPS_DESTOVERLAYONEACTIVE;
    c->dwFXCaps |= DDFXCAPS_OVERLAYSTRETCHX | DDFXCAPS_OVERLAYSTRETCHY | DDFXCAPS_OVERLAYSHRINKX |
                   DDFXCAPS_OVERLAYSHRINKY;
    c->ddsCaps.dwCaps |= DDSCAPS_OVERLAY;
    c->dwMaxVisibleOverlays = 1;
    c->dwNumFourCCCodes = 2;
    c->dwMinOverlayStretch = 250;       /* 1000 = 1:1 */
    c->dwMaxOverlayStretch = 8000;
    ddrv->fourcc = soft_fourcc;
    ddrv->nfourcc = 2;
    ddrv->surf.UpdateOverlay = soft_UpdateOverlay;
    ddrv->surf.SetOverlayPosition = soft_SetOverlayPosition;
    dbgout("ddraw: overlays drawn by the CPU (W98RW_DDOVERLAY=soft)\n");
}

/* ------------------------------------------------------ the front end */

static HRESULT driver_update(struct surface *s, DWORD flags)
{
    struct surface *d = s->ovl_dest;
    DDHAL_UPDATEOVERLAYDATA u;
    memset(&u, 0, sizeof u);
    u.lpDD = &dd_gbl;
    u.lpDDDestSurface = d ? &d->lcl : NULL;
    u.rDest.left = s->lcl.rcOverlayDest.left; u.rDest.top = s->lcl.rcOverlayDest.top;
    u.rDest.right = s->lcl.rcOverlayDest.right; u.rDest.bottom = s->lcl.rcOverlayDest.bottom;
    u.lpDDSrcSurface = &s->lcl;
    u.rSrc.left = s->lcl.rcOverlaySrc.left; u.rSrc.top = s->lcl.rcOverlaySrc.top;
    u.rSrc.right = s->lcl.rcOverlaySrc.right; u.rSrc.bottom = s->lcl.rcOverlaySrc.bottom;
    u.dwFlags = flags;
    u.overlayFX = s->ovl_fx;
    u.ddRVal = DDERR_UNSUPPORTED;
    if (!ddrv->surf.UpdateOverlay)
        return DDERR_NOOVERLAYHW;
    ddrv->surf.UpdateOverlay(&u);
    return u.ddRVal;
}

static void set_hidden(struct surface *s)
{
    s->ovl_on = 0;
    s->desc.ddsCaps.dwCaps &= ~DDSCAPS_VISIBLE;
    s->lcl.ddsCaps.dwCaps &= ~DDSCAPS_VISIBLE;
    s->ovl_dest = NULL;
    if (shown == s)
        shown = NULL;
    if (!native_overlays() && ddrv->caps.dwCurrVisibleOverlays)
        ddrv->caps.dwCurrVisibleOverlays--;
}

/* Windows 98 SE lets no part of a driver's overlay leave the screen. */
static int on_primary(const struct surface *d, const RECT *r)
{
    return r->left >= 0 && r->top >= 0 && r->right <= (LONG)d->desc.dwWidth && r->bottom <= (LONG)d->desc.dwHeight;
}

HRESULT ovl_update(struct surface *s, const RECT *sr, struct surface *d, const RECT *dr, DWORD flags,
                   const DDOVERLAYFX *fx)
{
    if (!(s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY))
        return DDERR_NOTAOVERLAYSURFACE;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    if ((flags & DDOVER_SHOW) && (flags & DDOVER_HIDE))
        return DDERR_INVALIDPARAMS;
    if (((flags & DDOVER_KEYDEST) && (flags & DDOVER_KEYDESTOVERRIDE)) ||
        ((flags & DDOVER_KEYSRC) && (flags & DDOVER_KEYSRCOVERRIDE)))
        return DDERR_INVALIDPARAMS;
    if ((flags & (DDOVER_DDFX | DDOVER_KEYDESTOVERRIDE | DDOVER_KEYSRCOVERRIDE)) && !fx)
        return DDERR_INVALIDPARAMS;
    if (flags & DDOVER_HIDE) {
        if (native_overlays() && !d)
            return DDERR_INVALIDPARAMS;
        if (s->ovl_on) {
            HRESULT hr = driver_update(s, DDOVER_HIDE);
            if (FAILED(hr))
                return hr;
            set_hidden(s);
        }
        return DD_OK;
    }
    if (!d || !d->is_primary)
        return DDERR_INVALIDSURFACETYPE;    /* overlays go over the visible primary */
    if (surf_is_lost(d))
        return DDERR_SURFACELOST;
    RECT a = { 0, 0, (LONG)s->desc.dwWidth, (LONG)s->desc.dwHeight };
    RECT b = { 0, 0, (LONG)d->desc.dwWidth, (LONG)d->desc.dwHeight };
    if (sr)
        a = *sr;
    if (dr)
        b = *dr;
    if (a.left < 0 || a.top < 0 || a.right > (LONG)s->desc.dwWidth || a.bottom > (LONG)s->desc.dwHeight ||
        a.left >= a.right || a.top >= a.bottom || b.left >= b.right || b.top >= b.bottom ||
        (native_overlays() && !on_primary(d, &b)))
        return DDERR_INVALIDRECT;
    const DDCORECAPS *c = &ddrv->caps;
    DWORD sx = (DWORD)(b.right - b.left) * 1000 / (DWORD)(a.right - a.left);
    DWORD sy = (DWORD)(b.bottom - b.top) * 1000 / (DWORD)(a.bottom - a.top);
    if ((c->dwMinOverlayStretch && (sx < c->dwMinOverlayStretch || sy < c->dwMinOverlayStretch)) ||
        (c->dwMaxOverlayStretch && (sx > c->dwMaxOverlayStretch || sy > c->dwMaxOverlayStretch)))
        return DDERR_INVALIDPARAMS;
    if (((flags & DDOVER_KEYDEST) && !(d->desc.dwFlags & DDSD_CKDESTOVERLAY)) ||
        ((flags & DDOVER_KEYSRC) && !(s->desc.dwFlags & DDSD_CKSRCOVERLAY)))
        return native_overlays() ? DDERR_INVALIDPARAMS : DDERR_NOCOLORKEY;
    if (!(flags & DDOVER_SHOW) && !s->ovl_on)
        return DD_OK;                   /* new rectangles for a hidden overlay: nothing to show */
    if (flags & DDOVER_SHOW) {
        if (shown && shown != s && c->dwMaxVisibleOverlays <= 1)
            return DDERR_OUTOFCAPS;
    }
    struct surface *old_dest = s->ovl_dest;
    RECT old_src = s->lcl.rcOverlaySrc, old_dst = s->lcl.rcOverlayDest;
    DWORD old_flags = s->ovl_flags;
    DDOVERLAYFX old_fx = s->ovl_fx;
    s->lcl.rcOverlaySrc = a;
    s->lcl.rcOverlayDest = b;
    s->ovl_dest = d;
    s->ovl_flags = flags | DDOVER_SHOW;
    if (fx)
        s->ovl_fx = *fx;
    s->more.lpddOverlayFX = &s->ovl_fx;
    HRESULT hr = driver_update(s, s->ovl_flags);
    if (FAILED(hr)) {
        s->lcl.rcOverlaySrc = old_src;
        s->lcl.rcOverlayDest = old_dst;
        s->ovl_dest = old_dest;
        s->ovl_flags = old_flags;
        s->ovl_fx = old_fx;
        return hr;
    }
    s->lcl.dwFlags |= DDRAWISURF_HASOVERLAYDATA;
    if (!s->ovl_on) {
        s->ovl_on = 1;
        shown = s;
        /* SE exposes the display HAL's SetInfo count even while visible. */
        if (!native_overlays())
            ddrv->caps.dwCurrVisibleOverlays++;
        s->desc.ddsCaps.dwCaps |= DDSCAPS_VISIBLE;
        s->lcl.ddsCaps.dwCaps |= DDSCAPS_VISIBLE;
    }
    TRACE("overlay %p shown at %d,%d-%d,%d\n", s, b.left, b.top, b.right, b.bottom);
    return DD_OK;
}

HRESULT ovl_set_position(struct surface *s, LONG x, LONG y)
{
    if (!(s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY))
        return DDERR_NOTAOVERLAYSURFACE;
    if (!s->ovl_on)
        return DDERR_OVERLAYNOTVISIBLE;
    RECT *r = &s->lcl.rcOverlayDest;
    RECT old = *r;
    LONG w = r->right - r->left, h = r->bottom - r->top;
    r->left = x; r->top = y; r->right = x + w; r->bottom = y + h;
    if (native_overlays() && !on_primary(s->ovl_dest, r)) {
        *r = old;
        return DDERR_INVALIDPOSITION;
    }
    DDHAL_SETOVERLAYPOSITIONDATA p = { &dd_gbl, &s->lcl, &s->ovl_dest->lcl, x, y, DD_OK, NULL };
    if (ddrv->surf.SetOverlayPosition)
        ddrv->surf.SetOverlayPosition(&p);
    else
        p.ddRVal = driver_update(s, s->ovl_flags);
    if (FAILED(p.ddRVal))
        *r = old;
    else {
        s->lcl.lOverlayX = x;
        s->lcl.lOverlayY = y;
    }
    return p.ddRVal;
}

HRESULT ovl_get_position(struct surface *s, LONG *x, LONG *y)
{
    if (!x || !y)
        return DDERR_INVALIDPARAMS;
    *x = *y = 0;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    if (!(s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY))
        return DDERR_NOTAOVERLAYSURFACE;
    if (!s->ovl_on)
        return DDERR_OVERLAYNOTVISIBLE;
    *x = s->lcl.rcOverlayDest.left;
    *y = s->lcl.rcOverlayDest.top;
    return DD_OK;
}

/* the overlay's pixels changed: a flip (the driver is told where the new
 * front buffer is), an Unlock or a Blt (only the soft overlay draws) */
HRESULT ovl_changed(struct surface *s, int flipped)
{
    if (!s || !s->ovl_on)
        return DD_OK;
    if (flipped)
        return driver_update(s, s->ovl_flags);
    if (soft)
        compose(s);
    return DD_OK;
}

/* the surface goes, or the display mode changes: off the screen */
void ovl_gone(struct surface *s)
{
    if (shown && shown != s && shown->ovl_dest == s)
        ovl_gone(shown);                /* its primary goes */
    if (!s->ovl_on)
        return;
    driver_update(s, DDOVER_HIDE);
    set_hidden(s);
}

void ovl_hide_all(void)
{
    if (shown)
        ovl_gone(shown);
}
