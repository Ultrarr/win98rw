/* DDRAW.DLL for win98rw: surfaces, IDirectDrawSurface 1 to 7 and
 * IDirectDrawGammaControl.
 *
 * A primary surface is the visible page of the frame buffer; its back
 * buffers come from the video memory heap after it, so Flip only moves the
 * display start (VBE 4F07), or, when the card cannot pan or the heap is
 * full, from system memory, and Flip copies. Other surfaces live in system
 * memory unless the program asks for video memory. Video memory surfaces
 * are lost when the display mode changes, as in Windows.
 *
 * Every interface version has its own reference count; a complex surface
 * (a flipping chain, mipmaps) belongs to its root and goes with it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

static const void *const *vts[SF_NIF];
static const void *const gamma_vt[5];

static int slot_desc2(int slot) { return slot >= SF4; }

int surf_slot_of_ddver(int ver) { return ver == 7 ? SF7 : ver == 4 ? SF4 : SF1; }

struct surface *surf_from(void *iface, int *slot)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    static const size_t off[SF_NIF] = {
        offsetof(struct surface, i1), offsetof(struct surface, i2), offsetof(struct surface, i3),
        offsetof(struct surface, i4), offsetof(struct surface, i7) };
    for (int i = 0; i < SF_NIF; i++)
        if (vt == vts[i]) {
            if (slot)
                *slot = i;
            return (struct surface *)((BYTE *)iface - off[i]);
        }
    return NULL;
}

void *surf_iface(struct surface *s, int slot)
{
    switch (slot) {
    case SF1: return &s->i1;
    case SF2: return &s->i2;
    case SF3: return &s->i3;
    case SF4: return &s->i4;
    default: return &s->i7;
    }
}

void *surf_give(struct surface *s, int slot)
{
    s->ref[slot]++;
    return surf_iface(s, slot);
}

/* The start of a method: takes the lock and gives s and slot, the
 * interface the call came through. */
#define S_METHOD()                                      \
    DD_LOCK();                                          \
    int slot __attribute__((unused)) = SF7;             \
    struct surface *s = surf_from(This, &slot)
#define ALIVE(s) do { if (!(s)->dd) return DDERR_SURFACELOST; } while (0)

static void desc_from1(DDSURFACEDESC2 *d, const DDSURFACEDESC *s)
{
    memset(d, 0, sizeof *d);
    memcpy(d, s, offsetof(DDSURFACEDESC, ddsCaps));
    d->dwSize = sizeof *d;
    d->ddsCaps.dwCaps = s->ddsCaps.dwCaps;
    if ((s->dwFlags & DDSD_ZBUFFERBITDEPTH) && !(s->dwFlags & DDSD_PIXELFORMAT)) {
        memset(&d->ddpfPixelFormat, 0, sizeof d->ddpfPixelFormat);
        d->ddpfPixelFormat.dwSize = sizeof d->ddpfPixelFormat;
        d->ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
        d->ddpfPixelFormat.dwZBufferBitDepth = s->dwZBufferBitDepth;
        d->dwFlags |= DDSD_PIXELFORMAT;
    }
    /* The old descriptor can give just a depth, even when expressed
     * through DDPF_ZBUFFER. DDSURFACEDESC2 requires the mask. */
    DDPIXELFORMAT *pf = &d->ddpfPixelFormat;
    if ((d->dwFlags & DDSD_PIXELFORMAT) && (pf->dwFlags & DDPF_ZBUFFER) && !pf->dwZBitMask) {
        DWORD bits = pf->dwZBufferBitDepth;
        pf->dwZBitMask = bits >= 32 ? 0xFFFFFFFF : (1u << bits) - 1;
    }
}

static void desc_to1(DDSURFACEDESC *d, const DDSURFACEDESC2 *s)
{
    /* The old descriptor ends after the first caps word of the new one. */
    _Static_assert(offsetof(DDSURFACEDESC2, ddsCaps) + sizeof(DWORD) == sizeof *d &&
                   offsetof(DDSURFACEDESC, ddsCaps) == offsetof(DDSURFACEDESC2, ddsCaps),
                   "DirectDraw descriptor prefix");
    memcpy(d, s, sizeof *d);
    d->dwSize = sizeof *d;
    if ((s->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) && (s->ddpfPixelFormat.dwFlags & DDPF_ZBUFFER)) {
        d->dwFlags = (d->dwFlags & ~DDSD_PIXELFORMAT) | DDSD_ZBUFFERBITDEPTH;
        d->dwZBufferBitDepth = s->ddpfPixelFormat.dwZBufferBitDepth;
    }
}

int desc_ok(int two, const void *desc)
{
    return desc && *(const DWORD *)desc == (two ? sizeof(DDSURFACEDESC2) : sizeof(DDSURFACEDESC));
}

void desc_get(DDSURFACEDESC2 *d, int two, const void *desc)
{
    if (two)
        *d = *(const DDSURFACEDESC2 *)desc;
    else
        desc_from1(d, desc);
}

void desc_put(int two, void *desc, const DDSURFACEDESC2 *d)
{
    if (two)
        *(DDSURFACEDESC2 *)desc = *d;
    else
        desc_to1(desc, d);
}

int surf_is_lost(struct surface *s)
{
    if (!s->dd)
        return 1;
    if (s->lost || ((s->in_vram || s->nonlocal || s->is_primary) && s->gen != mode_gen))
        return 1;
    /* a back buffer goes with its primary (SE, FSPROBE: both lost after
     * Alt+Tab and after leaving exclusive mode in another mode) */
    return s->root && s->root != s && s->root->is_primary && surf_is_lost(s->root);
}

struct surface *surf_primary(void)
{
    for (struct ddraw *d = all_dd; d; d = d->next)
        for (struct surface *s = d->surfaces; s; s = s->next)
            if (s->is_primary && !surf_is_lost(s))
                return s;
    return NULL;
}

static struct surface *chain_root(struct surface *s) { return s->root ? s->root : s; }

/* the page GDI draws on, its software pointer included */
static int gdi_page(const struct surface *s) { return s && s->bits && s->bits == disp.fb; }

static void pointer_release(struct surface *s)
{
    if (s->pointer_off)
        hel_pointer_back();
    s->pointer_off = 0;
}

/* ------------------------------------------------------------- memory */

/* Out of a rectangular heap: the pitch is the surface's own again. */
static void own_pitch(struct surface *s)
{
    if (s->own_pitch)
        s->desc.lPitch = s->gbl.lPitch = s->own_pitch;
    s->own_pitch = 0;
}

static void mem_release(struct surface *s)
{
    CHANGED();
    if (s->hal_seen)
        native_forget(s);
    if (s->nonlocal)
        native_release_nonlocal(s);
    else if (s->native_mem)
        native_release(s);
    else if (s->in_vram && s->vram_off && s->gen == mode_gen)
        vram_free(s->vram_off);         /* (after a mode change the heap is new) */
    if (s->sysmem) {
        if (s->sysmem_pages)
            VirtualFree(s->sysmem, 0, MEM_RELEASE);
        else
            HeapFree(GetProcessHeap(), 0, s->sysmem);
    }
    s->sysmem = NULL;
    s->in_vram = 0;
    s->vram_off = 0;
    s->bits = NULL;
    s->gbl.fpVidMem = 0;
    own_pitch(s);
}

/* The surface's pixels are in the program's memory from now on. */
static void client_bits(struct surface *s, void *bits)
{
    if (!s->client_mem)
        mem_release(s);
    s->client_mem = 1;
    s->bits = bits;
    s->gbl.fpVidMem = (FLATPTR)s->bits;
    s->desc.lpSurface = bits;
    s->copy_mask = 0;
    TOUCH(s);
}

/* The bytes stay as they were: Windows 98 SE neither clears a new
 * surface in video memory nor a restored one (LOSTPROBE). */
static void bind_video(struct surface *s, DWORD off)
{
    s->gbl.lPitch = s->desc.lPitch;
    s->in_vram = 1;
    s->vram_off = off;
    s->bits = disp.fb + off;
}

/* what a surface can be; without any of them it is a plain one, but its
 * caps stay as they are */
#define KINDS (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER | DDSCAPS_3DDEVICE | \
               DDSCAPS_OVERLAY | DDSCAPS_MIPMAP)

static HRESULT place_nonlocal(struct surface *s)
{
    HRESULT hr = native_place_nonlocal(s);
    if (hr == S_FALSE) {                /* the driver chose local memory */
        s->desc.ddsCaps.dwCaps &= ~(DWORD)DDSCAPS_NONLOCALVIDMEM;
        bind_video(s, (DWORD)s->gbl.fpVidMem - (DWORD)disp.fb);
        s->gen = mode_gen;
        return DD_OK;
    }
    if (SUCCEEDED(hr)) {
        memset(s->bits, 0, (DWORD)s->gbl.lPitch * s->desc.dwHeight);
        s->gen = mode_gen;
    }
    return hr;
}

/* A texture that names no memory kind (no LOCALVIDMEM) can go to a
 * nonlocal heap too. */
static int may_be_nonlocal(DWORD caps)
{
    return (caps & (DDSCAPS_TEXTURE | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_TEXTURE && native_nonlocal();
}

/* local video memory if vram (or if want_vram and it fits), else system memory */
static HRESULT place_local(struct surface *s, int vram, int want_vram)
{
    DWORD caps = s->desc.ddsCaps.dwCaps;
    int alpha = s->desc.ddpfPixelFormat.dwFlags == DDPF_ALPHA;
    if (vram || want_vram) {
        HRESULT placed = native_place(s);
        if (FAILED(placed) && vram)
            return placed;
        DWORD off = 0;
        if (placed == DD_OK)
            off = (DWORD)s->gbl.fpVidMem - (DWORD)disp.fb;
        else if (placed == S_FALSE && !dxt_kind(&s->desc.ddpfPixelFormat)) {
            DWORD rows = s->desc.dwHeight;
            int bare = !(caps & KINDS & ~(DWORD)DDSCAPS_3DDEVICE);      /* a 3D target or not */
            if (bare ? native_active() : (alpha || (s->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC)) &&
                                                    (caps & DDSCAPS_OFFSCREENPLAIN)) {
                /* CanCreateSurface accepted the format, or none is named,
                 * but the runtime allocates the rows. The alignment can change with the mode.
                 * Planar YUV takes whole rows for its chroma planes too. */
                DWORD align = bare && native_rectangular() ? 8 : dd_gbl.vmiData.dwOffscreenAlign;
                DWORD row = row_bytes(s->desc.dwWidth, &s->desc.ddpfPixelFormat);
                if (!align || align > 0x7fffffffu - row)
                    return DDERR_OUTOFVIDEOMEMORY;
                s->desc.lPitch = ((row + align - 1) / align) * align;
                DWORD size = surface_bytes(s->desc.dwWidth, rows, s->desc.lPitch, &s->desc.ddpfPixelFormat);
                if (!size)
                    return DDERR_OUTOFVIDEOMEMORY;
                rows = (size + (DWORD)s->desc.lPitch - 1) / (DWORD)s->desc.lPitch;
            }
            LONG own = s->desc.lPitch;
            /* The planes of planar YUV after the first have shorter rows than
             * the pitch and would reach into the neighbours in a rectangular
             * heap: such a surface takes whole rows there. */
            off = vram_surface(&s->desc.lPitch, rows, caps,
                               (s->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC) && yuv_bits(&s->desc.ddpfPixelFormat) != 16);
            if (off && s->desc.lPitch != own)
                s->own_pitch = own;
        }
        if (!off && s->hal_seen)
            native_forget(s);
        if (off)
            bind_video(s, off);
        else if (vram)
            return DDERR_OUTOFVIDEOMEMORY;
    }
    if (!s->bits) {
        /* Windows 98 rounds plain, depth and texture rows to eight bytes,
         * including surfaces that did not fit in video memory. One without
         * a kind asked for in system memory has rows of whole DWORDs. */
        if ((caps & (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_ZBUFFER | DDSCAPS_TEXTURE)) ||
            !(caps & (KINDS | DDSCAPS_SYSTEMMEMORY)))
            s->gbl.lPitch = s->desc.lPitch = (s->desc.lPitch + 7) & ~7;
        DWORD size = (DWORD)s->desc.lPitch * s->desc.dwHeight;
        if (s->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC) {
            /* tex_fourcc passed it. A DXTn level has a size, not a pitch. */
            int kind = dxt_kind(&s->desc.ddpfPixelFormat);
            s->fourcc_tex = kind ? kind : FOURCC_YUV;
            if (kind) {
                size = dxt_bytes(kind, s->desc.dwWidth, s->desc.dwHeight);
                s->gbl.lPitch = s->desc.lPitch = (LONG)size;
                s->desc.dwFlags = (s->desc.dwFlags & ~DDSD_PITCH) | DDSD_LINEARSIZE;
            }
        }
        s->sysmem_pages = size >= 65536;
        s->sysmem = s->sysmem_pages ? VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
                                  : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 4);
        if (!s->sysmem)
            return DDERR_OUTOFMEMORY;
        s->bits = s->sysmem;
    }
    s->gbl.fpVidMem = (FLATPTR)s->bits;
    s->gen = mode_gen;
    return DD_OK;
}

/* video memory if vram (or if want_vram and it fits), else system memory */
static HRESULT mem_place(struct surface *s, int vram, int want_vram)
{
    DWORD caps = s->desc.ddsCaps.dwCaps;
    /* The HEL stores alpha-only textures. Plain alpha surfaces require
     * explicit driver support, including when restoring a lost surface. */
    if (s->desc.ddpfPixelFormat.dwFlags == DDPF_ALPHA && !(caps & DDSCAPS_TEXTURE) && (!vram || !native_active()))
        return DDERR_INVALIDPIXELFORMAT;
    if (caps & DDSCAPS_NONLOCALVIDMEM)
        return place_nonlocal(s);       /* asked for by name: the AGP heap or nothing */
    /* the software HAL draws from system memory: a texture asked for in
     * video memory lives there (reading the card is slow, and a 4 MB card
     * holds the frame buffers and little else) and says it is in video
     * memory, as the program asked */
    if (vram && (caps & DDSCAPS_TEXTURE) && soft_hal()) {
        vram = 0;
        s->vram_caps = 1;
    }
    /* Windows 98 SE tries the AGP heap first with a DirectX 7 driver
     * (BASE), even while local memory is free, and last with an older one
     * (ATIR3). Other surfaces go there only by name. */
    if ((vram || want_vram) && may_be_nonlocal(caps)) {
        if (native_dx7()) {
            if (SUCCEEDED(place_nonlocal(s)))
                return DD_OK;
        } else {
            HRESULT hr = place_local(s, 1, 0);
            if (SUCCEEDED(hr) || SUCCEEDED(place_nonlocal(s)))
                return DD_OK;
            return vram ? hr : place_local(s, 0, 0);
        }
    }
    return place_local(s, vram, want_vram);
}

static void caps_mem(struct surface *s)
{
    const DWORD mem = DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_NONLOCALVIDMEM;
    DWORD *c = &s->desc.ddsCaps.dwCaps;
    if (s->nonlocal) {
        *c = (*c & ~mem) | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
        s->lcl.ddsCaps.dwCaps = *c;
        return;
    }
    int screen = s->is_primary && dd_creation != DDCREATE_EMULATIONONLY && !(*c & DDSCAPS_SYSTEMMEMORY);
    DWORD real = s->in_vram || screen ? DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM : DDSCAPS_SYSTEMMEMORY;
    *c = (*c & ~mem) | (s->vram_caps ? DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM : real);
    /* the driver's view is where the memory really is: no chip blits on
     * the software HAL's textures */
    s->lcl.ddsCaps.dwCaps = (*c & ~mem) | real;
}

/* ------------------------------------------------------------ creation */

static struct surface *surf_new(struct ddraw *dd, int ver)
{
    struct surface *s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *s);
    if (!s)
        return NULL;
    s->i1.lpVtbl = (void *)vts[SF1];
    s->i2.lpVtbl = (void *)vts[SF2];
    s->i3.lpVtbl = (void *)vts[SF3];
    s->i4.lpVtbl = (void *)vts[SF4];
    s->i7.lpVtbl = (void *)vts[SF7];
    s->gamma.lpVtbl = (void *)gamma_vt;
    s->dd = dd;
    s->version = ver;
    s->display_bpp = disp.bpp;
    s->display_w = disp.w;
    s->display_h = disp.h;
    s->lcl.lpGbl = &s->gbl;
    s->att_int.lpLcl = &s->lcl;
    s->att_int.dwIntRefCnt = 1;
    s->lcl.lpSurfMore = &s->more;
    s->more.dwSize = sizeof s->more;
    dd_lcl(dd);
    s->more.lpDD_lcl = &dd->lcl;
    s->more.lpDD_int = &dd->iface;
    s->gbl_more_ptr = &s->gbl_more;
    s->gbl_more.dwSize = sizeof s->gbl_more;
    s->gbl.lpDD = &dd_gbl;
    s->uniq = 1;
    return s;
}

static void surf_link(struct surface *s)
{
    struct surface **p = &s->dd->surfaces;
    while (*p)
        p = &(*p)->next;
    *p = s;
}

/* A HAL surface inherits the current display format unless it differs.
 * Keep the public description complete in either case. */
static void set_format_flag(struct surface *s)
{
    if (s->format_named || memcmp(&s->desc.ddpfPixelFormat, &dd_gbl.vmiData.ddpfDisplay, sizeof(DDPIXELFORMAT)))
        s->lcl.dwFlags |= DDRAWISURF_HASPIXELFORMAT;
    else
        s->lcl.dwFlags &= ~DDRAWISURF_HASPIXELFORMAT;
}

static void set_geometry(struct surface *s, DWORD w, DWORD h, const DDPIXELFORMAT *pf, LONG pitch)
{
    s->desc.dwWidth = w;
    s->desc.dwHeight = h;
    s->desc.ddpfPixelFormat = *pf;
    if (!pitch)
        pitch = (LONG)((row_bytes(w, pf) + 3) & ~3u);
    s->desc.lPitch = pitch;
    s->desc.dwFlags |= DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_CAPS;
    s->gbl.wWidth = (WORD)w;
    s->gbl.wHeight = (WORD)h;
    s->gbl.lPitch = pitch;
    s->gbl.ddpfSurface = *pf;
    /* BASE bus masters into a DDSCAPS2_HINTSTATIC texture, four times as
     * fast as its other copies */
    s->more.ddsCapsEx.dwCaps2 = s->desc.ddsCaps.dwCaps2;
    s->more.ddsCapsEx.dwCaps3 = s->desc.ddsCaps.dwCaps3;
    s->more.ddsCapsEx.dwCaps4 = s->desc.ddsCaps.dwCaps4;
    set_format_flag(s);
}

/* The screen's format, whatever the program left in the fields that do not
 * count. native_place asks it too. */
int screen_format(const DDPIXELFORMAT *f)
{
    const DDPIXELFORMAT *g = &dd_gbl.vmiData.ddpfDisplay;
    return (f->dwFlags & DDPF_RGB) && !((f->dwFlags ^ g->dwFlags) & DDPF_ALPHAPIXELS) &&
           f->dwRGBBitCount == g->dwRGBBitCount &&
           (g->dwRGBBitCount <= 8 || (f->dwRBitMask == g->dwRBitMask && f->dwGBitMask == g->dwGBitMask &&
                                      f->dwBBitMask == g->dwBBitMask));
}

/* A display driver with overlays is asked for any FourCC code in video
 * memory, listed or not, as on Windows 98 SE (BASE takes VBID without
 * listing it). native_place reads its answer. */
static int driver_fourcc(DWORD caps)
{
    if (!native_overlays() || (caps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_ZBUFFER)))
        return 0;
    /* the software renderer has no FourCC textures */
    return !(caps & DDSCAPS_TEXTURE) || (!soft_hal() && (ddrv->caps.ddsCaps.dwCaps & DDSCAPS_TEXTURE));
}

/* The FourCC textures that Windows 98 SE keeps in system memory with any
 * driver, or with none. It does not ask the driver about them when the
 * request names system memory, and falls back to them when it names no
 * memory and the driver refuses. */
static int tex_fourcc(const DDPIXELFORMAT *f, DWORD caps)
{
    return f->dwFlags == DDPF_FOURCC && (dxt_kind(f) || yuv_bits(f) == 16) &&
           (caps & DDSCAPS_TEXTURE) && !(caps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_ZBUFFER | DDSCAPS_OVERLAY)) &&
           dd_creation != DDCREATE_HARDWAREONLY;
}

/* Why a surface could not be made. When the request names no memory
 * Windows 98 SE tries system memory after the driver's refusal, whatever
 * that was, and reports the second failure: neither an overlay nor a
 * FourCC surface can live there. */
static HRESULT refusal(HRESULT hr, DWORD asked, const DDPIXELFORMAT *pf)
{
    if ((asked & (DDSCAPS_VIDEOMEMORY | DDSCAPS_SYSTEMMEMORY)) || dd_creation == DDCREATE_HARDWAREONLY)
        return hr;
    int fourcc = (pf->dwFlags & DDPF_FOURCC) && native_overlays();
    if (asked & DDSCAPS_OVERLAY)
        return fourcc || hr == DDERR_OUTOFVIDEOMEMORY || (hr == DDERR_INVALIDPIXELFORMAT && native_overlays())
               ? DDERR_NOOVERLAYHW : hr;
    return fourcc ? DDERR_INVALIDPIXELFORMAT : hr;
}

/* The driver's FourCC formats, or those of our own overlays. Known YUV
 * layouts get their bit count (packed 16, YV12 and IYUV 12, YVU9 and
 * IF09 9); other codes keep the program's. */
static int format_ok(DDPIXELFORMAT *f, DWORD caps)
{
    if (f->dwFlags & DDPF_FOURCC) {
        if (!driver_fourcc(caps) && !(ovl_format(f) && (caps & DDSCAPS_OVERLAY)))
            return 0;
        DWORD bits = yuv_bits(f);
        f->dwFlags = DDPF_FOURCC;
        if (bits) {
            f->dwYUVBitCount = bits;
            f->dwYBitMask = f->dwUBitMask = f->dwVBitMask = f->dwYUVAlphaBitMask = 0;
        }
        return 1;
    }
    if (f->dwFlags & DDPF_ZBUFFER)
        return f->dwZBufferBitDepth == 16 || f->dwZBufferBitDepth == 24 || f->dwZBufferBitDepth == 32;
    if (f->dwFlags == DDPF_ALPHA) {
        DWORD b = f->dwAlphaBitDepth;
        return (caps & (DDSCAPS_TEXTURE | DDSCAPS_OFFSCREENPLAIN)) &&
               (b == 1 || b == 2 || b == 4 || b == 8 || b == 16 || b == 24 || b == 32);
    }
    if (!(f->dwFlags & DDPF_RGB))
        return 0;
    switch (f->dwRGBBitCount) {
    case 1: case 2: case 4: case 8: return 1;
    case 16: case 24: case 32: return f->dwRBitMask && f->dwGBitMask && f->dwBBitMask;
    }
    return 0;
}

/* lcl.lpAttachList from att[]: drivers (the 3D ones walk mipmap chains)
 * read attachments the DDK's way. ATIR3.DRV follows lpIAttached, others may
 * follow lpAttached; the flags are those of Windows 98 SE. */
static void att_sync(struct surface *s)
{
    LPATTACHLIST next = NULL;
    for (int i = s->natt - 1; i >= 0; i--) {
        ATTACHLIST *n = &s->att_node[i];
        n->dwFlags = s->att_explicit[i] ? 0 : DDAL_IMPLICIT;
        n->lpLink = next;
        n->lpAttached = &s->att[i]->lcl;
        n->lpIAttached = &s->att[i]->att_int;
        next = n;
    }
    s->lcl.lpAttachList = next;
    CHANGED();
    if (next)
        s->lcl.dwFlags |= DDRAWISURF_ATTACHED;
    else
        s->lcl.dwFlags &= ~DDRAWISURF_ATTACHED;
}

/* a is no longer attached to s */
static void detached(struct surface *a, struct surface *s)
{
    if (a->att_from.lpAttached == &s->lcl) {
        a->att_from.lpAttached = NULL;
        a->lcl.lpAttachListFrom = NULL;
        a->lcl.dwFlags &= ~DDRAWISURF_ATTACHED_FROM;
    }
}

static void attach(struct surface *to, struct surface *s, int expl)
{
    if (to->natt < 8) {
        to->att_explicit[to->natt] = expl;
        to->att[to->natt++] = s;
        att_sync(to);
        s->att_from = (ATTACHLIST){ .dwFlags = expl ? 0 : DDAL_IMPLICIT, .lpAttached = &to->lcl,
                                    .lpIAttached = &to->att_int };
        s->lcl.lpAttachListFrom = &s->att_from;
        s->lcl.dwFlags |= DDRAWISURF_ATTACHED_FROM;
        if (!expl && !to->root)
            to->lcl.dwFlags |= DDRAWISURF_IMPLICITROOT;
    }
}

/* The surfaces that one CreateSurface made together, root first: a
 * flipping chain or a mipmap chain. */
static int parts_of(struct surface *root, struct surface **part)
{
    int n = 0;
    struct surface *s = root;
    if (root->chain) {
        do {
            part[n++] = s;
            s = s->chain;
        } while (s != root && n <= MAX_BACK);
        return n;
    }
    while (s && n <= MAX_BACK) {
        struct surface *next = NULL;
        part[n++] = s;
        for (int i = 0; i < s->natt; i++)
            if (!s->att_explicit[i] && s->att[i]->root == root)
                next = s->att[i];
        s = next;
    }
    return n;
}

/* All of a list in local or in nonlocal memory: where the driver puts it,
 * else each surface by the runtime. */
static HRESULT list_in(struct surface *root, struct surface **part, int n, int nonlocal)
{
    HRESULT made = native_list(root, part, n, nonlocal), hr = made;
    for (int i = 0; i < n && SUCCEEDED(hr); i++) {
        struct surface *s = part[i];
        if (made != DD_OK) {
            hr = nonlocal ? place_nonlocal(s) : place_local(s, 1, 0);
            continue;
        }
        s->native_mem = 1;
        if (nonlocal) {
            native_bind_nonlocal(s, 1);
        } else {
            s->desc.lPitch = s->gbl.lPitch;
            bind_video(s, (DWORD)s->gbl.fpVidMem - (DWORD)disp.fb);
        }
        s->gen = mode_gen;
    }
    for (int i = 0; i < n && FAILED(hr); i++)
        mem_release(part[i]);
    return hr;
}

/* A plain flipping chain or a mipmap chain on a display driver. Windows
 * 98 SE has it in video memory as a whole, also when the program names no
 * location, or in system memory (must: or not at all). The order is that
 * of mem_place. */
static HRESULT place_list(struct surface *root, int must)
{
    struct surface *part[MAX_BACK + 1];
    int n = parts_of(root, part);
    DWORD caps = root->desc.ddsCaps.dwCaps;
    int by_name = (caps & DDSCAPS_NONLOCALVIDMEM) != 0, any = !by_name && may_be_nonlocal(caps);
    int first = by_name || (any && native_dx7());
    HRESULT hr = list_in(root, part, n, first);
    if (FAILED(hr) && any && SUCCEEDED(list_in(root, part, n, !first)))
        hr = DD_OK;
    for (int i = 0; i < n && FAILED(hr) && !must; i++)
        if (FAILED(place_local(part[i], 0, 0)))
            return DDERR_OUTOFMEMORY;
    if (FAILED(hr) && must)
        return hr;
    for (int i = 0; i < n; i++) {
        part[i]->lost = 0;
        caps_mem(part[i]);
    }
    return DD_OK;
}

static void surf_destroy(struct surface *s);
static HRESULT place_native_chain(struct surface *root);

/* Never mix video and system backs. The display HAL may either place
 * all the pages itself or just return a pitch for the runtime heap. */
static HRESULT place_backs(struct surface *root)
{
    int hosted = native_active();
    int video = (root->desc.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) != 0;
    root->hal_flip = 0;
    if (hosted && video) {
        HRESULT hr = place_native_chain(root);
        root->hal_flip = SUCCEEDED(hr);
        if (hr == DD_OK)
            return DD_OK;
        root->gbl.fpVidMem = (FLATPTR)disp.fb;
        root->gbl.lPitch = disp.pitch;
        for (struct surface *b = root->chain; b != root; b = b->chain)
            b->gbl.lPitch = disp.pitch;
    }
    int page = root->hal_flip || (video && (disp.flags & W98RW_DISP_PAN));
    for (struct surface *b = root->chain; page && b != root; b = b->chain)
        if (FAILED(mem_place(b, 1, 0)))
            page = 0;
    if (!page) {
        root->hal_flip = 0;
        if (hosted) {
            if (root->primary_mem == DDSCAPS_VIDEOMEMORY || dd_creation == DDCREATE_HARDWAREONLY)
                return DDERR_OUTOFVIDEOMEMORY;
            root->desc.ddsCaps.dwCaps |= DDSCAPS_SYSTEMMEMORY;
            caps_mem(root);
        }
        for (struct surface *b = root->chain; b != root; b = b->chain) {
            mem_release(b);
            HRESULT hr = mem_place(b, 0, 0);
            if (FAILED(hr))
                return hr;
        }
    }
    root->in_vram = root->hal_flip;
    for (struct surface *b = root->chain; b != root; b = b->chain)
        caps_mem(b);
    return DD_OK;
}

static HRESULT place_native_chain(struct surface *root)
{
    HRESULT hr = native_chain(root);
    if (hr != DD_OK)
        return hr;
    struct surface *s = root;
    do {
        s->native_mem = !s->hal_seen;   /* else DestroySurface tells the driver and we free the memory */
        s->desc.lPitch = s->gbl.lPitch;
        if (s->is_primary)
            s->in_vram = 1;
        else
            bind_video(s, (DWORD)s->gbl.fpVidMem - (DWORD)disp.fb);
        s->gen = mode_gen;
        s->lost = 0;
        caps_mem(s);
        s = s->chain;
    } while (s != root);
    return DD_OK;
}

/* For a copy, pass the memory caps common to both surfaces. Only
 * video-to-video copies can use the hosted driver's comparisons. */
static DWORD blt_key_caps(DWORD caps)
{
    if ((caps & DDSCAPS_VIDEOMEMORY) && native_active()) {
        DWORD keys = ddrv->caps.dwCKeyCaps;
        if (dd_creation != DDCREATE_HARDWAREONLY)
            keys |= DDCKEYCAPS_SRCBLT | DDCKEYCAPS_DESTBLT;    /* single-key fallback */
        return keys;
    }
    return hel_key_caps();
}

/* The four colour keys of a surface, wherever DirectDraw has a name for them. */
struct key_kind {
    DWORD which;                    /* DDCKEY_*, of SetColorKey */
    DWORD desc_flag, lcl_flag;      /* present: in desc.dwFlags and in lcl.dwFlags */
    DWORD one, range;               /* DDCKEYCAPS_*: compares a colour, a range of them */
    BYTE desc, lcl;                 /* the offset of its DDCOLORKEY */
};
#define KEY(NAME, field) { DDCKEY_##NAME, DDSD_CK##NAME, DDRAWISURF_HASCKEY##NAME, DDCKEYCAPS_##NAME, \
        DDCKEYCAPS_##NAME##CLRSPACE, offsetof(DDSURFACEDESC2, field), offsetof(DDRAWI_DDRAWSURFACE_LCL, field) }
static const struct key_kind key_kinds[] = {
    KEY(SRCBLT, ddckCKSrcBlt), KEY(DESTBLT, ddckCKDestBlt),
    KEY(SRCOVERLAY, ddckCKSrcOverlay), KEY(DESTOVERLAY, ddckCKDestOverlay),
};
#undef KEY
#define KEYS_END (key_kinds + sizeof key_kinds / sizeof *key_kinds)
#define BLT_KEYS (DDSD_CKSRCBLT | DDSD_CKDESTBLT)
#define OVERLAY_KEYS (DDSD_CKSRCOVERLAY | DDSD_CKDESTOVERLAY)

static DDCOLORKEY *desc_key(DDSURFACEDESC2 *d, const struct key_kind *k) { return (void *)((BYTE *)d + k->desc); }

static int accepts_key(DWORD caps, const struct key_kind *k, int range)
{
    /* Stored overlay keys use the display driver's comparison, even
     * when a software Blt would accept a wider range of colours. */
    DWORD keys = !(k->desc_flag & OVERLAY_KEYS) ? blt_key_caps(caps) :
                 dd_creation == DDCREATE_EMULATIONONLY ? 0 : ddrv->caps.dwCKeyCaps;
    return (keys & (range ? k->range : k->one)) != 0;
}

/* those of the keys in which (DDSD_CK*) that d brings are accepted */
static int accepts_keys(DWORD caps, DDSURFACEDESC2 *d, DWORD which)
{
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++)
        if ((d->dwFlags & which & k->desc_flag) && !accepts_key(caps, k, key_range(desc_key(d, k))))
            return 0;
    return 1;
}

/* Check the memory after placement. Removing a key needs no hardware
 * comparison, but still requires an overlay or the primary chain. */
static HRESULT overlay_key_surface(DWORD caps, int remove)
{
    if (!remove && (caps & DDSCAPS_SYSTEMMEMORY))
        return DDERR_NOCOLORKEYHW;
    if (dd_creation == DDCREATE_EMULATIONONLY || !(ddrv->caps.dwCaps & DDCAPS_OVERLAY))
        return DDERR_NOOVERLAYHW;
    if (!(caps & (DDSCAPS_OVERLAY | DDSCAPS_PRIMARYSURFACE | DDSCAPS_BACKBUFFER)))
        return DDERR_NOTAOVERLAYSURFACE;
    return DD_OK;
}

/* Keep the HAL's local surface in sync at creation and SetColorKey. */
static void sync_keys(struct surface *s)
{
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++) {
        if (s->desc.dwFlags & k->desc_flag)
            s->lcl.dwFlags |= k->lcl_flag;
        else
            s->lcl.dwFlags &= ~k->lcl_flag;
        *(DDCOLORKEY *)((BYTE *)&s->lcl + k->lcl) = *desc_key(&s->desc, k);
    }
}

/* The HEL stores 16 or 32 bits per pixel, including packed stencil
 * formats. An installed driver can offer different depths in VRAM. */
static HRESULT depth_placement(const DDPIXELFORMAT *pf, DWORD caps, int *prefer)
{
    if (!pf->dwZBitMask)
        return DDERR_INVALIDPARAMS;
    if ((caps & DDSCAPS_SYSTEMMEMORY) && dd_creation == DDCREATE_HARDWAREONLY)
        return DDERR_NOZBUFFERHW;
    DWORD bits = pf->dwZBufferBitDepth;
    if (!(caps & DDSCAPS_SYSTEMMEMORY) && native_active()) {
        DWORD depth = bits == 16 ? DDBD_16 : bits == 32 ? DDBD_32 : bits == 24 ? DDBD_24 : 0;
        *prefer = (!(pf->dwFlags & DDPF_STENCILBUFFER) || native_depths()) && (ddrv->caps.dwZBufferBitDepths & depth);
        /* a driver that lists its formats is asked about any */
        if ((caps & DDSCAPS_VIDEOMEMORY) && native_depths())
            *prefer = 1;
        if (!*prefer && ((caps & DDSCAPS_VIDEOMEMORY) || dd_creation == DDCREATE_HARDWAREONLY))
            return DDERR_UNSUPPORTED;
    }
    return *prefer || bits == 16 || bits == 32 ? DD_OK : DDERR_INVALIDPIXELFORMAT;
}

/* Requests that Windows 98 SE refuses with every driver, before it asks
 * about the width (docs/directx/ddraw.md, "What no driver changes"). */
static HRESULT kind_allowed(const DDSURFACEDESC2 *d)
{
    DWORD caps = d->ddsCaps.dwCaps;
    if ((caps & DDSCAPS_TEXTURE) && (caps & DDSCAPS_OFFSCREENPLAIN))
        return DDERR_INVALIDCAPS;
    if ((caps & DDSCAPS_MIPMAP) && !(caps & DDSCAPS_TEXTURE))
        return DDERR_INVALIDCAPS;
    if ((caps & DDSCAPS_TEXTURE) &&
        ((caps & (DDSCAPS_OVERLAY | DDSCAPS_WRITEONLY)) ||
         ((caps & (DDSCAPS_COMPLEX | DDSCAPS_MIPMAP | DDSCAPS_FLIP)) == DDSCAPS_COMPLEX &&
          !(d->ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP))))
        return DDERR_INVALIDCAPS;
    if ((caps & DDSCAPS_TEXTURE) && (caps & DDSCAPS_ZBUFFER) && (d->dwFlags & DDSD_PIXELFORMAT) &&
        !(d->ddpfPixelFormat.dwFlags & DDPF_ZBUFFER))
        return DDERR_INVALIDPARAMS;
    if ((caps & DDSCAPS_MIPMAP) && (d->dwFlags & DDSD_WIDTH) && (d->dwFlags & DDSD_HEIGHT) &&
        ((d->dwWidth & (d->dwWidth - 1)) || (d->dwHeight & (d->dwHeight - 1))))
        return DDERR_INVALIDPARAMS;
    /* the top level of a DXTn texture has whole blocks */
    if ((caps & DDSCAPS_TEXTURE) && (d->dwFlags & DDSD_PIXELFORMAT) && dxt_kind(&d->ddpfPixelFormat) &&
        ((d->dwFlags & DDSD_WIDTH ? d->dwWidth & 3 : 0) || (d->dwFlags & DDSD_HEIGHT ? d->dwHeight & 3 : 0)))
        return DDERR_INVALIDPARAMS;
    return DD_OK;
}

/* What Windows 98 SE asks the driver's caps before it looks at the format
 * or the memory (docs/directx/ddraw.md, "What the driver's caps rule out").
 * The HEL and our own chip drivers have all of these caps. With the
 * software renderer standing in for a 3D chip textures and depth buffers
 * in "video memory" stay possible. */
static HRESULT driver_takes(DWORD caps, DWORD width)
{
    const DDCORECAPS *c = &ddrv->caps;
    HRESULT overlay = (caps & DDSCAPS_OVERLAY) && !(c->dwCaps & DDCAPS_OVERLAY) ? DDERR_NOOVERLAYHW : DD_OK;
    if (caps & DDSCAPS_SYSTEMMEMORY)
        return overlay;
    int texture = (caps & DDSCAPS_TEXTURE) != 0;
    int wide = dd_creation != DDCREATE_EMULATIONONLY && (c->dwCaps2 & DDCAPS2_WIDESURFACES);
    if (width > (DWORD)disp.w && !wide && !(texture && soft_hal()))
        return DDERR_INVALIDPARAMS;
    if (overlay)
        return overlay;
    if ((!(caps & DDSCAPS_VIDEOMEMORY) && dd_creation != DDCREATE_HARDWAREONLY) || soft_hal())
        return DD_OK;
    if (texture && !(c->ddsCaps.dwCaps & DDSCAPS_TEXTURE))
        return DDERR_NOTEXTUREHW;
    if ((caps & DDSCAPS_MIPMAP) && !(c->ddsCaps.dwCaps & DDSCAPS_MIPMAP))
        return DDERR_NOMIPMAPHW;
    if ((caps & DDSCAPS_ZBUFFER) && !(c->ddsCaps.dwCaps & DDSCAPS_ZBUFFER))
        return DDERR_NOZBUFFERHW;
    return DD_OK;
}

/* A surface created with root, attached to the one before it. */
static struct surface *add_part(struct surface *root, struct surface *prev)
{
    struct surface *s = surf_new(root->dd, root->version);
    if (!s)
        return NULL;
    s->root = root;
    s->desc.dwSize = sizeof s->desc;
    s->desc.ddsCaps = root->desc.ddsCaps;
    s->lcl.dwFlags |= DDRAWISURF_IMPLICITCREATE;
    s->ref[surf_slot_of_ddver(root->version)] = 1;
    surf_link(s);
    attach(prev, s, 0);
    return s;
}

HRESULT surf_create(struct ddraw *dd, int ver, const DDSURFACEDESC2 *in, struct surface **out)
{
    DDSURFACEDESC2 d = *in;
    /* the caps count without DDSD_CAPS too, as on Windows 98: MechWarrior 2
     * asks for its primary flipping chain with DDSD_BACKBUFFERCOUNT alone */
    d.dwFlags |= DDSD_CAPS;
    DWORD caps = d.ddsCaps.dwCaps;
    int nback = (d.dwFlags & DDSD_BACKBUFFERCOUNT) ? (int)d.dwBackBufferCount : 0;
    *out = NULL;
    if ((caps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY)) == (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY))
        return DDERR_INVALIDCAPS;
    DWORD location = caps & (DDSCAPS_LOCALVIDMEM | DDSCAPS_NONLOCALVIDMEM);
    if (location && (!(caps & DDSCAPS_VIDEOMEMORY) || location == (DDSCAPS_LOCALVIDMEM | DDSCAPS_NONLOCALVIDMEM)))
        return DDERR_INVALIDCAPS;
    /* a managed texture: the runtime decides where it lives */
    if ((d.dwFlags & DDSD_CAPS) && (d.ddsCaps.dwCaps2 & DD_MANAGED) &&
        (!(caps & DDSCAPS_TEXTURE) || (caps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY))))
        return DDERR_INVALIDCAPS;
    if (dd_creation == DDCREATE_EMULATIONONLY && (caps & DDSCAPS_VIDEOMEMORY))
        return DDERR_NODIRECTDRAWHW;
    /* SE checks the requested overlay comparison before allocating. */
    if (!accepts_keys(caps, &d, OVERLAY_KEYS))
        return DDERR_NOCOLORKEYHW;
    /* SE rejects the old separate alpha buffer requests. DDPF_ALPHA
     * and RGB with DDPF_ALPHAPIXELS are pixel formats of other surfaces. */
    if ((caps & DDSCAPS_ALPHA) || (d.dwFlags & DDSD_ALPHABITDEPTH))
        return DDERR_INVALIDPARAMS;
    if (!(caps & DDSCAPS_PRIMARYSURFACE)) {
        HRESULT hr = kind_allowed(&d);
        if (SUCCEEDED(hr) && (caps & DDSCAPS_TEXTURE) && (caps & DDSCAPS_SYSTEMMEMORY) &&
            dd_creation == DDCREATE_HARDWAREONLY)
            hr = DDERR_NOTEXTUREHW;
        if (SUCCEEDED(hr))
            hr = driver_takes(caps, (d.dwFlags & DDSD_WIDTH) ? d.dwWidth : 0);
        if (FAILED(hr))
            return hr;
    }
    if (location == DDSCAPS_NONLOCALVIDMEM && !native_nonlocal())
        return DDERR_NONONLOCALVIDMEM;      /* no nonlocal heap to allocate from */
    if (caps & DDSCAPS_FLIP) {
        if (!(caps & DDSCAPS_COMPLEX) || nback < 1)
            return DDERR_INVALIDCAPS;
        if (nback > MAX_BACK)
            return DDERR_INVALIDPARAMS;
    } else
        nback = 0;
    if (caps & DDSCAPS_BACKBUFFER)
        return DDERR_INVALIDCAPS;          /* made only with a flipping chain */

    /* IDirectDraw7: the surface's pixels in the program's memory */
    int own_memory = ver == 7 && (d.dwFlags & DDSD_LPSURFACE) && (caps & DDSCAPS_SYSTEMMEMORY) &&
                     !(caps & (DDSCAPS_COMPLEX | DDSCAPS_PRIMARYSURFACE));

    DDPIXELFORMAT pf;
    DWORD w, h;
    int primary = (caps & DDSCAPS_PRIMARYSURFACE) != 0;
    int prefer_depth = 0, video_only = 0, own_fourcc = 0;
    if (primary) {
        if (d.dwFlags & (DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT))
            return DDERR_INVALIDPARAMS;
        if (nback && excl_owner != dd)
            return DDERR_NOEXCLUSIVEMODE;
        for (struct surface *o = dd->surfaces; o; o = o->next)
            if (o->is_primary)
                return DDERR_PRIMARYSURFACEALREADYEXISTS;   /* one per object, as on Windows 98 */
        w = (DWORD)disp.w; h = (DWORD)disp.h;
        dd_fill_format(&pf, disp.bpp, disp.rmask, disp.gmask, disp.bmask);
    } else {
        if (!(d.dwFlags & DDSD_WIDTH) || !(d.dwFlags & DDSD_HEIGHT) || !d.dwWidth || !d.dwHeight)
            return DDERR_INVALIDPARAMS;
        if (d.dwWidth > 16384 || d.dwHeight > 16384)
            return DDERR_INVALIDPARAMS;
        w = d.dwWidth; h = d.dwHeight;
        if (d.dwFlags & DDSD_PIXELFORMAT) {
            pf = d.ddpfPixelFormat;
            pf.dwSize = sizeof pf;
            if ((caps & DDSCAPS_ZBUFFER) && (pf.dwFlags & DDPF_ZBUFFER)) {
                HRESULT hr = depth_placement(&pf, caps, &prefer_depth);
                if (FAILED(hr))
                    return hr;
            }
            if (native_overlays() && (caps & DDSCAPS_OVERLAY) && (caps & DDSCAPS_SYSTEMMEMORY))
                return DDERR_NOOVERLAYHW;
            own_fourcc = tex_fourcc(&pf, caps);
            if (!format_ok(&pf, caps) && !own_fourcc)
                return DDERR_INVALIDPIXELFORMAT;
            if (own_fourcc && !dxt_kind(&pf))
                pf.dwYUVBitCount = yuv_bits(&pf);
            if ((pf.dwFlags & DDPF_FOURCC) && (w & 1) && !own_fourcc && !native_overlays())
                return DDERR_INVALIDPARAMS;     /* YUY2 and UYVY pixels go in pairs; a driver decides itself */
        } else {
            /* the older interfaces want the depth (VMPROBE /C) */
            if ((caps & DDSCAPS_ZBUFFER) && ver < 4)
                return DDERR_INVALIDPARAMS;
            dd_fill_format(&pf, disp.bpp, disp.rmask, disp.gmask, disp.bmask);
        }
        /* a 3DDEVICE that is nothing else, or no kind: the screen's format only,
         * but a driver can take others into video memory */
        if (!(caps & (KINDS & ~DDSCAPS_3DDEVICE)) && !screen_format(&pf) &&
            (!(pf.dwFlags & DDPF_FOURCC) || (caps & DDSCAPS_3DDEVICE))) {
            if ((pf.dwFlags & DDPF_FOURCC) ? !driver_fourcc(caps) : (caps & DDSCAPS_SYSTEMMEMORY) || !native_active())
                return DDERR_INVALIDPIXELFORMAT;
            video_only = 1;
        }
        if (own_memory) {
            int kind = own_fourcc ? dxt_kind(&pf) : 0;
            if (own_fourcc && !kind)
                return DDERR_UNSUPPORTED;
            if (!d.lpSurface || (kind ? !(d.dwFlags & DDSD_LINEARSIZE) || d.dwLinearSize < dxt_bytes(kind, w, h)
                                      : !(d.dwFlags & DDSD_PITCH) || d.lPitch < (LONG)row_bytes(w, &pf)))
                return DDERR_INVALIDPARAMS;
        }
        if (caps & DDSCAPS_OVERLAY) {
            /* the chip shows them from its memory (driver_takes asked for one) */
            if (caps & DDSCAPS_SYSTEMMEMORY)
                return DDERR_NOOVERLAYHW;
            if (caps & (DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_3DDEVICE | DDSCAPS_ZBUFFER))
                return DDERR_INVALIDCAPS;
            if (!(pf.dwFlags & DDPF_FOURCC) && !native_overlays())
                return DDERR_INVALIDPIXELFORMAT;    /* our drivers' overlays are YUV only */
            caps |= DDSCAPS_VIDEOMEMORY;
        }
    }
    int nmip = 1;
    int early = ver < 7 || dd_creation == DDCREATE_EMULATIONONLY || (native_active() && !native_dx7());
    if ((caps & DDSCAPS_MIPMAP) && (caps & DDSCAPS_COMPLEX) && !primary) {
        if (d.dwFlags & DDSD_MIPMAPCOUNT)
            nmip = (int)d.dwMipMapCount;
        else
            /* to 1x1 for IDirectDraw7 on a DirectX 7 driver, else to where
             * one side is 1 (VMPROBE /L, TEXFMT) */
            for (DWORD a = w, b = h; early ? a > 1 && b > 1 : a > 1 || b > 1; a = a > 1 ? a / 2 : 1, b = b > 1 ? b / 2 : 1)
                nmip++;
        if (nmip < 1 || nmip > 16)
            return DDERR_INVALIDPARAMS;
    }

    int overlay_chain = nback && (caps & DDSCAPS_OVERLAY) && !primary && native_overlays();
    /* What goes to a driver's video memory when the program names no
     * location. Leave managed textures and the software renderer in
     * system memory. */
    int hosted = !primary && !(caps & DDSCAPS_SYSTEMMEMORY) && native_active();
    int prefer_texture = hosted && (caps & (DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER)) == DDSCAPS_TEXTURE &&
                         !soft_hal() && !(d.ddsCaps.dwCaps2 & DD_MANAGED) &&
                         !(caps & (DDSCAPS_TEXTURE | DDSCAPS_MIPMAP) & ~ddrv->caps.ddsCaps.dwCaps) &&
                         (!(pf.dwFlags & DDPF_FOURCC) || driver_fourcc(caps));
    /* plain surfaces, 3D targets and those that name no kind */
    int prefer_plain = hosted && !(caps & KINDS & ~(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE));
    /* the driver is asked for all the surfaces at once */
    int listed = !overlay_chain && (nback || nmip > 1) && (prefer_plain || prefer_texture);
    /* the root */
    struct surface *root = surf_new(dd, ver);
    if (!root)
        return DDERR_OUTOFMEMORY;
    root->desc.dwSize = sizeof root->desc;
    root->desc.dwFlags = d.dwFlags & (BLT_KEYS | OVERLAY_KEYS);
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++)
        if (d.dwFlags & k->desc_flag)
            *desc_key(&root->desc, k) = *desc_key(&d, k);
    sync_keys(root);
    root->desc.ddsCaps = d.ddsCaps;
    root->desc.ddsCaps.dwCaps = caps;
    root->fourcc_bits = d.ddpfPixelFormat.dwYUVBitCount;
    if (nback) {
        root->desc.ddsCaps.dwCaps |= DDSCAPS_FRONTBUFFER;     /* the front of any flipping chain */
        root->desc.dwFlags |= DDSD_BACKBUFFERCOUNT;
        root->desc.dwBackBufferCount = (DWORD)nback;
        root->lcl.dwBackBufferCount = (DWORD)nback;
    }
    if (caps & DDSCAPS_MIPMAP) {
        root->desc.dwFlags |= DDSD_MIPMAPCOUNT;
        root->desc.dwMipMapCount = (DWORD)nmip;
        root->more.dwMipMapCount = (DWORD)nmip;
    }
    root->listed = listed;
    root->format_named = (caps & DDSCAPS_OVERLAY) && (d.dwFlags & DDSD_PIXELFORMAT);
    HRESULT hr;
    int must = 0, prefer = 0;
    if (primary) {
        root->is_primary = 1;
        root->primary_mem = caps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY);
        root->desc.ddsCaps.dwCaps |= DDSCAPS_VISIBLE;
        if (disp_owned && dd_gbl.dwModeIndex < (DWORD)hel_nmodes() &&
            (hel_mode((int)dd_gbl.dwModeIndex)->wFlags & DDMODEINFO_MODEX))
            root->desc.ddsCaps.dwCaps |= DDSCAPS_MODEX;
        set_geometry(root, w, h, &pf, disp.pitch);
        root->bits = disp.fb;
        root->gbl.fpVidMem = (FLATPTR)disp.fb;
        root->gen = mode_gen;
        root->lcl.dwFlags |= DDRAWISURF_PARTOFPRIMARYCHAIN;
        hr = DD_OK;
    } else {
        /* YUV overlays: rows on 16 bytes, as the chips' scalers want */
        set_geometry(root, w, h, &pf, (caps & DDSCAPS_OVERLAY) && (pf.dwFlags & DDPF_FOURCC)
                                          ? (LONG)((w * 2 + 15) & ~15u) : 0);
        int plain_alpha = pf.dwFlags == DDPF_ALPHA && (caps & DDSCAPS_OFFSCREENPLAIN);
        prefer = prefer_texture || prefer_depth || prefer_plain;
        int hw_only = dd_creation == DDCREATE_HARDWAREONLY;
        int hardware = plain_alpha || video_only ||
                       (hw_only && (prefer || (caps & DDSCAPS_OFFSCREENPLAIN) || !(caps & KINDS))) ||
                       ((pf.dwFlags & DDPF_FOURCC) && !own_fourcc && native_overlays());
        must = hardware || (caps & DDSCAPS_VIDEOMEMORY);
        if (overlay_chain || listed)
            hr = DD_OK;                 /* build the whole list first */
        else if (hardware && (caps & DDSCAPS_SYSTEMMEMORY))
            hr = plain_alpha ? DDERR_INVALIDPIXELFORMAT : DDERR_OUTOFVIDEOMEMORY;
        else
            hr = mem_place(root, must, prefer);
    }
    if (FAILED(hr)) {
        HeapFree(GetProcessHeap(), 0, root);
        return refusal(hr, d.ddsCaps.dwCaps, &pf);
    }
    if (own_memory) {
        client_bits(root, d.lpSurface);
        if (!root->fourcc_tex)
            root->gbl.lPitch = root->desc.lPitch = d.lPitch;
    }
    if (!overlay_chain && !listed)
        caps_mem(root);
    /* Default placement may have fallen back to system memory. */
    DWORD mem = overlay_chain || listed ? caps | DDSCAPS_VIDEOMEMORY : root->lcl.ddsCaps.dwCaps;
    if (!accepts_keys(mem, &d, BLT_KEYS))
        hr = DDERR_NOCOLORKEYHW;
    else if (d.dwFlags & OVERLAY_KEYS)
        hr = overlay_key_surface(mem, 0);
    if (FAILED(hr)) {
        mem_release(root);
        HeapFree(GetProcessHeap(), 0, root);
        return hr;
    }
    if (ver == 4 || ver == 7) {
        root->dd_iface = dd_iface(dd, ver == 7 ? DD7 : DD4);
        IUnknown_AddRef(root->dd_iface);
    }
    surf_link(root);
    root->ref[surf_slot_of_ddver(ver)] = 1;

    /* back buffers: a ring front -> back 1 -> ... -> back n -> front */
    struct surface *prev = root;
    for (int i = 0; i < nback; i++) {
        struct surface *b = add_part(root, prev);
        if (!b) {
            surf_destroy(root);
            return DDERR_OUTOFMEMORY;
        }
        b->desc.ddsCaps.dwCaps = (caps & ~(DDSCAPS_PRIMARYSURFACE | DDSCAPS_VISIBLE | DDSCAPS_FRONTBUFFER)) |
                                 (i == 0 ? DDSCAPS_BACKBUFFER : 0);
        set_geometry(b, w, h, &pf, root->own_pitch ? root->own_pitch : root->desc.lPitch);
        if (primary)
            b->lcl.dwFlags |= DDRAWISURF_PARTOFPRIMARYCHAIN;
        b->gen = mode_gen;
        prev->chain = b;
        prev = b;
        if (!primary && !overlay_chain && !listed) {
            hr = mem_place(b, (caps & DDSCAPS_VIDEOMEMORY) != 0, 0);
            if (FAILED(hr)) {
                surf_destroy(root);
                return hr;
            }
            caps_mem(b);
        }
    }
    if (nback) {
        prev->chain = root;
        attach(prev, root, 0);
        if ((primary && FAILED(hr = place_backs(root))) ||
            (overlay_chain && FAILED(hr = place_native_chain(root)))) {
            surf_destroy(root);
            return overlay_chain ? refusal(hr, d.ddsCaps.dwCaps, &pf) : hr;
        }
    }
    if (primary && !(caps & DDSCAPS_SYSTEMMEMORY))
        native_primary(root);

    /* mipmap levels, each attached to the one above */
    prev = root;
    for (int i = 1; i < nmip; i++) {
        DWORD mw = w >> i, mh = h >> i;
        struct surface *m = add_part(root, prev);
        if (!m) {
            surf_destroy(root);
            return DDERR_OUTOFMEMORY;
        }
        m->desc.ddsCaps.dwCaps2 |= DDSCAPS2_MIPMAPSUBLEVEL;
        m->desc.dwFlags |= DDSD_MIPMAPCOUNT;
        m->desc.dwMipMapCount = (DWORD)(nmip - i);
        m->more.dwMipMapCount = (DWORD)(nmip - i);
        m->fourcc_bits = root->fourcc_bits;
        set_geometry(m, mw ? mw : 1, mh ? mh : 1, &pf, 0);
        prev = m;
        if (listed)
            continue;
        hr = mem_place(m, (caps & DDSCAPS_VIDEOMEMORY) != 0, prefer && !root->sysmem);
        if (FAILED(hr)) {
            surf_destroy(root);
            return hr;
        }
        caps_mem(m);
    }
    if (listed && FAILED(hr = place_list(root, must))) {
        surf_destroy(root);
        return refusal(hr, d.ddsCaps.dwCaps, &pf);
    }

    LPDDRAWI_DDRAWSURFACE_LCL list[1] = { &root->lcl };
    DDHAL_CREATESURFACEDATA cs = { &dd_gbl, (LPDDSURFACEDESC)&root->desc, list, 1, DD_OK, NULL };
    ddrv->cb.CreateSurface(&cs);
    TRACE("surface %p %ux%u %u bits caps %x%s%s, %d levels\n", root, w, h, pf.dwRGBBitCount, root->desc.ddsCaps.dwCaps,
          root->in_vram ? " (video memory)" : "", nback ? " with back buffers" : "", nmip);
    *out = root;
    return DD_OK;
}

/* -------------------------------------------------------- destruction */

static void dc_release(struct surface *s);
static void priv_drop(struct privdata *p);
static ULONG release_any(struct surface *s, LONG *ref);

static struct surface *gamma_owner;
static DDGAMMARAMP desktop_ramp;

static void surf_free_parts(struct surface *s)
{
    if (gamma_owner == s)
        gamma_suspend(s->dd);
    ovl_gone(s);
    if ((s->d3d || s->more.dwSurfaceHandle) && d3d_hooks())
        d3d_hooks()->surface_gone(s->d3d, &s->lcl);
    s->d3d = NULL;
    s->more.dwSurfaceHandle = 0;
    if (s->dc)
        dc_release(s);
    pointer_release(s);
    if (s->pal) {
        struct palette *p = s->pal;
        s->pal = NULL;
        s->lcl.lpDDPalette = NULL;
        pal_detach(p);
    }
    if (s->clip) {
        IDirectDrawClipper_Release(&s->clip->iface);
        s->clip = NULL;
    }
    for (int i = 0; i < s->natt; i++)
        if (s->att_explicit[i]) {
            struct surface *a = s->att[i];
            LONG *ref = &a->ref[s->att_explicit[i] - 1];
            s->att_explicit[i] = 0;
            detached(a, s);
            release_any(a, ref);
        }
    s->natt = 0;
    att_sync(s);
    if (!s->client_mem)
        mem_release(s);
    s->bits = NULL;
    while (s->priv) {
        struct privdata *p = s->priv;
        s->priv = p->next;
        priv_drop(p);
    }
}

static void unlink_surf(struct surface *s)
{
    if (!s->dd)
        return;
    for (struct surface **p = &s->dd->surfaces; *p; p = &(*p)->next)
        if (*p == s) {
            *p = s->next;
            break;
        }
}

/* the root and everything created with it */
static void surf_destroy(struct surface *s)
{
    if (s->hal_flip || (s->is_primary && s->chain))
        surf_gdi_page(s);
    if (s->dd) {
        DDHAL_DESTROYSURFACEDATA d = { &dd_gbl, &s->lcl, DD_OK, NULL };
        ddrv->surf.DestroySurface(&d);
    }
    /* the implicit surfaces (in the same object's list, root == s) */
    if (s->dd)
        for (struct surface *c = s->dd->surfaces, *n; c; c = n) {
            n = c->next;
            if (c->root == s) {
                surf_free_parts(c);
                unlink_surf(c);
                HeapFree(GetProcessHeap(), 0, c);
            }
        }
    surf_free_parts(s);
    unlink_surf(s);
    IUnknown *ddi = s->dd_iface;
    HeapFree(GetProcessHeap(), 0, s);
    if (ddi)
        IUnknown_Release(ddi);
}

/* the DirectDraw object went away first: free what the surface holds, keep
 * the shell for the program's last Release */
void surf_kill(struct surface *s)
{
    surf_free_parts(s);
    s->hal_flip = 0;
    CHANGED();
    s->dd = NULL;
    s->more.lpDD_lcl = NULL;
    s->more.lpDD_int = NULL;
    s->root = NULL;
    s->chain = NULL;
}

/* ------------------------------------------------------------ IUnknown */

static HRESULT WINAPI s_QueryInterface(void *This, REFIID riid, void **out)
{
    S_METHOD();
    if (!out)
        return E_POINTER;
    *out = NULL;
    int want = -1;
    if (IsEqualGUID(riid, &IID_IUnknown)) want = slot;
    else if (IsEqualGUID(riid, &IID_IDirectDrawSurface)) want = SF1;
    else if (IsEqualGUID(riid, &IID_IDirectDrawSurface2)) want = SF2;
    else if (IsEqualGUID(riid, &IID_IDirectDrawSurface3)) want = SF3;
    else if (IsEqualGUID(riid, &IID_IDirectDrawSurface4)) want = SF4;
    else if (IsEqualGUID(riid, &IID_IDirectDrawSurface7)) want = SF7;
    else if (d3d_iid(riid) == 2 && s->dd) {
        const struct w98rw_d3dhooks *h = d3d_hooks();
        if (h)
            return h->surface_qi(This, &s->d3d, riid, out);
    } else if (IsEqualGUID(riid, &IID_IDirectDrawGammaControl)) {
        s->gamma_ref++;
        *out = &s->gamma;
        return S_OK;
    }
    if (want < 0)
        return E_NOINTERFACE;
    s->ref[want]++;
    *out = surf_iface(s, want);
    return S_OK;
}

/* Direct3D holds the texture that is set: it counts up and down before
 * most draw calls. There is one processor, so one instruction needs no lock. */
static ULONG WINAPI s_AddRef(void *This)
{
    int slot = SF7;
    struct surface *s = surf_from(This, &slot);
    LONG n = 1;
    __asm__ volatile("xaddl %0, %1" : "+r"(n), "+m"(s->ref[slot]) :: "memory", "cc");
    return (ULONG)n + 1;
}

static int all_zero(struct surface *s)
{
    for (int i = 0; i < SF_NIF; i++)
        if (s->ref[i])
            return 0;
    return !s->gamma_ref;
}

static ULONG release_any(struct surface *s, LONG *ref)
{
    if (*ref <= 0)
        return 0;
    ULONG r = (ULONG)--*ref;
    if (all_zero(s)) {
        if (!s->dd) {                       /* killed: only the shell is left */
            HeapFree(GetProcessHeap(), 0, s);
        } else if (!s->root) {
            TRACE("surface %p released\n", s);
            surf_destroy(s);
        }                                   /* a part of a complex surface stays with its root */
    }
    return r;
}

static ULONG WINAPI s_Release(void *This)
{
    int slot0 = SF7;
    LONG *ref = &surf_from(This, &slot0)->ref[slot0], old = *ref, now;
    while (old > 1) {                       /* not the last one: nothing goes */
        now = old;
        __asm__ volatile("cmpxchgl %2, %1" : "+a"(now), "+m"(*ref) : "r"(old - 1) : "memory", "cc");
        if (now == old)
            return (ULONG)old - 1;
        old = now;
    }
    S_METHOD();
    return release_any(s, &s->ref[slot]);
}

/* ------------------------------------------------------- lock and DC */

static RECT whole(const struct surface *s) { return (RECT){ 0, 0, (LONG)s->desc.dwWidth, (LONG)s->desc.dwHeight }; }

static int rect_ok(const RECT *r, struct surface *s)
{
    return r->left >= 0 && r->top >= 0 && r->left < r->right && r->top < r->bottom &&
           r->right <= (LONG)s->desc.dwWidth && r->bottom <= (LONG)s->desc.dwHeight;
}

static void public_desc(const struct surface *s, int slot, void *desc)
{
    desc_put(slot_desc2(slot), desc, &s->desc);
    if (s->fourcc_tex)              /* the format's place is common to both descriptors */
        ((DDSURFACEDESC *)desc)->ddpfPixelFormat.dwYUVBitCount = s->fourcc_bits;
}

/* Fill the caller's descriptor directly. Win98 SE never reports
 * DDSD_LPSURFACE: GetSurfaceDesc gives lpSurface NULL and Lock gives the
 * address without the flag, for primary, system memory and caller's
 * memory surfaces alike, even when SetSurfaceDesc or CreateSurface was
 * given DDSD_LPSURFACE (LOCKPROBE, docs/directx/ddraw.md). */
static void describe(const struct surface *s, int slot, void *desc, const DDHAL_LOCKDATA *lock)
{
    DDSURFACEDESC *out = desc;          /* the fields up to the caps are common to both */
    public_desc(s, slot, desc);
    out->dwFlags &= ~DDSD_LPSURFACE;
    out->lpSurface = lock ? lock->lpSurfData : NULL;
}

/* A driver that keeps textures tiled gives Lock a linear copy and changes
 * the surface's pitch to that of the copy (Savage4). */
static void take_pitch(struct surface *s)
{
    if (s->native_mem)
        s->desc.lPitch = s->gbl.lPitch;
}

static HRESULT WINAPI s_Lock(void *This, RECT *rect, void *desc, DWORD flags, HANDLE ev)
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

static HRESULT WINAPI s_Unlock(void *This, void *p)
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

struct surface_dib {
    BITMAPINFOHEADER h;
    RGBQUAD c[256];
    BOOL screen_pal;
};

/* Top-down for both GetDC and windowed copies. Only indexed formats
 * need a colour table. Rebuild it from the current palette. */
static void describe_dib(struct surface *s, struct surface_dib *bi)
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
static HDC make_dc(const struct bsurf *px, const struct surface_dib *bi, HBITMAP *bmp, HBITMAP *old)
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

static void free_dc(HDC dc, HBITMAP bmp, HBITMAP old)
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

static void dc_release(struct surface *s)
{
    free_dc(s->dc, s->dc_bmp, s->dc_old);
    dc_close(s);
    pointer_release(s);
    s->dc = NULL;
    s->lcl.hDC = 0;
}

static HRESULT WINAPI s_GetDC(void *This, HDC *out)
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

static HRESULT WINAPI s_ReleaseDC(void *This, HDC dc)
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

/* --------------------------------------------------------------- blits */

static int same_format(const DDPIXELFORMAT *a, const DDPIXELFORMAT *b)
{
    if ((a->dwFlags | b->dwFlags) & DDPF_FOURCC)
        return (a->dwFlags & b->dwFlags & DDPF_FOURCC) && a->dwFourCC == b->dwFourCC;
    if (a->dwRGBBitCount != b->dwRGBBitCount || ((a->dwFlags ^ b->dwFlags) & DDPF_ALPHA))
        return 0;
    if (a->dwRGBBitCount <= 8)
        return 1;
    return a->dwRBitMask == b->dwRBitMask && a->dwGBitMask == b->dwGBitMask && a->dwBBitMask == b->dwBBitMask;
}

static HRESULT hal_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr,
                       DWORD flags, const DDBLTFX *fx)
{
    DDHAL_BLTDATA b;
    memset(&b, 0, sizeof b);
    b.lpDD = &dd_gbl;
    b.lpDDDestSurface = &d->lcl;
    b.rDest = rectl(dr);
    if (s) {
        b.lpDDSrcSurface = &s->lcl;
        b.rSrc = rectl(sr);
    }
    b.dwFlags = flags;
    if (fx)
        b.bltFX = *fx;
    b.rOrigDest = b.rDest;
    b.rOrigSrc = b.rSrc;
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
    int to = gdi_page(d), from = gdi_page(s);
    if (to || from)
        hel_pointer(to && from ? NULL : to ? dr : sr);
    /* A single hardware comparison cannot represent a colour range. */
    if (ddrv == &hel || clips || key_range(keys.src) || key_range(keys.dst)) {
        if (ddrv != &hel)
            dd_sync();
        hr = hel_blt(d, dr, s, sr, flags, fx, keys, clips);
    } else
        hr = hal_blt(d, dr, s, sr, flags, fx);
    if (SUCCEEDED(hr)) {
        d->copy_mask = 0;
        TOUCH(d);
        SHOWN(d, dr);
        if (d->ovl_on)
            ovl_changed(d, 0);
    }
    if (to || from)
        hel_pointer_back();
    if (dd_fps && SUCCEEDED(hr))
        fps_updated(d, dr, s ? FPS_DRAWN : FPS_CLEARED);
    return hr;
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
 * GDI draws, so the parts of the window that others cover stay covered */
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

static HRESULT WINAPI s_Blt(void *This, RECT *drect, void *src_iface, RECT *srect, DWORD flags, DDBLTFX *fx)
{
    DD_LOCK();
    struct surface *d = surf_from(This, NULL);
    struct surface *s = src_iface ? surf_from(src_iface, NULL) : NULL;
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
    if (surf_is_lost(d) || (s && surf_is_lost(s)))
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
        !disp_owned && d->clip->hwnd && !d->clip->list &&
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

static HRESULT WINAPI s_BltFast(void *This, DWORD x, DWORD y, void *src_iface, RECT *srect, DWORD trans)
{
    DD_LOCK();
    struct surface *d = surf_from(This, NULL);
    struct surface *s = surf_from(src_iface, NULL);
    ALIVE(d);
    if (!s)
        return DDERR_INVALIDPARAMS;
    if (!s->dd)
        return DDERR_SURFACELOST;
    if (trans & ~(DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY | DDBLTFAST_WAIT | DDBLTFAST_DONOTWAIT))
        return DDERR_INVALIDPARAMS;
    if (surf_is_lost(d) || surf_is_lost(s))
        return DDERR_SURFACELOST;
    if (d->locked || d->dc || s->locked || s->dc)
        return DDERR_SURFACEBUSY;
    d3d_sync(d);
    d3d_sync(s);
    if (!dxt_converts(d, s) &&
        (!same_format(&d->desc.ddpfPixelFormat, &s->desc.ddpfPixelFormat) || d->desc.ddpfPixelFormat.dwRGBBitCount < 8))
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
    return do_blt(d, &dr, s, &sr, flags, NULL, NULL);
}

static HRESULT WINAPI s_BltBatch(void *This, DDBLTBATCH *b, DWORD n, DWORD flags) { return DDERR_UNSUPPORTED; }

/* ---------------------------------------------------------------- flip */

static void swap_mem(struct surface *a, struct surface *b)
{
#define SW(f) do { __typeof__(a->f) t = a->f; a->f = b->f; b->f = t; } while (0)
    SW(bits); SW(sysmem); SW(sysmem_pages); SW(in_vram); SW(vram_off);
    SW(desc.lPitch); SW(gbl.lPitch); SW(own_pitch);
    if (a->native_mem && b->native_mem) {
        /* The local driver data belongs to the surface. The global
         * data describes the allocation currently backing it. */
        vram_swap_owners(a, b);
        SW(gbl.dwBlockSizeX); SW(gbl.dwBlockSizeY);
        SW(gbl.dwReserved1);
    }
#undef SW
    if (a->more.dwSurfaceHandle || b->more.dwSurfaceHandle)
        d3d_hooks()->flipped(&a->lcl, &b->lcl);
    a->gbl.fpVidMem = (FLATPTR)a->bits;
    b->gbl.fpVidMem = (FLATPTR)b->bits;
    caps_mem(a);
    caps_mem(b);
}

/* the memory moves one step along ring[0..n-1]: ring[0] gets ring[1]'s
 * (back: the other way) */
static void rotate(struct surface **ring, int n, int back)
{
    if (!back)
        for (int i = 0; i + 1 < n; i++)
            swap_mem(ring[i], ring[i + 1]);
    else
        for (int i = n - 2; i >= 0; i--)
            swap_mem(ring[i], ring[i + 1]);
}

/* one step of a flip: with a target its memory and the front's change places */
static void turn(struct surface **ring, int n, struct surface *target, int back)
{
    if (target)
        swap_mem(ring[0], target);
    else
        rotate(ring, n, back);
}

static int ring_of(struct surface *front, struct surface **ring)
{
    int n = 0;
    struct surface *c = front;
    do {
        ring[n++] = c;
        c = c->chain;
    } while (c && c != front && n < MAX_BACK + 1);
    return n;
}

/* The page GDI draws on goes back to the screen, and its memory to the front
 * surface: FlipToGDISurface, and the end of a flipping chain. The next
 * primary surface is that page (Tomb Raider II plays its films on one made
 * after an odd number of flips). */
HRESULT surf_gdi_page(struct surface *p)
{
    if (dd_detaching || !p->chain || p->bits == disp.fb || surf_is_lost(p))
        return DD_OK;
    for (struct surface *c = p->chain; c != p; c = c->chain)
        if (c->bits == disp.fb) {
            if (!p->hal_flip) {
                swap_mem(p, c);
                DDHAL_FLIPDATA f = { &dd_gbl, &c->lcl, &p->lcl, DDFLIP_WAIT, DD_OK, NULL, NULL, NULL };
                ddrv->surf.Flip(&f);
                return DD_OK;
            }
            HRESULT hr = native_flip(p, c, DDFLIP_WAIT);
            if (hr == DD_OK)
                swap_mem(p, c);
            return hr == S_FALSE ? DDERR_UNSUPPORTED : hr;
        }
    return DDERR_NOTFOUND;
}

static HRESULT WINAPI s_Flip(void *This, void *target_iface, DWORD flags)
{
    DD_LOCK();
    struct surface *f = surf_from(This, NULL);
    ALIVE(f);
    if (!(f->desc.ddsCaps.dwCaps & DDSCAPS_FLIP) || !f->chain || f->root)
        return DDERR_NOTFLIPPABLE;
    if (surf_is_lost(f))
        return DDERR_SURFACELOST;
    if (f->is_primary && excl_owner != f->dd)
        return DDERR_NOEXCLUSIVEMODE;       /* the chain outlived exclusive mode (SE, SCRPROBE) */
    struct surface *t = NULL;
    if (target_iface) {
        t = surf_from(target_iface, NULL);
        if (!t || t->root != f)
            return DDERR_INVALIDPARAMS;
    }
    for (struct surface *c = f; ; c = c->chain) {
        if (c->locked || c->dc)
            return DDERR_SURFACEBUSY;
        if (c->chain == f)
            break;
    }
    d3d_sync(NULL);
    int waits = (flags & DDFLIP_NOVSYNC) ? 0 : (flags & 0x0F000000) >> 24;
    if (waits < 1 && !(flags & DDFLIP_NOVSYNC))
        waits = 1;
    struct surface *back = t ? t : f->chain, *ring[MAX_BACK + 1];
    int n = ring_of(f, ring);
    /* The page at the start of the frame buffer keeps in_vram 0 (it is
     * the primary's own memory), yet it moves along the ring like any
     * other page: any page in the card's memory can be shown by moving
     * the display start. */
    int back_on_card = back->in_vram ||
                       (disp.fb && back->bits >= disp.fb && back->bits < disp.fb + disp.vram_size);
    if (f->is_primary && !f->hal_flip && (!back_on_card || !(disp.flags & W98RW_DISP_PAN))) {
        /* Copy the back buffer to the screen. Without a hardware device
         * Windows 98 SE copies at once, whatever the flags, and the first
         * back buffer stays the first (NOHAL.EXE). On the VBE desktop
         * the copy does not wait either, but the back buffers turn. It
         * waits for the retrace only where the display driver has a HAL,
         * whose flips on SE do. */
        int emulated = dd_creation == DDCREATE_EMULATIONONLY;
        int sync = !emulated && native_connected();
        if (dd_fps)
            fps_before_flip(f, back);
        for (int i = 0; i < waits && sync; i++)
            hel_vblank(0);
        struct bsurf ds = bits_of(f), ss = bits_of(back);
        ds.vram = 1;
        dd_sync();
        hel_pointer(NULL);
        blt_copy(&ds, 0, 0, &ss, 0, 0, (int)f->desc.dwWidth, (int)f->desc.dwHeight);
        SHOWN(f, NULL);
        hel_pointer_back();
        if (!t && !emulated)
            rotate(ring + 1, n - 1, 0);
        TOUCH(f);
        if (dd_fps)
            fps_flipped(f);
        return DD_OK;
    }
    /* The previous page flip may not have reached the screen yet: as
     * with a Windows 98 display driver, a Flip without DDFLIP_WAIT then
     * fails with DDERR_WASSTILLDRAWING, and one with it waits. The first
     * Flip without it after an accepted flip is refused anyway, as by
     * Windows 98's Cirrus Logic driver (hel_flip_may). */
    if (f->is_primary && !f->hal_flip && waits && !hel_flip_may((flags & DDFLIP_WAIT) != 0))
        return DDERR_WASSTILLDRAWING;
    if (dd_fps)
        fps_before_flip(f, back);
    /* Flip sees the old addresses. Only a successful flip or an
     * unhandled request can advance to the new front. */
    HRESULT flip = S_FALSE;
    if (f->hal_flip || (f->ovl_on && f->native_mem)) {
        flip = native_flip(f, back, flags);
        if (f->is_primary && flip == S_FALSE)
            return DDERR_UNSUPPORTED;
        if (FAILED(flip))
            return flip;
    }
    turn(ring, n, t, 0);
    if (f->is_primary && !f->hal_flip) {
        DDHAL_FLIPDATA d = { &dd_gbl, &back->lcl, &f->lcl, flags | (waits ? 0 : DDFLIP_NOVSYNC), DD_OK, NULL, NULL, NULL };
        for (int i = 1; i < waits; i++)
            hel_vblank(0);
        ddrv->surf.Flip(&d);
        if (d.ddRVal == DDERR_WASSTILLDRAWING) {
            turn(ring, n, t, 1);
            return d.ddRVal;
        }
        if (FAILED(d.ddRVal)) {
            /* the card cannot pan after all: undo, then copy from now on */
            turn(ring, n, t, 1);
            return s_Flip(This, target_iface, flags);
        }
    }
    if (flip == S_FALSE && FAILED(flip = ovl_changed(f, 1))) {
        turn(ring, n, t, 1);
        return flip;
    }
    TOUCH(f);
    if (dd_fps)
        fps_flipped(f);
    return DD_OK;
}

/* ---------------------------------------------------------- attaching */

static int caps_match(struct surface *s, DWORD caps, DWORD caps2)
{
    return (s->desc.ddsCaps.dwCaps & caps) == caps && (s->desc.ddsCaps.dwCaps2 & caps2) == caps2;
}

static HRESULT WINAPI s_GetAttachedSurface(void *This, void *caps, void **out)
{
    S_METHOD();
    if (!caps || !out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    ALIVE(s);
    /* of dwCaps2 only the cube map faces pick a surface, and only through
     * the DirectX 7 interface: DirectX 6 programs pass whatever is on
     * their stack there (3DMark99 Max) */
    DWORD c = ((DDSCAPS *)caps)->dwCaps;
    DWORD c2 = slot == SF7 ? ((DDSCAPS2 *)caps)->dwCaps2 & DDSCAPS2_CUBEMAP_ALLFACES : 0;
    for (int i = 0; i < s->natt; i++)
        if (caps_match(s->att[i], c, c2)) {
            *out = surf_give(s->att[i], slot);
            return DD_OK;
        }
    TRACE("GetAttachedSurface %p caps %x/%x: none of %d\n", s, c, c2, s->natt);
    return DDERR_NOTFOUND;
}

HRESULT surf_enum_call(struct surface *s, int slot, void *cb, void *ctx)
{
    DDSURFACEDESC2 d;                   /* room for either descriptor */
    public_desc(s, slot, &d);
    return ((LPDDENUMSURFACESCALLBACK7)cb)(surf_give(s, slot), &d, ctx);
}

static HRESULT WINAPI s_EnumAttachedSurfaces(void *This, void *ctx, void *cb)
{
    S_METHOD();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    ALIVE(s);
    for (int i = 0; i < s->natt; i++)
        if (surf_enum_call(s->att[i], slot, cb, ctx) == DDENUMRET_CANCEL)
            break;
    return DD_OK;
}

static HRESULT WINAPI s_AddAttachedSurface(void *This, void *other)
{
    S_METHOD();
    int which = 0;
    struct surface *a = surf_from(other, &which);
    if (!a || a == s)
        return DDERR_INVALIDPARAMS;
    ALIVE(s);
    for (int i = 0; i < s->natt; i++)
        if (s->att[i] == a)
            return DDERR_SURFACEALREADYATTACHED;
    if (!(a->desc.ddsCaps.dwCaps & DDSCAPS_ZBUFFER) || (s->desc.ddsCaps.dwCaps & DDSCAPS_ZBUFFER))
        return DDERR_CANNOTATTACHSURFACE;
    if (s->natt >= 8)
        return DDERR_CANNOTATTACHSURFACE;
    a->ref[which]++;                    /* on the interface that was passed (VMPROBE /L) */
    attach(s, a, 1 + which);
    return DD_OK;
}

static HRESULT WINAPI s_DeleteAttachedSurface(void *This, DWORD flags, void *other)
{
    S_METHOD();
    struct surface *a = other ? surf_from(other, NULL) : NULL;
    ALIVE(s);
    int found = 0;
    for (int i = 0; i < s->natt; i++) {
        if (a && s->att[i] != a)
            continue;
        if (!s->att_explicit[i]) {
            if (a)
                return DDERR_CANNOTDETACHSURFACE;
            continue;
        }
        struct surface *x = s->att[i];
        LONG *ref = &x->ref[s->att_explicit[i] - 1];
        for (int j = i; j + 1 < s->natt; j++) {
            s->att[j] = s->att[j + 1];
            s->att_explicit[j] = s->att_explicit[j + 1];
        }
        s->natt--;
        att_sync(s);
        i--;
        found = 1;
        detached(x, s);
        release_any(x, ref);
        if (a)
            break;
    }
    return found ? DD_OK : DDERR_SURFACENOTATTACHED;
}

/* ------------------------------------------------------- descriptions */

static HRESULT WINAPI s_GetCaps(void *This, void *caps)
{
    S_METHOD();
    if (!caps)
        return DDERR_INVALIDPARAMS;
    if (slot_desc2(slot))
        *(DDSCAPS2 *)caps = s->desc.ddsCaps;
    else
        ((DDSCAPS *)caps)->dwCaps = s->desc.ddsCaps.dwCaps;
    return DD_OK;
}

static HRESULT WINAPI s_GetSurfaceDesc(void *This, void *desc)
{
    S_METHOD();
    if (!desc_ok(slot_desc2(slot), desc))
        return DDERR_INVALIDPARAMS;
    describe(s, slot, desc, NULL);
    return DD_OK;
}

static HRESULT WINAPI s_GetPixelFormat(void *This, DDPIXELFORMAT *pf)
{
    S_METHOD();
    if (!pf)
        return DDERR_INVALIDPARAMS;
    *pf = s->desc.ddpfPixelFormat;
    if (s->fourcc_tex)
        pf->dwYUVBitCount = s->fourcc_bits;
    return DD_OK;
}

static HRESULT WINAPI s_SetSurfaceDesc(void *This, void *desc, DWORD flags)
{
    S_METHOD();
    if (!desc || flags)
        return DDERR_INVALIDPARAMS;
    ALIVE(s);
    if (!desc_ok(slot_desc2(slot), desc))
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 d;
    desc_get(&d, slot_desc2(slot), desc);
    if (!(d.dwFlags & DDSD_LPSURFACE) || !d.lpSurface ||
        (d.dwFlags & ~(DDSD_LPSURFACE | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_CAPS)))
        return DDERR_INVALIDPARAMS;
    if (s->is_primary || s->in_vram || s->root || s->natt || s->locked || s->dc)
        return DDERR_INVALIDSURFACETYPE;
    d3d_sync(s);
    if (s->fourcc_tex) {
        /* only other memory of the same layout */
        if ((d.dwFlags & ~(DDSD_LPSURFACE | DDSD_PIXELFORMAT)) ||
            ((d.dwFlags & DDSD_PIXELFORMAT) && !same_format(&d.ddpfPixelFormat, &s->desc.ddpfPixelFormat)))
            return DDERR_INVALIDPARAMS;
        client_bits(s, d.lpSurface);
        return DD_OK;
    }
    DWORD w = (d.dwFlags & DDSD_WIDTH) ? d.dwWidth : s->desc.dwWidth;
    DWORD h = (d.dwFlags & DDSD_HEIGHT) ? d.dwHeight : s->desc.dwHeight;
    DDPIXELFORMAT pf = (d.dwFlags & DDSD_PIXELFORMAT) ? d.ddpfPixelFormat : s->desc.ddpfPixelFormat;
    if (!w || !h || (pf.dwFlags & DDPF_FOURCC) || !format_ok(&pf, 0))
        return DDERR_INVALIDPARAMS;
    LONG row = (LONG)w * pf_bytes(&pf), pitch = (d.dwFlags & DDSD_PITCH) ? d.lPitch : (row + 3) & ~3;
    if (pitch < row || (pitch & 3))
        return DDERR_INVALIDPARAMS;
    set_geometry(s, w, h, &pf, pitch);
    client_bits(s, d.lpSurface);
    return DD_OK;
}

/* ------------------------------------------------ colour keys, palette */

static const struct key_kind *key_kind(DWORD which)
{
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++)
        if (k->which == which)
            return k;
    return NULL;
}

static HRESULT WINAPI s_SetColorKey(void *This, DWORD flags, DDCOLORKEY *key)
{
    S_METHOD();
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    const struct key_kind *k = key_kind(flags & ~DDCKEY_COLORSPACE);
    if (!k)
        return DDERR_INVALIDPARAMS;
    if (key && !accepts_key(s->lcl.ddsCaps.dwCaps, k, (flags & DDCKEY_COLORSPACE) && key_range(key)))
        return DDERR_NOCOLORKEYHW;
    if (k->desc_flag & OVERLAY_KEYS) {
        HRESULT hr = overlay_key_surface(s->lcl.ddsCaps.dwCaps, !key);
        if (FAILED(hr))
            return hr;
    }
    if (!key) {
        /* Blt still sees the source's last destination value after
         * the flag is cleared. See n_Blt. */
        s->desc.dwFlags &= ~k->desc_flag;
    } else {
        DDCOLORKEY *to = desc_key(&s->desc, k);
        *to = *key;
        if (!(flags & DDCKEY_COLORSPACE))
            to->dwColorSpaceHighValue = to->dwColorSpaceLowValue;
        s->desc.dwFlags |= k->desc_flag;
    }
    sync_keys(s);
    if (key)
        native_color_key(s, flags, desc_key(&s->desc, k));
    TOUCH(s);                           /* 3D drivers convert keyed textures again */
    return DD_OK;
}

static HRESULT WINAPI s_GetColorKey(void *This, DWORD flags, DDCOLORKEY *key)
{
    S_METHOD();
    if (!key)
        return DDERR_INVALIDPARAMS;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    const struct key_kind *k = key_kind(flags);
    if (!k || (k->which == DDCKEY_SRCOVERLAY && !(s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY)))
        return DDERR_INVALIDPARAMS;
    if (!(s->desc.dwFlags & k->desc_flag))
        return DDERR_NOCOLORKEY;
    *key = *desc_key(&s->desc, k);
    return DD_OK;
}

/* the palette of the visible 8 bpp primary is the DAC */
static int on_screen(struct surface *s)
{
    struct surface *r = chain_root(s);
    return r->is_primary && !surf_is_lost(r) && disp.bpp == 8;
}

static HRESULT WINAPI s_SetPalette(void *This, IDirectDrawPalette *pi)
{
    S_METHOD();
    ALIVE(s);
    struct palette *p = pi ? pal_from(pi) : NULL;
    if (pi && !p)
        return DDERR_INVALIDPARAMS;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    if (!p && !s->pal)
        return DDERR_NOPALETTEATTACHED;
    if (s->desc.ddpfPixelFormat.dwRGBBitCount > 8 || (s->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC))
        return DDERR_INVALIDPIXELFORMAT;
    TRACE("surface %p SetPalette %p (was %p)\n", s, p, s->pal);
    if (p)
        pal_attach(p);
    struct palette *old = s->pal;
    s->pal = p;
    CHANGED();
    s->lcl.lpDDPalette = p ? &p->driver : NULL;
    if (old)
        pal_detach(old);
    if (p && on_screen(s))
        pal_to_dac(p, chain_root(s)->has_ramp ? &chain_root(s)->ramp : NULL);
    return DD_OK;
}

static HRESULT WINAPI s_GetPalette(void *This, IDirectDrawPalette **out)
{
    S_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    ALIVE(s);
    if (!s->pal)
        return DDERR_NOPALETTEATTACHED;
    IDirectDrawPalette_AddRef(&s->pal->iface);
    *out = &s->pal->iface;
    return DD_OK;
}

static HRESULT WINAPI s_SetClipper(void *This, IDirectDrawClipper *ci)
{
    S_METHOD();
    ALIVE(s);
    struct clipper *c = ci ? clip_from(ci) : NULL;
    if (ci && !c)
        return DDERR_INVALIDPARAMS;
    if (c)
        IDirectDrawClipper_AddRef(ci);
    if (s->clip)
        IDirectDrawClipper_Release(&s->clip->iface);
    s->clip = c;
    return DD_OK;
}

static HRESULT WINAPI s_GetClipper(void *This, IDirectDrawClipper **out)
{
    S_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (!s->clip)
        return DDERR_NOCLIPPERATTACHED;
    IDirectDrawClipper_AddRef(&s->clip->iface);
    *out = &s->clip->iface;
    return DD_OK;
}

/* ------------------------------------------------------- lost, restore */

static HRESULT WINAPI s_IsLost(void *This)
{
    S_METHOD();
    return surf_is_lost(s) ? DDERR_SURFACELOST : DD_OK;
}

static HRESULT WINAPI s_Restore(void *This)
{
    S_METHOD();
    ALIVE(s);
    struct surface *r = chain_root(s);
    if (!surf_is_lost(r))
        return DD_OK;
    CHANGED();
    /* SE refuses while Alt+Tab has taken exclusive mode away, before
     * the program is activated again (FSPROBE: DDERR_WRONGMODE, and the
     * lost surfaces stay lost for Flip and Lock) */
    if (r->dd && r->dd->away)
        return DDERR_WRONGMODE;
    if (r->is_primary && !fits_screen(r))
        return DDERR_WRONGMODE;
    /* SE restores a surface in video memory only in the display mode
     * it was made in: another size or depth gives DDERR_WRONGMODE,
     * whatever the surface's own format (VMPROBE, Cirrus; packed YUV
     * on the Rage Pro). */
    if ((r->in_vram || r->nonlocal) && (r->display_w != disp.w || r->display_h != disp.h || r->display_bpp != disp.bpp))
        return DDERR_WRONGMODE;
    /* the whole complex surface gets its memory back */
    if (r->is_primary) {
        if (r->hal_flip || r->native_mem)
            mem_release(r);
        r->in_vram = 0;
        r->vram_off = 0;
        r->bits = disp.fb;
        r->gbl.fpVidMem = (FLATPTR)r->bits;
        r->desc.lPitch = r->gbl.lPitch = disp.pitch;
        r->gen = mode_gen;
        r->lost = 0;
        set_format_flag(r);
        r->desc.ddsCaps.dwCaps &= ~(DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
        r->desc.ddsCaps.dwCaps |= r->primary_mem;
        caps_mem(r);
        if (r->chain) {
            for (struct surface *b = r->chain; b != r; b = b->chain) {
                mem_release(b);
                b->desc.lPitch = b->gbl.lPitch = disp.pitch;
                set_format_flag(b);
                b->lost = 0;
            }
            HRESULT hr = place_backs(r);
            if (FAILED(hr)) {
                r->lost = 1;
                for (struct surface *b = r->chain; b != r; b = b->chain) {
                    mem_release(b);
                    b->lost = 1;
                }
                return hr;
            }
        }
        if (!(r->primary_mem & DDSCAPS_SYSTEMMEMORY))
            native_primary(r);
        if (r->pal && disp.bpp == 8)
            pal_to_dac(r->pal, r->has_ramp ? &r->ramp : NULL);
        return DD_OK;
    }
    if (r->chain && (r->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY) && native_overlays())
        return place_native_chain(r);
    if (r->listed && (r->in_vram || r->nonlocal)) {
        struct surface *part[MAX_BACK + 1];
        int n = parts_of(r, part);
        for (int i = n - 1; i >= 0; i--) {
            mem_release(part[i]);
            set_format_flag(part[i]);
        }
        HRESULT hr = place_list(r, (r->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC) != 0);
        for (int i = 0; i < n && FAILED(hr); i++)
            part[i]->in_vram = part[i]->lost = 1;
        return FAILED(hr) ? DDERR_OUTOFMEMORY : DD_OK;
    }
    for (struct surface *c = r->dd->surfaces; c; c = c->next) {
        if (c != r && c->root != r)
            continue;
        if (c->in_vram || c->nonlocal) {
            mem_release(c);         /* without a mode change it still has some */
            set_format_flag(c);
            if (FAILED(mem_place(c, 1, 0)) &&
                ((c->desc.ddpfPixelFormat.dwFlags & DDPF_FOURCC) || FAILED(mem_place(c, 0, 0)))) {
                c->in_vram = 1;
                return DDERR_OUTOFMEMORY;
            }
            caps_mem(c);
        }
        c->lost = 0;
    }
    return DD_OK;
}

/* --------------------------------------------------- status and stubs */

static HRESULT WINAPI s_GetBltStatus(void *This, DWORD flags)
{
    S_METHOD();
    ALIVE(s);
    if (flags != DDGBS_CANBLT && flags != DDGBS_ISBLTDONE)
        return DDERR_INVALIDPARAMS;
    DDHAL_GETBLTSTATUSDATA d = { &dd_gbl, &s->lcl, flags, DD_OK, NULL };
    if (ddrv->surf.GetBltStatus)
        ddrv->surf.GetBltStatus((void *)&d);
    return d.ddRVal;
}

static HRESULT WINAPI s_GetFlipStatus(void *This, DWORD flags)
{
    S_METHOD();
    ALIVE(s);
    if (flags != DDGFS_CANFLIP && flags != DDGFS_ISFLIPDONE)
        return DDERR_INVALIDPARAMS;
    if (!(s->desc.ddsCaps.dwCaps & DDSCAPS_FLIP))
        return DDERR_INVALIDSURFACETYPE;
    DDHAL_GETFLIPSTATUSDATA d = { &dd_gbl, &s->lcl, flags, DD_OK, NULL };
    if (ddrv->surf.GetFlipStatus)
        ddrv->surf.GetFlipStatus(&d);
    return d.ddRVal;
}

static HRESULT WINAPI s_Initialize(void *This, void *dd, void *desc) { return DDERR_ALREADYINITIALIZED; }
static HRESULT WINAPI s_AddOverlayDirtyRect(void *This, RECT *r) { return DDERR_UNSUPPORTED; }
/* overlays (overlay.c); one shows at a time, so the Z order is trivial */
static int is_overlay(struct surface *s) { return (s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY) != 0; }

static HRESULT WINAPI s_EnumOverlayZOrders(void *This, DWORD f, void *ctx, void *cb)
{
    S_METHOD();
    ALIVE(s);
    if (!cb)
        return DDERR_INVALIDPARAMS;
    return is_overlay(s) || s->is_primary ? DD_OK : DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT WINAPI s_GetOverlayPosition(void *This, LONG *x, LONG *y)
{
    S_METHOD();
    ALIVE(s);
    return ovl_get_position(s, x, y);
}

static HRESULT WINAPI s_SetOverlayPosition(void *This, LONG x, LONG y)
{
    S_METHOD();
    ALIVE(s);
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    return ovl_set_position(s, x, y);
}

static HRESULT WINAPI s_UpdateOverlay(void *This, RECT *sr, void *d, RECT *dr, DWORD f, DDOVERLAYFX *fx)
{
    DD_LOCK();
    struct surface *s = surf_from(This, NULL), *ds = d ? surf_from(d, NULL) : NULL;
    ALIVE(s);
    if (d && (!ds || !ds->dd))
        return DDERR_INVALIDPARAMS;
    if (fx && fx->dwSize != sizeof *fx)
        return DDERR_INVALIDPARAMS;
    return ovl_update(s, sr, ds, dr, f, fx);
}

static HRESULT WINAPI s_UpdateOverlayDisplay(void *This, DWORD f)
{
    S_METHOD();
    ALIVE(s);
    if (!is_overlay(s))
        return DDERR_NOTAOVERLAYSURFACE;
    ovl_changed(s, 0);
    return DD_OK;
}

static HRESULT WINAPI s_UpdateOverlayZOrder(void *This, DWORD f, void *ref)
{
    S_METHOD();
    ALIVE(s);
    return is_overlay(s) ? DD_OK : DDERR_NOTAOVERLAYSURFACE;
}
static HRESULT WINAPI s_PageLock(void *This, DWORD f) { return DD_OK; }
static HRESULT WINAPI s_PageUnlock(void *This, DWORD f) { return DD_OK; }

static HRESULT WINAPI s_GetDDInterface(void *This, void **out)
{
    S_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    ALIVE(s);
    int v = s->version == 7 ? DD7 : s->version == 4 ? DD4 : s->version == 2 ? DD2 : DD1;
    s->dd->ref[v]++;
    *out = dd_iface(s->dd, v);
    return DD_OK;
}

/* ------------------------------------------------------- private data */

static void priv_drop(struct privdata *p)
{
    if (p->flags & DDSPD_IUNKNOWNPOINTER)
        IUnknown_Release(*(IUnknown **)p->data);
    HeapFree(GetProcessHeap(), 0, p);
}

static struct privdata *priv_find(struct surface *s, REFGUID tag, struct privdata ***link)
{
    for (struct privdata **p = &s->priv; *p; p = &(*p)->next)
        if (IsEqualGUID(&(*p)->tag, tag)) {
            if (link)
                *link = p;
            return *p;
        }
    return NULL;
}

static HRESULT WINAPI s_FreePrivateData(void *This, REFGUID tag)
{
    S_METHOD();
    struct privdata **link, *p = priv_find(s, tag, &link);
    if (!p)
        return DDERR_NOTFOUND;
    *link = p->next;
    priv_drop(p);
    return DD_OK;
}

static HRESULT WINAPI s_SetPrivateData(void *This, REFGUID tag, void *data, DWORD size, DWORD flags)
{
    S_METHOD();
    if (!tag || (!data && size))
        return DDERR_INVALIDPARAMS;
    if ((flags & DDSPD_IUNKNOWNPOINTER) && size != sizeof(IUnknown *))
        return DDERR_INVALIDPARAMS;
    s_FreePrivateData(This, tag);
    struct privdata *p = HeapAlloc(GetProcessHeap(), 0, sizeof *p + size);
    if (!p)
        return DDERR_OUTOFMEMORY;
    p->tag = *tag;
    p->flags = flags;
    p->size = size;
    p->data = p + 1;
    if (flags & DDSPD_IUNKNOWNPOINTER) {
        *(IUnknown **)p->data = (IUnknown *)data;
        IUnknown_AddRef((IUnknown *)data);
    } else
        memcpy(p->data, data, size);
    p->next = s->priv;
    s->priv = p;
    return DD_OK;
}

static HRESULT WINAPI s_GetPrivateData(void *This, REFGUID tag, void *buf, DWORD *size)
{
    S_METHOD();
    if (!tag || !size)
        return DDERR_INVALIDPARAMS;
    struct privdata *p = priv_find(s, tag, NULL);
    if (!p)
        return DDERR_NOTFOUND;
    if (!buf || *size < p->size) {
        *size = p->size;
        return DDERR_MOREDATA;
    }
    *size = p->size;
    if (p->flags & DDSPD_IUNKNOWNPOINTER) {
        *(IUnknown **)buf = *(IUnknown **)p->data;
        IUnknown_AddRef(*(IUnknown **)buf);
    } else
        memcpy(buf, p->data, p->size);
    return DD_OK;
}

static HRESULT WINAPI s_GetUniquenessValue(void *This, DWORD *v)
{
    S_METHOD();
    if (!v)
        return DDERR_INVALIDPARAMS;
    *v = s->uniq;
    return DD_OK;
}

static HRESULT WINAPI s_ChangeUniquenessValue(void *This)
{
    DD_LOCK();
    TOUCH(surf_from(This, NULL));
    return DD_OK;
}

/* Priority and LOD belong to managed textures; Windows 98 answers DDERR_INVALIDPARAMS for other surfaces */
#define MANAGED_VALUE(name, field)                                              \
static HRESULT WINAPI s_Set##name(void *This, DWORD v)                          \
{                                                                               \
    S_METHOD();                                                                 \
    if (!(s->desc.ddsCaps.dwCaps2 & DD_MANAGED))                                \
        return DDERR_INVALIDPARAMS;                                             \
    s->field = v;                                                               \
    CHANGED();                                                               \
    return DD_OK;                                                               \
}                                                                               \
static HRESULT WINAPI s_Get##name(void *This, DWORD *v)                         \
{                                                                               \
    S_METHOD();                                                                 \
    if (!v || !(s->desc.ddsCaps.dwCaps2 & DD_MANAGED))                          \
        return DDERR_INVALIDPARAMS;                                             \
    *v = s->field;                                                              \
    return DD_OK;                                                               \
}
MANAGED_VALUE(Priority, priority)
MANAGED_VALUE(LOD, lod)

/* ------------------------------------------------------- gamma control */

static struct surface *of_gamma(void *This) { return CONTAINING_RECORD(This, struct surface, gamma); }

static HRESULT WINAPI g_QueryInterface(void *This, REFIID riid, void **out)
{
    DD_LOCK();
    return s_QueryInterface(&of_gamma(This)->i7, riid, out);
}
static ULONG WINAPI g_AddRef(void *This)
{
    DD_LOCK();
    return (ULONG)++of_gamma(This)->gamma_ref;
}
static ULONG WINAPI g_Release(void *This)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    return release_any(s, &s->gamma_ref);
}

/* Keep the application's full request on the primary. The driver
 * may discard the low bits when programming the screen. */
static BOOL gamma_apply(struct surface *s, DDGAMMARAMP *r)
{
    if (!s->dd->hwnd)
        return FALSE;
    if (!gamma_owner && !dd_screen_gamma(FALSE, &desktop_ramp))
        return FALSE;
    if (!dd_screen_gamma(TRUE, r))
        return FALSE;
    gamma_owner = s;
    return TRUE;
}

void gamma_suspend(struct ddraw *dd)
{
    if (gamma_owner && gamma_owner->dd == dd) {
        gamma_owner = NULL;
        dd_screen_gamma(TRUE, &desktop_ramp);
    }
}

/* A mode change ends the override without writing either ramp. The
 * driver keeps its own state and the next SetGammaRamp saves whatever
 * is on the new screen then. Restore preserves the primary's copy. */
void gamma_mode_changed(void)
{
    gamma_owner = NULL;
}

/* The game gets its colours back on activation before it calls Restore. */
void gamma_resume(struct ddraw *dd)
{
    if (excl_owner != dd || dd->away || gamma_owner || !driver_desktop)
        return;
    for (struct surface *s = dd->surfaces; s; s = s->next)
        if (s->is_primary && s->has_ramp && fits_screen(s)) {
            gamma_apply(s, &s->ramp);
            return;
        }
}

/* Entering exclusive mode and Alt+Tab away from it lose the primary and
 * every surface in video memory, nonlocal too, also when the display mode stays (SE,
 * SCRPROBE and LOSTPROBE). The memory is free from then on (VMPROBE /L):
 * bits only says where the picture was. */
static void lose(struct surface *s)
{
    BYTE *bits = s->bits;
    if ((!s->in_vram && !s->nonlocal) || s->lost)
        return;
    mem_release(s);
    s->bits = bits;
    s->gbl.fpVidMem = (FLATPTR)bits;
    s->in_vram = s->lost = 1;
}

void surf_lose_vram(struct ddraw *dd)
{
    d3d_sync(NULL);
    for (struct surface *s = dd->surfaces; s; s = s->next) {
        if (!chain_root(s)->is_primary) {
            if (!s->root) {             /* the levels before the root that holds their memory */
                struct surface *part[MAX_BACK + 1];
                for (int i = parts_of(s, part) - 1; i >= 0; i--)
                    lose(part[i]);
            }
            continue;
        }
        /* Give GDI its page first. */
        if (s->hal_flip) {
            surf_gdi_page(s);
            for (struct surface *b = s->chain; b != s; b = b->chain)
                mem_release(b);
            mem_release(s);
            s->hal_flip = 0;
        }
        s->lost = 1;
    }
}

/* QueryInterface succeeds even where the methods fail. A mode without
 * driver support takes precedence over a lost primary on Windows 98.
 * The built-in desktop applies a ramp only through the 8-bit palette;
 * at higher depths it fails like a driver without gamma support. */
static HRESULT gamma_status(struct surface *s)
{
    if (!s->is_primary || (driver_desktop ? !dd_screen_gamma(FALSE, NULL) : disp.bpp > 8))
        return DDERR_INVALIDPARAMS;
    return surf_is_lost(s) ? DDERR_SURFACELOST : DD_OK;
}

static HRESULT WINAPI g_GetGammaRamp(void *This, DWORD flags, DDGAMMARAMP *r)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    if (!r)
        return DDERR_INVALIDPARAMS;
    HRESULT hr = gamma_status(s);
    if (FAILED(hr))
        return hr;
    if (s->has_ramp)
        *r = s->ramp;
    else if (driver_desktop)
        return dd_screen_gamma(FALSE, r) ? DD_OK : DDERR_INVALIDPARAMS;
    else
        for (int i = 0; i < 256; i++)
            r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 0x101);
    return DD_OK;
}

static HRESULT WINAPI g_SetGammaRamp(void *This, DWORD flags, DDGAMMARAMP *r)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    HRESULT hr = gamma_status(s);
    if (FAILED(hr))
        return hr;
    if (r) {
        if (driver_desktop && s->dd == excl_owner && !s->dd->away && !gamma_apply(s, r))
            return DDERR_INVALIDPARAMS;
        s->ramp = *r;
        s->has_ramp = 1;
    } else {
        if (gamma_owner == s)
            gamma_suspend(s->dd);
        s->has_ramp = 0;
    }
    if (!driver_desktop && s->pal && on_screen(s))
        pal_to_dac(s->pal, s->has_ramp ? &s->ramp : NULL);
    return DD_OK;
}

static const void *const gamma_vt[] = { g_QueryInterface, g_AddRef, g_Release, g_GetGammaRamp, g_SetGammaRamp };

/* -------------------------------------------------------------- vtables */

#define S_COMMON s_QueryInterface, s_AddRef, s_Release, s_AddAttachedSurface, s_AddOverlayDirtyRect, s_Blt, \
    s_BltBatch, s_BltFast, s_DeleteAttachedSurface, s_EnumAttachedSurfaces, s_EnumOverlayZOrders, s_Flip, \
    s_GetAttachedSurface, s_GetBltStatus, s_GetCaps, s_GetClipper, s_GetColorKey, s_GetDC, s_GetFlipStatus, \
    s_GetOverlayPosition, s_GetPalette, s_GetPixelFormat, s_GetSurfaceDesc, s_Initialize, s_IsLost, s_Lock, \
    s_ReleaseDC, s_Restore, s_SetClipper, s_SetColorKey, s_SetOverlayPosition, s_SetPalette, s_Unlock, \
    s_UpdateOverlay, s_UpdateOverlayDisplay, s_UpdateOverlayZOrder
static const void *const svt1[] = { S_COMMON };
static const void *const svt2[] = { S_COMMON, s_GetDDInterface, s_PageLock, s_PageUnlock };
static const void *const svt3[] = { S_COMMON, s_GetDDInterface, s_PageLock, s_PageUnlock, s_SetSurfaceDesc };
static const void *const svt4[] = { S_COMMON, s_GetDDInterface, s_PageLock, s_PageUnlock, s_SetSurfaceDesc,
                                    s_SetPrivateData, s_GetPrivateData, s_FreePrivateData,
                                    s_GetUniquenessValue, s_ChangeUniquenessValue };
static const void *const svt7[] = { S_COMMON, s_GetDDInterface, s_PageLock, s_PageUnlock, s_SetSurfaceDesc,
                                    s_SetPrivateData, s_GetPrivateData, s_FreePrivateData,
                                    s_GetUniquenessValue, s_ChangeUniquenessValue,
                                    s_SetPriority, s_GetPriority, s_SetLOD, s_GetLOD };
static const void *const *vts[SF_NIF] = { svt1, svt2, svt3, svt4, svt7 };
