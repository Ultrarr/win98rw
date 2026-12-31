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
    if (r->pool == D3DPOOL_MANAGED)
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

/* a new object goes to the program */
static void obj_made(struct obj *o)
{
    if (o->r.pool == D3DPOOL_DEFAULT)
        InterlockedIncrement(&o->c.dev->defaults);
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
    if (o->r.pool == D3DPOOL_DEFAULT)
        InterlockedDecrement(&o->c.dev->defaults);
    mem_free(o);
}

/* ---------------------------------------------------------------- surfaces */

/* CPU-only resources can hold formats the display device cannot draw.
 * Width and height count pixels, size counts bytes per storage block. */
struct storage_block { UINT w, h, size; };

static struct storage_block storage_block(DWORD fmt)
{
    switch (fmt) {
    case D3DFMT_DXT1:
        return (struct storage_block){ 4, 4, 8 };
    case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5:
        return (struct storage_block){ 4, 4, 16 };
    case D3DFMT_YUY2: case D3DFMT_UYVY:
        return (struct storage_block){ 1, 1, 2 };
    }
    const struct fmt_info *f = fmt_find(fmt);
    return (struct storage_block){ 1, 1, f && (f->flags & FI_TEXTURE) ? f->bpp / 8 : 0 };
}

static UINT storage_pitch(struct storage_block b, UINT w) { return ((w + b.w - 1) / b.w * b.size + 3) & ~3u; }

/* a side of a box begins and ends between blocks, or at the volume's edge */
static int block_side(UINT from, UINT to, UINT size, UINT block)
{
    return from < to && to <= size && !(from % block) && (!(to % block) || to == size);
}

static UINT storage_size(struct storage_block b, UINT w, UINT h)
{
    return storage_pitch(b, w) * ((h + b.h - 1) / b.h);
}

/* SE requires whole DXT blocks at creation, but rounds up each smaller
 * mip level. The side limit also bounds the total allocation. */
static int storage_ok(struct storage_block b, UINT w, UINT h)
{
    return b.size && w && h && w <= 4096 && h <= 4096 && !(w % b.w) && !(h % b.h);
}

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
    d->Size = r->mem ? r->size : fmt_pitch(r->fmt, r->w) * r->h;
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
#if D3D_VER == 8
    if (r->pool == D3DPOOL_DEFAULT) {
        int lockable = 1;
        if (s->container)
            lockable = r->usage & D3DUSAGE_DYNAMIC;
        else if (r->usage & D3DUSAGE_DEPTHSTENCIL)
            lockable = r->fmt == D3DFMT_D16_LOCKABLE;
        else if ((r->usage & D3DUSAGE_RENDERTARGET) && !s->implicit)
            lockable = s->lockable_target;
        if (!lockable) {
            *lr = (D3DLOCKED_RECT){ 0 };
            return D3DERR_INVALIDCALL;
        }
    }
#endif
    const RECT *part = NULL;
    if (D3D_VER == 8 && s->container && s->container->r.type == RES_TEXTURE) {
        if (r->lock_count)
            return D3DERR_INVALIDCALL;  /* and leaves lr */
        part = rc;                      /* takes any rectangle, even one outside */
        rc = NULL;
    } else
        *lr = (D3DLOCKED_RECT){ 0 };
    if (rc && (rc->left < 0 || rc->top < 0 || rc->right > (LONG)r->w || rc->bottom > (LONG)r->h || rc_empty(rc)))
        return D3DERR_INVALIDCALL;
    if (r->lock_count || s->dc ||
        (s->implicit && (r->usage & D3DUSAGE_RENDERTARGET) && !(s->o.c.dev->pp.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)))
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 8 && r->mem) {
        struct storage_block b = storage_block(r->fmt);
        if (rc && (!block_side(rc->left, rc->right, r->w, b.w) ||
                   !block_side(rc->top, rc->bottom, r->h, b.h)))
            return D3DERR_INVALIDCALL;
        /* Texture locks accept partial blocks and use the containing block. */
        const RECT *box = part ? part : rc;
        UINT pitch = storage_pitch(b, r->w);
        UINT offset = box ? (UINT)box->top / b.h * pitch + (UINT)box->left / b.w * b.size : 0;
        lr->Pitch = (INT)pitch;
        lr->pBits = (void *)((ULONG_PTR)r->mem + offset);
        r->lock_count = 1;
        return D3D_OK;
    }
    void *bits;
    int pitch;
    if (FAILED(be_lock(r->surf, rc, (flags & D3DLOCK_READONLY) != 0, &bits, &pitch))) {
        *lr = (D3DLOCKED_RECT){ 0 };
        return D3DERR_INVALIDCALL;
    }
    if (part)
        bits = (BYTE *)bits + part->top * pitch + part->left * (int)fmt_find(r->fmt)->bpp / 8;
    lr->pBits = bits;
    lr->Pitch = pitch;
    r->lock_count = 1;
    return D3D_OK;
}

static HRESULT WINAPI s_UnlockRect(SurfaceIface *This)
{
    struct surf *s = surf_from(This);
    if (!s->o.r.lock_count)
        return D3D_VER == 8 && s->container && s->container->r.type == RES_TEXTURE &&
               s->o.r.pool >= D3DPOOL_SYSTEMMEM ? D3D_OK : D3DERR_INVALIDCALL;
    if (s->o.r.surf)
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
    if (o->r.mem)
        mem_free(o->r.mem);
    else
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
    if (D3D_VER == 8 && !fmt && kind != BE_PLAIN)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (D3D_VER == 8 && !f && kind == BE_PLAIN && pool == D3DPOOL_SYSTEMMEM) {
        struct storage_block b = storage_block(fmt);
        if (!storage_ok(b, w, h))
            return D3DERR_INVALIDCALL;
        UINT size = storage_size(b, w, h);
        BYTE *mem = mem_alloc(size);
        if (!mem)
            return E_OUTOFMEMORY;
        struct surf *s = surf_new(d, 0);
        if (!s) {
            mem_free(mem);
            return E_OUTOFMEMORY;
        }
        surf_set(s, NULL, w, h, fmt, usage, pool);
        s->o.r.mem = mem;
        s->o.r.size = size;
        obj_made(&s->o);
        *out = (SurfaceIface *)s;
        return D3D_OK;
    }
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
    obj_made(&s->o);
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
    if (!s)
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 8 && !surf_from(s)->o.r.lock_count) {
        const struct dc_res *r = &surf_from(s)->o.r;
        if (r->usage & D3DUSAGE_DYNAMIC)
            return D3D_OK;
        if (!r->usage && r->pool < D3DPOOL_SYSTEMMEM)
            return D3DERR_DRIVERINTERNALERROR;
    }
    return s_UnlockRect(s);
}

static HRESULT WINAPI t_AddDirtyRect(TextureIface *This, const RECT *r) { return D3D_OK; }

static void tex_destroy(struct obj *o)
{
    for (DWORD i = 0; i < o->r.levels * TEX(o)->faces; i++)
        priv_clear(&TEX(o)->levels[i].o.priv);
    /* Independent DirectDraw views borrow the storage freed by surf_destroy. */
    if (o->r.mem && o->r.surf)
        for (UINT i = 0; i < o->r.levels * TEX(o)->faces; i++)
            be_surf_release(TEX(o)->levels[i].o.r.surf);
    surf_destroy(o);
}

static UINT full_chain(UINT m)
{
    UINT n = 1;
    for (; m > 1; m >>= 1)
        n++;
    return n;
}

/* A level holds its texture alive. Allocate all wrappers with their owner
 * and walk any DirectDraw attachments once, in decreasing size order.
 * The caller publishes the COM object only after the entire chain exists. */
static HRESULT build_texture(struct dev *d, UINT faces, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt,
                             D3DPOOL pool, struct tex **out)
{
    const struct fmt_info *f = fmt_find(fmt);
    if (D3D_VER == 8 && faces == 6 && pool != D3DPOOL_SCRATCH && (w & (w - 1)))
        return D3DERR_INVALIDCALL;
    int cpu = D3D_VER == 8 && !usage && (pool == D3DPOOL_SCRATCH || (f && pool == D3DPOOL_SYSTEMMEM));
    struct storage_block b = { 0 };
    if (cpu) {
        b = storage_block(fmt);
        if (!storage_ok(b, w, h))
            return D3DERR_INVALIDCALL;
    } else if (!w || !h || !f || !(f->flags & FI_TEXTURE) || pool > D3DPOOL_SCRATCH || (usage & D3DUSAGE_DEPTHSTENCIL))
        return D3DERR_INVALIDCALL;
    int target = (usage & D3DUSAGE_RENDERTARGET) != 0;
    if (target && (!(f->flags & FI_TARGET) || pool != D3DPOOL_DEFAULT ||
                   (D3D_VER == 8 && (usage & D3DUSAGE_DYNAMIC))))
        return D3DERR_INVALIDCALL;

    UINT full = full_chain(w > h ? w : h);
    if (levels > full)
        return D3DERR_INVALIDCALL;
    if (!levels)
        levels = full;

    struct tex *t = mem_alloc(sizeof *t + faces * levels * sizeof t->levels[0]);
    if (!t)
        return E_OUTOFMEMORY;
    be_surf *root = NULL;
    if (!cpu) {
        HRESULT hr;
        dc_send_textures(&d->dc);
        int kind = target ? BE_TEXTURE_RT : BE_TEXTURE;
        root = faces == 6 ? be_cube_create(d->dc.be, w, fmt, kind, (int)levels, &hr)
                          : be_surf_create(d->dc.be, w, h, fmt, kind, (int)levels, &hr);
        if (!root) {
            mem_free(t);
            return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_OUTOFVIDEOMEMORY;
        }
    }
    t->o.r = (struct dc_res){ .type = faces == 6 ? RES_CUBETEXTURE : RES_TEXTURE, .surf = root, .fmt = fmt, .w = w, .h = h,
                              .usage = usage, .pool = pool, .levels = levels };
    t->faces = faces;
    be_surf *level = NULL;
    for (UINT i = 0; i < faces * levels; i++) {
        UINT n = i % levels;
        if (root)
            level = n ? be_next_mip(level) : be_cube_face(root, (int)(i / levels));
        if (root && !level) {
            be_surf_release(t->o.r.surf);
            mem_free(t);
            return E_OUTOFMEMORY;
        }
        struct surf *s = &t->levels[i];
        s->o.c.vtbl = &surf_vt;
        s->o.c.dev = d;
        s->o.r.type = RES_SURFACE;
        surf_set(s, level, w >> n ? w >> n : 1, h >> n ? h >> n : 1, fmt, usage, pool);
        s->container = &t->o;
        s->level = (int)n;
        if (cpu) {
            s->o.r.size = storage_size(b, s->o.r.w, s->o.r.h);
            if (i < levels)
                t->o.r.size += s->o.r.size;
        }
    }
    if (cpu) {
        /* A cube pads each face, never the levels within it. */
        UINT stride = t->o.r.size;
        if (faces == 6)
            stride = (stride + 31) & ~31u;
        t->o.r.size = faces * stride;
        BYTE *mem = mem_alloc(t->o.r.size);
        if (!mem) {
            mem_free(t);
            return E_OUTOFMEMORY;
        }
        t->o.r.mem = mem;
        for (UINT i = 0; i < faces * levels; i++) {
            if (faces == 6 && i % levels == 0)
                mem = t->o.r.mem + (i / levels) * stride;
            struct dc_res *r = &t->levels[i].o.r;
            if (f) {
                HRESULT hr;
                r->surf = be_cpu_level(d->dc.be, r->w, r->h, fmt, mem, &hr);
                if (!r->surf) {
                    while (i)
                        be_surf_release(t->levels[--i].o.r.surf);
                    mem_free(t->o.r.mem);
                    mem_free(t);
                    return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_INVALIDCALL;
                }
            } else
                r->mem = mem;
            mem += r->size;
        }
        t->o.r.surf = t->levels[0].o.r.surf;
    }
    *out = t;
    return D3D_OK;
}

static HRESULT create(struct dev *d, UINT faces, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                      const void *vt, void **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 8 && !fmt)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (usage & D3DUSAGE_WRITEONLY)     /* for buffers only */
        return D3DERR_INVALIDCALL;
    /* P8 is absent from CheckDeviceFormat. SE still permits scratch storage. */
    if (D3D_VER == 8 && fmt == D3DFMT_P8 && pool != D3DPOOL_SCRATCH)
        return D3DERR_INVALIDCALL;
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
    HRESULT hr = build_texture(d, faces, w, h, levels, usage & ~autogen, fmt, pool, &t);
    if (FAILED(hr))
        return hr;
    child_init(&t->o.c, vt, d);
    t->o.destroy = tex_destroy;
    t->o.r.usage = usage;
    t->shown = autogen ? 1 : t->o.r.levels;
    t->autogen = D3DTEXF_LINEAR;
    obj_made(&t->o);
    *out = t;
    return D3D_OK;
}

HRESULT tex_create(struct dev *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                   TextureIface **out)
{
    return create(d, 1, w, h, levels, usage, fmt, pool, &tex_vt, (void **)out);
}

HRESULT tex_update(struct tex *s, struct tex *t, DWORD least)
{
    if (s->o.r.type != t->o.r.type || (t->o.r.type != RES_TEXTURE && t->o.r.type != RES_CUBETEXTURE) ||
        s->o.r.fmt != t->o.r.fmt || s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT)
        return D3DERR_INVALIDCALL;
    DWORD skip = 0;                     /* the source's levels larger than any of the target */
    while (skip < s->shown && s->levels[skip].o.r.w > t->o.r.w)
        skip++;
    if (s->shown - skip < least)
        return D3DERR_INVALIDCALL;
    for (DWORD f = 0; f < t->faces; f++)
        for (DWORD i = 0; i < t->shown && i + skip < s->shown; i++) {
            HRESULT hr = be_copy(t->levels[f * t->o.r.levels + i].o.r.surf, NULL,
                                 s->levels[f * s->o.r.levels + i + skip].o.r.surf, NULL, 0);
            if (FAILED(hr))
                return hr;
        }
    return D3D_OK;
}

/* --------------------------------------------------------------- cube maps */

HRESULT cube_create(struct dev *d, UINT edge, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, CubeIface **out)
{
    if (pool != D3DPOOL_SCRATCH && !cubes_drawn()) {
        if (out)
            *out = NULL;
        return D3DERR_INVALIDCALL;
    }
    return create(d, 6, edge, edge, levels, usage, fmt, pool, &cube_vt, (void **)out);
}

static HRESULT WINAPI ct_QueryInterface(CubeIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DResource), &DX(IID_IDirect3DBaseTexture), &DX(IID_IDirect3DCubeTexture));
}

static D3DRESOURCETYPE WINAPI ct_GetType(CubeIface *This) { return D3DRTYPE_CUBETEXTURE; }

static SurfaceIface *cube_level(CubeIface *This, D3DCUBEMAP_FACES face, UINT level)
{
    struct tex *t = TEX(This);
    return level < t->shown && (DWORD)face < 6 ? (SurfaceIface *)&t->levels[(DWORD)face * t->o.r.levels + level] : NULL;
}

static HRESULT WINAPI ct_GetLevelDesc(CubeIface *This, UINT level, D3DSURFACE_DESC *desc)
{
    SurfaceIface *s = cube_level(This, 0, level);
    return s ? s_GetDesc(s, desc) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI ct_GetCubeMapSurface(CubeIface *This, D3DCUBEMAP_FACES face, UINT level, SurfaceIface **out)
{
    SurfaceIface *s = cube_level(This, face, level);
    if (!s || !out)
        return D3DERR_INVALIDCALL;
    *out = s;
    s_AddRef(s);
    return D3D_OK;
}

static HRESULT WINAPI ct_LockRect(CubeIface *This, D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT *lr, const RECT *r,
                                  DWORD flags)
{
    SurfaceIface *s = cube_level(This, face, level);
    return s ? s_LockRect(s, lr, r, flags) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI ct_UnlockRect(CubeIface *This, D3DCUBEMAP_FACES face, UINT level)
{
    SurfaceIface *s = cube_level(This, face, level);
    return s ? s_UnlockRect(s) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI ct_AddDirtyRect(CubeIface *This, D3DCUBEMAP_FACES face, const RECT *r)
{
    return (DWORD)face < 6 ? D3D_OK : D3DERR_INVALIDCALL;
}

/* --------------------------------------------------------- volume textures */

#define VOL(t) ((struct vol *)(t))
#define VOLTEX(t) ((struct voltex *)(t))

static HRESULT WINAPI v_QueryInterface(VolumeIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DVolume));
}

static ULONG WINAPI v_AddRef(VolumeIface *This) { return child_AddRef(VOL(This)->container); }
static ULONG WINAPI v_Release(VolumeIface *This) { return obj_Release(VOL(This)->container); }

static HRESULT WINAPI v_GetContainer(VolumeIface *This, REFIID riid, void **out)
{
    return out ? IUnknown_QueryInterface((IUnknown *)VOL(This)->container, riid, out) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI v_GetDesc(VolumeIface *This, D3DVOLUME_DESC *d)
{
    const struct dc_res *r = &OBJ(This)->r;
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)r->fmt;
    d->Type = D3DRTYPE_VOLUME;
    d->Usage = r->usage;
    d->Pool = (D3DPOOL)r->pool;
#if D3D_VER == 8
    d->Size = r->size;
#endif
    d->Width = r->w;
    d->Height = r->h;
    d->Depth = VOL(This)->depth;
    return D3D_OK;
}

static HRESULT WINAPI v_LockBox(VolumeIface *This, D3DLOCKED_BOX *lb, const D3DBOX *b, DWORD flags)
{
    struct dc_res *r = &OBJ(This)->r;
    if (!lb)
        return D3DERR_INVALIDCALL;
    struct storage_block k = storage_block(r->fmt);
    if ((D3D_VER == 8 && r->pool == D3DPOOL_DEFAULT && !(r->usage & D3DUSAGE_DYNAMIC)) ||
        r->lock_count || (b && (!block_side(b->Left, b->Right, r->w, k.w) || !block_side(b->Top, b->Bottom, r->h, k.h) ||
                                !block_side(b->Front, b->Back, VOL(This)->depth, 1)))) {
        *lb = (D3DLOCKED_BOX){ 0 };
        return D3DERR_INVALIDCALL;
    }
    lb->RowPitch = (INT)storage_pitch(k, r->w);
    lb->SlicePitch = lb->RowPitch * (INT)((r->h + k.h - 1) / k.h);
    lb->pBits = r->mem;
    if (b)
        lb->pBits = r->mem + b->Front * (DWORD)lb->SlicePitch + b->Top / k.h * (DWORD)lb->RowPitch + b->Left / k.w * k.size;
    r->lock_count = 1;
    return D3D_OK;
}

static HRESULT WINAPI v_UnlockBox(VolumeIface *This)
{
    struct dc_res *r = &OBJ(This)->r;
    if (!r->lock_count)
        return D3DERR_INVALIDCALL;
    r->lock_count = 0;
    return D3D_OK;
}

static HRESULT WINAPI vt_QueryInterface(VolumeTextureIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DResource), &DX(IID_IDirect3DBaseTexture), &DX(IID_IDirect3DVolumeTexture));
}

static D3DRESOURCETYPE WINAPI vt_GetType(VolumeTextureIface *This) { return D3DRTYPE_VOLUMETEXTURE; }

static VolumeIface *volume_level(VolumeTextureIface *This, UINT level)
{
    return level < VOLTEX(This)->shown ? (VolumeIface *)&VOLTEX(This)->levels[level] : NULL;
}

static HRESULT WINAPI vt_GetLevelDesc(VolumeTextureIface *This, UINT level, D3DVOLUME_DESC *desc)
{
    VolumeIface *v = volume_level(This, level);
    return v ? v_GetDesc(v, desc) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI vt_GetVolumeLevel(VolumeTextureIface *This, UINT level, VolumeIface **out)
{
    VolumeIface *v = volume_level(This, level);
    if (!v || !out)
        return D3DERR_INVALIDCALL;
    *out = v;
    v_AddRef(v);
    return D3D_OK;
}

static HRESULT WINAPI vt_LockBox(VolumeTextureIface *This, UINT level, D3DLOCKED_BOX *lb, const D3DBOX *b, DWORD flags)
{
    VolumeIface *v = volume_level(This, level);
    return v ? v_LockBox(v, lb, b, flags) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI vt_UnlockBox(VolumeTextureIface *This, UINT level)
{
    VolumeIface *v = volume_level(This, level);
    return v ? v_UnlockBox(v) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI vt_AddDirtyBox(VolumeTextureIface *This, const D3DBOX *b) { return D3D_OK; }

static void voltex_destroy(struct obj *o)
{
    for (DWORD i = 0; i < o->r.levels; i++)
        priv_clear(&VOLTEX(o)->levels[i].o.priv);
    mem_free(o->r.mem);
    obj_done(o);
}

/* Storage is independent of hardware volume sampling. On DirectX 8.1
 * each side must be a power of two outside the scratch pool. */
HRESULT voltex_create(struct dev *d, UINT w, UINT h, UINT depth, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                      VolumeTextureIface **out)
{
    struct storage_block b = storage_block(fmt);
    if (!out || (D3D_VER == 8 && !fmt))
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!storage_ok(b, w, h) || !depth || depth > 4096 ||
        (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL | D3DUSAGE_WRITEONLY)))
        return D3DERR_INVALIDCALL;
    if (pool != D3DPOOL_SCRATCH && (D3D_VER != 8 || pool > D3DPOOL_SYSTEMMEM || fmt == D3DFMT_P8 ||
            !fmt_find(fmt) ||
            (w & (w - 1)) || (h & (h - 1)) || (depth & (depth - 1))))
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 8 && (usage & D3DUSAGE_DYNAMIC) && (pool == D3DPOOL_MANAGED || pool == D3DPOOL_SCRATCH))
        return D3DERR_INVALIDCALL;
    UINT m = w > h ? w : h, full = full_chain(m > depth ? m : depth);
    if (levels > full)
        return D3DERR_INVALIDCALL;
    if (!levels)
        levels = full;
    struct voltex *t = mem_alloc(sizeof *t + levels * sizeof t->levels[0]);
    if (!t)
        return E_OUTOFMEMORY;
    ULONGLONG total = 0;
    for (UINT i = 0; i < levels; i++) {
        struct vol *v = &t->levels[i];
        v->o.c.vtbl = &vol_vt;
        v->o.c.dev = d;
        v->container = &t->o;
        v->depth = depth >> i ? depth >> i : 1;
        v->o.r = (struct dc_res){ .type = RES_VOLUME, .fmt = fmt, .w = w >> i ? w >> i : 1, .h = h >> i ? h >> i : 1,
                                  .usage = usage, .pool = pool, .levels = 1 };
        ULONGLONG size = (ULONGLONG)storage_size(b, v->o.r.w, v->o.r.h) * v->depth;
        v->o.r.size = (DWORD)size;
        total += size;
    }
    BYTE *mem = total < 0x40000000 ? mem_alloc((DWORD)total) : NULL;
    if (!mem) {
        mem_free(t);
        return E_OUTOFMEMORY;
    }
    t->o.r = (struct dc_res){ .type = RES_VOLUMETEXTURE, .mem = mem, .fmt = fmt, .w = w, .h = h, .usage = usage,
                              .pool = pool, .levels = levels };
    for (UINT i = 0; i < levels; i++) {
        t->levels[i].o.r.mem = mem;
        mem += t->levels[i].o.r.size;
    }
    child_init(&t->o.c, &voltex_vt, d);
    t->o.destroy = voltex_destroy;
    t->shown = levels;
    obj_made(&t->o);
    *out = (VolumeTextureIface *)t;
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
    if (!len || pool > D3DPOOL_SYSTEMMEM || (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) || (index && x != D3DFMT_INDEX16 && x != D3DFMT_INDEX32))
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
    obj_made(b);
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
    D3DPRESENT_PARAMETERS np = *pp;
    if (!implicit) {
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
        pp_written(pp, &np);
        pp = &np;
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
