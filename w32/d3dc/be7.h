/* The back end of D3D8/D3D9 between its files: DirectX 7 as they use it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_BE7_H
#define D3DC_BE7_H
#define COBJMACROS
#include "d3dc.h"
#ifdef BE7_GUIDS
#include <initguid.h>
#endif
#include <ddraw.h>
#include <d3d.h>

struct be {
    IDirectDraw7 *dd;
    IDirect3D7 *d3d;
    IDirect3DDevice7 *dev;
    IDirectDrawSurface7 *front, *back, *zbuf;
    IDirectDrawSurface7 *queue[3];      /* windowed: further buffers and last presented image */
    IDirectDrawSurface7 *page;          /* the chain's back buffer when back is ours, in another 16-bit format */
    int page_sys;                       /* page is not on the card: a flip copies it */
    IDirectDrawClipper *clip;
    IDirectDrawSurface7 *rt, *rt_z;     /* the current target and the depth buffer we attached to it */
    struct be_params p;
    int mode_set;
    HWND hook;                         /* fullscreen focus window until the next windowed Reset */
};

HRESULT map_hr(HRESULT hr);                         /* DirectDraw's results as those of Direct3D 8 and 9 */
const struct fmt_info *surf_fmt(IDirectDrawSurface7 *s, RECT *all);     /* and all of the surface */
#endif
