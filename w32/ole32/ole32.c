/* OLE32.DLL for win98rw: the task allocator, GUID strings, drag and drop
 * (RegisterDragDrop, DoDragDrop with the default pointers of ole32.rc)
 * and the clipboard calls, as documented in the SDK. COM
 * activation (CoInitialize, CoCreateInstance, the server registry) is in
 * com.c, structured storage (compound files) and streams in storage.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define _OLE32_
#include "../lib/mini.h"
#include <objbase.h>
#include "../lib/guidstr.h"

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

/* ------------------------------------------------------------ versions */

EXPORT DWORD WINAPI CoBuildVersion(void) { return MAKELONG(23, 4); }
EXPORT DWORD WINAPI OleBuildVersion(void) { return MAKELONG(23, 4); }
EXPORT HRESULT WINAPI CoLockObjectExternal(LPUNKNOWN u, BOOL l, BOOL last) { return S_OK; }
EXPORT HRESULT WINAPI CoDisconnectObject(LPUNKNOWN u, DWORD r) { return S_OK; }
EXPORT DWORD WINAPI CoGetCurrentProcess(void) { return GetCurrentProcessId(); }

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

EXPORT INT WINAPI StringFromGUID2(REFGUID g, LPOLESTR s, INT n)
{
    char a[39];
    if (n < 39)
        return 0;
    guid_str(g, a);
    for (int i = 0; i < 39; i++)
        s[i] = a[i];
    return 39;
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

EXPORT HRESULT WINAPI CLSIDFromString(LPCOLESTR s, LPCLSID g)
{
    if (!g)
        return E_INVALIDARG;
    if (!s || !*s) {            /* as Wine's tests show Windows doing */
        *g = CLSID_NULL;
        return S_OK;
    }
    if (*s != '{')              /* a ProgID */
        return CLSIDFromProgID(s, g) == S_OK ? S_OK : CO_E_CLASSSTRING;
    char a[37];
    int i = 0;
    for (; i < 36 && s[i + 1]; i++)
        a[i] = s[i + 1] < 128 ? (char)s[i + 1] : '?';
    a[i] = 0;
    return i == 36 && s[37] == '}' && guid_from(a, g) ? S_OK : CO_E_CLASSSTRING;
}
EXPORT HRESULT WINAPI IIDFromString(LPCOLESTR s, LPIID g) { return CLSIDFromString(s, g); }

/* ---------------------------------------- drag and drop, clipboard */

/* The drop targets: OLE32 is one copy for every process, and a target's
 * interface is in its own process's memory, so DoDragDrop only finds the
 * targets of the process that drags. */
#define MAX_TARGETS 64
static struct { HWND h; LPDROPTARGET t; DWORD pid; } targets[MAX_TARGETS];

static int target_at(HWND h)
{
    for (int i = 0; i < MAX_TARGETS; i++)
        if (targets[i].h == h && targets[i].t)
            return i;
    return -1;
}

EXPORT HRESULT WINAPI RegisterDragDrop(HWND h, LPDROPTARGET t)
{
    if (!t)
        return E_INVALIDARG;
    if (!IsWindow(h))
        return DRAGDROP_E_INVALIDHWND;
    int i = target_at(h);
    if (i >= 0 && IsWindow(targets[i].h) && targets[i].pid == GetCurrentProcessId())
        return DRAGDROP_E_ALREADYREGISTERED;
    if (i < 0)                          /* a free entry, or one whose window is gone */
        for (i = 0; i < MAX_TARGETS && targets[i].t && IsWindow(targets[i].h); i++)
            ;
    if (i >= MAX_TARGETS)
        return E_OUTOFMEMORY;
    IDropTarget_AddRef(t);
    targets[i].h = h;
    targets[i].t = t;
    targets[i].pid = GetCurrentProcessId();
    return S_OK;
}

EXPORT HRESULT WINAPI RevokeDragDrop(HWND h)
{
    int i = target_at(h);
    if (i < 0)
        return DRAGDROP_E_NOTREGISTERED;
    LPDROPTARGET t = targets[i].t;
    targets[i].t = NULL;
    targets[i].h = NULL;
    if (targets[i].pid == GetCurrentProcessId())
        IDropTarget_Release(t);
    return S_OK;
}

/* the target under the pointer: the window or its nearest parent that
 * registered one in this process */
static LPDROPTARGET target_under(POINT p, HWND *win)
{
    DWORD me = GetCurrentProcessId();
    for (HWND h = WindowFromPoint(p); h; h = GetParent(h)) {
        int i = target_at(h);
        if (i >= 0 && targets[i].pid == me) {
            *win = h;
            return targets[i].t;
        }
    }
    *win = NULL;
    return NULL;
}

static DWORD drag_keys(void)
{
    DWORD k = 0;
    if (GetKeyState(VK_LBUTTON) < 0) k |= MK_LBUTTON;
    if (GetKeyState(VK_RBUTTON) < 0) k |= MK_RBUTTON;
    if (GetKeyState(VK_MBUTTON) < 0) k |= MK_MBUTTON;
    if (GetKeyState(VK_SHIFT) < 0) k |= MK_SHIFT;
    if (GetKeyState(VK_CONTROL) < 0) k |= MK_CONTROL;
    if (GetKeyState(VK_MENU) < 0) k |= 0x20;            /* MK_ALT */
    return k;
}

/* the default pointers (DRAGDROP_S_USEDEFAULTCURSORS): OLE32's own
 * resources 1 to 3 (ole32.rc), the "no" pointer where nothing can drop */
static HCURSOR drag_cursor(DWORD e)
{
    int id = e & DROPEFFECT_MOVE ? 1 : e & DROPEFFECT_COPY ? 2 : e & DROPEFFECT_LINK ? 3 : 0;
    return id ? LoadCursorA(GetModuleHandleA("OLE32.DLL"), MAKEINTRESOURCEA(id)) : LoadCursorA(NULL, IDC_NO);
}

/* A modal loop, as in Windows: the mouse is captured by a hidden window
 * while the source (QueryContinueDrag) says go on; the target under the
 * pointer hears DragEnter, DragOver and DragLeave, the one under it at
 * the end Drop. Other messages are dispatched as usual. */
EXPORT HRESULT WINAPI DoDragDrop(LPDATAOBJECT d, LPDROPSOURCE s, DWORD ok, LPDWORD eff)
{
    if (!d || !s || !eff)
        return E_INVALIDARG;
    *eff = DROPEFFECT_NONE;
    static ATOM cls;
    HINSTANCE me = GetModuleHandleA("OLE32.DLL");
    if (!cls) {
        WNDCLASSA wc = { 0, DefWindowProcA, 0, 0, me, NULL, NULL, NULL, NULL, "W98RWOleDrag" };
        cls = RegisterClassA(&wc);
    }
    HWND cap = CreateWindowExA(0, "W98RWOleDrag", "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, me, NULL);
    if (cap)
        SetCapture(cap);
    IDataObject_AddRef(d);
    LPDROPTARGET cur = NULL;
    HWND curw = NULL;
    DWORD e = DROPEFFECT_NONE, keys = drag_keys(), fb = (DWORD)-1;
    HRESULT hr;
    POINT p;
    for (;;) {
        keys = drag_keys();
        hr = IDropSource_QueryContinueDrag(s, GetKeyState(VK_ESCAPE) < 0, keys);
        if (hr != S_OK)
            break;
        GetCursorPos(&p);
        POINTL pl = { p.x, p.y };
        HWND w;
        LPDROPTARGET t = target_under(p, &w);
        if (t != cur || w != curw) {
            if (cur)
                IDropTarget_DragLeave(cur);
            cur = t;
            curw = w;
            e = ok;
            if (cur && FAILED(IDropTarget_DragEnter(cur, d, keys, pl, &e)))
                cur = NULL;
            if (!cur)
                e = DROPEFFECT_NONE;
        } else if (cur) {
            e = ok;
            if (FAILED(IDropTarget_DragOver(cur, keys, pl, &e)))
                e = DROPEFFECT_NONE;
        }
        e &= ok | DROPEFFECT_SCROLL;
        if (e != fb) {
            fb = e;
            if (IDropSource_GiveFeedback(s, e) == DRAGDROP_S_USEDEFAULTCURSORS)
                SetCursor(drag_cursor(e & ~DROPEFFECT_SCROLL));
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT);
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if ((m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) ||
                (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST))
                continue;               /* the drag's own: the loop reads the state */
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (hr == DRAGDROP_S_DROP && cur) {
        POINTL pl = { p.x, p.y };
        e = ok;
        if (FAILED(IDropTarget_Drop(cur, d, keys, pl, &e)))
            e = DROPEFFECT_NONE;
        *eff = e & ok;
        if (!*eff)
            hr = DRAGDROP_S_CANCEL;
    } else {
        if (cur)
            IDropTarget_DragLeave(cur);
        if (hr == DRAGDROP_S_DROP)
            hr = DRAGDROP_S_CANCEL;     /* dropped where nothing takes it */
    }
    IDataObject_Release(d);
    if (cap) {
        ReleaseCapture();
        DestroyWindow(cap);
    }
    SetCursor(LoadCursorA(NULL, IDC_ARROW));
    return hr;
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

EXPORT HRESULT WINAPI CreateBindCtx(DWORD r, LPBC *b) { *b = NULL; return E_NOTIMPL; }
EXPORT HRESULT WINAPI OleLoadPicture(LPSTREAM s, LONG n, BOOL r, REFIID i, LPVOID *o) { *o = NULL; return E_NOTIMPL; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

/* IsEqualGUID is a macro in the SDK headers, but Windows 98's OLE32 also
 * exports it, and Delphi's VCL (VCLDB30.DPL) imports it. */
BOOL WINAPI ole_IsEqualGUID(REFGUID a, REFGUID b) { return !memcmp(a, b, sizeof(GUID)); }
__asm__(".section .drectve\n.ascii \" -export:IsEqualGUID=ole_IsEqualGUID@8\"\n.text\n");
