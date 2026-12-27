/* OPENGL32.DLL: pixel formats (docs/cleanroom/opengl.md "Pixel formats").
 * GDI32's functions of the same names come here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"

/* The format belongs to the window: every DC of it has it, and it goes
 * with the window. */
static const char prop[] = "W98RW_PixelFormat";

static HWND dc_window(HDC dc)
{
    HWND w = WindowFromDC(dc);
    return w ? w : GetObjectType(dc) == OBJ_DC ? GetDesktopWindow() : NULL;
}

int window_format(HDC dc)
{
    HWND w = dc_window(dc);
    return w ? (int)(INT_PTR)GetPropA(w, prop) : 0;
}

EXPORT int WINAPI wglDescribePixelFormat(HDC dc, int i, UINT n, LPPIXELFORMATDESCRIPTOR d)
{
    if (!GetObjectType(dc))
        return fail(ERROR_INVALID_HANDLE);
    const struct icd *icd = icd_get(dc);
    int count = icd ? icd->DescribePixelFormat(dc, 1, 0, NULL) : 0;
    if (count <= 0)
        return fail(ERROR_INVALID_PIXEL_FORMAT);
    if (!d)
        return count;
    if (i < 1 || i > count || n < sizeof *d)
        return fail(ERROR_INVALID_PARAMETER);
    return icd->DescribePixelFormat(dc, i, sizeof *d, d) ? count : 0;
}

/* The distance of format f from the request q, -1 if it will not do. What
 * is missing altogether counts more than a slow format, that more than
 * fewer bits than asked, and more bits than asked count a little. */
static int distance(const PIXELFORMATDESCRIPTOR *q, const PIXELFORMATDESCRIPTOR *f)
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
    if ((lacks & PFD_DRAW_TO_BITMAP) && (q->dwFlags & f->dwFlags & PFD_DRAW_TO_WINDOW))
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
        if (i == 3 && (q->dwFlags & PFD_DEPTH_DONTCARE))
            continue;
        gap += ask && !has ? MISSING : ask > has ? FEWER : iabs(has - ask) / 4;
    }
    return gap;
}

EXPORT int WINAPI wglChoosePixelFormat(HDC dc, const PIXELFORMATDESCRIPTOR *q)
{
    PIXELFORMATDESCRIPTOR d;
    int n = wglDescribePixelFormat(dc, 1, 0, NULL), best = 0, least = 0;
    if (!n)
        return 0;
    if (!q)
        return fail(ERROR_INVALID_PARAMETER);
    for (int i = 1; i <= n; i++) {
        if (!wglDescribePixelFormat(dc, i, sizeof d, &d))
            continue;
        int gap = distance(q, &d);
        if (gap >= 0 && (!best || gap < least))
            best = i, least = gap;
    }
    return best ? best : fail(ERROR_INVALID_PIXEL_FORMAT);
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
    if (!w || (now && now != f))
        return fail(ERROR_INVALID_PIXEL_FORMAT);
    if (now)
        return TRUE;
    SetLastError(0);
    if (!icd_get(dc)->SetPixelFormat(dc, f))
        return GetLastError() ? FALSE : fail(ERROR_INVALID_PIXEL_FORMAT);
    return SetPropA(w, prop, (HANDLE)(INT_PTR)f);
}
