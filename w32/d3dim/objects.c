/* D3DIM.DLL for win98rw: the objects of the old interfaces (materials,
 * lights and viewports of Direct3D 1 to 3) and vertex buffers (6 and 7).
 *
 * Materials have handles the program passes in render states and execute
 * buffers; lights live in viewports, and the viewport a device draws with
 * gives its lights. All of it is turned into the DirectX 7 state of the
 * device (D3DMATERIAL7, D3DLIGHT7, D3DVIEWPORT7) before drawing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

/* ----------------------------------------------------------- materials */

static struct material *materials;
static DWORD next_mat_handle = 1;

const IDirect3DMaterialVtbl mat1_vt;
const IDirect3DMaterial2Vtbl mat2_vt;
const IDirect3DMaterial3Vtbl mat3_vt;

static struct material *mat_from(void *iface)
{
    const void *vt = *(const void **)iface;
    if (vt == &mat1_vt) return CONTAINING_RECORD(iface, struct material, i1);
    if (vt == &mat2_vt) return CONTAINING_RECORD(iface, struct material, i2);
    return CONTAINING_RECORD(iface, struct material, i3);
}

struct material *mat_by_handle(DWORD h)
{
    for (struct material *m = materials; m; m = m->next)
        if (m->handle == h)
            return m;
    return NULL;
}

HRESULT mat_create(struct d3d *d3d, int ver, void **out)
{
    struct material *m = mem_alloc(sizeof *m);
    if (!m)
        return DDERR_OUTOFMEMORY;
    m->i1.lpVtbl = (IDirect3DMaterialVtbl *)&mat1_vt;
    m->i2.lpVtbl = (IDirect3DMaterial2Vtbl *)&mat2_vt;
    m->i3.lpVtbl = (IDirect3DMaterial3Vtbl *)&mat3_vt;
    m->ref = 1;
    m->m.dwSize = sizeof m->m;
    m->next = materials;
    materials = m;
    *out = ver == 1 ? (void *)&m->i1 : ver == 2 ? (void *)&m->i2 : (void *)&m->i3;
    return D3D_OK;
}

static HRESULT WINAPI m_QueryInterface(void *This, REFIID riid, void **out)
{
    struct material *m = mat_from(This);
    *out = NULL;
    if (IsEqualGUID(riid, &IID_IUnknown)) *out = This;
    else if (IsEqualGUID(riid, &IID_IDirect3DMaterial)) *out = &m->i1;
    else if (IsEqualGUID(riid, &IID_IDirect3DMaterial2)) *out = &m->i2;
    else if (IsEqualGUID(riid, &IID_IDirect3DMaterial3)) *out = &m->i3;
    else return E_NOINTERFACE;
    m->ref++;
    return S_OK;
}

static ULONG WINAPI m_AddRef(void *This) { return (ULONG)++mat_from(This)->ref; }

static ULONG WINAPI m_Release(void *This)
{
    struct material *m = mat_from(This);
    if (m->ref <= 0)
        return 0;
    ULONG r = (ULONG)--m->ref;
    if (!r) {
        for (struct material **p = &materials; *p; p = &(*p)->next)
            if (*p == m) {
                *p = m->next;
                break;
            }
        mem_free(m);
    }
    return r;
}

static HRESULT WINAPI m1_Initialize(IDirect3DMaterial *This, IDirect3D *d) { return DDERR_ALREADYINITIALIZED; }

static HRESULT WINAPI m_SetMaterial(void *This, D3DMATERIAL *d)
{
    struct material *m = mat_from(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    m->m = *d;
    /* a device drawing with it sees the change (D3DLIGHTSTATE_MATERIAL) */
    return D3D_OK;
}

static HRESULT WINAPI m_GetMaterial(void *This, D3DMATERIAL *d)
{
    struct material *m = mat_from(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    *d = m->m;
    return D3D_OK;
}

static HRESULT WINAPI m_GetHandle(void *This, void *dev, D3DMATERIALHANDLE *h)
{
    struct material *m = mat_from(This);
    if (!h || !dev)
        return DDERR_INVALIDPARAMS;
    if (!m->handle)
        m->handle = next_mat_handle++;
    *h = m->handle;
    return D3D_OK;
}

static HRESULT WINAPI m1_Reserve(IDirect3DMaterial *This) { return D3D_OK; }
static HRESULT WINAPI m1_Unreserve(IDirect3DMaterial *This) { return D3D_OK; }

const IDirect3DMaterialVtbl mat1_vt = {
    .QueryInterface = (void *)m_QueryInterface, .AddRef = (void *)m_AddRef, .Release = (void *)m_Release,
    .Initialize = m1_Initialize, .SetMaterial = (void *)m_SetMaterial, .GetMaterial = (void *)m_GetMaterial,
    .GetHandle = (void *)m_GetHandle, .Reserve = m1_Reserve, .Unreserve = m1_Unreserve,
};
const IDirect3DMaterial2Vtbl mat2_vt = {
    .QueryInterface = (void *)m_QueryInterface, .AddRef = (void *)m_AddRef, .Release = (void *)m_Release,
    .SetMaterial = (void *)m_SetMaterial, .GetMaterial = (void *)m_GetMaterial, .GetHandle = (void *)m_GetHandle,
};
const IDirect3DMaterial3Vtbl mat3_vt = {
    .QueryInterface = (void *)m_QueryInterface, .AddRef = (void *)m_AddRef, .Release = (void *)m_Release,
    .SetMaterial = (void *)m_SetMaterial, .GetMaterial = (void *)m_GetMaterial, .GetHandle = (void *)m_GetHandle,
};

/* -------------------------------------------------------------- lights */

const IDirect3DLightVtbl light_vt;
#define LT(i) CONTAINING_RECORD(i, struct light, iface)

HRESULT light_create(struct d3d *d3d, IDirect3DLight **out)
{
    struct light *l = mem_alloc(sizeof *l);
    if (!l)
        return DDERR_OUTOFMEMORY;
    l->iface.lpVtbl = (IDirect3DLightVtbl *)&light_vt;
    l->ref = 1;
    l->l.dwSize = sizeof l->l;
    *out = &l->iface;
    return D3D_OK;
}

static HRESULT WINAPI l_QueryInterface(IDirect3DLight *This, REFIID riid, void **out)
{
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IDirect3DLight))
        return E_NOINTERFACE;
    LT(This)->ref++;
    *out = This;
    return S_OK;
}

static ULONG WINAPI l_AddRef(IDirect3DLight *This) { return (ULONG)++LT(This)->ref; }

static ULONG WINAPI l_Release(IDirect3DLight *This)
{
    struct light *l = LT(This);
    if (l->ref <= 0)
        return 0;
    ULONG r = (ULONG)--l->ref;
    if (!r)
        mem_free(l);
    return r;
}

static HRESULT WINAPI l_Initialize(IDirect3DLight *This, IDirect3D *d) { return DDERR_ALREADYINITIALIZED; }

static void light_changed(struct light *l)
{
    if (l->vp && l->vp->dev && l->vp->dev->cur_vp == l->vp)
        dev_lights_from_viewport(l->vp->dev);
}

static HRESULT WINAPI l_SetLight(IDirect3DLight *This, D3DLIGHT *d)
{
    struct light *l = LT(This);
    if (!d || (d->dwSize != sizeof(D3DLIGHT) && d->dwSize != sizeof(D3DLIGHT2)))
        return DDERR_INVALIDPARAMS;
    if (d->dltType < D3DLIGHT_POINT || d->dltType > D3DLIGHT_PARALLELPOINT)
        return DDERR_INVALIDPARAMS;
    memcpy(&l->l, d, d->dwSize);
    if (d->dwSize == sizeof(D3DLIGHT))
        l->l.dwFlags = D3DLIGHT_ACTIVE;     /* the DirectX 3 light is always on */
    l->l.dwSize = d->dwSize;
    light_changed(l);
    return D3D_OK;
}

static HRESULT WINAPI l_GetLight(IDirect3DLight *This, D3DLIGHT *d)
{
    struct light *l = LT(This);
    if (!d || (d->dwSize != sizeof(D3DLIGHT) && d->dwSize != sizeof(D3DLIGHT2)))
        return DDERR_INVALIDPARAMS;
    DWORD size = d->dwSize;
    memcpy(d, &l->l, size);
    d->dwSize = size;
    return D3D_OK;
}

const IDirect3DLightVtbl light_vt = {
    l_QueryInterface, l_AddRef, l_Release, l_Initialize, l_SetLight, l_GetLight,
};

/* ----------------------------------------------------------- viewports */

const IDirect3DViewport3Vtbl vp_vt;

struct viewport *vp_from(void *iface)
{
    if (!iface || *(const void **)iface != &vp_vt)
        return NULL;
    return CONTAINING_RECORD(iface, struct viewport, iface);
}
#define VP(i) vp_from(i)

HRESULT vp_create(struct d3d *d3d, int ver, void **out)
{
    struct viewport *v = mem_alloc(sizeof *v);
    if (!v)
        return DDERR_OUTOFMEMORY;
    v->iface.lpVtbl = (IDirect3DViewport3Vtbl *)&vp_vt;
    v->ref = 1;
    v->ver = ver;
    v->d3d = d3d;
    *out = &v->iface;
    return D3D_OK;
}

/* the DirectX 7 viewport of a DirectX 3/5/6 one: the rectangle on the
 * target; the clip volume is applied by the geometry (vp_scale) */
void vp_to7(struct viewport *v, D3DVIEWPORT7 *o)
{
    if (v->v2) {
        o->dwX = v->vp2.dwX; o->dwY = v->vp2.dwY;
        o->dwWidth = v->vp2.dwWidth; o->dwHeight = v->vp2.dwHeight;
        o->dvMinZ = v->vp2.dvMinZ; o->dvMaxZ = v->vp2.dvMaxZ;
    } else {
        o->dwX = v->v1.dwX; o->dwY = v->v1.dwY;
        o->dwWidth = v->v1.dwWidth; o->dwHeight = v->v1.dwHeight;
        o->dvMinZ = v->v1.dvMinZ; o->dvMaxZ = v->v1.dvMaxZ;
    }
}

static HRESULT WINAPI v_QueryInterface(void *This, REFIID riid, void **out)
{
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IDirect3DViewport) &&
        !IsEqualGUID(riid, &IID_IDirect3DViewport2) && !IsEqualGUID(riid, &IID_IDirect3DViewport3))
        return E_NOINTERFACE;
    VP(This)->ref++;
    *out = This;
    return S_OK;
}

static ULONG WINAPI v_AddRef(void *This) { return (ULONG)++VP(This)->ref; }

static ULONG WINAPI v_Release(void *This)
{
    struct viewport *v = VP(This);
    if (v->ref <= 0)
        return 0;
    ULONG r = (ULONG)--v->ref;
    if (!r) {
        while (v->lights) {
            struct light *l = v->lights;
            v->lights = l->next;
            l->vp = NULL;
            IDirect3DLight_Release(&l->iface);
        }
        if (v->bg_depth)
            IUnknown_Release(v->bg_depth);
        mem_free(v);
    }
    return r;
}

static HRESULT WINAPI v_Initialize(void *This, IDirect3D *d) { return DDERR_ALREADYINITIALIZED; }

static void vp_changed(struct viewport *v)
{
    if (v->dev && v->dev->cur_vp == v)
        dev_viewport_changed(v->dev, v);
}

static HRESULT WINAPI v_GetViewport(void *This, D3DVIEWPORT *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->set)
        return D3DERR_VIEWPORTDATANOTSET;
    if (v->v2) {
        /* the D3DVIEWPORT that does the same mapping */
        D3DVIEWPORT o;
        memset(&o, 0, sizeof o);
        o.dwSize = sizeof o;
        o.dwX = v->vp2.dwX; o.dwY = v->vp2.dwY; o.dwWidth = v->vp2.dwWidth; o.dwHeight = v->vp2.dwHeight;
        o.dvScaleX = v->vp2.dvClipWidth ? (float)v->vp2.dwWidth / v->vp2.dvClipWidth : 1;
        o.dvScaleY = v->vp2.dvClipHeight ? (float)v->vp2.dwHeight / v->vp2.dvClipHeight : 1;
        o.dvMaxX = v->vp2.dvClipX + v->vp2.dvClipWidth;
        o.dvMaxY = v->vp2.dvClipY;
        o.dvMinZ = v->vp2.dvMinZ; o.dvMaxZ = v->vp2.dvMaxZ;
        *d = o;
    } else
        *d = v->v1;
    return D3D_OK;
}

static HRESULT WINAPI v_SetViewport(void *This, D3DVIEWPORT *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->dev)
        return D3DERR_VIEWPORTHASNODEVICE;
    v->v1 = *d;
    v->set = 1;
    v->v2 = 0;
    vp_changed(v);
    return D3D_OK;
}

static HRESULT WINAPI v_GetViewport2(void *This, D3DVIEWPORT2 *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->set)
        return D3DERR_VIEWPORTDATANOTSET;
    if (!v->v2) {
        D3DVIEWPORT2 o;
        memset(&o, 0, sizeof o);
        o.dwSize = sizeof o;
        o.dwX = v->v1.dwX; o.dwY = v->v1.dwY; o.dwWidth = v->v1.dwWidth; o.dwHeight = v->v1.dwHeight;
        o.dvClipWidth = v->v1.dvScaleX ? v->v1.dwWidth / v->v1.dvScaleX : 2;
        o.dvClipHeight = v->v1.dvScaleY ? v->v1.dwHeight / v->v1.dvScaleY : 2;
        o.dvClipX = -o.dvClipWidth / 2;
        o.dvClipY = o.dvClipHeight / 2;
        o.dvMinZ = v->v1.dvMinZ; o.dvMaxZ = v->v1.dvMaxZ;
        *d = o;
    } else
        *d = v->vp2;
    return D3D_OK;
}

static HRESULT WINAPI v_SetViewport2(void *This, D3DVIEWPORT2 *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->dev)
        return D3DERR_VIEWPORTHASNODEVICE;
    v->vp2 = *d;
    v->set = 1;
    v->v2 = 1;
    vp_changed(v);
    return D3D_OK;
}

/* transform vertices with the device's matrices and this viewport; the
 * input is D3DVERTEX/D3DLVERTEX-like (position first), the output
 * D3DTLVERTEX with the input's colours and texture coordinates */
static HRESULT WINAPI v_TransformVertices(void *This, DWORD n, D3DTRANSFORMDATA *td, DWORD flags, DWORD *offscreen)
{
    struct viewport *v = VP(This);
    if (!td || td->dwSize != sizeof *td || !offscreen)
        return DDERR_INVALIDPARAMS;
    struct device *d = v->dev;
    if (!d)
        return D3DERR_VIEWPORTHASNODEVICE;
    struct viewport *old = d->cur_vp;
    d->cur_vp = v;
    dev_viewport_changed(d, v);
    geom_update(d);
    DWORD and_ = ~0u, or_ = 0;
    LONG x0 = 0x7FFFFFFF, y0 = 0x7FFFFFFF, x1 = -0x7FFFFFFF, y1 = -0x7FFFFFFF;
    for (DWORD i = 0; i < n; i++) {
        const D3DLVERTEX *in = (const D3DLVERTEX *)((const BYTE *)td->lpIn + i * td->dwInSize);
        D3DTLVERTEX *o = (D3DTLVERTEX *)((BYTE *)td->lpOut + i * td->dwOutSize);
        struct vsrc s;
        memset(&s, 0, sizeof s);
        s.fvf = D3DFVF_XYZ;
        s.pos = (const BYTE *)in;
        s.pos_s = 12;
        struct tlv t;
        WORD code;
        geom_process(d, &s, 0, 1, &t, &code, 0);
        and_ &= code;
        or_ |= code;
        o->sx = t.x; o->sy = t.y; o->sz = t.z; o->rhw = t.rhw;
        o->color = in->color; o->specular = in->specular; o->tu = in->tu; o->tv = in->tv;
        if (!code) {
            LONG x = (LONG)t.x, y = (LONG)t.y;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        if (td->lpHOut) {
            td->lpHOut[i].dwFlags = code;
            td->lpHOut[i].hx = t.x; td->lpHOut[i].hy = t.y; td->lpHOut[i].hz = t.z;
        }
    }
    td->dwClipIntersection = n ? and_ : 0;
    td->dwClipUnion = or_;
    if (x0 <= x1) {
        td->drExtent.x1 = x0; td->drExtent.y1 = y0; td->drExtent.x2 = x1; td->drExtent.y2 = y1;
    }
    *offscreen = n ? and_ : 0;
    d->cur_vp = old;
    if (old)
        dev_viewport_changed(d, old);
    return D3D_OK;
}

static HRESULT WINAPI v_LightElements(void *This, DWORD n, D3DLIGHTDATA *d) { return DDERR_UNSUPPORTED; }

static HRESULT WINAPI v_SetBackground(void *This, D3DMATERIALHANDLE h)
{
    VP(This)->bg_mat = h;
    return D3D_OK;
}

static HRESULT WINAPI v_GetBackground(void *This, D3DMATERIALHANDLE *h, BOOL *valid)
{
    struct viewport *v = VP(This);
    if (!h || !valid)
        return DDERR_INVALIDPARAMS;
    *h = v->bg_mat;
    *valid = v->bg_mat != 0;
    return D3D_OK;
}

static HRESULT WINAPI v_SetBackgroundDepth(void *This, IUnknown *s)
{
    struct viewport *v = VP(This);
    if (s)
        IUnknown_AddRef(s);
    if (v->bg_depth)
        IUnknown_Release(v->bg_depth);
    v->bg_depth = s;
    return D3D_OK;
}

static HRESULT WINAPI v_GetBackgroundDepth(void *This, IUnknown **s, BOOL *valid)
{
    struct viewport *v = VP(This);
    if (!s || !valid)
        return DDERR_INVALIDPARAMS;
    *s = v->bg_depth;
    if (*s)
        IUnknown_AddRef(*s);
    *valid = *s != NULL;
    return D3D_OK;
}

static HRESULT vp_clear(struct viewport *v, DWORD n, D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!v->dev)
        return D3DERR_VIEWPORTHASNODEVICE;
    if (!r || !n)
        return DDERR_INVALIDPARAMS;
    struct device *d = v->dev;
    struct viewport *old = d->cur_vp;
    if (old != v)
        dev_viewport_changed(d, v);
    HRESULT hr = dev_clear(d, n, r, flags, color, z, stencil);
    if (old != v && old)
        dev_viewport_changed(d, old);
    return hr;
}

static HRESULT WINAPI v_Clear(void *This, DWORD n, D3DRECT *r, DWORD flags)
{
    struct viewport *v = VP(This);
    DWORD color = 0;
    struct material *m = v->bg_mat ? mat_by_handle(v->bg_mat) : NULL;
    if (m)
        color = rgba_to_d3dcolor(m->m.diffuse.r, m->m.diffuse.g, m->m.diffuse.b, m->m.diffuse.a);
    return vp_clear(v, n, r, flags & (D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER), color, 1.0f, 0);
}

static HRESULT WINAPI v_Clear2(void *This, DWORD n, D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    return vp_clear(VP(This), n, r, flags, color, z, stencil);
}

static HRESULT WINAPI v_AddLight(void *This, IDirect3DLight *li)
{
    struct viewport *v = VP(This);
    if (!li)
        return DDERR_INVALIDPARAMS;
    struct light *l = LT(li);
    if (l->vp)
        return D3DERR_LIGHTHASVIEWPORT;
    IDirect3DLight_AddRef(li);
    l->vp = v;
    struct light **p = &v->lights;
    while (*p)
        p = &(*p)->next;
    *p = l;
    l->next = NULL;
    v->nlights++;
    light_changed(l);
    return D3D_OK;
}

static HRESULT WINAPI v_DeleteLight(void *This, IDirect3DLight *li)
{
    struct viewport *v = VP(This);
    if (!li)
        return DDERR_INVALIDPARAMS;
    struct light *l = LT(li);
    for (struct light **p = &v->lights; *p; p = &(*p)->next)
        if (*p == l) {
            *p = l->next;
            l->vp = NULL;
            v->nlights--;
            if (v->dev && v->dev->cur_vp == v)
                dev_lights_from_viewport(v->dev);
            IDirect3DLight_Release(li);
            return D3D_OK;
        }
    return D3DERR_LIGHTNOTINTHISVIEWPORT;
}

static HRESULT WINAPI v_NextLight(void *This, IDirect3DLight *ref, IDirect3DLight **out, DWORD flags)
{
    struct viewport *v = VP(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    struct light *l = NULL;
    switch (flags) {
    case D3DNEXT_HEAD: l = v->lights; break;
    case D3DNEXT_TAIL: for (l = v->lights; l && l->next; l = l->next) ; break;
    case D3DNEXT_NEXT:
        if (!ref)
            return DDERR_INVALIDPARAMS;
        l = LT(ref)->next;
        break;
    default: return DDERR_INVALIDPARAMS;
    }
    if (!l)
        return D3DERR_NOVIEWPORTS;
    IDirect3DLight_AddRef(&l->iface);
    *out = &l->iface;
    return D3D_OK;
}

const IDirect3DViewport3Vtbl vp_vt = {
    .QueryInterface = (void *)v_QueryInterface, .AddRef = (void *)v_AddRef, .Release = (void *)v_Release,
    .Initialize = (void *)v_Initialize, .GetViewport = (void *)v_GetViewport, .SetViewport = (void *)v_SetViewport,
    .TransformVertices = (void *)v_TransformVertices, .LightElements = (void *)v_LightElements,
    .SetBackground = (void *)v_SetBackground, .GetBackground = (void *)v_GetBackground,
    .SetBackgroundDepth = (void *)v_SetBackgroundDepth, .GetBackgroundDepth = (void *)v_GetBackgroundDepth,
    .Clear = (void *)v_Clear, .AddLight = (void *)v_AddLight, .DeleteLight = (void *)v_DeleteLight,
    .NextLight = (void *)v_NextLight, .GetViewport2 = (void *)v_GetViewport2, .SetViewport2 = (void *)v_SetViewport2,
    .SetBackgroundDepth2 = (void *)v_SetBackgroundDepth, .GetBackgroundDepth2 = (void *)v_GetBackgroundDepth,
    .Clear2 = (void *)v_Clear2,
};

/* ------------------------------------------------------ vertex buffers */

const IDirect3DVertexBuffer7Vtbl vb7_vt;
const IDirect3DVertexBufferVtbl vb1_vt;

struct vbuf *vb_from(void *iface)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    if (vt == &vb7_vt) return CONTAINING_RECORD(iface, struct vbuf, i7);
    if (vt == &vb1_vt) return CONTAINING_RECORD(iface, struct vbuf, i1);
    return NULL;
}

HRESULT vb_create(struct d3d *d3d, int ver, const D3DVERTEXBUFFERDESC *desc, DWORD flags, void **out)
{
    DWORD stride = fvf_size(desc->dwFVF);
    if (!stride || !desc->dwNumVertices || desc->dwNumVertices > 65536)
        return DDERR_INVALIDPARAMS;
    struct vbuf *b = mem_alloc(sizeof *b);
    if (!b)
        return DDERR_OUTOFMEMORY;
    b->data = mem_alloc(stride * desc->dwNumVertices);
    if (!b->data) {
        mem_free(b);
        return DDERR_OUTOFMEMORY;
    }
    b->i7.lpVtbl = (IDirect3DVertexBuffer7Vtbl *)&vb7_vt;
    b->i1.lpVtbl = (IDirect3DVertexBufferVtbl *)&vb1_vt;
    b->ref = 1;
    b->ver = ver;
    b->desc = *desc;
    b->desc.dwSize = sizeof b->desc;
    b->desc.dwCaps |= D3DVBCAPS_SYSTEMMEMORY;
    b->stride = stride;
    *out = ver == 7 ? (void *)&b->i7 : (void *)&b->i1;
    return D3D_OK;
}

static HRESULT WINAPI vb_QueryInterface(void *This, REFIID riid, void **out)
{
    struct vbuf *b = vb_from(This);
    *out = NULL;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, b->ver == 7 ? &IID_IDirect3DVertexBuffer7 : &IID_IDirect3DVertexBuffer)) {
        b->ref++;
        *out = This;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG WINAPI vb_AddRef(void *This) { return (ULONG)++vb_from(This)->ref; }

static ULONG WINAPI vb_Release(void *This)
{
    struct vbuf *b = vb_from(This);
    if (b->ref <= 0)
        return 0;
    ULONG r = (ULONG)--b->ref;
    if (!r) {
        mem_free(b->data);
        mem_free(b);
    }
    return r;
}

static HRESULT WINAPI vb_Lock(void *This, DWORD flags, void **data, DWORD *size)
{
    struct vbuf *b = vb_from(This);
    if (!data)
        return DDERR_INVALIDPARAMS;
    if (b->desc.dwCaps & D3DVBCAPS_OPTIMIZED)
        return D3DERR_VERTEXBUFFEROPTIMIZED;
    b->locked++;
    *data = b->data;
    if (size)
        *size = b->stride * b->desc.dwNumVertices;
    return D3D_OK;
}

static HRESULT WINAPI vb_Unlock(void *This)
{
    struct vbuf *b = vb_from(This);
    if (!b->locked)
        return D3D_OK;                  /* not locked: nothing to do (our choice) */
    b->locked--;
    return D3D_OK;
}

/* our transformed vertex into a vertex of the buffer's format */
static void tlv_store(BYTE *o, DWORD fvf, const struct tlv *t)
{
    memcpy(o, t, 16);
    o += 16;
    if (fvf & D3DFVF_DIFFUSE) { memcpy(o, &t->diffuse, 4); o += 4; }
    if (fvf & D3DFVF_SPECULAR) { memcpy(o, &t->specular, 4); o += 4; }
    int nt = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < nt; i++) {
        int dim = 2;
        DWORD f = (fvf >> (16 + i * 2)) & 3;
        dim = f == D3DFVF_TEXTUREFORMAT1 ? 1 : f == D3DFVF_TEXTUREFORMAT3 ? 3 : f == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
        float c[4] = { i == 0 ? t->u0 : i == 1 ? t->u1 : 0, i == 0 ? t->v0 : i == 1 ? t->v1 : 0, 0, 1 };
        memcpy(o, c, (DWORD)dim * 4);
        o += dim * 4;
    }
}

static HRESULT process(struct vbuf *dst, DWORD op, DWORD di, DWORD n, const struct vsrc *src, DWORD si,
                       struct device *d, DWORD flags)
{
    if ((dst->desc.dwFVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
        return DDERR_INVALIDPARAMS;
    if (!d || di + n > dst->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    geom_update(d);
    int light = (op & D3DVOP_LIGHT) && (src->fvf & D3DFVF_NORMAL) && d->rs[D3DRENDERSTATE_LIGHTING];
    for (DWORD i = 0; i < n; i++) {
        struct tlv t;
        WORD code;
        geom_process(d, src, si + i, 1, &t, &code, light);
        if (!light && !(src->fvf & D3DFVF_DIFFUSE))
            t.diffuse = 0xFFFFFFFF;
        tlv_store(dst->data + (di + i) * dst->stride, dst->desc.dwFVF, &t);
    }
    dst->processed = 1;
    return D3D_OK;
}

static HRESULT WINAPI vb_ProcessVertices(void *This, DWORD op, DWORD di, DWORD n, void *src_iface, DWORD si,
                                         void *dev, DWORD flags)
{
    struct vbuf *b = vb_from(This), *s = vb_from(src_iface);
    if (!s || si + n > s->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    struct vsrc vs;
    vsrc_from_fvf(&vs, s->desc.dwFVF, s->data, s->stride);
    return process(b, op, di, n, &vs, si, dev_from(dev), flags);
}

static HRESULT WINAPI vb_ProcessVerticesStrided(IDirect3DVertexBuffer7 *This, DWORD op, DWORD di, DWORD n,
                                                D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD fvf, IDirect3DDevice7 *dev, DWORD flags)
{
    if (!sd)
        return DDERR_INVALIDPARAMS;
    struct vsrc vs;
    vsrc_from_strided(&vs, fvf, sd);
    return process(vb_from(This), op, di, n, &vs, 0, dev_from(dev), flags);
}

static HRESULT WINAPI vb_GetVertexBufferDesc(void *This, D3DVERTEXBUFFERDESC *d)
{
    struct vbuf *b = vb_from(This);
    if (!d || d->dwSize < sizeof *d)
        return DDERR_INVALIDPARAMS;
    *d = b->desc;
    return D3D_OK;
}

static HRESULT WINAPI vb_Optimize(void *This, void *dev, DWORD flags)
{
    vb_from(This)->desc.dwCaps |= D3DVBCAPS_OPTIMIZED;
    return D3D_OK;
}

const IDirect3DVertexBuffer7Vtbl vb7_vt = {
    .QueryInterface = (void *)vb_QueryInterface, .AddRef = (void *)vb_AddRef, .Release = (void *)vb_Release,
    .Lock = (void *)vb_Lock, .Unlock = (void *)vb_Unlock, .ProcessVertices = (void *)vb_ProcessVertices,
    .GetVertexBufferDesc = (void *)vb_GetVertexBufferDesc, .Optimize = (void *)vb_Optimize,
    .ProcessVerticesStrided = vb_ProcessVerticesStrided,
};
const IDirect3DVertexBufferVtbl vb1_vt = {
    .QueryInterface = (void *)vb_QueryInterface, .AddRef = (void *)vb_AddRef, .Release = (void *)vb_Release,
    .Lock = (void *)vb_Lock, .Unlock = (void *)vb_Unlock, .ProcessVertices = (void *)vb_ProcessVertices,
    .GetVertexBufferDesc = (void *)vb_GetVertexBufferDesc, .Optimize = (void *)vb_Optimize,
};
