/* D3DIM.DLL for win98rw: Direct3D immediate mode, versions 1 to 7
 * (DirectX 3, 5, 6 and 7), internal declarations.
 *
 *   program
 *     | COM: IDirect3D 1/2/3/7, devices 1/2/3/7, viewports, materials,
 *     |      lights, textures, vertex and execute buffers
 *   front end (d3d.c, device.c, objects.c, texture.c, exec.c): state as
 *     |       the program sees it, old interfaces mapped onto the DX7 model
 *   core (pipe.c, geom.c): the DrawPrimitives2 command builder and the
 *     |       geometry pipeline (transform, lighting, fog, clipping)
 *     | DrawPrimitives2 (rast/, hal.c) or execute-buffer callbacks (legacy.c)
 *   driver (struct d3d_driver): software rasterizer or display driver
 *
 * See docs/directx/d3d.md. Written from the DirectX SDK documentation
 * (3 to 7), the DDK's DrawPrimitives2 documentation and headers, and
 * observed behaviour; no Microsoft code was looked at.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DI_H
#define D3DI_H
#define COBJMACROS
#include <stddef.h>
#include "../lib/mini.h"
#include <ddraw.h>
#include <d3d.h>
#include <ddrawi.h>
#include <d3dhal.h>
#include "../lib/w98d3d.h"

/* DDK structures the MinGW headers declare but do not define (the
 * layouts of the DDK documentation) */
struct _DDHAL_CREATESURFACEEXDATA {
    DWORD dwFlags;
    LPDDRAWI_DIRECTDRAW_LCL lpDDLcl;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSLcl;
    HRESULT ddRVal;
};
typedef struct _DDHAL_CREATESURFACEEXDATA DDHAL_CREATESURFACEEXDATA;
struct _D3DHAL_VALIDATETEXTURESTAGESTATEDATA {
    ULONG_PTR dwhContext;
    DWORD dwFlags;
    ULONG_PTR dwReserved;
    DWORD dwNumPasses;
    HRESULT ddrval;
};
typedef struct _D3DHAL_VALIDATETEXTURESTAGESTATEDATA D3DHAL_VALIDATETEXTURESTAGESTATEDATA;
#ifndef D3DERR_COMMAND_UNPARSED
#define D3DERR_COMMAND_UNPARSED MAKE_DDHRESULT(3000)
#endif

extern int d3d_trace;
#define TRACE(...) do { if (d3d_trace) dbgout("d3d: " __VA_ARGS__); } while (0)

/* DDRAW.DLL's private exports */
extern W98RW_DDDRIVER3D dd_driver3d;
extern W98RW_DDSOFTWAREHAL dd_soft_hal;
extern W98RW_DDSURFACELCL dd_lcl;
extern W98RW_DDSURFACESTAMP dd_stamp;
extern struct w98rw_ddchanges *dd_changes;        /* W98RW_DDSurfaceChanges */
extern DWORD hal_round;                 /* counts what makes a struct found out of date, but for dd_changes (hal.c) */
extern void (WINAPI *dd_lock)(void), (WINAPI *dd_unlock)(void);
extern W98RW_DDSURFACEPALETTE dd_palette;
extern W98RW_DDSURFACELOST dd_lost;
extern W98RW_DDSURFACEMANAGED dd_managed;

/* CPU features (main.c) */
extern int cpu_mmx, cpu_level; /* level: 4 = 486, 5 = Pentium, 6 = P6 class */
#ifdef __i686__
extern int cpu_sse;                     /* Pentium III on; the 486 and Pentium MMX builds leave SSE out */
#else
#define cpu_sse 0
#endif

/* ---------------------------------------------------------------- math */

#define LIGHT_RANGE_MAX 1.8446742e19f  /* D3DLIGHT_RANGE_MAX (sqrt(FLT_MAX)) as a constant */

static inline float fabsf_(float f) { return __builtin_fabsf(f); }
static inline float sqrtf_(float f) { float r; __asm__("fsqrt" : "=t"(r) : "0"(f)); return r; }
/* round to nearest (the FPU's mode), no control word changes */
static inline int f2i(float f) { int i; __asm__("fistpl %0" : "=m"(i) : "t"(f) : "st"); return i; }
float powf_(float x, float y);          /* x > 0 */
float expf_(float x);
int ifloor(float f);
void mat_point(const D3DMATRIX *m, const float *p, float *o);
void mat_mul(D3DMATRIX *d, const D3DMATRIX *a, const D3DMATRIX *b);   /* d = a * b (d may be a or b) */
void mat_identity(D3DMATRIX *m);
int mat_invert3(float out[3][3], const D3DMATRIX *m);                 /* inverse transpose of the 3x3 part */
int mat_invert4(D3DMATRIX *out, const D3DMATRIX *m);                  /* 0 if singular */
/* a point through column j of a matrix of rows m */
#define ROW(m, x, y, z, j) ((x) * (m)[0][j] + (y) * (m)[1][j] + (z) * (m)[2][j] + (m)[3][j])
static inline float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline float clampf(float f, float lo, float hi) { return f < lo ? lo : f > hi ? hi : f; }

/* the fog's visibility (1: none) at a distance, for a D3DFOG_* mode */
float fog_factor(DWORD mode, float start, float end, float density, float dist);

/* a larger block with the first used bytes of old, the rest 0; frees old.
 * NULL without memory: old stays */
void *mem_grow(void *old, DWORD used, DWORD size);

/* -------------------------------------------------------------- driver */

/* A 3D driver ("provider"): the caps it reports and the DDK callbacks the
 * core calls. A NULL DrawPrimitives2 selects the execute-buffer HAL.
 * The DP2 path identifies textures and render targets by DX7 handles
 * (lpSurfMore->dwSurfaceHandle), given to the driver with CreateSurfaceEx
 * before first use and taken back with DestroySurface. */
struct d3d_driver {
    const char *name, *desc;
    const GUID *guid;                   /* the device GUID programs ask for */
    D3DDEVICEDESC7 caps;
    D3DCOLORMODEL color_model;
    DWORD max_vertex_count;
    LPD3DHAL_CONTEXTCREATECB ContextCreate;
    LPD3DHAL_CONTEXTDESTROYCB ContextDestroy;
    LPD3DHAL_DRAWPRIMITIVES2CB DrawPrimitives2;
    LPD3DHAL_VALIDATETEXTURESTAGESTATECB ValidateTextureStageState;
    LPDDHAL_CREATESURFACEEX CreateSurfaceEx;
    LPDDHALSURFCB_DESTROYSURFACE DestroySurface;
    /* ours, may be NULL: drop the driver's copies of managed textures
       (IDirect3D7::EvictManagedTextures) */
    void (*EvictManaged)(void);
    BYTE display;                       /* the display driver: draws in video memory only */
    BYTE far_is_far;                    /* takes z = 1 as the far plane (pipe.c, FAR_Z) */
    BYTE native;                        /* the display driver, by DrawPrimitives2 */
    BYTE batches;                       /* draw calls wait for more of them (pipe.c) */
};
extern struct d3d_driver sw_rgb, sw_mmx, sw_ramp;
void sw_init(void);                     /* rast/sw.c: before the first use */
const struct d3d_driver *drv_find(REFCLSID guid, int ver);  /* NULL: no such device */
HRESULT drv_missing(REFCLSID guid, int ver);                /* why */

/* the render states the core and the drivers keep (D3DRENDERSTATE_* < this) */
#define RS_MAX 256
#define RS_SCENECAPTURE 62               /* 1 and 0 around a scene, to a DirectX 7 display driver */
#define TSS_MAX 32                      /* per stage (D3DTSS_* < this) */
#define STAGES 8

/* texture surface handles (texture.c): one number per surface, also used
 * as the D3DTEXTUREHANDLE of the old interfaces */
DWORD tex_handle(LPDDRAWI_DDRAWSURFACE_LCL lcl);
LPDDRAWI_DDRAWSURFACE_LCL tex_lcl(DWORD handle);
HRESULT tex_notify(LPDDRAWI_DDRAWSURFACE_LCL lcl);
HRESULT tex_swap_handles(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b);
void tex_flipped(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b);
void tex_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl);
LPDDRAWI_DDRAWSURFACE_LCL tex_next_level(LPDDRAWI_DDRAWSURFACE_LCL l);  /* the next mipmap level or NULL */

/* ------------------------------------------------------------- objects */

struct device;
struct d3d;

/* hal.c: the display driver */
const struct d3d_driver *hal_driver(void);                  /* NULL: it has no Direct3D */
int hal_tables(LPDDRAWI_DIRECTDRAW_GBL *dd, D3DHAL_GLOBALDRIVERDATA *g, D3DHAL_CALLBACKS *cb);
HRESULT hal_result(DWORD rc, HRESULT hr);                   /* of a driver's callback */
HRESULT hal_formats(LPD3DENUMPIXELFORMATSCALLBACK cb, LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx);
int hal_depth_formats(LPD3DENUMPIXELFORMATSCALLBACK f, void *ctx);  /* 0: the driver has no list */
HRESULT hal_target_ok(const struct d3d_driver *drv, LPDDRAWI_DDRAWSURFACE_LCL rt, LPDDRAWI_DDRAWSURFACE_LCL zb);
HRESULT hal_scene(struct device *d, DWORD flag);
HRESULT hal_clear(struct device *d, RECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
void hal_next_draw(void);
void hal_handles_moved(void);
void hal_flipped(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h);
int dev_all_native(void);
HRESULT hal_texture(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD memory, LPDDRAWI_DDRAWSURFACE_LCL *out);
/* IDirect3DDevice7::Load by the driver; 0: DirectDraw has to copy */
int hal_load(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL to, POINT p, LPDDRAWI_DDRAWSURFACE_LCL from, const RECT *r);
void hal_evict_managed(void);
void hal_ddraw_gone(struct d3d *d3d);
void hal_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD handle);
/* a DrawPrimitives2 driver's */
HRESULT hal_context(struct device *d);                      /* tell it of the targets before ContextCreate */
HRESULT hal_target_now(struct device *d);
HRESULT hal_before_draw(struct device *d);
HRESULT hal_validate(struct device *d, DWORD *passes);
void hal_mark(struct device *d);                            /* the waiting commands use the current target and textures */
int hal_in_batch(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l);    /* they use l */
DWORD hal_textures_now(void);                               /* another number after any change of a texture */
void hal_batch_sent(void);
int hal_same_draw(struct device *d);                        /* hal_before_draw, if it is only textures it knows */
void hal_draw_mark(struct device *d);                       /* hal_mark after a draw call */

/* legacy.c: execute buffers */
LPD3DHAL_DRAWPRIMITIVESCB hal_draw_primitives(void);    /* of a DirectX 5 driver, or null */
HRESULT legacy_create(struct device *d);
void legacy_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL s);
void legacy_destroy(struct device *d);
extern const BYTE legacy_place[RS_MAX];                     /* 1 + the place of a render state that such a driver gets */
int legacy_triangles(struct device *d, const BYTE *t, DWORD size, DWORD n, const void *base, DWORD nv, DWORD add);
void legacy_new_scene(struct device *d);
HRESULT legacy_validate(struct device *d);
int legacy_uses(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l); /* the waiting triangles use l */
HRESULT legacy_before_draw(struct device *d);
/* np primitives of nv vertices at base; add goes to every index */
HRESULT legacy_draw(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np, const void *base, DWORD nv, DWORD add);
HRESULT legacy_flush(struct device *d);                         /* send what waits */
struct viewport;

struct d3d {
    IDirect3D i1;
    IDirect3D2 i2;
    IDirect3D3 i3;
    IDirect3D7 i7;
    LONG ref;
    IUnknown *dd;                       /* the DirectDraw interface we hold */
    void **slot;                        /* DDRAW's pointer to us */
    int dd_gone;
    int v7;                             /* made for IDirectDraw7 */
};
struct d3d *d3d_from(void *iface, int *ver);
void *d3d_iface(struct d3d *d, int ver);

struct material {
    IDirect3DMaterial i1;
    IDirect3DMaterial2 i2;
    IDirect3DMaterial3 i3;
    LONG ref;
    D3DMATERIAL m;
    DWORD handle;
    struct material *next;
};
struct material *mat_by_handle(DWORD h);

struct light {
    IDirect3DLight iface;
    LONG ref;
    D3DLIGHT2 l;
    struct viewport *vp;                /* the viewport it is in (no reference) */
    struct light *next;                 /* in the viewport */
};

struct viewport {
    IDirect3DViewport3 iface;           /* also 1 and 2: the same methods */
    LONG ref;
    int ver;
    struct d3d *d3d;
    struct device *dev;                 /* the device it was added to (no reference) */
    int set;                            /* SetViewport/SetViewport2 was called */
    D3DVIEWPORT2 vp2;                   /* what they gave, a D3DVIEWPORT as the clip volume that it means */
    D3DVIEWPORT2 map;                   /* the last one that maps anything: what draws */
    DWORD bg_mat;                       /* background material handle */
    IUnknown *bg_depth;
    struct light *lights;
    int nlights;
    struct viewport *next_in_dev;
};
struct viewport *vp_from(void *iface);

struct vbuf {
    IDirect3DVertexBuffer7 i7;
    IDirect3DVertexBuffer i1;
    LONG ref;
    int ver;
    D3DVERTEXBUFFERDESC desc;
    DWORD stride;
    BYTE *data;
    int locked;
    WORD *codes;                        /* clip codes that ProcessVertices left with D3DVOP_CLIP, or NULL */
};
struct vbuf *vb_from(void *iface);

struct exebuf {
    IDirect3DExecuteBuffer iface;
    LONG ref;
    struct device *dev;
    D3DEXECUTEBUFFERDESC desc;
    D3DEXECUTEDATA data;
    BYTE *mem;
    int locked;
};

struct texture {                        /* IDirect3DTexture 1 and 2 of a surface */
    IDirect3DTexture i1;
    IDirect3DTexture2 i2;
    IUnknown *surf;                     /* reference counts go to the surface */
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
};
HRESULT tex_qi(IUnknown *surf, void **slot, REFIID riid, void **out);
LPDDRAWI_DDRAWSURFACE_LCL tex_lcl_of(void *iface);         /* a texture interface */
int mips_down(IDirectDrawSurface7 **d, IDirectDrawSurface7 **s);    /* on to the next mipmap level; 0: one has none */
void tex_copy(DWORD w, DWORD h, DWORD bits, void *d, LONG dpitch, const void *s, LONG spitch);

/* ----------------------------------------------------------- the device */

struct light7 {
    D3DLIGHT7 l;
    int enabled, set;
};

/* a light in a state block: SetLight and LightEnable are apart */
struct blocklight {
    DWORD i;
    int has_l, has_on, on;
    D3DLIGHT7 l;
};

struct stateblock {
    DWORD handle;
    DWORD rs_mask[RS_MAX / 32];
    DWORD rs[RS_MAX];
    DWORD tss_mask[STAGES];
    DWORD tss[STAGES][TSS_MAX];
    int has_mat, has_vp;
    D3DMATERIAL7 mat;
    D3DVIEWPORT7 vp;
    DWORD trans_mask;                   /* bit n: transform state n */
    D3DMATRIX trans[24];                /* by D3DTRANSFORMSTATETYPE (TEXTURE7 is 23) */
    DWORD tex_mask, clip_mask;          /* bit n: stage n, plane n */
    IUnknown *tex[STAGES];              /* no reference: gone with the surface (dev_surface_gone) */
    float clip[6][4];
    struct blocklight *lights;
    int nlights, maxlights;
    struct stateblock *next;
};

/* vertex source: one pointer and stride per element (strided and plain
 * vertices both end up here) */
struct vsrc {
    DWORD fvf;
    const WORD *codes;                  /* clip codes of a vertex buffer, or NULL */
    int buffer;                         /* a vertex buffer: clipped by the codes alone */
    const BYTE *pos, *normal, *diffuse, *specular, *tex[8];
    DWORD pos_s, normal_s, diffuse_s, specular_s, tex_s[8];
    int tex_dim[8];
    int ntex;
};

/* our transformed vertex, the D3DFVF_TLVERTEX layout with two coordinate
 * sets: what the geometry pipeline hands the driver */
struct rectf { float left, top, right, bottom; };

struct tlv {
    float x, y, z, rhw;
    DWORD diffuse, specular;
    float u0, v0, u1, v1;
};
/* texture coordinate sets of a vertex format, and the floats in set i */
static inline int fvf_tex_count(DWORD fvf) { return (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT); }
static inline int fvf_tex_dim(DWORD fvf, int i)
{
    DWORD f = (fvf >> (16 + i * 2)) & 3;
    return f == D3DFVF_TEXTUREFORMAT1 ? 1 : f == D3DFVF_TEXTUREFORMAT3 ? 3 : f == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
}

/* the first two coordinate sets of vertex k as the program gave them */
static inline void plain_uv(struct tlv *t, const struct vsrc *s, DWORD k)
{
    const float *a = s->ntex > 0 ? (const float *)(s->tex[0] + k * s->tex_s[0]) : NULL;
    const float *b = s->ntex > 1 ? (const float *)(s->tex[1] + k * s->tex_s[1]) : NULL;
    t->u0 = a ? a[0] : 0; t->v0 = a && s->tex_dim[0] > 1 ? a[1] : 0;
    t->u1 = b ? b[0] : 0; t->v1 = b && s->tex_dim[1] > 1 ? b[1] : 0;
}

/* the vertices of triangle t, flat-shading vertex first, the winding of a
 * list (odd strip triangles are turned round) */
static inline void tri_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD t, DWORD v[3])
{
    DWORD a, b, c;
    switch (pt) {
    case D3DPT_TRIANGLESTRIP:
        a = t; b = t + 1 + (t & 1); c = t + 2 - (t & 1);
        break;
    case D3DPT_TRIANGLEFAN:
        a = t + 1; b = t + 2; c = 0;
        break;
    default:
        a = t * 3; b = a + 1; c = a + 2;
        break;
    }
    if (idx) { a = idx[a]; b = idx[b]; c = idx[c]; }
    v[0] = a; v[1] = b; v[2] = c;
}

static inline void line_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD l, DWORD v[2])
{
    DWORD a = pt == D3DPT_LINESTRIP ? l : l * 2, b = a + 1;
    if (idx) { a = idx[a]; b = idx[b]; }
    v[0] = a; v[1] = b;
}
#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX2)

/* what one texture stage's coordinates are made of (stages 0 and 1, the
 * two our vertices carry) */
struct texout {
    int set;                            /* the vertex's coordinate set, or -1 */
    DWORD gen;                          /* D3DTSS_TCI_* (high word of TEXCOORDINDEX) */
    const float (*m)[4];                /* texture matrix, or NULL */
    int count, proj;                    /* TEXTURETRANSFORMFLAGS */
};

struct shiny { float power; int on, local; };       /* highlights */

/* How geom.c makes the colours, the fog and the texture coordinates of a
 * vertex format, worked out from the states once: small draws of the same
 * kind follow each other by the hundred. fvf 0: a state has changed. */
struct shading {
    DWORD fvf;
    int light;
    const float *md, *ma, *me, *ms;     /* the material, or the vertex's colours: */
    float cd[4], cs[4];
    int from_v1, from_v2;               /* cd, cs are needed */
    int norm, points, fog;              /* points: not only directional lights */
    struct shiny hi;
    float amb[4];
    float fog_start, fog_end, fog_dens;
    int fog_linear, range_fog;
    float fog_by;                       /* 255 / the length of a linear fog */
    struct texout to[2];
    int tneed, plain_tex, sets_as_given;
    int carry, carried;                 /* CARRY_*: what geom.c copies; and has, for this draw's strides */
    int tint;                           /* of the material the vertices' colours are nothing (0), the diffuse one alone (1), more (2) */
    int glow;                           /* a light with a place has an ambient colour */
    /* made with the lights (lights_turn): */
    float shrink, eye[3];               /* the viewer: its place, or its direction when it is far */
    float all[3], dark[3];              /* all the ambient light, and with it the colour where no light shines */
    DWORD alpha;
    const struct gloss *gloss;
};
#define CARRY_UV0 1
#define CARRY_UV1 2
#define CARRY_DIFFUSE 4
#define CARRY_SPECULAR 8

/* what geom_transform goes by, made with the matrices */
struct xform {
    const float (*m)[4];
    float k[6];                         /* the scales of x, y, z on the screen and what is added */
    int easy, plain;                    /* no side of the clip volume lies inside the viewport; they are the viewport's */
};

/* The interfaces of a device. Behind each stands the device itself, so
 * that a method, which programs call by the thousand in a frame, finds it
 * without asking which of the four it was given. */
struct device {
    IDirect3DDevice i1;
    struct device *of1;
    IDirect3DDevice2 i2;
    struct device *of2;
    IDirect3DDevice3 i3;
    struct device *of3;
    IDirect3DDevice7 i7;
    struct device *of7;
    LONG ref;
    int ver;                            /* 1, 2, 3 or 7 */
    struct d3d *d3d;
    IUnknown *d3d_iface;                /* the Direct3D interface we hold */
    const struct d3d_driver *drv;
    struct legacy_context *legacy;
    int stale;                          /* STALE_*: states that it may lack */
    DWORD changed[2];                   /* the render states among them, by legacy_place */
    ULONG_PTR ctx;                      /* the driver's context */
    IUnknown *target;                   /* render target, the interface we hold */
    IUnknown *asked;                    /* a target SetRenderTarget refused: held in the place of target, and what
                                         * GetRenderTarget answers; target is NULL once it has gone */
    LPDDRAWI_DDRAWSURFACE_LCL rt, zb;
    IUnknown *zbuf;                     /* its attached z-buffer (no reference) */
    int in_scene;
    int scene_failed;                   /* a primitive wanted a texture the software device cannot read */
    struct device *next;                /* of all devices */

    /* state as the program set it */
    DWORD rs[RS_MAX];
    DWORD tss[STAGES][TSS_MAX];
    IUnknown *tex[STAGES];              /* SetTexture (a reference) */
    LPDDRAWI_DDRAWSURFACE_LCL tex_l[STAGES];    /* its surface */
    D3DMATRIX world, view, proj;
    D3DMATRIX world_n[3];               /* WORLD1..3: vertex blending */
    D3DMATRIX texm[8];                  /* TEXTURE0..7 */
    D3DVIEWPORT7 vp;
    D3DMATERIAL7 mat;
    struct light7 *lights;
    int nlights;
    float clipplane[6][4];
    D3DCLIPSTATUS clipstatus;

    /* old interfaces */
    struct viewport *viewports, *cur_vp;
    DWORD lightstate[16];
    DWORD tex_handle;                   /* D3DRENDERSTATE_TEXTUREHANDLE */
    D3DMATRIX *matrices;                /* D3D1 matrix handles (1-based) */
    int nmatrices;
    D3DSTATS stats;

    /* state blocks */
    struct stateblock *blocks, *recording;
    DWORD next_block;

    /* Begin/Vertex/End */
    int beg_active, beg_indexed;
    D3DPRIMITIVETYPE beg_pt;
    DWORD beg_fvf;
    BYTE *beg_v;
    DWORD beg_nv, beg_maxv;
    WORD *beg_i;
    DWORD beg_ni, beg_maxi;

    /* what the driver has (pipe.c) */
    DWORD drs[RS_MAX];                  /* lpdwRStates */
    DWORD dtss[STAGES][TSS_MAX];
    DWORD settled[STAGES][TSS_MAX];      /* a value that SetTextureStageState need do nothing about; ~0: none */
    DWORD texmap[STAGES];               /* the program's texture handles; a HAL may get a copy's instead */
    BYTE *cmd;
    DWORD cmd_len, cmd_max, last_cmd;     /* last_cmd: offset of the last command */
    DDRAWI_DDRAWSURFACE_LCL cmd_lcl;    /* the command buffer as the DDK passes it */
    DDRAWI_DDRAWSURFACE_GBL cmd_gbl;
    int dirty;                          /* DIRTY_* */
    float winfo[2];                     /* the W range the driver has (D3DDP2OP_WINFO) */
    float winfo_of[4];                  /* the elements of the projection it is from */
    float zrange[2];                    /* the depths last sent */
    D3DMATRIX m_clip;                   /* world * view * projection * viewport fix-up */
    D3DMATRIX m_wv;                     /* world * view */
    float m_nrm[3][3];                  /* normals to camera space */
    D3DMATRIX m_pf;                     /* projection * viewport fix-up */
    int nblend;                         /* vertex blending: matrices (1: off) */
    D3DMATRIX m_wvn[4];                 /* world_k * view, k = 0..3 (WORLD, WORLD1..3) */
    float m_nrmn[4][3][3];              /* their normal matrices */
    int nuplanes;                       /* user clip planes enabled */
    float uplane[6][4];                 /* in clip space */
    int uplane_idx[6];                  /* which of clipplane[] */
    float vp_scale[3], vp_off[3];       /* clip space -> screen */
    float vp_low[2];                    /* the screen's x at -w and y at -w */
    float edge[4];                      /* x and y are clipped at edge * w: left, right, bottom, top */
    /* the target and the depth buffer that were neither lost nor new to
     * the driver (hal.c), and dd_changes then */
    struct { LPDDRAWI_DDRAWSURFACE_LCL rt, zb; DWORD changes; } sound, told;
    DWORD sent_rt, sent_zb;             /* their handles in the last SETRENDERTARGET */
    int by_handle;                      /* the texture came by TEXTUREHANDLE, not SetTexture */
    int sets_given;                     /* the driver gets the program's coordinate sets and TEXCOORDINDEX */
    int nactive;                        /* enabled lights, in camera space: */
    struct alight {
        int type;
        float pos[3], dir[3];           /* dir: towards the light (directional), spot axis */
        float diffuse[3], specular[3], ambient[3];
        int ambient_on;                 /* ambient is not black */
        float range2, att0, att1, att2;
        float cos_theta, cos_phi, falloff;
        /* the same where the vertices are, with what they have in common (light.c, lights_turn) */
        float to[3], at[3];             /* dir and pos */
        float lv;                       /* the product of to and the direction of a far viewer */
        float near2, fade[3];           /* range2, att0 to att2 */
        int even;                       /* it does not fade */
        float gives[3], shines[3], glows[3];    /* diffuse, specular, ambient */
    } *alights;
    struct xform xform;
    int turned;                         /* the lights: 1 where the vertices are, 2 in camera space, 0 not yet */
    int coloured;                       /* and their colours have the material's (light.c, lights_colour) */
    int normals;                        /* m_nrm belongs to m_wv */
    struct shading shade;
    struct tlv *tl;                     /* transformed vertices */
    int tl_screen;                      /* clipped vertices are on the screen, not in clip space */
    struct vsrc src;                    /* the program's vertices of the last draw (vsrc_at) */
    WORD *clipc;                        /* their clip codes (geom.c: C_*) */
    /* The software device's stages with a cube map, a bit for each, want
     * three coordinates. The third ones are here, for every vertex of tl
     * and both stages; without a cube map nothing is. */
    int cubes;
    float (*tw)[2];
    DWORD tl_max;
    /* An execute buffer draws again and again from the same vertices in tl.
     * n: how many there are, 0 outside of Execute; outside: some of them lie
     * outside the clip volume; base: where the driver's copy is (batch, from
     * vertex at on, or vout), or NULL. */
    struct { DWORD n, fvf, at; int outside; const void *base; } kept;
    BYTE *vout;                         /* tl as a DrawPrimitives2 display driver gets it */
    DWORD vout_max;
    DWORD vout_fvf, vout_size;          /* what a draw's vertices have for it, and their size */
    BYTE *batch;                        /* vertices of the draws that wait in cmd (display driver) */
    DWORD batch_fvf, batch_n;
    int batch_drawn;                    /* cmd has draws from batch */
    DWORD vstart;                       /* the current draw's first vertex there */
    DWORD short_fvf;                    /* the last vertices of pipe_draw_short, or 0 */
    DWORD short_size;
    int same;                           /* nothing is new since the last pipe_draw_short; */
    DWORD same_changes;                 /* all_changes then */
    DWORD stages_on;                    /* texture stages in use; ~0: to be counted again (stages_count) */
    int tci_ours;                       /* the driver's TEXCOORDINDEX: 1 ours, 0 the program's, -1 not known */
    DWORD marked;                       /* the batch that hal_mark was last called for */
    WORD *idx;
    DWORD idx_max;
    WORD *ridx;                         /* pipe_draw: indices from the first vertex in use */
    DWORD ridx_max;
};

#define STALE_TEXTURE 1                  /* those of the texture and its stage */
#define STALE_REST 2                     /* those in device.changed */
#define STALE_ALL 4                      /* the driver has none of them */

#define DIRTY_XFORM 1
#define DIRTY_LIGHTS 2
#define DIRTY_VP 4
#define DIRTY_MAT 8
#define DIRTY_SHADE 16                  /* fog, highlights, texture coordinates */
#define DIRTY_WORLD 32                  /* the world matrix alone */

struct device *dev_from(void *iface);
HRESULT dev_create(struct d3d *d3d, int ver, IUnknown *d3d_iface, REFCLSID guid, IUnknown *surf, void **out);
void dev_set_rs(struct device *d, DWORD rs, DWORD v);
void dev_set_tss(struct device *d, DWORD stage, DWORD t, DWORD v);
HRESULT dev_set_texture(struct device *d, DWORD stage, IUnknown *tex);
void dev_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl);
void dev_forget_handle(DWORD h);        /* no context of the display driver keeps the texture */
void dev_all_contexts_gone(void);       /* the process ends */
void dev_lights_from_viewport(struct device *d);
void dev_make_current(struct device *d, struct viewport *v);    /* v becomes the current viewport */
HRESULT dev_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
void dev_set_viewport7(struct device *d, const D3DVIEWPORT7 *vp);
/* The viewport reaches out of the target: SetRenderTarget keeps it, and
 * before Direct3D 7 the program may ask for one. */
static inline int viewport_over(const struct device *d)
{
    DWORD w = d->rt->lpGbl->wWidth, h = d->rt->lpGbl->wHeight;
    return d->vp.dwX > w || d->vp.dwWidth > w - d->vp.dwX || d->vp.dwY > h || d->vp.dwHeight > h - d->vp.dwY;
}
RECT viewport_drawn(const struct device *d);        /* its part on the target */
void dev_viewport_changed(struct device *d, struct viewport *v);

/* pipe.c: state to the driver and drawing */
void pipe_init(struct device *d);
void pipe_free(struct device *d);
void pipe_rs(struct device *d, DWORD rs, DWORD v);          /* queue a render state for the driver */
void pipe_tss(struct device *d, DWORD stage, DWORD t, DWORD v);
void pipe_texmap(struct device *d, DWORD stage, DWORD h);    /* the texture a DrawPrimitives2 driver uses */
HRESULT pipe_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
void pipe_cmd(struct device *d, BYTE op, WORD count, const void *data, DWORD len);
HRESULT pipe_flush(struct device *d, const void *verts, DWORD fvf, DWORD nverts);
void pipe_wait(struct device *d);                           /* d's commands wait and use surfaces */
void pipe_surface_use(LPDDRAWI_DDRAWSURFACE_LCL l);         /* send them before l, or any surface (NULL), changes */
/* src: narrowed to the vertices in use */
HRESULT pipe_draw(struct device *d, D3DPRIMITIVETYPE pt, struct vsrc *src, DWORD nv,
                  const WORD *idx, DWORD ni, DWORD flags);
/* draw from d->tl / d->clipc as geom_process left them */
int pipe_draw_short(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, const BYTE *v, DWORD n, const WORD *idx, DWORD ni,
                    int buffer);
HRESULT pipe_draw_processed(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni);
int pipe_draw_triangles(struct device *d, DWORD nv, const BYTE *t, DWORD size, DWORD n);
int pipe_tl_reserve(struct device *d, DWORD n);
WORD *pipe_indices(struct device *d, DWORD n);              /* room for the indices of a draw */
void dev_set_lightstate(struct device *d, DWORD s, DWORD v);
D3DMATRIX *dev_matrix(struct device *d, DWORD h);
int targets_lost(struct device *d);
int pipe_texture_unreadable(struct device *d);
int vsrc_from_fvf(struct vsrc *s, DWORD fvf, const void *v, DWORD stride);
struct vsrc *vsrc_at(struct device *d, DWORD fvf, const void *v);     /* d->src, or NULL */
int vsrc_from_strided(struct vsrc *s, DWORD fvf, const D3DDRAWPRIMITIVESTRIDEDDATA *sd);
DWORD fvf_size(DWORD fvf);
DWORD fvf_of_vt(D3DVERTEXTYPE vt);

/* geom.c */
void fpu_for_device(const struct device *d);
void geom_update(struct device *d);
/* n vertices from first into out: positions and clip
 * codes (returns the AND of the codes, non-zero: all outside one plane), then
 * lighting, fog and texture coordinates; geom_process does both */
DWORD geom_transform(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light);
DWORD geom_draw(struct device *d, const struct vsrc *s, DWORD n, int light, DWORD always);
/* the coordinates of the stages with cube maps, after geom_draw */
void geom_cubes(struct device *d, const struct vsrc *s, DWORD n);
void geom_shade(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, int light);
DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes,
                   int light);
void geom_to_screen(struct device *d, struct tlv *t);
WORD geom_screen_code(const struct tlv *t, const struct rectf *r, int depth);
int geom_guard(const struct device *d, struct rectf *r);
int geom_clip_tri(struct device *d, struct tlv *in[3], const WORD codes[3], struct tlv *out, int max);
void geom_clip_line(struct device *d, struct tlv *a, struct tlv *b, WORD ca, WORD cb, struct tlv *out, int *n);

/* exec.c */
HRESULT exe_create(struct device *d, D3DEXECUTEBUFFERDESC *desc, IDirect3DExecuteBuffer **out);
HRESULT exe_execute(struct device *d, IDirect3DExecuteBuffer *eb, struct viewport *vp, DWORD flags);

/* objects.c */
HRESULT mat_create(struct d3d *d3d, int ver, void **out);
HRESULT light_create(struct d3d *d3d, IDirect3DLight **out);
HRESULT vp_create(struct d3d *d3d, int ver, void **out);
HRESULT vb_create(struct d3d *d3d, int ver, const D3DVERTEXBUFFERDESC *desc, DWORD flags, void **out);
void vp_to7(struct viewport *v, D3DVIEWPORT7 *out);
/* has a size and a depth: something can be seen through it */
static inline int vp_maps(const D3DVIEWPORT2 *p)
{
    return p->dwWidth && p->dwHeight && p->dvClipWidth && p->dvClipHeight && p->dvMinZ != p->dvMaxZ;
}

/* d3d.c */
/* the two descriptions of a device: the one of its kind is filled, the other has only its size */
void caps_pair(const struct d3d_driver *drv, D3DDEVICEDESC *hal, DWORD hal_size, D3DDEVICEDESC *hel, DWORD hel_size);
HRESULT enum_texture_formats(LPD3DENUMPIXELFORMATSCALLBACK cb, LPD3DENUMTEXTUREFORMATSCALLBACK cb_old, void *ctx);

/* the sizes of D3DDEVICEDESC programs of each version expect */
#define DESC_SIZE_V1 offsetof(D3DDEVICEDESC, dwMinTextureWidth)
#define DESC_SIZE_V2 offsetof(D3DDEVICEDESC, dwMaxTextureRepeat)
#define DESC_SIZE_V3 sizeof(D3DDEVICEDESC)

static inline DWORD rgba_to_d3dcolor(float r, float g, float b, float a)
{
    int ir = f2i(clampf(r, 0, 1) * 255.0f), ig = f2i(clampf(g, 0, 1) * 255.0f);
    int ib = f2i(clampf(b, 0, 1) * 255.0f), ia = f2i(clampf(a, 0, 1) * 255.0f);
    return (DWORD)ia << 24 | (DWORD)ir << 16 | (DWORD)ig << 8 | (DWORD)ib;
}
#endif
