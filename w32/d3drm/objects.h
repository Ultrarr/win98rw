/* D3DRM.DLL for win98rw: the methods that every interface has the same
 * way (Wine writes them out) and those that are not there yet.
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

/* a method that programs find in the vtable but that does nothing yet */
#define RM_STUB(name, args) \
static HRESULT WINAPI name args \
{ \
    FIXME("stub!\n"); \
    return E_NOTIMPL; \
}

/* QueryInterface from a list of RM_IIDs: the interface X of an object S is
 * its member Y_iface; none is the error for an interface it doesn't have */
struct rm_iid
{
    const GUID *iid;
    SIZE_T at;
};
HRESULT d3drm_query(void *object, const struct rm_iid *iids, unsigned count, HRESULT none, REFIID riid, void **out);

#define RM_IID(S, X, Y) { &IID_##X, offsetof(struct S, Y##_iface) }
#define RM_QUERY(pre, I, none, ...) \
static HRESULT WINAPI pre##_QueryInterface(I *iface, REFIID riid, void **out) \
{ \
    static const struct rm_iid iids[] = { __VA_ARGS__ }; \
    TRACE("iface %p, riid %s, out %p.\n", iface, debugstr_guid(riid), out); \
    return d3drm_query(impl_from_##I(iface), iids, ARRAY_SIZE(iids), none, riid, out); \
}

#define RM_ADDREF(pre, I, ref) \
static ULONG WINAPI pre##_AddRef(I *iface) { return InterlockedIncrement(&impl_from_##I(iface)->ref); }

/* IUnknown: ref is the object's counter, destroy(object) ends it; then
 * QueryInterface's error and RM_IIDs */
#define RM_UNKNOWN(pre, I, ref, destroy, ...) \
RM_QUERY(pre, I, __VA_ARGS__) \
RM_ADDREF(pre, I, ref) \
static ULONG WINAPI pre##_Release(I *iface) \
{ \
    ULONG refs = InterlockedDecrement(&impl_from_##I(iface)->ref); \
    if (!refs) \
        destroy(impl_from_##I(iface)); \
    return refs; \
}

/* IDirect3DRMObject, over the object's struct d3drm_object */
#define RM_OBJECT_METHODS(pre, I) \
RM_STUB(pre##_Clone, (I *iface, IUnknown *outer, REFIID iid, void **out)) \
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

/* both */
#define RM_OBJECT(pre, I, destroy, ...) \
RM_UNKNOWN(pre, I, obj.ref, destroy, __VA_ARGS__) \
RM_OBJECT_METHODS(pre, I)

/* the first methods of a vtable */
#define RM_UNKNOWN_VTBL(pre) pre##_QueryInterface, pre##_AddRef, pre##_Release
#define RM_OBJECT_VTBL(pre) RM_UNKNOWN_VTBL(pre), pre##_Clone, pre##_AddDestroyCallback, \
    pre##_DeleteDestroyCallback, pre##_SetAppData, pre##_GetAppData, pre##_SetName, pre##_GetName, pre##_GetClassName

/* an array object A of interfaces E: struct pre, pre_alloc(count) with room
 * for the items, pre_new(count, items) with a reference to each */
#define RM_ARRAY(pre, A, E) \
struct pre \
{ \
    A A##_iface; \
    LONG ref; \
    DWORD size; \
    E *items[]; \
}; \
RM_IMPL(A, pre) \
static void pre##_free(struct pre *array) \
{ \
    while (array->size--) \
        E##_Release(array->items[array->size]); \
    free(array); \
} \
RM_UNKNOWN(pre, A, ref, pre##_free, E_NOINTERFACE, { &IID_##A, 0 }, { &IID_IUnknown, 0 }) \
static DWORD WINAPI pre##_GetSize(A *iface) { return impl_from_##A(iface)->size; } \
static HRESULT WINAPI pre##_GetElement(A *iface, DWORD index, E **element) \
{ \
    struct pre *array = impl_from_##A(iface); \
    if (!element) \
        return D3DRMERR_BADVALUE; \
    *element = index < array->size ? array->items[index] : NULL; \
    if (!*element) \
        return D3DRMERR_BADVALUE; \
    E##_AddRef(*element); \
    return D3DRM_OK; \
} \
static struct pre *pre##_alloc(DWORD count) \
{ \
    static const struct A##Vtbl vtbl = \
            { pre##_QueryInterface, pre##_AddRef, pre##_Release, pre##_GetSize, pre##_GetElement }; \
    struct pre *array = calloc(1, sizeof(*array) + count * sizeof(*array->items)); \
    if (array) \
    { \
        array->A##_iface.lpVtbl = &vtbl; \
        array->ref = 1; \
        array->size = count; \
    } \
    return array; \
} \
static inline A *pre##_new(DWORD count, E **items) \
{ \
    struct pre *array = pre##_alloc(count); \
    if (!array) \
        return NULL; \
    while (count--) \
    { \
        array->items[count] = items[count]; \
        E##_AddRef(items[count]); \
    } \
    return &array->A##_iface; \
}

#endif
