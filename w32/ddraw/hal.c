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
    dd_sync();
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

static int emulation_only(void)
{
    char v[8];
    if (GetEnvironmentVariableA("W98RW_DDHAL", v, sizeof v) && v[0] == '0')
        return 1;
    HMODULE a = GetModuleHandleA("ADVAPI32.DLL");
    if (!a)
        return 0;                       /* nothing has loaded the registry API: no setting */
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = (void *)GetProcAddress(a, "RegOpenKeyExA");
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) = (void *)GetProcAddress(a, "RegQueryValueExA");
    LONG (WINAPI *close)(HKEY) = (void *)GetProcAddress(a, "RegCloseKey");
    HKEY k;
    DWORD val = 0, type, n = sizeof val;
    if (!open || !query || !close || open(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectDraw", 0, KEY_READ, &k))
        return 0;
    if (query(k, "EmulationOnly", NULL, &type, (BYTE *)&val, &n) || type != REG_DWORD)
        val = 0;
    close(k);
    return val != 0;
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
    ddrv = &chip;
    dbgout("ddraw: chip driver for %s\n", a->name);
}

const char *hal_name(void) { return acc ? acc->name : NULL; }
