/* D3D8.DLL: surfaces, textures, vertex and index buffers, swap chains.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d8i.h"

/* ----------------------------------------------------------- private data */

HRESULT priv_set(struct priv **l, REFGUID g, const void *data, DWORD size, DWORD flags)
{
    if (!g || (!data && size))
        return D3DERR_INVALIDCALL;
    priv_free(l, g);
    if (flags & D3DSPD_IUNKNOWN)
        size = sizeof(IUnknown *);
    struct priv *p = mem_alloc(sizeof *p + size);
    if (!p)
        return E_OUTOFMEMORY;
    p->g = *g;
    p->size = size;
    p->flags = flags;
    memcpy(p->data, (flags & D3DSPD_IUNKNOWN) ? (const void *)&data : data, size);
    if (flags & D3DSPD_IUNKNOWN)
        IUnknown_AddRef((IUnknown *)data);
    p->next = *l;
    *l = p;
    return D3D_OK;
}

HRESULT priv_get(struct priv **l, REFGUID g, void *data, DWORD *size)
{
    if (!g || !size)
        return D3DERR_INVALIDCALL;
    for (struct priv *p = *l; p; p = p->next)
        if (IsEqualGUID(&p->g, g)) {
            if (!data) {
                *size = p->size;
                return D3D_OK;
            }
            if (*size < p->size) {
                *size = p->size;
                return D3DERR_MOREDATA;
            }
            memcpy(data, p->data, p->size);
            if (p->flags & D3DSPD_IUNKNOWN)
                IUnknown_AddRef(*(IUnknown **)p->data);
            *size = p->size;
            return D3D_OK;
        }
    return D3DERR_NOTFOUND_;
}

HRESULT priv_free(struct priv **l, REFGUID g)
{
    for (struct priv **pp = l; *pp; pp = &(*pp)->next)
        if (IsEqualGUID(&(*pp)->g, g)) {
            struct priv *p = *pp;
            *pp = p->next;
            if (p->flags & D3DSPD_IUNKNOWN)
                IUnknown_Release(*(IUnknown **)p->data);
            mem_free(p);
            return D3D_OK;
        }
    return D3DERR_NOTFOUND_;
}

void priv_clear(struct priv **l)
{
    while (*l)
        priv_free(l, &(*l)->g);
}

/* ------------------------------------------------------ the common parts */

#define OBJ(t) ((struct obj8 *)(t))

static HRESULT WINAPI o_GetDevice(void *This, IDirect3DDevice8 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &OBJ(This)->dev->iface;
    IDirect3DDevice8_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI o_SetPrivateData(void *This, REFGUID g, const void *d, DWORD n, DWORD f)
{
    return priv_set(&OBJ(This)->priv, g, d, n, f);
}
static HRESULT WINAPI o_GetPrivateData(void *This, REFGUID g, void *d, DWORD *n) { return priv_get(&OBJ(This)->priv, g, d, n); }
static HRESULT WINAPI o_FreePrivateData(void *This, REFGUID g) { return priv_free(&OBJ(This)->priv, g); }
static DWORD WINAPI o_SetPriority(void *This, DWORD p)
{
    DWORD o = OBJ(This)->r.priority;
    OBJ(This)->r.priority = p;
    return o;
}
static DWORD WINAPI o_GetPriority(void *This) { return OBJ(This)->r.priority; }
static void WINAPI o_PreLoad(void *This) { }

/* A resource lives while the program or the device holds it. Public
 * references hold the device (as GetDevice's does); the device's own
 * bindings (SetTexture, SetStreamSource, SetRenderTarget) do not, so a
 * device whose program released everything goes away. */
ULONG obj_addref(struct obj8 *o)
{
    LONG r = InterlockedIncrement(&o->ref);
    if (r == 1)
        IDirect3DDevice8_AddRef(&o->dev->iface);
    return (ULONG)r;
}

ULONG obj_release(struct obj8 *o)
{
    if (o->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&o->ref);
    if (!r) {
        struct dev8 *d = o->dev;
        if (!o->binds && o->destroy)
            o->destroy(o);
        IDirect3DDevice8_Release(&d->iface);
    }
    return (ULONG)r;
}

void obj_bind(struct obj8 *o) { o->binds++; }

void obj_unbind(struct obj8 *o)
{
    if (--o->binds <= 0) {
        o->binds = 0;
        if (!o->ref && o->destroy)
            o->destroy(o);
    }
}

static void obj_init(struct obj8 *o, const void *vt, struct dev8 *d, void (*destroy)(struct obj8 *))
{
    o->vtbl = vt;
    o->ref = 1;
    o->dev = d;
    o->destroy = destroy;
    IDirect3DDevice8_AddRef(&d->iface);
}

static void obj_done(struct obj8 *o)
{
    priv_clear(&o->priv);
    mem_free(o);
}

/* ---------------------------------------------------------------- surfaces */

static HRESULT WINAPI s_QueryInterface(IDirect3DSurface8 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DSurface8)) {
        *out = This;
        IDirect3DSurface8_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI s_AddRef(IDirect3DSurface8 *This)
{
    struct surf8 *s = surf8_from(This);
    if (s->container)
        return obj_addref(s->container);
    return obj_addref(&s->o);
}

static void surf_destroy(struct obj8 *o)
{
    be_surf_release(o->r.surf);
    obj_done(o);
}

static ULONG WINAPI s_Release(IDirect3DSurface8 *This)
{
    struct surf8 *s = surf8_from(This);
    if (s->container)
        return obj_release(s->container);
    return obj_release(&s->o);
}

static HRESULT WINAPI s_GetContainer(IDirect3DSurface8 *This, REFIID riid, void **out)
{
    struct surf8 *s = surf8_from(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    if (s->container)
        return IUnknown_QueryInterface((IUnknown *)s->container, riid, out);
    return IDirect3DDevice8_QueryInterface(&s->o.dev->iface, riid, out);
}

static HRESULT WINAPI s_GetDesc(IDirect3DSurface8 *This, D3DSURFACE_DESC *d)
{
    struct surf8 *s = surf8_from(This);
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)s->o.r.fmt;
    d->Type = D3DRTYPE_SURFACE;
    d->Usage = s->o.r.usage;
    d->Pool = (D3DPOOL)s->o.r.pool;
    d->Size = fmt_pitch(s->o.r.fmt, s->o.r.w) * s->o.r.h;
    d->MultiSampleType = D3DMULTISAMPLE_NONE;
    d->Width = s->o.r.w;
    d->Height = s->o.r.h;
    return D3D_OK;
}

static HRESULT WINAPI s_LockRect(IDirect3DSurface8 *This, D3DLOCKED_RECT *lr, const RECT *r, DWORD flags)
{
    struct surf8 *s = surf8_from(This);
    if (!lr)
        return D3DERR_INVALIDCALL;
    if (r && (r->left < 0 || r->top < 0 || r->right > (LONG)s->o.r.w || r->bottom > (LONG)s->o.r.h ||
              r->left >= r->right || r->top >= r->bottom))
        return D3DERR_INVALIDCALL;
    if (s->o.r.lock_count)
        return D3DERR_INVALIDCALL;
    void *bits;
    int pitch;
    HRESULT hr = be_lock(s->o.r.surf, r, (flags & D3DLOCK_READONLY) != 0, &bits, &pitch);
    if (FAILED(hr)) {
        lr->pBits = NULL;
        lr->Pitch = 0;
        return D3DERR_INVALIDCALL;
    }
    lr->pBits = bits;
    lr->Pitch = pitch;
    s->o.r.lock_count = 1;
    return D3D_OK;
}

static HRESULT WINAPI s_UnlockRect(IDirect3DSurface8 *This)
{
    struct surf8 *s = surf8_from(This);
    if (!s->o.r.lock_count)
        return D3DERR_INVALIDCALL;
    be_unlock(s->o.r.surf);
    s->o.r.lock_count = 0;
    return D3D_OK;
}

const IDirect3DSurface8Vtbl surf8_vt = {
    s_QueryInterface, s_AddRef, s_Release, (void *)o_GetDevice, (void *)o_SetPrivateData,
    (void *)o_GetPrivateData, (void *)o_FreePrivateData, s_GetContainer, s_GetDesc, s_LockRect, s_UnlockRect,
};

struct surf8 *surf8_new(struct dev8 *d, be_surf *bs, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool, int implicit)
{
    struct surf8 *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->o.vtbl = &surf8_vt;
    s->o.dev = d;
    s->o.r.type = RES_SURFACE;
    s->o.r.surf = bs;
    s->o.r.w = w;
    s->o.r.h = h;
    s->o.r.fmt = fmt;
    s->o.r.usage = usage;
    s->o.r.pool = pool;
    s->o.r.levels = 1;
    s->implicit = implicit;
    if (!implicit) {               /* implicit ones the device frees itself */
        s->o.ref = 1;
        s->o.destroy = surf_destroy;
        IDirect3DDevice8_AddRef(&d->iface);
    }
    return s;
}

HRESULT surf8_create(struct dev8 *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool,
                     IDirect3DSurface8 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f)
        return D3DERR_INVALIDCALL;
    if (kind == BE_DEPTH && !(f->flags & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    if (kind == BE_TARGET && !(f->flags & FI_TARGET))
        return D3DERR_INVALIDCALL;
    if (kind == BE_PLAIN && (f->flags & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    HRESULT hr;
    be_surf *bs = be_surf_create(d->dc.be, w, h, fmt, kind, 1, &hr);
    if (!bs)
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : hr == DC_OUTOFVIDEOMEMORY ? D3DERR_OUTOFVIDEOMEMORY
                                                                               : D3DERR_NOTAVAILABLE;
    struct surf8 *s = surf8_new(d, bs, w, h, fmt, usage, pool, 0);
    if (!s) {
        be_surf_release(bs);
        return E_OUTOFMEMORY;
    }
    *out = (IDirect3DSurface8 *)s;
    return D3D_OK;
}

/* ---------------------------------------------------------------- textures */

#define TEX(t) ((struct tex8 *)(t))

static HRESULT WINAPI t_QueryInterface(IDirect3DTexture8 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DResource8) ||
        IsEqualGUID(riid, &IID_IDirect3DBaseTexture8) || IsEqualGUID(riid, &IID_IDirect3DTexture8)) {
        *out = This;
        IDirect3DTexture8_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI t_AddRef(IDirect3DTexture8 *This) { return obj_addref(&TEX(This)->o); }

static void tex_destroy(struct obj8 *o)
{
    struct tex8 *t = (struct tex8 *)o;
    for (DWORD i = 0; i < t->o.r.levels; i++)
        mem_free(t->levels[i]);         /* level surfaces live with the top one */
    mem_free(t->levels);
    be_surf_release(t->o.r.surf);
    obj_done(&t->o);
}

static ULONG WINAPI t_Release(IDirect3DTexture8 *This) { return obj_release(&TEX(This)->o); }

static D3DRESOURCETYPE WINAPI t_GetType(IDirect3DTexture8 *This) { return D3DRTYPE_TEXTURE; }
static DWORD WINAPI t_SetLOD(IDirect3DTexture8 *This, DWORD lod)
{
    struct tex8 *t = TEX(This);
    DWORD o = t->o.r.lod;
    if (t->o.r.pool == D3DPOOL_MANAGED)
        t->o.r.lod = lod < t->o.r.levels ? lod : t->o.r.levels - 1;
    return o;
}
static DWORD WINAPI t_GetLOD(IDirect3DTexture8 *This) { return TEX(This)->o.r.lod; }
static DWORD WINAPI t_GetLevelCount(IDirect3DTexture8 *This) { return TEX(This)->o.r.levels; }

static HRESULT WINAPI t_GetLevelDesc(IDirect3DTexture8 *This, UINT l, D3DSURFACE_DESC *d)
{
    struct tex8 *t = TEX(This);
    if (l >= t->o.r.levels)
        return D3DERR_INVALIDCALL;
    return s_GetDesc((IDirect3DSurface8 *)t->levels[l], d);
}

static HRESULT WINAPI t_GetSurfaceLevel(IDirect3DTexture8 *This, UINT l, IDirect3DSurface8 **out)
{
    struct tex8 *t = TEX(This);
    if (!out || l >= t->o.r.levels)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)t->levels[l];
    IDirect3DSurface8_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI t_LockRect(IDirect3DTexture8 *This, UINT l, D3DLOCKED_RECT *lr, const RECT *r, DWORD f)
{
    struct tex8 *t = TEX(This);
    if (l >= t->o.r.levels)
        return D3DERR_INVALIDCALL;
    return s_LockRect((IDirect3DSurface8 *)t->levels[l], lr, r, f);
}

static HRESULT WINAPI t_UnlockRect(IDirect3DTexture8 *This, UINT l)
{
    struct tex8 *t = TEX(This);
    if (l >= t->o.r.levels)
        return D3DERR_INVALIDCALL;
    return s_UnlockRect((IDirect3DSurface8 *)t->levels[l]);
}

static HRESULT WINAPI t_AddDirtyRect(IDirect3DTexture8 *This, const RECT *r) { return D3D_OK; }

const IDirect3DTexture8Vtbl tex8_vt = {
    t_QueryInterface, t_AddRef, t_Release, (void *)o_GetDevice, (void *)o_SetPrivateData, (void *)o_GetPrivateData,
    (void *)o_FreePrivateData, (void *)o_SetPriority, (void *)o_GetPriority, (void *)o_PreLoad, t_GetType,
    t_SetLOD, t_GetLOD, t_GetLevelCount, t_GetLevelDesc, t_GetSurfaceLevel, t_LockRect, t_UnlockRect,
    t_AddDirtyRect,
};

HRESULT tex8_create(struct dev8 *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                    IDirect3DTexture8 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f || !(f->flags & FI_TEXTURE) || pool > D3DPOOL_SYSTEMMEM)
        return D3DERR_INVALIDCALL;
    if ((usage & D3DUSAGE_RENDERTARGET) && (!(f->flags & FI_TARGET) || pool != D3DPOOL_DEFAULT))
        return D3DERR_INVALIDCALL;
    if (usage & D3DUSAGE_DEPTHSTENCIL)
        return D3DERR_INVALIDCALL;
    UINT full = 1;
    for (UINT m = w > h ? w : h; m > 1; m >>= 1)
        full++;
    if (!levels || levels > full)
        levels = levels ? 0 : full;
    if (!levels)
        return D3DERR_INVALIDCALL;
    HRESULT hr;
    be_surf *bs = be_surf_create(d->dc.be, w, h, fmt, (usage & D3DUSAGE_RENDERTARGET) ? BE_TEXTURE_RT : BE_TEXTURE,
                                 (int)levels, &hr);
    if (!bs)
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_OUTOFVIDEOMEMORY;
    struct tex8 *t = mem_alloc(sizeof *t);
    struct surf8 **lv = mem_alloc(sizeof *lv * levels);
    if (!t || !lv) {
        mem_free(t);
        mem_free(lv);
        be_surf_release(bs);
        return E_OUTOFMEMORY;
    }
    obj_init(&t->o, &tex8_vt, d, tex_destroy);
    t->o.r.type = RES_TEXTURE;
    t->o.r.surf = bs;
    t->o.r.w = w;
    t->o.r.h = h;
    t->o.r.fmt = fmt;
    t->o.r.usage = usage;
    t->o.r.pool = pool;
    t->o.r.levels = levels;
    t->levels = lv;
    for (UINT i = 0; i < levels; i++) {
        struct surf8 *s = mem_alloc(sizeof *s);
        be_surf *ls = be_surf_level(bs, (int)i);
        if (!s || !ls) {
            mem_free(s);
            t->o.r.levels = i;
            t_Release((IDirect3DTexture8 *)t);
            return E_OUTOFMEMORY;
        }
        s->o.vtbl = &surf8_vt;
        s->o.dev = d;
        s->o.r.type = RES_SURFACE;
        s->o.r.surf = ls;
        s->o.r.w = w >> i ? w >> i : 1;
        s->o.r.h = h >> i ? h >> i : 1;
        s->o.r.fmt = fmt;
        s->o.r.usage = usage;
        s->o.r.pool = pool;
        s->container = &t->o;
        s->level = (int)i;
        lv[i] = s;
    }
    *out = (IDirect3DTexture8 *)t;
    return D3D_OK;
}

/* ----------------------------------------------------------------- buffers */

#define BUF(t) ((struct buf8 *)(t))

static HRESULT WINAPI b_QueryInterface(IUnknown *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    int vb = BUF(This)->o.r.type == RES_VB;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DResource8) ||
        IsEqualGUID(riid, vb ? &IID_IDirect3DVertexBuffer8 : &IID_IDirect3DIndexBuffer8)) {
        *out = This;
        obj_addref(&BUF(This)->o);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI b_AddRef(IUnknown *This) { return obj_addref(&BUF(This)->o); }

static void buf_destroy(struct obj8 *o)
{
    mem_free(o->r.mem);
    obj_done(o);
}

static ULONG WINAPI b_Release(IUnknown *This) { return obj_release(&BUF(This)->o); }

static D3DRESOURCETYPE WINAPI b_GetType(IUnknown *This)
{
    return BUF(This)->o.r.type == RES_VB ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER;
}

static HRESULT WINAPI b_Lock(IUnknown *This, UINT off, UINT size, BYTE **data, DWORD flags)
{
    struct buf8 *b = BUF(This);
    if (!data)
        return D3DERR_INVALIDCALL;
    if (off > b->o.r.size || (size && size > b->o.r.size - off)) {
        *data = NULL;
        return D3DERR_INVALIDCALL;
    }
    *data = b->o.r.mem + off;
    b->o.r.lock_count++;
    return D3D_OK;
}

static HRESULT WINAPI b_Unlock(IUnknown *This)
{
    struct buf8 *b = BUF(This);
    if (b->o.r.lock_count)
        b->o.r.lock_count--;
    return D3D_OK;
}

static HRESULT WINAPI vb_GetDesc(IDirect3DVertexBuffer8 *This, D3DVERTEXBUFFER_DESC *d)
{
    struct buf8 *b = BUF(This);
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = D3DFMT_VERTEXDATA;
    d->Type = D3DRTYPE_VERTEXBUFFER;
    d->Usage = b->o.r.usage;
    d->Pool = (D3DPOOL)b->o.r.pool;
    d->Size = b->o.r.size;
    d->FVF = b->o.r.fvf;
    return D3D_OK;
}

static HRESULT WINAPI ib_GetDesc(IDirect3DIndexBuffer8 *This, D3DINDEXBUFFER_DESC *d)
{
    struct buf8 *b = BUF(This);
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)b->o.r.fmt;
    d->Type = D3DRTYPE_INDEXBUFFER;
    d->Usage = b->o.r.usage;
    d->Pool = (D3DPOOL)b->o.r.pool;
    d->Size = b->o.r.size;
    return D3D_OK;
}

#define BUF_COMMON \
    (void *)b_QueryInterface, (void *)b_AddRef, (void *)b_Release, (void *)o_GetDevice, (void *)o_SetPrivateData, \
    (void *)o_GetPrivateData, (void *)o_FreePrivateData, (void *)o_SetPriority, (void *)o_GetPriority, \
    (void *)o_PreLoad, (void *)b_GetType, (void *)b_Lock, (void *)b_Unlock
const IDirect3DVertexBuffer8Vtbl vb8_vt = { BUF_COMMON, vb_GetDesc };
const IDirect3DIndexBuffer8Vtbl ib8_vt = { BUF_COMMON, ib_GetDesc };

HRESULT buf8_create(struct dev8 *d, int index, UINT len, DWORD usage, DWORD x, D3DPOOL pool, void **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!len || pool > D3DPOOL_SYSTEMMEM || (index && x != D3DFMT_INDEX16 && x != D3DFMT_INDEX32))
        return D3DERR_INVALIDCALL;
    struct buf8 *b = mem_alloc(sizeof *b);
    BYTE *mem = mem_alloc(len + 16);
    if (!b || !mem) {
        mem_free(b);
        mem_free(mem);
        return D3DERR_OUTOFVIDEOMEMORY;
    }
    obj_init(&b->o, index ? (const void *)&ib8_vt : (const void *)&vb8_vt, d, buf_destroy);
    b->o.r.type = index ? RES_IB : RES_VB;
    b->o.r.mem = mem;
    b->o.r.size = len;
    b->o.r.usage = usage;
    b->o.r.pool = pool;
    if (index)
        b->o.r.fmt = x;
    else {
        b->o.r.fmt = D3DFMT_VERTEXDATA;
        b->o.r.fvf = x;
    }
    *out = b;
    return D3D_OK;
}

/* -------------------------------------------------------------- swap chains */

#define SWAP(t) ((struct swap8 *)(t))

static HRESULT WINAPI sc_QueryInterface(IDirect3DSwapChain8 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DSwapChain8)) {
        *out = This;
        IDirect3DSwapChain8_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI sc_AddRef(IDirect3DSwapChain8 *This) { return (ULONG)InterlockedIncrement(&SWAP(This)->ref); }

static ULONG WINAPI sc_Release(IDirect3DSwapChain8 *This)
{
    struct swap8 *s = SWAP(This);
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        struct dev8 *d = s->dev;
        if (s->back)
            IDirect3DSurface8_Release((IDirect3DSurface8 *)s->back);
        mem_free(s);
        IDirect3DDevice8_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI sc_Present(IDirect3DSwapChain8 *This, const RECT *src, const RECT *dst, HWND w,
                                 const RGNDATA *dirty)
{
    struct swap8 *s = SWAP(This);
    HRESULT hr = be_present_surface(s->dev->dc.be, s->back->o.r.surf, src, dst, w ? w : s->pp.hDeviceWindow);
    return FAILED(hr) ? (HRESULT)hr : D3D_OK;
}

static HRESULT WINAPI sc_GetBackBuffer(IDirect3DSwapChain8 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out)
{
    struct swap8 *s = SWAP(This);
    if (!out || i)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)s->back;
    IDirect3DSurface8_AddRef(*out);
    return D3D_OK;
}

const IDirect3DSwapChain8Vtbl swap8_vt = { sc_QueryInterface, sc_AddRef, sc_Release, sc_Present, sc_GetBackBuffer };

HRESULT swap8_create(struct dev8 *d, D3DPRESENT_PARAMETERS *pp, IDirect3DSwapChain8 **out)
{
    if (!out || !pp)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!pp->Windowed || !d->pp.Windowed)
        return D3DERR_INVALIDCALL;
    struct be_params p;
    HRESULT hr = pp_to_params(pp, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
    if (FAILED(hr))
        return hr;
    IDirect3DSurface8 *bs = NULL;
    hr = surf8_create(d, p.w, p.h, p.fmt, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, &bs);
    if (FAILED(hr))
        return hr;
    struct swap8 *s = mem_alloc(sizeof *s);
    if (!s) {
        IDirect3DSurface8_Release(bs);
        return E_OUTOFMEMORY;
    }
    s->iface.lpVtbl = (IDirect3DSwapChain8Vtbl *)&swap8_vt;
    s->ref = 1;
    s->dev = d;
    s->back = surf8_from(bs);
    s->pp = *pp;
    IDirect3DDevice8_AddRef(&d->iface);
    *out = &s->iface;
    return D3D_OK;
}
