/* OPENGL32.DLL: contexts, buffers and layers (docs/cleanroom/opengl.md
 * "Contexts").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "opengl32.h"

struct context {
    HGLRC h;                            /* 0: free */
    DWORD drv;                          /* the driver's context */
    const struct icd *icd;
    int format;
    HDC dc;                             /* while current */
    DWORD thread;                       /* where it is current, 0: nowhere */
    glproc table[GL_ENTRIES];           /* the driver's table, a copy */
};
#define TIB_TLS 0x88                    /* TlsAlloc's slots in the thread's block (fs:), as on Windows 95 and 98 */

static struct context **list;           /* a context stays where it is */
static unsigned count, uses;
CRITICAL_SECTION gl_lock;
static DWORD current_slot = TLS_OUT_OF_INDEXES, table_slot = TLS_OUT_OF_INDEXES;

static struct context *current(void)
{
    DWORD e = GetLastError();           /* which TlsGetValue sets to 0 */
    struct context *c = TlsGetValue(current_slot);
    SetLastError(e);
    return c;
}

/* with the lock */
static struct context *find(HGLRC h)
{
    unsigned i = LOWORD((DWORD)(UINT_PTR)h);
    return h && i < count && list[i]->h == h ? list[i] : NULL;
}

/* ---- the table of the thread */

static void use_table(struct context *c)
{
    TlsSetValue(table_slot, c ? (void *)((INT_PTR)c->table - (INT_PTR)gl_none) : NULL);
}

static void copy_table(struct context *c, const struct gl_table *t)
{
    int n = t ? imin(t->n, GL_ENTRIES) : 0;
    for (int i = 0; i < GL_ENTRIES; i++)
        c->table[i] = i < n && t->f[i] ? t->f[i] : gl_none[i];
}

/* a driver changes its table: at any time, also inside of DrvSetContext */
static void CALLBACK new_table(const struct gl_table *t)
{
    struct context *c = current();
    if (c)
        copy_table(c, t);
}

/* ---- contexts */

EXPORT HGLRC WINAPI wglCreateLayerContext(HDC dc, int layer)
{
    int f = window_format(dc), number = f;
    const struct icd *icd = f ? icd_of_format(dc, &number) : NULL;
    if (!icd) {
        fail(GetObjectType(dc) ? ERROR_INVALID_PIXEL_FORMAT : ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (layer && !icd->CreateLayerContext) {
        fail(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    DWORD drv = icd->CreateContextFormat ? icd->CreateContextFormat(dc, number) : icd->CreateLayerContext ? icd->CreateLayerContext(dc, layer) : icd->CreateContext(dc);
    if (!drv)
        return NULL;
    HGLRC h = NULL;
    EnterCriticalSection(&gl_lock);
    unsigned i = 0;
    while (i < count && list[i]->h)
        i++;
    if (i == count && i < 0xFFFF) {
        struct context **l = mem_alloc((count + 1) * sizeof *l), *c = mem_alloc(sizeof *c);
        if (l && c) {
            memcpy(l, list, count * sizeof *l);
            l[count++] = c;
            mem_free(list);
            list = l;
        } else {
            mem_free(l);
            mem_free(c);
        }
    }
    if (i < count) {
        struct context *c = list[i];
        /* a handle does not come back soon: the high word counts */
        uses = uses % 0x7FFF + 1;
        c->h = h = (HGLRC)(UINT_PTR)(uses << 16 | i);
        c->drv = drv;
        c->icd = icd;
        c->format = f;
        c->dc = NULL;
        c->thread = 0;
        copy_table(c, NULL);
    }
    LeaveCriticalSection(&gl_lock);
    if (!h) {
        icd->DeleteContext(drv);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    }
    return h;
}
EXPORT HGLRC WINAPI wglCreateContext(HDC dc) { return wglCreateLayerContext(dc, 0); }

static void release(struct context *c)
{
    use_table(NULL);
    c->icd->ReleaseContext(c->drv);
    TlsSetValue(current_slot, NULL);
    c->dc = NULL;
    c->thread = 0;
}

EXPORT BOOL WINAPI wglMakeCurrent(HDC dc, HGLRC h)
{
    struct context *old = current(), *c;
    if (!h) {
        if (old)
            release(old);
        return TRUE;
    }
    if (!GetObjectType(dc))
        return fail(ERROR_INVALID_HANDLE);
    int f = window_format(dc);
    DWORD me = GetCurrentThreadId(), error = 0;
    EnterCriticalSection(&gl_lock);
    c = find(h);
    if (!c)
        error = ERROR_INVALID_HANDLE;
    else if (c->thread && c->thread != me)
        error = ERROR_BUSY;
    else if (c->format != f)
        error = ERROR_INVALID_PIXEL_FORMAT;
    else
        c->thread = me;                 /* from here on no other thread takes or deletes it */
    LeaveCriticalSection(&gl_lock);
    if (error)
        return fail(error);
    if (old)
        release(old);
    c->thread = me;
    c->dc = dc;
    TlsSetValue(current_slot, c);
    const struct gl_table *t = c->icd->SetContext(dc, c->drv, new_table);
    if (!t) {
        TlsSetValue(current_slot, NULL);
        c->dc = NULL;
        c->thread = 0;
        return GetLastError() ? FALSE : fail(ERROR_INVALID_FUNCTION);
    }
    copy_table(c, t);
    use_table(c);
    return TRUE;
}

EXPORT BOOL WINAPI wglDeleteContext(HGLRC h)
{
    DWORD error = 0;
    EnterCriticalSection(&gl_lock);
    struct context *c = find(h);
    if (!c)
        error = ERROR_INVALID_HANDLE;
    else if (c->thread && c->thread != GetCurrentThreadId())
        error = ERROR_BUSY;
    else
        c->thread = GetCurrentThreadId();
    LeaveCriticalSection(&gl_lock);
    if (error)
        return fail(error);
    if (c == current())
        release(c);
    BOOL r = c->icd->DeleteContext(c->drv);
    c->thread = 0;
    if (r)
        c->h = NULL;
    return r;
}

EXPORT HGLRC WINAPI wglGetCurrentContext(void)
{
    struct context *c = current();
    return c ? c->h : NULL;
}
EXPORT HDC WINAPI wglGetCurrentDC(void)
{
    struct context *c = current();
    return c ? c->dc : NULL;
}

/* two contexts for the driver; 0: one of them is none */
static int two(HGLRC a, HGLRC b, struct context **x, struct context **y)
{
    EnterCriticalSection(&gl_lock);
    *x = find(a);
    *y = find(b);
    LeaveCriticalSection(&gl_lock);
    return *x && *y;
}

EXPORT BOOL WINAPI wglShareLists(HGLRC a, HGLRC b)
{
    struct context *x, *y;
    if (!two(a, b, &x, &y))
        return fail(ERROR_INVALID_HANDLE);
    if (x == y || x->icd != y->icd || !x->icd->ShareLists)      /* the same twice: drivers hang */
        return fail(ERROR_INVALID_PARAMETER);
    return x->icd->ShareLists(x->drv, y->drv);
}

EXPORT BOOL WINAPI wglCopyContext(HGLRC from, HGLRC to, UINT mask)
{
    struct context *x, *y;
    if (!two(from, to, &x, &y) || y->thread)
        return fail(ERROR_INVALID_HANDLE);
    if (x == y || x->icd != y->icd || !x->icd->CopyContext)
        return fail(ERROR_INVALID_PARAMETER);
    return x->icd->CopyContext(x->drv, y->drv, mask);
}

EXPORT PROC WINAPI wglGetProcAddress(LPCSTR name)
{
    struct context *c = current();
    if (!c) {
        fail(ERROR_INVALID_HANDLE);
        return NULL;
    }
    PROC p = c->icd->GetProcAddress ? c->icd->GetProcAddress(name) : NULL;
    if (!p)
        SetLastError(ERROR_PROC_NOT_FOUND);
    return p;
}

EXPORT PROC WINAPI wglGetDefaultProcAddress(LPCSTR name)
{
    fail(ERROR_PROC_NOT_FOUND);         /* as Windows 98: it knows none */
    return NULL;
}

/* ---- buffers */

/* what a swap needs; NULL: there is nothing to do, *r is the answer */
static __attribute__((noinline)) const struct icd *swap_driver(HDC dc, BOOL *r)
{
    if (GetObjectType(dc) == OBJ_MEMDC) {
        *r = TRUE;
        return NULL;
    }
    int f = window_format(dc);
    const struct icd *icd = f ? icd_of_format(dc, &f) : NULL;
    if (!icd) {
        *r = fail(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return icd;
}

/* What the thread has drawn is to be in the picture. Inline: ATI's
 * glFinish only sends what is left when its caller is within 256 bytes of
 * wglSwapBuffers or wglSwapLayerBuffers, and waits for the chip for others
 * (docs/cleanroom/opengl.md "Contexts"). */
static inline __attribute__((always_inline)) void finish(void)
{
    struct context *c = current();
    if (c)
        c->table[GL_Finish]();
}

EXPORT BOOL WINAPI wglSwapBuffers(HDC dc)
{
    BOOL r;
    const struct icd *icd = swap_driver(dc, &r);
    if (!icd)
        return r;
    finish();
    return icd->SwapBuffers(dc);
}

EXPORT BOOL WINAPI wglSwapLayerBuffers(HDC dc, UINT planes)
{
    BOOL r;
    const struct icd *icd = swap_driver(dc, &r);
    if (!icd)
        return r;
    finish();
    if (icd->SwapLayerBuffers)
        return icd->SwapLayerBuffers(dc, planes);
    return (planes & WGL_SWAP_MAIN_PLANE) ? icd->SwapBuffers(dc) : fail(ERROR_INVALID_PARAMETER);
}

EXPORT DWORD WINAPI wglSwapMultipleBuffers(UINT n, const WGLSWAP *s)
{
    DWORD done = 0;
    if (n > WGL_SWAPMULTIPLE_MAX)
        return fail(ERROR_INVALID_PARAMETER);
    for (UINT i = 0; i < n; i++)
        if (wglSwapLayerBuffers(s[i].hdc, s[i].uiFlags))
            done |= 1u << i;
    return done;
}

/* ---- layers: overlays and underlays, bReserved has their number */

static const struct icd *layer_driver(HDC dc, int f, int layer)
{
    PIXELFORMATDESCRIPTOR d;
    if (!wglDescribePixelFormat(dc, f, sizeof d, &d))
        return NULL;
    if ((layer > 0 && layer <= (d.bReserved & 15)) || (layer < 0 && -layer <= d.bReserved >> 4))
        return icd_of_format(dc, &f);
    fail(ERROR_INVALID_PARAMETER);
    return NULL;
}

EXPORT BOOL WINAPI wglDescribeLayerPlane(HDC dc, int f, int layer, UINT n, LPLAYERPLANEDESCRIPTOR d)
{
    const struct icd *icd = layer_driver(dc, f, layer);
    return icd && icd->DescribeLayerPlane && icd->DescribeLayerPlane(dc, f, layer, n, d);
}

EXPORT int WINAPI wglSetLayerPaletteEntries(HDC dc, int layer, int first, int n, const COLORREF *c)
{
    const struct icd *icd = layer_driver(dc, window_format(dc), layer);
    return icd && icd->SetLayerPaletteEntries ? icd->SetLayerPaletteEntries(dc, layer, first, n, c) : 0;
}

EXPORT int WINAPI wglGetLayerPaletteEntries(HDC dc, int layer, int first, int n, COLORREF *c)
{
    const struct icd *icd = layer_driver(dc, window_format(dc), layer);
    return icd && icd->GetLayerPaletteEntries ? icd->GetLayerPaletteEntries(dc, layer, first, n, c) : 0;
}

EXPORT BOOL WINAPI wglRealizeLayerPalette(HDC dc, int layer, BOOL on)
{
    const struct icd *icd = layer_driver(dc, window_format(dc), layer);
    return icd && icd->RealizeLayerPalette && icd->RealizeLayerPalette(dc, layer, on);
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    struct context *c;
    switch (why) {
    case DLL_PROCESS_ATTACH:
        current_slot = TlsAlloc();
        table_slot = TlsAlloc();
        if (current_slot == TLS_OUT_OF_INDEXES || table_slot == TLS_OUT_OF_INDEXES)
            return FALSE;
        gl_slot = TIB_TLS + 4 * table_slot;
        InitializeCriticalSection(&gl_lock);
        break;
    case DLL_THREAD_DETACH:             /* the context is free for others */
        c = TlsGetValue(current_slot);
        if (c)
            release(c);
        break;
    case DLL_PROCESS_DETACH:
        if (!r) {                       /* unloaded, not the end of the process */
            TlsFree(current_slot);
            TlsFree(table_slot);
            DeleteCriticalSection(&gl_lock);
        }
        break;
    }
    return TRUE;
}
