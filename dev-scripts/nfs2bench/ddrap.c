/* DDRAP.DLL - surface counters in front of DDRAW.DLL (bench only, not shipped).
 * A copy of the game's EXE imports DDRAP.dll instead of DDRAW.dll. We pass
 * DirectDrawCreate/DirectDrawEnumerateA to the real DDRAW.DLL and patch the
 * vtables: IDirectDraw[2]::CreateSurface, IDirectDrawSurface*::Flip, Blt,
 * Unlock and QueryInterface. Every second of timeGetTime we append to
 * C:\FPS.LOG and write to port E9h (debug console), prefixed FPSMARK:
 *   t_ms flips blts_to_primary unlocks unlocks_of_primary */
#include <windows.h>
#include <ddraw.h>
#ifdef NFS2_SAMPLE
#include "gapsamp.h"
#endif

typedef HRESULT (WINAPI *DDC)(GUID *, LPDIRECTDRAW *, IUnknown *);
typedef HRESULT (WINAPI *DDE)(LPDDENUMCALLBACKA, LPVOID);
static HMODULE real;
static DDC pDDC; static DDE pDDE;
static void **dd_vt[4]; static void *dd_cs[4]; static void *dd_qi[4];
static void **sf_vt[8]; static void *sf_flip[8], *sf_blt[8], *sf_qi[8], *sf_unl[8];
static int n_dd, n_sf;
static void *primary;
static DWORD flips, blts, unl, unlp, t0, last;

#ifdef NFS2_GAPS
#if !defined(NFS2_PROFILE) || !defined(NFS2_TSC)
#error NFS2_GAPS requires NFS2_PROFILE and NFS2_TSC
#endif
/* Charge each gap to the next successful primary Lock. A report can
 * fall between the two calls, so keep the timestamps across reports. */
static DWORD gap_count[4], gap_ticks[4], wrapper_ticks;
static DWORD unlocked_at, returned_at;
static int have_unlock;
#endif

#ifdef NFS2_PHASE
#ifndef NFS2_PROFILE
#error NFS2_PHASE requires NFS2_PROFILE
#endif
/* Marks one window of the race for the qprof plugin (tools/qprof): the
 * instruction MOV EAX, 4D5250xxh starts phase xx, xx = 0 stops counting.
 * The race starts at the first report with eight or more full Locks of
 * a 640x480x8 primary; phase 1 covers PHASE_LEN ms of game time from
 * PHASE_SKIP ms after that. soundcost.sh reads the PHASEMARK lines. */
#ifndef PHASE_SKIP
#define PHASE_SKIP 20000
#endif
#ifndef PHASE_LEN
#define PHASE_LEN 60000
#endif
static DWORD race_ms, phase_state;
static void phase_step(DWORD ms, DWORD nlocks, DWORD depth)
{
    char d[48];
    int n;
    if (!race_ms && depth == 8 && nlocks >= 8)
        race_ms = ms ? ms : 1;
    if (!race_ms || phase_state == 2 || ms - race_ms < PHASE_SKIP + (phase_state ? PHASE_LEN : 0))
        return;
    if (phase_state++ == 0)
        __asm__ volatile("movl $0x4D525001, %%eax" ::: "eax", "memory");
    else
        __asm__ volatile("movl $0x4D525000, %%eax" ::: "eax", "memory");
    n = wsprintfA(d, "PHASEMARK %lu %lu %lu\r\n", phase_state == 1 ? 1ul : 0ul, ms, unlp);
    for (int i = 0; i < n; i++)
        __asm__ volatile("outb %0, $0xE9" :: "a"(d[i]));
}
#endif

#ifdef NFS2_PROFILE
/* The NFS2SEN software renderer locks one primary at a time. Check
 * for a full-surface Lock and matching Unlock in the log reader. */
static void *sf_lock[8], *sf_fast[8];
static DWORD locks, rects, errors, allblt, fastblt, lock_ticks, unlock_ticks, held;
static DWORD locked_at, prev_clock, gmask, pitch, width, height, addr, flags_seen, bpp;
static int locked;

static DWORD stamp(void)
{
#ifdef NFS2_TSC
    DWORD lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return lo;                  /* deltas over one sample, modulo 2^32 */
#else
    return 0;                   /* 486 */
#endif
}

static void report(DWORD ms, HANDLE h)
{
    DWORD clock = stamp(), written;
#ifdef NFS2_SAMPLE
    char s[448];
#else
    char s[320];
#endif
    int n = wsprintfA(s, "COST %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lx %lu %lu %lu %lx %lx %lu\r\n",
                      ms, clock - prev_clock, locks, lock_ticks, unlock_ticks, held,
                      rects, errors, allblt, fastblt, gmask, pitch, width, height, addr, flags_seen, bpp);
#ifdef NFS2_GAPS
    n -= 2;                     /* append before CRLF */
    for (int i = 0; i < 4; i++) {
        n += wsprintfA(s + n, " %lu %lu", gap_count[i], gap_ticks[i]);
        gap_count[i] = gap_ticks[i] = 0;
    }
    n += wsprintfA(s + n, " %lu\r\n", wrapper_ticks);
    wrapper_ticks = 0;
#ifdef NFS2_SAMPLE
    n -= 2;
    n += report_samples(s + n);
#endif
#endif
    WriteFile(h, s, n, &written, NULL);
    for (int i = 0; i < n; i++)
        __asm__ volatile("outb %0, $0xE9" :: "a"(s[i]));
#ifdef NFS2_PHASE
    phase_step(ms, locks - rects, bpp);
#endif
    prev_clock = clock;
    locks = rects = errors = allblt = fastblt = lock_ticks = unlock_ticks = held = flags_seen = 0;
}
#endif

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
    if (!t0) {
        t0 = last = now;
#ifdef NFS2_PROFILE
        prev_clock = stamp();
#endif
    }
    if (now - last >= 1000) {
        char b[64];
        int n = wsprintfA(b, "%lu %lu %lu %lu %lu\r\n", now - t0, flips, blts, unl, unlp);
        HANDLE h = CreateFileA("C:\\FPS.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w;
            SetFilePointer(h, 0, NULL, FILE_END);
            WriteFile(h, b, n, &w, NULL);
            { char d[80]; int m = wsprintfA(d, "FPSMARK %s", b); for (int i = 0; i < m; i++) __asm__ volatile("outb %0, $0xE9" :: "a"(d[i])); }
#ifdef NFS2_PROFILE
            report(now - t0, h);
#endif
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
#ifdef NFS2_PROFILE
    allblt++;
#endif
    HRESULT r = ((HRESULT (WINAPI *)(void *, LPRECT, void *, LPRECT, DWORD, void *))SF_ORIG(s, sf_blt))(s, d, src, sr, f, fx);
    if (s == primary && src) { blts++; tick(); }
    return r;
}
#ifdef NFS2_PROFILE
static HRESULT WINAPI my_fast(void *s, DWORD x, DWORD y, void *src, LPRECT sr, DWORD flags)
{
    fastblt++;
    return ((HRESULT (WINAPI *)(void *, DWORD, DWORD, void *, LPRECT, DWORD))SF_ORIG(s, sf_fast))(s, x, y, src, sr, flags);
}

static HRESULT WINAPI my_lock(void *s, LPRECT rect, LPDDSURFACEDESC desc, DWORD flags, HANDLE event)
{
    DWORD begin = stamp();
    HRESULT r = ((HRESULT (WINAPI *)(void *, LPRECT, LPDDSURFACEDESC, DWORD, HANDLE))SF_ORIG(s, sf_lock))(s, rect, desc, flags, event);
    DWORD end = stamp();
    if (s == primary) {
        lock_ticks += end - begin;
        if (FAILED(r))
            errors++;
        else {
            locks++;
#ifdef NFS2_GAPS
            if (have_unlock) {
                DWORD gap = begin - returned_at;
                int i = gap < (1u << 16) ? 0 : gap < (1u << 20) ? 1 : gap < (1u << 22) ? 2 : 3;
                gap_count[i]++;
                gap_ticks[i] += gap;
#ifdef NFS2_SAMPLE
                if (i == 3)
                    record_interval(returned_at, gap);
#endif
                wrapper_ticks += returned_at - unlocked_at;
                have_unlock = 0;
            }
#endif
            if (locked)
                errors++;
            locked = 1;
            locked_at = end;
            rects += rect != NULL;
            flags_seen |= flags;
            gmask = desc->ddpfPixelFormat.dwGBitMask;
            pitch = desc->lPitch;
            width = desc->dwWidth;
            height = desc->dwHeight;
            addr = (DWORD)desc->lpSurface;
            bpp = desc->ddpfPixelFormat.dwRGBBitCount;
        }
    }
    return r;
}
#endif

static HRESULT WINAPI my_unl(void *s, void *p)
{
#ifdef NFS2_PROFILE
    DWORD begin = stamp();
#endif
    HRESULT r = ((HRESULT (WINAPI *)(void *, void *))SF_ORIG(s, sf_unl))(s, p);
#ifdef NFS2_PROFILE
    DWORD end = stamp();
    if (s == primary) {
        unlock_ticks += end - begin;
        if (locked)
            held += begin - locked_at;
        if (!locked || FAILED(r))
            errors++;
        locked = 0;
    }
#endif
    unl++; if (s == primary) unlp++;
    tick();
#ifdef NFS2_GAPS
    if (s == primary) {
        unlocked_at = end;
        returned_at = stamp();
        have_unlock = SUCCEEDED(r);
    }
#endif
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
#ifdef NFS2_PROFILE
    sf_lock[n_sf] = vt[25];
    sf_fast[n_sf] = vt[7];
#endif
    n_sf++;
#ifdef NFS2_PROFILE
    put(vt, 25, my_lock);
    put(vt, 7, my_fast);
#endif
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
        if ((sd->dwFlags & DDSD_CAPS) && (sd->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) {
            primary = *out;
#ifdef NFS2_GAPS
            have_unlock = 0;
#endif
        }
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
#ifdef NFS2_SAMPLE
    if (r == 0 && !sample_error && sampler == INVALID_HANDLE_VALUE)
        start_sampler();
#endif
    if (r == 0 && *dd) hook_dd(*dd);
    return r;
}
HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
    if (!load() || !pDDE) return E_FAIL;
    return pDDE(cb, ctx);
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { (void)h; (void)why; (void)r; return TRUE; }
