/* Cube maps in the Direct3D 8 and 9 tests: one text for both versions.
 * Each texel of each face has a colour of its own, and the direction of
 * every checked pixel is worked out here, so a wrong face, a turned face
 * or a wrong perspective shows as a wrong colour.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef _D3D9_H_
#define D3DN(name) name##9
#define DEV(method) IDirect3DDevice9_##method
#define CUBE(method) IDirect3DCubeTexture9_##method
#define TEX(method) IDirect3DTexture9_##method
#define VOL(method) IDirect3DVolumeTexture9_##method
#define SURF(method) IDirect3DSurface9_##method
#define MORE , NULL
#define SET_FVF(f) HR(IDirect3DDevice9_SetFVF(dev, f), D3D_OK)
#define SAMPLER(stage, s, v) HR(IDirect3DDevice9_SetSamplerState(dev, stage, D3DSAMP_##s, v), D3D_OK)
#else
#define D3DN(name) name##8
#define DEV(method) IDirect3DDevice8_##method
#define CUBE(method) IDirect3DCubeTexture8_##method
#define TEX(method) IDirect3DTexture8_##method
#define VOL(method) IDirect3DVolumeTexture8_##method
#define SURF(method) IDirect3DSurface8_##method
#define MORE
#define SET_FVF(f) HR(IDirect3DDevice8_SetVertexShader(dev, f), D3D_OK)
#define SAMPLER(stage, s, v) HR(IDirect3DDevice8_SetTextureStageState(dev, stage, D3DTSS_##s, v), D3D_OK)
#endif
#define STAGE(stage, s, v) HR(DEV(SetTextureStageState)(dev, stage, D3DTSS_##s, v), D3D_OK)

typedef D3DN(IDirect3DCubeTexture) cube_t;
typedef D3DN(IDirect3DBaseTexture) base_t;
typedef D3DN(IDirect3DSurface) surface_t;

static void cube_new(UINT edge, UINT levels, DWORD usage, D3DFORMAT f, D3DPOOL pool, cube_t **t)
{
    *t = NULL;
    HR(dev->lpVtbl->CreateCubeTexture(dev, edge, levels, usage, f, pool, t MORE), D3D_OK);
}

/* the colour of texel (x, y) of an 8 x 8 face */
static DWORD cube_texel(int face, int x, int y)
{
    return 0xFF000000 | (DWORD)(face * 40 + 32) << 16 | (DWORD)(x * 32) << 8 | (DWORD)(y * 32);
}

static void cube_fill(cube_t *t, int face)
{
    D3DLOCKED_RECT lr;
    HR(CUBE(LockRect)(t, (D3DCUBEMAP_FACES)face, 0, &lr, NULL, 0), D3D_OK);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = cube_texel(face, x, y);
    HR(CUBE(UnlockRect)(t, (D3DCUBEMAP_FACES)face, 0), D3D_OK);
}

/* every pixel of face and level in one colour */
static void cube_paint(cube_t *t, int face, int level, DWORD c)
{
    D3DLOCKED_RECT lr;
    D3DSURFACE_DESC d;
    HR(CUBE(GetLevelDesc)(t, (UINT)level, &d), D3D_OK);
    HR(CUBE(LockRect)(t, (D3DCUBEMAP_FACES)face, (UINT)level, &lr, NULL, 0), D3D_OK);
    for (UINT y = 0; y < d.Height; y++)
        for (UINT x = 0; x < d.Width; x++)
            ((DWORD *)((BYTE *)lr.pBits + y * (UINT)lr.Pitch))[x] = c;
    HR(CUBE(UnlockRect)(t, (D3DCUBEMAP_FACES)face, (UINT)level), D3D_OK);
}

/* The colour a direction shows with the point filter; 0 closer than
 * edge to the side of a texel, where a rasterizer may choose either side: ours, as many, goes
 * straight over a few pixels, up to a quarter of a texel off. */
static DWORD cube_want(const float *d, float edge)
{
    float a[3];
    for (int i = 0; i < 3; i++)
        a[i] = d[i] < 0 ? -d[i] : d[i];
    int m = a[0] > a[1] ? (a[0] > a[2] ? 0 : 2) : (a[1] > a[2] ? 1 : 2);
    int neg = d[m] < 0;
    float u = m == 0 ? (neg ? d[2] : -d[2]) : m == 1 ? d[0] : (neg ? -d[0] : d[0]);
    float v = m == 1 ? (neg ? -d[2] : d[2]) : -d[1];
    u = (u / a[m] + 1) * 4;
    v = (v / a[m] + 1) * 4;
    int x = (int)u, y = (int)v;
    if (u - (float)x < edge || u - (float)x > 1 - edge || v - (float)y < edge || v - (float)y > 1 - edge)
        return 0;
    return cube_texel(m * 2 + neg, x, y);
}

struct cube_tl { float x, y, z, rhw, dir[3]; };
#define CUBE_TL (D3DFVF_XYZRHW | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))
struct cube_xyz { float x, y, z, dir[3]; };
#define CUBE_XYZ (D3DFVF_XYZ | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))

static void cube_draw(D3DPRIMITIVETYPE pt, UINT n, const void *v, UINT stride)
{
    clear(0);
    scene(1);
    HR(DEV(DrawPrimitiveUP)(dev, pt, n, v, stride), D3D_OK);
    scene(0);
}

/* the back buffer's pixels against cube_want() of the directions that the
 * triangle v gives them */
static void cube_compare(const char *what, const struct cube_tl *v, float edge)
{
    surface_t *bb = NULL;
    D3DLOCKED_RECT lr;
#ifdef _D3D9_H_
    HR(DEV(GetBackBuffer)(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
#else
    HR(DEV(GetBackBuffer)(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
#endif
    HR(SURF(LockRect)(bb, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
    int seen = 0, bad = 0, bx = 0, by = 0, faces = 0;
    DWORD got = 0, want = 0;
    for (int y = 1; y < H; y += 7)
        for (int x = 1; x < W; x += 5) {
            float p = (float)x / W, q = (float)y / H, d[3];
            if (p + q > 0.99f)
                continue;
            for (int i = 0; i < 3; i++)
                d[i] = v[0].dir[i] * v[0].rhw * (1 - p - q) + v[1].dir[i] * v[1].rhw * p + v[2].dir[i] * v[2].rhw * q;
            DWORD w = cube_want(d, edge), c = ((WORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x];
            if (!w)
                continue;
            seen++;
            faces |= 1 << ((w >> 16 & 255) - 32) / 40;
            if (back_fmt == D3DFMT_R5G6B5)
                c = (c >> 11 & 31) << 19 | (c >> 5 & 63) << 10 | (c & 31) << 3;
            else
                c = (c >> 10 & 31) << 19 | (c >> 5 & 31) << 11 | (c & 31) << 3;
            if (!near_col(c, w, 9)) {
                if (!bad++)
                    bx = x, by = y, got = c, want = w & 0xFFFFFF;
            }
        }
    SURF(UnlockRect)(bb);
    SURF(Release)(bb);
    CHECK(!bad, "%s: %d of %d pixels, the first at %d,%d is %x, want %x", what, bad, seen, bx, by, (unsigned)got, (unsigned)want);
    CHECK(seen > 500 && faces, "%s: %d pixels compared", what, seen);
}

static void cube_directions(cube_t *t)
{
    static const struct cube_tl tri[][3] = {
        /* the corner between +X, +Y and +Z, then the opposite one */
        { { 0, 0, 0.5f, 1, { 3, -1, -1 } }, { W, 0, 0.5f, 1, { -1, 3, -1 } }, { 0, H, 0.5f, 1, { -1, -1, 3 } } },
        { { 0, 0, 0.5f, 1, { -3, 1, 1 } }, { W, 0, 0.5f, 1, { 1, -3, 1 } }, { 0, H, 0.5f, 1, { 1, 1, -3 } } },
        /* faces one by one: hardly more than one */
        { { 0, 0, 0.5f, 1, { 1, 1, 1 } }, { W, 0, 0.5f, 1, { 1, 1, -3 } }, { 0, H, 0.5f, 1, { 1, -3, 1 } } },
        { { 0, 0, 0.5f, 1, { -1, 1, 1 } }, { W, 0, 0.5f, 1, { 3, 1, 1 } }, { 0, H, 0.5f, 1, { -1, -3, 1 } } },
        /* perspective */
        { { 0, 0, 0.5f, 1, { 3, -1, -1 } }, { W, 0, 0.5f, 0.2f, { -1, 3, -1 } }, { 0, H, 0.5f, 0.05f, { -1, -1, 3 } } },
        { { 0, 0, 0.5f, 0.1f, { -30, 10, 5 } }, { W, 0, 0.5f, 0.5f, { 1, -3, 1 } }, { 0, H, 0.5f, 0.02f, { 90, 10, -70 } } },
        /* directions of every length, through all of the six faces */
        { { 0, 0, 0.5f, 1, { -0.01f, 0.013f, -0.011f } }, { W, 0, 0.5f, 0.01f, { 3, -2, -1 } }, { 0, H, 0.5f, 0.01f, { -1, 1, 4 } } },
    };
    HR(DEV(SetTexture)(dev, 0, (base_t *)t), D3D_OK);
    SET_FVF(CUBE_TL);
    for (UINT i = 0; i < sizeof tri / sizeof tri[0]; i++) {
        static const char *const how[] = { "cube corner", "the other corner", "+X", "+Z", "perspective", "wide perspective", "lengths" };
        cube_draw(D3DPT_TRIANGLELIST, 1, tri[i], sizeof tri[i][0]);
        cube_compare(how[i], tri[i], 0.25f);
    }
}

/* one direction over a square in the middle of the screen */
static void cube_point(float x, float y, float z, DWORD want)
{
    struct cube_xyz v[4] = { { -1, 1, 5, { x, y, z } }, { 1, 1, 5, { x, y, z } }, { -1, -1, 5, { x, y, z } }, { 1, -1, 5, { x, y, z } } };
    cube_draw(D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
    PX(320, 240, want, 8);
}

/* the level follows the size on the screen */
static void cube_levels(void)
{
    static const DWORD col[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF };
    cube_t *t;
    cube_new(64, 4, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t);
    CHECK(CUBE(GetLevelCount)(t) == 4, "levels of a cube map");
    for (int f = 0; f < 6; f++)
        for (int l = 0; l < 4; l++)
            cube_paint(t, f, l, col[l]);
    HR(DEV(SetTexture)(dev, 0, (base_t *)t), D3D_OK);
    SET_FVF(CUBE_TL);
    for (int l = 0; l < 4; l++)
        for (int f = 0; f < 6; f++) {
            float s = (float)(64 >> l) * 1.1f, d[4][3];
            for (int k = 0; k < 4; k++) {
                float a = k & 1 ? 1 : -1, b = k & 2 ? 1 : -1, m = f & 1 ? -1 : 1;
                d[k][f / 2] = m;
                d[k][(f / 2 + 1) % 3] = a;
                d[k][(f / 2 + 2) % 3] = b;
            }
            struct cube_tl v[4];
            for (int k = 0; k < 4; k++) {
                v[k] = (struct cube_tl){ 100 + (k & 1 ? s : 0), 100 + (k & 2 ? s : 0), 0.5f, 1, { d[k][0], d[k][1], d[k][2] } };
            }
            SAMPLER(0, MIPFILTER, D3DTEXF_POINT);
            cube_draw(D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
            PX(100 + (int)s / 2, 100 + (int)s / 2, col[l] & 0xFFFFFF, 8);
            SAMPLER(0, MIPFILTER, D3DTEXF_NONE);
            cube_draw(D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
            PX(100 + (int)s / 2, 100 + (int)s / 2, 0xFF0000, 8);
        }
    HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
    CHECK(CUBE(Release)(t) == 0, "references of a cube map with levels");
}

/* coordinates the pipeline makes: the reflection, the normal, the place */
static void cube_generated(void)
{
    struct nv v[4];
    static const struct { float n[3]; DWORD gen; int face; } c[] = {
        { { 0, 0, -1 }, D3DTSS_TCI_CAMERASPACENORMAL, 5 },
        { { 1, 0, 0 }, D3DTSS_TCI_CAMERASPACENORMAL, 0 },
        { { 0, -1, 0 }, D3DTSS_TCI_CAMERASPACENORMAL, 3 },
        { { 0, 0, -1 }, D3DTSS_TCI_CAMERASPACEPOSITION, 4 },
        { { 0, 0, -1 }, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, 5 },
        { { 0.70710678f, 0, -0.70710678f }, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, 0 },
        { { 0, 0.70710678f, -0.70710678f }, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, 2 },
        { { -0.70710678f, 0, -0.70710678f }, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, 1 },
    };
    static const DWORD col[6] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF };
    cube_t *t;
    cube_new(8, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &t);
    for (int f = 0; f < 6; f++)
        cube_paint(t, f, 0, col[f]);
    HR(DEV(SetTexture)(dev, 0, (base_t *)t), D3D_OK);
    SET_FVF(NV_FVF);
    for (UINT i = 0; i < sizeof c / sizeof c[0]; i++) {
        for (int k = 0; k < 4; k++)
            v[k] = (struct nv){ k & 1 ? 1 : -1, k & 2 ? -1 : 1, 5, c[i].n[0], c[i].n[1], c[i].n[2] };
        STAGE(0, TEXCOORDINDEX, c[i].gen);
        cube_draw(D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
        PX(320, 240, col[c[i].face] & 0xFFFFFF, 8);
    }
    /* turned by the texture matrix: z becomes -y */
    D3DMATRIX m;
    memset(&m, 0, sizeof m);
    m._11 = m._23 = m._44 = 1;
    m._32 = -1;
    HR(DEV(SetTransform)(dev, D3DTS_TEXTURE0, &m), D3D_OK);
    STAGE(0, TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3);
    STAGE(0, TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
    cube_draw(D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]);
    PX(320, 240, col[3] & 0xFFFFFF, 8);
    STAGE(0, TEXCOORDINDEX, 0);
    SET_FVF(CUBE_XYZ);
    cube_point(0.1f, 0.2f, -1, col[2] & 0xFFFFFF);
    STAGE(0, TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    cube_point(0.1f, 0.2f, -1, col[5] & 0xFFFFFF);

    /* a triangle through the near plane keeps its directions */
    struct cube_xyz cut[3] = { { -2, -1, 5, { -2, -1, 5 } }, { 2, -1, 5, { 2, -1, 5 } }, { 0, 3, -5, { 0, 3, -5 } } };
    cube_draw(D3DPT_TRIANGLELIST, 1, cut, sizeof cut[0]);
    PX(320, 240, col[4] & 0xFFFFFF, 8);
    PX(320, 200, col[4] & 0xFFFFFF, 8);

    /* a new colour in a texture already drawn */
    cube_point(1, 0, 0, 0xFF0000);
    cube_paint(t, 0, 0, 0xFF808080);
    cube_point(1, 0, 0, 0x808080);
    cube_paint(t, 4, 0, 0xFF204060);
    cube_point(0, 0, 1, 0x204060);
    cube_point(0, -1, 0, 0xFFFF00);

    /* a cube map on stage 1 over the vertex colour, then a flat texture
     * under it */
    D3DN(D3DCAPS) caps;
    HR(DEV(GetDeviceCaps)(dev, &caps), D3D_OK);
    if (caps.MaxSimultaneousTextures >= 2) {
        D3DN(IDirect3DTexture) *flat = NULL;
        D3DLOCKED_RECT lr;
        HR(dev->lpVtbl->CreateTexture(dev, 1, 1, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &flat MORE), D3D_OK);
        HR(TEX(LockRect)(flat, 0, &lr, NULL, 0), D3D_OK);
        *(DWORD *)lr.pBits = 0x808080;
        HR(TEX(UnlockRect)(flat, 0), D3D_OK);
        HR(DEV(SetTexture)(dev, 0, (base_t *)flat), D3D_OK);
        HR(DEV(SetTexture)(dev, 1, (base_t *)t), D3D_OK);
        STAGE(1, COLOROP, D3DTOP_ADD);
        STAGE(1, COLORARG1, D3DTA_TEXTURE);
        STAGE(1, COLORARG2, D3DTA_CURRENT);
        STAGE(1, TEXCOORDINDEX, 0);
        cube_point(0, 1, 0, 0x8080FF);
        cube_point(-1, 0, 0, 0x80FF80);
        STAGE(1, COLOROP, D3DTOP_DISABLE);
        HR(DEV(SetTexture)(dev, 1, NULL), D3D_OK);
        HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
        TEX(Release)(flat);
    }
    HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
    CHECK(CUBE(Release)(t) == 0, "references of a cube map");
}

/* copies, a face as the render target, the other pools */
static void cube_surfaces(cube_t *t)
{
    static const DWORD col[6] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF };
    cube_t *from, *to;
    cube_new(8, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &from);
    cube_new(8, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &to);
    CHECK(CUBE(GetLevelCount)(from) == 4, "all levels of a cube map");
    for (int f = 0; f < 6; f++)
        for (int l = 0; l < 4; l++)
            cube_paint(from, f, l, col[f]);
    HR(DEV(UpdateTexture)(dev, (base_t *)from, (base_t *)to), D3D_OK);
    HR(DEV(SetTexture)(dev, 0, (base_t *)to), D3D_OK);
    SET_FVF(CUBE_XYZ);
    cube_point(1, 0, 0, col[0] & 0xFFFFFF);
    cube_point(-1, 0, 0, col[1] & 0xFFFFFF);
    cube_point(0, 1, 0, col[2] & 0xFFFFFF);
    cube_point(0, -1, 0, col[3] & 0xFFFFFF);
    cube_point(0, 0, 1, col[4] & 0xFFFFFF);
    cube_point(0, 0, -1, col[5] & 0xFFFFFF);
    HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
    CHECK(CUBE(Release)(from) == 0 && CUBE(Release)(to) == 0, "references after UpdateTexture");

    surface_t *s = NULL;
    HR(CUBE(GetCubeMapSurface)(t, D3DCUBEMAP_FACE_NEGATIVE_Y, 0, &s), D3D_OK);
    cube_t *owner = NULL;
#ifdef _D3D9_H_
    HR(SURF(GetContainer)(s, &IID_IDirect3DCubeTexture9, (void **)&owner), D3D_OK);
#else
    HR(SURF(GetContainer)(s, &IID_IDirect3DCubeTexture8, (void **)&owner), D3D_OK);
#endif
    CHECK(owner == t, "the container of a face");
    CUBE(Release)(owner);
    D3DLOCKED_RECT lr;
    HR(SURF(LockRect)(s, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
    CHECK(((DWORD *)lr.pBits)[3] == cube_texel(3, 3, 0), "a face through its surface: %x", (unsigned)((DWORD *)lr.pBits)[3]);
    HR(SURF(UnlockRect)(s), D3D_OK);
    SURF(Release)(s);

    if (dev->lpVtbl->CreateCubeTexture(dev, 64, 1, D3DUSAGE_RENDERTARGET, back_fmt, D3DPOOL_DEFAULT, &to MORE) == D3D_OK) {
        surface_t *back = NULL, *depth = NULL;
#ifdef _D3D9_H_
        HR(DEV(GetRenderTarget)(dev, 0, &back), D3D_OK);
#else
        HR(DEV(GetRenderTarget)(dev, &back), D3D_OK);
#endif
        HR(DEV(GetDepthStencilSurface)(dev, &depth), D3D_OK);
        for (int f = 0; f < 6; f++) {
            HR(CUBE(GetCubeMapSurface)(to, (D3DCUBEMAP_FACES)f, 0, &s), D3D_OK);
#ifdef _D3D9_H_
            HR(DEV(SetRenderTarget)(dev, 0, s), D3D_OK);
            HR(DEV(SetDepthStencilSurface)(dev, NULL), D3D_OK);
#else
            HR(DEV(SetRenderTarget)(dev, s, NULL), D3D_OK);
#endif
            HR(DEV(Clear)(dev, 0, NULL, D3DCLEAR_TARGET, col[f], 1, 0), D3D_OK);
            struct tlv q[6];
            tl_quad(q, 0, 0, 32, 64, 0.5f, col[5 - f]);
            SET_FVF(TLV_FVF);
            STAGE(0, COLOROP, D3DTOP_SELECTARG2);
            STAGE(0, COLORARG2, D3DTA_DIFFUSE);
            scene(1);
            HR(DEV(DrawPrimitiveUP)(dev, D3DPT_TRIANGLELIST, 2, q, sizeof q[0]), D3D_OK);
            scene(0);
            STAGE(0, COLOROP, D3DTOP_SELECTARG1);
            SURF(Release)(s);
        }
#ifdef _D3D9_H_
        HR(DEV(SetRenderTarget)(dev, 0, back), D3D_OK);
        HR(DEV(SetDepthStencilSurface)(dev, depth), D3D_OK);
#else
        HR(DEV(SetRenderTarget)(dev, back, depth), D3D_OK);
#endif
        SURF(Release)(back);
        SURF(Release)(depth);
        HR(DEV(SetTexture)(dev, 0, (base_t *)to), D3D_OK);
        SET_FVF(CUBE_XYZ);
        cube_point(1, 0, 0.5f, col[5] & 0xFFFFFF);      /* +X: its left half has z > 0 */
        cube_point(1, 0, -0.5f, col[0] & 0xFFFFFF);
        cube_point(-1, 0, -0.5f, col[4] & 0xFFFFFF);
        cube_point(-0.5f, 1, 0, col[3] & 0xFFFFFF);
        cube_point(0.5f, -1, 0, col[3] & 0xFFFFFF);
        cube_point(0.5f, 0, 1, col[4] & 0xFFFFFF);
        cube_point(0.5f, 0, -1, col[0] & 0xFFFFFF);
        HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
        CHECK(CUBE(Release)(to) == 0, "references of a cube map drawn to");
    } else {
        CHECK(!on_w98rw, "no cube map to draw to");
        note("no cube map to draw to");
    }

    D3DN(IDirect3DVolumeTexture) *v = NULL;
    D3DLOCKED_BOX lb;
    HR(dev->lpVtbl->CreateVolumeTexture(dev, 8, 4, 2, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SCRATCH, &v MORE), D3D_OK);
    CHECK(VOL(GetLevelCount)(v) == 4, "levels of a volume texture");
    HR(VOL(LockBox)(v, 0, &lb, NULL, 0), D3D_OK);
    CHECK(lb.RowPitch >= 32 && lb.SlicePitch >= 4 * lb.RowPitch, "pitches %d, %d", lb.RowPitch, lb.SlicePitch);
    memset(lb.pBits, 0x55, (SIZE_T)lb.SlicePitch * 2);
    HR(VOL(LockBox)(v, 0, &lb, NULL, 0), D3DERR_INVALIDCALL);
    HR(VOL(UnlockBox)(v, 0), D3D_OK);
    CHECK(VOL(Release)(v) == 0, "references of a volume texture");
}

/* a vertex shader that writes three numbers to oT0 */
static void cube_shader(cube_t *t)
{
    static const struct cube_xyz v[3] = {
        { -16 / 3.0f, 4, 4, { 3, -1, -1 } }, { 16 / 3.0f, 4, 4, { -1, 3, -1 } }, { -16 / 3.0f, -4, 4, { -1, -1, 3 } },
    };
    static const DWORD code[] = {
        VS11,
#ifdef _D3D9_H_
        31, 0x80000000, DST(RT_INPUT, 0, 15), 31, 0x80000005, DST(RT_INPUT, 7, 15),
#endif
        OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_TEXCRDOUT, 0, 7), SRC(RT_INPUT, 7, XYZW), END,
    };
    HR(DEV(SetTexture)(dev, 0, (base_t *)t), D3D_OK);
    vs_matrix();
#ifdef _D3D9_H_
    SET_FVF(CUBE_XYZ);
    IDirect3DVertexShader9 *h = mkvs(code);
    HR(DEV(SetVertexShader)(dev, h), D3D_OK);
#else
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_REG(7, D3DVSDT_FLOAT3), D3DVSD_END() };
    DWORD h = 0;
    HR(DEV(CreateVertexShader)(dev, decl, code, &h, 0), D3D_OK);
    HR(DEV(SetVertexShader)(dev, h), D3D_OK);
#endif
    cube_draw(D3DPT_TRIANGLELIST, 1, v, sizeof v[0]);
    /* the triangle covers the screen's upper left half */
    struct cube_tl same[3];
    for (int i = 0; i < 3; i++) {
        same[i] = (struct cube_tl){ 0, 0, 0, 1, { v[i].dir[0], v[i].dir[1], v[i].dir[2] } };
    }
    cube_compare("vertex shader", same, 0.25f);
#ifdef _D3D9_H_
    HR(DEV(SetVertexShader)(dev, NULL), D3D_OK);
    IDirect3DVertexShader9_Release(h);
#else
    SET_FVF(CUBE_XYZ);
    HR(DEV(DeleteVertexShader)(dev, h), D3D_OK);
#endif
}

static void t_cube(void)
{
    set_camera();
    HR(DEV(SetRenderState)(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
    HR(DEV(SetRenderState)(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    STAGE(0, COLOROP, D3DTOP_SELECTARG1);
    STAGE(0, COLORARG1, D3DTA_TEXTURE);
    SAMPLER(0, MINFILTER, D3DTEXF_POINT);
    SAMPLER(0, MAGFILTER, D3DTEXF_POINT);
    SAMPLER(0, MIPFILTER, D3DTEXF_NONE);
    cube_t *t;
    cube_new(8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t);
    CHECK(CUBE(GetType)(t) == D3DRTYPE_CUBETEXTURE, "the type of a cube map");
    for (int f = 0; f < 6; f++)
        cube_fill(t, f);
    cube_directions(t);
    cube_shader(t);
    cube_surfaces(t);
    cube_levels();
    cube_generated();
    HR(DEV(SetTexture)(dev, 0, NULL), D3D_OK);
    CHECK(CUBE(Release)(t) == 0, "references of the first cube map");
    STAGE(0, COLOROP, D3DTOP_MODULATE);
    note("cube maps: PASS");
}
