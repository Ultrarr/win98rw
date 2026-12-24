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

/* an indexed triangle list and what it looks like */
struct rm_batch
{
    D3DVERTEX *v;
    WORD *idx;
    DWORD nv, ni;
    D3DCOLOR color;
    IDirect3DRMMaterial2 *material;     /* no references: the visual holds them */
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

/* any two 4x4 matrices; those of frames: d3drm_matrix_multiply_affine */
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

static void rgbvalue(D3DCOLORVALUE *d, const struct color_rgb *c)
{
    d->r = c->r;
    d->g = c->g;
    d->b = c->b;
}

static DWORD f2dw(float f)
{
    union { float f; DWORD d; } u;
    u.f = f;
    return u.d;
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

/* one colour of the pixels of an RGB image: value[(v & mask) >> shift]
 * is its 8 bits in the pixel v */
struct channel
{
    ULONG mask;
    int shift;
    BYTE value[256];
};

static void channel_init(struct channel *c, ULONG mask)
{
    int bits = 0, i;
    ULONG m = mask;

    memset(c, 0, sizeof(*c));
    if (!mask)
        return;
    for (; !(m & 1); m >>= 1)
        c->shift++;
    for (; m & 1; m >>= 1)
        bits++;
    if (bits > 8)
        c->shift += bits - 8, bits = 8;
    c->mask = ((1u << bits) - 1) << c->shift;
    for (i = 0; i < 1 << bits; ++i)
        c->value[i] = i * 255 / ((1 << bits) - 1);
}

/* the pixel x of a row of an image: a colour or a palette index */
static ULONG image_pixel(const BYTE *row, int x, int depth)
{
    switch (depth)
    {
        case 1: return row[x >> 3] >> (7 - (x & 7)) & 1;
        case 2: return row[x >> 2] >> (6 - 2 * (x & 3)) & 3;
        case 4: return row[x >> 1] >> (x & 1 ? 0 : 4) & 15;
        case 8: return row[x];
        case 16: return ((const WORD *)row)[x];
        case 24: return row[x * 3] | row[x * 3 + 1] << 8 | row[x * 3 + 2] << 16;
        default: return ((const DWORD *)row)[x];
    }
}

/* the image as 0x00RRGGBB at bits */
static void image_convert(const D3DRMIMAGE *im, BYTE *bits, LONG pitch)
{
    const BYTE *row = im->buffer1;
    struct channel r, g, b;
    int x, y;

    if (im->rgb)
    {
        channel_init(&r, im->red_mask);
        channel_init(&g, im->green_mask);
        channel_init(&b, im->blue_mask);
    }
    for (y = 0; y < im->height; ++y, row += im->bytes_per_line, bits += pitch)
    {
        DWORD *d = (DWORD *)bits;
        for (x = 0; x < im->width; ++x)
        {
            ULONG v = image_pixel(row, x, im->depth);
            if (im->rgb)
                d[x] = r.value[(v & r.mask) >> r.shift] << 16 | g.value[(v & g.mask) >> g.shift] << 8
                        | b.value[(v & b.mask) >> b.shift];
            else if (im->palette && (int)v < im->palette_size)
                d[x] = im->palette[v].red << 16 | im->palette[v].green << 8 | im->palette[v].blue;
            else
                d[x] = 0;
        }
    }
}

/* a texture surface with the picture of an image: 32-bit X888 in system
 * memory (the rasterizer converts every format to 32 bits anyway, so this
 * keeps all the colour the image has) */
static IDirectDrawSurface *image_surface(struct d3drm_device *dev, const struct d3drm_texture *tex)
{
    const D3DRMIMAGE *im = tex->image;
    IDirectDrawSurface *surf;
    DDSURFACEDESC sd;

    if (!im || !im->buffer1 || im->width <= 0 || im->height <= 0)
        return NULL;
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
        return NULL;
    memset(&sd, 0, sizeof(sd));
    sd.dwSize = sizeof(sd);
    if (FAILED(IDirectDrawSurface_Lock(surf, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL)))
    {
        IDirectDrawSurface_Release(surf);
        return NULL;
    }
    image_convert(im, sd.lpSurface, sd.lPitch);
    IDirectDrawSurface_Unlock(surf, NULL);
    if (tex->transparency)
    {
        DDCOLORKEY key;
        key.dwColorSpaceLowValue = key.dwColorSpaceHighValue = tex->transparent_color & 0xffffff;
        IDirectDrawSurface_SetColorKey(surf, DDCKEY_SRCBLT, &key);
    }
    return surf;
}

/* the texture's handle on the device, its surface made when needed */
static D3DTEXTUREHANDLE texture_handle(struct d3drm_device *dev, struct d3drm_texture *tex)
{
    IDirect3DTexture2 *t2;
    IDirectDrawSurface *surf;
    D3DTEXTUREHANDLE h = 0;

    if (tex->rdev == dev && tex->rhandle)
        return tex->rhandle;
    d3drm_texture_release_surface(tex);

    if ((surf = tex->surface))          /* made from a surface: use it as it is */
        IDirectDrawSurface_AddRef(surf);
    else if (!(surf = image_surface(dev, tex)))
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

static void batch_free(struct rm_batch *b)
{
    free(b->v);
    free(b->idx);
}

void d3drm_mesh_builder_free_cache(struct d3drm_mesh_builder *mb)
{
    unsigned i;
    if (!mb->cache)
        return;
    for (i = 0; i < mb->cache->nb; ++i)
        batch_free(&mb->cache->b[i]);
    free(mb->cache->b);
    free(mb->cache);
    mb->cache = NULL;
}

/* the faces of the material k (-1: all) with vertices of their own: a
 * vertex for each pair of position and normal, in the order the faces
 * first use them, as on Windows 98 SE. The caller frees v and data, after
 * a failure too. */
BOOL d3drm_mesh_builder_faces(const struct d3drm_mesh_builder *mb, int k, struct rm_faces *f)
{
    const DWORD *p = mb->pFaceData, *end = p + mb->face_data_size;
    struct { DWORD normal, next; } *made = NULL;    /* of each vertex made: the next one at its position */
    SIZE_T vsize = 0, dsize = 0, msize = 0;
    DWORD *first, nf, i, j;
    BOOL ok = FALSE;

    memset(f, 0, sizeof(*f));
    if (!(first = malloc((mb->nb_vertices + 1) * sizeof(*first))))
        return FALSE;
    memset(first, 0xff, mb->nb_vertices * sizeof(*first));
    for (nf = 0; p && p < end && *p; ++nf)
    {
        DWORD n = *p++;
        if (p + 2 * n > end)
            break;
        if (k >= 0 && nf < mb->nb_faces && (int)mb->material_indices[nf] != k)
        {
            p += 2 * n;
            continue;
        }
        if (!RM_RESERVE(f->data, dsize, f->size + n + 1))
            goto done;
        f->data[f->size++] = n;
        f->per_face = !f->count++ || f->per_face == n ? n : 0;
        for (j = 0; j < n; ++j, p += 2)
        {
            DWORD vi = p[0] < mb->nb_vertices ? p[0] : 0, ni = p[1];
            for (i = first[vi]; i != ~0u && made[i].normal != ni; i = made[i].next)
                ;
            if (i == ~0u)
            {
                D3DVERTEX *v;
                i = f->nv;
                if (!RM_RESERVE(f->v, vsize, i + 1) || !RM_RESERVE(made, msize, i + 1))
                    goto done;
                made[i].normal = ni;
                made[i].next = first[vi];
                first[vi] = f->nv++;
                v = &f->v[i];
                memset(v, 0, sizeof(*v));
                memcpy(&v->x, &mb->vertices[vi], sizeof(D3DVECTOR));
                if (ni < mb->nb_normals)
                    memcpy(&v->nx, &mb->normals[ni], sizeof(D3DVECTOR));
                if (vi < mb->nb_coords2d)
                    memcpy(&v->tu, (const float *)mb->pCoords2d + vi * 2, 2 * sizeof(float));
            }
            f->data[f->size++] = i;
        }
    }
    ok = TRUE;
done:
    free(first);
    free(made);
    return ok;
}

/* those faces as an indexed triangle list in b, which is empty */
static BOOL batch_build(struct d3drm_mesh_builder *mb, struct rm_batch *b, int k)
{
    struct rm_faces f;
    const unsigned *p, *end;
    SIZE_T isize = 0;
    DWORD i, n;
    BOOL ok = d3drm_mesh_builder_faces(mb, k, &f) && f.nv <= 0xffff;

    for (p = f.data, end = p + f.size; ok && p < end; p += n)
    {
        n = *p++;
        if (n > 2 && !(ok = RM_RESERVE(b->idx, isize, b->ni + 3 * (n - 2))))
            break;
        for (i = 2; i < n; ++i)
        {
            b->idx[b->ni++] = (WORD)p[0];
            b->idx[b->ni++] = (WORD)p[i - 1];
            b->idx[b->ni++] = (WORD)p[i];
        }
    }
    free(f.data);
    b->v = f.v;
    b->nv = f.nv;
    if (!ok)
        batch_free(b);
    return ok;
}

static struct rm_cache *builder_cache(struct d3drm_mesh_builder *mb)
{
    BOOL by_material = mb->nb_materials && mb->material_indices;
    unsigned i, n = by_material ? mb->nb_materials : 1;
    struct rm_cache *c;

    if (mb->cache && mb->cache->version == mb->version)
        return mb->cache;
    d3drm_mesh_builder_free_cache(mb);
    if (!(c = calloc(1, sizeof(*c))))
        return NULL;
    if (!(c->b = calloc(n, sizeof(*c->b))))
    {
        free(c);
        return NULL;
    }
    for (i = 0; i < n; ++i)
    {
        struct rm_batch b = { NULL, NULL, 0, 0, mb->color, mb->material, mb->texture };
        if (by_material)
        {
            b.color = mb->materials[i].color;
            b.material = mb->materials[i].material;
            b.texture = mb->materials[i].texture;
        }
        if (!batch_build(mb, &b, by_material ? (int)i : -1))
            continue;
        if (b.ni)
            c->b[c->nb++] = b;
        else
            batch_free(&b);
    }
    c->version = mb->version;
    mb->cache = c;
    return c;
}

/* a group of a mesh as a batch in the device's buffers; FALSE when it has
 * nothing to draw */
static BOOL group_batch(struct d3drm_device *dev, const struct mesh_group *grp, struct rm_batch *b)
{
    const unsigned *f = grp->face_data, *end = f + grp->face_data_size;
    DWORD ni = 0, i, n;

    if (!grp->nb_vertices || !grp->vertices || !f || !RM_RESERVE(dev->vbuf, dev->vbuf_size, grp->nb_vertices))
        return FALSE;
    /* a D3DRMVERTEX is a D3DVERTEX with a colour after it */
    for (i = 0; i < grp->nb_vertices; ++i)
        memcpy(&dev->vbuf[i], &grp->vertices[i], sizeof(*dev->vbuf));
    for (; f < end; f += n)
    {
        n = grp->vertex_per_face ? grp->vertex_per_face : *f++;
        if (!n || f + n > end)
            break;
        if (!RM_RESERVE(dev->ibuf, dev->ibuf_size, ni + 3 * n))
            return FALSE;
        for (i = 2; i < n; ++i)
        {
            if (f[0] >= grp->nb_vertices || f[i - 1] >= grp->nb_vertices || f[i] >= grp->nb_vertices)
                continue;
            dev->ibuf[ni++] = (WORD)f[0];
            dev->ibuf[ni++] = (WORD)f[i - 1];
            dev->ibuf[ni++] = (WORD)f[i];
        }
    }
    b->v = dev->vbuf;
    b->idx = dev->ibuf;
    b->nv = grp->nb_vertices;
    b->ni = ni;
    b->color = grp->color;
    b->material = grp->material;
    b->texture = grp->texture;
    return ni != 0;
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

static void draw_batch(const struct rm_ctx *ctx, DWORD quality, const struct rm_batch *b, BOOL perspective)
{
    struct d3drm_device *dev = ctx->dev;
    struct d3drm_material *m = d3drm_material_from((IUnknown *)b->material);
    struct d3drm_texture *tex = d3drm_texture_from((IUnknown *)b->texture), *over;
    D3DTEXTUREHANDLE th;
    D3DCOLOR color = b->color;
    D3DMATERIAL mat;
    BOOL alpha;
    DWORD fill, i;

    if (ctx->mode == D3DRMMATERIAL_FROMFRAME)
    {
        color = ctx->color;
        m = d3drm_material_from((IUnknown *)ctx->material);
        if ((over = d3drm_texture_from((IUnknown *)ctx->texture)))
            tex = over;
    }
    quality = quality_min(quality, ctx->quality);
    fill = quality & D3DRMFILL_MASK;

    set_rs(dev, D3DRENDERSTATE_SHADEMODE, (quality & D3DRMSHADE_MASK) == D3DRMSHADE_FLAT ? D3DSHADE_FLAT : D3DSHADE_GOURAUD);
    set_rs(dev, D3DRENDERSTATE_FILLMODE, fill == D3DRMFILL_POINTS ? D3DFILL_POINT
            : fill == D3DRMFILL_WIREFRAME ? D3DFILL_WIREFRAME : D3DFILL_SOLID);
    th = tex ? texture_handle(dev, tex) : 0;
    set_rs(dev, D3DRENDERSTATE_TEXTUREHANDLE, th);
    set_rs(dev, D3DRENDERSTATE_COLORKEYENABLE, th && tex->transparency);
    set_rs(dev, D3DRENDERSTATE_TEXTUREPERSPECTIVE, perspective);
    alpha = RGBA_GETALPHA(color) < 255;
    set_rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, alpha);
    if (alpha)
    {
        set_rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
        set_rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    }

    if ((quality & D3DRMLIGHT_MASK) == D3DRMLIGHT_ON)
    {
        memset(&mat, 0, sizeof(mat));
        mat.dwSize = sizeof(mat);
        colorvalue(&mat.diffuse, color);
        mat.ambient = mat.diffuse;
        if (m)
        {
            rgbvalue(&mat.specular, &m->specular);
            rgbvalue(&mat.emissive, &m->emissive);
            mat.power = m->power;
        }
        IDirect3DMaterial2_SetMaterial(dev->mat, &mat);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_MATERIAL, dev->hmat);
        set_rs(dev, D3DRENDERSTATE_SPECULARENABLE, m && m->power > 0.0f);
        IDirect3DDevice2_DrawIndexedPrimitive(dev->dev2, D3DPT_TRIANGLELIST, D3DVT_VERTEX, b->v, b->nv,
                b->idx, b->ni, D3DDP_WAIT);
    }
    else
    {
        /* unlit: the colour as it is */
        if (!RM_RESERVE(dev->lvbuf, dev->lvbuf_size, b->nv))
            return;
        for (i = 0; i < b->nv; ++i)
        {
            D3DLVERTEX *l = &dev->lvbuf[i];
            l->x = b->v[i].x;
            l->y = b->v[i].y;
            l->z = b->v[i].z;
            l->dwReserved = 0;
            l->color = color;
            l->specular = 0;
            l->tu = b->v[i].tu;
            l->tv = b->v[i].tv;
        }
        set_rs(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);
        IDirect3DDevice2_DrawIndexedPrimitive(dev->dev2, D3DPT_TRIANGLELIST, D3DVT_LVERTEX, dev->lvbuf, b->nv,
                b->idx, b->ni, D3DDP_WAIT);
    }
    dev->triangles += b->ni / 3;
}

static void draw_builder(const struct rm_ctx *ctx, struct d3drm_mesh_builder *mb)
{
    struct rm_cache *c = builder_cache(mb);
    unsigned i;
    for (i = 0; c && i < c->nb; ++i)
        draw_batch(ctx, mb->quality, &c->b[i], mb->perspective);
}

static void draw_mesh(const struct rm_ctx *ctx, struct d3drm_mesh *mesh)
{
    struct rm_batch b;
    SIZE_T g;
    for (g = 0; g < mesh->nb_groups; ++g)
        if (group_batch(ctx->dev, &mesh->groups[g], &b))
            draw_batch(ctx, mesh->groups[g].quality, &b, (mesh->groups[g].mapping & D3DRMMAP_PERSPCORRECT) != 0);
}

static void draw_frame(struct rm_ctx ctx, struct d3drm_frame *frame, const struct d3drm_matrix *parent_world);

/* ---------------------------------------------------------- shadows */

/* the frame at or below f that holds this light */
static struct d3drm_frame *light_frame(struct d3drm_frame *f, IDirect3DRMLight *light, int depth)
{
    struct d3drm_frame *r;
    SIZE_T i;
    if (!f || depth > 64)
        return NULL;
    for (i = 0; i < f->nb_lights; ++i)
        if (f->lights[i] == light)
            return f;
    for (i = 0; i < f->nb_children; ++i)
        if ((r = light_frame(unsafe_impl_from_IDirect3DRMFrame3(f->children[i]), light, depth + 1)))
            return r;
    return NULL;
}

/* a plane and a light, for shadows: a position x falls on the plane at
 * dot * x - light (plane . x) */
struct projection
{
    float light[4], plane[4], dot;
    float lift;                 /* a little off the plane towards the light, against the plane's own pixels */
    float step, end;            /* D3DRMSHADOW_TRUEALPHA: what each triangle adds to lift, until end */
};

/* the triangles of a flat batch one behind the other, so that with
 * D3DCMP_LESS each pixel is drawn once (Windows 98 SE) */
static void draw_once(const struct rm_ctx *ctx, struct projection *p, const struct rm_batch *b)
{
    D3DVERTEX v[3 * 32];
    WORD idx[3 * 32];
    struct rm_batch part = *b;
    DWORD i, n = 0;

    part.v = v;
    part.idx = idx;
    for (i = 0; i < b->ni; ++i)
    {
        v[n] = b->v[b->idx[i]];
        v[n].x += p->plane[0] * p->lift;
        v[n].y += p->plane[1] * p->lift;
        v[n].z += p->plane[2] * p->lift;
        idx[n] = (WORD)n;
        ++n;
        if (i % 3 == 2 && p->lift != p->end)
            p->lift = fabsf(p->end - p->lift) <= fabsf(p->step) ? p->end : p->lift + p->step;
        if (n == ARRAY_SIZE(v) || i + 1 == b->ni)
        {
            part.nv = part.ni = n;
            draw_batch(ctx, D3DRMSHADE_FLAT | D3DRMLIGHT_OFF | D3DRMFILL_SOLID, &part, FALSE);
            n = 0;
        }
    }
}

/* a batch moved onto the plane along the light's rays, in world
 * coordinates, then drawn unlit; b->v may be the device's buffer */
static void draw_projected(const struct rm_ctx *ctx, struct projection *p, struct rm_batch b,
        const struct d3drm_matrix *world)
{
    float dot = p->dot, lift = p->step != 0.0f ? 0.0f : p->lift;
    const float *L = p->light, *P = p->plane;
    struct d3drm_device *dev = ctx->dev;
    DWORD i;

    if (!RM_RESERVE(dev->vbuf, dev->vbuf_size, b.nv))
        return;
    for (i = 0; i < b.nv; ++i)
    {
        D3DVERTEX *v = &dev->vbuf[i];
        D3DVECTOR x;
        float px, w;
        d3drm_vector_transform_affine(&x, (const D3DVECTOR *)&b.v[i], world);
        px = P[0] * x.x + P[1] * x.y + P[2] * x.z + P[3];
        w = dot - L[3] * px;
        if (w > -1e-6f && w < 1e-6f)
            w = w < 0.0f ? -1e-6f : 1e-6f;
        memset(v, 0, sizeof(*v));
        v->x = (dot * x.x - L[0] * px) / w + P[0] * lift;
        v->y = (dot * x.y - L[1] * px) / w + P[1] * lift;
        v->z = (dot * x.z - L[2] * px) / w + P[2] * lift;
    }
    b.v = dev->vbuf;
    if (p->step != 0.0f)
        draw_once(ctx, p, &b);
    else
        draw_batch(ctx, D3DRMSHADE_FLAT | D3DRMLIGHT_OFF | D3DRMFILL_SOLID, &b, FALSE);
}

/* The faces of the shadowed visual moved onto the plane, in half
 * transparent black. As on Windows 98 SE: only what still faces the camera
 * there is drawn; faces that fall on one another darken twice, with
 * D3DRMSHADOW_TRUEALPHA once; a point or spot light must be on the side the
 * plane's normal points to, and with D3DRMSHADOW_TRUEALPHA a directional
 * light must shine along the normal. */
static void draw_shadow(const struct rm_ctx *ctx, struct d3drm_shadow *sh, const struct d3drm_matrix *world)
{
    struct d3drm_device *dev = ctx->dev;
    struct d3drm_light *l = d3drm_light_from((IUnknown *)sh->light);
    struct d3drm_mesh_builder *mb = d3drm_mesh_builder_from(sh->visual);
    struct d3drm_mesh *mesh = d3drm_mesh_from(sh->visual);
    struct d3drm_frame *holder;
    struct d3drm_matrix lw, cam;
    struct projection p;
    float len, side;
    BOOL once;
    struct rm_cache *c;
    struct rm_batch b;
    struct rm_ctx sub;
    SIZE_T i;

    if (!l || (!mb && !mesh) || l->type == D3DRMLIGHT_AMBIENT || !(holder = light_frame(ctx->scene, sh->light, 0)))
        return;
    d3drm_frame_world(holder, &lw);
    if (l->type == D3DRMLIGHT_DIRECTIONAL)
    {
        /* a light at infinity, against its direction */
        p.light[0] = -lw._31; p.light[1] = -lw._32; p.light[2] = -lw._33; p.light[3] = 0.0f;
    }
    else
    {
        p.light[0] = lw._41; p.light[1] = lw._42; p.light[2] = lw._43; p.light[3] = 1.0f;
    }
    len = sqrtf(D3DRMVectorDotProduct(&sh->normal, &sh->normal));
    if (len == 0.0f)
        return;
    p.plane[0] = sh->normal.x / len;
    p.plane[1] = sh->normal.y / len;
    p.plane[2] = sh->normal.z / len;
    p.plane[3] = -D3DRMVectorDotProduct(&sh->normal, &sh->point) / len;
    p.dot = p.plane[0] * p.light[0] + p.plane[1] * p.light[1] + p.plane[2] * p.light[2] + p.plane[3] * p.light[3];
    if (p.dot > -1e-6f && p.dot < 1e-6f)
        return;
    once = sh->options & D3DRMSHADOW_TRUEALPHA;
    if (p.light[3] != 0.0f ? p.dot < 0.0f : once && p.dot > 0.0f)
        return;
    p.lift = p.end = p.dot > 0.0f ? 0.002f : -0.002f;
    p.step = 0.0f;
    if (once)
    {
        /* the first triangle is the nearest to the camera */
        d3drm_frame_world(unsafe_impl_from_IDirect3DRMFrame(ctx->base->vp->camera), &cam);
        side = p.plane[0] * cam._41 + p.plane[1] * cam._42 + p.plane[2] * cam._43 + p.plane[3];
        if (side * p.lift > 0.0f)
            p.lift *= 2.0f;
        else
            p.end *= 2.0f;
        p.step = (p.end - p.lift) / 128.0f;
        set_rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    }

    sub = *ctx;
    sub.mode = D3DRMMATERIAL_FROMFRAME;
    sub.color = RGBA_MAKE(0, 0, 0, 128);
    sub.material = NULL;
    sub.texture = NULL;
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)&d3drm_identity);

    if (mb && (c = builder_cache(mb)))
        for (i = 0; i < c->nb; ++i)
        {
            b = c->b[i];
            b.texture = NULL;
            draw_projected(&sub, &p, b, world);
        }
    for (i = 0; mesh && i < mesh->nb_groups; ++i)
        if (group_batch(dev, &mesh->groups[i], &b))
        {
            b.texture = NULL;
            draw_projected(&sub, &p, b, world);
        }
    if (once)
        set_rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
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
    d3drm_matrix_multiply_affine(&world, &frame->transform, parent_world);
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

    if (!RM_RESERVE(w->vp->enabled, w->vp->enabled_size, w->enabled + 1))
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
    SIZE_T size = vp->nb_d3d_lights;
    if (i < vp->nb_d3d_lights)
        return vp->d3d_lights[i];
    if (!RM_RESERVE(vp->d3d_lights, size, i + 1))
        return NULL;
    if (FAILED(IDirect3D2_CreateLight(vp->device->d3d2, &l, NULL)))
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

    d3drm_matrix_multiply_affine(&world, &frame->transform, parent_world);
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

    d3drm_frame_world(cam, view);
    d3drm_matrix_invert_affine(view, view);
    if (w == 0.0f)
        w = 1.0f;
    if (h == 0.0f)
        h = 1.0f;
    if (b <= f)
        b = f + 1.0f;
    *proj = d3drm_identity;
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

static void scene_states(struct d3drm_device *dev, const struct rm_scene *b)
{
    const struct d3drm_frame *scene = b->scene;
    DWORD filter = dev->texture_quality == D3DRMTEXTURE_NEAREST ? D3DFILTER_NEAREST : D3DFILTER_LINEAR;

    IDirect3DDevice2_SetCurrentViewport(dev->dev2, b->vp2);
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_VIEW, (D3DMATRIX *)&b->view);
    IDirect3DDevice2_SetTransform(dev->dev2, D3DTRANSFORMSTATE_PROJECTION, (D3DMATRIX *)&b->proj);
    IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_AMBIENT, b->ambient);

    /* fog of the scene */
    set_rs(dev, D3DRENDERSTATE_FOGENABLE, scene->fog_enable);
    if (scene->fog_enable)
    {
        set_rs(dev, D3DRENDERSTATE_FOGCOLOR, scene->fog_color);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGMODE, scene->fog_mode == D3DRMFOG_EXPONENTIAL
                ? D3DFOG_EXP : scene->fog_mode == D3DRMFOG_EXPONENTIALSQUARED ? D3DFOG_EXP2 : D3DFOG_LINEAR);
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGSTART, f2dw(scene->fog_start));
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGEND, f2dw(scene->fog_end));
        IDirect3DDevice2_SetLightState(dev->dev2, D3DLIGHTSTATE_FOGDENSITY, f2dw(scene->fog_density));
    }

    set_rs(dev, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE);
    set_rs(dev, D3DRENDERSTATE_TEXTUREADDRESS, D3DTADDRESS_WRAP);
    set_rs(dev, D3DRENDERSTATE_TEXTUREMAG, filter);
    set_rs(dev, D3DRENDERSTATE_TEXTUREMIN, filter);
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
    scene = d3drm_frame_scene(frame);
    memset(&lw, 0, sizeof(lw));
    lw.vp = vp;
    collect_lights(&lw, scene, &d3drm_identity);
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
    d3drm_frame_world(frame->parent, &parent);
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
    float a[4][5], w, t;
    int i, j, k;
    if (!d || !s)
        return D3DRMERR_BADVALUE;
    viewport_matrices(vp, &view, &proj, &v);
    mat_mul(&m, &view, &proj);
    w = s->w != 0.0f ? s->w : 1.0f;
    /* undo the projection and the view: solve [x y z w] = r * m for r, one
     * equation for each column of m, by elimination */
    a[0][4] = (s->x / w - v.dwX - v.dwWidth / 2.0f) / v.dvScaleX * w;
    a[1][4] = -(s->y / w - v.dwY - v.dwHeight / 2.0f) / v.dvScaleY * w;
    a[2][4] = s->z;
    a[3][4] = w;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            a[i][j] = (&m._11)[j * 4 + i];
    for (i = 0; i < 4; ++i)
    {
        int piv = i;
        for (k = i + 1; k < 4; ++k)
            if (fabs(a[k][i]) > fabs(a[piv][i]))
                piv = k;
        if (a[piv][i] == 0.0f)
            return D3DRMERR_BADVALUE;
        for (j = i; j < 5; ++j)
        {
            t = a[i][j]; a[i][j] = a[piv][j]; a[piv][j] = t;
        }
        for (k = 0; k < 4; ++k)
            if (k != i)
            {
                t = a[k][i] / a[i][i];
                for (j = i; j < 5; ++j)
                    a[k][j] -= t * a[i][j];
            }
    }
    w = a[3][4] / a[3][3];
    if (w == 0.0f)
        w = 1.0f;
    d->x = a[0][4] / a[0][0] / w;
    d->y = a[1][4] / a[1][1] / w;
    d->z = a[2][4] / a[2][2] / w;
    return D3DRM_OK;
}

/* ------------------------------------------------------- Update */

/* the render target of a device made from a clipper to its window */
static void copy_to_window(struct d3drm_device *dev)
{
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi;
    DDSURFACEDESC sd;
    POINT p = { 0, 0 };
    HWND wnd;
    RECT r;
    HDC dc;

    if (FAILED(IDirectDrawClipper_GetHWnd(dev->clipper, &wnd)) || !wnd || !GetClientRect(wnd, &r))
        return;
    memset(&sd, 0, sizeof(sd));
    sd.dwSize = sizeof(sd);
    IDirectDrawSurface_GetSurfaceDesc(dev->primary_surface, &sd);
    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16)
    {
        ClientToScreen(wnd, &p);
        OffsetRect(&r, p.x, p.y);
        IDirectDrawSurface_Blt(dev->primary_surface, &r, dev->render_target, NULL, DDBLT_WAIT, NULL);
        return;
    }
    /* a palettized desktop: GDI converts the 16-bit picture */
    memset(&sd, 0, sizeof(sd));
    sd.dwSize = sizeof(sd);
    if (FAILED(IDirectDrawSurface_Lock(dev->render_target, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
        return;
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
    dc = GetDC(wnd);
    StretchDIBits(dc, 0, 0, r.right, r.bottom, 0, 0, sd.dwWidth, sd.dwHeight, sd.lpSurface,
            (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(wnd, dc);
    IDirectDrawSurface_Unlock(dev->render_target, NULL);
}

HRESULT d3drm_device_update(struct d3drm_device *dev)
{
    SIZE_T i;

    if (dev->primary_surface && dev->clipper)
        copy_to_window(dev);
    for (i = 0; i < dev->nb_update_cbs; ++i)
    {
        D3DRECT rect = { { 0 }, { 0 }, { dev->width }, { dev->height } };
        dev->update_cbs[i].cb(&dev->IDirect3DRMDevice_iface, dev->update_cbs[i].ctx, 1, &rect);
    }
    return D3DRM_OK;
}
