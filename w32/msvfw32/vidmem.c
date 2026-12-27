/* DrawDib's picture in video memory. A decompressor that only writes its
 * output writes it there, and the chip copies it to the window: nothing
 * goes over the bus twice, and blocks an inter frame skips do not go at
 * all. Windows 98 SE keeps the picture there as well. Through DirectDraw,
 * loaded only for this, with an object for each picture.
 *
 * Our choices: only for a screen whose chip copies and whose memory is not
 * banked, and never while a program has DirectDraw's exclusive mode: the
 * window's pixels may be in memory of ours then. The caller goes on in
 * system memory whenever something here fails.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"
#include <ddraw.h>

#define LEAST_PIXELS (64 * 64)          /* a smaller one is not worth it */

struct vid {
    HMODULE dll;
    IDirectDraw7 *dd;
    IDirectDrawSurface7 *front, *pic;
    IDirectDrawClipper *clip;
    HRGN seen, own;
    DWORD room;                         /* bytes of list and last */
    RGNDATA *list, *last;               /* the pieces to draw in, and those the clipper has */
};

typedef HRESULT (WINAPI *CREATE)(GUID *, void **, REFIID, IUnknown *);
static const GUID iid_dd7 = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };

void vid_close(struct vid *v)
{
    if (!v)
        return;
    if (v->pic)
        IDirectDrawSurface7_Release(v->pic);
    if (v->front)
        IDirectDrawSurface7_Release(v->front);
    if (v->clip)
        IDirectDrawClipper_Release(v->clip);
    if (v->dd)
        IDirectDraw7_Release(v->dd);
    if (v->dll)
        FreeLibrary(v->dll);
    if (v->seen)
        DeleteObject(v->seen);
    if (v->own)
        DeleteObject(v->own);
    mem_free(v->list);
    mem_free(v->last);
    mem_free(v);
}

static int surfaces(struct vid *v, int w, int h, int bpp)
{
    DDCAPS caps;
    memset(&caps, 0, sizeof caps);
    caps.dwSize = sizeof caps;
    if (FAILED(IDirectDraw7_SetCooperativeLevel(v->dd, NULL, DDSCL_NORMAL)) ||
        FAILED(IDirectDraw7_TestCooperativeLevel(v->dd)) || FAILED(IDirectDraw7_GetCaps(v->dd, &caps, NULL)) ||
        !(caps.dwCaps & DDCAPS_BLT) || (caps.dwCaps & DDCAPS_BANKSWITCHED))
        return 0;
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(IDirectDraw7_CreateSurface(v->dd, &d, &v->front, NULL)))
        return 0;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    if (FAILED(IDirectDraw7_CreateSurface(v->dd, &d, &v->pic, NULL)))
        return 0;
    DDBLTFX fx;                         /* black, like the buffer in our memory */
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    d.dwSize = sizeof d;
    return SUCCEEDED(IDirectDrawSurface7_GetSurfaceDesc(v->pic, &d)) && (int)d.ddpfPixelFormat.dwRGBBitCount == bpp &&
           d.lPitch >= dib_pitch(w, bpp) &&
           SUCCEEDED(IDirectDrawSurface7_Blt(v->pic, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx)) &&
           SUCCEEDED(IDirectDraw7_CreateClipper(v->dd, 0, &v->clip, NULL)) &&
           SUCCEEDED(IDirectDrawSurface7_SetClipper(v->front, v->clip));
}

/* a picture w x h of the screen's pixels, bpp bits each; NULL: not here */
struct vid *vid_open(int w, int h, int bpp)
{
    struct vid *v = w * h >= LEAST_PIXELS ? mem_alloc(sizeof *v) : NULL;
    if (!v)
        return NULL;
    CREATE create = NULL;
    v->dll = LoadLibraryA("DDRAW.DLL");
    if (v->dll)
        create = (CREATE)(void *)GetProcAddress(v->dll, "DirectDrawCreateEx");
    v->seen = CreateRectRgn(0, 0, 0, 0);
    v->own = CreateRectRgn(0, 0, 0, 0);
    if (create && v->seen && v->own && SUCCEEDED(create(NULL, (void **)&v->dd, &iid_dd7, NULL)) && surfaces(v, w, h, bpp))
        return v;
    vid_close(v);
    return NULL;
}

/* its pixels, top row first, until vid_unlock; NULL: they are gone */
u8 *vid_lock(struct vid *v, int *pitch)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (FAILED(IDirectDrawSurface7_Lock(v->pic, NULL, &d, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, NULL)))
        return NULL;
    *pitch = (int)d.lPitch;
    return d.lpSurface;
}

void vid_unlock(struct vid *v) { IDirectDrawSurface7_Unlock(v->pic, NULL); }

/* the clipper gets what dc lets draw on, in screen coordinates; -1: that
 * failed, 0: nothing is seen */
static int clip_to(struct vid *v, HDC dc, const POINT *origin)
{
    if (GetRandomRgn(dc, v->seen, SYSRGN) != 1)
        return -1;
    if (GetRandomRgn(dc, v->own, 3) == 1)               /* the program's clipping */
        CombineRgn(v->seen, v->seen, v->own, RGN_AND);
    OffsetRgn(v->seen, origin->x, origin->y);
    DWORD size = GetRegionData(v->seen, 0, NULL);
    if (!size)
        return -1;
    if (size > v->room) {
        mem_free(v->list);
        mem_free(v->last);
        v->room = size + 256;
        v->list = mem_alloc(v->room);
        v->last = mem_alloc(v->room);
        if (!v->list || !v->last) {
            v->room = 0;
            return -1;
        }
    }
    if (!GetRegionData(v->seen, v->room, v->list))
        return -1;
    if (!v->list->rdh.nCount)
        return 0;
    if (v->last->rdh.nCount == v->list->rdh.nCount && !memcmp(v->list, v->last, size))
        return 1;
    if (FAILED(IDirectDrawClipper_SetClipList(v->clip, v->list, 0))) {
        v->last->rdh.nCount = 0;
        return -1;
    }
    memcpy(v->last, v->list, size);
    return 1;
}

/* draws w x h pixels from (xs, ys) at (x, y) of dc in their own size;
 * 0: it cannot */
int vid_show(struct vid *v, HDC dc, int x, int y, int xs, int ys, int w, int h)
{
    POINT p[2] = { { x, y }, { x + w, y + h } }, origin;
    if (GetObjectType(dc) != OBJ_DC || GetDeviceCaps(dc, TECHNOLOGY) != DT_RASDISPLAY || !LPtoDP(dc, p, 2) ||
        p[1].x - p[0].x != w || p[1].y - p[0].y != h || !GetDCOrgEx(dc, &origin) ||
        IDirectDraw7_TestCooperativeLevel(v->dd) != DD_OK || IDirectDrawSurface7_IsLost(v->pic) != DD_OK)
        return 0;
    int clip = clip_to(v, dc, &origin);
    if (clip <= 0)
        return !clip;
    RECT to = { p[0].x + origin.x, p[0].y + origin.y, 0, 0 }, from = { xs, ys, xs + w, ys + h };
    to.right = to.left + w;
    to.bottom = to.top + h;
    return IDirectDrawSurface7_Blt(v->front, &to, v->pic, &from, DDBLT_WAIT, NULL) == DD_OK;
}
