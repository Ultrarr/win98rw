/* What the parts of OPENGL32.DLL share (docs/cleanroom/opengl.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef OPENGL32_H
#define OPENGL32_H
#define _GDI32_                         /* wingdi.h's wgl functions are defined here, not imported */
#include <windows.h>
#include "../lib/mini.h"

enum {                                  /* a function's place in a driver's table */
#define GL(name, bytes) GL_##name,
#include "glfuncs.h"
#undef GL
    GL_ENTRIES
};
typedef void (WINAPI *glproc)(void);

/* ---- the functions (glstubs.c) */

extern glproc gl_none[GL_ENTRIES];      /* a thread without a context: they do nothing */
/* Where in the thread's own block (fs:) its slot is, with the distance from
 * gl_none to the table of its context: 0 in a new thread, and the functions
 * need no comparison. */
extern DWORD gl_slot;

/* ---- the driver (icd.c) */

struct gl_table {                       /* what a driver's DrvSetContext returns */
    int n;
    glproc f[GL_ENTRIES];
};
typedef void (CALLBACK *set_table)(const struct gl_table *);

struct icd {
    BOOL (APIENTRY *ValidateVersion)(ULONG);
    int (APIENTRY *DescribePixelFormat)(HDC, int, ULONG, PIXELFORMATDESCRIPTOR *);
    BOOL (APIENTRY *SetPixelFormat)(HDC, LONG);
    BOOL (APIENTRY *SwapBuffers)(HDC);
    BOOL (APIENTRY *SwapLayerBuffers)(HDC, UINT);
    DWORD (APIENTRY *CreateContext)(HDC);
    DWORD (APIENTRY *CreateLayerContext)(HDC, int);
    BOOL (APIENTRY *DeleteContext)(DWORD);
    const struct gl_table *(APIENTRY *SetContext)(HDC, DWORD, set_table);
    BOOL (APIENTRY *ReleaseContext)(DWORD);
    BOOL (APIENTRY *CopyContext)(DWORD, DWORD, UINT);
    BOOL (APIENTRY *ShareLists)(DWORD, DWORD);
    PROC (APIENTRY *GetProcAddress)(LPCSTR);
    BOOL (APIENTRY *DescribeLayerPlane)(HDC, int, int, UINT, LAYERPLANEDESCRIPTOR *);
    int (APIENTRY *SetLayerPaletteEntries)(HDC, int, int, int, const COLORREF *);
    int (APIENTRY *GetLayerPaletteEntries)(HDC, int, int, int, COLORREF *);
    BOOL (APIENTRY *RealizeLayerPalette)(HDC, int, BOOL);
    DWORD (APIENTRY *CreateContextFormat)(HDC, int);    /* W98GL.DLL's alone: it does not keep windows' formats */
};
/* the display driver's OpenGL driver, loaded for good; NULL: it has none */
const struct icd *icd_get(HDC dc);
/* the one that draws in software, W98GL.DLL (docs/cleanroom/opengl-software.md) */
const struct icd *icd_software(void);
enum { SOFTWARE_FORMATS = 24 };         /* behind the driver's */
/* whose format *f is, which becomes the number there; the caller knows that it exists */
const struct icd *icd_of_format(HDC dc, int *f);

/* ---- pixel formats (format.c) */

/* the format of the DC's window, or of the memory DC; 0 if none is set */
int window_format(HDC dc);
int WINAPI wglDescribePixelFormat(HDC dc, int i, UINT n, LPPIXELFORMATDESCRIPTOR d);

/* ---- contexts (wgl.c) */

extern CRITICAL_SECTION gl_lock;

static inline BOOL fail(DWORD error)
{
    SetLastError(error);
    return FALSE;
}
#endif
