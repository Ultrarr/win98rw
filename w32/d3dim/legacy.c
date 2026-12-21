/* Execute-buffer Direct3D HAL (before DrawPrimitives2).
 * Public DDK d3dhal.h ABI, including the records only forward declared
 * by MinGW. The driver receives surface interfaces, not DX7 LCLs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

struct _D3DHAL_RENDERSTATEDATA {
    ULONG_PTR dwhContext;
    DWORD dwOffset, dwCount;
    LPDIRECTDRAWSURFACE lpExeBuf;
    HRESULT ddrval;
};
struct _D3DHAL_RENDERPRIMITIVEDATA {
    ULONG_PTR dwhContext;
    DWORD dwOffset, dwStatus;
    LPDIRECTDRAWSURFACE lpExeBuf;
    DWORD dwTLOffset;
    LPDIRECTDRAWSURFACE lpTLBuf;
    D3DINSTRUCTION diInstruction;
    HRESULT ddrval;
};

struct _D3DHAL_TEXTURECREATEDATA {
    ULONG_PTR dwhContext;
    LPDIRECTDRAWSURFACE lpDDS;
    DWORD dwHandle;
    HRESULT ddrval;
};
struct _D3DHAL_TEXTUREDESTROYDATA {
    ULONG_PTR dwhContext;
    DWORD dwHandle;
    HRESULT ddrval;
};

struct texture_binding {
    DDRAWI_DDRAWSURFACE_INT surface;
    DWORD handle;
    struct texture_binding *next;
};

static struct legacy_context *contexts;

struct legacy_context {
    struct legacy_context *next;
    struct texture_binding *textures;
    D3DTLVERTEX *vertices;
    DWORD capacity;
    DWORD state[64];
    BYTE valid[64];
    DWORD batches;
    ULONG_PTR ctx;
    D3DHAL_CALLBACKS cb;
    DDRAWI_DDRAWSURFACE_INT rt, zb;
    D3DHAL_GLOBALDRIVERDATA info;
};

static struct d3d_driver hw;

static int tables(LPDDRAWI_DIRECTDRAW_GBL *dd, D3DHAL_GLOBALDRIVERDATA *g, D3DHAL_CALLBACKS *cb)
{
    const DDHALINFO *h = dd_driver3d ? dd_driver3d(dd) : NULL;
    HANDLE self = GetCurrentProcess();
    if (!h || !ReadProcessMemory(self, (void *)h->lpD3DGlobalDriverData, g, sizeof *g, NULL) ||
        !ReadProcessMemory(self, (void *)h->lpD3DHALCallbacks, cb, sizeof *cb, NULL))
        return 0;
    TRACE("HAL caps %x render %x Z %x formats %u callbacks %p %p %p\n", g->hwCaps.dwDevCaps,
          g->hwCaps.dwDeviceRenderBitDepth, g->hwCaps.dwDeviceZBufferBitDepth,
          g->dwNumTextureFormats, cb->ContextCreate, cb->RenderState, cb->RenderPrimitive);
    return g->dwSize >= sizeof *g && g->hwCaps.dwSize == sizeof g->hwCaps &&
           cb->dwSize >= sizeof *cb && cb->ContextCreate && cb->ContextDestroy &&
           cb->RenderState && cb->RenderPrimitive;
}

const struct d3d_driver *legacy_driver(void)
{
    LPDDRAWI_DIRECTDRAW_GBL dd;
    D3DHAL_GLOBALDRIVERDATA g;
    D3DHAL_CALLBACKS cb;
    if (!tables(&dd, &g, &cb))
        return NULL;
    const DDHALINFO *h = dd_driver3d(&dd);
    if (!h)
        return NULL;
    D3DHAL_D3DEXTENDEDCAPS ext = {0};
    if ((h->dwFlags & DDHALINFO_GETDRIVERINFOSET) && h->GetDriverInfo) {
        DDHAL_GETDRIVERINFODATA q = {0};
        q.dwSize = sizeof q;
        q.guidInfo = GUID_D3DExtendedCaps;
        q.dwExpectedSize = sizeof ext;
        q.lpvData = &ext;
        q.dwContext = dd->dwReserved3;
        if (h->GetDriverInfo(&q) != DDHAL_DRIVER_HANDLED || FAILED(q.ddRVal) || q.dwActualSize < 36)
            memset(&ext, 0, sizeof ext);
    }
    hw.name = "Direct3D HAL";
    hw.desc = "Direct3D hardware acceleration";
    hw.guid = &IID_IDirect3DHALDevice;
    hw.color_model = g.hwCaps.dcmColorModel;
    hw.max_vertex_count = g.hwCaps.dwMaxVertexCount ? g.hwCaps.dwMaxVertexCount : 65535;
    D3DDEVICEDESC7 *c = &hw.caps;
    c->deviceGUID = *hw.guid;
    c->dwDevCaps = g.hwCaps.dwDevCaps | D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_DRAWPRIMTLVERTEX;
    c->dpcLineCaps = g.hwCaps.dpcLineCaps;
    c->dpcTriCaps = g.hwCaps.dpcTriCaps;
    c->dwDeviceRenderBitDepth = g.hwCaps.dwDeviceRenderBitDepth & (DDBD_16 | DDBD_32);
    c->dwDeviceZBufferBitDepth = g.hwCaps.dwDeviceZBufferBitDepth & DDBD_16;
    c->dwMinTextureWidth = ext.dwMinTextureWidth;
    c->dwMinTextureHeight = ext.dwMinTextureHeight;
    c->dwMaxTextureWidth = ext.dwMaxTextureWidth;
    c->dwMaxTextureHeight = ext.dwMaxTextureHeight;
    c->wMaxTextureBlendStages = c->wMaxSimultaneousTextures = 1;
    c->dwTextureOpCaps = D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_SELECTARG2 | D3DTEXOPCAPS_MODULATE;
    return &hw;
}

static LPDIRECTDRAWSURFACE surface(DDRAWI_DDRAWSURFACE_INT *i, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    i->lpLcl = l;
    i->dwIntRefCnt = 1;
    return (LPDIRECTDRAWSURFACE)i;
}

static HRESULT result(DWORD rc, HRESULT hr)
{
    return FAILED(hr) ? hr : rc == DDHAL_DRIVER_HANDLED ? DD_OK : DDERR_UNSUPPORTED;
}

HRESULT legacy_create(struct device *d)
{
    D3DHAL_CONTEXTCREATEDATA cc = {0};
    struct legacy_context *l = mem_alloc(sizeof *l);
    if (!l)
        return DDERR_OUTOFMEMORY;
    DWORD bits = d->rt->lpGbl->ddpfSurface.dwRGBBitCount;
    DWORD depth = bits == 16 ? DDBD_16 : bits == 32 ? DDBD_32 : 0;
    if (!tables(&cc.lpDDGbl, &l->info, &l->cb) || !(l->info.hwCaps.dwDeviceRenderBitDepth & depth) ||
        !(d->rt->ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM) ||
        (d->zb && (!(d->zb->ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM) ||
                   d->zb->lpGbl->ddpfSurface.dwZBufferBitDepth != 16 ||
                   !(l->info.hwCaps.dwDeviceZBufferBitDepth & DDBD_16)))) {
        mem_free(l);
        return DDERR_INVALIDCAPS;
    }
    cc.lpDDS = surface(&l->rt, d->rt);
    if (d->zb)
        cc.lpDDSZ = surface(&l->zb, d->zb);
    cc.dwPID = GetCurrentProcessId();
    TRACE("HAL ContextCreate rt %x pitch %d caps %x z %p\n", d->rt->lpGbl->fpVidMem,
          d->rt->lpGbl->lPitch, d->rt->ddsCaps.dwCaps, cc.lpDDSZ);
    DWORD rc = l->cb.ContextCreate(&cc);
    TRACE("HAL ContextCreate rc %x hr %x ctx %x\n", rc, cc.ddrval, cc.dwhContext);
    HRESULT hr = result(rc, cc.ddrval);
    if (FAILED(hr)) {
        mem_free(l);
        return hr;
    }
    d->ctx = cc.dwhContext;
    l->ctx = cc.dwhContext;
    l->next = contexts;
    contexts = l;
    d->legacy = l;
    return DD_OK;
}

/* A handle belongs to a context and may outlive the last SetTexture.
 * Destroy it while the driver's DD surface is still valid. */
static void unbind(struct legacy_context *l, struct texture_binding **slot)
{
    struct texture_binding *b = *slot;
    *slot = b->next;
    struct _D3DHAL_TEXTUREDESTROYDATA td = { l->ctx, b->handle, DD_OK };
    l->valid[D3DRENDERSTATE_TEXTUREHANDLE] = 0;
    l->cb.TextureDestroy(&td);
    mem_free(b);
}

void legacy_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    for (struct legacy_context *l = contexts; l; l = l->next)
        for (struct texture_binding **p = &l->textures; *p; p = &(*p)->next)
            if ((*p)->surface.lpLcl == s) {
                unbind(l, p);
                break;
            }
}

static HRESULT bind_texture(struct device *d, DWORD *handle)
{
    struct legacy_context *l = d->legacy;
    LPDDRAWI_DDRAWSURFACE_LCL s = tex_lcl(d->dtss[0][D3DTSS_TEXTUREMAP]);
    *handle = 0;
    if (!s || d->dtss[0][D3DTSS_COLOROP] == D3DTOP_DISABLE)
        return DD_OK;
    if (dd_lost(s))
        return DDERR_SURFACELOST;
    if ((s->lpGbl->ddpfSurface.dwFlags & (DDPF_PALETTEINDEXED8 | DDPF_PALETTEINDEXED4)) && !s->lpDDPalette)
        return DDERR_NOPALETTEATTACHED;
    if (!l->cb.TextureCreate || !l->cb.TextureDestroy || !(s->ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM))
        return DDERR_UNSUPPORTED;
    for (struct texture_binding *b = l->textures; b; b = b->next)
        if (b->surface.lpLcl == s) {
            *handle = b->handle;
            return DD_OK;
        }
    TRACE("HAL texture %u flags %x palette %p\n", s->lpGbl->ddpfSurface.dwRGBBitCount,
          s->lpGbl->ddpfSurface.dwFlags, s->lpDDPalette);
    struct texture_binding *b = mem_alloc(sizeof *b);
    if (!b)
        return DDERR_OUTOFMEMORY;
    struct _D3DHAL_TEXTURECREATEDATA tc = { d->ctx, surface(&b->surface, s), 0, DD_OK };
    DWORD rc = l->cb.TextureCreate(&tc);
    TRACE("HAL TextureCreate %ux%u caps %x rc %x hr %x handle %x\n", s->lpGbl->wWidth,
          s->lpGbl->wHeight, s->ddsCaps.dwCaps, rc, tc.ddrval, tc.dwHandle);
    HRESULT hr = result(rc, tc.ddrval);
    if (FAILED(hr)) {
        mem_free(b);
        return hr;
    }
    *handle = b->handle = tc.dwHandle;
    b->next = l->textures;
    l->textures = b;
    return DD_OK;
}

void legacy_destroy(struct device *d)
{
    struct legacy_context *l = d->legacy;
    struct legacy_context **p = &contexts;
    while (*p && *p != l)
        p = &(*p)->next;
    if (*p)
        *p = l->next;
    while (l->textures)
        unbind(l, &l->textures);
    D3DHAL_CONTEXTDESTROYDATA cd = { d->ctx, DD_OK };
    l->cb.ContextDestroy(&cd);
    TRACE("HAL ContextDestroy %u batches hr %x\n", l->batches, cd.ddrval);
    mem_free(l->vertices);
    mem_free(l);
}

HRESULT legacy_formats(struct device *d, LPD3DENUMPIXELFORMATSCALLBACK cb,
                       LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx)
{
    D3DHAL_GLOBALDRIVERDATA *g = &d->legacy->info;
    for (DWORD i = 0; i < g->dwNumTextureFormats; i++) {
        DDSURFACEDESC f;
        if (!ReadProcessMemory(GetCurrentProcess(), g->lpTextureFormats + i, &f, sizeof f, NULL))
            return DDERR_GENERIC;
        if ((cb ? cb(&f.ddpfPixelFormat, ctx) : old(&f, ctx)) != D3DENUMRET_OK)
            break;
    }
    return DD_OK;
}

HRESULT legacy_scene(struct device *d, DWORD flag)
{
    if (!d->legacy->cb.SceneCapture)
        return DD_OK;
    D3DHAL_SCENECAPTUREDATA sc = { d->ctx, flag, DD_OK };
    DWORD rc = d->legacy->cb.SceneCapture(&sc);
    if (d->legacy->batches < 4 || FAILED(sc.ddrval) || rc != DDHAL_DRIVER_HANDLED)
        TRACE("HAL SceneCapture %u rc %x hr %x\n", flag, rc, sc.ddrval);
    return result(rc, sc.ddrval);
}

struct buffer {
    DDRAWI_DDRAWSURFACE_INT i;
    DDRAWI_DDRAWSURFACE_LCL l;
    DDRAWI_DDRAWSURFACE_GBL g;
};

static LPDIRECTDRAWSURFACE buffer(struct buffer *b, void *data, DWORD size)
{
    memset(b, 0, sizeof *b);
    b->l.lpGbl = &b->g;
    b->l.ddsCaps.dwCaps = DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY;
    b->g.fpVidMem = (FLATPTR)data;
    b->g.dwLinearSize = size;
    return surface(&b->i, &b->l);
}

static HRESULT states(struct device *d)
{
    static const BYTE ids[] = {
        D3DRENDERSTATE_ZENABLE, D3DRENDERSTATE_FILLMODE, D3DRENDERSTATE_SHADEMODE,
        D3DRENDERSTATE_ZWRITEENABLE, D3DRENDERSTATE_ALPHATESTENABLE, D3DRENDERSTATE_SRCBLEND,
        D3DRENDERSTATE_DESTBLEND, D3DRENDERSTATE_CULLMODE, D3DRENDERSTATE_ZFUNC,
        D3DRENDERSTATE_ALPHAREF, D3DRENDERSTATE_ALPHAFUNC, D3DRENDERSTATE_DITHERENABLE,
        D3DRENDERSTATE_ALPHABLENDENABLE, D3DRENDERSTATE_FOGENABLE, D3DRENDERSTATE_SPECULARENABLE,
        D3DRENDERSTATE_FOGCOLOR, D3DRENDERSTATE_WRAPU, D3DRENDERSTATE_WRAPV,
        D3DRENDERSTATE_COLORKEYENABLE, D3DRENDERSTATE_ZBIAS,
    };
    if (d->dtss[1][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        return D3DERR_TOOMANYOPERATIONS;
    DWORD handle;
    HRESULT hr = bind_texture(d, &handle);
    if (FAILED(hr))
        return hr;
    DWORD *t = d->dtss[0];
    DWORD blend = D3DTBLEND_MODULATE;
    if (handle) {
        switch (t[D3DTSS_COLOROP]) {
        case D3DTOP_SELECTARG1:
        case D3DTOP_SELECTARG2:
            if ((t[t[D3DTSS_COLOROP] == D3DTOP_SELECTARG1 ? D3DTSS_COLORARG1 : D3DTSS_COLORARG2]
                 & D3DTA_SELECTMASK) == D3DTA_TEXTURE)
                blend = D3DTBLEND_DECAL;
            else
                handle = 0;
            break;
        case D3DTOP_MODULATE:
            if (t[D3DTSS_ALPHAOP] == D3DTOP_MODULATE)
                blend = D3DTBLEND_MODULATEALPHA;
            break;
        default:
            return D3DERR_UNSUPPORTEDCOLOROPERATION;
        }
    }
    D3DSTATE st[sizeof ids + 6];
    DWORD count = 0;
    for (DWORD i = 0; i < sizeof ids; i++)
        st[count++] = (D3DSTATE){ .drstRenderStateType = ids[i], .dwArg = { d->rs[ids[i]] } };
#define STATE(id, v) st[count++] = (D3DSTATE){ .drstRenderStateType = D3DRENDERSTATE_##id, .dwArg = { (v) } }
    STATE(TEXTUREHANDLE, handle);
    if (handle) {
        STATE(TEXTUREADDRESS, t[D3DTSS_ADDRESSU]);
        STATE(TEXTUREPERSPECTIVE, d->rs[D3DRENDERSTATE_TEXTUREPERSPECTIVE]);
        STATE(TEXTUREMAG, t[D3DTSS_MAGFILTER] == D3DTFG_POINT ? D3DFILTER_NEAREST : D3DFILTER_LINEAR);
        STATE(TEXTUREMIN, t[D3DTSS_MINFILTER] == D3DTFN_POINT ? D3DFILTER_NEAREST : D3DFILTER_LINEAR);
        STATE(TEXTUREMAPBLEND, blend);
    }
#undef STATE
    /* Commit the shadow only after the driver accepts the entire list.
     * A failed callback may already have consumed some records. */
    struct legacy_context *l = d->legacy;
    DWORD changed = 0;
    for (DWORD i = 0; i < count; i++) {
        DWORD id = st[i].drstRenderStateType;
        if (!l->valid[id] || l->state[id] != st[i].dwArg[0])
            st[changed++] = st[i];
    }
    if (!changed)
        return DD_OK;
    count = changed;
    struct buffer exe;
    struct _D3DHAL_RENDERSTATEDATA s = { d->ctx, 0, count, buffer(&exe, st, count * sizeof *st), DD_OK };
    DWORD rc = l->cb.RenderState(&s);
    hr = result(rc, s.ddrval);
    if (FAILED(hr)) {
        TRACE("HAL RenderState rc %x hr %x\n", rc, s.ddrval);
        memset(l->valid, 0, sizeof l->valid);
        return hr;
    }
    for (DWORD i = 0; i < count; i++) {
        DWORD id = st[i].drstRenderStateType;
        l->state[id] = st[i].dwArg[0];
        l->valid[id] = 1;
    }
    return DD_OK;
}

HRESULT legacy_draw(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np, DWORD nv)
{
    if (!np)
        return DD_OK;
    if (nv > 65535)
        return DDERR_INVALIDPARAMS;
    struct legacy_context *l = d->legacy;
    if (nv > l->capacity) {
        D3DTLVERTEX *v = mem_alloc_raw(nv * sizeof *v);
        if (!v)
            return DDERR_OUTOFMEMORY;
        mem_free(l->vertices);
        l->vertices = v;
        l->capacity = nv;
    }
    /* The first 32 bytes of a pipeline vertex are a D3DTLVERTEX.
     * The second coordinate set is not part of the execute-buffer ABI. */
    for (DWORD i = 0; i < nv; i++) {
        D3DTLVERTEX *v = l->vertices + i;
        memcpy(v, d->tl + i, sizeof *v);
        /* Rage Pro treats 1.0 as nearer than 0.9. Keep the far plane
         * in the last representable step of the 16-bit HAL Z buffer.
         * Only adjust the driver's copy, after clipping. */
        const float far_z = 65535.0f / 65536.0f;
        if (d->zb && v->sz > far_z && v->sz <= 1.0f)
            v->sz = far_z;
    }
    HRESULT hr = states(d);
    if (FAILED(hr))
        return hr;

    struct buffer tl, exe;
    struct _D3DHAL_RENDERPRIMITIVEDATA p = {0};
    p.dwhContext = d->ctx;
    p.lpTLBuf = buffer(&tl, l->vertices, nv * sizeof *l->vertices);
    BYTE op = pt == D3DPT_POINTLIST ? D3DOP_POINT : pt <= D3DPT_LINESTRIP ? D3DOP_LINE : D3DOP_TRIANGLE;
    BYTE size = op == D3DOP_POINT ? sizeof(D3DPOINT) : op == D3DOP_LINE ? sizeof(D3DLINE) : sizeof(D3DTRIANGLE);
    for (DWORD base = 0; base < np; ) {
        enum { BATCH = 128 };
        union { D3DPOINT point[BATCH]; D3DLINE line[BATCH]; D3DTRIANGLE tri[BATCH]; } cmd;
        DWORD n = np - base > BATCH ? BATCH : np - base;
        for (DWORD i = 0; i < n; i++) {
            DWORD a[3] = {0};
            if (op == D3DOP_POINT)
                a[0] = ix ? ix[base + i] : base + i;
            else if (op == D3DOP_LINE)
                line_of(pt, ix, base + i, a);
            else
                tri_of(pt, ix, base + i, a);
            if (a[0] >= nv || a[1] >= nv || a[2] >= nv)
                return DDERR_INVALIDPARAMS;
            if (op == D3DOP_POINT)
                cmd.point[i] = (D3DPOINT){ 1, a[0] };
            else if (op == D3DOP_LINE)
                cmd.line[i] = (D3DLINE){ .v1 = a[0], .v2 = a[1] };
            else
                cmd.tri[i] = (D3DTRIANGLE){ .v1 = a[0], .v2 = a[1], .v3 = a[2],
                                            .wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE };
        }
        p.lpExeBuf = buffer(&exe, &cmd, n * size);
        p.diInstruction = (D3DINSTRUCTION){ op, size, n };
        DWORD rc = l->cb.RenderPrimitive(&p);
        hr = result(rc, p.ddrval);
        l->batches++;
        if (l->batches <= 4 || !(l->batches & 4095) || FAILED(hr))
            TRACE("HAL RenderPrimitive #%u op %u count %u rc %x hr %x\n", l->batches, op, n, rc, p.ddrval);
        if (FAILED(hr))
            return hr;
        base += n;
    }
    return DD_OK;
}

static HRESULT fill(IUnknown *target, RECT *r, DWORD type, DWORD value)
{
    IDirectDrawSurface7 *s;
    HRESULT hr = IUnknown_QueryInterface(target, &IID_IDirectDrawSurface7, (void **)&s);
    if (FAILED(hr))
        return hr;
    DDBLTFX fx = {0};
    fx.dwSize = sizeof fx;
    fx.dwFillColor = value;
    hr = IDirectDrawSurface7_Blt(s, r, NULL, NULL, type | DDBLT_WAIT, &fx);
    IDirectDrawSurface7_Release(s);
    return hr;
}

HRESULT legacy_clear(struct device *d, RECT *r, DWORD flags, DWORD color, float z)
{
    if (flags & D3DCLEAR_STENCIL)
        return DDERR_UNSUPPORTED;
    if (flags & D3DCLEAR_TARGET) {
        DDPIXELFORMAT *f = &d->rt->lpGbl->ddpfSurface;
        DWORD c = color;
        if (f->dwRGBBitCount == 16)
            c = ((color >> 3) & 31) | (f->dwGBitMask == 0x7e0 ?
                ((color >> 5) & 0x7e0) | ((color >> 8) & 0xf800) :
                ((color >> 6) & 0x3e0) | ((color >> 9) & 0x7c00));
        HRESULT hr = fill(d->target, r, DDBLT_COLORFILL, c);
        if (FAILED(hr))
            return hr;
    }
    if ((flags & D3DCLEAR_ZBUFFER) && d->zbuf)
        return fill(d->zbuf, r, DDBLT_DEPTHFILL, (DWORD)(clampf(z, 0, 1) * 65535.0f));
    return DD_OK;
}
