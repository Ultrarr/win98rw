/* D3D9.DLL: vertex declarations, vertex shaders, state blocks, queries.
 * Declarations and shaders wrap the core's dc_decl and dc_vs. The device
 * state holds the core objects, not the COM ones, so a declaration the
 * program released but the device still uses lives on as a core object;
 * GetVertexDeclaration hands its COM object out again. The core frees the
 * COM object with the core one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d9i.h"

static HRESULT get_device(struct dev9 *d, IDirect3DDevice9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &d->iface;
    IDirect3DDevice9_AddRef(*out);
    return D3D_OK;
}

/* ------------------------------------------------------- declarations */

#define DECL(i) ((struct decl9 *)(i))

static HRESULT WINAPI dl_QueryInterface(IDirect3DVertexDeclaration9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DVertexDeclaration9)) {
        *out = This;
        IDirect3DVertexDeclaration9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dl_AddRef(IDirect3DVertexDeclaration9 *This)
{
    struct decl9 *x = DECL(This);
    LONG r = InterlockedIncrement(&x->ref);
    if (r == 1) {
        x->d->ref++;
        IDirect3DDevice9_AddRef(&x->dev->iface);
    }
    return (ULONG)r;
}

static ULONG WINAPI dl_Release(IDirect3DVertexDeclaration9 *This)
{
    struct decl9 *x = DECL(This);
    if (x->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&x->ref);
    if (!r) {
        struct dev9 *d = x->dev;
        dc_decl_unref(x->d);            /* may free x */
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI dl_GetDevice(IDirect3DVertexDeclaration9 *This, IDirect3DDevice9 **out)
{
    return get_device(DECL(This)->dev, out);
}

static HRESULT WINAPI dl_GetDeclaration(IDirect3DVertexDeclaration9 *This, D3DVERTEXELEMENT9 *e, UINT *n)
{
    struct decl9 *x = DECL(This);
    if (!n)
        return D3DERR_INVALIDCALL;
    if (e)
        memcpy(e, x->e, sizeof *e * (x->n + 1));
    *n = x->n + 1;
    return D3D_OK;
}

static const IDirect3DVertexDeclaration9Vtbl decl9_vt = {
    dl_QueryInterface, dl_AddRef, dl_Release, dl_GetDevice, dl_GetDeclaration,
};

HRESULT decl9_create(struct dev9 *d, const D3DVERTEXELEMENT9 *e, IDirect3DVertexDeclaration9 **out)
{
    if (!e || !out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    struct decl9 *x = mem_alloc(sizeof *x);
    struct dc_decl *dl = mem_alloc(sizeof *dl);
    if (!x || !dl) {
        mem_free(x);
        mem_free(dl);
        return E_OUTOFMEMORY;
    }
    UINT n = 0;
    for (; e[n].Stream != 0xFF; n++) {
        const D3DVERTEXELEMENT9 *v = &e[n];
        if (n >= DECL_MAX || v->Stream >= DC_STREAMS || v->Type >= DT_UNUSED || v->Method != D3DDECLMETHOD_DEFAULT ||
            v->Usage > D3DDECLUSAGE_SAMPLE || v->UsageIndex > 15 || (v->Offset & 3))
            goto bad;
        for (UINT k = 0; k < n; k++)
            if (e[k].Usage == v->Usage && e[k].UsageIndex == v->UsageIndex)
                goto bad;
        struct dc_elem *o = &dl->e[n];
        o->stream = (BYTE)v->Stream;
        o->type = (BYTE)v->Type;
        o->method = (BYTE)v->Method;
        o->usage = (BYTE)v->Usage;
        o->index = (BYTE)v->UsageIndex;
        o->reg = 0xFF;
        o->offset = v->Offset;
    }
    dl->n = (int)n;
    dl->ref = 1;
    decl_finish(dl);
    dl->obj = x;
    x->iface.lpVtbl = (IDirect3DVertexDeclaration9Vtbl *)&decl9_vt;
    x->ref = 1;
    x->dev = d;
    x->d = dl;
    x->n = n;
    memcpy(x->e, e, sizeof *e * (n + 1));
    IDirect3DDevice9_AddRef(&d->iface);
    *out = &x->iface;
    return D3D_OK;
bad:
    mem_free(x);
    mem_free(dl);
    return E_FAIL;
}

IDirect3DVertexDeclaration9 *decl9_of(struct dc_decl *x)
{
    if (!x || !x->obj)
        return NULL;
    IDirect3DVertexDeclaration9 *i = &((struct decl9 *)x->obj)->iface;
    IDirect3DVertexDeclaration9_AddRef(i);
    return i;
}

struct dc_decl *decl9_core(IDirect3DVertexDeclaration9 *i) { return i ? DECL(i)->d : NULL; }

/* ------------------------------------------------------ vertex shaders */

#define VSH(i) ((struct vsh9 *)(i))

static HRESULT WINAPI vs_QueryInterface(IDirect3DVertexShader9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DVertexShader9)) {
        *out = This;
        IDirect3DVertexShader9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI vs_AddRef(IDirect3DVertexShader9 *This)
{
    struct vsh9 *x = VSH(This);
    LONG r = InterlockedIncrement(&x->ref);
    if (r == 1) {
        x->vs->ref++;
        IDirect3DDevice9_AddRef(&x->dev->iface);
    }
    return (ULONG)r;
}

static ULONG WINAPI vs_Release(IDirect3DVertexShader9 *This)
{
    struct vsh9 *x = VSH(This);
    if (x->ref <= 0)
        return 0;
    LONG r = InterlockedDecrement(&x->ref);
    if (!r) {
        struct dev9 *d = x->dev;
        dc_vs_unref(x->vs);             /* may free x */
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI vs_GetDevice(IDirect3DVertexShader9 *This, IDirect3DDevice9 **out)
{
    return get_device(VSH(This)->dev, out);
}

static HRESULT WINAPI vs_GetFunction(IDirect3DVertexShader9 *This, void *data, UINT *n)
{
    struct dc_vs *v = VSH(This)->vs;
    if (!n)
        return D3DERR_INVALIDCALL;
    UINT size = v->code_len * 4;
    if (!data) {
        *n = size;
        return D3D_OK;
    }
    if (*n < size)
        return D3DERR_INVALIDCALL;
    memcpy(data, v->code, size);
    *n = size;
    return D3D_OK;
}

static const IDirect3DVertexShader9Vtbl vsh9_vt = {
    vs_QueryInterface, vs_AddRef, vs_Release, vs_GetDevice, vs_GetFunction,
};

HRESULT vsh9_create(struct dev9 *d, const DWORD *code, IDirect3DVertexShader9 **out)
{
    if (!code || !out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    struct vsh9 *x = mem_alloc(sizeof *x);
    struct dc_vs *vs = mem_alloc(sizeof *vs);
    const char *err = NULL;
    if (!x || !vs || vs_create(vs, code, 0xFFFE0201, &err)) {
        DCTRACE("CreateVertexShader: %s\n", err ? err : "out of memory");
        mem_free(x);
        mem_free(vs);
        return D3DERR_INVALIDCALL;
    }
    vs->ref = 1;
    vs->obj = x;
    x->iface.lpVtbl = (IDirect3DVertexShader9Vtbl *)&vsh9_vt;
    x->ref = 1;
    x->dev = d;
    x->vs = vs;
    IDirect3DDevice9_AddRef(&d->iface);
    *out = &x->iface;
    return D3D_OK;
}

IDirect3DVertexShader9 *vsh9_of(struct dc_vs *x)
{
    if (!x || !x->obj)
        return NULL;
    IDirect3DVertexShader9 *i = &((struct vsh9 *)x->obj)->iface;
    IDirect3DVertexShader9_AddRef(i);
    return i;
}

struct dc_vs *vsh9_core(IDirect3DVertexShader9 *i) { return i ? VSH(i)->vs : NULL; }

/* --------------------------------------------------------- state blocks */

#define SB(i) ((struct sb9 *)(i))

static HRESULT WINAPI sb_QueryInterface(IDirect3DStateBlock9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DStateBlock9)) {
        *out = This;
        IDirect3DStateBlock9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI sb_AddRef(IDirect3DStateBlock9 *This) { return (ULONG)InterlockedIncrement(&SB(This)->ref); }

static ULONG WINAPI sb_Release(IDirect3DStateBlock9 *This)
{
    struct sb9 *s = SB(This);
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        struct dev9 *d = s->dev;
        dc_block_free(&d->dc, s->b);
        mem_free(s);
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI sb_GetDevice(IDirect3DStateBlock9 *This, IDirect3DDevice9 **out)
{
    return get_device(SB(This)->dev, out);
}

static HRESULT WINAPI sb_Capture(IDirect3DStateBlock9 *This)
{
    struct sb9 *s = SB(This);
    if (s->dev->dc.recording)
        return D3DERR_INVALIDCALL;
    dc_block_capture(&s->dev->dc, s->b);
    return D3D_OK;
}

static HRESULT WINAPI sb_Apply(IDirect3DStateBlock9 *This)
{
    struct sb9 *s = SB(This);
    if (s->dev->dc.recording)
        return D3DERR_INVALIDCALL;
    dc_block_apply(&s->dev->dc, s->b);
    return D3D_OK;
}

static const IDirect3DStateBlock9Vtbl sb9_vt = {
    sb_QueryInterface, sb_AddRef, sb_Release, sb_GetDevice, sb_Capture, sb_Apply,
};

HRESULT sb9_create(struct dev9 *d, struct dc_block *b, IDirect3DStateBlock9 **out)
{
    struct sb9 *s = mem_alloc(sizeof *s);
    if (!s) {
        dc_block_free(&d->dc, b);
        return E_OUTOFMEMORY;
    }
    s->iface.lpVtbl = (IDirect3DStateBlock9Vtbl *)&sb9_vt;
    s->ref = 1;
    s->dev = d;
    s->b = b;
    IDirect3DDevice9_AddRef(&d->iface);
    *out = &s->iface;
    return D3D_OK;
}

/* ------------------------------------------------------------- queries */

/* Drawing is done when the call returns, so an event has always passed.
 * Occlusion and the other counters are not there (CreateQuery says so). */

#define QRY(i) ((struct query9 *)(i))

static HRESULT WINAPI q_QueryInterface(IDirect3DQuery9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DQuery9)) {
        *out = This;
        IDirect3DQuery9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI q_AddRef(IDirect3DQuery9 *This) { return (ULONG)InterlockedIncrement(&QRY(This)->ref); }

static ULONG WINAPI q_Release(IDirect3DQuery9 *This)
{
    struct query9 *q = QRY(This);
    LONG r = InterlockedDecrement(&q->ref);
    if (!r) {
        struct dev9 *d = q->dev;
        mem_free(q);
        IDirect3DDevice9_Release(&d->iface);
    }
    return (ULONG)r;
}

static HRESULT WINAPI q_GetDevice(IDirect3DQuery9 *This, IDirect3DDevice9 **out) { return get_device(QRY(This)->dev, out); }
static D3DQUERYTYPE WINAPI q_GetType(IDirect3DQuery9 *This) { return QRY(This)->type; }
static DWORD WINAPI q_GetDataSize(IDirect3DQuery9 *This) { return sizeof(BOOL); }

static HRESULT WINAPI q_Issue(IDirect3DQuery9 *This, DWORD flags)
{
    if (flags != D3DISSUE_END)
        return D3DERR_INVALIDCALL;      /* an event has only an end */
    QRY(This)->issued = 1;
    return D3D_OK;
}

static HRESULT WINAPI q_GetData(IDirect3DQuery9 *This, void *data, DWORD size, DWORD flags)
{
    if (data && size) {
        if (size < sizeof(BOOL))
            return D3DERR_INVALIDCALL;
        *(BOOL *)data = TRUE;
    }
    return S_OK;
}

static const IDirect3DQuery9Vtbl query9_vt = {
    q_QueryInterface, q_AddRef, q_Release, q_GetDevice, q_GetType, q_GetDataSize, q_Issue, q_GetData,
};

HRESULT query9_create(struct dev9 *d, D3DQUERYTYPE t, IDirect3DQuery9 **out)
{
    if (t != D3DQUERYTYPE_EVENT)
        return D3DERR_NOTAVAILABLE;
    if (!out)
        return D3D_OK;                  /* only asking whether the type is there */
    struct query9 *q = mem_alloc(sizeof *q);
    if (!q)
        return E_OUTOFMEMORY;
    q->iface.lpVtbl = (IDirect3DQuery9Vtbl *)&query9_vt;
    q->ref = 1;
    q->dev = d;
    q->type = t;
    IDirect3DDevice9_AddRef(&d->iface);
    *out = &q->iface;
    return D3D_OK;
}
