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
 *     | DrawPrimitives2 (rast/) or execute-buffer callbacks (legacy.c)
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
extern W98RW_DDSURFACEPALETTE dd_palette;
extern W98RW_DDSURFACELOST dd_lost;
extern W98RW_DDSURFACEMANAGED dd_managed;

/* CPU features (main.c) */
extern int cpu_mmx, cpu_level;          /* level: 4 = 486, 5 = Pentium, 6 = P6 class */

/* ---------------------------------------------------------------- math */

#define LIGHT_RANGE_MAX 1.8446742e19f  /* D3DLIGHT_RANGE_MAX (sqrt(FLT_MAX)) as a constant */

static inline float fabsf_(float f) { return __builtin_fabsf(f); }
static inline float sqrtf_(float f) { float r; __asm__("fsqrt" : "=t"(r) : "0"(f)); return r; }
/* round to nearest (the FPU's mode), no control word changes */
static inline int f2i(float f) { int i; __asm__("fistpl %0" : "=m"(i) : "t"(f) : "st"); return i; }
float powf_(float x, float y);          /* x > 0 */
float expf_(float x);
int ifloor(float f);
void mat_mul(D3DMATRIX *d, const D3DMATRIX *a, const D3DMATRIX *b);   /* d = a * b (d may be a or b) */
void mat_identity(D3DMATRIX *m);
int mat_invert3(float out[3][3], const D3DMATRIX *m);                 /* inverse transpose of the 3x3 part */
int mat_invert4(D3DMATRIX *out, const D3DMATRIX *m);                  /* 0 if singular */
static inline float clampf(float f, float lo, float hi) { return f < lo ? lo : f > hi ? hi : f; }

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
};
extern struct d3d_driver sw_rgb, sw_mmx, sw_ramp;
void sw_init(void);                     /* rast/sw.c: before the first use */
const struct d3d_driver *drv_find(REFCLSID guid, int ver);  /* NULL: no such device */

/* the render states the core and the drivers keep (D3DRENDERSTATE_* < this) */
#define RS_MAX 256
#define TSS_MAX 32                      /* per stage (D3DTSS_* < this) */
#define STAGES 8

/* texture surface handles (texture.c): one number per surface, also used
 * as the D3DTEXTUREHANDLE of the old interfaces */
DWORD tex_handle(LPDDRAWI_DDRAWSURFACE_LCL lcl);
LPDDRAWI_DDRAWSURFACE_LCL tex_lcl(DWORD handle);
HRESULT tex_notify(LPDDRAWI_DDRAWSURFACE_LCL lcl);
HRESULT tex_swap_handles(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b);
void tex_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl);

/* ------------------------------------------------------------- objects */

struct device;
const struct d3d_driver *legacy_driver(void);
void tri_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD n, DWORD v[3]);
void line_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD n, DWORD v[2]);
HRESULT legacy_create(struct device *d);
void legacy_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL s);
void legacy_destroy(struct device *d);
HRESULT legacy_scene(struct device *d, DWORD flag);
HRESULT legacy_draw(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np, DWORD nv);
HRESULT legacy_clear(struct device *d, RECT *r, DWORD flags, DWORD color, float z);
HRESULT legacy_formats(struct device *d, LPD3DENUMPIXELFORMATSCALLBACK cb,
                       LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx);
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
    int v2;                             /* the last one was a D3DVIEWPORT2 */
    D3DVIEWPORT v1;
    D3DVIEWPORT2 vp2;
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
    int processed;                      /* holds D3DFVF_XYZRHW vertices made by ProcessVertices */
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

/* ----------------------------------------------------------- the device */

struct light7 {
    D3DLIGHT7 l;
    int enabled, set;
};

struct stateblock {
    DWORD handle;
    DWORD rs_mask[RS_MAX / 32];
    DWORD rs[RS_MAX];
    DWORD tss_mask[STAGES];
    DWORD tss[STAGES][TSS_MAX];
    int has_mat, has_vp, ntrans;
    D3DMATERIAL7 mat;
    D3DVIEWPORT7 vp;
    DWORD trans_mask;                   /* bit n: transform state n */
    D3DMATRIX trans[24];                /* by D3DTRANSFORMSTATETYPE (TEXTURE7 is 23) */
    struct stateblock *next;
};

/* vertex source: one pointer and stride per element (strided and plain
 * vertices both end up here) */
struct vsrc {
    DWORD fvf;
    const BYTE *pos, *normal, *diffuse, *specular, *tex[8];
    DWORD pos_s, normal_s, diffuse_s, specular_s, tex_s[8];
    int tex_dim[8];
    int ntex;
};

/* our transformed vertex, the D3DFVF_TLVERTEX layout with two coordinate
 * sets: what the geometry pipeline hands the driver */
struct tlv {
    float x, y, z, rhw;
    DWORD diffuse, specular;
    float u0, v0, u1, v1;
};
#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX2)

struct device {
    IDirect3DDevice i1;
    IDirect3DDevice2 i2;
    IDirect3DDevice3 i3;
    IDirect3DDevice7 i7;
    LONG ref;
    int ver;                            /* 1, 2, 3 or 7 */
    struct d3d *d3d;
    IUnknown *d3d_iface;                /* the Direct3D interface we hold */
    const struct d3d_driver *drv;
    struct legacy_context *legacy;
    ULONG_PTR ctx;                      /* the driver's context */
    IUnknown *target;                   /* render target, the interface we hold */
    IUnknown *asked;                    /* a target SetRenderTarget refused: held, and what GetRenderTarget answers */
    LPDDRAWI_DDRAWSURFACE_LCL rt, zb;
    IUnknown *zbuf;                     /* its attached z-buffer (no reference) */
    int in_scene;
    struct device *next;

    /* state as the program set it */
    DWORD rs[RS_MAX];
    DWORD tss[STAGES][TSS_MAX];
    IUnknown *tex[STAGES];              /* SetTexture (a reference) */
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
    BYTE *cmd;
    DWORD cmd_len, cmd_max, last_cmd;     /* last_cmd: offset of the last command */
    DDRAWI_DDRAWSURFACE_LCL cmd_lcl;    /* the command buffer as the DDK passes it */
    DDRAWI_DDRAWSURFACE_GBL cmd_gbl;
    int dirty;                          /* DIRTY_* */
    float winfo[2];                     /* the W range the driver has (D3DDP2OP_WINFO) */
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
    float guard;                        /* guard band in clip space units */
    int nactive;                        /* enabled lights, in camera space: */
    struct alight {
        int type;
        float pos[3], dir[3];           /* dir: towards the light (directional), spot axis */
        float diffuse[3], specular[3], ambient[3];
        float range2, att0, att1, att2;
        float cos_theta, cos_phi, falloff;
    } *alights;
    struct tlv *tl;                     /* transformed vertices */
    WORD *clipc;                        /* their clip codes (geom.c: C_*) */
    DWORD tl_max;
    WORD *idx;
    DWORD idx_max;
};

#define DIRTY_XFORM 1
#define DIRTY_LIGHTS 2
#define DIRTY_VP 4
#define DIRTY_MAT 8

struct device *dev_from(void *iface);
HRESULT dev_create(struct d3d *d3d, int ver, IUnknown *d3d_iface, REFCLSID guid, IUnknown *surf, void **out);
void dev_set_rs(struct device *d, DWORD rs, DWORD v);
void dev_set_tss(struct device *d, DWORD stage, DWORD t, DWORD v);
HRESULT dev_set_texture(struct device *d, DWORD stage, IUnknown *tex);
void dev_lights_from_viewport(struct device *d);
HRESULT dev_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
void dev_set_viewport7(struct device *d, const D3DVIEWPORT7 *vp);
void dev_viewport_changed(struct device *d, struct viewport *v);

/* pipe.c: state to the driver and drawing */
void pipe_init(struct device *d);
void pipe_free(struct device *d);
void pipe_rs(struct device *d, DWORD rs, DWORD v);          /* queue a render state for the driver */
void pipe_tss(struct device *d, DWORD stage, DWORD t, DWORD v);
HRESULT pipe_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
void pipe_cmd(struct device *d, BYTE op, WORD count, const void *data, DWORD len);
HRESULT pipe_flush(struct device *d, const void *verts, DWORD fvf, DWORD nverts);
HRESULT pipe_draw(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *src, DWORD nv,
                  const WORD *idx, DWORD ni, DWORD flags);
/* draw from d->tl / d->clipc as geom_process left them */
HRESULT pipe_draw_processed(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni);
int pipe_tl_reserve(struct device *d, DWORD n);
void dev_set_lightstate(struct device *d, DWORD s, DWORD v);
D3DMATRIX *dev_matrix(struct device *d, DWORD h);
int vsrc_from_fvf(struct vsrc *s, DWORD fvf, const void *v, DWORD stride);
int vsrc_from_strided(struct vsrc *s, DWORD fvf, const D3DDRAWPRIMITIVESTRIDEDDATA *sd);
DWORD fvf_size(DWORD fvf);
DWORD fvf_of_vt(D3DVERTEXTYPE vt);

/* geom.c */
void geom_update(struct device *d);
/* transform (and light) n vertices into d->tl from first; returns the AND
 * of the clip codes (non-zero: all outside one plane) */
DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes,
                   int light);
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

/* d3d.c */
void caps_to_old(const struct d3d_driver *drv, D3DDEVICEDESC *d, DWORD size);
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
