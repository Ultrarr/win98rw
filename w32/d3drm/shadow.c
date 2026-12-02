/* D3DRM.DLL for win98rw: shadows (IDirect3DRM::CreateShadow).
 *
 * A shadow is a visual: added to a frame, it draws the faces of another
 * visual (a mesh builder or a mesh) flattened onto a plane along the
 * rays of a light, in black. render.c draws it; this file holds the
 * object.
 *
 * Our choices: the plane is in world coordinates; the shadowed visual
 * takes the transform of the frame the shadow is in (normally the frame
 * of the visual itself). The shadow is opaque, or half transparent with
 * D3DRMSHADOW_TRUEALPHA.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3drm_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

static const struct IDirect3DRMShadowVtbl shadow1_vtbl;
static const struct IDirect3DRMShadow2Vtbl shadow2_vtbl;

static inline struct d3drm_shadow *impl_from_IDirect3DRMShadow(IDirect3DRMShadow *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_shadow, IDirect3DRMShadow_iface);
}

static inline struct d3drm_shadow *impl_from_IDirect3DRMShadow2(IDirect3DRMShadow2 *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_shadow, IDirect3DRMShadow2_iface);
}

struct d3drm_shadow *d3drm_shadow_from(IUnknown *iface)
{
    if (!iface)
        return NULL;
    if (iface->lpVtbl == (void *)&shadow2_vtbl)
        return impl_from_IDirect3DRMShadow2((IDirect3DRMShadow2 *)iface);
    if (iface->lpVtbl == (void *)&shadow1_vtbl)
        return impl_from_IDirect3DRMShadow((IDirect3DRMShadow *)iface);
    return NULL;
}

static HRESULT WINAPI shadow2_QueryInterface(IDirect3DRMShadow2 *iface, REFIID riid, void **out)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    TRACE("iface %p, riid %s, out %p.\n", iface, debugstr_guid(riid), out);

    if (IsEqualGUID(riid, &IID_IDirect3DRMShadow2))
        *out = &s->IDirect3DRMShadow2_iface;
    else if (IsEqualGUID(riid, &IID_IDirect3DRMShadow) || IsEqualGUID(riid, &IID_IDirect3DRMVisual)
            || IsEqualGUID(riid, &IID_IDirect3DRMObject) || IsEqualGUID(riid, &IID_IUnknown))
        *out = &s->IDirect3DRMShadow_iface;
    else
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    IUnknown_AddRef((IUnknown *)*out);
    return S_OK;
}

static ULONG WINAPI shadow2_AddRef(IDirect3DRMShadow2 *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMShadow2(iface)->obj.ref);
}

static ULONG WINAPI shadow2_Release(IDirect3DRMShadow2 *iface)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);
    ULONG ref = InterlockedDecrement(&s->obj.ref);
    if (!ref)
    {
        d3drm_object_cleanup((IDirect3DRMObject *)&s->IDirect3DRMShadow_iface, &s->obj);
        if (s->visual)
            IUnknown_Release(s->visual);
        if (s->light)
            IDirect3DRMLight_Release(s->light);
        IDirect3DRM_Release(s->d3drm);
        free(s);
    }
    return ref;
}

static HRESULT WINAPI shadow2_Clone(IDirect3DRMShadow2 *iface, IUnknown *outer, REFIID iid, void **out)
{
    FIXME("iface %p, outer %p, iid %s, out %p stub!\n", iface, outer, debugstr_guid(iid), out);
    return E_NOTIMPL;
}

static HRESULT WINAPI shadow2_AddDestroyCallback(IDirect3DRMShadow2 *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_add_destroy_callback(&impl_from_IDirect3DRMShadow2(iface)->obj, cb, ctx);
}

static HRESULT WINAPI shadow2_DeleteDestroyCallback(IDirect3DRMShadow2 *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_delete_destroy_callback(&impl_from_IDirect3DRMShadow2(iface)->obj, cb, ctx);
}

static HRESULT WINAPI shadow2_SetAppData(IDirect3DRMShadow2 *iface, DWORD data)
{
    impl_from_IDirect3DRMShadow2(iface)->obj.appdata = data;
    return D3DRM_OK;
}

static DWORD WINAPI shadow2_GetAppData(IDirect3DRMShadow2 *iface)
{
    return impl_from_IDirect3DRMShadow2(iface)->obj.appdata;
}

static HRESULT WINAPI shadow2_SetName(IDirect3DRMShadow2 *iface, const char *name)
{
    return d3drm_object_set_name(&impl_from_IDirect3DRMShadow2(iface)->obj, name);
}

static HRESULT WINAPI shadow2_GetName(IDirect3DRMShadow2 *iface, DWORD *size, char *name)
{
    return d3drm_object_get_name(&impl_from_IDirect3DRMShadow2(iface)->obj, size, name);
}

static HRESULT WINAPI shadow2_GetClassName(IDirect3DRMShadow2 *iface, DWORD *size, char *name)
{
    return d3drm_object_get_class_name(&impl_from_IDirect3DRMShadow2(iface)->obj, size, name);
}

static HRESULT WINAPI shadow2_SetVisual(IDirect3DRMShadow2 *iface, IUnknown *visual, DWORD flags)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    TRACE("iface %p, visual %p, flags %#lx.\n", iface, visual, flags);

    if (visual)
        IUnknown_AddRef(visual);
    if (s->visual)
        IUnknown_Release(s->visual);
    s->visual = visual;
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_SetLight(IDirect3DRMShadow2 *iface, IDirect3DRMLight *light, DWORD flags)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    TRACE("iface %p, light %p, flags %#lx.\n", iface, light, flags);

    if (light)
        IDirect3DRMLight_AddRef(light);
    if (s->light)
        IDirect3DRMLight_Release(s->light);
    s->light = light;
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_SetPlane(IDirect3DRMShadow2 *iface, D3DVALUE px, D3DVALUE py, D3DVALUE pz,
        D3DVALUE nx, D3DVALUE ny, D3DVALUE nz, DWORD flags)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);
    float len = sqrtf(nx * nx + ny * ny + nz * nz);

    TRACE("iface %p, flags %#lx.\n", iface, flags);

    if (len == 0.0f)
        return D3DRMERR_BADVALUE;
    s->point.x = px;
    s->point.y = py;
    s->point.z = pz;
    s->normal.x = nx / len;
    s->normal.y = ny / len;
    s->normal.z = nz / len;
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_Init(IDirect3DRMShadow2 *iface, IUnknown *object, IDirect3DRMLight *light,
        D3DVALUE px, D3DVALUE py, D3DVALUE pz, D3DVALUE nx, D3DVALUE ny, D3DVALUE nz)
{
    HRESULT hr;

    TRACE("iface %p, object %p, light %p.\n", iface, object, light);

    if (!object || !light)
        return D3DRMERR_BADVALUE;
    if (FAILED(hr = shadow2_SetPlane(iface, px, py, pz, nx, ny, nz, 0)))
        return hr;
    shadow2_SetVisual(iface, object, 0);
    shadow2_SetLight(iface, light, 0);
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_GetVisual(IDirect3DRMShadow2 *iface, IDirect3DRMVisual **visual)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    if (!visual)
        return D3DRMERR_BADVALUE;
    if ((*visual = (IDirect3DRMVisual *)s->visual))
        IUnknown_AddRef(s->visual);
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_GetLight(IDirect3DRMShadow2 *iface, IDirect3DRMLight **light)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    if (!light)
        return D3DRMERR_BADVALUE;
    if ((*light = s->light))
        IDirect3DRMLight_AddRef(s->light);
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_GetPlane(IDirect3DRMShadow2 *iface, D3DVALUE *px, D3DVALUE *py, D3DVALUE *pz,
        D3DVALUE *nx, D3DVALUE *ny, D3DVALUE *nz)
{
    struct d3drm_shadow *s = impl_from_IDirect3DRMShadow2(iface);

    if (!px || !py || !pz || !nx || !ny || !nz)
        return D3DRMERR_BADVALUE;
    *px = s->point.x;
    *py = s->point.y;
    *pz = s->point.z;
    *nx = s->normal.x;
    *ny = s->normal.y;
    *nz = s->normal.z;
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_GetOptions(IDirect3DRMShadow2 *iface, DWORD *flags)
{
    if (!flags)
        return D3DRMERR_BADVALUE;
    *flags = impl_from_IDirect3DRMShadow2(iface)->options;
    return D3DRM_OK;
}

static HRESULT WINAPI shadow2_SetOptions(IDirect3DRMShadow2 *iface, DWORD flags)
{
    TRACE("iface %p, flags %#lx.\n", iface, flags);

    impl_from_IDirect3DRMShadow2(iface)->options = flags;
    return D3DRM_OK;
}

static const struct IDirect3DRMShadow2Vtbl shadow2_vtbl =
{
    shadow2_QueryInterface,
    shadow2_AddRef,
    shadow2_Release,
    shadow2_Clone,
    shadow2_AddDestroyCallback,
    shadow2_DeleteDestroyCallback,
    shadow2_SetAppData,
    shadow2_GetAppData,
    shadow2_SetName,
    shadow2_GetName,
    shadow2_GetClassName,
    shadow2_Init,
    shadow2_GetVisual,
    shadow2_SetVisual,
    shadow2_GetLight,
    shadow2_SetLight,
    shadow2_GetPlane,
    shadow2_SetPlane,
    shadow2_GetOptions,
    shadow2_SetOptions,
};

#define S2(i) (&impl_from_IDirect3DRMShadow(i)->IDirect3DRMShadow2_iface)

static HRESULT WINAPI shadow1_QueryInterface(IDirect3DRMShadow *iface, REFIID riid, void **out)
{
    return shadow2_QueryInterface(S2(iface), riid, out);
}

static ULONG WINAPI shadow1_AddRef(IDirect3DRMShadow *iface) { return shadow2_AddRef(S2(iface)); }
static ULONG WINAPI shadow1_Release(IDirect3DRMShadow *iface) { return shadow2_Release(S2(iface)); }

static HRESULT WINAPI shadow1_Clone(IDirect3DRMShadow *iface, IUnknown *outer, REFIID iid, void **out)
{
    return shadow2_Clone(S2(iface), outer, iid, out);
}

static HRESULT WINAPI shadow1_AddDestroyCallback(IDirect3DRMShadow *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return shadow2_AddDestroyCallback(S2(iface), cb, ctx);
}

static HRESULT WINAPI shadow1_DeleteDestroyCallback(IDirect3DRMShadow *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return shadow2_DeleteDestroyCallback(S2(iface), cb, ctx);
}

static HRESULT WINAPI shadow1_SetAppData(IDirect3DRMShadow *iface, DWORD data)
{
    return shadow2_SetAppData(S2(iface), data);
}

static DWORD WINAPI shadow1_GetAppData(IDirect3DRMShadow *iface) { return shadow2_GetAppData(S2(iface)); }

static HRESULT WINAPI shadow1_SetName(IDirect3DRMShadow *iface, const char *name)
{
    return shadow2_SetName(S2(iface), name);
}

static HRESULT WINAPI shadow1_GetName(IDirect3DRMShadow *iface, DWORD *size, char *name)
{
    return shadow2_GetName(S2(iface), size, name);
}

static HRESULT WINAPI shadow1_GetClassName(IDirect3DRMShadow *iface, DWORD *size, char *name)
{
    return shadow2_GetClassName(S2(iface), size, name);
}

static HRESULT WINAPI shadow1_Init(IDirect3DRMShadow *iface, IDirect3DRMVisual *visual, IDirect3DRMLight *light,
        D3DVALUE px, D3DVALUE py, D3DVALUE pz, D3DVALUE nx, D3DVALUE ny, D3DVALUE nz)
{
    return shadow2_Init(S2(iface), (IUnknown *)visual, light, px, py, pz, nx, ny, nz);
}

static const struct IDirect3DRMShadowVtbl shadow1_vtbl =
{
    shadow1_QueryInterface,
    shadow1_AddRef,
    shadow1_Release,
    shadow1_Clone,
    shadow1_AddDestroyCallback,
    shadow1_DeleteDestroyCallback,
    shadow1_SetAppData,
    shadow1_GetAppData,
    shadow1_SetName,
    shadow1_GetName,
    shadow1_GetClassName,
    shadow1_Init,
};

HRESULT d3drm_shadow_create(struct d3drm_shadow **out, IDirect3DRM *d3drm)
{
    static const char classname[] = "Shadow";
    struct d3drm_shadow *s;

    if (!(s = calloc(1, sizeof(*s))))
        return E_OUTOFMEMORY;
    s->IDirect3DRMShadow_iface.lpVtbl = &shadow1_vtbl;
    s->IDirect3DRMShadow2_iface.lpVtbl = &shadow2_vtbl;
    s->d3drm = d3drm;
    IDirect3DRM_AddRef(d3drm);
    s->normal.y = 1.0f;
    d3drm_object_init(&s->obj, classname);
    *out = s;
    return D3DRM_OK;
}
