/* D3DRM.DLL for win98rw: drawing Retained Mode scenes through our
 * Direct3D Immediate Mode (D3DIM.DLL), with the DirectX 5 interfaces
 * IDirect3D2, IDirect3DDevice2 and IDirect3DViewport2.
 *
 *   Viewport::Render(frame)
 *     camera:  view = inverse of the camera frame's world matrix,
 *              projection from the viewport's front/back/field box
 *     lights:  every light of the scene (any frame of it), in world
 *              coordinates, as IDirect3DLight objects of the viewport
 *     frames:  world matrix, then each visual: mesh builders (faces
 *              grouped by material into indexed triangle lists, kept
 *              until the builder changes), meshes (their groups), frames
 *              used as visuals, user visuals (the program's callback
 *              draws); then the child frames
 *   Device::Update: a device made from a clipper copies its render target
 *              to the window
 *
 * Written for win98rw from the DirectX SDK documentation of Direct3D
 * Retained Mode; the rest of D3DRM.DLL comes from Wine.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3drm_private.h"

struct rm_batch
{
    D3DVERTEX *v;
    WORD *idx;
    DWORD nv, ni;
    D3DCOLOR color;
    IDirect3DRMMaterial2 *material;     /* no references: the builder holds them */
    IDirect3DRMTexture3 *texture;
};

struct rm_cache
{
    DWORD version;
    unsigned nb;
    struct rm_batch *b;
};

/* what a frame passes to its visuals */
struct rm_ctx
{
    struct d3drm_device *dev;
    D3DRMRENDERQUALITY quality;
    D3DRMMATERIALMODE mode;             /* resolved: FROMMESH or FROMFRAME */
    D3DCOLOR color;
    IDirect3DRMMaterial2 *material;
    IDirect3DRMTexture3 *texture;
    BOOL zbuffer;
    int depth;                          /* frames used as visuals, against loops */
    struct d3drm_frame *scene;          /* for the lights of shadows */
    const struct rm_scene *base;
};

/* the device's state for a whole Render: set at its start, and again
 * after a user visual, whose callback leaves its own */
struct rm_scene
{
    struct d3drm_viewport *vp;
    IDirect3DViewport2 *vp2;
    struct d3drm_matrix view, proj;
    struct d3drm_frame *scene;          /* for the fog */
    D3DCOLOR ambient;
    SIZE_T nb_enabled;                  /* used of vp->enabled */
};

/* a light with an enable frame: turned on and off as frames are drawn */
struct rm_light
{
    IDirect3DLight *light;
    struct d3drm_frame *enable;
    D3DLIGHT2 d;
    BOOL on;
};

static void scene_states(struct d3drm_device *dev, const struct rm_scene *b);
static void frame_lights(const struct rm_scene *b, const struct d3drm_frame *frame);

static const struct d3drm_matrix ident =
{
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f,
};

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

static void colorvalue(D3DCOLORVALUE *d, D3DCOLOR c)
{
    d->r = RGBA_GETRED(c) / 255.0f;
    d->g = RGBA_GETGREEN(c) / 255.0f;
    d->b = RGBA_GETBLUE(c) / 255.0f;
    d->a = RGBA_GETALPHA(c) / 255.0f;
}

static DWORD f2dw(float f)
{
    union { float f; DWORD d; } u;
    u.f = f;
    return u.d;
}

static BOOL grow(void **p, SIZE_T *size, SIZE_T n, SIZE_T elem)
{
    return d3drm_array_reserve(p, size, n, elem);
}

/* ---------------------------------------------------------- the device */

HRESULT d3drm_device_attach(struct d3drm_device *device)
{
    IDirect3DMaterial2 *mat;
    HRESULT hr;

    if (device->dev2)
        return D3DRM_OK;
    if (FAILED(hr = IDirect3DDevice_QueryInterface(device->device, &IID_IDirect3DDevice2, (void **)&device->dev2)))
    {
        /* a Direct3D 1 device a program made itself: a second device of
         * our own on the same render target */
        IDirectDrawSurface *surf;
        IDirect3D2 *d3d2;
        IDirect3DDevice2 *d2;
        if (FAILED(hr = IDirectDrawSurface_QueryInterface(device->render_target, &IID_IDirectDrawSurface, (void **)&surf)))
            return hr;
        hr = IDirectDraw_QueryInterface(device->ddraw, &IID_IDirect3D2, (void **)&d3d2);
        if (SUCCEEDED(hr))
        {
            hr = IDirect3D2_CreateDevice(d3d2, &IID_IDirect3DRGBDevice, surf, &d2);
            if (SUCCEEDED(hr))
                device->dev2 = d2;
            IDirect3D2_Release(d3d2);
        }
        IDirectDrawSurface_Release(surf);
        if (FAILED(hr))
            return hr;
    }
    if (FAILED(hr = IDirect3DDevice2_GetDirect3D(device->dev2, &device->d3d2)))
        return hr;
    if (FAILED(hr = IDirect3D2_CreateMaterial(device->d3d2, &mat, NULL)))
        return hr;
    device->mat = mat;
    if (FAILED(hr = IDirect3DMaterial2_GetHandle(mat, device->dev2, &device->hmat)))
        return hr;
    d3drm_add_device(device->d3drm, device);
    return D3DRM_OK;
}

void d3drm_device_detach(struct d3drm_device *device)
{
    SIZE_T i;
    for (i = 0; i < device->nb_viewports; ++i)
        device->viewports[i]->device = NULL;
    free(device->viewports);
    device->viewports = NULL;
    device->nb_viewports = 0;
    free(device->update_cbs);
    free(device->vbuf);
    free(device->lvbuf);
    free(device->ibuf);
    if (device->mat)
        IDirect3DMaterial2_Release(device->mat);
    if (device->d3d2)
        IDirect3D2_Release(device->d3d2);
    if (device->dev2)
    {
        d3drm_remove_device(device->d3drm, device);
        IDirect3DDevice2_Release(device->dev2);
    }
    device->mat = NULL;
    device->d3d2 = NULL;
    device->dev2 = NULL;
}

void d3drm_viewport_gone(struct d3drm_viewport *viewport)
{
    struct d3drm_device *dev = viewport->device;
    SIZE_T i;

    for (i = 0; i < viewport->nb_d3d_lights; ++i)
    {
        if (viewport->d3d_viewport)
            IDirect3DViewport_DeleteLight(viewport->d3d_viewport, viewport->d3d_lights[i]);
        IDirect3DLight_Release(viewport->d3d_lights[i]);
    }
    free(viewport->d3d_lights);
    viewport->d3d_lights = NULL;
    viewport->nb_d3d_lights = 0;
    free(viewport->enabled);
    viewport->enabled = NULL;
    viewport->enabled_size = 0;
    if (!dev)
        return;
    for (i = 0; i < dev->nb_viewports; ++i)
        if (dev->viewports[i] == viewport)
        {
            memmove(&dev->viewports[i], &dev->viewports[i + 1], (dev->nb_viewports - i - 1) * sizeof(*dev->viewports));
            dev->nb_viewports--;
            break;
        }
}

/* --------------------------------------------------------- textures */

void d3drm_texture_release_surface(struct d3drm_texture *texture)
{
    if (texture->rsurf)
        IDirectDrawSurface_Release(texture->rsurf);
    texture->rsurf = NULL;
    texture->rhandle = 0;
    texture->rdev = NULL;
}

static int mask_shift(ULONG m)
{
    int s = 0;
    if (!m)
        return 0;
    while (!(m & 1))
    {
        m >>= 1;
        s++;
    }
    return s;
}

static BYTE mask_get(ULONG v, ULONG m)
{
    int s = mask_shift(m), bits = 0;
    ULONG t;
    if (!m)
        return 0;
    for (t = m >> s; t & 1; t >>= 1)
        bits++;
    v = (v & m) >> s;
    return bits >= 8 ? (BYTE)(v >> (bits - 8)) : (BYTE)(v * 255 / ((1u << bits) - 1));
}

/* the texel of an image at x, y as 0x00RRGGBB */
static DWORD image_texel(const D3DRMIMAGE *im, int x, int y)
{
    const BYTE *row = (const BYTE *)im->buffer1 + y * im->bytes_per_line;
    ULONG v;
    if (im->rgb)
    {
        switch (im->depth)
        {
            case 8: v = row[x]; break;
            case 16: v = ((const WORD *)row)[x]; break;
            case 24: v = row[x * 3] | row[x * 3 + 1] << 8 | row[x * 3 + 2] << 16; break;
            default: v = ((const DWORD *)row)[x]; break;
        }
        return (DWORD)mask_get(v, im->red_mask) << 16 | (DWORD)mask_get(v, im->green_mask) << 8
                | mask_get(v, im->blue_mask);
    }
    switch (im->depth)
    {
        case 1: v = row[x >> 3] >> (7 - (x & 7)) & 1; break;
        case 2: v = row[x >> 2] >> (6 - 2 * (x & 3)) & 3; break;
        case 4: v = row[x >> 1] >> (x & 1 ? 0 : 4) & 15; break;
        case 16: v = ((const WORD *)row)[x]; break;
        default: v = row[x]; break;
    }
    if (!im->palette || (int)v >= im->palette_size)
        return 0;
    return (DWORD)im->palette[v].red << 16 | (DWORD)im->palette[v].green << 8 | im->palette[v].blue;
}

/* a texture surface in the device's DirectDraw, made from the image
 * (32-bit X888 in system memory: the rasterizer converts every format to
 * 32 bits anyway, so this keeps all the colour the image has) */
static D3DTEXTUREHANDLE texture_handle(struct d3drm_device *dev, IDirect3DRMTexture3 *iface)
{
    struct d3drm_texture *tex = d3drm_texture_from((IUnknown *)iface);
    IDirect3DTexture2 *t2;
    IDirectDrawSurface *surf = NULL;
    DDSURFACEDESC sd;
    D3DTEXTUREHANDLE h = 0;

    if (!tex)
        return 0;
    if (tex->rdev == dev && tex->rhandle)
        return tex->rhandle;
    d3drm_texture_release_surface(tex);

    if (tex->surface)
    {
        /* made from a surface: use it as it is */
        surf = tex->surface;
        IDirectDrawSurface_AddRef(surf);
    }
    else if (tex->image && tex->image->buffer1 && tex->image->width > 0 && tex->image->height > 0)
    {
        const D3DRMIMAGE *im = tex->image;
        int x, y;
        memset(&sd, 0, sizeof(sd));
        sd.dwSize = sizeof(sd);
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        sd.dwWidth = im->width;
        sd.dwHeight = im->height;
        sd.ddpfPixelFormat.dwSize = sizeof(sd.ddpfPixelFormat);
        sd.ddpfPixelFormat.dwFlags = DDPF_RGB;
        sd.ddpfPixelFormat.dwRGBBitCount = 32;
        sd.ddpfPixelFormat.dwRBitMask = 0xff0000;
        sd.ddpfPixelFormat.dwGBitMask = 0x00ff00;
        sd.ddpfPixelFormat.dwBBitMask = 0x0000ff;
        if (FAILED(IDirectDraw_CreateSurface(dev->ddraw, &sd, &surf, NULL)))
            return 0;
        memset(&sd, 0, sizeof(sd));
        sd.dwSize = sizeof(sd);
        if (FAILED(IDirectDrawSurface_Lock(surf, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL)))
        {
            IDirectDrawSurface_Release(surf);
            return 0;
        }
        for (y = 0; y < im->height; ++y)
        {
            DWORD *d = (DWORD *)((BYTE *)sd.lpSurface + y * sd.lPitch);
            for (x = 0; x < im->width; ++x)
                d[x] = image_texel(im, x, y);
        }
        IDirectDrawSurface_Unlock(surf, NULL);
        if (tex->transparency)
        {
            DDCOLORKEY key;
            key.dwColorSpaceLowValue = key.dwColorSpaceHighValue = tex->transparent_color & 0xffffff;
            IDirectDrawSurface_SetColorKey(surf, DDCKEY_SRCBLT, &key);
        }
    }
    if (!surf)
        return 0;
    if (SUCCEEDED(IDirectDrawSurface_QueryInterface(surf, &IID_IDirect3DTexture2, (void **)&t2)))
    {
        if (FAILED(IDirect3DTexture2_GetHandle(t2, dev->dev2, &h)))
            h = 0;
        IDirect3DTexture2_Release(t2);
    }
    if (!h)
    {
        IDirectDrawSurface_Release(surf);
        return 0;
    }
    tex->rsurf = surf;
    tex->rdev = dev;
    tex->rhandle = h;
    return h;
}

/* ------------------------------------------------------------ batches */

void d3drm_mesh_builder_free_cache(struct d3drm_mesh_builder *mb)
{
    unsigned i;
    if (!mb->cache)
        return;
    for (i = 0; i < mb->cache->nb; ++i)
    {
        free(mb->cache->b[i].v);
        free(mb->cache->b[i].idx);
    }
    free(mb->cache->b);
    free(mb->cache);
    mb->cache = NULL;
}

/* the faces of one material as an indexed triangle list; a vertex is
 * shared by the faces that use it with the same normal */
static BOOL batch_build(struct d3drm_mesh_builder *mb, struct rm_batch *b, int k)
{
    const DWORD *p = mb->pFaceData, *end = p + mb->face_data_size;
    DWORD *slot, *slot_n, nf, i, j, maxv = 0, maxi = 0;
    SIZE_T vsize = 0, isize = 0;

    if (!(slot = malloc((mb->nb_vertices + 1) * 2 * sizeof(DWORD))))
        return FALSE;
    slot_n = slot + mb->nb_vertices + 1;
    for (i = 0; i < mb->nb_vertices; ++i)
        slot[i] = ~0u;
    b->v = NULL;
    b->idx = NULL;
    b->nv = b->ni = 0;
    for (nf = 0; p && p < end && *p; ++nf)
    {
        DWORD n = *p++, first = 0, prev = 0;
        if (p + 2 * n > end)
            break;
        if (k >= 0 && mb->material_indices && nf < mb->nb_faces && (int)mb->material_indices[nf] != k)
        {
            p += 2 * n;
            continue;
        }
        for (j = 0; j < n; ++j, p += 2)
        {
            DWORD vi = p[0], ni = p[1], out;
            if (vi >= mb->nb_vertices)
                vi = 0;
            if (slot[vi] != ~0u && slot_n[vi] == ni)
                out = slot[vi];
            else
            {
                D3DVERTEX *v;
                if (!grow((void **)&b->v, &vsize, b->nv + 1, sizeof(*b->v)) || b->nv >= 0xffff)
                    goto fail;
                v = &b->v[b->nv];
                v->x = mb->vertices[vi].x;
                v->y = mb->vertices[vi].y;
                v->z = mb->vertices[vi].z;
                if (ni < mb->nb_normals)
                {
                    v->nx = mb->normals[ni].x;
                    v->ny = mb->normals[ni].y;
                    v->nz = mb->normals[ni].z;
                }
                else
                    v->nx = v->ny = v->nz = 0.0f;
                if (vi < mb->nb_coords2d)
                {
                    const float *uv = (const float *)mb->pCoords2d + vi * 2;
                    v->tu = uv[0];
                    v->tv = uv[1];
                }
                else
                    v->tu = v->tv = 0.0f;
                out = slot[vi] = b->nv++;
                slot_n[vi] = ni;
            }
            if (j == 0)
                first = out;
            else if (j >= 2)
            {
                if (!grow((void **)&b->idx, &isize, b->ni + 3, sizeof(*b->idx)))
                    goto fail;
                b->idx[b->ni++] = (WORD)first;
                b->idx[b->ni++] = (WORD)prev;
                b->idx[b->ni++] = (WORD)out;
            }
            prev = out;
        }
    }
    (void)maxv;
    (void)maxi;
    free(slot);
    return TRUE;
fail:
    free(slot);
    free(b->v);
    free(b->idx);
    b->v = NULL;
    b->idx = NULL;
    b->nv = b->ni = 0;
    return FALSE;
}

static struct rm_cache *builder_cache(struct d3drm_mesh_builder *mb)
{
    struct rm_cache *c;
    unsigned i, n;

    if (mb->cache && mb->cache->version == mb->version)
        return mb->cache;
    d3drm_mesh_builder_free_cache(mb);
    if (!(c = calloc(1, sizeof(*c))))
        return NULL;
    n = mb->nb_materials && mb->material_indices ? mb->nb_materials : 1;
    if (!(c->b = calloc(n, sizeof(*c->b))))
    {
        free(c);
        return NULL;
    }
    for (i = 0; i < n; ++i)
    {
        struct rm_batch *b = &c->b[c->nb];
        int k = n > 1 || (mb->nb_materials && mb->material_indices) ? (int)i : -1;
        if (!batch_build(mb, b, k))
            continue;
        if (!b->ni)
        {
            free(b->v);
            free(b->idx);
            continue;
        }
        if (k >= 0)
        {
            b->color = mb->materials[i].color;
            b->material = mb->materials[i].material;
            b->texture = mb->materials[i].texture;
        }
        else
        {
            b->color = mb->color;
            b->material = mb->material;
            b->texture = mb->texture;
        }
        c->nb++;
    }
    c->version = mb->version;
    mb->cache = c;
    return c;
}

/* ------------------------------------------------------------ drawing */

static void set_rs(struct d3drm_device *dev, D3DRENDERSTATETYPE s, DWORD v)
{
    IDirect3DDevice2_SetRenderState(dev->dev2, s, v);
}

static DWORD quality_min(DWORD a, DWORD b)
{
    DWORD shade = min(a & D3DRMSHADE_MASK, b & D3DRMSHADE_MASK);
    DWORD light = min(a & D3DRMLIGHT_MASK, b & D3DRMLIGHT_MASK);
    DWORD fill = min(a & D3DRMFILL_MASK, b & D3DRMFILL_MASK);
    return shade | light | fill;
}

static void draw_batch(const struct rm_ctx *ctx, DWORD quality, const D3DVERTEX *v, DWORD nv, const WORD *idx,
        DWORD ni, D3DCOLOR color, IDirect3DRMMaterial2 *material, IDirect3DRMTexture3 *texture,
        const D3DCOLOR *vcolors, BOOL perspective)
{
    struct d3drm_device *dev = ctx->dev;
    struct d3drm_material *m;
    struct d3drm_texture *tex;
    D3DTEXTUREHANDLE th = 0;
    D3DMATERIAL mat;
    BOOL lit, alpha;
    DWORD fill;

    if (!nv || !ni)
        return;
    if (ctx->mode == D3DRMMATERIAL_FROMFRAME)
    {
        color = ctx->color;
        material = ctx->material;
        if (ctx->texture)
            texture = ctx->texture;
    }
    quality = quality_min(quality, ctx->quality);
    lit = (quality & D3DRMLIGHT_MASK) == D3DRMLIGHT_ON;
    fill = quality & D3DRMFILL_MASK;

    set_rs(dev, D3DRENDERSTATE_SHADEMODE, (quality & D3DRMSHADE_MASK) == D3DRMSHADE_FLAT ? D3DSHADE_FLAT : D3DSHADE_GOURAUD);
    set_rs(dev, D3DRENDERSTATE_FILLMODE, fill == D3DRMFILL_POINTS ? D3DFILL_POINT
            : fill == D3DRMFILL_WIREFRAME ? D3DFILL_WIREFRAME : D3DFILL_SOLID);
    if (texture)
        th = texture_handle(dev, texture);
    set_rs(dev, D3DRENDERSTATE_TEXTUREHANDLE, th);
    tex = th ? d3drm_texture_from((IUnknown *)texture) : NULL;
    set_rs(dev, D3DRENDERSTATE_COLORKEYENABLE, tex && tex->transparency);
    set_rs(dev, D3DRENDERSTATE_TEXTUREPERSPECTIVE, perspective);
    alpha = RGBA_GETALPHA(color) < 255;
    set_rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, alpha);
    if (alpha)
    {
        set_rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
        set_rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    }

    if (lit && !vcolors)
    {
        memset(&mat, 0, sizeof(mat));
        mat.dwSize = sizeof(mat);
        colorvalue(&mat.diffuse, color);
        mat.ambient = mat.diffuse;
        if ((m = d3drm_material_from((IUnknown *)material)))
        {
            mat.specular.r = m->specular.r;
            mat.specular.g = m->specular.g;
            mat.specular.b = m->specular.b;
            mat.power = m->power;
            mat.emissive.r = m->emissive.r;
            mat.emissive.g = m->emissive.g;
            mat.emissive.b = m->emissive.b;
        }
        IDirect3DMaterial2_SetMaterial(dev->mat, &mat);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_MATERIAL, dev->hmat);
        set_rs(dev, D3DRENDERSTATE_SPECULARENABLE, m && m->power > 0.0f);
        IDirect3DDevice2_DrawIndexedPrimitive(dev->dev2, D3DPT_TRIANGLELIST, D3DVT_VERTEX, (void *)v, nv,
                (WORD *)idx, ni, D3DDP_WAIT);
    }
    else
    {
        /* unlit (or coloured by vertex): the colour as it is */
        DWORD i;
        if (!grow((void **)&dev->lvbuf, &dev->lvbuf_size, nv, sizeof(*dev->lvbuf)))
            return;
        for (i = 0; i < nv; ++i)
        {
            D3DLVERTEX *l = &dev->lvbuf[i];
            l->x = v[i].x;
            l->y = v[i].y;
            l->z = v[i].z;
            l->dwReserved = 0;
            l->color = vcolors ? vcolors[i] : color;
            l->specular = 0;
            l->tu = v[i].tu;
            l->tv = v[i].tv;
        }
        set_rs(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);
        IDirect3DDevice2_DrawIndexedPrimitive(dev->dev2, D3DPT_TRIANGLELIST, D3DVT_LVERTEX, dev->lvbuf, nv,
                (WORD *)idx, ni, D3DDP_WAIT);
    }
    dev->triangles += ni / 3;
}

static void draw_builder(const struct rm_ctx *ctx, struct d3drm_mesh_builder *mb)
{
    struct rm_cache *c = builder_cache(mb);
    unsigned i;
    if (!c)
        return;
    for (i = 0; i < c->nb; ++i)
        draw_batch(ctx, mb->quality, c->b[i].v, c->b[i].nv, c->b[i].idx, c->b[i].ni, c->b[i].color,
                c->b[i].material, c->b[i].texture, NULL, mb->perspective);
}

static void draw_mesh(const struct rm_ctx *ctx, struct d3drm_mesh *mesh)
{
    struct d3drm_device *dev = ctx->dev;
    SIZE_T g;
    for (g = 0; g < mesh->nb_groups; ++g)
    {
        const struct mesh_group *grp = &mesh->groups[g];
        const unsigned *f = grp->face_data, *end = f + grp->face_data_size;
        DWORD ni = 0, i, n;
        if (!grp->nb_vertices || !grp->vertices || !f)
            continue;
        if (!grow((void **)&dev->vbuf, &dev->vbuf_size, grp->nb_vertices, sizeof(*dev->vbuf)))
            return;
        for (i = 0; i < grp->nb_vertices; ++i)
        {
            const D3DRMVERTEX *s = &grp->vertices[i];
            D3DVERTEX *d = &dev->vbuf[i];
            d->x = s->position.x; d->y = s->position.y; d->z = s->position.z;
            d->nx = s->normal.x; d->ny = s->normal.y; d->nz = s->normal.z;
            d->tu = s->tu; d->tv = s->tv;
        }
        while (f < end)
        {
            n = grp->vertex_per_face ? grp->vertex_per_face : *f++;
            if (!n || f + n > end)
                break;
            if (!grow((void **)&dev->ibuf, &dev->ibuf_size, ni + 3 * (n - 2), sizeof(*dev->ibuf)))
                return;
            for (i = 2; i < n; ++i)
            {
                if (f[0] >= grp->nb_vertices || f[i - 1] >= grp->nb_vertices || f[i] >= grp->nb_vertices)
                    continue;
                dev->ibuf[ni++] = (WORD)f[0];
                dev->ibuf[ni++] = (WORD)f[i - 1];
                dev->ibuf[ni++] = (WORD)f[i];
            }
            f += n;
        }
        draw_batch(ctx, D3DRMRENDER_GOURAUD, dev->vbuf, grp->nb_vertices, dev->ibuf, ni, grp->color,
                grp->material, grp->texture, NULL, FALSE);
    }
}

static void draw_frame(struct rm_ctx ctx, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world);

/* ---------------------------------------------------------- shadows */

/* the world matrix of the frame that holds this light */
static BOOL light_world(struct d3drm_frame *f, IDirect3DRMLight *light, const struct d3drm_matrix *parent_world,
        struct d3drm_matrix *out, int depth)
{
    struct d3drm_matrix world;
    SIZE_T i;
    if (!f || depth > 64)
        return FALSE;
    mat_mul(&world, &f->transform, parent_world);
    for (i = 0; i < f->nb_lights; ++i)
        if (f->lights[i] == light)
        {
            *out = world;
            return TRUE;
        }
    for (i = 0; i < f->nb_children; ++i)
        if (light_world(unsafe_impl_from_IDirect3DRMFrame3(f->children[i]), light, &world, out, depth + 1))
            return TRUE;
    return FALSE;
}

/* the faces of the shadowed visual moved onto the plane along the
 * light's rays (in world coordinates), then drawn unlit in black */
static void draw_shadow(const struct rm_ctx *ctx, struct d3drm_shadow *sh, const struct d3drm_matrix *world)
{
    struct d3drm_device *dev = ctx->dev;
    struct d3drm_light *l = d3drm_light_from((IUnknown *)sh->light);
    struct d3drm_mesh_builder *mb = d3drm_mesh_builder_from(sh->visual);
    struct d3drm_mesh *mesh = mb ? NULL : d3drm_mesh_from(sh->visual);
    struct d3drm_matrix lw;
    struct rm_ctx sub;
    float L[4], P[4], dot, eps;
    D3DCOLOR black;
    unsigned b;
    SIZE_T g;

    if (!l || (!mb && !mesh) || l->type == D3DRMLIGHT_AMBIENT || !ctx->scene
            || !light_world(ctx->scene, sh->light, &ident, &lw, 0))
        return;
    if (l->type == D3DRMLIGHT_DIRECTIONAL)
    {
        /* a light at infinity, against its direction */
        L[0] = -lw._31; L[1] = -lw._32; L[2] = -lw._33; L[3] = 0.0f;
    }
    else
    {
        L[0] = lw._41; L[1] = lw._42; L[2] = lw._43; L[3] = 1.0f;
    }
    P[0] = sh->normal.x;
    P[1] = sh->normal.y;
    P[2] = sh->normal.z;
    P[3] = -(sh->normal.x * sh->point.x + sh->normal.y * sh->point.y + sh->normal.z * sh->point.z);
    dot = P[0] * L[0] + P[1] * L[1] + P[2] * L[2] + P[3] * L[3];
    if (dot > -1e-6f && dot < 1e-6f)
        return;
    /* lifted a little off the plane towards the light, against the
     * plane's own pixels */
    eps = dot > 0.0f ? 0.002f : -0.002f;

    sub = *ctx;
    sub.mode = D3DRMMATERIAL_FROMFRAME;
    black = (sh->options & D3DRMSHADOW_TRUEALPHA) ? RGBA_MAKE(0, 0, 0, 128) : RGBA_MAKE(0, 0, 0, 255);
    sub.color = black;
    sub.material = NULL;
    sub.texture = NULL;
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)&ident);
    set_rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);

    for (b = 0, g = 0;; ++b, ++g)
    {
        const D3DVERTEX *src;
        const WORD *idx;
        DWORD nv, ni, i;
        D3DVERTEX *v;
        if (mb)
        {
            struct rm_cache *c = builder_cache(mb);
            if (!c || b >= c->nb)
                break;
            src = c->b[b].v;
            nv = c->b[b].nv;
            idx = c->b[b].idx;
            ni = c->b[b].ni;
        }
        else
        {
            const struct mesh_group *grp;
            const unsigned *f, *end;
            D3DVERTEX *dv;
            if (g >= mesh->nb_groups)
                break;
            grp = &mesh->groups[g];
            f = grp->face_data;
            end = f + grp->face_data_size;
            if (!grp->nb_vertices || !grp->vertices || !f)
                continue;
            if (!(dv = malloc(grp->nb_vertices * sizeof(*dv))))
                break;
            for (i = 0; i < grp->nb_vertices; ++i)
            {
                dv[i].x = grp->vertices[i].position.x;
                dv[i].y = grp->vertices[i].position.y;
                dv[i].z = grp->vertices[i].position.z;
            }
            ni = 0;
            while (f < end)
            {
                DWORD n = grp->vertex_per_face ? grp->vertex_per_face : *f++, k;
                if (!n || f + n > end)
                    break;
                if (!grow((void **)&dev->ibuf, &dev->ibuf_size, ni + 3 * (n - 2), sizeof(*dev->ibuf)))
                    break;
                for (k = 2; k < n; ++k)
                    if (f[0] < grp->nb_vertices && f[k - 1] < grp->nb_vertices && f[k] < grp->nb_vertices)
                    {
                        dev->ibuf[ni++] = (WORD)f[0];
                        dev->ibuf[ni++] = (WORD)f[k - 1];
                        dev->ibuf[ni++] = (WORD)f[k];
                    }
                f += n;
            }
            src = dv;
            nv = grp->nb_vertices;
            idx = dev->ibuf;
        }
        if ((v = malloc(nv * sizeof(*v))))
        {
            for (i = 0; i < nv; ++i)
            {
                /* world position x, then x' = dot * x - L (P . x) */
                float x = src[i].x * world->_11 + src[i].y * world->_21 + src[i].z * world->_31 + world->_41;
                float y = src[i].x * world->_12 + src[i].y * world->_22 + src[i].z * world->_32 + world->_42;
                float z = src[i].x * world->_13 + src[i].y * world->_23 + src[i].z * world->_33 + world->_43;
                float px = P[0] * x + P[1] * y + P[2] * z + P[3];
                float w = dot - L[3] * px;
                if (w > -1e-6f && w < 1e-6f)
                    w = w < 0.0f ? -1e-6f : 1e-6f;
                v[i].x = (dot * x - L[0] * px) / w + P[0] * eps;
                v[i].y = (dot * y - L[1] * px) / w + P[1] * eps;
                v[i].z = (dot * z - L[2] * px) / w + P[2] * eps;
                v[i].nx = v[i].ny = v[i].nz = 0.0f;
                v[i].tu = v[i].tv = 0.0f;
            }
            draw_batch(&sub, D3DRMSHADE_FLAT | D3DRMLIGHT_OFF | D3DRMFILL_SOLID, v, nv, idx, ni, black,
                    NULL, NULL, NULL, FALSE);
            free(v);
        }
        if (!mb)
            free((void *)src);
    }
    set_rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)world);
}

/* the callback answers whether the visual can be seen, then draws with the
 * device's Immediate Mode interface; it may take the visual away */
static void draw_user_visual(const struct rm_ctx *ctx, struct d3drm_user_visual *uv, const struct d3drm_matrix *world)
{
    IDirect3DRMUserVisual *iface = &uv->IDirect3DRMUserVisual_iface;
    IDirect3DRMDevice *dev = &ctx->dev->IDirect3DRMDevice_iface;
    IDirect3DRMViewport *vp = &ctx->base->vp->IDirect3DRMViewport_iface;

    if (!uv->cb)
        return;
    IUnknown_AddRef((IUnknown *)iface);
    if (uv->cb(iface, uv->ctx, D3DRMUSERVISUAL_CANSEE, dev, vp))
        uv->cb(iface, uv->ctx, D3DRMUSERVISUAL_RENDER, dev, vp);
    IUnknown_Release((IUnknown *)iface);
    scene_states(ctx->dev, ctx->base);
    IDirect3DDevice2_SetTransform(ctx->dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)world);
    set_rs(ctx->dev, D3DRENDERSTATE_ZENABLE, ctx->zbuffer);
}

static void draw_visual(const struct rm_ctx *ctx, IDirect3DRMVisual *visual, const struct d3drm_matrix *world)
{
    struct d3drm_mesh_builder *mb;
    struct d3drm_mesh *mesh;
    struct d3drm_frame *f;

    struct d3drm_shadow *sh;
    struct d3drm_user_visual *uv;

    if ((mb = d3drm_mesh_builder_from((IUnknown *)visual)))
        draw_builder(ctx, mb);
    else if ((sh = d3drm_shadow_from((IUnknown *)visual)))
        draw_shadow(ctx, sh, world);
    else if ((mesh = d3drm_mesh_from((IUnknown *)visual)))
        draw_mesh(ctx, mesh);
    else if ((uv = d3drm_user_visual_from((IUnknown *)visual)))
        draw_user_visual(ctx, uv, world);
    else if ((f = unsafe_impl_from_IDirect3DRMFrame3((IDirect3DRMFrame3 *)visual)) && ctx->depth < 16)
    {
        /* a frame used as a visual: its hierarchy drawn here */
        struct rm_ctx sub = *ctx;
        sub.depth++;
        draw_frame(sub, f, world);
        IDirect3DDevice2_SetTransform(ctx->dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)world);
    }
}

static void draw_frame(struct rm_ctx ctx, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world)
{
    struct d3drm_matrix world;
    SIZE_T i;

    if (!(frame->traversal_options & D3DRMFRAME_RENDERENABLE))
        return;
    mat_mul(&world, &frame->transform, parent_world);
    if (frame->material_mode == D3DRMMATERIAL_FROMFRAME)
    {
        ctx.mode = D3DRMMATERIAL_FROMFRAME;
        ctx.color = frame->color;
        ctx.material = frame->material;
        ctx.texture = frame->texture;
    }
    else if (frame->material_mode == D3DRMMATERIAL_FROMMESH)
        ctx.mode = D3DRMMATERIAL_FROMMESH;
    if (frame->zbuffer_mode != D3DRMZBUFFER_FROMPARENT)
        ctx.zbuffer = frame->zbuffer_mode == D3DRMZBUFFER_ENABLE;

    if (frame->nb_visuals)
    {
        IDirect3DDevice2_SetTransform(ctx.dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)&world);
        set_rs(ctx.dev, D3DRENDERSTATE_ZENABLE, ctx.zbuffer);
        if (ctx.base->nb_enabled)
            frame_lights(ctx.base, frame);
        for (i = 0; i < frame->nb_visuals; ++i)
            draw_visual(&ctx, frame->visuals[i], &world);
    }
    for (i = 0; i < frame->nb_children; ++i)
        draw_frame(ctx, unsafe_impl_from_IDirect3DRMFrame3(frame->children[i]), &world);
}

/* ----------------------------------------------------------- lights */

struct light_walk
{
    struct d3drm_viewport *vp;
    SIZE_T used, enabled;
    float ambient[3];
};

/* a light with an enable frame starts off */
static void add_enabled(struct light_walk *w, struct d3drm_frame *enable, IDirect3DLight *light, D3DLIGHT2 *d)
{
    struct rm_light *r;

    if (!grow((void **)&w->vp->enabled, &w->vp->enabled_size, w->enabled + 1, sizeof(*r)))
        return;
    r = &w->vp->enabled[w->enabled++];
    r->light = light;
    r->enable = enable;
    r->d = *d;
    r->on = FALSE;
    d->dwFlags = 0;
}

/* the lights with an enable frame shine on that frame and those below it;
 * an ambient light shines on everything all the same (Windows 98 SE) */
static void frame_lights(const struct rm_scene *b, const struct d3drm_frame *frame)
{
    SIZE_T i;

    for (i = 0; i < b->nb_enabled; ++i)
    {
        struct rm_light *r = &b->vp->enabled[i];
        const struct d3drm_frame *f = frame;

        while (f && f != r->enable)
            f = f->parent;
        if (!!f != r->on)
        {
            r->on = !!f;
            r->d.dwFlags = f ? D3DLIGHT_ACTIVE : 0;
            IDirect3DLight_SetLight(r->light, (D3DLIGHT *)&r->d);
        }
    }
}

static IDirect3DLight *viewport_light(struct d3drm_viewport *vp, SIZE_T i)
{
    IDirect3DLight *l;
    IDirect3D2 *d3d2 = vp->device->d3d2;
    SIZE_T size = vp->nb_d3d_lights;
    if (i < vp->nb_d3d_lights)
        return vp->d3d_lights[i];
    if (!grow((void **)&vp->d3d_lights, &size, i + 1, sizeof(*vp->d3d_lights)))
        return NULL;
    if (FAILED(IDirect3D2_CreateLight(d3d2, &l, NULL)))
        return NULL;
    if (FAILED(IDirect3DViewport_AddLight(vp->d3d_viewport, l)))
    {
        IDirect3DLight_Release(l);
        return NULL;
    }
    vp->d3d_lights[vp->nb_d3d_lights++] = l;
    return l;
}

static void collect_lights(struct light_walk *w, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world)
{
    struct d3drm_matrix world;
    SIZE_T i;

    mat_mul(&world, &frame->transform, parent_world);
    for (i = 0; i < frame->nb_lights; ++i)
    {
        struct d3drm_light *l = d3drm_light_from((IUnknown *)frame->lights[i]);
        IDirect3DLight *dl;
        D3DLIGHT2 d;
        float len;
        if (!l)
            continue;
        if (l->type == D3DRMLIGHT_AMBIENT)
        {
            w->ambient[0] += RGBA_GETRED(l->color) / 255.0f;
            w->ambient[1] += RGBA_GETGREEN(l->color) / 255.0f;
            w->ambient[2] += RGBA_GETBLUE(l->color) / 255.0f;
            continue;
        }
        if (!(dl = viewport_light(w->vp, w->used)))
            continue;
        w->used++;
        memset(&d, 0, sizeof(d));
        d.dwSize = sizeof(d);
        colorvalue(&d.dcvColor, l->color);
        d.dvPosition.x = world._41;
        d.dvPosition.y = world._42;
        d.dvPosition.z = world._43;
        d.dvDirection.x = world._31;
        d.dvDirection.y = world._32;
        d.dvDirection.z = world._33;
        len = sqrtf(d.dvDirection.x * d.dvDirection.x + d.dvDirection.y * d.dvDirection.y
                + d.dvDirection.z * d.dvDirection.z);
        if (len > 0.0f)
        {
            d.dvDirection.x /= len;
            d.dvDirection.y /= len;
            d.dvDirection.z /= len;
        }
        else
            d.dvDirection.z = 1.0f;
        d.dvRange = l->range > 0.0f ? l->range : D3DLIGHT_RANGE_MAX;
        d.dvAttenuation0 = l->cattenuation;
        d.dvAttenuation1 = l->lattenuation;
        d.dvAttenuation2 = l->qattenuation;
        d.dvTheta = l->umbra;
        d.dvPhi = l->penumbra;
        d.dvFalloff = 1.0f;
        d.dwFlags = D3DLIGHT_ACTIVE;
        switch (l->type)
        {
            case D3DRMLIGHT_POINT: d.dltType = D3DLIGHT_POINT; break;
            case D3DRMLIGHT_SPOT: d.dltType = D3DLIGHT_SPOT; break;
            case D3DRMLIGHT_DIRECTIONAL: d.dltType = D3DLIGHT_DIRECTIONAL; break;
            /* our choice: a point light without attenuation */
            default:
                d.dltType = D3DLIGHT_POINT;
                d.dvAttenuation0 = 1.0f;
                d.dvAttenuation1 = d.dvAttenuation2 = 0.0f;
                break;
        }
        if (l->enable)
            add_enabled(w, l->enable, dl, &d);
        IDirect3DLight_SetLight(dl, (D3DLIGHT *)&d);
    }
    for (i = 0; i < frame->nb_children; ++i)
        collect_lights(w, unsafe_impl_from_IDirect3DRMFrame3(frame->children[i]), &world);
}

/* -------------------------------------------------------- the camera */

static void viewport_matrices(struct d3drm_viewport *vp, struct d3drm_matrix *view, struct d3drm_matrix *proj,
        D3DVIEWPORT *d3dvp)
{
    struct d3drm_frame *cam = unsafe_impl_from_IDirect3DRMFrame(vp->camera);
    const struct d3drm_box *c = &vp->clip;
    float f = c->front, b = c->back, w = c->right - c->left, h = c->top - c->bottom, scale;
    BOOL ortho = vp->projection == D3DRMPROJECT_ORTHOGRAPHIC || vp->projection == D3DRMPROJECT_RIGHTHANDORTHOGRAPHIC;

    if (cam)
    {
        d3drm_frame_world(cam, view);
        d3drm_matrix_invert_affine(view, view);
    }
    else
        *view = ident;
    if (w == 0.0f)
        w = 1.0f;
    if (h == 0.0f)
        h = 1.0f;
    if (b <= f)
        b = f + 1.0f;
    *proj = ident;
    if (ortho)
    {
        proj->_11 = 2.0f / w;
        proj->_22 = 2.0f / h;
        proj->_33 = 1.0f / (b - f);
        proj->_41 = -(c->right + c->left) / w;
        proj->_42 = -(c->top + c->bottom) / h;
        proj->_43 = -f / (b - f);
    }
    else
    {
        proj->_11 = 2.0f * f / w;
        proj->_22 = 2.0f * f / h;
        proj->_31 = -(c->right + c->left) / w;
        proj->_32 = -(c->top + c->bottom) / h;
        proj->_33 = b / (b - f);
        proj->_34 = 1.0f;
        proj->_43 = -f * b / (b - f);
        proj->_44 = 0.0f;
    }
    if (vp->projection == D3DRMPROJECT_RIGHTHANDPERSPECTIVE || vp->projection == D3DRMPROJECT_RIGHTHANDORTHOGRAPHIC)
    {
        proj->_11 = -proj->_11;
        proj->_21 = -proj->_21;
        proj->_31 = -proj->_31;
        proj->_41 = -proj->_41;
    }

    memset(d3dvp, 0, sizeof(*d3dvp));
    d3dvp->dwSize = sizeof(*d3dvp);
    d3dvp->dwX = vp->x;
    d3dvp->dwY = vp->y;
    d3dvp->dwWidth = vp->width;
    d3dvp->dwHeight = vp->height;
    if (vp->uniform_scaling)
    {
        scale = (vp->width > vp->height ? vp->width : vp->height) / 2.0f;
        d3dvp->dvScaleX = d3dvp->dvScaleY = scale;
        d3dvp->dvMaxX = vp->width / (2.0f * scale);
        d3dvp->dvMaxY = vp->height / (2.0f * scale);
    }
    else
    {
        d3dvp->dvScaleX = vp->width / 2.0f;
        d3dvp->dvScaleY = vp->height / 2.0f;
        d3dvp->dvMaxX = d3dvp->dvMaxY = 1.0f;
    }
    d3dvp->dvMinZ = 0.0f;
    d3dvp->dvMaxZ = 1.0f;
}

static struct d3drm_frame *scene_of(struct d3drm_frame *f)
{
    while (f->parent)
        f = f->parent;
    return f;
}

static void scene_states(struct d3drm_device *dev, const struct rm_scene *b)
{
    const struct d3drm_frame *scene = b->scene;

    IDirect3DDevice2_SetCurrentViewport(dev->dev2, b->vp2);
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_VIEW, (D3DMATRIX *)&b->view);
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_PROJECTION, (D3DMATRIX *)&b->proj);
    IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_AMBIENT, b->ambient);

    /* fog of the scene */
    set_rs(dev, D3DRENDERSTATE_FOGENABLE, scene->fog_enable);
    if (scene->fog_enable)
    {
        float s = scene->fog_start, e = scene->fog_end, d = scene->fog_density;
        set_rs(dev, D3DRENDERSTATE_FOGCOLOR, scene->fog_color);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGMODE, scene->fog_mode == D3DRMFOG_EXPONENTIAL
                ? D3DFOG_EXP : scene->fog_mode == D3DRMFOG_EXPONENTIALSQUARED ? D3DFOG_EXP2 : D3DFOG_LINEAR);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGSTART, f2dw(s));
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGEND, f2dw(e));
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGDENSITY, f2dw(d));
    }

    set_rs(dev, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    set_rs(dev, D3DRENDERSTATE_TEXTUREADDRESS, D3DTADDRESS_WRAP);
    set_rs(dev, D3DRENDERSTATE_TEXTUREMAG, dev->texture_quality == D3DRMTEXTURE_NEAREST ? D3DFILTER_NEAREST : D3DFILTER_LINEAR);
    set_rs(dev, D3DRENDERSTATE_TEXTUREMIN, dev->texture_quality == D3DRMTEXTURE_NEAREST ? D3DFILTER_NEAREST : D3DFILTER_LINEAR);
    set_rs(dev, D3DRENDERSTATE_DITHERENABLE, dev->dither);
    set_rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    set_rs(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    set_rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
}

HRESULT d3drm_viewport_render(struct d3drm_viewport *vp, struct d3drm_frame *frame)
{
    struct d3drm_device *dev = vp->device;
    struct d3drm_matrix parent;
    struct rm_scene base;
    struct d3drm_frame *scene;
    struct light_walk lw;
    DDSCAPS caps = { DDSCAPS_ZBUFFER };
    IDirectDrawSurface *zs;
    D3DVIEWPORT d3dvp;
    struct rm_ctx ctx;
    SIZE_T i;
    HRESULT hr;

    if (!dev || !vp->d3d_viewport || !frame)
        return D3DRMERR_BADOBJECT;
    if (!dev->dev2 && FAILED(hr = d3drm_device_attach(dev)))
        return hr;
    if (FAILED(hr = IDirect3DViewport_QueryInterface(vp->d3d_viewport, &IID_IDirect3DViewport2, (void **)&base.vp2)))
        return hr;

    base.vp = vp;
    viewport_matrices(vp, &base.view, &base.proj, &d3dvp);
    IDirect3DViewport2_SetViewport(base.vp2, &d3dvp);

    if (FAILED(hr = IDirect3DDevice2_BeginScene(dev->dev2)))
    {
        IDirect3DViewport2_Release(base.vp2);
        return hr;
    }

    /* lights of the whole scene, in world coordinates */
    scene = scene_of(frame);
    memset(&lw, 0, sizeof(lw));
    lw.vp = vp;
    collect_lights(&lw, scene, &ident);
    for (i = lw.used; i < vp->nb_d3d_lights; ++i)
    {
        D3DLIGHT2 off;
        memset(&off, 0, sizeof(off));
        off.dwSize = sizeof(off);
        off.dltType = D3DLIGHT_POINT;
        IDirect3DLight_SetLight(vp->d3d_lights[i], (D3DLIGHT *)&off);
    }
    base.ambient = RGBA_MAKE((BYTE)(min(lw.ambient[0], 1.0f) * 255.0f), (BYTE)(min(lw.ambient[1], 1.0f) * 255.0f),
            (BYTE)(min(lw.ambient[2], 1.0f) * 255.0f), 255);
    base.nb_enabled = lw.enabled;
    base.scene = scene;
    scene_states(dev, &base);

    memset(&ctx, 0, sizeof(ctx));
    ctx.dev = dev;
    ctx.quality = dev->quality;
    ctx.mode = D3DRMMATERIAL_FROMMESH;
    ctx.scene = scene;
    ctx.base = &base;
    ctx.zbuffer = SUCCEEDED(IDirectDrawSurface_GetAttachedSurface(dev->render_target, &caps, &zs));
    if (ctx.zbuffer)
        IDirectDrawSurface_Release(zs);
    if (frame->parent)
        d3drm_frame_world(frame->parent, &parent);
    else
        parent = ident;
    draw_frame(ctx, frame, &parent);

    IDirect3DDevice2_EndScene(dev->dev2);
    IDirect3DViewport2_Release(base.vp2);
    return D3DRM_OK;
}

/* world coordinates <-> the screen (x, y in pixels, z 0..1, w) */
HRESULT d3drm_viewport_transform(struct d3drm_viewport *vp, D3DRMVECTOR4D *d, D3DVECTOR *s)
{
    struct d3drm_matrix view, proj, m;
    D3DVIEWPORT v;
    float x, y, z, w;
    if (!d || !s)
        return D3DRMERR_BADVALUE;
    viewport_matrices(vp, &view, &proj, &v);
    mat_mul(&m, &view, &proj);
    x = s->x * m._11 + s->y * m._21 + s->z * m._31 + m._41;
    y = s->x * m._12 + s->y * m._22 + s->z * m._32 + m._42;
    z = s->x * m._13 + s->y * m._23 + s->z * m._33 + m._43;
    w = s->x * m._14 + s->y * m._24 + s->z * m._34 + m._44;
    /* a homogeneous result, as the documentation describes: the screen
     * position is x / w, y / w */
    if (w == 0.0f)
        w = 1e-6f;
    d->x = v.dwX + v.dwWidth / 2.0f + x / w * v.dvScaleX;
    d->y = v.dwY + v.dwHeight / 2.0f - y / w * v.dvScaleY;
    d->z = z / w;
    d->w = w;
    d->x *= w;
    d->y *= w;
    d->z *= w;
    return D3DRM_OK;
}

HRESULT d3drm_viewport_inverse_transform(struct d3drm_viewport *vp, D3DVECTOR *d, D3DRMVECTOR4D *s)
{
    struct d3drm_matrix view, proj, m;
    D3DVIEWPORT v;
    float x, y, z, w, r[4];
    int i;
    if (!d || !s)
        return D3DRMERR_BADVALUE;
    viewport_matrices(vp, &view, &proj, &v);
    mat_mul(&m, &view, &proj);
    w = s->w != 0.0f ? s->w : 1.0f;
    x = (s->x / w - v.dwX - v.dwWidth / 2.0f) / v.dvScaleX * w;
    y = -(s->y / w - v.dwY - v.dwHeight / 2.0f) / v.dvScaleY * w;
    z = s->z;
    /* undo the projection and the view: solve [x y z w] = p * m for p
     * with p.w = 1, using the inverse of the full 4x4 matrix */
    {
        float a[4][8];
        const float *mm = &m._11;
        int j, k;
        for (i = 0; i < 4; ++i)
            for (j = 0; j < 8; ++j)
                a[i][j] = j < 4 ? mm[i * 4 + j] : (j - 4 == i);
        for (i = 0; i < 4; ++i)
        {
            int piv = i;
            float t;
            for (k = i + 1; k < 4; ++k)
                if (fabs(a[k][i]) > fabs(a[piv][i]))
                    piv = k;
            if (a[piv][i] == 0.0f)
                return D3DRMERR_BADVALUE;
            for (j = 0; j < 8; ++j)
            {
                t = a[i][j]; a[i][j] = a[piv][j]; a[piv][j] = t;
            }
            t = a[i][i];
            for (j = 0; j < 8; ++j)
                a[i][j] /= t;
            for (k = 0; k < 4; ++k)
                if (k != i && a[k][i] != 0.0f)
                {
                    t = a[k][i];
                    for (j = 0; j < 8; ++j)
                        a[k][j] -= t * a[i][j];
                }
        }
        /* p = [x y z w] * inverse */
        for (j = 0; j < 4; ++j)
            r[j] = x * a[0][4 + j] + y * a[1][4 + j] + z * a[2][4 + j] + w * a[3][4 + j];
    }
    if (r[3] == 0.0f)
        r[3] = 1.0f;
    d->x = r[0] / r[3];
    d->y = r[1] / r[3];
    d->z = r[2] / r[3];
    return D3DRM_OK;
}

/* ------------------------------------------------------- Update */

HRESULT d3drm_device_update(struct d3drm_device *dev)
{
    SIZE_T i;

    if (dev->primary_surface && dev->clipper)
    {
        HWND wnd;
        RECT r;
        POINT p = { 0, 0 };
        DDSURFACEDESC pd;
        if (SUCCEEDED(IDirectDrawClipper_GetHWnd(dev->clipper, &wnd)) && wnd && GetClientRect(wnd, &r))
        {
            memset(&pd, 0, sizeof(pd));
            pd.dwSize = sizeof(pd);
            IDirectDrawSurface_GetSurfaceDesc(dev->primary_surface, &pd);
            if (pd.ddpfPixelFormat.dwRGBBitCount >= 16)
            {
                ClientToScreen(wnd, &p);
                OffsetRect(&r, p.x, p.y);
                IDirectDrawSurface_Blt(dev->primary_surface, &r, dev->render_target, NULL, DDBLT_WAIT, NULL);
            }
            else
            {
                /* a palettized desktop: GDI converts the 16-bit picture */
                DDSURFACEDESC sd;
                memset(&sd, 0, sizeof(sd));
                sd.dwSize = sizeof(sd);
                if (SUCCEEDED(IDirectDrawSurface_Lock(dev->render_target, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
                {
                    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi;
                    HDC dc = GetDC(wnd);
                    memset(&bi, 0, sizeof(bi));
                    bi.h.biSize = sizeof(bi.h);
                    bi.h.biWidth = sd.lPitch / (sd.ddpfPixelFormat.dwRGBBitCount / 8);
                    bi.h.biHeight = -(LONG)sd.dwHeight;
                    bi.h.biPlanes = 1;
                    bi.h.biBitCount = (WORD)sd.ddpfPixelFormat.dwRGBBitCount;
                    bi.h.biCompression = BI_BITFIELDS;
                    bi.masks[0] = sd.ddpfPixelFormat.dwRBitMask;
                    bi.masks[1] = sd.ddpfPixelFormat.dwGBitMask;
                    bi.masks[2] = sd.ddpfPixelFormat.dwBBitMask;
                    StretchDIBits(dc, 0, 0, r.right, r.bottom, 0, 0, sd.dwWidth, sd.dwHeight, sd.lpSurface,
                            (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
                    ReleaseDC(wnd, dc);
                    IDirectDrawSurface_Unlock(dev->render_target, NULL);
                }
            }
        }
    }
    for (i = 0; i < dev->nb_update_cbs; ++i)
    {
        D3DRECT rect = { { 0 }, { 0 }, { dev->width }, { dev->height } };
        dev->update_cbs[i].cb(&dev->IDirect3DRMDevice_iface, dev->update_cbs[i].ctx, 1, &rect);
    }
    return D3DRM_OK;
}
