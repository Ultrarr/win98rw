/* DDRAW.DLL for win98rw: what the files with the surface methods share
 * (surface.c, desc.c, surflock.c, surfblt.c, surfflip.c, surfinfo.c, gamma.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DDRAW_SURF_H
#define DDRAW_SURF_H
#include "dd.h"

/* The start of a method: takes the lock and gives s and slot, the
 * interface the call came through. */
#define S_METHOD()                                      \
    DD_LOCK();                                          \
    int slot __attribute__((unused)) = SF7;             \
    struct surface *s = surf_from(This, &slot)
/* A method that only reads one or two fields, which games call all the
 * time: the lock would cost more than the rest of it. */
#define S_READER()                                      \
    int slot __attribute__((unused)) = SF7;             \
    struct surface *s = surf_from(This, &slot)
#define ALIVE(s) do { if (!(s)->dd) return DDERR_SURFACELOST; } while (0)

static inline int slot_desc2(int slot) { return slot >= SF4; }
static inline struct surface *chain_root(struct surface *s) { return s->root ? s->root : s; }

/* the page GDI draws on, its software pointer included */
static inline int gdi_page(const struct surface *s) { return s && s->bits && s->bits == disp.fb; }

static inline void pointer_release(struct surface *s)
{
    if (s->pointer_off)
        hel_pointer_back();
    s->pointer_off = 0;
}

/* surf_from and surf_is_lost for the calls that a game makes for every
 * sprite or texture: the interfaces that most ask for, without a search */
extern const void *const *const surf_vts[SF_NIF];
static inline struct surface *surf_quick(void *iface)
{
    if (iface && *(const void **)iface == surf_vts[SF1])
        return (struct surface *)((BYTE *)iface - offsetof(struct surface, i1));
    if (iface && *(const void **)iface == surf_vts[SF7])
        return (struct surface *)((BYTE *)iface - offsetof(struct surface, i7));
    return surf_from(iface, NULL);
}

static inline int lost_itself(const struct surface *s)
{
    return !s->dd || s->lost || ((s->in_vram || s->nonlocal || s->is_primary) && s->gen != mode_gen);
}

static inline int surf_lost(const struct surface *s)
{
    /* a back buffer goes with its primary (SE, FSPROBE: both lost after
     * Alt+Tab and after leaving exclusive mode in another mode) */
    return lost_itself(s) || (s->root && s->root != s && s->root->is_primary && lost_itself(s->root));
}

static inline RECT whole(const struct surface *s) { return (RECT){ 0, 0, (LONG)s->desc.dwWidth, (LONG)s->desc.dwHeight }; }

static inline int rect_ok(const RECT *r, struct surface *s)
{
    return r->left >= 0 && r->top >= 0 && r->left < r->right && r->top < r->bottom &&
           r->right <= (LONG)s->desc.dwWidth && r->bottom <= (LONG)s->desc.dwHeight;
}

static inline int same_format(const DDPIXELFORMAT *a, const DDPIXELFORMAT *b)
{
    if ((a->dwFlags | b->dwFlags) & DDPF_FOURCC)
        return (a->dwFlags & b->dwFlags & DDPF_FOURCC) && a->dwFourCC == b->dwFourCC;
    if (a->dwRGBBitCount != b->dwRGBBitCount || ((a->dwFlags ^ b->dwFlags) & DDPF_ALPHA))
        return 0;
    if (a->dwRGBBitCount <= 8)
        return 1;
    return a->dwRBitMask == b->dwRBitMask && a->dwGBitMask == b->dwGBitMask && a->dwBBitMask == b->dwBBitMask;
}

#define BLT_KEYS (DDSD_CKSRCBLT | DDSD_CKDESTBLT)
#define OVERLAY_KEYS (DDSD_CKSRCOVERLAY | DDSD_CKDESTOVERLAY)

/* surface.c: memory, creation, attaching, lost surfaces and the vtables */
void own_pitch(struct surface *s);
void client_bits(struct surface *s, void *bits);
void caps_mem(struct surface *s);
void set_geometry(struct surface *s, DWORD w, DWORD h, const DDPIXELFORMAT *pf, LONG pitch);
int format_ok(DDPIXELFORMAT *f, DWORD caps);
HRESULT WINAPI s_QueryInterface(void *This, REFIID riid, void **out);
ULONG release_any(struct surface *s, LONG *ref);

/* desc.c: descriptions */
void public_desc(const struct surface *s, int slot, void *desc);
void describe(const struct surface *s, int slot, void *desc, const DDHAL_LOCKDATA *lock);
HRESULT WINAPI s_GetSurfaceDesc(void *This, void *desc);

/* surflock.c: Lock, GetDC */
/* a description of a surface for GDI */
struct surface_dib {
    BITMAPINFOHEADER h;
    RGBQUAD c[256];
    BOOL screen_pal;
};
void describe_dib(struct surface *s, struct surface_dib *bi);
HDC make_dc(const struct bsurf *px, const struct surface_dib *bi, HBITMAP *bmp, HBITMAP *old);
void free_dc(HDC dc, HBITMAP bmp, HBITMAP old);
void dc_release(struct surface *s);
HRESULT WINAPI s_Lock(void *This, RECT *rect, void *desc, DWORD flags, HANDLE ev);
HRESULT WINAPI s_Unlock(void *This, void *p);
HRESULT WINAPI s_GetDC(void *This, HDC *out);
HRESULT WINAPI s_ReleaseDC(void *This, HDC dc);

/* surfinfo.c: the small methods; colour keys */
DWORD blt_key_caps(DWORD caps);
int accepts_keys(DWORD caps, DDSURFACEDESC2 *d, DWORD which);
HRESULT overlay_key_surface(DWORD caps, int remove);
void take_keys(struct surface *s, DDSURFACEDESC2 *d);
int on_screen(struct surface *s);
void priv_drop(struct privdata *p);
HRESULT WINAPI s_GetCaps(void *This, void *caps);
HRESULT WINAPI s_GetPixelFormat(void *This, DDPIXELFORMAT *pf);
HRESULT WINAPI s_SetSurfaceDesc(void *This, void *desc, DWORD flags);
HRESULT WINAPI s_SetColorKey(void *This, DWORD flags, DDCOLORKEY *key);
HRESULT WINAPI s_GetColorKey(void *This, DWORD flags, DDCOLORKEY *key);
HRESULT WINAPI s_SetPalette(void *This, IDirectDrawPalette *pi);
HRESULT WINAPI s_GetPalette(void *This, IDirectDrawPalette **out);
HRESULT WINAPI s_SetClipper(void *This, IDirectDrawClipper *ci);
HRESULT WINAPI s_GetClipper(void *This, IDirectDrawClipper **out);
HRESULT WINAPI s_GetBltStatus(void *This, DWORD flags);
HRESULT WINAPI s_GetFlipStatus(void *This, DWORD flags);
HRESULT WINAPI s_Initialize(void *This, void *dd, void *desc);
HRESULT WINAPI s_AddOverlayDirtyRect(void *This, RECT *r);
HRESULT WINAPI s_EnumOverlayZOrders(void *This, DWORD f, void *ctx, void *cb);
HRESULT WINAPI s_GetOverlayPosition(void *This, LONG *x, LONG *y);
HRESULT WINAPI s_SetOverlayPosition(void *This, LONG x, LONG y);
HRESULT WINAPI s_UpdateOverlay(void *This, RECT *sr, void *d, RECT *dr, DWORD f, DDOVERLAYFX *fx);
HRESULT WINAPI s_UpdateOverlayDisplay(void *This, DWORD f);
HRESULT WINAPI s_UpdateOverlayZOrder(void *This, DWORD f, void *ref);
HRESULT WINAPI s_PageLock(void *This, DWORD f);
HRESULT WINAPI s_PageUnlock(void *This, DWORD f);
HRESULT WINAPI s_GetDDInterface(void *This, void **out);
HRESULT WINAPI s_FreePrivateData(void *This, REFGUID tag);
HRESULT WINAPI s_SetPrivateData(void *This, REFGUID tag, void *data, DWORD size, DWORD flags);
HRESULT WINAPI s_GetPrivateData(void *This, REFGUID tag, void *buf, DWORD *size);
HRESULT WINAPI s_GetUniquenessValue(void *This, DWORD *v);
HRESULT WINAPI s_ChangeUniquenessValue(void *This);
HRESULT WINAPI s_SetPriority(void *This, DWORD v);
HRESULT WINAPI s_GetPriority(void *This, DWORD *v);
HRESULT WINAPI s_SetLOD(void *This, DWORD v);
HRESULT WINAPI s_GetLOD(void *This, DWORD *v);

/* surfblt.c: Blt, BltFast */
HRESULT WINAPI s_Blt(void *This, RECT *drect, void *src_iface, RECT *srect, DWORD flags, DDBLTFX *fx);
HRESULT WINAPI s_BltFast(void *This, DWORD x, DWORD y, void *src_iface, RECT *srect, DWORD trans);
HRESULT WINAPI s_BltBatch(void *This, DDBLTBATCH *b, DWORD n, DWORD flags);

/* surfflip.c: Flip */
HRESULT WINAPI s_Flip(void *This, void *target_iface, DWORD flags);

/* gamma.c: the gamma control */
void gamma_forget(struct surface *s);
extern const void *const gamma_vt[5];
#endif
