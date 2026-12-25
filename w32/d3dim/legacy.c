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
    DWORD blend;                        /* the last TEXTUREMAPBLEND that stage 0 made */
    FLATPTR drawn;                      /* where the target was at the last draw; 0: a new scene */
    ULONG_PTR ctx;
    D3DHAL_CALLBACKS cb;
    DDRAWI_DDRAWSURFACE_INT rt, zb;
    D3DHAL_GLOBALDRIVERDATA info;
};

static LPDIRECTDRAWSURFACE surface(DDRAWI_DDRAWSURFACE_INT *i, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    i->lpLcl = l;
    i->dwIntRefCnt = 1;
    return (LPDIRECTDRAWSURFACE)i;
}

HRESULT legacy_create(struct device *d)
{
    D3DHAL_CONTEXTCREATEDATA cc = {0};
    struct legacy_context *l = mem_alloc(sizeof *l);
    if (!l)
        return DDERR_OUTOFMEMORY;
    if (!hal_tables(&cc.lpDDGbl, &l->info, &l->cb)) {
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
    HRESULT hr = hal_result(rc, cc.ddrval);
    if (FAILED(hr)) {
        mem_free(l);
        return hr;
    }
    l->blend = D3DTBLEND_MODULATE;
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
    if ((s->lpGbl->ddpfSurface.dwFlags & (DDPF_PALETTEINDEXED8 | DDPF_PALETTEINDEXED4)) && !s->lpDDPalette)
        return DDERR_NOPALETTEATTACHED;
    if (!l->cb.TextureCreate || !l->cb.TextureDestroy)
        return DDERR_UNSUPPORTED;
    hal_next_draw();
    HRESULT hr = hal_texture(d, s, DDSCAPS_LOCALVIDMEM, &s);
    if (FAILED(hr))
        return hr;
    tex_handle(s);                      /* so that legacy_surface_gone hears of it */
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
    hr = hal_result(rc, tc.ddrval);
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

/* what an operation of stage 0 takes from its two arguments */
enum { NOTHING, TEXTURE, DIFFUSE, BOTH, OTHER };

static int argument(DWORD a) { return (a & D3DTA_SELECTMASK) == D3DTA_TEXTURE ? TEXTURE : DIFFUSE; }

static int takes(DWORD op, DWORD arg1, DWORD arg2)
{
    switch (op) {
    case D3DTOP_DISABLE: return NOTHING;
    case D3DTOP_SELECTARG1: return argument(arg1);
    case D3DTOP_SELECTARG2: return argument(arg2);
    case D3DTOP_MODULATE: return BOTH;
    default: return OTHER;
    }
}

/* Stage 0 as a texture blend of DirectX 5, and what ValidateDevice says
 * to it. Windows 98 SE knows only these pairs of colour and alpha; with
 * another one it draws with the blend before (D3DPROBE, "ops"), and so do
 * we. 0 in *blend: no texture. */
static HRESULT blend_of(struct device *d, DWORD *blend)
{
    const DWORD *t = d->dtss[0];
    DWORD can = d->drv->caps.dpcTriCaps.dwTextureBlendCaps;
    int colour = takes(t[D3DTSS_COLOROP], t[D3DTSS_COLORARG1], t[D3DTSS_COLORARG2]);
    int alpha = takes(t[D3DTSS_ALPHAOP], t[D3DTSS_ALPHAARG1], t[D3DTSS_ALPHAARG2]);
    DWORD cap;
    *blend = d->legacy->blend;
    if (colour == NOTHING) {
        *blend = 0;
        return D3D_OK;
    }
    if (colour == DIFFUSE) {
        if (alpha != NOTHING && alpha != DIFFUSE)
            return D3DERR_UNSUPPORTEDALPHAOPERATION;
        *blend = 0;
        return D3D_OK;
    }
    if (colour == TEXTURE) {
        if (alpha != TEXTURE)
            return D3DERR_UNSUPPORTEDALPHAOPERATION;
        *blend = D3DTBLEND_DECAL;
        return D3D_OK;
    }
    if (colour == BOTH) {
        if (alpha == NOTHING || alpha == OTHER)
            return D3DERR_UNSUPPORTEDALPHAOPERATION;
        *blend = alpha == BOTH ? D3DTBLEND_MODULATEALPHA : D3DTBLEND_MODULATE;
        cap = alpha == BOTH ? D3DPTBLENDCAPS_MODULATEALPHA : D3DPTBLENDCAPS_MODULATE;
        return can & cap ? D3D_OK : D3DERR_UNSUPPORTEDCOLOROPERATION;
    }
    if (t[D3DTSS_COLOROP] == D3DTOP_ADD && (can & D3DPTBLENDCAPS_ADD))
        *blend = D3DTBLEND_ADD;
    else if (t[D3DTSS_COLOROP] == D3DTOP_BLENDTEXTUREALPHA && (can & D3DPTBLENDCAPS_DECALALPHA))
        *blend = D3DTBLEND_DECALALPHA;
    else
        return D3DERR_UNSUPPORTEDCOLOROPERATION;
    if (alpha != DIFFUSE) {
        *blend = d->legacy->blend;
        return D3DERR_UNSUPPORTEDALPHAOPERATION;
    }
    return D3D_OK;
}

HRESULT legacy_validate(struct device *d)
{
    DWORD blend;
    return blend_of(d, &blend);
}

static HRESULT states(struct device *d)
{
    /* the states that Windows 98 SE gives such a driver, before those of
     * the texture; it sends them all once, as the empty shadow does here */
    static const BYTE ids[] = {
        D3DRENDERSTATE_TEXTUREPERSPECTIVE, D3DRENDERSTATE_SPECULARENABLE, D3DRENDERSTATE_ZENABLE,
        D3DRENDERSTATE_FILLMODE, D3DRENDERSTATE_SHADEMODE, D3DRENDERSTATE_LINEPATTERN,
        D3DRENDERSTATE_ZWRITEENABLE, D3DRENDERSTATE_ALPHATESTENABLE, D3DRENDERSTATE_LASTPIXEL,
        /* a driver sets both factors for a BOTH... source: it comes last */
        D3DRENDERSTATE_DESTBLEND, D3DRENDERSTATE_SRCBLEND,
        D3DRENDERSTATE_CULLMODE, D3DRENDERSTATE_ZFUNC, D3DRENDERSTATE_ALPHAREF, D3DRENDERSTATE_ALPHAFUNC,
        D3DRENDERSTATE_DITHERENABLE, D3DRENDERSTATE_FOGENABLE, D3DRENDERSTATE_ZVISIBLE,
        D3DRENDERSTATE_STIPPLEDALPHA, D3DRENDERSTATE_FOGCOLOR, D3DRENDERSTATE_FOGTABLEMODE,
        D3DRENDERSTATE_FOGTABLESTART, D3DRENDERSTATE_FOGTABLEEND, D3DRENDERSTATE_FOGTABLEDENSITY,
        D3DRENDERSTATE_COLORKEYENABLE, D3DRENDERSTATE_ALPHABLENDENABLE, D3DRENDERSTATE_ZBIAS,
        D3DRENDERSTATE_RANGEFOGENABLE, D3DRENDERSTATE_STIPPLEENABLE, D3DRENDERSTATE_MONOENABLE,
        D3DRENDERSTATE_ROP2, D3DRENDERSTATE_PLANEMASK, D3DRENDERSTATE_WRAPU, D3DRENDERSTATE_WRAPV,
        D3DRENDERSTATE_ANTIALIAS, D3DRENDERSTATE_SUBPIXEL, D3DRENDERSTATE_SUBPIXELX,
        D3DRENDERSTATE_EDGEANTIALIAS,
    };
    /* the driver has one stage; the second is left out, as on Windows 98 */
    struct legacy_context *l = d->legacy;
    DWORD *t = d->dtss[0], handle, blend, mag, min;
    if (d->ver < 3) {                   /* a program of DirectX 5 set these itself */
        blend = d->rs[D3DRENDERSTATE_TEXTUREMAPBLEND];
        mag = d->rs[D3DRENDERSTATE_TEXTUREMAG];
        min = d->rs[D3DRENDERSTATE_TEXTUREMIN];
    } else {
        blend_of(d, &blend);
        mag = t[D3DTSS_MAGFILTER] == D3DTFG_POINT ? D3DFILTER_NEAREST : D3DFILTER_LINEAR;
        /* NEAREST, LINEAR; MIP...; LINEARMIP... */
        min = (t[D3DTSS_MINFILTER] == D3DTFN_POINT ? D3DFILTER_NEAREST : D3DFILTER_LINEAR) +
              (t[D3DTSS_MIPFILTER] == D3DTFP_POINT ? 2 : t[D3DTSS_MIPFILTER] == D3DTFP_LINEAR ? 4 : 0);
    }
    if (blend)
        l->blend = blend;
    handle = 0;
    if (blend) {
        HRESULT hr = bind_texture(d, &handle);
        if (FAILED(hr))
            return hr;
    }
    D3DSTATE st[sizeof ids + 10];
    DWORD count = 0;
    for (DWORD i = 0; i < sizeof ids; i++)
        st[count++] = (D3DSTATE){ .drstRenderStateType = ids[i], .dwArg = { d->rs[ids[i]] } };
#define STATE(id, v) st[count++] = (D3DSTATE){ .drstRenderStateType = D3DRENDERSTATE_##id, .dwArg = { (v) } }
    int old = d->ver < 3;
    STATE(TEXTUREADDRESS, t[D3DTSS_ADDRESSU]);
    STATE(TEXTUREADDRESSU, t[D3DTSS_ADDRESSU]);
    STATE(TEXTUREADDRESSV, t[D3DTSS_ADDRESSV]);
    STATE(BORDERCOLOR, old ? d->rs[D3DRENDERSTATE_BORDERCOLOR] : t[D3DTSS_BORDERCOLOR]);
    STATE(MIPMAPLODBIAS, old ? d->rs[D3DRENDERSTATE_MIPMAPLODBIAS] : t[D3DTSS_MIPMAPLODBIAS]);
    STATE(ANISOTROPY, old ? d->rs[D3DRENDERSTATE_ANISOTROPY] : t[D3DTSS_MAXANISOTROPY]);
    STATE(TEXTUREMIN, min);
    STATE(TEXTUREMAG, mag);
    STATE(TEXTUREMAPBLEND, l->blend);
    STATE(TEXTUREHANDLE, handle);
#undef STATE
    /* Commit the shadow only after the driver accepts the entire list.
     * A failed callback may already have consumed some records. */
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
    HRESULT hr = hal_result(rc, s.ddrval);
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

static HRESULT instruction(struct legacy_context *l, struct _D3DHAL_RENDERPRIMITIVEDATA *p, BYTE op, void *data,
                           DWORD size, DWORD n)
{
    struct buffer exe;
    p->lpExeBuf = buffer(&exe, data, n * size);
    p->diInstruction = (D3DINSTRUCTION){ op, (BYTE)size, (WORD)n };
    DWORD rc = l->cb.RenderPrimitive(p);
    HRESULT hr = hal_result(rc, p->ddrval);
    l->batches++;
    if (l->batches <= 4 || !(l->batches & 4095) || FAILED(hr))
        TRACE("HAL RenderPrimitive #%u op %u count %u rc %x hr %x\n", l->batches, op, n, rc, p->ddrval);
    return hr;
}

void legacy_new_scene(struct device *d) { d->legacy->drawn = 0; }

/* After a flip the target may still be on the screen until the retrace.
 * ATIR3 draws there all the same: Windows 98 SE waits before the first
 * primitive, and so do we (docs/cleanroom/d3dhal.md). */
static void wait_flip(struct device *d)
{
    FLATPTR at = d->rt->lpGbl->fpVidMem;
    if (d->legacy->drawn == at)
        return;
    d->legacy->drawn = at;
    IDirectDrawSurface7 *s;
    if (FAILED(IUnknown_QueryInterface(d->target, &IID_IDirectDrawSurface7, (void **)&s)))
        return;
    DWORD start = GetTickCount();
    while (IDirectDrawSurface7_GetFlipStatus(s, DDGFS_ISFLIPDONE) == DDERR_WASSTILLDRAWING &&
           GetTickCount() - start < 1000)
        ;
    IDirectDrawSurface7_Release(s);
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
    for (DWORD i = 0; i < nv; i++)
        memcpy(l->vertices + i, d->tl + i, sizeof *l->vertices);
    wait_flip(d);
    HRESULT hr = states(d);
    if (FAILED(hr))
        return hr;

    struct buffer tl;
    struct _D3DHAL_RENDERPRIMITIVEDATA p = {0};
    p.dwhContext = d->ctx;
    p.lpTLBuf = buffer(&tl, l->vertices, nv * sizeof *l->vertices);
    BYTE op = pt == D3DPT_POINTLIST ? D3DOP_POINT : pt <= D3DPT_LINESTRIP ? D3DOP_LINE : D3DOP_TRIANGLE;
    BYTE size = op == D3DOP_LINE ? sizeof(D3DLINE) : sizeof(D3DTRIANGLE);
    if (op == D3DOP_POINT) {
        /* ATIR3 draws the first D3DPOINT of an instruction alone: one
         * for each run of vertices */
        for (DWORD i = 0, n; i < np; i += n) {
            DWORD first = ix ? ix[i] : i;
            for (n = 1; i + n < np && (ix ? ix[i + n] : i + n) == first + n; )
                n++;
            if (first + n > nv)
                return DDERR_INVALIDPARAMS;
            D3DPOINT run = { (WORD)n, (WORD)first };
            hr = instruction(l, &p, op, &run, sizeof run, 1);
            if (FAILED(hr))
                return hr;
        }
        return DD_OK;
    }
    for (DWORD base = 0; base < np; ) {
        enum { BATCH = 128 };
        union { D3DLINE line[BATCH]; D3DTRIANGLE tri[BATCH]; } cmd;
        DWORD n = np - base > BATCH ? BATCH : np - base;
        for (DWORD i = 0; i < n; i++) {
            DWORD a[3] = {0};
            if (op == D3DOP_LINE)
                line_of(pt, ix, base + i, a);
            else
                tri_of(pt, ix, base + i, a);
            if (a[0] >= nv || a[1] >= nv || a[2] >= nv)
                return DDERR_INVALIDPARAMS;
            if (op == D3DOP_LINE)
                cmd.line[i] = (D3DLINE){ .v1 = a[0], .v2 = a[1] };
            else
                cmd.tri[i] = (D3DTRIANGLE){ .v1 = a[0], .v2 = a[1], .v3 = a[2],
                                            .wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE };
        }
        hr = instruction(l, &p, op, &cmd, size, n);
        if (FAILED(hr))
            return hr;
        base += n;
    }
    return DD_OK;
}
