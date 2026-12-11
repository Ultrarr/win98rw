/* COMCTL32.DLL for win98rw: dynamic pointer and structure arrays (DPA,
 * DSA), the comctl32 heap calls (Alloc, ReAlloc, Free, GetSize) and the
 * Str_GetPtr/Str_SetPtr string helpers. Programs import these by ordinal
 * (see comctl32.def).
 *
 * The first two members of both arrays are the count and the data
 * pointer: commctrl.h's DPA_GetPtrCount, DPA_FastGetPtr and
 * DSA_GetItemCount macros read them directly.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#include <objidl.h>

/* ------------------------------------------------------------- the heap */

EXPORT LPVOID WINAPI Alloc(DWORD n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

EXPORT LPVOID WINAPI ReAlloc(LPVOID p, DWORD n)
{
    if (!p)
        return Alloc(n);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n);
}

EXPORT BOOL WINAPI Free(LPVOID p)
{
    return !p || HeapFree(GetProcessHeap(), 0, p);
}

EXPORT DWORD WINAPI GetSize(LPVOID p)
{
    return (DWORD)HeapSize(GetProcessHeap(), 0, p);
}

/* -------------------------------------------------------------- strings */

EXPORT INT WINAPI Str_GetPtrA(LPCSTR src, LPSTR dst, INT n)
{
    if (!dst)
        return src ? lstrlenA(src) + 1 : 0;
    if (n <= 0)
        return 0;
    if (!src) {
        dst[0] = 0;
        return 0;
    }
    int len = imin(lstrlenA(src), n - 1);
    memcpy(dst, src, len);
    dst[len] = 0;
    return len;
}

EXPORT BOOL WINAPI Str_SetPtrA(LPSTR *pp, LPCSTR s)
{
    if (!pp)
        return FALSE;
    if (!s) {
        Free(*pp);
        *pp = NULL;
        return TRUE;
    }
    int n = lstrlenA(s) + 1;
    LPSTR p = ReAlloc(*pp, n);
    if (!p)
        return FALSE;
    memcpy(p, s, n);
    *pp = p;
    return TRUE;
}

EXPORT INT WINAPI Str_GetPtrW(LPCWSTR src, LPWSTR dst, INT n)
{
    if (!dst)
        return src ? lstrlenW(src) + 1 : 0;
    if (n <= 0)
        return 0;
    if (!src) {
        dst[0] = 0;
        return 0;
    }
    int len = imin(lstrlenW(src), n - 1);
    memcpy(dst, src, len * sizeof(WCHAR));
    dst[len] = 0;
    return len;
}

EXPORT BOOL WINAPI Str_SetPtrW(LPWSTR *pp, LPCWSTR s)
{
    if (!pp)
        return FALSE;
    if (!s) {
        Free(*pp);
        *pp = NULL;
        return TRUE;
    }
    int n = (lstrlenW(s) + 1) * (int)sizeof(WCHAR);
    LPWSTR p = ReAlloc(*pp, n);
    if (!p)
        return FALSE;
    memcpy(p, s, n);
    *pp = p;
    return TRUE;
}

/* ------------------------------------------------------------------ DPA */

struct dpa {
    INT n;
    LPVOID *p;
    HANDLE heap;
    INT cap;
    INT grow;
};

static BOOL dpa_room(struct dpa *a, INT need)
{
    if (need <= a->cap)
        return TRUE;
    INT cap = ((need + a->grow - 1) / a->grow) * a->grow;
    LPVOID *np = a->p ? HeapReAlloc(a->heap, HEAP_ZERO_MEMORY, a->p, cap * sizeof *np)
                      : HeapAlloc(a->heap, HEAP_ZERO_MEMORY, cap * sizeof *np);
    if (!np) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    a->p = np;
    a->cap = cap;
    return TRUE;
}

EXPORT HDPA WINAPI DPA_CreateEx(INT grow, HANDLE heap)
{
    if (!heap)
        heap = GetProcessHeap();
    struct dpa *a = HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof *a);
    if (!a)
        return NULL;
    a->heap = heap;
    a->grow = grow > 0 ? grow : 8;
    return (HDPA)a;
}

EXPORT HDPA WINAPI DPA_Create(INT grow)
{
    return DPA_CreateEx(grow, NULL);
}

EXPORT BOOL WINAPI DPA_Destroy(HDPA h)
{
    struct dpa *a = (struct dpa *)h;
    if (!a)
        return FALSE;
    if (a->p)
        HeapFree(a->heap, 0, a->p);
    return HeapFree(a->heap, 0, a);
}

EXPORT BOOL WINAPI DPA_Grow(HDPA h, INT n)
{
    struct dpa *a = (struct dpa *)h;
    return a && dpa_room(a, n);
}

EXPORT HDPA WINAPI DPA_Clone(const HDPA h, HDPA to)
{
    struct dpa *a = (struct dpa *)h, *b = (struct dpa *)to;
    if (!a)
        return NULL;
    if (!b && !(b = (struct dpa *)DPA_CreateEx(a->grow, a->heap)))
        return NULL;
    b->n = 0;
    if (!dpa_room(b, a->n)) {
        if (!to)
            DPA_Destroy((HDPA)b);
        return NULL;
    }
    if (a->n)
        memcpy(b->p, a->p, a->n * sizeof *a->p);
    b->n = a->n;
    return (HDPA)b;
}

EXPORT LPVOID WINAPI DPA_GetPtr(HDPA h, INT_PTR i)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || i < 0 || i >= a->n)
        return NULL;
    return a->p[i];
}

EXPORT INT WINAPI DPA_GetPtrIndex(HDPA h, LPCVOID p)
{
    struct dpa *a = (struct dpa *)h;
    if (!a)
        return -1;
    for (INT i = 0; i < a->n; i++)
        if (a->p[i] == p)
            return i;
    return -1;
}

EXPORT INT WINAPI DPA_InsertPtr(HDPA h, INT i, LPVOID p)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || i < 0)
        return -1;
    if (i > a->n)
        i = a->n;
    if (!dpa_room(a, a->n + 1))
        return -1;
    memmove(&a->p[i + 1], &a->p[i], (a->n - i) * sizeof *a->p);
    a->p[i] = p;
    a->n++;
    return i;
}

EXPORT BOOL WINAPI DPA_SetPtr(HDPA h, INT i, LPVOID p)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || i < 0)
        return FALSE;
    if (i >= a->n) {
        if (!dpa_room(a, i + 1))
            return FALSE;
        memset(&a->p[a->n], 0, (i + 1 - a->n) * sizeof *a->p);
        a->n = i + 1;
    }
    a->p[i] = p;
    return TRUE;
}

EXPORT LPVOID WINAPI DPA_DeletePtr(HDPA h, INT i)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || i < 0 || i >= a->n)
        return NULL;
    LPVOID p = a->p[i];
    memmove(&a->p[i], &a->p[i + 1], (a->n - i - 1) * sizeof *a->p);
    a->n--;
    return p;
}

EXPORT BOOL WINAPI DPA_DeleteAllPtrs(HDPA h)
{
    struct dpa *a = (struct dpa *)h;
    if (!a)
        return FALSE;
    if (a->p)
        HeapFree(a->heap, 0, a->p);
    a->p = NULL;
    a->n = a->cap = 0;
    return TRUE;
}

/* a stable merge sort: equal items keep their order */
static void msort(LPVOID *v, LPVOID *tmp, INT n, PFNDPACOMPARE cmp, LPARAM lp)
{
    if (n < 2)
        return;
    INT h = n / 2;
    msort(v, tmp, h, cmp, lp);
    msort(v + h, tmp, n - h, cmp, lp);
    INT i = 0, j = h, k = 0;
    while (i < h && j < n)
        tmp[k++] = cmp(v[i], v[j], lp) <= 0 ? v[i++] : v[j++];
    while (i < h)
        tmp[k++] = v[i++];
    while (j < n)
        tmp[k++] = v[j++];
    memcpy(v, tmp, n * sizeof *v);
}

EXPORT BOOL WINAPI DPA_Sort(HDPA h, PFNDPACOMPARE cmp, LPARAM lp)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || !cmp)
        return FALSE;
    if (a->n < 2)
        return TRUE;
    LPVOID *tmp = HeapAlloc(GetProcessHeap(), 0, a->n * sizeof *tmp);
    if (!tmp)
        return FALSE;
    msort(a->p, tmp, a->n, cmp, lp);
    HeapFree(GetProcessHeap(), 0, tmp);
    return TRUE;
}

EXPORT INT WINAPI DPA_Search(HDPA h, LPVOID p, INT start, PFNDPACOMPARE cmp, LPARAM lp, UINT opt)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || !cmp)
        return -1;
    if (opt & DPAS_SORTED) {
        INT lo = 0, hi = a->n - 1;
        while (lo <= hi) {
            INT mid = (lo + hi) / 2, r = cmp(p, a->p[mid], lp);
            if (!r)
                return mid;
            if (r < 0)
                hi = mid - 1;
            else
                lo = mid + 1;
        }
        return opt & (DPAS_INSERTBEFORE | DPAS_INSERTAFTER) ? lo : -1;
    }
    for (INT i = imax(start, 0); i < a->n; i++)
        if (!cmp(p, a->p[i], lp))
            return i;
    return -1;
}

/* Both arrays sorted with cmp (unless DPAM_SORTED says they are), then
 * walked together: items in both go through DPAMM_MERGE, items only in
 * the destination are dropped with DPAMM_DELETE (DPAM_INTERSECT), items
 * only in the source are added with DPAMM_INSERT (DPAM_UNION). */
EXPORT BOOL WINAPI DPA_Merge(HDPA hd, HDPA hs, DWORD flags, PFNDPACOMPARE cmp, PFNDPAMERGE merge, LPARAM lp)
{
    struct dpa *d = (struct dpa *)hd, *s = (struct dpa *)hs;
    if (!d || !s || !cmp || !merge)
        return FALSE;
    if (!(flags & DPAM_SORTED)) {
        DPA_Sort(hd, cmp, lp);
        DPA_Sort(hs, cmp, lp);
    }
    INT i = 0, j = 0;
    while (i < d->n || j < s->n) {
        int r = i >= d->n ? 1 : j >= s->n ? -1 : cmp(d->p[i], s->p[j], lp);
        if (!r) {
            LPVOID m = merge(DPAMM_MERGE, d->p[i], s->p[j], lp);
            if (m)
                d->p[i] = m;
            i++, j++;
        } else if (r < 0) {
            if (flags & DPAM_INTERSECT) {
                merge(DPAMM_DELETE, d->p[i], NULL, lp);
                DPA_DeletePtr(hd, i);
            } else {
                i++;
            }
        } else {
            if (flags & DPAM_UNION) {
                LPVOID m = merge(DPAMM_INSERT, s->p[j], NULL, lp);
                if (m && DPA_InsertPtr(hd, i, m) >= 0)
                    i++;
            }
            j++;
        }
    }
    return TRUE;
}

EXPORT VOID WINAPI DPA_EnumCallback(HDPA h, PFNDPAENUMCALLBACK cb, LPVOID data)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || !cb)
        return;
    for (INT i = 0; i < a->n; i++)
        if (!cb(a->p[i], data))
            break;
}

EXPORT VOID WINAPI DPA_DestroyCallback(HDPA h, PFNDPAENUMCALLBACK cb, LPVOID data)
{
    DPA_EnumCallback(h, cb, data);
    DPA_Destroy(h);
}

/* streams: a header { size of all, 1, items } then what the callback
 * writes for each item */
struct dpa_stream_hdr {
    DWORD size;
    DWORD version;
    DWORD items;
};

EXPORT HRESULT WINAPI DPA_LoadStream(HDPA *out, PFNDPASTREAM load, IStream *st, LPVOID lp)
{
    if (!out || !load || !st)
        return E_INVALIDARG;
    *out = NULL;
    LARGE_INTEGER zero;
    ULARGE_INTEGER pos;
    zero.QuadPart = 0;
    if (FAILED(st->lpVtbl->Seek(st, zero, STREAM_SEEK_CUR, &pos)))
        return E_FAIL;
    struct dpa_stream_hdr h;
    ULONG got = 0;
    HRESULT hr = st->lpVtbl->Read(st, &h, sizeof h, &got);
    if (FAILED(hr) || got != sizeof h) {
        LARGE_INTEGER back;
        back.QuadPart = (LONGLONG)pos.QuadPart;
        st->lpVtbl->Seek(st, back, STREAM_SEEK_SET, NULL);
        return FAILED(hr) ? hr : E_FAIL;
    }
    if (h.size < sizeof h || h.version != 1)
        return E_FAIL;
    if (h.items > 0x10000000)
        return E_OUTOFMEMORY;
    HDPA a = DPA_Create(h.items ? (INT)h.items : 8);
    if (!a || !DPA_Grow(a, (INT)h.items)) {
        DPA_Destroy(a);
        return E_OUTOFMEMORY;
    }
    hr = S_OK;
    for (DWORD i = 0; i < h.items; i++) {
        DPASTREAMINFO si;
        si.iPos = (int)i;
        si.pvItem = NULL;
        hr = load(&si, st, lp);
        if (hr != S_OK) {
            hr = S_FALSE;
            break;
        }
        DPA_InsertPtr(a, si.iPos, si.pvItem);
    }
    *out = a;
    return hr;
}

EXPORT HRESULT WINAPI DPA_SaveStream(HDPA h, PFNDPASTREAM save, IStream *st, LPVOID lp)
{
    struct dpa *a = (struct dpa *)h;
    if (!a || !save || !st)
        return E_INVALIDARG;
    LARGE_INTEGER zero;
    ULARGE_INTEGER start, end;
    zero.QuadPart = 0;
    if (FAILED(st->lpVtbl->Seek(st, zero, STREAM_SEEK_CUR, &start)))
        return E_FAIL;
    struct dpa_stream_hdr hd = { sizeof hd, 1, 0 };
    ULONG put;
    HRESULT hr = st->lpVtbl->Write(st, &hd, sizeof hd, &put);
    if (FAILED(hr))
        return hr;
    for (INT i = 0; i < a->n; i++) {
        DPASTREAMINFO si;
        si.iPos = i;
        si.pvItem = a->p[i];
        if (save(&si, st, lp) != S_OK) {
            hr = S_FALSE;
            break;
        }
        hd.items++;
    }
    st->lpVtbl->Seek(st, zero, STREAM_SEEK_CUR, &end);
    hd.size = (DWORD)(end.QuadPart - start.QuadPart);
    LARGE_INTEGER back;
    back.QuadPart = (LONGLONG)start.QuadPart;
    st->lpVtbl->Seek(st, back, STREAM_SEEK_SET, NULL);
    st->lpVtbl->Write(st, &hd, sizeof hd, &put);
    back.QuadPart = (LONGLONG)end.QuadPart;
    st->lpVtbl->Seek(st, back, STREAM_SEEK_SET, NULL);
    return hr;
}

/* ------------------------------------------------------------------ DSA */

struct dsa {
    INT n;
    LPBYTE p;
    INT cap;
    INT size;
    INT grow;
};

static BOOL dsa_room(struct dsa *a, INT need)
{
    if (need <= a->cap)
        return TRUE;
    INT cap = ((need + a->grow - 1) / a->grow) * a->grow;
    LPBYTE np = ReAlloc(a->p, cap * a->size);
    if (!np)
        return FALSE;
    a->p = np;
    a->cap = cap;
    return TRUE;
}

EXPORT HDSA WINAPI DSA_Create(INT size, INT grow)
{
    if (size <= 0)
        return NULL;
    struct dsa *a = Alloc(sizeof *a);
    if (!a)
        return NULL;
    a->size = size;
    a->grow = grow > 0 ? grow : 1;
    return (HDSA)a;
}

EXPORT BOOL WINAPI DSA_Destroy(HDSA h)
{
    struct dsa *a = (struct dsa *)h;
    if (!a)
        return FALSE;
    Free(a->p);
    return Free(a);
}

EXPORT BOOL WINAPI DSA_GetItem(HDSA h, INT i, LPVOID out)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || !out || i < 0 || i >= a->n)
        return FALSE;
    memcpy(out, a->p + i * a->size, a->size);
    return TRUE;
}

EXPORT LPVOID WINAPI DSA_GetItemPtr(HDSA h, INT i)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || i < 0 || i >= a->n)
        return NULL;
    return a->p + i * a->size;
}

EXPORT INT WINAPI DSA_InsertItem(HDSA h, INT i, const void *item)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || i < 0 || !item)
        return -1;
    if (i > a->n)
        i = a->n;
    if (!dsa_room(a, a->n + 1))
        return -1;
    memmove(a->p + (i + 1) * a->size, a->p + i * a->size, (a->n - i) * a->size);
    memcpy(a->p + i * a->size, item, a->size);
    a->n++;
    return i;
}

EXPORT BOOL WINAPI DSA_SetItem(HDSA h, INT i, const void *item)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || i < 0 || !item)
        return FALSE;
    if (i >= a->n) {
        if (!dsa_room(a, i + 1))
            return FALSE;
        a->n = i + 1;
    }
    memcpy(a->p + i * a->size, item, a->size);
    return TRUE;
}

EXPORT BOOL WINAPI DSA_DeleteItem(HDSA h, INT i)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || i < 0 || i >= a->n)
        return FALSE;
    memmove(a->p + i * a->size, a->p + (i + 1) * a->size, (a->n - i - 1) * a->size);
    a->n--;
    return TRUE;
}

EXPORT BOOL WINAPI DSA_DeleteAllItems(HDSA h)
{
    struct dsa *a = (struct dsa *)h;
    if (!a)
        return FALSE;
    Free(a->p);
    a->p = NULL;
    a->n = a->cap = 0;
    return TRUE;
}

EXPORT VOID WINAPI DSA_EnumCallback(HDSA h, PFNDSAENUMCALLBACK cb, LPVOID data)
{
    struct dsa *a = (struct dsa *)h;
    if (!a || !cb)
        return;
    for (INT i = 0; i < a->n; i++)
        if (!cb(a->p + i * a->size, data))
            break;
}

EXPORT VOID WINAPI DSA_DestroyCallback(HDSA h, PFNDSAENUMCALLBACK cb, LPVOID data)
{
    DSA_EnumCallback(h, cb, data);
    DSA_Destroy(h);
}
