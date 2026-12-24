/* What DPLAYX.DLL and DPNET.DLL share: method stubs by the number of their
 * arguments (all 4 bytes, which a stdcall callee must pop) and the class
 * factory.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DPCOM_H
#define DPCOM_H
#include "../lib/mini.h"
#include <objbase.h>

#define A0 void *t
#define A1 A0, DWORD a
#define A2 A1, DWORD b
#define A3 A2, DWORD c
#define A4 A3, DWORD d
#define A5 A4, DWORD e
#define A6 A5, DWORD f
#define A7 A6, DWORD g
#define A9 A7, DWORD h, DWORD i
#define A10 A9, DWORD j
#define A11 A10, DWORD k

static LONG objects, locks;

/* one for each class, never freed; make: a new object's interface r */
struct factory {
    const void *const *vt;
    HRESULT (*make)(REFIID r, void **out);
};

static HRESULT WINAPI f_qi(void *t, REFIID r, void **out)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IClassFactory)) {
        *out = t;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(void *t) { return 2; }
static ULONG WINAPI f_release(void *t) { return 1; }
static HRESULT WINAPI f_create(void *t, IUnknown *outer, REFIID r, void **out)
{
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return ((struct factory *)t)->make(r, out);
}
static HRESULT WINAPI f_lock(void *t, BOOL l)
{
    if (l)
        InterlockedIncrement(&locks);
    else
        InterlockedDecrement(&locks);
    return S_OK;
}
static const void *const fac_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects || locks ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
#endif
