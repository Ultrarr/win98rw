/* D3DRM.DLL for win98rw: the methods that every interface has the same
 * way, for the objects of our own (the Wine sources write them out).
 *
 * I is an interface, S the object's struct, which holds the interface in
 * the member I_iface; pre begins the names of the functions made.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_RM_OBJECTS_H
#define W98RW_RM_OBJECTS_H
#include "d3drm_private.h"

#define RM_IMPL(I, S) \
static inline struct S *impl_from_##I(I *iface) { return CONTAINING_RECORD(iface, struct S, I##_iface); }

/* IUnknown. query(object, riid) gives the interface asked for or NULL,
 * destroy(object) ends the object; ref is its counter, none the error for
 * an interface it doesn't have */
#define RM_UNKNOWN(pre, I, ref, none, query, destroy) \
static HRESULT WINAPI pre##_QueryInterface(I *iface, REFIID riid, void **out) \
{ \
    TRACE("iface %p, riid %s, out %p.\n", iface, debugstr_guid(riid), out); \
    if (!(*out = query(impl_from_##I(iface), riid))) \
        return none; \
    IUnknown_AddRef((IUnknown *)*out); \
    return S_OK; \
} \
static ULONG WINAPI pre##_AddRef(I *iface) { return InterlockedIncrement(&impl_from_##I(iface)->ref); } \
static ULONG WINAPI pre##_Release(I *iface) \
{ \
    ULONG refs = InterlockedDecrement(&impl_from_##I(iface)->ref); \
    if (!refs) \
        destroy(impl_from_##I(iface)); \
    return refs; \
}

/* IUnknown and IDirect3DRMObject, over the object's struct d3drm_object */
#define RM_OBJECT(pre, I, none, query, destroy) \
RM_UNKNOWN(pre, I, obj.ref, none, query, destroy) \
static HRESULT WINAPI pre##_Clone(I *iface, IUnknown *outer, REFIID iid, void **out) \
{ \
    FIXME("iface %p, outer %p, iid %s, out %p stub!\n", iface, outer, debugstr_guid(iid), out); \
    return E_NOTIMPL; \
} \
static HRESULT WINAPI pre##_AddDestroyCallback(I *iface, D3DRMOBJECTCALLBACK cb, void *ctx) \
{ \
    return d3drm_object_add_destroy_callback(&impl_from_##I(iface)->obj, cb, ctx); \
} \
static HRESULT WINAPI pre##_DeleteDestroyCallback(I *iface, D3DRMOBJECTCALLBACK cb, void *ctx) \
{ \
    return d3drm_object_delete_destroy_callback(&impl_from_##I(iface)->obj, cb, ctx); \
} \
static HRESULT WINAPI pre##_SetAppData(I *iface, DWORD data) \
{ \
    impl_from_##I(iface)->obj.appdata = data; \
    return D3DRM_OK; \
} \
static DWORD WINAPI pre##_GetAppData(I *iface) { return impl_from_##I(iface)->obj.appdata; } \
static HRESULT WINAPI pre##_SetName(I *iface, const char *name) \
{ \
    return d3drm_object_set_name(&impl_from_##I(iface)->obj, name); \
} \
static HRESULT WINAPI pre##_GetName(I *iface, DWORD *size, char *name) \
{ \
    return d3drm_object_get_name(&impl_from_##I(iface)->obj, size, name); \
} \
static HRESULT WINAPI pre##_GetClassName(I *iface, DWORD *size, char *name) \
{ \
    return d3drm_object_get_class_name(&impl_from_##I(iface)->obj, size, name); \
}

/* the first methods of a vtable */
#define RM_UNKNOWN_VTBL(pre) pre##_QueryInterface, pre##_AddRef, pre##_Release
#define RM_OBJECT_VTBL(pre) RM_UNKNOWN_VTBL(pre), pre##_Clone, pre##_AddDestroyCallback, \
    pre##_DeleteDestroyCallback, pre##_SetAppData, pre##_GetAppData, pre##_SetName, pre##_GetName, pre##_GetClassName

#endif
