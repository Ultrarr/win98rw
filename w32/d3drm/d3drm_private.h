/*
 *      Direct3DRM private interfaces (D3DRM.DLL)
 *
 * Copyright 2010 Christian Costa
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#ifndef __D3DRM_PRIVATE_INCLUDED__
#define __D3DRM_PRIVATE_INCLUDED__

#define COBJMACROS
#include <assert.h>
#include <math.h>
#include "dxfile.h"
#include "d3drmwin.h"
#include "rmxfguid.h"
#include "wine/debug.h"
#include "wine/list.h"

struct d3drm_matrix
{
    float _11, _12, _13, _14;
    float _21, _22, _23, _24;
    float _31, _32, _33, _34;
    float _41, _42, _43, _44;
};

static inline struct d3drm_matrix *d3drm_matrix(D3DRMMATRIX4D m)
{
    return (struct d3drm_matrix *)m;
}

struct d3drm_object
{
    LONG ref;
    DWORD appdata;
    struct list destroy_callbacks;
    const char *classname;
    char *name;
};

struct d3drm_texture
{
    struct d3drm_object obj;
    IDirect3DRMTexture IDirect3DRMTexture_iface;
    IDirect3DRMTexture2 IDirect3DRMTexture2_iface;
    IDirect3DRMTexture3 IDirect3DRMTexture3_iface;
    IDirect3DRM *d3drm;
    D3DRMIMAGE *image;
    IDirectDrawSurface *surface;
    /* win98rw: the Direct3D texture made for a device (render.c) */
    struct d3drm_device *rdev;
    IDirectDrawSurface *rsurf;
    D3DTEXTUREHANDLE rhandle;
    D3DCOLOR transparent_color;
    LONG decal_x;
    LONG decal_y;
    DWORD max_colors;
    DWORD max_shades;
    BOOL transparency;
    D3DVALUE decal_width;
    D3DVALUE decal_height;
};

struct d3drm_frame
{
    struct d3drm_object obj;
    IDirect3DRMFrame IDirect3DRMFrame_iface;
    IDirect3DRMFrame2 IDirect3DRMFrame2_iface;
    IDirect3DRMFrame3 IDirect3DRMFrame3_iface;
    IDirect3DRM *d3drm;
    LONG ref;
    struct d3drm_frame *parent;
    SIZE_T nb_children;
    SIZE_T children_size;
    IDirect3DRMFrame3 **children;
    SIZE_T nb_visuals;
    SIZE_T visuals_size;
    IDirect3DRMVisual **visuals;
    SIZE_T nb_lights;
    SIZE_T lights_size;
    IDirect3DRMLight **lights;
    struct d3drm_matrix transform;
    D3DCOLOR scenebackground;
    DWORD traversal_options;
    /* win98rw: motion (in the parent's coordinates), callbacks and the
     * rendering attributes the Wine version did not keep */
    D3DVECTOR rot_axis, velocity;
    D3DVALUE rot_theta;
    BOOL rot_velocity;
    SIZE_T nb_move_cbs, move_cbs_size;
    struct d3drm_move_cb { void *cb; void *ctx; int ver; DWORD flags; } *move_cbs;
    D3DCOLOR color;
    D3DRMMATERIALMODE material_mode;
    IDirect3DRMTexture3 *texture;
    IDirect3DRMMaterial2 *material;
    BOOL fog_enable;
    D3DRMFOGMODE fog_mode;
    DWORD fog_method;
    D3DCOLOR fog_color;
    D3DVALUE fog_start, fog_end, fog_density;
    D3DRMZBUFFERMODE zbuffer_mode;
    D3DRMSORTMODE sort_mode;
    IDirectDrawSurface *bg_depth;
    IDirect3DRMTexture3 *bg_image;
    BOOL wrap_u, wrap_v, inherit_axes;
    D3DVECTOR axes_dir, axes_up;
};

/* frame.c (win98rw): the frame's matrix to world coordinates (NULL: those
 * themselves), the root above it, and what else works with matrices */
void d3drm_frame_world(struct d3drm_frame *frame, struct d3drm_matrix *m);
struct d3drm_frame *d3drm_frame_scene(struct d3drm_frame *frame);
extern const struct d3drm_matrix d3drm_identity;
void d3drm_matrix_multiply_affine(struct d3drm_matrix *dst, const struct d3drm_matrix *src1,
        const struct d3drm_matrix *src2);
void d3drm_vector_transform_affine(D3DVECTOR *dst, const D3DVECTOR *v, const struct d3drm_matrix *m);
void d3drm_vector_rotate(D3DVECTOR *d, const D3DVECTOR *v, const struct d3drm_matrix *m);    /* without the translation */
void d3drm_matrix_invert_affine(struct d3drm_matrix *d, const struct d3drm_matrix *m);

struct d3drm_box
{
    float left;
    float top;
    float right;
    float bottom;
    float front;
    float back;
};

struct d3drm_viewport
{
    struct d3drm_object obj;
    struct d3drm_device *device;
    IDirect3DRMFrame *camera;
    IDirect3DRMViewport IDirect3DRMViewport_iface;
    IDirect3DRMViewport2 IDirect3DRMViewport2_iface;
    IDirect3DViewport *d3d_viewport;
    IDirect3DMaterial *material;
    IDirect3DRM *d3drm;
    struct d3drm_box clip;
    D3DRMPROJECTIONTYPE projection;
    /* win98rw (render.c) */
    DWORD x, y, width, height;
    BOOL uniform_scaling;
    IDirect3DLight **d3d_lights;
    SIZE_T nb_d3d_lights;
    struct rm_light *enabled;           /* the lights with an enable frame */
    SIZE_T enabled_size;
};

struct d3drm_device
{
    struct d3drm_object obj;
    IDirect3DRMDevice IDirect3DRMDevice_iface;
    IDirect3DRMDevice2 IDirect3DRMDevice2_iface;
    IDirect3DRMDevice3 IDirect3DRMDevice3_iface;
    IDirect3DRMWinDevice IDirect3DRMWinDevice_iface;
    IDirect3DRM *d3drm;
    IDirectDraw *ddraw;
    IDirectDrawSurface *primary_surface, *render_target;
    IDirectDrawClipper *clipper;
    IDirect3DDevice *device;
    BOOL dither;
    D3DRMRENDERQUALITY quality;
    DWORD rendermode;
    DWORD height;
    DWORD width;
    /* win98rw (render.c): drawing goes through IDirect3DDevice2 */
    GUID guid;
    IDirect3DDevice2 *dev2;
    IDirect3D2 *d3d2;
    IDirect3DMaterial2 *mat;
    D3DMATERIALHANDLE hmat;
    D3DRMTEXTUREQUALITY texture_quality;
    DWORD buffers;
    DWORD triangles;
    SIZE_T nb_viewports, viewports_size;
    struct d3drm_viewport **viewports;
    SIZE_T nb_update_cbs, update_cbs_size;
    struct { D3DRMUPDATECALLBACK cb; void *ctx; } *update_cbs;
    D3DVERTEX *vbuf;
    D3DLVERTEX *lvbuf;
    WORD *ibuf;
    SIZE_T vbuf_size, lvbuf_size, ibuf_size;
};

struct d3drm_face
{
    struct d3drm_object obj;
    IDirect3DRMFace IDirect3DRMFace_iface;
    IDirect3DRMFace2 IDirect3DRMFace2_iface;
    LONG ref;
    D3DCOLOR color;
};

struct d3drm_mesh_builder
{
    struct d3drm_object obj;
    IDirect3DRMMeshBuilder2 IDirect3DRMMeshBuilder2_iface;
    IDirect3DRMMeshBuilder3 IDirect3DRMMeshBuilder3_iface;
    LONG ref;
    IDirect3DRM *d3drm;
    SIZE_T nb_vertices;
    SIZE_T vertices_size;
    D3DVECTOR *vertices;
    SIZE_T nb_normals;
    SIZE_T normals_size;
    D3DVECTOR *normals;
    DWORD nb_faces;
    DWORD face_data_size;
    void *pFaceData;
    DWORD nb_coords2d;
    struct coords_2d *pCoords2d;
    D3DCOLOR color;
    IDirect3DRMMaterial2 *material;
    IDirect3DRMTexture3 *texture;
    DWORD nb_materials;
    struct mesh_material *materials;
    DWORD *material_indices;
    D3DRMRENDERQUALITY quality;
    /* win98rw (render.c): faces as Direct3D vertex batches, rebuilt
     * when version changes */
    DWORD version;
    struct rm_cache *cache;
    BOOL perspective;
    D3DRMCOLORSOURCE color_source;
};

struct mesh_group
{
    unsigned nb_vertices;
    D3DRMVERTEX* vertices;
    unsigned nb_faces;
    unsigned vertex_per_face;
    DWORD face_data_size;
    unsigned* face_data;
    D3DCOLOR color;
    D3DRMRENDERQUALITY quality;
    D3DRMMAPPING mapping;
    IDirect3DRMMaterial2* material;
    IDirect3DRMTexture3* texture;
};

struct d3drm_mesh
{
    struct d3drm_object obj;
    IDirect3DRMMesh IDirect3DRMMesh_iface;
    LONG ref;
    IDirect3DRM *d3drm;
    SIZE_T nb_groups;
    SIZE_T groups_size;
    struct mesh_group *groups;
};

struct d3drm_light
{
    struct d3drm_object obj;
    IDirect3DRMLight IDirect3DRMLight_iface;
    LONG ref;
    IDirect3DRM *d3drm;
    D3DRMLIGHTTYPE type;
    D3DCOLOR color;
    D3DVALUE range;
    D3DVALUE cattenuation;
    D3DVALUE lattenuation;
    D3DVALUE qattenuation;
    D3DVALUE umbra;
    D3DVALUE penumbra;
    /* win98rw: the light shines on this frame and those below it only; no
     * reference, the frame's destroy callback clears it */
    struct d3drm_frame *enable;
};

struct color_rgb
{
    D3DVALUE r;
    D3DVALUE g;
    D3DVALUE b;
};

struct d3drm_material
{
    struct d3drm_object obj;
    IDirect3DRMMaterial2 IDirect3DRMMaterial2_iface;
    LONG ref;
    IDirect3DRM *d3drm;
    struct color_rgb emissive;
    struct color_rgb specular;
    D3DVALUE power;
    struct color_rgb ambient;
};

struct d3drm_animation_key
{
    D3DVALUE time;
    union
    {
        D3DVECTOR position;
        D3DVECTOR scale;
        D3DRMQUATERNION rotate;
    } u;
};

struct d3drm_animation_keys
{
    struct d3drm_animation_key *keys;
    SIZE_T count;
    SIZE_T size;
};

struct d3drm_animation
{
    struct d3drm_object obj;
    IDirect3DRMAnimation2 IDirect3DRMAnimation2_iface;
    IDirect3DRMAnimation IDirect3DRMAnimation_iface;
    LONG ref;
    IDirect3DRM *d3drm;
    IDirect3DRMFrame3 *frame;
    D3DRMANIMATIONOPTIONS options;
    struct d3drm_animation_keys position;
    struct d3drm_animation_keys scale;
    struct d3drm_animation_keys rotate;
};

struct d3drm_wrap
{
    struct d3drm_object obj;
    IDirect3DRMWrap IDirect3DRMWrap_iface;
    LONG ref;
};

HRESULT d3drm_device_create(struct d3drm_device **device, IDirect3DRM *d3drm);
HRESULT d3drm_device_create_surfaces_from_clipper(struct d3drm_device *object, IDirectDraw *ddraw,
        IDirectDrawClipper *clipper, int width, int height, IDirectDrawSurface **surface);
void d3drm_device_destroy(struct d3drm_device *device);
HRESULT d3drm_device_init(struct d3drm_device *device, UINT version, IDirectDraw *ddraw,
        IDirectDrawSurface *surface, BOOL create_z_surface, const GUID *guid);

void d3drm_object_init(struct d3drm_object *object, const char *classname);
HRESULT d3drm_object_add_destroy_callback(struct d3drm_object *object, D3DRMOBJECTCALLBACK cb, void *ctx);
HRESULT d3drm_object_delete_destroy_callback(struct d3drm_object *object, D3DRMOBJECTCALLBACK cb, void *ctx);
HRESULT d3drm_object_get_class_name(struct d3drm_object *object, DWORD *size, char *name);
HRESULT d3drm_object_get_name(struct d3drm_object *object, DWORD *size, char *name);
HRESULT d3drm_object_set_name(struct d3drm_object *object, const char *name);
void d3drm_object_cleanup(IDirect3DRMObject *iface, struct d3drm_object *object);

struct d3drm_frame *unsafe_impl_from_IDirect3DRMFrame(IDirect3DRMFrame *iface);
struct d3drm_frame *unsafe_impl_from_IDirect3DRMFrame3(IDirect3DRMFrame3 *iface);

struct d3drm_device *unsafe_impl_from_IDirect3DRMDevice3(IDirect3DRMDevice3 *iface);

HRESULT d3drm_texture_create(struct d3drm_texture **texture, IDirect3DRM *d3drm);
HRESULT d3drm_frame_create(struct d3drm_frame **frame, IUnknown *parent_frame, IDirect3DRM *d3drm);
HRESULT d3drm_face_create(struct d3drm_face **face);
HRESULT d3drm_viewport_create(struct d3drm_viewport **viewport, IDirect3DRM *d3drm);
HRESULT d3drm_mesh_builder_create(struct d3drm_mesh_builder **mesh_builder, IDirect3DRM *d3drm);
HRESULT d3drm_light_create(struct d3drm_light **light, IDirect3DRM *d3drm);
HRESULT d3drm_material_create(struct d3drm_material **material, IDirect3DRM *d3drm);
HRESULT d3drm_mesh_create(struct d3drm_mesh **mesh, IDirect3DRM *d3drm);
HRESULT d3drm_animation_create(struct d3drm_animation **animation, IDirect3DRM *d3drm);
HRESULT d3drm_wrap_create(struct d3drm_wrap **wrap, IDirect3DRM *d3drm);

HRESULT load_mesh_data(IDirect3DRMMeshBuilder3 *iface, IDirectXFileData *data,
                       D3DRMLOADTEXTURECALLBACK load_texture_proc, void *arg);

struct d3drm_file_header
{
    WORD major;
    WORD minor;
    DWORD flags;
};

extern char templates[];

static inline BYTE d3drm_color_component(float c)
{
    if (c <= 0.0f)
        return 0u;
    if (c >= 1.0f)
        return 0xffu;
    return floor(c * 255.0f);
}

static inline void d3drm_set_color(D3DCOLOR *color, float r, float g, float b, float a)
{
    *color = RGBA_MAKE(d3drm_color_component(r), d3drm_color_component(g),
            d3drm_color_component(b), d3drm_color_component(a));
}

BOOL d3drm_array_reserve(void **elements, SIZE_T *capacity, SIZE_T element_count, SIZE_T element_size);
/* win98rw: room for n elements in the array p of size elements */
#define RM_RESERVE(p, size, n) d3drm_array_reserve((void **)&(p), &(size), (n), sizeof(*(p)))

/* win98rw: objects behind interfaces of any version (NULL if not ours) */
struct d3drm_mesh_builder *d3drm_mesh_builder_from(IUnknown *iface);
struct d3drm_mesh *d3drm_mesh_from(IUnknown *iface);
struct d3drm_texture *d3drm_texture_from(IUnknown *iface);
struct d3drm_light *d3drm_light_from(IUnknown *iface);
struct d3drm_material *d3drm_material_from(IUnknown *iface);

/* win98rw: render.c */
struct mesh_material
{
    D3DCOLOR color;
    IDirect3DRMMaterial2 *material;
    IDirect3DRMTexture3 *texture;
};
HRESULT d3drm_device_attach(struct d3drm_device *device);    /* after init: IDirect3DDevice2 and friends */
void d3drm_device_detach(struct d3drm_device *device);
HRESULT d3drm_viewport_render(struct d3drm_viewport *viewport, struct d3drm_frame *frame);
HRESULT d3drm_device_update(struct d3drm_device *device);
void d3drm_viewport_gone(struct d3drm_viewport *viewport);
void d3drm_texture_release_surface(struct d3drm_texture *texture);
void d3drm_mesh_builder_free_cache(struct d3drm_mesh_builder *mesh_builder);
struct rm_faces             /* faces of a mesh builder with vertices of their own */
{
    D3DVERTEX *v;
    unsigned *data;         /* for each face the number of its vertices, then the vertices */
    DWORD nv, size, count;
    unsigned per_face;      /* the number of vertices when all faces have the same, else 0 */
};
BOOL d3drm_mesh_builder_faces(const struct d3drm_mesh_builder *mb, int k, struct rm_faces *f);
HRESULT d3drm_viewport_transform(struct d3drm_viewport *viewport, D3DRMVECTOR4D *d, D3DVECTOR *s);
HRESULT d3drm_viewport_inverse_transform(struct d3drm_viewport *viewport, D3DVECTOR *d, D3DRMVECTOR4D *s);
/* d3drm.c: the devices of a Direct3DRM object, for Tick */
void d3drm_add_device(IDirect3DRM *d3drm, struct d3drm_device *device);
void d3drm_remove_device(IDirect3DRM *d3drm, struct d3drm_device *device);
HRESULT d3drm_tick(IDirect3DRM *d3drm, D3DVALUE delta);
HRESULT d3drm_load(IDirect3DRM3 *iface, void *source, IID **iids, DWORD iid_count, D3DRMLOADOPTIONS flags,
        D3DRMLOADCALLBACK load_cb, void *load_ctx, D3DRMLOADTEXTURECALLBACK load_tex_cb, void *load_tex_ctx,
        IDirect3DRMFrame3 *parent_frame, BOOL perspective);
/* win98rw: pick.c */
IDirect3DRMFrameArray *d3drm_frame_array_new(unsigned int count, IDirect3DRMFrame3 **frames);
HRESULT d3drm_viewport_pick(struct d3drm_viewport *viewport, LONG x, LONG y, IDirect3DRMPickedArray **visuals);
HRESULT d3drm_frame_ray_pick(struct d3drm_frame *frame, struct d3drm_frame *reference, D3DRMRAY *ray,
        DWORD flags, IDirect3DRMPicked2Array **visuals);
/* win98rw: shadow.c */
struct d3drm_shadow
{
    struct d3drm_object obj;
    IDirect3DRMShadow IDirect3DRMShadow_iface;
    IDirect3DRMShadow2 IDirect3DRMShadow2_iface;
    IDirect3DRM *d3drm;
    IUnknown *visual;
    IDirect3DRMLight *light;
    D3DVECTOR point, normal;            /* the plane, in world coordinates */
    DWORD options;
};
HRESULT d3drm_shadow_create(struct d3drm_shadow **shadow, IDirect3DRM *d3drm);
struct d3drm_shadow *d3drm_shadow_from(IUnknown *iface);
/* win98rw: uservisual.c */
struct d3drm_user_visual
{
    struct d3drm_object obj;
    IDirect3DRMUserVisual IDirect3DRMUserVisual_iface;
    IDirect3DRM *d3drm;
    D3DRMUSERVISUALCALLBACK cb;
    void *ctx;
};
HRESULT d3drm_user_visual_create(struct d3drm_user_visual **uv, IDirect3DRM *d3drm);
struct d3drm_user_visual *d3drm_user_visual_from(IUnknown *iface);
/* win98rw: anim.c */
HRESULT d3drm_animation_set_time(struct d3drm_animation *animation, D3DVALUE time);
HRESULT d3drm_animation_set_create(IDirect3DRMAnimationSet2 **set, IDirect3DRM *d3drm);
HRESULT d3drm_animation_set_load_data(IDirect3DRMAnimationSet2 *set, IDirectXFileData *data,
        IDirect3DRMFrame3 **roots, DWORD nroots);

#endif /* __D3DRM_PRIVATE_INCLUDED__ */
