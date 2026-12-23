/* SHELL32.DLL for win98rw: shell links (CLSID_ShellLink, .lnk files).
 *
 * Installers make their Start menu and desktop entries with
 * CoCreateInstance(CLSID_ShellLink), IShellLink::SetPath and friends and
 * IPersistFile::Save. This is that object: IShellLinkA, IShellLinkW and
 * IPersistFile over one set of fields, written to and read from the .lnk
 * format of the [MS-SHLLINK] specification: the header, a LinkInfo with
 * the target's local path, and the strings (description, relative path,
 * working directory, arguments, icon location) as ANSI. No item ID list
 * is written (ours hold paths, see shell32.c); when a link from elsewhere
 * has one but no LinkInfo, the target is unknown. Resolve succeeds
 * without searching. ShellExecute on a .lnk runs its target (lnk_read).
 * The class is registered by SHELL32.INF.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"
#include <stddef.h>

#define G(n, a) static const GUID n = { a, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } }
G(g_unknown, 0x00000000);
G(g_factory, 0x00000001);
G(g_persist_file, 0x0000010b);
G(g_persist, 0x0000010c);
G(g_shelllink, 0x00021401);
G(g_link_a, 0x000214ee);
G(g_link_w, 0x000214f9);
#undef G

static void scat(char *d, const char *s, unsigned n)
{
    unsigned k = strlen(d);
    if (k < n)
        strncpy_(d + k, s, n - k);
}

static int same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof *b); }

static LONG objects;

struct link {
    IShellLinkA a;
    IShellLinkW w;
    IPersistFile pf;
    LONG refs;
    int dirty;
    char path[MAX_PATH], args[MAX_PATH], dir[MAX_PATH], desc[MAX_PATH], icon[MAX_PATH], rel[MAX_PATH];
    int icon_idx, show;
    WORD hotkey;
    WCHAR file[MAX_PATH];       /* the .lnk last loaded or saved */
};

#define FROM_A(s) ((struct link *)(s))
#define FROM_W(s) ((struct link *)((char *)(s) - offsetof(struct link, w)))
#define FROM_P(s) ((struct link *)((char *)(s) - offsetof(struct link, pf)))

static void set(char *d, LPCSTR s)
{
    strncpy_(d, s ? s : "", MAX_PATH);
}
static void get(LPSTR d, int n, const char *s)
{
    if (d && n > 0)
        strncpy_(d, s, (unsigned)n);
}
static void set_w(char *d, LPCWSTR s)
{
    d[0] = 0;
    if (s)
        WideCharToMultiByte(CP_ACP, 0, s, -1, d, MAX_PATH, NULL, NULL);
    d[MAX_PATH - 1] = 0;
}
static void get_w(LPWSTR d, int n, const char *s)
{
    if (d && n > 0 && !MultiByteToWideChar(CP_ACP, 0, s, -1, d, n))
        d[n - 1] = 0;
}

/* ------------------------------------------------------------ IUnknown */

static HRESULT qi(struct link *l, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (same(r, &g_unknown) || same(r, &g_link_a))
        *o = &l->a;
    else if (same(r, &g_link_w))
        *o = &l->w;
    else if (same(r, &g_persist_file) || same(r, &g_persist))
        *o = &l->pf;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&l->refs);
    return S_OK;
}
static ULONG addref(struct link *l) { return (ULONG)InterlockedIncrement(&l->refs); }
static ULONG release(struct link *l)
{
    LONG n = InterlockedDecrement(&l->refs);
    if (!n) {
        mem_free(l);
        InterlockedDecrement(&objects);
    }
    return (ULONG)n;
}

/* ---------------------------------------------------------- IShellLinkA */

static HRESULT WINAPI a_qi(IShellLinkA *s, REFIID r, void **o) { return qi(FROM_A(s), r, o); }
static ULONG WINAPI a_addref(IShellLinkA *s) { return addref(FROM_A(s)); }
static ULONG WINAPI a_release(IShellLinkA *s) { return release(FROM_A(s)); }
static HRESULT WINAPI a_getpath(IShellLinkA *s, LPSTR f, int n, WIN32_FIND_DATAA *fd, DWORD fl)
{
    struct link *l = FROM_A(s);
    get(f, n, l->path);
    if (fd) {
        memset(fd, 0, sizeof *fd);
        HANDLE h = l->path[0] ? FindFirstFileA(l->path, fd) : INVALID_HANDLE_VALUE;
        if (h != INVALID_HANDLE_VALUE)
            FindClose(h);
    }
    return l->path[0] ? S_OK : S_FALSE;
}
static HRESULT WINAPI a_getidlist(IShellLinkA *s, LPITEMIDLIST *p)
{
    struct link *l = FROM_A(s);
    if (!p)
        return E_POINTER;
    *p = l->path[0] ? pidl_of_path(l->path) : NULL;
    return *p ? S_OK : S_FALSE;
}
static HRESULT WINAPI a_setidlist(IShellLinkA *s, LPCITEMIDLIST p)
{
    struct link *l = FROM_A(s);
    char t[MAX_PATH];
    if (!p || !SHGetPathFromIDListA(p, t))
        return E_INVALIDARG;
    set(l->path, t);
    l->dirty = 1;
    return S_OK;
}
static HRESULT WINAPI a_getdesc(IShellLinkA *s, LPSTR d, int n) { get(d, n, FROM_A(s)->desc); return S_OK; }
static HRESULT WINAPI a_setdesc(IShellLinkA *s, LPCSTR d) { set(FROM_A(s)->desc, d); FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_getdir(IShellLinkA *s, LPSTR d, int n) { get(d, n, FROM_A(s)->dir); return S_OK; }
static HRESULT WINAPI a_setdir(IShellLinkA *s, LPCSTR d) { set(FROM_A(s)->dir, d); FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_getargs(IShellLinkA *s, LPSTR d, int n) { get(d, n, FROM_A(s)->args); return S_OK; }
static HRESULT WINAPI a_setargs(IShellLinkA *s, LPCSTR d) { set(FROM_A(s)->args, d); FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_gethotkey(IShellLinkA *s, WORD *k)
{
    if (!k)
        return E_POINTER;
    *k = FROM_A(s)->hotkey;
    return S_OK;
}
static HRESULT WINAPI a_sethotkey(IShellLinkA *s, WORD k) { FROM_A(s)->hotkey = k; FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_getshow(IShellLinkA *s, int *c)
{
    if (!c)
        return E_POINTER;
    *c = FROM_A(s)->show;
    return S_OK;
}
static HRESULT WINAPI a_setshow(IShellLinkA *s, int c) { FROM_A(s)->show = c; FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_geticon(IShellLinkA *s, LPSTR d, int n, int *i)
{
    get(d, n, FROM_A(s)->icon);
    if (i)
        *i = FROM_A(s)->icon_idx;
    return S_OK;
}
static HRESULT WINAPI a_seticon(IShellLinkA *s, LPCSTR d, int i)
{
    set(FROM_A(s)->icon, d);
    FROM_A(s)->icon_idx = i;
    FROM_A(s)->dirty = 1;
    return S_OK;
}
static HRESULT WINAPI a_setrel(IShellLinkA *s, LPCSTR d, DWORD r) { set(FROM_A(s)->rel, d); FROM_A(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI a_resolve(IShellLinkA *s, HWND h, DWORD f) { return S_OK; }
static HRESULT WINAPI a_setpath(IShellLinkA *s, LPCSTR p)
{
    struct link *l = FROM_A(s);
    if (!p)
        return E_INVALIDARG;
    char full[MAX_PATH], *fp;
    if (p[0] && GetFullPathNameA(p, sizeof full, full, &fp))
        set(l->path, full);
    else
        set(l->path, p);
    l->dirty = 1;
    return S_OK;
}

static IShellLinkAVtbl a_vt = {
    a_qi, a_addref, a_release, a_getpath, a_getidlist, a_setidlist, a_getdesc, a_setdesc,
    a_getdir, a_setdir, a_getargs, a_setargs, a_gethotkey, a_sethotkey, a_getshow, a_setshow,
    a_geticon, a_seticon, a_setrel, a_resolve, a_setpath,
};

/* ---------------------------------------------------------- IShellLinkW */

static HRESULT WINAPI w_qi(IShellLinkW *s, REFIID r, void **o) { return qi(FROM_W(s), r, o); }
static ULONG WINAPI w_addref(IShellLinkW *s) { return addref(FROM_W(s)); }
static ULONG WINAPI w_release(IShellLinkW *s) { return release(FROM_W(s)); }
static HRESULT WINAPI w_getpath(IShellLinkW *s, LPWSTR f, int n, WIN32_FIND_DATAW *fd, DWORD fl)
{
    struct link *l = FROM_W(s);
    get_w(f, n, l->path);
    if (fd)
        memset(fd, 0, sizeof *fd);
    return l->path[0] ? S_OK : S_FALSE;
}
static HRESULT WINAPI w_getidlist(IShellLinkW *s, LPITEMIDLIST *p) { return a_getidlist(&FROM_W(s)->a, p); }
static HRESULT WINAPI w_setidlist(IShellLinkW *s, LPCITEMIDLIST p) { return a_setidlist(&FROM_W(s)->a, p); }
static HRESULT WINAPI w_getdesc(IShellLinkW *s, LPWSTR d, int n) { get_w(d, n, FROM_W(s)->desc); return S_OK; }
static HRESULT WINAPI w_setdesc(IShellLinkW *s, LPCWSTR d) { set_w(FROM_W(s)->desc, d); FROM_W(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI w_getdir(IShellLinkW *s, LPWSTR d, int n) { get_w(d, n, FROM_W(s)->dir); return S_OK; }
static HRESULT WINAPI w_setdir(IShellLinkW *s, LPCWSTR d) { set_w(FROM_W(s)->dir, d); FROM_W(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI w_getargs(IShellLinkW *s, LPWSTR d, int n) { get_w(d, n, FROM_W(s)->args); return S_OK; }
static HRESULT WINAPI w_setargs(IShellLinkW *s, LPCWSTR d) { set_w(FROM_W(s)->args, d); FROM_W(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI w_gethotkey(IShellLinkW *s, WORD *k) { return a_gethotkey(&FROM_W(s)->a, k); }
static HRESULT WINAPI w_sethotkey(IShellLinkW *s, WORD k) { return a_sethotkey(&FROM_W(s)->a, k); }
static HRESULT WINAPI w_getshow(IShellLinkW *s, int *c) { return a_getshow(&FROM_W(s)->a, c); }
static HRESULT WINAPI w_setshow(IShellLinkW *s, int c) { return a_setshow(&FROM_W(s)->a, c); }
static HRESULT WINAPI w_geticon(IShellLinkW *s, LPWSTR d, int n, int *i)
{
    get_w(d, n, FROM_W(s)->icon);
    if (i)
        *i = FROM_W(s)->icon_idx;
    return S_OK;
}
static HRESULT WINAPI w_seticon(IShellLinkW *s, LPCWSTR d, int i)
{
    char t[MAX_PATH];
    set_w(t, d);
    return a_seticon(&FROM_W(s)->a, t, i);
}
static HRESULT WINAPI w_setrel(IShellLinkW *s, LPCWSTR d, DWORD r) { set_w(FROM_W(s)->rel, d); FROM_W(s)->dirty = 1; return S_OK; }
static HRESULT WINAPI w_resolve(IShellLinkW *s, HWND h, DWORD f) { return S_OK; }
static HRESULT WINAPI w_setpath(IShellLinkW *s, LPCWSTR p)
{
    char t[MAX_PATH];
    if (!p)
        return E_INVALIDARG;
    set_w(t, p);
    return a_setpath(&FROM_W(s)->a, t);
}

static IShellLinkWVtbl w_vt = {
    w_qi, w_addref, w_release, w_getpath, w_getidlist, w_setidlist, w_getdesc, w_setdesc,
    w_getdir, w_setdir, w_getargs, w_setargs, w_gethotkey, w_sethotkey, w_getshow, w_setshow,
    w_geticon, w_seticon, w_setrel, w_resolve, w_setpath,
};

/* --------------------------------------------------------- the .lnk file */

enum {
    HAS_IDLIST = 1, HAS_LINKINFO = 2, HAS_NAME = 4, HAS_RELPATH = 8, HAS_WORKDIR = 0x10,
    HAS_ARGS = 0x20, HAS_ICON = 0x40, IS_UNICODE = 0x80,
};

static void put32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void put16(u8 *p, u16 v) { memcpy(p, &v, 2); }
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u16 get16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }

/* the file image of l in buf; its size */
static unsigned lnk_build(const struct link *l, u8 *buf)
{
    u32 flags = 0;
    memset(buf, 0, 0x4C);
    put32(buf, 0x4C);
    memcpy(buf + 4, &g_shelllink, 16);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (l->path[0] && GetFileAttributesExA(l->path, GetFileExInfoStandard, &fa)) {
        put32(buf + 0x18, fa.dwFileAttributes);
        memcpy(buf + 0x1C, &fa.ftCreationTime, 8);
        memcpy(buf + 0x24, &fa.ftLastAccessTime, 8);
        memcpy(buf + 0x2C, &fa.ftLastWriteTime, 8);
        put32(buf + 0x34, fa.nFileSizeLow);
    }
    put32(buf + 0x38, (u32)l->icon_idx);
    put32(buf + 0x3C, (u32)(l->show ? l->show : SW_SHOWNORMAL));
    put16(buf + 0x40, l->hotkey);
    unsigned n = 0x4C;
    if (l->path[0]) {
        /* LinkInfo: header, VolumeID (fixed drive, no label), the path */
        flags |= HAS_LINKINFO;
        unsigned plen = strlen(l->path) + 1, vol = 0x11;
        unsigned size = 0x1C + vol + plen + 1;
        u8 *p = buf + n;
        put32(p, size);
        put32(p + 4, 0x1C);
        put32(p + 8, 1);                        /* VolumeIDAndLocalBasePath */
        put32(p + 12, 0x1C);                    /* VolumeID */
        put32(p + 16, 0x1C + vol);              /* LocalBasePath */
        put32(p + 20, 0);                       /* no network part */
        put32(p + 24, 0x1C + vol + plen);       /* CommonPathSuffix: "" */
        u8 *v = p + 0x1C;
        char root[4] = { l->path[0], ':', '\\', 0 };
        DWORD serial = 0;
        GetVolumeInformationA(root, NULL, 0, &serial, NULL, NULL, NULL, 0);
        put32(v, vol);
        put32(v + 4, GetDriveTypeA(root));
        put32(v + 8, serial);
        put32(v + 12, 0x10);
        v[16] = 0;
        memcpy(p + 0x1C + vol, l->path, plen);
        p[size - 1] = 0;
        n += size;
    }
    static const struct { u32 flag; unsigned off; } strs[] = {
        { HAS_NAME, offsetof(struct link, desc) }, { HAS_RELPATH, offsetof(struct link, rel) },
        { HAS_WORKDIR, offsetof(struct link, dir) }, { HAS_ARGS, offsetof(struct link, args) },
        { HAS_ICON, offsetof(struct link, icon) },
    };
    for (unsigned i = 0; i < sizeof strs / sizeof *strs; i++) {
        const char *s = (const char *)l + strs[i].off;
        unsigned k = strlen(s);
        if (!k)
            continue;
        flags |= strs[i].flag;
        put16(buf + n, (u16)k);
        memcpy(buf + n + 2, s, k);
        n += 2 + k;
    }
    put32(buf + n, 0);                          /* no extra data blocks */
    n += 4;
    put32(buf + 0x14, flags);
    return n;
}

/* fill l from the file image buf of n bytes; 0 if it is not a link */
static int lnk_parse(struct link *l, const u8 *buf, unsigned n)
{
    if (n < 0x4C || get32(buf) != 0x4C || memcmp(buf + 4, &g_shelllink, 16))
        return 0;
    u32 flags = get32(buf + 0x14);
    l->icon_idx = (int)get32(buf + 0x38);
    l->show = (int)get32(buf + 0x3C);
    l->hotkey = get16(buf + 0x40);
    unsigned o = 0x4C;
    if (flags & HAS_IDLIST) {
        if (o + 2 > n)
            return 0;
        o += 2 + get16(buf + o);
    }
    if (flags & HAS_LINKINFO) {
        if (o + 0x1C > n)
            return 0;
        u32 size = get32(buf + o), lif = get32(buf + o + 8);
        u32 base = get32(buf + o + 16), suf = get32(buf + o + 24);
        if (o + size > n || size < 0x1C)
            return 0;
        if ((lif & 1) && base < size) {
            strncpy_(l->path, (const char *)buf + o + base, MAX_PATH);
            if (suf && suf < size && buf[o + suf]) {
                unsigned k = strlen(l->path);
                if (k && l->path[k - 1] != '\\')
                    scat(l->path, "\\", MAX_PATH);
                scat(l->path, (const char *)buf + o + suf, MAX_PATH);
            }
        }
        o += size;
    }
    static const struct { u32 flag; unsigned off; } strs[] = {
        { HAS_NAME, offsetof(struct link, desc) }, { HAS_RELPATH, offsetof(struct link, rel) },
        { HAS_WORKDIR, offsetof(struct link, dir) }, { HAS_ARGS, offsetof(struct link, args) },
        { HAS_ICON, offsetof(struct link, icon) },
    };
    for (unsigned i = 0; i < sizeof strs / sizeof *strs; i++) {
        if (!(flags & strs[i].flag))
            continue;
        if (o + 2 > n)
            return 0;
        unsigned k = get16(buf + o);
        o += 2;
        char *d = (char *)l + strs[i].off;
        if (flags & IS_UNICODE) {
            if (o + 2 * k > n)
                return 0;
            int m = WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)(buf + o), (int)k, d, MAX_PATH - 1, NULL, NULL);
            d[m > 0 ? m : 0] = 0;
            o += 2 * k;
        } else {
            if (o + k > n)
                return 0;
            unsigned c = k < MAX_PATH - 1 ? k : MAX_PATH - 1;
            memcpy(d, buf + o, c);
            d[c] = 0;
            o += k;
        }
    }
    return 1;
}

#define LNK_MAX 8192

static int lnk_load(struct link *l, const char *file)
{
    HANDLE h = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u8 *buf = mem_alloc(LNK_MAX);
    DWORD got = 0;
    int ok = buf && ReadFile(h, buf, LNK_MAX, &got, NULL) && lnk_parse(l, buf, got);
    mem_free(buf);
    CloseHandle(h);
    return ok;
}

/* for ShellExecute: the target, arguments, directory and show command of
 * the link file; 0 if it is not one */
int lnk_read(const char *file, char *path, char *args, char *dir, int *show)
{
    struct link *l = mem_alloc(sizeof *l);
    if (!l)
        return 0;
    memset(l, 0, sizeof *l);
    int ok = lnk_load(l, file) && l->path[0];
    if (ok) {
        strncpy_(path, l->path, MAX_PATH);
        strncpy_(args, l->args, MAX_PATH);
        strncpy_(dir, l->dir, MAX_PATH);
        *show = l->show;
    }
    mem_free(l);
    return ok;
}

static int lnk_store(const struct link *l, const char *file)
{
    u8 *buf = mem_alloc(LNK_MAX);
    if (!buf)
        return 0;
    unsigned size = lnk_build(l, buf);
    HANDLE h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_ARCHIVE, NULL);
    DWORD put = 0;
    int ok = h != INVALID_HANDLE_VALUE && WriteFile(h, buf, size, &put, NULL) && put == size;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    mem_free(buf);
    return ok;
}

/* for the Program Manager's DDE server (progman.c): all of a link file's
 * fields, and a link file made of them */
int lnk_get(const char *file, struct lnk_info *o)
{
    struct link *l = mem_alloc(sizeof *l);
    if (!l)
        return 0;
    int ok = lnk_load(l, file);
    if (ok) {
        strncpy_(o->path, l->path, MAX_PATH);
        strncpy_(o->args, l->args, MAX_PATH);
        strncpy_(o->dir, l->dir, MAX_PATH);
        strncpy_(o->desc, l->desc, MAX_PATH);
        strncpy_(o->icon, l->icon, MAX_PATH);
        o->icon_idx = l->icon_idx;
        o->show = l->show;
        o->hotkey = l->hotkey;
    }
    mem_free(l);
    return ok;
}

int lnk_put(const char *file, const struct lnk_info *in)
{
    struct link *l = mem_alloc(sizeof *l);
    if (!l)
        return 0;
    strncpy_(l->path, in->path, MAX_PATH);
    strncpy_(l->args, in->args, MAX_PATH);
    strncpy_(l->dir, in->dir, MAX_PATH);
    strncpy_(l->desc, in->desc, MAX_PATH);
    strncpy_(l->icon, in->icon, MAX_PATH);
    l->icon_idx = in->icon_idx;
    l->show = in->show;
    l->hotkey = in->hotkey;
    int ok = lnk_store(l, file);
    mem_free(l);
    return ok;
}

/* --------------------------------------------------------- IPersistFile */

static HRESULT WINAPI p_qi(IPersistFile *s, REFIID r, void **o) { return qi(FROM_P(s), r, o); }
static ULONG WINAPI p_addref(IPersistFile *s) { return addref(FROM_P(s)); }
static ULONG WINAPI p_release(IPersistFile *s) { return release(FROM_P(s)); }
static HRESULT WINAPI p_classid(IPersistFile *s, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = g_shelllink;
    return S_OK;
}
static HRESULT WINAPI p_dirty(IPersistFile *s) { return FROM_P(s)->dirty ? S_OK : S_FALSE; }
static HRESULT WINAPI p_load(IPersistFile *s, LPCOLESTR f, DWORD mode)
{
    struct link *l = FROM_P(s);
    char n[MAX_PATH];
    if (!f)
        return E_INVALIDARG;
    set_w(n, f);
    if (!lnk_load(l, n))
        return E_FAIL;
    lstrcpynW(l->file, f, MAX_PATH);
    l->dirty = 0;
    return S_OK;
}
static HRESULT WINAPI p_save(IPersistFile *s, LPCOLESTR f, BOOL remember)
{
    struct link *l = FROM_P(s);
    char n[MAX_PATH];
    if (!f) {
        if (!l->file[0])
            return E_INVALIDARG;
        f = l->file;
    }
    set_w(n, f);
    if (!lnk_store(l, n))
        return E_FAIL;
    if (remember) {
        lstrcpynW(l->file, f, MAX_PATH);
        l->dirty = 0;
    }
    SHChangeNotify(SHCNE_CREATE, SHCNF_PATHA, n, NULL);
    return S_OK;
}
static HRESULT WINAPI p_completed(IPersistFile *s, LPCOLESTR f) { return S_OK; }
static HRESULT WINAPI p_curfile(IPersistFile *s, LPOLESTR *f)
{
    struct link *l = FROM_P(s);
    if (!f)
        return E_POINTER;
    *f = NULL;
    if (!l->file[0])
        return S_FALSE;
    unsigned k = (unsigned)lstrlenW(l->file) + 1;
    *f = SHAlloc(k * sizeof(WCHAR));
    if (!*f)
        return E_OUTOFMEMORY;
    memcpy(*f, l->file, k * sizeof(WCHAR));
    return S_OK;
}

static IPersistFileVtbl p_vt = {
    p_qi, p_addref, p_release, p_classid, p_dirty, p_load, p_save, p_completed, p_curfile,
};

/* -------------------------------------------------------- class factory */

static HRESULT WINAPI f_qi(IClassFactory *s, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!same(r, &g_unknown) && !same(r, &g_factory))
        return E_NOINTERFACE;
    *o = s;
    return S_OK;
}
static ULONG WINAPI f_addref(IClassFactory *s) { return 2; }
static ULONG WINAPI f_release(IClassFactory *s) { return 1; }
static HRESULT WINAPI f_create(IClassFactory *s, IUnknown *outer, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    struct link *l = mem_alloc(sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    memset(l, 0, sizeof *l);
    l->a.lpVtbl = &a_vt;
    l->w.lpVtbl = &w_vt;
    l->pf.lpVtbl = &p_vt;
    l->refs = 1;
    l->show = SW_SHOWNORMAL;
    InterlockedIncrement(&objects);
    HRESULT hr = qi(l, r, o);
    release(l);
    return hr;
}
static HRESULT WINAPI f_lock(IClassFactory *s, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&objects);
    else
        InterlockedDecrement(&objects);
    return S_OK;
}
static IClassFactoryVtbl f_vt = { f_qi, f_addref, f_release, f_create, f_lock };
static IClassFactory factory = { &f_vt };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, LPVOID *o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!same(c, &g_shelllink))
        return CLASS_E_CLASSNOTAVAILABLE;
    return f_qi(&factory, r, o);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects ? S_FALSE : S_OK; }
