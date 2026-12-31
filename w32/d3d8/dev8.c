/* D3D8.DLL: IDirect3DDevice8 on the common core.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but programs call these all the time */
#include "d3d8i.h"

#include "../d3dc/device.h"

static HRESULT WINAPI ResourceManagerDiscardBytes(IDirect3DDevice8 *This, DWORD n) { return D3D_OK; }

static HRESULT WINAPI GetDisplayMode(IDirect3DDevice8 *This, D3DDISPLAYMODE *m)
{
    return display_mode(DEV(This), &DEV(This)->pp, m);
}

/* the cursor: drawn by us on Present (D3DCURSORCAPS are 0) */
static HRESULT WINAPI SetCursorProperties(IDirect3DDevice8 *This, UINT x, UINT y, IDirect3DSurface8 *s)
{
    return dc_set_cursor(&DEV(This)->dc, x, y, s ? &surf_from(s)->o.r : NULL);
}

static void WINAPI SetCursorPosition(IDirect3DDevice8 *This, UINT x, UINT y, DWORD f)
{
    move_cursor(DEV(This), (int)x, (int)y);
}

static HRESULT WINAPI CreateAdditionalSwapChain(IDirect3DDevice8 *This, D3DPRESENT_PARAMETERS *pp,
                                                IDirect3DSwapChain8 **out)
{
    return swap_create(DEV(This), pp, 0, (struct swap **)out);
}

static HRESULT WINAPI GetBackBuffer(IDirect3DDevice8 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out)
{
    struct dev *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i >= d->pp.BackBufferCount)
        return D3DERR_INVALIDCALL;
    return give_surface(d->back[d->pp.Windowed ? i : 0], out);
}

static HRESULT WINAPI GetRasterStatus(IDirect3DDevice8 *This, D3DRASTER_STATUS *s) { return raster_status(DEV(This), s); }

static void WINAPI SetGammaRamp(IDirect3DDevice8 *This, DWORD f, const D3DGAMMARAMP *r)
{
    if (r)
        be_gamma(DEV(This)->dc.be, (const WORD *)r);
}

static void WINAPI GetGammaRamp(IDirect3DDevice8 *This, D3DGAMMARAMP *r) { gamma_ramp(DEV(This), r); }

static HRESULT WINAPI CreateTexture(IDirect3DDevice8 *This, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                    IDirect3DTexture8 **out)
{
    return tex_create(DEV(This), w, h, l, u, f, p, out);
}

static HRESULT WINAPI CreateVolumeTexture(IDirect3DDevice8 *This, UINT w, UINT h, UINT dp, UINT l, DWORD u,
                                          D3DFORMAT f, D3DPOOL p, IDirect3DVolumeTexture8 **out)
{
    return voltex_create(DEV(This), w, h, dp, l, u, f, p, out);
}

static HRESULT WINAPI CreateCubeTexture(IDirect3DDevice8 *This, UINT e, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DCubeTexture8 **out)
{
    return cube_create(DEV(This), e, l, u, f, p, out);
}

static HRESULT WINAPI CreateVertexBuffer(IDirect3DDevice8 *This, UINT n, DWORD u, DWORD fvf, D3DPOOL p,
                                         IDirect3DVertexBuffer8 **out)
{
    return buf_create(DEV(This), 0, n, u, fvf, p, (void **)out);
}

static HRESULT WINAPI CreateIndexBuffer(IDirect3DDevice8 *This, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DIndexBuffer8 **out)
{
    return buf_create(DEV(This), 1, n, u, f, p, (void **)out);
}

static HRESULT WINAPI CreateRenderTarget(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms,
                                         WINBOOL lock, IDirect3DSurface8 **out)
{
    if (ms != D3DMULTISAMPLE_NONE)
        return D3DERR_NOTAVAILABLE;
    HRESULT hr = surf_create(DEV(This), w, h, f, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, out);
    if (SUCCEEDED(hr))
        surf_from(*out)->lockable_target = lock;
    return hr;
}

static HRESULT WINAPI CreateDepthStencilSurface(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f,
                                                D3DMULTISAMPLE_TYPE ms, IDirect3DSurface8 **out)
{
    if (!depth_ok(f)) {
        if (out && f)
            *out = NULL;
        return D3DERR_INVALIDCALL;
    }
    if (ms != D3DMULTISAMPLE_NONE)
        return D3DERR_NOTAVAILABLE;
    return surf_create(DEV(This), w, h, f, BE_DEPTH, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, out);
}

static HRESULT WINAPI CreateImageSurface(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f, IDirect3DSurface8 **out)
{
    return surf_create(DEV(This), w, h, f, BE_PLAIN, 0, D3DPOOL_SYSTEMMEM, out);
}

static HRESULT WINAPI CopyRects(IDirect3DDevice8 *This, IDirect3DSurface8 *src, const RECT *rects, UINT n,
                                IDirect3DSurface8 *dst, const POINT *pts)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf *s = surf_from(src), *t = surf_from(dst);
    if (!s->o.r.surf || !t->o.r.surf || s->o.r.fmt != t->o.r.fmt || (fmt_find(s->o.r.fmt)->flags & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    if (!rects || !n) {
        RECT r = { 0, 0, (LONG)s->o.r.w, (LONG)s->o.r.h };
        RECT o = r;
        if (pts)
            rc_off(&o, pts[0].x, pts[0].y);
        return dc_hr(be_copy(t->o.r.surf, &o, s->o.r.surf, &r, 0));
    }
    for (UINT i = 0; i < n; i++) {
        RECT o = rects[i];
        if (pts)
            rc_set(&o, pts[i].x, pts[i].y, pts[i].x + rects[i].right - rects[i].left,
                   pts[i].y + rects[i].bottom - rects[i].top);
        HRESULT hr = be_copy(t->o.r.surf, &o, s->o.r.surf, &rects[i], 0);
        if (FAILED(hr))
            return hr;
    }
    return D3D_OK;
}

static HRESULT WINAPI UpdateTexture(IDirect3DDevice8 *This, IDirect3DBaseTexture8 *src, IDirect3DBaseTexture8 *dst)
{
    if (!src || !dst)
        return D3DERR_INVALIDCALL;
    return tex_update((struct tex *)src, (struct tex *)dst, ((struct tex *)dst)->o.r.levels);
}

static HRESULT WINAPI GetFrontBuffer(IDirect3DDevice8 *This, IDirect3DSurface8 *dst)
{
    struct dev *d = DEV(This);
    if (!dst || surf_from(dst)->o.r.fmt != D3DFMT_A8R8G8B8)
        return D3DERR_INVALIDCALL;
    return dc_hr(be_copy(surf_from(dst)->o.r.surf, NULL, be_front(d->dc.be), NULL, 0));
}

static HRESULT WINAPI SetRenderTarget(IDirect3DDevice8 *This, IDirect3DSurface8 *rt, IDirect3DSurface8 *ds)
{
    struct dev *d = DEV(This);
    struct surf *r = rt ? surf_from(rt) : d->rt, *z = ds ? surf_from(ds) : NULL;
    if (!(r->o.r.usage & D3DUSAGE_RENDERTARGET) || r->o.c.dev != d || (z && z->o.c.dev != d))
        return D3DERR_INVALIDCALL;
    if (z && (!(z->o.r.usage & D3DUSAGE_DEPTHSTENCIL) || z->o.r.w < r->o.r.w || z->o.r.h < r->o.r.h))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, r->o.r.surf, z ? z->o.r.surf : NULL);
    if (FAILED(hr))
        return D3DERR_INVALIDCALL;
    set_targets(d, r, z);
    full_viewport(d, r);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTarget(IDirect3DDevice8 *This, IDirect3DSurface8 **out)
{
    return give_surface(DEV(This)->rt, out);
}

/* state blocks: tokens are the block's handle */
static struct dc_block **find_block(struct dev *d, DWORD h)
{
    struct dc_block **b = &d->dc.blocks;
    while (*b && (*b)->handle != h)
        b = &(*b)->next;
    return b;
}

static DWORD add_block(struct dev *d, struct dc_block *b)
{
    b->handle = d->dc.next_block++;
    b->next = d->dc.blocks;
    d->dc.blocks = b;
    return b->handle;
}

static HRESULT WINAPI BeginStateBlock(IDirect3DDevice8 *This) { return dc_hr(dc_begin_block(&DEV(This)->dc)); }

static HRESULT WINAPI EndStateBlock(IDirect3DDevice8 *This, DWORD *tok)
{
    struct dev *d = DEV(This);
    if (!tok || !d->dc.recording)
        return D3DERR_INVALIDCALL;
    *tok = add_block(d, dc_end_block(&d->dc));
    return D3D_OK;
}

static HRESULT use_block(struct dev *d, DWORD tok, void (*use)(struct dc_dev *, struct dc_block *))
{
    if (!tok)                           /* nothing, and no error */
        return D3D_OK;
    struct dc_block *b = *find_block(d, tok);
    if (!b || d->dc.recording)
        return D3DERR_INVALIDCALL;
    use(&d->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI ApplyStateBlock(IDirect3DDevice8 *This, DWORD tok) { return use_block(DEV(This), tok, dc_block_apply); }
static HRESULT WINAPI CaptureStateBlock(IDirect3DDevice8 *This, DWORD tok) { return use_block(DEV(This), tok, dc_block_capture); }

static HRESULT WINAPI DeleteStateBlock(IDirect3DDevice8 *This, DWORD tok)
{
    struct dev *d = DEV(This);
    struct dc_block **link = find_block(d, tok), *b = *link;
    if (!b)
        return D3DERR_INVALIDCALL;
    *link = b->next;
    dc_block_free(&d->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI CreateStateBlock(IDirect3DDevice8 *This, D3DSTATEBLOCKTYPE t, DWORD *tok)
{
    struct dev *d = DEV(This);
    if (!tok || t < D3DSBT_ALL || t > D3DSBT_VERTEXSTATE || d->dc.recording)
        return D3DERR_INVALIDCALL;
    struct dc_block *b = dc_block_new(&d->dc, t);
    if (!b)
        return E_OUTOFMEMORY;
    *tok = add_block(d, b);
    return D3D_OK;
}

static HRESULT WINAPI GetTexture(IDirect3DDevice8 *This, DWORD st, IDirect3DBaseTexture8 **out)
{
    if (!out || st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    *out = held(DEV(This)->dc.st.tex[st]);
    return D3D_OK;
}

static HRESULT WINAPI SetTexture(IDirect3DDevice8 *This, DWORD st, IDirect3DBaseTexture8 *t)
{
    if (st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_texture(&DEV(This)->dc, st, t));
}

/* D3D8 keeps the sampler states with the stage states: the D3D9 one, or 0 */
static DWORD samp8(DWORD t)
{
    static const BYTE samp[DC_TSS] = {
        [D3DTSS_ADDRESSU] = 1, [D3DTSS_ADDRESSV] = 2, [D3DTSS_BORDERCOLOR] = 4, [D3DTSS_MAGFILTER] = 5,
        [D3DTSS_MINFILTER] = 6, [D3DTSS_MIPFILTER] = 7, [D3DTSS_MIPMAPLODBIAS] = 8, [D3DTSS_MAXMIPLEVEL] = 9,
        [D3DTSS_MAXANISOTROPY] = 10, [D3DTSS_ADDRESSW] = 3,
    };
    return samp[t];
}

static HRESULT WINAPI GetTextureStageState(IDirect3DDevice8 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD *v)
{
    struct dev *d = DEV(This);
    if (!v || st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    DWORD s = samp8(t);
    *v = s ? d->dc.st.samp[st][s] : d->dc.st.tss[st][t];
    return D3D_OK;
}

static HRESULT WINAPI SetTextureStageState(IDirect3DDevice8 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v)
{
    struct dev *d = DEV(This);
    if (st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    DWORD s = samp8(t);
    if (s)
        dc_set_samp(&d->dc, st, s, v);
    else
        dc_set_tss(&d->dc, st, t, v);
    return D3D_OK;
}

static HRESULT WINAPI GetInfo(IDirect3DDevice8 *This, DWORD id, void *p, DWORD n) { return id < 4 ? E_FAIL : S_FALSE; }

static HRESULT WINAPI DrawIndexedPrimitive(IDirect3DDevice8 *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT start,
                                           UINT n)
{
    struct dev *d = DEV(This);
    return dc_draw_result(__func__, dc_draw_indexed(&d->dc, pt, d->dc.st.base_vertex, minv, nv, start, n));
}

static HRESULT WINAPI ProcessVertices(IDirect3DDevice8 *This, UINT s, UINT di, UINT n, IDirect3DVertexBuffer8 *dst,
                                      DWORD f)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct obj *o = (struct obj *)dst;
    return dc_draw_result(__func__, dc_process(&DEV(This)->dc, s, di, n, &o->r, o->r.fvf));
}

/* ----------------------------------------------------- vertex shaders */

static void drop_shader(struct shader *v)
{
    if (v->vs)
        dc_vs_unref(v->vs);             /* it owns the declaration */
    else
        dc_decl_unref(v->decl);
    mem_free(v->tokens);
    memset(v, 0, sizeof *v);
}

static void free_shaders(struct dev *d)
{
    for (DWORD i = 0; i < d->nshaders; i++)
        drop_shader(&d->shaders[i]);
    mem_free(d->shaders);
}

/* the D3D8 declaration tokens (D3DVSD_*) -> elements; D3DVSDE_* registers
 * give fixed function its meaning */
static const BYTE reg_usage[17][2] = {
    { DU_POSITION, 0 }, { DU_BLENDWEIGHT, 0 }, { DU_BLENDINDICES, 0 }, { DU_NORMAL, 0 }, { DU_PSIZE, 0 },
    { DU_COLOR, 0 }, { DU_COLOR, 1 }, { DU_TEXCOORD, 0 }, { DU_TEXCOORD, 1 }, { DU_TEXCOORD, 2 },
    { DU_TEXCOORD, 3 }, { DU_TEXCOORD, 4 }, { DU_TEXCOORD, 5 }, { DU_TEXCOORD, 6 }, { DU_TEXCOORD, 7 },
    { DU_POSITION, 1 }, { DU_NORMAL, 1 },
};

static struct dc_decl *parse_decl(const DWORD *t, DWORD *ntok)
{
    struct dc_decl *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->ref = 1;
    int stream = 0;
    WORD off = 0;
    DWORD i = 0;
    for (; i < 4096; i++) {
        DWORD k = t[i];
        DWORD type = k >> 29;
        if (k == 0xFFFFFFFF || type == 7)
            break;
        switch (type) {
        case 0:                         /* NOP */
            break;
        case 1:                         /* STREAM */
            if (k & 0x10000000)
                goto bad;               /* tessellator stream */
            stream = (int)(k & 15);
            off = 0;
            break;
        case 2:                         /* STREAMDATA */
            if (k & 0x10000000) {       /* SKIP */
                off = (WORD)(off + ((k >> 16) & 15) * 4);
                break;
            }
            {
                DWORD dt = (k >> 16) & 15, reg = k & 31;
                if (dt > DT_SHORT4 || reg >= 17 || d->n >= DECL_MAX)
                    goto bad;
                struct dc_elem *e = &d->e[d->n++];
                e->stream = (BYTE)stream;
                e->type = (BYTE)dt;
                e->reg = (BYTE)reg;
                e->usage = reg_usage[reg][0];
                e->index = reg_usage[reg][1];
                e->offset = off;
                off = (WORD)(off + decl_size(dt));
            }
            break;
        case 3:                         /* TESSELLATOR */
            goto bad;
        case 4: {                       /* CONSTMEM */
            DWORD cnt = (k >> 25) & 15, addr = k & 127;
            if (d->nconst || cnt > 16 || addr + cnt > 96)
                goto bad;
            d->const_base = (int)addr;
            d->nconst = (int)cnt;
            memcpy(d->defconst, &t[i + 1], cnt * 16);
            i += cnt * 4;
            break;
        }
        case 5: {                       /* EXT: skip its data */
            i += (k >> 24) & 31;
            break;
        }
        default:
            goto bad;
        }
    }
    if (i >= 4096)
        goto bad;
    *ntok = i + 1;
    decl_finish(d);
    return d;
bad:
    mem_free(d);
    return NULL;
}

/* a free handle (0 is never used) */
static struct shader *new_slot(struct dev *d)
{
    for (DWORD i = 1; i < d->nshaders; i++)
        if (!d->shaders[i].decl)
            return &d->shaders[i];
    DWORD old = d->nshaders, n = old ? old * 2 : 16;
    struct shader *t = mem_alloc(sizeof *t * n);
    if (!t)
        return NULL;
    memcpy(t, d->shaders, sizeof *t * old);
    mem_free(d->shaders);
    d->shaders = t;
    d->nshaders = n;
    return &t[old ? old : 1];
}

static HRESULT WINAPI CreateVertexShader(IDirect3DDevice8 *This, const DWORD *decl, const DWORD *code, DWORD *h,
                                         DWORD usage)
{
    struct dev *d = DEV(This);
    if (!decl || !h)
        return D3DERR_INVALIDCALL;
    DWORD ntok = 0;
    struct dc_decl *dl = parse_decl(decl, &ntok);
    if (!dl)
        return D3DERR_INVALIDCALL;
    struct dc_vs *vs = NULL;
    for (int i = 0; !code && i < dl->n; i++)
        if (dl->e[i].reg == D3DVSDE_NORMAL && dl->e[i].type != DT_FLOAT3) {
            mem_free(dl);               /* the fixed function takes no other normals */
            return D3DERR_INVALIDCALL;
        }
    if (code) {
        const char *err = NULL;
        vs = mem_alloc(sizeof *vs);
        if (!vs || vs_create(vs, code, 0xFFFE0101, &err)) {
            DCTRACE("CreateVertexShader: %s\n", err ? err : "out of memory");
            mem_free(vs);
            mem_free(dl);
            return D3DERR_INVALIDCALL;
        }
        vs->ref = 1;
        vs->decl = dl;                  /* the shader owns the declaration's reference */
    }
    struct shader *v = new_slot(d);
    if (!v) {
        drop_shader(&(struct shader){ .vs = vs, .decl = dl });
        return E_OUTOFMEMORY;
    }
    v->vs = vs;
    v->decl = dl;
    v->tokens = mem_alloc(ntok * 4);
    if (v->tokens) {
        memcpy(v->tokens, decl, ntok * 4);
        v->ntokens = ntok;
    }
    *h = (DWORD)(v - d->shaders) << 1 | 1;
    return D3D_OK;
}

static struct shader *vs_of(struct dev *d, DWORD h)
{
    DWORD i = h >> 1;
    return (h & 1) && i && i < d->nshaders && d->shaders[i].decl ? &d->shaders[i] : NULL;
}

static HRESULT WINAPI SetVertexShader(IDirect3DDevice8 *This, DWORD h)
{
    struct dev *d = DEV(This);
    const struct shader *v = h & 1 ? vs_of(d, h) : NULL;
    if ((h & 1) && !v)
        return D3DERR_INVALIDCALL;
    dc_set_vs(&d->dc, v ? v->vs : NULL);
    dc_set_decl(&d->dc, v && !v->vs ? v->decl : NULL);
    dc_set_fvf(&d->dc, v ? 0 : h);
    dc_set_vs_handle(&d->dc, h);
    return D3D_OK;
}

static HRESULT WINAPI GetVertexShader(IDirect3DDevice8 *This, DWORD *h)
{
    if (!h)
        return D3DERR_INVALIDCALL;
    *h = DEV(This)->dc.st.vs_handle;
    return D3D_OK;
}

static HRESULT WINAPI DeleteVertexShader(IDirect3DDevice8 *This, DWORD h)
{
    struct dev *d = DEV(This);
    struct shader *v = vs_of(d, h);
    if (!v)
        return D3DERR_INVALIDCALL;
    drop_shader(v);
    if (d->dc.st.vs_handle == h)
        d->dc.st.vs_handle = 0;
    return D3D_OK;
}

static HRESULT WINAPI SetVertexShaderConstant(IDirect3DDevice8 *This, DWORD r, const void *v, DWORD n)
{
    if (!v || r + n > 96)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT WINAPI GetVertexShaderConstant(IDirect3DDevice8 *This, DWORD r, void *v, DWORD n)
{
    if (!v || r + n > 96)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_get_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT copy_out(const void *src, DWORD size, void *data, DWORD *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    if (!data) {
        *n = size;
        return D3D_OK;
    }
    if (*n < size)
        return D3DERR_INVALIDCALL;
    memcpy(data, src, size);
    *n = size;
    return D3D_OK;
}

static HRESULT WINAPI GetVertexShaderDeclaration(IDirect3DDevice8 *This, DWORD h, void *data, DWORD *n)
{
    struct shader *v = vs_of(DEV(This), h);
    if (!v || !v->tokens)
        return D3DERR_INVALIDCALL;
    return copy_out(v->tokens, v->ntokens * 4, data, n);
}

static HRESULT WINAPI GetVertexShaderFunction(IDirect3DDevice8 *This, DWORD h, void *data, DWORD *n)
{
    struct shader *v = vs_of(DEV(This), h);
    if (!v)
        return D3DERR_INVALIDCALL;
    if (!v->vs) {
        if (n)
            *n = 0;
        return D3D_OK;
    }
    return copy_out(v->vs->code, v->vs->code_len * 4, data, n);
}

static HRESULT WINAPI SetStreamSource(IDirect3DDevice8 *This, UINT n, IDirect3DVertexBuffer8 *vb, UINT stride)
{
    if (n >= 16)
        return D3DERR_INVALIDCALL;
    struct dc_dev *dc = &DEV(This)->dc;
    dc_set_stream(dc, n, vb, 0, vb ? stride : dc_stream_stride(dc, n));
    return D3D_OK;
}

static HRESULT WINAPI GetStreamSource(IDirect3DDevice8 *This, UINT n, IDirect3DVertexBuffer8 **vb, UINT *stride)
{
    struct dev *d = DEV(This);
    if (n >= 16 || !vb || !stride)
        return D3DERR_INVALIDCALL;
    *vb = held(d->dc.st.vb[n]);
    *stride = d->dc.st.stride[n];
    return D3D_OK;
}

static HRESULT WINAPI SetIndices(IDirect3DDevice8 *This, IDirect3DIndexBuffer8 *ib, UINT base)
{
    dc_set_indices(&DEV(This)->dc, ib, (int)base);
    return D3D_OK;
}

static HRESULT WINAPI GetIndices(IDirect3DDevice8 *This, IDirect3DIndexBuffer8 **ib, UINT *base)
{
    struct dev *d = DEV(This);
    if (!ib || !base)
        return D3DERR_INVALIDCALL;
    *ib = held(d->dc.st.ib);
    *base = (UINT)d->dc.st.base_vertex;
    return D3D_OK;
}

/* no pixel shaders: PixelShaderVersion is 0, as on DX7 class hardware */
static HRESULT WINAPI CreatePixelShader(IDirect3DDevice8 *This, const DWORD *code, DWORD *h)
{
    if (h)
        *h = 0;
    return D3DERR_INVALIDCALL;
}

static HRESULT WINAPI SetPixelShader(IDirect3DDevice8 *This, DWORD h) { return h ? D3DERR_INVALIDCALL : D3D_OK; }

static HRESULT WINAPI GetPixelShader(IDirect3DDevice8 *This, DWORD *h)
{
    if (!h)
        return D3DERR_INVALIDCALL;
    *h = 0;
    return D3D_OK;
}

static HRESULT WINAPI DeletePixelShader(IDirect3DDevice8 *This, DWORD h) { return D3DERR_INVALIDCALL; }

static HRESULT WINAPI SetPixelShaderConstant(IDirect3DDevice8 *This, DWORD r, const void *v, DWORD n)
{
    if (!v || r + n > 8)
        return D3DERR_INVALIDCALL;
    memcpy(DEV(This)->psc[r], v, n * 16);
    return D3D_OK;
}

static HRESULT WINAPI GetPixelShaderConstant(IDirect3DDevice8 *This, DWORD r, void *v, DWORD n)
{
    if (!v || r + n > 8)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->psc[r], n * 16);
    return D3D_OK;
}

static HRESULT WINAPI GetPixelShaderFunction(IDirect3DDevice8 *This, DWORD h, void *d, DWORD *n) { return D3DERR_INVALIDCALL; }

const IDirect3DDevice8Vtbl dev_vt = {
    QueryInterface, AddRef, Release, TestCooperativeLevel, GetAvailableTextureMem, ResourceManagerDiscardBytes,
    GetDirect3D, Dev_GetDeviceCaps, GetDisplayMode, GetCreationParameters, SetCursorProperties, SetCursorPosition,
    ShowCursor_, CreateAdditionalSwapChain, Reset, Present, GetBackBuffer, GetRasterStatus, SetGammaRamp,
    GetGammaRamp, CreateTexture, CreateVolumeTexture, CreateCubeTexture, CreateVertexBuffer, CreateIndexBuffer,
    CreateRenderTarget, CreateDepthStencilSurface, CreateImageSurface, CopyRects, UpdateTexture, GetFrontBuffer,
    SetRenderTarget, GetRenderTarget, GetDepthStencilSurface, BeginScene, EndScene, Clear, SetTransform,
    GetTransform, MultiplyTransform, SetViewport, GetViewport, SetMaterial, GetMaterial, SetLight, GetLight,
    LightEnable, GetLightEnable, SetClipPlane, GetClipPlane, SetRenderState, GetRenderState, BeginStateBlock,
    EndStateBlock, ApplyStateBlock, CaptureStateBlock, DeleteStateBlock, CreateStateBlock, SetClipStatus,
    GetClipStatus, GetTexture, SetTexture, GetTextureStageState, SetTextureStageState, ValidateDevice, GetInfo,
    Dev_SetPaletteEntries, Dev_GetPaletteEntries, SetCurrentTexturePalette, GetCurrentTexturePalette, DrawPrimitive,
    DrawIndexedPrimitive, DrawPrimitiveUP, DrawIndexedPrimitiveUP, ProcessVertices, CreateVertexShader,
    SetVertexShader, GetVertexShader, DeleteVertexShader, SetVertexShaderConstant, GetVertexShaderConstant,
    GetVertexShaderDeclaration, GetVertexShaderFunction, SetStreamSource, GetStreamSource, SetIndices, GetIndices,
    CreatePixelShader, SetPixelShader, GetPixelShader, DeletePixelShader, SetPixelShaderConstant,
    GetPixelShaderConstant, GetPixelShaderFunction, DrawRectPatch, DrawTriPatch, DeletePatch,
};
