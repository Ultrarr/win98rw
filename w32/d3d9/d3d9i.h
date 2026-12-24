/* D3D9.DLL for win98rw: Direct3D 9 on the common D3D8/9 core
 * (w32/d3dc). Internal declarations of the front end.
 * See docs/directx/d3d8.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3D9I_H
#define D3D9I_H
#define COBJMACROS
#include "../d3dc/d3dc.h"
#include <d3d9.h>
#define D3D_VER 9
#include "../d3dc/front.h"

/* res9.c */
void tex_autogen(struct tex *t);

/* obj9.c: declarations, shaders, state blocks, queries */
HRESULT decl9_create(struct dev *d, const D3DVERTEXELEMENT9 *e, IDirect3DVertexDeclaration9 **out);
HRESULT vsh9_create(struct dev *d, const DWORD *code, IDirect3DVertexShader9 **out);
HRESULT sb9_create(struct dev *d, struct dc_block *b, IDirect3DStateBlock9 **out);
HRESULT query9_create(struct dev *d, D3DQUERYTYPE t, IDirect3DQuery9 **out);
IDirect3DVertexDeclaration9 *decl9_of(struct dc_decl *x);    /* with a reference, or NULL */
IDirect3DVertexShader9 *vsh9_of(struct dc_vs *x);
struct dc_decl *decl9_core(IDirect3DVertexDeclaration9 *i);
struct dc_vs *vsh9_core(IDirect3DVertexShader9 *i);
#endif
