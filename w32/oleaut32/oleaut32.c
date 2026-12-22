/* OLEAUT32.DLL for win98rw: the basic OLE Automation types.
 *
 * BSTRs (a DWORD byte length, the characters, a terminating 0, handed out
 * as a pointer to the characters), VARIANTs (init, clear, copy, and
 * conversion between the integer, real, currency, date, boolean and string
 * types, also through the VarXFromY calls, by the user's locale), the
 * error object of a thread (CreateErrorInfo, SetErrorInfo, GetErrorInfo) and
 * SAFEARRAYs (bounds kept last dimension first, as in the structure Windows
 * documents). DispGetIDsOfNames and DispInvoke pass to the type info
 * (typelib.c). No property frames: those fail with E_NOTIMPL. Exports are
 * by the documented ordinals, which is how programs import them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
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
    case VT_CY: *out = (double)V_CY(v).int64 / 10000; return 1;
    }
    return 0;
}

/* one string of the locale; LOCALE_NOUSEROVERRIDE takes its own setting
 * instead of the user's */
static void loc(LCID lcid, ULONG flags, LCTYPE t, WCHAR *out, int n)
{
    if (!GetLocaleInfoW(lcid, t | (flags & LOCALE_NOUSEROVERRIDE), out, n))
        out[0] = 0;
}

static int skip(const WCHAR **s, const WCHAR *w)        /* w stands at *s: step over it */
{
    UINT n = wlen(w);
    for (UINT i = 0; i < n; i++)
        if ((*s)[i] != w[i])
            return 0;
    *s += n;
    return n != 0;
}

static int is_space(WCHAR c) { return c == ' ' || c == '\t' || c == 0xA0; }
static int is_digit(WCHAR c) { return c >= '0' && c <= '9'; }

/* The numbers below are scaled in the 80-bit registers with all 64 bits of
 * mantissa; programs run with 53. */
static WORD fpu_wide(void)
{
    WORD old, cw;
    __asm__ volatile("fnstcw %0" : "=m"(old));
    cw = old | 0x300;
    __asm__ volatile("fldcw %0" :: "m"(cw));
    return old;
}
static void fpu_back(WORD old) { __asm__ volatile("fldcw %0" :: "m"(old)); }

/* v * 10^e */
static long double scale10(long double v, int e)
{
    long double p = 10, m = 1;
    for (int n = e < 0 ? -e : e; n; n >>= 1, p *= p)
        if (n & 1)
            m *= p;
    return e < 0 ? v / m : v * m;
}

/* A number as text: blanks, sign (before or after), the locale's currency
 * sign, digits with its thousands separators, its decimal separator, an
 * exponent, or parentheses for a negative one. A point is also taken when
 * it means nothing else in the locale (our choice). The value comes back
 * as mant * 10^exp. */
static int parse_num(const WCHAR *s, LCID lcid, ULONG flags, u64 *mant, int *exp, int *negative)
{
    WCHAR dec[8], tho[8], cur[12];
    if (!s)
        return 0;
    loc(lcid, flags, LOCALE_SDECIMAL, dec, 8);
    loc(lcid, flags, LOCALE_STHOUSAND, tho, 8);
    loc(lcid, flags, LOCALE_SCURRENCY, cur, 12);
    int neg = 0, sign = 0, paren = 0, any = 0, frac = 0, e = 0, money = 0;
    u64 v = 0;
    for (;; ) {
        if (is_space(*s))
            s++;
        else if (!sign && !paren && (*s == '-' || *s == '+'))
            neg = *s++ == '-', sign = 1;
        else if (!sign && !paren && *s == '(')
            s++, neg = paren = 1;
        else if (!money && skip(&s, cur))
            money = 1;
        else
            break;
    }
    for (;; ) {
        if (is_digit(*s)) {
            if (v < 1000000000000000000ull) {           /* 19 digits are more than a real holds */
                v = v * 10 + (u32)(*s - '0');
                e -= frac;
            } else
                e += !frac;
            any = 1;
            s++;
        } else if (!frac && (skip(&s, dec) || (*s == '.' && tho[0] != '.' && s++)))
            frac = 1;
        else if (any && !frac && (tho[0] == 0xA0 && *s == ' ' ? is_digit(s[1]) && s++ : skip(&s, tho)))
            ;
        else
            break;
    }
    if (!any)
        return 0;
    if ((*s == 'e' || *s == 'E') && (is_digit(s[1]) || ((s[1] == '-' || s[1] == '+') && is_digit(s[2])))) {
        int en = s[1] == '-', x = 0;
        for (s += is_digit(s[1]) ? 1 : 2; is_digit(*s); s++)
            if (x < 10000)
                x = x * 10 + (*s - '0');
        e += en ? -x : x;
    }
    for (; *s; ) {
        if (is_space(*s))
            s++;
        else if (!sign && !paren && (*s == '-' || *s == '+'))
            neg = *s++ == '-', sign = 1;
        else if (paren == 1 && *s == ')')
            s++, paren = 2;
        else if (!money && skip(&s, cur))
            money = 1;
        else
            return 0;
    }
    if (paren == 1)
        return 0;
    *mant = v;
    *exp = e;
    *negative = neg;
    return 1;
}

static HRESULT parse_real(const WCHAR *s, LCID lcid, ULONG flags, double *out)
{
    u64 m;
    int e, neg;
    if (!parse_num(s, lcid, flags, &m, &e, &neg))
        return DISP_E_TYPEMISMATCH;
    if (!m || e < -400) {
        *out = 0;
        return S_OK;
    }
    if (e > 400)
        return DISP_E_OVERFLOW;
    WORD cw = fpu_wide();
    long double v = scale10((long double)m, e);
    int big = v > 1.7976931348623157e308L;
    if (!big)
        *out = (double)(neg ? -v : v);
    fpu_back(cw);
    return big ? DISP_E_OVERFLOW : S_OK;
}

/* a real with so many significant digits, no trailing zeros, with an
 * exponent below 0.0001 and from 10^digits up */
static BSTR format(double d, int digits, LCID lcid, ULONG flags)
{
    WCHAR w[64], dec[8];
    char t[24];
    int k = 0, e = 0, n = 0;
    if (d != d)
        return SysAllocString(L"-1.#IND");
    if (d < 0)
        w[k++] = '-', d = -d;
    if (d > 1.7976931348623157e308)
        return SysAllocString(k ? L"-1.#INF" : L"1.#INF");
    u64 m = 0;
    if (d > 0) {
        WORD cw = fpu_wide();
        long double x = d, top = scale10(1, digits);
        for (int step = 256; step; step >>= 1) {        /* bring it to [top/10, top) */
            while (x >= scale10(top, step - 1))
                x = scale10(x, -step), e += step;
            while (x < scale10(top, -step))
                x = scale10(x, step), e -= step;
        }
        x += 0.5L;
        if (x >= top)
            x /= 10, e++;
        m = (u64)(s64)x;
        fpu_back(cw);
    }
    do
        t[n++] = (char)('0' + (u32)(m % 10));
    while ((m /= 10));
    int point = n + e, last = 0;        /* digits before the decimal point; the last digit kept */
    while (last < n - 1 && t[last] == '0')
        last++;
    loc(lcid, flags, LOCALE_SDECIMAL, dec, 8);
    int sci = d > 0 && (point < -3 || point > digits);
    int before = sci ? 1 : point;
    if (d == 0)
        before = 1;
    if (before <= 0)
        w[k++] = '0';
    for (int i = 0; i < before; i++)
        w[k++] = (WCHAR)(n - 1 - i >= 0 ? t[n - 1 - i] : '0');
    if (n - 1 - (before > 0 ? before : 0) >= last) {
        for (int i = 0; dec[i]; i++)
            w[k++] = dec[i];
        for (int i = before; i < 0; i++)
            w[k++] = '0';
        for (int i = n - 1 - (before > 0 ? before : 0); i >= last; i--)
            w[k++] = (WCHAR)t[i];
    }
    if (sci) {
        int x = point - 1;
        w[k++] = 'E';
        w[k++] = x < 0 ? '-' : '+';
        if (x < 0)
            x = -x;
        if (x >= 100)
            w[k++] = (WCHAR)('0' + x / 100);
        w[k++] = (WCHAR)('0' + x / 10 % 10);
        w[k++] = (WCHAR)('0' + x % 10);
    }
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
    VariantInit(&src);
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
        else if (V_VT(&src) == VT_DATE) {
            if (FAILED(hr = VarBstrFromDate(V_DATE(&src), lcid, 0, &V_BSTR(&r))))
                goto fail;
        } else if (V_VT(&src) == VT_CY) {
            if (FAILED(hr = VarBstrFromCy(V_CY(&src), lcid, 0, &V_BSTR(&r))))
                goto fail;
        } else if (num_of(&src, &n))
            V_BSTR(&r) = V_VT(&src) == VT_EMPTY ? SysAllocStringLen(NULL, 0)
                         : format(n, V_VT(&src) == VT_R4 ? 7 : 15, lcid, 0);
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
        } else if (vt == VT_CY) {
            if (FAILED(hr = VarCyFromStr(V_BSTR(&src), lcid, 0, &V_CY(&r))))
                goto fail;
            goto done;
        } else if (vt != VT_DATE || FAILED(VarDateFromStr(V_BSTR(&src), lcid, 0, &n))) {
            if (FAILED(hr = parse_real(V_BSTR(&src), lcid, 0, &n)))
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
    case VT_CY: hr = to_int(n * 10000, -9.2e18, 9.2e18, &V_CY(&r).int64); break;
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

static void drop_elements(SAFEARRAY *a, ULONG i, ULONG end)
{
    for (; i < end; i++) {
        char *e = (char *)a->pvData + i * a->cbElements;
        if (a->fFeatures & FADF_BSTR)
            SysFreeString(*(BSTR *)e);
        else if (a->fFeatures & FADF_VARIANT)
            VariantClear((VARIANT *)e);
        else if ((a->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(IUnknown **)e)
            (*(IUnknown **)e)->lpVtbl->Release(*(IUnknown **)e);
    }
}

EXPORT HRESULT WINAPI SafeArrayDestroyData(SAFEARRAY *a)
{
    if (!a)
        return E_INVALIDARG;
    if (a->cLocks)
        return DISP_E_ARRAYISLOCKED;
    if (a->pvData) {
        drop_elements(a, 0, count(a));
        if (!(a->fFeatures & (FADF_AUTO | FADF_STATIC | FADF_EMBEDDED)))
            HeapFree(heap(), 0, a->pvData);
        a->pvData = NULL;
    }
    return S_OK;
}

/* another bound for the last dimension, the one whose elements lie
 * furthest apart: what both sizes have stays in place */
EXPORT HRESULT WINAPI SafeArrayRedim(SAFEARRAY *a, SAFEARRAYBOUND *b)
{
    if (!a || !b || (a->fFeatures & (FADF_AUTO | FADF_STATIC | FADF_EMBEDDED | FADF_FIXEDSIZE)))
        return E_INVALIDARG;
    if (a->cLocks)
        return DISP_E_ARRAYISLOCKED;
    SAFEARRAYBOUND was = a->rgsabound[0];
    ULONG had = count(a);
    a->rgsabound[0] = *b;
    ULONG n = count(a), keep = a->pvData ? had < n ? had : n : 0;
    char *p = HeapAlloc(heap(), HEAP_ZERO_MEMORY, n * a->cbElements + 1);
    if (!p) {
        a->rgsabound[0] = was;
        return E_OUTOFMEMORY;
    }
    if (a->pvData) {
        drop_elements(a, keep, had);
        memcpy(p, a->pvData, keep * a->cbElements);
        HeapFree(heap(), 0, a->pvData);
    }
    a->pvData = p;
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

/* ------------------------------------------------------------ dates
 * A variant date is days since 30 December 1899, the time of day as the
 * fraction (for days before that, the fraction still counts forward). */

static int days_from_civil(int y, u32 m, u32 d)        /* days since 1 March 0 */
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    u32 yoe = (u32)(y - era * 400);
    u32 doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe;
}
#define DAY0 693899                     /* days_from_civil(1899, 12, 30) */

static void civil_from_days(int z, WORD *y, WORD *m, WORD *d)
{
    int era = (z >= 0 ? z : z - 146096) / 146097;
    u32 doe = (u32)(z - era * 146097);
    u32 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    u32 mp = (5 * doy + 2) / 153;
    *d = (WORD)(doy - (153 * mp + 2) / 5 + 1);
    *m = (WORD)(mp < 10 ? mp + 3 : mp - 9);
    *y = (WORD)((int)yoe + era * 400 + (*m <= 2));
}

static int make_date(u32 y, u32 mo, u32 d, u32 h, u32 mi, u32 sec, double *out)
{
    if (y < 100 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 59)
        return 0;
    double day = days_from_civil((int)y, mo, d) - DAY0;
    double t = (h * 3600 + mi * 60 + sec) / 86400.0;
    *out = day >= 0 ? day + t : day - t;
    return 1;
}

static int split_date(double v, SYSTEMTIME *st)
{
    if (v <= -657435.0 || v >= 2958466.0)       /* years 100 to 9999 */
        return 0;
    int day = (int)v;
    double frac = v - day;
    if (frac < 0)
        frac = -frac;
    u32 secs = (u32)(frac * 86400.0 + 0.5);
    if (secs >= 86400) {
        secs -= 86400;
        day += v < 0 ? -1 : 1;
    }
    memset(st, 0, sizeof *st);
    civil_from_days(day + DAY0, &st->wYear, &st->wMonth, &st->wDay);
    st->wDayOfWeek = (WORD)(((day + DAY0) % 7 + 10) % 7);   /* 1 March 0 was a Wednesday */
    st->wHour = (WORD)(secs / 3600);
    st->wMinute = (WORD)(secs / 60 % 60);
    st->wSecond = (WORD)(secs % 60);
    return 1;
}

EXPORT INT WINAPI SystemTimeToVariantTime(LPSYSTEMTIME st, double *v)
{
    return st && v && make_date(st->wYear, st->wMonth, st->wDay, st->wHour, st->wMinute, st->wSecond, v);
}

EXPORT INT WINAPI VariantTimeToSystemTime(double v, LPSYSTEMTIME st)
{
    return st && split_date(v, st);
}

EXPORT INT WINAPI DosDateTimeToVariantTime(USHORT date, USHORT time, double *v)
{
    return v && make_date(1980 + (date >> 9), date >> 5 & 15, date & 31, time >> 11, time >> 5 & 63,
                          (time & 31) * 2u, v);
}

EXPORT INT WINAPI VariantTimeToDosDateTime(double v, USHORT *date, USHORT *time)
{
    SYSTEMTIME st;
    if (!date || !time || !split_date(v, &st) || st.wYear < 1980 || st.wYear > 2107)
        return 0;
    *date = (USHORT)((st.wYear - 1980) << 9 | st.wMonth << 5 | st.wDay);
    *time = (USHORT)(st.wHour << 11 | st.wMinute << 5 | st.wSecond / 2);
    return 1;
}

/* ------------------------------------------------- IDispatch helpers */

/* argument number i: a named one with that DISPID, else by position (the
 * unnamed ones come last, in reverse) */
EXPORT HRESULT WINAPI DispGetParam(DISPPARAMS *p, UINT i, VARTYPE vt, VARIANT *out, UINT *bad)
{
    UINT at = 0;
    if (!p || !out)
        return E_INVALIDARG;
    while (at < p->cNamedArgs && p->rgdispidNamedArgs[at] != (DISPID)i)
        at++;
    if (at == p->cNamedArgs) {
        if (i >= p->cArgs - p->cNamedArgs)
            return DISP_E_PARAMNOTFOUND;
        at = p->cArgs - 1 - i;
    }
    HRESULT hr = VariantChangeType(out, &p->rgvarg[at], 0, vt);
    if (FAILED(hr) && bad)
        *bad = at;
    return hr;
}

EXPORT HRESULT WINAPI DispGetIDsOfNames(ITypeInfo *t, LPOLESTR *names, UINT n, DISPID *ids)
{
    return t ? ITypeInfo_GetIDsOfNames(t, names, n, ids) : E_INVALIDARG;
}

EXPORT HRESULT WINAPI DispInvoke(void *obj, ITypeInfo *t, DISPID id, WORD flags, DISPPARAMS *p, VARIANT *res,
                                 EXCEPINFO *e, UINT *bad)
{
    return t ? ITypeInfo_Invoke(t, obj, id, flags, p, res, e, bad) : E_INVALIDARG;
}

/* nothing registers a running object: there is no RegisterActiveObject */
EXPORT HRESULT WINAPI GetActiveObject(REFCLSID c, void *reserved, IUnknown **out)
{
    (void)c; (void)reserved;
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    return MK_E_UNAVAILABLE;
}

/* ------------------------------------------------ single conversions */

EXPORT HRESULT WINAPI VarR8FromStr(LPCOLESTR s, LCID lcid, ULONG flags, double *out)
{
    return out ? parse_real(s, lcid, flags, out) : E_INVALIDARG;
}

EXPORT HRESULT WINAPI VarR4FromStr(LPCOLESTR s, LCID lcid, ULONG flags, FLOAT *out)
{
    double d;
    HRESULT hr = parse_real(s, lcid, flags, &d);
    if (FAILED(hr))
        return hr;
    if (d > 3.4028234663852886e38 || d < -3.4028234663852886e38)
        return DISP_E_OVERFLOW;
    *out = (FLOAT)d;
    return S_OK;
}

EXPORT HRESULT WINAPI VarI4FromR8(double v, LONG *out)
{
    LONGLONG i;
    HRESULT hr = to_int(v, -2147483648.0, 2147483647.0, &i);
    if (SUCCEEDED(hr))
        *out = (LONG)i;
    return hr;
}

EXPORT HRESULT WINAPI VarI4FromStr(LPCOLESTR s, LCID lcid, ULONG flags, LONG *out)
{
    double d;
    HRESULT hr = parse_real(s, lcid, flags, &d);
    return FAILED(hr) ? hr : VarI4FromR8(d, out);
}

EXPORT HRESULT WINAPI VarI2FromStr(LPCOLESTR s, LCID lcid, ULONG flags, SHORT *out)
{
    LONG i;
    HRESULT hr = VarI4FromStr(s, lcid, flags, &i);
    if (FAILED(hr))
        return hr;
    if (i < -32768 || i > 32767)
        return DISP_E_OVERFLOW;
    *out = (SHORT)i;
    return S_OK;
}

EXPORT HRESULT WINAPI VarCyFromI4(LONG v, CY *out)
{
    out->int64 = (LONGLONG)v * 10000;
    return S_OK;
}

/* currency is counted in 1/10000: exact, half a unit goes to the even one */
EXPORT HRESULT WINAPI VarCyFromStr(LPCOLESTR s, LCID lcid, ULONG flags, CY *out)
{
    u64 m;
    int e, neg;
    if (!out)
        return E_INVALIDARG;
    if (!parse_num(s, lcid, flags, &m, &e, &neg))
        return DISP_E_TYPEMISMATCH;
    e += 4;
    for (; e > 0 && m; e--) {
        if (m > 9223372036854775807ull / 10)
            return DISP_E_OVERFLOW;
        m *= 10;
    }
    u32 digit = 0;
    int rest = 0;
    for (; e < 0 && (m || digit); e++) {
        rest |= digit != 0;
        digit = (u32)(m % 10);
        m /= 10;
    }
    if (digit > 5 || (digit == 5 && (rest || (m & 1))))
        m++;
    if (m > 9223372036854775807ull)
        return DISP_E_OVERFLOW;
    out->int64 = neg ? -(LONGLONG)m : (LONGLONG)m;
    return S_OK;
}

static HRESULT give(BSTR b, BSTR *out)
{
    *out = b;
    return b ? S_OK : E_OUTOFMEMORY;
}

EXPORT HRESULT WINAPI VarBstrFromI4(LONG v, LCID lcid, ULONG flags, BSTR *out)
{
    return out ? give(format(v, 15, lcid, flags), out) : E_INVALIDARG;
}

EXPORT HRESULT WINAPI VarBstrFromI2(SHORT v, LCID lcid, ULONG flags, BSTR *out)
{
    return VarBstrFromI4(v, lcid, flags, out);
}

EXPORT HRESULT WINAPI VarBstrFromR4(FLOAT v, LCID lcid, ULONG flags, BSTR *out)
{
    return out ? give(format(v, 7, lcid, flags), out) : E_INVALIDARG;
}

EXPORT HRESULT WINAPI VarBstrFromR8(double v, LCID lcid, ULONG flags, BSTR *out)
{
    return out ? give(format(v, 15, lcid, flags), out) : E_INVALIDARG;
}

EXPORT HRESULT WINAPI VarBstrFromCy(CY v, LCID lcid, ULONG flags, BSTR *out)
{
    WCHAR w[48], dec[8];
    char t[24];
    int k = 0, n = 0;
    if (!out)
        return E_INVALIDARG;
    u64 m = v.int64 < 0 ? 0 - (u64)v.int64 : (u64)v.int64;
    if (v.int64 < 0)
        w[k++] = '-';
    do
        t[n++] = (char)('0' + (u32)(m % 10));
    while ((m /= 10) || n < 5);
    while (n > 4)
        w[k++] = (WCHAR)t[--n];
    int last = 0;
    while (last < 4 && t[last] == '0')
        last++;
    if (last < 4) {
        loc(lcid, flags, LOCALE_SDECIMAL, dec, 8);
        for (int i = 0; dec[i]; i++)
            w[k++] = dec[i];
        while (n > last)
            w[k++] = (WCHAR)t[--n];
    }
    return give(SysAllocStringLen(w, (UINT)k), out);
}

/* the short date and the time of the locale; only the time on day 0 (30
 * December 1899), only the date at midnight */
EXPORT HRESULT WINAPI VarBstrFromDate(DATE v, LCID lcid, ULONG flags, BSTR *out)
{
    SYSTEMTIME st;
    char b[128];
    WCHAR w[128];
    int n = 0;
    if (!out || !split_date(v, &st))
        return E_INVALIDARG;
    int day0 = st.wYear == 1899 && st.wMonth == 12 && st.wDay == 30;
    int midnight = !st.wHour && !st.wMinute && !st.wSecond;
    int date = flags & VAR_DATEVALUEONLY ? 1 : flags & VAR_TIMEVALUEONLY ? 0 : !day0;
    int time = flags & VAR_TIMEVALUEONLY ? 1 : flags & VAR_DATEVALUEONLY ? 0 : !midnight || day0;
    DWORD f = flags & LOCALE_NOUSEROVERRIDE;
    b[0] = 0;
    if (date)
        n = imax(GetDateFormatA(lcid, f | DATE_SHORTDATE, &st, NULL, b, 60) - 1, 0);
    if (time) {
        if (date)
            b[n++] = ' ';
        n += imax(GetTimeFormatA(lcid, f, &st, NULL, b + n, 60) - 1, 0);
    }
    n = MultiByteToWideChar(CP_ACP, 0, b, n, w, 128);
    return give(SysAllocStringLen(w, (UINT)n), out);
}

/* a word of letters at s against a name, at least three letters of it */
static int word_is(const WCHAR *s, int n, const WCHAR *name)
{
    int len = (int)wlen(name);
    while (len && name[len - 1] == '.')
        len--;
    return n >= 3 && n <= len && CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, s, n, name, n) == 2;
}

static u32 month_of(const WCHAR *s, int n, LCID lcid, ULONG flags)
{
    static const WCHAR *const en[12] = {
        L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August",
        L"September", L"October", L"November", L"December"
    };
    WCHAR w[48];
    for (u32 i = 0; i < 12; i++) {
        loc(lcid, flags, LOCALE_SMONTHNAME1 + i, w, 48);
        if (word_is(s, n, w))
            return i + 1;
        loc(lcid, flags, LOCALE_SABBREVMONTHNAME1 + i, w, 48);
        if (word_is(s, n, w) || word_is(s, n, en[i]))
            return i + 1;
    }
    return 0;
}

static int weekday(const WCHAR *s, int n, LCID lcid, ULONG flags)
{
    static const WCHAR *const en[7] = {
        L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday", L"Sunday"
    };
    WCHAR w[48];
    for (u32 i = 0; i < 7; i++) {
        loc(lcid, flags, LOCALE_SDAYNAME1 + i, w, 48);
        if (word_is(s, n, w) || word_is(s, n, en[i]))
            return 1;
    }
    return 0;
}

/* A date, a time or both, in either order: numbers with / - . or blanks
 * between them in the order of the locale's short date (year first when
 * the first number has more than two digits), a month by name; the time
 * with colons, AM and PM. Without a year, this year; two digits are 1930
 * to 2029. */
EXPORT HRESULT WINAPI VarDateFromStr(LPCOLESTR s, LCID lcid, ULONG flags, DATE *out)
{
    u32 num[3], tm[3] = { 0, 0, 0 }, month = 0;
    int len[3], nnum = 0, ntm = 0, pm = -1;
    if (!s || !out)
        return E_INVALIDARG;
    while (*s) {
        if (is_digit(*s)) {
            u32 v = 0;
            int n = 0;
            for (; is_digit(*s); s++, n++)
                v = n < 9 ? v * 10 + (u32)(*s - '0') : 999999999;
            if (*s == ':' || (ntm && s[-n - 1] == ':')) {
                if (ntm == 3 || (ntm && s[-n - 1] != ':'))
                    return DISP_E_TYPEMISMATCH;
                tm[ntm++] = v;
                if (*s == ':' && !is_digit(*++s))
                    return DISP_E_TYPEMISMATCH;
            } else {
                const WCHAR *p = s;                     /* "3 PM": an hour alone */
                while (is_space(*p))
                    p++;
                if (!ntm && (*p == 'a' || *p == 'A' || *p == 'p' || *p == 'P') && (p[1] == 'm' || p[1] == 'M'))
                    tm[ntm++] = v;
                else if (nnum == 3)
                    return DISP_E_TYPEMISMATCH;
                else
                    num[nnum] = v, len[nnum++] = n;
            }
        } else if (is_space(*s) || *s == ',' || ((*s == '/' || *s == '-' || *s == '.') && (nnum || month)))
            s++;
        else {
            int n = 0;
            while (s[n] >= 'A' && s[n] != 0xA0)
                n++;
            if (!n)
                return DISP_E_TYPEMISMATCH;
            if (n == 2 && ntm && pm < 0 && (s[1] == 'm' || s[1] == 'M') &&
                (s[0] == 'a' || s[0] == 'A' || s[0] == 'p' || s[0] == 'P'))
                pm = s[0] == 'p' || s[0] == 'P';
            else if (!month && (month = month_of(s, n, lcid, flags)) != 0)
                ;
            else if (!weekday(s, n, lcid, flags))
                return DISP_E_TYPEMISMATCH;
            s += n;
        }
    }
    if (pm >= 0) {
        if (tm[0] < 1 || tm[0] > 12)
            return DISP_E_TYPEMISMATCH;
        tm[0] = tm[0] % 12 + (pm ? 12 : 0);
    }
    if ((!nnum && !month && !ntm) || tm[0] > 23 || tm[1] > 59 || tm[2] > 59)
        return DISP_E_TYPEMISMATCH;
    double t = (tm[0] * 3600 + tm[1] * 60 + tm[2]) / 86400.0;
    if ((!nnum && !month) || (flags & VAR_TIMEVALUEONLY)) {
        *out = t;
        return S_OK;
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    u32 y = now.wYear, d = 1;
    int ylen = 4;
    if (month) {
        if (!nnum || nnum > 2)
            return DISP_E_TYPEMISMATCH;
        int yi = nnum == 2 ? (len[0] > 2 ? 0 : 1) : len[0] > 2 || num[0] > 31 ? 0 : -1;
        if (yi >= 0)
            y = num[yi], ylen = len[yi];
        if (nnum == 2 || yi < 0)
            d = num[yi < 0 ? 0 : 1 - yi];
    } else {
        WCHAR o[4];
        loc(lcid, flags, LOCALE_IDATE, o, 4);
        int order = o[0] - '0';                         /* 0 month first, 1 day first, 2 year first */
        if (nnum < 2)
            return DISP_E_TYPEMISMATCH;
        if (nnum == 3 && (len[0] > 2 || (order == 2 && len[2] <= 2)))
            y = num[0], ylen = len[0], month = num[1], d = num[2];
        else {
            int dayfirst = order == 1;
            month = num[dayfirst], d = num[!dayfirst];
            if (month > 12 && d <= 12) {                /* only the other order makes a date */
                u32 x = month;
                month = d, d = x;
            }
            if (nnum == 3)
                y = num[2], ylen = len[2];
        }
    }
    if (ylen <= 2)
        y += y < 30 ? 2000 : 1900;
    SYSTEMTIME st;
    double v;
    if (!make_date(y, month, d, tm[0], tm[1], tm[2], &v) || !split_date(v, &st) || st.wDay != d)
        return DISP_E_TYPEMISMATCH;                     /* 30 February */
    *out = flags & VAR_DATEVALUEONLY ? (double)(int)v : v;
    return S_OK;
}

/* A hash of a name for type library look-ups: equal for names that differ
 * only in case. The high word depends on the system and language. Our
 * choice of the function: only LHashValOfName's own results are compared
 * with it here, and typelib.c looks names up by their text. */
EXPORT ULONG WINAPI LHashValOfNameSys(SYSKIND sys, LCID lcid, const OLECHAR *name)
{
    if (!name)
        return 0;
    u32 h = 0;
    for (; *name; name++) {
        WCHAR c = *name;
        c = c < 128 ? (c >= 'a' && c <= 'z' ? c - 32 : c) : (WCHAR)(DWORD)CharUpperW((LPWSTR)(DWORD)c);
        h = h * 37 + c;
    }
    return (((u32)sys << 8 | PRIMARYLANGID(LANGIDFROMLCID(lcid))) << 16) | (h % 65521);
}

/* ------------------------------------------------------ error objects
 * What a failed call has to say: the object of the thread, set by the
 * callee and taken by the caller. OLEAUT32 is one copy for all processes,
 * so the entries carry the process, as in OLE32's com.c. */

struct errinfo {
    ICreateErrorInfo c;
    IErrorInfo e;
    LONG refs;
    GUID guid;
    BSTR text[3];               /* source, description, help file */
    DWORD help;
};

struct slot { DWORD pid, tid; IErrorInfo *e; };
static struct dyntab slot_tab = DYNTAB_INIT(struct slot, 1024);
#define slots ((struct slot *)slot_tab.base)

static const GUID iid_unknown = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_create = { 0x22F03340, 0x547D, 0x101B, { 0x8E, 0x65, 0x08, 0, 0x2B, 0x2B, 0xD1, 0x19 } };
static const GUID iid_error = { 0x1CF2B120, 0x547D, 0x101B, { 0x8E, 0x65, 0x08, 0, 0x2B, 0x2B, 0xD1, 0x19 } };

static struct errinfo *of_c(ICreateErrorInfo *p) { return CONTAINING_RECORD(p, struct errinfo, c); }
static struct errinfo *of_e(IErrorInfo *p) { return CONTAINING_RECORD(p, struct errinfo, e); }

static HRESULT err_qi(struct errinfo *x, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!memcmp(riid, &iid_unknown, sizeof(GUID)) || !memcmp(riid, &iid_create, sizeof(GUID)))
        *out = &x->c;
    else if (!memcmp(riid, &iid_error, sizeof(GUID)))
        *out = &x->e;
    else
        return E_NOINTERFACE;
    InterlockedIncrement(&x->refs);
    return S_OK;
}

static ULONG err_release(struct errinfo *x)
{
    LONG n = InterlockedDecrement(&x->refs);
    if (!n) {
        for (int i = 0; i < 3; i++)
            SysFreeString(x->text[i]);
        HeapFree(heap(), 0, x);
    }
    return (ULONG)n;
}

static HRESULT err_set(struct errinfo *x, int i, LPCOLESTR s)
{
    BSTR b = SysAllocString(s);
    if (s && !b)
        return E_OUTOFMEMORY;
    SysFreeString(x->text[i]);
    x->text[i] = b;
    return S_OK;
}

static HRESULT err_get(struct errinfo *x, int i, BSTR *out)
{
    if (!out)
        return E_INVALIDARG;
    *out = SysAllocString(x->text[i]);
    return x->text[i] && !*out ? E_OUTOFMEMORY : S_OK;
}

static HRESULT WINAPI c_qi(ICreateErrorInfo *p, REFIID r, void **o) { return err_qi(of_c(p), r, o); }
static ULONG WINAPI c_addref(ICreateErrorInfo *p) { return (ULONG)InterlockedIncrement(&of_c(p)->refs); }
static ULONG WINAPI c_release(ICreateErrorInfo *p) { return err_release(of_c(p)); }
static HRESULT WINAPI c_guid(ICreateErrorInfo *p, REFGUID g) { of_c(p)->guid = *g; return S_OK; }
static HRESULT WINAPI c_source(ICreateErrorInfo *p, LPOLESTR s) { return err_set(of_c(p), 0, s); }
static HRESULT WINAPI c_descr(ICreateErrorInfo *p, LPOLESTR s) { return err_set(of_c(p), 1, s); }
static HRESULT WINAPI c_file(ICreateErrorInfo *p, LPOLESTR s) { return err_set(of_c(p), 2, s); }
static HRESULT WINAPI c_ctx(ICreateErrorInfo *p, DWORD n) { of_c(p)->help = n; return S_OK; }
static ICreateErrorInfoVtbl c_vtbl = {
    c_qi, c_addref, c_release, c_guid, c_source, c_descr, c_file, c_ctx
};

static HRESULT WINAPI e_qi(IErrorInfo *p, REFIID r, void **o) { return err_qi(of_e(p), r, o); }
static ULONG WINAPI e_addref(IErrorInfo *p) { return (ULONG)InterlockedIncrement(&of_e(p)->refs); }
static ULONG WINAPI e_release(IErrorInfo *p) { return err_release(of_e(p)); }
static HRESULT WINAPI e_guid(IErrorInfo *p, GUID *g) { return g ? *g = of_e(p)->guid, S_OK : E_INVALIDARG; }
static HRESULT WINAPI e_source(IErrorInfo *p, BSTR *s) { return err_get(of_e(p), 0, s); }
static HRESULT WINAPI e_descr(IErrorInfo *p, BSTR *s) { return err_get(of_e(p), 1, s); }
static HRESULT WINAPI e_file(IErrorInfo *p, BSTR *s) { return err_get(of_e(p), 2, s); }
static HRESULT WINAPI e_ctx(IErrorInfo *p, DWORD *n) { return n ? *n = of_e(p)->help, S_OK : E_INVALIDARG; }
static IErrorInfoVtbl e_vtbl = {
    e_qi, e_addref, e_release, e_guid, e_source, e_descr, e_file, e_ctx
};

EXPORT HRESULT WINAPI CreateErrorInfo(ICreateErrorInfo **out)
{
    if (!out)
        return E_INVALIDARG;
    struct errinfo *x = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof *x);
    *out = NULL;
    if (!x)
        return E_OUTOFMEMORY;
    x->c.lpVtbl = &c_vtbl;
    x->e.lpVtbl = &e_vtbl;
    x->refs = 1;
    *out = &x->c;
    return S_OK;
}

/* the entry of this thread; with make, a free one if it has none */
static struct slot *my_slot(int make)
{
    DWORD pid = GetCurrentProcessId(), tid = GetCurrentThreadId();
    int empty = -1;
    for (u32 i = 0; i < slot_tab.cap; i++) {
        if (slots[i].e && slots[i].pid == pid && slots[i].tid == tid)
            return &slots[i];
        if (!slots[i].e && empty < 0)
            empty = (int)i;
    }
    if (!make)
        return NULL;
    if (empty < 0) {
        empty = (int)slot_tab.cap;
        if (!dyntab_grow(&slot_tab, slot_tab.cap + 1))
            return NULL;
    }
    slots[empty].pid = pid;
    slots[empty].tid = tid;
    return &slots[empty];
}

EXPORT HRESULT WINAPI SetErrorInfo(ULONG reserved, IErrorInfo *e)
{
    if (reserved)
        return E_INVALIDARG;
    struct slot *s = my_slot(e != NULL);
    if (!s)
        return e ? E_OUTOFMEMORY : S_OK;
    IErrorInfo *old = s->e;
    s->e = e;
    if (e)
        IErrorInfo_AddRef(e);
    if (old)
        IErrorInfo_Release(old);
    return S_OK;
}

EXPORT HRESULT WINAPI GetErrorInfo(ULONG reserved, IErrorInfo **out)
{
    if (reserved || !out)
        return E_INVALIDARG;
    struct slot *s = my_slot(0);
    *out = s ? s->e : NULL;             /* the thread's reference goes to the caller */
    if (s)
        s->e = NULL;
    return *out ? S_OK : S_FALSE;
}

/* KERNEL32 calls this when a process ends: its objects are gone with it */
EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    for (u32 i = 0; i < slot_tab.cap; i++)
        if (slots[i].pid == pid)
            slots[i].e = NULL;
}

/* ------------------------------------------- fonts, pictures, colours
 * No OLE font or picture objects: their creation fails, as on a system
 * without them, and MFC falls back to plain GDI fonts. */

EXPORT HRESULT WINAPI OleCreateFontIndirect(LPVOID desc, REFIID riid, LPVOID *out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}

EXPORT HRESULT WINAPI OleCreatePictureIndirect(LPVOID desc, REFIID riid, BOOL own, LPVOID *out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}

EXPORT HRESULT WINAPI OleLoadPicture(LPSTREAM s, LONG size, BOOL runmode, REFIID riid, LPVOID *out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}

/* OLE_COLOR: an RGB, a system colour (0x80000000 | index) or a palette
 * index (0x01000000 | index, with a palette) */
EXPORT HRESULT WINAPI OleTranslateColor(DWORD c, HPALETTE pal, COLORREF *out)
{
    COLORREF r;
    switch (c >> 24) {
    case 0x00:
        r = c;
        break;
    case 0x01:
        if (pal) {
            PALETTEENTRY e;
            if (!GetPaletteEntries(pal, c & 0xFFFF, 1, &e))
                return E_INVALIDARG;
        }
        r = c;
        break;
    case 0x02:
        r = c;
        break;
    case 0x80:
        if ((c & 0xFFFFFF) > COLOR_GRADIENTINACTIVECAPTION)
            return E_INVALIDARG;
        r = GetSysColor((int)(c & 0xFFFFFF));
        break;
    default:
        return E_INVALIDARG;
    }
    if (out)
        *out = r;
    return S_OK;
}

/* REGSVR32 (an installer's RunOnce entry for the system folder's
 * OLEAUT32.DLL lands here): nothing to write, the automation classes are
 * ours and in-process */
EXPORT HRESULT WINAPI DllRegisterServer(void) { return S_OK; }
EXPORT HRESULT WINAPI DllUnregisterServer(void) { return S_OK; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
