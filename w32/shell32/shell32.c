/* SHELL32.DLL for win98rw: the shell calls programs use without the
 * Explorer shell itself.
 *
 *  - ShellExecute(Ex), FindExecutable: programs run through CreateProcess;
 *    documents through the registry's file associations
 *    (HKCR\.ext -> class -> shell\<verb>\command, %1 is the file); a folder
 *    opens in the file manager (FM.EXE).
 *  - Drag and drop of files: DragAcceptFiles, DragQueryFile, DragFinish on
 *    the documented DROPFILES block.
 *  - Special folders (SHGetSpecialFolderPath/Location) under the Windows
 *    directory, laid out as Windows 98 does.
 *  - Item ID lists: ours hold the path as one item (cb, then the ANSI path
 *    with its 0), enough for SHGetPathFromIDList, SHBrowseForFolder and
 *    the IL* calls programs use to free and copy them.
 *  - SHGetFileInfo: display and type names, attributes, the standard
 *    folder/document/program icons.
 *  - SHFileOperation: copy, move, rename and delete of files and trees.
 *  - Shell_NotifyIcon: the notification area of SHELL.EXE, through
 *    WM_COPYDATA to its Shell_TrayWnd window, as on Windows 95/98; the
 *    icon goes over as a 16x16 copy.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"

HINSTANCE shell_inst;

/* --------------------------------------------------------- helpers */

static int is_program(const char *p)
{
    const char *e = path_ext(p);
    return e && (ieq(e, ".exe") || ieq(e, ".com") || ieq(e, ".bat") || ieq(e, ".pif"));
}

/* ------------------------------------------------------ associations */

int class_value(const char *key, char *out, unsigned n)
{
    LONG len = (LONG)n;
    return RegQueryValueA(HKEY_CLASSES_ROOT, key, out, &len) == ERROR_SUCCESS && out[0];
}

/* the command for verb on file: from the registry; 0 if none */
static int assoc_command(const char *file, const char *verb, char *cmd, unsigned n)
{
    const char *e = path_ext(file);
    char cls[128], key[256], def[64];
    if (!e || !class_value(e, cls, sizeof cls))
        return 0;
    if (!verb || !*verb) {
        snprintf_(key, sizeof key, "%s\\shell\\open\\command", cls);
        if (class_value(key, cmd, n))
            return 1;
        /* no "open": the class's default verb */
        snprintf_(key, sizeof key, "%s\\shell", cls);
        if (!class_value(key, def, sizeof def))
            return 0;
        verb = def;
    }
    snprintf_(key, sizeof key, "%s\\shell\\%s\\command", cls, verb);
    return class_value(key, cmd, n);
}

/* cmd with %1 (and %L) replaced by file, %* by params */
static void expand(char *out, unsigned n, const char *cmd, const char *file, const char *params)
{
    unsigned k = 0;
    int used = 0;
    for (const char *p = cmd; *p && k + 1 < n; p++) {
        if (*p == '%' && (p[1] == '1' || p[1] == 'L' || p[1] == 'l')) {
            for (const char *f = file; *f && k + 1 < n; f++)
                out[k++] = *f;
            used = 1;
            p++;
        } else if (*p == '%' && p[1] == '*') {
            for (const char *f = params ? params : ""; *f && k + 1 < n; f++)
                out[k++] = *f;
            p++;
        } else if (*p == '%' && p[1] >= '2' && p[1] <= '9') {
            p++;
        } else {
            out[k++] = *p;
        }
    }
    out[k] = 0;
    if (!used) {
        scat(out, " \"", n);
        scat(out, file, n);
        scat(out, "\"", n);
    }
}

static int run(const char *line, const char *dir, int show, HANDLE *proc)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = (WORD)show;
    char l[MAX_PATH * 2];
    strncpy_(l, line, sizeof l);
    if (!CreateProcessA(NULL, l, NULL, NULL, FALSE, 0, NULL, dir && *dir ? dir : NULL, &si, &pi)) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND ? SE_ERR_FNF : e == ERROR_PATH_NOT_FOUND ? SE_ERR_PNF :
               e == ERROR_NOT_ENOUGH_MEMORY ? SE_ERR_OOM : e == ERROR_BAD_EXE_FORMAT ? ERROR_BAD_FORMAT : SE_ERR_FNF;
    }
    if (proc)
        *proc = pi.hProcess;
    else
        CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 33;
}

/* the path of file: as given, or found in dir, or on PATH */
static int locate(const char *file, const char *dir, char *out, unsigned n)
{
    if (GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES) {
        strncpy_(out, file, n);
        return 1;
    }
    if (dir && *dir) {
        snprintf_(out, n, "%s\\%s", dir, file);
        if (GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    char *fp;
    return SearchPathA(NULL, file, NULL, n, out, &fp) != 0;
}

static int shell_exec(HWND h, const char *verb, const char *file, const char *params, const char *dir,
                      int show, HANDLE *proc)
{
    if (!file || !*file)
        return SE_ERR_FNF;
    char path[MAX_PATH], line[MAX_PATH * 2], cmd[MAX_PATH];
    if (!strncmp_i(file, "http:", 5) || !strncmp_i(file, "https:", 6) || !strncmp_i(file, "ftp:", 4) ||
        !strncmp_i(file, "mailto:", 7))
        return SE_ERR_NOASSOC;          /* no browser, no network */
    if (verb && *verb && !ieq(verb, "open") && !ieq(verb, "explore") && !ieq(verb, "edit") &&
        !ieq(verb, "print") && !ieq(verb, "play"))
        verb = NULL;
    if (!locate(file, dir, path, sizeof path)) {
        /* "notepad" without an extension */
        if (!path_ext(file)) {
            char f2[MAX_PATH];
            snprintf_(f2, sizeof f2, "%s.exe", file);
            if (locate(f2, dir, path, sizeof path))
                goto found;
        }
        return SE_ERR_FNF;
    }
found:
    if (path_is_link(path) && (!verb || ieq(verb, "open"))) {
        /* a shell link (link.c): its target, with its arguments and folder */
        struct lnk_info *l = mem_alloc(sizeof *l);
        int r = SE_ERR_FNF;
        if (l && lnk_get(path, l) && l->path[0])
            r = shell_exec(h, NULL, l->path, params && *params ? params : l->args, l->dir[0] ? l->dir : dir,
                           show == SW_SHOWNORMAL && l->show ? l->show : show, proc);
        mem_free(l);
        return r;
    }
    if (is_dir(path)) {
        snprintf_(line, sizeof line, "FM.EXE \"%s\"", path);
        return run(line, NULL, show, proc);
    }
    if (is_program(path) && (!verb || ieq(verb, "open"))) {
        snprintf_(line, sizeof line, "\"%s\"%s%s", path, params && *params ? " " : "", params ? params : "");
        return run(line, dir, show, proc);
    }
    if (!assoc_command(path, verb, cmd, sizeof cmd))
        return SE_ERR_NOASSOC;
    expand(line, sizeof line, cmd, path, params);
    return run(line, dir, show, proc);
}

EXPORT HINSTANCE WINAPI ShellExecuteA(HWND h, LPCSTR verb, LPCSTR file, LPCSTR params, LPCSTR dir, INT show)
{
    return (HINSTANCE)(INT_PTR)shell_exec(h, verb, file, params, dir, show, NULL);
}

/* SEE_MASK_IDLIST: what list l names, instead of a file */
static int idlist_exec(LPSHELLEXECUTEINFOA e, HANDLE *proc)
{
    char path[MAX_PATH], line[MAX_PATH];
    LPCITEMIDLIST l = e->lpIDList;
    if (SHGetPathFromIDListA(l, path))
        return shell_exec(e->hwnd, e->lpVerb, path, e->lpParameters, e->lpDirectory, e->nShow, proc);
    if (!l)
        return SE_ERR_FNF;
    pidl_path(l, "", path);
    int item = cpanel_item(path);
    if (!path[0])
        return run("FM.EXE", NULL, e->nShow, proc);     /* My Computer */
    if (item < 0)
        return SE_ERR_FNF;
    snprintf_(line, sizeof line, "CONTROL.EXE %s", item ? cpanel_page[item - 1] : "");
    return run(line, NULL, e->nShow, proc);
}

EXPORT BOOL WINAPI ShellExecuteExA(LPSHELLEXECUTEINFOA e)
{
    if (!e || e->cbSize < sizeof *e) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HANDLE p = NULL, *proc = (e->fMask & SEE_MASK_NOCLOSEPROCESS) ? &p : NULL;
    int r = (e->fMask & SEE_MASK_INVOKEIDLIST) == SEE_MASK_IDLIST
                ? idlist_exec(e, proc)
                : shell_exec(e->hwnd, e->lpVerb, e->lpFile, e->lpParameters, e->lpDirectory, e->nShow, proc);
    e->hInstApp = (HINSTANCE)(INT_PTR)r;
    e->hProcess = p;
    if (r <= 32) {
        SetLastError(r == SE_ERR_NOASSOC ? ERROR_NO_ASSOCIATION : ERROR_FILE_NOT_FOUND);
        if (!(e->fMask & SEE_MASK_FLAG_NO_UI) && r == SE_ERR_NOASSOC)
            MessageBoxA(e->hwnd, "There is no program associated with this file.", e->lpFile, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    return TRUE;
}

EXPORT HINSTANCE WINAPI FindExecutableA(LPCSTR file, LPCSTR dir, LPSTR out)
{
    char path[MAX_PATH], cmd[MAX_PATH];
    out[0] = 0;
    if (!locate(file, dir, path, sizeof path))
        return (HINSTANCE)SE_ERR_FNF;
    if (is_program(path)) {
        strncpy_(out, path, MAX_PATH);
        return (HINSTANCE)33;
    }
    if (!assoc_command(path, NULL, cmd, sizeof cmd))
        return (HINSTANCE)SE_ERR_NOASSOC;
    /* the program is the first word (quoted or not) */
    const char *p = cmd;
    unsigned k = 0;
    if (*p == '"') {
        for (p++; *p && *p != '"' && k + 1 < MAX_PATH; p++)
            out[k++] = *p;
    } else {
        for (; *p && *p != ' ' && k + 1 < MAX_PATH; p++)
            out[k++] = *p;
    }
    out[k] = 0;
    return (HINSTANCE)33;
}

EXPORT BOOL WINAPI ShellAboutA(HWND h, LPCSTR app, LPCSTR other, HICON icon)
{
    char t[512], cap[128];
    const char *hash = app ? strchr_(app, '#') : NULL;
    if (hash) {
        unsigned n = (unsigned)(hash - app) + 1;
        strncpy_(cap, app, n < sizeof cap ? n : sizeof cap);
        app = hash + 1;
    } else {
        snprintf_(cap, sizeof cap, "About %s", app ? app : "");
    }
    snprintf_(t, sizeof t, "%s\n\nwin98rw: a Windows 98 compatible system\n%s", app ? app : "", other ? other : "");
    MessageBoxA(h, t, cap, MB_OK | MB_ICONINFORMATION);
    return TRUE;
}

/* RestartDialog (ordinal 59, ANSI in Windows 98): the program's text in
 * front of the question, Yes ends Windows as `flags` (EWX_*) say; the
 * answer comes back. SETUPAPI and ADVPACK of installers ask it. */
int WINAPI RestartDialog(HWND h, LPCWSTR text, DWORD flags)
{
    LPCSTR prompt = (LPCSTR)text;       /* the headers know NT's */
    char q[256], cap[64], t[512];
    if (!LoadStringA(shell_inst, IDS_RESTART, q, sizeof q))
        q[0] = 0;
    if (!LoadStringA(shell_inst, IDS_RESTARTCAP, cap, sizeof cap))
        cap[0] = 0;
    snprintf_(t, sizeof t, "%s%s", prompt ? prompt : "", q);
    int r = MessageBoxA(h, t, cap, MB_YESNO | MB_ICONQUESTION);
    if (r == IDYES)
        ExitWindowsEx(flags, 0);
    return r;
}

/* --------------------------------------------------- drag and drop */

EXPORT void WINAPI DragAcceptFiles(HWND h, BOOL on)
{
    LONG ex = GetWindowLongA(h, GWL_EXSTYLE);
    SetWindowLongA(h, GWL_EXSTYLE, on ? ex | WS_EX_ACCEPTFILES : ex & ~WS_EX_ACCEPTFILES);
}

EXPORT UINT WINAPI DragQueryFileA(HDROP hd, UINT i, LPSTR buf, UINT n)
{
    DROPFILES *d = GlobalLock(hd);
    if (!d)
        return 0;
    UINT r = 0, k = 0;
    char a[MAX_PATH];
    const char *p = (const char *)d + d->pFiles, *name = NULL;
    if (d->fWide) {
        const WCHAR *w = (const WCHAR *)p;
        for (; *w && k != i; k++)
            w += wlen(w) + 1;
        if (*w) {
            WideCharToMultiByte(CP_ACP, 0, w, -1, a, sizeof a, NULL, NULL);
            name = a;
        }
    } else {
        for (; *p && k != i; k++)
            p += strlen(p) + 1;
        if (*p)
            name = p;
    }
    if (i == 0xFFFFFFFF)
        r = k;
    else if (name)
        r = strlen(buf && n ? strncpy_(buf, name, n) : name);
    GlobalUnlock(hd);
    return r;
}

EXPORT BOOL WINAPI DragQueryPoint(HDROP hd, LPPOINT pt)
{
    DROPFILES *d = GlobalLock(hd);
    if (!d)
        return FALSE;
    *pt = d->pt;
    BOOL nc = d->fNC;
    GlobalUnlock(hd);
    return !nc;
}

EXPORT void WINAPI DragFinish(HDROP hd) { GlobalFree(hd); }

/* ---------------------------------------------------- special folders */

static void windir(char *d, unsigned n)
{
    if (!GetWindowsDirectoryA(d, n) || !d[0])
        strncpy_(d, "C:\\WINDOWS", n);
    unsigned l = strlen(d);
    if (l && d[l - 1] == '\\')
        d[l - 1] = 0;
}

static int folder_path(int csidl, char *out, unsigned n, int create)
{
    static const struct { u8 id; const char *sub; } in_windows[] = {
        { CSIDL_DESKTOP, "Desktop" }, { CSIDL_DESKTOPDIRECTORY, "Desktop" },
        { CSIDL_PROGRAMS, "Start Menu\\Programs" }, { CSIDL_STARTMENU, "Start Menu" },
        { CSIDL_STARTUP, "Start Menu\\Programs\\StartUp" }, { CSIDL_RECENT, "Recent" },
        { CSIDL_SENDTO, "SendTo" }, { CSIDL_FAVORITES, "Favorites" }, { CSIDL_FONTS, "Fonts" },
        { CSIDL_TEMPLATES, "ShellNew" }, { CSIDL_APPDATA, "Application Data" }, { CSIDL_NETHOOD, "NetHood" },
        { CSIDL_PRINTHOOD, "PrintHood" }, { CSIDL_INTERNET_CACHE, "Temporary Internet Files" },
        { CSIDL_COOKIES, "Cookies" }, { CSIDL_HISTORY, "History" },
        { CSIDL_LOCAL_APPDATA, "Local Settings\\Application Data" },
        { CSIDL_COMMON_APPDATA, "All Users\\Application Data" },
        { CSIDL_COMMON_DESKTOPDIRECTORY, "All Users\\Desktop" },
        { CSIDL_COMMON_PROGRAMS, "All Users\\Start Menu\\Programs" },
        { CSIDL_COMMON_STARTMENU, "All Users\\Start Menu" },
        { CSIDL_COMMON_STARTUP, "All Users\\Start Menu\\Programs\\StartUp" },
    };
    char w[MAX_PATH];
    windir(w, sizeof w);
    switch (csidl & 0xFF) {
    case CSIDL_WINDOWS: strncpy_(out, w, n); return 1;
    case CSIDL_SYSTEM: snprintf_(out, n, "%s\\SYSTEM", w); return 1;
    case CSIDL_PERSONAL: snprintf_(out, n, "%c:\\My Documents", w[0]); break;
    case CSIDL_PROGRAM_FILES: snprintf_(out, n, "%c:\\Program Files", w[0]); break;
    case CSIDL_PROGRAM_FILES_COMMON: snprintf_(out, n, "%c:\\Program Files\\Common Files", w[0]); break;
    default: {
        unsigned i = 0;
        while (i < ARRAYSIZE(in_windows) && in_windows[i].id != (csidl & 0xFF))
            i++;
        if (i == ARRAYSIZE(in_windows))
            return 0;
        path_join(out, n, w, in_windows[i].sub);
    }
    }
    if (create || (csidl & CSIDL_FLAG_CREATE))
        make_dirs(out);
    return 1;
}

EXPORT BOOL WINAPI SHGetSpecialFolderPathA(HWND h, LPSTR out, int csidl, BOOL create)
{
    return folder_path(csidl, out, MAX_PATH, create);
}

EXPORT HRESULT WINAPI SHGetFolderPathA(HWND h, int csidl, HANDLE tok, DWORD f, LPSTR out)
{
    return folder_path(csidl, out, MAX_PATH, 0) ? S_OK : E_INVALIDARG;
}

/* ------------------------------------------------------ item ID lists */

/* ours: one SHITEMID holding the path, then the terminating 0 */
LPITEMIDLIST pidl_of_path(const char *path)
{
    unsigned l = strlen(path) + 1, cb = 2 + l;
    u8 *p = SHAlloc(cb + 2);
    if (!p)
        return NULL;
    *(u16 *)p = (u16)cb;
    memcpy(p + 2, path, l);
    *(u16 *)(p + cb) = 0;
    return (LPITEMIDLIST)p;
}

/* the items of a, then those of b */
static LPITEMIDLIST pidl_join(LPCITEMIDLIST a, LPCITEMIDLIST b)
{
    UINT na = ILGetSize(a) - 2, nb = ILGetSize(b);
    u8 *p = SHAlloc(na + nb);
    if (p) {
        memcpy(p, a, na);
        memcpy(p + na, b, nb);
    }
    return (LPITEMIDLIST)p;
}

LPITEMIDLIST pidl_of_cpanel(void)
{
    LPITEMIDLIST a = pidl_of_path(MYCOMP_ITEM), b = pidl_of_path(CPANEL_ITEM);
    LPITEMIDLIST r = a && b ? pidl_join(a, b) : NULL;
    SHFree(a);
    SHFree(b);
    return r;
}

/* The path the items of list l name together, starting in base: each is
 * a drive or a whole path, or a name in the folder before it (programs
 * also join lists themselves, item after item). "" is My Computer. The
 * number of items. */
int pidl_path(LPCITEMIDLIST l, const char *base, char *out)
{
    const u8 *p = (const u8 *)l;
    int n = 0;
    strncpy_(out, base, MAX_PATH);
    for (; p && *(const u16 *)p >= 3; p += *(const u16 *)p, n++) {
        char name[MAX_PATH];
        unsigned cb = *(const u16 *)p - 2u;
        strncpy_(name, (const char *)p + 2, cb < sizeof name ? cb : sizeof name);
        if (!strcmp_(name, MYCOMP_ITEM))
            out[0] = 0;
        else if (!out[0] || (name[0] && name[1] == ':') || (name[0] == '\\' && name[1] == '\\'))
            strncpy_(out, name, MAX_PATH);
        else
            path_add(out, name);
    }
    return n;
}

const char *const cpanel_page[CPANEL_PAGES] = { "display", "sound", "mouse", "drivers", "language", "joystick",
                                                "settings", "devices" };

int cpanel_item(const char *path)
{
    unsigned l = sizeof CPANEL_ITEM - 1;
    if (strncmp_i(path, CPANEL_ITEM, l))
        return -1;
    if (!path[l])
        return 0;
    for (int i = 0; path[l] == '\\' && i < CPANEL_PAGES; i++)
        if (!strcmp_(path + l + 1, cpanel_page[i]))
            return i + 1;
    return -1;
}

void cpanel_name(int item, char *out, unsigned n)
{
    if (!LoadStringA(shell_inst, (UINT)(IDS_CPANEL + item), out, (int)n))
        strncpy_(out, item ? cpanel_page[item - 1] : "Control Panel", n);
}

void mycomp_name(char *out, unsigned n)
{
    if (!LoadStringA(shell_inst, IDS_MYCOMP, out, (int)n))
        strncpy_(out, "My Computer", n);
}

/* "C:" or "C:\\" */
int path_is_drive(const char *p) { return p[0] && p[1] == ':' && (!p[2] || (p[2] == '\\' && !p[3])); }

/* A drive as Windows 98 shows it: "Diablo (D:)", the label with one capital
 * when it has no small letters; " (C:)" without a label. A floppy drive has
 * its own name, so nobody waits for its motor. */
void drive_name(const char *p, char *out, unsigned n)
{
    char root[4] = { (char)(p[0] & ~0x20), ':', '\\', 0 }, label[64], low[64];
    label[0] = 0;
    if (root[0] <= 'B') {
        if (!LoadStringA(shell_inst, IDS_FLOPPY, label, sizeof label))
            strncpy_(label, "Floppy (%c:)", sizeof label);
        snprintf_(out, n, label, root[0]);
        return;
    }
    UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS);
    if (!GetVolumeInformationA(root, label, sizeof label, NULL, NULL, NULL, NULL, 0))
        label[0] = 0;
    SetErrorMode(mode);
    strncpy_(low, label, sizeof low);
    CharUpperA(low);
    if (!strcmp_(low, label) && label[0])
        CharLowerA(label + 1);
    snprintf_(out, n, "%s (%c:)", label, root[0]);
}

/* the same with and without a disk in the drive, which is not asked */
DWORD drive_attrs(const char *p)
{
    char root[4] = { p[0], ':', '\\', 0 };
    UINT t = GetDriveTypeA(root);
    return SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSTEM | SFGAO_FILESYSANCESTOR | SFGAO_DROPTARGET |
           SFGAO_HASPROPSHEET | SFGAO_CANLINK | (t == DRIVE_REMOVABLE || t == DRIVE_CDROM ? SFGAO_REMOVABLE : 0);
}

EXPORT UINT WINAPI ILGetSize(LPCITEMIDLIST l)
{
    if (!l)
        return 0;
    const u8 *p = (const u8 *)l;
    UINT n = 0;
    while (*(const u16 *)(p + n))
        n += *(const u16 *)(p + n);
    return n + 2;
}

EXPORT LPVOID WINAPI SHAlloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
EXPORT void WINAPI SHFree(LPVOID p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
EXPORT void WINAPI ILFree(LPITEMIDLIST l) { SHFree(l); }
EXPORT LPITEMIDLIST WINAPI ILClone(LPCITEMIDLIST l)
{
    UINT n = ILGetSize(l);
    if (!n)
        return NULL;
    void *p = SHAlloc(n);
    if (p)
        memcpy(p, l, n);
    return p;
}
EXPORT LPITEMIDLIST WINAPI ILCombine(LPCITEMIDLIST a, LPCITEMIDLIST b)
{
    char pa[MAX_PATH], pb[MAX_PATH];
    if (!a || *(const u16 *)a == 0)
        return ILClone(b);
    if (!b || *(const u16 *)b == 0)
        return ILClone(a);
    pidl_path(a, "", pa);
    pidl_path(b, "", pb);
    if (cpanel_item(pa) == 0 || cpanel_item(pb) == 0)
        return pidl_join(a, b);
    if (!pa[0])
        return ILClone(b);          /* in My Computer: a drive */
    if (!SHGetPathFromIDListA(a, pa) || !SHGetPathFromIDListA(b, pb))
        return NULL;
    path_add(pa, pb);
    return pidl_of_path(pa);
}
EXPORT LPITEMIDLIST WINAPI ILFindLastID(LPCITEMIDLIST l)
{
    const u8 *p = (const u8 *)l, *last = p;
    if (!p)
        return NULL;
    while (*(const u16 *)p) {
        last = p;
        p += *(const u16 *)p;
    }
    return (LPITEMIDLIST)last;
}
EXPORT BOOL WINAPI ILRemoveLastID(LPITEMIDLIST l)
{
    u8 *p = (u8 *)ILFindLastID(l);
    if (!p || !*(u16 *)p)
        return FALSE;
    if ((u8 *)l != p) {
        *(u16 *)p = 0;
        return TRUE;
    }
    /* our single item: cut the last path element instead */
    char *s = (char *)p + 2, *bs = NULL;
    for (char *q = s; *q; q++)
        if (*q == '\\')
            bs = q;
    if (!bs)
        return FALSE;
    if (bs == s + 2 && s[1] == ':')
        bs++;
    *bs = 0;
    unsigned cb = 2 + strlen(s) + 1;
    *(u16 *)p = (u16)cb;
    *(u16 *)(p + cb) = 0;
    return TRUE;
}
EXPORT BOOL WINAPI ILIsEqual(LPCITEMIDLIST a, LPCITEMIDLIST b)
{
    char pa[MAX_PATH], pb[MAX_PATH];
    if (!a || !b)
        return FALSE;
    if (pidl_path(a, "", pa) && pidl_path(b, "", pb) && !pa[0] && !pb[0])
        return TRUE;                /* My Computer */
    if (cpanel_item(pa) >= 0)
        return cpanel_item(pa) == cpanel_item(pb);
    return SHGetPathFromIDListA(a, pa) && SHGetPathFromIDListA(b, pb) && ieq(pa, pb);
}
EXPORT LPITEMIDLIST WINAPI ILCreateFromPathA(LPCSTR p) { return pidl_of_path(p); }

EXPORT BOOL WINAPI SHGetPathFromIDListA(LPCITEMIDLIST l, LPSTR out)
{
    if (!out)
        return FALSE;
    out[0] = 0;
    if (!l)
        return FALSE;
    if (!pidl_path(l, "", out))     /* the empty list is the desktop */
        return folder_path(CSIDL_DESKTOPDIRECTORY, out, MAX_PATH, 0);
    if (cpanel_item(out) >= 0)
        out[0] = 0;
    return out[0] != 0;             /* My Computer and Control Panel have no path */
}

EXPORT HRESULT WINAPI SHGetSpecialFolderLocation(HWND h, int csidl, LPITEMIDLIST *out)
{
    char p[MAX_PATH];
    *out = NULL;
    if ((csidl & 0xFF) == CSIDL_DESKTOP) {      /* the empty list */
        *out = SHAlloc(2);
    } else if ((csidl & 0xFF) == CSIDL_DRIVES) {
        *out = pidl_of_path(MYCOMP_ITEM);
    } else if ((csidl & 0xFF) == CSIDL_CONTROLS) {
        *out = pidl_of_cpanel();
    } else {
        if (!folder_path(csidl, p, sizeof p, 0))
            return E_INVALIDARG;
        *out = pidl_of_path(p);
    }
    return *out ? S_OK : E_OUTOFMEMORY;
}
EXPORT HRESULT WINAPI SHGetFolderLocation(HWND h, int csidl, HANDLE t, DWORD r, LPITEMIDLIST *out)
{
    return SHGetSpecialFolderLocation(h, csidl, out);
}

/* the task allocator through IMalloc: OLE32 has the object */
EXPORT HRESULT WINAPI SHGetMalloc(LPMALLOC *m)
{
    static HRESULT (WINAPI *get)(DWORD, LPMALLOC *);
    if (!get) {
        HMODULE o = LoadLibraryA("OLE32.DLL");
        get = o ? (void *)GetProcAddress(o, "CoGetMalloc") : NULL;
    }
    if (!get) {
        *m = NULL;
        return E_FAIL;
    }
    return get(1, m);
}

EXPORT HRESULT WINAPI SHGetInstanceExplorer(IUnknown **u) { *u = NULL; return E_FAIL; }

/* ---------------------------------------------------- small shell calls */

EXPORT void WINAPI SHAddToRecentDocs(UINT f, LPCVOID p) { }
EXPORT void WINAPI SHChangeNotify(LONG e, UINT f, LPCVOID a, LPCVOID b) { }
EXPORT UINT_PTR WINAPI SHAppBarMessage(DWORD m, PAPPBARDATA d)
{
    switch (m) {
    case ABM_GETSTATE:
        return ABS_ALWAYSONTOP;
    case ABM_GETTASKBARPOS: {
        HWND t = FindWindowA("Shell_TrayWnd", NULL);
        if (!d || !t)
            return FALSE;
        GetWindowRect(t, &d->rc);
        d->uEdge = ABE_BOTTOM;
        d->hWnd = t;
        return TRUE;
    }
    case ABM_QUERYPOS:
    case ABM_SETPOS:
        return TRUE;
    default:
        return FALSE;
    }
}

EXPORT LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR cmd, int *argc)
{
    /* two passes: count, then copy into one block */
    int n = 0;
    unsigned chars = 0;
    for (int pass = 0; pass < 2; pass++) {
        LPWSTR *argv = NULL;
        WCHAR *dst = NULL;
        if (pass) {
            argv = (LPWSTR *)LocalAlloc(LMEM_FIXED, (n + 1) * sizeof(LPWSTR) + (chars + n + 1) * sizeof(WCHAR));
            if (!argv)
                return NULL;
            dst = (WCHAR *)(argv + n + 1);
        }
        n = 0;
        chars = 0;
        const WCHAR *p = cmd ? cmd : L"";
        while (*p) {
            while (*p == ' ' || *p == '\t')
                p++;
            if (!*p)
                break;
            if (pass)
                argv[n] = dst;
            int q = 0;
            while (*p && (q || (*p != ' ' && *p != '\t'))) {
                if (*p == '"') { q = !q; p++; continue; }
                if (pass) *dst++ = *p;
                chars++;
                p++;
            }
            if (pass) *dst++ = 0;
            n++;
        }
        if (pass) {
            argv[n] = NULL;
            if (argc)
                *argc = n;
            return argv;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------- DllMain */

/* SHELL32 imports COMCTL32 as Windows' does, so a program that loads
 * only SHELL32 still finds the common controls' window classes (Diablo's
 * installer makes a SysTreeView32 without calling InitCommonControls) */

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        shell_inst = h;
        InitCommonControls();
    }
    return TRUE;
}

/* --------------------------------------------------- notification area */

/* Windows 95/98's taskbar takes tray icons as WM_COPYDATA, dwData 1: a
 * signature, the NIM_* message, then the NOTIFYICONDATA (v1, 88 bytes).
 * SHELL.EXE's Shell_TrayWnd shows them next to the clock and keeps its own
 * copy of the icon, so the program may destroy its handle afterwards.
 * The copy is made here at 16x16, in the program's process, where the
 * icon's resource can still be read at that size (a 32x32 icon from
 * LoadIcon gets its own small image instead of a scaled one). */
struct tray_msg {
    DWORD sig, msg;
    NOTIFYICONDATAA nid;
};
#define TRAY_SIG 0x34753423

EXPORT BOOL WINAPI Shell_NotifyIconA(DWORD msg, PNOTIFYICONDATAA nid)
{
    HWND t = FindWindowA("Shell_TrayWnd", NULL);
    if (!t || !nid)
        return FALSE;
    struct tray_msg m;
    memset(&m, 0, sizeof m);
    m.sig = TRAY_SIG;
    m.msg = msg;
    unsigned n = nid->cbSize < sizeof m.nid ? nid->cbSize : sizeof m.nid;
    if (n < NOTIFYICONDATAA_V1_SIZE)
        n = NOTIFYICONDATAA_V1_SIZE;
    memcpy(&m.nid, nid, n);
    m.nid.cbSize = NOTIFYICONDATAA_V1_SIZE;
    m.nid.szTip[sizeof m.nid.szTip - 1] = 0;
    HICON small = NULL;
    if ((m.nid.uFlags & NIF_ICON) && m.nid.hIcon && (small = CopyImage(m.nid.hIcon, IMAGE_ICON, 16, 16, 0)))
        m.nid.hIcon = small;
    COPYDATASTRUCT cd = { 1, sizeof m.sig + sizeof m.msg + NOTIFYICONDATAA_V1_SIZE, &m };
    BOOL r = (BOOL)SendMessageA(t, WM_COPYDATA, (WPARAM)nid->hWnd, (LPARAM)&cd);
    if (small)
        DestroyIcon(small);             /* the taskbar copied it */
    return r;
}

/* Windows 95's name for it, without the A */
#undef Shell_NotifyIcon
EXPORT BOOL WINAPI Shell_NotifyIcon(DWORD msg, PNOTIFYICONDATAA nid) { return Shell_NotifyIconA(msg, nid); }

EXPORT HRESULT WINAPI SHGetDataFromIDListA(IShellFolder *folder, LPCITEMIDLIST l, int fmt, void *out, int n)
{
    char p[MAX_PATH];
    if (fmt != SHGDFIL_FINDDATA || n < (int)sizeof(WIN32_FIND_DATAA) || !SHGetPathFromIDListA(l, p))
        return E_INVALIDARG;
    WIN32_FIND_DATAA *fd = out;
    HANDLE h = FindFirstFileA(p, fd);
    if (h == INVALID_HANDLE_VALUE)
        return E_FAIL;
    FindClose(h);
    return S_OK;
}

/* Windows 95's SHELL32 also exports these under their names without the
 * A (programs built with its first SDK import them so: InstallShield 3's
 * _WUTL95.DLL) */
#undef SHGetPathFromIDList
#undef SHBrowseForFolder
#undef SHFileOperation
EXPORT BOOL WINAPI SHGetPathFromIDList(LPCITEMIDLIST l, LPSTR out) { return SHGetPathFromIDListA(l, out); }
EXPORT LPITEMIDLIST WINAPI SHBrowseForFolder(LPBROWSEINFOA bi) { return SHBrowseForFolderA(bi); }
EXPORT int WINAPI SHFileOperation(LPSHFILEOPSTRUCTA op) { return SHFileOperationA(op); }
