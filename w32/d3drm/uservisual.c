/* D3DRM.DLL for win98rw: user visuals (IDirect3DRM::CreateUserVisual).
 *
 * A visual a program draws itself: added to a frame, it asks the
 * program's callback whether it can be seen in the viewport
 * (D3DRMUSERVISUAL_CANSEE), and if so calls it again to draw with the
 * device's Immediate Mode interface (D3DRMUSERVISUAL_RENDER). render.c
 * makes the calls, inside the scene, with the world, view and projection
 * matrices of the frame and the viewport set; this file holds the object.
 *
 * Written from the DirectX SDK documentation of Direct3D Retained Mode.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3drm_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

static const struct IDirect3DRMUserVisualVtbl uv_vtbl;

static inline struct d3drm_user_visual *impl_from_IDirect3DRMUserVisual(IDirect3DRMUserVisual *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_user_visual, IDirect3DRMUserVisual_iface);
}

struct d3drm_user_visual *d3drm_user_visual_from(IUnknown *iface)
{
    return iface && iface->lpVtbl == (void *)&uv_vtbl
            ? impl_from_IDirect3DRMUserVisual((IDirect3DRMUserVisual *)iface) : NULL;
}

static HRESULT WINAPI uv_QueryInterface(IDirect3DRMUserVisual *iface, REFIID riid, void **out)
{
    TRACE("iface %p, riid %s, out %p.\n", iface, debugstr_guid(riid), out);

    if (!IsEqualGUID(riid, &IID_IDirect3DRMUserVisual) && !IsEqualGUID(riid, &IID_IDirect3DRMVisual)
            && !IsEqualGUID(riid, &IID_IDirect3DRMObject) && !IsEqualGUID(riid, &IID_IUnknown))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG WINAPI uv_AddRef(IDirect3DRMUserVisual *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMUserVisual(iface)->obj.ref);
}

static ULONG WINAPI uv_Release(IDirect3DRMUserVisual *iface)
{
    struct d3drm_user_visual *uv = impl_from_IDirect3DRMUserVisual(iface);
    ULONG ref = InterlockedDecrement(&uv->obj.ref);

    if (!ref)
    {
        d3drm_object_cleanup((IDirect3DRMObject *)iface, &uv->obj);
        IDirect3DRM_Release(uv->d3drm);
        free(uv);
    }
    return ref;
}

static HRESULT WINAPI uv_Clone(IDirect3DRMUserVisual *iface, IUnknown *outer, REFIID iid, void **out)
{
    FIXME("iface %p, outer %p, iid %s, out %p stub!\n", iface, outer, debugstr_guid(iid), out);
    return E_NOTIMPL;
}

static HRESULT WINAPI uv_AddDestroyCallback(IDirect3DRMUserVisual *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_add_destroy_callback(&impl_from_IDirect3DRMUserVisual(iface)->obj, cb, ctx);
}

static HRESULT WINAPI uv_DeleteDestroyCallback(IDirect3DRMUserVisual *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_delete_destroy_callback(&impl_from_IDirect3DRMUserVisual(iface)->obj, cb, ctx);
}

static HRESULT WINAPI uv_SetAppData(IDirect3DRMUserVisual *iface, DWORD data)
{
    impl_from_IDirect3DRMUserVisual(iface)->obj.appdata = data;
    return D3DRM_OK;
}

static DWORD WINAPI uv_GetAppData(IDirect3DRMUserVisual *iface)
{
    return impl_from_IDirect3DRMUserVisual(iface)->obj.appdata;
}

static HRESULT WINAPI uv_SetName(IDirect3DRMUserVisual *iface, const char *name)
{
    return d3drm_object_set_name(&impl_from_IDirect3DRMUserVisual(iface)->obj, name);
}

static HRESULT WINAPI uv_GetName(IDirect3DRMUserVisual *iface, DWORD *size, char *name)
{
    return d3drm_object_get_name(&impl_from_IDirect3DRMUserVisual(iface)->obj, size, name);
}

static HRESULT WINAPI uv_GetClassName(IDirect3DRMUserVisual *iface, DWORD *size, char *name)
{
    return d3drm_object_get_class_name(&impl_from_IDirect3DRMUserVisual(iface)->obj, size, name);
}

static HRESULT WINAPI uv_Init(IDirect3DRMUserVisual *iface, D3DRMUSERVISUALCALLBACK cb, void *ctx)
{
    struct d3drm_user_visual *uv = impl_from_IDirect3DRMUserVisual(iface);

    TRACE("iface %p, cb %p, ctx %p.\n", iface, cb, ctx);

    if (!cb)
        return D3DRMERR_BADVALUE;
    uv->cb = cb;
    uv->ctx = ctx;
    return D3DRM_OK;
}

static const struct IDirect3DRMUserVisualVtbl uv_vtbl =
{
    uv_QueryInterface,
    uv_AddRef,
    uv_Release,
    uv_Clone,
    uv_AddDestroyCallback,
    uv_DeleteDestroyCallback,
    uv_SetAppData,
    uv_GetAppData,
    uv_SetName,
    uv_GetName,
    uv_GetClassName,
    uv_Init,
};

HRESULT d3drm_user_visual_create(struct d3drm_user_visual **out, IDirect3DRM *d3drm)
{
    static const char classname[] = "UserVisual";
    struct d3drm_user_visual *uv;

    if (!(uv = calloc(1, sizeof(*uv))))
        return E_OUTOFMEMORY;
    uv->IDirect3DRMUserVisual_iface.lpVtbl = &uv_vtbl;
    uv->d3drm = d3drm;
    IDirect3DRM_AddRef(d3drm);
    d3drm_object_init(&uv->obj, classname);
    *out = uv;
    return D3DRM_OK;
}
