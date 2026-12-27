/* GLTEST.EXE - OPENGL32.DLL and GDI32's pixel formats with the OpenGL driver
 * of a display driver (docs/cleanroom/opengl.md): how the driver is found
 * and loaded, the choice of a format, contexts in two threads, the driver's
 * table of functions and a change of it, the order of the driver's calls
 * and the errors, which are Windows 98 SE's with real cards' drivers.
 *
 * GLTEST /T, with W98RW_DISPLAY=W16DISP.DRV and its driver GLTICD.DLL in
 * the program's directory: the test puts it into the registry itself.
 * GLTEST /T /N: a display driver without OpenGL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <GL/gl.h>
#define TEST "GLTEST"
#define TEST_SCREEN
#define TEST_CLEANUP clean()
static void clean(void);
#include "lib/test.h"

#define DRIVERS "Software\\Microsoft\\Windows\\CurrentVersion\\OpenGLdrivers"
#define NAME "W98RWGL"

enum { SOFTWARE = 24 };                         /* formats, after the driver's */

static HKEY key;
static const char *(WINAPI *calls)(void);

static void clean(void)
{
    if (key)
        RegDeleteValueA(key, NAME);
}

/* what the driver was called with since the last time */
#define CALLED(want) \
    do { \
        const char *got_ = calls(); \
        CHECK(!lstrcmpA(got_, want), "the driver got \"%s\", want \"%s\"", got_, want); \
    } while (0)
/* a call that fails with an error */
#define FAILS(call, error) \
    do { \
        SetLastError(0xBAD); \
        int r_ = (int)(INT_PTR)(call); \
        DWORD e_ = GetLastError(); \
        CHECK(!r_ && e_ == (error), "%s: %d, error %lu, want %lu", #call, r_, e_, (DWORD)(error)); \
    } while (0)

static HWND window(int x)
{
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "GLTEST", WS_POPUP | WS_VISIBLE, x, 0, 64, 48, NULL, NULL, NULL, NULL);
    CHECK(w != NULL, "a window");
    return w;
}

static PIXELFORMATDESCRIPTOR request(DWORD flags, int depth, int stencil)
{
    PIXELFORMATDESCRIPTOR d = {
        .nSize = sizeof d, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | flags, .cColorBits = 16,
        .cDepthBits = (BYTE)depth, .cStencilBits = (BYTE)stencil,
    };
    return d;
}

static void no_driver(void)
{
    PIXELFORMATDESCRIPTOR d = request(PFD_DOUBLEBUFFER, 16, 0);
    HDC dc = GetDC(window(0));
    int f = ChoosePixelFormat(dc, &d);
    CHECK(f, "ChoosePixelFormat: error %lu", GetLastError());
    CHECK(DescribePixelFormat(dc, f, sizeof d, &d) == SOFTWARE, "the formats that are drawn in software");
    CHECK((d.dwFlags & (PFD_GENERIC_FORMAT | PFD_GENERIC_ACCELERATED)) == PFD_GENERIC_FORMAT, "format %d: flags %lx", f, d.dwFlags);
    CHECK(SetPixelFormat(dc, f, &d), "SetPixelFormat");
    HGLRC rc = wglCreateContext(dc);
    CHECK(rc && wglMakeCurrent(dc, rc) && glGetString(GL_VENDOR), "a context");
    CHECK(wglDeleteContext(rc), "wglDeleteContext");
    CHECK(!GetModuleHandleA("GLTICD.DLL"), "no driver is loaded");
}

static void formats(HDC dc)
{
    PIXELFORMATDESCRIPTOR d, q;
    int f;
    CHECK(DescribePixelFormat(dc, 1, 0, NULL) == 3 + SOFTWARE, "the driver's three formats and the others");
    HMODULE m = GetModuleHandleA("GLTICD.DLL");
    CHECK(m != NULL, "the driver is loaded by the first question");
    calls = (void *)GetProcAddress(m, "TestCalls");
    CHECK(calls != NULL, "TestCalls");
    CALLED("Validate(7) ");
    memset(&d, 0, sizeof d);
    CHECK(DescribePixelFormat(dc, 3, sizeof d, &d) == 3 + SOFTWARE && d.cDepthBits == 24 && d.cStencilBits == 8, "format 3: depth %d", d.cDepthBits);
    FAILS(DescribePixelFormat(dc, 0, sizeof d, &d), ERROR_INVALID_PARAMETER);
    FAILS(DescribePixelFormat(dc, 4 + SOFTWARE, sizeof d, &d), ERROR_INVALID_PARAMETER);
    FAILS(DescribePixelFormat(dc, 1, sizeof d - 1, &d), ERROR_INVALID_PARAMETER);
    FAILS(DescribePixelFormat(NULL, 1, sizeof d, &d), ERROR_INVALID_HANDLE);
    q = request(0, 16, 0);
    CHECK((f = ChoosePixelFormat(dc, &q)) == 1, "one buffer: %d", f);
    q = request(PFD_DOUBLEBUFFER, 16, 0);
    CHECK((f = ChoosePixelFormat(dc, &q)) == 2, "two buffers: %d", f);
    q = request(PFD_DOUBLEBUFFER, 16, 8);
    CHECK((f = ChoosePixelFormat(dc, &q)) == 3, "a stencil: %d", f);
    q.iPixelType = PFD_TYPE_COLORINDEX;
    CHECK((f = ChoosePixelFormat(dc, &q)) > 3, "colour indices, which the driver has not: %d", f);
    q.iPixelType = PFD_TYPE_RGBA;

    FAILS(GetPixelFormat(dc), ERROR_INVALID_PIXEL_FORMAT);
    FAILS(wglCreateContext(dc), ERROR_INVALID_PIXEL_FORMAT);
    FAILS(SwapBuffers(dc), ERROR_INVALID_HANDLE);
    FAILS(SetPixelFormat(dc, 0, &q), ERROR_INVALID_PARAMETER);
    FAILS(SetPixelFormat(dc, 4 + SOFTWARE, &q), ERROR_INVALID_PARAMETER);
    FAILS(SetPixelFormat(NULL, 1, &q), ERROR_INVALID_HANDLE);
    CALLED("");
    CHECK(SetPixelFormat(dc, 2, &q), "SetPixelFormat");
    CHECK(SetPixelFormat(dc, 2, &q), "the same format again");
    CALLED("SetFormat(2) ");
    FAILS(SetPixelFormat(dc, 1, &q), ERROR_INVALID_PIXEL_FORMAT);
    CHECK(GetPixelFormat(dc) == 2, "GetPixelFormat");
    HDC other = GetDC(WindowFromDC(dc));
    CHECK(GetPixelFormat(other) == 2, "the format is the window's");
    ReleaseDC(WindowFromDC(dc), other);
}

struct other {
    HDC dc;
    HGLRC rc;
    int ok;
};

static DWORD WINAPI other_thread(void *p)
{
    struct other *o = p;
    SetLastError(0);
    o->ok = !wglGetCurrentContext() && glGetError() == GL_INVALID_OPERATION &&          /* its own */
            !wglMakeCurrent(o->dc, o->rc) && GetLastError() == ERROR_BUSY && !wglDeleteContext(o->rc) && GetLastError() == ERROR_BUSY;
    return 0;
}
/* it ends with a context: that one is free again */
static DWORD WINAPI leaving_thread(void *p)
{
    struct other *o = p;
    o->ok = wglMakeCurrent(o->dc, o->rc) && glGetError() == GL_INVALID_ENUM;
    return 0;
}
static void in_thread(LPTHREAD_START_ROUTINE f, struct other *o, const char *what)
{
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, f, o, 0, &id);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    CHECK(o->ok, "%s", what);
}

static void contexts(HDC dc)
{
    CHECK(glGetError() == GL_INVALID_OPERATION, "glGetError without a context");
    CHECK(!glGetString(GL_VENDOR), "glGetString without a context");
    glClear(GL_COLOR_BUFFER_BIT);
    glOrtho(0, 1, 0, 1, 0, 1);
    FAILS(wglGetProcAddress("glChangeTEST"), ERROR_INVALID_HANDLE);
    CHECK(wglMakeCurrent(dc, NULL) && wglMakeCurrent(NULL, NULL), "no context is no error");
    CALLED("");

    HGLRC a = wglCreateContext(dc), b = wglCreateContext(dc);
    CHECK(a && b && a != b, "two contexts");
    CALLED("Create(0) Create(0) ");
    FAILS(wglMakeCurrent(dc, (HGLRC)0x12345), ERROR_INVALID_HANDLE);
    FAILS(wglMakeCurrent(NULL, a), ERROR_INVALID_HANDLE);
    HWND w2 = window(100);
    HDC dc2 = GetDC(w2);
    PIXELFORMATDESCRIPTOR q = request(0, 16, 0);
    FAILS(wglMakeCurrent(dc2, a), ERROR_INVALID_PIXEL_FORMAT);
    CHECK(SetPixelFormat(dc2, 1, &q), "a format for the second window");
    FAILS(wglMakeCurrent(dc2, a), ERROR_INVALID_PIXEL_FORMAT);
    CALLED("SetFormat(1) ");
    DestroyWindow(w2);

    CHECK(wglMakeCurrent(dc, a), "wglMakeCurrent");
    CHECK(wglGetCurrentContext() == a && wglGetCurrentDC() == dc, "the current context");
    CHECK(wglMakeCurrent(dc, b), "wglMakeCurrent with another");
    CALLED("Set(1) Release(1) Set(2) ");
    CHECK(wglMakeCurrent(dc, b), "wglMakeCurrent with the same");
    CALLED("Release(2) Set(2) ");
    struct other o = { dc, b, 0 };
    in_thread(other_thread, &o, "another thread");
    o.rc = a;
    in_thread(leaving_thread, &o, "a thread that ends with a context");
    CALLED("Set(1) Release(1) ");

    /* the functions */
    CHECK(glGetError() == GL_INVALID_ENUM, "the driver's glGetError");
    CHECK(!lstrcmpA((const char *)glGetString(GL_VENDOR), "win98rw"), "the driver's glGetString");
    glOrtho(1, 2, 3, 4, 5, -6);
    CALLED("glOrtho(1,2,3,4,5,-6) ");
    glVertex3f(1, 2, 3);                /* not in the driver's table: nothing happens, the stack stays right */
    CHECK(!glIsEnabled(GL_BLEND), "a function that the driver lacks");
    glClearColor(1, 0, 1, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(SwapBuffers(dc), "SwapBuffers");
    CALLED("glClear(4000) glFinish Swap ");
    COLORREF c = GetPixel(dc, 32, 24);
    CHECK((c & 0xF8F8F8) == RGB(0xF8, 0, 0xF8), "the picture: %lx", c);
    CHECK(wglSwapLayerBuffers(dc, WGL_SWAP_MAIN_PLANE), "wglSwapLayerBuffers");
    CALLED("glFinish SwapLayers(1) ");

    /* the driver changes its table, a short one */
    void (WINAPI *change)(int) = (void *)wglGetProcAddress("glChangeTEST");
    CHECK(change != NULL, "wglGetProcAddress");
    FAILS(wglGetProcAddress("glNoSuchThing"), ERROR_PROC_NOT_FOUND);
    PROC (WINAPI *of_default)(LPCSTR) = (void *)GetProcAddress(GetModuleHandleA("OPENGL32.DLL"), "wglGetDefaultProcAddress");
    CHECK(of_default != NULL, "wglGetDefaultProcAddress");
    FAILS(of_default("glClear"), ERROR_PROC_NOT_FOUND);
    change(300);
    glClear(1);
    CALLED("NewClear(1) ");
    change(10);
    glClear(2);
    CHECK(glGetError() == GL_INVALID_OPERATION, "glGetError beyond a short table");
    CALLED("");

    /* two contexts */
    CHECK(wglShareLists(a, b), "wglShareLists");
    CHECK(wglCopyContext(b, a, 0xF), "wglCopyContext");
    CALLED("Share(1,2) Copy(2,1,f) ");
    FAILS(wglCopyContext(a, b, 0xF), ERROR_INVALID_HANDLE);         /* b is current */
    FAILS(wglShareLists(a, NULL), ERROR_INVALID_HANDLE);
    CHECK(wglDeleteContext(b) && !wglGetCurrentContext(), "the current context goes too");
    CALLED("Release(2) Delete(2) ");
    FAILS(wglDeleteContext(b), ERROR_INVALID_HANDLE);
    CHECK(wglDeleteContext(a), "wglDeleteContext");
    CALLED("Delete(1) ");
}

static void bitmaps(HDC dc)
{
    PIXELFORMATDESCRIPTOR d;
    HDC mem = CreateCompatibleDC(dc);
    CHECK(DescribePixelFormat(mem, 1, sizeof d, &d) == 3 + SOFTWARE, "the formats of a memory DC");
    FAILS(GetPixelFormat(mem), ERROR_INVALID_PIXEL_FORMAT);
    CHECK(SwapBuffers(mem), "SwapBuffers with a memory DC does nothing");
    CALLED("");
    DeleteDC(mem);
}

void WINAPI __attribute__((force_align_arg_pointer)) start(void)
{
    static const char dll[] = "GLTICD.DLL";
    test_start();
    if (has(GetCommandLineA(), 'n')) {
        no_driver();
        note("a display driver without OpenGL: PASS");
        finish(0);
    }
    CHECK(!RegCreateKeyA(HKEY_LOCAL_MACHINE, DRIVERS, &key), "the key of the drivers");
    CHECK(!RegSetValueExA(key, NAME, 0, REG_SZ, (const BYTE *)dll, sizeof dll), "the driver's value");
    HWND w = window(0);
    HDC dc = GetDC(w);
    formats(dc);
    bitmaps(dc);
    contexts(dc);
    DestroyWindow(w);
    FAILS(SwapBuffers(dc), ERROR_INVALID_HANDLE);
    note("%d checks: PASS", check_no);
    finish(0);
}
