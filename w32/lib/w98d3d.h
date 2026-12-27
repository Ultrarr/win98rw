/* The private interface between DDRAW.DLL and D3DIM.DLL (win98rw).
 *
 * Direct3D (docs/directx/d3d.md) lives in its own DLL, loaded by DDRAW.DLL
 * the first time a program asks a DirectDraw object or a surface for a
 * Direct3D interface, so programs that only blit never load it.
 *
 *   DDRAW -> D3DIM: D3DIM.DLL exports W98RW_D3DHooks, which returns the
 *                   table below.
 *   D3DIM -> DDRAW: D3DIM resolves the W98RW_DDSurface* functions and
 *                   W98RW_DDDriver3D and W98RW_DDSoftwareHAL with GetProcAddress.
 *
 * Surfaces cross the boundary as the DDK's DDRAWI_DDRAWSURFACE_LCL, the
 * structure 3D drivers get, so the software rasterizer and hardware
 * drivers read the same thing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98D3D_H
#define W98D3D_H
#include <ddraw.h>
#include <ddrawi.h>

struct w98rw_d3dhooks {
    /* QueryInterface on a DirectDraw object for IID_IDirect3D, 2, 3 or 7.
     * dd is the interface the call came through (ddver 1, 2, 4 or 7);
     * *slot is the object's Direct3D pointer, kept by DDRAW for D3DIM */
    HRESULT (*ddraw_qi)(IUnknown *dd, int ddver, void **slot, REFIID riid, void **out);
    /* QueryInterface on a surface for a texture or device interface:
     * surf is the interface the call came through, *slot the surface's
     * Direct3D pointer */
    HRESULT (*surface_qi)(IUnknown *surf, void **slot, REFIID riid, void **out);
    /* a surface goes away (its memory is freed after this) */
    void (*surface_gone)(void *slot, LPDDRAWI_DDRAWSURFACE_LCL lcl);
    /* a DirectDraw object goes away before its Direct3D object */
    void (*ddraw_gone)(void *slot);
    /* DirectDraw is about to read, write, flip or lose a surface, or any
     * of them (NULL): draw calls that wait in D3DIM go to the driver first */
    void (*surface_use)(LPDDRAWI_DDRAWSURFACE_LCL lcl);
    /* a flip has exchanged the memory of two surfaces */
    void (*flipped)(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b);
};
typedef const struct w98rw_d3dhooks *(WINAPI *W98RW_D3DHOOKS)(void);

/* DDRAW.DLL exports, for D3DIM */
typedef const DDHALINFO *(WINAPI *W98RW_DDDRIVER3D)(LPDDRAWI_DIRECTDRAW_GBL *);
typedef BOOL (WINAPI *W98RW_DDSOFTWAREHAL)(void);  /* advertise the RGB device as a HAL */
typedef LPDDRAWI_DDRAWSURFACE_LCL (WINAPI *W98RW_DDSURFACELCL)(void *iface);   /* NULL if not a surface */
/* changes whenever the surface's pixels may have changed (Unlock, Blt to
 * it, ReleaseDC, a new palette or palette entries) */
typedef DWORD (WINAPI *W98RW_DDSURFACESTAMP)(LPDDRAWI_DDRAWSURFACE_LCL lcl);
/* Counters. surfaces moves when a surface is lost, restored, gone or moved
 * to other memory (a flip too), a palette or its entries, a colour key, a
 * mipmap chain or a texture's priority or level of detail is set: while it
 * stands still, what was read of the surfaces themselves holds. A flip and a
 * new place of a buffer that is no texture move only this one; the others
 * move moved too. textures moves with moved and with the stamps of textures:
 * while it stands still, what was read of their pixels holds. Direct3D raises
 * ours, with DirectDraw locked, while it works on its own copies of
 * textures: they do not count in textures. */
struct w98rw_ddchanges { DWORD textures, surfaces, moved, ours; };
typedef struct w98rw_ddchanges *(WINAPI *W98RW_DDSURFACECHANGES)(void);
/* the entries of the palette attached to a surface, NULL without one */
typedef const PALETTEENTRY *(WINAPI *W98RW_DDSURFACEPALETTE)(LPDDRAWI_DDRAWSURFACE_LCL lcl);
/* the surface is gone or lost (mode change) */
typedef BOOL (WINAPI *W98RW_DDSURFACELOST)(LPDDRAWI_DDRAWSURFACE_LCL lcl);
/* a managed texture (DDSCAPS2_TEXTUREMANAGE or D3DTEXTUREMANAGE): its
 * priority and level of detail (SetPriority, SetLOD); FALSE if not managed */
typedef BOOL (WINAPI *W98RW_DDSURFACEMANAGED)(LPDDRAWI_DDRAWSURFACE_LCL lcl, DWORD *priority, DWORD *lod);
#endif
