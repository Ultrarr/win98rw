/* VERSION.DLL for win98rw: file version information.
 *
 * GetFileVersionInfo reads the RT_VERSION resource of a PE file without
 * loading it: the resource directory is walked in the file itself. The
 * block is the 32-bit VS_VERSIONINFO layout (each node: WORD length, WORD
 * value length, WORD type, a UTF-16 key, padding to 4, the value, then the
 * children). VerQueryValueA answers "\", "\VarFileInfo\Translation" and
 * "\StringFileInfo\<lang><cp>\<name>"; strings are handed out in ANSI,
 * converted into the spare room after the block (GetFileVersionInfoSize
 * asks for twice the resource size, as Windows does). A 16-bit (NE) file
 * reports no version information.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"
#include <winver.h>
#include "../lib/ahead.h"

#define malloc mem_alloc_raw
#define free mem_free
#include "../../tools/drvinst/szdd.c"
#undef malloc
#undef free

/* a bare file name is looked for the way LoadLibrary looks (programs ask
 * for "DDRAW.DLL" to learn the DirectX version) */
/* wait: the program called (DLL_WAITS), others may run while the disk reads.
 * full: the file that was opened, as f_read's name for it. */
struct vfile { HANDLE h; int wait; char full[MAX_PATH]; };

static HANDLE f_open(struct vfile *v, LPCSTR path, int wait)
{
    file_ahead(wait, path, 0, 1024);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    int bare = path != NULL;
    for (const char *p = path; bare && *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            bare = 0;
    if (h == INVALID_HANDLE_VALUE && bare && SearchPathA(NULL, path, NULL, sizeof v->full, v->full, NULL))
        h = CreateFileA(v->full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    else
        v->full[0] = 0;
    if (!v->full[0] && path)
        lstrcpynA(v->full, path, sizeof v->full);
    v->wait = wait && v->full[0];
    return v->h = h;
}

static int f_read(struct vfile *v, u32 pos, void *d, u32 n)
{
    DWORD got;
    HANDLE h = v->h;
    file_ahead(v->wait, v->full, pos, n);
    return SetFilePointer(h, (LONG)pos, NULL, FILE_BEGIN) == pos && ReadFile(h, d, n, &got, NULL) && got == n;
}

/* the RT_VERSION resource: its file offset and size; 0 if none */
static int find_version(struct vfile *h, u32 *off, u32 *size)
{
    IMAGE_DOS_HEADER mz;
    IMAGE_NT_HEADERS32 nt;
    if (!f_read(h, 0, &mz, sizeof mz) || mz.e_magic != IMAGE_DOS_SIGNATURE ||
        !f_read(h, (u32)mz.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE)
        return 0;
    IMAGE_DATA_DIRECTORY dd = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
    if (!dd.VirtualAddress)
        return 0;
    /* the section holding the resources: RVA -> file offset */
    u32 sec = (u32)mz.e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
    u32 rbase = 0, rva0 = 0;
    for (int i = 0; i < nt.FileHeader.NumberOfSections; i++) {
        IMAGE_SECTION_HEADER s;
        if (!f_read(h, sec + (u32)i * sizeof s, &s, sizeof s))
            return 0;
        u32 vs = s.Misc.VirtualSize ? s.Misc.VirtualSize : s.SizeOfRawData;
        if (dd.VirtualAddress >= s.VirtualAddress && dd.VirtualAddress < s.VirtualAddress + vs) {
            rbase = s.PointerToRawData + (dd.VirtualAddress - s.VirtualAddress);
            rva0 = dd.VirtualAddress;
            break;
        }
    }
    if (!rbase)
        return 0;
    /* three levels: type, name, language; take the first at each level
     * below RT_VERSION */
    u32 dir = 0;
    for (int level = 0; level < 3; level++) {
        IMAGE_RESOURCE_DIRECTORY d;
        if (!f_read(h, rbase + dir, &d, sizeof d))
            return 0;
        u32 n = d.NumberOfNamedEntries + d.NumberOfIdEntries, next = ~0u;
        for (u32 i = 0; i < n; i++) {
            IMAGE_RESOURCE_DIRECTORY_ENTRY e;
            if (!f_read(h, rbase + dir + sizeof d + i * sizeof e, &e, sizeof e))
                return 0;
            if (level == 0 && (e.Name & 0x80000000u || (e.Name & 0xFFFF) != (u32)(ULONG_PTR)RT_VERSION))
                continue;
            next = e.OffsetToData;
            break;
        }
        if (next == ~0u)
            return 0;
        if (level < 2) {
            if (!(next & 0x80000000u))
                return 0;
            dir = next & 0x7FFFFFFF;
        } else {
            IMAGE_RESOURCE_DATA_ENTRY de;
            if ((next & 0x80000000u) || !f_read(h, rbase + next, &de, sizeof de))
                return 0;
            *off = rbase + (de.OffsetToData - rva0);
            *size = de.Size;
            return de.Size >= 6;
        }
    }
    return 0;
}

EXPORT DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR path, LPDWORD handle)
{
    int wait = DLL_WAITS();
    if (handle)
        *handle = 0;
    struct vfile v;
    HANDLE h = f_open(&v, path, wait);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u32 off, size;
    int ok = find_version(&v, &off, &size);
    CloseHandle(h);
    if (!ok) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0;
    }
    return size * 2 + 16;
}

EXPORT BOOL WINAPI GetFileVersionInfoA(LPCSTR path, DWORD handle, DWORD len, LPVOID data)
{
    int wait = DLL_WAITS();
    struct vfile v;
    HANDLE h = f_open(&v, path, wait);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;
    u32 off, size;
    int ok = find_version(&v, &off, &size);
    if (ok) {
        u32 n = size < len ? size : len;
        ok = f_read(&v, off, data, n);
        if (ok && len > n)
            memset((u8 *)data + n, 0, len - n);
    }
    CloseHandle(h);
    if (!ok)
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
    return ok;
}

EXPORT DWORD WINAPI GetFileVersionInfoSizeW(LPCWSTR path, LPDWORD handle)
{
    char a[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, path, -1, a, sizeof a, NULL, NULL);
    return GetFileVersionInfoSizeA(a, handle);
}
EXPORT BOOL WINAPI GetFileVersionInfoW(LPCWSTR path, DWORD handle, DWORD len, LPVOID data)
{
    char a[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, path, -1, a, sizeof a, NULL, NULL);
    return GetFileVersionInfoA(a, handle, len, data);
}

/* ---------------------------------------------------- VerQueryValue */

struct node {
    const u8 *p, *value, *kids, *end;
    u16 vlen, type;
    const WCHAR *key;
};

/* Padding belongs to the resource. Its caller's buffer can start on
 * a WORD boundary, as it does for a Win16 display driver's query. */
static const u8 *align_node(const u8 *start, const u8 *p)
{
    return start + (((u32)(p - start) + 3) & ~3u);
}

static int node_at(const u8 *p, const u8 *limit, struct node *n)
{
    if (p + 6 > limit)
        return 0;
    u16 len = *(const u16 *)p;
    if (len < 6 || p + len > limit)
        return 0;
    n->p = p;
    n->end = p + len;
    n->vlen = ((const u16 *)p)[1];
    n->type = ((const u16 *)p)[2];
    n->key = (const WCHAR *)(p + 6);
    const WCHAR *k = n->key;
    while ((const u8 *)k < n->end && *k)
        k++;
    n->value = align_node(p, (const u8 *)(k + 1));
    u32 vbytes = n->type == 1 ? n->vlen * 2u : n->vlen;
    const u8 *kids = align_node(p, n->value + vbytes);
    n->kids = kids < n->end ? kids : n->end;
    return 1;
}

static int key_is(const WCHAR *k, const char *s, int n)
{
    for (int i = 0; i < n; i++, k++) {
        WCHAR a = *k, b = (u8)s[i];
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b)
            return 0;
    }
    return *k == 0;
}

EXPORT BOOL WINAPI VerQueryValueA(LPCVOID block, LPCSTR sub, LPVOID *out, PUINT outlen)
{
    const u8 *base = block;
    struct node n;
    if (!block || !node_at(base, base + *(const u16 *)base, &n))
        return FALSE;
    const u8 *blockend = n.end;
    const char *s = sub ? sub : "";
    for (;;) {
        while (*s == '\\')
            s++;
        if (!*s)
            break;
        int len = 0;
        while (s[len] && s[len] != '\\')
            len++;
        struct node c;
        const u8 *p = n.kids;
        int found = 0;
        while (p < n.end && node_at(p, n.end, &c)) {
            if (key_is(c.key, s, len)) {
                found = 1;
                break;
            }
            p = align_node(c.p, c.end);
        }
        if (!found)
            return FALSE;
        n = c;
        s += len;
    }
    if (n.p == base) {                      /* "\": VS_FIXEDFILEINFO */
        if (n.vlen < sizeof(VS_FIXEDFILEINFO))
            return FALSE;
        *out = (LPVOID)n.value;
        if (outlen)
            *outlen = sizeof(VS_FIXEDFILEINFO);
        return TRUE;
    }
    if (n.type != 1) {                      /* binary (Translation) */
        *out = (LPVOID)n.value;
        if (outlen)
            *outlen = n.vlen;
        return TRUE;
    }
    /* a string: convert into the spare room after the block */
    u8 *spare = (u8 *)blockend + (n.value - base);  /* same offset, mirrored */
    int k = WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)n.value, n.vlen ? n.vlen : 1, (LPSTR)spare,
                                (int)n.vlen * 2 + 2, NULL, NULL);
    if (k <= 0 || (n.vlen && spare[k - 1])) {
        spare[k > 0 ? k : 0] = 0;
        k++;
    }
    *out = spare;
    if (outlen)
        *outlen = (UINT)(k > 0 ? k - 1 : 0);
    return TRUE;
}

EXPORT BOOL WINAPI VerQueryValueW(LPCVOID block, LPCWSTR sub, LPVOID *out, PUINT outlen)
{
    char a[256];
    WideCharToMultiByte(CP_ACP, 0, sub, -1, a, sizeof a, NULL, NULL);
    const u8 *base = block;
    struct node n;
    if (!node_at(base, base + *(const u16 *)base, &n))
        return FALSE;
    /* the same walk, but strings stay UTF-16 */
    const char *s = a;
    for (;;) {
        while (*s == '\\')
            s++;
        if (!*s)
            break;
        int len = 0;
        while (s[len] && s[len] != '\\')
            len++;
        struct node c;
        const u8 *p = n.kids;
        int found = 0;
        while (p < n.end && node_at(p, n.end, &c)) {
            if (key_is(c.key, s, len)) {
                found = 1;
                break;
            }
            p = align_node(c.p, c.end);
        }
        if (!found)
            return FALSE;
        n = c;
        s += len;
    }
    *out = (LPVOID)n.value;
    if (outlen)
        *outlen = n.p == base ? sizeof(VS_FIXEDFILEINFO) : n.vlen;
    return TRUE;
}

/* ------------------------------------------------------------ others */

static const struct { WORD id; const char *name; } langs[] = {
    { 0x0409, "English (United States)" }, { 0x0809, "English (United Kingdom)" },
    { 0x0419, "Russian" }, { 0x0407, "German" }, { 0x040C, "French" }, { 0x0410, "Italian" },
    { 0x040A, "Spanish" }, { 0x0411, "Japanese" }, { 0x0000, "Language Neutral" },
};

EXPORT DWORD WINAPI VerLanguageNameA(DWORD lang, LPSTR s, DWORD n)
{
    const char *name = "Unknown language";
    for (unsigned i = 0; i < sizeof langs / sizeof langs[0]; i++)
        if (langs[i].id == (WORD)lang)
            name = langs[i].name;
    if (s && n)
        strncpy_(s, name, n);
    return strlen(name);
}

/* VerFindFile: where an installer should put a file (dest: the program's
 * folder, the system folder for a shared file) and where a copy is now
 * (cur: the system folder, the Windows folder or the program's folder,
 * the first that has it; empty when none). InstallShield 5 asks it while
 * it sets up its uninstaller. */
static int ver_put(LPSTR out, PUINT len, const char *s)
{
    UINT n = (UINT)strlen(s) + 1, room = *len;
    *len = n;
    if (!out || room < n) {
        if (out && room)
            out[0] = 0;
        return VFF_BUFFTOOSMALL;
    }
    memcpy(out, s, n);
    return 0;
}

static int has_file(const char *dir, LPCSTR name)
{
    char p[MAX_PATH];
    size_t n = strlen(dir);
    if (!n || n + strlen(name) + 2 > sizeof p)
        return 0;
    memcpy(p, dir, n);
    if (p[n - 1] != '\\')
        p[n++] = '\\';
    memcpy(p + n, name, strlen(name) + 1);
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

EXPORT DWORD WINAPI VerFindFileA(DWORD flags, LPSTR name, LPSTR windir, LPSTR appdir,
                                 LPSTR cur, PUINT curlen, LPSTR dest, PUINT destlen)
{
    char sys[MAX_PATH], win[MAX_PATH];
    GetSystemDirectoryA(sys, sizeof sys);
    if (windir && *windir)
        strncpy_(win, windir, sizeof win);
    else
        GetWindowsDirectoryA(win, sizeof win);
    const char *app = appdir ? appdir : "";
    const char *d = flags & VFFF_ISSHAREDFILE ? sys : app;
    const char *c = "";
    if (name && *name) {
        if (has_file(sys, name))
            c = sys;
        else if (has_file(win, name))
            c = win;
        else if (has_file(app, name))
            c = app;
    }
    DWORD r = 0;
    if (*c && lstrcmpiA(c, d))
        r |= VFF_CURNEDEST;
    r |= ver_put(cur, curlen, c);
    r |= ver_put(dest, destlen, d);
    return r;
}

/* the fixed version of a file and its first language/code page; 0 when
 * it has no version information */
static int file_ver(const char *path, VS_FIXEDFILEINFO *fi, DWORD *langcp)
{
    DWORD hd, n = GetFileVersionInfoSizeA(path, &hd);
    if (!n)
        return 0;
    void *b = mem_alloc_raw(n);
    int ok = 0;
    if (b && GetFileVersionInfoA(path, 0, n, b)) {
        VS_FIXEDFILEINFO *f;
        DWORD *t;
        UINT l;
        if (VerQueryValueA(b, "\\", (LPVOID *)&f, &l) && l >= sizeof *f) {
            *fi = *f;
            ok = 1;
        }
        *langcp = VerQueryValueA(b, "\\VarFileInfo\\Translation", (LPVOID *)&t, &l) && l >= 4 ? *t : 0;
    }
    mem_free(b);
    return ok;
}

static void join(char *out, const char *dir, const char *name)
{
    size_t n = dir ? strlen(dir) : 0;
    if (n + strlen(name) + 2 > MAX_PATH) {
        out[0] = 0;
        return;
    }
    memcpy(out, dir, n);
    if (n && out[n - 1] != '\\' && out[n - 1] != ':')
        out[n++] = '\\';
    memcpy(out + n, name, strlen(name) + 1);
}

/* the source file, expanded when COMPRESS.EXE packed it, written to a new
 * temporary file in the destination directory */
static DWORD copy_to_temp(const char *src, const char *destdir, char *tmp)
{
    HANDLE f = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return VIF_CANNOTREADSRC;
    DWORD hi = 0, n = GetFileSize(f, &hi), got = 0;
    u8 *b = n != INVALID_FILE_SIZE && !hi && n < (64u << 20) ? mem_alloc_raw(n + 1) : NULL;
    int ok = b && ReadFile(f, b, n, &got, NULL) && got == n;
    CloseHandle(f);
    if (!ok) {
        mem_free(b);
        return b ? VIF_CANNOTREADSRC : VIF_OUTOFMEMORY;
    }
    if (szdd_is(b, n)) {
        unsigned char *x;
        unsigned long xn;
        if (szdd_expand(b, n, &x, &xn)) {
            mem_free(b);
            return VIF_CANNOTREADSRC;
        }
        mem_free(b);
        b = x;
        n = (DWORD)xn;
    }
    DWORD r = 0;
    if (!GetTempFileNameA(destdir, "VER", 0, tmp))
        r = VIF_CANNOTCREATE;
    else {
        HANDLE o = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD put = 0;
        if (o == INVALID_HANDLE_VALUE)
            r = VIF_CANNOTCREATE;
        else {
            if (!WriteFile(o, b, n, &put, NULL) || put != n)
                r = VIF_OUTOFSPACE;
            CloseHandle(o);
        }
        if (r)
            DeleteFileA(tmp);
    }
    mem_free(b);
    return r;
}

/* VerInstallFile: copies (and expands) the source into a temporary file
 * in the destination directory, compares it with the file there or in
 * the current directory, and unless the existing file is newer or of
 * another language, code page or type (or VIFF_FORCEINSTALL) puts it in
 * place under its destination name; otherwise the temporary file stays
 * and its name is returned with VIF_TEMPFILE. A second call with
 * VIFF_FORCEINSTALL and that name in tmp installs the temporary file. */
EXPORT DWORD WINAPI VerInstallFileA(DWORD flags, LPSTR srcname, LPSTR destname, LPSTR srcdir,
                                    LPSTR destdir, LPSTR curdir, LPSTR tmpfile, PUINT tmplen)
{
    char src[MAX_PATH], dst[MAX_PATH], cur[MAX_PATH], tmp[MAX_PATH], tname[MAX_PATH];
    if (!srcname || !destname || !destdir || !tmplen)
        return VIF_ACCESSVIOLATION;
    join(src, srcdir, srcname);
    join(dst, destdir, destname);
    cur[0] = 0;
    if (curdir && *curdir)
        join(cur, curdir, destname);
    DWORD r = 0;
    if (flags & VIFF_FORCEINSTALL && tmpfile && *tmpfile && *tmplen) {
        join(tmp, destdir, tmpfile);     /* the earlier call's temporary file */
        if (GetFileAttributesA(tmp) == INVALID_FILE_ATTRIBUTES)
            return VIF_CANNOTREADSRC;
    } else {
        r = copy_to_temp(src, destdir, tmp);
        if (r)
            return r;
    }
    const char *old = cur[0] && GetFileAttributesA(cur) != INVALID_FILE_ATTRIBUTES ? cur
                    : GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES ? dst : NULL;
    if (old) {
        VS_FIXEDFILEINFO a, b;
        DWORD la = 0, lb = 0;
        int ha = file_ver(old, &a, &la), hb = file_ver(tmp, &b, &lb);
        if (ha && hb) {
            if (a.dwFileVersionMS > b.dwFileVersionMS ||
                (a.dwFileVersionMS == b.dwFileVersionMS && a.dwFileVersionLS > b.dwFileVersionLS))
                r |= VIF_SRCOLD;
            if (a.dwFileType != b.dwFileType || a.dwFileSubtype != b.dwFileSubtype)
                r |= VIF_DIFFTYPE;
        }
        if (la && lb && LOWORD(la) != LOWORD(lb))
            r |= VIF_DIFFLANG;
        if (la && lb && HIWORD(la) != HIWORD(lb))
            r |= VIF_DIFFCODEPG;
    }
    /* the temporary file's name, without its directory */
    const char *base = tmp;
    for (const char *p = tmp; *p; p++)
        if (*p == '\\' || *p == ':')
            base = p + 1;
    lstrcpyA(tname, base);
    if (r && !(flags & VIFF_FORCEINSTALL)) {
        r |= VIF_TEMPFILE;
        if (tmpfile && *tmplen > strlen(tname))
            lstrcpyA(tmpfile, tname);
        else {
            if (tmpfile && *tmplen)
                tmpfile[0] = 0;
            r |= VIF_BUFFTOOSMALL;
        }
        *tmplen = (UINT)strlen(tname) + 1;
        return r;
    }
    r = 0;
    if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES) {
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileA(dst)) {
            r = VIF_TEMPFILE | VIF_FILEINUSE;
            if (tmpfile && *tmplen > strlen(tname))
                lstrcpyA(tmpfile, tname);
            *tmplen = (UINT)strlen(tname) + 1;
            return r;
        }
    }
    if (!MoveFileA(tmp, dst)) {
        DeleteFileA(tmp);
        return VIF_CANNOTRENAME;
    }
    if (cur[0] && lstrcmpiA(cur, dst) && !(flags & VIFF_DONTDELETEOLD) &&
        GetFileAttributesA(cur) != INVALID_FILE_ATTRIBUTES && !DeleteFileA(cur))
        r |= VIF_CANNOTDELETE;
    if (tmpfile && *tmplen)
        tmpfile[0] = 0;
    *tmplen = 0;
    return r;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
