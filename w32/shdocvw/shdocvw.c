/* SHDOCVW.DLL for win98rw: the WebBrowser control (Shell.Explorer) as a
 * stub. win98rw has no web browser and no network, but programs of the
 * Windows 98 era embed the control in their own windows (Winamp 2's
 * Minibrowser) and give up, or leave an empty frame, when it cannot be
 * created. This control can be created, embedded in place and told to
 * navigate; it shows an empty white page and reports every navigation as
 * complete.
 *
 * What it serves, following the Platform SDK documentation of the
 * WebBrowser control and of OLE embedding:
 *   - IWebBrowser2 (with IWebBrowserApp, IWebBrowser and IDispatch):
 *     Navigate and Navigate2 remember the address, LocationURL and
 *     LocationName give it back, ReadyState is READYSTATE_COMPLETE, Busy
 *     is FALSE, the window properties (Left, Top, Width, Height, Visible)
 *     work on the control's window; the rest succeed and do nothing.
 *     IDispatch has no type information: hosts use the vtable.
 *   - IOleObject, IOleInPlaceObject, IOleInPlaceActiveObject, IOleControl
 *     and IPersistStreamInit, as a container needs to site the control
 *     and activate it in place: DoVerb makes a child window of the
 *     container's window ("Shell Embedding", white) at the place the
 *     container's IOleInPlaceSite gives, SetObjectRects moves it, Close
 *     and InPlaceDeactivate destroy it.
 *   - IConnectionPointContainer with points for DWebBrowserEvents2,
 *     DWebBrowserEvents and IPropertyNotifySink: hosts can connect their
 *     event sinks. After a navigation the control fires NavigateComplete2
 *     and DocumentComplete to DWebBrowserEvents2 sinks, posted to its own
 *     window so that they arrive after Navigate has returned, as they do
 *     from a real page load.
 *
 * Classes: CLSID_WebBrowser (Shell.Explorer.2) and CLSID_WebBrowser_V1
 * (Shell.Explorer.1), registered by SHDOCVW.INF. Choices of our own are
 * marked "our choice".
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include "../lib/mini.h"
#include <ole2.h>
#include <olectl.h>
#include <ocidl.h>
#include <exdisp.h>
#include <exdispid.h>

/* the interface and class IDs (the documented values), here instead of
 * the large uuid library */
#define OLE(n, a) const GUID n = { a, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } }
OLE(IID_IUnknown, 0x00000000);
OLE(IID_IClassFactory, 0x00000001);
OLE(IID_IPersist, 0x0000010c);
OLE(IID_IOleObject, 0x00000112);
OLE(IID_IOleInPlaceObject, 0x00000113);
OLE(IID_IOleWindow, 0x00000114);
OLE(IID_IOleInPlaceActiveObject, 0x00000117);
OLE(IID_IOleInPlaceSite, 0x00000119);
OLE(IID_IDispatch, 0x00020400);
OLE(IID_IWebBrowserApp, 0x0002df05);
const GUID IID_NULL = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
const GUID IID_IWebBrowser = { 0xeab22ac1, 0x30c1, 0x11cf, { 0xa7, 0xeb, 0x00, 0x00, 0xc0, 0x5b, 0xae, 0x0b } };
const GUID DIID_DWebBrowserEvents = { 0xeab22ac2, 0x30c1, 0x11cf, { 0xa7, 0xeb, 0x00, 0x00, 0xc0, 0x5b, 0xae, 0x0b } };
const GUID CLSID_WebBrowser_V1 = { 0xeab22ac3, 0x30c1, 0x11cf, { 0xa7, 0xeb, 0x00, 0x00, 0xc0, 0x5b, 0xae, 0x0b } };
const GUID IID_IWebBrowser2 = { 0xd30c1661, 0xcdaf, 0x11d0, { 0x8a, 0x3e, 0x00, 0xc0, 0x4f, 0xc9, 0xe2, 0x6e } };
const GUID DIID_DWebBrowserEvents2 = { 0x34a715a0, 0x6587, 0x11d0, { 0x92, 0x4a, 0x00, 0x20, 0xaf, 0xc7, 0xac, 0x4d } };
const GUID CLSID_WebBrowser = { 0x8856f961, 0x340a, 0x11d0, { 0xa9, 0x6b, 0x00, 0xc0, 0x4f, 0xd7, 0x05, 0xa2 } };
const GUID IID_IOleControl = { 0xb196b288, 0xbab4, 0x101a, { 0xb6, 0x9c, 0x00, 0xaa, 0x00, 0x34, 0x1d, 0x07 } };
const GUID IID_IConnectionPointContainer = { 0xb196b284, 0xbab4, 0x101a, { 0xb6, 0x9c, 0x00, 0xaa, 0x00, 0x34, 0x1d, 0x07 } };
const GUID IID_IConnectionPoint = { 0xb196b286, 0xbab4, 0x101a, { 0xb6, 0x9c, 0x00, 0xaa, 0x00, 0x34, 0x1d, 0x07 } };
const GUID IID_IPropertyNotifySink = { 0x9bfbbc02, 0xeff1, 0x101a, { 0x84, 0xed, 0x00, 0xaa, 0x00, 0x34, 0x1d, 0x07 } };
const GUID IID_IPersistStreamInit = { 0x7fd52380, 0x4e07, 0x101b, { 0xae, 0x2d, 0x08, 0x00, 0x2b, 0x2e, 0xc7, 0x13 } };

static HINSTANCE module;
static LONG objects;                    /* live objects and factory locks */
static const char wnd_class[] = "Shell Embedding";
static int class_done;
#define WM_W98RW_DONE (WM_USER + 0x101) /* our choice: the deferred events */

static int same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

static unsigned wlen(const WCHAR *s)
{
    unsigned n = 0;
    while (s && s[n])
        n++;
    return n;
}

/* --------------------------------------------------------------- object */

#define MAX_SINKS 4
struct point {
    IConnectionPointVtbl *vt;
    struct wb *wb;
    const IID *iid;
    IUnknown *sink[MAX_SINKS];
};

struct wb {
    IWebBrowser2Vtbl *vt;               /* also IWebBrowserApp, IWebBrowser, IDispatch */
    IOleObjectVtbl *ovt;
    IOleInPlaceObjectVtbl *ipvt;        /* also IOleWindow */
    IOleInPlaceActiveObjectVtbl *avt;
    IOleControlVtbl *cvt;
    IPersistStreamInitVtbl *pvt;
    IConnectionPointContainerVtbl *cpvt;
    LONG ref;
    CLSID clsid;
    IOleClientSite *site;
    IOleInPlaceSite *ipsite;            /* while active in place */
    HWND wnd;
    SIZEL extent;                       /* HIMETRIC */
    VARIANT_BOOL visible, silent, offline, sbar, tbar, mbar, full, theater, abar, resize, regb, regd;
    WCHAR *url;                         /* the last address navigated to */
    struct point pt[3];
};

#define WB(p, f) ((struct wb *)((BYTE *)(p) - __builtin_offsetof(struct wb, f)))

static const IID *const point_iids[3] = { &DIID_DWebBrowserEvents2, &DIID_DWebBrowserEvents, &IID_IPropertyNotifySink };

static void wb_deactivate(struct wb *w);

static HRESULT wb_qi(struct wb *w, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(riid, &IID_IUnknown) || same(riid, &IID_IDispatch) || same(riid, &IID_IWebBrowser) ||
        same(riid, &IID_IWebBrowserApp) || same(riid, &IID_IWebBrowser2))
        *out = &w->vt;
    else if (same(riid, &IID_IOleObject))
        *out = &w->ovt;
    else if (same(riid, &IID_IOleWindow) || same(riid, &IID_IOleInPlaceObject))
        *out = &w->ipvt;
    else if (same(riid, &IID_IOleInPlaceActiveObject))
        *out = &w->avt;
    else if (same(riid, &IID_IOleControl))
        *out = &w->cvt;
    else if (same(riid, &IID_IPersist) || same(riid, &IID_IPersistStreamInit))
        *out = &w->pvt;
    else if (same(riid, &IID_IConnectionPointContainer))
        *out = &w->cpvt;
    else
        return E_NOINTERFACE;
    InterlockedIncrement(&w->ref);
    return S_OK;
}

static ULONG wb_addref(struct wb *w) { return InterlockedIncrement(&w->ref); }

static ULONG wb_release(struct wb *w)
{
    LONG r = InterlockedDecrement(&w->ref);
    if (r)
        return r;
    w->ref = 1;                         /* no re-entry from the calls below */
    wb_deactivate(w);
    if (w->wnd)
        DestroyWindow(w->wnd);
    if (w->site)
        IOleClientSite_Release(w->site);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < MAX_SINKS; j++)
            if (w->pt[i].sink[j])
                IUnknown_Release(w->pt[i].sink[j]);
    mem_free(w->url);
    mem_free(w);
    InterlockedDecrement(&objects);
    return 0;
}

/* The control's window: a white page. Our choice: it is a plain child
 * window (no inner "Shell DocObject View" or "Internet Explorer_Server"
 * windows, which only a real document would need). */
static LRESULT CALLBACK wb_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp);

static void register_class(void)
{
    if (class_done)
        return;
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.style = CS_HREDRAW | CS_VREDRAW;
    c.lpfnWndProc = wb_wndproc;
    c.hInstance = module;
    c.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    c.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    c.lpszClassName = wnd_class;
    if (RegisterClassA(&c))
        class_done = 1;
}

/* the window rectangle of the control: pos clipped to clip, in the
 * container window's client coordinates */
static void place(struct wb *w, const RECT *pos)
{
    if (w->wnd && pos)
        MoveWindow(w->wnd, pos->left, pos->top, pos->right - pos->left, pos->bottom - pos->top, TRUE);
}

/* in-place activation (OLEIVERB_INPLACEACTIVATE and the verbs that imply
 * it): the container's site says where the control goes */
static HRESULT wb_activate(struct wb *w, HWND parent_hint, const RECT *pos_hint)
{
    if (w->wnd) {
        ShowWindow(w->wnd, SW_SHOW);
        return S_OK;
    }
    if (!w->site)
        return E_UNEXPECTED;
    IOleInPlaceSite *ips = NULL;
    if (FAILED(IOleClientSite_QueryInterface(w->site, &IID_IOleInPlaceSite, (void **)&ips)) || !ips)
        return E_NOINTERFACE;
    if (IOleInPlaceSite_CanInPlaceActivate(ips) != S_OK) {
        IOleInPlaceSite_Release(ips);
        return E_FAIL;
    }
    IOleInPlaceSite_OnInPlaceActivate(ips);
    HWND parent = NULL;
    if (FAILED(IOleInPlaceSite_GetWindow(ips, &parent)) || !parent)
        parent = parent_hint;
    RECT pos, clip;
    rc_set(&pos, 0, 0, 0, 0);
    clip = pos;
    IOleInPlaceFrame *frame = NULL;
    IOleInPlaceUIWindow *doc = NULL;
    OLEINPLACEFRAMEINFO fi;
    memset(&fi, 0, sizeof fi);
    fi.cb = sizeof fi;
    if (SUCCEEDED(IOleInPlaceSite_GetWindowContext(ips, &frame, &doc, &pos, &clip, &fi))) {
        if (frame)
            IOleInPlaceFrame_Release(frame);
        if (doc)
            IOleInPlaceUIWindow_Release(doc);
    } else if (pos_hint)
        pos = *pos_hint;
    register_class();
    w->wnd = CreateWindowExA(0, wnd_class, "", WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, pos.left, pos.top,
                             pos.right - pos.left, pos.bottom - pos.top, parent, NULL, module, NULL);
    if (!w->wnd) {
        IOleInPlaceSite_OnInPlaceDeactivate(ips);
        IOleInPlaceSite_Release(ips);
        return E_FAIL;
    }
    SetWindowLongA(w->wnd, GWL_USERDATA, (LONG)w);
    w->ipsite = ips;
    if (w->visible)
        ShowWindow(w->wnd, SW_SHOW);
    return S_OK;
}

static void wb_deactivate(struct wb *w)
{
    if (w->wnd) {
        SetWindowLongA(w->wnd, GWL_USERDATA, 0);
        DestroyWindow(w->wnd);
        w->wnd = NULL;
    }
    if (w->ipsite) {
        IOleInPlaceSite *s = w->ipsite;
        w->ipsite = NULL;
        IOleInPlaceSite_OnInPlaceDeactivate(s);
        IOleInPlaceSite_Release(s);
    }
}

/* DWebBrowserEvents2: NavigateComplete2(pDisp, URL) and
 * DocumentComplete(pDisp, URL); the arguments go in reverse order */
static void fire(struct wb *w, DISPID id)
{
    VARIANT url, args[2];
    VariantInit(&url);
    url.vt = VT_BSTR;
    url.bstrVal = SysAllocString(w->url ? w->url : L"");
    args[0].vt = VT_VARIANT | VT_BYREF;
    args[0].pvarVal = &url;
    args[1].vt = VT_DISPATCH;
    args[1].pdispVal = (IDispatch *)&w->vt;
    DISPPARAMS dp = { args, NULL, 2, 0 };
    for (int j = 0; j < MAX_SINKS; j++) {
        IUnknown *s = w->pt[0].sink[j];
        if (!s)
            continue;
        IDispatch *d = NULL;
        if (SUCCEEDED(IUnknown_QueryInterface(s, &IID_IDispatch, (void **)&d)) && d) {
            IDispatch_Invoke(d, id, &IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, NULL, NULL, NULL);
            IDispatch_Release(d);
        }
    }
    SysFreeString(url.bstrVal);
}

static LRESULT CALLBACK wb_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wb *w = (struct wb *)GetWindowLongA(h, GWL_USERDATA);
    if (m == WM_W98RW_DONE && w) {
        wb_addref(w);
        fire(w, DISPID_NAVIGATECOMPLETE2);
        fire(w, DISPID_DOCUMENTCOMPLETE);
        wb_release(w);
        return 0;
    }
    if (m == WM_MOUSEACTIVATE)
        return MA_ACTIVATE;
    return DefWindowProcA(h, m, wp, lp);
}

/* --------------------------------------------------------- IWebBrowser2 */

#define THIS_WB struct wb *w = WB(s, vt)

static HRESULT WINAPI b_qi(IWebBrowser2 *s, REFIID r, void **o) { THIS_WB; return wb_qi(w, r, o); }
static ULONG WINAPI b_addref(IWebBrowser2 *s) { THIS_WB; return wb_addref(w); }
static ULONG WINAPI b_release(IWebBrowser2 *s) { THIS_WB; return wb_release(w); }

/* IDispatch: no type information; our choice: hosts of this control call
 * it through the vtable, so names and Invoke are not served */
static HRESULT WINAPI b_tcount(IWebBrowser2 *s, UINT *n)
{
    if (!n)
        return E_INVALIDARG;
    *n = 0;
    return S_OK;
}
static HRESULT WINAPI b_tinfo(IWebBrowser2 *s, UINT i, LCID l, ITypeInfo **t)
{
    if (t)
        *t = NULL;
    return DISP_E_BADINDEX;
}
static HRESULT WINAPI b_names(IWebBrowser2 *s, REFIID r, LPOLESTR *n, UINT c, LCID l, DISPID *ids)
{
    for (UINT i = 0; ids && i < c; i++)
        ids[i] = DISPID_UNKNOWN;
    return DISP_E_UNKNOWNNAME;
}
static HRESULT WINAPI b_invoke(IWebBrowser2 *s, DISPID id, REFIID r, LCID l, WORD f, DISPPARAMS *p, VARIANT *res,
                               EXCEPINFO *e, UINT *a)
{
    return DISP_E_MEMBERNOTFOUND;
}

static HRESULT WINAPI b_nothing(IWebBrowser2 *s) { return S_OK; }
static HRESULT WINAPI b_refresh2(IWebBrowser2 *s, VARIANT *level) { return S_OK; }

static HRESULT navigate(struct wb *w, const WCHAR *url)
{
    unsigned n = wlen(url);
    WCHAR *c = mem_alloc((n + 1) * sizeof(WCHAR));
    if (!c)
        return E_OUTOFMEMORY;
    memcpy(c, url ? url : L"", n * sizeof(WCHAR));
    mem_free(w->url);
    w->url = c;
    if (w->wnd) {
        InvalidateRect(w->wnd, NULL, TRUE);
        PostMessageA(w->wnd, WM_W98RW_DONE, 0, 0);
    }
    return S_OK;
}

static HRESULT WINAPI b_navigate(IWebBrowser2 *s, BSTR url, VARIANT *flags, VARIANT *target, VARIANT *post,
                                 VARIANT *headers)
{
    THIS_WB;
    return navigate(w, url);
}

static HRESULT WINAPI b_navigate2(IWebBrowser2 *s, VARIANT *url, VARIANT *flags, VARIANT *target, VARIANT *post,
                                  VARIANT *headers)
{
    THIS_WB;
    if (!url)
        return E_INVALIDARG;
    VARIANT *v = url;
    if (v->vt == (VT_VARIANT | VT_BYREF) && v->pvarVal)
        v = v->pvarVal;
    if (v->vt == VT_BSTR)
        return navigate(w, v->bstrVal);
    if (v->vt == (VT_BSTR | VT_BYREF) && v->pbstrVal)
        return navigate(w, *v->pbstrVal);
    /* our choice: a PIDL or another kind of target opens an empty page */
    return navigate(w, L"about:blank");
}

static HRESULT WINAPI b_self(IWebBrowser2 *s, IDispatch **d)
{
    THIS_WB;
    if (!d)
        return E_POINTER;
    *d = (IDispatch *)&w->vt;
    wb_addref(w);
    return S_OK;
}

/* Parent and Container: the client site's container, as IDispatch, when
 * it has one */
static HRESULT WINAPI b_parent(IWebBrowser2 *s, IDispatch **d)
{
    THIS_WB;
    if (!d)
        return E_POINTER;
    *d = NULL;
    IOleContainer *c = NULL;
    if (w->site && SUCCEEDED(IOleClientSite_GetContainer(w->site, &c)) && c) {
        IOleContainer_QueryInterface(c, &IID_IDispatch, (void **)d);
        IOleContainer_Release(c);
    }
    return S_OK;
}

static HRESULT WINAPI b_document(IWebBrowser2 *s, IDispatch **d)
{
    if (!d)
        return E_POINTER;
    *d = NULL;                          /* no document object: an empty page */
    return S_FALSE;
}

static HRESULT WINAPI b_toplevel(IWebBrowser2 *s, VARIANT_BOOL *b)
{
    if (!b)
        return E_POINTER;
    *b = VARIANT_FALSE;                 /* the control, not a browser frame */
    return S_OK;
}

static HRESULT bstr_out(BSTR *out, const WCHAR *s)
{
    if (!out)
        return E_POINTER;
    *out = SysAllocString(s ? s : L"");
    return *out ? S_OK : E_OUTOFMEMORY;
}

static HRESULT WINAPI b_type(IWebBrowser2 *s, BSTR *t) { return bstr_out(t, L"HTML Document"); }

/* the window rectangle, relative to the container window */
static RECT wnd_rect(struct wb *w)
{
    RECT r;
    rc_set(&r, 0, 0, 0, 0);
    if (w->wnd) {
        GetWindowRect(w->wnd, &r);
        HWND p = GetParent(w->wnd);
        if (p)
            MapWindowPoints(NULL, p, (POINT *)&r, 2);
    }
    return r;
}

static HRESULT get_coord(struct wb *w, long *v, int which)
{
    if (!v)
        return E_POINTER;
    RECT r = wnd_rect(w);
    *v = which == 0 ? r.left : which == 1 ? r.top : which == 2 ? r.right - r.left : r.bottom - r.top;
    return S_OK;
}

static HRESULT put_coord(struct wb *w, long v, int which)
{
    if (!w->wnd)
        return S_OK;
    RECT r = wnd_rect(w);
    int x = r.left, y = r.top, cx = r.right - r.left, cy = r.bottom - r.top;
    if (which == 0)
        x = v;
    else if (which == 1)
        y = v;
    else if (which == 2)
        cx = v;
    else
        cy = v;
    MoveWindow(w->wnd, x, y, cx, cy, TRUE);
    return S_OK;
}

static HRESULT WINAPI b_get_left(IWebBrowser2 *s, long *v) { THIS_WB; return get_coord(w, v, 0); }
static HRESULT WINAPI b_put_left(IWebBrowser2 *s, long v) { THIS_WB; return put_coord(w, v, 0); }
static HRESULT WINAPI b_get_top(IWebBrowser2 *s, long *v) { THIS_WB; return get_coord(w, v, 1); }
static HRESULT WINAPI b_put_top(IWebBrowser2 *s, long v) { THIS_WB; return put_coord(w, v, 1); }
static HRESULT WINAPI b_get_width(IWebBrowser2 *s, long *v) { THIS_WB; return get_coord(w, v, 2); }
static HRESULT WINAPI b_put_width(IWebBrowser2 *s, long v) { THIS_WB; return put_coord(w, v, 2); }
static HRESULT WINAPI b_get_height(IWebBrowser2 *s, long *v) { THIS_WB; return get_coord(w, v, 3); }
static HRESULT WINAPI b_put_height(IWebBrowser2 *s, long v) { THIS_WB; return put_coord(w, v, 3); }

static HRESULT WINAPI b_locname(IWebBrowser2 *s, BSTR *n) { THIS_WB; return bstr_out(n, w->url); }
static HRESULT WINAPI b_locurl(IWebBrowser2 *s, BSTR *n) { THIS_WB; return bstr_out(n, w->url); }

static HRESULT WINAPI b_busy(IWebBrowser2 *s, VARIANT_BOOL *b)
{
    if (!b)
        return E_POINTER;
    *b = VARIANT_FALSE;
    return S_OK;
}

static HRESULT WINAPI b_quit(IWebBrowser2 *s) { return E_FAIL; }      /* only a browser frame quits */
static HRESULT WINAPI b_c2w(IWebBrowser2 *s, int *cx, int *cy) { return S_OK; }
static HRESULT WINAPI b_putprop(IWebBrowser2 *s, BSTR p, VARIANT v) { return S_OK; }
static HRESULT WINAPI b_getprop(IWebBrowser2 *s, BSTR p, VARIANT *v)
{
    if (!v)
        return E_POINTER;
    VariantInit(v);
    return S_OK;
}
static HRESULT WINAPI b_name(IWebBrowser2 *s, BSTR *n) { return bstr_out(n, L"Microsoft Web Browser Control"); }
static HRESULT WINAPI b_hwnd(IWebBrowser2 *s, SHANDLE_PTR *h)
{
    if (!h)
        return E_POINTER;
    *h = 0;
    return E_FAIL;                      /* the control has no frame window */
}
static HRESULT WINAPI b_fullname(IWebBrowser2 *s, BSTR *n)
{
    char a[MAX_PATH];
    WCHAR u[MAX_PATH];
    if (!GetModuleFileNameA(module, a, sizeof a))
        strncpy_(a, "SHDOCVW.DLL", sizeof a);
    MultiByteToWideChar(CP_ACP, 0, a, -1, u, MAX_PATH);
    return bstr_out(n, u);
}
static HRESULT WINAPI b_path(IWebBrowser2 *s, BSTR *n)
{
    char a[MAX_PATH];
    WCHAR u[MAX_PATH];
    if (!GetModuleFileNameA(module, a, sizeof a))
        a[0] = 0;
    char *slash = NULL;
    for (char *p = a; *p; p++)
        if (*p == '\\')
            slash = p;
    if (slash)
        slash[1] = 0;
    MultiByteToWideChar(CP_ACP, 0, a, -1, u, MAX_PATH);
    return bstr_out(n, u);
}

static HRESULT get_bool(VARIANT_BOOL *out, VARIANT_BOOL v)
{
    if (!out)
        return E_POINTER;
    *out = v;
    return S_OK;
}
#define BOOLPROP(name, field)                                                                                  \
    static HRESULT WINAPI b_get_##name(IWebBrowser2 *s, VARIANT_BOOL *v) { THIS_WB; return get_bool(v, w->field); } \
    static HRESULT WINAPI b_put_##name(IWebBrowser2 *s, VARIANT_BOOL v) { THIS_WB; w->field = v ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; }
BOOLPROP(sbar, sbar)
BOOLPROP(mbar, mbar)
BOOLPROP(full, full)
BOOLPROP(offline, offline)
BOOLPROP(silent, silent)
BOOLPROP(regb, regb)
BOOLPROP(regd, regd)
BOOLPROP(theater, theater)
BOOLPROP(abar, abar)
BOOLPROP(resize, resize)

static HRESULT WINAPI b_get_visible(IWebBrowser2 *s, VARIANT_BOOL *v) { THIS_WB; return get_bool(v, w->visible); }
static HRESULT WINAPI b_put_visible(IWebBrowser2 *s, VARIANT_BOOL v)
{
    THIS_WB;
    w->visible = v ? VARIANT_TRUE : VARIANT_FALSE;
    if (w->wnd)
        ShowWindow(w->wnd, v ? SW_SHOW : SW_HIDE);
    return S_OK;
}
static HRESULT WINAPI b_get_stext(IWebBrowser2 *s, BSTR *t) { return bstr_out(t, L""); }
static HRESULT WINAPI b_put_stext(IWebBrowser2 *s, BSTR t) { return S_OK; }
static HRESULT WINAPI b_get_tbar(IWebBrowser2 *s, int *v)
{
    THIS_WB;
    if (!v)
        return E_POINTER;
    *v = w->tbar ? 1 : 0;
    return S_OK;
}
static HRESULT WINAPI b_put_tbar(IWebBrowser2 *s, int v) { THIS_WB; w->tbar = v ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; }

static HRESULT WINAPI b_qstatus(IWebBrowser2 *s, OLECMDID c, OLECMDF *f)
{
    if (!f)
        return E_POINTER;
    *f = OLECMDF_SUPPORTED;             /* our choice: nothing is enabled on an empty page */
    return S_OK;
}
static HRESULT WINAPI b_exec(IWebBrowser2 *s, OLECMDID c, OLECMDEXECOPT o, VARIANT *in, VARIANT *out) { return S_OK; }
static HRESULT WINAPI b_bar(IWebBrowser2 *s, VARIANT *id, VARIANT *show, VARIANT *size) { return S_OK; }
static HRESULT WINAPI b_ready(IWebBrowser2 *s, READYSTATE *r)
{
    if (!r)
        return E_POINTER;
    *r = READYSTATE_COMPLETE;
    return S_OK;
}

static IWebBrowser2Vtbl b_vtbl = {
    b_qi, b_addref, b_release,
    b_tcount, b_tinfo, b_names, b_invoke,
    /* IWebBrowser */
    b_nothing, b_nothing, b_nothing, b_nothing,             /* GoBack, GoForward, GoHome, GoSearch */
    b_navigate, b_nothing, b_refresh2, b_nothing,           /* Navigate, Refresh, Refresh2, Stop */
    b_self, b_parent, b_parent, b_document, b_toplevel,     /* Application, Parent, Container, Document, TopLevelContainer */
    b_type,
    b_get_left, b_put_left, b_get_top, b_put_top, b_get_width, b_put_width, b_get_height, b_put_height,
    b_locname, b_locurl, b_busy,
    /* IWebBrowserApp */
    b_quit, b_c2w, b_putprop, b_getprop, b_name, b_hwnd, b_fullname, b_path,
    b_get_visible, b_put_visible, b_get_sbar, b_put_sbar, b_get_stext, b_put_stext,
    b_get_tbar, b_put_tbar, b_get_mbar, b_put_mbar, b_get_full, b_put_full,
    /* IWebBrowser2 */
    b_navigate2, b_qstatus, b_exec, b_bar, b_ready,
    b_get_offline, b_put_offline, b_get_silent, b_put_silent, b_get_regb, b_put_regb, b_get_regd, b_put_regd,
    b_get_theater, b_put_theater, b_get_abar, b_put_abar, b_get_resize, b_put_resize,
};

/* ----------------------------------------------------------- IOleObject */

#define THIS_O struct wb *w = WB(s, ovt)

static HRESULT WINAPI o_qi(IOleObject *s, REFIID r, void **o) { THIS_O; return wb_qi(w, r, o); }
static ULONG WINAPI o_addref(IOleObject *s) { THIS_O; return wb_addref(w); }
static ULONG WINAPI o_release(IOleObject *s) { THIS_O; return wb_release(w); }

static HRESULT WINAPI o_setsite(IOleObject *s, IOleClientSite *site)
{
    THIS_O;
    if (site == w->site)
        return S_OK;
    if (!site)
        wb_deactivate(w);
    if (site)
        IOleClientSite_AddRef(site);
    if (w->site)
        IOleClientSite_Release(w->site);
    w->site = site;
    return S_OK;
}

static HRESULT WINAPI o_getsite(IOleObject *s, IOleClientSite **site)
{
    THIS_O;
    if (!site)
        return E_POINTER;
    *site = w->site;
    if (w->site)
        IOleClientSite_AddRef(w->site);
    return S_OK;
}

static HRESULT WINAPI o_hostnames(IOleObject *s, LPCOLESTR a, LPCOLESTR o) { return S_OK; }
static HRESULT WINAPI o_close(IOleObject *s, DWORD save) { THIS_O; wb_deactivate(w); return S_OK; }
static HRESULT WINAPI o_setmoniker(IOleObject *s, DWORD which, IMoniker *m) { return E_NOTIMPL; }
static HRESULT WINAPI o_getmoniker(IOleObject *s, DWORD a, DWORD which, IMoniker **m)
{
    if (m)
        *m = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI o_initdata(IOleObject *s, IDataObject *d, BOOL c, DWORD r) { return E_NOTIMPL; }
static HRESULT WINAPI o_clipdata(IOleObject *s, DWORD r, IDataObject **d)
{
    if (d)
        *d = NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI o_doverb(IOleObject *s, LONG verb, LPMSG msg, IOleClientSite *site, LONG index, HWND parent,
                               LPCRECT pos)
{
    THIS_O;
    if (site && site != w->site)
        o_setsite(s, site);
    switch (verb) {
    case OLEIVERB_HIDE:
        if (w->wnd)
            ShowWindow(w->wnd, SW_HIDE);
        return S_OK;
    case OLEIVERB_PRIMARY:
    case OLEIVERB_SHOW:
    case OLEIVERB_OPEN:
    case OLEIVERB_INPLACEACTIVATE:
    case OLEIVERB_UIACTIVATE:
        w->visible = VARIANT_TRUE;
        return wb_activate(w, parent, pos);
    default:
        return verb < 0 ? E_NOTIMPL : OLEOBJ_S_INVALIDVERB;
    }
}

static HRESULT WINAPI o_enumverbs(IOleObject *s, IEnumOLEVERB **e)
{
    if (e)
        *e = NULL;
    return OLEOBJ_E_NOVERBS;
}
static HRESULT WINAPI o_update(IOleObject *s) { return S_OK; }
static HRESULT WINAPI o_uptodate(IOleObject *s) { return S_OK; }
static HRESULT WINAPI o_userclass(IOleObject *s, CLSID *c)
{
    THIS_O;
    if (!c)
        return E_POINTER;
    *c = w->clsid;
    return S_OK;
}
static HRESULT WINAPI o_usertype(IOleObject *s, DWORD form, LPOLESTR *t)
{
    if (t)
        *t = NULL;
    return OLE_S_USEREG;
}
static HRESULT WINAPI o_setextent(IOleObject *s, DWORD aspect, SIZEL *sz)
{
    THIS_O;
    if (!sz)
        return E_INVALIDARG;
    w->extent = *sz;
    return S_OK;
}
static HRESULT WINAPI o_getextent(IOleObject *s, DWORD aspect, SIZEL *sz)
{
    THIS_O;
    if (!sz)
        return E_INVALIDARG;
    *sz = w->extent;
    return S_OK;
}
static HRESULT WINAPI o_advise(IOleObject *s, IAdviseSink *a, DWORD *c)
{
    if (c)
        *c = 0;
    return OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT WINAPI o_unadvise(IOleObject *s, DWORD c) { return OLE_E_NOCONNECTION; }
static HRESULT WINAPI o_enumadvise(IOleObject *s, IEnumSTATDATA **e)
{
    if (e)
        *e = NULL;
    return OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT WINAPI o_miscstatus(IOleObject *s, DWORD aspect, DWORD *st)
{
    if (!st)
        return E_POINTER;
    *st = OLEMISC_SETCLIENTSITEFIRST | OLEMISC_ACTIVATEWHENVISIBLE | OLEMISC_INSIDEOUT | OLEMISC_CANTLINKINSIDE |
          OLEMISC_RECOMPOSEONRESIZE;
    return S_OK;
}
static HRESULT WINAPI o_colors(IOleObject *s, LOGPALETTE *p) { return E_NOTIMPL; }

static IOleObjectVtbl o_vtbl = {
    o_qi, o_addref, o_release, o_setsite, o_getsite, o_hostnames, o_close, o_setmoniker, o_getmoniker,
    o_initdata, o_clipdata, o_doverb, o_enumverbs, o_update, o_uptodate, o_userclass, o_usertype,
    o_setextent, o_getextent, o_advise, o_unadvise, o_enumadvise, o_miscstatus, o_colors,
};

/* ---------------------------------------------------- IOleInPlaceObject */

#define THIS_IP struct wb *w = WB(s, ipvt)

static HRESULT WINAPI ip_qi(IOleInPlaceObject *s, REFIID r, void **o) { THIS_IP; return wb_qi(w, r, o); }
static ULONG WINAPI ip_addref(IOleInPlaceObject *s) { THIS_IP; return wb_addref(w); }
static ULONG WINAPI ip_release(IOleInPlaceObject *s) { THIS_IP; return wb_release(w); }

static HRESULT get_window(struct wb *w, HWND *h)
{
    if (!h)
        return E_POINTER;
    *h = w->wnd;
    return w->wnd ? S_OK : E_FAIL;
}

static HRESULT WINAPI ip_window(IOleInPlaceObject *s, HWND *h) { THIS_IP; return get_window(w, h); }
static HRESULT WINAPI ip_help(IOleInPlaceObject *s, BOOL on) { return E_NOTIMPL; }
static HRESULT WINAPI ip_deactivate(IOleInPlaceObject *s) { THIS_IP; wb_deactivate(w); return S_OK; }
static HRESULT WINAPI ip_uideactivate(IOleInPlaceObject *s) { return S_OK; }
static HRESULT WINAPI ip_rects(IOleInPlaceObject *s, LPCRECT pos, LPCRECT clip)
{
    THIS_IP;
    if (!pos)
        return E_INVALIDARG;
    place(w, pos);
    return S_OK;
}
static HRESULT WINAPI ip_undo(IOleInPlaceObject *s) { return E_NOTIMPL; }

static IOleInPlaceObjectVtbl ip_vtbl = {
    ip_qi, ip_addref, ip_release, ip_window, ip_help, ip_deactivate, ip_uideactivate, ip_rects, ip_undo,
};

/* ---------------------------------------------- IOleInPlaceActiveObject */

#define THIS_A struct wb *w = WB(s, avt)

static HRESULT WINAPI a_qi(IOleInPlaceActiveObject *s, REFIID r, void **o) { THIS_A; return wb_qi(w, r, o); }
static ULONG WINAPI a_addref(IOleInPlaceActiveObject *s) { THIS_A; return wb_addref(w); }
static ULONG WINAPI a_release(IOleInPlaceActiveObject *s) { THIS_A; return wb_release(w); }
static HRESULT WINAPI a_window(IOleInPlaceActiveObject *s, HWND *h) { THIS_A; return get_window(w, h); }
static HRESULT WINAPI a_help(IOleInPlaceActiveObject *s, BOOL on) { return E_NOTIMPL; }
static HRESULT WINAPI a_accel(IOleInPlaceActiveObject *s, LPMSG m) { return S_FALSE; }
static HRESULT WINAPI a_frame(IOleInPlaceActiveObject *s, BOOL on) { return S_OK; }
static HRESULT WINAPI a_doc(IOleInPlaceActiveObject *s, BOOL on) { return S_OK; }
static HRESULT WINAPI a_border(IOleInPlaceActiveObject *s, LPCRECT r, IOleInPlaceUIWindow *u, BOOL f) { return S_OK; }
static HRESULT WINAPI a_modeless(IOleInPlaceActiveObject *s, BOOL on) { return S_OK; }

static IOleInPlaceActiveObjectVtbl a_vtbl = {
    a_qi, a_addref, a_release, a_window, a_help, a_accel, a_frame, a_doc, a_border, a_modeless,
};

/* ----------------------------------------------------------- IOleControl */

#define THIS_C struct wb *w = WB(s, cvt)

static HRESULT WINAPI c_qi(IOleControl *s, REFIID r, void **o) { THIS_C; return wb_qi(w, r, o); }
static ULONG WINAPI c_addref(IOleControl *s) { THIS_C; return wb_addref(w); }
static ULONG WINAPI c_release(IOleControl *s) { THIS_C; return wb_release(w); }
static HRESULT WINAPI c_info(IOleControl *s, CONTROLINFO *ci) { return E_NOTIMPL; }
static HRESULT WINAPI c_mnemonic(IOleControl *s, MSG *m) { return E_NOTIMPL; }
static HRESULT WINAPI c_ambient(IOleControl *s, DISPID id) { return S_OK; }
static HRESULT WINAPI c_freeze(IOleControl *s, BOOL f) { return S_OK; }

static IOleControlVtbl c_vtbl = { c_qi, c_addref, c_release, c_info, c_mnemonic, c_ambient, c_freeze };

/* --------------------------------------------------- IPersistStreamInit */

#define THIS_P struct wb *w = WB(s, pvt)

static HRESULT WINAPI p_qi(IPersistStreamInit *s, REFIID r, void **o) { THIS_P; return wb_qi(w, r, o); }
static ULONG WINAPI p_addref(IPersistStreamInit *s) { THIS_P; return wb_addref(w); }
static ULONG WINAPI p_release(IPersistStreamInit *s) { THIS_P; return wb_release(w); }
static HRESULT WINAPI p_classid(IPersistStreamInit *s, CLSID *c)
{
    THIS_P;
    if (!c)
        return E_POINTER;
    *c = w->clsid;
    return S_OK;
}
static HRESULT WINAPI p_dirty(IPersistStreamInit *s) { return S_FALSE; }
/* our choice: no saved state (the address is not kept in the stream) */
static HRESULT WINAPI p_load(IPersistStreamInit *s, LPSTREAM st) { return S_OK; }
static HRESULT WINAPI p_save(IPersistStreamInit *s, LPSTREAM st, BOOL clear) { return S_OK; }
static HRESULT WINAPI p_size(IPersistStreamInit *s, ULARGE_INTEGER *n)
{
    if (!n)
        return E_POINTER;
    n->QuadPart = 0;
    return S_OK;
}
static HRESULT WINAPI p_initnew(IPersistStreamInit *s) { return S_OK; }

static IPersistStreamInitVtbl p_vtbl = {
    p_qi, p_addref, p_release, p_classid, p_dirty, p_load, p_save, p_size, p_initnew,
};

/* ------------------------------------- connection points for event sinks */

static HRESULT WINAPI cp_qi(IConnectionPoint *s, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!same(r, &IID_IUnknown) && !same(r, &IID_IConnectionPoint))
        return E_NOINTERFACE;
    *o = s;
    IConnectionPoint_AddRef(s);
    return S_OK;
}
static ULONG WINAPI cp_addref(IConnectionPoint *s) { return wb_addref(((struct point *)s)->wb); }
static ULONG WINAPI cp_release(IConnectionPoint *s) { return wb_release(((struct point *)s)->wb); }
static HRESULT WINAPI cp_iid(IConnectionPoint *s, IID *i)
{
    if (!i)
        return E_POINTER;
    *i = *((struct point *)s)->iid;
    return S_OK;
}
static HRESULT WINAPI cp_container(IConnectionPoint *s, IConnectionPointContainer **c)
{
    if (!c)
        return E_POINTER;
    struct wb *w = ((struct point *)s)->wb;
    *c = (IConnectionPointContainer *)&w->cpvt;
    wb_addref(w);
    return S_OK;
}
static HRESULT WINAPI cp_advise(IConnectionPoint *s, IUnknown *sink, DWORD *cookie)
{
    struct point *p = (struct point *)s;
    if (!sink || !cookie)
        return E_POINTER;
    *cookie = 0;
    IUnknown *u = NULL;
    /* the sink must serve the point's interface (or IDispatch for the
     * dispinterfaces) */
    if (FAILED(IUnknown_QueryInterface(sink, p->iid, (void **)&u)) &&
        (p->iid == &IID_IPropertyNotifySink || FAILED(IUnknown_QueryInterface(sink, &IID_IDispatch, (void **)&u))))
        return CONNECT_E_CANNOTCONNECT;
    for (int j = 0; j < MAX_SINKS; j++)
        if (!p->sink[j]) {
            p->sink[j] = u;
            *cookie = j + 1;
            return S_OK;
        }
    IUnknown_Release(u);
    return CONNECT_E_ADVISELIMIT;
}
static HRESULT WINAPI cp_unadvise(IConnectionPoint *s, DWORD cookie)
{
    struct point *p = (struct point *)s;
    if (cookie < 1 || cookie > MAX_SINKS || !p->sink[cookie - 1])
        return CONNECT_E_NOCONNECTION;
    IUnknown *u = p->sink[cookie - 1];
    p->sink[cookie - 1] = NULL;
    IUnknown_Release(u);
    return S_OK;
}
static HRESULT WINAPI cp_enum(IConnectionPoint *s, IEnumConnections **e)
{
    if (e)
        *e = NULL;
    return E_NOTIMPL;
}

static IConnectionPointVtbl cp_vtbl = {
    cp_qi, cp_addref, cp_release, cp_iid, cp_container, cp_advise, cp_unadvise, cp_enum,
};

#define THIS_CP struct wb *w = WB(s, cpvt)

static HRESULT WINAPI cc_qi(IConnectionPointContainer *s, REFIID r, void **o) { THIS_CP; return wb_qi(w, r, o); }
static ULONG WINAPI cc_addref(IConnectionPointContainer *s) { THIS_CP; return wb_addref(w); }
static ULONG WINAPI cc_release(IConnectionPointContainer *s) { THIS_CP; return wb_release(w); }
static HRESULT WINAPI cc_enum(IConnectionPointContainer *s, IEnumConnectionPoints **e)
{
    if (e)
        *e = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI cc_find(IConnectionPointContainer *s, REFIID r, IConnectionPoint **out)
{
    THIS_CP;
    if (!out)
        return E_POINTER;
    *out = NULL;
    for (int i = 0; i < 3; i++)
        if (same(r, point_iids[i])) {
            *out = (IConnectionPoint *)&w->pt[i];
            wb_addref(w);
            return S_OK;
        }
    return CONNECT_E_NOCONNECTION;
}

static IConnectionPointContainerVtbl cc_vtbl = { cc_qi, cc_addref, cc_release, cc_enum, cc_find };

/* ---------------------------------------------------------- class factory */

static HRESULT create(REFCLSID clsid, IUnknown *outer, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    struct wb *w = mem_alloc(sizeof *w);
    if (!w)
        return E_OUTOFMEMORY;
    w->vt = &b_vtbl;
    w->ovt = &o_vtbl;
    w->ipvt = &ip_vtbl;
    w->avt = &a_vtbl;
    w->cvt = &c_vtbl;
    w->pvt = &p_vtbl;
    w->cpvt = &cc_vtbl;
    w->ref = 1;
    w->clsid = *clsid;
    w->extent.cx = w->extent.cy = 2540 * 4;   /* our choice: 4 inches until the host sets it */
    w->sbar = w->mbar = w->tbar = w->abar = w->resize = w->regd = VARIANT_TRUE;
    for (int i = 0; i < 3; i++) {
        w->pt[i].vt = &cp_vtbl;
        w->pt[i].wb = w;
        w->pt[i].iid = point_iids[i];
    }
    InterlockedIncrement(&objects);
    HRESULT hr = wb_qi(w, riid, out);
    wb_release(w);
    return hr;
}

struct factory {
    IClassFactoryVtbl *vt;
    const CLSID *clsid;
};

static HRESULT WINAPI f_qi(IClassFactory *s, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!same(r, &IID_IUnknown) && !same(r, &IID_IClassFactory))
        return E_NOINTERFACE;
    *o = s;
    return S_OK;
}
static ULONG WINAPI f_addref(IClassFactory *s) { return 2; }
static ULONG WINAPI f_release(IClassFactory *s) { return 1; }
static HRESULT WINAPI f_create(IClassFactory *s, IUnknown *outer, REFIID r, void **o)
{
    return create(((struct factory *)s)->clsid, outer, r, o);
}
static HRESULT WINAPI f_lock(IClassFactory *s, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&objects);
    else
        InterlockedDecrement(&objects);
    return S_OK;
}
static IClassFactoryVtbl f_vtbl = { f_qi, f_addref, f_release, f_create, f_lock };
static struct factory factories[2] = { { &f_vtbl, &CLSID_WebBrowser }, { &f_vtbl, &CLSID_WebBrowser_V1 } };

HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, LPVOID *o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    for (int i = 0; i < 2; i++)
        if (same(c, factories[i].clsid))
            return f_qi((IClassFactory *)&factories[i], r, o);
    return CLASS_E_CLASSNOTAVAILABLE;
}

HRESULT WINAPI DllCanUnloadNow(void) { return objects ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        module = h;
    else if (why == DLL_PROCESS_DETACH && class_done && !r)
        UnregisterClassA(wnd_class, module);
    return TRUE;
}
