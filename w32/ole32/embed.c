/* OLE32.DLL for win98rw: the calls a container of embedded objects makes
 * (rich edit controls, WordPad). Written from the Platform SDK
 * documentation and Microsoft's open specification [MS-OLEDS].
 *
 * An object comes from an in-process server only: there is no default
 * handler, no data cache and no server in another process, so a class
 * with a LocalServer32 alone does not load (REGDB_E_CLASSNOTREG from
 * CoCreateInstance), and links are not made. The calls that would need
 * those parts fail and say so on the debug output (missing() below). */
#define COBJMACROS
#define _OLE32_
#include "../lib/mini.h"
#include <ole2.h>

static HRESULT missing(const char *what, void **out)
{
    char b[100];
    snprintf_(b, sizeof b, "ole32: %s: not supported\n", what);
    OutputDebugStringA(b);
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}

/* ------------------------------------------------------- running, view */

/* an object without IRunnableObject (an in-process one) always runs */
EXPORT HRESULT WINAPI OleRun(LPUNKNOWN u)
{
    IRunnableObject *r = NULL;
    if (!u)
        return E_INVALIDARG;
    if (FAILED(IUnknown_QueryInterface(u, &IID_IRunnableObject, (void **)&r)))
        return S_OK;
    HRESULT hr = IRunnableObject_Run(r, NULL);
    IRunnableObject_Release(r);
    return hr;
}

EXPORT HRESULT WINAPI OleSetContainedObject(LPUNKNOWN u, BOOL on)
{
    IRunnableObject *r = NULL;
    if (!u)
        return E_INVALIDARG;
    if (FAILED(IUnknown_QueryInterface(u, &IID_IRunnableObject, (void **)&r)))
        return S_OK;
    HRESULT hr = IRunnableObject_SetContainedObject(r, on);
    IRunnableObject_Release(r);
    return hr;
}

EXPORT HRESULT WINAPI OleDraw(LPUNKNOWN u, DWORD aspect, HDC dc, LPCRECT rc)
{
    IViewObject *v = NULL;
    if (!u || !rc)
        return E_INVALIDARG;
    HRESULT hr = IUnknown_QueryInterface(u, &IID_IViewObject, (void **)&v);
    if (FAILED(hr))
        return DV_E_NOIVIEWOBJECT;
    RECTL r = { rc->left, rc->top, rc->right, rc->bottom };
    hr = IViewObject_Draw(v, aspect, -1, NULL, NULL, NULL, dc, &r, NULL, NULL, 0);
    IViewObject_Release(v);
    return hr;
}

/* ------------------------------------------------------- clipboard data */

static HGLOBAL copy_global(HGLOBAL h, UINT flags)
{
    SIZE_T n = GlobalSize(h);
    HGLOBAL g = GlobalAlloc(flags ? flags : GMEM_MOVEABLE, n);
    void *to = g ? GlobalLock(g) : NULL;
    const void *from = GlobalLock(h);
    if (to && from)
        memcpy(to, from, n);
    if (from)
        GlobalUnlock(h);
    if (to)
        GlobalUnlock(g);
    if (g && (!to || !from)) {
        GlobalFree(g);
        g = NULL;
    }
    return g;
}

static HPALETTE copy_palette(HPALETTE h)
{
    WORD n = 0;
    if (!GetObjectA(h, sizeof n, &n) || !n)
        return NULL;
    LOGPALETTE *l = CoTaskMemAlloc(sizeof *l + n * sizeof(PALETTEENTRY));
    if (!l)
        return NULL;
    l->palVersion = 0x300;
    l->palNumEntries = n;
    GetPaletteEntries(h, 0, n, l->palPalEntry);
    HPALETTE p = CreatePalette(l);
    CoTaskMemFree(l);
    return p;
}

/* a copy of clipboard data of format cf: GDI objects as what they are,
 * the rest as global memory of these flags */
EXPORT HANDLE WINAPI OleDuplicateData(HANDLE h, CLIPFORMAT cf, UINT flags)
{
    if (!h)
        return NULL;
    switch (cf) {
    case CF_BITMAP:
        return CopyImage(h, IMAGE_BITMAP, 0, 0, 0);
    case CF_PALETTE:
        return copy_palette(h);
    case CF_ENHMETAFILE:
        return CopyEnhMetaFileA(h, NULL);
    case CF_METAFILEPICT: {
        HGLOBAL g = copy_global(h, flags);
        METAFILEPICT *m = g ? GlobalLock(g) : NULL;
        if (!m)
            return g;
        m->hMF = CopyMetaFileA(m->hMF, NULL);
        int ok = m->hMF != NULL;
        GlobalUnlock(g);
        if (!ok) {
            GlobalFree(g);
            g = NULL;
        }
        return g;
    }
    }
    return copy_global(h, flags);
}

/* ------------------------------------------- the "\1Ole" stream's flags */

/* [MS-OLEDS] 2.3.3 OLEStream: the first fields of an embedded object's */
struct ole_stream { DWORD version, flags, update, reserved, moniker; };
#define OLE_CONVERT 4       /* the object is to be converted when loaded */
static const WCHAR ole_name[] = { 1, 'O', 'l', 'e', 0 };

EXPORT HRESULT WINAPI SetConvertStg(IStorage *s, BOOL convert)
{
    struct ole_stream o = { 0x02000001, 0, 0, 0, 0 };
    IStream *st = NULL;
    ULONG n = 0;
    if (!s)
        return E_INVALIDARG;
    HRESULT hr = IStorage_OpenStream(s, ole_name, NULL, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &st);
    if (hr == STG_E_FILENOTFOUND)
        hr = IStorage_CreateStream(s, ole_name, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    else if (SUCCEEDED(hr)) {
        hr = IStream_Read(st, &o, 8, &n);
        if (SUCCEEDED(hr) && n < 8)
            hr = STG_E_READFAULT;
    }
    if (SUCCEEDED(hr)) {
        LARGE_INTEGER zero = { { 0, 0 } };
        o.flags = convert ? o.flags | OLE_CONVERT : o.flags & ~(DWORD)OLE_CONVERT;
        IStream_Seek(st, zero, STREAM_SEEK_SET, NULL);
        hr = IStream_Write(st, &o, n ? 8 : sizeof o, NULL);     /* what follows an old one's flags stays */
    }
    if (st)
        IStream_Release(st);
    return hr;
}

EXPORT HRESULT WINAPI GetConvertStg(IStorage *s)
{
    DWORD h[2];
    IStream *st = NULL;
    ULONG n = 0;
    if (!s)
        return E_INVALIDARG;
    HRESULT hr = IStorage_OpenStream(s, ole_name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    if (FAILED(hr))
        return hr;
    hr = IStream_Read(st, h, sizeof h, &n);
    IStream_Release(st);
    if (FAILED(hr))
        return hr;
    return n < sizeof h ? STG_E_READFAULT : h[1] & OLE_CONVERT ? S_OK : S_FALSE;
}

/* --------------------------------------------------- loading and saving */

EXPORT HRESULT WINAPI OleSave(IPersistStorage *p, IStorage *s, BOOL same)
{
    CLSID c;
    if (!p || !s)
        return E_POINTER;
    HRESULT hr = IPersistStorage_GetClassID(p, &c);
    if (SUCCEEDED(hr))
        hr = WriteClassStg(s, &c);
    if (SUCCEEDED(hr))
        hr = IPersistStorage_Save(p, s, same);
    return SUCCEEDED(hr) ? IStorage_Commit(s, STGC_DEFAULT) : hr;
}

EXPORT HRESULT WINAPI OleLoad(IStorage *s, REFIID iid, IOleClientSite *site, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!s || !iid)
        return E_INVALIDARG;
    CLSID c;
    HRESULT hr = ReadClassStg(s, &c);
    if (FAILED(hr))
        return hr;
    IUnknown *u = NULL;
    hr = CoCreateInstance(&c, NULL, CLSCTX_INPROC_HANDLER | CLSCTX_INPROC_SERVER, &IID_IUnknown, (void **)&u);
    if (FAILED(hr))
        return hr;
    IOleObject *o = NULL;
    IPersistStorage *p = NULL;
    DWORD misc = 0;
    if (FAILED(IUnknown_QueryInterface(u, &IID_IOleObject, (void **)&o)))
        o = NULL;
    /* some classes want their site before their data */
    int first = o && SUCCEEDED(IOleObject_GetMiscStatus(o, DVASPECT_CONTENT, &misc)) &&
                (misc & OLEMISC_SETCLIENTSITEFIRST);
    if (first && site)
        hr = IOleObject_SetClientSite(o, site);
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface(u, &IID_IPersistStorage, (void **)&p);
    if (SUCCEEDED(hr)) {
        hr = IPersistStorage_Load(p, s);
        IPersistStorage_Release(p);
    }
    if (SUCCEEDED(hr) && o && site && !first)
        hr = IOleObject_SetClientSite(o, site);
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface(u, iid, out);
    if (o)
        IOleObject_Release(o);
    IUnknown_Release(u);
    return hr;
}

/* an embedded object out of a data object (the clipboard, a drop): the
 * source writes its storage into ours, and the object is loaded from it */
EXPORT HRESULT WINAPI OleCreateFromData(IDataObject *d, REFIID iid, DWORD render, LPFORMATETC f, IOleClientSite *site,
                                        IStorage *s, void **out)
{
    static const char *const names[] = { "Embedded Object", "Embed Source" };
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!d || !iid || !s)
        return E_INVALIDARG;
    for (int i = 0; i < 2; i++) {
        FORMATETC e = { (CLIPFORMAT)RegisterClipboardFormatA(names[i]), NULL, DVASPECT_CONTENT, -1, TYMED_ISTORAGE };
        if (IDataObject_QueryGetData(d, &e) != S_OK)
            continue;
        STGMEDIUM m;
        memset(&m, 0, sizeof m);
        m.tymed = TYMED_ISTORAGE;
        m.pstg = s;
        HRESULT hr = IDataObject_GetDataHere(d, &e, &m);
        return FAILED(hr) ? hr : OleLoad(s, iid, site, out);
    }
    return DV_E_FORMATETC;
}

/* ------------------------------------- what needs the missing parts */

EXPORT HRESULT WINAPI OleCreateDefaultHandler(REFCLSID c, LPUNKNOWN outer, REFIID iid, LPVOID *out)
{
    return missing("OleCreateDefaultHandler", out);
}

EXPORT HRESULT WINAPI OleCreateStaticFromData(IDataObject *d, REFIID iid, DWORD render, LPFORMATETC f,
                                              IOleClientSite *site, IStorage *s, void **out)
{
    return missing("OleCreateStaticFromData", out);
}

EXPORT HRESULT WINAPI OleCreateLinkFromData(IDataObject *d, REFIID iid, DWORD render, LPFORMATETC f,
                                            IOleClientSite *site, IStorage *s, void **out)
{
    return missing("OleCreateLinkFromData", out);
}

EXPORT HRESULT WINAPI OleCreateLinkToFile(LPCOLESTR name, REFIID iid, DWORD render, LPFORMATETC f,
                                          IOleClientSite *site, IStorage *s, void **out)
{
    return missing("OleCreateLinkToFile", out);
}

/* the OLE 1 stream form of an object, in RTF files */
EXPORT HRESULT WINAPI OleConvertOLESTREAMToIStorage(LPOLESTREAM o, IStorage *s, const DVTARGETDEVICE *t)
{
    return missing("OleConvertOLESTREAMToIStorage", NULL);
}

EXPORT HRESULT WINAPI OleConvertIStorageToOLESTREAM(IStorage *s, LPOLESTREAM o)
{
    return missing("OleConvertIStorageToOLESTREAM", NULL);
}

EXPORT HRESULT WINAPI OleConvertIStorageToOLESTREAMEx(IStorage *s, CLIPFORMAT cf, LONG w, LONG h, DWORD n,
                                                      LPSTGMEDIUM m, LPOLESTREAM o)
{
    return missing("OleConvertIStorageToOLESTREAMEx", NULL);
}
