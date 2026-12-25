/* SHELL32.DLL for win98rw: the shell namespace as IShellFolder objects.
 *
 * Our item ID lists hold one SHITEMID with a path (shell32.c); the empty
 * list is the desktop. Its children are My Computer (MYCOMP_ITEM) and what
 * the Desktop directory holds, as whole paths; My Computer's are Control
 * Panel (CPANEL_ITEM), whose own are CONTROL.EXE's pages, and the drives
 * ("C:\"). Any other folder is a file system directory whose
 * children are its entries, each a relative list holding just the entry's
 * name; ILCombine joins them back into a path. What folder
 * browsers and installers ask for is here: enumerate (folders, files,
 * hidden), bind to a child, display names, attributes, parse a path and
 * compare. Views, UI objects and renaming are not.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"

/* the interface IDs (the documented values), here instead of the uuid
 * library */
#define OLE(n, a) static const GUID n##_ = { a, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } }
OLE(IID_IUnknown, 0x00000000);
OLE(IID_IShellFolder, 0x000214e6);
OLE(IID_IEnumIDList, 0x000214f2);
#undef IID_IUnknown
#undef IID_IShellFolder
#undef IID_IEnumIDList
#define IID_IUnknown IID_IUnknown_
#define IID_IShellFolder IID_IShellFolder_
#define IID_IEnumIDList IID_IEnumIDList_

struct folder {
    IShellFolder i;
    LONG refs;
    char path[MAX_PATH];        /* "" the desktop, MYCOMP_ITEM My Computer, CPANEL_ITEM Control Panel */
};

struct idenum {
    IEnumIDList i;
    LONG refs;
    char path[MAX_PATH];
    DWORD flags;
    HANDLE find;                /* file system: the search; INVALID before the first */
    int drive, done;            /* My Computer: the next drive letter; Control Panel: the next page */
    int cpanel;                 /* My Computer: Control Panel comes next */
    int desktop;                /* path is the Desktop directory: 1 before My Computer, 2 after */
};

static const IShellFolderVtbl folder_vt;
static const IEnumIDListVtbl enum_vt;

/* the path a list relative to folder f starts from */
static const char *base_of(const struct folder *f)
{
    return strcmp_(f->path, MYCOMP_ITEM) ? f->path : "";
}

/* the path a list relative to folder f names, into out; 0 for My Computer
 * and the desktop */
static int rel_path(const struct folder *f, LPCITEMIDLIST l, char *out)
{
    pidl_path(l, base_of(f), out);
    return out[0] != 0;
}

/* a list that ends at My Computer, not at the desktop */
static int is_mycomp(const struct folder *f, LPCITEMIDLIST l)
{
    char p[MAX_PATH];
    return (pidl_path(l, base_of(f), p) || f->path[0]) && !p[0];
}

static HRESULT folder_new(const char *path, REFIID riid, void **out)
{
    struct folder *f = SHAlloc(sizeof *f);
    if (!f)
        return E_OUTOFMEMORY;
    f->i.lpVtbl = (IShellFolderVtbl *)&folder_vt;
    f->refs = 1;
    strncpy_(f->path, path, sizeof f->path);
    HRESULT hr = f->i.lpVtbl->QueryInterface(&f->i, riid, out);
    f->i.lpVtbl->Release(&f->i);
    return hr;
}

/* ------------------------------------------------------- IEnumIDList */

static HRESULT STDMETHODCALLTYPE e_qi(IEnumIDList *t, REFIID r, void **o)
{
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_IEnumIDList)) {
        *o = t;
        InterlockedIncrement(&((struct idenum *)t)->refs);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE e_addref(IEnumIDList *t) { return (ULONG)InterlockedIncrement(&((struct idenum *)t)->refs); }

static ULONG STDMETHODCALLTYPE e_release(IEnumIDList *t)
{
    struct idenum *e = (struct idenum *)t;
    LONG r = InterlockedDecrement(&e->refs);
    if (!r) {
        if (e->find != INVALID_HANDLE_VALUE && e->find)
            FindClose(e->find);
        SHFree(e);
    }
    return (ULONG)r;
}

/* the next entry's name that the flags want; 0 at the end */
static int e_one(struct idenum *e, char *name)
{
    if (e->done)
        return 0;
    if (e->desktop == 1) {
        e->desktop = 2;
        if (e->flags & SHCONTF_FOLDERS) {
            strncpy_(name, MYCOMP_ITEM, MAX_PATH);
            return 1;
        }
    }
    if (e->cpanel) {
        e->cpanel = 0;
        if (e->flags & SHCONTF_FOLDERS) {
            strncpy_(name, CPANEL_ITEM, MAX_PATH);
            return 1;
        }
    }
    if (cpanel_item(e->path) == 0) {
        e->done = e->drive >= CPANEL_PAGES || !(e->flags & SHCONTF_NONFOLDERS);
        if (e->done)
            return 0;
        strncpy_(name, cpanel_page[e->drive++], MAX_PATH);
        return 1;
    }
    if (!e->path[0]) {
        DWORD m = e->desktop ? 0 : GetLogicalDrives();
        while (e->drive < 26) {
            int d = e->drive++;
            if (m >> d & 1) {           /* whatever the flags, as on Windows 98 */
                name[0] = (char)('A' + d);
                name[1] = ':';
                name[2] = '\\';
                name[3] = 0;
                return 1;
            }
        }
        e->done = 1;
        return 0;
    }
    WIN32_FIND_DATAA fd;
    for (;;) {
        if (e->find == INVALID_HANDLE_VALUE) {
            char pat[MAX_PATH];
            strncpy_(pat, e->path, sizeof pat);
            path_add(pat, "*.*");
            e->find = FindFirstFileA(pat, &fd);
            if (e->find == INVALID_HANDLE_VALUE) {
                e->find = NULL;
                e->done = 1;
                return 0;
            }
        } else if (!FindNextFileA(e->find, &fd)) {
            e->done = 1;
            return 0;
        }
        if (is_dots(fd.cFileName))
            continue;
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) && !(e->flags & SHCONTF_INCLUDEHIDDEN))
            continue;
        int dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (dir ? !(e->flags & SHCONTF_FOLDERS) : !(e->flags & SHCONTF_NONFOLDERS))
            continue;
        if (e->desktop) {
            strncpy_(name, e->path, MAX_PATH);
            path_add(name, fd.cFileName);
        } else
            strncpy_(name, fd.cFileName, MAX_PATH);
        return 1;
    }
}

static HRESULT STDMETHODCALLTYPE e_next(IEnumIDList *t, ULONG n, LPITEMIDLIST *out, ULONG *got)
{
    struct idenum *e = (struct idenum *)t;
    ULONG k = 0;
    char name[MAX_PATH];
    if (!out)
        return E_POINTER;
    while (k < n && e_one(e, name)) {
        out[k] = pidl_of_path(name);
        if (!out[k])
            break;
        k++;
    }
    if (got)
        *got = k;
    return k == n ? S_OK : S_FALSE;
}

static HRESULT STDMETHODCALLTYPE e_skip(IEnumIDList *t, ULONG n)
{
    char name[MAX_PATH];
    while (n && e_one((struct idenum *)t, name))
        n--;
    return n ? S_FALSE : S_OK;
}

static HRESULT STDMETHODCALLTYPE e_reset(IEnumIDList *t)
{
    struct idenum *e = (struct idenum *)t;
    if (e->find != INVALID_HANDLE_VALUE && e->find)
        FindClose(e->find);
    e->find = INVALID_HANDLE_VALUE;
    e->drive = 0;
    e->done = 0;
    if (e->desktop)
        e->desktop = 1;
    e->cpanel = !e->desktop && !e->path[0];
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE e_clone(IEnumIDList *t, IEnumIDList **out)
{
    *out = NULL;
    return E_NOTIMPL;
}

static const IEnumIDListVtbl enum_vt = { e_qi, e_addref, e_release, e_next, e_skip, e_reset, e_clone };

/* ------------------------------------------------------ IShellFolder */

#define F(t) ((struct folder *)(t))

static HRESULT STDMETHODCALLTYPE f_qi(IShellFolder *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_IShellFolder)) {
        *o = t;
        InterlockedIncrement(&F(t)->refs);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE f_addref(IShellFolder *t) { return (ULONG)InterlockedIncrement(&F(t)->refs); }

static ULONG STDMETHODCALLTYPE f_release(IShellFolder *t)
{
    LONG r = InterlockedDecrement(&F(t)->refs);
    if (!r)
        SHFree(t);
    return (ULONG)r;
}

/* a path (wide) into a list: "C:\X\Y" whole; relative to this folder */
static HRESULT STDMETHODCALLTYPE f_parse(IShellFolder *t, HWND h, LPBC bc, LPOLESTR name, ULONG *eaten,
                                         LPITEMIDLIST *out, ULONG *attr)
{
    char a[MAX_PATH], p[MAX_PATH];
    if (!out || !name)
        return E_INVALIDARG;
    *out = NULL;
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
        return E_INVALIDARG;
    if (!stricmp_(a, MYCOMP_ITEM)) {
        *out = pidl_of_path(MYCOMP_ITEM);
        if (attr)
            *attr &= SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR;
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    const char *in = a;         /* the name as My Computer reads it */
    unsigned ml = sizeof MYCOMP_ITEM - 1;
    if (!strncmp_i(a, MYCOMP_ITEM, ml) && a[ml] == '\\')
        in = a + ml + 1;
    if (!stricmp_(in, CPANEL_ITEM) && (in != a || !strcmp_(F(t)->path, MYCOMP_ITEM))) {
        *out = in != a ? pidl_of_cpanel() : pidl_of_path(CPANEL_ITEM);
        if (attr)
            *attr &= CPANEL_ATTRS;
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    if (a[0] == ':')
        return E_INVALIDARG;
    if ((a[0] && a[1] == ':') || (a[0] == '\\' && a[1] == '\\') || !base_of(F(t))[0])
        strncpy_(p, a, sizeof p);
    else {
        strncpy_(p, F(t)->path, sizeof p);
        path_add(p, a);
    }
    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    *out = pidl_of_path(p);
    if (eaten)
        *eaten = wlen(name);
    if (attr && *attr) {
        DWORD fa = GetFileAttributesA(p);
        DWORD g = SFGAO_FILESYSTEM | SFGAO_CANCOPY | SFGAO_CANMOVE;
        if (fa & FILE_ATTRIBUTE_DIRECTORY)
            g |= SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR;
        else if (path_is_link(p))
            g |= SFGAO_LINK;
        *attr &= g;
    }
    return *out ? S_OK : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE f_enum(IShellFolder *t, HWND h, DWORD flags, LPENUMIDLIST *out)
{
    struct idenum *e = SHAlloc(sizeof *e);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!e)
        return E_OUTOFMEMORY;
    e->i.lpVtbl = (IEnumIDListVtbl *)&enum_vt;
    e->refs = 1;
    e->desktop = !F(t)->path[0];
    if (e->desktop)
        SHGetSpecialFolderPathA(NULL, e->path, CSIDL_DESKTOPDIRECTORY, FALSE);
    else
        strncpy_(e->path, base_of(F(t)), sizeof e->path);
    e->flags = flags;
    e->cpanel = !e->desktop && !e->path[0];
    e->find = INVALID_HANDLE_VALUE;
    *out = &e->i;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE f_bind(IShellFolder *t, LPCITEMIDLIST l, LPBC bc, REFIID r, void **out)
{
    char p[MAX_PATH];
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (is_mycomp(F(t), l))
        return folder_new(MYCOMP_ITEM, r, out);
    rel_path(F(t), l, p);
    if (cpanel_item(p) == 0)
        return folder_new(CPANEL_ITEM, r, out);
    if (!is_dir(p))
        return E_INVALIDARG;
    return folder_new(p, r, out);
}

static HRESULT STDMETHODCALLTYPE f_bindstorage(IShellFolder *t, LPCITEMIDLIST l, LPBC bc, REFIID r, void **out)
{
    *out = NULL;
    return E_NOTIMPL;
}

/* by name, folders first, Control Panel after the drives; HRESULT code: <0, 0, >0 */
static HRESULT STDMETHODCALLTYPE f_compare(IShellFolder *t, LPARAM lp, LPCITEMIDLIST a, LPCITEMIDLIST b)
{
    char pa[MAX_PATH], pb[MAX_PATH];
    if (!pidl_path(a, base_of(F(t)), pa) || !pidl_path(b, base_of(F(t)), pb))
        return E_INVALIDARG;
    int c, da = !pa[0] || path_is_drive(pa) || is_dir(pa),    /* a drive also without a disk */
        db = !pb[0] || path_is_drive(pb) || is_dir(pb);
    int ca = cpanel_item(pa), cb = cpanel_item(pb);
    if (ca >= 0 || cb >= 0)
        c = ca < 0 ? -1 : cb < 0 || ca > cb ? 1 : ca < cb ? -1 : 0;
    else if (da != db)
        c = da ? -1 : 1;
    else {
        c = stricmp_(pa, pb);
        c = c < 0 ? -1 : c > 0;
    }
    return MAKE_HRESULT(SEVERITY_SUCCESS, 0, (unsigned short)c);
}

static HRESULT STDMETHODCALLTYPE f_view(IShellFolder *t, HWND h, REFIID r, void **out)
{
    *out = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE f_attrs(IShellFolder *t, UINT n, LPCITEMIDLIST *l, SFGAOF *inout)
{
    if (!inout)
        return E_POINTER;
    DWORD all = ~0u;
    for (UINT i = 0; i < n; i++) {
        char p[MAX_PATH];
        DWORD g = 0;
        int file = rel_path(F(t), l[i], p);
        if (file && path_is_drive(p))
            g = drive_attrs(p);
        else if (file && cpanel_item(p) >= 0)
            g = cpanel_item(p) ? APPLET_ATTRS : CPANEL_ATTRS;
        else if (file) {
            DWORD fa = GetFileAttributesA(p);
            if (fa != INVALID_FILE_ATTRIBUTES) {
                g = SFGAO_FILESYSTEM | SFGAO_CANCOPY;
                if (fa & FILE_ATTRIBUTE_DIRECTORY)
                    g |= SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR | SFGAO_DROPTARGET;
                else
                    g |= SFGAO_CANMOVE | SFGAO_CANDELETE | SFGAO_CANRENAME | (path_is_link(p) ? SFGAO_LINK : 0);
                if (fa & FILE_ATTRIBUTE_READONLY)
                    g |= SFGAO_READONLY;
                if (fa & FILE_ATTRIBUTE_HIDDEN)
                    g |= SFGAO_GHOSTED;
            }
        } else if (is_mycomp(F(t), l[i]))
            g = SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR;
        all &= g;
    }
    *inout &= all;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE f_ui(IShellFolder *t, HWND h, UINT n, LPCITEMIDLIST *l, REFIID r, UINT *res, void **out)
{
    *out = NULL;
    return E_NOTIMPL;
}

/* the name as a STRRET in ANSI: the whole path to parse, the bare name to
 * show (a drive with its label) */
static HRESULT STDMETHODCALLTYPE f_name(IShellFolder *t, LPCITEMIDLIST l, DWORD flags, LPSTRRET out)
{
    char p[MAX_PATH];
    if (!out)
        return E_POINTER;
    if (is_mycomp(F(t), l)) {
        if (flags & SHGDN_FORPARSING)
            strncpy_(p, MYCOMP_ITEM, sizeof p);
        else
            mycomp_name(p, sizeof p);
    } else if (!rel_path(F(t), l, p)) {
        /* the desktop itself */
        if (flags & SHGDN_FORPARSING)
            SHGetPathFromIDListA(l, p);
        else
            strncpy_(p, "Desktop", sizeof p);
    } else if (cpanel_item(p) >= 0) {           /* the name, whatever the flags */
        cpanel_name(cpanel_item(p), p, sizeof p);
    } else if (!(flags & SHGDN_FORPARSING) && path_is_drive(p)) {
        drive_name(p, p, sizeof p);
    } else if (!(flags & SHGDN_FORPARSING) || (flags & SHGDN_INFOLDER)) {
        const char *n = path_leaf(p);
        memmove(p, n, strlen(n) + 1);
    }
    out->uType = STRRET_CSTR;
    strncpy_(out->cStr, p, sizeof out->cStr);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE f_setname(IShellFolder *t, HWND h, LPCITEMIDLIST l, LPCOLESTR n, DWORD f,
                                           LPITEMIDLIST *out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}

static const IShellFolderVtbl folder_vt = {
    f_qi, f_addref, f_release, f_parse, f_enum, f_bind, f_bindstorage, f_compare, f_view, f_attrs, f_ui,
    f_name, f_setname,
};

EXPORT HRESULT WINAPI SHGetDesktopFolder(IShellFolder **f)
{
    if (!f)
        return E_INVALIDARG;
    return folder_new("", &IID_IShellFolder, (void **)f);
}
