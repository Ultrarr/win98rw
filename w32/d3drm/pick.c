/* D3DRM.DLL for win98rw: picking (Viewport::Pick, Frame::RayPick) and
 * the picked arrays they return.
 *
 * Both cast a ray through a frame hierarchy and test it against the
 * faces of every visual (mesh builders, meshes, frames used as visuals)
 * of the frames that have picking enabled. Faces are hit from either
 * side. Each visual (in each frame it is in) is listed once, with its
 * nearest hit, and the list is sorted nearest first. The frame array of
 * a pick is the path from the root of the search down to the frame that
 * holds the visual, that frame last.
 *
 * Our choices: Viewport::Pick searches the scene of the viewport's
 * camera between the front and back clipping planes, and gives the
 * position in world coordinates; the group index of a mesh builder face
 * is -1. RayPick searches the frame it is called on and everything
 * below it, takes the ray in the coordinates of the reference frame
 * (NULL: world) and gives positions and normals in those coordinates.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3drm_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

struct pick
{
    IDirect3DRMVisual *visual;
    IDirect3DRMFrameArray *frames;
    D3DRMPICKDESC2 desc;
    float t;
};

struct picked_array
{
    IDirect3DRMPickedArray IDirect3DRMPickedArray_iface;
    IDirect3DRMPicked2Array IDirect3DRMPicked2Array_iface;
    LONG ref;
    DWORD size;
    struct pick *picks;
};

/* ------------------------------------------------------ the arrays */

static inline struct picked_array *impl_from_IDirect3DRMPickedArray(IDirect3DRMPickedArray *iface)
{
    return CONTAINING_RECORD(iface, struct picked_array, IDirect3DRMPickedArray_iface);
}

static inline struct picked_array *impl_from_IDirect3DRMPicked2Array(IDirect3DRMPicked2Array *iface)
{
    return CONTAINING_RECORD(iface, struct picked_array, IDirect3DRMPicked2Array_iface);
}

static void picked_array_free(struct picked_array *a)
{
    DWORD i;
    for (i = 0; i < a->size; ++i)
    {
        IUnknown_Release((IUnknown *)a->picks[i].visual);
        if (a->picks[i].frames)
            IDirect3DRMFrameArray_Release(a->picks[i].frames);
    }
    free(a->picks);
    free(a);
}

static HRESULT get_pick(struct picked_array *a, DWORD index, IDirect3DRMVisual **visual,
        IDirect3DRMFrameArray **frames, D3DRMPICKDESC2 *desc)
{
    const struct pick *p;
    if (index >= a->size)
        return D3DRMERR_BADVALUE;
    p = &a->picks[index];
    if (visual)
    {
        IUnknown_AddRef((IUnknown *)p->visual);
        *visual = p->visual;
    }
    if (frames)
    {
        if (p->frames)
            IDirect3DRMFrameArray_AddRef(p->frames);
        *frames = p->frames;
    }
    if (desc)
        *desc = p->desc;
    return D3DRM_OK;
}

static HRESULT WINAPI picked1_QueryInterface(IDirect3DRMPickedArray *iface, REFIID riid, void **out)
{
    if (IsEqualGUID(riid, &IID_IDirect3DRMPickedArray) || IsEqualGUID(riid, &IID_IUnknown))
    {
        IDirect3DRMPickedArray_AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI picked1_AddRef(IDirect3DRMPickedArray *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMPickedArray(iface)->ref);
}

static ULONG WINAPI picked1_Release(IDirect3DRMPickedArray *iface)
{
    struct picked_array *a = impl_from_IDirect3DRMPickedArray(iface);
    ULONG ref = InterlockedDecrement(&a->ref);
    if (!ref)
        picked_array_free(a);
    return ref;
}

static DWORD WINAPI picked1_GetSize(IDirect3DRMPickedArray *iface)
{
    return impl_from_IDirect3DRMPickedArray(iface)->size;
}

static HRESULT WINAPI picked1_GetPick(IDirect3DRMPickedArray *iface, DWORD index, IDirect3DRMVisual **visual,
        IDirect3DRMFrameArray **frames, D3DRMPICKDESC *desc)
{
    struct picked_array *a = impl_from_IDirect3DRMPickedArray(iface);
    D3DRMPICKDESC2 d;
    HRESULT hr;

    TRACE("iface %p, index %lu, visual %p, frames %p, desc %p.\n", iface, index, visual, frames, desc);

    if (FAILED(hr = get_pick(a, index, visual, frames, &d)))
        return hr;
    if (desc)
    {
        desc->ulFaceIdx = d.ulFaceIdx;
        desc->lGroupIdx = d.lGroupIdx;
        desc->vPosition = d.vPosition;
    }
    return D3DRM_OK;
}

static const struct IDirect3DRMPickedArrayVtbl picked1_vtbl =
{
    picked1_QueryInterface,
    picked1_AddRef,
    picked1_Release,
    picked1_GetSize,
    picked1_GetPick,
};

static HRESULT WINAPI picked2_QueryInterface(IDirect3DRMPicked2Array *iface, REFIID riid, void **out)
{
    if (IsEqualGUID(riid, &IID_IDirect3DRMPicked2Array) || IsEqualGUID(riid, &IID_IUnknown))
    {
        IDirect3DRMPicked2Array_AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI picked2_AddRef(IDirect3DRMPicked2Array *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMPicked2Array(iface)->ref);
}

static ULONG WINAPI picked2_Release(IDirect3DRMPicked2Array *iface)
{
    struct picked_array *a = impl_from_IDirect3DRMPicked2Array(iface);
    ULONG ref = InterlockedDecrement(&a->ref);
    if (!ref)
        picked_array_free(a);
    return ref;
}

static DWORD WINAPI picked2_GetSize(IDirect3DRMPicked2Array *iface)
{
    return impl_from_IDirect3DRMPicked2Array(iface)->size;
}

static HRESULT WINAPI picked2_GetPick(IDirect3DRMPicked2Array *iface, DWORD index, IDirect3DRMVisual **visual,
        IDirect3DRMFrameArray **frames, D3DRMPICKDESC2 *desc)
{
    TRACE("iface %p, index %lu, visual %p, frames %p, desc %p.\n", iface, index, visual, frames, desc);

    return get_pick(impl_from_IDirect3DRMPicked2Array(iface), index, visual, frames, desc);
}

static const struct IDirect3DRMPicked2ArrayVtbl picked2_vtbl =
{
    picked2_QueryInterface,
    picked2_AddRef,
    picked2_Release,
    picked2_GetSize,
    picked2_GetPick,
};

/* ------------------------------------------------------- the search */

#define PICK_MAX_DEPTH 32

struct walk
{
    D3DVECTOR org, dir;                 /* the ray in world coordinates */
    float tmin, tmax;
    DWORD flags;
    IDirect3DRMFrame3 *path[PICK_MAX_DEPTH];
    unsigned depth;
    struct pick *picks;
    SIZE_T count, size;
    BOOL failed;
};

/* the hit on one visual */
struct hit
{
    float t;
    DWORD face;
    LONG group;
    D3DVECTOR pos, normal;              /* local coordinates */
    float tu, tv;
    D3DCOLOR color;
};

static D3DVECTOR vsub(const D3DVECTOR *a, const D3DVECTOR *b)
{
    D3DVECTOR r;
    r.x = a->x - b->x; r.y = a->y - b->y; r.z = a->z - b->z;
    return r;
}

static D3DVECTOR vcross(const D3DVECTOR *a, const D3DVECTOR *b)
{
    D3DVECTOR r;
    r.x = a->y * b->z - a->z * b->y;
    r.y = a->z * b->x - a->x * b->z;
    r.z = a->x * b->y - a->y * b->x;
    return r;
}

static float vdot(const D3DVECTOR *a, const D3DVECTOR *b)
{
    return a->x * b->x + a->y * b->y + a->z * b->z;
}

static void xform_point(D3DVECTOR *d, const D3DVECTOR *v, const struct d3drm_matrix *m)
{
    D3DVECTOR t;
    t.x = v->x * m->_11 + v->y * m->_21 + v->z * m->_31 + m->_41;
    t.y = v->x * m->_12 + v->y * m->_22 + v->z * m->_32 + m->_42;
    t.z = v->x * m->_13 + v->y * m->_23 + v->z * m->_33 + m->_43;
    *d = t;
}

static void xform_vector(D3DVECTOR *d, const D3DVECTOR *v, const struct d3drm_matrix *m)
{
    D3DVECTOR t;
    t.x = v->x * m->_11 + v->y * m->_21 + v->z * m->_31;
    t.y = v->x * m->_12 + v->y * m->_22 + v->z * m->_32;
    t.z = v->x * m->_13 + v->y * m->_23 + v->z * m->_33;
    *d = t;
}

static void mat_mul(struct d3drm_matrix *d, const struct d3drm_matrix *a, const struct d3drm_matrix *b)
{
    const float *x = &a->_11, *y = &b->_11;
    float r[16];
    int i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            r[i * 4 + j] = x[i * 4] * y[j] + x[i * 4 + 1] * y[4 + j] + x[i * 4 + 2] * y[8 + j] + x[i * 4 + 3] * y[12 + j];
    memcpy(d, r, sizeof r);
}

/* Moller-Trumbore, both sides: t along the ray, (u, v) barycentric */
static BOOL ray_triangle(const D3DVECTOR *o, const D3DVECTOR *d, const D3DVECTOR *a, const D3DVECTOR *b,
        const D3DVECTOR *c, float *t, float *u, float *v)
{
    D3DVECTOR e1 = vsub(b, a), e2 = vsub(c, a), p = vcross(d, &e2), s, q;
    float det = vdot(&e1, &p), inv;
    if (det > -1e-12f && det < 1e-12f)
        return FALSE;
    inv = 1.0f / det;
    s = vsub(o, a);
    *u = vdot(&s, &p) * inv;
    if (*u < 0.0f || *u > 1.0f)
        return FALSE;
    q = vcross(&s, &e1);
    *v = vdot(d, &q) * inv;
    if (*v < 0.0f || *u + *v > 1.0f)
        return FALSE;
    *t = vdot(&e2, &q) * inv;
    return TRUE;
}

/* the slab test against a box: the entry t */
static BOOL ray_box(const D3DVECTOR *o, const D3DVECTOR *d, const D3DVECTOR *lo, const D3DVECTOR *hi,
        float tmin, float tmax, float *t)
{
    const float *po = &o->x, *pd = &d->x, *pl = &lo->x, *ph = &hi->x;
    int i;
    for (i = 0; i < 3; ++i)
    {
        if (pd[i] > -1e-12f && pd[i] < 1e-12f)
        {
            if (po[i] < pl[i] || po[i] > ph[i])
                return FALSE;
        }
        else
        {
            float a = (pl[i] - po[i]) / pd[i], b = (ph[i] - po[i]) / pd[i], x;
            if (a > b)
            {
                x = a; a = b; b = x;
            }
            if (a > tmin)
                tmin = a;
            if (b < tmax)
                tmax = b;
            if (tmin > tmax)
                return FALSE;
        }
    }
    *t = tmin;
    return TRUE;
}

static void box_add(D3DVECTOR *lo, D3DVECTOR *hi, const D3DVECTOR *p, BOOL *any)
{
    if (!*any)
    {
        *lo = *hi = *p;
        *any = TRUE;
        return;
    }
    lo->x = min(lo->x, p->x); lo->y = min(lo->y, p->y); lo->z = min(lo->z, p->z);
    hi->x = max(hi->x, p->x); hi->y = max(hi->y, p->y); hi->z = max(hi->z, p->z);
}

static D3DVECTOR lerp3(const D3DVECTOR *a, const D3DVECTOR *b, const D3DVECTOR *c, float u, float v)
{
    D3DVECTOR r;
    float w = 1.0f - u - v;
    r.x = a->x * w + b->x * u + c->x * v;
    r.y = a->y * w + b->y * u + c->y * v;
    r.z = a->z * w + b->z * u + c->z * v;
    return r;
}

static BOOL try_hit(struct hit *h, BOOL *found, float t, float tmin, float tmax)
{
    if (t < tmin || t > tmax)
        return FALSE;
    if (*found && t >= h->t)
        return FALSE;
    *found = TRUE;
    h->t = t;
    return TRUE;
}

static BOOL hit_builder(struct d3drm_mesh_builder *mb, const D3DVECTOR *o, const D3DVECTOR *d,
        float tmin, float tmax, DWORD flags, struct hit *h)
{
    const DWORD *p = mb->pFaceData, *end = p + mb->face_data_size;
    BOOL found = FALSE;
    DWORD nf, j;

    if (flags & D3DRMRAYPICK_ONLYBOUNDINGBOXES)
    {
        D3DVECTOR lo, hi;
        BOOL any = FALSE;
        float t;
        for (j = 0; j < mb->nb_vertices; ++j)
            box_add(&lo, &hi, &mb->vertices[j], &any);
        if (!any || !ray_box(o, d, &lo, &hi, tmin, tmax, &t))
            return FALSE;
        memset(h, 0, sizeof(*h));
        h->t = t;
        h->group = -1;
        h->pos.x = o->x + d->x * t; h->pos.y = o->y + d->y * t; h->pos.z = o->z + d->z * t;
        h->color = mb->color;
        return TRUE;
    }
    for (nf = 0; p && p < end && *p; ++nf)
    {
        DWORD n = *p++;
        const DWORD *f = p;
        if (p + 2 * n > end)
            break;
        p += 2 * n;
        for (j = 2; j < n; ++j)
        {
            DWORD i0 = f[0], i1 = f[2 * (j - 1)], i2 = f[2 * j];
            float t, u, v;
            if (i0 >= mb->nb_vertices || i1 >= mb->nb_vertices || i2 >= mb->nb_vertices)
                continue;
            if (!ray_triangle(o, d, &mb->vertices[i0], &mb->vertices[i1], &mb->vertices[i2], &t, &u, &v)
                    || !try_hit(h, &found, t, tmin, tmax))
                continue;
            h->face = nf;
            h->group = -1;
            h->pos = lerp3(&mb->vertices[i0], &mb->vertices[i1], &mb->vertices[i2], u, v);
            h->color = mb->color;
            if (mb->material_indices && nf < mb->nb_faces && mb->material_indices[nf] < mb->nb_materials)
                h->color = mb->materials[mb->material_indices[nf]].color;
            h->tu = h->tv = 0.0f;
            if (i0 < mb->nb_coords2d && i1 < mb->nb_coords2d && i2 < mb->nb_coords2d)
            {
                const float *c = (const float *)mb->pCoords2d;
                float w = 1.0f - u - v;
                h->tu = c[i0 * 2] * w + c[i1 * 2] * u + c[i2 * 2] * v;
                h->tv = c[i0 * 2 + 1] * w + c[i1 * 2 + 1] * u + c[i2 * 2 + 1] * v;
            }
            if (f[1] < mb->nb_normals && f[2 * (j - 1) + 1] < mb->nb_normals && f[2 * j + 1] < mb->nb_normals)
                h->normal = lerp3(&mb->normals[f[1]], &mb->normals[f[2 * (j - 1) + 1]],
                        &mb->normals[f[2 * j + 1]], u, v);
            else
            {
                D3DVECTOR e1 = vsub(&mb->vertices[i1], &mb->vertices[i0]);
                D3DVECTOR e2 = vsub(&mb->vertices[i2], &mb->vertices[i0]);
                h->normal = vcross(&e1, &e2);
            }
            if (flags & D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES)
                tmax = t;
        }
    }
    return found;
}

static BOOL hit_mesh(struct d3drm_mesh *mesh, const D3DVECTOR *o, const D3DVECTOR *d,
        float tmin, float tmax, DWORD flags, struct hit *h)
{
    BOOL found = FALSE;
    SIZE_T g;

    for (g = 0; g < mesh->nb_groups; ++g)
    {
        const struct mesh_group *grp = &mesh->groups[g];
        const unsigned *f = grp->face_data, *end = f + grp->face_data_size;
        DWORD nf, n, j;
        if (!grp->nb_vertices || !grp->vertices || !f)
            continue;
        if (flags & D3DRMRAYPICK_ONLYBOUNDINGBOXES)
        {
            D3DVECTOR lo, hi;
            BOOL any = FALSE;
            float t;
            for (j = 0; j < grp->nb_vertices; ++j)
                box_add(&lo, &hi, &grp->vertices[j].position, &any);
            if (any && ray_box(o, d, &lo, &hi, tmin, tmax, &t) && try_hit(h, &found, t, tmin, tmax))
            {
                h->face = 0;
                h->group = g;
                h->pos.x = o->x + d->x * t; h->pos.y = o->y + d->y * t; h->pos.z = o->z + d->z * t;
                h->normal.x = h->normal.y = h->normal.z = 0.0f;
                h->tu = h->tv = 0.0f;
                h->color = grp->color;
            }
            continue;
        }
        for (nf = 0; f < end; ++nf)
        {
            n = grp->vertex_per_face ? grp->vertex_per_face : *f++;
            if (!n || f + n > end)
                break;
            for (j = 2; j < n; ++j)
            {
                const D3DRMVERTEX *a, *b, *c;
                float t, u, v, w;
                if (f[0] >= grp->nb_vertices || f[j - 1] >= grp->nb_vertices || f[j] >= grp->nb_vertices)
                    continue;
                a = &grp->vertices[f[0]];
                b = &grp->vertices[f[j - 1]];
                c = &grp->vertices[f[j]];
                if (!ray_triangle(o, d, &a->position, &b->position, &c->position, &t, &u, &v)
                        || !try_hit(h, &found, t, tmin, tmax))
                    continue;
                w = 1.0f - u - v;
                h->face = nf;
                h->group = g;
                h->pos = lerp3(&a->position, &b->position, &c->position, u, v);
                h->normal = lerp3(&a->normal, &b->normal, &c->normal, u, v);
                h->tu = a->tu * w + b->tu * u + c->tu * v;
                h->tv = a->tv * w + b->tv * u + c->tv * v;
                h->color = grp->color;
                if (flags & D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES)
                    tmax = t;
            }
            f += n;
        }
    }
    return found;
}

static void walk_frame(struct walk *w, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world);

static void add_pick(struct walk *w, IDirect3DRMVisual *visual, const struct hit *h, const struct d3drm_matrix *world)
{
    struct pick *p;
    D3DVECTOR n;
    float len;

    if (!d3drm_array_reserve((void **)&w->picks, &w->size, w->count + 1, sizeof(*w->picks)))
    {
        w->failed = TRUE;
        return;
    }
    p = &w->picks[w->count];
    memset(p, 0, sizeof(*p));
    if (!(p->frames = d3drm_frame_array_new(w->depth, w->path)))
    {
        w->failed = TRUE;
        return;
    }
    IUnknown_AddRef((IUnknown *)visual);
    p->visual = visual;
    p->t = h->t;
    p->desc.ulFaceIdx = h->face;
    p->desc.lGroupIdx = h->group;
    xform_point(&p->desc.vPosition, &h->pos, world);
    p->desc.tu = h->tu;
    p->desc.tv = h->tv;
    xform_vector(&n, &h->normal, world);
    len = sqrtf(vdot(&n, &n));
    if (len > 0.0f)
    {
        n.x /= len; n.y /= len; n.z /= len;
    }
    p->desc.dvNormal = n;
    p->desc.dcColor = h->color;
    ++w->count;
}

static void walk_visual(struct walk *w, IDirect3DRMVisual *visual, const struct d3drm_matrix *world)
{
    struct d3drm_mesh_builder *mb;
    struct d3drm_mesh *mesh;
    struct d3drm_frame *f;
    struct d3drm_matrix inv;
    D3DVECTOR o, d;
    struct hit h;
    BOOL found = FALSE;

    if ((f = unsafe_impl_from_IDirect3DRMFrame3((IDirect3DRMFrame3 *)visual)))
    {
        /* a frame used as a visual: its hierarchy, here */
        walk_frame(w, f, world);
        return;
    }
    mb = d3drm_mesh_builder_from((IUnknown *)visual);
    mesh = mb ? NULL : d3drm_mesh_from((IUnknown *)visual);
    if (!mb && !mesh)
        return;
    /* the ray in the frame's coordinates: the same t along it */
    d3drm_matrix_invert_affine(&inv, world);
    xform_point(&o, &w->org, &inv);
    xform_vector(&d, &w->dir, &inv);
    memset(&h, 0, sizeof(h));
    if (mb)
        found = hit_builder(mb, &o, &d, w->tmin, w->tmax, w->flags, &h);
    else
        found = hit_mesh(mesh, &o, &d, w->tmin, w->tmax, w->flags, &h);
    if (found)
        add_pick(w, visual, &h, world);
}

static void walk_frame(struct walk *w, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world)
{
    struct d3drm_matrix world;
    SIZE_T i;

    if (!frame || w->depth >= PICK_MAX_DEPTH || w->failed)
        return;
    if (!(frame->traversal_options & D3DRMFRAME_PICKENABLE))
        return;
    mat_mul(&world, &frame->transform, parent_world);
    w->path[w->depth++] = &frame->IDirect3DRMFrame3_iface;
    for (i = 0; i < frame->nb_visuals; ++i)
        walk_visual(w, frame->visuals[i], &world);
    for (i = 0; i < frame->nb_children; ++i)
        walk_frame(w, unsafe_impl_from_IDirect3DRMFrame3(frame->children[i]), &world);
    --w->depth;
}

static int __cdecl pick_cmp(const void *a, const void *b)
{
    float x = ((const struct pick *)a)->t, y = ((const struct pick *)b)->t;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* insertion sort, stable, nearest first */
static void sort_picks(struct pick *p, SIZE_T n)
{
    SIZE_T i, j;
    for (i = 1; i < n; ++i)
    {
        struct pick x = p[i];
        for (j = i; j > 0 && pick_cmp(&p[j - 1], &x) > 0; --j)
            p[j] = p[j - 1];
        p[j] = x;
    }
}

static struct picked_array *walk_result(struct walk *w)
{
    struct picked_array *a;
    SIZE_T i;

    if (w->failed || !(a = calloc(1, sizeof(*a))))
    {
        for (i = 0; i < w->count; ++i)
        {
            IUnknown_Release((IUnknown *)w->picks[i].visual);
            IDirect3DRMFrameArray_Release(w->picks[i].frames);
        }
        free(w->picks);
        return NULL;
    }
    sort_picks(w->picks, w->count);
    a->IDirect3DRMPickedArray_iface.lpVtbl = &picked1_vtbl;
    a->IDirect3DRMPicked2Array_iface.lpVtbl = &picked2_vtbl;
    a->ref = 1;
    a->size = w->count;
    a->picks = w->picks;
    return a;
}

static const struct d3drm_matrix ident =
{
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f,
};

HRESULT d3drm_viewport_pick(struct d3drm_viewport *vp, LONG x, LONG y, IDirect3DRMPickedArray **visuals)
{
    struct d3drm_frame *camera, *scene;
    IDirect3DRMFrame3 *c3;
    struct picked_array *a;
    D3DRMVECTOR4D s;
    D3DVECTOR p0, p1;
    struct walk w;
    HRESULT hr;

    if (!visuals)
        return D3DRMERR_BADVALUE;
    *visuals = NULL;
    if (!vp->device || !vp->camera)
        return D3DRMERR_BADOBJECT;
    if (x < (LONG)vp->x || y < (LONG)vp->y || x >= (LONG)(vp->x + vp->width) || y >= (LONG)(vp->y + vp->height))
        return D3DRMERR_BADVALUE;
    if (FAILED(hr = IDirect3DRMFrame_QueryInterface(vp->camera, &IID_IDirect3DRMFrame3, (void **)&c3)))
        return hr;
    camera = unsafe_impl_from_IDirect3DRMFrame3(c3);
    IDirect3DRMFrame3_Release(c3);
    if (!camera)
        return D3DRMERR_BADOBJECT;
    for (scene = camera; scene->parent; scene = scene->parent)
        ;

    /* the pixel's centre at the front and at the back clipping plane */
    s.x = x + 0.5f;
    s.y = y + 0.5f;
    s.w = 1.0f;
    s.z = 0.0f;
    if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &p0, &s)))
        return hr;
    s.z = 1.0f;
    if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &p1, &s)))
        return hr;

    memset(&w, 0, sizeof(w));
    w.org = p0;
    w.dir = vsub(&p1, &p0);
    w.tmin = 0.0f;
    w.tmax = 1.0f;
    walk_frame(&w, scene, &ident);
    if (!(a = walk_result(&w)))
        return E_OUTOFMEMORY;
    *visuals = &a->IDirect3DRMPickedArray_iface;
    return D3DRM_OK;
}

HRESULT d3drm_frame_ray_pick(struct d3drm_frame *frame, struct d3drm_frame *reference, D3DRMRAY *ray,
        DWORD flags, IDirect3DRMPicked2Array **visuals)
{
    struct d3drm_matrix ref_world, parent, inv;
    struct picked_array *a;
    struct walk w;
    SIZE_T i;

    if (!ray || !visuals)
        return D3DRMERR_BADVALUE;
    *visuals = NULL;
    if (reference)
        d3drm_frame_world(reference, &ref_world);
    else
        ref_world = ident;
    if (frame->parent)
        d3drm_frame_world(frame->parent, &parent);
    else
        parent = ident;

    memset(&w, 0, sizeof(w));
    xform_point(&w.org, &ray->dvPos, &ref_world);
    xform_vector(&w.dir, &ray->dvDir, &ref_world);
    w.tmin = 0.0f;
    w.tmax = 1e30f;
    w.flags = flags;
    walk_frame(&w, frame, &parent);

    if (flags & D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES)
    {
        /* only the nearest */
        sort_picks(w.picks, w.count);
        for (i = 1; i < w.count; ++i)
        {
            IUnknown_Release((IUnknown *)w.picks[i].visual);
            IDirect3DRMFrameArray_Release(w.picks[i].frames);
        }
        if (w.count > 1)
            w.count = 1;
    }
    /* positions and normals back to the reference's coordinates */
    d3drm_matrix_invert_affine(&inv, &ref_world);
    for (i = 0; i < w.count; ++i)
    {
        struct pick *p = &w.picks[i];
        D3DVECTOR n;
        float len;
        xform_point(&p->desc.vPosition, &p->desc.vPosition, &inv);
        xform_vector(&n, &p->desc.dvNormal, &inv);
        len = sqrtf(vdot(&n, &n));
        if (len > 0.0f)
        {
            n.x /= len; n.y /= len; n.z /= len;
        }
        if (flags & D3DRMRAYPICK_INTERPOLATENORMAL)
            p->desc.dvNormal = n;
        else
            p->desc.dvNormal.x = p->desc.dvNormal.y = p->desc.dvNormal.z = 0.0f;
        if (!(flags & D3DRMRAYPICK_INTERPOLATEUV))
            p->desc.tu = p->desc.tv = 0.0f;
        if (!(flags & D3DRMRAYPICK_INTERPOLATECOLOR))
            p->desc.dcColor = 0;
    }
    if (!(a = walk_result(&w)))
        return E_OUTOFMEMORY;
    *visuals = &a->IDirect3DRMPicked2Array_iface;
    return D3DRM_OK;
}
