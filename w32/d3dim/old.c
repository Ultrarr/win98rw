/* D3DIM.DLL for win98rw: what only the devices before Direct3D 7 have:
 * viewports as objects, whose lights become lights 0..n of the device, and
 * the matrix handles and execute buffer methods of Direct3D 1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "methods.h"

/* -------------------------------------------- viewports and lights */

void dev_viewport_changed(struct device *d, struct viewport *v)
{
    D3DVIEWPORT7 vp;
    vp_to7(v, &vp);
    d->cur_vp = v;
    dev_set_viewport7(d, &vp);
}

static void light2_to7(const D3DLIGHT2 *s, D3DLIGHT7 *o)
{
    memset(o, 0, sizeof *o);
    o->dltType = s->dltType == D3DLIGHT_PARALLELPOINT ? D3DLIGHT_DIRECTIONAL : s->dltType;
    o->dcvDiffuse = s->dcvColor;
    if (!(s->dwSize == sizeof(D3DLIGHT2) && (s->dwFlags & D3DLIGHT_NO_SPECULAR)))
        o->dcvSpecular = s->dcvColor;
    o->dvPosition = s->dvPosition;
    o->dvDirection = s->dvDirection;
    if (s->dltType == D3DLIGHT_PARALLELPOINT) {
        /* light from the position towards the origin (our reading of the SDK) */
        o->dvDirection.x = -s->dvPosition.x;
        o->dvDirection.y = -s->dvPosition.y;
        o->dvDirection.z = -s->dvPosition.z;
    }
    o->dvRange = s->dvRange > 0 ? s->dvRange : LIGHT_RANGE_MAX;
    o->dvFalloff = s->dvFalloff;
    o->dvAttenuation0 = s->dvAttenuation0;
    o->dvAttenuation1 = s->dvAttenuation1;
    o->dvAttenuation2 = s->dvAttenuation2;
    if (!o->dvAttenuation0 && !o->dvAttenuation1 && !o->dvAttenuation2)
        o->dvAttenuation0 = 1;
    o->dvTheta = s->dvTheta;
    o->dvPhi = s->dvPhi;
}

void dev_lights_from_viewport(struct device *d)
{
    for (int i = 0; i < d->nlights; i++)
        d->lights[i].enabled = 0;
    if (d->cur_vp) {
        DWORD i = 0;
        for (struct light *l = d->cur_vp->lights; l; l = l->next) {
            if (!(l->l.dwFlags & D3DLIGHT_ACTIVE))
                continue;
            if (!dev_light_slot(d, i))
                break;
            light2_to7(&l->l, &d->lights[i].l);
            d->lights[i].enabled = d->lights[i].set = 1;
            i++;
        }
    }
    d->dirty |= DIRTY_LIGHTS;
}

void dev_make_current(struct device *d, struct viewport *v)
{
    IDirect3DViewport3_AddRef(&v->iface);           /* DeleteViewport drops it */
    if (d->cur_vp)
        IDirect3DViewport3_Release(&d->cur_vp->iface);
    dev_viewport_changed(d, v);
    dev_lights_from_viewport(d);
}

HRESULT WINAPI d_AddViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v)
        return DDERR_INVALIDPARAMS;
    if (v->dev)
        return DDERR_INVALIDPARAMS;
    IDirect3DViewport3_AddRef(&v->iface);
    v->dev = d;
    v->next_in_dev = d->viewports;
    d->viewports = v;
    return D3D_OK;
}

HRESULT WINAPI d_DeleteViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v || v->dev != d)
        return DDERR_INVALIDPARAMS;
    for (struct viewport **p = &d->viewports; *p; p = &(*p)->next_in_dev)
        if (*p == v) {
            *p = v->next_in_dev;
            break;
        }
    if (d->cur_vp == v) {
        d->cur_vp = NULL;
        IDirect3DViewport3_Release(&v->iface);      /* the current viewport's reference */
    }
    v->dev = NULL;
    IDirect3DViewport3_Release(&v->iface);
    return D3D_OK;
}

HRESULT WINAPI d_NextViewport(void *This, void *ref, void **out, DWORD flags)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    struct viewport *v = NULL;
    switch (flags) {
    case D3DNEXT_HEAD: v = d->viewports; break;
    case D3DNEXT_TAIL: for (v = d->viewports; v && v->next_in_dev; v = v->next_in_dev) ; break;
    case D3DNEXT_NEXT:
        if (!vp_from(ref))
            return DDERR_INVALIDPARAMS;
        v = vp_from(ref)->next_in_dev;
        break;
    default: return DDERR_INVALIDPARAMS;
    }
    if (!v)
        return D3DERR_NOVIEWPORTS;
    IDirect3DViewport3_AddRef(&v->iface);
    *out = &v->iface;
    return D3D_OK;
}

HRESULT WINAPI d_SetCurrentViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v || v->dev != d)
        return DDERR_INVALIDPARAMS;
    if (d->cur_vp == v)
        return D3D_OK;
    dev_make_current(d, v);
    return D3D_OK;
}

HRESULT WINAPI d_GetCurrentViewport(void *This, void **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (!d->cur_vp)
        return D3DERR_NOCURRENTVIEWPORT;
    IDirect3DViewport3_AddRef(&d->cur_vp->iface);
    *out = &d->cur_vp->iface;
    return D3D_OK;
}

/* ---------------------------------------------------------- Direct3D 1 */

HRESULT WINAPI d1_Initialize(IDirect3DDevice *This, IDirect3D *d3d, GUID *g, D3DDEVICEDESC *desc)
{
    return D3D_OK;
}

HRESULT WINAPI d1_CreateExecuteBuffer(IDirect3DDevice *This, D3DEXECUTEBUFFERDESC *desc,
                                      IDirect3DExecuteBuffer **out, IUnknown *outer)
{
    if (!out || !desc)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return exe_create(DEV(This), desc, out);
}

HRESULT WINAPI d1_Execute(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vp);
    if (!eb || !v)
        return DDERR_INVALIDPARAMS;
    return exe_execute(d, eb, v, flags);
}

HRESULT WINAPI d1_Pick(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags, D3DRECT *r)
{
    return D3D_OK;
}

HRESULT WINAPI d1_GetPickRecords(IDirect3DDevice *This, DWORD *count, D3DPICKRECORD *recs)
{
    if (count)
        *count = 0;
    return D3D_OK;
}

HRESULT WINAPI d1_CreateMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE *h)
{
    struct device *d = DEV(This);
    if (!h)
        return DDERR_INVALIDPARAMS;
    D3DMATRIX *n = mem_grow(d->matrices, (unsigned)d->nmatrices * sizeof *n, (unsigned)(d->nmatrices + 1) * sizeof *n);
    if (!n)
        return DDERR_OUTOFMEMORY;
    d->matrices = n;
    mat_identity(&n[d->nmatrices]);
    *h = (DWORD)++d->nmatrices;
    return D3D_OK;
}

D3DMATRIX *dev_matrix(struct device *d, DWORD h)
{
    return h && (int)h <= d->nmatrices ? &d->matrices[h - 1] : NULL;
}

HRESULT WINAPI d1_SetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m)
{
    D3DMATRIX *dst = dev_matrix(DEV(This), h);
    if (!dst || !m)
        return DDERR_INVALIDPARAMS;
    *dst = *m;
    return D3D_OK;
}

HRESULT WINAPI d1_GetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m)
{
    D3DMATRIX *src = dev_matrix(DEV(This), h);
    if (!src || !m)
        return DDERR_INVALIDPARAMS;
    *m = *src;
    return D3D_OK;
}

HRESULT WINAPI d1_DeleteMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h)
{
    return dev_matrix(DEV(This), h) ? D3D_OK : DDERR_INVALIDPARAMS;
}
