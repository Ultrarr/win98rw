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
 * hands out its own block as it is, as on Windows 98 SE: no type word,
 * ANSI keys and strings (docs/cleanroom/file-versions.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/szddfile.h"
#include <winver.h>
#include "../lib/ahead.h"

static HANDLE open_read(const char *path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

/* a bare file name is looked for the way LoadLibrary looks (programs ask
 * for "DDRAW.DLL" to learn the DirectX version) */
/* wait: the program called (DLL_WAITS), others may run while the disk reads.
 * full: the file that was opened, as f_read's name for it. */
struct vfile { HANDLE h; int wait; char full[MAX_PATH]; };

static HANDLE f_open(struct vfile *v, LPCSTR path, int wait)
{
    file_ahead(wait, path, 0, 1024);
    v->h = open_read(path);
    v->full[0] = 0;
    if (v->h == INVALID_HANDLE_VALUE && path && path_base(path) == path &&
        SearchPathA(NULL, path, NULL, sizeof v->full, v->full, NULL))
        v->h = open_read(v->full);
    if (!v->full[0] && path)
        lstrcpynA(v->full, path, sizeof v->full);
    v->wait = wait && v->full[0];
    return v->h;
}

static int f_read(struct vfile *v, u32 pos, void *d, u32 n)
{
    DWORD got;
    HANDLE h = v->h;
    file_ahead(v->wait, v->full, pos, n);
    return SetFilePointer(h, (LONG)pos, NULL, FILE_BEGIN) == pos && ReadFile(h, d, n, &got, NULL) && got == n;
}

/* the RT_VERSION resource of an NE file, whose header is at ne; its size is
 * the block's own length, as SE gives it */
static int ne_version(struct vfile *h, u32 ne, u32 *off, u32 *size)
{
    u16 tab[2], shift, type[4], res[6], len;
    if (!f_read(h, ne + 0x24, tab, sizeof tab) || tab[0] == tab[1] ||   /* resources, resident names */
        !f_read(h, ne + tab[0], &shift, sizeof shift) || shift > 15)
        return 0;
    u32 p = ne + tab[0] + 2, end = ne + tab[1];
    while (p < end && f_read(h, p, type, sizeof type) && type[0]) {
        p += sizeof type;
        if (type[0] == (0x8000 | (u16)(ULONG_PTR)RT_VERSION) && type[1]) {
            if (!f_read(h, p, res, sizeof res))
                return 0;
            *off = (u32)res[0] << shift;
            if (!f_read(h, *off, &len, sizeof len) || len < 6 || len > (u32)res[1] << shift)
                return 0;
            *size = len;
            return 1;
        }
        p += type[1] * (u32)sizeof res;
    }
    return 0;
}

/* the RT_VERSION resource: its file offset and size; 0 if none */
static int find_version(struct vfile *h, u32 *off, u32 *size, int *narrow)
{
    IMAGE_DOS_HEADER mz;
    IMAGE_NT_HEADERS32 nt;
    u16 sig;
    *narrow = 0;
    if (!f_read(h, 0, &mz, sizeof mz) || mz.e_magic != IMAGE_DOS_SIGNATURE ||
        !f_read(h, (u32)mz.e_lfanew, &sig, sizeof sig))
        return 0;
    if (sig == IMAGE_OS2_SIGNATURE) {
        *narrow = 1;
        return ne_version(h, (u32)mz.e_lfanew, off, size);
    }
    if (!f_read(h, (u32)mz.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE)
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

/* path's version resource: the open file, where it is and how long */
static BOOL open_version(struct vfile *v, LPCSTR path, int wait, u32 *off, u32 *size, int *narrow)
{
    if (f_open(v, path, wait) == INVALID_HANDLE_VALUE)
        return FALSE;
    if (find_version(v, off, size, narrow))
        return TRUE;
    CloseHandle(v->h);
    SetLastError(*narrow ? ERROR_BAD_PATHNAME : ERROR_RESOURCE_DATA_NOT_FOUND);     /* SE's for an NE file */
    return FALSE;
}

EXPORT DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR path, LPDWORD handle)
{
    struct vfile v;
    u32 off, size;
    int narrow;
    if (handle)
        *handle = 0;
    if (!open_version(&v, path, DLL_WAITS(), &off, &size, &narrow))
        return 0;
    CloseHandle(v.h);
    return narrow ? size : size * 2 + 16;
}

EXPORT BOOL WINAPI GetFileVersionInfoA(LPCSTR path, DWORD handle, DWORD len, LPVOID data)
{
    struct vfile v;
    u32 off, size;
    int narrow;
    if (!open_version(&v, path, DLL_WAITS(), &off, &size, &narrow))
        return FALSE;
    u32 n = size < len ? size : len;
    BOOL ok = f_read(&v, off, data, n);
    CloseHandle(v.h);
    if (ok)
        memset((u8 *)data + n, 0, len - n);
    else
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
    const void *key;            /* UTF-16, or ANSI in a 16-bit block */
};

/* a block from an NE file: the root's key is ANSI and follows the two lengths */
static int is_narrow(const u8 *base) { return !memcmp(base + 4, "VS_VERSION_INFO", 16); }

/* Padding belongs to the resource. Its caller's buffer can start on
 * a WORD boundary, as it does for a Win16 display driver's query. */
static const u8 *align_node(const u8 *start, const u8 *p)
{
    return start + (((u32)(p - start) + 3) & ~3u);
}

static int node_at(const u8 *p, const u8 *limit, int narrow, struct node *n)
{
    if (p + 6 > limit)
        return 0;
    u16 len = *(const u16 *)p;
    if (len < 6 || p + len > limit)
        return 0;
    n->p = p;
    n->end = p + len;
    n->vlen = ((const u16 *)p)[1];
    if (narrow) {
        const u8 *a = p + 4;
        n->type = 0;                        /* values are bytes, strings too */
        n->key = a;
        while (a < n->end && *a)
            a++;
        n->value = align_node(p, a + 1);
    } else {
        const WCHAR *k = (const WCHAR *)(p + 6);
        n->type = ((const u16 *)p)[2];
        n->key = k;
        while ((const u8 *)k < n->end && *k)
            k++;
        n->value = align_node(p, (const u8 *)(k + 1));
    }
    u32 vbytes = n->type == 1 ? n->vlen * 2u : n->vlen;
    const u8 *kids = align_node(p, n->value + vbytes);
    n->kids = kids < n->end ? kids : n->end;
    return 1;
}

static int key_is(const void *key, int narrow, const char *s, int n)
{
    for (int i = 0; i <= n; i++) {
        WCHAR a = narrow ? ((const u8 *)key)[i] : ((const WCHAR *)key)[i], b = i < n ? (u8)s[i] : 0;
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b)
            return 0;
    }
    return 1;
}

/* the node that sub ("\\StringFileInfo\\040904E4\\...") names, from the block's root */
static int find_node(const u8 *base, const char *s, struct node *n)
{
    if (!base)
        return 0;
    int narrow = is_narrow(base);
    if (!node_at(base, base + *(const u16 *)base, narrow, n))
        return 0;
    for (;;) {
        while (*s == '\\')
            s++;
        if (!*s)
            return 1;
        int len = 0;
        while (s[len] && s[len] != '\\')
            len++;
        const u8 *p = n->kids, *end = n->end;
        do {
            if (p >= end || !node_at(p, end, narrow, n))
                return 0;
            p = align_node(n->p, n->end);
        } while (!key_is(n->key, narrow, s, len));
        s += len;
    }
}

EXPORT BOOL WINAPI VerQueryValueA(LPCVOID block, LPCSTR sub, LPVOID *out, PUINT outlen)
{
    const u8 *base = block;
    struct node n;
    if (!find_node(base, sub ? sub : "", &n))
        return FALSE;
    UINT len = n.vlen;
    *out = (LPVOID)n.value;
    if (n.p == base) {                      /* "\": VS_FIXEDFILEINFO */
        len = sizeof(VS_FIXEDFILEINFO);
        if (n.vlen < len)
            return FALSE;
    } else if (n.type == 1) {               /* a string, not binary (Translation) */
        /* converted into the spare room after the block: same offset, mirrored */
        u8 *spare = (u8 *)base + *(const u16 *)base + (n.value - base);
        int k = WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)n.value, n.vlen ? n.vlen : 1, (LPSTR)spare,
                                    (int)n.vlen * 2 + 2, NULL, NULL);
        if (k <= 0 || (n.vlen && spare[k - 1])) {
            spare[k > 0 ? k : 0] = 0;
            k++;
        }
        *out = spare;
        len = (UINT)(k > 0 ? k - 1 : 0);
    }
    if (outlen)
        *outlen = len;
    return TRUE;
}

/* the same, but strings stay UTF-16 */
EXPORT BOOL WINAPI VerQueryValueW(LPCVOID block, LPCWSTR sub, LPVOID *out, PUINT outlen)
{
    char a[256];
    a[0] = 0;
    if (block && is_narrow(block)) {        /* its strings are not UTF-16 */
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    WideCharToMultiByte(CP_ACP, 0, sub, -1, a, sizeof a, NULL, NULL);
    struct node n;
    if (!find_node(block, a, &n))
        return FALSE;
    *out = (LPVOID)n.value;
    if (outlen)
        *outlen = n.p == block ? sizeof(VS_FIXEDFILEINFO) : n.vlen;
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

static int exists(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

static int has_file(const char *dir, LPCSTR name)
{
    char p[MAX_PATH];
    join(p, dir, name);
    DWORD a = *dir ? GetFileAttributesA(p) : INVALID_FILE_ATTRIBUTES;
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

/* the source file, expanded when COMPRESS.EXE packed it, written to a new
 * temporary file in the destination directory */
static DWORD copy_to_temp(const char *src, const char *destdir, char *tmp)
{
    HANDLE f = open_read(src);
    if (f == INVALID_HANDLE_VALUE)
        return VIF_CANNOTREADSRC;
    u8 *b;
    DWORD n, put = 0, r = 0;
    int packed, e = read_expanded(f, 64u << 20, &b, &n, &packed);
    CloseHandle(f);
    if (e)
        return e == FILE_MEMORY ? VIF_OUTOFMEMORY : VIF_CANNOTREADSRC;
    if (!GetTempFileNameA(destdir, "VER", 0, tmp))
        r = VIF_CANNOTCREATE;
    else {
        HANDLE o = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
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
    char src[MAX_PATH], dst[MAX_PATH], cur[MAX_PATH], tmp[MAX_PATH];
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
        if (!exists(tmp))
            return VIF_CANNOTREADSRC;
    } else {
        r = copy_to_temp(src, destdir, tmp);
        if (r)
            return r;
    }
    const char *old = cur[0] && exists(cur) ? cur
                    : exists(dst) ? dst : NULL;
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
    const char *tname = path_base(tmp);
    if (r && !(flags & VIFF_FORCEINSTALL)) {
        r |= VIF_TEMPFILE;
        if (ver_put(tmpfile, tmplen, tname))
            r |= VIF_BUFFTOOSMALL;
        return r;
    }
    r = 0;
    if (exists(dst)) {
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileA(dst)) {
            ver_put(tmpfile, tmplen, tname);
            return VIF_TEMPFILE | VIF_FILEINUSE;
        }
    }
    if (!MoveFileA(tmp, dst)) {
        DeleteFileA(tmp);
        return VIF_CANNOTRENAME;
    }
    if (cur[0] && lstrcmpiA(cur, dst) && !(flags & VIFF_DONTDELETEOLD) &&
        exists(cur) && !DeleteFileA(cur))
        r |= VIF_CANNOTDELETE;
    if (tmpfile && *tmplen)
        tmpfile[0] = 0;
    *tmplen = 0;
    return r;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
