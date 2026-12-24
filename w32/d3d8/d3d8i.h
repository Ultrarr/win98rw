/* D3D8.DLL for win98rw: Direct3D 8 on the common D3D8/9 core
 * (w32/d3dc). Internal declarations of the front end.
 * See docs/directx/d3d8.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3D8I_H
#define D3D8I_H
#define COBJMACROS
#include "../d3dc/d3dc.h"
#include <d3d8.h>
#define D3D_VER 8
#include "../d3dc/front.h"

struct shader {                 /* a vertex shader handle */
    struct dc_vs *vs;           /* the shader, or NULL for fixed function with a declaration */
    struct dc_decl *decl;
    DWORD *tokens;              /* the declaration as given */
    DWORD ntokens;
};

#endif
