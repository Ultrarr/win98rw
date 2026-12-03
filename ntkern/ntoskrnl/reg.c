/* SPDX-License-Identifier: GPL-2.0-or-later
 * The registry for WDM drivers (docs/WDM.md): the Zw*Key calls and
 * RtlQueryRegistryValues over the kernel's registry (common/reg.c, the
 * one Windows 98 programs and VxDs see). \Registry\Machine is
 * HKEY_LOCAL_MACHINE and \Registry\User HKEY_USERS. The kernel keeps
 * names and strings in the ANSI code page; the NT calls take UTF-16, so
 * names and REG_SZ/REG_EXPAND_SZ/REG_MULTI_SZ data are converted on the
 * way (Latin-1: what drivers store is ASCII). Written from the Windows
 * DDK documentation of these functions. */
#include "ntk.h"

/* the kernel's tree (common/reg.h) */

struct key_obj { struct k_rkey *k; };


void reg_name_a(const UNICODE_STRING *u, char *out, ULONG cap)
{
    ULONG n = u ? u->Length / 2 : 0, i = 0;
    for (; i < n && i + 1 < cap; i++) {
        WCHAR c = u->Buffer[i];
        out[i] = c < 256 ? (char)c : '?';
    }
    out[i] = 0;
}

void ntk_a2w(const char *a, WCHAR *w, ULONG cap)
{
    ULONG i = 0;
    for (; a[i] && i + 1 < cap; i++)
        w[i] = (unsigned char)a[i];
    w[i] = 0;
}

static ULONG alen(const char *s) { ULONG n = 0; while (s[n]) n++; return n; }

static int prefix(const char *s, const char *p, const char **rest)
{
    while (*p) {
        char a = *s >= 'a' && *s <= 'z' ? *s - 32 : *s, b = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
        if (a != b)
            return 0;
        s++, p++;
    }
    if (*s && *s != '\\')
        return 0;
    *rest = *s ? s + 1 : s;
    return 1;
}

static void *open_a(void *root, const char *path, int create)
{
    return kapi->reg_open(root, path, create);
}

/* an absolute NT path (\Registry\Machine\...) */
void *reg_from_path(const UNICODE_STRING *path, int create)
{
    char a[260];
    const char *rest;
    reg_name_a(path, a, sizeof a);
    if (prefix(a, "\\REGISTRY\\MACHINE", &rest))
        return open_a(kapi->reg_predef(HKLM), rest, create);
    if (prefix(a, "\\REGISTRY\\USER", &rest))
        return open_a(kapi->reg_predef(HKU), rest, create);
    return NULL;
}

static void release_key(void *o) { (void)o; }

HANDLE reg_handle(void *rkey)
{
    struct key_obj *o = ob_create(OBT_KEY, sizeof *o, release_key);
    if (!o)
        return NULL;
    o->k = rkey;
    HANDLE h = ob_handle(o, OBT_KEY);
    ObfDereferenceObject(o);
    return h;
}

void *reg_hkey(HANDLE h)
{
    struct key_obj *o = ob_from_handle(h, OBT_KEY);
    if (!o)
        return NULL;
    void *k = o->k;
    ObfDereferenceObject(o);
    return k;
}

static void *key_of_attr(POBJECT_ATTRIBUTES attr, int create)
{
    if (!attr)
        return NULL;
    if (attr->RootDirectory) {
        void *root = reg_hkey(attr->RootDirectory);
        if (!root)
            return NULL;
        char a[260];
        reg_name_a(attr->ObjectName, a, sizeof a);
        return open_a(root, a, create);
    }
    return reg_from_path(attr->ObjectName, create);
}

NTSTATUS NTAPI ZwOpenKey(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES attr)
{
    (void)a;
    void *k = key_of_attr(attr, 0);
    if (NTK_TRACE) {
        char n[200];
        reg_name_a(attr ? attr->ObjectName : NULL, n, sizeof n);
        ntk_log("ntoskrnl: ZwOpenKey %s: %s\n", n, k ? "found" : "not found");
    }
    if (!k)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *h = reg_handle(k);
    return *h ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI ZwOpenKeyEx(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES attr, ULONG opt)
{
    (void)opt;
    return ZwOpenKey(h, a, attr);
}

NTSTATUS NTAPI ZwCreateKey(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES attr, ULONG title, PUNICODE_STRING cls,
                           ULONG opt, PULONG disp)
{
    (void)a; (void)title; (void)cls; (void)opt;
    void *k = key_of_attr(attr, 0);
    if (disp)
        *disp = k ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
    if (!k)
        k = key_of_attr(attr, 1);
    if (!k)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *h = reg_handle(k);
    return *h ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI ZwDeleteKey(HANDLE h)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    return kapi->reg_delete_key(k) == 0 ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

NTSTATUS NTAPI ZwFlushKey(HANDLE h) { (void)h; return STATUS_SUCCESS; }

/* data of a value as the NT calls give it: strings in UTF-16 */
static ULONG data_len(const struct k_rval *v)
{
    if (v->type == REG_SZ || v->type == REG_EXPAND_SZ || v->type == REG_MULTI_SZ)
        return v->len * 2;
    return v->len;
}

static void data_copy(const struct k_rval *v, void *out, ULONG cap)
{
    if (v->type == REG_SZ || v->type == REG_EXPAND_SZ || v->type == REG_MULTI_SZ) {
        WCHAR *w = out;
        for (ULONG i = 0; i < v->len && (i + 1) * 2 <= cap; i++)
            w[i] = v->data[i];
    } else {
        memcpy(out, v->data, v->len < cap ? v->len : cap);
    }
}

static NTSTATUS value_info(const struct k_rval *v, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len,
                           PULONG ret)
{
    ULONG nlen = alen(v->name) * 2, dlen = data_len(v), need, fixed;
    switch (cls) {
    case KeyValueBasicInformation: {
        PKEY_VALUE_BASIC_INFORMATION b = buf;
        fixed = FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
        need = fixed + nlen;
        *ret = need;
        if (len < fixed)
            return STATUS_BUFFER_TOO_SMALL;
        b->TitleIndex = 0;
        b->Type = v->type;
        b->NameLength = nlen;
        if (len < need)
            return STATUS_BUFFER_OVERFLOW;
        for (ULONG i = 0; i < nlen / 2; i++)
            b->Name[i] = (unsigned char)v->name[i];
        return STATUS_SUCCESS;
    }
    case KeyValueFullInformation:
    case KeyValueFullInformationAlign64: {
        PKEY_VALUE_FULL_INFORMATION f = buf;
        fixed = FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name);
        ULONG doff = (fixed + nlen + 3) & ~3u;
        need = doff + dlen;
        *ret = need;
        if (len < fixed)
            return STATUS_BUFFER_TOO_SMALL;
        f->TitleIndex = 0;
        f->Type = v->type;
        f->DataOffset = doff;
        f->DataLength = dlen;
        f->NameLength = nlen;
        if (len < need)
            return STATUS_BUFFER_OVERFLOW;
        for (ULONG i = 0; i < nlen / 2; i++)
            f->Name[i] = (unsigned char)v->name[i];
        data_copy(v, (char *)buf + doff, dlen);
        return STATUS_SUCCESS;
    }
    case KeyValuePartialInformation:
    case KeyValuePartialInformationAlign64: {
        PKEY_VALUE_PARTIAL_INFORMATION p = buf;
        fixed = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
        need = fixed + dlen;
        *ret = need;
        if (len < fixed)
            return STATUS_BUFFER_TOO_SMALL;
        p->TitleIndex = 0;
        p->Type = v->type;
        p->DataLength = dlen;
        if (len < need)
            return STATUS_BUFFER_OVERFLOW;
        data_copy(v, p->Data, dlen);
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

NTSTATUS NTAPI ZwQueryValueKey(HANDLE h, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf,
                               ULONG len, PULONG ret)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    char a[256];
    reg_name_a(name, a, sizeof a);
    struct k_rval *v = kapi->reg_value(k, a);
    if (NTK_TRACE)
        ntk_log("ntoskrnl: ZwQueryValueKey %s: %s\n", a, v ? "found" : "not found");
    if (!v)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    ULONG r;
    NTSTATUS st = value_info(v, cls, buf, len, &r);
    if (ret)
        *ret = r;
    return st;
}

NTSTATUS NTAPI ZwEnumerateValueKey(HANDLE h, ULONG i, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len,
                                   PULONG ret)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    struct k_rval *v = kapi->reg_value_at(k, i);
    if (!v)
        return STATUS_NO_MORE_ENTRIES;
    ULONG r;
    NTSTATUS st = value_info(v, cls, buf, len, &r);
    if (ret)
        *ret = r;
    return st;
}

NTSTATUS NTAPI ZwSetValueKey(HANDLE h, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG len)
{
    (void)title;
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    char a[256];
    reg_name_a(name, a, sizeof a);
    int r;
    if (type == REG_SZ || type == REG_EXPAND_SZ || type == REG_MULTI_SZ) {
        ULONG n = len / 2;
        char *s = pool_alloc(n + 1);
        if (!s)
            return STATUS_INSUFFICIENT_RESOURCES;
        const WCHAR *w = data;
        for (ULONG i = 0; i < n; i++)
            s[i] = w[i] < 256 ? (char)w[i] : '?';
        s[n] = 0;
        r = kapi->reg_set(k, a, type, s, n);
        pool_free(s);
    } else {
        r = kapi->reg_set(k, a, type, data, len);
    }
    return r == 0 ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI ZwDeleteValueKey(HANDLE h, PUNICODE_STRING name)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    char a[256];
    reg_name_a(name, a, sizeof a);
    return kapi->reg_delete_value(k, a) == 0 ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS key_info(struct k_rkey *k, KEY_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG ret)
{
    ULONG nlen = k->name ? alen(k->name) * 2 : 0, need;
    switch (cls) {
    case KeyBasicInformation: {
        PKEY_BASIC_INFORMATION b = buf;
        need = FIELD_OFFSET(KEY_BASIC_INFORMATION, Name) + nlen;
        *ret = need;
        if (len < need)
            return STATUS_BUFFER_TOO_SMALL;
        b->LastWriteTime.QuadPart = 0;
        b->TitleIndex = 0;
        b->NameLength = nlen;
        for (ULONG i = 0; i < nlen / 2; i++)
            b->Name[i] = (unsigned char)k->name[i];
        return STATUS_SUCCESS;
    }
    case KeyNodeInformation: {
        PKEY_NODE_INFORMATION nd = buf;
        need = FIELD_OFFSET(KEY_NODE_INFORMATION, Name) + nlen;
        *ret = need;
        if (len < need)
            return STATUS_BUFFER_TOO_SMALL;
        nd->LastWriteTime.QuadPart = 0;
        nd->TitleIndex = 0;
        nd->ClassOffset = 0xFFFFFFFF;
        nd->ClassLength = 0;
        nd->NameLength = nlen;
        for (ULONG i = 0; i < nlen / 2; i++)
            nd->Name[i] = (unsigned char)k->name[i];
        return STATUS_SUCCESS;
    }
    case KeyFullInformation: {
        PKEY_FULL_INFORMATION f = buf;
        need = FIELD_OFFSET(KEY_FULL_INFORMATION, Class);
        *ret = need;
        if (len < need)
            return STATUS_BUFFER_TOO_SMALL;
        memset(f, 0, need);
        f->ClassOffset = 0xFFFFFFFF;
        for (struct k_rkey *c = k->child; c; c = c->next) {
            f->SubKeys++;
            if (alen(c->name) * 2 > f->MaxNameLen)
                f->MaxNameLen = alen(c->name) * 2;
        }
        for (struct k_rval *v = k->vals; v; v = v->next) {
            f->Values++;
            if (alen(v->name) * 2 > f->MaxValueNameLen)
                f->MaxValueNameLen = alen(v->name) * 2;
            if (data_len(v) > f->MaxValueDataLen)
                f->MaxValueDataLen = data_len(v);
        }
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

NTSTATUS NTAPI ZwQueryKey(HANDLE h, KEY_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG ret)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    ULONG r;
    NTSTATUS st = key_info(k, cls, buf, len, &r);
    if (ret)
        *ret = r;
    return st;
}

NTSTATUS NTAPI ZwEnumerateKey(HANDLE h, ULONG i, KEY_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG ret)
{
    void *k = reg_hkey(h);
    if (!k)
        return STATUS_INVALID_HANDLE;
    struct k_rkey *c = kapi->reg_subkey(k, i);
    if (!c)
        return STATUS_NO_MORE_ENTRIES;
    ULONG r;
    NTSTATUS st = key_info(c, cls, buf, len, &r);
    if (ret)
        *ret = r;
    return st;
}

/* ------------------------------------------------- RtlQueryRegistryValues */

static const char *const rel_paths[] = {
    "",                                                     /* RTL_REGISTRY_ABSOLUTE */
    "\\Registry\\Machine\\System\\CurrentControlSet\\Services",
    "\\Registry\\Machine\\System\\CurrentControlSet\\Control",
    "\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion",
    "\\Registry\\Machine\\Hardware\\DeviceMap",
    "\\Registry\\User\\.Default",
};

static void *rel_key(ULONG rel, PCWSTR path, int create)
{
    if (rel & RTL_REGISTRY_HANDLE)
        return reg_hkey((HANDLE)path);
    rel &= 0xFFFF;
    if (rel > RTL_REGISTRY_USER)
        return NULL;
    char a[300], p[256];
    ULONG n = 0;
    for (const char *s = rel_paths[rel]; *s && n < sizeof a - 2; s++)
        a[n++] = *s;
    if (rel != RTL_REGISTRY_ABSOLUTE && path && *path)
        a[n++] = '\\';
    a[n] = 0;
    ULONG i = 0;
    for (; path && path[i] && i + 1 < sizeof p; i++)
        p[i] = path[i] < 256 ? (char)path[i] : '?';
    p[i] = 0;
    for (i = 0; p[i] && n + 1 < sizeof a; i++)
        a[n++] = p[i];
    a[n] = 0;
    WCHAR w[300];
    ntk_a2w(a, w, 300);
    UNICODE_STRING u;
    RtlInitUnicodeString(&u, w);
    return reg_from_path(&u, create);
}

/* one value to an entry: its routine, or straight into EntryContext */
static NTSTATUS give(PRTL_QUERY_REGISTRY_TABLE q, PCWSTR name, ULONG type, PVOID data, ULONG len, PVOID ctx,
                     PVOID ectx)
{
    if (!(q->Flags & RTL_QUERY_REGISTRY_DIRECT))
        return q->QueryRoutine((PWSTR)name, type, data, len, ctx, ectx);
    if (type == REG_SZ || type == REG_EXPAND_SZ || type == REG_MULTI_SZ) {
        PUNICODE_STRING u = ectx;
        if (!u->Buffer) {
            u->Buffer = ExAllocatePoolWithTag(PagedPool, len, 0);
            if (!u->Buffer)
                return STATUS_NO_MEMORY;
            u->MaximumLength = (USHORT)len;
        }
        ULONG n = len < u->MaximumLength ? len : u->MaximumLength;
        memcpy(u->Buffer, data, n);
        u->Length = (USHORT)(n >= 2 && !((WCHAR *)u->Buffer)[n / 2 - 1] ? n - 2 : n);
        return STATUS_SUCCESS;
    }
    if (len <= sizeof(ULONG)) {
        memcpy(ectx, data, len);
        return STATUS_SUCCESS;
    }
    /* larger binary data: the first LONG says the room (negative), as the DDK describes */
    LONG room = *(LONG *)ectx;
    if (room < 0) {
        ULONG r = (ULONG)-room;
        memcpy(ectx, data, len < r ? len : r);
    } else {
        ((ULONG *)ectx)[0] = len;
        ((ULONG *)ectx)[1] = type;
        memcpy((ULONG *)ectx + 2, data, len);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS query_value(void *k, PRTL_QUERY_REGISTRY_TABLE q, PVOID ctx, PVOID ectx)
{
    char a[256];
    UNICODE_STRING un;
    RtlInitUnicodeString(&un, q->Name);
    reg_name_a(&un, a, sizeof a);
    struct k_rval *v = k ? kapi->reg_value(k, a) : NULL;
    if (!v) {
        if (q->Flags & RTL_QUERY_REGISTRY_REQUIRED)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        if (q->DefaultType == REG_NONE)
            return STATUS_SUCCESS;
        ULONG dl = q->DefaultLength;
        if (!dl && (q->DefaultType == REG_SZ || q->DefaultType == REG_EXPAND_SZ) && q->DefaultData)
            dl = (wcslen(q->DefaultData) + 1) * 2;
        return give(q, q->Name, q->DefaultType, q->DefaultData, dl, ctx, ectx);
    }
    ULONG dl = data_len(v);
    void *d = pool_alloc(dl + 2);
    if (!d)
        return STATUS_NO_MEMORY;
    data_copy(v, d, dl);
    NTSTATUS st;
    if (v->type == REG_MULTI_SZ && !(q->Flags & RTL_QUERY_REGISTRY_NOEXPAND) &&
        !(q->Flags & RTL_QUERY_REGISTRY_DIRECT)) {
        st = STATUS_SUCCESS;
        for (WCHAR *s = d; !st && *s && (char *)s < (char *)d + dl; s += wcslen(s) + 1)
            st = give(q, q->Name, REG_SZ, s, (wcslen(s) + 1) * 2, ctx, ectx);
    } else {
        st = give(q, q->Name, v->type, d, dl, ctx, ectx);
    }
    pool_free(d);
    if (!st && (q->Flags & RTL_QUERY_REGISTRY_DELETE))
        kapi->reg_delete_value(k, a);
    return st;
}

NTSTATUS NTAPI RtlQueryRegistryValues(ULONG rel, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table, PVOID ctx,
                                      PVOID env)
{
    (void)env;
    void *top = rel_key(rel, path, 0), *k = top;
    if (!top)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    for (PRTL_QUERY_REGISTRY_TABLE q = table; q->QueryRoutine || q->Name || q->Flags; q++) {
        NTSTATUS st = STATUS_SUCCESS;
        if (q->Flags & RTL_QUERY_REGISTRY_TOPKEY)
            k = top;
        if (q->Flags & RTL_QUERY_REGISTRY_SUBKEY) {
            char a[256];
            UNICODE_STRING un;
            RtlInitUnicodeString(&un, q->Name);
            reg_name_a(&un, a, sizeof a);
            k = kapi->reg_open(top, a, 0);
            if (!k && (q->Flags & RTL_QUERY_REGISTRY_REQUIRED))
                return STATUS_OBJECT_NAME_NOT_FOUND;
            if (q->QueryRoutine && k)
                st = q->QueryRoutine((PWSTR)q->Name, REG_NONE, NULL, 0, ctx, q->EntryContext);
        } else if (!q->Name) {
            /* every value of the key, to the routine */
            if (q->Flags & RTL_QUERY_REGISTRY_NOVALUE) {
                st = q->QueryRoutine(NULL, REG_NONE, NULL, 0, ctx, q->EntryContext);
            } else {
                struct k_rval *v;
                for (ULONG i = 0; !st && k && (v = kapi->reg_value_at(k, i)); i++) {
                    WCHAR wn[256];
                    ntk_a2w(v->name, wn, 256);
                    ULONG dl = data_len(v);
                    void *d = pool_alloc(dl + 2);
                    if (!d)
                        return STATUS_NO_MEMORY;
                    data_copy(v, d, dl);
                    st = q->QueryRoutine(wn, v->type, d, dl, ctx, q->EntryContext);
                    pool_free(d);
                }
            }
        } else {
            st = query_value(k, q, ctx, q->EntryContext);
        }
        if (st)
            return st;
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlWriteRegistryValue(ULONG rel, PCWSTR path, PCWSTR name, ULONG type, PVOID data, ULONG len)
{
    void *k = rel_key(rel, path, 1);
    if (!k)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    HANDLE h = reg_handle(k);
    UNICODE_STRING un;
    RtlInitUnicodeString(&un, name);
    NTSTATUS st = ZwSetValueKey(h, &un, 0, type, data, len);
    ZwClose(h);
    return st;
}

NTSTATUS NTAPI RtlDeleteRegistryValue(ULONG rel, PCWSTR path, PCWSTR name)
{
    void *k = rel_key(rel, path, 0);
    if (!k)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    char a[256];
    UNICODE_STRING un;
    RtlInitUnicodeString(&un, name);
    reg_name_a(&un, a, sizeof a);
    return kapi->reg_delete_value(k, a) == 0 ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NTAPI RtlCheckRegistryKey(ULONG rel, PWSTR path) { return rel_key(rel, path, 0) ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND; }
NTSTATUS NTAPI RtlCreateRegistryKey(ULONG rel, PWSTR path) { return rel_key(rel, path, 1) ? STATUS_SUCCESS : STATUS_ACCESS_DENIED; }

/* compares n characters of w with the ASCII string a, ignoring case: 0 if the same */
int ntk_wcsnicmp_a(const WCHAR *w, ULONG n, const char *a)
{
    for (ULONG i = 0; i < n; i++) {
        WCHAR x = w[i] >= 'a' && w[i] <= 'z' ? w[i] - 32 : w[i];
        char y = a[i] >= 'a' && a[i] <= 'z' ? a[i] - 32 : a[i];
        if (x != (UCHAR)y)
            return x < (UCHAR)y ? -1 : 1;
        if (!y)
            return 0;
    }
    return 0;
}
