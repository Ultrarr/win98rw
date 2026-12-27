/* D3DIM.DLL for win98rw: the objects of the old interfaces (materials,
 * lights and viewports of Direct3D 1 to 3).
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

#define MAT_COMMON .QueryInterface = (void *)m_QueryInterface, .AddRef = (void *)m_AddRef, .Release = (void *)m_Release, \
    .SetMaterial = (void *)m_SetMaterial, .GetMaterial = (void *)m_GetMaterial, .GetHandle = (void *)m_GetHandle
const IDirect3DMaterialVtbl mat1_vt = {
    MAT_COMMON, .Initialize = m1_Initialize, .Reserve = m1_Reserve, .Unreserve = m1_Unreserve,
};
const IDirect3DMaterial2Vtbl mat2_vt = { MAT_COMMON };
const IDirect3DMaterial3Vtbl mat3_vt = { MAT_COMMON };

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
 * target; the clip volume, whose depth becomes 0 to 1, is applied by the
 * geometry (viewport_fixup) */
void vp_to7(struct viewport *v, D3DVIEWPORT7 *o)
{
    const D3DVIEWPORT2 *p = &v->map;
    *o = (D3DVIEWPORT7){ p->dwX, p->dwY, p->dwWidth, p->dwHeight, 0, 1 };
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

/* Windows 98 SE keeps one viewport whichever structure gave it, as the
 * clip volume of a D3DVIEWPORT2 (DDRULES, viewports). */
static HRESULT set_viewport(struct viewport *v, const D3DVIEWPORT2 *p)
{
    if (!v->dev)
        return D3DERR_VIEWPORTHASNODEVICE;
    const DDRAWI_DDRAWSURFACE_GBL *t = v->dev->rt->lpGbl;
    /* the devices of Direct3D 1 take anything, but draw with the last
     * viewport that makes sense */
    if (v->dev->ver > 1 && (!vp_maps(p) || p->dwX > t->wWidth || p->dwWidth > t->wWidth - p->dwX ||
                            p->dwY > t->wHeight || p->dwHeight > t->wHeight - p->dwY))
        return DDERR_INVALIDPARAMS;
    v->vp2 = *p;
    v->set = 1;
    if (!vp_maps(p))
        return D3D_OK;
    v->map = *p;
    vp_changed(v);
    return D3D_OK;
}

static HRESULT WINAPI v_GetViewport(void *This, D3DVIEWPORT *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->set)
        return D3DERR_VIEWPORTDATANOTSET;
    const D3DVIEWPORT2 *p = &v->vp2;
    *d = (D3DVIEWPORT){ sizeof *d, p->dwX, p->dwY, p->dwWidth, p->dwHeight, (float)p->dwWidth / p->dvClipWidth,
                        (float)p->dwHeight / p->dvClipHeight, p->dvClipX + p->dvClipWidth, p->dvClipY, 0, 1 };
    return D3D_OK;
}

/* Only the rectangle and the scales count: dvMaxX and dvMaxY are those that
 * put the clip volume's middle in the middle, and the depth is 0 to 1. */
static HRESULT WINAPI v_SetViewport(void *This, D3DVIEWPORT *d)
{
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    float w = d->dvScaleX ? (float)d->dwWidth / d->dvScaleX : 0, h = d->dvScaleY ? (float)d->dwHeight / d->dvScaleY : 0;
    D3DVIEWPORT2 p = { sizeof p, d->dwX, d->dwY, d->dwWidth, d->dwHeight, w ? -w / 2 : 0, h / 2, w, h, 0, 1 };
    return set_viewport(VP(This), &p);
}

static HRESULT WINAPI v_GetViewport2(void *This, D3DVIEWPORT2 *d)
{
    struct viewport *v = VP(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (!v->set)
        return D3DERR_VIEWPORTDATANOTSET;
    *d = v->vp2;
    return D3D_OK;
}

static HRESULT WINAPI v_SetViewport2(void *This, D3DVIEWPORT2 *d)
{
    return d && d->dwSize == sizeof *d ? set_viewport(VP(This), d) : DDERR_INVALIDPARAMS;
}

static LONG near_pixel(float x)         /* x >= 0; a half goes down */
{
    LONG n = (LONG)x;
    return n + (x - n > 0.5f);
}

/* Transform vertices with the device's matrices and this viewport; the
 * input is D3DVERTEX/D3DLVERTEX-like (position first), the output
 * D3DTLVERTEX with the input's colours and texture coordinates.
 * D3DTRANSFORM_CLIPPED writes the place before the viewport and the clip
 * code to lpHOut and leaves the place of a vertex outside alone, except for
 * rhw; D3DTRANSFORM_UNCLIPPED puts every vertex on the screen and has no
 * codes (DDRULES, viewports). */
static HRESULT WINAPI v_TransformVertices(void *This, DWORD n, D3DTRANSFORMDATA *td, DWORD flags, DWORD *offscreen)
{
    struct viewport *v = VP(This);
    if (!td || td->dwSize != sizeof *td || !offscreen)
        return DDERR_INVALIDPARAMS;
    struct device *d = v->dev;
    if (!d)
        return D3DERR_VIEWPORTHASNODEVICE;
    D3DVIEWPORT2 p = v->map;
    if (!vp_maps(&p))
        p = (D3DVIEWPORT2){ sizeof p, p.dwX, p.dwY, p.dwWidth, p.dwHeight, -1, 1, 2, 2, 0, 1 };
    D3DMATRIX m;
    mat_mul(&m, &d->world, &d->view);
    mat_mul(&m, &m, &d->proj);
    const float left = (float)p.dwX, top = (float)p.dwY, right = left + p.dwWidth, bottom = top + p.dwHeight;
    const float hw = p.dwWidth * 0.5f, hh = p.dwHeight * 0.5f, dz = 1 / (p.dvMaxZ - p.dvMinZ);
    const float fx = 2 / p.dvClipWidth, ox = -p.dvClipX * fx - 1, fy = 2 / p.dvClipHeight, oy = 1 - p.dvClipY * fy;
    const float hz = p.dvMinZ * (dz < 0 ? -dz : dz);
    const int clip = !(flags & D3DTRANSFORM_UNCLIPPED);
    DWORD and_ = ~0u, or_ = 0;
    D3DRECT e = td->drExtent;           /* grows, by two pixels more, and stays in the viewport */
    for (DWORD i = 0; i < n; i++) {
        const D3DLVERTEX *in = (const D3DLVERTEX *)((const BYTE *)td->lpIn + i * td->dwInSize);
        D3DTLVERTEX *o = (D3DTLVERTEX *)((BYTE *)td->lpOut + i * td->dwOutSize);
        float c[4];
        mat_point(&m, &in->x, c);
        const float w = c[3], x = c[0] * fx + ox * w, y = c[1] * fy + oy * w, z = (c[2] - p.dvMinZ * w) * dz;
        DWORD code = 0;
        if (clip) {
            code = (x < -w ? D3DCLIP_LEFT : 0) | (x > w ? D3DCLIP_RIGHT : 0) | (y > w ? D3DCLIP_TOP : 0) |
                   (y < -w ? D3DCLIP_BOTTOM : 0) | (z < 0 ? D3DCLIP_FRONT : 0) | (z > w ? D3DCLIP_BACK : 0);
            and_ &= code;
            or_ |= code;
            if (td->lpHOut) {
                td->lpHOut[i].dwFlags = code;
                td->lpHOut[i].hx = c[0]; td->lpHOut[i].hy = c[1]; td->lpHOut[i].hz = c[2] - w * hz;
            }
        }
        const float iw = clip && !w ? 2097152.0f : 1 / w;
        o->rhw = iw;
        o->color = in->color; o->specular = in->specular; o->tu = in->tu; o->tv = in->tv;
        if (code)
            continue;
        float sx = left + hw + x * iw * hw, sy = top + hh - y * iw * hh;
        if (d->ver == 1) {              /* a Direct3D 1 device keeps them in the viewport */
            sx = clampf(sx, left, right);
            sy = clampf(sy, top, bottom);
        }
        o->sx = sx; o->sy = sy; o->sz = z * iw;
        if (!w)
            continue;                   /* nowhere */
        const LONG px = near_pixel(clampf(sx, left, right)), py = near_pixel(clampf(sy, top, bottom));
        if (px < e.x1) e.x1 = px;
        if (px > e.x2) e.x2 = px;
        if (py < e.y1) e.y1 = py;
        if (py > e.y2) e.y2 = py;
    }
    e.x1 -= 2; e.y1 -= 2; e.x2 += 2; e.y2 += 2;
    if (e.x1 < (LONG)p.dwX) e.x1 = (LONG)p.dwX;
    if (e.y1 < (LONG)p.dwY) e.y1 = (LONG)p.dwY;
    if (e.x2 > (LONG)right) e.x2 = (LONG)right;
    if (e.y2 > (LONG)bottom) e.y2 = (LONG)bottom;
    td->drExtent = e;
    td->dwClipIntersection = n && clip ? and_ : 0;
    td->dwClipUnion = or_;
    *offscreen = td->dwClipIntersection;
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
