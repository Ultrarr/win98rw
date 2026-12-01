/* OLE32.DLL for win98rw: the part of COM that programs without COM
 * servers of their own touch. COM itself is not here: no class is
 * registered, so CoCreateInstance and CoGetClassObject answer
 * REGDB_E_CLASSNOTREG, and the program takes its fallback path (IrfanView
 * and Winamp both do). The task allocator, GUID strings, drag and drop
 * registration and the clipboard calls behave as documented in the SDK.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define _OLE32_
#include "../lib/mini.h"
#include <objbase.h>

/* ------------------------------------------------ the task allocator */

static HANDLE heap(void) { return GetProcessHeap(); }

EXPORT LPVOID WINAPI CoTaskMemAlloc(SIZE_T n) { return HeapAlloc(heap(), 0, n ? n : 1); }
EXPORT LPVOID WINAPI CoTaskMemRealloc(LPVOID p, SIZE_T n)
{
    if (!p)
        return CoTaskMemAlloc(n);
    return HeapReAlloc(heap(), 0, p, n ? n : 1);
}
EXPORT void WINAPI CoTaskMemFree(LPVOID p) { if (p) HeapFree(heap(), 0, p); }

static HRESULT STDMETHODCALLTYPE m_qi(IMalloc *t, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IMalloc)) {
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE m_ref(IMalloc *t) { return 1; }
static void *STDMETHODCALLTYPE m_alloc(IMalloc *t, SIZE_T n) { return CoTaskMemAlloc(n); }
static void *STDMETHODCALLTYPE m_realloc(IMalloc *t, void *p, SIZE_T n) { return CoTaskMemRealloc(p, n); }
static void STDMETHODCALLTYPE m_free(IMalloc *t, void *p) { CoTaskMemFree(p); }
static SIZE_T STDMETHODCALLTYPE m_size(IMalloc *t, void *p) { return p ? HeapSize(heap(), 0, p) : (SIZE_T)-1; }
static int STDMETHODCALLTYPE m_did(IMalloc *t, void *p) { return p ? 1 : -1; }
static void STDMETHODCALLTYPE m_min(IMalloc *t) { }
static IMallocVtbl malloc_vt = { m_qi, m_ref, m_ref, m_alloc, m_realloc, m_free, m_size, m_did, m_min };
static IMalloc the_malloc = { &malloc_vt };

EXPORT HRESULT WINAPI CoGetMalloc(DWORD ctx, LPMALLOC *m)
{
    if (!m)
        return E_INVALIDARG;
    *m = &the_malloc;
    return S_OK;
}

/* ------------------------------------------------------ initialization */

EXPORT HRESULT WINAPI CoInitializeEx(LPVOID r, DWORD f) { return S_OK; }
EXPORT HRESULT WINAPI CoInitialize(LPVOID r) { return S_OK; }
EXPORT void WINAPI CoUninitialize(void) { }
EXPORT HRESULT WINAPI OleInitialize(LPVOID r) { return S_OK; }
EXPORT void WINAPI OleUninitialize(void) { }
EXPORT DWORD WINAPI CoBuildVersion(void) { return MAKELONG(23, 4); }
EXPORT DWORD WINAPI OleBuildVersion(void) { return MAKELONG(23, 4); }
EXPORT void WINAPI CoFreeUnusedLibraries(void) { }
EXPORT void WINAPI CoFreeAllLibraries(void) { }
EXPORT HRESULT WINAPI CoLockObjectExternal(LPUNKNOWN u, BOOL l, BOOL last) { return S_OK; }
EXPORT HRESULT WINAPI CoDisconnectObject(LPUNKNOWN u, DWORD r) { return S_OK; }
EXPORT DWORD WINAPI CoGetCurrentProcess(void) { return GetCurrentProcessId(); }

/* ------------------------------------------------------------ classes */

EXPORT HRESULT WINAPI CoCreateInstance(REFCLSID c, LPUNKNOWN outer, DWORD ctx, REFIID r, LPVOID *o)
{
    if (o)
        *o = NULL;
    return REGDB_E_CLASSNOTREG;
}
EXPORT HRESULT WINAPI CoGetClassObject(REFCLSID c, DWORD ctx, LPVOID info, REFIID r, LPVOID *o)
{
    if (o)
        *o = NULL;
    return REGDB_E_CLASSNOTREG;
}
EXPORT HRESULT WINAPI CoRegisterClassObject(REFCLSID c, LPUNKNOWN u, DWORD ctx, DWORD f, LPDWORD reg)
{
    if (reg)
        *reg = 1;
    return S_OK;
}
EXPORT HRESULT WINAPI CoRevokeClassObject(DWORD reg) { return S_OK; }
EXPORT HRESULT WINAPI CLSIDFromProgID(LPCOLESTR p, LPCLSID c) { return CO_E_CLASSSTRING; }
EXPORT HRESULT WINAPI ProgIDFromCLSID(REFCLSID c, LPOLESTR *p) { return REGDB_E_CLASSNOTREG; }
EXPORT HRESULT WINAPI CoCreateGuid(GUID *g)
{
    static DWORD n;
    DWORD t = GetTickCount() ^ (++n * 2654435761u);
    g->Data1 = t;
    g->Data2 = (WORD)GetCurrentProcessId();
    g->Data3 = 0x4000 | (WORD)(n & 0x0FFF);
    for (int i = 0; i < 8; i++)
        g->Data4[i] = (BYTE)((t >> (i * 3)) ^ (n * 31 + i));
    g->Data4[0] = (g->Data4[0] & 0x3F) | 0x80;
    return S_OK;
}

/* -------------------------------------------------------- GUID strings */

static const char hex[] = "0123456789ABCDEF";

EXPORT INT WINAPI StringFromGUID2(REFGUID g, LPOLESTR s, INT n)
{
    if (n < 39)
        return 0;
    u8 b[16];
    b[0] = (u8)(g->Data1 >> 24); b[1] = (u8)(g->Data1 >> 16); b[2] = (u8)(g->Data1 >> 8); b[3] = (u8)g->Data1;
    b[4] = (u8)(g->Data2 >> 8); b[5] = (u8)g->Data2; b[6] = (u8)(g->Data3 >> 8); b[7] = (u8)g->Data3;
    memcpy(b + 8, g->Data4, 8);
    int k = 0;
    s[k++] = '{';
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            s[k++] = '-';
        s[k++] = hex[b[i] >> 4];
        s[k++] = hex[b[i] & 15];
    }
    s[k++] = '}';
    s[k++] = 0;
    return k;
}

EXPORT HRESULT WINAPI StringFromCLSID(REFCLSID c, LPOLESTR *s)
{
    *s = CoTaskMemAlloc(39 * sizeof(WCHAR));
    if (!*s)
        return E_OUTOFMEMORY;
    StringFromGUID2(c, *s, 39);
    return S_OK;
}
EXPORT HRESULT WINAPI StringFromIID(REFIID r, LPOLESTR *s) { return StringFromCLSID(r, s); }

static int hexval(WCHAR c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

EXPORT HRESULT WINAPI CLSIDFromString(LPCOLESTR s, LPCLSID g)
{
    if (!s || !g)
        return E_INVALIDARG;
    u8 b[16];
    int k = 0;
    if (*s++ != '{')
        return CO_E_CLASSSTRING;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            if (s[k++] != '-')
                return CO_E_CLASSSTRING;
        int h = hexval(s[k]), l = hexval(s[k + 1]);
        if (h < 0 || l < 0)
            return CO_E_CLASSSTRING;
        b[i] = (u8)(h << 4 | l);
        k += 2;
    }
    if (s[k] != '}')
        return CO_E_CLASSSTRING;
    g->Data1 = (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
    g->Data2 = (WORD)(b[4] << 8 | b[5]);
    g->Data3 = (WORD)(b[6] << 8 | b[7]);
    memcpy(g->Data4, b + 8, 8);
    return S_OK;
}
EXPORT HRESULT WINAPI IIDFromString(LPCOLESTR s, LPIID g) { return CLSIDFromString(s, g); }

/* ---------------------------------------- drag and drop, clipboard */

EXPORT HRESULT WINAPI RegisterDragDrop(HWND h, LPDROPTARGET t) { return IsWindow(h) ? S_OK : DRAGDROP_E_INVALIDHWND; }
EXPORT HRESULT WINAPI RevokeDragDrop(HWND h) { return S_OK; }
EXPORT HRESULT WINAPI DoDragDrop(LPDATAOBJECT d, LPDROPSOURCE s, DWORD ok, LPDWORD eff)
{
    if (eff)
        *eff = DROPEFFECT_NONE;
    return DRAGDROP_S_CANCEL;
}
EXPORT HRESULT WINAPI OleSetClipboard(LPDATAOBJECT d) { return d ? CLIPBRD_E_CANT_OPEN : S_OK; }
EXPORT HRESULT WINAPI OleGetClipboard(LPDATAOBJECT *d) { *d = NULL; return CLIPBRD_E_CANT_OPEN; }
EXPORT HRESULT WINAPI OleFlushClipboard(void) { return S_OK; }
EXPORT HRESULT WINAPI OleIsCurrentClipboard(LPDATAOBJECT d) { return S_FALSE; }

EXPORT void WINAPI ReleaseStgMedium(LPSTGMEDIUM m)
{
    if (!m)
        return;
    switch (m->tymed) {
    case TYMED_HGLOBAL:
        if (!m->pUnkForRelease && m->hGlobal)
            GlobalFree(m->hGlobal);
        break;
    case TYMED_GDI:
        if (!m->pUnkForRelease && m->hBitmap)
            DeleteObject(m->hBitmap);
        break;
    case TYMED_ISTREAM:
        if (m->pstm)
            IStream_Release(m->pstm);
        break;
    default:
        break;
    }
    if (m->pUnkForRelease)
        IUnknown_Release(m->pUnkForRelease);
    m->tymed = TYMED_NULL;
}

EXPORT HRESULT WINAPI CreateStreamOnHGlobal(HGLOBAL h, BOOL del, LPSTREAM *s) { *s = NULL; return E_NOTIMPL; }
EXPORT HRESULT WINAPI GetHGlobalFromStream(LPSTREAM s, HGLOBAL *h) { return E_INVALIDARG; }
EXPORT HRESULT WINAPI CreateBindCtx(DWORD r, LPBC *b) { *b = NULL; return E_NOTIMPL; }
EXPORT HRESULT WINAPI StgCreateDocfile(const OLECHAR *n, DWORD m, DWORD r, IStorage **s) { *s = NULL; return STG_E_INVALIDFUNCTION; }
EXPORT HRESULT WINAPI StgOpenStorage(const OLECHAR *n, IStorage *p, DWORD m, SNB x, DWORD r, IStorage **s) { *s = NULL; return STG_E_FILENOTFOUND; }
EXPORT HRESULT WINAPI StgIsStorageFile(const OLECHAR *n) { return S_FALSE; }
EXPORT HRESULT WINAPI OleLoadPicture(LPSTREAM s, LONG n, BOOL r, REFIID i, LPVOID *o) { *o = NULL; return E_NOTIMPL; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
