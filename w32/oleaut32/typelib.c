/* OLEAUT32.DLL for win98rw: type libraries. LoadTypeLib reads the MSFT
 * format (a .TLB file, or a TYPELIB resource of a DLL, EXE or .OCX read
 * from the file, not loaded as a module); the ITypeLib it hands out and
 * the ITypeInfos under it give the library's and each type's attributes
 * and documentation, which is what RegisterTypeLib needs to write the
 * TypeLib and Interface keys. Function and variable descriptions, type
 * binding and IDispatch through type information are not provided
 * (E_NOTIMPL). Specification: docs/cleanroom/typelib.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _OLEAUT32_
#include "../lib/mini.h"
#include <oleauto.h>

typedef int s32;

static HANDLE heap(void) { return GetProcessHeap(); }

/* --------------------------------------------------------- the file */

struct tinfo;

struct tlib {
    ITypeLib iface;
    LONG ref;
    u8 *data;
    u32 len;
    u32 ti_tab, guid_tab, guid_len, name_tab, name_len, str_tab, str_len;
    int ntypes;
    u32 *ti_off;                /* each type's entry in the type info table */
    struct tinfo **ti;          /* made on demand */
};

struct tinfo {
    ITypeInfo iface;
    LONG ref;
    struct tlib *lib;
    int index;
};

static int rd(const struct tlib *l, u32 off, s32 *v)
{
    if (off > l->len || l->len - off < 4)
        return 0;
    memcpy(v, l->data + off, 4);
    return 1;
}

static s32 rdi(const struct tlib *l, u32 off)
{
    s32 v = -1;
    rd(l, off, &v);
    return v;
}

/* a name from the name table: an 8-bit length at +8, the characters at +12 */
static BSTR name_at(const struct tlib *l, s32 off)
{
    if (off < 0 || (u32)off + 12 > l->name_len)
        return NULL;
    const u8 *p = l->data + l->name_tab + off;
    u32 n = p[8];
    if ((u32)off + 12 + n > l->name_len)
        return NULL;
    BSTR b = SysAllocStringLen(NULL, n);
    if (b)
        b[MultiByteToWideChar(CP_ACP, 0, (const char *)p + 12, (int)n, b, (int)n)] = 0;
    return b;
}

/* a string from the string table: a 16-bit length, the characters */
static BSTR string_at(const struct tlib *l, s32 off)
{
    if (off < 0 || (u32)off + 2 > l->str_len)
        return NULL;
    const u8 *p = l->data + l->str_tab + off;
    u32 n = (u32)p[0] | (u32)p[1] << 8;
    if ((u32)off + 2 + n > l->str_len)
        return NULL;
    BSTR b = SysAllocStringLen(NULL, n);
    if (b)
        b[MultiByteToWideChar(CP_ACP, 0, (const char *)p + 2, (int)n, b, (int)n)] = 0;
    return b;
}

static int guid_at(const struct tlib *l, s32 off, GUID *g)
{
    memset(g, 0, sizeof *g);
    if (off < 0 || (u32)off + 16 > l->guid_len)
        return 0;
    memcpy(g, l->data + l->guid_tab + off, 16);
    return 1;
}

#define TI(l, i, f) rdi(l, (l)->ti_tab + (l)->ti_off[i] + (f))

/* the header and the segment directory (docs/cleanroom/typelib.md 2) */
static int parse(struct tlib *l)
{
    s32 magic = rdi(l, 0), n = rdi(l, 0x20), varflags = rdi(l, 0x14);
    if (magic != 0x5446534D || n < 0 || n > 0x10000)
        return 0;
    u32 p = 0x54 + ((varflags & 0x100) ? 4 : 0);
    u32 seg = p + 4 * (u32)n;
    if (seg + 15 * 16 > l->len)
        return 0;
    struct { s32 off, len; } s[15];
    for (int i = 0; i < 15; i++) {
        s[i].off = rdi(l, seg + 16 * i);
        s[i].len = rdi(l, seg + 16 * i + 4);
        if (s[i].off < 0 || s[i].len < 0 || (u32)s[i].off > l->len || l->len - (u32)s[i].off < (u32)s[i].len)
            s[i].off = s[i].len = 0;
    }
    l->ti_tab = (u32)s[0].off;
    l->guid_tab = (u32)s[5].off, l->guid_len = (u32)s[5].len;
    l->name_tab = (u32)s[7].off, l->name_len = (u32)s[7].len;
    l->str_tab = (u32)s[8].off, l->str_len = (u32)s[8].len;
    l->ntypes = n;
    l->ti_off = HeapAlloc(heap(), 0, (u32)n * 4 + 4);
    l->ti = HeapAlloc(heap(), HEAP_ZERO_MEMORY, (u32)n * sizeof *l->ti + 4);
    if (!l->ti_off || !l->ti)
        return 0;
    for (s32 i = 0; i < n; i++) {
        s32 o = rdi(l, p + 4 * (u32)i);
        if (o < 0 || (u32)o + 0x64 > (u32)s[0].len)
            return 0;
        l->ti_off[i] = (u32)o;
    }
    return 1;
}

/* ------------------------------------------------------- ITypeInfo */

#define TINFO(p) ((struct tinfo *)(p))

static HRESULT WINAPI ti_qi(ITypeInfo *t, REFIID iid, void **out)
{
    static const GUID unk = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    static const GUID iti = { 0x00020401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    if (!memcmp(iid, &unk, 16) || !memcmp(iid, &iti, 16)) {
        *out = t;
        t->lpVtbl->AddRef(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI ti_addref(ITypeInfo *t) { return (ULONG)InterlockedIncrement(&TINFO(t)->ref); }

static ULONG WINAPI ti_release(ITypeInfo *t)
{
    struct tinfo *ti = TINFO(t);
    LONG r = InterlockedDecrement(&ti->ref);
    if (!r) {
        ti->lib->ti[ti->index] = NULL;
        ti->lib->iface.lpVtbl->Release(&ti->lib->iface);
        HeapFree(heap(), 0, ti);
    }
    return (ULONG)r;
}

static HRESULT WINAPI ti_typeattr(ITypeInfo *t, TYPEATTR **out)
{
    struct tinfo *ti = TINFO(t);
    struct tlib *l = ti->lib;
    int i = ti->index;
    if (!out)
        return E_INVALIDARG;
    TYPEATTR *a = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof *a);
    if (!a)
        return E_OUTOFMEMORY;
    guid_at(l, TI(l, i, 0x2C), &a->guid);
    a->lcid = (LCID)rdi(l, 0x0C);
    a->memidConstructor = a->memidDestructor = MEMBERID_NIL;
    s32 el = TI(l, i, 0x18), impl = TI(l, i, 0x4C), ver = TI(l, i, 0x38);
    a->cbSizeInstance = (ULONG)TI(l, i, 0x50);
    a->typekind = (TYPEKIND)(TI(l, i, 0) & 0xF);
    a->cFuncs = (WORD)el;
    a->cVars = (WORD)((u32)el >> 16);
    a->cImplTypes = (WORD)impl;
    a->cbSizeVft = (WORD)((u32)impl >> 16);
    a->cbAlignment = 4;
    a->wTypeFlags = (WORD)TI(l, i, 0x30);
    a->wMajorVerNum = (WORD)ver;
    a->wMinorVerNum = (WORD)((u32)ver >> 16);
    *out = a;
    return S_OK;
}

static void WINAPI ti_reltypeattr(ITypeInfo *t, TYPEATTR *a) { (void)t; HeapFree(heap(), 0, a); }

static HRESULT WINAPI tl_doc(ITypeLib *t, INT index, BSTR *name, BSTR *doc, DWORD *ctx, BSTR *file);

static HRESULT WINAPI ti_doc(ITypeInfo *t, MEMBERID id, BSTR *name, BSTR *doc, DWORD *ctx, BSTR *file)
{
    if (id != MEMBERID_NIL)
        return TYPE_E_ELEMENTNOTFOUND;
    return tl_doc(&TINFO(t)->lib->iface, TINFO(t)->index, name, doc, ctx, file);
}

static HRESULT WINAPI ti_lib(ITypeInfo *t, ITypeLib **lib, UINT *index)
{
    if (lib) {
        *lib = &TINFO(t)->lib->iface;
        (*lib)->lpVtbl->AddRef(*lib);
    }
    if (index)
        *index = (UINT)TINFO(t)->index;
    return S_OK;
}

/* what is not provided */
static HRESULT WINAPI ti_comp(ITypeInfo *t, ITypeComp **c) { *c = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_func(ITypeInfo *t, UINT i, FUNCDESC **f) { *f = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_var(ITypeInfo *t, UINT i, VARDESC **v) { *v = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_names(ITypeInfo *t, MEMBERID id, BSTR *n, UINT max, UINT *got) { *got = 0; return E_NOTIMPL; }
static HRESULT WINAPI ti_reftype(ITypeInfo *t, UINT i, HREFTYPE *r) { return E_NOTIMPL; }
static HRESULT WINAPI ti_implflags(ITypeInfo *t, UINT i, INT *f) { return E_NOTIMPL; }
static HRESULT WINAPI ti_ids(ITypeInfo *t, LPOLESTR *n, UINT c, MEMBERID *id) { return E_NOTIMPL; }
static HRESULT WINAPI ti_invoke(ITypeInfo *t, PVOID o, MEMBERID id, WORD f, DISPPARAMS *p, VARIANT *r, EXCEPINFO *e,
                                UINT *a)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI ti_dllentry(ITypeInfo *t, MEMBERID id, INVOKEKIND k, BSTR *d, BSTR *n, WORD *o) { return E_NOTIMPL; }
static HRESULT WINAPI ti_reftinfo(ITypeInfo *t, HREFTYPE r, ITypeInfo **o) { *o = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_addr(ITypeInfo *t, MEMBERID id, INVOKEKIND k, PVOID *p) { *p = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_create(ITypeInfo *t, IUnknown *o, REFIID iid, PVOID *p) { *p = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ti_mops(ITypeInfo *t, MEMBERID id, BSTR *m) { *m = NULL; return E_NOTIMPL; }
static void WINAPI ti_relfunc(ITypeInfo *t, FUNCDESC *f) { }
static void WINAPI ti_relvar(ITypeInfo *t, VARDESC *v) { }

static ITypeInfoVtbl ti_vtbl = {
    ti_qi, ti_addref, ti_release, ti_typeattr, ti_comp, ti_func, ti_var, ti_names, ti_reftype, ti_implflags,
    ti_ids, ti_invoke, ti_doc, ti_dllentry, ti_reftinfo, ti_addr, ti_create, ti_mops, ti_lib, ti_reltypeattr,
    ti_relfunc, ti_relvar,
};

/* -------------------------------------------------------- ITypeLib */

#define TLIB(p) ((struct tlib *)(p))

static HRESULT WINAPI tl_qi(ITypeLib *t, REFIID iid, void **out)
{
    static const GUID unk = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    static const GUID itl = { 0x00020402, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    if (!memcmp(iid, &unk, 16) || !memcmp(iid, &itl, 16)) {
        *out = t;
        t->lpVtbl->AddRef(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI tl_addref(ITypeLib *t) { return (ULONG)InterlockedIncrement(&TLIB(t)->ref); }

static void tl_free(struct tlib *l)
{
    HeapFree(heap(), 0, l->data);
    HeapFree(heap(), 0, l->ti_off);
    HeapFree(heap(), 0, l->ti);
    HeapFree(heap(), 0, l);
}

static ULONG WINAPI tl_release(ITypeLib *t)
{
    LONG r = InterlockedDecrement(&TLIB(t)->ref);
    if (!r)
        tl_free(TLIB(t));
    return (ULONG)r;
}

static UINT WINAPI tl_count(ITypeLib *t) { return (UINT)TLIB(t)->ntypes; }

static HRESULT WINAPI tl_typeinfo(ITypeLib *t, UINT index, ITypeInfo **out)
{
    struct tlib *l = TLIB(t);
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (index >= (UINT)l->ntypes)
        return TYPE_E_ELEMENTNOTFOUND;
    struct tinfo *ti = l->ti[index];
    if (ti) {
        ti->iface.lpVtbl->AddRef(&ti->iface);
    } else {
        ti = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof *ti);
        if (!ti)
            return E_OUTOFMEMORY;
        ti->iface.lpVtbl = &ti_vtbl;
        ti->ref = 1;
        ti->lib = l;
        ti->index = (int)index;
        l->ti[index] = ti;
        t->lpVtbl->AddRef(t);
    }
    *out = &ti->iface;
    return S_OK;
}

static HRESULT WINAPI tl_typekind(ITypeLib *t, UINT index, TYPEKIND *k)
{
    struct tlib *l = TLIB(t);
    if (!k)
        return E_INVALIDARG;
    if (index >= (UINT)l->ntypes)
        return TYPE_E_ELEMENTNOTFOUND;
    *k = (TYPEKIND)(TI(l, index, 0) & 0xF);
    return S_OK;
}

static HRESULT WINAPI tl_byguid(ITypeLib *t, REFGUID g, ITypeInfo **out)
{
    struct tlib *l = TLIB(t);
    for (int i = 0; i < l->ntypes; i++) {
        GUID x;
        if (guid_at(l, TI(l, i, 0x2C), &x) && !memcmp(&x, g, 16))
            return tl_typeinfo(t, (UINT)i, out);
    }
    if (out)
        *out = NULL;
    return TYPE_E_ELEMENTNOTFOUND;
}

static HRESULT WINAPI tl_libattr(ITypeLib *t, TLIBATTR **out)
{
    struct tlib *l = TLIB(t);
    if (!out)
        return E_INVALIDARG;
    TLIBATTR *a = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof *a);
    if (!a)
        return E_OUTOFMEMORY;
    guid_at(l, rdi(l, 0x08), &a->guid);
    a->lcid = (LCID)rdi(l, 0x0C);
    a->syskind = (SYSKIND)(rdi(l, 0x14) & 0xF);
    s32 v = rdi(l, 0x18);
    a->wMajorVerNum = (WORD)v;
    a->wMinorVerNum = (WORD)((u32)v >> 16);
    a->wLibFlags = (WORD)rdi(l, 0x1C);
    *out = a;
    return S_OK;
}

static void WINAPI tl_rellibattr(ITypeLib *t, TLIBATTR *a) { (void)t; HeapFree(heap(), 0, a); }

/* index -1: the library itself */
static HRESULT WINAPI tl_doc(ITypeLib *t, INT index, BSTR *name, BSTR *doc, DWORD *ctx, BSTR *file)
{
    struct tlib *l = TLIB(t);
    if (index < -1 || index >= l->ntypes)
        return TYPE_E_ELEMENTNOTFOUND;
    s32 n = index < 0 ? rdi(l, 0x38) : TI(l, index, 0x34);
    s32 d = index < 0 ? rdi(l, 0x24) : TI(l, index, 0x3C);
    s32 c = index < 0 ? rdi(l, 0x2C) : TI(l, index, 0x44);
    if (name)
        *name = name_at(l, n);
    if (doc)
        *doc = string_at(l, d);
    if (ctx)
        *ctx = (DWORD)c;
    if (file)
        *file = (rdi(l, 0x14) & 0x10) ? string_at(l, rdi(l, 0x3C)) : NULL;
    return S_OK;
}

static HRESULT WINAPI tl_comp(ITypeLib *t, ITypeComp **c) { *c = NULL; return E_NOTIMPL; }
static HRESULT WINAPI tl_isname(ITypeLib *t, LPOLESTR n, ULONG h, BOOL *f) { *f = FALSE; return E_NOTIMPL; }
static HRESULT WINAPI tl_findname(ITypeLib *t, LPOLESTR n, ULONG h, ITypeInfo **ti, MEMBERID *id, USHORT *c)
{
    *c = 0;
    return E_NOTIMPL;
}

static ITypeLibVtbl tl_vtbl = {
    tl_qi, tl_addref, tl_release, tl_count, tl_typeinfo, tl_typekind, tl_byguid, tl_libattr, tl_comp, tl_doc,
    tl_isname, tl_findname, tl_rellibattr,
};

/* ---------------------------------------------------------- loading */

static u8 *read_all(const char *path, u32 *len)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    u8 *p = n && n < 0x4000000 ? HeapAlloc(heap(), 0, n) : NULL;
    if (p && (!ReadFile(f, p, n, &got, NULL) || got != n)) {
        HeapFree(heap(), 0, p);
        p = NULL;
    }
    CloseHandle(f);
    *len = n;
    return p;
}

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 le16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }

/* the TYPELIB resource number idx of a PE file's bytes: its offset and
 * size in the file, 0 if there is none */
static int pe_typelib(const u8 *f, u32 len, u32 idx, u32 *off, u32 *size)
{
    if (len < 0x40 || f[0] != 'M' || f[1] != 'Z')
        return 0;
    u32 pe = le32(f + 0x3C);
    if (pe > len - 0xF8 || memcmp(f + pe, "PE\0\0", 4))
        return 0;
    u32 nsec = le16(f + pe + 6), opt = le16(f + pe + 20), oh = pe + 24;
    if (oh + opt > len || opt < 0x78)
        return 0;
    u32 rva = le32(f + oh + 0x70), rlen = le32(f + oh + 0x74);
    if (!rva || !rlen)
        return 0;
    /* RVA -> file offset through the section table */
    u32 sec = oh + opt, rbase = 0, rfile = 0;
    for (u32 i = 0; i < nsec && sec + 40 * i + 40 <= len; i++) {
        const u8 *s = f + sec + 40 * i;
        u32 va = le32(s + 12), vs = le32(s + 8), raw = le32(s + 20), rs = le32(s + 16);
        if (vs < rs)
            vs = rs;
        if (rva >= va && rva < va + vs) {
            rbase = va;
            rfile = raw;
            break;
        }
    }
    if (!rfile)
        return 0;
#define AT(r) (rfile + ((r) - rbase))
    u32 root = AT(rva);
    if (root + 16 > len)
        return 0;
    /* level 1: the type, by name "TYPELIB" */
    u32 nn = le16(f + root + 12), ni = le16(f + root + 14), dir2 = 0;
    for (u32 i = 0; i < nn + ni && root + 16 + 8 * i + 8 <= len; i++) {
        const u8 *e = f + root + 16 + 8 * i;
        u32 name = le32(e), sub = le32(e + 4);
        if (!(name & 0x80000000) || !(sub & 0x80000000))
            continue;
        u32 s = root + (name & 0x7FFFFFFF);
        if (s + 2 + 14 > len || le16(f + s) != 7)
            continue;
        static const char tl[] = "TYPELIB";
        int ok = 1;
        for (int k = 0; k < 7; k++)
            ok &= (le16(f + s + 2 + 2 * k) | 0x20) == (u32)(tl[k] | 0x20);
        if (ok) {
            dir2 = root + (sub & 0x7FFFFFFF);
            break;
        }
    }
    if (!dir2 || dir2 + 16 > len)
        return 0;
    /* level 2: the number; level 3: the first language */
    nn = le16(f + dir2 + 12), ni = le16(f + dir2 + 14);
    for (u32 i = 0; i < nn + ni && dir2 + 16 + 8 * i + 8 <= len; i++) {
        const u8 *e = f + dir2 + 16 + 8 * i;
        u32 id = le32(e), sub = le32(e + 4);
        if ((id & 0x80000000) || id != idx || !(sub & 0x80000000))
            continue;
        u32 d3 = root + (sub & 0x7FFFFFFF);
        if (d3 + 24 > len || le16(f + d3 + 12) + le16(f + d3 + 14) == 0)
            return 0;
        u32 leaf = le32(f + d3 + 20);
        if (leaf & 0x80000000)
            return 0;
        u32 de = root + leaf;
        if (de + 8 > len)
            return 0;
        *off = AT(le32(f + de));
        *size = le32(f + de + 4);
        return *off < len && *size <= len - *off;
    }
    return 0;
#undef AT
}

static int wtoa(LPCOLESTR w, char *a, int n)
{
    int r = WideCharToMultiByte(CP_ACP, 0, w, -1, a, n, NULL, NULL);
    if (r <= 0)
        a[0] = 0;
    return r > 0;
}

static HRESULT load(LPCOLESTR file, ITypeLib **out, char *full, int fullcap)
{
    char path[MAX_PATH], found[MAX_PATH];
    u32 idx = 1;
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (!file || !wtoa(file, path, sizeof path))
        return E_INVALIDARG;
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        /* "file\n": resource number n */
        char *b = path + strlen(path);
        while (b > path && b[-1] >= '0' && b[-1] <= '9')
            b--;
        if (b > path + 1 && b[-1] == '\\' && *b) {
            u32 v = 0;
            for (char *q = b; *q; q++)
                v = v * 10 + (u32)(*q - '0');
            idx = v;
            b[-1] = 0;
        }
    }
    char *fp;
    if (!SearchPathA(NULL, path, NULL, sizeof found, found, &fp)) {
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            return TYPE_E_CANTLOADLIBRARY;
        strncpy_(found, path, sizeof found);
    }
    if (full)
        strncpy_(full, found, (unsigned)fullcap);
    u32 len = 0, off = 0, size = 0;
    u8 *f = read_all(found, &len);
    if (!f)
        return TYPE_E_CANTLOADLIBRARY;
    if (len >= 4 && !memcmp(f, "MSFT", 4)) {
        off = 0;
        size = len;
    } else if (!pe_typelib(f, len, idx, &off, &size)) {
        HeapFree(heap(), 0, f);
        return TYPE_E_CANTLOADLIBRARY;
    }
    if (size >= 4 && !memcmp(f + off, "SLTG", 4)) {
        dbgout("oleaut32: %s: SLTG type libraries are not supported\n", found);
        HeapFree(heap(), 0, f);
        return TYPE_E_UNSUPFORMAT;
    }
    struct tlib *l = HeapAlloc(heap(), HEAP_ZERO_MEMORY, sizeof *l);
    u8 *d = l ? HeapAlloc(heap(), 0, size + 4) : NULL;
    if (d)
        memcpy(d, f + off, size);
    HeapFree(heap(), 0, f);
    if (!l || !d) {
        HeapFree(heap(), 0, l);
        HeapFree(heap(), 0, d);
        return E_OUTOFMEMORY;
    }
    l->iface.lpVtbl = &tl_vtbl;
    l->ref = 1;
    l->data = d;
    l->len = size;
    if (!parse(l)) {
        tl_free(l);
        return TYPE_E_UNSUPFORMAT;
    }
    *out = &l->iface;
    return S_OK;
}

EXPORT HRESULT WINAPI LoadTypeLibEx(LPCOLESTR file, REGKIND kind, ITypeLib **out);

EXPORT HRESULT WINAPI LoadTypeLib(LPCOLESTR file, ITypeLib **out) { return LoadTypeLibEx(file, REGKIND_DEFAULT, out); }

/* ------------------------------------------------------- registry */

static void guid_str(const GUID *g, char *s)
{
    snprintf_(s, 39, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2,
              g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
              g->Data4[7]);
}

static LONG set_sz(HKEY root, const char *sub, const char *name, const char *v)
{
    HKEY k;
    LONG r = RegCreateKeyExA(root, sub, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL);
    if (r)
        return r;
    r = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, strlen(v) + 1);
    RegCloseKey(k);
    return r;
}

static void set_w(HKEY root, const char *sub, const char *name, LPCOLESTR w)
{
    char a[MAX_PATH * 2];
    if (w && wtoa(w, a, sizeof a))
        set_sz(root, sub, name, a);
}

/* Windows 9x's RegDeleteKey takes the subkeys too; ours may not */
static void delete_tree(HKEY root, const char *sub)
{
    HKEY k;
    if (!RegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k)) {
        char n[MAX_PATH];
        while (!RegEnumKeyA(k, 0, n, sizeof n))
            delete_tree(k, n);
        RegCloseKey(k);
    }
    RegDeleteKeyA(root, sub);
}

static const char ps_dispatch[] = "{00020420-0000-0000-C000-000000000046}";
static const char ps_oainterface[] = "{00020424-0000-0000-C000-000000000046}";

/* the interfaces of the library that are registered: dispinterfaces
 * (dual ones too) and [oleautomation] interfaces */
static int registered_kind(const TYPEATTR *a)
{
    return a->typekind == TKIND_DISPATCH ||
           (a->typekind == TKIND_INTERFACE && (a->wTypeFlags & TYPEFLAG_FOLEAUTOMATION));
}

EXPORT HRESULT WINAPI RegisterTypeLib(ITypeLib *t, LPCOLESTR path, LPCOLESTR helpdir)
{
    TLIBATTR *la;
    if (!t || !path)
        return E_INVALIDARG;
    if (FAILED(t->lpVtbl->GetLibAttr(t, &la)))
        return E_FAIL;
    char g[40], key[128], sub[160], v[MAX_PATH * 2];
    guid_str(&la->guid, g);
    snprintf_(key, sizeof key, "TypeLib\\%s\\%x.%x", g, la->wMajorVerNum, la->wMinorVerNum);
    HRESULT hr = S_OK;
    BSTR name = NULL, doc = NULL;
    t->lpVtbl->GetDocumentation(t, -1, &name, &doc, NULL, NULL);
    if (doc || name)
        set_w(HKEY_CLASSES_ROOT, key, NULL, doc ? doc : name);
    SysFreeString(name);
    SysFreeString(doc);
    snprintf_(sub, sizeof sub, "%s\\%lx\\%s", key, (unsigned long)la->lcid,
              la->syskind == SYS_WIN16 ? "win16" : "win32");
    if (!wtoa(path, v, sizeof v) || set_sz(HKEY_CLASSES_ROOT, sub, NULL, v))
        hr = E_FAIL;
    snprintf_(sub, sizeof sub, "%s\\FLAGS", key);
    char num[16];
    snprintf_(num, sizeof num, "%u", la->wLibFlags);
    if (set_sz(HKEY_CLASSES_ROOT, sub, NULL, num))
        hr = E_FAIL;
    /* HELPDIR: as given, else (a new key) the library's directory */
    snprintf_(sub, sizeof sub, "%s\\HELPDIR", key);
    HKEY hk;
    DWORD disp = 0;
    if (!RegCreateKeyExA(HKEY_CLASSES_ROOT, sub, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &hk, &disp)) {
        char hd[MAX_PATH * 2];
        int have = 0;
        if (helpdir)
            have = wtoa(helpdir, hd, sizeof hd);
        else if (disp == REG_CREATED_NEW_KEY) {
            strncpy_(hd, v, sizeof hd);
            char *b = hd + strlen(hd);
            while (b > hd && b[-1] >= '0' && b[-1] <= '9')
                b--;
            if (b > hd && b[-1] == '\\' && *b && GetFileAttributesA(hd) == INVALID_FILE_ATTRIBUTES)
                b[-1] = 0;                          /* "file\n" */
            b = hd + strlen(hd);
            while (b > hd && b[-1] != '\\')
                b--;
            if (b > hd)
                b[-1] = 0;
            have = 1;
        }
        if (have)
            RegSetValueExA(hk, NULL, 0, REG_SZ, (const BYTE *)hd, strlen(hd) + 1);
        RegCloseKey(hk);
    } else
        hr = E_FAIL;

    UINT n = t->lpVtbl->GetTypeInfoCount(t);
    for (UINT i = 0; i < n; i++) {
        ITypeInfo *ti;
        TYPEATTR *a;
        if (FAILED(t->lpVtbl->GetTypeInfo(t, i, &ti)))
            continue;
        if (SUCCEEDED(ti->lpVtbl->GetTypeAttr(ti, &a))) {
            if (registered_kind(a)) {
                char ig[40], ik[64];
                guid_str(&a->guid, ig);
                snprintf_(ik, sizeof ik, "Interface\\%s", ig);
                BSTR in = NULL;
                t->lpVtbl->GetDocumentation(t, (INT)i, &in, NULL, NULL, NULL);
                if (in)
                    set_w(HKEY_CLASSES_ROOT, ik, NULL, in);
                SysFreeString(in);
                const char *ps = a->typekind == TKIND_INTERFACE || (a->wTypeFlags & TYPEFLAG_FDUAL) ? ps_oainterface
                                                                                                  : ps_dispatch;
                snprintf_(sub, sizeof sub, "%s\\ProxyStubClsid", ik);
                set_sz(HKEY_CLASSES_ROOT, sub, NULL, ps);
                snprintf_(sub, sizeof sub, "%s\\ProxyStubClsid32", ik);
                set_sz(HKEY_CLASSES_ROOT, sub, NULL, ps);
                snprintf_(sub, sizeof sub, "%s\\TypeLib", ik);
                set_sz(HKEY_CLASSES_ROOT, sub, NULL, g);
                snprintf_(num, sizeof num, "%x.%x", la->wMajorVerNum, la->wMinorVerNum);
                set_sz(HKEY_CLASSES_ROOT, sub, "Version", num);
            }
            ti->lpVtbl->ReleaseTypeAttr(ti, a);
        }
        ti->lpVtbl->Release(ti);
    }
    t->lpVtbl->ReleaseTLibAttr(t, la);
    return hr;
}

EXPORT HRESULT WINAPI LoadTypeLibEx(LPCOLESTR file, REGKIND kind, ITypeLib **out)
{
    char full[MAX_PATH];
    HRESULT hr = load(file, out, full, sizeof full);
    if (FAILED(hr))
        return hr;
    /* REGKIND_DEFAULT registers a library not given with a full path */
    int fullpath = file[0] && (file[1] == ':' || (file[0] == '\\' && file[1] == '\\'));
    if (kind == REGKIND_REGISTER || (kind == REGKIND_DEFAULT && !fullpath)) {
        WCHAR w[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, full, -1, w, MAX_PATH);
        RegisterTypeLib(*out, w, NULL);
    }
    return S_OK;
}

/* the registered version of a library: the same major version and the
 * highest minor version not below the one asked for */
static int find_version(const char *g, WORD maj, WORD min, char *key, int cap)
{
    char base[64], n[64];
    HKEY k;
    snprintf_(base, sizeof base, "TypeLib\\%s", g);
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, base, 0, KEY_READ, &k))
        return 0;
    int best = -1;
    for (DWORD i = 0; !RegEnumKeyA(k, i, n, sizeof n); i++) {
        u32 a = 0, b = 0;
        char *p = n;
        for (; *p && *p != '.'; p++)
            a = a * 16 + (u32)(*p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10);
        if (*p != '.')
            continue;
        for (p++; *p; p++)
            b = b * 16 + (u32)(*p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10);
        if (a == maj && b >= min && (int)b > best)
            best = (int)b;
    }
    RegCloseKey(k);
    if (best < 0)
        return 0;
    snprintf_(key, (unsigned)cap, "%s\\%x.%x", base, maj, best);
    return 1;
}

EXPORT HRESULT WINAPI QueryPathOfRegTypeLib(REFGUID guid, WORD maj, WORD min, LCID lcid, BSTR *path)
{
    char g[40], key[128], sub[160], v[MAX_PATH];
    if (!guid || !path)
        return E_INVALIDARG;
    *path = NULL;
    guid_str(guid, g);
    if (!find_version(g, maj, min, key, sizeof key))
        return TYPE_E_LIBNOTREGISTERED;
    LCID try[3] = { lcid, lcid & 0x3FF, 0 };
    for (int i = 0; i < 3; i++) {
        LONG n = sizeof v;
        snprintf_(sub, sizeof sub, "%s\\%lx\\win32", key, (unsigned long)try[i]);
        if (!RegQueryValueA(HKEY_CLASSES_ROOT, sub, v, &n)) {
            WCHAR w[MAX_PATH];
            MultiByteToWideChar(CP_ACP, 0, v, -1, w, MAX_PATH);
            *path = SysAllocString(w);
            return *path ? S_OK : E_OUTOFMEMORY;
        }
    }
    return TYPE_E_LIBNOTREGISTERED;
}

EXPORT HRESULT WINAPI LoadRegTypeLib(REFGUID g, WORD maj, WORD min, LCID lcid, ITypeLib **out)
{
    BSTR p;
    if (out)
        *out = NULL;
    HRESULT hr = QueryPathOfRegTypeLib(g, maj, min, lcid, &p);
    if (FAILED(hr))
        return hr;
    hr = LoadTypeLibEx(p, REGKIND_NONE, out);
    SysFreeString(p);
    return hr;
}

/* the interfaces that point at this library, then its version key, then
 * the library key once no version is left */
EXPORT HRESULT WINAPI UnRegisterTypeLib(REFGUID guid, WORD maj, WORD min, LCID lcid, SYSKIND sys)
{
    char g[40], key[128], base[64];
    if (!guid)
        return E_INVALIDARG;
    guid_str(guid, g);
    snprintf_(key, sizeof key, "TypeLib\\%s\\%x.%x", g, maj, min);
    HKEY k;
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k))
        return TYPE_E_REGISTRYACCESS;
    RegCloseKey(k);
    ITypeLib *t;
    if (SUCCEEDED(LoadRegTypeLib(guid, maj, min, lcid, &t))) {
        UINT n = t->lpVtbl->GetTypeInfoCount(t);
        for (UINT i = 0; i < n; i++) {
            ITypeInfo *ti;
            TYPEATTR *a;
            if (FAILED(t->lpVtbl->GetTypeInfo(t, i, &ti)))
                continue;
            if (SUCCEEDED(ti->lpVtbl->GetTypeAttr(ti, &a))) {
                if (registered_kind(a)) {
                    char ig[40], ik[160], lib[64];
                    LONG ln = sizeof lib;
                    guid_str(&a->guid, ig);
                    snprintf_(ik, sizeof ik, "Interface\\%s\\TypeLib", ig);
                    if (!RegQueryValueA(HKEY_CLASSES_ROOT, ik, lib, &ln) && !stricmp_(lib, g)) {
                        snprintf_(ik, sizeof ik, "Interface\\%s", ig);
                        delete_tree(HKEY_CLASSES_ROOT, ik);
                    }
                }
                ti->lpVtbl->ReleaseTypeAttr(ti, a);
            }
            ti->lpVtbl->Release(ti);
        }
        t->lpVtbl->Release(t);
    }
    delete_tree(HKEY_CLASSES_ROOT, key);
    snprintf_(base, sizeof base, "TypeLib\\%s", g);
    char n[64];
    if (!RegOpenKeyExA(HKEY_CLASSES_ROOT, base, 0, KEY_READ, &k)) {
        int empty = RegEnumKeyA(k, 0, n, sizeof n) != ERROR_SUCCESS;
        RegCloseKey(k);
        if (empty)
            RegDeleteKeyA(HKEY_CLASSES_ROOT, base);
    }
    return S_OK;
}
