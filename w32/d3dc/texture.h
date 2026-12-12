/* Texture methods shared by the two front ends. res8.c and res9.c supply
 * their own SDK types, surface methods and visible level count.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_TEXTURE_H
#define D3DC_TEXTURE_H

static void tex_destroy(ObjectImpl *o)
{
    TextureImpl *t = (TextureImpl *)o;
    for (DWORD i = 0; i < o->r.levels; i++)
        priv_clear(&t->levels[i].o.priv);
    be_surf_release(o->r.surf);
    obj_done(o);
}

static D3DRESOURCETYPE WINAPI t_GetType(TextureIface *This) { return D3DRTYPE_TEXTURE; }
static DWORD WINAPI t_GetLOD(TextureIface *This) { return TEX(This)->o.r.lod; }

static DWORD WINAPI t_SetLOD(TextureIface *This, DWORD lod)
{
    struct dc_res *r = &TEX(This)->o.r;
    DWORD old = r->lod;
    if (r->pool == D3DPOOL_MANAGED) {
        DWORD count = t_GetLevelCount(This);
        r->lod = lod < count ? lod : count - 1;
    }
    return old;
}

static SurfaceIface *texture_level(TextureIface *This, UINT level)
{
    return level < t_GetLevelCount(This) ? (SurfaceIface *)&TEX(This)->levels[level] : NULL;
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

/* A level holds its texture alive. Allocate all wrappers with their owner
 * and walk the DirectDraw attachments once, in decreasing size order.
 * The caller publishes the COM object only after the entire chain exists. */
static HRESULT build_texture(DeviceImpl *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt,
                             D3DPOOL pool, const SurfaceVtbl *vt, TextureImpl **out)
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
    be_surf *root = be_surf_create(d->dc.be, w, h, fmt, target ? BE_TEXTURE_RT : BE_TEXTURE, (int)levels, &hr);
    if (!root)
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_OUTOFVIDEOMEMORY;
    TextureImpl *t = mem_alloc(sizeof *t + levels * sizeof t->levels[0]);
    if (!t) {
        be_surf_release(root);
        return E_OUTOFMEMORY;
    }
    t->o.r = (struct dc_res){ .type = RES_TEXTURE, .surf = root, .fmt = fmt, .w = w, .h = h,
                              .usage = usage, .pool = pool, .levels = levels };
    be_surf *level = root;
    for (UINT i = 0; i < levels; i++) {
        if (i)
            level = be_next_mip(level);
        if (!level) {
            be_surf_release(root);
            mem_free(t);
            return E_OUTOFMEMORY;
        }
        SurfaceImpl *s = &t->levels[i];
        s->o.vtbl = vt;
        s->o.dev = d;
        s->o.r = (struct dc_res){ .type = RES_SURFACE, .surf = level, .fmt = fmt, .w = w, .h = h,
                                  .usage = usage, .pool = pool };
        s->container = &t->o;
        s->level = (int)i;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    *out = t;
    return D3D_OK;
}

#endif
