/* D3D9.DLL: surfaces, textures, vertex and index buffers, swap chains.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d9i.h"

#define OBJ(t) ((struct obj9 *)(t))

/* ------------------------------------------------------ the common parts */

static HRESULT WINAPI o_GetDevice(void *This, IDirect3DDevice9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &OBJ(This)->dev->iface;
    IDirect3DDevice9_AddRef(*out);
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
    if (OBJ(This)->r.pool == D3DPOOL_MANAGED)
        OBJ(This)->r.priority = p;
    return o;
}
static DWORD WINAPI o_GetPriority(void *This) { return OBJ(This)->r.priority; }
static void WINAPI o_PreLoad(void *This) { }

/* A resource lives while the program or the device holds it. Public
 * references hold the device (as GetDevice's does); the device's own
 * bindings (SetTexture, SetStreamSource, SetRenderTarget) do not, so a
 * device whose program released everything goes away. */
ULONG obj9_addref(struct obj9 *o)
{
    LONG r = InterlockedIncrement(&o->ref);
    if (r == 1)
        IDirect3DDevice9_AddRef(&o->dev->iface);
    return (ULONG)r;
}

ULONG obj9_release(struct obj9 *o)
{
    if (o->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&o->ref);
    if (!r) {
        struct dev9 *d = o->dev;
        if (!o->binds && o->destroy)
            o->destroy(o);
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

void obj9_bind(struct obj9 *o) { o->binds++; }

void obj9_unbind(struct obj9 *o)
{
    if (--o->binds <= 0) {
        o->binds = 0;
        if (!o->ref && o->destroy)
            o->destroy(o);
    }
}

static void obj_init(struct obj9 *o, const void *vt, struct dev9 *d, void (*destroy)(struct obj9 *))
{
    o->vtbl = vt;
    o->ref = 1;
    o->dev = d;
    o->destroy = destroy;
    IDirect3DDevice9_AddRef(&d->iface);
}

static void obj_done(struct obj9 *o)
{
    priv_clear(&o->priv);
    mem_free(o);
}

/* ---------------------------------------------------------------- surfaces */

static HRESULT WINAPI s_QueryInterface(IDirect3DSurface9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DResource9) ||
        IsEqualGUID(riid, &IID_IDirect3DSurface9)) {
        *out = This;
        IDirect3DSurface9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI s_AddRef(IDirect3DSurface9 *This)
{
    struct surf9 *s = surf9_from(This);
    if (s->container)
        return obj9_addref(s->container);
    if (s->swap)
        return IDirect3DSwapChain9_AddRef(&s->swap->iface);
    return obj9_addref(&s->o);
}

static void surf_destroy(struct obj9 *o)
{
    be_surf_release(o->r.surf);
    obj_done(o);
}

static ULONG WINAPI s_Release(IDirect3DSurface9 *This)
{
    struct surf9 *s = surf9_from(This);
    if (s->container)
        return obj9_release(s->container);
    if (s->swap)
        return IDirect3DSwapChain9_Release(&s->swap->iface);
    return obj9_release(&s->o);
}

static D3DRESOURCETYPE WINAPI s_GetType(IDirect3DSurface9 *This) { return D3DRTYPE_SURFACE; }

static HRESULT WINAPI s_GetContainer(IDirect3DSurface9 *This, REFIID riid, void **out)
{
    struct surf9 *s = surf9_from(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    if (s->container)
        return IUnknown_QueryInterface((IUnknown *)s->container, riid, out);
    if (s->swap)
        return IDirect3DSwapChain9_QueryInterface(&s->swap->iface, riid, out);
    return IDirect3DDevice9_QueryInterface(&s->o.dev->iface, riid, out);
}

static HRESULT WINAPI s_GetDesc(IDirect3DSurface9 *This, D3DSURFACE_DESC *d)
{
    struct surf9 *s = surf9_from(This);
    if (!d)
        return D3DERR_INVALIDCALL;
    d->Format = (D3DFORMAT)s->o.r.fmt;
    d->Type = D3DRTYPE_SURFACE;
    d->Usage = s->o.r.usage;
    d->Pool = (D3DPOOL)s->o.r.pool;
    d->MultiSampleType = D3DMULTISAMPLE_NONE;
    d->MultiSampleQuality = 0;
    d->Width = s->o.r.w;
    d->Height = s->o.r.h;
    return D3D_OK;
}

static HRESULT WINAPI s_LockRect(IDirect3DSurface9 *This, D3DLOCKED_RECT *lr, const RECT *r, DWORD flags)
{
    struct surf9 *s = surf9_from(This);
    if (!lr)
        return D3DERR_INVALIDCALL;
    lr->pBits = NULL;
    lr->Pitch = 0;
    if (r && (r->left < 0 || r->top < 0 || r->right > (LONG)s->o.r.w || r->bottom > (LONG)s->o.r.h ||
              r->left >= r->right || r->top >= r->bottom))
        return D3DERR_INVALIDCALL;
    if (s->o.r.lock_count || s->dc)
        return D3DERR_INVALIDCALL;
    void *bits;
    int pitch;
    if (FAILED(be_lock(s->o.r.surf, r, (flags & D3DLOCK_READONLY) != 0, &bits, &pitch)))
        return D3DERR_INVALIDCALL;
    lr->pBits = bits;
    lr->Pitch = pitch;
    s->o.r.lock_count = 1;
    return D3D_OK;
}

static HRESULT WINAPI s_UnlockRect(IDirect3DSurface9 *This)
{
    struct surf9 *s = surf9_from(This);
    if (!s->o.r.lock_count)
        return D3DERR_INVALIDCALL;
    be_unlock(s->o.r.surf);
    s->o.r.lock_count = 0;
    if (s->container && !s->level)
        tex9_autogen((struct tex9 *)s->container);
    return D3D_OK;
}

static HRESULT WINAPI s_GetDC(IDirect3DSurface9 *This, HDC *dc)
{
    struct surf9 *s = surf9_from(This);
    if (!dc)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *f = fmt_find(s->o.r.fmt);
    if (s->o.r.lock_count || s->dc || !f || (f->flags & FI_DEPTH) || f->bpp < 16 ||
        (s->o.r.fmt != D3DFMT_R5G6B5 && s->o.r.fmt != D3DFMT_X1R5G5B5 && s->o.r.fmt != D3DFMT_R8G8B8 &&
         s->o.r.fmt != D3DFMT_X8R8G8B8))
        return D3DERR_INVALIDCALL;
    if (FAILED(be_getdc(s->o.r.surf, dc)))
        return D3DERR_INVALIDCALL;
    s->dc = *dc;
    return D3D_OK;
}

static HRESULT WINAPI s_ReleaseDC(IDirect3DSurface9 *This, HDC dc)
{
    struct surf9 *s = surf9_from(This);
    if (!s->dc || dc != s->dc)
        return D3DERR_INVALIDCALL;
    be_releasedc(s->o.r.surf, dc);
    s->dc = NULL;
    return D3D_OK;
}

const IDirect3DSurface9Vtbl surf9_vt = {
    s_QueryInterface, s_AddRef, s_Release, (void *)o_GetDevice, (void *)o_SetPrivateData,
    (void *)o_GetPrivateData, (void *)o_FreePrivateData, (void *)o_SetPriority, (void *)o_GetPriority,
    (void *)o_PreLoad, s_GetType, s_GetContainer, s_GetDesc, s_LockRect, s_UnlockRect, s_GetDC, s_ReleaseDC,
};

struct surf9 *surf9_new(struct dev9 *d, be_surf *bs, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool, int implicit)
{
    struct surf9 *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->o.vtbl = &surf9_vt;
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
        IDirect3DDevice9_AddRef(&d->iface);
    }
    return s;
}

HRESULT surf9_create(struct dev9 *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool,
                     IDirect3DSurface9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f || pool > D3DPOOL_SCRATCH)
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
    struct surf9 *s = surf9_new(d, bs, w, h, fmt, usage, pool, 0);
    if (!s) {
        be_surf_release(bs);
        return E_OUTOFMEMORY;
    }
    *out = (IDirect3DSurface9 *)s;
    return D3D_OK;
}

/* ---------------------------------------------------------------- textures */

#define TEX(t) ((struct tex9 *)(t))

static HRESULT WINAPI t_QueryInterface(IDirect3DTexture9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DResource9) ||
        IsEqualGUID(riid, &IID_IDirect3DBaseTexture9) || IsEqualGUID(riid, &IID_IDirect3DTexture9)) {
        *out = This;
        IDirect3DTexture9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI t_AddRef(IDirect3DTexture9 *This) { return obj9_addref(&TEX(This)->o); }

static void tex_destroy(struct obj9 *o)
{
    struct tex9 *t = (struct tex9 *)o;
    for (DWORD i = 0; i < t->o.r.levels; i++)
        mem_free(t->levels[i]);         /* level surfaces live with the top one */
    mem_free(t->levels);
    be_surf_release(t->o.r.surf);
    obj_done(&t->o);
}

static ULONG WINAPI t_Release(IDirect3DTexture9 *This) { return obj9_release(&TEX(This)->o); }

static D3DRESOURCETYPE WINAPI t_GetType(IDirect3DTexture9 *This) { return D3DRTYPE_TEXTURE; }
static DWORD WINAPI t_SetLOD(IDirect3DTexture9 *This, DWORD lod)
{
    struct tex9 *t = TEX(This);
    DWORD o = t->o.r.lod;
    if (t->o.r.pool == D3DPOOL_MANAGED)
        t->o.r.lod = lod < t->shown ? lod : t->shown - 1;
    return o;
}
static DWORD WINAPI t_GetLOD(IDirect3DTexture9 *This) { return TEX(This)->o.r.lod; }
static DWORD WINAPI t_GetLevelCount(IDirect3DTexture9 *This) { return TEX(This)->shown; }

static HRESULT WINAPI t_SetAutoGenFilterType(IDirect3DTexture9 *This, D3DTEXTUREFILTERTYPE f)
{
    struct tex9 *t = TEX(This);
    if (f == D3DTEXF_NONE || f > D3DTEXF_ANISOTROPIC)
        return D3DERR_INVALIDCALL;
    if (!(t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP))
        return D3DERR_INVALIDCALL;
    t->autogen = f;
    tex9_autogen(t);
    return D3D_OK;
}

static D3DTEXTUREFILTERTYPE WINAPI t_GetAutoGenFilterType(IDirect3DTexture9 *This)
{
    struct tex9 *t = TEX(This);
    return t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP ? t->autogen : D3DTEXF_NONE;
}

/* AUTOGENMIPMAP: the hidden levels from level 0, each from the one above */
void tex9_autogen(struct tex9 *t)
{
    if (!(t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP))
        return;
    for (DWORD i = 1; i < t->o.r.levels; i++)
        be_copy(t->levels[i]->o.r.surf, NULL, t->levels[i - 1]->o.r.surf, NULL, t->autogen != D3DTEXF_POINT);
}

static void WINAPI t_GenerateMipSubLevels(IDirect3DTexture9 *This) { tex9_autogen(TEX(This)); }

static HRESULT WINAPI t_GetLevelDesc(IDirect3DTexture9 *This, UINT l, D3DSURFACE_DESC *d)
{
    struct tex9 *t = TEX(This);
    if (l >= t->shown)
        return D3DERR_INVALIDCALL;
    return s_GetDesc((IDirect3DSurface9 *)t->levels[l], d);
}

static HRESULT WINAPI t_GetSurfaceLevel(IDirect3DTexture9 *This, UINT l, IDirect3DSurface9 **out)
{
    struct tex9 *t = TEX(This);
    if (!out || l >= t->shown)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface9 *)t->levels[l];
    IDirect3DSurface9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI t_LockRect(IDirect3DTexture9 *This, UINT l, D3DLOCKED_RECT *lr, const RECT *r, DWORD f)
{
    struct tex9 *t = TEX(This);
    if (l >= t->shown)
        return D3DERR_INVALIDCALL;
    return s_LockRect((IDirect3DSurface9 *)t->levels[l], lr, r, f);
}

static HRESULT WINAPI t_UnlockRect(IDirect3DTexture9 *This, UINT l)
{
    struct tex9 *t = TEX(This);
    if (l >= t->shown)
        return D3DERR_INVALIDCALL;
    return s_UnlockRect((IDirect3DSurface9 *)t->levels[l]);
}

static HRESULT WINAPI t_AddDirtyRect(IDirect3DTexture9 *This, const RECT *r) { return D3D_OK; }

const IDirect3DTexture9Vtbl tex9_vt = {
    t_QueryInterface, t_AddRef, t_Release, (void *)o_GetDevice, (void *)o_SetPrivateData, (void *)o_GetPrivateData,
    (void *)o_FreePrivateData, (void *)o_SetPriority, (void *)o_GetPriority, (void *)o_PreLoad, t_GetType,
    t_SetLOD, t_GetLOD, t_GetLevelCount, t_SetAutoGenFilterType, t_GetAutoGenFilterType, t_GenerateMipSubLevels,
    t_GetLevelDesc, t_GetSurfaceLevel, t_LockRect, t_UnlockRect, t_AddDirtyRect,
};

HRESULT tex9_create(struct dev9 *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                    IDirect3DTexture9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    const struct fmt_info *f = fmt_find(fmt);
    if (!w || !h || !f || !(f->flags & FI_TEXTURE) || fmt == D3DFMT_P8 || pool > D3DPOOL_SCRATCH)
        return D3DERR_INVALIDCALL;
    if ((usage & D3DUSAGE_RENDERTARGET) && (!(f->flags & FI_TARGET) || pool != D3DPOOL_DEFAULT))
        return D3DERR_INVALIDCALL;
    if ((usage & D3DUSAGE_DEPTHSTENCIL) || ((usage & D3DUSAGE_DYNAMIC) && pool == D3DPOOL_MANAGED))
        return D3DERR_INVALIDCALL;
    UINT full = 1;
    for (UINT m = w > h ? w : h; m > 1; m >>= 1)
        full++;
    int autogen = (usage & D3DUSAGE_AUTOGENMIPMAP) != 0;
    if (autogen && (pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH || levels > 1))
        return D3DERR_INVALIDCALL;
    if (autogen)
        levels = full;
    if (!levels)
        levels = full;
    if (levels > full)
        return D3DERR_INVALIDCALL;
    HRESULT hr;
    be_surf *bs = be_surf_create(d->dc.be, w, h, fmt, (usage & D3DUSAGE_RENDERTARGET) ? BE_TEXTURE_RT : BE_TEXTURE,
                                 (int)levels, &hr);
    if (!bs)
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_OUTOFVIDEOMEMORY;
    struct tex9 *t = mem_alloc(sizeof *t);
    struct surf9 **lv = mem_alloc(sizeof *lv * levels);
    if (!t || !lv) {
        mem_free(t);
        mem_free(lv);
        be_surf_release(bs);
        return E_OUTOFMEMORY;
    }
    obj_init(&t->o, &tex9_vt, d, tex_destroy);
    t->o.r.type = RES_TEXTURE;
    t->o.r.surf = bs;
    t->o.r.w = w;
    t->o.r.h = h;
    t->o.r.fmt = fmt;
    t->o.r.usage = usage;
    t->o.r.pool = pool;
    t->o.r.levels = levels;
    t->levels = lv;
    t->shown = autogen ? 1 : levels;
    t->autogen = D3DTEXF_LINEAR;
    for (UINT i = 0; i < levels; i++) {
        struct surf9 *s = mem_alloc(sizeof *s);
        be_surf *ls = be_surf_level(bs, (int)i);
        if (!s || !ls) {
            mem_free(s);
            t->o.r.levels = i;
            t_Release((IDirect3DTexture9 *)t);
            return E_OUTOFMEMORY;
        }
        s->o.vtbl = &surf9_vt;
        s->o.dev = d;
        s->o.r.type = RES_SURFACE;
        s->o.r.surf = ls;
        s->o.r.w = w >> i ? w >> i : 1;
        s->o.r.h = h >> i ? h >> i : 1;
        s->o.r.fmt = fmt;
        s->o.r.usage = usage & ~(DWORD)D3DUSAGE_AUTOGENMIPMAP;
        s->o.r.pool = pool;
        s->container = &t->o;
        s->level = (int)i;
        lv[i] = s;
    }
    *out = (IDirect3DTexture9 *)t;
    return D3D_OK;
}

/* ----------------------------------------------------------------- buffers */

#define BUF(t) ((struct buf9 *)(t))

static HRESULT WINAPI b_QueryInterface(IUnknown *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    int vb = BUF(This)->o.r.type == RES_VB;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DResource9) ||
        IsEqualGUID(riid, vb ? &IID_IDirect3DVertexBuffer9 : &IID_IDirect3DIndexBuffer9)) {
        *out = This;
        obj9_addref(&BUF(This)->o);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI b_AddRef(IUnknown *This) { return obj9_addref(&BUF(This)->o); }

static void buf_destroy(struct obj9 *o)
{
    mem_free(o->r.mem);
    obj_done(o);
}

static ULONG WINAPI b_Release(IUnknown *This) { return obj9_release(&BUF(This)->o); }

static D3DRESOURCETYPE WINAPI b_GetType(IUnknown *This)
{
    return BUF(This)->o.r.type == RES_VB ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER;
}

static HRESULT WINAPI b_Lock(IUnknown *This, UINT off, UINT size, void **data, DWORD flags)
{
    struct buf9 *b = BUF(This);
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
    struct buf9 *b = BUF(This);
    if (b->o.r.lock_count)
        b->o.r.lock_count--;
    return D3D_OK;
}

static HRESULT WINAPI vb_GetDesc(IDirect3DVertexBuffer9 *This, D3DVERTEXBUFFER_DESC *d)
{
    struct buf9 *b = BUF(This);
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

static HRESULT WINAPI ib_GetDesc(IDirect3DIndexBuffer9 *This, D3DINDEXBUFFER_DESC *d)
{
    struct buf9 *b = BUF(This);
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
const IDirect3DVertexBuffer9Vtbl vb9_vt = { BUF_COMMON, vb_GetDesc };
const IDirect3DIndexBuffer9Vtbl ib9_vt = { BUF_COMMON, ib_GetDesc };

HRESULT buf9_create(struct dev9 *d, int index, UINT len, DWORD usage, DWORD x, D3DPOOL pool, void **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!len || pool > D3DPOOL_SCRATCH || pool == D3DPOOL_SCRATCH ||
        (index && x != D3DFMT_INDEX16 && x != D3DFMT_INDEX32))
        return D3DERR_INVALIDCALL;
    struct buf9 *b = mem_alloc(sizeof *b);
    BYTE *mem = mem_alloc(len + 16);
    if (!b || !mem) {
        mem_free(b);
        mem_free(mem);
        return D3DERR_OUTOFVIDEOMEMORY;
    }
    obj_init(&b->o, index ? (const void *)&ib9_vt : (const void *)&vb9_vt, d, buf_destroy);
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

#define SWAP(t) ((struct swap9 *)(t))

static HRESULT WINAPI sc_QueryInterface(IDirect3DSwapChain9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DSwapChain9)) {
        *out = This;
        IDirect3DSwapChain9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

/* public references hold the device; the implicit chain lives with it */
static ULONG WINAPI sc_AddRef(IDirect3DSwapChain9 *This)
{
    struct swap9 *s = SWAP(This);
    LONG r = InterlockedIncrement(&s->ref);
    if (r == 1)
        IDirect3DDevice9_AddRef(&s->dev->iface);
    return (ULONG)r;
}

static ULONG WINAPI sc_Release(IDirect3DSwapChain9 *This)
{
    struct swap9 *s = SWAP(This);
    if (s->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        struct dev9 *d = s->dev;
        if (!s->implicit) {
            if (s->back) {
                s->back->swap = NULL;
                obj9_unbind(&s->back->o);
            }
            mem_free(s);
        }
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI sc_Present(IDirect3DSwapChain9 *This, const RECT *src, const RECT *dst, HWND w,
                                 const RGNDATA *dirty, DWORD flags)
{
    struct swap9 *s = SWAP(This);
    if (s->implicit)
        return IDirect3DDevice9_Present(&s->dev->iface, src, dst, w, dirty);
    return hr9(be_present_surface(s->dev->dc.be, s->back->o.r.surf, src, dst, w ? w : s->pp.hDeviceWindow));
}

static HRESULT WINAPI sc_GetFrontBufferData(IDirect3DSwapChain9 *This, IDirect3DSurface9 *dst)
{
    struct swap9 *s = SWAP(This);
    if (!dst || surf9_from(dst)->o.r.fmt != D3DFMT_A8R8G8B8)
        return D3DERR_INVALIDCALL;
    be_surf *f = s->implicit ? be_front(s->dev->dc.be) : s->back->o.r.surf;
    return hr9(be_copy(surf9_from(dst)->o.r.surf, NULL, f, NULL, 0));
}

static HRESULT WINAPI sc_GetBackBuffer(IDirect3DSwapChain9 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface9 **out)
{
    struct swap9 *s = SWAP(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i >= s->pp.BackBufferCount)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface9 *)s->back;
    IDirect3DSurface9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI sc_GetRasterStatus(IDirect3DSwapChain9 *This, D3DRASTER_STATUS *r)
{
    DWORD line;
    int vb;
    if (!r)
        return D3DERR_INVALIDCALL;
    if (!be_scanline(SWAP(This)->dev->dc.be, &line, &vb))
        return D3DERR_INVALIDCALL;
    r->InVBlank = vb;
    r->ScanLine = line;
    return D3D_OK;
}

static HRESULT WINAPI sc_GetDisplayMode(IDirect3DSwapChain9 *This, D3DDISPLAYMODE *m)
{
    struct swap9 *s = SWAP(This);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (s->pp.Windowed) {
        struct be_mode bm;
        if (!be_desktop(&bm))
            return D3DERR_NOTAVAILABLE;
        m->Width = bm.w;
        m->Height = bm.h;
        m->RefreshRate = bm.refresh;
        m->Format = (D3DFORMAT)bm.fmt;
    } else {
        m->Width = s->pp.BackBufferWidth;
        m->Height = s->pp.BackBufferHeight;
        m->RefreshRate = s->pp.FullScreen_RefreshRateInHz;
        m->Format = (D3DFORMAT)s->dev->dc.params.fmt;
    }
    return D3D_OK;
}

static HRESULT WINAPI sc_GetDevice(IDirect3DSwapChain9 *This, IDirect3DDevice9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &SWAP(This)->dev->iface;
    IDirect3DDevice9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI sc_GetPresentParameters(IDirect3DSwapChain9 *This, D3DPRESENT_PARAMETERS *pp)
{
    if (!pp)
        return D3DERR_INVALIDCALL;
    *pp = SWAP(This)->pp;
    return D3D_OK;
}

const IDirect3DSwapChain9Vtbl swap9_vt = {
    sc_QueryInterface, sc_AddRef, sc_Release, sc_Present, sc_GetFrontBufferData, sc_GetBackBuffer,
    sc_GetRasterStatus, sc_GetDisplayMode, sc_GetDevice, sc_GetPresentParameters,
};

/* implicit: the device's (no reference, back buffer set by the device);
 * otherwise an additional windowed chain with its own back buffer */
HRESULT swap9_create(struct dev9 *d, D3DPRESENT_PARAMETERS *pp, int implicit, struct swap9 **out)
{
    if (!out || !pp)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    struct surf9 *back = NULL;
    D3DPRESENT_PARAMETERS np = *pp;
    if (!implicit) {
        if (!np.Windowed || !d->pp.Windowed)
            return D3DERR_INVALIDCALL;
        struct be_params p;
        HRESULT hr = pp9_to_params(&np, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
        if (FAILED(hr))
            return hr;
        IDirect3DSurface9 *bs = NULL;
        hr = surf9_create(d, p.w, p.h, p.fmt, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, &bs);
        if (FAILED(hr))
            return hr;
        back = surf9_from(bs);
        /* the chain owns its back buffer: the program's count starts at 0 */
        obj9_bind(&back->o);
        obj9_release(&back->o);
        *pp = np;
    }
    struct swap9 *s = mem_alloc(sizeof *s);
    if (!s) {
        if (back)
            obj9_unbind(&back->o);
        return E_OUTOFMEMORY;
    }
    s->iface.lpVtbl = (IDirect3DSwapChain9Vtbl *)&swap9_vt;
    s->dev = d;
    s->back = back;
    s->pp = np;
    s->implicit = implicit;
    if (!implicit) {
        s->ref = 1;
        IDirect3DDevice9_AddRef(&d->iface);
    }
    *out = s;
    return D3D_OK;
}
