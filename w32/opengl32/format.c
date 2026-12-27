/* OPENGL32.DLL: pixel formats (docs/cleanroom/opengl.md "Pixel formats").
 * GDI32's functions of the same names come here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"

/* The format belongs to the window: every DC of it has it, and it goes
 * with the window. */
static const char prop[] = "W98RW_PixelFormat";

/* Those of memory DCs. Nobody tells us when one is deleted, so an entry
 * stays and a new DC with the same handle may set another format. */
static struct { HDC dc; int format; } *bitmaps;
static int nbitmaps;

static HWND dc_window(HDC dc)
{
    HWND w = WindowFromDC(dc);
    return w ? w : GetObjectType(dc) == OBJ_DC ? GetDesktopWindow() : NULL;
}

static int bitmap_format(HDC dc)
{
    int f = 0;
    EnterCriticalSection(&gl_lock);
    for (int i = 0; i < nbitmaps; i++)
        if (bitmaps[i].dc == dc)
            f = bitmaps[i].format;
    LeaveCriticalSection(&gl_lock);
    return f;
}

static int set_bitmap_format(HDC dc, int f)
{
    int i = 0;
    EnterCriticalSection(&gl_lock);
    while (i < nbitmaps && bitmaps[i].dc != dc)
        i++;
    if (i == nbitmaps && !(i & 15)) {
        void *p = mem_alloc((unsigned)(i + 16) * sizeof *bitmaps);
        if (p) {
            memcpy(p, bitmaps, (unsigned)i * sizeof *bitmaps);
            mem_free(bitmaps);
            bitmaps = p;
        } else {
            i = -1;
        }
    }
    if (i >= 0) {
        bitmaps[i].dc = dc;
        bitmaps[i].format = f;
        nbitmaps = imax(nbitmaps, i + 1);
    }
    LeaveCriticalSection(&gl_lock);
    return i >= 0 ? TRUE : fail(ERROR_NOT_ENOUGH_MEMORY);
}

int window_format(HDC dc)
{
    HWND w = dc_window(dc);
    return w ? (int)(INT_PTR)GetPropA(w, prop) : GetObjectType(dc) == OBJ_MEMDC ? bitmap_format(dc) : 0;
}

/* the number of the driver's formats */
static int driver_formats(HDC dc)
{
    const struct icd *icd = icd_get(dc);
    return icd ? imax(icd->DescribePixelFormat(dc, 1, 0, NULL), 0) : 0;
}

EXPORT int WINAPI wglDescribePixelFormat(HDC dc, int i, UINT n, LPPIXELFORMATDESCRIPTOR d)
{
    if (!GetObjectType(dc))
        return fail(ERROR_INVALID_HANDLE);
    int count = driver_formats(dc) + SOFTWARE_FORMATS;
    if (!d)
        return count;
    if (i < 1 || i > count || n < sizeof *d)
        return fail(ERROR_INVALID_PARAMETER);
    const struct icd *icd = icd_of_format(dc, &i);
    return icd && icd->DescribePixelFormat(dc, i, sizeof *d, d) ? count : 0;
}

/* The distance of format f from the request q, -1 if it will not do. What
 * is missing altogether counts more than a slow format, that more than
 * fewer bits than asked, and more bits than asked count a little.
 * Windows 98 is stricter with the formats that are not a driver's. */
static int distance(const PIXELFORMATDESCRIPTOR *q, const PIXELFORMATDESCRIPTOR *f, int software)
{
    enum { MISSING = 1000, SLOW = 500, FEWER = 100, OTHER_BUFFERS = 20000 };
    const DWORD must = PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL, want = PFD_SUPPORT_GDI | PFD_STEREO;
    const struct { int ask, has; } bits[] = {
        { q->cColorBits, f->cColorBits }, { q->cAlphaBits, f->cAlphaBits }, { q->cAccumBits, f->cAccumBits },
        { q->cDepthBits, f->cDepthBits }, { q->cStencilBits, f->cStencilBits }, { q->cAuxBuffers, f->cAuxBuffers },
    };
    DWORD lacks = q->dwFlags & ~f->dwFlags;
    int gap = 0;
    /* a window's format will do for a request for windows and bitmaps */
    if (!software && (lacks & PFD_DRAW_TO_BITMAP) && (q->dwFlags & f->dwFlags & PFD_DRAW_TO_WINDOW))
        lacks &= ~(DWORD)PFD_DRAW_TO_BITMAP;
    if ((lacks & must) || q->iPixelType != f->iPixelType)
        return -1;
    if (!(q->dwFlags & PFD_DOUBLEBUFFER_DONTCARE) && ((q->dwFlags ^ f->dwFlags) & PFD_DOUBLEBUFFER))
        gap += OTHER_BUFFERS;
    if (lacks & want & ~((q->dwFlags & PFD_STEREO_DONTCARE) ? PFD_STEREO : 0u))
        gap += FEWER;
    if ((f->dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED)) == PFD_GENERIC_FORMAT)
        gap += SLOW;
    for (int i = 0; i < 6; i++) {
        int ask = bits[i].ask, has = bits[i].has;
        if (!software && i == 3 && (q->dwFlags & PFD_DEPTH_DONTCARE))
            continue;
        if (software && !ask && i != 3)
            continue;
        gap += ask && !has ? MISSING : ask > has ? FEWER : iabs(has - ask) / 4;
    }
    return gap;
}

/* the best of the formats first to last, 0: none will do */
static int choose(HDC dc, const PIXELFORMATDESCRIPTOR *q, int first, int last, int software)
{
    PIXELFORMATDESCRIPTOR d;
    int best = 0, least = 0;
    for (int i = first; i <= last; i++) {
        if (!wglDescribePixelFormat(dc, i, sizeof d, &d))
            continue;
        int gap = distance(q, &d, software);
        if (gap >= 0 && (!best || gap < least))
            best = i, least = gap;
    }
    return best;
}

EXPORT int WINAPI wglChoosePixelFormat(HDC dc, const PIXELFORMATDESCRIPTOR *q)
{
    if (!GetObjectType(dc))
        return fail(ERROR_INVALID_HANDLE);
    if (!q)
        return fail(ERROR_INVALID_PARAMETER);
    /* the card's formats before any that is drawn in software */
    int n = driver_formats(dc), f = choose(dc, q, 1, n, 0);
    if (!f)
        f = choose(dc, q, n + 1, n + SOFTWARE_FORMATS, 1);
    return f ? f : fail(ERROR_INVALID_PIXEL_FORMAT);
}

EXPORT int WINAPI wglGetPixelFormat(HDC dc)
{
    int f = window_format(dc);
    return f ? f : fail(GetObjectType(dc) ? ERROR_INVALID_PIXEL_FORMAT : ERROR_INVALID_HANDLE);
}

EXPORT BOOL WINAPI wglSetPixelFormat(HDC dc, int f, const PIXELFORMATDESCRIPTOR *d)
{
    int n = wglDescribePixelFormat(dc, 1, 0, NULL), now = window_format(dc);
    if (!n)
        return FALSE;
    if (f < 1 || f > n)
        return fail(ERROR_INVALID_PARAMETER);
    HWND w = dc_window(dc);
    int number = f;
    const struct icd *icd = icd_of_format(dc, &number);
    if (w ? now && now != f : icd == icd_get(dc))
        return fail(ERROR_INVALID_PIXEL_FORMAT);
    if (now == f)
        return TRUE;
    SetLastError(0);
    if (!icd || !icd->SetPixelFormat(dc, number))
        return GetLastError() ? FALSE : fail(ERROR_INVALID_PIXEL_FORMAT);
    return w ? SetPropA(w, prop, (HANDLE)(INT_PTR)f) : set_bitmap_format(dc, f);
}
