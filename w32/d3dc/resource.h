/* Resources and swap chains, the methods the two front ends share.
 * Included by res8.c and res9.c, which hold the rest and the vtables.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_RESOURCE_H
#define D3DC_RESOURCE_H

/* ------------------------------------------------- objects of a device */

void child_init(struct child *c, const void *vtbl, struct dev *d)
{
    c->vtbl = vtbl;
    c->ref = 1;
    c->dev = d;
    InterlockedIncrement(&d->ref);
}

ULONG WINAPI child_AddRef(void *This)
{
    struct child *c = This;
    LONG r = InterlockedIncrement(&c->ref);
    if (r == 1)
        InterlockedIncrement(&c->dev->ref);
    return (ULONG)r;
}

/* gone: the last public reference went; it frees the object or not */
ULONG child_release(struct child *c, void (*gone)(struct child *c))
{
    if (c->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&c->ref);
    if (!r) {
        DeviceIface *d = &c->dev->iface;
        gone(c);
        d->lpVtbl->Release(d);
    }
    return (ULONG)r;
}

HRESULT WINAPI child_GetDevice(void *This, DeviceIface **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &((struct child *)This)->dev->iface;
    InterlockedIncrement(&((struct child *)This)->dev->ref);
    return D3D_OK;
}

/* ------------------------------------------------- what resources share */

#define OBJ(t) ((struct obj *)(t))

static HRESULT WINAPI o_SetPrivateData(void *This, REFGUID g, const void *d, DWORD n, DWORD f)
{
    return priv_set(&OBJ(This)->priv, g, d, n, f);
}
static HRESULT WINAPI o_GetPrivateData(void *This, REFGUID g, void *d, DWORD *n) { return priv_get(&OBJ(This)->priv, g, d, n); }
static HRESULT WINAPI o_FreePrivateData(void *This, REFGUID g) { return priv_free(&OBJ(This)->priv, g); }
static DWORD WINAPI o_SetPriority(void *This, DWORD p)
{
    struct dc_res *r = &OBJ(This)->r;
    DWORD old = r->priority;
    if (D3D_VER == 8 || r->pool == D3DPOOL_MANAGED)
        r->priority = p;
    return old;
}
static DWORD WINAPI o_GetPriority(void *This) { return OBJ(This)->r.priority; }
static void WINAPI o_PreLoad(void *This) { }

/* A resource lives while the program or the device holds it. Public
 * references hold the device; the device's own bindings (SetTexture,
 * SetStreamSource, SetRenderTarget) do not, so a device whose program
 * released everything goes away. */
static void obj_gone(struct child *c)
{
    struct obj *o = OBJ(c);
    if (!o->binds && o->destroy)
        o->destroy(o);
}

ULONG WINAPI obj_Release(void *This) { return child_release(This, obj_gone); }

void obj_bind(void *o) { OBJ(o)->binds++; }

void obj_unbind(void *This)
{
    struct obj *o = This;
    if (--o->binds <= 0) {
        o->binds = 0;
        if (!o->c.ref)
            obj_gone(&o->c);
    }
}

static void obj_done(struct obj *o)
{
    priv_clear(&o->priv);
    mem_free(o);
}

/* ---------------------------------------------------------------- surfaces */

static HRESULT WINAPI s_QueryInterface(SurfaceIface *This, REFIID riid, void **out)
{
#if D3D_VER == 8
    return QUERY(&IID_IDirect3DSurface8);       /* not a resource yet */
#else
    return QUERY(&IID_IDirect3DResource9, &IID_IDirect3DSurface9);
#endif
}

/* A texture's level gives its references to the texture. A back buffer has
 * its own, which hold the device, not the swap chain (Wine's device tests). */
static ULONG WINAPI s_AddRef(SurfaceIface *This)
{
    struct obj *t = surf_from(This)->container;
    return child_AddRef(t ? (void *)t : This);
}

static ULONG WINAPI s_Release(SurfaceIface *This)
{
    struct obj *t = surf_from(This)->container;
    return obj_Release(t ? (void *)t : This);
}

/* its texture, its swap chain (Direct3D 9) or the device */
static HRESULT WINAPI s_GetContainer(SurfaceIface *This, REFIID riid, void **out)
{
    struct surf *s = surf_from(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    void *c = s->container ? (void *)s->container : s->swap ? (void *)s->swap : &s->o.c.dev->iface;
    return IUnknown_QueryInterface((IUnknown *)c, riid, out);
}

static HRESULT WINAPI s_GetDesc(SurfaceIface *This, D3DSURFACE_DESC *d)
{
    const struct dc_res *r = &OBJ(This)->r;
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)r->fmt;
    d->Type = D3DRTYPE_SURFACE;
    d->Usage = r->usage;
    d->Pool = (D3DPOOL)r->pool;
#if D3D_VER == 8
    d->Size = fmt_pitch(r->fmt, r->w) * r->h;
#else
    d->MultiSampleQuality = 0;
#endif
    d->MultiSampleType = D3DMULTISAMPLE_NONE;
    d->Width = r->w;
    d->Height = r->h;
    return D3D_OK;
}

static HRESULT WINAPI s_LockRect(SurfaceIface *This, D3DLOCKED_RECT *lr, const RECT *rc, DWORD flags)
{
    struct surf *s = surf_from(This);
    struct dc_res *r = &s->o.r;
    if (!lr)
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 9)
        *lr = (D3DLOCKED_RECT){ 0 };
    if (rc && (rc->left < 0 || rc->top < 0 || rc->right > (LONG)r->w || rc->bottom > (LONG)r->h || rc_empty(rc)))
        return D3DERR_INVALIDCALL;
    if (r->lock_count || s->dc)
        return D3DERR_INVALIDCALL;
    void *bits;
    int pitch;
    if (FAILED(be_lock(r->surf, rc, (flags & D3DLOCK_READONLY) != 0, &bits, &pitch))) {
        *lr = (D3DLOCKED_RECT){ 0 };
        return D3DERR_INVALIDCALL;
    }
    lr->pBits = bits;
    lr->Pitch = pitch;
    r->lock_count = 1;
    return D3D_OK;
}

static HRESULT WINAPI s_UnlockRect(SurfaceIface *This)
{
    struct surf *s = surf_from(This);
    if (!s->o.r.lock_count)
        return D3DERR_INVALIDCALL;
    be_unlock(s->o.r.surf);
    s->o.r.lock_count = 0;
#if D3D_VER == 9
    if (s->container && !s->level)
        tex_autogen((struct tex *)s->container);
#endif
    return D3D_OK;
}

static void surf_destroy(struct obj *o)
{
    be_surf_release(o->r.surf);
    obj_done(o);
}

/* implicit ones have no reference yet, and the device frees them itself */
struct surf *surf_new(struct dev *d, int implicit)
{
    struct surf *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->o.r.type = RES_SURFACE;
    s->o.r.levels = 1;
    s->implicit = implicit;
    if (implicit) {
        s->o.c.vtbl = &surf_vt;
        s->o.c.dev = d;
    } else {
        child_init(&s->o.c, &surf_vt, d);
        s->o.destroy = surf_destroy;
    }
    return s;
}

void surf_set(struct surf *s, be_surf *bs, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool)
{
    struct dc_res *r = &s->o.r;
    r->surf = bs;
    r->w = w;
    r->h = h;
    r->fmt = fmt;
    r->usage = usage;
    r->pool = pool;
}

HRESULT surf_create(struct dev *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool, SurfaceIface **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f || pool > D3DPOOL_SCRATCH)
        return D3DERR_INVALIDCALL;
    int depth = (f->flags & FI_DEPTH) != 0;
    if (depth != (kind == BE_DEPTH) || (kind == BE_TARGET && !(f->flags & FI_TARGET)))
        return D3DERR_INVALIDCALL;
    HRESULT hr;
    dc_send_textures(&d->dc);
    be_surf *bs = be_surf_create(d->dc.be, w, h, fmt, kind, 1, &hr);
    if (!bs)
        return dc_create_result(hr);
    struct surf *s = surf_new(d, 0);
    if (!s) {
        be_surf_release(bs);
        return E_OUTOFMEMORY;
    }
    surf_set(s, bs, w, h, fmt, usage, pool);
    *out = (SurfaceIface *)s;
    return D3D_OK;
}

/* ---------------------------------------------------------------- textures */

#define TEX(t) ((struct tex *)(t))

static HRESULT WINAPI t_QueryInterface(TextureIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DResource), &DX(IID_IDirect3DBaseTexture), &DX(IID_IDirect3DTexture));
}

static D3DRESOURCETYPE WINAPI t_GetType(TextureIface *This) { return D3DRTYPE_TEXTURE; }
static DWORD WINAPI t_GetLevelCount(TextureIface *This) { return TEX(This)->shown; }
static DWORD WINAPI t_GetLOD(TextureIface *This) { return TEX(This)->o.r.lod; }

static DWORD WINAPI t_SetLOD(TextureIface *This, DWORD lod)
{
    struct tex *t = TEX(This);
    DWORD old = t->o.r.lod;
    if (t->o.r.pool == D3DPOOL_MANAGED)
        t->o.r.lod = lod < t->shown ? lod : t->shown - 1;
    return old;
}

static SurfaceIface *texture_level(TextureIface *This, UINT level)
{
    return level < TEX(This)->shown ? (SurfaceIface *)&TEX(This)->levels[level] : NULL;
}

static HRESULT WINAPI t_GetLevelDesc(TextureIface *This, UINT level, D3DSURFACE_DESC *desc)
{
    SurfaceIface *s = texture_level(This, level);
    return s ? s_GetDesc(s, desc) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI t_GetSurfaceLevel(TextureIface *This, UINT level, SurfaceIface **out)
{
    SurfaceIface *s = texture_level(This, level);
    if (!s || !out)
        return D3DERR_INVALIDCALL;
    *out = s;
    s_AddRef(s);
    return D3D_OK;
}

static HRESULT WINAPI t_LockRect(TextureIface *This, UINT level, D3DLOCKED_RECT *lr, const RECT *r, DWORD flags)
{
    SurfaceIface *s = texture_level(This, level);
    return s ? s_LockRect(s, lr, r, flags) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI t_UnlockRect(TextureIface *This, UINT level)
{
    SurfaceIface *s = texture_level(This, level);
    return s ? s_UnlockRect(s) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI t_AddDirtyRect(TextureIface *This, const RECT *r) { return D3D_OK; }

static void tex_destroy(struct obj *o)
{
    for (DWORD i = 0; i < o->r.levels; i++)
        priv_clear(&TEX(o)->levels[i].o.priv);
    surf_destroy(o);
}

/* A level holds its texture alive. Allocate all wrappers with their owner
 * and walk the DirectDraw attachments once, in decreasing size order.
 * The caller publishes the COM object only after the entire chain exists. */
static HRESULT build_texture(struct dev *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt,
                             D3DPOOL pool, struct tex **out)
{
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f || !(f->flags & FI_TEXTURE) || pool > D3DPOOL_SCRATCH || (usage & D3DUSAGE_DEPTHSTENCIL))
        return D3DERR_INVALIDCALL;
    int target = (usage & D3DUSAGE_RENDERTARGET) != 0;
    if (target && (!(f->flags & FI_TARGET) || pool != D3DPOOL_DEFAULT))
        return D3DERR_INVALIDCALL;

    UINT full = 1;
    for (UINT m = w > h ? w : h; m > 1; m >>= 1)
        full++;
    if (levels > full)
        return D3DERR_INVALIDCALL;
    if (!levels)
        levels = full;

    HRESULT hr;
    dc_send_textures(&d->dc);
    be_surf *level = be_surf_create(d->dc.be, w, h, fmt, target ? BE_TEXTURE_RT : BE_TEXTURE, (int)levels, &hr);
    if (!level)
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_OUTOFVIDEOMEMORY;
    struct tex *t = mem_alloc(sizeof *t + levels * sizeof t->levels[0]);
    if (!t) {
        be_surf_release(level);
        return E_OUTOFMEMORY;
    }
    t->o.r = (struct dc_res){ .type = RES_TEXTURE, .surf = level, .fmt = fmt, .w = w, .h = h,
                              .usage = usage, .pool = pool, .levels = levels };
    for (UINT i = 0; i < levels; i++) {
        if (i)
            level = be_next_mip(level);
        if (!level) {
            be_surf_release(t->o.r.surf);
            mem_free(t);
            return E_OUTOFMEMORY;
        }
        struct surf *s = &t->levels[i];
        s->o.c.vtbl = &surf_vt;
        s->o.c.dev = d;
        s->o.r.type = RES_SURFACE;
        surf_set(s, level, w, h, fmt, usage, pool);
        s->container = &t->o;
        s->level = (int)i;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    *out = t;
    return D3D_OK;
}

HRESULT tex_create(struct dev *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                   TextureIface **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    DWORD autogen = 0;
#if D3D_VER == 9
    if (fmt == D3DFMT_P8 || ((usage & D3DUSAGE_DYNAMIC) && pool == D3DPOOL_MANAGED))
        return D3DERR_INVALIDCALL;
    autogen = usage & D3DUSAGE_AUTOGENMIPMAP;
    if (autogen && (pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH || levels > 1))
        return D3DERR_INVALIDCALL;
    if (autogen)
        levels = 0;     /* allocate the whole chain but expose only level zero */
#endif
    struct tex *t;
    HRESULT hr = build_texture(d, w, h, levels, usage & ~autogen, fmt, pool, &t);
    if (FAILED(hr))
        return hr;
    child_init(&t->o.c, &tex_vt, d);
    t->o.destroy = tex_destroy;
    t->o.r.usage = usage;
    t->shown = autogen ? 1 : t->o.r.levels;
    t->autogen = D3DTEXF_LINEAR;
    *out = (TextureIface *)t;
    return D3D_OK;
}

/* ----------------------------------------------------------------- buffers */

static HRESULT WINAPI b_QueryInterface(void *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DResource),
                 OBJ(This)->r.type == RES_VB ? &DX(IID_IDirect3DVertexBuffer) : &DX(IID_IDirect3DIndexBuffer));
}

static D3DRESOURCETYPE WINAPI b_GetType(void *This)
{
    return OBJ(This)->r.type == RES_VB ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER;
}

static HRESULT WINAPI b_Lock(void *This, UINT off, UINT size, void **data, DWORD flags)
{
    struct dc_res *r = &OBJ(This)->r;
    if (!data)
        return D3DERR_INVALIDCALL;
    if (off > r->size || (size && size > r->size - off)) {
        *data = NULL;
        return D3DERR_INVALIDCALL;
    }
    *data = r->mem + off;
    r->lock_count++;
    return D3D_OK;
}

static HRESULT WINAPI b_Unlock(void *This)
{
    struct dc_res *r = &OBJ(This)->r;
    if (r->lock_count)
        r->lock_count--;
    return D3D_OK;
}

/* D3DVERTEXBUFFER_DESC begins like D3DINDEXBUFFER_DESC and adds the FVF */
static HRESULT WINAPI ib_GetDesc(void *This, D3DINDEXBUFFER_DESC *d)
{
    const struct dc_res *r = &OBJ(This)->r;
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)r->fmt;
    d->Type = b_GetType(This);
    d->Usage = r->usage;
    d->Pool = (D3DPOOL)r->pool;
    d->Size = r->size;
    return D3D_OK;
}

static HRESULT WINAPI vb_GetDesc(void *This, D3DVERTEXBUFFER_DESC *d)
{
    HRESULT hr = ib_GetDesc(This, (D3DINDEXBUFFER_DESC *)d);
    if (SUCCEEDED(hr))
        d->FVF = OBJ(This)->r.fvf;
    return hr;
}

/* the IDirect3DResource part of a vtable after IUnknown */
#define RESOURCE_METHODS \
    (void *)child_GetDevice, (void *)o_SetPrivateData, (void *)o_GetPrivateData, (void *)o_FreePrivateData, \
    (void *)o_SetPriority, (void *)o_GetPriority, (void *)o_PreLoad
#define BUFFER_METHODS \
    (void *)b_QueryInterface, (void *)child_AddRef, (void *)obj_Release, RESOURCE_METHODS, (void *)b_GetType, \
    (void *)b_Lock, (void *)b_Unlock
const DX_VTBL(IDirect3DVertexBuffer) vb_vt = { BUFFER_METHODS, (void *)vb_GetDesc };
const DX_VTBL(IDirect3DIndexBuffer) ib_vt = { BUFFER_METHODS, (void *)ib_GetDesc };

static void buf_destroy(struct obj *o)
{
    mem_free(o->r.mem);
    obj_done(o);
}

HRESULT buf_create(struct dev *d, int index, UINT len, DWORD usage, DWORD x, D3DPOOL pool, void **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!len || pool > D3DPOOL_SYSTEMMEM || (index && x != D3DFMT_INDEX16 && x != D3DFMT_INDEX32))
        return D3DERR_INVALIDCALL;
    struct obj *b = mem_alloc(sizeof *b);
    BYTE *mem = mem_alloc(len + 16);
    if (!b || !mem) {
        mem_free(b);
        mem_free(mem);
        return D3DERR_OUTOFVIDEOMEMORY;
    }
    child_init(&b->c, index ? (const void *)&ib_vt : (const void *)&vb_vt, d);
    b->destroy = buf_destroy;
    b->r = (struct dc_res){ .type = index ? RES_IB : RES_VB, .mem = mem, .size = len, .usage = usage, .pool = pool,
                            .fmt = index ? x : D3DFMT_VERTEXDATA, .fvf = index ? 0 : x };
    *out = b;
    return D3D_OK;
}

/* -------------------------------------------------------------- swap chains */

#define SWAP(t) ((struct swap *)(t))

static HRESULT WINAPI sc_QueryInterface(SwapChainIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DSwapChain));
}

static void swap_gone(struct child *c)
{
    struct swap *s = SWAP(c);
    if (s->implicit)
        return;
    s->back->swap = NULL;               /* the program may still hold it */
    obj_unbind(s->back);
    mem_free(s);
}

static ULONG WINAPI sc_Release(SwapChainIface *This) { return child_release((struct child *)This, swap_gone); }

/* Present of an additional chain */
static HRESULT swap_present(struct swap *s, const RECT *src, const RECT *dst, HWND w)
{
    return dc_hr(be_present_surface(s->c.dev->dc.be, s->back->o.r.surf, src, dst, w ? w : s->pp.hDeviceWindow));
}

/* implicit: the device's (no reference, back buffer set by the device);
 * otherwise an additional windowed chain with its own back buffer */
HRESULT swap_create(struct dev *d, D3DPRESENT_PARAMETERS *pp, int implicit, struct swap **out)
{
    if (!out || !pp)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    SurfaceIface *back = NULL;
    if (!implicit) {
        D3DPRESENT_PARAMETERS np = *pp;
        if (!np.Windowed || !d->pp.Windowed)
            return D3DERR_INVALIDCALL;
        struct be_params p;
        HRESULT hr = pp_to_params(&np, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
        if (SUCCEEDED(hr))
            hr = surf_create(d, p.w, p.h, p.fmt, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, &back);
        if (FAILED(hr))
            return hr;
        /* the chain owns its back buffer: the program's count starts at 0
         * and its last Release leaves the surface (Wine's device test) */
        obj_bind(back);
        obj_Release(back);
        *pp = np;
    }
    struct swap *s = mem_alloc(sizeof *s);
    if (!s) {
        if (back)
            obj_unbind(back);
        return E_OUTOFMEMORY;
    }
    s->back = surf_from(back);
    s->pp = *pp;
    s->implicit = implicit;
    if (implicit) {
        s->c.vtbl = &swap_vt;
        s->c.dev = d;
    } else {
        child_init(&s->c, &swap_vt, d);
#if D3D_VER == 9
        s->back->swap = s;
#endif
    }
    *out = s;
    return D3D_OK;
}

#endif
