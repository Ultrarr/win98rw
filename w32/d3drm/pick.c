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
#include "objects.h"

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

RM_IMPL(IDirect3DRMPickedArray, picked_array)
RM_IMPL(IDirect3DRMPicked2Array, picked_array)

static void release_picks(struct pick *p, SIZE_T n)
{
    for (; n; --n, ++p)
    {
        IUnknown_Release((IUnknown *)p->visual);
        IDirect3DRMFrameArray_Release(p->frames);
    }
}

static void picked_array_free(struct picked_array *a)
{
    release_picks(a->picks, a->size);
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
        IDirect3DRMFrameArray_AddRef(p->frames);
        *frames = p->frames;
    }
    if (desc)
        *desc = p->desc;
    return D3DRM_OK;
}

static void *picked1_query(struct picked_array *a, REFIID riid)
{
    return IsEqualGUID(riid, &IID_IDirect3DRMPickedArray) || IsEqualGUID(riid, &IID_IUnknown)
            ? &a->IDirect3DRMPickedArray_iface : NULL;
}

static void *picked2_query(struct picked_array *a, REFIID riid)
{
    return IsEqualGUID(riid, &IID_IDirect3DRMPicked2Array) || IsEqualGUID(riid, &IID_IUnknown)
            ? &a->IDirect3DRMPicked2Array_iface : NULL;
}

RM_UNKNOWN(picked1, IDirect3DRMPickedArray, ref, E_NOINTERFACE, picked1_query, picked_array_free)
RM_UNKNOWN(picked2, IDirect3DRMPicked2Array, ref, E_NOINTERFACE, picked2_query, picked_array_free)

static DWORD WINAPI picked1_GetSize(IDirect3DRMPickedArray *iface)
{
    return impl_from_IDirect3DRMPickedArray(iface)->size;
}

static DWORD WINAPI picked2_GetSize(IDirect3DRMPicked2Array *iface)
{
    return impl_from_IDirect3DRMPicked2Array(iface)->size;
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

static HRESULT WINAPI picked2_GetPick(IDirect3DRMPicked2Array *iface, DWORD index, IDirect3DRMVisual **visual,
        IDirect3DRMFrameArray **frames, D3DRMPICKDESC2 *desc)
{
    TRACE("iface %p, index %lu, visual %p, frames %p, desc %p.\n", iface, index, visual, frames, desc);

    return get_pick(impl_from_IDirect3DRMPicked2Array(iface), index, visual, frames, desc);
}

static const struct IDirect3DRMPickedArrayVtbl picked1_vtbl =
{
    RM_UNKNOWN_VTBL(picked1), picked1_GetSize, picked1_GetPick,
};

static const struct IDirect3DRMPicked2ArrayVtbl picked2_vtbl =
{
    RM_UNKNOWN_VTBL(picked2), picked2_GetSize, picked2_GetPick,
};

/* ------------------------------------------------------- the search */

#define PICK_MAX_DEPTH 32

struct ray
{
    D3DVECTOR org, dir;
    float tmin, tmax;                   /* what counts of it */
};

struct walk
{
    struct ray ray;                     /* in world coordinates */
    DWORD flags;
    IDirect3DRMFrame3 *path[PICK_MAX_DEPTH];
    unsigned depth;
    struct pick *picks;
    SIZE_T count, size;
    BOOL failed;
};

/* the nearest hit on one visual; all 0: none yet */
struct hit
{
    BOOL found;
    float t;
    DWORD face;
    LONG group;
    D3DVECTOR pos, normal;              /* local coordinates */
    float tu, tv;
    D3DCOLOR color;
};

/* a corner of a face; normal and uv may be NULL */
struct corner
{
    const D3DVECTOR *pos, *normal;
    const float *uv;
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

/* to length 1; 0 stays 0 */
static void vnormalize(D3DVECTOR *v)
{
    float len = sqrtf(vdot(v, v));
    if (len > 0.0f)
    {
        v->x /= len; v->y /= len; v->z /= len;
    }
}

/* Moller-Trumbore, both sides: t along the ray, (u, v) barycentric */
static BOOL ray_triangle(const struct ray *r, const D3DVECTOR *a, const D3DVECTOR *b, const D3DVECTOR *c,
        float *t, float *u, float *v)
{
    const D3DVECTOR *o = &r->org, *d = &r->dir;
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
static BOOL ray_box(const struct ray *r, const D3DVECTOR *lo, const D3DVECTOR *hi, float *t)
{
    float tmin = r->tmin, tmax = r->tmax;
    const float *po = &r->org.x, *pd = &r->dir.x, *pl = &lo->x, *ph = &hi->x;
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

static D3DVECTOR lerp3(const D3DVECTOR *a, const D3DVECTOR *b, const D3DVECTOR *c, float u, float v)
{
    D3DVECTOR r;
    float w = 1.0f - u - v;
    r.x = a->x * w + b->x * u + c->x * v;
    r.y = a->y * w + b->y * u + c->y * v;
    r.z = a->z * w + b->z * u + c->z * v;
    return r;
}

/* a hit at t is the nearest so far: the caller fills in the rest */
static BOOL new_hit(struct hit *h, const struct ray *r, float t)
{
    if (t < r->tmin || t > r->tmax || (h->found && t >= h->t))
        return FALSE;
    h->found = TRUE;
    h->t = t;
    return TRUE;
}

static void hit_triangle(struct hit *h, const struct ray *r, const struct corner *a, const struct corner *b,
        const struct corner *c, LONG group, DWORD face, D3DCOLOR color)
{
    float t, u, v, w;
    if (!ray_triangle(r, a->pos, b->pos, c->pos, &t, &u, &v) || !new_hit(h, r, t))
        return;
    h->group = group;
    h->face = face;
    h->color = color;
    h->pos = lerp3(a->pos, b->pos, c->pos, u, v);
    if (a->normal && b->normal && c->normal)
        h->normal = lerp3(a->normal, b->normal, c->normal, u, v);
    else
    {
        D3DVECTOR e1 = vsub(b->pos, a->pos), e2 = vsub(c->pos, a->pos);
        h->normal = vcross(&e1, &e2);
    }
    h->tu = h->tv = 0.0f;
    if (a->uv && b->uv && c->uv)
    {
        w = 1.0f - u - v;
        h->tu = a->uv[0] * w + b->uv[0] * u + c->uv[0] * v;
        h->tv = a->uv[1] * w + b->uv[1] * u + c->uv[1] * v;
    }
}

/* D3DRMRAYPICK_ONLYBOUNDINGBOXES: the box around n points, stride bytes
 * apart */
static void hit_box(struct hit *h, const struct ray *r, const void *points, SIZE_T n, SIZE_T stride,
        LONG group, D3DCOLOR color)
{
    const D3DVECTOR *p = points;
    D3DVECTOR lo, hi;
    float t;
    if (!n)
        return;
    for (lo = hi = *p; --n;)
    {
        p = (const D3DVECTOR *)((const BYTE *)p + stride);
        lo.x = min(lo.x, p->x); lo.y = min(lo.y, p->y); lo.z = min(lo.z, p->z);
        hi.x = max(hi.x, p->x); hi.y = max(hi.y, p->y); hi.z = max(hi.z, p->z);
    }
    if (!ray_box(r, &lo, &hi, &t) || !new_hit(h, r, t))
        return;
    h->group = group;
    h->color = color;
    h->pos.x = r->org.x + r->dir.x * t; h->pos.y = r->org.y + r->dir.y * t; h->pos.z = r->org.z + r->dir.z * t;
}

/* a corner in the face data of a builder: the numbers of a vertex and of
 * a normal */
static BOOL builder_corner(const struct d3drm_mesh_builder *mb, const DWORD *f, struct corner *c)
{
    if (f[0] >= mb->nb_vertices)
        return FALSE;
    c->pos = &mb->vertices[f[0]];
    c->normal = f[1] < mb->nb_normals ? &mb->normals[f[1]] : NULL;
    c->uv = f[0] < mb->nb_coords2d ? (const float *)mb->pCoords2d + f[0] * 2 : NULL;
    return TRUE;
}

static void hit_builder(struct hit *h, const struct ray *r, const struct d3drm_mesh_builder *mb, DWORD flags)
{
    const DWORD *p = mb->pFaceData, *end = p + mb->face_data_size;
    DWORD nf, j, n;

    if (flags & D3DRMRAYPICK_ONLYBOUNDINGBOXES)
    {
        hit_box(h, r, mb->vertices, mb->nb_vertices, sizeof(*mb->vertices), -1, mb->color);
        return;
    }
    for (nf = 0; p && p < end && (n = *p++); ++nf, p += 2 * n)
    {
        D3DCOLOR color = mb->color;
        struct corner a, b, c;
        if (p + 2 * n > end)
            break;
        if (mb->material_indices && nf < mb->nb_faces && mb->material_indices[nf] < mb->nb_materials)
            color = mb->materials[mb->material_indices[nf]].color;
        for (j = 2; j < n; ++j)
            if (builder_corner(mb, p, &a) && builder_corner(mb, p + 2 * (j - 1), &b)
                    && builder_corner(mb, p + 2 * j, &c))
                hit_triangle(h, r, &a, &b, &c, -1, nf, color);
    }
}

static BOOL group_corner(const struct mesh_group *grp, unsigned i, struct corner *c)
{
    const D3DRMVERTEX *v = &grp->vertices[i];
    if (i >= grp->nb_vertices)
        return FALSE;
    c->pos = &v->position;
    c->normal = &v->normal;
    c->uv = &v->tu;                     /* and tv after it */
    return TRUE;
}

static void hit_mesh(struct hit *h, const struct ray *r, const struct d3drm_mesh *mesh, DWORD flags)
{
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
            hit_box(h, r, &grp->vertices->position, grp->nb_vertices, sizeof(*grp->vertices), g, grp->color);
            continue;
        }
        for (nf = 0; f < end; ++nf, f += n)
        {
            struct corner a, b, c;
            n = grp->vertex_per_face ? grp->vertex_per_face : *f++;
            if (!n || f + n > end)
                break;
            for (j = 2; j < n; ++j)
                if (group_corner(grp, f[0], &a) && group_corner(grp, f[j - 1], &b) && group_corner(grp, f[j], &c))
                    hit_triangle(h, r, &a, &b, &c, g, nf, grp->color);
        }
    }
}

static void walk_frame(struct walk *w, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world);

static void add_pick(struct walk *w, IDirect3DRMVisual *visual, const struct hit *h, const struct d3drm_matrix *world)
{
    struct pick *p;

    if (!RM_RESERVE(w->picks, w->size, w->count + 1)
            || !(w->picks[w->count].frames = d3drm_frame_array_new(w->depth, w->path)))
    {
        w->failed = TRUE;
        return;
    }
    p = &w->picks[w->count++];
    IUnknown_AddRef((IUnknown *)visual);
    p->visual = visual;
    p->t = h->t;
    p->desc.ulFaceIdx = h->face;
    p->desc.lGroupIdx = h->group;
    d3drm_vector_transform_affine(&p->desc.vPosition, &h->pos, world);
    p->desc.tu = h->tu;
    p->desc.tv = h->tv;
    d3drm_vector_rotate(&p->desc.dvNormal, &h->normal, world);
    vnormalize(&p->desc.dvNormal);
    p->desc.dcColor = h->color;
}

static void walk_visual(struct walk *w, IDirect3DRMVisual *visual, const struct d3drm_matrix *world)
{
    struct d3drm_mesh_builder *mb;
    struct d3drm_mesh *mesh;
    struct d3drm_frame *f;
    struct d3drm_matrix inv;
    struct ray local = w->ray;
    struct hit h;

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
    d3drm_vector_transform_affine(&local.org, &w->ray.org, &inv);
    d3drm_vector_rotate(&local.dir, &w->ray.dir, &inv);
    memset(&h, 0, sizeof(h));
    if (mb)
        hit_builder(&h, &local, mb, w->flags);
    else
        hit_mesh(&h, &local, mesh, w->flags);
    if (h.found)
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
    d3drm_matrix_multiply_affine(&world, &frame->transform, parent_world);
    w->path[w->depth++] = &frame->IDirect3DRMFrame3_iface;
    for (i = 0; i < frame->nb_visuals; ++i)
        walk_visual(w, frame->visuals[i], &world);
    for (i = 0; i < frame->nb_children; ++i)
        walk_frame(w, unsafe_impl_from_IDirect3DRMFrame3(frame->children[i]), &world);
    --w->depth;
}

/* insertion sort, stable, nearest first */
static void sort_picks(struct pick *p, SIZE_T n)
{
    SIZE_T i, j;
    for (i = 1; i < n; ++i)
    {
        struct pick x = p[i];
        for (j = i; j > 0 && p[j - 1].t > x.t; --j)
            p[j] = p[j - 1];
        p[j] = x;
    }
}

/* the array of what was found, or NULL and nothing kept */
static struct picked_array *walk_result(struct walk *w)
{
    struct picked_array *a;

    if (w->failed || !(a = calloc(1, sizeof(*a))))
    {
        release_picks(w->picks, w->count);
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

HRESULT d3drm_viewport_pick(struct d3drm_viewport *vp, LONG x, LONG y, IDirect3DRMPickedArray **visuals)
{
    struct d3drm_frame *camera;
    struct picked_array *a;
    D3DRMVECTOR4D s = { x + 0.5f, y + 0.5f, 0.0f, 1.0f };
    D3DVECTOR back;
    struct walk w;
    HRESULT hr;

    if (!visuals)
        return D3DRMERR_BADVALUE;
    *visuals = NULL;
    if (!vp->device || !vp->camera)
        return D3DRMERR_BADOBJECT;
    if (x < (LONG)vp->x || y < (LONG)vp->y || x >= (LONG)(vp->x + vp->width) || y >= (LONG)(vp->y + vp->height))
        return D3DRMERR_BADVALUE;
    if (!(camera = unsafe_impl_from_IDirect3DRMFrame(vp->camera)))
        return D3DRMERR_BADOBJECT;

    /* the pixel's centre at the front and at the back clipping plane */
    memset(&w, 0, sizeof(w));
    if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &w.ray.org, &s)))
        return hr;
    s.z = 1.0f;
    if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &back, &s)))
        return hr;
    w.ray.dir = vsub(&back, &w.ray.org);
    w.ray.tmax = 1.0f;
    walk_frame(&w, d3drm_frame_scene(camera), &d3drm_identity);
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
    d3drm_frame_world(reference, &ref_world);
    d3drm_frame_world(frame->parent, &parent);

    memset(&w, 0, sizeof(w));
    d3drm_vector_transform_affine(&w.ray.org, &ray->dvPos, &ref_world);
    d3drm_vector_rotate(&w.ray.dir, &ray->dvDir, &ref_world);
    w.ray.tmax = 1e30f;
    w.flags = flags;
    walk_frame(&w, frame, &parent);
    if (!(a = walk_result(&w)))
        return E_OUTOFMEMORY;

    if ((flags & D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES) && a->size > 1)
    {
        /* only the nearest */
        release_picks(a->picks + 1, a->size - 1);
        a->size = 1;
    }
    /* positions and normals back to the reference's coordinates */
    d3drm_matrix_invert_affine(&inv, &ref_world);
    for (i = 0; i < a->size; ++i)
    {
        D3DRMPICKDESC2 *d = &a->picks[i].desc;
        d3drm_vector_transform_affine(&d->vPosition, &d->vPosition, &inv);
        if (flags & D3DRMRAYPICK_INTERPOLATENORMAL)
        {
            d3drm_vector_rotate(&d->dvNormal, &d->dvNormal, &inv);
            vnormalize(&d->dvNormal);
        }
        else
            memset(&d->dvNormal, 0, sizeof(d->dvNormal));
        if (!(flags & D3DRMRAYPICK_INTERPOLATEUV))
            d->tu = d->tv = 0.0f;
        if (!(flags & D3DRMRAYPICK_INTERPOLATECOLOR))
            d->dcColor = 0;
    }
    *visuals = &a->IDirect3DRMPicked2Array_iface;
    return D3DRM_OK;
}
