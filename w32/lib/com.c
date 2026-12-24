/* The class factories of a DLL, DllGetClassObject and DllCanUnloadNow
 * (com.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "com.h"

/* what DllGetClassObject and CreateInstance answer without a place for the
 * object; DSOUND differs (mk/directx.mk) */
#ifndef COM_NO_OUT
#define COM_NO_OUT E_POINTER
#endif

LONG com_objects;

static const GUID iid_unknown = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
const GUID com_iid_factory = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
int is_unknown(const GUID *iid) { return same_guid(iid, &iid_unknown); }

HRESULT com_query(void *obj, LONG *ref, const struct com_if *ifs, const GUID *iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    unsigned at = 0;
    if (!is_unknown(iid)) {
        while (ifs->iid && !same_guid(iid, ifs->iid))
            ifs++;
        if (!ifs->iid)
            return E_NOINTERFACE;
        at = ifs->at;
    }
    InterlockedIncrement(ref);
    *out = (char *)obj + at;
    return S_OK;
}

void *com_ref(void *p)
{
    if (p)
        ((IUnknown *)p)->lpVtbl->AddRef(p);
    return p;
}
void com_drop(void *p)
{
    if (p)
        ((IUnknown *)p)->lpVtbl->Release(p);
}
void com_set(void *slot, void *p)
{
    void *old;
    memcpy(&old, slot, sizeof old);
    com_ref(p);
    memcpy(slot, &p, sizeof p);
    com_drop(old);
}

static HRESULT WINAPI f_qi(void *self, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!is_unknown(iid) && !same_guid(iid, &com_iid_factory))
        return E_NOINTERFACE;
    com_add();
    *out = self;
    return S_OK;
}
static ULONG WINAPI f_addref(void *self) { com_add(); return 2; }
static ULONG WINAPI f_release(void *self) { com_del(); return 1; }
static HRESULT WINAPI f_create(void *self, IUnknown *outer, REFIID iid, void **out)
{
    const struct com_class *c = self;
    if (!out)
        return COM_NO_OUT;
    *out = NULL;
    if (c->create_in)
        return c->create_in(c, outer, iid, out);
    return outer ? CLASS_E_NOAGGREGATION : c->create(iid, out);
}
static HRESULT WINAPI f_lock(void *self, BOOL lock)
{
    if (lock)
        com_add();
    else
        com_del();
    return S_OK;
}
const void *const com_factory_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, LPVOID *out)
{
    if (!out)
        return COM_NO_OUT;
    *out = NULL;
    for (unsigned i = 0; i < com_nclasses; i++)
        if (same_guid(clsid, com_classes[i].clsid))
            return f_qi((void *)&com_classes[i], iid, out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return com_objects ? S_FALSE : S_OK; }
