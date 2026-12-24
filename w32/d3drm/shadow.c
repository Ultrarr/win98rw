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
#include "objects.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

RM_IMPL(IDirect3DRMShadow, d3drm_shadow)
RM_IMPL(IDirect3DRMShadow2, d3drm_shadow)

static void *shadow_query(struct d3drm_shadow *s, REFIID riid)
{
    if (IsEqualGUID(riid, &IID_IDirect3DRMShadow2))
        return &s->IDirect3DRMShadow2_iface;
    if (IsEqualGUID(riid, &IID_IDirect3DRMShadow) || IsEqualGUID(riid, &IID_IDirect3DRMVisual)
            || IsEqualGUID(riid, &IID_IDirect3DRMObject) || IsEqualGUID(riid, &IID_IUnknown))
        return &s->IDirect3DRMShadow_iface;
    return NULL;
}

static void shadow_destroy(struct d3drm_shadow *s)
{
    d3drm_object_cleanup((IDirect3DRMObject *)&s->IDirect3DRMShadow_iface, &s->obj);
    if (s->visual)
        IUnknown_Release(s->visual);
    if (s->light)
        IDirect3DRMLight_Release(s->light);
    IDirect3DRM_Release(s->d3drm);
    free(s);
}

RM_OBJECT(shadow1, IDirect3DRMShadow, E_NOINTERFACE, shadow_query, shadow_destroy)
RM_OBJECT(shadow2, IDirect3DRMShadow2, E_NOINTERFACE, shadow_query, shadow_destroy)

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
    RM_OBJECT_VTBL(shadow2),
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

static HRESULT WINAPI shadow1_Init(IDirect3DRMShadow *iface, IDirect3DRMVisual *visual, IDirect3DRMLight *light,
        D3DVALUE px, D3DVALUE py, D3DVALUE pz, D3DVALUE nx, D3DVALUE ny, D3DVALUE nz)
{
    return shadow2_Init(&impl_from_IDirect3DRMShadow(iface)->IDirect3DRMShadow2_iface, (IUnknown *)visual, light,
            px, py, pz, nx, ny, nz);
}

static const struct IDirect3DRMShadowVtbl shadow1_vtbl = { RM_OBJECT_VTBL(shadow1), shadow1_Init };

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
