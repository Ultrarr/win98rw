/* RMTEST.EXE - Direct3D Retained Mode checks for win98rw's D3DRM.DLL and
 * D3DXOF.DLL (stage DX-9): the interfaces, frames (positions relative to
 * other frames, orientation, rotation, velocity, move callbacks, LookAt,
 * Tick), mesh builders built by hand and loaded from a .X file in memory,
 * frames loaded from a .X file, and pixels rendered by D3DIM through a
 * device on a system memory surface: the scene background, a lit face
 * (directional and ambient light), a textured face, the depth test, a
 * cube with two materials seen from two sides; then a device on a window
 * (clipper) and Update.
 *
 * Imports only D3DRM, DDRAW, USER32, GDI32 and KERNEL32 and runs on
 * Windows 98 too, for comparison: there it writes RMTEST.LOG instead of
 * the debug console. "RMTEST /T" runs the checks and exits; without /T it
 * also shows the cube turning in a window for a few seconds.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <ddraw.h>
#include <d3drm.h>

void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *p++ = (char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

static int on_w98rw, test_mode;
static HANDLE logf = INVALID_HANDLE_VALUE;
static HWND win;

static void out(const char *s)
{
    if (on_w98rw)
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    if (logf != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(logf, s, (DWORD)lstrlenA(s), &w, NULL);
    }
}

static char summary[1024];
static int summary_len;

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "RMTEST: ");
    wvsprintfA(b + 8, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
    if (b[8] == 'F' || b[8] == 'P') {  /* FAIL, PASS */
        int n = lstrlenA(b);
        if (summary_len + n < (int)sizeof summary) {
            memcpy(summary + summary_len, b, (size_t)n);
            summary_len += n;
        }
    }
}

static void finish(int code)
{
    if (on_w98rw && summary_len) {
        DWORD w;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, (DWORD)summary_len, &w, NULL);
    }
    if (logf != INVALID_HANDLE_VALUE)
        CloseHandle(logf);
    ExitProcess((UINT)code);
}

static int check_no;
#define CHECK(cond, ...) do { check_no++; if (!(cond)) fail_at(check_no, __LINE__, __VA_ARGS__); } while (0)
#define HR(call, want) do { HRESULT hr_ = (call); check_no++; if (hr_ != (want)) fail_hr(check_no, __LINE__, #call, hr_, want); } while (0)

static void fail_at(int n, int line, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (line %d): %s", n, line, b);
    finish(n);
}

static void fail_hr(int n, int line, const char *what, HRESULT got, HRESULT want)
{
    fail_at(n, line, "%s returned %x, want %x", what, (unsigned)got, (unsigned)want);
}

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 200 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++)
        DispatchMessageA(&m);
}

static float fabsf_(float v) { return v < 0 ? -v : v; }
static int close_to(float a, float b) { return fabsf_(a - b) < 0.01f; }
/* thousandths, for messages (wvsprintf has no %f) */
static int k(float v) { return (int)(v * 1000.0f + (v < 0 ? -0.5f : 0.5f)); }

static D3DVECTOR vec(float x, float y, float z)
{
    D3DVECTOR v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

#define VEC_IS(v, X, Y, Z, what) \
    CHECK(close_to((v).x, X) && close_to((v).y, Y) && close_to((v).z, Z), "%s = %d %d %d / 1000", what, k((v).x), k((v).y), k((v).z))

static IDirect3DRM *rm;
static IDirect3DRM3 *rm3;

/* ------------------------------------------------------------- interfaces */

static void t_interfaces(void)
{
    IDirect3DRM2 *rm2 = NULL;
    IUnknown *u = NULL;
    HR(Direct3DRMCreate(&rm), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IDirect3DRM2, (void **)&rm2), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IDirect3DRM3, (void **)&rm3), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IUnknown, (void **)&u), D3DRM_OK);
    CHECK(u == (IUnknown *)rm, "IUnknown is the first interface");
    IUnknown_Release(u);
    IDirect3DRM2_Release(rm2);

    D3DVECTOR a = vec(3, 0, 4), b = vec(0, 1, 0), c;
    CHECK(D3DRMVectorNormalize(&a) == &a, "D3DRMVectorNormalize");
    VEC_IS(a, 0.6f, 0, 0.8f, "normalized");
    D3DRMVectorCrossProduct(&c, &a, &b);
    VEC_IS(c, -0.8f, 0, 0.6f, "cross product");
    note("interfaces: ok");
}

/* ----------------------------------------------------------------- frames */

static int moves;
static float moved_by;
static void __cdecl move_cb(IDirect3DRMFrame3 *f, void *ctx, D3DVALUE delta)
{
    moves++;
    moved_by = delta;
    CHECK(ctx == (void *)&moves, "move callback context");
}

static void t_frames(void)
{
    IDirect3DRMFrame3 *scene = NULL, *a = NULL, *b = NULL, *c = NULL, *t = NULL, *parent = NULL;
    D3DVECTOR v, up;
    D3DRMMATRIX4D m;

    HR(IDirect3DRM3_CreateFrame(rm3, NULL, &scene), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &a), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, a, &b), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetParent(b, &parent), D3DRM_OK);
    CHECK(parent == a, "parent");
    IDirect3DRMFrame3_Release(parent);

    /* positions: relative to the parent, to another frame, to the world */
    HR(IDirect3DRMFrame3_SetPosition(a, scene, 1, 2, 3), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(b, a, 1, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(b, scene, &v), D3DRM_OK);
    VEC_IS(v, 2, 2, 3, "position in the scene");
    HR(IDirect3DRMFrame3_GetPosition(b, NULL, &v), D3DRM_OK);
    VEC_IS(v, 2, 2, 3, "position in the world");
    HR(IDirect3DRMFrame3_GetPosition(b, a, &v), D3DRM_OK);
    VEC_IS(v, 1, 0, 0, "position in the parent");
    HR(IDirect3DRMFrame3_SetPosition(b, NULL, 0, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(b, a, &v), D3DRM_OK);
    VEC_IS(v, -1, -2, -3, "world origin in the parent");

    /* orientation: the rows of the transform are right, up, direction */
    HR(IDirect3DRMFrame3_SetOrientation(a, NULL, -12, -16, 15, 9, 12, 20), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetOrientation(a, NULL, &v, &up), D3DRM_OK);
    VEC_IS(v, -0.48f, -0.64f, 0.6f, "direction");
    VEC_IS(up, 0.36f, 0.48f, 0.8f, "up");
    HR(IDirect3DRMFrame3_GetTransform(a, NULL, m), D3DRM_OK);
    CHECK(close_to(m[0][0], 0.8f) && close_to(m[0][1], -0.6f) && close_to(m[0][2], 0), "right row %d %d %d",
          k(m[0][0]), k(m[0][1]), k(m[0][2]));
    CHECK(close_to(m[3][0], 1) && close_to(m[3][1], 2) && close_to(m[3][2], 3), "translation row");
    HR(IDirect3DRMFrame3_SetOrientation(a, NULL, 0, 1, 0, 0, 1, 0), D3DRMERR_BADVALUE);
    /* b's orientation follows its parent */
    HR(IDirect3DRMFrame3_GetOrientation(b, NULL, &v, &up), D3DRM_OK);
    VEC_IS(v, -0.48f, -0.64f, 0.6f, "child direction");
    HR(IDirect3DRMFrame3_GetOrientation(b, a, &v, &up), D3DRM_OK);
    VEC_IS(v, 0, 0, 1, "child direction in the parent");

    /* rotation, velocity and move callbacks */
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &c), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetRotation(c, scene, 0, 1, 0, 1.5707963f), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddMoveCallback(c, move_cb, &moves, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_Move(scene, 1.0f), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetOrientation(c, scene, &v, &up), D3DRM_OK);
    CHECK(close_to(fabsf_(v.x), 1) && close_to(v.y, 0) && close_to(v.z, 0), "turned direction %d %d %d", k(v.x), k(v.y), k(v.z));
    VEC_IS(up, 0, 1, 0, "up after turning about it");
    CHECK(moves == 1 && close_to(moved_by, 1.0f), "move callback: %d calls", moves);
    HR(IDirect3DRMFrame3_SetRotation(c, scene, 0, 1, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(c, scene, 0, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetVelocity(c, scene, 1, 0, 0.5f, FALSE), D3DRM_OK);
    HR(IDirect3DRMFrame3_Move(c, 2.0f), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(c, scene, &v), D3DRM_OK);
    VEC_IS(v, 2, 0, 1, "position after moving");
    CHECK(moves == 2 && close_to(moved_by, 2.0f), "move callback: %d calls", moves);
    HR(IDirect3DRMFrame3_DeleteMoveCallback(c, move_cb, &moves), D3DRM_OK);
    HR(IDirect3DRMFrame3_Move(c, 1.0f), D3DRM_OK);
    CHECK(moves == 2, "deleted move callback called");
    HR(IDirect3DRMFrame3_GetVelocity(c, scene, &v, FALSE), D3DRM_OK);
    VEC_IS(v, 1, 0, 0.5f, "velocity");

    /* LookAt: the direction points at the target, the up vector stays
     * as close to the reference's y axis as it can */
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &t), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(t, scene, 4, 0, 1), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetVelocity(c, scene, 0, 0, 0, FALSE), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(c, scene, 1, 0, 1), D3DRM_OK);
    HR(IDirect3DRMFrame3_LookAt(c, t, scene, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetOrientation(c, scene, &v, &up), D3DRM_OK);
    VEC_IS(v, 1, 0, 0, "LookAt direction");
    VEC_IS(up, 0, 1, 0, "LookAt up");

    IDirect3DRMFrame3_Release(t);
    IDirect3DRMFrame3_Release(c);
    IDirect3DRMFrame3_Release(b);
    IDirect3DRMFrame3_Release(a);
    IDirect3DRMFrame3_Release(scene);
    note("frames: ok");
}

/* -------------------------------------------------------------- .X files */

/* a mesh builder's file starts with a version 1.0 Header (as on Windows) */
static const char cube_x[] =
    "xof 0302txt 0032\n"
    "Header { 1; 0; 1; }\n"
    "Mesh Cube {\n"
    " 8;\n"
    " -1.0;-1.0;-1.0;, -1.0;1.0;-1.0;, 1.0;1.0;-1.0;, 1.0;-1.0;-1.0;,\n"
    " -1.0;-1.0;1.0;, -1.0;1.0;1.0;, 1.0;1.0;1.0;, 1.0;-1.0;1.0;;\n"
    " 6;\n"
    " 4;0,1,2,3;, 4;7,6,5,4;, 4;4,5,1,0;, 4;3,2,6,7;, 4;1,5,6,2;, 4;4,0,3,7;;\n"
    " MeshMaterialList {\n"
    "  2; 6; 0,1,1,1,1,1;;\n"
    "  Material RedMat { 1.0;0.0;0.0;1.0;; 0.0; 0.0;0.0;0.0;; 0.0;0.0;0.0;; }\n"
    "  Material GreenMat { 0.0;1.0;0.0;1.0;; 0.0; 0.0;0.0;0.0;; 0.0;0.0;0.0;; }\n"
    " }\n"
    "}\n";

static const char frame_x[] =
    "xof 0302txt 0032\n"
    "Header { 1; 0; 1; }\n"
    "Frame Box {\n"
    " FrameTransformMatrix {\n"
    "  1.0,0.0,0.0,0.0, 0.0,1.0,0.0,0.0, 0.0,0.0,1.0,0.0, 0.0,3.0,0.0,1.0;;\n"
    " }\n"
    " Mesh Tri {\n"
    "  3; 0.0;0.0;0.0;, 0.0;1.0;0.0;, 1.0;0.0;0.0;;\n"
    "  1; 3;0,1,2;;\n"
    " }\n"
    "}\n";

static IDirect3DRMMeshBuilder3 *load_cube(void)
{
    IDirect3DRMMeshBuilder3 *mb = NULL;
    D3DRMLOADMEMORY mem = { (void *)cube_x, sizeof cube_x - 1 };
    D3DRMBOX box;
    HR(IDirect3DRM3_CreateMeshBuilder(rm3, &mb), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_Load(mb, &mem, NULL, D3DRMLOAD_FROMMEMORY, NULL, NULL), D3DRM_OK);
    CHECK(IDirect3DRMMeshBuilder3_GetVertexCount(mb) == 8, "cube vertices: %d",
          (int)IDirect3DRMMeshBuilder3_GetVertexCount(mb));
    CHECK(IDirect3DRMMeshBuilder3_GetFaceCount(mb) == 6, "cube faces: %d",
          (int)IDirect3DRMMeshBuilder3_GetFaceCount(mb));
    HR(mb->lpVtbl->GetBox(mb, &box), D3DRM_OK);
    CHECK(close_to(box.min.x, -1) && close_to(box.max.z, 1), "cube box");
    return mb;
}

static void t_xfile(void)
{
    IDirect3DRMFrame3 *scene = NULL, *box = NULL;
    IDirect3DRMFrameArray *kids = NULL;
    IDirect3DRMMeshBuilder3 *mb = load_cube();
    D3DRMLOADMEMORY mem = { (void *)frame_x, sizeof frame_x - 1 };
    D3DVECTOR v;
    DWORD n = 0;

    IDirect3DRMMeshBuilder3_Release(mb);
    HR(IDirect3DRM3_CreateFrame(rm3, NULL, &scene), D3DRM_OK);
    HR(IDirect3DRMFrame3_Load(scene, &mem, NULL, D3DRMLOAD_FROMMEMORY, NULL, NULL), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetChildren(scene, &kids), D3DRM_OK);
    CHECK(IDirect3DRMFrameArray_GetSize(kids) == 1, "loaded frames: %d", (int)IDirect3DRMFrameArray_GetSize(kids));
    IDirect3DRMFrame *box1 = NULL;
    HR(IDirect3DRMFrameArray_GetElement(kids, 0, &box1), D3DRM_OK);
    HR(IDirect3DRMFrame_QueryInterface(box1, &IID_IDirect3DRMFrame3, (void **)&box), D3DRM_OK);
    IDirect3DRMFrame_Release(box1);
    HR(IDirect3DRMFrame3_GetPosition(box, scene, &v), D3DRM_OK);
    VEC_IS(v, 0, 3, 0, "loaded frame position");
    HR(IDirect3DRMFrame3_GetVisuals(box, &n, NULL), D3DRM_OK);
    CHECK(n == 1, "loaded frame visuals: %d", (int)n);
    IDirect3DRMFrame3_Release(box);
    IDirect3DRMFrameArray_Release(kids);
    IDirect3DRMFrame3_Release(scene);
    note(".X files: ok");
}

/* --------------------------------------------------------------- pictures */

#define W 128
#define H 128

static IDirectDraw *dd;
static IDirectDrawSurface *target;
static IDirect3DRMDevice3 *dev;
static IDirect3DRMViewport2 *vp;
static IDirect3DRMFrame3 *scene, *camera, *obj, *lightf;

static IDirectDrawSurface *mk_target(void)
{
    DDSURFACEDESC d;
    IDirectDrawSurface *s = NULL;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = W;
    d.dwHeight = H;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_RGB;
    d.ddpfPixelFormat.dwRGBBitCount = 16;
    d.ddpfPixelFormat.dwRBitMask = 0xF800;
    d.ddpfPixelFormat.dwGBitMask = 0x7E0;
    d.ddpfPixelFormat.dwBBitMask = 0x1F;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

/* a pixel of the target as 8-bit r, g, b */
static void px(int x, int y, int *r, int *g, int *b)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_Lock(target, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    WORD p = *(WORD *)((BYTE *)d.lpSurface + y * d.lPitch + x * 2);
    IDirectDrawSurface_Unlock(target, NULL);
    *r = (p >> 11) * 255 / 31;
    *g = ((p >> 5) & 63) * 255 / 63;
    *b = (p & 31) * 255 / 31;
}

/* the pixel is within tol of r, g, b */
#define PX_IS(x, y, R, G, B, tol, what) do { int r_, g_, b_; px(x, y, &r_, &g_, &b_); \
    CHECK(r_ - (R) <= (tol) && (R) - r_ <= (tol) && g_ - (G) <= (tol) && (G) - g_ <= (tol) \
          && b_ - (B) <= (tol) && (B) - b_ <= (tol), "%s: pixel %d,%d is %d %d %d, want %d %d %d", \
          what, x, y, r_, g_, b_, R, G, B); } while (0)

static void draw(void)
{
    HR(IDirect3DRMViewport2_Clear(vp, D3DRMCLEAR_ALL), D3DRM_OK);
    HR(IDirect3DRMViewport2_Render(vp, scene), D3DRM_OK);
    HR(IDirect3DRMDevice3_Update(dev), D3DRM_OK);
}

/* a square of side 2s at depth z facing the camera (clockwise as seen
 * from it), with texture coordinates from the top left corner */
static IDirect3DRMMeshBuilder3 *square(float s, float z, float r, float g, float b)
{
    IDirect3DRMMeshBuilder3 *mb = NULL;
    D3DVECTOR v[4] = { vec(-s, -s, z), vec(-s, s, z), vec(s, s, z), vec(s, -s, z) };
    D3DVECTOR n[1] = { vec(0, 0, -1) };
    DWORD faces[] = { 4, 0, 0, 1, 0, 2, 0, 3, 0, 0 };
    HR(IDirect3DRM3_CreateMeshBuilder(rm3, &mb), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_AddFaces(mb, 4, v, 1, n, faces, NULL), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetColorRGB(mb, r, g, b), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetTextureCoordinates(mb, 0, 0, 1), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetTextureCoordinates(mb, 1, 0, 0), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetTextureCoordinates(mb, 2, 1, 0), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetTextureCoordinates(mb, 3, 1, 1), D3DRM_OK);
    return mb;
}

static void show(IDirect3DRMMeshBuilder3 *mb) { HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)mb), D3DRM_OK); }
static void hide(IDirect3DRMMeshBuilder3 *mb) { HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)mb), D3DRM_OK); }

static void t_pictures(void)
{
    IDirect3DRMLight *sun = NULL, *amb = NULL;
    IDirect3DRMTexture3 *tex = NULL;
    IDirect3DRMFrame3 *back = NULL;
    D3DRMVECTOR4D sp;
    D3DVECTOR o = vec(0, 0, 0);

    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    target = mk_target();
    HR(IDirect3DRM3_CreateDeviceFromSurface(rm3, NULL, dd, target, 0, &dev), D3DRM_OK);
    CHECK(IDirect3DRMDevice3_GetWidth(dev) == W && IDirect3DRMDevice3_GetHeight(dev) == H, "device size");

    HR(IDirect3DRM3_CreateFrame(rm3, NULL, &scene), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &camera), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &obj), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &lightf), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(camera, scene, 0, 0, -5), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetSceneBackgroundRGB(scene, 0, 0, 1), D3DRM_OK);
    HR(IDirect3DRM3_CreateViewport(rm3, dev, camera, 0, 0, W, H, &vp), D3DRM_OK);

    /* a white light shining along +z (at the camera's faces) and a dim
     * ambient light */
    HR(IDirect3DRM3_CreateLightRGB(rm3, D3DRMLIGHT_DIRECTIONAL, 1, 1, 1, &sun), D3DRM_OK);
    HR(IDirect3DRM3_CreateLightRGB(rm3, D3DRMLIGHT_AMBIENT, 0.2f, 0.2f, 0.2f, &amb), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddLight(lightf, sun), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddLight(scene, amb), D3DRM_OK);

    /* the background alone */
    draw();
    PX_IS(64, 64, 0, 0, 255, 16, "background");

    /* a lit red square: 2 units wide at 5 units with a front clip plane
     * 1 wide at 1 unit, so 51 of 128 pixels (38 to 89) */
    IDirect3DRMMeshBuilder3 *red = square(1, 0, 1, 0, 0);
    show(red);
    draw();
    PX_IS(64, 64, 255, 0, 0, 16, "lit face");
    PX_IS(41, 64, 255, 0, 0, 16, "lit face, left edge");
    PX_IS(35, 64, 0, 0, 255, 16, "left of the face");
    PX_IS(2, 2, 0, 0, 255, 16, "corner");
    CHECK(IDirect3DRMDevice3_GetTrianglesDrawn(dev) >= 2, "triangles drawn: %d",
          (int)IDirect3DRMDevice3_GetTrianglesDrawn(dev));
    HR(IDirect3DRMViewport2_Transform(vp, &sp, &o), D3DRM_OK);
    CHECK(sp.w > 0 && close_to(sp.x / sp.w, 64) && close_to(sp.y / sp.w, 64), "origin on the screen: %d %d / 1000",
          k(sp.x / sp.w), k(sp.y / sp.w));

    /* the light turned to +x: only the ambient light is left (0.2 x 255) */
    HR(IDirect3DRMFrame3_SetOrientation(lightf, scene, 1, 0, 0, 0, 1, 0), D3DRM_OK);
    draw();
    PX_IS(64, 64, 51, 0, 0, 16, "ambient light only");
    HR(IDirect3DRMFrame3_SetOrientation(lightf, scene, 0, 0, 1, 0, 1, 0), D3DRM_OK);

    /* the depth test: a larger green square behind, added after */
    IDirect3DRMMeshBuilder3 *green = square(2, 1, 0, 1, 0);
    show(green);
    draw();
    PX_IS(64, 64, 255, 0, 0, 16, "front face over the back one");
    PX_IS(30, 64, 0, 255, 0, 16, "back face around it");
    hide(green);
    hide(red);
    IDirect3DRMMeshBuilder3_Release(green);
    IDirect3DRMMeshBuilder3_Release(red);

    /* a texture: 8 x 8, white and green quarters, not lit */
    static DWORD texels[8 * 8];
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            texels[y * 8 + x] = ((x < 4) ^ (y < 4)) ? 0xFFFFFF : 0x00FF00;
    D3DRMIMAGE img;
    memset(&img, 0, sizeof img);
    img.width = 8;
    img.height = 8;
    img.aspectx = img.aspecty = 1;
    img.depth = 32;
    img.rgb = TRUE;
    img.bytes_per_line = 32;
    img.buffer1 = texels;
    img.red_mask = 0xFF0000;
    img.green_mask = 0xFF00;
    img.blue_mask = 0xFF;
    HR(IDirect3DRM3_CreateTexture(rm3, &img, &tex), D3DRM_OK);
    IDirect3DRMMeshBuilder3 *tq = square(1, 0, 1, 1, 1);
    HR(IDirect3DRMMeshBuilder3_SetTexture(tq, tex), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetQuality(tq, D3DRMRENDER_UNLITFLAT), D3DRM_OK);
    show(tq);
    draw();
    PX_IS(51, 51, 0, 255, 0, 24, "texture, top left");
    PX_IS(77, 51, 255, 255, 255, 24, "texture, top right");
    PX_IS(51, 77, 255, 255, 255, 24, "texture, bottom left");
    PX_IS(77, 77, 0, 255, 0, 24, "texture, bottom right");
    hide(tq);
    IDirect3DRMMeshBuilder3_Release(tq);

    /* the cube from the .X file, one red face and five green ones; then
     * turned a quarter about y, showing a green face */
    IDirect3DRMMeshBuilder3 *cube = load_cube();
    HR(IDirect3DRMMeshBuilder3_SetQuality(cube, D3DRMRENDER_UNLITFLAT), D3DRM_OK);
    show(cube);
    draw();
    PX_IS(64, 64, 255, 0, 0, 16, "cube front");
    PX_IS(66, 40, 255, 0, 0, 16, "cube front, top");
    HR(IDirect3DRMFrame3_SetOrientation(obj, scene, 1, 0, 0, 0, 1, 0), D3DRM_OK);
    draw();
    PX_IS(64, 64, 0, 255, 0, 16, "cube side");
    /* and as a child of another frame */
    hide(cube);
    HR(IDirect3DRM3_CreateFrame(rm3, obj, &back), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(back, (IUnknown *)cube), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetOrientation(back, obj, -1, 0, 0, 0, 1, 0), D3DRM_OK);
    draw();
    PX_IS(64, 64, 255, 0, 0, 16, "cube turned back by a child frame");
    HR(IDirect3DRMFrame3_DeleteChild(obj, back), D3DRM_OK);
    IDirect3DRMFrame3_Release(back);

    /* Tick moves the scenes and renders every viewport */
    HR(IDirect3DRMFrame3_SetOrientation(obj, scene, 0, 0, 1, 0, 1, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetVelocity(obj, scene, 0, 0, 5, FALSE), D3DRM_OK);
    show(cube);
    HR(IDirect3DRM3_Tick(rm3, 1.0f), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetVelocity(obj, scene, 0, 0, 0, FALSE), D3DRM_OK);
    D3DVECTOR pos;
    HR(IDirect3DRMFrame3_GetPosition(obj, scene, &pos), D3DRM_OK);
    VEC_IS(pos, 0, 0, 5, "position after Tick");
    /* 5 units further: the 2 unit wide front face at 9 units, 28 pixels */
    PX_IS(64, 64, 255, 0, 0, 16, "cube after Tick");
    PX_IS(46, 64, 0, 0, 255, 16, "beside the smaller cube");
    hide(cube);
    IDirect3DRMMeshBuilder3_Release(cube);

    IDirect3DRMTexture3_Release(tex);
    IDirect3DRMLight_Release(amb);
    IDirect3DRMLight_Release(sun);
    IDirect3DRMViewport2_Release(vp);
    IDirect3DRMDevice3_Release(dev);
    IDirect3DRMFrame3_Release(lightf);
    IDirect3DRMFrame3_Release(obj);
    IDirect3DRMFrame3_Release(camera);
    IDirect3DRMFrame3_Release(scene);
    IDirectDrawSurface_Release(target);
    note("pictures: ok");
}

/* ------------------------------------------------ a device on a window */

static void t_window(int seconds)
{
    IDirectDrawClipper *clip = NULL;
    IDirect3DRMDevice3 *wdev = NULL;
    IDirect3DRMViewport2 *wvp = NULL;
    IDirect3DRMFrame3 *sc = NULL, *cam = NULL, *f = NULL;
    IDirect3DRMLight *l = NULL;
    IDirect3DRMMeshBuilder3 *cube = load_cube();
    RECT rc;

    GetClientRect(win, &rc);
    HR(DirectDrawCreateClipper(0, &clip, NULL), DD_OK);
    HR(IDirectDrawClipper_SetHWnd(clip, 0, win), DD_OK);
    HR(IDirect3DRM3_CreateDeviceFromClipper(rm3, clip, NULL, rc.right, rc.bottom, &wdev), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, NULL, &sc), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, sc, &cam), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, sc, &f), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(cam, sc, 0, 0, -6), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetSceneBackgroundRGB(sc, 0.1f, 0.2f, 0.4f), D3DRM_OK);
    HR(IDirect3DRM3_CreateLightRGB(rm3, D3DRMLIGHT_AMBIENT, 1, 1, 1, &l), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddLight(sc, l), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(f, (IUnknown *)cube), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetRotation(f, sc, 1, 1, 0, 0.05f), D3DRM_OK);
    HR(IDirect3DRM3_CreateViewport(rm3, wdev, cam, 0, 0, rc.right, rc.bottom, &wvp), D3DRM_OK);
    HR(IDirect3DRM3_Tick(rm3, 1.0f), D3DRM_OK);
    CHECK(IDirect3DRMDevice3_GetTrianglesDrawn(wdev) > 0, "triangles drawn in the window");
    DWORD t0 = GetTickCount(), frames = 0;
    while (seconds && GetTickCount() - t0 < (DWORD)seconds * 1000) {
        HR(IDirect3DRM3_Tick(rm3, 1.0f), D3DRM_OK);
        frames++;
        pump();
    }
    if (seconds)
        note("window: %u frames in %u ms", (unsigned)frames, (unsigned)(GetTickCount() - t0));
    IDirect3DRMViewport2_Release(wvp);
    IDirect3DRMDevice3_Release(wdev);
    IDirect3DRMLight_Release(l);
    IDirect3DRMMeshBuilder3_Release(cube);
    IDirect3DRMFrame3_Release(f);
    IDirect3DRMFrame3_Release(cam);
    IDirect3DRMFrame3_Release(sc);
    IDirectDrawClipper_Release(clip);
    note("window device: ok");
}

/* ------------------------------------------------------------------- main */

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(h, m, wp, lp); }

void __stdcall start(void)
{
    on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
    const char *cmd = GetCommandLineA();
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] == 'T' || p[1] == 't'))
            test_mode = 1;
    if (!on_w98rw)
        logf = CreateFileA("RMTEST.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "rmtest";
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "rmtest", "RMTEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 240, 200,
                          NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    t_interfaces();
    t_frames();
    t_xfile();
    t_pictures();
    t_window(test_mode ? 0 : 5);
    IDirect3DRM3_Release(rm3);
    IDirect3DRM_Release(rm);
    DestroyWindow(win);
    note("%d checks", check_no);
    note("PASS");
    finish(0);
}
