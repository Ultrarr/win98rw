/* OLEAUT32.DLL for win98rw: the basic OLE Automation types.
 *
 * BSTRs (a DWORD byte length, the characters, a terminating 0, handed out
 * as a pointer to the characters), VARIANTs (init, clear, copy, and
 * conversion between the integer, real, boolean and string types) and
 * SAFEARRAYs (bounds kept last dimension first, as in the structure Windows
 * documents). No type libraries, IDispatch helpers or property frames:
 * those fail with E_NOTIMPL. Exports are by the documented ordinals,
 * which is how programs import them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _OLEAUT32_
#include "../lib/mini.h"
#include <oleauto.h>

static HANDLE heap(void) { return GetProcessHeap(); }

/* ------------------------------------------------------------- BSTR */

static BSTR bstr_new(const void *src, UINT bytes)
{
    DWORD *p = HeapAlloc(heap(), 0, sizeof(DWORD) + bytes + sizeof(WCHAR) + 1);
    if (!p)
        return NULL;
    *p = bytes;
    char *d = (char *)(p + 1);
    if (src)
        memcpy(d, src, bytes);
    else
        memset(d, 0, bytes);
    d[bytes] = d[bytes + 1] = d[bytes + 2] = 0;
    return (BSTR)d;
}

static UINT wlen(LPCOLESTR s)
{
    UINT n = 0;
    while (s[n])
        n++;
    return n;
}

EXPORT BSTR WINAPI SysAllocString(LPCOLESTR s) { return s ? bstr_new(s, wlen(s) * sizeof(WCHAR)) : NULL; }
EXPORT BSTR WINAPI SysAllocStringLen(const OLECHAR *s, UINT n) { return bstr_new(s, n * sizeof(WCHAR)); }
EXPORT BSTR WINAPI SysAllocStringByteLen(LPCSTR s, UINT n) { return bstr_new(s, n); }

EXPORT void WINAPI SysFreeString(BSTR s)
{
    if (s)
        HeapFree(heap(), 0, (DWORD *)s - 1);
}

EXPORT UINT WINAPI SysStringByteLen(BSTR s) { return s ? ((DWORD *)s)[-1] : 0; }
EXPORT UINT WINAPI SysStringLen(BSTR s) { return SysStringByteLen(s) / sizeof(WCHAR); }

EXPORT INT WINAPI SysReAllocStringLen(BSTR *old, const OLECHAR *s, UINT n)
{
    BSTR b = bstr_new(s, n * sizeof(WCHAR));
    if (!b)
        return FALSE;
    SysFreeString(*old);
    *old = b;
    return TRUE;
}

EXPORT INT WINAPI SysReAllocString(BSTR *old, LPCOLESTR s)
{
    return SysReAllocStringLen(old, s, s ? wlen(s) : 0);
}

/* ---------------------------------------------------------- VARIANT */

EXPORT void WINAPI VariantInit(VARIANTARG *v) { V_VT(v) = VT_EMPTY; }

EXPORT HRESULT WINAPI VariantClear(VARIANTARG *v)
{
    if (!(V_VT(v) & VT_BYREF)) {
        switch (V_VT(v) & VT_TYPEMASK) {
        case VT_BSTR:
            if (!(V_VT(v) & VT_ARRAY))
                SysFreeString(V_BSTR(v));
            break;
        case VT_UNKNOWN: case VT_DISPATCH:
            if (!(V_VT(v) & VT_ARRAY) && V_UNKNOWN(v))
                V_UNKNOWN(v)->lpVtbl->Release(V_UNKNOWN(v));
            break;
        }
        if ((V_VT(v) & VT_ARRAY) && V_ARRAY(v))
            SafeArrayDestroy(V_ARRAY(v));
    }
    V_VT(v) = VT_EMPTY;
    return S_OK;
}

EXPORT HRESULT WINAPI VariantCopy(VARIANTARG *d, VARIANTARG *s)
{
    if (d == s)
        return S_OK;
    VariantClear(d);
    *d = *s;
    if (V_VT(s) & VT_BYREF)
        return S_OK;
    if (V_VT(s) & VT_ARRAY)
        return V_ARRAY(s) ? SafeArrayCopy(V_ARRAY(s), &V_ARRAY(d)) : S_OK;
    switch (V_VT(s)) {
    case VT_BSTR:
        if (V_BSTR(s) && !(V_BSTR(d) = SysAllocStringByteLen((LPCSTR)V_BSTR(s), SysStringByteLen(V_BSTR(s)))))
            return V_VT(d) = VT_EMPTY, E_OUTOFMEMORY;
        break;
    case VT_UNKNOWN: case VT_DISPATCH:
        if (V_UNKNOWN(d))
            V_UNKNOWN(d)->lpVtbl->AddRef(V_UNKNOWN(d));
        break;
    }
    return S_OK;
}

EXPORT HRESULT WINAPI VariantCopyInd(VARIANT *d, VARIANTARG *s)
{
    if (!(V_VT(s) & VT_BYREF))
        return VariantCopy(d, s);
    VARIANT t;
    V_VT(&t) = V_VT(s) & ~VT_BYREF;
    switch (V_VT(&t)) {
    case VT_I1: case VT_UI1: V_UI1(&t) = *V_UI1REF(s); break;
    case VT_I2: case VT_UI2: case VT_BOOL: V_I2(&t) = *V_I2REF(s); break;
    case VT_I4: case VT_UI4: case VT_INT: case VT_UINT: case VT_ERROR: case VT_R4: V_I4(&t) = *V_I4REF(s); break;
    case VT_R8: case VT_DATE: case VT_CY: case VT_I8: case VT_UI8: V_R8(&t) = *V_R8REF(s); break;
    case VT_BSTR: V_BSTR(&t) = *V_BSTRREF(s); break;
    case VT_UNKNOWN: case VT_DISPATCH: V_UNKNOWN(&t) = *V_UNKNOWNREF(s); break;
    case VT_VARIANT: return VariantCopy(d, V_VARIANTREF(s));
    default: return DISP_E_BADVARTYPE;
    }
    return VariantCopy(d, &t);
}

/* a numeric variant as a double; 0 if it is not one */
static int num_of(const VARIANT *v, double *out)
{
    switch (V_VT(v)) {
    case VT_EMPTY: *out = 0; return 1;
    case VT_I1: *out = V_I1(v); return 1;
    case VT_UI1: *out = V_UI1(v); return 1;
    case VT_I2: *out = V_I2(v); return 1;
    case VT_UI2: *out = V_UI2(v); return 1;
    case VT_BOOL: *out = V_BOOL(v) ? -1 : 0; return 1;
    case VT_I4: case VT_INT: case VT_ERROR: *out = V_I4(v); return 1;
    case VT_UI4: case VT_UINT: *out = V_UI4(v); return 1;
    case VT_R4: *out = V_R4(v); return 1;
    case VT_R8: case VT_DATE: *out = V_R8(v); return 1;
    }
    return 0;
}

/* decimal digits of a string variant: integers, or with a fraction */
static int parse(BSTR s, double *out)
{
    UINT i = 0, n = SysStringLen(s);
    int neg = 0, any = 0;
    double v = 0, scale = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < n && (s[i] == '-' || s[i] == '+'))
        neg = s[i++] == '-';
    for (; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            v = v * 10 + (s[i] - '0');
            if (scale)
                scale *= 10;
            any = 1;
        } else if ((s[i] == '.' || s[i] == ',') && !scale)
            scale = 1;
        else
            break;
    }
    while (i < n && s[i] == ' ')
        i++;
    if (!any || i != n)
        return 0;
    *out = (neg ? -v : v) / (scale ? scale : 1);
    return 1;
}

static BSTR format(double d, int real)
{
    WCHAR w[48];
    char b[48];
    int k = 0, neg = d < 0;
    if (neg)
        d = -d;
    if (d >= 4e18)
        return SysAllocString(L"1E+19");    /* too big for this simple formatter */
    unsigned long long ip = (unsigned long long)d;
    double fr = d - (double)ip;
    char t[24];
    int n = 0;
    do
        t[n++] = (char)('0' + ip % 10);
    while ((ip /= 10));
    if (neg)
        b[k++] = '-';
    while (n)
        b[k++] = t[--n];
    if (real && fr > 0) {
        /* up to 15 significant digits in all, no trailing zeros */
        int digits = 15 - (k - neg), last = k;
        b[k++] = '.';
        for (int i = 0; i < digits && i < 15; i++) {
            fr *= 10;
            int dgt = (int)fr;
            fr -= dgt;
            b[k++] = (char)('0' + dgt);
            if (dgt)
                last = k;
        }
        k = last;
    }
    for (int i = 0; i < k; i++)
        w[i] = (WCHAR)b[i];
    return SysAllocStringLen(w, (UINT)k);
}

static HRESULT to_int(double d, double lo, double hi, LONGLONG *out)
{
    /* banker's rounding, as Automation rounds */
    double f = d < 0 ? -d : d;
    LONGLONG i = (LONGLONG)f;
    double r = f - (double)i;
    if (r > 0.5 || (r == 0.5 && (i & 1)))
        i++;
    if (d < 0)
        i = -i;
    if ((double)i < lo || (double)i > hi)
        return DISP_E_OVERFLOW;
    *out = i;
    return S_OK;
}

EXPORT HRESULT WINAPI VariantChangeTypeEx(VARIANTARG *d, VARIANTARG *s, LCID lcid, USHORT flags, VARTYPE vt)
{
    VARIANT src, r;
    HRESULT hr = VariantCopyInd(&src, s);
    if (FAILED(hr))
        return hr;
    double n;
    LONGLONG i = 0;
    V_VT(&r) = vt;
    if (V_VT(&src) == vt) {
        r = src;
        V_VT(&src) = VT_EMPTY;
        goto done;
    }
    if (vt == VT_BSTR) {
        if (V_VT(&src) == VT_BOOL)
            V_BSTR(&r) = SysAllocString(V_BOOL(&src) ? L"True" : L"False");
        else if (num_of(&src, &n))
            V_BSTR(&r) = V_VT(&src) == VT_EMPTY ? SysAllocStringLen(NULL, 0)
                         : format(n, V_VT(&src) == VT_R4 || V_VT(&src) == VT_R8 || V_VT(&src) == VT_DATE);
        else {
            hr = DISP_E_TYPEMISMATCH;
            goto fail;
        }
        if (!V_BSTR(&r)) {
            hr = E_OUTOFMEMORY;
            goto fail;
        }
        goto done;
    }
    if (V_VT(&src) == VT_BSTR) {
        if (vt == VT_BOOL && V_BSTR(&src) && (!lstrcmpiW(V_BSTR(&src), L"True") || !lstrcmpiW(V_BSTR(&src), L"False"))) {
            n = !lstrcmpiW(V_BSTR(&src), L"True") ? -1 : 0;
        } else if (!V_BSTR(&src) || !parse(V_BSTR(&src), &n)) {
            hr = DISP_E_TYPEMISMATCH;
            goto fail;
        }
    } else if (!num_of(&src, &n)) {
        hr = V_VT(&src) == VT_NULL && vt != VT_NULL ? DISP_E_TYPEMISMATCH : DISP_E_BADVARTYPE;
        if (vt == VT_EMPTY)
            hr = S_OK;
        if (FAILED(hr))
            goto fail;
    }
    switch (vt) {
    case VT_EMPTY: break;
    case VT_I1: hr = to_int(n, -128, 127, &i); V_I1(&r) = (CHAR)i; break;
    case VT_UI1: hr = to_int(n, 0, 255, &i); V_UI1(&r) = (BYTE)i; break;
    case VT_I2: hr = to_int(n, -32768, 32767, &i); V_I2(&r) = (SHORT)i; break;
    case VT_UI2: hr = to_int(n, 0, 65535, &i); V_UI2(&r) = (USHORT)i; break;
    case VT_I4: case VT_INT: case VT_ERROR: hr = to_int(n, -2147483648.0, 2147483647.0, &i); V_I4(&r) = (LONG)i; break;
    case VT_UI4: case VT_UINT: hr = to_int(n, 0, 4294967295.0, &i); V_UI4(&r) = (ULONG)i; break;
    case VT_R4: V_R4(&r) = (float)n; break;
    case VT_R8: case VT_DATE: V_R8(&r) = n; break;
    case VT_BOOL: V_BOOL(&r) = n != 0 ? VARIANT_TRUE : VARIANT_FALSE; break;
    default: hr = DISP_E_BADVARTYPE; break;
    }
    if (FAILED(hr))
        goto fail;
done:
    VariantClear(&src);
    VariantClear(d);
    *d = r;
    return S_OK;
fail:
    VariantClear(&src);
    return hr;
}

EXPORT HRESULT WINAPI VariantChangeType(VARIANTARG *d, VARIANTARG *s, USHORT flags, VARTYPE vt)
{
    return VariantChangeTypeEx(d, s, LOCALE_USER_DEFAULT, flags, vt);
}

/* -------------------------------------------------------- SAFEARRAY */

static ULONG elem_size(VARTYPE vt)
{
    switch (vt) {
    case VT_I1: case VT_UI1: return 1;
    case VT_I2: case VT_UI2: case VT_BOOL: return 2;
    case VT_I4: case VT_UI4: case VT_INT: case VT_UINT: case VT_R4: case VT_ERROR:
    case VT_BSTR: case VT_UNKNOWN: case VT_DISPATCH: return 4;
    case VT_R8: case VT_DATE: case VT_CY: case VT_I8: case VT_UI8: return 8;
    case VT_VARIANT: return sizeof(VARIANT);
    }
    return 0;
}

static ULONG count(const SAFEARRAY *a)
{
    ULONG n = 1;
    for (USHORT i = 0; i < a->cDims; i++)
        n *= a->rgsabound[i].cElements;
    return n;
}

EXPORT HRESULT WINAPI SafeArrayAllocDescriptor(UINT dims, SAFEARRAY **out)
{
    if (!out || !dims || dims > 64)
        return E_INVALIDARG;
    *out = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof(SAFEARRAY) + (dims - 1) * sizeof(SAFEARRAYBOUND));
    if (!*out)
        return E_OUTOFMEMORY;
    (*out)->cDims = (USHORT)dims;
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayAllocData(SAFEARRAY *a)
{
    if (!a)
        return E_INVALIDARG;
    a->pvData = HeapAlloc(heap(), HEAP_ZERO_MEMORY, count(a) * a->cbElements + 1);
    return a->pvData ? S_OK : E_OUTOFMEMORY;
}

EXPORT SAFEARRAY *WINAPI SafeArrayCreate(VARTYPE vt, UINT dims, SAFEARRAYBOUND *b)
{
    ULONG es = elem_size(vt);
    SAFEARRAY *a;
    if (!es || !b || FAILED(SafeArrayAllocDescriptor(dims, &a)))
        return NULL;
    a->cbElements = es;
    a->fFeatures = vt == VT_BSTR ? FADF_BSTR : vt == VT_VARIANT ? FADF_VARIANT :
                   vt == VT_UNKNOWN ? FADF_UNKNOWN : vt == VT_DISPATCH ? FADF_DISPATCH : 0;
    for (UINT i = 0; i < dims; i++)
        a->rgsabound[dims - 1 - i] = b[i];      /* kept last dimension first */
    if (FAILED(SafeArrayAllocData(a))) {
        HeapFree(heap(), 0, a);
        return NULL;
    }
    return a;
}

EXPORT HRESULT WINAPI SafeArrayDestroyData(SAFEARRAY *a)
{
    if (!a)
        return E_INVALIDARG;
    if (a->cLocks)
        return DISP_E_ARRAYISLOCKED;
    if (a->pvData) {
        ULONG n = count(a);
        for (ULONG i = 0; i < n; i++) {
            char *e = (char *)a->pvData + i * a->cbElements;
            if (a->fFeatures & FADF_BSTR)
                SysFreeString(*(BSTR *)e);
            else if (a->fFeatures & FADF_VARIANT)
                VariantClear((VARIANT *)e);
            else if ((a->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(IUnknown **)e)
                (*(IUnknown **)e)->lpVtbl->Release(*(IUnknown **)e);
        }
        if (!(a->fFeatures & (FADF_AUTO | FADF_STATIC | FADF_EMBEDDED)))
            HeapFree(heap(), 0, a->pvData);
        a->pvData = NULL;
    }
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayDestroyDescriptor(SAFEARRAY *a)
{
    if (a && a->cLocks)
        return DISP_E_ARRAYISLOCKED;
    if (a)
        HeapFree(heap(), 0, a);
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayDestroy(SAFEARRAY *a)
{
    if (!a)
        return S_OK;
    HRESULT hr = SafeArrayDestroyData(a);
    return FAILED(hr) ? hr : SafeArrayDestroyDescriptor(a);
}

EXPORT UINT WINAPI SafeArrayGetDim(SAFEARRAY *a) { return a ? a->cDims : 0; }
EXPORT UINT WINAPI SafeArrayGetElemsize(SAFEARRAY *a) { return a ? a->cbElements : 0; }

EXPORT HRESULT WINAPI SafeArrayGetLBound(SAFEARRAY *a, UINT dim, LONG *out)
{
    if (!a || !out)
        return E_INVALIDARG;
    if (!dim || dim > a->cDims)
        return DISP_E_BADINDEX;
    *out = a->rgsabound[a->cDims - dim].lLbound;
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayGetUBound(SAFEARRAY *a, UINT dim, LONG *out)
{
    if (!a || !out)
        return E_INVALIDARG;
    if (!dim || dim > a->cDims)
        return DISP_E_BADINDEX;
    SAFEARRAYBOUND *b = &a->rgsabound[a->cDims - dim];
    *out = b->lLbound + (LONG)b->cElements - 1;
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayLock(SAFEARRAY *a)
{
    if (!a)
        return E_INVALIDARG;
    if (++a->cLocks > 0xFFFF) {
        a->cLocks--;
        return E_UNEXPECTED;
    }
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayUnlock(SAFEARRAY *a)
{
    if (!a)
        return E_INVALIDARG;
    if (!a->cLocks)
        return E_UNEXPECTED;
    a->cLocks--;
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayAccessData(SAFEARRAY *a, void **data)
{
    HRESULT hr = SafeArrayLock(a);
    if (SUCCEEDED(hr) && data)
        *data = a->pvData;
    return hr;
}

EXPORT HRESULT WINAPI SafeArrayUnaccessData(SAFEARRAY *a) { return SafeArrayUnlock(a); }

EXPORT HRESULT WINAPI SafeArrayPtrOfIndex(SAFEARRAY *a, LONG *idx, void **out)
{
    if (!a || !idx || !out)
        return E_INVALIDARG;
    ULONG off = 0, mul = 1;
    /* idx[0] is the first dimension, which is the last bound */
    for (USHORT d = 0; d < a->cDims; d++) {
        SAFEARRAYBOUND *b = &a->rgsabound[a->cDims - 1 - d];
        LONG k = idx[d] - b->lLbound;
        if (k < 0 || (ULONG)k >= b->cElements)
            return DISP_E_BADINDEX;
        off += (ULONG)k * mul;
        mul *= b->cElements;
    }
    *out = (char *)a->pvData + off * a->cbElements;
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayGetElement(SAFEARRAY *a, LONG *idx, void *out)
{
    void *e;
    HRESULT hr = SafeArrayPtrOfIndex(a, idx, &e);
    if (FAILED(hr))
        return hr;
    if (a->fFeatures & FADF_BSTR) {
        BSTR s = *(BSTR *)e;
        *(BSTR *)out = s ? SysAllocStringByteLen((LPCSTR)s, SysStringByteLen(s)) : NULL;
        return !s || *(BSTR *)out ? S_OK : E_OUTOFMEMORY;
    }
    if (a->fFeatures & FADF_VARIANT) {
        VariantInit(out);
        return VariantCopy(out, e);
    }
    memcpy(out, e, a->cbElements);
    if ((a->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(IUnknown **)out)
        (*(IUnknown **)out)->lpVtbl->AddRef(*(IUnknown **)out);
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayPutElement(SAFEARRAY *a, LONG *idx, void *in)
{
    void *e;
    HRESULT hr = SafeArrayPtrOfIndex(a, idx, &e);
    if (FAILED(hr))
        return hr;
    if (a->fFeatures & FADF_BSTR) {
        BSTR s = in;
        BSTR c = s ? SysAllocStringByteLen((LPCSTR)s, SysStringByteLen(s)) : NULL;
        if (s && !c)
            return E_OUTOFMEMORY;
        SysFreeString(*(BSTR *)e);
        *(BSTR *)e = c;
        return S_OK;
    }
    if (a->fFeatures & FADF_VARIANT)
        return VariantCopy(e, in);
    if (a->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) {
        IUnknown *u = in, *old = *(IUnknown **)e;
        if (u)
            u->lpVtbl->AddRef(u);
        if (old)
            old->lpVtbl->Release(old);
        *(IUnknown **)e = u;
        return S_OK;
    }
    memcpy(e, in, a->cbElements);
    return S_OK;
}

EXPORT HRESULT WINAPI SafeArrayCopy(SAFEARRAY *s, SAFEARRAY **out)
{
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (!s)
        return S_OK;
    SAFEARRAY *a;
    HRESULT hr = SafeArrayAllocDescriptor(s->cDims, &a);
    if (FAILED(hr))
        return hr;
    a->fFeatures = s->fFeatures & ~(FADF_AUTO | FADF_STATIC | FADF_EMBEDDED);
    a->cbElements = s->cbElements;
    memcpy(a->rgsabound, s->rgsabound, s->cDims * sizeof(SAFEARRAYBOUND));
    if (FAILED(hr = SafeArrayAllocData(a))) {
        HeapFree(heap(), 0, a);
        return hr;
    }
    ULONG n = count(s);
    for (ULONG i = 0; i < n; i++) {
        char *se = (char *)s->pvData + i * s->cbElements, *de = (char *)a->pvData + i * a->cbElements;
        if (s->fFeatures & FADF_BSTR) {
            BSTR b = *(BSTR *)se;
            *(BSTR *)de = b ? SysAllocStringByteLen((LPCSTR)b, SysStringByteLen(b)) : NULL;
        } else if (s->fFeatures & FADF_VARIANT)
            VariantCopy((VARIANT *)de, (VARIANT *)se);
        else {
            memcpy(de, se, s->cbElements);
            if ((s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(IUnknown **)de)
                (*(IUnknown **)de)->lpVtbl->AddRef(*(IUnknown **)de);
        }
    }
    *out = a;
    return S_OK;
}

/* ------------------------------------------------------ what we lack */

EXPORT HRESULT WINAPI OleCreatePropertyFrame(HWND owner, UINT x, UINT y, LPCOLESTR cap, ULONG nobj, LPUNKNOWN *obj,
                                             ULONG npages, LPCLSID pages, LCID lcid, DWORD res, LPVOID r2)
{
    return E_NOTIMPL;
}

EXPORT HRESULT WINAPI LoadTypeLib(LPCOLESTR file, ITypeLib **out)
{
    if (out)
        *out = NULL;
    return TYPE_E_CANTLOADLIBRARY;
}

EXPORT HRESULT WINAPI LoadRegTypeLib(REFGUID g, WORD maj, WORD min, LCID l, ITypeLib **out)
{
    if (out)
        *out = NULL;
    return TYPE_E_LIBNOTREGISTERED;
}

EXPORT HRESULT WINAPI RegisterTypeLib(ITypeLib *t, LPCOLESTR path, LPCOLESTR help) { return TYPE_E_REGISTRYACCESS; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
