/* DDRAP.DLL - frame counter in front of DDRAW.DLL (bench only, not shipped).
 * A copy of the game's EXE imports DDRAP.dll instead of DDRAW.dll. We pass
 * DirectDrawCreate/DirectDrawEnumerateA to the real DDRAW.DLL and patch the
 * vtables: IDirectDraw[2]::CreateSurface, IDirectDrawSurface*::Flip, Blt,
 * Unlock and QueryInterface. Every second of timeGetTime we append to
 * C:\FPS.LOG and write to port E9h (debug console), prefixed FPSMARK:
 *   t_ms flips blts_to_primary unlocks unlocks_of_primary */
#include <windows.h>
#include <ddraw.h>

typedef HRESULT (WINAPI *DDC)(GUID *, LPDIRECTDRAW *, IUnknown *);
typedef HRESULT (WINAPI *DDE)(LPDDENUMCALLBACKA, LPVOID);
static HMODULE real;
static DDC pDDC; static DDE pDDE;
static void **dd_vt[4]; static void *dd_cs[4]; static void *dd_qi[4];
static void **sf_vt[8]; static void *sf_flip[8], *sf_blt[8], *sf_qi[8], *sf_unl[8];
static int n_dd, n_sf;
static void *primary;
static DWORD flips, blts, unl, unlp, t0, last;

static void put(void **vt, int i, void *f)
{
    DWORD old;
    VirtualProtect(&vt[i], 4, PAGE_EXECUTE_READWRITE, &old);
    vt[i] = f;
    VirtualProtect(&vt[i], 4, old, &old);
}

static void tick(void)
{
    DWORD now = timeGetTime();
    if (!t0) t0 = last = now;
    if (now - last >= 1000) {
        char b[64];
        int n = wsprintfA(b, "%lu %lu %lu %lu %lu\r\n", now - t0, flips, blts, unl, unlp);
        HANDLE h = CreateFileA("C:\\FPS.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w;
            SetFilePointer(h, 0, NULL, FILE_END);
            WriteFile(h, b, n, &w, NULL);
            { char d[80]; int m = wsprintfA(d, "FPSMARK %s", b); for (int i = 0; i < m; i++) __asm__ volatile("outb %0, $0xE9" :: "a"(d[i])); }
            CloseHandle(h);
        }
        last = now;
    }
}

static int sf_find(void *obj)
{
    void **vt = *(void ***)obj;
    for (int i = 0; i < n_sf; i++)
        if (sf_vt[i] == vt) return i;
    return -1;
}

#define SF_ORIG(obj, tab) (tab[sf_find(obj)])
static HRESULT WINAPI my_flip(void *s, void *o, DWORD f)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, void *, DWORD))SF_ORIG(s, sf_flip))(s, o, f);
    flips++; tick();
    return r;
}
static HRESULT WINAPI my_blt(void *s, LPRECT d, void *src, LPRECT sr, DWORD f, void *fx)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, LPRECT, void *, LPRECT, DWORD, void *))SF_ORIG(s, sf_blt))(s, d, src, sr, f, fx);
    if (s == primary && src) { blts++; tick(); }
    return r;
}
static HRESULT WINAPI my_unl(void *s, void *p)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, void *))SF_ORIG(s, sf_unl))(s, p);
    unl++; if (s == primary) unlp++;
    tick();
    return r;
}
static void hook_sf(void *obj);
static HRESULT WINAPI my_sqi(void *s, REFIID id, void **out)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, REFIID, void **))SF_ORIG(s, sf_qi))(s, id, out);
    if (r == 0 && *out && !IsEqualIID(id, &IID_IUnknown)) hook_sf(*out);
    return r;
}
static void hook_sf(void *obj)
{
    void **vt = *(void ***)obj;
    if (sf_find(obj) >= 0 || n_sf == 8) return;
    sf_vt[n_sf] = vt; sf_qi[n_sf] = vt[0]; sf_blt[n_sf] = vt[5]; sf_flip[n_sf] = vt[11]; sf_unl[n_sf] = vt[32];
    n_sf++;
    put(vt, 0, my_sqi); put(vt, 5, my_blt); put(vt, 11, my_flip); put(vt, 32, my_unl);
}

static int dd_find(void *obj)
{
    void **vt = *(void ***)obj;
    for (int i = 0; i < n_dd; i++)
        if (dd_vt[i] == vt) return i;
    return -1;
}
static HRESULT WINAPI my_cs(void *d, LPDDSURFACEDESC sd, void **out, IUnknown *u)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, LPDDSURFACEDESC, void **, IUnknown *))dd_cs[dd_find(d)])(d, sd, out, u);
    if (r == 0 && *out) {
        if ((sd->dwFlags & DDSD_CAPS) && (sd->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) primary = *out;
        hook_sf(*out);
    }
    return r;
}
static void hook_dd(void *obj);
static HRESULT WINAPI my_dqi(void *d, REFIID id, void **out)
{
    HRESULT r = ((HRESULT (WINAPI *)(void *, REFIID, void **))dd_qi[dd_find(d)])(d, id, out);
    if (r == 0 && *out && (IsEqualIID(id, &IID_IDirectDraw) || IsEqualIID(id, &IID_IDirectDraw2))) hook_dd(*out);
    return r;
}
static void hook_dd(void *obj)
{
    void **vt = *(void ***)obj;
    if (dd_find(obj) >= 0 || n_dd == 4) return;
    dd_vt[n_dd] = vt; dd_qi[n_dd] = vt[0]; dd_cs[n_dd] = vt[6];
    n_dd++;
    put(vt, 0, my_dqi); put(vt, 6, my_cs);
}

static int load(void)
{
    if (!real) {
        real = LoadLibraryA("DDRAW.DLL");
        if (!real) return 0;
        pDDC = (DDC)GetProcAddress(real, "DirectDrawCreate");
        pDDE = (DDE)GetProcAddress(real, "DirectDrawEnumerateA");
    }
    return 1;
}
HRESULT WINAPI DirectDrawCreate(GUID *g, LPDIRECTDRAW *dd, IUnknown *u)
{
    if (!load() || !pDDC) return E_FAIL;
    HRESULT r = pDDC(g, dd, u);
    if (r == 0 && *dd) hook_dd(*dd);
    return r;
}
HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
    if (!load() || !pDDE) return E_FAIL;
    return pDDE(cb, ctx);
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { (void)h; (void)why; (void)r; return TRUE; }
