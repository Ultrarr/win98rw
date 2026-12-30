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
#include "surf.h"


int surf_slot_of_ddver(int ver) { return ver == 7 ? SF7 : ver == 4 ? SF4 : SF1; }

__attribute__((optimize("O2"))) struct surface *surf_from(void *iface, int *slot)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    static const size_t off[SF_NIF] = {
        offsetof(struct surface, i1), offsetof(struct surface, i2), offsetof(struct surface, i3),
        offsetof(struct surface, i4), offsetof(struct surface, i7) };
    for (int i = SF_NIF - 1; i >= 0; i--)       /* Direct3D 7 calls the most */
        if (vt == surf_vts[i]) {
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

int surf_is_lost(struct surface *s) { return surf_lost(s); }

struct surface *surf_primary(void)
{
    for (struct ddraw *d = all_dd; d; d = d->next)
        for (struct surface *s = d->surfaces; s; s = s->next)
            if (s->is_primary && !surf_is_lost(s))
                return s;
    return NULL;
}

/* ------------------------------------------------------------- memory */

/* Out of a rectangular heap: the pitch is the surface's own again. */
void own_pitch(struct surface *s)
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
void client_bits(struct surface *s, void *bits)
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

void caps_mem(struct surface *s)
{
    const DWORD mem = DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_NONLOCALVIDMEM;
    DWORD *c = &s->desc.ddsCaps.dwCaps;
    if (s->nonlocal) {
        *c = (*c & ~mem) | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
        s->lcl.ddsCaps.dwCaps = *c;
        return;
    }
    /* The page at the start of the frame buffer has in_vram 0. After a Flip
     * it is the back buffer's, and the chip has to go on drawing there. */
    int screen = (s->is_primary || gdi_page(s)) && dd_creation != DDCREATE_EMULATIONONLY && !(*c & DDSCAPS_SYSTEMMEMORY);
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
    s->i1.lpVtbl = (void *)surf_vts[SF1];
    s->i2.lpVtbl = (void *)surf_vts[SF2];
    s->i3.lpVtbl = (void *)surf_vts[SF3];
    s->i4.lpVtbl = (void *)surf_vts[SF4];
    s->i7.lpVtbl = (void *)surf_vts[SF7];
    s->gamma.lpVtbl = (void *)gamma_vt;
    s->dd = dd;
    s->version = ver;
    s->display_bpp = disp.bpp;
    s->display_w = disp.w;
    s->display_h = disp.h;
    s->lcl.lpGbl = &s->gbl;
    DDRAWI_DDRAWSURFACE_INT *const seen[] = { &s->i1_int, &s->i2_int, &s->i3_int, &s->i4_int, &s->i7_int, &s->att_int };
    for (int i = 0; i < 6; i++) {
        seen[i]->lpLcl = &s->lcl;
        seen[i]->dwIntRefCnt = 1;
    }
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

void set_geometry(struct surface *s, DWORD w, DWORD h, const DDPIXELFORMAT *pf, LONG pitch)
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
int format_ok(DDPIXELFORMAT *f, DWORD caps)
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

/* Cube maps (DDRULES, cubes): IDirectDraw7 only, named by CUBEMAP and at
 * least one face. */
static HRESULT cube_allowed(int ver, const DDSURFACEDESC2 *d)
{
    DWORD caps = d->ddsCaps.dwCaps, faces = d->ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP_ALLFACES;
    if (!(d->ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP))
        return faces && ver == 7 ? DDERR_INVALIDCAPS : DD_OK;
    if (ver != 7 || !faces)
        return DDERR_INVALIDPARAMS;
    if (!(caps & DDSCAPS_COMPLEX))
        return caps & DDSCAPS_TEXTURE ? DDERR_DDSCAPSCOMPLEXREQUIRED : DDERR_INVALIDPARAMS;
    if (!(caps & DDSCAPS_TEXTURE))
        return DDERR_INVALIDCAPS;
    if ((d->dwFlags & DDSD_WIDTH) && (d->dwFlags & DDSD_HEIGHT) &&
        (d->dwWidth != d->dwHeight || (d->dwWidth & (d->dwWidth - 1))))
        return DDERR_INVALIDPARAMS;
    /* no driver of ours or of the video cards is asked for one yet, and
     * the software renderer has none */
    return (caps & DDSCAPS_VIDEOMEMORY) || dd_creation == DDCREATE_HARDWAREONLY ? DDERR_UNSUPPORTED : DD_OK;
}

/* Requests that Windows 98 SE refuses with every driver, before it asks
 * about the width (docs/directx/ddraw.md, "What no driver changes"). */
static HRESULT kind_allowed(const DDSURFACEDESC2 *d, int texture8)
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
    if (!texture8 && (caps & DDSCAPS_MIPMAP) && (d->dwFlags & DDSD_WIDTH) && (d->dwFlags & DDSD_HEIGHT) &&
        ((d->dwWidth & (d->dwWidth - 1)) || (d->dwHeight & (d->dwHeight - 1))))
        return DDERR_INVALIDPARAMS;
    /* the top level of a DXTn texture has whole blocks */
    if ((caps & DDSCAPS_TEXTURE) && (d->dwFlags & DDSD_PIXELFORMAT) && dxt_kind(&d->ddpfPixelFormat) &&
        ((d->dwFlags & DDSD_WIDTH ? d->dwWidth & 3 : 0) || (d->dwFlags & DDSD_HEIGHT ? d->dwHeight & 3 : 0)))
        return DDERR_INVALIDPARAMS;
    return DD_OK;
}

/* The caps that name a place in a flipping chain, for a request without
 * one (docs/directx/ddraw.md, "What no driver changes"). ATI's OpenGL
 * driver makes the back buffer of a full-screen window this way. */
static HRESULT role_allowed(int ver, const DDSURFACEDESC2 *d)
{
    DWORD caps = d->ddsCaps.dwCaps, role = caps & (DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER);
    if ((caps & (DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_MIPMAP)) == DDSCAPS_COMPLEX &&
        !(d->ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP))
        return DDERR_INVALIDCAPS;
    if ((caps & DDSCAPS_VISIBLE) || ((caps & DDSCAPS_PRIMARYSURFACE) && (caps & DDSCAPS_OFFSCREENPLAIN)))
        return DDERR_INVALIDCAPS;
    if ((role && ver != 1) || role == (DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER))
        return DDERR_INVALIDCAPS;
    const DWORD not_back = DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_OVERLAY | DDSCAPS_PALETTE |
                           DDSCAPS_ZBUFFER | DDSCAPS_FLIP;
    return (caps & DDSCAPS_BACKBUFFER) && (caps & not_back) ? DDERR_INVALIDCAPS : DD_OK;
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

/* A level of a texture (left is the number of levels from it down) or a
 * face of a cube map: its size and its memory. */
enum { ANY_MEMORY, PREFER_VIDEO, WANT_VIDEO, NO_MEMORY };
static HRESULT level_memory(struct surface *s, DWORD w, DWORD h, int left, int where)
{
    if (s->desc.ddsCaps.dwCaps & DDSCAPS_MIPMAP) {
        s->desc.dwFlags |= DDSD_MIPMAPCOUNT;
        s->desc.dwMipMapCount = (DWORD)left;
        s->more.dwMipMapCount = (DWORD)left;
    }
    s->fourcc_bits = s->root->fourcc_bits;
    set_geometry(s, w, h, &s->root->desc.ddpfPixelFormat, 0);
    if (where == NO_MEMORY)             /* the whole list gets it later */
        return DD_OK;
    HRESULT hr = mem_place(s, where == WANT_VIDEO, where == PREFER_VIDEO);
    if (SUCCEEDED(hr))
        caps_mem(s);
    return hr;
}

/* The mipmap levels under top, each attached to the one above. */
static HRESULT add_levels(struct surface *top, int nmip, int where)
{
    struct surface *root = chain_root(top), *prev = top;
    for (int i = 1; i < nmip; i++) {
        DWORD w = top->desc.dwWidth >> i, h = top->desc.dwHeight >> i;
        struct surface *m = add_part(root, prev);
        if (!m)
            return DDERR_OUTOFMEMORY;
        m->desc.ddsCaps.dwCaps2 = top->desc.ddsCaps.dwCaps2 | DDSCAPS2_MIPMAPSUBLEVEL;
        HRESULT hr = level_memory(m, w ? w : 1, h ? h : 1, nmip - i, where);
        if (FAILED(hr))
            return hr;
        prev = m;
    }
    return DD_OK;
}

HRESULT surf_create(struct ddraw *dd, int ver, const DDSURFACEDESC2 *in, struct surface **out, int texture8)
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
    HRESULT role = cube_allowed(ver, &d);
    if (SUCCEEDED(role))
        role = role_allowed(ver, &d);
    if (FAILED(role))
        return role;
    /* the root of a cube map is its first face */
    DWORD faces = d.ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP ? d.ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP_ALLFACES : 0;
    faces &= faces - 1;
    d.ddsCaps.dwCaps2 &= ~faces;
    if (!(caps & DDSCAPS_PRIMARYSURFACE)) {
        HRESULT hr = kind_allowed(&d, texture8);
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
                         !soft_hal() && !(d.ddsCaps.dwCaps2 & (DD_MANAGED | DDSCAPS2_CUBEMAP)) &&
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
    take_keys(root, &d);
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

    /* The other faces of a cube map hang on the root before its own
     * levels, the last one first (DDRULES, cubes). */
    int memory = listed ? NO_MEMORY : (caps & DDSCAPS_VIDEOMEMORY) ? WANT_VIDEO :
                 prefer && !root->sysmem ? PREFER_VIDEO : ANY_MEMORY;
    hr = DD_OK;
    for (DWORD face = DDSCAPS2_CUBEMAP_NEGATIVEZ; faces && SUCCEEDED(hr); face >>= 1) {
        if (!(faces & face))
            continue;
        faces &= ~face;
        struct surface *f = add_part(root, root);
        if (!f) {
            hr = DDERR_OUTOFMEMORY;
            break;
        }
        f->desc.ddsCaps.dwCaps2 = (f->desc.ddsCaps.dwCaps2 & ~DDSCAPS2_CUBEMAP_ALLFACES) | face;
        hr = level_memory(f, w, h, nmip, memory);
        if (SUCCEEDED(hr))
            hr = add_levels(f, nmip, memory);
    }
    if (SUCCEEDED(hr))
        hr = add_levels(root, nmip, memory);
    if (FAILED(hr)) {
        surf_destroy(root);
        return hr;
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

static void surf_free_parts(struct surface *s)
{
    gamma_forget(s);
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

HRESULT WINAPI s_QueryInterface(void *This, REFIID riid, void **out)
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

ULONG release_any(struct surface *s, LONG *ref)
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
    /* of dwCaps2 only the cube map faces and the levels under the first
     * pick a surface (DDRULES, cubes), and only through
     * the DirectX 7 interface: DirectX 6 programs pass whatever is on
     * their stack there (3DMark99 Max) */
    DWORD c = ((DDSCAPS *)caps)->dwCaps;
    DWORD c2 = slot == SF7 ? ((DDSCAPS2 *)caps)->dwCaps2 & (DDSCAPS2_CUBEMAP_ALLFACES | DDSCAPS2_MIPMAPSUBLEVEL) : 0;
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

/* ------------------------------------------------------- lost, restore */

static HRESULT WINAPI s_IsLost(void *This)
{
    S_READER();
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
const void *const *const surf_vts[SF_NIF] = { svt1, svt2, svt3, svt4, svt7 };
