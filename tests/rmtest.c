/* RMTEST.EXE - Direct3D Retained Mode checks for win98rw's D3DRM.DLL and
 * D3DXOF.DLL (stage DX-9): the interfaces, frames (positions relative to
 * other frames, orientation, rotation, velocity, move callbacks, LookAt,
 * Tick), mesh builders built by hand and loaded from a .X file in memory,
 * meshes and those made from mesh builders, frames loaded from a .X file, and pixels rendered by D3DIM through a
 * device on a system memory surface: the scene background, a lit face
 * (directional and ambient light), a textured face, the depth test, a
 * cube with two materials seen from two sides, a light's enable frame and
 * a user visual; then a device on a window (clipper) and Update.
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
#define TEST "RMTEST"
#define TEST_SCREEN
#include "lib/test.h"

static HWND win;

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
static IDirect3DRM2 *rm2;
static IDirect3DRM3 *rm3;

/* ------------------------------------------------------------- interfaces */

static void t_interfaces(void)
{
    IUnknown *u = NULL;
    HR(Direct3DRMCreate(&rm), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IDirect3DRM2, (void **)&rm2), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IDirect3DRM3, (void **)&rm3), D3DRM_OK);
    HR(IDirect3DRM_QueryInterface(rm, &IID_IUnknown, (void **)&u), D3DRM_OK);
    CHECK(u == (IUnknown *)rm, "IUnknown is the first interface");
    IUnknown_Release(u);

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

/* ---------------------------------------------------------------- meshes */

/* the group g of a mesh: its counts, colour and face data */
static void group_is(IDirect3DRMMesh *mesh, int g, unsigned nv, unsigned nf, unsigned per_face, unsigned color,
                     const unsigned *data, unsigned size, const char *what)
{
    unsigned v = 0, f = 0, p = 99, d[32], c;
    DWORD n = 32;
    HR(IDirect3DRMMesh_GetGroup(mesh, g, &v, &f, &p, &n, d), D3DRM_OK);
    CHECK(v == nv && f == nf && p == per_face && n == size, "%s: %d vertices, %d faces of %d, data %d", what, v, f, p,
          (int)n);
    for (unsigned i = 0; i < size; i++)
        CHECK(d[i] == data[i], "%s: face data %d is %d", what, i, d[i]);
    c = IDirect3DRMMesh_GetGroupColor(mesh, g);
    CHECK(c == color, "%s: colour %x", what, c);
}

static IDirect3DRMMesh *mesh_of(IDirect3DRMMeshBuilder3 *mb, unsigned groups)
{
    IDirect3DRMMesh *mesh = NULL;
    HR(IDirect3DRMMeshBuilder3_CreateMesh(mb, &mesh), D3DRM_OK);
    CHECK(IDirect3DRMMesh_GetGroupCount(mesh) == groups, "groups: %d", (int)IDirect3DRMMesh_GetGroupCount(mesh));
    return mesh;
}

/* groups added by hand and the meshes made from mesh builders: the answers
 * are those of Windows 98 SE */
static void t_meshes(void)
{
    IDirect3DRMMesh *mesh = NULL;
    IDirect3DRMMeshBuilder3 *mb = NULL;
    D3DRMGROUPINDEX id = -1;
    D3DRMVERTEX v[8];
    unsigned d[13];
    DWORD n;

    /* faces of different sizes: each starts with its number of vertices */
    unsigned mixed[] = { 3, 0, 1, 2, 4, 0, 2, 4, 3, 3, 3, 4, 5 }, tris[] = { 0, 1, 2, 2, 1, 3 };
    HR(IDirect3DRM3_CreateMesh(rm3, &mesh), D3DRM_OK);
    HR(IDirect3DRMMesh_AddGroup(mesh, 6, 3, 0, mixed, &id), D3DRM_OK);
    CHECK(id == 0, "first group: %d", (int)id);
    group_is(mesh, 0, 6, 3, 0, 0xffffffff, mixed, 13, "mixed faces");
    HR(IDirect3DRMMesh_AddGroup(mesh, 4, 2, 3, tris, &id), D3DRM_OK);
    group_is(mesh, 1, 4, 2, 3, 0xffffffff, tris, 6, "triangles");
    HR(IDirect3DRMMesh_AddGroup(mesh, 2, 0, 3, tris, &id), D3DRMERR_BADVALUE);
    CHECK(IDirect3DRMMesh_GetGroupCount(mesh) == 2, "a group without faces");
    n = 12;
    HR(IDirect3DRMMesh_GetGroup(mesh, 0, NULL, NULL, NULL, &n, d), E_INVALIDARG);
    CHECK(n == 0, "size after a small buffer: %d", (int)n);
    HR(IDirect3DRMMesh_GetGroup(mesh, 0, NULL, NULL, NULL, NULL, d), E_INVALIDARG);
    CHECK(IDirect3DRMMesh_GetGroupQuality(mesh, 0) == D3DRMRENDER_GOURAUD && !IDirect3DRMMesh_GetGroupMapping(mesh, 0),
          "a new group's quality and mapping");
    HR(IDirect3DRMMesh_SetGroupQuality(mesh, 1, D3DRMRENDER_FLAT), D3DRM_OK);
    HR(IDirect3DRMMesh_SetGroupMapping(mesh, 1, D3DRMMAP_WRAPU), D3DRM_OK);
    CHECK(IDirect3DRMMesh_GetGroupQuality(mesh, 1) == D3DRMRENDER_FLAT
          && IDirect3DRMMesh_GetGroupMapping(mesh, 1) == D3DRMMAP_WRAPU, "a group's quality and mapping");
    IDirect3DRMMesh_Release(mesh);

    HR(IDirect3DRM3_CreateMeshBuilder(rm3, &mb), D3DRM_OK);
    IDirect3DRMMesh_Release(mesh_of(mb, 0));
    /* perspective correct textures: on, but off in the older versions */
    {
        IDirect3DRMMeshBuilder *old = NULL;
        CHECK(IDirect3DRMMeshBuilder3_GetPerspective(mb) == TRUE, "perspective of a new builder");
        HR(IDirect3DRM_CreateMeshBuilder(rm, &old), D3DRM_OK);
        CHECK(IDirect3DRMMeshBuilder_GetPerspective(old) == FALSE, "perspective of a new version 1 builder");
        IDirect3DRMMeshBuilder_Release(old);
    }

    /* a quad, a triangle with another normal and one that mixes both:
     * vertices are numbered as the faces first use them, one for each pair
     * of position and normal */
    D3DVECTOR p[6] = { vec(-1, -1, 2), vec(-1, 1, 2), vec(1, 1, 2), vec(1, -1, 2), vec(9, 9, 9), vec(3, 1, 2) };
    D3DVECTOR nm[2] = { vec(0, 0, -1), vec(0, 1, 0) };
    DWORD faces[] = { 4, 0, 0, 1, 0, 2, 0, 3, 0, 3, 3, 1, 2, 1, 5, 1, 3, 3, 0, 2, 1, 5, 0, 0 };
    unsigned want[] = { 4, 0, 1, 2, 3, 3, 4, 5, 6, 3, 3, 5, 7 };
    HR(IDirect3DRMMeshBuilder3_AddFaces(mb, 6, p, 2, nm, faces, NULL), D3DRM_OK);
    HR(IDirect3DRMMeshBuilder3_SetTextureCoordinates(mb, 2, 0.25f, 0.5f), D3DRM_OK);
    mesh = mesh_of(mb, 1);
    group_is(mesh, 0, 8, 3, 0, 0xffffffff, want, 13, "without materials");
    HR(IDirect3DRMMesh_GetVertices(mesh, 0, 0, 8, v), D3DRM_OK);
    VEC_IS(v[5].position, 1, 1, 2, "a mesh's vertex");
    VEC_IS(v[5].normal, 0, 1, 0, "a mesh's normal");
    VEC_IS(v[7].position, 3, 1, 2, "a mesh's last vertex");
    CHECK(close_to(v[5].tu, 0.25f) && close_to(v[5].tv, 0.5f) && close_to(v[0].tu, 0), "a mesh's texture coordinates");
    CHECK(v[5].color == 0xffffffff, "a mesh's vertex colour: %x", (int)v[5].color);
    IDirect3DRMMesh_Release(mesh);
    IDirect3DRMMeshBuilder3_Release(mb);

    /* a group for each material, the last one first */
    unsigned green[] = { 0, 1, 2, 3, 3, 2, 4, 5, 6, 7, 1, 0, 4, 2, 1, 7, 3, 5, 6, 0 }, red[] = { 0, 1, 2, 3 };
    mb = load_cube();
    mesh = mesh_of(mb, 2);
    group_is(mesh, 0, 8, 5, 4, 0xff00ff00, green, 20, "the green faces");
    group_is(mesh, 1, 4, 1, 4, 0xffff0000, red, 4, "the red face");
    HR(IDirect3DRMMesh_GetVertices(mesh, 0, 0, 1, v), D3DRM_OK);
    VEC_IS(v[0].position, 1, -1, 1, "the green faces' first vertex");
    IDirect3DRMMesh_Release(mesh);
    IDirect3DRMMeshBuilder3_Release(mb);
    note("meshes: ok");
}

/* ------------------------------------------------------------ animations */

static const char anim_x[] =
    "xof 0302txt 0032\n"
    "Header { 1; 0; 1; }\n"
    "Frame Mover {\n"
    " FrameTransformMatrix {\n"
    "  1.0,0.0,0.0,0.0, 0.0,1.0,0.0,0.0, 0.0,0.0,1.0,0.0, 0.0,0.0,0.0,1.0;;\n"
    " }\n"
    "}\n"
    "AnimationSet Walk {\n"
    " Animation {\n"
    "  {Mover}\n"
    "  AnimationKey { 2; 2; 0; 3; 0.0, 0.0, 0.0;;, 10; 3; 0.0, 4.0, 0.0;;; }\n"
    "  AnimationOptions { 1; 1; }\n"
    " }\n"
    "}\n";

static IDirect3DRMFrame3 *loaded_frame;
static IDirect3DRMAnimationSet2 *loaded_set;
static int same_guid(const GUID *a, const GUID *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}
static void __cdecl load_cb(IDirect3DRMObject *o, REFIID iid, void *ctx)
{
    if (same_guid(iid, &IID_IDirect3DRMFrame3) && !loaded_frame)
        IDirect3DRMObject_QueryInterface(o, &IID_IDirect3DRMFrame3, (void **)&loaded_frame);
    else if (same_guid(iid, &IID_IDirect3DRMAnimationSet2) && !loaded_set)
        IDirect3DRMObject_QueryInterface(o, &IID_IDirect3DRMAnimationSet2, (void **)&loaded_set);
}

static void t_animation(void)
{
    IDirect3DRMFrame3 *scene = NULL, *f = NULL, *mover = NULL;
    IDirect3DRMAnimation2 *a = NULL, *r = NULL;
    IDirect3DRMAnimationSet2 *set = NULL;
    IDirect3DRMAnimationArray *arr = NULL;
    IDirect3DRMFrameArray *kids = NULL;
    IDirect3DRMAnimationSet *set1 = NULL;
    D3DRMLOADMEMORY mem = { (void *)anim_x, sizeof anim_x - 1 };
    D3DRMQUATERNION q;
    D3DVECTOR v, dir, up;
    char name[16];
    DWORD n;

    HR(IDirect3DRM3_CreateFrame(rm3, NULL, &scene), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &f), D3DRM_OK);

    /* position keys, linear, open: held at the ends */
    HR(IDirect3DRM3_CreateAnimation(rm3, &a), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetFrame(a, f), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetOptions(a, D3DRMANIMATION_OPEN | D3DRMANIMATION_LINEARPOSITION
            | D3DRMANIMATION_POSITION), D3DRM_OK);
    HR(IDirect3DRMAnimation2_AddPositionKey(a, 0, 0, 0, 0), D3DRM_OK);
    HR(IDirect3DRMAnimation2_AddPositionKey(a, 10, 10, 0, 0), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetTime(a, 5), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 5, 0, 0, "animation at 5");
    HR(IDirect3DRMAnimation2_SetTime(a, 20), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 10, 0, 0, "open animation after its end");
    /* closed: it loops */
    HR(IDirect3DRMAnimation2_SetOptions(a, D3DRMANIMATION_CLOSED | D3DRMANIMATION_LINEARPOSITION
            | D3DRMANIMATION_POSITION), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetTime(a, 12.5f), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 2.5f, 0, 0, "closed animation, second round");
    /* a spline passes through its keys */
    HR(IDirect3DRMAnimation2_SetOptions(a, D3DRMANIMATION_OPEN | D3DRMANIMATION_SPLINEPOSITION
            | D3DRMANIMATION_POSITION), D3DRM_OK);
    HR(IDirect3DRMAnimation2_AddPositionKey(a, 20, 10, 10, 0), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetTime(a, 10), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 10, 0, 0, "spline at a key");

    /* rotation keys: a quarter turn about y, half way at 5 */
    HR(IDirect3DRM3_CreateAnimation(rm3, &r), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetFrame(r, f), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetOptions(r, D3DRMANIMATION_OPEN | D3DRMANIMATION_LINEARPOSITION
            | D3DRMANIMATION_SCALEANDROTATION), D3DRM_OK);
    D3DVECTOR yaxis = vec(0, 1, 0);
    D3DRMQuaternionFromRotation(&q, &yaxis, 0);
    HR(IDirect3DRMAnimation2_AddRotateKey(r, 0, &q), D3DRM_OK);
    D3DRMQuaternionFromRotation(&q, &yaxis, 3.14159265f / 2);
    HR(IDirect3DRMAnimation2_AddRotateKey(r, 10, &q), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetTime(r, 10), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetOrientation(f, scene, &dir, &up), D3DRM_OK);
    CHECK(close_to(fabsf_(dir.x), 1) && close_to(dir.z, 0) && close_to(up.y, 1), "quarter turn: %d %d %d",
          k(dir.x), k(dir.y), k(dir.z));
    HR(IDirect3DRMAnimation2_SetTime(r, 5), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetOrientation(f, scene, &dir, &up), D3DRM_OK);
    CHECK(close_to(fabsf_(dir.x), 0.7071f) && close_to(dir.z, 0.7071f), "eighth turn: %d %d %d",
          k(dir.x), k(dir.y), k(dir.z));
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 10, 0, 0, "rotation keeps the position");

    /* an animation set plays its animations */
    HR(IDirect3DRM3_CreateAnimationSet(rm3, &set), D3DRM_OK);
    HR(IDirect3DRMAnimation2_SetOptions(a, D3DRMANIMATION_OPEN | D3DRMANIMATION_LINEARPOSITION
            | D3DRMANIMATION_POSITION), D3DRM_OK);
    HR(IDirect3DRMAnimationSet2_AddAnimation(set, a), D3DRM_OK);
    HR(IDirect3DRMAnimationSet2_AddAnimation(set, r), D3DRM_OK);
    HR(IDirect3DRMAnimationSet2_GetAnimations(set, &arr), D3DRM_OK);
    CHECK(IDirect3DRMAnimationArray_GetSize(arr) == 2, "animations in the set: %d",
          (int)IDirect3DRMAnimationArray_GetSize(arr));
    IDirect3DRMAnimationArray_Release(arr);
    HR(IDirect3DRMAnimationSet2_SetTime(set, 5), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(f, scene, &v), D3DRM_OK);
    VEC_IS(v, 5, 0, 0, "animation set at 5");
    HR(IDirect3DRMAnimationSet2_DeleteAnimation(set, r), D3DRM_OK);
    HR(IDirect3DRMAnimationSet2_GetAnimations(set, &arr), D3DRM_OK);
    CHECK(IDirect3DRMAnimationArray_GetSize(arr) == 1, "after DeleteAnimation: %d",
          (int)IDirect3DRMAnimationArray_GetSize(arr));
    IDirect3DRMAnimationArray_Release(arr);
    IDirect3DRMAnimationSet2_Release(set);
    HR(IDirect3DRM_CreateAnimationSet(rm, &set1), D3DRM_OK);
    IDirect3DRMAnimationSet_Release(set1);
    HR(IDirect3DRM2_CreateAnimationSet(rm2, &set1), D3DRM_OK);
    IDirect3DRMAnimationSet_Release(set1);

    /* from a .X file: the frame Mover below the parent, its animation
     * bound to it by name */
    HR(IDirect3DRM3_CreateAnimationSet(rm3, &set), D3DRM_OK);
    HR(IDirect3DRMAnimationSet2_Load(set, &mem, NULL, D3DRMLOAD_FROMMEMORY, NULL, NULL, scene), D3DRM_OK);
    n = sizeof name;
    HR(IDirect3DRMAnimationSet2_GetName(set, &n, name), D3DRM_OK);
    CHECK(!lstrcmpA(name, "Walk"), "animation set name: %s", name);
    HR(IDirect3DRMFrame3_GetChildren(scene, &kids), D3DRM_OK);
    CHECK(IDirect3DRMFrameArray_GetSize(kids) == 2, "frames after the load: %d",
          (int)IDirect3DRMFrameArray_GetSize(kids));
    IDirect3DRMFrame *m1 = NULL;
    HR(IDirect3DRMFrameArray_GetElement(kids, 1, &m1), D3DRM_OK);
    HR(IDirect3DRMFrame_QueryInterface(m1, &IID_IDirect3DRMFrame3, (void **)&mover), D3DRM_OK);
    IDirect3DRMFrame_Release(m1);
    IDirect3DRMFrameArray_Release(kids);
    n = sizeof name;
    HR(IDirect3DRMFrame3_GetName(mover, &n, name), D3DRM_OK);
    CHECK(!lstrcmpA(name, "Mover"), "loaded frame name: %s", name);
    HR(IDirect3DRMAnimationSet2_SetTime(set, 5), D3DRM_OK);
    HR(IDirect3DRMFrame3_GetPosition(mover, scene, &v), D3DRM_OK);
    VEC_IS(v, 0, 2, 0, "loaded animation at 5");
    IDirect3DRMFrame3_Release(mover);
    IDirect3DRMAnimationSet2_Release(set);

    /* IDirect3DRM::Load: the frame and the animation set as top level
     * objects, the animation bound to the frame */
    for (int version = 2; version <= 3; version++)
    {
        IID *iids[] = { (IID *)&IID_IDirect3DRMFrame3, (IID *)&IID_IDirect3DRMAnimationSet2 };
        loaded_frame = NULL;
        loaded_set = NULL;
        if (version == 2)
            HR(IDirect3DRM2_Load(rm2, &mem, NULL, iids, 2, D3DRMLOAD_FROMMEMORY, load_cb, NULL, NULL, NULL, NULL),
               D3DRM_OK);
        else
            HR(IDirect3DRM3_Load(rm3, &mem, NULL, iids, 2, D3DRMLOAD_FROMMEMORY, load_cb, NULL, NULL, NULL, NULL),
               D3DRM_OK);
        CHECK(loaded_frame && loaded_set, "Load: frame %p, animation set %p", loaded_frame, loaded_set);
        if (loaded_frame && loaded_set)
        {
            HR(IDirect3DRMAnimationSet2_SetTime(loaded_set, 10), D3DRM_OK);
            HR(IDirect3DRMFrame3_GetPosition(loaded_frame, NULL, &v), D3DRM_OK);
            VEC_IS(v, 0, 4, 0, "animation set from Load at 10");
        }
        if (loaded_set)
            IDirect3DRMAnimationSet2_Release(loaded_set);
        if (loaded_frame)
            IDirect3DRMFrame3_Release(loaded_frame);
    }

    IDirect3DRMAnimation2_Release(r);
    IDirect3DRMAnimation2_Release(a);
    IDirect3DRMFrame3_Release(f);
    IDirect3DRMFrame3_Release(scene);
    note("animations: ok");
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

/* the same as a mesh of one group */
static IDirect3DRMMesh *square_mesh(float s, float z, float r, float g, float b)
{
    IDirect3DRMMesh *mesh = NULL;
    D3DRMGROUPINDEX id = -1;
    unsigned face[] = { 0, 1, 2, 3 };
    D3DRMVERTEX v[4];
    memset(v, 0, sizeof v);
    for (int i = 0; i < 4; i++) {
        v[i].position = vec(i < 2 ? -s : s, i == 1 || i == 2 ? s : -s, z);
        v[i].normal = vec(0, 0, -1);
        v[i].tu = i >= 2;
        v[i].tv = i == 0 || i == 3;
        v[i].color = 0x102030;
    }
    HR(IDirect3DRM3_CreateMesh(rm3, &mesh), D3DRM_OK);
    HR(IDirect3DRMMesh_AddGroup(mesh, 4, 1, 4, face, &id), D3DRM_OK);
    HR(IDirect3DRMMesh_SetVertices(mesh, id, 0, 4, v), D3DRM_OK);
    HR(IDirect3DRMMesh_SetGroupColorRGB(mesh, id, r, g, b), D3DRM_OK);
    return mesh;
}

static void show(IDirect3DRMMeshBuilder3 *mb) { HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)mb), D3DRM_OK); }
static void hide(IDirect3DRMMeshBuilder3 *mb) { HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)mb), D3DRM_OK); }

/* the squares of three frames at -1, 0 and 1: lit (255) or ambient only */
static void lit(IDirect3DRMLight *l, IDirect3DRMFrame *enable, int left, int mid, int right, const char *what)
{
    HR(IDirect3DRMLight_SetEnableFrame(l, enable), D3DRM_OK);
    draw();
    PX_IS(39, 64, left, left, left, 16, what);
    PX_IS(64, 64, mid, mid, mid, 16, what);
    PX_IS(89, 64, right, right, right, 16, what);
}

static int uv_calls[2], uv_seen, uv_bad;
static int __cdecl uv_cb(IDirect3DRMUserVisual *v, void *arg, D3DRMUSERVISUALREASON why, IDirect3DRMDevice *d,
                         IDirect3DRMViewport *p)
{
    if (arg != (void *)&uv_seen || !v || !d || !p || (int)why < 0 || (int)why > 1)
        uv_bad = 1;
    else
        uv_calls[why]++;
    if (why == D3DRMUSERVISUAL_RENDER) {
        IDirect3DDevice2 *dd2 = NULL;
        IDirect3DRMDevice2 *d2 = NULL;
        if (SUCCEEDED(IDirect3DRMDevice_QueryInterface(d, &IID_IDirect3DRMDevice2, (void **)&d2))) {
            if (SUCCEEDED(IDirect3DRMDevice2_GetDirect3DDevice2(d2, &dd2)) && dd2) {
                /* put back: Windows 98 SE keeps what the callback sets */
                IDirect3DDevice2_SetRenderState(dd2, D3DRENDERSTATE_CULLMODE, D3DCULL_CW);
                IDirect3DDevice2_SetRenderState(dd2, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
                IDirect3DDevice2_Release(dd2);
            } else
                uv_bad = 1;
            IDirect3DRMDevice2_Release(d2);
        } else
            uv_bad = 1;
    }
    return uv_seen;
}

/* a light's enable frame, user visuals, the device's buffer count and
 * preferred texture formats; the answers are those of Windows 98 SE */
static void t_scene(IDirect3DRMLight *sun, IDirect3DRMLight *amb)
{
    IDirect3DRMFrame *ef = (void *)4, *obj1 = NULL, *kid1 = NULL;
    IDirect3DRMFrame3 *kid = NULL, *other = NULL;
    IDirect3DRMUserVisual *uv = NULL;
    IDirect3DRMMeshBuilder3 *m = square(0.4f, 0, 1, 1, 1);

    HR(IDirect3DRMFrame3_SetPosition(obj, scene, 0, 0, 0), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &other), D3DRM_OK);
    HR(IDirect3DRM3_CreateFrame(rm3, obj, &kid), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(kid, scene, -1, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(other, scene, 1, 0, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(kid, (IUnknown *)m), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)m), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(other, (IUnknown *)m), D3DRM_OK);
    HR(IDirect3DRMFrame3_QueryInterface(obj, &IID_IDirect3DRMFrame, (void **)&obj1), D3DRM_OK);
    HR(IDirect3DRMFrame3_QueryInterface(kid, &IID_IDirect3DRMFrame, (void **)&kid1), D3DRM_OK);

    HR(IDirect3DRMLight_GetEnableFrame(sun, &ef), D3DRM_OK);
    CHECK(!ef, "enable frame of a new light");
    lit(sun, NULL, 255, 255, 255, "no enable frame");
    lit(sun, obj1, 255, 255, 49, "enable frame: the frame and its child");
    HR(IDirect3DRMLight_GetEnableFrame(sun, &ef), D3DRM_OK);
    CHECK(ef == obj1, "GetEnableFrame");
    IDirect3DRMFrame_Release(ef);
    lit(sun, kid1, 255, 49, 49, "enable frame: the child alone");
    lit(sun, NULL, 255, 255, 255, "enable frame taken away");
    HR(IDirect3DRMFrame3_DeleteLight(lightf, sun), D3DRM_OK);
    lit(amb, obj1, 49, 49, 49, "an ambient light shines on all");
    HR(IDirect3DRMLight_SetEnableFrame(amb, NULL), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddLight(lightf, sun), D3DRM_OK);

    /* a user visual: asked whether it is seen, then told to draw; the
     * visuals after it are drawn as before */
    HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)m), D3DRM_OK);
    HR(IDirect3DRM3_CreateUserVisual(rm3, uv_cb, &uv_seen, &uv), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)uv), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)m), D3DRM_OK);
    lit(sun, NULL, 255, 255, 255, "user visual not seen");
    CHECK(!uv_bad && uv_calls[0] == 1 && uv_calls[1] == 0, "user visual not seen: %d %d calls", uv_calls[0], uv_calls[1]);
    uv_seen = 1;
    lit(sun, NULL, 255, 255, 255, "after a user visual");
    CHECK(!uv_bad && uv_calls[0] == 2 && uv_calls[1] == 1, "user visual: %d %d calls", uv_calls[0], uv_calls[1]);
    HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)uv), D3DRM_OK);
    IDirect3DRMUserVisual_Release(uv);

    CHECK(IDirect3DRMDevice3_GetBufferCount(dev) == 1, "buffer count");
    HR(IDirect3DRMDevice3_SetBufferCount(dev, 2), D3DRM_OK);
    HR(IDirect3DRMDevice3_SetBufferCount(dev, 0), D3DRMERR_BADVALUE);
    CHECK(IDirect3DRMDevice3_GetBufferCount(dev) == 2, "buffer count 2");
    HR(IDirect3DRMDevice3_SetBufferCount(dev, 1), D3DRM_OK);

    DDPIXELFORMAT pf;
    memset(&pf, 0, sizeof pf);
    pf.dwSize = sizeof pf;
    HR(IDirect3DRMDevice3_FindPreferredTextureFormat(dev, DDBD_8 | DDBD_16, 0, &pf), D3DRM_OK);
    CHECK(pf.dwRGBBitCount == 8 && (pf.dwFlags & DDPF_PALETTEINDEXED8), "the smallest depth: %d", (int)pf.dwRGBBitCount);
    HR(IDirect3DRMDevice3_FindPreferredTextureFormat(dev, DDBD_8, D3DRMFPTF_ALPHA, &pf), D3DRMERR_TEXTUREFORMATNOTFOUND);
    HR(IDirect3DRMDevice3_FindPreferredTextureFormat(dev, DDBD_8, D3DRMFPTF_ALPHA | D3DRMFPTF_NOALPHA, &pf), E_INVALIDARG);
    HR(IDirect3DRMDevice3_FindPreferredTextureFormat(dev, DDBD_1, 0, &pf), E_INVALIDARG);

    hide(m);
    IDirect3DRMFrame_Release(obj1);
    IDirect3DRMFrame_Release(kid1);
    HR(IDirect3DRMFrame3_DeleteChild(obj, kid), D3DRM_OK);
    HR(IDirect3DRMFrame3_DeleteChild(scene, other), D3DRM_OK);
    IDirect3DRMFrame3_Release(kid);
    IDirect3DRMFrame3_Release(other);
    IDirect3DRMMeshBuilder3_Release(m);
}

/* one object behind both interfaces? */
static BOOL same(void *a, void *b)
{
    IUnknown *ua = NULL, *ub = NULL;
    if (!a || !b || FAILED(IUnknown_QueryInterface((IUnknown *)a, &IID_IUnknown, (void **)&ua))
        || FAILED(IUnknown_QueryInterface((IUnknown *)b, &IID_IUnknown, (void **)&ub)))
        return FALSE;
    IUnknown_Release(ua);
    IUnknown_Release(ub);
    return ua == ub;
}

/* one entry of what a ray found: which visual, face and group, and how far
 * along z */
static void ray_hit(IDirect3DRMPicked2Array *a, DWORD i, void *visual, int face, int group, float z, const char *what)
{
    IDirect3DRMVisual *v = NULL;
    D3DRMPICKDESC2 d;
    memset(&d, 0, sizeof d);
    HR(IDirect3DRMPicked2Array_GetPick(a, i, &v, NULL, &d), D3DRM_OK);
    CHECK(same(v, visual), "%s: visual %d", what, (int)i);
    CHECK((int)d.ulFaceIdx == face && d.lGroupIdx == group && close_to(d.vPosition.z, z), "%s %d: face %d group %d z %d",
          what, (int)i, (int)d.ulFaceIdx, (int)d.lGroupIdx, k(d.vPosition.z));
    if (v)
        IUnknown_Release((IUnknown *)v);
}

static IDirect3DRMPicked2Array *ray_from(IDirect3DRMFrame3 *ref, D3DVECTOR from, float dz, DWORD flags, int hits,
                                         const char *what)
{
    IDirect3DRMPicked2Array *a = NULL;
    D3DRMRAY ray;
    ray.dvPos = from;
    ray.dvDir = vec(0, 0, dz);
    HR(IDirect3DRMFrame3_RayPick(scene, ref, &ray, flags, &a), D3DRM_OK);
    CHECK((int)IDirect3DRMPicked2Array_GetSize(a) == hits, "%s: %d hits, not %d", what,
          (int)IDirect3DRMPicked2Array_GetSize(a), hits);
    return a;
}

/* rays through the red square at z 0 and the green one at z 1. (The texture
 * coordinates and normals are read in the left upper half of the squares:
 * Windows 98 SE gives wrong ones in the other triangle.) */
static void ray_picks(IDirect3DRMMeshBuilder3 *red, IDirect3DRMMeshBuilder3 *green)
{
    static const DWORD all = D3DRMRAYPICK_INTERPOLATENORMAL | D3DRMRAYPICK_INTERPOLATEUV | D3DRMRAYPICK_INTERPOLATECOLOR;
    IDirect3DRMPicked2Array *a;
    IDirect3DRMFrame3 *ref = NULL;
    IDirect3DRMMeshBuilder3 *four = NULL;
    IDirect3DRMMesh *mesh = square_mesh(1, 0, 1, 0, 0);
    D3DVECTOR from = vec(-0.5f, 0.25f, -10);
    D3DRMPICKDESC2 pd;
    D3DRMRAY ray;

    a = ray_from(NULL, from, 1, all, 2, "ray");
    ray_hit(a, 0, red, 0, 0, 0, "ray");
    ray_hit(a, 1, green, 0, 0, 1, "ray");
    HR(IDirect3DRMPicked2Array_GetPick(a, 0, NULL, NULL, &pd), D3DRM_OK);
    VEC_IS(pd.vPosition, -0.5f, 0.25f, 0, "ray pick position");
    VEC_IS(pd.dvNormal, 0, 0, -1, "ray pick normal");
    CHECK(close_to(pd.tu, 0.25f) && close_to(pd.tv, 0.375f), "ray pick uv %d %d", k(pd.tu), k(pd.tv));
    /* the colour of the vertices, not of the builder */
    CHECK(pd.dcColor == 0xFFFFFFFF, "ray pick colour %x", (unsigned)pd.dcColor);
    IDirect3DRMPicked2Array_Release(a);
    a = ray_from(NULL, from, 1, D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES, 2, "nearest only");
    IDirect3DRMPicked2Array_Release(a);
    a = ray_from(NULL, vec(-1.5f, 0, -10), 1, 0, 1, "ray beside the red square");
    ray_hit(a, 0, green, 0, 0, 1, "ray beside the red square");
    IDirect3DRMPicked2Array_Release(a);
    a = ray_from(NULL, vec(-0.5f, 0.25f, 0.5f), 1, 0, 1, "ray from between");
    IDirect3DRMPicked2Array_Release(a);
    a = ray_from(NULL, vec(0, 0, 10), 1, 0, 0, "ray pointing away");
    IDirect3DRMPicked2Array_Release(a);
    a = ray_from(NULL, vec(-0.5f, 0.25f, 10), -1, 0, 0, "ray at the backs");
    IDirect3DRMPicked2Array_Release(a);
    /* boxes: only the distance, in z */
    a = ray_from(NULL, from, 1, all | D3DRMRAYPICK_ONLYBOUNDINGBOXES, 2, "boxes");
    ray_hit(a, 0, red, 0, 0, 10, "boxes");
    ray_hit(a, 1, green, 0, 0, 11, "boxes");
    HR(IDirect3DRMPicked2Array_GetPick(a, 0, NULL, NULL, &pd), D3DRM_OK);
    CHECK(pd.vPosition.x == 0 && pd.vPosition.y == 0 && pd.dvNormal.z == 0 && pd.dcColor == 0, "nothing else of a box");
    IDirect3DRMPicked2Array_Release(a);
    /* a ray given in a frame half a unit up starts half a unit lower; after
     * drawing, since Windows 98 SE may use the frame's last place until then */
    HR(IDirect3DRM3_CreateFrame(rm3, scene, &ref), D3DRM_OK);
    HR(IDirect3DRMFrame3_SetPosition(ref, scene, 0, 0.5f, 4), D3DRM_OK);
    draw();
    a = ray_from(ref, from, 1, 0, 2, "ray in a frame");
    HR(IDirect3DRMPicked2Array_GetPick(a, 0, NULL, NULL, &pd), D3DRM_OK);
    VEC_IS(pd.vPosition, -0.5f, -0.25f, 0, "position of a ray in a frame");
    IDirect3DRMPicked2Array_Release(a);
    HR(IDirect3DRMFrame3_DeleteChild(scene, ref), D3DRM_OK);
    IDirect3DRMFrame3_Release(ref);
    ray.dvPos = from;
    ray.dvDir = vec(0, 0, 1);
    HR(IDirect3DRMFrame3_RayPick(scene, NULL, &ray, 0, NULL), E_INVALIDARG);

    /* the red square as a mesh: the colour of its vertices */
    hide(red);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)mesh), D3DRM_OK);
    a = ray_from(NULL, from, 1, all, 2, "ray at a mesh");
    ray_hit(a, 0, mesh, 0, 0, 0, "ray at a mesh");
    ray_hit(a, 1, green, 0, 0, 1, "ray at a mesh");
    HR(IDirect3DRMPicked2Array_GetPick(a, 0, NULL, NULL, &pd), D3DRM_OK);
    CHECK(close_to(pd.tu, 0.25f) && close_to(pd.tv, 0.375f), "mesh pick uv %d %d", k(pd.tu), k(pd.tv));
    CHECK(((pd.dcColor + 0x020202) & 0xF8F8F8) == 0x102030, "mesh pick colour %x", (unsigned)pd.dcColor);
    IDirect3DRMPicked2Array_Release(a);
    HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)mesh), D3DRM_OK);
    IDirect3DRMMesh_Release(mesh);

    /* a builder of two faces towards the camera and one away: an entry for
     * each face hit, the nearest first; its normals become unit ones */
    {
        D3DVECTOR v[12], n[2] = { vec(0, 0, -3), vec(0, 0, 3) }, g;
        DWORD f[] = { 4, 0, 0, 1, 0, 2, 0, 3, 0, 4, 4, 0, 5, 0, 6, 0, 7, 0, 4, 11, 1, 10, 1, 9, 1, 8, 1, 0 };
        for (int i = 0; i < 12; i++)
            v[i] = vec(i % 4 < 2 ? -1 : 1, i % 4 == 1 || i % 4 == 2 ? 1 : -1, (float)(i < 4 ? 1 : i < 8 ? 0 : -1));
        HR(IDirect3DRM3_CreateMeshBuilder(rm3, &four), D3DRM_OK);
        HR(IDirect3DRMMeshBuilder3_AddFaces(four, 12, v, 2, n, f, NULL), D3DRM_OK);
        HR(IDirect3DRMMeshBuilder3_GetNormal(four, 0, &g), D3DRM_OK);
        VEC_IS(g, 0, 0, -1, "a normal from AddFaces");
        hide(green);
        show(four);
        a = ray_from(NULL, from, 1, 0, 2, "ray through faces");
        ray_hit(a, 0, four, 1, 0, 0, "ray through faces");
        ray_hit(a, 1, four, 0, 0, 1, "ray through faces");
        IDirect3DRMPicked2Array_Release(a);
        a = ray_from(NULL, vec(-0.5f, 0.25f, 10), -1, 0, 1, "ray from behind");
        ray_hit(a, 0, four, 2, 0, -1, "ray from behind");
        IDirect3DRMPicked2Array_Release(a);
        hide(four);
        IDirect3DRMMeshBuilder3_Release(four);
        show(green);
    }
    show(red);
}

/* a pixel of a shadow on the white wall: how light it is left */
static void shadow_is(IUnknown *visual, IDirect3DRMLight *light, float normal, DWORD options, int left, const char *what)
{
    IDirect3DRMShadow2 *sh = NULL;
    HR(IDirect3DRM3_CreateShadow(rm3, visual, light, 0, 0, 1, 0, 0, normal, &sh), D3DRM_OK);
    HR(IDirect3DRMShadow2_SetOptions(sh, options), D3DRM_OK);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)sh), D3DRM_OK);
    draw();
    PX_IS(85, 64, left, left, left, 24, what);
    PX_IS(64 + 34, 64, 255, 255, 255, 16, "wall beside the shadow");
    PX_IS(43, 64, 255, 255, 255, 16, "wall on the other side");
    HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)sh), D3DRM_OK);
    IDirect3DRMShadow2_Release(sh);
}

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
    HR(IDirect3DRM3_CreateDeviceFromSurface(rm3, (GUID *)&IID_IDirect3DRGBDevice, dd, target, 0, &dev), D3DRM_OK);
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

    /* picking: both squares under the centre, the nearer first; only the
     * green one at the side; nothing in the corner */
    {
        IDirect3DRMPickedArray *picks = NULL;
        IDirect3DRMVisual *pv = NULL;
        IDirect3DRMFrameArray *path = NULL;
        IDirect3DRMFrame *pf = NULL;
        IDirect3DRMFrame3 *pf3 = NULL;
        D3DRMPICKDESC pd;

        HR(IDirect3DRMViewport2_Pick(vp, 64, 64, &picks), D3DRM_OK);
        CHECK(IDirect3DRMPickedArray_GetSize(picks) == 2, "picked at the centre: %d",
              (int)IDirect3DRMPickedArray_GetSize(picks));
        HR(IDirect3DRMPickedArray_GetPick(picks, 0, &pv, &path, &pd), D3DRM_OK);
        CHECK(same(pv, red), "nearest pick is the red square");
        CHECK(pd.lGroupIdx == 0 && pd.ulFaceIdx == 0, "pick face %d group %d", (int)pd.ulFaceIdx,
              (int)pd.lGroupIdx);
        /* the pixel asked for and the depth on the screen */
        CHECK(close_to(pd.vPosition.x, 64) && close_to(pd.vPosition.y, 64) && fabsf_(pd.vPosition.z - 0.808f) < 0.01f,
              "pick position %d %d %d",
              k(pd.vPosition.x), k(pd.vPosition.y), k(pd.vPosition.z));
        CHECK(IDirect3DRMFrameArray_GetSize(path) == 2, "pick path: %d", (int)IDirect3DRMFrameArray_GetSize(path));
        HR(IDirect3DRMFrameArray_GetElement(path, 1, &pf), D3DRM_OK);
        HR(IDirect3DRMFrame_QueryInterface(pf, &IID_IDirect3DRMFrame3, (void **)&pf3), D3DRM_OK);
        CHECK(pf3 == obj, "the picked visual's frame");
        IDirect3DRMFrame3_Release(pf3);
        IDirect3DRMFrame_Release(pf);
        IDirect3DRMFrameArray_Release(path);
        IUnknown_Release((IUnknown *)pv);
        HR(IDirect3DRMPickedArray_GetPick(picks, 1, &pv, NULL, &pd), D3DRM_OK);
        CHECK(same(pv, green) && fabsf_(pd.vPosition.z - 0.842f) < 0.01f, "second pick is the green square");
        IUnknown_Release((IUnknown *)pv);
        IDirect3DRMPickedArray_Release(picks);
        HR(IDirect3DRMViewport2_Pick(vp, 30, 64, &picks), D3DRM_OK);
        CHECK(IDirect3DRMPickedArray_GetSize(picks) == 1, "picked at the side: %d",
              (int)IDirect3DRMPickedArray_GetSize(picks));
        IDirect3DRMPickedArray_Release(picks);
        HR(IDirect3DRMViewport2_Pick(vp, 2, 2, &picks), D3DRM_OK);
        CHECK(IDirect3DRMPickedArray_GetSize(picks) == 0, "picked in the corner: %d",
              (int)IDirect3DRMPickedArray_GetSize(picks));
        IDirect3DRMPickedArray_Release(picks);

        ray_picks(red, green);
    }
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
    /* the mesh made of it looks the same */
    IDirect3DRMMesh *cube_mesh = mesh_of(cube, 2);
    hide(cube);
    HR(IDirect3DRMFrame3_AddVisual(obj, (IUnknown *)cube_mesh), D3DRM_OK);
    draw();
    PX_IS(64, 64, 0, 255, 0, 16, "side of the cube's mesh");
    HR(IDirect3DRMFrame3_SetOrientation(obj, scene, 0, 0, 1, 0, 1, 0), D3DRM_OK);
    draw();
    PX_IS(64, 64, 255, 0, 0, 16, "front of the cube's mesh");
    HR(IDirect3DRMFrame3_SetOrientation(obj, scene, 1, 0, 0, 0, 1, 0), D3DRM_OK);
    HR(IDirect3DRMFrame3_DeleteVisual(obj, (IUnknown *)cube_mesh), D3DRM_OK);
    IDirect3DRMMesh_Release(cube_mesh);
    show(cube);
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

    /* a shadow: a small square at z 0 under a light shining along
     * (1, 0, 1) throws its shadow on a white wall at z 1, one unit to the
     * right (around x 85 at 6 units from the camera) */
    {
        IDirect3DRMShadow2 *sh = NULL;
        IDirect3DRMVisual *sh1 = NULL;
        IDirect3DRMMeshBuilder3 *wall = square(2, 1, 1, 1, 1);
        IDirect3DRMMeshBuilder3 *small = square(0.3f, 0, 1, 0, 0);
        HR(IDirect3DRMFrame3_SetPosition(obj, scene, 0, 0, 0), D3DRM_OK);
        HR(IDirect3DRMFrame3_SetOrientation(lightf, scene, 1, 0, 1, 0, 1, 0), D3DRM_OK);
        HR(IDirect3DRMMeshBuilder3_SetQuality(wall, D3DRMRENDER_UNLITFLAT), D3DRM_OK);
        show(wall);
        show(small);
        draw();
        PX_IS(85, 64, 255, 255, 255, 16, "wall without a shadow");
        /* half transparent; with TRUEALPHA a directional light must shine
         * along the plane's normal */
        shadow_is((IUnknown *)small, sun, -1, 0, 127, "shadow on the wall");
        shadow_is((IUnknown *)small, sun, 1, 0, 127, "shadow, the normal turned");
        shadow_is((IUnknown *)small, sun, 1, D3DRMSHADOW_TRUEALPHA, 127, "shadow with true alpha");
        shadow_is((IUnknown *)small, sun, -1, D3DRMSHADOW_TRUEALPHA, 255, "no shadow with true alpha");
        /* two faces on one another darken twice, or with TRUEALPHA once */
        {
            D3DVECTOR v[4] = { vec(-0.3f, -0.3f, 0), vec(-0.3f, 0.3f, 0), vec(0.3f, 0.3f, 0), vec(0.3f, -0.3f, 0) };
            D3DVECTOR n[1] = { vec(0, 0, -1) };
            DWORD f[] = { 4, 0, 0, 1, 0, 2, 0, 3, 0, 0 };
            HR(IDirect3DRMMeshBuilder3_AddFaces(small, 4, v, 1, n, f, NULL), D3DRM_OK);
            shadow_is((IUnknown *)small, sun, 1, 0, 63, "shadow of two faces");
            shadow_is((IUnknown *)small, sun, 1, D3DRMSHADOW_TRUEALPHA, 127, "true alpha shadow of two faces");
        }
        IDirect3DRMMesh *mesh = square_mesh(0.3f, 0, 1, 0, 0);
        shadow_is((IUnknown *)mesh, sun, -1, 0, 127, "shadow of a mesh");
        IDirect3DRMMesh_Release(mesh);
        HR(IDirect3DRM3_CreateShadow(rm3, NULL, sun, 0, 0, 1, 0, 0, -1, &sh), E_INVALIDARG);
        HR(IDirect3DRM_CreateShadow(rm, (IDirect3DRMVisual *)small, sun, 0, 0, 1, 0, 0, -1, &sh1), D3DRM_OK);
        IUnknown_Release((IUnknown *)sh1);
        HR(IDirect3DRM2_CreateShadow(rm2, (IDirect3DRMVisual *)small, sun, 0, 0, 1, 0, 0, -1, &sh1), D3DRM_OK);
        IUnknown_Release((IUnknown *)sh1);
        hide(small);
        hide(wall);
        IDirect3DRMMeshBuilder3_Release(small);
        IDirect3DRMMeshBuilder3_Release(wall);
        HR(IDirect3DRMFrame3_SetOrientation(lightf, scene, 0, 0, 1, 0, 1, 0), D3DRM_OK);
    }

    t_scene(sun, amb);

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
    test_start();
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
    t_meshes();
    t_animation();
    t_pictures();
    t_window(test_mode ? 0 : 5);
    IDirect3DRM3_Release(rm3);
    IDirect3DRM2_Release(rm2);
    IDirect3DRM_Release(rm);
    DestroyWindow(win);
    note("%d checks", check_no);
    note("PASS");
    finish(0);
}
