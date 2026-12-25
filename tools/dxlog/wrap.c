/* wrap.c - stand-ins for the system's DirectX DLLs: the table of wrapped
 * interfaces, loading the system's DLL and wrapped class factories, for the
 * call logger (docs/directx/dxlog.md) and the frame counter
 * (docs/directx/framerate.md). Imports only KERNEL32 and USER32.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxlog.h"

#define MAGIC 0x474F4C44        /* "DLOG" */
#ifdef DXLOG_COUNT
#define WRAP_LOG(...) ((void)0)
#else
#define WRAP_LOG dxlog
#endif

static CRITICAL_SECTION cs;
static HMODULE self;

void wrap_init(HMODULE h)
{
    self = h;
    InitializeCriticalSection(&cs);
}

#define BUCKETS 1024
static struct wrap *table[BUCKETS];

static unsigned slot(void *real) { return ((ULONG_PTR)real >> 4) % BUCKETS; }

void *dxlog_wrap(const struct iface *i, void *real)
{
    if (!real)
        return NULL;
    if (((struct wrap *)real)->magic == MAGIC)     /* ours already */
        return real;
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
    if (w)
        w->tag = 0;             /* the address may belong to another object now */
    LeaveCriticalSection(&cs);
    return w ? (void *)w : real;
}

void *dxlog_wrap_iid(REFIID iid, void *real)
{
    for (const struct iface *i = dxlog_ifaces; i->name; i++)
        if (IsEqualGUID(iid, i->iid))
            return dxlog_wrap(i, real);
    /* Direct3D 3: a surface gives its device for the device's GUID */
    static const IID *const devices[] = { &IID_IDirect3DRampDevice, &IID_IDirect3DRGBDevice, &IID_IDirect3DMMXDevice,
                                          &IID_IDirect3DHALDevice };
    for (unsigned k = 0; k < sizeof devices / sizeof *devices; k++)
        if (IsEqualGUID(iid, devices[k]))
            return dxlog_wrap_iid(&IID_IDirect3DDevice, real);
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

/* ------------------------------------------------- the system's DLL */

static struct {
    const char *name;
    HMODULE h;
} reals[4];

#ifdef DXLOG_COUNT
/* Makes the copy, unless there is one of the same size. */
static void wrap_copy(const char *dll, const char *to)
{
    char from[MAX_PATH];
    WIN32_FIND_DATAA a, b;
    wsprintfA(from + GetSystemDirectoryA(from, MAX_PATH - 20), "\\%s.DLL", dll);
    HANDLE f = FindFirstFileA(from, &a), t = FindFirstFileA(to, &b);
    if (f != INVALID_HANDLE_VALUE)
        FindClose(f);
    if (t != INVALID_HANDLE_VALUE)
        FindClose(t);
    if (f != INVALID_HANDLE_VALUE && (t == INVALID_HANDLE_VALUE || a.nFileSizeLow != b.nFileSizeLow))
        CopyFileA(from, to, FALSE);
}
#endif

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
#ifdef DXLOG_COUNT
            wrap_copy(dll, path);
#endif
            reals[k].h = LoadLibraryA(path);
        }
        WRAP_LOG("%s: the real DLL is %s (%p)", dll, path, (void *)reals[k].h);
    }
    FARPROC f = reals[k].h ? GetProcAddress(reals[k].h, fn) : NULL;
    if (!f)
        WRAP_LOG("%s!%s: not in the real DLL", dll, fn);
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
    WRAP_LOG("IClassFactory::CreateInstance(%p, %s) = %s", (void *)outer, log_guid(r), dxlog_hr(hr));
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
    WRAP_LOG("%s!DllGetClassObject(%s, %s) = %s", dll, log_guid(c), log_guid(r), dxlog_hr(hr));
    return hr;
}
