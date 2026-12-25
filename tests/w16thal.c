/* W16THAL.DLL - the 32-bit half of the test drivers' DirectDraw HAL
 * (W16TEST.DRV and W16DISP.DRV), made as a Windows 98 display driver's
 * HAL DLL is made (docs/cleanroom/ddhal.md): DriverInit gets a 16:16
 * pointer to memory shared with the 16-bit driver, converts it with
 * KERNEL32's MapSL and writes the addresses of its callbacks there:
 * CreateSurface, Blt, Lock, WaitForVerticalBlank, GetBltStatus,
 * CanCreateSurface, DestroySurface, UpdateOverlay, SetOverlayPosition and Flip.
 * Blt really fills and copies 8-bit surfaces (the memory "screen" of
 * W16DISP.DRV); every callback counts its calls for the tests.
 * W16BANK.DRV publishes the same table without CreateSurface.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <ddraw.h>
#include <ddrawi.h>

#define HANDLED 1                       /* DDHAL_DRIVER_HANDLED */
#define NOTHANDLED 0

/* calls: CreateSurface +1, Blt +0x100 (W16TEST checks the sum);
 * fills, copies, locks, vertical blank waits, status queries */
static DWORD calls, n_fill, n_copy, n_lock, n_vb, n_status;
static DWORD driver_context;
static DWORD made, destroyed, last_caps2;
static FLATPTR first;
static FLATPTR visible;
static int flip_busy;
static FLATPTR page;
static DWORD runtime_pages;
static DWORD mode_sets;                 /* W16RECT.DRV counts here */

/* W16AGP.DRV's nonlocal heap: GetDriverInfo answers
 * GUID_MiscellaneousCallbacks with UpdateNonLocalHeap, which records
 * where DirectDraw put the heap. CreateSurface and Lock check the
 * addresses of nonlocal surfaces against it. */
static const GUID misc_guid = { 0xEFD60CC0, 0x49E7, 0x11D0, { 0x88, 0x9D, 0x00, 0xAA, 0x00, 0xBB, 0xB7, 0x6A } };
static DWORD nl_heap = (DWORD)-1, nl_updates, nl_seen, nl_bad;
static FLATPTR nl_lin, nl_dev;

typedef struct {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD dwHeap;
    FLATPTR fpGARTLin, fpGARTDev;
    ULONG_PTR reserved;
    HRESULT ddRVal;
    void *UpdateNonLocalHeap;
} NLHEAPDATA;

static DWORD WINAPI update_nonlocal(NLHEAPDATA *d)
{
    nl_updates++;
    const VIDMEM *v = d->dwHeap < d->lpDD->vmiData.dwNumHeaps ? &d->lpDD->vmiData.pvmList[d->dwHeap] : NULL;
    nl_heap = d->dwHeap;
    nl_lin = d->fpGARTLin;
    nl_dev = d->fpGARTDev;
    /* the heap DirectDraw lists at that index is the reserved one */
    if (!v || !(v->dwFlags & VIDMEM_ISNONLOCAL) || v->fpStart != d->fpGARTLin || !d->fpGARTDev)
        nl_bad++;
    d->ddRVal = DD_OK;
    return HANDLED;
}

static DWORD WINAPI get_driver_info(LPDDHAL_GETDRIVERINFODATA d)
{
    const BYTE *a = (const BYTE *)&d->guidInfo, *b = (const BYTE *)&misc_guid;
    for (int i = 0; i < 16; i++)
        if (a[i] != b[i]) {
            d->ddRVal = DDERR_CURRENTLYNOTAVAIL;
            return HANDLED;
        }
    DWORD *cb = d->lpvData;             /* DDHAL_DDMISCELLANEOUSCALLBACKS */
    if (!cb || d->dwExpectedSize < 16) {
        d->ddRVal = DDERR_INVALIDPARAMS;
        return HANDLED;
    }
    cb[0] = 16;
    cb[1] = 2;                          /* DDHAL_MISCCB32_UPDATENONLOCALHEAP */
    cb[2] = 0;
    cb[3] = (DWORD)update_nonlocal;
    d->dwActualSize = 16;
    d->ddRVal = DD_OK;
    return HANDLED;
}

/* a nonlocal surface: its memory is in the heap, the card's address
 * (SURFACE_PHYSICALVIDMEM) is the same offset in the aperture */
static void check_nonlocal(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (!(l->ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM))
        return;
    nl_seen++;
    LPDDRAWI_DDRAWSURFACE_GBL g = l->lpGbl;
    LPDDRAWI_DDRAWSURFACE_GBL_MORE m = GET_LPDDRAWSURFACE_GBL_MORE(g);
    const FLATPTR *h = (const FLATPTR *)g->lpVidMemHeap;      /* VMEMHEAP: fpGARTLin, fpGARTDev at 5, 6 */
    if (!g->fpVidMem || !m || !h || h[5] != nl_lin || h[6] != nl_dev || g->fpVidMem < nl_lin ||
        m->fpPhysicalVidMem != nl_dev + (g->fpVidMem - nl_lin))
        nl_bad++;
}

/* heap index (-1: never told), updates, nonlocal surfaces seen, bad */
__declspec(dllexport) DWORD WINAPI W16THAL_NonLocal(DWORD *out)
{
    out[0] = nl_updates;
    out[1] = nl_seen;
    out[2] = nl_bad;
    out[3] = (DWORD)nl_lin;
    out[4] = (DWORD)nl_dev;
    return nl_heap;
}


/* Select who allocates the next back buffer. Report which address
 * the most recent primary flip put on screen, even after Release. */
__declspec(dllexport) FLATPTR WINAPI W16THAL_Page(DWORD runtime)
{
    runtime_pages = runtime;
    return page;
}

static DWORD create_primary(LPDDHAL_CREATESURFACEDATA d)
{
    typedef FLATPTR (WINAPI *alloc_fn)(LPDDRAWI_DIRECTDRAW_GBL, int, DWORD, DWORD);
    alloc_fn alloc = (alloc_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "DDHAL32_VidMemAlloc");
    LPDDRAWI_DDRAWSURFACE_LCL front = d->lplpSList[0];
    d->ddRVal = DDERR_INVALIDOBJECT;
    if (!alloc || d->dwSCnt < 2 || d->dwSCnt != d->lpDDSurfaceDesc->dwBackBufferCount + 1 ||
        d->lpDDSurfaceDesc->dwFlags != (DDSD_CAPS | DDSD_BACKBUFFERCOUNT) ||
        front->lpGbl->fpVidMem != d->lpDD->vmiData.fpPrimary || front->lpGbl->lPitch != 640)
        return HANDLED;
    page = front->lpGbl->fpVidMem;
    if (runtime_pages)
        front->lpGbl->fpVidMem = 0;
    for (DWORD i = 1; i < d->dwSCnt; i++) {
        LPDDRAWI_DDRAWSURFACE_LCL b = d->lplpSList[i];
        if (b->lpGbl->fpVidMem || b->lpGbl->lPitch != 640 ||     /* the bytes of a row */
            !(b->dwFlags & DDRAWISURF_PARTOFPRIMARYCHAIN) || !(b->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
            return HANDLED;
        b->lpGbl->lPitch = runtime_pages == 2 ? 0 : 640;         /* CIRRUSMM.DRV leaves the pitch too */
        if (!runtime_pages) {
            FLATPTR base = alloc(d->lpDD, 0, 640 * 480 + 64, 1);
            if (!base) {
                d->ddRVal = DDERR_OUTOFVIDEOMEMORY;
                return HANDLED;
            }
            b->lpGbl->fpVidMem = base + 64;
        }
    }
    d->ddRVal = DD_OK;
    return runtime_pages ? NOTHANDLED : HANDLED;
}

/* HALTEST uses widths 65..70 to select different driver replies on
 * W16DISP's linear heap. The other tests use runtime allocation. */
static DWORD WINAPI can_create(LPDDHAL_CANCREATESURFACEDATA d)
{
    const DDSURFACEDESC *s = d->lpDDSurfaceDesc;
    DWORD code = s->ddpfPixelFormat.dwFourCC;
    if ((s->dwFlags & DDSD_PIXELFORMAT) && (s->ddpfPixelFormat.dwFlags & DDPF_FOURCC) && s->dwWidth == 70 &&
        code != MAKEFOURCC('Y', 'U', 'Y', '2')) {
        d->ddRVal = DD_OK;               /* CreateSurface leaves allocation to the runtime */
        return HANDLED;
    }
    if ((s->dwFlags & DDSD_PIXELFORMAT) && (s->ddpfPixelFormat.dwFlags & DDPF_FOURCC) &&
        s->ddpfPixelFormat.dwFourCC == MAKEFOURCC('Y', 'V', 'U', '9') &&
        ((s->ddsCaps.dwCaps & DDSCAPS_OFFSCREENPLAIN) || s->dwHeight == 16)) {
        d->ddRVal = DDERR_OUTOFVIDEOMEMORY;     /* like IYUV on the Rage Pro's BASE driver */
        return HANDLED;
    }
    if ((s->dwFlags & DDSD_PIXELFORMAT) && (s->ddpfPixelFormat.dwFlags & DDPF_FOURCC) &&
        code == MAKEFOURCC('Z', 'Z', 'Z', 'Z')) {
        d->ddRVal = DDERR_INVALIDPIXELFORMAT;
        return HANDLED;
    }
    if ((s->dwFlags & DDSD_PIXELFORMAT) && (s->ddpfPixelFormat.dwFlags & DDPF_FOURCC) &&
        code == MAKEFOURCC('Y', 'V', '1', '2') && s->dwHeight == 24) {
        d->ddRVal = DD_OK;               /* CreateSurface sets the pitch only, as ATIR3 does */
        return HANDLED;
    }
    if ((s->dwFlags & DDSD_PIXELFORMAT) && s->ddpfPixelFormat.dwFlags == DDPF_ALPHA) {
        if (s->ddpfPixelFormat.dwAlphaBitDepth != 8 && s->ddpfPixelFormat.dwAlphaBitDepth != 2)
            return NOTHANDLED;
        d->ddRVal = s->ddsCaps.dwCaps & DDSCAPS_TEXTURE ? DDERR_UNSUPPORTED : DD_OK;
        return HANDLED;
    }
    if (d->lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) {
        /* the format, and the old field too; the old flag only for DD1 to 3 */
        d->ddRVal = (s->dwFlags & DDSD_PIXELFORMAT) && s->ddpfPixelFormat.dwFlags == DDPF_ZBUFFER &&
                    !(s->dwFlags & DDSD_ZBUFFERBITDEPTH) == (s->dwSize != sizeof *s) &&
                    s->ddpfPixelFormat.dwZBufferBitDepth == 16 && s->dwZBufferBitDepth == 16 &&
                    !d->bIsDifferentPixelFormat ? DD_OK : DDERR_UNSUPPORTED;
        return HANDLED;
    }
    if ((s->dwFlags & DDSD_PIXELFORMAT) && (s->ddpfPixelFormat.dwFlags & DDPF_RGB) && s->dwWidth == 65) {
        d->ddRVal = DD_OK;              /* this driver takes one width in another format */
        return HANDLED;
    }
    if (d->lpDDSurfaceDesc->dwWidth != 66)
        return NOTHANDLED;
    d->ddRVal = DDERR_INVALIDPIXELFORMAT;
    return HANDLED;
}

static DWORD WINAPI create_surface(LPDDHAL_CREATESURFACEDATA d)
{
    calls++;
    d->ddRVal = DD_OK;
    if (!d->lpDDSurfaceDesc)             /* W16TEST's empty request */
        return HANDLED;
    if (d->lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)
        return create_primary(d);
    if (d->lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM) {
        /* the runtime allocates: the heap must already be known */
        LPDDRAWI_DDRAWSURFACE_LCL l = d->lplpSList[0];
        if (!(l->ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM) || l->lpGbl->fpVidMem || !nl_updates ||
            l->lpGbl->lpVidMemHeap == NULL)
            nl_bad++;
        return HANDLED;                  /* fpVidMem still zero */
    }
    /* The legacy depth field also implies an explicit global format. */
    if (!!(d->lpDDSurfaceDesc->dwFlags & (DDSD_PIXELFORMAT | DDSD_ZBUFFERBITDEPTH)) !=
        !!(d->lplpSList[0]->dwFlags & DDRAWISURF_HASPIXELFORMAT)) {
        d->ddRVal = DDERR_INVALIDPIXELFORMAT;
        return HANDLED;
    }
    last_caps2 = d->lplpSList[0]->lpSurfMore->ddsCapsEx.dwCaps2;
    DWORD w = d->lpDDSurfaceDesc->dwWidth;
    int yuv = (d->lpDDSurfaceDesc->ddpfPixelFormat.dwFlags & DDPF_FOURCC) != 0;
    int z = (d->lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) != 0;
    /* a code that the list leaves out, taken with 8 bits only, as BASE does */
    if (yuv && d->lpDDSurfaceDesc->ddpfPixelFormat.dwFourCC == MAKEFOURCC('V', 'B', 'I', 'D') &&
        d->lpDDSurfaceDesc->ddpfPixelFormat.dwYUVBitCount != 8) {
        d->ddRVal = E_NOTIMPL;
        return HANDLED;
    }
    if (yuv && w == 64 && d->lpDDSurfaceDesc->dwHeight == 24) {
        d->lplpSList[0]->lpGbl->lPitch = 64;
        return HANDLED;                  /* fpVidMem still zero */
    }
    if ((z ? w != 33 : w < (yuv ? 64u : 65u) || w > 70) || d->lpDDSurfaceDesc->dwHeight != 32)
        return HANDLED;                  /* fpVidMem still zero */
    if (w == 70)
        return NOTHANDLED;
    typedef FLATPTR (WINAPI *alloc_fn)(LPDDRAWI_DIRECTDRAW_GBL, int, DWORD, DWORD);
    alloc_fn alloc = (alloc_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "DDHAL32_VidMemAlloc");
    LPDDRAWI_DDRAWSURFACE_GBL g = d->lplpSList[0]->lpGbl;
    if (yuv && w == 64 && (d->lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_FLIP)) {
        d->ddRVal = DDERR_INVALIDOBJECT;
        if (!alloc || !(d->lpDDSurfaceDesc->dwFlags & DDSD_BACKBUFFERCOUNT) ||
            d->dwSCnt != d->lpDDSurfaceDesc->dwBackBufferCount + 1 || d->dwSCnt < 2)
            return HANDLED;
        for (DWORD i = 0; i < d->dwSCnt; i++) {
            LPDDRAWI_DDRAWSURFACE_LCL l = d->lplpSList[i];
            DWORD role = i == 0 ? DDSCAPS_FRONTBUFFER : i == 1 ? DDSCAPS_BACKBUFFER : 0;
            if ((l->ddsCaps.dwCaps & (DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER)) != role ||
                !l->lpAttachList || l->lpAttachList->lpAttached != d->lplpSList[(i + 1) % d->dwSCnt] ||
                l->lpGbl->fpVidMem || l->lpGbl->lPitch != -1)
                return HANDLED;
            FLATPTR p = alloc(d->lpDD, 0, 128 * 32 + 64, 1);
            if (!p || d->dwSCnt == 4) {  /* leave a partial allocation */
                d->ddRVal = DDERR_OUTOFVIDEOMEMORY;
                return HANDLED;
            }
            l->lpGbl->lPitch = 128;
            l->lpGbl->fpVidMem = p + 64;
            l->lpGbl->dwReserved1 = p;
        }
        if (d->dwSCnt == 5)             /* one block claimed twice */
            d->lplpSList[1]->lpGbl->fpVidMem = g->fpVidMem;
        d->ddRVal = DD_OK;
        return HANDLED;
    }
    if (!alloc || g->fpVidMem || d->dwSCnt != 1) {
        d->ddRVal = DDERR_INVALIDOBJECT;
        return HANDLED;
    }
    /* planar YUV: rows of Y at 16 bytes, the block of the packed size,
     * as the Rage Pro's BASE driver allocates them */
    DWORD code = d->lpDDSurfaceDesc->ddpfPixelFormat.dwFourCC;
    int planar = yuv && (code == MAKEFOURCC('Y', 'V', '1', '2') || code == MAKEFOURCC('Y', 'V', 'U', '9'));
    g->lPitch = planar ? (LONG)((w + 15) & ~15u) : 128;
    if (w == 69) {                       /* belongs to another surface */
        g->fpVidMem = first;
        return HANDLED;
    }
    FLATPTR p = alloc(d->lpDD, 0, w == 68 ? 128 : 128 * 32 + 64, 1);
    if (!p || w == 67) {                 /* fail after allocating */
        d->ddRVal = DDERR_OUTOFVIDEOMEMORY;
        return HANDLED;
    }
    g->fpVidMem = p + 64;                /* 68 leaves too little space */
    if (w == 65) {
        first = g->fpVidMem;
        made++;
    }
    return HANDLED;
}

static DWORD WINAPI destroy_surface(LPDDHAL_DESTROYSURFACEDATA d)
{
    typedef void (WINAPI *free_fn)(LPDDRAWI_DIRECTDRAW_GBL, int, FLATPTR);
    free_fn give = (free_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "DDHAL32_VidMemFree");
    LPDDRAWI_DDRAWSURFACE_GBL g = d->lpDDSurface->lpGbl;
    if (!give)
        return NOTHANDLED;
    give(d->lpDD, 0, g->fpVidMem);
    if (g->wWidth == 65)
        destroyed++;
    d->ddRVal = DD_OK;
    return HANDLED;
}

/* dwCaps2 of the last surface that the driver was asked to make */
__declspec(dllexport) DWORD WINAPI W16THAL_Caps2(void) { return last_caps2; }

__declspec(dllexport) DWORD WINAPI W16THAL_Allocations(void) { return made | (destroyed << 16); }

static BYTE *at(LPDDRAWI_DDRAWSURFACE_LCL l, LONG x, LONG y)
{
    return (BYTE *)l->lpGbl->fpVidMem + y * l->lpGbl->lPitch + x;
}

/* HALTEST inspects the callback packet independently of pixel readback. */
static DWORD last_alpha[5];
__declspec(dllexport) void WINAPI W16THAL_Alpha(DWORD *out)
{
    for (int i = 0; i < 5; i++)
        out[i] = last_alpha[i];
}

/* Colour fills and same-size copies. Like BASE, take explicit keys
 * in the callback packet and prefer the source if both are supplied. */
/* the next n blits answer DDERR_WASSTILLDRAWING, as a busy blitter does */
static DWORD blt_busy;
__declspec(dllexport) void WINAPI W16THAL_SetBltBusy(DWORD n) { blt_busy = n; }

static DWORD WINAPI blt(LPDDHAL_BLTDATA d)
{
    calls += 0x100;
    LPDDRAWI_DDRAWSURFACE_LCL dl = d->lpDDDestSurface, sl = d->lpDDSrcSurface;
    if (!dl)
        return HANDLED;                 /* W16TEST's call with empty data */
    if (blt_busy) {
        blt_busy--;
        d->ddRVal = DDERR_WASSTILLDRAWING;
        return HANDLED;
    }
    check_nonlocal(dl);
    if (sl)
        check_nonlocal(sl);
    if (dl->lpGbl->ddpfSurface.dwRGBBitCount < 8 || (dl->lpGbl->ddpfSurface.dwFlags & DDPF_FOURCC))
        return NOTHANDLED;              /* no YUV drawing: the runtime decides */
    RECTL r = d->rDest;
    LONG w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0)
        return NOTHANDLED;
    if ((d->dwFlags & DDBLT_DEPTHFILL) && (dl->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) &&
        dl->lpGbl->ddpfSurface.dwZBufferBitDepth == 16) {
        for (LONG y = 0; y < h; y++) {
            WORD *p = (WORD *)at(dl, 2 * r.left, r.top + y);
            for (LONG x = 0; x < w; x++)
                p[x] = (WORD)d->bltFX.dwFillDepth;
        }
        n_fill++;
    } else if (d->dwFlags & DDBLT_COLORFILL) {
        BYTE c = (BYTE)d->bltFX.dwFillColor;
        for (LONG y = 0; y < h; y++) {
            BYTE *p = at(dl, r.left, r.top + y);
            for (LONG x = 0; x < w; x++)
                p[x] = c;
        }
        n_fill++;
    } else if (sl && (d->dwFlags & DDBLT_ROP) && d->bltFX.dwROP == SRCCOPY &&
               !(d->dwFlags & (DDBLT_KEYSRC | DDBLT_KEYDEST)) &&
               d->rSrc.right - d->rSrc.left == w && d->rSrc.bottom - d->rSrc.top == h) {
        if ((sl->dwFlags | dl->dwFlags) & DDRAWISURF_HASPIXELFORMAT) {
            d->ddRVal = DDERR_INVALIDPIXELFORMAT;  /* expect desktop pixels */
            return HANDLED;
        }
        last_alpha[0] = d->dwFlags;
        last_alpha[1] = d->bltFX.dwAlphaSrcConstBitDepth;
        last_alpha[2] = d->bltFX.dwAlphaSrcConst;
        last_alpha[3] = d->bltFX.dwAlphaDestConstBitDepth;
        last_alpha[4] = d->bltFX.dwAlphaDestConst;
        int up = sl == dl && d->rSrc.top < r.top;   /* overlapping: bottom up */
        int keyed = (d->dwFlags & DDBLT_KEYSRCOVERRIDE) != 0;
        BYTE key = (BYTE)d->bltFX.ddckSrcColorkey.dwColorSpaceLowValue;
        int dest = (d->dwFlags & DDBLT_KEYDESTOVERRIDE) != 0;
        BYTE match = (BYTE)d->bltFX.ddckDestColorkey.dwColorSpaceLowValue;
        for (LONG i = 0; i < h; i++) {
            LONG y = up ? h - 1 - i : i;
            BYTE *p = at(dl, r.left, r.top + y);
            const BYTE *q = at(sl, d->rSrc.left, d->rSrc.top + y);
            int reverse = p > q;
            for (LONG j = 0; j < w; j++) {
                LONG x = reverse ? w - j - 1 : j;
                if (keyed ? q[x] != key : !dest || p[x] == match)
                    p[x] = q[x];
            }
        }
        n_copy++;
    } else
        return NOTHANDLED;
    d->ddRVal = DD_OK;
    return HANDLED;
}

/* Stay busy for one non-waiting request and the first attempt with
 * DDLOCK_WAIT. Then let DirectDraw compute the pointer. */
static DWORD WINAPI lock(LPDDHAL_LOCKDATA d)
{
    if (!d->lpDD || d->lpDD->dwReserved3 != driver_context) {
        d->ddRVal = DDERR_INVALIDOBJECT;
        return HANDLED;
    }
    check_nonlocal(d->lpDDSurface);
    if (d->lpDDSurface->ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM) {
        d->ddRVal = DD_OK;
        return NOTHANDLED;
    }
    n_lock++;
    if (n_lock <= 2) {
        d->ddRVal = DDERR_WASSTILLDRAWING;
        return HANDLED;
    }
    d->ddRVal = DD_OK;
    return NOTHANDLED;
}

/* DDHAL_WAITFORVERTICALBLANKDATA (lpDD, dwFlags, bIsInVB, hEvent, ddRVal,
 * ...), and DDHAL_GETBLTSTATUSDATA below: mingw-w64's ddrawi.h does not
 * define them */
static DWORD WINAPI wait_vb(DWORD *d)
{
    n_vb++;
    d[2] = TRUE;
    d[4] = DD_OK;
    return HANDLED;
}

/* Ask the next completion polls to report a pending hardware blit. */
static DWORD busy_polls;
__declspec(dllexport) void WINAPI W16THAL_SetBusy(DWORD polls) { busy_polls = polls; }

/* DDHAL_GETBLTSTATUSDATA (lpDD, lpDDSurface, dwFlags, ddRVal, ...) */
static DWORD WINAPI blt_status(DWORD *d)
{
    n_status++;
    d[3] = DD_OK;
    if (d[2] == DDGBS_ISBLTDONE && busy_polls) {
        busy_polls--;
        d[3] = DDERR_WASSTILLDRAWING;
    }
    return HANDLED;
}

static DWORD WINAPI flip(LPDDHAL_FLIPDATA d)
{
    if (d->lpSurfCurr->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE) {
        FLATPTR target = d->lpSurfTarg->lpGbl->fpVidMem;
        if (!page)                      /* W16BANK.DRV: no CreateSurface named the front */
            page = d->lpSurfCurr->lpGbl->fpVidMem;
        if (d->Flip != flip || d->lpSurfCurr->lpGbl->fpVidMem != page || !target || target == page ||
            !(d->lpSurfTarg->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
            d->ddRVal = DDERR_INVALIDOBJECT;
        else if (d->dwFlags & DDFLIP_DONOTWAIT)
            d->ddRVal = DDERR_WASSTILLDRAWING;
        else {
            page = target;
            d->ddRVal = DD_OK;
        }
        return HANDLED;
    }
    if (d->dwFlags & DDFLIP_NOVSYNC)
        return NOTHANDLED;              /* test the UpdateOverlay fallback */
    LPDDRAWI_DDRAWSURFACE_GBL a = d->lpSurfCurr->lpGbl, b = d->lpSurfTarg->lpGbl;
    if (d->Flip != flip || visible != a->fpVidMem || b->fpVidMem == visible ||
        a->dwReserved1 + 64 != a->fpVidMem || b->dwReserved1 + 64 != b->fpVidMem)
        d->ddRVal = DDERR_INVALIDOBJECT;
    else if ((d->dwFlags & DDFLIP_DONOTWAIT) || flip_busy++ == 0)
        d->ddRVal = DDERR_WASSTILLDRAWING;
    else {
        visible = b->fpVidMem;
        d->ddRVal = DD_OK;
    }
    return HANDLED;
}

static DWORD WINAPI update_overlay(LPDDHAL_UPDATEOVERLAYDATA d)
{
    d->ddRVal = DDERR_INVALIDPARAMS;
    if (d->lpDDSrcSurface && (d->lpDDSrcSurface->ddsCaps.dwCaps & DDSCAPS_FLIP)) {
        FLATPTR p = d->lpDDSrcSurface->lpGbl->fpVidMem;
        if (d->dwFlags & DDOVER_SHOW) {
            if (visible && d->rDest.top == 52)
                return HANDLED;          /* refuse to change the front */
            visible = p;
            flip_busy = 0;
        } else if (p != visible)
            return HANDLED;
        else
            visible = 0;
    }
    /* HALTEST moves the keyed rectangle down two rows. Check that
     * both comparisons actually reached the driver, including values. */
    if ((d->dwFlags & DDOVER_SHOW) && d->rDest.top == 50) {
        DWORD keys = DDOVER_KEYDESTOVERRIDE | DDOVER_KEYSRCOVERRIDE;
        if ((d->dwFlags & (keys | DDOVER_KEYDEST | DDOVER_KEYSRC)) != keys ||
            d->overlayFX.dckDestColorkey.dwColorSpaceLowValue != 0x1c ||
            d->overlayFX.dckDestColorkey.dwColorSpaceHighValue != 0x1c ||
            d->overlayFX.dckSrcColorkey.dwColorSpaceLowValue != 0x37 ||
            d->overlayFX.dckSrcColorkey.dwColorSpaceHighValue != 0x37)
            return HANDLED;
    }
    if (d->lpDDSrcSurface && d->lpDDSrcSurface->lpGbl->fpVidMem &&
        d->lpDDDestSurface && d->UpdateOverlay == update_overlay &&
        ((d->dwFlags & DDOVER_HIDE) || (d->rSrc.right == 64 && d->rDest.left == 32)))
        d->ddRVal = DD_OK;
    return HANDLED;
}

/* DDHAL_SETOVERLAYPOSITIONDATA is incomplete in mingw-w64. */
static DWORD WINAPI move_overlay(DWORD *d)
{
    d[5] = d[1] && d[2] && d[3] == 208 && d[4] == 240 ? DD_OK : DDERR_INVALIDPOSITION;
    return HANDLED;
}

__declspec(dllexport) DWORD WINAPI W16THAL_Calls(void) { return calls; }

/* fills, copies, locks, vertical blank waits and status queries */
__declspec(dllexport) void WINAPI W16THAL_Counts(DWORD *out)
{
    out[0] = n_fill;
    out[1] = n_copy;
    out[2] = n_lock;
    out[3] = n_vb;
    out[4] = n_status;
}

__declspec(dllexport) DWORD WINAPI DriverInit(DWORD context)
{
    typedef void *(WINAPI *mapsl_fn)(DWORD);
    mapsl_fn map = (mapsl_fn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "MapSL");
    DWORD *shared = map ? map(context) : 0;
    if (!shared)
        return 0;
    shared[0] = (DWORD)create_surface;
    shared[1] = (DWORD)blt;
    shared[2] = (DWORD)lock;
    shared[3] = (DWORD)wait_vb;
    shared[4] = (DWORD)blt_status;
    shared[5] = (DWORD)can_create;
    shared[6] = (DWORD)destroy_surface;
    shared[7] = (DWORD)update_overlay;
    shared[8] = (DWORD)move_overlay;
    shared[9] = (DWORD)flip;
    shared[10] = (DWORD)get_driver_info;
    driver_context = (DWORD)shared;
    return driver_context;
}

/* W16RECT.DRV publishes its callbacks even with a zero init result. In its
 * ReEnable it writes to our memory until its DestroyDriver, as ATI2DRAA.DRV does. */
__declspec(dllexport) DWORD WINAPI InitZero(DWORD context)
{
    if (DriverInit(context))
        ((DWORD *)driver_context)[11] = (DWORD)&mode_sets;
    driver_context = 0;
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
