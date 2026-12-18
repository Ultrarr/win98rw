/* dxlog.c - the common part of the DirectX call logger: the log file,
 * the table of wrapped interfaces, argument formatting, loading the
 * system's DLL. See docs/directx/dxlog.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxlog.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define MAGIC 0x474F4C44        /* "DLOG" */

static CRITICAL_SECTION cs;
static int ready;
static HANDLE file = INVALID_HANDLE_VALUE;
static DWORD t0;
static HMODULE self;

/* A log file no other logger holds. Windows 98 refuses a second open of a
 * file one handle holds for writing, also in the same process (two copies
 * of the logger: DDRAW.DLL and DDLOG.DLL in front of a DLL the game loads
 * later). A named mutex per file says the same on any system, so the
 * second copy goes on to DXLOG1.TXT either way. */
static HANDLE open_log(const char *path)
{
    char name[MAX_PATH + 8] = "dxlog:";
    int k = 6;
    for (const char *p = path; *p && k < (int)sizeof name - 1; p++)
        name[k++] = *p == '\\' ? '/' : (*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    name[k] = 0;
    HANDLE m = CreateMutexA(NULL, FALSE, name);
    if (m && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(m);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE && m)
        CloseHandle(m);
    return f;               /* the mutex stays with the process while the log is open */
}

static void init(void)
{
    if (ready)
        return;
    InitializeCriticalSection(&cs);
    ready = 1;
    t0 = GetTickCount();
    /* DXLOG.TXT next to the program, or where DXLOG= says */
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("DXLOG", path, sizeof path);
    if (!n || n >= sizeof path) {
        n = GetModuleFileNameA(NULL, path, sizeof path);
        while (n && path[n - 1] != '\\' && path[n - 1] != ':')
            n--;
        lstrcpyA(path + n, "DXLOG.TXT");
    }
    file = open_log(path);
    /* A second process of the same game (a launcher that starts the game
     * and waits, as NFS3 does on Windows 98) finds the file open: it
     * writes DXLOG1.TXT and so on instead */
    char *ext = path + lstrlenA(path), tail[8];
    if (ext - path > 4 && ext[-4] == '.')
        ext -= 4;
    lstrcpynA(tail, ext, sizeof tail);
    for (char d = '1'; file == INVALID_HANDLE_VALUE && d <= '9' && ext + 9 < path + sizeof path; d++) {
        ext[0] = d;
        lstrcpyA(ext + 1, tail);
        file = open_log(path);
    }
    if (file != INVALID_HANDLE_VALUE)
        SetFilePointer(file, 0, NULL, FILE_END);
}

/* Committed about once a second: Windows 98 writes the file's size to the
 * directory only on a commit or close, so a game that crashes or a machine
 * that is switched off would otherwise leave an empty DXLOG.TXT */
static void put(const char *s, int n)
{
    static DWORD flushed;
    DWORD w;
    if (file == INVALID_HANDLE_VALUE)
        return;
    WriteFile(file, s, n, &w, NULL);
    if (GetTickCount() - flushed >= 1000) {
        FlushFileBuffers(file);
        flushed = GetTickCount();
    }
}

/* A call that repeats the previous line exactly (a game polling IsLost
 * in a loop) is counted, not written: the next different line is
 * preceded by "repeated N more times". */
static char last[1024];
static int last_n;
static DWORD repeats;

static void vlog(const char *iface, const char *fmt, va_list a)
{
    char b[1100];
    init();
    EnterCriticalSection(&cs);
    int n = snprintf(b, sizeof b, "%8lu %4lx ", GetTickCount() - t0, GetCurrentThreadId() & 0xFFFF);
    int body = n;
    if (iface)
        n += snprintf(b + n, sizeof b - n, "%s ", iface);
    int m = vsnprintf(b + n, sizeof b - n - 2, fmt, a);
    n = m < 0 || n + m > (int)sizeof b - 3 ? (int)sizeof b - 3 : n + m;
    if (n - body == last_n && !memcmp(b + body, last, (size_t)last_n)) {
        repeats++;
        LeaveCriticalSection(&cs);
        return;
    }
    if (repeats) {
        char r[64];
        int k = snprintf(r, sizeof r, "%8lu %4lx repeated %lu more times\r\n", GetTickCount() - t0,
                         GetCurrentThreadId() & 0xFFFF, repeats);
        put(r, k);
        repeats = 0;
    }
    last_n = n - body < (int)sizeof last ? n - body : 0;
    memcpy(last, b + body, (size_t)last_n);
    b[n++] = '\r';
    b[n++] = '\n';
    put(b, n);
    LeaveCriticalSection(&cs);
}

void dxlog(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vlog(NULL, fmt, a);
    va_end(a);
}

void dxlog_call(struct wrap *t, const char *fmt, ...)
{
    char who[24];
    snprintf(who, sizeof who, "%p", (void *)t);
    va_list a;
    va_start(a, fmt);
    vlog(who, fmt, a);
    va_end(a);
}

/* ------------------------------------------------------------ wrappers */

#define BUCKETS 1024
static struct wrap *table[BUCKETS];

static unsigned slot(void *real) { return ((ULONG_PTR)real >> 4) % BUCKETS; }

void *dxlog_wrap(const struct iface *i, void *real)
{
    if (!real)
        return NULL;
    if (((struct wrap *)real)->magic == MAGIC)     /* ours already */
        return real;
    init();
    EnterCriticalSection(&cs);
    struct wrap *w;
    for (w = table[slot(real)]; w; w = w->next)
        if (w->real == real && w->i == i)
            break;
    if (!w && (w = HeapAlloc(GetProcessHeap(), 0, sizeof *w))) {
        w->vt = i->vt;
        w->magic = MAGIC;
        w->real = real;
        w->i = i;
        w->next = table[slot(real)];
        table[slot(real)] = w;
    }
    LeaveCriticalSection(&cs);
    return w ? (void *)w : real;
}

void *dxlog_wrap_iid(REFIID iid, void *real)
{
    for (const struct iface *i = dxlog_ifaces; i->name; i++)
        if (IsEqualGUID(iid, i->iid))
            return dxlog_wrap(i, real);
    return real;        /* an interface we do not know: not logged */
}

void *dxlog_unwrap(void *p)
{
    struct wrap *w = p;
    return w && w->magic == MAGIC ? w->real : p;
}

ULONG dxlog_release(struct wrap *t)
{
    void *real = t->real;
    ULONG r = ((ULONG (WINAPI *)(void *))((void *const *)*(void **)real)[2])(real);
    if (!r) {
        EnterCriticalSection(&cs);
        for (struct wrap **pp = &table[slot(real)]; *pp; pp = &(*pp)->next)
            if (*pp == t) {
                *pp = t->next;
                break;
            }
        LeaveCriticalSection(&cs);
        t->magic = 0;
        /* the program may still hold the pointer by mistake: keep the
         * memory, pointing at nothing */
    }
    return r;
}

/* ------------------------------------------------------- formatting */

static char ring[8192];
static unsigned ring_at;

static const char *keep(const char *s)
{
    unsigned n = strlen(s) + 1;
    if (n > 512)
        n = 512;
    EnterCriticalSection(&cs);
    if (ring_at + n > sizeof ring)
        ring_at = 0;
    char *d = ring + ring_at;
    ring_at += n;
    LeaveCriticalSection(&cs);
    memcpy(d, s, n);
    d[n - 1] = 0;
    return d;
}

const char *dxlog_hr(HRESULT r)
{
    char b[16];
    if (r == S_OK)
        return "S_OK";
    snprintf(b, sizeof b, "%08lx", (unsigned long)r);
    return keep(b);
}

const char *log_guid(const GUID *g)
{
    char b[48];
    if (!g)
        return "NULL";
    for (const struct iface *i = dxlog_ifaces; i->name; i++)
        if (IsEqualGUID(g, i->iid)) {
            snprintf(b, sizeof b, "IID_%s", i->name);
            return keep(b);
        }
    snprintf(b, sizeof b, "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", (unsigned long)g->Data1,
             g->Data2, g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5],
             g->Data4[6], g->Data4[7]);
    return keep(b);
}

const char *log_rect(const RECT *r)
{
    char b[64];
    if (!r)
        return "NULL";
    snprintf(b, sizeof b, "(%ld,%ld)-(%ld,%ld)", r->left, r->top, r->right, r->bottom);
    return keep(b);
}

/* the pixel format and colour keys of a surface description, when its
 * flags say they are filled in: " pf 41 rgb f800/7e0/1f", " fourcc YUY2",
 * " cksrc 0-0" */
static int log_pf_keys(char *b, int n, DWORD flags, const DDPIXELFORMAT *pf, const DDCOLORKEY *k)
{
    int at = 0;
    if (flags & DDSD_PIXELFORMAT) {
        if (pf->dwFlags & DDPF_FOURCC) {
            char c[5];
            memcpy(c, &pf->dwFourCC, 4);
            c[4] = 0;
            at += snprintf(b + at, n - at, " fourcc %s", c);
        } else {
            at += snprintf(b + at, n - at, " pf %lx", pf->dwFlags);
            if (pf->dwFlags & DDPF_RGB)
                at += snprintf(b + at, n - at, " rgb %lx/%lx/%lx", pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask);
        }
    }
    /* DDSD_CKDESTOVERLAY 2000, CKDESTBLT 4000, CKSRCOVERLAY 8000, CKSRCBLT 10000; the keys follow in the same order */
    static const char *const names[] = { "ckdestovl", "ckdest", "cksrcovl", "cksrc" };
    for (int i = 0; i < 4 && at < n; i++)
        if (flags & (DDSD_CKDESTOVERLAY << i))
            at += snprintf(b + at, n - at, " %s %lx-%lx", names[i], k[i].dwColorSpaceLowValue,
                           k[i].dwColorSpaceHighValue);
    return at;
}

const char *log_ddsd(const DDSURFACEDESC *d)
{
    char b[256];
    if (!d)
        return "NULL";
    int at = snprintf(b, sizeof b, "{flags %lx %lux%lu caps %lx bpp %lu", d->dwFlags, d->dwWidth, d->dwHeight,
                      d->ddsCaps.dwCaps, d->ddpfPixelFormat.dwRGBBitCount);
    at += log_pf_keys(b + at, sizeof b - at - 2, d->dwFlags, &d->ddpfPixelFormat, &d->ddckCKDestOverlay);
    snprintf(b + at, sizeof b - at, "}");
    return keep(b);
}

const char *log_ddsd2(const DDSURFACEDESC2 *d)
{
    char b[256];
    if (!d)
        return "NULL";
    int at = snprintf(b, sizeof b, "{flags %lx %lux%lu caps %lx %lx bpp %lu", d->dwFlags, d->dwWidth,
                      d->dwHeight, d->ddsCaps.dwCaps, d->ddsCaps.dwCaps2, d->ddpfPixelFormat.dwRGBBitCount);
    at += log_pf_keys(b + at, sizeof b - at - 2, d->dwFlags, &d->ddpfPixelFormat, &d->ddckCKDestOverlay);
    snprintf(b + at, sizeof b - at, "}");
    return keep(b);
}

const char *log_ckey(const DDCOLORKEY *k)
{
    char b[48];
    if (!k)
        return "NULL";
    if (IsBadReadPtr(k, sizeof *k))
        return "?";
    snprintf(b, sizeof b, "{%lx-%lx}", k->dwColorSpaceLowValue, k->dwColorSpaceHighValue);
    return keep(b);
}

/* a DWORD the call wrote back (GetAvailableVidMem, GetScanLine, ...) */
const char *log_dword(const DWORD *d)
{
    char b[24];
    if (!d)
        return "NULL";
    if (IsBadReadPtr(d, sizeof *d))
        return "?";
    snprintf(b, sizeof b, "{%lx}", *d);
    return keep(b);
}

/* the parts of a DDCAPS that say where surfaces can go: the caps words,
 * the video memory and the surface caps */
const char *log_ddcaps(const DDCAPS *c)
{
    char b[128];
    if (!c)
        return "NULL";
    if (IsBadReadPtr(c, sizeof(DWORD) * 16))
        return "?";
    snprintf(b, sizeof b, "{caps %lx caps2 %lx ck %lx fx %lx vidmem %lx free %lx ddscaps %lx}",
             c->dwCaps, c->dwCaps2, c->dwCKeyCaps, c->dwFXCaps, c->dwVidMemTotal, c->dwVidMemFree,
             c->ddsCaps.dwCaps);
    return keep(b);
}

/* the fields of a DDBLTFX that a game commonly fills: the fill colour, the
 * raster operation, the mirroring and the override keys */
const char *log_bltfx(const DDBLTFX *f)
{
    char b[128];
    if (!f)
        return "NULL";
    if (IsBadReadPtr(f, sizeof *f))
        return "?";
    snprintf(b, sizeof b, "{fill %lx rop %lx ddfx %lx ckdest %lx-%lx cksrc %lx-%lx}", f->dwFillColor, f->dwROP,
             f->dwDDFX, f->ddckDestColorkey.dwColorSpaceLowValue, f->ddckDestColorkey.dwColorSpaceHighValue,
             f->ddckSrcColorkey.dwColorSpaceLowValue, f->ddckSrcColorkey.dwColorSpaceHighValue);
    return keep(b);
}

const char *log_dsbd(const DSBUFFERDESC *d)
{
    char b[160];
    if (!d)
        return "NULL";
    if (d->lpwfxFormat)
        snprintf(b, sizeof b, "{flags %lx bytes %lu %lu Hz %u bits %u ch}", d->dwFlags, d->dwBufferBytes,
                 d->lpwfxFormat->nSamplesPerSec, d->lpwfxFormat->wBitsPerSample, d->lpwfxFormat->nChannels);
    else
        snprintf(b, sizeof b, "{flags %lx bytes %lu}", d->dwFlags, d->dwBufferBytes);
    return keep(b);
}

const char *log_str(const char *s)
{
    char b[80];
    if (!s)
        return "NULL";
    if (IsBadStringPtrA(s, 64))
        return "?";
    snprintf(b, sizeof b, "\"%.60s\"", s);
    return keep(b);
}

/* ------------------------------------------------- the system's DLL */

static struct {
    const char *name;
    HMODULE h;
} reals[4];

FARPROC dxlog_real(const char *dll, const char *fn)
{
    int k;
    for (k = 0; k < 4 && reals[k].name && lstrcmpiA(reals[k].name, dll); k++)
        ;
    if (k == 4)
        return NULL;
    if (!reals[k].name) {
        char path[MAX_PATH];
        reals[k].name = dll;
        /* the system's copy; when the system gives our own module back
         * (one module of a name per process), the copy next to us that
         * dxlog.md says to make: DDRAW.DLL -> DDRAW_.DLL */
        UINT n = GetSystemDirectoryA(path, MAX_PATH - 20);
        wsprintfA(path + n, "\\%s.DLL", dll);
        reals[k].h = LoadLibraryA(path);
        if (!reals[k].h || reals[k].h == self) {
            n = GetModuleFileNameA(self, path, sizeof path);
            while (n && path[n - 1] != '\\')
                n--;
            wsprintfA(path + n, "%s_.DLL", dll);
            reals[k].h = LoadLibraryA(path);
        }
        dxlog("%s: the real DLL is %s (%p)", dll, path, (void *)reals[k].h);
    }
    FARPROC f = reals[k].h ? GetProcAddress(reals[k].h, fn) : NULL;
    if (!f)
        dxlog("%s!%s: not in the real DLL", dll, fn);
    return f;
}

/* ----------------------------------------------------- class factories */

struct factory {
    const void *const *vt;
    IClassFactory *real;
    LONG ref;
};

static HRESULT WINAPI f_qi(struct factory *f, REFIID r, void **out)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IClassFactory)) {
        *out = f;
        InterlockedIncrement(&f->ref);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(struct factory *f) { return InterlockedIncrement(&f->ref); }
static ULONG WINAPI f_release(struct factory *f)
{
    LONG n = InterlockedDecrement(&f->ref);
    if (!n) {
        IClassFactory_Release(f->real);
        HeapFree(GetProcessHeap(), 0, f);
    }
    return n;
}
static HRESULT WINAPI f_create(struct factory *f, IUnknown *outer, REFIID r, void **out)
{
    HRESULT hr = IClassFactory_CreateInstance(f->real, outer, r, out);
    if (SUCCEEDED(hr) && out && *out && !outer)
        *out = dxlog_wrap_iid(r, *out);
    dxlog("IClassFactory::CreateInstance(%p, %s) = %s", (void *)outer, log_guid(r), dxlog_hr(hr));
    return hr;
}
static HRESULT WINAPI f_lock(struct factory *f, BOOL l) { return IClassFactory_LockServer(f->real, l); }
static const void *const fac_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };

HRESULT dxlog_class_object(const char *dll, REFCLSID c, REFIID r, void **out)
{
    HRESULT (WINAPI *get)(REFCLSID, REFIID, void **) = (void *)dxlog_real(dll, "DllGetClassObject");
    HRESULT hr = get ? get(c, &IID_IClassFactory, out) : CLASS_E_CLASSNOTAVAILABLE;
    if (SUCCEEDED(hr)) {
        struct factory *f = HeapAlloc(GetProcessHeap(), 0, sizeof *f);
        if (f) {
            f->vt = fac_vt;
            f->real = *out;
            f->ref = 1;
            hr = f_qi(f, r, out);
            f_release(f);
        }
    }
    dxlog("%s!DllGetClassObject(%s, %s) = %s", dll, log_guid(c), log_guid(r), dxlog_hr(hr));
    return hr;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        self = h;
        DisableThreadLibraryCalls(h);
        char name[MAX_PATH];
        GetModuleFileNameA(NULL, name, sizeof name);
        dxlog("dxlog: loaded into %s", name);
    } else if (why == DLL_PROCESS_DETACH && file != INVALID_HANDLE_VALUE) {
        dxlog("dxlog: unloaded");
        CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
    }
    return TRUE;
}
