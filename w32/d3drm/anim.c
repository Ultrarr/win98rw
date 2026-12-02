/* D3DRM.DLL for win98rw: animations played (Animation::SetTime),
 * animation sets, and animation sets loaded from .X files.
 *
 * An animation holds position, scale and rotation keys (Wine's frame.c
 * keeps them sorted by time). SetTime puts the frame at that time:
 * positions are interpolated linearly or along a Catmull-Rom spline,
 * rotations by spherical interpolation of the quaternions, scales
 * linearly. A closed animation loops over the time span of its keys; an
 * open one stays at its first or last key outside it.
 *
 * Which parts of the frame an animation sets (our reading of the
 * documentation): with D3DRMANIMATION_POSITION only the position, with
 * D3DRMANIMATION_SCALEANDROTATION only the scale and rotation, with
 * neither all three (scale only when there are scale keys). The frame's
 * transform is set relative to its parent.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3drm_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

/* --------------------------------------------------------- playing */

static void anim_range(const struct d3drm_animation_keys *k, float *lo, float *hi, BOOL *any)
{
    if (!k->count)
        return;
    if (!*any || k->keys[0].time < *lo)
        *lo = k->keys[0].time;
    if (!*any || k->keys[k->count - 1].time > *hi)
        *hi = k->keys[k->count - 1].time;
    *any = TRUE;
}

/* the key before or at t (i) and the fraction towards the next (u) */
static SIZE_T anim_find(const struct d3drm_animation_keys *k, float t, float *u)
{
    SIZE_T i;
    *u = 0.0f;
    if (t <= k->keys[0].time)
        return 0;
    if (t >= k->keys[k->count - 1].time)
        return k->count - 1;
    for (i = 0; i + 1 < k->count && k->keys[i + 1].time <= t; ++i)
        ;
    if (i + 1 < k->count && k->keys[i + 1].time > k->keys[i].time)
        *u = (t - k->keys[i].time) / (k->keys[i + 1].time - k->keys[i].time);
    return i;
}

static D3DVECTOR vec_lerp(const D3DVECTOR *a, const D3DVECTOR *b, float u)
{
    D3DVECTOR r;
    r.x = a->x + (b->x - a->x) * u;
    r.y = a->y + (b->y - a->y) * u;
    r.z = a->z + (b->z - a->z) * u;
    return r;
}

/* Catmull-Rom through p1 and p2, p0 and p3 their neighbours */
static float cr(float p0, float p1, float p2, float p3, float u)
{
    float u2 = u * u, u3 = u2 * u;
    return 0.5f * (2.0f * p1 + (p2 - p0) * u + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2
            + (3.0f * p1 - p0 - 3.0f * p2 + p3) * u3);
}

static D3DVECTOR anim_vector(const struct d3drm_animation_keys *k, float t, BOOL spline, BOOL closed)
{
    float u;
    SIZE_T i = anim_find(k, t, &u), n = k->count;
    const D3DVECTOR *p1 = &k->keys[i].u.position, *p2, *p0, *p3;
    D3DVECTOR r;
    if (i + 1 >= n || u == 0.0f)
        return *p1;
    p2 = &k->keys[i + 1].u.position;
    if (!spline || n < 3)
        return vec_lerp(p1, p2, u);
    /* the neighbours: around the loop when closed (the last key repeats
     * the first there), else the end keys repeated */
    if (i > 0)
        p0 = &k->keys[i - 1].u.position;
    else
        p0 = closed ? &k->keys[n - 2].u.position : p1;
    if (i + 2 < n)
        p3 = &k->keys[i + 2].u.position;
    else
        p3 = closed ? &k->keys[1].u.position : p2;
    r.x = cr(p0->x, p1->x, p2->x, p3->x, u);
    r.y = cr(p0->y, p1->y, p2->y, p3->y, u);
    r.z = cr(p0->z, p1->z, p2->z, p3->z, u);
    return r;
}

static D3DRMQUATERNION anim_rotation(const struct d3drm_animation_keys *k, float t)
{
    float u;
    SIZE_T i = anim_find(k, t, &u);
    D3DRMQUATERNION q = k->keys[i].u.rotate, a, b;
    if (i + 1 < k->count && u > 0.0f)
    {
        a = k->keys[i].u.rotate;
        b = k->keys[i + 1].u.rotate;
        D3DRMQuaternionSlerp(&q, &a, &b, u);
    }
    return q;
}

HRESULT d3drm_animation_set_time(struct d3drm_animation *a, D3DVALUE time)
{
    struct d3drm_frame *frame;
    struct d3drm_matrix *m;
    float lo = 0.0f, hi = 0.0f, len;
    BOOL any = FALSE, closed = !(a->options & D3DRMANIMATION_OPEN);
    BOOL spline = !!(a->options & D3DRMANIMATION_SPLINEPOSITION);
    BOOL set_pos = !(a->options & D3DRMANIMATION_SCALEANDROTATION);
    BOOL set_rot = !(a->options & D3DRMANIMATION_POSITION);
    int i;

    TRACE("animation %p, time %.8e.\n", a, time);

    if (!a->frame || !(frame = unsafe_impl_from_IDirect3DRMFrame3(a->frame)))
        return D3DRM_OK;
    anim_range(&a->position, &lo, &hi, &any);
    anim_range(&a->rotate, &lo, &hi, &any);
    anim_range(&a->scale, &lo, &hi, &any);
    if (!any)
        return D3DRM_OK;
    if (closed && (len = hi - lo) > 0.0f)
    {
        float r = time - lo;
        r -= floorf(r / len) * len;
        time = lo + r;
    }

    m = &frame->transform;
    if (set_rot && (a->rotate.count || a->scale.count))
    {
        D3DRMMATRIX4D rm;
        D3DVECTOR s = { { 1.0f }, { 1.0f }, { 1.0f } };
        D3DRMQUATERNION q;
        float sc[3];
        if (a->rotate.count)
        {
            q = anim_rotation(&a->rotate, time);
            D3DRMMatrixFromQuaternion(rm, &q);
        }
        else
        {
            /* scale only: keep the frame's rotation, without its scale */
            float *row = &m->_11;
            for (i = 0; i < 3; ++i)
            {
                float l = sqrtf(row[i * 4] * row[i * 4] + row[i * 4 + 1] * row[i * 4 + 1]
                        + row[i * 4 + 2] * row[i * 4 + 2]);
                if (l == 0.0f)
                    l = 1.0f;
                rm[i][0] = row[i * 4] / l;
                rm[i][1] = row[i * 4 + 1] / l;
                rm[i][2] = row[i * 4 + 2] / l;
            }
        }
        if (a->scale.count)
            s = anim_vector(&a->scale, time, FALSE, closed);
        sc[0] = s.x;
        sc[1] = s.y;
        sc[2] = s.z;
        for (i = 0; i < 3; ++i)
        {
            (&m->_11)[i * 4] = rm[i][0] * sc[i];
            (&m->_11)[i * 4 + 1] = rm[i][1] * sc[i];
            (&m->_11)[i * 4 + 2] = rm[i][2] * sc[i];
            (&m->_11)[i * 4 + 3] = 0.0f;
        }
    }
    if (set_pos && a->position.count)
    {
        D3DVECTOR p = anim_vector(&a->position, time, spline, closed);
        m->_41 = p.x;
        m->_42 = p.y;
        m->_43 = p.z;
        m->_44 = 1.0f;
    }
    return D3DRM_OK;
}

/* ------------------------------------------------ animation arrays */

struct d3drm_animation_array
{
    IDirect3DRMAnimationArray IDirect3DRMAnimationArray_iface;
    LONG ref;
    DWORD size;
    IDirect3DRMAnimation2 **items;
};

static inline struct d3drm_animation_array *impl_from_IDirect3DRMAnimationArray(IDirect3DRMAnimationArray *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_animation_array, IDirect3DRMAnimationArray_iface);
}

static HRESULT WINAPI anim_array_QueryInterface(IDirect3DRMAnimationArray *iface, REFIID riid, void **out)
{
    if (IsEqualGUID(riid, &IID_IDirect3DRMAnimationArray) || IsEqualGUID(riid, &IID_IUnknown))
    {
        IDirect3DRMAnimationArray_AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI anim_array_AddRef(IDirect3DRMAnimationArray *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMAnimationArray(iface)->ref);
}

static ULONG WINAPI anim_array_Release(IDirect3DRMAnimationArray *iface)
{
    struct d3drm_animation_array *a = impl_from_IDirect3DRMAnimationArray(iface);
    ULONG ref = InterlockedDecrement(&a->ref);
    DWORD i;
    if (!ref)
    {
        for (i = 0; i < a->size; ++i)
            IDirect3DRMAnimation2_Release(a->items[i]);
        free(a->items);
        free(a);
    }
    return ref;
}

static DWORD WINAPI anim_array_GetSize(IDirect3DRMAnimationArray *iface)
{
    return impl_from_IDirect3DRMAnimationArray(iface)->size;
}

static HRESULT WINAPI anim_array_GetElement(IDirect3DRMAnimationArray *iface, DWORD index,
        IDirect3DRMAnimation2 **element)
{
    struct d3drm_animation_array *a = impl_from_IDirect3DRMAnimationArray(iface);
    if (!element)
        return D3DRMERR_BADVALUE;
    if (index >= a->size)
    {
        *element = NULL;
        return D3DRMERR_BADVALUE;
    }
    *element = a->items[index];
    IDirect3DRMAnimation2_AddRef(*element);
    return D3DRM_OK;
}

static const struct IDirect3DRMAnimationArrayVtbl anim_array_vtbl =
{
    anim_array_QueryInterface,
    anim_array_AddRef,
    anim_array_Release,
    anim_array_GetSize,
    anim_array_GetElement,
};

/* -------------------------------------------------- animation sets */

struct d3drm_animation_set
{
    struct d3drm_object obj;
    IDirect3DRMAnimationSet IDirect3DRMAnimationSet_iface;
    IDirect3DRMAnimationSet2 IDirect3DRMAnimationSet2_iface;
    IDirect3DRM *d3drm;
    SIZE_T count, size;
    IDirect3DRMAnimation2 **anims;
};

static const struct IDirect3DRMAnimationSetVtbl set1_vtbl;
static const struct IDirect3DRMAnimationSet2Vtbl set2_vtbl;

static inline struct d3drm_animation_set *impl_from_IDirect3DRMAnimationSet(IDirect3DRMAnimationSet *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_animation_set, IDirect3DRMAnimationSet_iface);
}

static inline struct d3drm_animation_set *impl_from_IDirect3DRMAnimationSet2(IDirect3DRMAnimationSet2 *iface)
{
    return CONTAINING_RECORD(iface, struct d3drm_animation_set, IDirect3DRMAnimationSet2_iface);
}

static HRESULT WINAPI set2_QueryInterface(IDirect3DRMAnimationSet2 *iface, REFIID riid, void **out)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);

    TRACE("iface %p, riid %s, out %p.\n", iface, debugstr_guid(riid), out);

    if (IsEqualGUID(riid, &IID_IDirect3DRMAnimationSet)
            || IsEqualGUID(riid, &IID_IDirect3DRMObject)
            || IsEqualGUID(riid, &IID_IUnknown))
        *out = &s->IDirect3DRMAnimationSet_iface;
    else if (IsEqualGUID(riid, &IID_IDirect3DRMAnimationSet2))
        *out = &s->IDirect3DRMAnimationSet2_iface;
    else
    {
        *out = NULL;
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    IUnknown_AddRef((IUnknown *)*out);
    return S_OK;
}

static ULONG WINAPI set2_AddRef(IDirect3DRMAnimationSet2 *iface)
{
    return InterlockedIncrement(&impl_from_IDirect3DRMAnimationSet2(iface)->obj.ref);
}

static ULONG WINAPI set2_Release(IDirect3DRMAnimationSet2 *iface)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    ULONG ref = InterlockedDecrement(&s->obj.ref);
    SIZE_T i;
    if (!ref)
    {
        d3drm_object_cleanup((IDirect3DRMObject *)&s->IDirect3DRMAnimationSet_iface, &s->obj);
        for (i = 0; i < s->count; ++i)
            IDirect3DRMAnimation2_Release(s->anims[i]);
        free(s->anims);
        IDirect3DRM_Release(s->d3drm);
        free(s);
    }
    return ref;
}

static HRESULT WINAPI set2_Clone(IDirect3DRMAnimationSet2 *iface, IUnknown *outer, REFIID iid, void **out)
{
    FIXME("iface %p, outer %p, iid %s, out %p stub!\n", iface, outer, debugstr_guid(iid), out);
    return E_NOTIMPL;
}

static HRESULT WINAPI set2_AddDestroyCallback(IDirect3DRMAnimationSet2 *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_add_destroy_callback(&impl_from_IDirect3DRMAnimationSet2(iface)->obj, cb, ctx);
}

static HRESULT WINAPI set2_DeleteDestroyCallback(IDirect3DRMAnimationSet2 *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return d3drm_object_delete_destroy_callback(&impl_from_IDirect3DRMAnimationSet2(iface)->obj, cb, ctx);
}

static HRESULT WINAPI set2_SetAppData(IDirect3DRMAnimationSet2 *iface, DWORD data)
{
    impl_from_IDirect3DRMAnimationSet2(iface)->obj.appdata = data;
    return D3DRM_OK;
}

static DWORD WINAPI set2_GetAppData(IDirect3DRMAnimationSet2 *iface)
{
    return impl_from_IDirect3DRMAnimationSet2(iface)->obj.appdata;
}

static HRESULT WINAPI set2_SetName(IDirect3DRMAnimationSet2 *iface, const char *name)
{
    return d3drm_object_set_name(&impl_from_IDirect3DRMAnimationSet2(iface)->obj, name);
}

static HRESULT WINAPI set2_GetName(IDirect3DRMAnimationSet2 *iface, DWORD *size, char *name)
{
    return d3drm_object_get_name(&impl_from_IDirect3DRMAnimationSet2(iface)->obj, size, name);
}

static HRESULT WINAPI set2_GetClassName(IDirect3DRMAnimationSet2 *iface, DWORD *size, char *name)
{
    return d3drm_object_get_class_name(&impl_from_IDirect3DRMAnimationSet2(iface)->obj, size, name);
}

static HRESULT WINAPI set2_AddAnimation(IDirect3DRMAnimationSet2 *iface, IDirect3DRMAnimation2 *animation)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    SIZE_T i;

    TRACE("iface %p, animation %p.\n", iface, animation);

    if (!animation)
        return D3DRMERR_BADOBJECT;
    for (i = 0; i < s->count; ++i)
        if (s->anims[i] == animation)
            return D3DRM_OK;
    if (!d3drm_array_reserve((void **)&s->anims, &s->size, s->count + 1, sizeof(*s->anims)))
        return E_OUTOFMEMORY;
    IDirect3DRMAnimation2_AddRef(animation);
    s->anims[s->count++] = animation;
    return D3DRM_OK;
}

static HRESULT WINAPI set2_DeleteAnimation(IDirect3DRMAnimationSet2 *iface, IDirect3DRMAnimation2 *animation)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    SIZE_T i;

    TRACE("iface %p, animation %p.\n", iface, animation);

    for (i = 0; i < s->count; ++i)
        if (s->anims[i] == animation)
        {
            memmove(&s->anims[i], &s->anims[i + 1], (s->count - i - 1) * sizeof(*s->anims));
            s->count--;
            IDirect3DRMAnimation2_Release(animation);
            return D3DRM_OK;
        }
    return D3DRMERR_NOTFOUND;
}

static HRESULT WINAPI set2_SetTime(IDirect3DRMAnimationSet2 *iface, D3DVALUE time)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    SIZE_T i;

    TRACE("iface %p, time %.8e.\n", iface, time);

    for (i = 0; i < s->count; ++i)
        IDirect3DRMAnimation2_SetTime(s->anims[i], time);
    return D3DRM_OK;
}

static HRESULT WINAPI set2_GetAnimations(IDirect3DRMAnimationSet2 *iface, IDirect3DRMAnimationArray **array)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    struct d3drm_animation_array *a;
    SIZE_T i;

    TRACE("iface %p, array %p.\n", iface, array);

    if (!array)
        return D3DRMERR_BADVALUE;
    if (!(a = calloc(1, sizeof(*a))) || (s->count && !(a->items = calloc(s->count, sizeof(*a->items)))))
    {
        free(a);
        return E_OUTOFMEMORY;
    }
    a->IDirect3DRMAnimationArray_iface.lpVtbl = &anim_array_vtbl;
    a->ref = 1;
    a->size = s->count;
    for (i = 0; i < s->count; ++i)
    {
        a->items[i] = s->anims[i];
        IDirect3DRMAnimation2_AddRef(a->items[i]);
    }
    *array = &a->IDirect3DRMAnimationArray_iface;
    return D3DRM_OK;
}

/* ---------------------------------------------- loading from .X */

/* a frame below root (or root) with this name */
static struct d3drm_frame *find_frame(struct d3drm_frame *f, const char *name, int depth)
{
    SIZE_T i;
    struct d3drm_frame *r;
    if (!f || depth > 64)
        return NULL;
    if (f->obj.name && !strcmp(f->obj.name, name))
        return f;
    for (i = 0; i < f->nb_children; ++i)
        if ((r = find_frame(unsafe_impl_from_IDirect3DRMFrame3(f->children[i]), name, depth + 1)))
            return r;
    return NULL;
}

/* AnimationKey: DWORD type, DWORD count, then count times { DWORD time,
 * DWORD n, n floats } */
static void load_key_data(IDirect3DRMAnimation2 *anim, IDirectXFileData *data)
{
    DWORD size, type, n, i, *p, *end;
    BYTE *ptr;
    if (FAILED(IDirectXFileData_GetData(data, NULL, &size, (void **)&ptr)) || size < 8)
        return;
    p = (DWORD *)ptr;
    end = (DWORD *)(ptr + size);
    type = *p++;
    n = *p++;
    for (i = 0; i < n && p + 2 <= end; ++i)
    {
        DWORD time = *p++, nv = *p++;
        float *v = (float *)p;
        if (p + nv > end)
            break;
        p += nv;
        switch (type)
        {
            case 0:     /* rotation: w, x, y, z */
                if (nv >= 4)
                {
                    D3DRMQUATERNION q;
                    q.s = v[0];
                    q.v.x = v[1];
                    q.v.y = v[2];
                    q.v.z = v[3];
                    IDirect3DRMAnimation2_AddRotateKey(anim, (D3DVALUE)time, &q);
                }
                break;
            case 1:     /* scale */
                if (nv >= 3)
                    IDirect3DRMAnimation2_AddScaleKey(anim, (D3DVALUE)time, v[0], v[1], v[2]);
                break;
            case 2:     /* position */
                if (nv >= 3)
                    IDirect3DRMAnimation2_AddPositionKey(anim, (D3DVALUE)time, v[0], v[1], v[2]);
                break;
            default:
                FIXME("Animation key type %lu not supported.\n", type);
                return;
        }
    }
}

/* the frame an Animation refers to: a reference to a Frame object by
 * name (or a Frame inside the Animation, by its name) */
static struct d3drm_frame *animation_frame(IDirectXFileObject *child, IDirect3DRMFrame3 **roots, DWORD nroots)
{
    IDirectXFileDataReference *ref;
    IDirectXFileData *data = NULL;
    const GUID *guid;
    char name[128];
    DWORD len = sizeof(name);
    struct d3drm_frame *f = NULL;

    if (SUCCEEDED(IDirectXFileObject_QueryInterface(child, &IID_IDirectXFileDataReference, (void **)&ref)))
    {
        IDirectXFileDataReference_Resolve(ref, &data);
        IDirectXFileDataReference_Release(ref);
    }
    else if (SUCCEEDED(IDirectXFileObject_QueryInterface(child, &IID_IDirectXFileData, (void **)&data)))
    {
        if (FAILED(IDirectXFileData_GetType(data, &guid)) || !IsEqualGUID(guid, &TID_D3DRMFrame))
        {
            IDirectXFileData_Release(data);
            return NULL;
        }
    }
    if (!data)
        return NULL;
    if (SUCCEEDED(IDirectXFileData_GetName(data, name, &len)) && name[0])
    {
        DWORD i;
        for (i = 0; !f && i < nroots; ++i)
            f = find_frame(unsafe_impl_from_IDirect3DRMFrame3(roots[i]), name, 0);
    }
    IDirectXFileData_Release(data);
    return f;
}

static HRESULT load_animation(struct d3drm_animation_set *s, IDirectXFileData *data,
        IDirect3DRMFrame3 **roots, DWORD nroots)
{
    struct d3drm_animation *object;
    IDirect3DRMAnimation2 *anim;
    IDirectXFileObject *child;
    IDirectXFileData *cd;
    const GUID *guid;
    HRESULT hr;

    if (FAILED(hr = d3drm_animation_create(&object, s->d3drm)))
        return hr;
    anim = &object->IDirect3DRMAnimation2_iface;
    while (SUCCEEDED(IDirectXFileData_GetNextObject(data, &child)))
    {
        struct d3drm_frame *f;
        if ((f = animation_frame(child, roots, nroots)))
            IDirect3DRMAnimation2_SetFrame(anim, &f->IDirect3DRMFrame3_iface);
        else if (SUCCEEDED(IDirectXFileObject_QueryInterface(child, &IID_IDirectXFileData, (void **)&cd)))
        {
            if (SUCCEEDED(IDirectXFileData_GetType(cd, &guid)))
            {
                if (IsEqualGUID(guid, &TID_D3DRMAnimationKey))
                    load_key_data(anim, cd);
                else if (IsEqualGUID(guid, &TID_D3DRMAnimationOptions))
                {
                    DWORD size, *o;
                    if (SUCCEEDED(IDirectXFileData_GetData(cd, NULL, &size, (void **)&o)) && size >= 8)
                    {
                        /* openclosed: 0 closed, 1 open; positionquality:
                         * 0 spline, 1 linear */
                        D3DRMANIMATIONOPTIONS opt = (o[0] ? D3DRMANIMATION_OPEN : D3DRMANIMATION_CLOSED)
                                | (o[1] ? D3DRMANIMATION_LINEARPOSITION : D3DRMANIMATION_SPLINEPOSITION);
                        IDirect3DRMAnimation2_SetOptions(anim, opt);
                    }
                }
            }
            IDirectXFileData_Release(cd);
        }
        IDirectXFileObject_Release(child);
    }
    if (!object->frame)
        WARN("Animation without a frame we know.\n");
    hr = set2_AddAnimation(&s->IDirect3DRMAnimationSet2_iface, anim);
    IDirect3DRMAnimation2_Release(anim);
    return hr;
}

HRESULT d3drm_animation_set_load_data(IDirect3DRMAnimationSet2 *iface, IDirectXFileData *data,
        IDirect3DRMFrame3 **roots, DWORD nroots)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    IDirectXFileObject *child;
    IDirectXFileData *cd;
    const GUID *guid;
    char name[128];
    DWORD len = sizeof(name);

    if (SUCCEEDED(IDirectXFileData_GetName(data, name, &len)) && name[0] && !s->obj.name)
        d3drm_object_set_name(&s->obj, name);
    while (SUCCEEDED(IDirectXFileData_GetNextObject(data, &child)))
    {
        if (SUCCEEDED(IDirectXFileObject_QueryInterface(child, &IID_IDirectXFileData, (void **)&cd)))
        {
            if (SUCCEEDED(IDirectXFileData_GetType(cd, &guid)) && IsEqualGUID(guid, &TID_D3DRMAnimation))
                load_animation(s, cd, roots, nroots);
            IDirectXFileData_Release(cd);
        }
        IDirectXFileObject_Release(child);
    }
    return D3DRM_OK;
}

/* AnimationSet::Load: the file's frames are loaded below the parent
 * frame (as IDirect3DRM::Load does), then its first animation set (or
 * the one named) is read, its animations finding their frames by name
 * below the parent. */
static HRESULT WINAPI set2_Load(IDirect3DRMAnimationSet2 *iface, void *source, void *object_id,
        D3DRMLOADOPTIONS flags, D3DRMLOADTEXTURE3CALLBACK cb, void *ctx, IDirect3DRMFrame3 *parent)
{
    struct d3drm_animation_set *s = impl_from_IDirect3DRMAnimationSet2(iface);
    IDirect3DRM3 *rm3 = NULL;
    IDirectXFile *file = NULL;
    IDirectXFileEnumObject *e = NULL;
    IDirectXFileData *data;
    DXFILELOADOPTIONS lo;
    const GUID *guid;
    HRESULT hr, ret = D3DRMERR_NOTFOUND;
    BOOL found = FALSE;

    TRACE("iface %p, source %p, object_id %p, flags %#lx, cb %p, ctx %p, parent %p.\n",
            iface, source, object_id, flags, cb, ctx, parent);

    if (!source)
        return D3DRMERR_BADVALUE;
    switch (flags & 0xf)
    {
        case D3DRMLOAD_FROMFILE: lo = DXFILELOAD_FROMFILE; break;
        case D3DRMLOAD_FROMMEMORY: lo = DXFILELOAD_FROMMEMORY; break;
        default:
            FIXME("Load options %#lx not supported.\n", flags);
            return E_NOTIMPL;
    }
    if (parent)
    {
        IID *iids[] = { (IID *)&IID_IDirect3DRMFrame3 };
        if (FAILED(hr = IDirect3DRM_QueryInterface(s->d3drm, &IID_IDirect3DRM3, (void **)&rm3)))
            return hr;
        hr = IDirect3DRM3_Load(rm3, source, NULL, iids, 1, flags & 0xf, NULL, NULL,
                (D3DRMLOADTEXTURECALLBACK)cb, ctx, parent);
        IDirect3DRM3_Release(rm3);
        if (FAILED(hr))
            return hr;
    }

    if (FAILED(hr = DirectXFileCreate(&file)))
        return hr;
    if (FAILED(hr = IDirectXFile_RegisterTemplates(file, templates, strlen(templates)))
            || FAILED(hr = IDirectXFile_CreateEnumObject(file, source, lo, &e)))
    {
        IDirectXFile_Release(file);
        return D3DRMERR_BADFILE;
    }
    while (!found && SUCCEEDED(IDirectXFileEnumObject_GetNextDataObject(e, &data)))
    {
        if (SUCCEEDED(IDirectXFileData_GetType(data, &guid)) && IsEqualGUID(guid, &TID_D3DRMAnimationSet))
        {
            char name[128];
            DWORD len = sizeof(name);
            if (!object_id || ((flags & D3DRMLOAD_BYNAME) && SUCCEEDED(IDirectXFileData_GetName(data, name, &len))
                    && !strcmp(name, object_id)) || !(flags & (D3DRMLOAD_BYNAME | D3DRMLOAD_BYGUID | D3DRMLOAD_BYPOSITION)))
            {
                ret = d3drm_animation_set_load_data(iface, data, &parent, parent ? 1 : 0);
                found = TRUE;
            }
        }
        IDirectXFileData_Release(data);
    }
    IDirectXFileEnumObject_Release(e);
    IDirectXFile_Release(file);
    return ret;
}

static const struct IDirect3DRMAnimationSet2Vtbl set2_vtbl =
{
    set2_QueryInterface,
    set2_AddRef,
    set2_Release,
    set2_Clone,
    set2_AddDestroyCallback,
    set2_DeleteDestroyCallback,
    set2_SetAppData,
    set2_GetAppData,
    set2_SetName,
    set2_GetName,
    set2_GetClassName,
    set2_AddAnimation,
    set2_Load,
    set2_DeleteAnimation,
    set2_SetTime,
    set2_GetAnimations,
};

/* version 1: the same methods on the older interfaces */
#define S1(i) (&impl_from_IDirect3DRMAnimationSet(i)->IDirect3DRMAnimationSet2_iface)

static HRESULT WINAPI set1_QueryInterface(IDirect3DRMAnimationSet *iface, REFIID riid, void **out)
{
    return set2_QueryInterface(S1(iface), riid, out);
}

static ULONG WINAPI set1_AddRef(IDirect3DRMAnimationSet *iface) { return set2_AddRef(S1(iface)); }
static ULONG WINAPI set1_Release(IDirect3DRMAnimationSet *iface) { return set2_Release(S1(iface)); }

static HRESULT WINAPI set1_Clone(IDirect3DRMAnimationSet *iface, IUnknown *outer, REFIID iid, void **out)
{
    return set2_Clone(S1(iface), outer, iid, out);
}

static HRESULT WINAPI set1_AddDestroyCallback(IDirect3DRMAnimationSet *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return set2_AddDestroyCallback(S1(iface), cb, ctx);
}

static HRESULT WINAPI set1_DeleteDestroyCallback(IDirect3DRMAnimationSet *iface, D3DRMOBJECTCALLBACK cb, void *ctx)
{
    return set2_DeleteDestroyCallback(S1(iface), cb, ctx);
}

static HRESULT WINAPI set1_SetAppData(IDirect3DRMAnimationSet *iface, DWORD data)
{
    return set2_SetAppData(S1(iface), data);
}

static DWORD WINAPI set1_GetAppData(IDirect3DRMAnimationSet *iface) { return set2_GetAppData(S1(iface)); }

static HRESULT WINAPI set1_SetName(IDirect3DRMAnimationSet *iface, const char *name)
{
    return set2_SetName(S1(iface), name);
}

static HRESULT WINAPI set1_GetName(IDirect3DRMAnimationSet *iface, DWORD *size, char *name)
{
    return set2_GetName(S1(iface), size, name);
}

static HRESULT WINAPI set1_GetClassName(IDirect3DRMAnimationSet *iface, DWORD *size, char *name)
{
    return set2_GetClassName(S1(iface), size, name);
}

static HRESULT WINAPI set1_AddAnimation(IDirect3DRMAnimationSet *iface, IDirect3DRMAnimation *animation)
{
    IDirect3DRMAnimation2 *a2;
    HRESULT hr;
    if (!animation)
        return D3DRMERR_BADOBJECT;
    if (FAILED(hr = IDirect3DRMAnimation_QueryInterface(animation, &IID_IDirect3DRMAnimation2, (void **)&a2)))
        return hr;
    hr = set2_AddAnimation(S1(iface), a2);
    IDirect3DRMAnimation2_Release(a2);
    return hr;
}

static HRESULT WINAPI set1_Load(IDirect3DRMAnimationSet *iface, void *source, void *object_id,
        D3DRMLOADOPTIONS flags, D3DRMLOADTEXTURECALLBACK cb, void *ctx, IDirect3DRMFrame *parent)
{
    IDirect3DRMFrame3 *p3 = NULL;
    HRESULT hr;
    if (parent && FAILED(hr = IDirect3DRMFrame_QueryInterface(parent, &IID_IDirect3DRMFrame3, (void **)&p3)))
        return hr;
    hr = set2_Load(S1(iface), source, object_id, flags, (D3DRMLOADTEXTURE3CALLBACK)cb, ctx, p3);
    if (p3)
        IDirect3DRMFrame3_Release(p3);
    return hr;
}

static HRESULT WINAPI set1_DeleteAnimation(IDirect3DRMAnimationSet *iface, IDirect3DRMAnimation *animation)
{
    IDirect3DRMAnimation2 *a2;
    HRESULT hr;
    if (!animation)
        return D3DRMERR_BADOBJECT;
    if (FAILED(hr = IDirect3DRMAnimation_QueryInterface(animation, &IID_IDirect3DRMAnimation2, (void **)&a2)))
        return hr;
    hr = set2_DeleteAnimation(S1(iface), a2);
    IDirect3DRMAnimation2_Release(a2);
    return hr;
}

static HRESULT WINAPI set1_SetTime(IDirect3DRMAnimationSet *iface, D3DVALUE time)
{
    return set2_SetTime(S1(iface), time);
}

static const struct IDirect3DRMAnimationSetVtbl set1_vtbl =
{
    set1_QueryInterface,
    set1_AddRef,
    set1_Release,
    set1_Clone,
    set1_AddDestroyCallback,
    set1_DeleteDestroyCallback,
    set1_SetAppData,
    set1_GetAppData,
    set1_SetName,
    set1_GetName,
    set1_GetClassName,
    set1_AddAnimation,
    set1_Load,
    set1_DeleteAnimation,
    set1_SetTime,
};

HRESULT d3drm_animation_set_create(IDirect3DRMAnimationSet2 **out, IDirect3DRM *d3drm)
{
    static const char classname[] = "AnimationSet";
    struct d3drm_animation_set *s;

    if (!out)
        return D3DRMERR_BADVALUE;
    *out = NULL;
    if (!(s = calloc(1, sizeof(*s))))
        return E_OUTOFMEMORY;
    s->IDirect3DRMAnimationSet_iface.lpVtbl = &set1_vtbl;
    s->IDirect3DRMAnimationSet2_iface.lpVtbl = &set2_vtbl;
    s->d3drm = d3drm;
    IDirect3DRM_AddRef(d3drm);
    d3drm_object_init(&s->obj, classname);
    *out = &s->IDirect3DRMAnimationSet2_iface;
    return D3DRM_OK;
}
