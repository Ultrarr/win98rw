/* D3DIM.DLL for win98rw: loading, the hooks DDRAW.DLL calls, CPU
 * detection and the few math functions we need without a C library.
 * W98RW_D3DTRACE=1 logs calls on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "d3di.h"

int d3d_trace;
int cpu_mmx, cpu_level = 4;

W98RW_DDDRIVER3D dd_driver3d;
W98RW_DDSOFTWAREHAL dd_soft_hal;
W98RW_DDSURFACELCL dd_lcl;
W98RW_DDSURFACESTAMP dd_stamp;
struct w98rw_ddchanges *dd_changes;
void (WINAPI *dd_lock)(void), (WINAPI *dd_unlock)(void);
W98RW_DDSURFACEPALETTE dd_palette;
W98RW_DDSURFACELOST dd_lost;
W98RW_DDSURFACEMANAGED dd_managed;

/* ---------------------------------------------------------------- math */

int ifloor(float f)
{
    int i = f2i(f);
    return (float)i > f ? i - 1 : i;
}

/* 2^x with the x87: f2xm1 works on |x| <= 1, fscale adds the integer part */
static float exp2f_(float x)
{
    float r;
    __asm__("fld %%st(0)\n\t"           /* x x */
            "frndint\n\t"               /* n x */
            "fsubr %%st, %%st(1)\n\t"   /* n f */
            "fxch\n\t"                  /* f n */
            "f2xm1\n\t"
            "fld1\n\t"
            "faddp\n\t"                 /* 2^f n */
            "fscale\n\t"
            "fstp %%st(1)"
            : "=t"(r) : "0"(x));
    return r;
}

static float log2f_(float x)
{
    float r;
    __asm__("fld1\n\tfxch\n\tfyl2x" : "=t"(r) : "0"(x));
    return r;
}

float powf_(float x, float y)
{
    if (x <= 0)
        return 0;
    float e = y * log2f_(x);
    if (e < -126)
        return 0;
    return exp2f_(e);
}

float expf_(float x)
{
    float e = x * 1.44269504f;
    if (e < -126)
        return 0;
    if (e > 126)
        return 1e38f;
    return exp2f_(e);
}

float fog_factor(DWORD mode, float start, float end, float density, float dist)
{
    float f = 1;
    switch (mode) {
    case D3DFOG_LINEAR: f = end != start ? (end - dist) / (end - start) : 1; break;
    case D3DFOG_EXP: f = expf_(-density * dist); break;
    case D3DFOG_EXP2: f = expf_(-(density * dist) * (density * dist)); break;
    }
    return clampf(f, 0, 1);
}

void mat_identity(D3DMATRIX *m)
{
    memset(m, 0, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1;
}

void mat_mul(D3DMATRIX *d, const D3DMATRIX *a, const D3DMATRIX *b)
{
    const float (*x)[4] = (const float (*)[4])a, (*y)[4] = (const float (*)[4])b;
    float r[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r[i][j] = x[i][0] * y[0][j] + x[i][1] * y[1][j] + x[i][2] * y[2][j] + x[i][3] * y[3][j];
    memcpy(d, r, sizeof r);
}

/* the inverse transpose of the upper 3x3 (row vectors: n' = n * M^-T is
 * what keeps normals perpendicular); 0 if singular */
int mat_invert3(float o[3][3], const D3DMATRIX *mm)
{
    const float (*m)[4] = (const float (*)[4])mm;
    float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    float c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    float c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    float det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf_(det) < 1e-20f)
        return 0;
    float id = 1.0f / det;
    /* inverse = adj / det; transpose of the inverse = cofactors / det */
    o[0][0] = c00 * id; o[0][1] = c01 * id; o[0][2] = c02 * id;
    o[1][0] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    o[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    o[1][2] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    o[2][0] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    o[2][1] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    o[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    return 1;
}

/* the inverse of a 4x4 matrix (Gauss-Jordan with partial pivoting) */
int mat_invert4(D3DMATRIX *out, const D3DMATRIX *in)
{
    float a[4][8];
    const float (*m)[4] = (const float (*)[4])in;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            a[i][j] = m[i][j];
            a[i][j + 4] = i == j ? 1.0f : 0.0f;
        }
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (fabsf_(a[r][c]) > fabsf_(a[p][c]))
                p = r;
        if (fabsf_(a[p][c]) < 1e-20f)
            return 0;
        if (p != c)
            for (int j = 0; j < 8; j++) {
                float t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t;
            }
        float iv = 1.0f / a[c][c];
        for (int j = 0; j < 8; j++)
            a[c][j] *= iv;
        for (int r = 0; r < 4; r++) {
            if (r == c || a[r][c] == 0)
                continue;
            float f = a[r][c];
            for (int j = 0; j < 8; j++)
                a[r][j] -= f * a[c][j];
        }
    }
    float (*o)[4] = (float (*)[4])out;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            o[i][j] = a[i][j + 4];
    return 1;
}

void *mem_grow(void *old, DWORD used, DWORD size)
{
    void *n = mem_alloc(size);
    if (n && old) {
        memcpy(n, old, used);
        mem_free(old);
    }
    return n;
}

/* ----------------------------------------------------------------- CPU */

static void cpu_detect(void)
{
    DWORD f0, f1;
    /* CPUID exists if EFLAGS.ID (bit 21) can be changed */
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\t"
                     "pushl %0\n\tpopfl\n\tpushfl\n\tpopl %0\n\tpushl %1\n\tpopfl"
                     : "=&r"(f0), "=&r"(f1));
    if (!((f0 ^ f1) & 0x200000))
        return;
    DWORD a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    if (a < 1)
        return;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    cpu_level = (int)((a >> 8) & 15);
    if (cpu_level > 6)
        cpu_level = 6;
    cpu_mmx = (d >> 23) & 1;
    char v[16];
    DWORD n = GetEnvironmentVariableA("W98RW_D3DCPU", v, sizeof v);
    if (n && n < sizeof v) {
        if (!stricmp_(v, "486")) { cpu_level = 4; cpu_mmx = 0; }
        else if (!stricmp_(v, "pentium")) { cpu_level = 5; cpu_mmx = 0; }
    }
}

/* --------------------------------------------------------------- hooks */

static HRESULT h_ddraw_qi(IUnknown *dd, int ddver, void **slot, REFIID riid, void **out)
{
    int want = IsEqualGUID(riid, &IID_IDirect3D) ? 1 : IsEqualGUID(riid, &IID_IDirect3D2) ? 2 :
               IsEqualGUID(riid, &IID_IDirect3D3) ? 3 : 7;
    *out = NULL;
    /* IDirect3D7 belongs to DirectDraw 7, the older ones to the older
     * DirectDraw interfaces (Wine's tests show this on Windows) */
    if ((want == 7) != (ddver == 7))
        return E_NOINTERFACE;
    struct d3d *d = *slot;
    if (!d) {
        d = mem_alloc(sizeof *d);
        if (!d)
            return E_OUTOFMEMORY;
        extern const IDirect3DVtbl d3d1_vt;
        extern const IDirect3D2Vtbl d3d2_vt;
        extern const IDirect3D3Vtbl d3d3_vt;
        extern const IDirect3D7Vtbl d3d7_vt;
        d->i1.lpVtbl = (IDirect3DVtbl *)&d3d1_vt;
        d->i2.lpVtbl = (IDirect3D2Vtbl *)&d3d2_vt;
        d->i3.lpVtbl = (IDirect3D3Vtbl *)&d3d3_vt;
        d->i7.lpVtbl = (IDirect3D7Vtbl *)&d3d7_vt;
        d->dd = dd;
        d->v7 = want == 7;
        d->slot = slot;
        *slot = d;
        TRACE("Direct3D object %p for DirectDraw %d\n", d, ddver);
    }
    /* the object belongs to the DirectDraw interface that made it: after
     * IDirect3D7 the older ones are not there and the other way round
     * (Wine's refcount test on Windows) */
    else if (d->v7 != (want == 7))
        return E_NOINTERFACE;
    /* one reference to it is one to that interface too (d3d_AddRef) */
    d->ref++;
    IUnknown_AddRef(d->dd);
    *out = d3d_iface(d, want);
    return S_OK;
}

static HRESULT h_surface_qi(IUnknown *surf, void **slot, REFIID riid, void **out)
{
    *out = NULL;
    if (IsEqualGUID(riid, &IID_IDirect3DTexture) || IsEqualGUID(riid, &IID_IDirect3DTexture2))
        return tex_qi(surf, slot, riid, out);
    /* Direct3D 1: a device is made by asking the render target for it */
    IDirectDrawSurface *s1;
    if (FAILED(IUnknown_QueryInterface(surf, &IID_IDirectDrawSurface, (void **)&s1)))
        return E_NOINTERFACE;
    IDirectDraw *dd = NULL;
    IDirectDrawSurface2 *s2;
    if (SUCCEEDED(IDirectDrawSurface_QueryInterface(s1, &IID_IDirectDrawSurface2, (void **)&s2))) {
        IDirectDrawSurface2_GetDDInterface(s2, (void **)&dd);
        IDirectDrawSurface2_Release(s2);
    }
    HRESULT hr = E_NOINTERFACE;
    if (dd) {
        IDirect3D *d3d;
        hr = IDirectDraw_QueryInterface(dd, &IID_IDirect3D, (void **)&d3d);
        IDirectDraw_Release(dd);
        if (SUCCEEDED(hr)) {
            hr = dev_create(d3d_from(d3d, NULL), 1, (IUnknown *)d3d, riid, (IUnknown *)s1, out);
            IDirect3D_Release(d3d);
        }
    }
    IDirectDrawSurface_Release(s1);
    return hr;
}

static void h_surface_gone(void *slot, LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    tex_surface_gone(lcl);
    mem_free(slot);
}

static void h_ddraw_gone(void *slot)
{
    struct d3d *d = slot;
    pipe_surface_use(NULL);
    hal_ddraw_gone(d);
    if (d->ref <= 0) {
        mem_free(d);
        return;
    }
    d->dd_gone = 1;
    d->slot = NULL;
}

static const struct w98rw_d3dhooks hooks = { h_ddraw_qi, h_surface_qi, h_surface_gone, h_ddraw_gone, pipe_surface_use, tex_flipped };

EXPORT const struct w98rw_d3dhooks *WINAPI W98RW_D3DHooks(void) { return &hooks; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        char v[8];
        DWORD n = GetEnvironmentVariableA("W98RW_D3DTRACE", v, sizeof v);
        d3d_trace = n && n < sizeof v && v[0] != '0';
        /* under the DirectX call logger (docs/directx/dxlog.md) the
         * module named DDRAW.DLL is the logger and ours is its copy
         * DDRAW_.DLL next to the program. Another DDRAW.DLL of the
         * program's own may have loaded the system's by its path. */
        HMODULE dd = GetModuleHandleA("DDRAW.DLL");
        if (dd && !GetProcAddress(dd, "W98RW_DDSurfaceLcl")) {
            char sys[MAX_PATH];
            UINT n = GetSystemDirectoryA(sys, sizeof sys - sizeof "\\DDRAW.DLL");
            lstrcpyA(sys + n, "\\DDRAW.DLL");
            dd = GetModuleHandleA(sys);
            if (!dd)
                dd = GetModuleHandleA("DDRAW_.DLL");
        }
        if (!dd)
            return FALSE;
#define ENTRY(name) (void *)GetProcAddress(dd, "W98RW_DD" name)
        dd_driver3d = ENTRY("Driver3D");
        dd_soft_hal = ENTRY("SoftwareHAL");
        dd_lcl = ENTRY("SurfaceLcl");
        dd_stamp = ENTRY("SurfaceStamp");
        W98RW_DDSURFACECHANGES changes = ENTRY("SurfaceChanges");
        dd_changes = changes ? changes() : NULL;
        dd_lock = (void *)GetProcAddress(dd, "AcquireDDThreadLock");
        dd_unlock = (void *)GetProcAddress(dd, "ReleaseDDThreadLock");
        dd_palette = ENTRY("SurfacePalette");
        dd_lost = ENTRY("SurfaceLost");
        dd_managed = ENTRY("SurfaceManaged");
#undef ENTRY
        if (!dd_lcl || !dd_stamp || !dd_changes || !dd_palette || !dd_lost || !dd_managed)
            return FALSE;           /* another DDRAW.DLL */
        cpu_detect();
        sw_init();
        TRACE("loaded, CPU level %d%s\n", cpu_level, cpu_mmx ? " MMX" : "");
    }
    if (why == DLL_PROCESS_DETACH)
        dev_all_contexts_gone();
    return TRUE;
}
