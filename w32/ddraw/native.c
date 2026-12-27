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
#define CB32_CREATESURFACE 0x02
#define CB32_WAITFORVERTICALBLANK 0x10
#define CB32_CANCREATESURFACE 0x20
#define CB32_GETSCANLINE 0x80
#define SURFCB32_DESTROYSURFACE 0x01
#define SURFCB32_FLIP 0x02
#define SURFCB32_LOCK 0x08
#define SURFCB32_UNLOCK 0x10
#define SURFCB32_BLT 0x20
#define SURFCB32_SETCOLORKEY 0x40
#define SURFCB32_GETBLTSTATUS 0x100
#define SURFCB32_GETFLIPSTATUS 0x200
#define SURFCB32_UPDATEOVERLAY 0x400
#define SURFCB32_SETOVERLAYPOSITION 0x800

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
/* The driver described no heap at all: every surface, the primary
 * included, gets its memory from the driver's CreateSurface (Rendition's
 * drivers; docs/cleanroom/ddhal.md, "A driver without heaps"). */
static int own_vram;
static LPDDHAL_GETAVAILDRIVERMEMORY avail_memory;
/* The surfaces are tiled and the CPU reaches them only through a window
 * that the driver's Lock gives (Savage4, docs/cleanroom/ddhal.md, "Tiled
 * surfaces"): lPitch is the window's, not that of the memory. */
static int tiled;

static struct w16_ddhal *(WINAPI *halinfo)(void);   /* set once the driver's HAL DLL runs */
int native_active(void) { return active; }
int native_connected(void) { return halinfo != NULL; }
struct surface *native_client;

/* ------------------------------------------------------------ wrappers */

static LONG first_pitch(const struct surface *s);

static int in_vram(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    return l && (l->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) != 0;
}

/* the vendor's function when its flag says it is a 32-bit one */
#define VCB(name, flag) (active && (vcb.dwFlags & (flag)) ? vcb.name : NULL)
#define VSURF(name, flag) (active && (vsurf.dwFlags & (flag)) ? vsurf.name : NULL)

static void clear_placement(struct surface *s)
{
    s->mem_root = NULL;
    s->gbl.fpVidMem = 0;
    s->gbl.dwBlockSizeX = s->gbl.dwBlockSizeY = 0;
    s->gbl.dwReserved1 = s->lcl.dwReserved1 = 0;
}

/* The driver forgets the surface. What it frees meanwhile through the
 * heap exports belongs to client. */
static void tell_destroy(struct surface *s, struct surface *client)
{
    LPDDHALSURFCB_DESTROYSURFACE f = VSURF(DestroySurface, SURFCB32_DESTROYSURFACE);
    if (!f || dd_detaching)
        return;
    DDHAL_DESTROYSURFACEDATA d = { &dd_gbl, &s->lcl, DD_OK, NULL };
    struct surface *prev = native_client;
    native_client = client;
    f(&d);
    native_client = prev;
}

/* the depth formats a DirectX 6 driver lists (GUID_ZPixelFormats) */
#define DEPTHS_MAX 16
static DWORD ndepths;
int native_depths(void) { return active && ndepths; }

/* another RGB format than the screen's needs the driver's word */
static int needs_word(const DDPIXELFORMAT *pf, DWORD type)
{
    return active && (pf->dwFlags & DDPF_RGB) && !screen_format(pf) &&
           !(type & (DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER));
}

/* CanCreateSurface: 0 when the driver has no opinion, else its answer is in *hr */
static int driver_checks(DDSURFACEDESC2 *desc, BOOL different, HRESULT *hr)
{
    LPDDHAL_CANCREATESURFACE can = VCB(CanCreateSurface, CB32_CANCREATESURFACE);
    DDHAL_CANCREATESURFACEDATA c = { &dd_gbl, (DDSURFACEDESC *)desc, different, DD_OK, NULL };
    int handled = can && can(&c) == DDHAL_DRIVER_HANDLED;
    if (can)
        TRACE("driver's CanCreateSurface(%x, %ux%u, depth %u): %u, %x\n", desc->ddsCaps.dwCaps, desc->dwWidth,
              desc->dwHeight, desc->ddpfPixelFormat.dwFlags & DDPF_ZBUFFER ? desc->ddpfPixelFormat.dwZBufferBitDepth : 0, handled, c.ddRVal);
    *hr = handled ? c.ddRVal : DD_OK;
    return handled;
}

/* CreateSurface; the memory the driver takes meanwhile belongs to client */
static DWORD driver_makes(LPDDHAL_CREATESURFACE make, struct surface *client, DDSURFACEDESC2 *desc,
                          LPDDRAWI_DDRAWSURFACE_LCL *list, DWORD n, HRESULT *hr)
{
    DDHAL_CREATESURFACEDATA d = { &dd_gbl, (DDSURFACEDESC *)desc, list, n, DD_OK, NULL };
    struct surface *prev = native_client;
    native_client = client;
    DWORD r = make(&d);
    TRACE("driver's CreateSurface(%x, %ux%u, %u surfaces): %u, %x, at %x pitch %d blocks %x %x\n", desc->ddsCaps.dwCaps,
          desc->dwWidth, desc->dwHeight, n, r, d.ddRVal, (DWORD)list[0]->lpGbl->fpVidMem, list[0]->lpGbl->lPitch,
          list[0]->lpGbl->dwBlockSizeX, list[0]->lpGbl->dwBlockSizeY);
    native_client = prev;
    /* The driver is told the kind of memory only when the program names
     * it: Banshee's refuses a primary chain with DDSCAPS_LOCALVIDMEM. */
    for (DWORD i = 0; i < n; i++)
        if (!(list[i]->ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM))
            list[i]->ddsCaps.dwCaps |= DDSCAPS_LOCALVIDMEM;
    *hr = d.ddRVal;
    return r;
}

/* While a callback runs, the heap exports tag the driver's allocations
 * with the surface. A separate identity is needed even when the next
 * mode puts the heap back at exactly the same address. */
void native_release(struct surface *s)
{
    s->native_mem = s->hal_seen = 0;
    tell_destroy(s, s->mem_root ? s->mem_root : s);
    vram_discard(s);
    clear_placement(s);
}

/* the driver's CreateSurface can be asked for memory */
static int can_make(void)
{
    return own_vram || (dd_gbl.vmiData.dwNumHeaps && (dd_gbl.vmiData.pvmList[0].dwFlags & VIDMEM_ISLINEAR));
}

/* The driver's heaps are rectangular (S3MM.DRV): it places nothing itself. */
int native_rectangular(void) { return active && !can_make() && dd_gbl.vmiData.dwNumHeaps; }

/* the levels of a mipmap chain (mem_root) can share one block */
static int claim(struct surface *owner, struct surface *s, DWORD size)
{
    if (own_vram)                       /* the driver's own bookkeeping */
        return s->gbl.fpVidMem > (FLATPTR)disp.fb && s->gbl.fpVidMem + size > s->gbl.fpVidMem;
    return s->mem_root ? vram_holds(owner, s->gbl.fpVidMem, size) : vram_claim(owner, s, s->gbl.fpVidMem, size);
}

/* The driver's CreateSurface noted the surface (its dwReserved1) and left
 * the memory to DirectDraw: DestroySurface ends the note. */
void native_forget(struct surface *s)
{
    s->hal_seen = 0;
    tell_destroy(s, native_client);
    s->gbl.dwReserved1 = s->lcl.dwReserved1 = 0;
}

/* the memory of s in h rows of the given pitch, 0 when that is no layout */
static DWORD memory_size(const struct surface *s, LONG pitch)
{
    const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
    if (tiled && !(pf->dwFlags & DDPF_FOURCC))
        pitch = pitch >= (LONG)row_bytes(s->desc.dwWidth, pf) ? (LONG)row_bytes(s->desc.dwWidth, pf) : 0;
    return surface_bytes(s->desc.dwWidth, s->desc.dwHeight, pitch, pf);
}

static int claim_rows(struct surface *owner, struct surface *s)
{
    LONG pitch = s->gbl.lPitch;
    const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
    DWORD size = memory_size(s, pitch);
    /* A FourCC whose layout DirectDraw does not know: the driver vouches
     * for the size, the block must still belong to this surface. */
    if ((pf->dwFlags & DDPF_FOURCC) && !yuv_bits(pf))
        return s->gbl.fpVidMem && pitch > 0 && claim(owner, s, 1);
    return s->gbl.fpVidMem && size && (DWORD)pitch >= row_bytes(s->desc.dwWidth, pf) &&
           claim(owner, s, size);
}

/* The rows the driver chose are in the nonlocal heap, whose blocks have
 * no owner: the driver frees them. */
static int nonlocal_rows(struct surface *s)
{
    LONG pitch = s->gbl.lPitch;
    DWORD size = surface_bytes(s->desc.dwWidth, s->desc.dwHeight, pitch, &s->desc.ddpfPixelFormat);
    return size && pitch > 0 && (DWORD)pitch >= row_bytes(s->desc.dwWidth, &s->desc.ddpfPixelFormat) &&
           agp_contains(s->gbl.fpVidMem) && agp_contains(s->gbl.fpVidMem + size - 1);
}

/* The driver chose the pitch and asks for dwBlockSizeX bytes in each of
 * dwBlockSizeY rows (S3MM.DRV, for an overlay). The memory is ours to
 * free, DestroySurface still tells the driver. */
static HRESULT place_block(struct surface *s)
{
    LONG row = (LONG)s->gbl.dwBlockSizeX, pitch = s->gbl.lPitch;
    DWORD rows = s->gbl.dwBlockSizeY;
    DWORD size = pitch > 0 && (DWORD)pitch >= row_bytes(s->desc.dwWidth, &s->desc.ddpfPixelFormat)
                 ? memory_size(s, pitch) : 0;
    if (!size || row <= 0 || !rows || rows > 0x7fffffffu / (DWORD)row)
        return DDERR_INVALIDPIXELFORMAT;
    LONG heap = row;
    DWORD off = vram_surface(&heap, rows, s->desc.ddsCaps.dwCaps, 0);
    if (!off)
        return DDERR_OUTOFVIDEOMEMORY;
    /* full rows of the heap are one piece, narrower ones want its pitch */
    int fits = (heap == row && size <= (DWORD)row * rows) ||
               (heap == pitch && row_bytes(s->desc.dwWidth, &s->desc.ddpfPixelFormat) <= (DWORD)row &&
                s->desc.dwHeight <= rows && !yuv_planar_shift(&s->desc.ddpfPixelFormat));
    if (!fits) {
        vram_free(off);
        return DDERR_INVALIDPIXELFORMAT;
    }
    s->gbl.fpVidMem = (FLATPTR)disp.fb + off;
    s->desc.lPitch = pitch;
    s->hal_seen = 1;
    return DD_OK;
}

/* The members of a chain in rectangular heaps: an overlay's or the
 * primary's, whose first page the driver has already. */
static HRESULT place_members(struct surface *root)
{
    struct surface *s = root;
    do {
        HRESULT hr = DDERR_INVALIDPIXELFORMAT;
        s->hal_seen = 0;
        if (s->is_primary) {
            s->gbl.fpVidMem = (FLATPTR)disp.fb;
            s->gbl.lPitch = disp.pitch;
            hr = DD_OK;
        } else if (s->gbl.fpVidMem == DDHAL_PLEASEALLOC_BLOCKSIZE && (!root->is_primary || s->gbl.lPitch == disp.pitch)) {
            hr = place_block(s);
        }
        if (FAILED(hr)) {
            for (struct surface *u = root; u != s; u = u->chain) {
                if (u->is_primary) {
                    tell_destroy(u, native_client);
                    clear_placement(u);
                    continue;
                }
                DWORD off = (DWORD)u->gbl.fpVidMem - (DWORD)disp.fb;
                native_forget(u);
                vram_free(off);
                clear_placement(u);
            }
            do {
                clear_placement(s);
                s = s->chain;
            } while (s != root);
            return hr;
        }
        s = s->chain;
    } while (s != root);
    calls++;
    return DD_OK;
}

/* One CreateSurface for the whole ring. The driver already owns
 * the desktop page in a primary chain. Only the backs need memory. */
HRESULT native_chain(struct surface *root)
{
    int primary = root->is_primary;
    if (primary && (!(native.caps.ddsCaps.dwCaps & DDSCAPS_FLIP) || !VSURF(Flip, SURFCB32_FLIP)))
        return DDERR_NOFLIPHW;
    LPDDHAL_CREATESURFACE make = VCB(CreateSurface, CB32_CREATESURFACE);
    int members = native_rectangular();
    if ((!make && !primary) || !(can_make() || members))
        return primary ? DDERR_NOFLIPHW : DDERR_NOOVERLAYHW;
    DDSURFACEDESC2 desc = { 0 };
    desc.dwSize = root->version < 4 ? sizeof(DDSURFACEDESC) : sizeof desc;
    desc.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    if (!primary) {
        desc.dwFlags |= DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        desc.dwWidth = root->desc.dwWidth;
        desc.dwHeight = root->desc.dwHeight;
        desc.ddpfPixelFormat = root->desc.ddpfPixelFormat;
    }
    desc.dwBackBufferCount = root->desc.dwBackBufferCount;
    desc.ddsCaps.dwCaps = root->desc.ddsCaps.dwCaps & ~(DDSCAPS_FRONTBUFFER | DDSCAPS_LOCALVIDMEM | DDSCAPS_VISIBLE);
    HRESULT hr;
    if (driver_checks(&desc, !primary && !screen_format(&root->desc.ddpfPixelFormat), &hr) && FAILED(hr))
        return hr;
    /* A driver that flips but has no CreateSurface (CIRRUSMM.DRV on the
     * GD5429) leaves the back buffers to DirectDraw: Windows 98 SE takes
     * them from the driver's heap at the display pitch (E05). */
    if (!make)
        return S_FALSE;

    LPDDRAWI_DDRAWSURFACE_LCL list[MAX_BACK + 1];
    struct surface *s = root;
    DWORD n = 0;
    do {
        list[n++] = &s->lcl;
        s->lcl.ddsCaps.dwCaps = (s->desc.ddsCaps.dwCaps & ~(DWORD)(DDSCAPS_SYSTEMMEMORY | DDSCAPS_LOCALVIDMEM)) |
                                DDSCAPS_VIDEOMEMORY;
        if (!s->is_primary) {
            s->gbl.fpVidMem = 0;
            s->gbl.lPitch = first_pitch(s);
        }
        s = s->chain;
    } while (s != root);
    DWORD r = driver_makes(make, root, &desc, list, n, &hr);
    if (SUCCEEDED(hr) && (primary ? root->chain->gbl.fpVidMem == DDHAL_PLEASEALLOC_BLOCKSIZE : members || tiled))
        return place_members(root);
    if (r != DDHAL_DRIVER_HANDLED || FAILED(hr)) {
        vram_discard(root);
        /* Some drivers supply the display pitch and leave every
         * address to DirectDraw, or leave the pitch too (CIRRUSMM.DRV on
         * the GD5446). Do not accept partial placements. */
        int pages = primary && r == DDHAL_DRIVER_NOTHANDLED && SUCCEEDED(hr);
        /* A lost chain can be restored again after a failed attempt. */
        do {
            if ((s->gbl.lPitch && s->gbl.lPitch != disp.pitch) || (s->gbl.fpVidMem &&
                (!s->is_primary || (BYTE *)s->gbl.fpVidMem != disp.fb)))
                pages = 0;
            clear_placement(s);
            s = s->chain;
        } while (s != root);
        if (pages)
            return S_FALSE;
        return r == DDHAL_DRIVER_HANDLED ? hr : DDERR_INVALIDPIXELFORMAT;
    }
    /* Claim the front last, so no two members can share a block. */
    int valid = 1;
    do {
        s = s->chain;
        if (primary && s->gbl.lPitch != disp.pitch)
            valid = 0;
        if (s->is_primary ? (BYTE *)s->gbl.fpVidMem != disp.fb : !claim_rows(root, s))
            valid = 0;
    } while (s != root);
    if (!valid) {
        do {
            s = s->chain;
            native_release(s);
        } while (s != root);
        return DDERR_INVALIDPIXELFORMAT;
    }
    calls++;
    return DD_OK;
}

/* A single primary: the driver owns its page already, but a driver
 * without heaps keeps a record of its own for every surface it is shown
 * and Lock and Blt look it up. */
void native_primary(struct surface *s)
{
    LPDDHAL_CREATESURFACE make = VCB(CreateSurface, CB32_CREATESURFACE);
    if (!make || s->native_mem)
        return;
    DDSURFACEDESC2 desc = { 0 };
    desc.dwSize = s->version < 4 ? sizeof(DDSURFACEDESC) : sizeof desc;
    desc.dwFlags = DDSD_CAPS;
    desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HRESULT hr;
    if (driver_checks(&desc, 0, &hr) && FAILED(hr))
        return;
    LPDDRAWI_DDRAWSURFACE_LCL list[] = { &s->lcl };
    DWORD r = driver_makes(make, native_client, &desc, list, 1, &hr);
    dbgout("ddraw: primary made by the driver: %u, %x, at %x, pitch %d, reserved %x\n", r, hr,
           (DWORD)s->gbl.fpVidMem, s->gbl.lPitch, (DWORD)s->lcl.dwReserved1);
    if (SUCCEEDED(hr)) {                /* handled or not, the record is there */
        s->native_mem = 1;
        calls++;
    } else {
        clear_placement(s);
    }
    s->gbl.fpVidMem = (FLATPTR)disp.fb;
    s->gbl.lPitch = disp.pitch;
}

/* GetAvailDriverMemory: the memory a driver manages itself, beside the
 * heaps it described */
void native_vidmem(DWORD caps, DWORD *total, DWORD *freeb)
{
    if (!active || !avail_memory)
        return;
    DDHAL_GETAVAILDRIVERMEMORYDATA d;
    memset(&d, 0, sizeof d);
    d.lpDD = &dd_gbl;
    d.DDSCaps.dwCaps = caps;
    d.GetAvailDriverMemory = avail_memory;
    if (avail_memory(&d) != DDHAL_DRIVER_HANDLED || FAILED(d.ddRVal))
        return;
    dbgout("ddraw: GetAvailDriverMemory(%x): total %u, free %u\n", caps, d.dwTotal, d.dwFree);
    *total += d.dwTotal;
    *freeb += d.dwFree;
}

HRESULT native_flip(struct surface *front, struct surface *target, DWORD flags)
{
    LPDDHALSURFCB_FLIP f = VSURF(Flip, SURFCB32_FLIP);
    if (!f)
        return S_FALSE;
    /* DirectDraw waits itself: SE's drivers do not see DDFLIP_WAIT */
    DDHAL_FLIPDATA d = { &dd_gbl, &front->lcl, &target->lcl, flags & ~DDFLIP_WAIT, DD_OK, f, NULL, NULL };
    DWORD handled = f(&d);
    if ((flags & DDFLIP_WAIT) && !(flags & DDFLIP_DONOTWAIT))
        UNTIL_DRAWN(handled, d.ddRVal, f(&d));
    if (handled != DDHAL_DRIVER_HANDLED)
        return S_FALSE;
    calls++;
    return d.ddRVal;
}

/* what the driver is asked for one surface of s's size; the caller adds the format */
/* The request as the driver is told of it: the structure is that of the
 * program's interface. A depth buffer has its format there, and its depth
 * in the old field too unless some of its bits are a stencil. */
static DDSURFACEDESC2 single_desc(const struct surface *s, DWORD caps)
{
    DDSURFACEDESC2 desc = { 0 };
    desc.dwSize = s->version < 4 ? sizeof(DDSURFACEDESC) : sizeof desc;
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.dwWidth = s->desc.dwWidth;
    desc.dwHeight = s->desc.dwHeight;
    desc.ddsCaps.dwCaps = caps;
    if (caps & DDSCAPS_ZBUFFER) {
        const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
        desc.dwFlags |= DDSD_PIXELFORMAT | (s->version < 4 ? DDSD_ZBUFFERBITDEPTH : 0);
        desc.ddpfPixelFormat = *pf;
        if (!(pf->dwFlags & DDPF_STENCILBUFFER))
            desc.dwMipMapCount = pf->dwZBufferBitDepth;     /* DDSURFACEDESC.dwZBufferBitDepth */
    }
    return desc;
}

/* bIsDifferentPixelFormat. Windows 98 SE says so of a depth buffer only
 * to a driver that lists its depth formats. */
static BOOL format_differs(const struct surface *s, DWORD type)
{
    return type & DDSCAPS_ZBUFFER ? ndepths != 0 : (s->lcl.dwFlags & DDRAWISURF_HASPIXELFORMAT) != 0;
}

/* The pitch before the driver sets its own: the bytes of a row, and
 * -1 for a FourCC format. */
static LONG first_pitch(const struct surface *s)
{
    const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
    return pf->dwFlags & DDPF_FOURCC ? -1 : (LONG)row_bytes(s->desc.dwWidth, pf);
}

/* An offscreen flipping chain or a mipmap chain: one CanCreateSurface and
 * one CreateSurface with all its surfaces, root first, as Windows 98 SE
 * asks. The driver takes a block for each (BASE for flipping chains,
 * ATIR3) or one for all (BASE for mipmaps), of local memory or of the
 * nonlocal heap. S_FALSE: the runtime places each of them; the driver's
 * notes stay. */
HRESULT native_list(struct surface *root, struct surface **part, int n, int nonlocal)
{
    LPDDHAL_CREATESURFACE make = VCB(CreateSurface, CB32_CREATESURFACE);
    const DDPIXELFORMAT *pf = &root->desc.ddpfPixelFormat;
    DWORD caps = root->desc.ddsCaps.dwCaps & ~(DDSCAPS_FRONTBUFFER | DDSCAPS_LOCALVIDMEM);
    DWORD memory = DDSCAPS_VIDEOMEMORY | (nonlocal ? DDSCAPS_NONLOCALVIDMEM : 0);
    if (nonlocal)
        caps |= DDSCAPS_NONLOCALVIDMEM;
    int texture = (caps & DDSCAPS_TEXTURE) != 0;
    int other = needs_word(pf, caps);
    BOOL different = (root->lcl.dwFlags & DDRAWISURF_HASPIXELFORMAT) != 0;
    DDSURFACEDESC2 desc = single_desc(root, caps | DDSCAPS_VIDEOMEMORY);
    if (root->chain) {
        desc.dwFlags |= DDSD_BACKBUFFERCOUNT;
        desc.dwBackBufferCount = root->desc.dwBackBufferCount;
    } else {
        desc.dwFlags |= DDSD_MIPMAPCOUNT;
        desc.dwMipMapCount = (DWORD)n;
    }
    if (different) {
        desc.dwFlags |= DDSD_PIXELFORMAT;
        desc.ddpfPixelFormat = *pf;
    }
    HRESULT hr;
    int checked = driver_checks(&desc, different, &hr);
    if (other && (!checked || FAILED(hr)))
        return DDERR_INVALIDPIXELFORMAT;
    if (FAILED(hr))
        return hr == DDERR_UNSUPPORTED && !texture ? S_FALSE : hr;
    if (!make || !can_make())
        return S_FALSE;

    LPDDRAWI_DDRAWSURFACE_LCL list[MAX_BACK + 1];
    if (n > MAX_BACK + 1)
        return S_FALSE;
    for (int i = 0; i < n; i++) {
        struct surface *s = part[i];
        list[i] = &s->lcl;
        s->lcl.ddsCaps.dwCaps = (s->desc.ddsCaps.dwCaps & ~(DWORD)DDSCAPS_SYSTEMMEMORY) | memory;
        s->gbl.fpVidMem = 0;
        s->gbl.lPitch = first_pitch(s);
        if (nonlocal)
            s->gbl.lpVidMemHeap = agp_vmemheap();
    }
    DWORD r = driver_makes(make, root, &desc, list, (DWORD)n, &hr);
    int placed = r == DDHAL_DRIVER_HANDLED && SUCCEEDED(hr), valid = placed;
    for (int i = 0; i < n; i++)
        placed = placed && part[i]->gbl.fpVidMem;
    /* Claim the front last, so no two members can share a block. */
    for (int i = n - 1; placed && i >= 0; i--) {
        part[i]->mem_root = root->chain || !i ? NULL : root;
        valid = (nonlocal ? nonlocal_rows(part[i]) : claim_rows(root, part[i])) && valid;
    }
    if (placed && valid) {
        calls++;
        return DD_OK;
    }
    if (placed) {                       /* outside the driver's own blocks */
        for (int i = n - 1; i >= 0; i--)
            native_release(part[i]);
        hr = S_FALSE;
    } else
        vram_discard(root);
    for (int i = 0; i < n; i++) {
        struct surface *s = part[i];
        if (FAILED(hr) || placed)
            clear_placement(s);
        s->gbl.fpVidMem = 0;
        s->gbl.dwBlockSizeX = s->gbl.dwBlockSizeY = 0;
        s->gbl.lpVidMemHeap = NULL;
        s->gbl.lPitch = s->desc.lPitch;
        s->hal_seen = s->gbl.dwReserved1 || s->lcl.dwReserved1;
    }
    if (r == DDHAL_DRIVER_HANDLED && FAILED(hr) && hr != DDERR_UNSUPPORTED)
        return hr;
    return pf->dwFlags & DDPF_FOURCC ? DDERR_INVALIDPIXELFORMAT : S_FALSE;   /* a layout only the driver knows */
}

int native_nonlocal(void) { return active && agp_active(); }

/* s has its address and pitch in the nonlocal heap. */
void native_bind_nonlocal(struct surface *s, int by_driver)
{
    s->desc.lPitch = s->gbl.lPitch;
    s->gbl.lpVidMemHeap = agp_vmemheap();
    s->gbl_more.fpPhysicalVidMem = agp_device_address(s->gbl.fpVidMem);
    s->bits = (BYTE *)s->gbl.fpVidMem;
    s->nonlocal = by_driver ? 2 : 1;
}

/* An explicit request for nonlocal video memory (DDSCAPS_NONLOCALVIDMEM).
 * The driver checks it and may take the block itself from the nonlocal
 * heap (HeapVidMemAllocAligned); otherwise DirectDraw allocates it there.
 * The surface's lpVidMemHeap names the heap and its "global more" part
 * the address the card uses (SURFACE_PHYSICALVIDMEM). S_FALSE: the driver
 * put it in local memory instead (BASE, a texture that is a 3D target). */
HRESULT native_place_nonlocal(struct surface *s)
{
    if (!native_nonlocal())
        return DDERR_NONONLOCALVIDMEM;
    DWORD caps = s->desc.ddsCaps.dwCaps;
    DWORD type = caps & ~(DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_NONLOCALVIDMEM);
    const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
    BOOL different = format_differs(s, type);
    DDSURFACEDESC2 desc = single_desc(s, type | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    if (different) {
        desc.dwFlags |= DDSD_PIXELFORMAT;
        desc.ddpfPixelFormat = *pf;
    }
    HRESULT hr;
    int checked = driver_checks(&desc, different, &hr);
    if (needs_word(pf, type) && !checked)
        return DDERR_INVALIDPIXELFORMAT;
    if (FAILED(hr))
        return hr;

    DDRAWI_DDRAWSURFACE_GBL old_gbl = s->gbl;
    DDRAWI_DDRAWSURFACE_LCL old_lcl = s->lcl;
    s->lcl.ddsCaps.dwCaps = desc.ddsCaps.dwCaps;
    s->gbl.fpVidMem = 0;
    s->gbl.lPitch = first_pitch(s);
    s->gbl.lpVidMemHeap = agp_vmemheap();
    LPDDHAL_CREATESURFACE make = VCB(CreateSurface, CB32_CREATESURFACE);
    LPDDRAWI_DDRAWSURFACE_LCL list[] = { &s->lcl };
    DWORD r = make ? driver_makes(make, s, &desc, list, 1, &hr) : DDHAL_DRIVER_NOTHANDLED;
    if (r == DDHAL_DRIVER_HANDLED && FAILED(hr)) {
        s->gbl = old_gbl;
        s->lcl = old_lcl;
        return hr;
    }
    FLATPTR p = s->gbl.fpVidMem;
    if (r == DDHAL_DRIVER_HANDLED && p && (s->lcl.ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM) && claim_rows(s, s)) {
        s->gbl.lpVidMemHeap = old_gbl.lpVidMemHeap;
        s->desc.lPitch = s->gbl.lPitch;
        s->native_mem = 1;
        calls++;
        return S_FALSE;
    }
    int by_driver = p && agp_contains(p) && s->gbl.lPitch > 0;
    if (!by_driver) {
        DWORD align = dd_gbl.vmiData.dwOffscreenAlign;
        if (type & DDSCAPS_TEXTURE)
            align = dd_gbl.vmiData.dwTextureAlign ? dd_gbl.vmiData.dwTextureAlign : align;
        if (align < 8)
            align = 8;
        DWORD row = row_bytes(s->desc.dwWidth, pf);
        const VIDMEM *v = agp_heap();
        /* the heap names the surfaces that must not go there, as local
         * ones do (vram_surface): BASE's no flipping chain */
        if (!row || row > 0x7fffffffu - align || (caps & v->ddsCaps.dwCaps & v->ddsCapsAlt.dwCaps))
            p = 0;
        else {
            LONG pitch = (LONG)((row + align - 1) / align * align);
            DWORD size = surface_bytes(s->desc.dwWidth, s->desc.dwHeight, pitch, pf);
            s->gbl.lPitch = pitch;
            p = size ? agp_alloc(size, 0) : 0;   /* like a local one: only the pitch is aligned */
        }
    }
    if (!p) {
        if (r == DDHAL_DRIVER_HANDLED)          /* the driver knows the surface: let it go */
            tell_destroy(s, native_client);
        s->gbl = old_gbl;
        s->lcl = old_lcl;
        return DDERR_OUTOFVIDEOMEMORY;
    }
    s->gbl.fpVidMem = p;
    native_bind_nonlocal(s, by_driver);
    s->native_mem = r == DDHAL_DRIVER_HANDLED;
    calls++;
    return DD_OK;
}

/* Back to the heap (mem_release): the runtime's own blocks; the driver
 * frees what it took when DestroySurface tells it. */
void native_release_nonlocal(struct surface *s)
{
    if (s->native_mem)
        native_release(s);
    if (s->nonlocal == 1 && s->gen == mode_gen)
        agp_free((FLATPTR)s->bits);     /* (after a mode change the heap is new) */
    s->nonlocal = 0;
    s->gbl.lpVidMemHeap = NULL;
    s->gbl_more.fpPhysicalVidMem = 0;
}

/* Give the driver a chance to allocate a single local surface before
 * the HEL reserves any memory.
 * CanCreateSurface may decline even when CreateSurface handles it. */
HRESULT native_place(struct surface *s)
{
    LPDDHAL_CREATESURFACE make = VCB(CreateSurface, CB32_CREATESURFACE);
    DWORD caps = s->desc.ddsCaps.dwCaps;
    DWORD type = caps & ~(DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
    int alpha = pf->dwFlags == DDPF_ALPHA;
    int yuv = (pf->dwFlags & DDPF_FOURCC) && native_overlays();
    int other = needs_word(pf, type);
    int texture = (type & DDSCAPS_TEXTURE) != 0;
    int plain = !type || type == DDSCAPS_OFFSCREENPLAIN;
    HRESULT declined = yuv ? DDERR_INVALIDPIXELFORMAT : S_FALSE;
    if (s->root ? s->root->listed : s->listed)
        return S_FALSE;                 /* native_list has asked */
    if (alpha)
        declined = texture ? DDERR_UNSUPPORTED : DDERR_INVALIDPIXELFORMAT;
    /* A driver with rectangular heaps places nothing itself, but only it
     * knows how large a YUV overlay is. */
    int place = make && !s->root && !(type & DDSCAPS_FLIP) &&
                (can_make() || (yuv && type == DDSCAPS_OVERLAY && dd_gbl.vmiData.dwNumHeaps));
    if (!place && !other)
        return declined;

    BOOL different = format_differs(s, type);
    DDSURFACEDESC2 desc = single_desc(s, type | DDSCAPS_VIDEOMEMORY);
    if ((type & DDSCAPS_ZBUFFER) && !(pf->dwFlags & DDPF_ZBUFFER))
        return S_FALSE;
    if (different) {
        desc.dwFlags |= DDSD_PIXELFORMAT;
        desc.ddpfPixelFormat = *pf;
    }
    HRESULT check;
    int checked = driver_checks(&desc, different, &check);
    if (other && (!checked || FAILED(check)))
        return DDERR_INVALIDPIXELFORMAT;
    if (!place)
        return S_FALSE;
    /* a texture format that the driver was asked about and does not know (Verite 1000) */
    if (texture && different && !checked && !alpha && !yuv && VCB(CanCreateSurface, CB32_CANCREATESURFACE))
        return DDERR_INVALIDPIXELFORMAT;
    if (checked) {
        if (FAILED(check))
            return check == DDERR_UNSUPPORTED && !alpha && !yuv && !texture ? declined : check;
    } else if (alpha) {
        /* For alpha-only formats NOTHANDLED offers no hardware path.
         * A successful check may still leave allocation to DirectDraw. */
        return declined;
    }

    DDRAWI_DDRAWSURFACE_GBL old_gbl = s->gbl;
    DDRAWI_DDRAWSURFACE_LCL old_lcl = s->lcl;
    DDRAWI_DDRAWSURFACE_MORE old_more = s->more;
    s->lcl.ddsCaps.dwCaps = desc.ddsCaps.dwCaps | (caps & DDSCAPS_LOCALVIDMEM);
    s->gbl.fpVidMem = 0;
    s->gbl.lPitch = first_pitch(s);
    LPDDRAWI_DDRAWSURFACE_LCL list[] = { &s->lcl };
    HRESULT made, hr = yuv ? DDERR_INVALIDPIXELFORMAT : S_FALSE;
    DWORD r = driver_makes(make, s, &desc, list, 1, &made);
    if (SUCCEEDED(made) && s->gbl.fpVidMem == DDHAL_PLEASEALLOC_BLOCKSIZE) {
        hr = place_block(s);
        if (SUCCEEDED(hr)) {
            calls++;
            return hr;
        }
        r = DDHAL_DRIVER_NOTHANDLED;    /* nothing to give back but the note */
        s->gbl.fpVidMem = 0;
    }
    if (r == DDHAL_DRIVER_HANDLED && SUCCEEDED(made) && s->gbl.fpVidMem) {
        if (claim_rows(s, s)) {
            s->native_mem = 1;
            s->desc.lPitch = s->gbl.lPitch;
            calls++;
            return DD_OK;
        }
        native_release(s);
    } else {
        vram_discard(s);
        /* A driver may accept YUV of a known layout but leave a plain
         * surface to DirectDraw (ATIR3: packed at 8 bpp, and YV12, of which
         * it only sets the pitch). An overlay still needs a driver
         * buffer. Never replace a short or otherwise invalid allocation. */
        if (yuv && yuv_bits(pf) && plain && checked && check == DD_OK &&
            SUCCEEDED(made) && !s->gbl.fpVidMem &&
            (r == DDHAL_DRIVER_NOTHANDLED || (s->gbl.lPitch > 0 && (DWORD)s->gbl.lPitch >= row_bytes(s->desc.dwWidth, pf))))
            hr = S_FALSE;
        /* E_NOTIMPL is the same number: BASE's answer to VBID that is not
         * 8 bits, which Windows 98 SE hands to the program. */
        if (r == DDHAL_DRIVER_HANDLED && FAILED(made) && (made != DDERR_UNSUPPORTED || yuv))
            hr = made;
    }
    DWORD note = s->gbl.dwReserved1, lnote = s->lcl.dwReserved1;
    s->gbl = old_gbl;
    s->lcl = old_lcl;
    s->more = old_more;
    int told = r == DDHAL_DRIVER_NOTHANDLED ? note || lnote : yuv;
    if (told && SUCCEEDED(made) && hr == S_FALSE) {
        s->gbl.dwReserved1 = note;
        s->lcl.dwReserved1 = lnote;
        s->hal_seen = 1;
    }
    return hr;
}

void native_leave_mode(void)
{
    if (!active)
        return;
    for (struct ddraw *dd = all_dd; dd; dd = dd->next)
        for (struct surface *s = dd->surfaces; s; s = s->next)
            if (s->native_mem)
                native_release(s);
            else if (s->hal_seen)
                native_forget(s);
    active = 0;
}

/* Fills, copies, stretching and colour keys use the driver's caps.
 * Let the driver see alpha flags on those copies. Both ATI drivers
 * handle forms of alpha that their effect masks omit. */
static int hal_can(LPDDHAL_BLTDATA d)
{
    DWORD f = d->dwFlags, c = hal_caps, keys = native.caps.dwCKeyCaps;
    const DWORD *rops = native.caps.dwRops;
    if (d->lpDDSrcSurface && !(f & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) && !in_vram(d->lpDDSrcSurface)) {
        c = hal_caps & DDCAPS_CANBLTSYSMEM ? native.caps.dwSVBCaps : 0;
        keys = native.caps.dwSVBCKeyCaps;
        rops = native.caps.dwSVBRops;
    }
    if ((f & (DDBLT_ZBUFFER | DDBLT_ROTATIONANGLE)) ||
        ((f & DDBLT_DDFX) && d->bltFX.dwDDFX))
        return 0;
    if (f & DDBLT_DEPTHFILL)
        return (c & DDCAPS_BLTDEPTHFILL) && (d->lpDDDestSurface->ddsCaps.dwCaps & DDSCAPS_ZBUFFER);
    if (f & DDBLT_COLORFILL)
        return (c & DDCAPS_BLTCOLORFILL) != 0;
    if (!d->lpDDSrcSurface)
        return 0;
    if ((f & DDBLT_ROP) && d->bltFX.dwROP != SRCCOPY) {
        DWORD rop = d->bltFX.dwROP;
        if (rop != SRCINVERT || !(rops[rop >> 21] & (1u << ((rop >> 16) & 31))))
            return 0;
    }
    DWORD src = f & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE);
    DWORD dst = f & (DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE);
    if (src || dst) {
        if (!(c & DDCAPS_COLORKEY))
            return 0;
        if ((src && !(keys & DDCKEYCAPS_SRCBLT)) ||
            (dst && !(keys & DDCKEYCAPS_DESTBLT)))
            return 0;
    }
    if ((d->rDest.right - d->rDest.left != d->rSrc.right - d->rSrc.left ||
         d->rDest.bottom - d->rDest.top != d->rSrc.bottom - d->rSrc.top) && !(c & DDCAPS_BLTSTRETCH))
        return 0;
    return (c & DDCAPS_BLT) != 0;
}

static DWORD PASCAL n_Blt(LPDDHAL_BLTDATA d)
{
    LPDDHALSURFCB_BLT f = VSURF(Blt, SURFCB32_BLT);
    /* The HAL blits into video memory, from system memory only what its
     * caps for that direction name (hal_can). BASE keeps some textures
     * tiled: only its own copy puts the texels where the chip looks. */
    if (f && in_vram(d->lpDDDestSurface) && hal_can(d)) {
        DWORD flags = d->dwFlags;
        /* a copy is a SRCCOPY raster operation, as drivers expect it */
        if (d->lpDDSrcSurface && !(d->dwFlags & DDBLT_COLORFILL) && !(d->dwFlags & DDBLT_ROP)) {
            d->dwFlags |= DDBLT_ROP;
            d->bltFX.dwROP = SRCCOPY;
        }
        /* Blt has validated each side. Pass stored keys in the same
         * callback fields as explicit overrides, even with both keys. */
        if (d->dwFlags & DDBLT_KEYSRC) {
            d->bltFX.ddckSrcColorkey = d->lpDDSrcSurface->ddckCKSrcBlt;
            d->dwFlags = (d->dwFlags & ~DDBLT_KEYSRC) | DDBLT_KEYSRCOVERRIDE;
        }
        if ((d->dwFlags & DDBLT_KEYDEST) && d->lpDDSrcSurface) {
            /* SE checks the destination flag but Blt sends the source
             * surface's last destination value. BltFast supplies its
             * own override. See the palette ramp in ati-base.md. */
            d->bltFX.ddckDestColorkey = d->lpDDSrcSurface->ddckCKDestBlt;
            d->dwFlags = (d->dwFlags & ~DDBLT_KEYDEST) | DDBLT_KEYDESTOVERRIDE;
        }
        /* Keep the constant flags but zero the callback fields if the
         * HAL lists no constant depths. See ati-base.md. */
        if ((flags & DDBLT_ALPHASRCCONSTOVERRIDE) && !native.caps.dwAlphaBltConstBitDepths) {
            d->bltFX.dwAlphaSrcConstBitDepth = 0;
            d->bltFX.dwAlphaSrcConst = 0;
        }
        if ((flags & DDBLT_ALPHADESTCONSTOVERRIDE) && !native.caps.dwAlphaBltConstBitDepths) {
            d->bltFX.dwAlphaDestConstBitDepth = 0;
            d->bltFX.dwAlphaDestConst = 0;
        }
        d->Blt = f;
        DWORD handled = f(d);
        /* A busy blitter answers DDERR_WASSTILLDRAWING (BASE's Rage Pro
         * HAL while its previous fill or copy runs). With DDBLT_WAIT
         * DirectDraw asks again, as for Lock and Flip; a program's
         * BltFast(WAIT) never sees the busy answer on Windows 98, and no
         * copy from system memory does, whatever its flags: DDBLT_ASYNC
         * only lets BASE return before the copy ends (Unreal gives up
         * on the error). */
        if (((d->dwFlags & DDBLT_WAIT) && !(d->dwFlags & DDBLT_DONOTWAIT)) ||
            (d->lpDDSrcSurface && !in_vram(d->lpDDSrcSurface)))
            UNTIL_DRAWN(handled, d->ddRVal, f(d));
        if (handled == DDHAL_DRIVER_HANDLED) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
        d->dwFlags = flags;      /* let the HEL resolve stored keys itself */
    }
    return hel.surf.Blt(d);
}

#pragma GCC push_options
#pragma GCC optimize("O2")
int native_copies(const struct surface *s, DWORD flags)
{
    DWORD need = DDCAPS_BLT;
    if (flags & ~(DDBLT_WAIT | DDBLT_DONOTWAIT | DDBLT_KEYSRC))
        return 0;
    if (flags & DDBLT_KEYSRC) {
        /* one comparison in the hardware cannot represent a range */
        if (!(native.caps.dwCKeyCaps & DDCKEYCAPS_SRCBLT) || key_range(&s->desc.ddckCKSrcBlt))
            return 0;
        need |= DDCAPS_COLORKEY;
    }
    return (hal_caps & need) == need && ddrv == &native && VSURF(Blt, SURFCB32_BLT);
}

/* the same packet as n_Blt's */
int native_copy(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags, HRESULT *hr)
{
    LPDDHALSURFCB_BLT f = vsurf.Blt;
    DDHAL_BLTDATA b;
    blt_packet(&b, d, dr, s, sr, (flags & ~DDBLT_KEYSRC) | DDBLT_ROP, NULL);
    b.bltFX.dwROP = SRCCOPY;
    if (flags & DDBLT_KEYSRC) {
        b.bltFX.ddckSrcColorkey = s->lcl.ddckCKSrcBlt;
        b.dwFlags |= DDBLT_KEYSRCOVERRIDE;
    }
    b.Blt = f;
    DWORD handled = f(&b);
    if ((flags & DDBLT_WAIT) && !(flags & DDBLT_DONOTWAIT))
        UNTIL_DRAWN(handled, b.ddRVal, f(&b));
    if (handled != DDHAL_DRIVER_HANDLED)
        return 0;
    calls++;
    *hr = b.ddRVal;
    return 1;
}
#pragma GCC pop_options

static DWORD PASCAL n_Lock(LPDDHAL_LOCKDATA d)
{
    LPDDHALSURFCB_LOCK f = VSURF(Lock, SURFCB32_LOCK);
    if (f && in_vram(d->lpDDSurface)) {
        d->Lock = f;
        d->lpSurfData = NULL;
        DWORD handled = f(d);
        /* a busy HAL may leave the wait to DirectDraw */
        if ((d->dwFlags & DDLOCK_WAIT) && !(d->dwFlags & DDLOCK_DONOTWAIT))
            UNTIL_DRAWN(handled, d->ddRVal, (d->lpSurfData = NULL, f(d)));
        if (handled == DDHAL_DRIVER_HANDLED && d->lpSurfData) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
        if (handled == DDHAL_DRIVER_HANDLED && FAILED(d->ddRVal) && d->ddRVal != DDERR_UNSUPPORTED)
            return DDHAL_DRIVER_HANDLED;
    }
    return hel.surf.Lock(d);
}

/* the callbacks that only choose between the HAL and the HEL */
#define PASS_ON(name, data, flag)                                               \
static DWORD PASCAL n_##name(data d)                                            \
{                                                                               \
    __typeof__(vsurf.name) f = VSURF(name, flag);                               \
    if (f && in_vram(d->lpDDSurface)) {                                         \
        d->name = f;                                                            \
        if (f(d) == DDHAL_DRIVER_HANDLED)                                       \
            return DDHAL_DRIVER_HANDLED;                                        \
    }                                                                           \
    return hel.surf.name(d);                                                    \
}
PASS_ON(Unlock, LPDDHAL_UNLOCKDATA, SURFCB32_UNLOCK)
PASS_ON(GetBltStatus, LPDDHAL_GETBLTSTATUSDATA, SURFCB32_GETBLTSTATUS)
PASS_ON(GetFlipStatus, LPDDHAL_GETFLIPSTATUSDATA, SURFCB32_GETFLIPSTATUS)

/* The key is in the surface already. Savage4's driver takes a texture's
 * key from this call alone. */
void native_color_key(struct surface *s, DWORD flags, const DDCOLORKEY *key)
{
    LPDDHALSURFCB_SETCOLORKEY f = VSURF(SetColorKey, SURFCB32_SETCOLORKEY);
    if (!f || !in_vram(&s->lcl))
        return;
    struct {                            /* the DDK's DDHAL_SETCOLORKEYDATA, not in our headers */
        LPDDRAWI_DIRECTDRAW_GBL lpDD;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
        DWORD dwFlags;
        DDCOLORKEY ckNew;
        HRESULT ddRVal;
        LPDDHALSURFCB_SETCOLORKEY SetColorKey;
    } d = { &dd_gbl, &s->lcl, flags, *key, DD_OK, f };
    DWORD r = f((LPDDHAL_SETCOLORKEYDATA)&d);
    TRACE("SetColorKey %x %x: driver %u, %x\n", flags, key->dwColorSpaceLowValue, r, d.ddRVal);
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
    DWORD gen = mode_gen;
    DWORD r = ((LPDDHAL_SETMODE)hel.cb.SetMode)(d);
    if (gen != mode_gen && !active && (disp.flags & W98RW_DISP_DRIVER)) {
        native_resume();
        /* The driver set another size or depth (ReEnable): its
         * DDHALINFO, heap included, is for that mode. Ask again, as
         * Windows 98 does after a mode change, or keep the HEL. */
        const char *name = native.name;
        if (!active && name && !native_init()) {
            native.name = name;         /* the desktop's table can come back */
            ddrv = &native;
        }
    }
    return r;
}

static DWORD PASCAL n_UpdateOverlay(LPDDHAL_UPDATEOVERLAYDATA d)
{
    LPDDHALSURFCB_UPDATEOVERLAY f = VSURF(UpdateOverlay, SURFCB32_UPDATEOVERLAY);
    if (f) {
        /* As for Blt, pass the resolved comparisons in the callback.
         * Keeping a stored key only on the surface can leave the whole
         * overlay transparent even when UpdateOverlay reports success. */
        if (d->dwFlags & DDOVER_KEYDEST) {
            d->overlayFX.dckDestColorkey = d->lpDDDestSurface->ddckCKDestOverlay;
            d->dwFlags = (d->dwFlags & ~DDOVER_KEYDEST) | DDOVER_KEYDESTOVERRIDE;
        }
        if (d->dwFlags & DDOVER_KEYSRC) {
            d->overlayFX.dckSrcColorkey = d->lpDDSrcSurface->ddckCKSrcOverlay;
            d->dwFlags = (d->dwFlags & ~DDOVER_KEYSRC) | DDOVER_KEYSRCOVERRIDE;
        }
        d->UpdateOverlay = f;
        if (f(d) == DDHAL_DRIVER_HANDLED) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
    }
    d->ddRVal = DDERR_NOOVERLAYHW;
    return DDHAL_DRIVER_HANDLED;
}

int native_overlays(void) { return ddrv->surf.UpdateOverlay == n_UpdateOverlay; }

static DWORD PASCAL n_SetOverlayPosition(LPDDHAL_SETOVERLAYPOSITIONDATA d)
{
    LPDDHALSURFCB_SETOVERLAYPOSITION f = VSURF(SetOverlayPosition, SURFCB32_SETOVERLAYPOSITION);
    if (f) {
        d->SetOverlayPosition = f;
        if (f(d) == DDHAL_DRIVER_HANDLED) {
            calls++;
            return DDHAL_DRIVER_HANDLED;
        }
    }
    d->ddRVal = DDERR_NOOVERLAYHW;
    return DDHAL_DRIVER_HANDLED;
}

/* SetInfo supplies a bounded, flattened list. Copy the formats we can
 * store and present, since the next SetInfo can overwrite that list. */
static void overlay_caps(const DDHALINFO *info)
{
    static DWORD formats[32];
    const DDCORECAPS *c = &info->ddCaps;
    if (!(c->dwCaps & DDCAPS_OVERLAY) ||
        !(vsurf.dwFlags & SURFCB32_UPDATEOVERLAY) || !vsurf.UpdateOverlay ||
        !(vcb.dwFlags & CB32_CREATESURFACE) || !vcb.CreateSurface)
        return;
    /* Every code in driver order, as Windows 98 lists the driver's own
     * (BASE: IYUV IF09 YVU9 YV12 YUY2 UYVY; ATIR3 adds VBID). The
     * driver decides which of them it can allocate and show. ATIR3
     * lists none at 8 bpp and has overlays all the same. */
    for (DWORD i = 0; info->lpdwFourCC && i < c->dwNumFourCCCodes && native.nfourcc < sizeof formats / sizeof *formats; i++) {
        DWORD code = info->lpdwFourCC[i], k = 0;
        while (k < native.nfourcc && formats[k] != code)
            k++;
        if (code && k == native.nfourcc)
            formats[native.nfourcc++] = code;
    }
    native.fourcc = formats;
    native.caps.dwNumFourCCCodes = native.nfourcc;
    native.caps.dwMaxVisibleOverlays = c->dwMaxVisibleOverlays;
    native.caps.dwCurrVisibleOverlays = c->dwCurrVisibleOverlays;
    native.caps.dwMinOverlayStretch = c->dwMinOverlayStretch;
    native.caps.dwMaxOverlayStretch = c->dwMaxOverlayStretch;
    native.caps.dwAlignBoundarySrc = c->dwAlignBoundarySrc;
    native.caps.dwAlignSizeSrc = c->dwAlignSizeSrc;
    native.caps.dwAlignBoundaryDest = c->dwAlignBoundaryDest;
    native.caps.dwAlignSizeDest = c->dwAlignSizeDest;
    native.surf.UpdateOverlay = n_UpdateOverlay;
    if ((vsurf.dwFlags & SURFCB32_SETOVERLAYPOSITION) && vsurf.SetOverlayPosition)
        native.surf.SetOverlayPosition = n_SetOverlayPosition;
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
static VIDMEM heaps[MAX_HEAPS];

/* May the HAL's pitch differ from GDI32's? S3_8.DRV gives GDI a window with
 * rows of 2048 bytes onto its tiled screen, and DirectDraw the memory
 * itself with the pitch of the mode. The driver's Lock is needed then. */
static int through_window(void)
{
    return (vsurf.dwFlags & SURFCB32_LOCK) && vsurf.Lock &&
           hal.vmiData.ddpfDisplay.dwRGBBitCount == (DWORD)disp.bpp &&
           (hal.vmiData.fpPrimary != (FLATPTR)disp.fb || hel_windowed());
}

/* the last byte of a rectangular heap: its rows are the display's pitch apart */
static FLATPTR rect_end(const VIDMEM *v)
{
    return v->fpStart + (v->dwHeight - 1) * (DWORD)disp.pitch + v->dwWidth - 1;
}

/* The driver's description of video memory onto ours: the primary must be
 * GDI32's frame buffer, or what its window shows. The heaps count after
 * the visible page and before it (3dfx puts the desktop at the end of the
 * memory), linear ones and rectangles (rectheap.c). */
static int take_vmi(int require_heap)
{
    int window = hal.vmiData.lDisplayPitch != disp.pitch;
    if (window && !through_window())
        return 0;
    if ((!window && (BYTE *)hal.vmiData.fpPrimary != disp.fb) || hal.vmiData.dwDisplayWidth != (DWORD)disp.w ||
        hal.vmiData.dwDisplayHeight != (DWORD)disp.h)
        return 0;
    if (window)
        hel_window_onto(hal.vmiData.fpPrimary);
    tiled = window;
    VIDMEM use[MAX_HEAPS];
    int n = 0;
    for (DWORD i = 0; i < hal.vmiData.dwNumHeaps; i++) {
        const VIDMEM *v = &hal.vmiData.pvmList[i];
        if ((v->dwFlags & (VIDMEM_ISNONLOCAL | VIDMEM_HEAPDISABLED)))
            continue;
        DWORD off = (DWORD)(v->fpStart - hal.vmiData.fpPrimary);
        int below = v->fpStart < hal.vmiData.fpPrimary;
        if (below ? (v->dwFlags & VIDMEM_ISLINEAR) && v->fpEnd >= hal.vmiData.fpPrimary :
                    off < (DWORD)(hal.vmiData.lDisplayPitch * disp.h))
            continue;
        FLATPTR end;                    /* the last byte */
        if (v->dwFlags & VIDMEM_ISLINEAR)
            end = v->fpEnd;
        else if ((v->dwFlags & VIDMEM_ISRECTANGULAR) && disp.pitch > 0 &&
                 hal.vmiData.lDisplayPitch == disp.pitch && v->dwWidth && v->dwWidth <= (DWORD)disp.pitch &&
                 !(v->dwWidth & 7) && v->dwHeight &&
                 v->dwHeight <= (~(DWORD)v->fpStart) / (DWORD)disp.pitch)
            end = rect_end(v);
        else
            continue;
        int bad = end <= v->fpStart || (below && end >= hal.vmiData.fpPrimary);
        for (int k = 0; k < n; k++) {   /* memory listed twice belongs to the first */
            FLATPTR e = (use[k].dwFlags & VIDMEM_ISRECTANGULAR) ? rect_end(&use[k]) : use[k].fpEnd;
            bad |= v->fpStart <= e && end >= use[k].fpStart;
        }
        if (!bad)
            use[n++] = *v;
    }
    if (require_heap && !n)
        return 0;
    hel_use_heaps(use, n);
    dd_gbl.vmiData.fpPrimary = hal.vmiData.fpPrimary;
    dd_gbl.vmiData.lDisplayPitch = hal.vmiData.lDisplayPitch;
    dd_gbl.vmiData.dwOffscreenAlign = hal.vmiData.dwOffscreenAlign ? hal.vmiData.dwOffscreenAlign : 8;
    dd_gbl.hInstance = hal.hInstance;
    dd_gbl.dwPDevice = (DWORD)hal.lpPDevice;
    return 1;
}

void native_resume(void)
{
    if (native.name && take_vmi(0))
        active = 1;
}

/* GetDriverInfo: GUID_MiscellaneousCallbacks and GUID_Miscellaneous2Callbacks */
static DDHAL_DDMISCELLANEOUSCALLBACKS misc;
static DDHAL_DDMISCELLANEOUS2CALLBACKS misc2;
#define MISC2_CREATESURFACEEX 2         /* DDK: DDHAL_MISC2CB32_CREATESURFACEEX */
int native_dx7(void) { return (misc2.dwFlags & MISC2_CREATESURFACEEX) != 0; }
static void driver_info(const GUID *what, void *table, DWORD size, DWORD *flags)
{
    memset(table, 0, size);
    if (!(hal.dwFlags & DDHALINFO_GETDRIVERINFOSET) || !hal.GetDriverInfo)
        return;
    *(DWORD *)table = size;
    DDHAL_GETDRIVERINFODATA q;
    memset(&q, 0, sizeof q);
    q.dwSize = sizeof q;
    q.guidInfo = *what;
    q.dwExpectedSize = size;
    q.lpvData = table;
    q.dwContext = dd_gbl.dwReserved3;
    if (hal.GetDriverInfo(&q) != DDHAL_DRIVER_HANDLED || q.ddRVal != DD_OK)
        *flags = 0;
}

static void ask_misc(void)
{
    struct { DWORD n; DDPIXELFORMAT f[DEPTHS_MAX]; } depths;
    driver_info(&GUID_ZPixelFormats, &depths, sizeof depths, &depths.n);
    ndepths = depths.n <= DEPTHS_MAX ? depths.n : 0;
    driver_info(&GUID_MiscellaneousCallbacks, &misc, sizeof misc, &misc.dwFlags);
    driver_info(&GUID_Miscellaneous2Callbacks, &misc2, sizeof misc2, &misc2.dwFlags);
    avail_memory = NULL;
    if (misc.dwFlags & DDHAL_MISCCB32_GETAVAILDRIVERMEMORY)
        avail_memory = misc.GetAvailDriverMemory;
}

/* UpdateNonLocalHeap with the heap's index in dd_gbl's list and its two
 * addresses. */
static void tell_nonlocal_heap(void)
{
    if (!(misc.dwFlags & DDHAL_MISCCB32_UPDATENONLOCALHEAP) || !misc.UpdateNonLocalHeap)
        return;
    const VIDMEM *v = agp_heap();
    const DWORD *h = (const DWORD *)v->lpHeap;    /* VMEMHEAP: fpGARTLin at 5, fpGARTDev at 6 */
    DDHAL_UPDATENONLOCALHEAPDATA u;
    memset(&u, 0, sizeof u);
    u.lpDD = &dd_gbl;
    u.dwHeap = (DWORD)hel_nonlocal_index();
    u.fpGARTLin = h[5];
    u.fpGARTDev = h[6];
    u.UpdateNonLocalHeap = misc.UpdateNonLocalHeap;
    DWORD r = misc.UpdateNonLocalHeap(&u);
    dbgout("ddraw: UpdateNonLocalHeap(%u, %x, %x) -> %u, %x\n", u.dwHeap, u.fpGARTLin, u.fpGARTDev, r, u.ddRVal);
}

static DD32BITDRIVERDATA dn;
static DWORD driver_context;

/* The DLL and callback entry points belong to the driver. Its
 * DDHALINFO, including the heap, belongs to one desktop mode. */
static int connect_driver(void)
{
    if (env_switch("W98RW_DDHAL") == '0')
        return 0;                       /* the HEL only */
    HMODULE w16 = GetModuleHandleA("W16HOST.DLL");
    if (!w16)
        return 0;                       /* GDI32 is not on a hosted driver */
    u16 (WINAPI *load)(const char *) = (void *)GetProcAddress(w16, "W16_LoadModule");
    u32 (WINAPI *proc)(u16, const char *) = (void *)GetProcAddress(w16, "W16_GetProcAddress");
    u32 (WINAPI *map_ls)(const void *, u32) = (void *)GetProcAddress(w16, "W16_MapLS");
    struct w16_ddhal *(WINAPI *get_info)(void) = (void *)GetProcAddress(w16, "W16_DDHalInfo");
    if (!load || !proc || !map_ls || !get_info)
        return 0;
    HDC dc = GetDC(NULL);
    WORD q = DCICOMMAND;
    int r = ExtEscape(dc, ESC_QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL);
    ReleaseDC(NULL, dc);
    if (!r)
        return 0;
    DWORD ver[3] = { 0 };
    int vr = esc(DDVERSIONINFO, DD_RUNTIME_VERSION, ver, sizeof ver);
    dbgout("ddraw: DDVERSIONINFO %x -> %d, HAL version %x\n", DD_RUNTIME_VERSION, vr, ver[0]);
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
    driver_context = init(dn.dwContext);
    u16 m = load("W16DDHAL");
    static u32 fns[4];
    fns[0] = sizeof fns;
    for (int i = 1; i <= 3; i++)
        fns[i] = m ? proc(m, (const char *)(DWORD)i) : 0;
    if (!fns[1] || esc(DDNEWCALLBACKFNS, map_ls(fns, sizeof fns), NULL, 0) <= 0)
        return 0;
    halinfo = get_info;
    return 1;
}

/* a callback table, which starts with its size: a shorter one leaves the rest 0 */
static void take_table(void *to, DWORD size, const void *table)
{
    memset(to, 0, size);
    if (table)
        memcpy(to, table, *(const DWORD *)table < size ? *(const DWORD *)table : size);
}

const char *native_dll(void) { return native.name; }

/* Repeat DDCREATEDRIVEROBJECT after ReEnable. Never resume an old
 * callback table if the new mode has no matching SetInfo. */
int native_init(void)
{
    native.name = NULL;
    if (!halinfo && !connect_driver())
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
    hel_follow_primary();
    for (DWORD i = 0; i < hal.vmiData.dwNumHeaps && hal.vmiData.pvmList; i++) {
        const VIDMEM *v = &hal.vmiData.pvmList[i];
        dbgout("ddraw: driver heap %u: flags %x, %x-%x, caps %x alt %x\n", i, v->dwFlags,
               (DWORD)v->fpStart, (DWORD)v->fpEnd, v->ddsCaps.dwCaps, v->ddsCapsAlt.dwCaps);
    }
    dbgout("ddraw: driver caps %x caps2 %x ddscaps %x\n", hal.ddCaps.dwCaps, hal.ddCaps.dwCaps2,
           hal.ddCaps.ddsCaps.dwCaps);
    int nh = hal.vmiData.dwNumHeaps < MAX_HEAPS ? (int)hal.vmiData.dwNumHeaps : MAX_HEAPS;
    memcpy(heaps, hal.vmiData.pvmList, (DWORD)nh * sizeof heaps[0]);
    hal.vmiData.pvmList = heaps;
    hal.vmiData.dwNumHeaps = (DWORD)nh;
    take_table(&vcb, sizeof vcb, hal.lpDDCallbacks);
    take_table(&vsurf, sizeof vsurf, hal.lpDDSurfaceCallbacks);
    if ((hal.vmiData.lDisplayPitch != disp.pitch && !through_window()) ||
        (!driver_context && (!(vsurf.dwFlags & SURFCB32_BLT) || !vsurf.Blt))) {
        dbgout("ddraw: %s has no usable HAL: pitch %d, the desktop's %d, surface callbacks %x\n", dn.szName,
               hal.vmiData.lDisplayPitch, disp.pitch, vsurf.dwFlags);
        return 0;
    }
    if (!take_vmi(!driver_context)) {
        dbgout("ddraw: unusable HAL memory layout, primary %x, GDI frame buffer %x\n",
               (DWORD)hal.vmiData.fpPrimary, (DWORD)disp.fb);
        return 0;
    }

    /* Publish DriverInit's result once, including a validated zero.
     * Subsequent SetInfo calls leave this field to the driver. */
    static int accepted;
    if (!accepted) {
        dd_gbl.dwReserved3 = driver_context;
        accepted = 1;
    }
    ask_misc();
    /* A nonlocal heap template: DirectDraw reserves it through the GART
     * and tells the driver where it is. Without one the runtime turns
     * the driver's nonlocal caps off, as the DDK describes. */
    DWORD nl_caps2 = 0, nl_ddscaps = 0;
    own_vram = !hal.vmiData.dwNumHeaps && (vcb.dwFlags & CB32_CREATESURFACE) && vcb.CreateSurface;
    agp_release();
    if (hal.ddCaps.dwCaps2 & DDCAPS2_NONLOCALVIDMEM)
        for (DWORD i = 0; i < hal.vmiData.dwNumHeaps; i++) {
            const VIDMEM *v = &hal.vmiData.pvmList[i];
            if ((v->dwFlags & VIDMEM_ISNONLOCAL) && !(v->dwFlags & VIDMEM_HEAPDISABLED) && agp_setup(v))
                break;
        }
    hel_publish_heaps();
    if (agp_active()) {
        nl_caps2 = hal.ddCaps.dwCaps2 & (DDCAPS2_NONLOCALVIDMEM | DDCAPS2_NONLOCALVIDMEMCAPS);
        nl_ddscaps = hal.ddCaps.ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM;
        tell_nonlocal_heap();
    }
    native = hel;                       /* the HEL does what the HAL does not */
    native.name = dn.szName;
    /* The Win98 GetCaps driver result describes the HAL even when a
     * callback can fall back to the HEL. The runtime adds windowed
     * rendering and the VGA modes available through GDI. */
    hal_caps = hal.ddCaps.dwCaps;
    /* Windows 98 SE adds DDCAPS_BANKSWITCHED when the driver's primary
     * is banked VRAM behind VFlatD (CIRRUSMM.DRV on the GD5429 VLB),
     * not on the same driver with a linear 5446 (E05). */
    if (disp.flags & W98RW_DISP_BANKED)
        hal_caps |= DDCAPS_BANKSWITCHED;
    native.caps.dwCaps = hal_caps;
    native.caps.dwCaps2 = (hal.ddCaps.dwCaps2 & ~(DDCAPS2_NONLOCALVIDMEM | DDCAPS2_NONLOCALVIDMEMCAPS)) |
                          nl_caps2 | DDCAPS2_CANRENDERWINDOWED;
#define TAKE(field) memcpy(&native.caps.field, &hal.ddCaps.field, sizeof native.caps.field)
    TAKE(dwCKeyCaps); TAKE(dwFXCaps); TAKE(dwRops); TAKE(ddsCaps);
    TAKE(dwAlphaBltConstBitDepths); TAKE(dwPalCaps); TAKE(dwZBufferBitDepths);
    /* Blits between system and video memory are the driver's to describe:
     * Win98 reports its SVB/VSB/SSB caps and rops, not the HEL's. */
    TAKE(dwSVBCaps); TAKE(dwSVBCKeyCaps); TAKE(dwSVBFXCaps); TAKE(dwSVBRops);
    TAKE(dwVSBCaps); TAKE(dwVSBCKeyCaps); TAKE(dwVSBFXCaps); TAKE(dwVSBRops);
    TAKE(dwSSBCaps); TAKE(dwSSBCKeyCaps); TAKE(dwSSBFXCaps); TAKE(dwSSBRops);
#undef TAKE
    native.caps.ddsCaps.dwCaps = (native.caps.ddsCaps.dwCaps & ~DDSCAPS_NONLOCALVIDMEM) | nl_ddscaps;
    native.caps.ddsCaps.dwCaps |= hel_vga_caps();
    native.caps.dwVidMemTotal = vram_total();
    native.cb.SetMode = (LPDDHAL_SETMODE)n_SetMode;
    native.cb.WaitForVerticalBlank = n_WaitForVerticalBlank;
    native.cb.GetScanLine = n_GetScanLine;
    native.surf.Blt = n_Blt;
    native.surf.Lock = n_Lock;
    native.surf.Unlock = n_Unlock;
    native.surf.GetBltStatus = n_GetBltStatus;
    native.surf.GetFlipStatus = n_GetFlipStatus;
    overlay_caps(&hal);
    hel_driver_modes(hal.lpModeInfo, hal.dwNumModes);
    ddrv = &native;
    active = 1;
    dbgout("ddraw: HAL of the display driver: %s, flags %x, callbacks %x/%x, %u KiB video memory\n",
           dn.szName, hal.dwFlags, vcb.dwFlags, vsurf.dwFlags, native.caps.dwVidMemTotal >> 10);
    return 1;
}

/* Expose the display driver's current D3D tables together with their
 * owning DirectDraw object. Re-query after mode switches. */
EXPORT const DDHALINFO *WINAPI W98RW_DDDriver3D(LPDDRAWI_DIRECTDRAW_GBL *dd)
{
    /* SoftwareHAL places video textures in host memory. Never pass
     * those allocations to a video driver. */
    if (!active || ddrv != &native || soft_hal() || !(hal.ddCaps.dwCaps & DDCAPS_3D) ||
        !hal.lpD3DGlobalDriverData || !hal.lpD3DHALCallbacks)
        return NULL;
    *dd = &dd_gbl;
    return &hal;
}

/* HAL calls the driver handled so far (tests) */
EXPORT DWORD WINAPI W98RW_DDHalCalls(void) { return active ? calls : (DWORD)-1; }
