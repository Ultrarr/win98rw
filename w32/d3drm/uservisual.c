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
#include "objects.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

RM_IMPL(IDirect3DRMUserVisual, d3drm_user_visual)

static void *uv_query(struct d3drm_user_visual *uv, REFIID riid)
{
    if (IsEqualGUID(riid, &IID_IDirect3DRMUserVisual) || IsEqualGUID(riid, &IID_IDirect3DRMVisual)
            || IsEqualGUID(riid, &IID_IDirect3DRMObject) || IsEqualGUID(riid, &IID_IUnknown))
        return &uv->IDirect3DRMUserVisual_iface;
    return NULL;
}

static void uv_destroy(struct d3drm_user_visual *uv)
{
    d3drm_object_cleanup((IDirect3DRMObject *)&uv->IDirect3DRMUserVisual_iface, &uv->obj);
    IDirect3DRM_Release(uv->d3drm);
    free(uv);
}

RM_OBJECT(uv, IDirect3DRMUserVisual, E_NOINTERFACE, uv_query, uv_destroy)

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

static const struct IDirect3DRMUserVisualVtbl uv_vtbl = { RM_OBJECT_VTBL(uv), uv_Init };

struct d3drm_user_visual *d3drm_user_visual_from(IUnknown *iface)
{
    return iface && iface->lpVtbl == (void *)&uv_vtbl
            ? impl_from_IDirect3DRMUserVisual((IDirect3DRMUserVisual *)iface) : NULL;
}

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
