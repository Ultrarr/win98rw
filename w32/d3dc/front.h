/* What the front ends of D3D8.DLL and D3D9.DLL have in common: the
 * objects behind the COM interfaces. The DLL build sets D3D_VER. Both
 * front ends include their SDK header first, so front.h, adapter.h, resource.h
 * and device.h are compiled in each DLL with the types of its version.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_FRONT_H
#define D3DC_FRONT_H

/* DX(IDirect3DDevice) is IDirect3DDevice8 or IDirect3DDevice9 */
#define DX_JOIN(a, b) a##b
#define DX_PASTE(a, b) DX_JOIN(a, b)
#define DX(name) DX_PASTE(name, D3D_VER)
#define DX_VTBL(name) DX_PASTE(DX(name), Vtbl)

typedef DX(IDirect3D) D3DIface;
typedef DX(IDirect3DDevice) DeviceIface;
typedef DX(IDirect3DSurface) SurfaceIface;
typedef DX(IDirect3DTexture) TextureIface;
typedef DX(IDirect3DCubeTexture) CubeIface;
typedef DX(IDirect3DVolumeTexture) VolumeTextureIface;
typedef DX(IDirect3DVolume) VolumeIface;
typedef DX(IDirect3DVertexBuffer) VertexBufferIface;
typedef DX(IDirect3DIndexBuffer) IndexBufferIface;
typedef DX(IDirect3DSwapChain) SwapChainIface;

struct d3d {
    D3DIface iface;
    LONG ref;
};

/* Every object of a device starts like this. Its public references hold
 * the device, as GetDevice's does. */
struct child {
    const void *vtbl;
    LONG ref;
    struct dev *dev;
};

/* a resource; the core finds its dc_res */
struct obj {
    struct child c;
    LONG binds;                 /* the device's own references (state, render target, swap chain) */
    struct dc_res r;
    struct priv *priv;
    void (*destroy)(struct obj *o);
};

struct surf {
    struct obj o;
    struct obj *container;      /* a texture's level: references go to it */
    struct swap *swap;          /* D3D9, a back buffer: its swap chain, what GetContainer gives */
    int implicit;               /* the device's back buffer or depth buffer */
#if D3D_VER == 8
    int lockable_target;        /* explicit render target, independent of Usage */
#endif
    int level;
    HDC dc;                     /* D3D9 GetDC */
};

struct tex {
    struct obj o;
    DWORD shown;                /* levels the program sees (1 with AUTOGENMIPMAP) */
    DWORD autogen;              /* D3D9: the filter (D3DTEXTUREFILTERTYPE) */
    DWORD faces;                /* 1, or 6 of a cube map */
    struct surf levels[];       /* owned by the texture; of a cube map all levels of a face, then the next face */
};

/* A level of a volume texture. The device cannot draw with one, so they
 * are plain memory (D3DPOOL_SCRATCH). */
struct vol {
    struct obj o;
    struct obj *container;
    DWORD depth;
};

struct voltex {                 /* begins like struct tex */
    struct obj o;
    DWORD shown, autogen;
    struct vol levels[];
};

struct swap {
    struct child c;
    struct surf *back;
    D3DPRESENT_PARAMETERS pp;
    int implicit;               /* D3D9, the device's own: lives as long as the device */
};

/* what the program finds in its parameters afterwards: Direct3D 8 does not
 * tell the size that it took from the window */
static inline void pp_written(D3DPRESENT_PARAMETERS *pp, const D3DPRESENT_PARAMETERS *np)
{
    UINT w = pp->BackBufferWidth, h = pp->BackBufferHeight;
    *pp = *np;
    if (D3D_VER == 8) {
        pp->BackBufferWidth = w;
        pp->BackBufferHeight = h;
    }
}

struct dev {
    DeviceIface iface;
    LONG ref;
    struct d3d *d3d;
    struct dc_dev dc;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DPRESENT_PARAMETERS pp;
    struct surf *back[3], *depth;  /* implicit */
    struct surf *rt, *ds;       /* current (bound) */
    DX(D3DCLIPSTATUS) clipstatus;
    LONG defaults;              /* objects in D3DPOOL_DEFAULT: Reset fails while there are any */
    int lost;                   /* a Reset failed: nothing but another one helps */
#if D3D_VER == 8
    struct shader *shaders;     /* vertex shader handles: index = handle >> 1 */
    DWORD nshaders;
    float psc[8][4];
#else
    struct swap *swap;          /* the implicit swap chain */
    float psf[224][4];
    int psi[16][4];
    BOOL psb[16];
    float npatch;
    int swvp;
#endif
};

static inline struct surf *surf_from(SurfaceIface *i) { return (struct surf *)i; }

extern const DX_VTBL(IDirect3D) d3d_vt;
extern const DX_VTBL(IDirect3DDevice) dev_vt;
extern const DX_VTBL(IDirect3DSurface) surf_vt;
extern const DX_VTBL(IDirect3DTexture) tex_vt;
extern const DX_VTBL(IDirect3DCubeTexture) cube_vt;
extern const DX_VTBL(IDirect3DVolumeTexture) voltex_vt;
extern const DX_VTBL(IDirect3DVolume) vol_vt;
extern const DX_VTBL(IDirect3DVertexBuffer) vb_vt;
extern const DX_VTBL(IDirect3DIndexBuffer) ib_vt;
extern const DX_VTBL(IDirect3DSwapChain) swap_vt;

/* adapter.h */
int get_caps(DX(D3DCAPS) *c);
int depth_ok(DWORD fmt);
int cubes_drawn(void);         /* the device has cube maps: the software one */
int mode_exists(const D3DPRESENT_PARAMETERS *pp);
HRESULT pp_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p);

/* device.h */
HRESULT dev_create(struct d3d *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, DeviceIface **out);
HRESULT display_mode(struct dev *d, const D3DPRESENT_PARAMETERS *pp, D3DDISPLAYMODE *m);
HRESULT raster_status(struct dev *d, D3DRASTER_STATUS *s);

/* resource.h */
void child_init(struct child *c, const void *vtbl, struct dev *d);
ULONG WINAPI child_AddRef(void *This);
ULONG child_release(struct child *c, void (*gone)(struct child *c));
HRESULT WINAPI child_GetDevice(void *This, DeviceIface **out);
ULONG WINAPI obj_Release(void *This);
void obj_bind(void *o);
void obj_unbind(void *o);
struct surf *surf_new(struct dev *d, int implicit);
void surf_set(struct surf *s, be_surf *bs, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool);
HRESULT surf_create(struct dev *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool, SurfaceIface **out);
HRESULT tex_create(struct dev *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                   TextureIface **out);
HRESULT cube_create(struct dev *d, UINT edge, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, CubeIface **out);
HRESULT voltex_create(struct dev *d, UINT w, UINT h, UINT depth, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                      VolumeTextureIface **out);
/* UpdateTexture: the levels that both have; least: how many of the source are enough */
HRESULT tex_update(struct tex *s, struct tex *t, DWORD least);
HRESULT buf_create(struct dev *d, int index, UINT len, DWORD usage, DWORD fvf_or_fmt, D3DPOOL pool, void **out);
HRESULT swap_create(struct dev *d, D3DPRESENT_PARAMETERS *pp, int implicit, struct swap **out);

#endif
