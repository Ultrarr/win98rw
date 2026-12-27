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
#include <GL/glu.h>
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
        const char *got_ = calls(), *want_ = want; \
        while (*got_ && *got_ == *want_) \
            got_++, want_++; \
        CHECK(*got_ == *want_, "the driver got \"%.80s\", want \"%.80s\" from there", got_, want_); \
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
    glVertex3i(1, 2, 3);                /* not in the driver's table: nothing happens, the stack stays right */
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

/* wglUseFontOutlines and GLU32 (docs/cleanroom/opengl.md "Outlines", "GLU32") */
static void shapes(HDC dc)
{
    const HGLRC rc = wglCreateContext(dc);
    HMODULE icd = GetModuleHandleA("GLTICD.DLL");
    void (WINAPI *error)(UINT) = (void *)GetProcAddress(icd, "TestError");
    GLYPHMETRICSFLOAT m;
    FAILS(wglUseFontOutlinesA(dc, 'I', 1, 7, 0, 0, WGL_FONT_LINES, NULL), ERROR_INVALID_HANDLE);
    CHECK(rc && error && wglMakeCurrent(dc, rc), "a context");
    calls();
    if (!AddFontResourceA("TT\\LSANS.TTF"))
        AddFontResourceA("LSANS.TTF");
    HFONT f = CreateFontA(-20, 0, 0, 0, FW_NORMAL, 0, 0, 0, 0, 0, 0, 0, 0, "Liberation Sans"), old = SelectObject(dc, f);
    error(GL_NO_ERROR);
    CHECK(wglUseFontOutlinesA(dc, 'I', 1, 7, 0, 0, WGL_FONT_LINES, &m), "lines");
    CALLED("list7 n0,0,1000 ccw 2{83,0 83,616 166,616 166,0 83,0 } move249,0,0 end ");
    CHECK(m.gmfCellIncX > .248f && m.gmfCellIncX < .249f && m.gmfBlackBoxY > .615f && m.gmfBlackBoxY < .617f && !m.gmfCellIncY, "the metrics");
    CHECK(wglUseFontOutlinesA(dc, 'I', 1, 7, 0, 0.5f, WGL_FONT_LINES, NULL), "lines with a depth");
    CALLED("list7 n0,0,1000 ccw 2{83,0 83,616 166,616 166,0 83,0 } 2{83,0,-500 83,616,-500 166,616,-500 166,0,-500 } 1{83,0 "
           "83,0,-500 83,616 83,616,-500 166,616 166,616,-500 166,0 166,0,-500 } move249,0,0 end ");
    CHECK(wglUseFontOutlinesW(dc, 'I', 1, 7, 0, 0.5f, WGL_FONT_POLYGONS, NULL), "a solid character");
    CALLED("list7 n0,0,1000 ccw cw 7{n-1000,0,0 83,0,0 83,0,-500 83,616,-500 83,616,0 n0,1000,0 83,616,0 83,616,-500 "
           "166,616,-500 166,616,0 n1000,0,0 166,616,0 166,616,-500 166,0,-500 166,0,0 n0,-1000,0 166,0,0 166,0,-500 "
           "83,0,-500 83,0,0 } n0,0,1000 ccw 6{83,0,0 166,0,0 166,616,0 83,616,0 } n0,0,-1000 cw 6{83,0,-500 166,0,-500 "
           "166,616,-500 83,616,-500 } move249,0,0 end ");
    CHECK(wglUseFontOutlinesA(dc, 'o', 1, 7, 1, 0.5f, WGL_FONT_POLYGONS, NULL), "a round one");
    CALLED("list7 n0,0,1000 ccw cw 8{n964,267,0 460,362,0 460,362,-500 n959,-282,0 460,113,0 460,113,-500 n358,-934,0 "
           "351,-9,0 351,-9,-500 n-374,-927,0 143,-9,0 143,-9,-500 n-961,-276,0 38,117,0 38,117,-500 n-960,279,0 38,359,0 "
           "38,359,-500 n-357,934,0 144,481,0 144,481,-500 n353,936,0 358,481,0 358,481,-500 n964,267,0 460,362,0 "
           "460,362,-500 } 8{n-978,208,0 377,140,0 377,140,-500 n-980,-201,0 377,335,0 377,335,-500 n-413,-911,0 319,423,0 "
           "319,423,-500 n414,-910,0 182,423,0 182,423,-500 n977,-215,0 120,333,0 120,333,-500 n978,209,0 120,143,0 "
           "120,143,-500 n431,902,0 181,49,0 181,49,-500 n-420,908,0 317,49,0 317,49,-500 n-978,208,0 377,140,0 "
           "377,140,-500 } n0,0,1000 ccw 5{460,362,0 377,335,0 460,113,0 377,140,0 351,-9,0 317,49,0 181,49,0 } 6{358,481,0 "
           "144,481,0 182,423,0 319,423,0 377,335,0 460,362,0 } 5{351,-9,0 181,49,0 143,-9,0 120,143,0 38,359,0 120,333,0 "
           "144,481,0 182,423,0 } 4{143,-9,0 38,359,0 38,117,0 } n0,0,-1000 cw 5{460,362,-500 377,335,-500 460,113,-500 "
           "377,140,-500 351,-9,-500 317,49,-500 181,49,-500 } 6{358,481,-500 144,481,-500 182,423,-500 319,423,-500 "
           "377,335,-500 460,362,-500 } 5{351,-9,-500 181,49,-500 143,-9,-500 120,143,-500 38,359,-500 120,333,-500 "
           "144,481,-500 182,423,-500 } 4{143,-9,-500 38,359,-500 38,117,-500 } move498,0,0 end ");
    CHECK(wglUseFontOutlinesA(dc, ' ', 1, 7, 0, 0.5f, WGL_FONT_POLYGONS, NULL), "a space");
    CALLED("list7 n0,0,1000 ccw n0,0,1000 ccw n0,0,-1000 cw move249,0,0 end ");
    FAILS(wglUseFontOutlinesA(dc, 'I', 1, 7, 0, 0, 2, NULL), ERROR_NOT_ENOUGH_MEMORY);
    FAILS(wglUseFontOutlinesA(dc, 'I', 1, 7, -1, 0, WGL_FONT_LINES, NULL), ERROR_NOT_ENOUGH_MEMORY);
    FAILS(wglUseFontOutlinesA(dc, 'I', 1, 7, 0, -1, WGL_FONT_LINES, NULL), ERROR_NOT_ENOUGH_MEMORY);
    CALLED("delete7,0 delete7,0 delete7,0 ");
    DeleteObject(SelectObject(dc, old));

    static GLdouble p[8][3] = { { 0, 0, 0 }, { 4, 0, 0 }, { 4, 4, 0 }, { 0, 4, 0 }, { 1, 1, 0 }, { 3, 1, 0 }, { 3, 3, 0 }, { 1, 3, 0 } };
    HMODULE gl = GetModuleHandleA("OPENGL32.DLL");
    GLUtesselator *t = gluNewTess();
    gluTessCallback(t, GLU_TESS_BEGIN, (void *)GetProcAddress(gl, "glBegin"));
    gluTessCallback(t, GLU_TESS_VERTEX, (void *)GetProcAddress(gl, "glVertex3dv"));
    gluTessCallback(t, GLU_TESS_END, (void *)GetProcAddress(gl, "glEnd"));
    gluTessBeginPolygon(t, NULL);
    for (int i = 0; i < 8; i++) {
        if (!(i & 3))
            gluTessBeginContour(t);
        gluTessVertex(t, p[i], p[i]);
        if ((i & 3) == 3)
            gluTessEndContour(t);
    }
    gluTessEndPolygon(t);
    gluDeleteTess(t);
    CALLED("5{0,0,0 1000,1000,0 0,4000,0 1000,3000,0 4000,4000,0 3000,3000,0 4000,0,0 3000,1000,0 1000,1000,0 } "
           "4{1000,1000,0 0,0,0 4000,0,0 } ");
    GLUquadric *q = gluNewQuadric();
    gluCylinder(q, 1, 0.5, 2, 3, 1);
    gluDeleteQuadric(q);
    CALLED("8{n0,970,243 0,1000,0 0,500,2000 n840,-485,243 866,-500,0 433,-250,2000 n-840,-485,243 -866,-500,0 "
           "-433,-250,2000 n0,970,243 0,1000,0 0,500,2000 } ");
    static const BYTE in[4 * 4] = { 0, 40, 80, 120, 0, 40, 80, 120, 100, 100, 200, 200, 100, 100, 200, 200 };
    BYTE out[4];
    CHECK(!gluScaleImage(GL_LUMINANCE, 4, 4, GL_UNSIGNED_BYTE, in, 2, 2, GL_UNSIGNED_BYTE, out) && out[0] == 20 && out[1] == 100 && out[2] == 100 && out[3] == 200,
          "gluScaleImage: %d %d %d %d", out[0], out[1], out[2], out[3]);
    CHECK(!lstrcmpA((const char *)gluErrorString(GL_INVALID_ENUM), "invalid enumerant") && !gluErrorString(5), "gluErrorString");
    const wchar_t *w = gluErrorUnicodeStringEXT(GLU_OUT_OF_MEMORY);
    CHECK(w && w[0] == 'o' && lstrlenW(w) == 13, "gluErrorUnicodeStringEXT");
    CHECK(*(const char *)gluGetString(GLU_VERSION) == '1', "gluGetString");
    CHECK(wglDeleteContext(rc), "wglDeleteContext");
    error(GL_INVALID_ENUM);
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
    shapes(dc);
    DestroyWindow(w);
    FAILS(SwapBuffers(dc), ERROR_INVALID_HANDLE);
    note("%d checks: PASS", check_no);
    finish(0);
}
