/* D3DRM.DLL for win98rw: picking (Viewport::Pick, Frame::RayPick) and
 * the picked arrays they return.
 *
 * Both cast a ray through a frame hierarchy and test it against the
 * faces of every visual (mesh builders, meshes, frames used as visuals)
 * of the frames that have picking enabled. The frame array of a pick is
 * the path from the root of the search down to the frame that holds the
 * visual, that frame last.
 *
 * As on Windows 98 SE (probed; RMTEST holds the results):
 * - Every face turned towards the ray is listed, not only the nearest of
 *   a visual, and D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES changes nothing. A
 *   mesh builder is group 0.
 * - Viewport::Pick searches the scene between the front and back clipping
 *   planes, nearest first. A position is the point asked for and the depth
 *   on the screen (0 to 1).
 * - RayPick gives positions in world coordinates and normals in those of
 *   the visual, and sorts by the distance in the visual's coordinates.
 *   With a reference frame the ray goes through the inverse of that
 *   frame's transform, not the transform itself, and only visuals whose
 *   box the ray meets without it are listed.
 * - With D3DRMRAYPICK_ONLYBOUNDINGBOXES a visual is listed once: the
 *   distance is in vPosition.z, everything else is 0.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "objects.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

struct pick
{
    IDirect3DRMVisual *visual;
    IDirect3DRMFrameArray *frames;
    D3DRMPICKDESC2 desc;
    float t;                            /* what the list is sorted by */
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

RM_UNKNOWN(picked1, IDirect3DRMPickedArray, ref, picked_array_free, E_NOINTERFACE,
        RM_IID(picked_array, IDirect3DRMPickedArray, IDirect3DRMPickedArray),
        RM_IID(picked_array, IUnknown, IDirect3DRMPickedArray))
RM_UNKNOWN(picked2, IDirect3DRMPicked2Array, ref, picked_array_free, E_NOINTERFACE,
        RM_IID(picked_array, IDirect3DRMPicked2Array, IDirect3DRMPicked2Array),
        RM_IID(picked_array, IUnknown, IDirect3DRMPicked2Array))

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
    const struct ray *given;            /* RayPick with a reference: before its transform */
    struct d3drm_viewport *vp;          /* Pick: the viewport and the point */
    LONG x, y;
    DWORD flags;
    IDirect3DRMFrame3 *path[PICK_MAX_DEPTH];
    unsigned depth;
    struct pick *picks;
    SIZE_T count, size;
    BOOL failed;
};

/* one visual in one frame */
struct target
{
    struct walk *w;
    IDirect3DRMVisual *visual;
    const struct d3drm_matrix *world;
    struct ray ray;                     /* in its coordinates */
    float scale;                        /* the length of ray.dir */
    IDirect3DRMFrameArray *frames;
};

/* a corner of a face; normal and uv may be NULL */
struct corner
{
    const D3DVECTOR *pos, *normal;
    const float *uv;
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

/* to length 1; 0 stays 0 */
static void vnormalize(D3DVECTOR *v)
{
    float len = sqrtf(vdot(v, v));
    if (len > 0.0f)
    {
        v->x /= len; v->y /= len; v->z /= len;
    }
}

/* Moller-Trumbore, the front side only: t along the ray, (u, v) barycentric */
static BOOL ray_triangle(const struct ray *r, const D3DVECTOR *a, const D3DVECTOR *b, const D3DVECTOR *c,
        float *t, float *u, float *v)
{
    const D3DVECTOR *o = &r->org, *d = &r->dir;
    D3DVECTOR e1 = vsub(b, a), e2 = vsub(c, a), p = vcross(d, &e2), s, q;
    float det = vdot(&e1, &p), inv;
    if (det < 1e-12f)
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

/* the frame array is made with the first pick of a visual */
static struct pick *new_pick(struct target *t)
{
    struct walk *w = t->w;
    struct pick *p;

    if (!RM_RESERVE(w->picks, w->size, w->count + 1)
            || (!t->frames && !(t->frames = d3drm_frame_array_new(w->depth, w->path))))
    {
        w->failed = TRUE;
        return NULL;
    }
    p = &w->picks[w->count++];
    memset(p, 0, sizeof(*p));
    IUnknown_AddRef((IUnknown *)t->visual);
    p->visual = t->visual;
    IDirect3DRMFrameArray_AddRef(t->frames);
    p->frames = t->frames;
    return p;
}

static BYTE lerp_byte(DWORD a, DWORD b, DWORD c, int shift, float u, float v)
{
    return (BYTE)((a >> shift & 255) * (1.0f - u - v) + (b >> shift & 255) * u + (c >> shift & 255) * v);
}

/* TRUE: hit, listed or not */
static BOOL hit_triangle(struct target *tg, const struct corner *a, const struct corner *b, const struct corner *c,
        LONG group, DWORD face)
{
    const struct ray *r = &tg->ray;
    struct walk *w = tg->w;
    D3DRMPICKDESC2 *d;
    D3DVECTOR pos;
    struct pick *p;
    float t, u, v;

    if (!ray_triangle(r, a->pos, b->pos, c->pos, &t, &u, &v))
        return FALSE;
    if (t < r->tmin || t > r->tmax || !(p = new_pick(tg)))
        return TRUE;
    d = &p->desc;
    d->ulFaceIdx = face;
    d->lGroupIdx = group;
    pos = lerp3(a->pos, b->pos, c->pos, u, v);
    d3drm_vector_transform_affine(&d->vPosition, &pos, tg->world);
    p->t = t * tg->scale;
    if (w->vp)
    {
        D3DRMVECTOR4D s;
        d3drm_viewport_transform(w->vp, &s, &d->vPosition);
        p->t = s.z / s.w;
        d->vPosition.x = w->x;
        d->vPosition.y = w->y;
        d->vPosition.z = p->t;
    }
    if (w->flags & D3DRMRAYPICK_INTERPOLATENORMAL)
    {
        if (a->normal && b->normal && c->normal)
            d->dvNormal = lerp3(a->normal, b->normal, c->normal, u, v);
        else
        {
            D3DVECTOR e1 = vsub(b->pos, a->pos), e2 = vsub(c->pos, a->pos);
            d->dvNormal = vcross(&e1, &e2);
            vnormalize(&d->dvNormal);
        }
    }
    if ((w->flags & D3DRMRAYPICK_INTERPOLATEUV) && a->uv && b->uv && c->uv)
    {
        float f = 1.0f - u - v;
        d->tu = a->uv[0] * f + b->uv[0] * u + c->uv[0] * v;
        d->tv = a->uv[1] * f + b->uv[1] * u + c->uv[1] * v;
    }
    if (w->flags & D3DRMRAYPICK_INTERPOLATECOLOR)
        d->dcColor = RGBA_MAKE(lerp_byte(a->color, b->color, c->color, 16, u, v),
                lerp_byte(a->color, b->color, c->color, 8, u, v), lerp_byte(a->color, b->color, c->color, 0, u, v),
                lerp_byte(a->color, b->color, c->color, 24, u, v));
    return TRUE;
}

struct box
{
    BOOL any;
    D3DVECTOR lo, hi;
};

/* n points, stride bytes apart */
static void box_add(struct box *b, const void *points, SIZE_T n, SIZE_T stride)
{
    const D3DVECTOR *p = points;
    if (n && !b->any)
    {
        b->lo = b->hi = *p;
        b->any = TRUE;
    }
    for (; n; --n, p = (const D3DVECTOR *)((const BYTE *)p + stride))
    {
        b->lo.x = min(b->lo.x, p->x); b->lo.y = min(b->lo.y, p->y); b->lo.z = min(b->lo.z, p->z);
        b->hi.x = max(b->hi.x, p->x); b->hi.y = max(b->hi.y, p->y); b->hi.z = max(b->hi.z, p->z);
    }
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
    c->color = 0xffffffff;              /* no colours of vertices yet (SetVertexColor) */
    return TRUE;
}

static void hit_builder(struct target *t, const struct d3drm_mesh_builder *mb)
{
    const DWORD *p = mb->pFaceData, *end = p + mb->face_data_size;
    struct corner a, b, c;
    DWORD nf, j, n;

    for (nf = 0; p && p < end && (n = *p++); ++nf, p += 2 * n)
    {
        if (p + 2 * n > end)
            break;
        for (j = 2; j < n; ++j)
            if (builder_corner(mb, p, &a) && builder_corner(mb, p + 2 * (j - 1), &b)
                    && builder_corner(mb, p + 2 * j, &c) && hit_triangle(t, &a, &b, &c, 0, nf))
                break;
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
    c->color = v->color;
    return TRUE;
}

static void hit_mesh(struct target *t, const struct d3drm_mesh *mesh)
{
    struct corner a, b, c;
    SIZE_T g;

    for (g = 0; g < mesh->nb_groups; ++g)
    {
        const struct mesh_group *grp = &mesh->groups[g];
        const unsigned *f = grp->face_data, *end = f + grp->face_data_size;
        DWORD nf, n, j;
        if (!grp->nb_vertices || !grp->vertices || !f)
            continue;
        for (nf = 0; f < end; ++nf, f += n)
        {
            n = grp->vertex_per_face ? grp->vertex_per_face : *f++;
            if (!n || f + n > end)
                break;
            for (j = 2; j < n; ++j)
                if (group_corner(grp, f[0], &a) && group_corner(grp, f[j - 1], &b) && group_corner(grp, f[j], &c)
                        && hit_triangle(t, &a, &b, &c, g, nf))
                    break;
        }
    }
}

static void walk_frame(struct walk *w, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world);

/* a ray in a frame's coordinates: the same t along it */
static struct ray local_ray(const struct ray *r, const struct d3drm_matrix *inv)
{
    struct ray local = *r;
    d3drm_vector_transform_affine(&local.org, &r->org, inv);
    d3drm_vector_rotate(&local.dir, &r->dir, inv);
    return local;
}

static void walk_visual(struct walk *w, IDirect3DRMVisual *visual, const struct d3drm_matrix *world)
{
    struct d3drm_mesh_builder *mb;
    struct d3drm_mesh *mesh;
    struct d3drm_frame *f;
    struct d3drm_user_visual *uv;
    struct d3drm_matrix inv;
    struct target t;
    struct box b;
    struct ray r;
    float dist;
    SIZE_T g;

    if ((f = unsafe_impl_from_IDirect3DRMFrame3((IDirect3DRMFrame3 *)visual)))
    {
        /* a frame used as a visual: its hierarchy, here */
        walk_frame(w, f, world);
        return;
    }
    if ((uv = d3drm_user_visual_from((IUnknown *)visual)))
    {
        /* asked whether it can be seen, never listed (SE) */
        if (w->vp && uv->cb)
        {
            IUnknown_AddRef((IUnknown *)visual);
            uv->cb(&uv->IDirect3DRMUserVisual_iface, uv->ctx, D3DRMUSERVISUAL_CANSEE,
                    &w->vp->device->IDirect3DRMDevice_iface, &w->vp->IDirect3DRMViewport_iface);
            IUnknown_Release((IUnknown *)visual);
        }
        return;
    }
    mb = d3drm_mesh_builder_from((IUnknown *)visual);
    mesh = mb ? NULL : d3drm_mesh_from((IUnknown *)visual);
    if (!mb && !mesh)
        return;
    d3drm_matrix_invert_affine(&inv, world);
    memset(&t, 0, sizeof(t));
    t.w = w;
    t.visual = visual;
    t.world = world;
    t.ray = local_ray(&w->ray, &inv);
    t.scale = sqrtf(vdot(&t.ray.dir, &t.ray.dir));
    if (w->given || (w->flags & D3DRMRAYPICK_ONLYBOUNDINGBOXES))
    {
        b.any = FALSE;
        if (mb)
            box_add(&b, mb->vertices, mb->nb_vertices, sizeof(*mb->vertices));
        for (g = 0; mesh && g < mesh->nb_groups; ++g)
            box_add(&b, &mesh->groups[g].vertices->position, mesh->groups[g].nb_vertices,
                    sizeof(*mesh->groups[g].vertices));
        if (!b.any)
            return;
        if (w->given)
        {
            r = local_ray(w->given, &inv);
            if (!ray_box(&r, &b.lo, &b.hi, &dist))
                return;
        }
    }
    if (w->flags & D3DRMRAYPICK_ONLYBOUNDINGBOXES)
    {
        struct pick *p;
        if (ray_box(&t.ray, &b.lo, &b.hi, &dist) && (p = new_pick(&t)))
            p->t = p->desc.vPosition.z = dist * t.scale;
    }
    else if (mb)
        hit_builder(&t, mb);
    else
        hit_mesh(&t, mesh);
    if (t.frames)
        IDirect3DRMFrameArray_Release(t.frames);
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
    /* SE's pick is up to a pixel right and down of the point: a face whose
     * left edge is at 38.9 is hit at 38, at 39.0 only at 39 */
    D3DRMVECTOR4D s = { x + 0.999f, y + 0.999f, 0.0f, 1.0f };
    struct d3drm_frame *camera;
    struct picked_array *a;
    D3DVECTOR back;
    struct walk w;
    HRESULT hr;

    if (!visuals)
        return D3DRMERR_BADVALUE;
    *visuals = NULL;
    if (!vp->device || !vp->camera || !(camera = unsafe_impl_from_IDirect3DRMFrame(vp->camera)))
        return D3DRMERR_BADOBJECT;

    memset(&w, 0, sizeof(w));
    if (x >= (LONG)vp->x && y >= (LONG)vp->y && x < (LONG)(vp->x + vp->width) && y < (LONG)(vp->y + vp->height))
    {
        /* the point at the front and at the back clipping plane */
        if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &w.ray.org, &s)))
            return hr;
        s.z = 1.0f;
        if (FAILED(hr = d3drm_viewport_inverse_transform(vp, &back, &s)))
            return hr;
        w.ray.dir = vsub(&back, &w.ray.org);
        w.ray.tmax = 1.0f;
        w.vp = vp;
        w.x = x;
        w.y = y;
        walk_frame(&w, d3drm_frame_scene(camera), &d3drm_identity);
    }
    if (!(a = walk_result(&w)))
        return E_OUTOFMEMORY;
    *visuals = &a->IDirect3DRMPickedArray_iface;
    return D3DRM_OK;
}

HRESULT d3drm_frame_ray_pick(struct d3drm_frame *frame, struct d3drm_frame *reference, D3DRMRAY *ray,
        DWORD flags, IDirect3DRMPicked2Array **visuals)
{
    struct d3drm_matrix ref, parent, inv;
    struct picked_array *a;
    struct ray given;
    struct walk w;

    if (!ray || !visuals)
        return E_INVALIDARG;
    *visuals = NULL;

    memset(&w, 0, sizeof(w));
    given.org = ray->dvPos;
    given.dir = ray->dvDir;
    given.tmin = 0.0f;
    given.tmax = 1e30f;
    w.ray = given;
    if (reference)
    {
        d3drm_frame_world(reference, &ref);
        d3drm_matrix_invert_affine(&inv, &ref);
        w.ray = local_ray(&given, &inv);
        w.given = &given;
    }
    w.flags = flags;
    d3drm_frame_world(frame->parent, &parent);
    walk_frame(&w, frame, &parent);
    if (!(a = walk_result(&w)))
        return E_OUTOFMEMORY;
    *visuals = &a->IDirect3DRMPicked2Array_iface;
    return D3DRM_OK;
}
