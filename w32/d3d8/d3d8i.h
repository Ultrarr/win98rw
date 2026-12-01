/* D3D8.DLL for win98rw: Direct3D 8 on the common D3D8/9 core
 * (w32/d3dc). Internal declarations of the front end.
 * See docs/directx/d3d8.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3D8I_H
#define D3D8I_H
#define COBJMACROS
#include "../d3dc/d3dc.h"
#include <d3d8.h>

struct dev8;

/* private data of a resource (SetPrivateData) */
struct priv {
    GUID g;
    DWORD size, flags;
    struct priv *next;
    BYTE data[];
};
HRESULT priv_set(struct priv **l, REFGUID g, const void *data, DWORD size, DWORD flags);
HRESULT priv_get(struct priv **l, REFGUID g, void *data, DWORD *size);
HRESULT priv_free(struct priv **l, REFGUID g);
void priv_clear(struct priv **l);

/* every resource object starts like this; the core finds its dc_res */
struct obj8 {
    const void *vtbl;
    LONG ref;                   /* public references: while > 0 it holds the device */
    LONG binds;                 /* the device's own (state, render target) */
    struct dev8 *dev;
    struct dc_res r;
    struct priv *priv;
    void (*destroy)(struct obj8 *o);
};
ULONG obj_addref(struct obj8 *o);
ULONG obj_release(struct obj8 *o);
void obj_bind(struct obj8 *o);
void obj_unbind(struct obj8 *o);

struct surf8 {
    struct obj8 o;
    struct obj8 *container;     /* a texture's level: references go to it */
    int implicit;               /* the device's back buffer or depth buffer */
    int level;
};

struct tex8 {
    struct obj8 o;
    struct surf8 **levels;
};

struct buf8 {                   /* vertex and index buffers */
    struct obj8 o;
};

struct swap8 {
    IDirect3DSwapChain8 iface;
    LONG ref;
    struct dev8 *dev;
    struct surf8 *back;
    D3DPRESENT_PARAMETERS pp;
};

struct vs8 {                    /* a vertex shader handle */
    struct dc_vs *vs;           /* the shader, or NULL for fixed function with a declaration */
    struct dc_decl *decl;
    DWORD *tokens;              /* the declaration as given */
    DWORD ntokens;
};

struct d3d8 {
    IDirect3D8 iface;
    LONG ref;
};

struct dev8 {
    IDirect3DDevice8 iface;
    LONG ref;
    struct d3d8 *d3d;
    struct dc_dev dc;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DPRESENT_PARAMETERS pp;
    struct surf8 *back, *depth;  /* implicit */
    struct surf8 *rt, *ds;       /* current (references) */
    struct vs8 *vs;              /* handles: index = handle >> 1 */
    DWORD nvs;
    DWORD cur_vs;
    DWORD cur_ps;
    PALETTEENTRY (*pal)[256];
    DWORD npal;
    D3DCLIPSTATUS8 clipstatus;
    DWORD cursor[32 * 32];
    int cursor_w, cursor_h, cursor_hx, cursor_hy, cursor_x, cursor_y, cursor_on, cursor_set;
    float psc[8][4];
};

extern const IDirect3D8Vtbl d3d8_vt;
extern const IDirect3DDevice8Vtbl dev8_vt;
extern const IDirect3DSurface8Vtbl surf8_vt;
extern const IDirect3DTexture8Vtbl tex8_vt;
extern const IDirect3DVertexBuffer8Vtbl vb8_vt;
extern const IDirect3DIndexBuffer8Vtbl ib8_vt;
extern const IDirect3DSwapChain8Vtbl swap8_vt;
extern const struct dc_ops ops8;

HRESULT dev8_create(struct d3d8 *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice8 **out);
int caps8(D3DCAPS8 *c);
HRESULT pp_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p);

/* res8.c */
struct surf8 *surf8_new(struct dev8 *d, be_surf *s, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool, int implicit);
HRESULT surf8_create(struct dev8 *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool,
                     IDirect3DSurface8 **out);
HRESULT tex8_create(struct dev8 *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                    IDirect3DTexture8 **out);
HRESULT buf8_create(struct dev8 *d, int index, UINT len, DWORD usage, DWORD fvf_or_fmt, D3DPOOL pool, void **out);
HRESULT swap8_create(struct dev8 *d, D3DPRESENT_PARAMETERS *pp, IDirect3DSwapChain8 **out);
int depth_ok(DWORD fmt);
static inline struct surf8 *surf8_from(IDirect3DSurface8 *i) { return (struct surf8 *)i; }

#define D3DERR_NOTFOUND_ MAKE_D3DHRESULT(2150)
#endif
