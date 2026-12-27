/* COM helpers of the Direct3D 8 and 9 front ends: QueryInterface, and the
 * private data of resources (SetPrivateData): a list of GUID-tagged
 * blobs, or IUnknown pointers that it holds.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include "d3dc.h"

HRESULT com_query(void *This, REFIID riid, void **out, const GUID *const *iids)
{
    if (!out)
        return E_POINTER;
    for (; *iids; iids++)
        if (IsEqualGUID(riid, *iids)) {
            *out = This;
            IUnknown_AddRef((IUnknown *)This);
            return S_OK;
        }
    *out = NULL;
    return E_NOINTERFACE;
}

#define PRIV_IUNKNOWN 1         /* D3DSPD_IUNKNOWN */

HRESULT priv_set(struct priv **l, REFGUID g, const void *data, DWORD size, DWORD flags)
{
    if (!g || (!data && size) || ((flags & PRIV_IUNKNOWN) && size != sizeof(IUnknown *)))
        return DC_INVALIDCALL;
    priv_free(l, g);
    struct priv *p = mem_alloc(sizeof *p + size);
    if (!p)
        return DC_OUTOFMEMORY;
    p->g = *g;
    p->size = size;
    p->flags = flags;
    memcpy(p->data, (flags & PRIV_IUNKNOWN) ? (const void *)&data : data, size);
    if (flags & PRIV_IUNKNOWN)
        IUnknown_AddRef((IUnknown *)data);
    p->next = *l;
    *l = p;
    return DC_OK;
}

HRESULT priv_get(struct priv **l, REFGUID g, void *data, DWORD *size)
{
    if (!g)
        return DC_INVALIDCALL;
    for (struct priv *p = *l; p; p = p->next)
        if (IsEqualGUID(&p->g, g)) {
            if (!size)
                return DC_INVALIDCALL;
            if (!data) {
                *size = p->size;
                return DC_OK;
            }
            if (*size < p->size) {
                *size = p->size;
                return DC_MOREDATA;
            }
            memcpy(data, p->data, p->size);
            if (p->flags & PRIV_IUNKNOWN)
                IUnknown_AddRef(*(IUnknown **)p->data);
            *size = p->size;
            return DC_OK;
        }
    return DC_NOTFOUND;
}

HRESULT priv_free(struct priv **l, REFGUID g)
{
    for (struct priv **pp = l; *pp; pp = &(*pp)->next)
        if (IsEqualGUID(&(*pp)->g, g)) {
            struct priv *p = *pp;
            *pp = p->next;
            if (p->flags & PRIV_IUNKNOWN)
                IUnknown_Release(*(IUnknown **)p->data);
            mem_free(p);
            return DC_OK;
        }
    return DC_NOTFOUND;
}

void priv_clear(struct priv **l)
{
    while (*l)
        priv_free(l, &(*l)->g);
}

