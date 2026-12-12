/* DDRAW.DLL for win98rw: the chip driver (stage DX-5). When GDI32 drives
 * the card's 2D accelerator (W98RW_DispAccel, w32/gdi32/accel.c), this
 * driver takes the HEL's table and does in hardware what the chip can:
 * colour and depth fills of video memory surfaces, and copies from video
 * memory to video memory, with a source colour key where the chip has
 * one. Everything else (stretching, mirroring, destination keys, system
 * memory surfaces, raster operations) the HEL's callbacks still do with
 * the CPU, after the blitter has finished.
 *
 * The blitter works while the program goes on. Before the CPU touches
 * the card's memory (Lock, GetDC, a flip, a copy by the CPU, Direct3D's
 * software rasterizer, a new surface being cleared) dd_sync waits for it.
 * A blit waits for the one before it (the chips have no queue), so
 * DDERR_WASSTILLDRAWING comes only from GetBltStatus.
 *
 * When the chip has a video overlay (w98rw_accel's overlay), this driver
 * shows DirectDraw's overlay surfaces with it: UpdateOverlay and
 * SetOverlayPosition clip the overlay to the screen (the part of the
 * source that stays visible, how much each screen pixel advances in it)
 * and hand that to GDI32.
 *
 * Not used with HKLM\Software\Microsoft\DirectDraw EmulationOnly = 1 (as
 * on Windows 98) or W98RW_DDHAL=0.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

struct dd_driver chip;
static const struct w98rw_accel *acc;
DWORD hal_blts, hal_fills;          /* done by the chip (DXTEST reads them through the log) */

void dd_sync(void)
{
    if (acc)
        acc->sync();
}

static struct surface *of(LPDDRAWI_DDRAWSURFACE_LCL l) { return CONTAINING_RECORD(l, struct surface, lcl); }

/* the surface's offset in the card's memory, 0 if it is not there */
static int vram_off(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD *off)
{
    struct surface *s = of(l);
    BYTE *p = (BYTE *)l->lpGbl->fpVidMem;
    if (!s->in_vram || p < acc->vram || p >= acc->vram + acc->vram_size)
        return 0;
    *off = (DWORD)(p - acc->vram);
    return 1;
}

static DWORD PASCAL chip_Blt(LPDDHAL_BLTDATA d)
{
    DWORD f = d->dwFlags, doff, soff;
    struct surface *ds = of(d->lpDDDestSurface);
    int bypp = bytes_pp((int)ds->desc.ddpfPixelFormat.dwRGBBitCount);
    LONG dpitch = d->lpDDDestSurface->lpGbl->lPitch;
    int dw = d->rDest.right - d->rDest.left, dh = d->rDest.bottom - d->rDest.top;
    if (dw <= 0 || dh <= 0 || !vram_off(d->lpDDDestSurface, &doff) || dpitch <= 0)
        goto cpu;
    doff += (DWORD)d->rDest.top * (DWORD)dpitch + (DWORD)d->rDest.left * (DWORD)bypp;
    if (f & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) {
        DWORD c = (f & DDBLT_COLORFILL) ? d->bltFX.dwFillColor : d->bltFX.dwFillDepth;
        if (acc->fill(doff, (DWORD)dpitch, bypp, dw, dh, c)) {
            hal_fills++;
            d->ddRVal = DD_OK;
            return DDHAL_DRIVER_HANDLED;
        }
        goto cpu;
    }
    if ((f & DDBLT_ROP) && d->bltFX.dwROP != SRCCOPY)
        goto cpu;
    if ((f & (DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE)) || ((f & DDBLT_DDFX) && d->bltFX.dwDDFX) ||
        !d->lpDDSrcSurface)
        goto cpu;
    if (d->rSrc.right - d->rSrc.left != dw || d->rSrc.bottom - d->rSrc.top != dh)
        goto cpu;                       /* stretching */
    LONG spitch = d->lpDDSrcSurface->lpGbl->lPitch;
    if (!vram_off(d->lpDDSrcSurface, &soff) || spitch <= 0)
        goto cpu;
    soff += (DWORD)d->rSrc.top * (DWORD)spitch + (DWORD)d->rSrc.left * (DWORD)bypp;
    DWORD flags = 0, key = 0;
    if (f & DDBLT_KEYSRCOVERRIDE) {
        flags = W98RW_ACCEL_SRCKEY;
        key = d->bltFX.ddckSrcColorkey.dwColorSpaceLowValue;
    } else if (f & DDBLT_KEYSRC) {
        flags = W98RW_ACCEL_SRCKEY;
        key = of(d->lpDDSrcSurface)->desc.ddckCKSrcBlt.dwColorSpaceLowValue;
    }
    if (acc->copy(doff, (DWORD)dpitch, soff, (DWORD)spitch, bypp, dw, dh, flags, key)) {
        hal_blts++;
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
cpu:
    dd_sync();
    return hel.surf.Blt(d);
}

static DWORD PASCAL chip_Lock(LPDDHAL_LOCKDATA d)
{
    struct surface *s = of(d->lpDDSurface);
    if (s->in_vram || s->is_primary || s->client_mem)
        dd_sync();                      /* the chip cannot touch our system memory allocations */
    return hel.surf.Lock(d);
}

static DWORD PASCAL chip_Flip(LPDDHAL_FLIPDATA d)
{
    dd_sync();                          /* the new front buffer is finished */
    return hel.surf.Flip(d);
}

static DWORD PASCAL chip_BltStatus(LPDDHAL_GETBLTSTATUSDATA d)
{
    d->ddRVal = acc->busy() ? DDERR_WASSTILLDRAWING : DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

/* ------------------------------------------------------------ overlay */

static void ovl_rect(LPDDHAL_UPDATEOVERLAYDATA d, struct w98rw_ovl *o, DWORD *rv)
{
    struct surface *s = of(d->lpDDSrcSurface);
    DWORD off;
    RECTL sr = d->rSrc, dr = d->rDest;
    int sw = sr.right - sr.left, sh = sr.bottom - sr.top, dw = dr.right - dr.left, dh = dr.bottom - dr.top;
    *rv = DDERR_INVALIDPARAMS;
    if (!vram_off(d->lpDDSrcSurface, &off) || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return;
    memset(o, 0, sizeof *o);
    o->hscale = (DWORD)(((u64)sw << 16) / (DWORD)dw);
    o->vscale = (DWORD)(((u64)sh << 16) / (DWORD)dh);
    /* the visible part of the screen rectangle, and of the source */
    LONG x0 = dr.left > 0 ? dr.left : 0, y0 = dr.top > 0 ? dr.top : 0;
    LONG x1 = dr.right < disp.w ? dr.right : disp.w, y1 = dr.bottom < disp.h ? dr.bottom : disp.h;
    *rv = DD_OK;
    if (x0 >= x1 || y0 >= y1)
        return;                         /* off the screen: o->dw 0, hidden */
    int skx = (int)(((u64)(DWORD)(x0 - dr.left) * o->hscale) >> 16) & ~1;
    int sky = (int)(((u64)(DWORD)(y0 - dr.top) * o->vscale) >> 16);
    int vw = (int)(((u64)(DWORD)(x1 - x0) * o->hscale + 0xFFFF) >> 16);
    int vh = (int)(((u64)(DWORD)(y1 - y0) * o->vscale + 0xFFFF) >> 16);
    if (vw > sw - skx) vw = sw - skx;
    if (vh > sh - sky) vh = sh - sky;
    LONG pitch = d->lpDDSrcSurface->lpGbl->lPitch;
    o->off = off + (DWORD)(sr.top + sky) * (DWORD)pitch + (DWORD)((sr.left + skx) & ~1) * 2;
    if (acc->ovl_align)
        o->off &= ~(acc->ovl_align - 1);
    o->pitch = (DWORD)pitch;
    o->fourcc = s->desc.ddpfPixelFormat.dwFourCC;
    o->sw = vw > 0 ? vw : 1;
    o->sh = vh > 0 ? vh : 1;
    o->dx = x0; o->dy = y0; o->dw = x1 - x0; o->dh = y1 - y0;
    if (d->dwFlags & DDOVER_KEYDESTOVERRIDE) {
        o->flags = W98RW_OVL_KEY;
        o->key = d->overlayFX.dckDestColorkey.dwColorSpaceLowValue;
    } else if ((d->dwFlags & DDOVER_KEYDEST) && d->lpDDDestSurface) {
        o->flags = W98RW_OVL_KEY;
        o->key = of(d->lpDDDestSurface)->desc.ddckCKDestOverlay.dwColorSpaceLowValue;
    }
    o->bpp = disp.bpp == 16 && disp.gmask == 0x3E0 ? 15 : disp.bpp;
}

static DWORD PASCAL chip_UpdateOverlay(LPDDHAL_UPDATEOVERLAYDATA d)
{
    struct w98rw_ovl o;
    d->ddRVal = DD_OK;
    if (d->dwFlags & DDOVER_HIDE) {
        acc->overlay(NULL);
        return DDHAL_DRIVER_HANDLED;
    }
    DWORD rv;
    ovl_rect(d, &o, &rv);
    if (FAILED(rv))
        d->ddRVal = rv;
    else if (!o.dw)
        acc->overlay(NULL);
    else if (!acc->overlay(&o))
        d->ddRVal = DDERR_UNSUPPORTED;
    return DDHAL_DRIVER_HANDLED;
}

/* the front end moved rcOverlayDest already: the same as UpdateOverlay */
static DWORD PASCAL chip_SetOverlayPosition(LPDDHAL_SETOVERLAYPOSITIONDATA p)
{
    struct surface *s = of(p->lpDDSrcSurface);
    DDHAL_UPDATEOVERLAYDATA u;
    memset(&u, 0, sizeof u);
    u.lpDD = p->lpDD;
    u.lpDDDestSurface = p->lpDDDestSurface;
    u.lpDDSrcSurface = p->lpDDSrcSurface;
    u.rDest.left = s->lcl.rcOverlayDest.left; u.rDest.top = s->lcl.rcOverlayDest.top;
    u.rDest.right = s->lcl.rcOverlayDest.right; u.rDest.bottom = s->lcl.rcOverlayDest.bottom;
    u.rSrc.left = s->lcl.rcOverlaySrc.left; u.rSrc.top = s->lcl.rcOverlaySrc.top;
    u.rSrc.right = s->lcl.rcOverlaySrc.right; u.rSrc.bottom = s->lcl.rcOverlaySrc.bottom;
    u.dwFlags = s->ovl_flags;
    u.overlayFX = s->ovl_fx;
    chip_UpdateOverlay(&u);
    p->ddRVal = u.ddRVal;
    return DDHAL_DRIVER_HANDLED;
}

static void overlay_caps(void)
{
    DDCORECAPS *c = &chip.caps;
    c->dwCaps |= DDCAPS_OVERLAY | DDCAPS_OVERLAYFOURCC | DDCAPS_OVERLAYSTRETCH | DDCAPS_ALIGNSTRIDE;
    c->dwCKeyCaps |= DDCKEYCAPS_DESTOVERLAY | DDCKEYCAPS_DESTOVERLAYONEACTIVE;
    c->dwFXCaps |= DDFXCAPS_OVERLAYSTRETCHX | DDFXCAPS_OVERLAYSTRETCHY;
    if (acc->ovl_min_stretch < 1000)
        c->dwFXCaps |= DDFXCAPS_OVERLAYSHRINKX | DDFXCAPS_OVERLAYSHRINKY;
    c->ddsCaps.dwCaps |= DDSCAPS_OVERLAY;
    c->dwMaxVisibleOverlays = 1;
    c->dwNumFourCCCodes = acc->ovl_nfourcc;
    c->dwMinOverlayStretch = acc->ovl_min_stretch;
    c->dwMaxOverlayStretch = acc->ovl_max_stretch;
    c->dwAlignStrideAlign = acc->ovl_align;
    chip.fourcc = acc->ovl_fourcc;
    chip.nfourcc = acc->ovl_nfourcc;
    chip.surf.UpdateOverlay = chip_UpdateOverlay;
    chip.surf.SetOverlayPosition = chip_SetOverlayPosition;
}

/* DDRAW does not require ADVAPI32. The 2D driver only consults it if
 * already loaded, while the optional software 3D HAL can load it. */
static int registry_flag(HMODULE a, LPCSTR path, LPCSTR name)
{
    if (!a)
        return 0;
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = (void *)GetProcAddress(a, "RegOpenKeyExA");
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) = (void *)GetProcAddress(a, "RegQueryValueExA");
    LONG (WINAPI *close)(HKEY) = (void *)GetProcAddress(a, "RegCloseKey");
    HKEY k;
    DWORD val = 0, type, n = sizeof val;
    if (!open || !query || !close || open(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k))
        return 0;
    if (query(k, name, NULL, &type, (BYTE *)&val, &n) || type != REG_DWORD)
        val = 0;
    close(k);
    return val != 0;
}

static int emulation_only(void)
{
    char v[8];
    if (GetEnvironmentVariableA("W98RW_DDHAL", v, sizeof v) && v[0] == '0')
        return 1;
    return registry_flag(GetModuleHandleA("ADVAPI32.DLL"), "Software\\Microsoft\\DirectDraw", "EmulationOnly");
}

/* GetCaps, video memory placement and D3DIM device enumeration all need
 * the same answer. Some games check the caps before asking for Direct3D. */
int soft_hal(void)
{
    static int enabled = -1;
    if (enabled >= 0)
        return enabled;
    char v[8];
    DWORD n = GetEnvironmentVariableA("W98RW_D3DHAL", v, sizeof v);
    enabled = n && n < sizeof v && v[0] == '1';
    if (!enabled) {
        HMODULE a = LoadLibraryA("ADVAPI32.DLL");
        enabled = registry_flag(a, "Software\\win98rw\\Direct3D", "SoftwareHAL");
        if (a)
            FreeLibrary(a);
    }
    return enabled;
}

/* after hel_init: the chip's driver, if GDI32 has an accelerator */
void hal_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    W98RW_DISPACCEL get = (W98RW_DISPACCEL)(void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispAccel");
    const struct w98rw_accel *a = get ? get() : NULL;
    if (!a || a->size < sizeof *a)
        return;
    if (emulation_only()) {
        dbgout("ddraw: %s not used (emulation only)\n", a->name);
        return;
    }
    acc = a;
    chip = hel;
    chip.name = a->name;
    chip.surf.Blt = chip_Blt;
    chip.surf.Lock = chip_Lock;
    chip.surf.Flip = chip_Flip;
    chip.surf.GetBltStatus = chip_BltStatus;
    if (a->overlay)
        overlay_caps();
    ddrv = &chip;
    dbgout("ddraw: chip driver for %s\n", a->name);
}

const char *hal_name(void) { return acc ? acc->name : NULL; }
