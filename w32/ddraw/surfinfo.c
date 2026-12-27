/* DDRAW.DLL for win98rw: the small surface methods: descriptions, colour
 * keys, palette and clipper, status, overlay calls, private data, priority.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "surf.h"

/* ------------------------------------------------------- descriptions */

HRESULT WINAPI s_GetCaps(void *This, void *caps)
{
    S_READER();
    if (!caps)
        return DDERR_INVALIDPARAMS;
    if (slot_desc2(slot))
        *(DDSCAPS2 *)caps = s->desc.ddsCaps;
    else
        ((DDSCAPS *)caps)->dwCaps = s->desc.ddsCaps.dwCaps;
    return DD_OK;
}

HRESULT WINAPI s_GetPixelFormat(void *This, DDPIXELFORMAT *pf)
{
    S_READER();
    if (!pf)
        return DDERR_INVALIDPARAMS;
    *pf = s->desc.ddpfPixelFormat;
    if (s->fourcc_tex)
        pf->dwYUVBitCount = s->fourcc_bits;
    return DD_OK;
}

HRESULT WINAPI s_SetSurfaceDesc(void *This, void *desc, DWORD flags)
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

/* --------------------------------------------------------- colour keys */

/* For a copy, pass the memory caps common to both surfaces. Only
 * video-to-video copies can use the hosted driver's comparisons. */
DWORD blt_key_caps(DWORD caps)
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
static DDCOLORKEY *desc_key(DDSURFACEDESC2 *d, const struct key_kind *k) { return (void *)((BYTE *)d + k->desc); }

#define KEY(NAME, field) { DDCKEY_##NAME, DDSD_CK##NAME, DDRAWISURF_HASCKEY##NAME, DDCKEYCAPS_##NAME, \
        DDCKEYCAPS_##NAME##CLRSPACE, offsetof(DDSURFACEDESC2, field), offsetof(DDRAWI_DDRAWSURFACE_LCL, field) }
static const struct key_kind key_kinds[] = {
    KEY(SRCBLT, ddckCKSrcBlt), KEY(DESTBLT, ddckCKDestBlt),
    KEY(SRCOVERLAY, ddckCKSrcOverlay), KEY(DESTOVERLAY, ddckCKDestOverlay),
};
#undef KEY
#define KEYS_END (key_kinds + sizeof key_kinds / sizeof *key_kinds)

static int accepts_key(DWORD caps, const struct key_kind *k, int range)
{
    /* Stored overlay keys use the display driver's comparison, even
     * when a software Blt would accept a wider range of colours. */
    DWORD keys = !(k->desc_flag & OVERLAY_KEYS) ? blt_key_caps(caps) :
                 dd_creation == DDCREATE_EMULATIONONLY ? 0 : ddrv->caps.dwCKeyCaps;
    return (keys & (range ? k->range : k->one)) != 0;
}

/* those of the keys in which (DDSD_CK*) that d brings are accepted */
int accepts_keys(DWORD caps, DDSURFACEDESC2 *d, DWORD which)
{
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++)
        if ((d->dwFlags & which & k->desc_flag) && !accepts_key(caps, k, key_range(desc_key(d, k))))
            return 0;
    return 1;
}

/* Check the memory after placement. Removing a key needs no hardware
 * comparison, but still requires an overlay or the primary chain. */
HRESULT overlay_key_surface(DWORD caps, int remove)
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
static void sync_key(struct surface *s, const struct key_kind *k)
{
    if (s->desc.dwFlags & k->desc_flag)
        s->lcl.dwFlags |= k->lcl_flag;
    else
        s->lcl.dwFlags &= ~k->lcl_flag;
    *(DDCOLORKEY *)((BYTE *)&s->lcl + k->lcl) = *desc_key(&s->desc, k);
}

/* the keys that a new surface was described with; no other flags yet */
void take_keys(struct surface *s, DDSURFACEDESC2 *d)
{
    s->desc.dwFlags = d->dwFlags & (BLT_KEYS | OVERLAY_KEYS);
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++) {
        if (d->dwFlags & k->desc_flag)
            *desc_key(&s->desc, k) = *desc_key(d, k);
        sync_key(s, k);
    }
}

static const struct key_kind *key_kind(DWORD which)
{
    for (const struct key_kind *k = key_kinds; k < KEYS_END; k++)
        if (k->which == which)
            return k;
    return NULL;
}

HRESULT WINAPI s_SetColorKey(void *This, DWORD flags, DDCOLORKEY *key)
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
    sync_key(s, k);
    if (key)
        native_color_key(s, flags, desc_key(&s->desc, k));
    TOUCH(s);                           /* 3D drivers convert keyed textures again */
    CHANGED();
    return DD_OK;
}

HRESULT WINAPI s_GetColorKey(void *This, DWORD flags, DDCOLORKEY *key)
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
int on_screen(struct surface *s)
{
    struct surface *r = chain_root(s);
    return r->is_primary && !surf_is_lost(r) && disp.bpp == 8;
}

HRESULT WINAPI s_SetPalette(void *This, IDirectDrawPalette *pi)
{
    S_METHOD();
    ALIVE(s);
    struct palette *p = pi ? pal_from(pi) : NULL;
    if (pi && !p)
        return DDERR_INVALIDPARAMS;
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    /* the top level has it for all, says the DirectX 7 interface alone
     * (DDRULES, palettes) */
    if (slot == SF7 && (s->desc.ddsCaps.dwCaps2 & DDSCAPS2_MIPMAPSUBLEVEL))
        return DDERR_NOTONMIPMAPSUBLEVEL;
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

HRESULT WINAPI s_GetPalette(void *This, IDirectDrawPalette **out)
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

HRESULT WINAPI s_SetClipper(void *This, IDirectDrawClipper *ci)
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

HRESULT WINAPI s_GetClipper(void *This, IDirectDrawClipper **out)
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

/* --------------------------------------------------- status and stubs */

HRESULT WINAPI s_GetBltStatus(void *This, DWORD flags)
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

HRESULT WINAPI s_GetFlipStatus(void *This, DWORD flags)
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

HRESULT WINAPI s_Initialize(void *This, void *dd, void *desc) { return DDERR_ALREADYINITIALIZED; }
HRESULT WINAPI s_AddOverlayDirtyRect(void *This, RECT *r) { return DDERR_UNSUPPORTED; }
/* overlays (overlay.c); one shows at a time, so the Z order is trivial */
static int is_overlay(struct surface *s) { return (s->desc.ddsCaps.dwCaps & DDSCAPS_OVERLAY) != 0; }

HRESULT WINAPI s_EnumOverlayZOrders(void *This, DWORD f, void *ctx, void *cb)
{
    S_METHOD();
    ALIVE(s);
    if (!cb)
        return DDERR_INVALIDPARAMS;
    return is_overlay(s) || s->is_primary ? DD_OK : DDERR_NOTAOVERLAYSURFACE;
}

HRESULT WINAPI s_GetOverlayPosition(void *This, LONG *x, LONG *y)
{
    S_METHOD();
    ALIVE(s);
    return ovl_get_position(s, x, y);
}

HRESULT WINAPI s_SetOverlayPosition(void *This, LONG x, LONG y)
{
    S_METHOD();
    ALIVE(s);
    if (surf_is_lost(s))
        return DDERR_SURFACELOST;
    return ovl_set_position(s, x, y);
}

HRESULT WINAPI s_UpdateOverlay(void *This, RECT *sr, void *d, RECT *dr, DWORD f, DDOVERLAYFX *fx)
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

HRESULT WINAPI s_UpdateOverlayDisplay(void *This, DWORD f)
{
    S_METHOD();
    ALIVE(s);
    if (!is_overlay(s))
        return DDERR_NOTAOVERLAYSURFACE;
    ovl_changed(s, 0);
    return DD_OK;
}

HRESULT WINAPI s_UpdateOverlayZOrder(void *This, DWORD f, void *ref)
{
    S_METHOD();
    ALIVE(s);
    return is_overlay(s) ? DD_OK : DDERR_NOTAOVERLAYSURFACE;
}
HRESULT WINAPI s_PageLock(void *This, DWORD f) { return DD_OK; }
HRESULT WINAPI s_PageUnlock(void *This, DWORD f) { return DD_OK; }

HRESULT WINAPI s_GetDDInterface(void *This, void **out)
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

void priv_drop(struct privdata *p)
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

HRESULT WINAPI s_FreePrivateData(void *This, REFGUID tag)
{
    S_METHOD();
    struct privdata **link, *p = priv_find(s, tag, &link);
    if (!p)
        return DDERR_NOTFOUND;
    *link = p->next;
    priv_drop(p);
    return DD_OK;
}

HRESULT WINAPI s_SetPrivateData(void *This, REFGUID tag, void *data, DWORD size, DWORD flags)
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

HRESULT WINAPI s_GetPrivateData(void *This, REFGUID tag, void *buf, DWORD *size)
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

HRESULT WINAPI s_GetUniquenessValue(void *This, DWORD *v)
{
    S_METHOD();
    if (!v)
        return DDERR_INVALIDPARAMS;
    *v = s->uniq;
    return DD_OK;
}

HRESULT WINAPI s_ChangeUniquenessValue(void *This)
{
    DD_LOCK();
    TOUCH(surf_from(This, NULL));
    return DD_OK;
}

/* Priority and LOD belong to managed textures; Windows 98 answers DDERR_INVALIDPARAMS for other surfaces */
#define MANAGED_VALUE(name, field)                                              \
HRESULT WINAPI s_Set##name(void *This, DWORD v)                          \
{                                                                               \
    S_METHOD();                                                                 \
    if (!(s->desc.ddsCaps.dwCaps2 & DD_MANAGED))                                \
        return DDERR_INVALIDPARAMS;                                             \
    s->field = v;                                                               \
    CHANGED();                                                               \
    return DD_OK;                                                               \
}                                                                               \
HRESULT WINAPI s_Get##name(void *This, DWORD *v)                         \
{                                                                               \
    S_METHOD();                                                                 \
    if (!v || !(s->desc.ddsCaps.dwCaps2 & DD_MANAGED))                          \
        return DDERR_INVALIDPARAMS;                                             \
    *v = s->field;                                                              \
    return DD_OK;                                                               \
}
MANAGED_VALUE(Priority, priority)
MANAGED_VALUE(LOD, lod)
