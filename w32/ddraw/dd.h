/* DDRAW.DLL for win98rw: internal declarations.
 *
 * The front end (ddraw.c, surface.c and the files of surf.h, palette.c, clipper.c) implements the
 * COM interfaces programs see. Below it is one driver interface shaped like
 * the DDK's DirectDraw HAL (ddrawi.h). Chip drivers and hosted Windows 98
 * HALs receive DDHAL_*DATA packets. The HEL also accepts validated blits
 * directly, without a round trip through the callback structures.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DD_H
#define DD_H
#define COBJMACROS
#include <stddef.h>
#include "dxt.h"
#include "../lib/mini.h"
#include <ddraw.h>
#include <ddrawi.h>
#include "../lib/w98disp.h"
#include "../lib/w98d3d.h"
#include "../lib/framereport.h"

/* DDK structures that mingw-w64's ddrawi.h leaves out, as the DDK
 * documentation describes them */
#ifndef DDHAL_PLEASEALLOC_BLOCKSIZE
#define DDHAL_PLEASEALLOC_BLOCKSIZE 2   /* fpVidMem after CreateSurface: allocate dwBlockSizeX x dwBlockSizeY */
#endif
#ifndef DDHAL_MISCCB32_UPDATENONLOCALHEAP
#define DDHAL_MISCCB32_GETAVAILDRIVERMEMORY 0x00000001
#define DDHAL_MISCCB32_UPDATENONLOCALHEAP 0x00000002
#define DDHAL_MISCCB32_GETHEAPALIGNMENT 0x00000004
typedef struct _DDHAL_UPDATENONLOCALHEAPDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD dwHeap;
    FLATPTR fpGARTLin;
    FLATPTR fpGARTDev;
    ULONG_PTR ulPolicyMaxBytes;     /* dwReserved in the Windows 98 DDK */
    HRESULT ddRVal;
    LPDDHAL_UPDATENONLOCALHEAP UpdateNonLocalHeap;
} DDHAL_UPDATENONLOCALHEAPDATA;
typedef struct _DDHAL_GETAVAILDRIVERMEMORYDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DDSCAPS DDSCaps;
    DWORD dwTotal, dwFree;
    HRESULT ddRVal;
    LPDDHAL_GETAVAILDRIVERMEMORY GetAvailDriverMemory;
} DDHAL_GETAVAILDRIVERMEMORYDATA;
#endif
#ifndef DDWAITVB_I_TESTVB
#define DDWAITVB_I_TESTVB 0x80000006
#define DDUNSUPPORTEDMODE ((DWORD)-1)
typedef struct _DDHAL_WAITFORVERTICALBLANKDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD dwFlags;
    DWORD bIsInVB;
    ULONG_PTR hEvent;
    HRESULT ddRVal;
    LPDDHAL_WAITFORVERTICALBLANK WaitForVerticalBlank;
} DDHAL_WAITFORVERTICALBLANKDATA;
typedef struct _DDHAL_GETSCANLINEDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD dwScanLine;
    HRESULT ddRVal;
    LPDDHAL_GETSCANLINE GetScanLine;
} DDHAL_GETSCANLINEDATA;
typedef struct _DDHAL_GETBLTSTATUSDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    DWORD dwFlags;
    HRESULT ddRVal;
    LPDDHALSURFCB_GETBLTSTATUS GetBltStatus;
} DDHAL_GETBLTSTATUSDATA;
typedef struct _DDHAL_GETFLIPSTATUSDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    DWORD dwFlags;
    HRESULT ddRVal;
    LPDDHALSURFCB_GETFLIPSTATUS GetFlipStatus;
} DDHAL_GETFLIPSTATUSDATA;
typedef struct _DDHAL_SETOVERLAYPOSITIONDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSrcSurface;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDDestSurface;
    LONG lXPos, lYPos;
    HRESULT ddRVal;
    LPDDHALSURFCB_SETOVERLAYPOSITION SetOverlayPosition;
} DDHAL_SETOVERLAYPOSITIONDATA;
#endif

#define TRACE(...) do { if (dd_trace) dbgout("ddraw: " __VA_ARGS__); } while (0)
extern int dd_trace;
extern int dd_detaching;               /* DLL_PROCESS_DETACH: the program's windows get no sent messages */

/* ------------------------------------------------------------- driver */

/* SetMode's mode index for "give the display back to GDI" (our choice: the
 * DDK has no such index; Windows 98 sets the desktop's mode again) */
#define HEL_MODE_DESKTOP 0xFFFFFFFFu

struct dd_driver {
    const char *name;
    DDCORECAPS caps;
    DDHAL_DDCALLBACKS cb;
    DDHAL_DDSURFACECALLBACKS surf;
    DDHAL_DDPALETTECALLBACKS pal;
    const DWORD *fourcc;            /* the FourCC formats its overlays take */
    DWORD nfourcc;
};
extern struct dd_driver hel, chip;
/* the driver the front end calls: a chip driver's table (DX-5) or a hosted
 * Windows 98 HAL's (DX-10), &hel when there is none. A chip driver fills
 * in what its hardware does and leaves the rest to the HEL's callbacks. */
extern struct dd_driver *ddrv;
extern DWORD dd_creation;               /* shared DDCREATE_* selection, zero for both */
void dd_no_hardware(void);              /* the HEL alone where the installed driver has no HAL */
extern DDHALMODEINFO dd_mode;           /* mode reported to the current session */
extern DDRAWI_DIRECTDRAW_GBL dd_gbl;    /* the display device: modes, vmiData */
extern struct w98rw_disp disp;          /* the mode on the screen */
extern DWORD mode_gen;                  /* counts mode changes (lost surfaces) */
extern int disp_owned;                  /* we set the mode (GDI steps aside) */
int hel_desktop_kept(void);             /* exclusive in the desktop's own mode, GDI drawing there too */
void hel_pointer(const RECT *r);        /* GDI's software pointer goes off r of the screen (NULL: all) ... */
void hel_pointer_back(void);            /* ... and may come back */
extern int driver_desktop;              /* hosted desktop even on a temporary VBE mode */

int hel_init(int emulate);
BOOL dd_screen_gamma(BOOL set, DDGAMMARAMP *ramp);
BOOL dd_primary_gamma(void);
#define MAX_HEAPS 4                     /* of a display driver, in local memory */
void hel_use_heaps(const VIDMEM *v, int n);
void hel_follow_primary(void);
void hel_window_onto(FLATPTR primary);
int hel_windowed(void);
void hel_publish_heaps(void);           /* dd_gbl's heap list: the local ones, then the nonlocal one */
int hel_nonlocal_index(void);           /* the nonlocal heap's place in that list, -1: none */

/* agp.c: the nonlocal (AGP) heap a driver describes, reserved through the GART */
int agp_setup(const VIDMEM *templ);
void agp_release(void);
int agp_active(void);
const VIDMEM *agp_heap(void);
LPVMEMHEAP agp_vmemheap(void);
int agp_owns(const VIDMEM *v);
int agp_contains(FLATPTR p);
FLATPTR agp_device_address(FLATPTR p);
FLATPTR agp_alloc(DWORD bytes, DWORD align);
void agp_free(FLATPTR p);
DWORD agp_total(void);
DWORD agp_free_bytes(void);
int native_init(void);                  /* native.c: the display driver's own HAL, if any */
const char *native_dll(void);           /* the DLL of that HAL, NULL without one */
int native_active(void);                /* the driver's heap is on screen */
int native_connected(void);             /* the display driver has a HAL, usable in this mode or not */
int native_overlays(void);              /* driver owns overlay storage and callbacks */
void native_resume(void);
void hal_init(void);                    /* hal.c: the chip driver, if GDI32 has an accelerator */
const char *hal_name(void);             /* its chip, NULL without one */
extern DWORD hal_blts, hal_fills;       /* what the chip did */
void dd_sync(void);                     /* before the CPU touches video memory: the blitter is done */
void hel_vblank(int end);               /* wait for the start (end: the end) of vertical blank */
int hel_in_vblank(void);
int hel_flip_may(int wait);               /* a new vsync flip may go ahead (Flip(0) refused once) */
void hel_flip_wait_page(const void *bits); /* wait while a pending flip still shows bits */
DWORD vram_surface(LONG *pitch, DWORD height, DWORD caps, int whole_rows);   /* offset from disp.fb, 0 when full */
int soft_hal(void);                     /* D3DIM's rasterizer stands in for a 3D chip */
void vram_free(DWORD off);
DWORD vram_free_bytes(void);
DWORD vram_total(void);
void hel_set_palette(int first, int n, const PALETTEENTRY *e);
void hel_desktop_palette(void);         /* the desktop's colours again */
void hel_gdi_dac(void);                 /* GDI's palette back in the DAC */
void hel_shown(const RECT *r);          /* Mode X: the primary's copy changed in r (NULL: all) */
#define SHOWN(s, r) do { if ((s)->is_primary && (disp.flags & W98RW_DISP_SHADOW)) hel_shown(r); } while (0)
int hel_find_mode(DWORD w, DWORD h, DWORD bpp);
int hel_nmodes(void);
void hel_driver_modes(const DDHALMODEINFO *t, DWORD n);   /* the display driver's HAL mode table */
DWORD hel_vga_caps(void);
const DDHALMODEINFO *hel_mode(int i);

/* ----------------------------------------------------------- blitters */

/* a rectangle of pixels: bpp in bytes (1 to 4) */
struct bsurf {
    BYTE *bits;
    LONG pitch;
    int bpp;
    int vram;                   /* the card's memory: slow to read */
};
struct blt_keys { const DDCOLORKEY *src, *dst; };
void blt_init(void);
extern const char *cpu_name;
void blt_fill(const struct bsurf *d, int x, int y, int w, int h, DWORD c);
void blt_copy(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h);
void blt_srckey(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h, DWORD key, DWORD mask);
void blt_dstkey(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h, DWORD key, DWORD mask);
/* stretch (nearest), mirror (DDBLTFX_MIRROR*), with optional keys */
struct clip_iter;
HRESULT blt_general(const struct bsurf *d, const RECT *dr, const struct bsurf *s, const RECT *sr,
                    DWORD flags, DWORD mirror, struct blt_keys keys, DWORD mask, struct clip_iter *clips);

/* ------------------------------------------------------------ objects */

/* interface slots of the DirectDraw object and of surfaces */
enum { DD1, DD2, DD4, DD7, DD_NIF };
enum { SF1, SF2, SF3, SF4, SF7, SF_NIF };

struct surface;
struct palette;
struct clipper;

/* What a program holds is also what a driver knows as the object's
 * "interface": the pointer to the functions and then the object's local
 * part. ATI's OpenGL driver goes from the one to the other itself. */
#define SEEN_AS(type, seen, name) union { type name; seen name##_int; }

struct ddraw {
    SEEN_AS(IDirectDraw, DDRAWI_DIRECTDRAW_INT, i1);
    SEEN_AS(IDirectDraw2, DDRAWI_DIRECTDRAW_INT, i2);
    SEEN_AS(IDirectDraw4, DDRAWI_DIRECTDRAW_INT, i4);
    SEEN_AS(IDirectDraw7, DDRAWI_DIRECTDRAW_INT, i7);
    LONG ref[DD_NIF];
    int initialized;
    DWORD coop;
    int coop_ver;                   /* interface used to acquire exclusive mode */
    HWND hwnd;
    HWND focus;                     /* SetCooperativeLevel's focus window */
    int own_window;                 /* hwnd is DirectDraw's own, made for the focus window */
    int set_mode;                   /* this object changed the display mode */
    int displaced;                  /* ChangeDisplaySettings took the display */
    int away;                       /* exclusive, but deactivated (Alt+Tab): the desktop is back */
    DWORD away_mode;                /* the mode index to set again on reactivation */
    struct surface *surfaces;       /* every surface it made */
    void *d3d;                      /* D3DIM.DLL's Direct3D object */
    DDRAWI_DIRECTDRAW_LCL lcl;      /* what a display driver sees of it (dd_lcl) */
    DDRAWI_DIRECTDRAW_INT iface;
    struct ddraw *next;
};

struct privdata {
    struct privdata *next;
    GUID tag;
    DWORD flags, size;
    void *data;
};

/* GTA asks for seven back buffers. DirectDraw and the driver list
 * use the same limit for all flipping chains. */
#define MAX_BACK 31

/* dwCaps2 of a managed texture */
#define DD_MANAGED (DDSCAPS2_TEXTUREMANAGE | DDSCAPS2_D3DTEXTUREMANAGE)

struct surface {
    SEEN_AS(IDirectDrawSurface7, DDRAWI_DDRAWSURFACE_INT, i7);
    SEEN_AS(IDirectDrawSurface4, DDRAWI_DDRAWSURFACE_INT, i4);
    SEEN_AS(IDirectDrawSurface3, DDRAWI_DDRAWSURFACE_INT, i3);
    SEEN_AS(IDirectDrawSurface2, DDRAWI_DDRAWSURFACE_INT, i2);
    SEEN_AS(IDirectDrawSurface, DDRAWI_DDRAWSURFACE_INT, i1);
    IDirectDrawGammaControl gamma;
    LONG ref[SF_NIF];
    LONG gamma_ref;
    int version;                    /* 1, 2, 4 or 7: the DirectDraw interface that made it */
    struct ddraw *dd;               /* NULL once its DirectDraw object is gone */
    IUnknown *dd_iface;             /* released with the surface (version 4 and 7) */
    struct surface *next;           /* in dd->surfaces */

    /* complex surfaces: the root owns the surfaces created with it */
    struct surface *root;           /* NULL: this is a root */
    struct surface *chain;          /* the next surface of a flipping chain */
    struct surface *att[8];         /* attached (GetAttachedSurface finds them) */
    int natt;
    int att_explicit[8];            /* AddAttachedSurface: 1 + the interface it holds a reference on */
    ATTACHLIST att_node[8];         /* lcl.lpAttachList: att[] as the DDK lists it */
    DDRAWI_DDRAWSURFACE_INT att_int;    /* this surface in the lpIAttached of such a list */
    ATTACHLIST att_from;            /* lcl.lpAttachListFrom: the surface this one was attached to last */

    DDSURFACEDESC2 desc;            /* caps, size, pitch, pixel format, keys */
    DDRAWI_DDRAWSURFACE_LCL lcl;    /* what drivers see */
    LPDDRAWI_DDRAWSURFACE_GBL_MORE gbl_more_ptr;  /* the DWORD before gbl (GET_LPDDRAWSURFACE_GBL_MORE) */
    DDRAWI_DDRAWSURFACE_GBL gbl;
    DDRAWI_DDRAWSURFACE_GBL_MORE gbl_more;  /* fpPhysicalVidMem of a nonlocal surface */
    DDRAWI_DDRAWSURFACE_MORE more;
    BYTE *bits;                     /* == gbl.fpVidMem */
    void *sysmem;                   /* our allocation */
    int sysmem_pages;               /* from VirtualAlloc, not from the heap */
    int client_mem;                 /* SetSurfaceDesc gave the memory */
    int in_vram;                    /* in the card's memory (disp.fb + vram_off) */
    int native_mem;                 /* a hosted HAL placed this surface */
    int hal_seen;                   /* the HAL noted it but left the memory to us */
    int listed;                     /* a root whose whole chain the HAL is asked for at once */
    struct surface *mem_root;       /* a mipmap level in the memory that the HAL took for its root */
    int nonlocal;                   /* in the AGP heap (agp.c) at bits */
    int hal_flip;                   /* the display HAL switches the primary pages */
    DWORD primary_mem;              /* requested location, before caps_mem reports the actual one */
    int vram_caps;                  /* a video memory texture the software HAL keeps in system memory */
    DWORD vram_off;
    LONG own_pitch;                 /* in a rectangular heap, whose pitch it has: the pitch it asked for; else 0 */
    int format_named;               /* an overlay whose format the program gave: the driver is told, even if it is the screen's */
    int fourcc_tex;                 /* a FourCC texture in system memory; a DXTn one has this kind (dxt.h), else FOURCC_YUV */
    DWORD fourcc_bits;              /* its dwYUVBitCount as the program gave it: reported, never used */
    int is_primary;                 /* the visible page (front of the primary chain) */
    DWORD gen;                      /* mode_gen at creation: lost when it changes */
    int display_bpp;                /* desktop depth at creation, independent of the FourCC */
    int display_w, display_h;       /* and its size: video memory belongs to that mode */
    int lost;
    enum { SURF_UNLOCKED, SURF_READ, SURF_WRITE, SURF_WRITE_RECT } locked;
    RECT lock_rect;                 /* SURF_WRITE_RECT on a Mode X primary */
    int pointer_off;                /* a Lock or GetDC keeps GDI's pointer off the screen */
    HDC dc;
    HBITMAP dc_bmp, dc_old;
    int dc_open;                    /* the DC draws on what the driver's Lock gave */
    struct palette *pal;
    struct clipper *clip;
    DWORD uniq;
    FLATPTR seen_mem;                   /* where the memory was at the last TOUCH */
    LONG seen_pitch;
    DWORD copy_key, copy_mask;      /* last plain HEL source comparison, zero mask if invalid */
    DWORD priority, lod;
    struct privdata *priv;
    DDGAMMARAMP ramp;
    int has_ramp;
    void *d3d;                      /* D3DIM.DLL's texture interface */
    int ovl_on;                     /* an overlay being shown (overlay.c) */
    struct surface *ovl_dest;       /* over this primary */
    DWORD ovl_flags;                /* UpdateOverlay's DDOVER_* */
    DDOVERLAYFX ovl_fx;
};

struct palette {
    IDirectDrawPalette iface;
    LONG ref;
    int attached;                   /* surfaces it is set on (each holds one ref) */
    struct ddraw *dd;
    IUnknown *dd_iface;
    DWORD caps;
    DWORD generation;               /* identity and changes of this palette only */
    int n;                          /* 2, 4, 16 or 256 entries */
    PALETTEENTRY e[256];
    /* Driver view, valid for the lifetime of the attached palette. */
    DDRAWI_DDRAWPALETTE_INT driver;
    DDRAWI_DDRAWPALETTE_LCL local;
    DDRAWI_DDRAWPALETTE_GBL global;
};

struct clipper {
    IDirectDrawClipper iface;
    LONG ref;
    int initialized;
    HWND hwnd;
    RGNDATA *list;
    RGNDATA *vis;                   /* the window's visible client area, screen coordinates */
    DWORD vis_cap;                  /* rectangles vis has room for */
};

extern struct ddraw *excl_owner;    /* the object in exclusive mode */
void dd_tell_driver(void);          /* after a change of it: dd_gbl.dwFlags */
extern struct ddraw *all_dd;

/* A hosted HAL can call the DDRAW heap exports during CreateSurface
 * and DestroySurface. The DirectDraw lock serializes these calls. */
extern struct surface *native_client;
HRESULT native_chain(struct surface *root);
HRESULT native_list(struct surface *root, struct surface **part, int n, int nonlocal); /* S_FALSE as for native_place */
HRESULT native_flip(struct surface *front, struct surface *target, DWORD flags);
void native_primary(struct surface *s);  /* a driver without heaps learns of the primary */
void native_vidmem(DWORD caps, DWORD *total, DWORD *freeb); /* adds what the driver manages itself */
/* A plain or source keyed copy of the same size inside video memory:
 * whether the driver's Blt takes it, and the call. 0: it did not after all. */
int native_copies(const struct surface *s, DWORD flags);
int native_copy(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags, HRESULT *hr);
HRESULT native_place(struct surface *s);  /* S_FALSE leaves placement to the runtime */
int native_dx7(void);                   /* the driver has DirectX 7's callbacks */
void native_color_key(struct surface *s, DWORD flags, const DDCOLORKEY *key);    /* a new key, to the driver */
int native_depths(void);                /* the driver lists its depth formats */
int native_nonlocal(void);              /* a nonlocal heap is in place */
int native_rectangular(void);           /* the driver's heaps are rectangular */
HRESULT native_place_nonlocal(struct surface *s);
void native_bind_nonlocal(struct surface *s, int by_driver);
void native_release_nonlocal(struct surface *s);
void native_release(struct surface *s);
void native_forget(struct surface *s);  /* DestroySurface for a surface with hal_seen */
void native_leave_mode(void);
int vram_claim(struct surface *owner, struct surface *s, FLATPTR p, DWORD size);
int vram_holds(struct surface *owner, FLATPTR p, DWORD size);
void vram_swap_owners(struct surface *a, struct surface *b);
void vram_discard(struct surface *s);

/* ddraw.c */
HRESULT dd_create(int ver, int init, GUID *guid, void **out);
void *dd_iface(struct ddraw *dd, int ver);         /* no AddRef */
struct ddraw *dd_from(void *iface, int *ver);
void dd_restore_mode(struct ddraw *dd);
void dd_lcl(struct ddraw *dd);          /* bring dd->lcl up to date */
void dd_fill_format(DDPIXELFORMAT *pf, int bpp, DWORD r, DWORD g, DWORD b);

/* ddraw.c: the exclusive window's procedure is hooked for WM_ACTIVATEAPP */
void dd_unhook(struct ddraw *dd);
void dd_unhook_all(void);

/* SE's HEL handles a single source colour. Keep the extra software
 * comparisons when the built-in driver supplies the device itself. */
static inline DWORD hel_key_caps(void)
{
    return dd_creation == DDCREATE_EMULATIONONLY || native_active() ? DDCKEYCAPS_SRCBLT : hel.caps.dwCKeyCaps;
}

/* Resolve each side of a validated copy independently. */
static inline struct blt_keys blt_keys(const struct surface *d, const struct surface *s, DWORD f, const DDBLTFX *fx)
{
    struct blt_keys k;
    k.src = (f & DDBLT_KEYSRCOVERRIDE) ? &fx->ddckSrcColorkey :
            (f & DDBLT_KEYSRC) && s ? &s->desc.ddckCKSrcBlt : NULL;
    k.dst = (f & DDBLT_KEYDESTOVERRIDE) ? &fx->ddckDestColorkey :
            (f & DDBLT_KEYDEST) ? &d->desc.ddckCKDestBlt : NULL;
    return k;
}

static inline int key_range(const DDCOLORKEY *k)
{
    return k && k->dwColorSpaceLowValue != k->dwColorSpaceHighValue;
}

int chip_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
             const DDBLTFX *fx, struct blt_keys keys);
int pixels_open(struct surface *s, struct bsurf *b);    /* 1: b is the driver's Lock, pixels_close ends it */
void pixels_close(struct surface *s);
DWORD PASCAL hel_Blt(LPDDHAL_BLTDATA d);
extern DWORD hel_image_depth, hel_selected_depth;       /* helblt.c */
HRESULT hel_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
                const DDBLTFX *fx, struct blt_keys keys, struct clip_iter *clips);

/* surface.c */
HRESULT surf_create(struct ddraw *dd, int ver, const DDSURFACEDESC2 *in, struct surface **out, int texture8);
struct surface *surf_from(void *iface, int *slot);
void *surf_iface(struct surface *s, int slot);     /* no AddRef */
void *surf_give(struct surface *s, int slot);      /* with a new reference */
int surf_slot_of_ddver(int ver);
void surf_kill(struct surface *s);                  /* its DirectDraw object is gone */
int surf_is_lost(struct surface *s);
/* desc.c, a program's descriptor: DDSURFACEDESC2 from interface version 4 on (two), else DDSURFACEDESC */
int desc_ok(int two, const void *desc);             /* its dwSize is right */
void desc_get(DDSURFACEDESC2 *d, int two, const void *desc);
void desc_put(int two, void *desc, const DDSURFACEDESC2 *d);
/* calls an LPDDENUMSURFACESCALLBACK with a new reference on slot and s's description */
HRESULT surf_enum_call(struct surface *s, int slot, void *cb, void *ctx);
struct surface *surf_primary(void);                 /* the visible primary, if any */
void gamma_suspend(struct ddraw *dd);
void gamma_resume(struct ddraw *dd);
void gamma_mode_changed(void);
void surf_lose_vram(struct ddraw *dd);
HRESULT surf_gdi_page(struct surface *p);
extern const void *surf_vt[SF_NIF];

/* overlay.c */
int screen_format(const DDPIXELFORMAT *pf);         /* the format of the screen */
int ovl_format(const DDPIXELFORMAT *pf);            /* a FourCC the driver's overlays take */
void ovl_soft_init(void);                           /* W98RW_DDOVERLAY=soft: the HEL's own */
void ovl_packet(struct surface *s, DWORD flags, DDHAL_UPDATEOVERLAYDATA *u);    /* the driver's view of its state */
HRESULT ovl_update(struct surface *s, const RECT *sr, struct surface *d, const RECT *dr, DWORD flags,
                   const DDOVERLAYFX *fx);
HRESULT ovl_set_position(struct surface *s, LONG x, LONG y);
HRESULT ovl_get_position(struct surface *s, LONG *x, LONG *y);
HRESULT ovl_changed(struct surface *s, int flipped); /* its pixels changed (flipped: a new front buffer) */
void ovl_gone(struct surface *s);                   /* destroyed: hidden */
void ovl_hide_all(void);                            /* a mode change */

/* fps.c: the frame counter. Callers test dd_fps first. */
#define FPS_SHOW 1
#define FPS_REPORT 2
extern int dd_fps;                                  /* 0: off */
void fps_init(void);
void fps_before_flip(struct surface *front, struct surface *back);
void fps_flipped(struct surface *front);
void fps_locked(struct surface *s, const RECT *r);  /* NULL: all */
void fps_updated(struct surface *s, const RECT *r, enum fps_how how);   /* NULL: what was locked */

/* palette.c */
#define DD_PAL_SIZES (DDPCAPS_1BIT | DDPCAPS_2BIT | DDPCAPS_4BIT | DDPCAPS_8BIT)
HRESULT pal_create(struct ddraw *dd, int ver, DWORD flags, const PALETTEENTRY *e, IDirectDrawPalette **out);
struct palette *pal_from(IDirectDrawPalette *p);
void pal_attach(struct palette *p);
void pal_detach(struct palette *p);
void pal_to_dac(struct palette *p, const DDGAMMARAMP *ramp);

/* dxtblt.c */
int dxt_converts(const struct surface *d, const struct surface *s);
HRESULT dxt_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD mirror, struct clip_iter *clips);

/* clipper.c */
HRESULT clip_create(DWORD flags, IDirectDrawClipper **out, int init);
struct clipper *clip_from(IDirectDrawClipper *c);
/* Borrow the list under DD_LOCK, or take one snapshot of the window's
 * visible region into the clipper. */
struct clip_iter {
    RECT bound, whole;
    const RECT *next;
    DWORD left;
};
void clip_begin(struct clip_iter *it, struct clipper *c, const RECT *bound);
static inline int clip_next(struct clip_iter *it, RECT *piece)
{
    while (it->left) {
        it->left--;
        if (rc_and(piece, it->next++, &it->bound))
            return 1;
    }
    return 0;
}

/* a W98RW_* entry point of our USER32, NULL without it */
static inline void *user32_entry(const char *name)
{
    return (void *)GetProcAddress(GetModuleHandleA("USER32.DLL"), name);
}

/* Repeats call (its result goes to handled) while the driver answers
 * that it is still drawing, for a second at the most. The clock is read
 * only after a busy answer and then every 64th time: a read of the timer
 * chip takes longer than a question to the driver. */
#define UNTIL_DRAWN(handled, hr, call) do {                                             \
        if ((handled) == DDHAL_DRIVER_HANDLED && (hr) == DDERR_WASSTILLDRAWING) {       \
            DWORD start_ = GetTickCount(), asked_ = 0;                                  \
            do {                                                                        \
                (hr) = DD_OK;                                                           \
                (handled) = (call);                                                     \
            } while ((handled) == DDHAL_DRIVER_HANDLED && (hr) == DDERR_WASSTILLDRAWING && \
                     ((++asked_ & 63) || GetTickCount() - start_ < 1000));               \
        }                                                                               \
    } while (0)

/* Direct3D (main.c): D3DIM.DLL, loaded on first use; NULL without it */
const struct w98rw_d3dhooks *d3d_hooks(void);
extern const struct w98rw_d3dhooks *dd_d3d;
/* Draw calls that Direct3D holds back go to the driver before s changes
 * or is read; NULL: all of them */
static inline void d3d_sync(struct surface *s)
{
    if (dd_d3d)
        dd_d3d->surface_use(s ? &s->lcl : NULL);
}
int d3d_iid(REFIID riid);               /* 1: a Direct3D interface of DirectDraw, 2: of a surface */
extern struct w98rw_ddchanges dd_changes;               /* W98RW_DDSurfaceChanges */
#define CHANGED() (dd_changes.textures += !dd_changes.ours, dd_changes.moved++, dd_changes.surfaces++)
/* New pixels. A screen, back or depth buffer that is no texture does not
 * count: every frame has some, and the textures are what they were. */
#define BUFFERS (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER | DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_ZBUFFER)
static inline void TOUCH(struct surface *s)
{
    s->uniq++;
    int tex = !(s->desc.ddsCaps.dwCaps & BUFFERS) || (s->desc.ddsCaps.dwCaps & DDSCAPS_TEXTURE);
    dd_changes.textures += tex && !dd_changes.ours;
    /* a driver may have moved it, or given it another pitch */
    if (s->gbl.fpVidMem != s->seen_mem || s->gbl.lPitch != s->seen_pitch) {
        s->seen_mem = s->gbl.fpVidMem;
        s->seen_pitch = s->gbl.lPitch;
        dd_changes.moved += tex;
        dd_changes.surfaces++;
    }
}

/* class factory (main.c) */
HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void **out);

static inline int bytes_pp(int bits) { return (bits + 7) / 8; }
static inline int pf_bytes(const DDPIXELFORMAT *pf) { return bytes_pp((int)pf->dwRGBBitCount); }

static inline struct surface *of_lcl(LPDDRAWI_DDRAWSURFACE_LCL l) { return CONTAINING_RECORD(l, struct surface, lcl); }

/* the surface has the size and depth of the current screen */
static inline int fits_screen(const struct surface *s)
{
    return s->desc.dwWidth == (DWORD)disp.w && s->desc.dwHeight == (DWORD)disp.h &&
           s->desc.ddpfPixelFormat.dwRGBBitCount == (DWORD)disp.bpp;
}

static inline struct bsurf bits_of(const struct surface *s)
{
    return (struct bsurf){ s->bits, s->desc.lPitch, pf_bytes(&s->desc.ddpfPixelFormat), s->in_vram };
}

/* DDHAL packets have RECTL where programs give RECT */
static inline RECTL rectl(const RECT *r) { return (RECTL){ r->left, r->top, r->right, r->bottom }; }

/* a driver's Blt packet; s, sr and fx may be NULL */
static inline void blt_packet(DDHAL_BLTDATA *b, struct surface *d, const RECT *dr, struct surface *s, const RECT *sr,
                              DWORD flags, const DDBLTFX *fx)
{
    b->lpDD = &dd_gbl;
    b->lpDDDestSurface = &d->lcl;
    b->rDest = b->rOrigDest = rectl(dr);
    b->lpDDSrcSurface = s ? &s->lcl : NULL;
    b->rSrc = b->rOrigSrc = s ? rectl(sr) : (RECTL){ 0, 0, 0, 0 };
    b->dwFlags = flags;
    b->dwROPFlags = 0;
    b->bltFX = fx ? *fx : (DDBLTFX){ 0 };
    b->ddRVal = DD_OK;
    b->Blt = NULL;
    b->IsClipped = FALSE;
    b->dwRectCnt = 0;
    b->prDestRects = NULL;
}

/* the first character of an environment variable, 0 if it is not set or longer than a switch is */
static inline char env_switch(const char *name)
{
    char v[8];
    DWORD n = GetEnvironmentVariableA(name, v, sizeof v);
    return n && n < sizeof v ? v[0] : 0;
}

/* Planar YUV: a full Y plane, then V and U (U and V for IYUV and I420)
 * subsampled in both directions with the given shift, each plane using
 * the pitch shifted by the same amount. 0 for any other format. */
static inline int yuv_planar_shift(const DDPIXELFORMAT *pf)
{
    if (!(pf->dwFlags & DDPF_FOURCC))
        return 0;
    switch (pf->dwFourCC) {
    case MAKEFOURCC('Y', 'V', '1', '2'):
    case MAKEFOURCC('I', 'Y', 'U', 'V'):
    case MAKEFOURCC('I', '4', '2', '0'):
        return 1;
    case MAKEFOURCC('Y', 'V', 'U', '9'):
    case MAKEFOURCC('I', 'F', '0', '9'):
        return 2;
    }
    return 0;
}

/* Alpha samples can share a byte. Row alignment belongs to the heap.
 * For planar YUV this is the Y plane's row. */
static inline DWORD row_bytes(DWORD width, const DDPIXELFORMAT *pf)
{
    if (pf->dwFlags == DDPF_ALPHA)
        return (width * pf->dwAlphaBitDepth + 7) / 8;
    if (yuv_planar_shift(pf))
        return width;
    return width * bytes_pp((int)pf->dwRGBBitCount);
}

/* Bytes a surface of h rows at this pitch covers, all planes counted.
 * IF09 adds one bit per 4x4 block after the chroma planes. 0 if too big. */
static inline DWORD surface_bytes(DWORD width, DWORD h, LONG pitch, const DDPIXELFORMAT *pf)
{
    if (pitch <= 0 || (h && h > 0x7fffffffu / (DWORD)pitch))
        return 0;
    DWORD n = h * (DWORD)pitch;
    int k = yuv_planar_shift(pf);
    if (k) {
        DWORD p = (DWORD)pitch >> k, rows = (h + (1u << k) - 1) >> k;
        n += 2 * p * rows;
        if (pf->dwFourCC == MAKEFOURCC('I', 'F', '0', '9'))
            n += (((width + 3) / 4) * rows + 7) / 8;
    }
    return n;
}

/* The bit count DirectDraw stores for a known YUV FourCC, 0 if unknown. */
static inline DWORD yuv_bits(const DDPIXELFORMAT *pf)
{
    switch (pf->dwFourCC) {
    case MAKEFOURCC('Y', 'U', 'Y', '2'):
    case MAKEFOURCC('U', 'Y', 'V', 'Y'):
        return 16;
    }
    int k = yuv_planar_shift(pf);
    return k == 1 ? 12 : k == 2 ? 9 : 0;
}

/* Not FourCC, or packed YUV the HEL can copy as 16-bit pixels. */
static inline int yuv_copyable(const DDPIXELFORMAT *pf)
{
    return !(pf->dwFlags & DDPF_FOURCC) || yuv_bits(pf) == 16;
}

/* The kind of a DXTn code (dxt.h), 0 for others. */
static inline int dxt_kind(const DDPIXELFORMAT *pf)
{
    if (!(pf->dwFlags & DDPF_FOURCC) || pf->dwFourCC < MAKEFOURCC('D', 'X', 'T', '1') ||
        pf->dwFourCC > MAKEFOURCC('D', 'X', 'T', '5') || (pf->dwFourCC & 0xFFFFFF) != (MAKEFOURCC('D', 'X', 'T', 0)))
        return 0;
    return (int)(pf->dwFourCC >> 24) - '0';
}
#define FOURCC_YUV 16

/* A system memory texture of 4x4 blocks: its lPitch is the size of the
 * whole level (dwLinearSize). */
static inline int is_dxt(const struct surface *s) { return s->fourcc_tex && s->fourcc_tex != FOURCC_YUV; }

/* One lock over DirectDraw (main.c), as in Windows: every method of every
 * interface holds it, so that threads of a program can share objects;
 * AcquireDDThreadLock/ReleaseDDThreadLock take the same one. Recursive
 * (a method may call another, a callback may call back in). DD_LOCK() at
 * the top of a function holds it until the function returns. */
extern CRITICAL_SECTION dd_cs;
static inline int dd_lock_(void) { EnterCriticalSection(&dd_cs); return 1; }
static inline void dd_unlock_(int *p) { (void)p; LeaveCriticalSection(&dd_cs); }
#define DD_LOCK() int dd_lk_ __attribute__((cleanup(dd_unlock_), unused)) = dd_lock_()
#endif
