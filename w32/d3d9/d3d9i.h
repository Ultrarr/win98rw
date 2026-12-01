/* D3D9.DLL for win98rw: Direct3D 9 on the common D3D8/9 core
 * (w32/d3dc). Internal declarations of the front end.
 * See docs/directx/d3d8.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3D9I_H
#define D3D9I_H
#define COBJMACROS
#include "../d3dc/d3dc.h"
#include <d3d9.h>

struct dev9;

/* every resource object starts like this; the core finds its dc_res */
struct obj9 {
    const void *vtbl;
    LONG ref;                   /* public references: while > 0 it holds the device */
    LONG binds;                 /* the device's own (state, render target, swap chain) */
    struct dev9 *dev;
    struct dc_res r;
    struct priv *priv;
    void (*destroy)(struct obj9 *o);
};
ULONG obj9_addref(struct obj9 *o);
ULONG obj9_release(struct obj9 *o);
void obj9_bind(struct obj9 *o);
void obj9_unbind(struct obj9 *o);

struct surf9 {
    struct obj9 o;
    struct obj9 *container;     /* a texture's level: references go to it */
    struct swap9 *swap;         /* a back buffer: its swap chain is the container */
    int implicit;               /* the device's back buffer or depth buffer */
    int level;
    HDC dc;                     /* GetDC */
};

struct tex9 {
    struct obj9 o;
    struct surf9 **levels;
    DWORD shown;                /* levels the program sees (1 with AUTOGENMIPMAP) */
    D3DTEXTUREFILTERTYPE autogen;
};

struct buf9 {                   /* vertex and index buffers */
    struct obj9 o;
};

struct swap9 {
    IDirect3DSwapChain9 iface;
    LONG ref;
    struct dev9 *dev;
    struct surf9 *back;
    D3DPRESENT_PARAMETERS pp;
    int implicit;               /* the device's own: lives as long as the device */
};

struct decl9 {                  /* freed by the core with its dc_decl */
    IDirect3DVertexDeclaration9 iface;
    LONG ref;
    struct dev9 *dev;
    struct dc_decl *d;
    UINT n;                     /* elements, without the end */
    D3DVERTEXELEMENT9 e[DECL_MAX + 1];
};

struct vsh9 {                   /* freed by the core with its dc_vs */
    IDirect3DVertexShader9 iface;
    LONG ref;
    struct dev9 *dev;
    struct dc_vs *vs;
};

struct sb9 {
    IDirect3DStateBlock9 iface;
    LONG ref;
    struct dev9 *dev;
    struct dc_block *b;
};

struct query9 {
    IDirect3DQuery9 iface;
    LONG ref;
    struct dev9 *dev;
    D3DQUERYTYPE type;
    int issued;
};

struct d3d9 {
    IDirect3D9 iface;
    LONG ref;
};

struct dev9 {
    IDirect3DDevice9 iface;
    LONG ref;
    struct d3d9 *d3d;
    struct dc_dev dc;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DPRESENT_PARAMETERS pp;
    struct swap9 *swap;          /* the implicit swap chain */
    struct surf9 *back, *depth;  /* implicit */
    struct surf9 *rt, *ds;       /* current (bound) */
    PALETTEENTRY (*pal)[256];
    DWORD npal;
    D3DCLIPSTATUS9 clipstatus;
    DWORD cursor[32 * 32];
    int cursor_w, cursor_h, cursor_hx, cursor_hy, cursor_x, cursor_y, cursor_on, cursor_set;
    float psf[224][4];
    int psi[16][4];
    BOOL psb[16];
    float npatch;
    int swvp;
};

extern const IDirect3D9Vtbl d3d9_vt;
extern const IDirect3DDevice9Vtbl dev9_vt;
extern const IDirect3DSurface9Vtbl surf9_vt;
extern const IDirect3DTexture9Vtbl tex9_vt;
extern const IDirect3DVertexBuffer9Vtbl vb9_vt;
extern const IDirect3DIndexBuffer9Vtbl ib9_vt;
extern const IDirect3DSwapChain9Vtbl swap9_vt;
extern const struct dc_ops ops9;

HRESULT dev9_create(struct d3d9 *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out);
int caps9(D3DCAPS9 *c);
HRESULT pp9_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p);
int depth9_ok(DWORD fmt);
HRESULT hr9_(const char *f, HRESULT h);
#define hr9(h) hr9_(__func__, h)

/* res9.c */
struct surf9 *surf9_new(struct dev9 *d, be_surf *s, DWORD w, DWORD h, DWORD fmt, DWORD usage, DWORD pool, int implicit);
HRESULT surf9_create(struct dev9 *d, DWORD w, DWORD h, DWORD fmt, int kind, DWORD usage, DWORD pool,
                     IDirect3DSurface9 **out);
HRESULT tex9_create(struct dev9 *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                    IDirect3DTexture9 **out);
void tex9_autogen(struct tex9 *t);
HRESULT buf9_create(struct dev9 *d, int index, UINT len, DWORD usage, DWORD fvf_or_fmt, D3DPOOL pool, void **out);
HRESULT swap9_create(struct dev9 *d, D3DPRESENT_PARAMETERS *pp, int implicit, struct swap9 **out);
static inline struct surf9 *surf9_from(IDirect3DSurface9 *i) { return (struct surf9 *)i; }

/* obj9.c: declarations, shaders, state blocks, queries */
HRESULT decl9_create(struct dev9 *d, const D3DVERTEXELEMENT9 *e, IDirect3DVertexDeclaration9 **out);
HRESULT vsh9_create(struct dev9 *d, const DWORD *code, IDirect3DVertexShader9 **out);
HRESULT sb9_create(struct dev9 *d, struct dc_block *b, IDirect3DStateBlock9 **out);
HRESULT query9_create(struct dev9 *d, D3DQUERYTYPE t, IDirect3DQuery9 **out);
IDirect3DVertexDeclaration9 *decl9_of(struct dc_decl *x);    /* with a reference, or NULL */
IDirect3DVertexShader9 *vsh9_of(struct dc_vs *x);
struct dc_decl *decl9_core(IDirect3DVertexDeclaration9 *i);
struct dc_vs *vsh9_core(IDirect3DVertexShader9 *i);
#endif
