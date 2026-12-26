/* Direct3D HAL before DrawPrimitives2: execute buffers, and DirectX 5's
 * DrawPrimitives.
 * Public DDK d3dhal.h ABI, including the records only forward declared
 * by MinGW. The driver receives surface interfaces, not DX7 LCLs.
 *
 * pipe.c collects the draw calls, as Windows 98 SE does: their vertices in
 * one buffer, their triangles here, for one RenderPrimitive. Each costs
 * the driver as much as two or three triangles. A new state, a long draw
 * call from the program's own memory and all that pipe_surface_use hears
 * of send what waits.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* as pipe.c */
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

/* DirectX 5's DrawPrimitives: a run of counts, each with its states and
 * then, on a 32-byte boundary, its vertices; one without vertices ends it */
struct _D3DHAL_DRAWPRIMITIVESDATA {
    ULONG_PTR dwhContext;
    DWORD dwFlags;
    LPVOID lpvData;
    DWORD dwFVFControl;
    HRESULT ddrval;
};
struct prim_counts { WORD states, type, vertex_type, vertices; };

struct texture_binding {
    DDRAWI_DDRAWSURFACE_INT surface;
    DWORD handle;
    struct texture_binding *next;
};

static struct legacy_context *contexts;

#define TEXTURE_SLOTS 64                /* a game has hundreds */
#define WAIT_MAX 128                    /* triangles or lines in one RenderPrimitive */

struct buffer {
    DDRAWI_DDRAWSURFACE_INT i;
    DDRAWI_DDRAWSURFACE_LCL l;
    DDRAWI_DDRAWSURFACE_GBL g;
};

struct legacy_context {
    struct legacy_context *next;
    struct texture_binding *textures[TEXTURE_SLOTS];    /* by surface (slot) */
    LPDDRAWI_DDRAWSURFACE_LCL bound;    /* the texture of the driver's states */
    DWORD textures_then;                /* hal_textures_now when it was right */
    LPD3DHAL_DRAWPRIMITIVESCB prims;
    struct prim_counts *stream;         /* for prims */
    DWORD stream_size;
    DWORD state[64];
    BYTE valid[64];
    DWORD batches;
    DWORD blend;                        /* the last TEXTUREMAPBLEND that stage 0 made */
    int split;                          /* the driver has had two address modes */
    FLATPTR drawn;                      /* where the target was at the last draw; 0: a new scene */
    ULONG_PTR ctx;
    D3DHAL_CALLBACKS cb;
    DDRAWI_DDRAWSURFACE_INT rt, zb;
    D3DHAL_GLOBALDRIVERDATA info;
    struct buffer exe, vertices;        /* what a call of the driver points at */
    /* the triangles or lines that wait, and their vertices */
    const void *tl;
    DWORD ntl, waiting;
    BYTE op;
    union { D3DLINE line[WAIT_MAX]; D3DTRIANGLE tri[WAIT_MAX]; } cmd;
};

static LPDIRECTDRAWSURFACE surface(DDRAWI_DDRAWSURFACE_INT *i, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    i->lpLcl = l;
    i->dwIntRefCnt = 1;
    return (LPDIRECTDRAWSURFACE)i;
}

/* the surface that the driver finds size bytes at data by */
static LPDIRECTDRAWSURFACE buffer(struct buffer *b, void *data, DWORD size)
{
    b->g.fpVidMem = (FLATPTR)data;
    b->g.dwLinearSize = size;
    return (LPDIRECTDRAWSURFACE)&b->i;
}

static void make_buffer(struct buffer *b)
{
    b->l.lpGbl = &b->g;
    b->l.ddsCaps.dwCaps = DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY;
    surface(&b->i, &b->l);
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
    /* the version of the interface, as for a newer driver (dev_create) */
    cc.dwhContext = d->ver == 7 ? 3 : (ULONG_PTR)d->ver - 1;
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
    l->prims = hal_draw_primitives();
    d->ctx = cc.dwhContext;
    l->ctx = cc.dwhContext;
    l->next = contexts;
    contexts = l;
    d->legacy = l;
    d->stale = ~0;
    make_buffer(&l->exe);
    make_buffer(&l->vertices);
    return DD_OK;
}

static struct texture_binding **slot(struct legacy_context *l, LPDDRAWI_DDRAWSURFACE_LCL s)
{
    return &l->textures[(DWORD)s * 0x9E3779B1u >> 26];
}

/* A handle belongs to a context and may outlive the last SetTexture.
 * Destroy it while the driver's DD surface is still valid. */
static void unbind(struct legacy_context *l, struct texture_binding **at)
{
    struct texture_binding *b = *at;
    *at = b->next;
    struct _D3DHAL_TEXTUREDESTROYDATA td = { l->ctx, b->handle, DD_OK };
    l->valid[D3DRENDERSTATE_TEXTUREHANDLE] = 0;
    l->cb.TextureDestroy(&td);
    mem_free(b);
}

void legacy_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    for (struct legacy_context *l = contexts; l; l = l->next)
        for (struct texture_binding **p = slot(l, s); *p; p = &(*p)->next)
            if ((*p)->surface.lpLcl == s) {
                if (l->bound == s) {
                    l->bound = NULL;
                    l->textures_then--;     /* legacy_before_draw looks again */
                }
                unbind(l, p);
                break;
            }
}

static HRESULT bind_texture(struct device *d, DWORD *handle)
{
    struct legacy_context *l = d->legacy;
    LPDDRAWI_DDRAWSURFACE_LCL s = tex_lcl(d->dtss[0][D3DTSS_TEXTUREMAP]);
    *handle = 0;
    l->bound = NULL;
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
    l->bound = s;
    tex_handle(s);                      /* so that legacy_surface_gone hears of it */
    struct texture_binding **at = slot(l, s);
    for (struct texture_binding *b = *at; b; b = b->next)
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
    b->next = *at;
    *at = b;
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
    for (int i = 0; i < TEXTURE_SLOTS; i++)
        while (l->textures[i])
            unbind(l, &l->textures[i]);
    D3DHAL_CONTEXTDESTROYDATA cd = { d->ctx, DD_OK };
    l->cb.ContextDestroy(&cd);
    TRACE("HAL ContextDestroy %u batches hr %x\n", l->batches, cd.ddrval);
    mem_free(l->stream);
    mem_free(l);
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
    if (t[D3DTSS_COLOROP] != D3DTOP_ADD && t[D3DTSS_COLOROP] != D3DTOP_BLENDTEXTUREALPHA)
        return D3DERR_UNSUPPORTEDCOLOROPERATION;
    int add = t[D3DTSS_COLOROP] == D3DTOP_ADD;
    /* the driver gets the blend even if it does not list it (Verite 1000) */
    if (alpha == DIFFUSE)
        *blend = add ? D3DTBLEND_ADD : D3DTBLEND_DECALALPHA;
    if (!(can & (add ? D3DPTBLENDCAPS_ADD : D3DPTBLENDCAPS_DECALALPHA)))
        return D3DERR_UNSUPPORTEDCOLOROPERATION;
    return alpha == DIFFUSE ? D3D_OK : D3DERR_UNSUPPORTEDALPHAOPERATION;
}

HRESULT legacy_validate(struct device *d)
{
    DWORD blend;
    return blend_of(d, &blend);
}

#define STATES_MAX 64

/* the state id with value v to the list, unless the driver has it */
static void want(const struct legacy_context *l, D3DSTATE *st, DWORD *n, DWORD id, DWORD v)
{
    if (!l->valid[id] || l->state[id] != v)
        st[(*n)++] = (D3DSTATE){ .drstRenderStateType = id, .dwArg = { v } };
}

/* The render states that Windows 98 SE gives such a driver, before those of
 * the texture; it sends them all once, as the empty shadow does here. X
 * comes for each, in the order in which they go (a driver sets both blend
 * factors for a BOTH... source: SRCBLEND after DESTBLEND). */
#define EACH_STATE(X) \
    X(TEXTUREPERSPECTIVE) X(SPECULARENABLE) X(ZENABLE) X(FILLMODE) X(SHADEMODE) X(LINEPATTERN) \
    X(ZWRITEENABLE) X(ALPHATESTENABLE) X(LASTPIXEL) X(DESTBLEND) X(SRCBLEND) X(CULLMODE) X(ZFUNC) \
    X(ALPHAREF) X(ALPHAFUNC) X(DITHERENABLE) X(FOGENABLE) X(ZVISIBLE) X(STIPPLEDALPHA) X(FOGCOLOR) \
    X(FOGTABLEMODE) X(FOGTABLESTART) X(FOGTABLEEND) X(FOGTABLEDENSITY) X(COLORKEYENABLE) \
    X(ALPHABLENDENABLE) X(ZBIAS) X(RANGEFOGENABLE) X(STIPPLEENABLE) X(MONOENABLE) X(ROP2) X(PLANEMASK) \
    X(WRAPU) X(WRAPV) X(ANTIALIAS) X(SUBPIXEL) X(SUBPIXELX) X(EDGEANTIALIAS)
enum {
#define PLACE(s) PLACE_##s,
    EACH_STATE(PLACE)
#undef PLACE
    PLACES
};
static const BYTE ids[PLACES] = {
#define ID(s) D3DRENDERSTATE_##s,
    EACH_STATE(ID)
#undef ID
};
const BYTE legacy_place[RS_MAX] = {
#define FROM(s) [D3DRENDERSTATE_##s] = PLACE_##s + 1,
    EACH_STATE(FROM)
#undef FROM
};

/* the render states of EACH_STATE among changed_states */
static void rest_changed(struct device *d, D3DSTATE *st, DWORD *n)
{
    if (d->stale & STALE_ALL)
        d->changed[0] = d->changed[1] = ~0u;
    for (DWORD w = 0; w < 2; w++)
        for (DWORD left = d->changed[w]; left; left &= left - 1) {
            DWORD i = w * 32 + (DWORD)__builtin_ctz(left);
            if (i < PLACES)
                want(d->legacy, st, n, ids[i], d->rs[ids[i]]);
        }
}

/* the states that the driver has not got yet, *n of them */
static HRESULT changed_states(struct device *d, D3DSTATE *st, DWORD *n)
{
    _Static_assert(PLACES + 10 <= STATES_MAX && PLACES <= 64, "room for the states");
    /* the driver has one stage; the second is left out, as on Windows 98 */
    struct legacy_context *l = d->legacy;
    const DWORD *t = d->dtss[0];
    DWORD handle, blend, mag, min;
    if (d->stale == STALE_REST && l->textures_then == hal_textures_now() && l->valid[D3DRENDERSTATE_TEXTUREHANDLE]) {
        rest_changed(d, st, n);
        handle = l->state[D3DRENDERSTATE_TEXTUREHANDLE];
        if (*n && d->ver == 7 && handle)
            st[(*n)++] = (D3DSTATE){ .drstRenderStateType = D3DRENDERSTATE_TEXTUREHANDLE, .dwArg = { handle } };
        return DD_OK;
    }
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
    rest_changed(d, st, n);
#define STATE(id, v) want(l, st, n, D3DRENDERSTATE_##id, v)
    int old = d->ver < 3;
    /* one mode for both goes by TEXTUREADDRESS alone (the Mystique's clamp
     * looks different with the other two) */
    STATE(TEXTUREADDRESS, t[D3DTSS_ADDRESSU]);
    l->split |= t[D3DTSS_ADDRESSU] != t[D3DTSS_ADDRESSV];
    STATE(TEXTUREADDRESSU, l->split ? t[D3DTSS_ADDRESSU] : D3DTADDRESS_WRAP);
    STATE(TEXTUREADDRESSV, l->split ? t[D3DTSS_ADDRESSV] : D3DTADDRESS_WRAP);
    STATE(BORDERCOLOR, old ? d->rs[D3DRENDERSTATE_BORDERCOLOR] : t[D3DTSS_BORDERCOLOR]);
    STATE(MIPMAPLODBIAS, old ? d->rs[D3DRENDERSTATE_MIPMAPLODBIAS] : t[D3DTSS_MIPMAPLODBIAS]);
    STATE(ANISOTROPY, old ? d->rs[D3DRENDERSTATE_ANISOTROPY] : t[D3DTSS_MAXANISOTROPY]);
    STATE(TEXTUREMIN, min);
    STATE(TEXTUREMAG, mag);
    STATE(TEXTUREMAPBLEND, l->blend);
    /* after any other state the texture of an IDirect3DDevice7 goes too: the
     * Verite 1000's driver looks at a new blend only then. (Windows 98
     * SE sends it with every draw.) */
    if (*n && d->ver == 7 && handle)
        l->valid[D3DRENDERSTATE_TEXTUREHANDLE] = 0;
    STATE(TEXTUREHANDLE, handle);
#undef STATE
    return DD_OK;
}

/* Commit the shadow only after the driver accepts the entire list.
 * A failed callback may already have consumed some records. */
static HRESULT states_taken(struct device *d, const D3DSTATE *st, DWORD n, HRESULT hr)
{
    struct legacy_context *l = d->legacy;
    if (FAILED(hr)) {
        memset(l->valid, 0, sizeof l->valid);
        d->stale = ~0;
    } else
        for (DWORD i = 0; i < n; i++) {
            DWORD id = st[i].drstRenderStateType;
            l->state[id] = st[i].dwArg[0];
            l->valid[id] = 1;
        }
    return hr;
}

/* changed_states, if there can be any: nearly every draw call follows
 * others with the same ones */
static HRESULT new_states(struct device *d, D3DSTATE *st, DWORD *n)
{
    DWORD now = hal_textures_now();
    *n = 0;
    if (!d->stale && d->legacy->textures_then == now)
        return DD_OK;
    HRESULT hr = changed_states(d, st, n);
    if (SUCCEEDED(hr)) {
        d->stale = 0;
        d->changed[0] = d->changed[1] = 0;
        d->legacy->textures_then = now;
    }
    return hr;
}

static HRESULT states(struct device *d)
{
    D3DSTATE st[STATES_MAX];
    DWORD n;
    HRESULT hr = new_states(d, st, &n);
    if (FAILED(hr) || !n)
        return hr;
    pipe_flush(d, NULL, 0, 0);          /* what waits was drawn with the old ones */
    struct _D3DHAL_RENDERSTATEDATA s = { d->ctx, 0, n, buffer(&d->legacy->exe, st, n * sizeof *st), DD_OK };
    DWORD rc = d->legacy->cb.RenderState(&s);
    hr = hal_result(rc, s.ddrval);
    if (FAILED(hr))
        TRACE("HAL RenderState rc %x hr %x\n", rc, s.ddrval);
    return states_taken(d, st, n, hr);
}

static HRESULT instruction(struct legacy_context *l, struct _D3DHAL_RENDERPRIMITIVEDATA *p, BYTE op, void *data,
                           DWORD size, DWORD n)
{
    p->lpExeBuf = buffer(&l->exe, data, n * size);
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

HRESULT legacy_before_draw(struct device *d)
{
    wait_flip(d);
    return d->legacy->prims ? DD_OK : states(d);
}

/* the waiting triangles are drawn with it: every new texture sends them */
int legacy_uses(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    return l == d->rt || l == d->zb || l == d->legacy->bound;
}

/* One call with the states before the vertices. Windows 98 SE gives an
 * indexed primitive this way too, its vertices written out one by one. */
static HRESULT draw_stream(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD first, DWORD count,
                           const D3DTLVERTEX *from, DWORD nv)
{
    struct legacy_context *l = d->legacy;
    D3DSTATE st[STATES_MAX];
    DWORD n;
    HRESULT hr = new_states(d, st, &n);
    if (FAILED(hr))
        return hr;
    DWORD head = (sizeof *l->stream + n * sizeof *st + 31) & ~31u;
    DWORD size = head + count * sizeof(D3DTLVERTEX) + sizeof *l->stream;
    if (size + 31 > l->stream_size) {
        void *p = mem_alloc_raw(size + 31);
        if (!p)
            return DDERR_OUTOFMEMORY;
        mem_free(l->stream);
        l->stream = p;
        l->stream_size = size + 31;
    }
    BYTE *p = (BYTE *)(((ULONG_PTR)l->stream + 31) & ~(ULONG_PTR)31);
    *(struct prim_counts *)p = (struct prim_counts){ (WORD)n, (WORD)pt, D3DVT_TLVERTEX, (WORD)count };
    memcpy(p + sizeof *l->stream, st, n * sizeof *st);
    D3DTLVERTEX *v = (D3DTLVERTEX *)(p + head);
    for (DWORD i = 0; i < count; i++) {
        DWORD k = ix ? ix[first + i] : first + i;
        if (k >= nv)
            return DDERR_INVALIDPARAMS;
        memcpy(v + i, from + k, sizeof *v);
    }
    memset(v + count, 0, sizeof *l->stream);
    struct _D3DHAL_DRAWPRIMITIVESDATA q = { d->ctx, 0, p, 0, DD_OK };
    DWORD rc = l->prims(&q);
    hr = hal_result(rc, q.ddrval);
    l->batches++;
    if (l->batches <= 4 || !(l->batches & 4095) || FAILED(hr))
        TRACE("HAL DrawPrimitives #%u type %u count %u rc %x hr %x\n", l->batches, pt, count, rc, q.ddrval);
    return states_taken(d, st, n, hr);
}

static HRESULT draw_stream_all(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np,
                               const D3DTLVERTEX *from, DWORD nv)
{
    DWORD count = pt == D3DPT_POINTLIST ? np : pt == D3DPT_LINELIST ? 2 * np : pt == D3DPT_LINESTRIP ? np + 1 :
                  pt == D3DPT_TRIANGLELIST ? 3 * np : np + 2;
    enum { MOST = 3 * 2 * 1024 };       /* whole lines and whole triangles */
    if (count <= MOST || pt == D3DPT_TRIANGLEFAN)
        return count > 65535 ? DDERR_INVALIDPARAMS : draw_stream(d, pt, ix, 0, count, from, nv);
    DWORD again = pt == D3DPT_LINESTRIP ? 1 : pt == D3DPT_TRIANGLESTRIP ? 2 : 0;
    for (DWORD i = 0; i + again < count; i += MOST - again) {
        HRESULT hr = draw_stream(d, pt, ix, i, count - i > MOST ? MOST : count - i, from, nv);
        if (FAILED(hr))
            return hr;
    }
    return DD_OK;
}

/* n instructions with the vertices at l->tl */
static HRESULT render(struct legacy_context *l, BYTE op, void *data, DWORD size, DWORD n)
{
    struct _D3DHAL_RENDERPRIMITIVEDATA p = {0};
    p.dwhContext = l->ctx;
    p.lpTLBuf = buffer(&l->vertices, (void *)l->tl, l->ntl * sizeof(D3DTLVERTEX));
    return instruction(l, &p, op, data, size, n);
}

HRESULT legacy_flush(struct device *d)
{
    struct legacy_context *l = d->legacy;
    DWORD n = l->waiting;
    if (!n)
        return DD_OK;
    l->waiting = 0;
    return render(l, l->op, &l->cmd, l->op == D3DOP_LINE ? sizeof(D3DLINE) : sizeof(D3DTRIANGLE), n);
}

/* the triangles of an execute buffer (pipe_draw_triangles); 0: not here */
int legacy_triangles(struct device *d, const BYTE *t, DWORD size, DWORD n, const void *base, DWORD nv, DWORD add)
{
    struct legacy_context *l = d->legacy;
    if (l->prims)
        return 0;
    if (l->op != D3DOP_TRIANGLE)
        legacy_flush(d);
    l->op = D3DOP_TRIANGLE;
    l->tl = base;
    l->ntl = add + nv;
    for (D3DTRIANGLE *o = l->cmd.tri + l->waiting; n; n--, t += size, o++) {
        if (l->waiting == WAIT_MAX) {
            legacy_flush(d);
            o = l->cmd.tri;
        }
        const WORD *v = (const WORD *)t;
        o->v1 = (WORD)(v[0] + add);
        o->v2 = (WORD)(v[1] + add);
        o->v3 = (WORD)(v[2] + add);
        o->wFlags = v[3];
        l->waiting++;
    }
    return 1;
}

HRESULT legacy_draw(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np, const void *base, DWORD nv, DWORD add)
{
    struct legacy_context *l = d->legacy;
    HRESULT hr = DD_OK;
    if (!np)
        return DD_OK;
    if (l->prims)
        return draw_stream_all(d, pt, ix, np, base, nv);
    BYTE op = pt == D3DPT_POINTLIST ? D3DOP_POINT : pt <= D3DPT_LINESTRIP ? D3DOP_LINE : D3DOP_TRIANGLE;
    if (l->op != op)
        hr = legacy_flush(d);
    l->op = op;
    l->tl = base;
    l->ntl = d->vstart + nv;
    if (op == D3DOP_POINT) {
        /* ATIR3 draws the first D3DPOINT of an instruction alone: one
         * for each run of vertices */
        for (DWORD i = 0, n; i < np && SUCCEEDED(hr); i += n) {
            DWORD first = ix ? ix[i] : i;
            for (n = 1; i + n < np && (ix ? ix[i + n] : i + n) == first + n; )
                n++;
            D3DPOINT run = { (WORD)n, (WORD)(first + add) };
            hr = render(l, op, &run, sizeof run, 1);
        }
        return hr;
    }
    for (DWORD i = 0; i < np && SUCCEEDED(hr); ) {
        if (l->waiting == WAIT_MAX)
            hr = legacy_flush(d);
        DWORD n = WAIT_MAX - l->waiting < np - i ? WAIT_MAX - l->waiting : np - i, v[3];
        if (op == D3DOP_LINE)
            for (D3DLINE *o = l->cmd.line + l->waiting, *e = o + n; o < e; o++) {
                line_of(pt, ix, i++, v);
                *o = (D3DLINE){ .v1 = (WORD)(v[0] + add), .v2 = (WORD)(v[1] + add) };
            }
        else
            for (D3DTRIANGLE *o = l->cmd.tri + l->waiting, *e = o + n; o < e; o++) {
                tri_of(pt, ix, i++, v);
                *o = (D3DTRIANGLE){ .v1 = (WORD)(v[0] + add), .v2 = (WORD)(v[1] + add), .v3 = (WORD)(v[2] + add),
                                    .wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE };
            }
        l->waiting += n;
    }
    return hr;
}
