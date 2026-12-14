/* DDRAW.DLL for win98rw: a Windows 98 display driver's own DirectDraw HAL
 * as our driver (stage DX-10, step 6). When GDI32 runs the screen on a
 * hosted 16-bit display driver (W98RW_DISPLAY, w32/gdi32/drv.c) and the
 * driver answers the DirectDraw escapes, DDRAW loads the driver's 32-bit
 * HAL DLL, lets the driver describe itself through W16HOST's
 * DDHAL_SetInfo and calls the DLL's callbacks for surfaces in video
 * memory; what the HAL does not do, or does not handle, the HEL does.
 * Specification: docs/cleanroom/ddhal.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

#ifndef DCICOMMAND
#define DCICOMMAND 3075
#endif
#define ESC_QUERYESCSUPPORT 8

/* the bits of a callback table's dwFlags: entry n is a 32-bit function
 * (ddrawi.h: DDHAL_CB32_*, DDHAL_SURFCB32_*) */
#define CB32_WAITFORVERTICALBLANK 0x10
#define CB32_GETSCANLINE 0x80
#define SURFCB32_LOCK 0x08
#define SURFCB32_UNLOCK 0x10
#define SURFCB32_BLT 0x20
#define SURFCB32_GETBLTSTATUS 0x100
#define SURFCB32_GETFLIPSTATUS 0x200

/* what W16HOST's W16_DDHalInfo returns (w16/ddhal16.c) */
struct w16_ddhal {
    DWORD calls, reset;
    DDHALINFO info;
};

static struct dd_driver native;
static int active;                      /* the driver's mode is on the screen */
static DDHAL_DDCALLBACKS vcb;           /* the vendor's tables, flat */
static DDHAL_DDSURFACECALLBACKS vsurf;
static DWORD calls;                     /* HAL calls handled, for W98RW_DDTRACE */
static DWORD hal_caps;                  /* the driver's own DDCAPS_* */

int native_active(void) { return active; }

/* ------------------------------------------------------------ wrappers */

static int in_vram(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    return l && (l->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) != 0;
}

/* the vendor's function when its flag says it is a 32-bit one */
#define VCB(name, flag) (active && (vcb.dwFlags & (flag)) ? vcb.name : NULL)
#define VSURF(name, flag) (active && (vsurf.dwFlags & (flag)) ? vsurf.name : NULL)

/* what the driver's caps say it does (the HEL does the rest): fills,
 * copies, stretching and colour keys; mirroring and the other effects
 * always go to the HEL (our choice) */
static int hal_can(LPDDHAL_BLTDATA d)
{
    DWORD f = d->dwFlags, c = hal_caps;
    if (f & (DDBLT_DDFX | DDBLT_DEPTHFILL | DDBLT_ZBUFFER | DDBLT_ALPHADEST | DDBLT_ALPHASRC | DDBLT_ROTATIONANGLE))
        return 0;
    if (f & DDBLT_COLORFILL)
        return (c & DDCAPS_BLTCOLORFILL) != 0;
    if (!d->lpDDSrcSurface)
        return 0;
    if ((f & DDBLT_ROP) && d->bltFX.dwROP != SRCCOPY)
        return 0;
    if ((f & (DDBLT_KEYSRC | DDBLT_KEYDEST | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDESTOVERRIDE)) && !(c & DDCAPS_COLORKEY))
        return 0;
    if ((d->rDest.right - d->rDest.left != d->rSrc.right - d->rSrc.left ||
         d->rDest.bottom - d->rDest.top != d->rSrc.bottom - d->rSrc.top) && !(c & DDCAPS_BLTSTRETCH))
        return 0;
    return (c & DDCAPS_BLT) != 0;
}

static DWORD PASCAL n_Blt(LPDDHAL_BLTDATA d)
{
    LPDDHALSURFCB_BLT f = VSURF(Blt, SURFCB32_BLT);
    /* the HAL blits between surfaces in video memory (DDK: the HAL is
     * not given system memory surfaces unless its caps say so) */
    if (f && in_vram(d->lpDDDestSurface) && (!d->lpDDSrcSurface || in_vram(d->lpDDSrcSurface)) && hal_can(d)) {
        /* a copy is a SRCCOPY raster operation, as drivers expect it */
        if (d->lpDDSrcSurface && !(d->dwFlags & DDBLT_COLORFILL) && !(d->dwFlags & DDBLT_ROP)) {
            d->dwFlags |= DDBLT_ROP;
            d->bltFX.dwROP = SRCCOPY;
        }
        d->Blt = f;
        if (f(d) == DDHAL_DRIVER_HANDLED) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
    }
    return hel.surf.Blt(d);
}

static DWORD PASCAL n_Lock(LPDDHAL_LOCKDATA d)
{
    LPDDHALSURFCB_LOCK f = VSURF(Lock, SURFCB32_LOCK);
    if (f && in_vram(d->lpDDSurface)) {
        d->Lock = f;
        d->lpSurfData = NULL;
        DWORD handled = f(d);
        /* A busy HAL may leave the wait to DirectDraw. Keep the common
         * case free of clock reads and bound a stuck driver's wait. */
        if (handled == DDHAL_DRIVER_HANDLED && d->ddRVal == DDERR_WASSTILLDRAWING &&
            (d->dwFlags & DDLOCK_WAIT) && !(d->dwFlags & DDLOCK_DONOTWAIT)) {
            DWORD start = GetTickCount();
            do {
                d->lpSurfData = NULL;
                d->ddRVal = DD_OK;
                handled = f(d);
            } while (handled == DDHAL_DRIVER_HANDLED && d->ddRVal == DDERR_WASSTILLDRAWING &&
                     GetTickCount() - start < 1000);
        }
        if (handled == DDHAL_DRIVER_HANDLED && d->lpSurfData) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
        if (handled == DDHAL_DRIVER_HANDLED && FAILED(d->ddRVal) && d->ddRVal != DDERR_UNSUPPORTED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.surf.Lock(d);
}

static DWORD PASCAL n_Unlock(LPDDHAL_UNLOCKDATA d)
{
    LPDDHALSURFCB_UNLOCK f = VSURF(Unlock, SURFCB32_UNLOCK);
    if (f && in_vram(d->lpDDSurface)) {
        d->Unlock = f;
        if (f(d) == DDHAL_DRIVER_HANDLED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.surf.Unlock(d);
}

static DWORD PASCAL n_GetBltStatus(LPDDHAL_GETBLTSTATUSDATA d)
{
    LPDDHALSURFCB_GETBLTSTATUS f = VSURF(GetBltStatus, SURFCB32_GETBLTSTATUS);
    if (f && in_vram(d->lpDDSurface)) {
        d->GetBltStatus = f;
        if (f(d) == DDHAL_DRIVER_HANDLED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.surf.GetBltStatus(d);
}

static DWORD PASCAL n_GetFlipStatus(LPDDHAL_GETFLIPSTATUSDATA d)
{
    LPDDHALSURFCB_GETFLIPSTATUS f = VSURF(GetFlipStatus, SURFCB32_GETFLIPSTATUS);
    if (f && in_vram(d->lpDDSurface)) {
        d->GetFlipStatus = f;
        if (f(d) == DDHAL_DRIVER_HANDLED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.surf.GetFlipStatus(d);
}

static DWORD PASCAL n_WaitForVerticalBlank(LPDDHAL_WAITFORVERTICALBLANKDATA d)
{
    LPDDHAL_WAITFORVERTICALBLANK f = VCB(WaitForVerticalBlank, CB32_WAITFORVERTICALBLANK);
    if (f && d->dwFlags != DDWAITVB_BLOCKBEGINEVENT) {
        d->WaitForVerticalBlank = f;
        if (f(d) == DDHAL_DRIVER_HANDLED) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
    }
    return hel.cb.WaitForVerticalBlank(d);
}

static DWORD PASCAL n_GetScanLine(LPDDHAL_GETSCANLINEDATA d)
{
    LPDDHAL_GETSCANLINE f = VCB(GetScanLine, CB32_GETSCANLINE);
    if (f) {
        d->GetScanLine = f;
        if (f(d) == DDHAL_DRIVER_HANDLED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.cb.GetScanLine(d);
}

/* GDI may restore the Win16 desktop on an explicit mode request too.
 * Never pass a VBE surface to a suspended driver. */
static DWORD PASCAL n_SetMode(LPDDHAL_SETMODEDATA d)
{
    DWORD r = ((LPDDHAL_SETMODE)hel.cb.SetMode)(d);
    if (SUCCEEDED(d->ddRVal)) {
        active = 0;
        if (disp.flags & W98RW_DISP_DRIVER)
            native_resume();
    }
    return r;
}

/* ---------------------------------------------------------------- setup */

static int esc(DWORD cmd, DWORD p1, void *out, int nout)
{
    DCICMD c = { cmd, p1, 0, DD_VERSION, 0 };
    HDC dc = GetDC(NULL);
    int r = ExtEscape(dc, DCICOMMAND, sizeof c, (LPCSTR)&c, nout, out);
    ReleaseDC(NULL, dc);
    return r;
}

static DDHALINFO hal;                   /* the driver's last DDHAL_SetInfo */
static VIDMEM heaps[4];
static DWORD heap_lo, heap_hi;          /* offsets from disp.fb */

/* the driver's description of video memory onto ours: the primary must be
 * GDI32's frame buffer. Prefer a linear heap. A rectangle spanning
 * whole scanlines can also use the HEL's allocator, one strip per surface. */
static int take_vmi(int require_heap)
{
    if ((BYTE *)hal.vmiData.fpPrimary != disp.fb || hal.vmiData.dwDisplayWidth != (DWORD)disp.w ||
        hal.vmiData.dwDisplayHeight != (DWORD)disp.h)
        return 0;
    heap_lo = heap_hi = 0;
    const VIDMEM *rect = NULL;
    for (DWORD i = 0; i < hal.vmiData.dwNumHeaps; i++) {
        const VIDMEM *v = &hal.vmiData.pvmList[i];
        if ((v->dwFlags & (VIDMEM_ISNONLOCAL | VIDMEM_HEAPDISABLED)) || v->fpStart < hal.vmiData.fpPrimary)
            continue;
        DWORD off = (DWORD)(v->fpStart - hal.vmiData.fpPrimary);
        if (off < (DWORD)(disp.pitch * disp.h))
            continue;
        if ((v->dwFlags & VIDMEM_ISLINEAR) && v->fpEnd > v->fpStart) {
            heap_lo = off;
            heap_hi = (DWORD)(v->fpEnd - hal.vmiData.fpPrimary) + 1;
            rect = NULL;
            break;
        }
        if (!rect && (v->dwFlags & VIDMEM_ISRECTANGULAR) && disp.pitch > 0 &&
            hal.vmiData.lDisplayPitch == disp.pitch && v->dwWidth == (DWORD)disp.pitch &&
            !(v->dwWidth & 63) && !(off % v->dwWidth) && v->dwHeight &&
            v->dwHeight <= (~(DWORD)v->fpStart) / v->dwWidth) {
            rect = v;
            heap_lo = off;
            heap_hi = off + v->dwWidth * v->dwHeight;
        }
    }
    if (require_heap && heap_hi <= heap_lo)
        return 0;
    hel_use_heap(heap_lo, heap_hi, rect);
    dd_gbl.vmiData.fpPrimary = hal.vmiData.fpPrimary;
    dd_gbl.vmiData.dwOffscreenAlign = hal.vmiData.dwOffscreenAlign ? hal.vmiData.dwOffscreenAlign : 8;
    dd_gbl.hInstance = hal.hInstance;
    dd_gbl.dwPDevice = (DWORD)hal.lpPDevice;
    return 1;
}

void native_resume(void)
{
    if (native.name && hal.vmiData.lDisplayPitch == disp.pitch && take_vmi(0))
        active = 1;
}

/* the escapes in the order of docs/cleanroom/ddhal.md section 2 */
int native_init(void)
{
    static int tried;
    if (tried)
        return active;
    tried = 1;
    char off[4];                        /* W98RW_DDHAL=0: the HEL only */
    if (GetEnvironmentVariableA("W98RW_DDHAL", off, sizeof off) == 1 && off[0] == '0')
        return 0;
    HMODULE w16 = GetModuleHandleA("W16HOST.DLL");
    if (!w16)
        return 0;                       /* GDI32 is not on a hosted driver */
    u16 (WINAPI *load)(const char *) = (void *)GetProcAddress(w16, "W16_LoadModule");
    u32 (WINAPI *proc)(u16, const char *) = (void *)GetProcAddress(w16, "W16_GetProcAddress");
    u32 (WINAPI *map_ls)(const void *, u32) = (void *)GetProcAddress(w16, "W16_MapLS");
    struct w16_ddhal *(WINAPI *halinfo)(void) = (void *)GetProcAddress(w16, "W16_DDHalInfo");
    if (!load || !proc || !map_ls || !halinfo)
        return 0;
    HDC dc = GetDC(NULL);
    WORD q = DCICOMMAND;
    int r = ExtEscape(dc, ESC_QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL);
    ReleaseDC(NULL, dc);
    if (!r)
        return 0;
    DWORD ver[3] = { 0 };
    esc(DDVERSIONINFO, DD_RUNTIME_VERSION, ver, sizeof ver);
    static DD32BITDRIVERDATA dn;
    if (esc(DDGET32BITDRIVERNAME, 0, &dn, sizeof dn) <= 0 || !dn.szName[0]) {
        dbgout("ddraw: the display driver names no HAL DLL\n");
        return 0;
    }
    dn.szName[sizeof dn.szName - 1] = 0;
    dn.szEntryPoint[sizeof dn.szEntryPoint - 1] = 0;
    HMODULE dll = LoadLibraryA(dn.szName);
    if (!dll) {                         /* the system folder */
        char path[MAX_PATH];
        UINT n = GetSystemDirectoryA(path, MAX_PATH - 20);
        if (n && n + strlen(dn.szName) + 2 < MAX_PATH) {
            path[n++] = '\\';
            strncpy_(path + n, dn.szName, MAX_PATH - n);
            dll = LoadLibraryA(path);
        }
    }
    DWORD (WINAPI *init)(DWORD) = dll ? (void *)GetProcAddress(dll, dn.szEntryPoint) : NULL;
    if (!init) {
        dbgout("ddraw: HAL DLL %s (%s) did not start\n", dn.szName, dn.szEntryPoint);
        return 0;
    }
    /* Some DLLs populate the shared block but return zero. Require a
     * fresh SetInfo with a usable 32-bit Blt and heap in that case. */
    DWORD driver_context = init(dn.dwContext);
    u16 m = load("W16DDHAL");
    static u32 fns[4];
    fns[0] = sizeof fns;
    for (int i = 1; i <= 3; i++)
        fns[i] = m ? proc(m, (const char *)(DWORD)i) : 0;
    if (!fns[1] || esc(DDNEWCALLBACKFNS, map_ls(fns, sizeof fns), NULL, 0) <= 0)
        return 0;
    DWORD hinst = 0;
    struct w16_ddhal *h0 = halinfo();
    DWORD before = h0 ? h0->calls : 0;
    if (esc(DDCREATEDRIVEROBJECT, 0, &hinst, sizeof hinst) <= 0)
        return 0;
    struct w16_ddhal *h = halinfo();
    if (!h || h->calls == before) {
        dbgout("ddraw: the display driver did not call DDHAL_SetInfo\n");
        return 0;
    }
    hal = h->info;
    int nh = hal.vmiData.dwNumHeaps < 4 ? (int)hal.vmiData.dwNumHeaps : 4;
    memcpy(heaps, hal.vmiData.pvmList, (DWORD)nh * sizeof heaps[0]);
    hal.vmiData.pvmList = heaps;
    hal.vmiData.dwNumHeaps = (DWORD)nh;
    if (hal.lpDDCallbacks)
        memcpy(&vcb, hal.lpDDCallbacks, hal.lpDDCallbacks->dwSize < sizeof vcb ? hal.lpDDCallbacks->dwSize : sizeof vcb);
    if (hal.lpDDSurfaceCallbacks)
        memcpy(&vsurf, hal.lpDDSurfaceCallbacks,
               hal.lpDDSurfaceCallbacks->dwSize < sizeof vsurf ? hal.lpDDSurfaceCallbacks->dwSize : sizeof vsurf);
    if (!driver_context && (!(vsurf.dwFlags & SURFCB32_BLT) || !vsurf.Blt || hal.vmiData.lDisplayPitch != disp.pitch)) {
        dbgout("ddraw: %s returned zero without a usable Blt at the desktop pitch\n", dn.szName);
        return 0;
    }
    if (!take_vmi(!driver_context)) {
        dbgout("ddraw: unusable HAL memory layout, primary %x, GDI frame buffer %x\n",
               (DWORD)hal.vmiData.fpPrimary, (DWORD)disp.fb);
        return 0;
    }

    /* DriverInit can return the flat driver context used by Lock and Blt.
     * Keep the full value for the driver, including a validated zero. */
    dd_gbl.dwReserved3 = driver_context;
    native = hel;                       /* the HEL does what the HAL does not */
    native.name = dn.szName;
    /* The Win98 GetCaps driver result describes the HAL even when a
     * callback can fall back to the HEL. The runtime adds windowed
     * rendering and the VGA modes available through GDI. */
    hal_caps = hal.ddCaps.dwCaps;
    native.caps.dwCaps = hal_caps;
    native.caps.dwCaps2 = hal.ddCaps.dwCaps2 | DDCAPS2_CANRENDERWINDOWED;
    native.caps.dwCKeyCaps = hal.ddCaps.dwCKeyCaps;
    native.caps.dwFXCaps = hal.ddCaps.dwFXCaps;
    native.caps.dwPalCaps = hal.ddCaps.dwPalCaps;
    native.caps.dwZBufferBitDepths = hal.ddCaps.dwZBufferBitDepths;
    native.caps.ddsCaps = hal.ddCaps.ddsCaps;
    memcpy(native.caps.dwRops, hal.ddCaps.dwRops, sizeof native.caps.dwRops);
    for (int i = 0; i < hel_nmodes(); i++) {
        const DDHALMODEINFO *m = hel_mode(i);
        if (m->wFlags & DDMODEINFO_MODEX)
            native.caps.ddsCaps.dwCaps |= DDSCAPS_MODEX;
        if (m->dwWidth == 320 && m->dwHeight == 200 && m->dwBPP == 8)
            native.caps.ddsCaps.dwCaps |= DDSCAPS_STANDARDVGAMODE;
    }
    native.caps.dwVidMemTotal = heap_hi > heap_lo ? heap_hi - heap_lo : 0;
    native.cb.SetMode = (LPDDHAL_SETMODE)n_SetMode;
    native.cb.WaitForVerticalBlank = n_WaitForVerticalBlank;
    native.cb.GetScanLine = n_GetScanLine;
    native.surf.Blt = n_Blt;
    native.surf.Lock = n_Lock;
    native.surf.Unlock = n_Unlock;
    native.surf.GetBltStatus = n_GetBltStatus;
    native.surf.GetFlipStatus = n_GetFlipStatus;
    ddrv = &native;
    active = 1;
    dbgout("ddraw: HAL of the display driver: %s, callbacks %x/%x, %u KiB video memory\n",
           dn.szName, vcb.dwFlags, vsurf.dwFlags, native.caps.dwVidMemTotal >> 10);
    return 1;
}

/* HAL calls the driver handled so far (tests) */
EXPORT DWORD WINAPI W98RW_DDHalCalls(void) { return active ? calls : (DWORD)-1; }
