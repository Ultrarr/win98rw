/* GLTICD.DLL: the OpenGL driver of the test display driver (W16DISP.DRV
 * names it in its answer to the escape OPENGL_GETINFO), for GLTEST. It
 * writes down every call, and it can clear a window and little else.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#define API __declspec(dllexport)

enum {                                  /* a function's place in the table */
#define GL(name, bytes) GL_##name,
#include "../w32/opengl32/glfuncs.h"
#undef GL
    GL_ENTRIES
};
struct table {
    int n;
    FARPROC f[GL_ENTRIES];
};
typedef void (CALLBACK *set_table)(const struct table *);

static char text[2048];
static int len, contexts;
static COLORREF clear, back;

static void log_call(const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    int n = wvsprintfA(b, fmt, ap);
    va_end(ap);
    if (len + n < (int)sizeof text) {
        lstrcpyA(text + len, b);
        len += n;
    }
}

/* the calls since the last time, "Name(arguments) " each */
API const char *WINAPI TestCalls(void)
{
    static char last[sizeof text];
    lstrcpyA(last, text);
    len = 0;
    text[0] = 0;
    return last;
}

/* ---- OpenGL */

static void WINAPI ClearColor(FLOAT r, FLOAT g, FLOAT b, FLOAT a)
{
    clear = RGB((int)(r * 255), (int)(g * 255), (int)(b * 255));
}
static void WINAPI Clear(UINT mask) { back = clear; log_call("glClear(%x) ", mask); }
static UINT WINAPI GetError(void) { return 0x500; }
static const char *WINAPI GetString(UINT name) { return name == 0x1F00 ? "win98rw" : NULL; }
/* ATI's driver looks where it was called from too */
static void WINAPI Finish(void)
{
    HMODULE gl = GetModuleHandleA("OPENGL32.DLL");
    int at = (int)(INT_PTR)__builtin_return_address(0);
    int a = at - (int)(INT_PTR)GetProcAddress(gl, "wglSwapBuffers"), b = at - (int)(INT_PTR)GetProcAddress(gl, "wglSwapLayerBuffers");
    log_call((a > 0 && a < 256) || (b > 0 && b < 256) ? "glFinish " : "glFinish(from elsewhere) ");
}
static void WINAPI Flush(void) { log_call("glFlush "); }
static void WINAPI NewClear(UINT mask) { log_call("NewClear(%x) ", mask); }
/* 32 bytes of arguments */
static void WINAPI Ortho(DOUBLE l, DOUBLE r, DOUBLE b, DOUBLE t, DOUBLE n, DOUBLE f)
{
    log_call("glOrtho(%d,%d,%d,%d,%d,%d) ", (int)l, (int)r, (int)b, (int)t, (int)n, (int)f);
}

static struct table table = {
    .n = GL_ENTRIES,
    .f = {
        [GL_ClearColor] = (FARPROC)ClearColor, [GL_Clear] = (FARPROC)Clear, [GL_GetError] = (FARPROC)GetError,
        [GL_GetString] = (FARPROC)GetString, [GL_Finish] = (FARPROC)Finish, [GL_Flush] = (FARPROC)Flush, [GL_Ortho] = (FARPROC)Ortho,
    },
};
static set_table change;

/* the extension: the driver gives the context another table */
static void WINAPI Change(int n)
{
    struct table t = table;
    t.n = n;
    t.f[GL_Clear] = (FARPROC)NewClear;
    change(&t);
}

/* ---- the driver's functions */

API BOOL WINAPI DrvValidateVersion(ULONG v) { log_call("Validate(%lu) ", v); return v == 7; }

API int WINAPI DrvDescribePixelFormat(HDC dc, int i, ULONG n, PIXELFORMATDESCRIPTOR *d)
{
    static const PIXELFORMATDESCRIPTOR f = {
        .nSize = sizeof f, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_GENERIC_ACCELERATED,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 16, .cRedBits = 5, .cGreenBits = 6, .cBlueBits = 5, .cDepthBits = 16,
    };
    if (d && i >= 1 && i <= 3 && n >= sizeof *d) {
        *d = f;
        d->dwFlags |= i > 1 ? PFD_DOUBLEBUFFER : 0u;
        d->cDepthBits = i == 3 ? 24 : 16;
        d->cStencilBits = i == 3 ? 8 : 0;
    }
    return 3;
}
API BOOL WINAPI DrvSetPixelFormat(HDC dc, LONG i) { log_call("SetFormat(%ld) ", i); return TRUE; }

API DWORD WINAPI DrvCreateLayerContext(HDC dc, int layer) { log_call("Create(%d) ", layer); return (DWORD)++contexts; }
API DWORD WINAPI DrvCreateContext(HDC dc) { return DrvCreateLayerContext(dc, 0); }
API BOOL WINAPI DrvDeleteContext(DWORD c) { log_call("Delete(%lu) ", c); return TRUE; }
API BOOL WINAPI DrvReleaseContext(DWORD c) { log_call("Release(%lu) ", c); return TRUE; }
API const struct table *WINAPI DrvSetContext(HDC dc, DWORD c, set_table set) { log_call("Set(%lu) ", c); change = set; return &table; }
API BOOL WINAPI DrvCopyContext(DWORD a, DWORD b, UINT mask) { log_call("Copy(%lu,%lu,%x) ", a, b, mask); return TRUE; }
API BOOL WINAPI DrvShareLists(DWORD a, DWORD b) { log_call("Share(%lu,%lu) ", a, b); return TRUE; }
API PROC WINAPI DrvGetProcAddress(LPCSTR name) { return lstrcmpA(name, "glChangeTEST") ? NULL : (PROC)Change; }

API BOOL WINAPI DrvSwapBuffers(HDC dc)
{
    RECT r;
    HBRUSH b = CreateSolidBrush(back);
    log_call("Swap ");
    GetClientRect(WindowFromDC(dc), &r);
    FillRect(dc, &r, b);
    return DeleteObject(b);
}
API BOOL WINAPI DrvSwapLayerBuffers(HDC dc, UINT planes) { log_call("SwapLayers(%x) ", planes); return planes == WGL_SWAP_MAIN_PLANE; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
