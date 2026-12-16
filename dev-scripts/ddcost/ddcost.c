/* ddcost: what the DirectDraw calls that games poll in a loop cost.
 * Full screen 640x480x8 with a primary flip chain of one back buffer,
 * then N calls each of IsLost, GetVerticalBlankStatus, GetScanLine,
 * WaitForVerticalBlank(BEGIN), Lock/Unlock of the back buffer and
 * Flip(WAIT), timed with QueryPerformanceCounter. Writes DDCOST.TXT next
 * to the program. Runs on Windows 98 and win98rw alike; build:
 *   i686-w64-mingw32-gcc -Os -march=i486 -nostdlib -e _start@0 -mwindows
 *     -o DDCOST.EXE ddcost.c -lddraw -luser32 -lkernel32 -lgcc */
#include <windows.h>
#include <ddraw.h>

static LARGE_INTEGER f;
static HANDLE o;
/* nanoseconds per call, in integers: no C runtime (it has CMOV in it,
 * which a Pentium MMX lacks) */
static void put(const char *what, LARGE_INTEGER a, LARGE_INTEGER b, int n, HRESULT hr)
{
    char line[128];
    DWORD done;
    unsigned long ns = (unsigned long)((b.QuadPart - a.QuadPart) * 1000000000LL / f.QuadPart / n);
    int k = wsprintfA(line, "%s %lu ns per call (result %08lx)\r\n", what, ns, (unsigned long)hr);
    WriteFile(o, line, k, &done, NULL);
}

static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

void WINAPI start(void)
{
    char path[MAX_PATH];
    HINSTANCE hi = GetModuleHandleA(NULL);
    int k = GetModuleFileNameA(NULL, path, sizeof path - 12);
    while (k && path[k - 1] != '\\')
        k--;
    lstrcpyA(path + k, "DDCOST.TXT");
    o = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (o == INVALID_HANDLE_VALUE)
        ExitProcess(1);
    WNDCLASSA wc = { 0, wp, 0, 0, hi, 0, 0, 0, 0, "ddcost" };
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "ddcost", "ddcost", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, hi, 0);
    LPDIRECTDRAW dd;
    LPDIRECTDRAWSURFACE pri, back;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    HRESULT hr;
    QueryPerformanceFrequency(&f);
    if ((hr = DirectDrawCreate(NULL, &dd, NULL)) || (hr = IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE))
        || (hr = IDirectDraw_SetDisplayMode(dd, 640, 480, 8))) {
        put("setup failed", f, f, 1, hr);
        ExitProcess(1);
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if ((hr = IDirectDraw_CreateSurface(dd, &sd, &pri, NULL))) {
        put("CreateSurface failed", f, f, 1, hr);
        ExitProcess(1);
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface_GetAttachedSurface(pri, &caps, &back);
    LARGE_INTEGER a, b;
    BOOL vb;
    DWORD line;
    int i, n;

    n = 20000;
    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++)
        IDirectDrawSurface_IsLost(pri);
    QueryPerformanceCounter(&b);
    put("IsLost", a, b, n, IDirectDrawSurface_IsLost(pri));

    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++)
        hr = IDirectDraw_GetVerticalBlankStatus(dd, &vb);
    QueryPerformanceCounter(&b);
    put("GetVerticalBlankStatus", a, b, n, hr);

    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++)
        hr = IDirectDraw_GetScanLine(dd, &line);
    QueryPerformanceCounter(&b);
    put("GetScanLine", a, b, n, hr);

    n = 120;
    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++)
        hr = IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
    QueryPerformanceCounter(&b);
    put("WaitForVerticalBlank(BLOCKBEGIN)", a, b, n, hr);

    n = 2000;
    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++) {
        sd.dwSize = sizeof sd;
        if (!IDirectDrawSurface_Lock(back, NULL, &sd, DDLOCK_WAIT, NULL))
            IDirectDrawSurface_Unlock(back, NULL);
    }
    QueryPerformanceCounter(&b);
    put("Lock+Unlock back", a, b, n, 0);

    n = 120;
    QueryPerformanceCounter(&a);
    for (i = 0; i < n; i++)
        hr = IDirectDrawSurface_Flip(pri, NULL, DDFLIP_WAIT);
    QueryPerformanceCounter(&b);
    put("Flip(WAIT)", a, b, n, hr);
    CloseHandle(o);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_Release(dd);
    ExitProcess(0);
}
