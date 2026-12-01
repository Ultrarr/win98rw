/* COMDLG32.DLL for win98rw: the Open and Save As dialogs.
 *
 * One dialog (comdlg32.rc) serves both: the folder shown and a drive
 * list on top, one list with the parent folder "[..]", the subfolders
 * "[name]" and the files that match the chosen type, then the file name
 * and the list of types. It honours what programs set in OPENFILENAME:
 * the filter pairs and nFilterIndex, lpstrInitialDir, lpstrTitle,
 * lpstrDefExt, OFN_ALLOWMULTISELECT (Explorer-style "folder\0file\0...\0\0"
 * with OFN_EXPLORER, space-separated otherwise), OFN_FILEMUSTEXIST,
 * OFN_PATHMUSTEXIST, OFN_OVERWRITEPROMPT, OFN_NOCHANGEDIR, OFN_HIDEREADONLY,
 * OFN_READONLY, and returns nFileOffset, nFileExtension, lpstrFileTitle.
 * Custom templates and hook procedures are not used (the standard dialog
 * is shown); a hook gets CDN_FILEOK-style checks no chance to veto.
 *
 * Typing a pattern ("*.mp3") filters, a folder or ".." goes there, a drive
 * ("a:") changes the drive.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

struct fd {
    OPENFILENAMEA *ofn;
    int save;
    char dir[MAX_PATH];
    char pat[128];          /* the current type's patterns: "*.mp3;*.mp2" */
};

static const char *base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

static void join(char *d, unsigned n, const char *dir, const char *name)
{
    unsigned l = strlen(dir);
    snprintf_(d, n, (l && dir[l - 1] == '\\') ? "%s%s" : "%s\\%s", dir, name);
}

static int has_wild(const char *s)
{
    for (; *s; s++)
        if (*s == '*' || *s == '?')
            return 1;
    return 0;
}

static int is_dir(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void load_str(int id, char *b, int n, const char *def)
{
    if (!LoadStringA(cd_inst, (UINT)id, b, n))
        strncpy_(b, def, (unsigned)n);
}

/* does name match one of the ';'-separated patterns? */
static int wild1(const char *p, const char *s)
{
    for (; *p && *p != ';'; p++, s++) {
        if (*p == '*') {
            p++;
            if (!*p || *p == ';')
                return 1;
            /* "*.*" matches names without a dot too, as in DOS */
            if (p[0] == '.' && p[1] == '*' && (!p[2] || p[2] == ';'))
                return 1;
            for (; *s; s++)
                if (wild1(p, s))
                    return 1;
            return wild1(p, s);
        }
        if (!*s)
            return 0;
        if (*p != '?') {
            int a = (u8)*p, b = (u8)*s;
            if (a >= 'a' && a <= 'z') a -= 32;
            if (b >= 'a' && b <= 'z') b -= 32;
            if (a != b)
                return 0;
        }
    }
    return !*s;
}

static int matches(const char *pats, const char *name)
{
    for (const char *p = pats; *p; ) {
        while (*p == ';' || *p == ' ')
            p++;
        if (!*p)
            break;
        if (wild1(p, name))
            return 1;
        while (*p && *p != ';')
            p++;
    }
    return 0;
}

/* ------------------------------------------------------------ the list */

static int cmp_names(const void *a, const void *b) { return stricmp_(*(char *const *)a, *(char *const *)b); }

static void sort(char **v, int n)
{
    for (int i = 1; i < n; i++) {           /* insertion sort: lists are short */
        char *x = v[i];
        int j = i - 1;
        while (j >= 0 && cmp_names(&v[j], &x) > 0) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

static void fill(HWND d, struct fd *f)
{
    HWND l = GetDlgItem(d, IDC_FD_LIST);
    SendMessageA(l, WM_SETREDRAW, FALSE, 0);
    SendMessageA(l, LB_RESETCONTENT, 0, 0);
    if (strlen(f->dir) > 3)
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"[..]");
    char pat[MAX_PATH];
    join(pat, sizeof pat, f->dir, "*.*");
    /* folders, then files, each sorted */
    enum { MAXN = 1024 };
    char **dirs = mem_alloc(MAXN * sizeof(char *)), **files = mem_alloc(MAXN * sizeof(char *));
    int nd = 0, nf = 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = dirs && files ? FindFirstFileA(pat, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.')
                continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
                continue;
            unsigned n = strlen(fd.cFileName) + 3;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (nd < MAXN && (dirs[nd] = mem_alloc(n)))
                    snprintf_(dirs[nd++], n, "[%s]", fd.cFileName);
            } else if (matches(f->pat, fd.cFileName)) {
                if (nf < MAXN && (files[nf] = mem_alloc(n)))
                    strncpy_(files[nf++], fd.cFileName, n);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    sort(dirs, nd);
    sort(files, nf);
    for (int i = 0; i < nd; i++) {
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)dirs[i]);
        mem_free(dirs[i]);
    }
    for (int i = 0; i < nf; i++) {
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)files[i]);
        mem_free(files[i]);
    }
    mem_free(dirs);
    mem_free(files);
    SendMessageA(l, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(l, NULL, TRUE);
    SetDlgItemTextA(d, IDC_FD_DIR, f->dir);
    HWND c = GetDlgItem(d, IDC_FD_DRIVES);
    int cnt = (int)SendMessageA(c, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < cnt; i++) {
        char t[8];
        SendMessageA(c, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
        if ((t[0] | 0x20) == (f->dir[0] | 0x20))
            SendMessageA(c, CB_SETCURSEL, (WPARAM)i, 0);
    }
}

/* the patterns of filter pair i (0-based) */
static void type_pattern(struct fd *f, int i)
{
    const char *p = f->ofn->lpstrFilter;
    strncpy_(f->pat, "*.*", sizeof f->pat);
    if (!p)
        return;
    for (int k = 0; *p; k++) {
        const char *pat = p + strlen(p) + 1;
        if (!*pat)
            break;
        if (k == i) {
            strncpy_(f->pat, pat, sizeof f->pat);
            return;
        }
        p = pat + strlen(pat) + 1;
    }
}

static int go_dir(HWND d, struct fd *f, const char *to)
{
    char nd[MAX_PATH];
    if (!strcmp_(to, "..")) {
        strncpy_(nd, f->dir, sizeof nd);
        char *b = (char *)base(nd);
        if (b > nd + 3)
            b[-1] = 0;
        else
            nd[3] = 0;
    } else if (to[0] && to[1] == ':' && (!to[2] || (to[2] == '\\' && !to[3]))) {
        snprintf_(nd, sizeof nd, "%c:\\", to[0]);
    } else if (to[0] && to[1] == ':') {
        strncpy_(nd, to, sizeof nd);
    } else if (to[0] == '\\') {
        snprintf_(nd, sizeof nd, "%c:%s", f->dir[0], to);
    } else {
        join(nd, sizeof nd, f->dir, to);
    }
    unsigned l = strlen(nd);
    if (l > 3 && nd[l - 1] == '\\')
        nd[l - 1] = 0;
    char probe[MAX_PATH];
    join(probe, sizeof probe, nd, "*.*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(probe, &fd);
    if (h == INVALID_HANDLE_VALUE && !is_dir(nd))
        return 0;
    if (h != INVALID_HANDLE_VALUE)
        FindClose(h);
    strncpy_(f->dir, nd, sizeof f->dir);
    fill(d, f);
    return 1;
}

/* ----------------------------------------------------------- finishing */

static void set_title(struct fd *f, const char *name)
{
    if (f->ofn->lpstrFileTitle && f->ofn->nMaxFileTitle)
        strncpy_(f->ofn->lpstrFileTitle, name, f->ofn->nMaxFileTitle);
}

static int store_one(HWND d, struct fd *f, const char *full)
{
    OPENFILENAMEA *o = f->ofn;
    unsigned n = strlen(full);
    if (n + 1 > o->nMaxFile) {
        if (o->nMaxFile >= 2)
            *(WORD *)o->lpstrFile = (WORD)(n + 1);
        cd_error(FNERR_BUFFERTOOSMALL);
        EndDialog(d, 0);
        return 1;
    }
    strncpy_(o->lpstrFile, full, o->nMaxFile);
    o->nFileOffset = (WORD)(base(full) - full);
    const char *e = NULL;
    for (const char *p = full + o->nFileOffset; *p; p++)
        if (*p == '.')
            e = p;
    o->nFileExtension = (WORD)(e ? (unsigned)(e - full) + 1 : n);
    set_title(f, full + o->nFileOffset);
    return 0;
}

static int finish(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    char name[MAX_PATH];
    GetDlgItemTextA(d, IDC_FD_NAME, name, sizeof name);
    char *s = name;
    while (*s == ' ')
        s++;
    for (unsigned l = strlen(s); l && s[l - 1] == ' '; )
        s[--l] = 0;

    /* several files picked in the list */
    HWND l = GetDlgItem(d, IDC_FD_LIST);
    if ((o->Flags & OFN_ALLOWMULTISELECT) && !f->save) {
        int cnt = (int)SendMessageA(l, LB_GETSELCOUNT, 0, 0);
        if (cnt > 1) {
            int *sel = mem_alloc((unsigned)cnt * sizeof(int));
            cnt = (int)SendMessageA(l, LB_GETSELITEMS, (WPARAM)cnt, (LPARAM)sel);
            unsigned need = strlen(f->dir) + 2;
            char t[MAX_PATH];
            for (int i = 0; i < cnt; i++) {
                SendMessageA(l, LB_GETTEXT, (WPARAM)sel[i], (LPARAM)t);
                if (t[0] != '[')
                    need += strlen(t) + 1;
            }
            if (need > o->nMaxFile) {
                if (o->nMaxFile >= 2)
                    *(WORD *)o->lpstrFile = (WORD)need;
                mem_free(sel);
                cd_error(FNERR_BUFFERTOOSMALL);
                EndDialog(d, 0);
                return 1;
            }
            int expl = (o->Flags & OFN_EXPLORER) != 0;
            char *out = o->lpstrFile;
            strncpy_(out, f->dir, o->nMaxFile);
            unsigned k = strlen(out);
            o->nFileOffset = (WORD)(k + 1);
            int first = 1;
            for (int i = 0; i < cnt; i++) {
                SendMessageA(l, LB_GETTEXT, (WPARAM)sel[i], (LPARAM)t);
                if (t[0] == '[')
                    continue;
                out[k++] = expl ? 0 : ' ';
                strncpy_(out + k, t, o->nMaxFile - k);
                k += strlen(t);
                if (first)
                    set_title(f, t);
                first = 0;
            }
            out[k++] = 0;
            out[k] = 0;
            o->nFileExtension = 0;
            mem_free(sel);
            return 2;
        }
    }

    if (!*s)
        return 0;
    if (has_wild(s)) {                      /* a new pattern */
        strncpy_(f->pat, base(s), sizeof f->pat);
        if (base(s) != s) {
            char dir[MAX_PATH];
            strncpy_(dir, s, (unsigned)(base(s) - s) + 1);
            go_dir(d, f, dir);
        } else {
            fill(d, f);
        }
        SetDlgItemTextA(d, IDC_FD_NAME, f->pat);
        return 0;
    }
    /* a folder or drive: go there */
    char full[MAX_PATH];
    if (s[0] && s[1] == ':')
        strncpy_(full, s, sizeof full);
    else if (s[0] == '\\')
        snprintf_(full, sizeof full, "%c:%s", f->dir[0], s);
    else
        join(full, sizeof full, f->dir, s);
    if (!strcmp_(s, "..") || (s[0] && s[1] == ':' && !s[2]) || is_dir(full)) {
        if (go_dir(d, f, s))
            SetDlgItemTextA(d, IDC_FD_NAME, "");
        return 0;
    }
    /* the extension: from lpstrDefExt when the name has none */
    if (o->lpstrDefExt && *o->lpstrDefExt && !strchr_(base(full), '.')) {
        unsigned n = strlen(full);
        snprintf_(full + n, sizeof full - n, ".%s", o->lpstrDefExt);
    }
    char msg[MAX_PATH + 128], fmt[128];
    DWORD a = GetFileAttributesA(full);
    if ((o->Flags & OFN_PATHMUSTEXIST) || (o->Flags & OFN_FILEMUSTEXIST)) {
        char dir[MAX_PATH];
        strncpy_(dir, full, (unsigned)(base(full) - full) + 1);
        if (dir[0] && !is_dir(dir) && strlen(dir) > 3) {
            load_str(IDS_BADNAME, fmt, sizeof fmt, "%s\nThe path does not exist.");
            snprintf_(msg, sizeof msg, fmt, full);
            MessageBoxA(d, msg, NULL, MB_OK | MB_ICONEXCLAMATION);
            return 0;
        }
    }
    if ((o->Flags & OFN_FILEMUSTEXIST) && a == INVALID_FILE_ATTRIBUTES) {
        load_str(IDS_NOTFOUND, fmt, sizeof fmt, "%s\nFile not found.\nCheck the file name and try again.");
        snprintf_(msg, sizeof msg, fmt, full);
        MessageBoxA(d, msg, NULL, MB_OK | MB_ICONEXCLAMATION);
        return 0;
    }
    if (f->save && (o->Flags & OFN_OVERWRITEPROMPT) && a != INVALID_FILE_ATTRIBUTES) {
        load_str(IDS_REPLACE, fmt, sizeof fmt, "%s already exists.\nDo you want to replace it?");
        snprintf_(msg, sizeof msg, fmt, full);
        if (MessageBoxA(d, msg, o->lpstrTitle ? o->lpstrTitle : "", MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
            return 0;
    }
    if (store_one(d, f, full))
        return 1;
    if (o->lpstrFile[0] && (o->Flags & OFN_ALLOWMULTISELECT) && (o->Flags & OFN_EXPLORER)) {
        /* one file: the plain path, double 0 at the end */
        unsigned n = strlen(o->lpstrFile);
        if (n + 1 < o->nMaxFile)
            o->lpstrFile[n + 1] = 0;
    }
    return 2;
}

/* ------------------------------------------------------- dialog proc */

static INT_PTR CALLBACK fd_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct fd *f = (struct fd *)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG: {
        f = (struct fd *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)f);
        OPENFILENAMEA *o = f->ofn;
        char t[64];
        if (o->lpstrTitle)
            SetWindowTextA(d, o->lpstrTitle);
        else {
            load_str(f->save ? IDS_SAVE : IDS_OPEN, t, sizeof t, f->save ? "Save As" : "Open");
            SetWindowTextA(d, t);
        }
        if (f->save || !(o->Flags & OFN_ALLOWMULTISELECT))
            SetWindowLongA(GetDlgItem(d, IDC_FD_LIST), GWL_STYLE,
                           GetWindowLongA(GetDlgItem(d, IDC_FD_LIST), GWL_STYLE) & ~LBS_EXTENDEDSEL);
        if (o->Flags & OFN_HIDEREADONLY)
            ShowWindow(GetDlgItem(d, IDC_FD_RO), SW_HIDE);
        else
            CheckDlgButton(d, IDC_FD_RO, (o->Flags & OFN_READONLY) ? BST_CHECKED : BST_UNCHECKED);
        /* the types */
        HWND ty = GetDlgItem(d, IDC_FD_TYPE);
        int ntypes = 0;
        for (const char *p = o->lpstrFilter; p && *p; ntypes++) {
            SendMessageA(ty, CB_ADDSTRING, 0, (LPARAM)p);
            const char *pat = p + strlen(p) + 1;
            if (!*pat)
                break;
            p = pat + strlen(pat) + 1;
        }
        int idx = o->nFilterIndex ? (int)o->nFilterIndex - 1 : 0;
        if (idx >= ntypes)
            idx = 0;
        if (ntypes) {
            SendMessageA(ty, CB_SETCURSEL, (WPARAM)idx, 0);
            type_pattern(f, idx);
        } else {
            load_str(IDS_ALLFILES, t, sizeof t, "All files (*.*)");
            SendMessageA(ty, CB_ADDSTRING, 0, (LPARAM)t);
            SendMessageA(ty, CB_SETCURSEL, 0, 0);
        }
        /* drives */
        HWND c = GetDlgItem(d, IDC_FD_DRIVES);
        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (drives & (1u << i)) {
                char dn[8] = { (char)('A' + i), ':', 0 };
                SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)dn);
            }
        /* the starting folder and name */
        char init[MAX_PATH] = "";
        if (o->lpstrFile && o->lpstrFile[0] && base(o->lpstrFile) != o->lpstrFile) {
            strncpy_(init, o->lpstrFile, (unsigned)(base(o->lpstrFile) - o->lpstrFile) + 1);
            SetDlgItemTextA(d, IDC_FD_NAME, base(o->lpstrFile));
        } else if (o->lpstrFile && o->lpstrFile[0]) {
            SetDlgItemTextA(d, IDC_FD_NAME, o->lpstrFile);
        }
        if (!init[0] && o->lpstrInitialDir && o->lpstrInitialDir[0])
            strncpy_(init, o->lpstrInitialDir, sizeof init);
        strncpy_(f->dir, "C:\\", sizeof f->dir);
        GetCurrentDirectoryA(sizeof f->dir, f->dir);
        if (!init[0] || !go_dir(d, f, init))
            fill(d, f);
        SendDlgItemMessageA(d, IDC_FD_NAME, EM_LIMITTEXT, MAX_PATH - 1, 0);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_FD_LIST:
            if (HIWORD(wp) == LBN_SELCHANGE || HIWORD(wp) == LBN_DBLCLK) {
                HWND l = GetDlgItem(d, IDC_FD_LIST);
                int i = (int)SendMessageA(l, LB_GETCARETINDEX, 0, 0);
                if (i < 0)
                    i = (int)SendMessageA(l, LB_GETCURSEL, 0, 0);
                if (i < 0)
                    return TRUE;
                char t[MAX_PATH];
                SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
                if (t[0] == '[') {
                    if (HIWORD(wp) == LBN_DBLCLK) {
                        t[strlen(t) - 1] = 0;
                        go_dir(d, f, t + 1);
                    }
                } else {
                    SetDlgItemTextA(d, IDC_FD_NAME, t);
                    if (HIWORD(wp) == LBN_DBLCLK && finish(d, f) == 2)
                        EndDialog(d, 1);
                }
            }
            return TRUE;
        case IDC_FD_TYPE:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                int i = (int)SendDlgItemMessageA(d, IDC_FD_TYPE, CB_GETCURSEL, 0, 0);
                type_pattern(f, i);
                fill(d, f);
            }
            return TRUE;
        case IDC_FD_DRIVES:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                char t[8];
                int i = (int)SendDlgItemMessageA(d, IDC_FD_DRIVES, CB_GETCURSEL, 0, 0);
                SendDlgItemMessageA(d, IDC_FD_DRIVES, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
                if (!go_dir(d, f, t)) {
                    char msg[64], fmt[64];
                    load_str(IDS_NODRIVE, fmt, sizeof fmt, "Drive %s is not ready.");
                    snprintf_(msg, sizeof msg, fmt, t);
                    MessageBoxA(d, msg, NULL, MB_OK | MB_ICONEXCLAMATION);
                    fill(d, f);
                }
            }
            return TRUE;
        case IDOK: {
            /* Enter on a folder in the list goes into it */
            HWND l = GetDlgItem(d, IDC_FD_LIST);
            if (GetFocus() == l) {
                int i = (int)SendMessageA(l, LB_GETCARETINDEX, 0, 0);
                char t[MAX_PATH];
                if (i >= 0 && SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t) > 0 && t[0] == '[') {
                    t[strlen(t) - 1] = 0;
                    go_dir(d, f, t + 1);
                    return TRUE;
                }
            }
            int r = finish(d, f);
            if (r == 2) {
                OPENFILENAMEA *o = f->ofn;
                o->nFilterIndex = (DWORD)SendDlgItemMessageA(d, IDC_FD_TYPE, CB_GETCURSEL, 0, 0) + 1;
                if (!(o->Flags & OFN_HIDEREADONLY)) {
                    if (IsDlgButtonChecked(d, IDC_FD_RO))
                        o->Flags |= OFN_READONLY;
                    else
                        o->Flags &= ~OFN_READONLY;
                }
                EndDialog(d, 1);
            }
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static BOOL run(OPENFILENAMEA *o, int save)
{
    cd_error(0);
    if (!o || o->lStructSize < OPENFILENAME_SIZE_VERSION_400A || !o->lpstrFile) {
        cd_error(CDERR_STRUCTSIZE);
        return FALSE;
    }
    struct fd f;
    memset(&f, 0, sizeof f);
    f.ofn = o;
    f.save = save;
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(sizeof cwd, cwd);
    INT_PTR r = DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(IDD_OPEN), o->hwndOwner, fd_proc, (LPARAM)&f);
    if (r == 1 && !(o->Flags & OFN_NOCHANGEDIR))
        SetCurrentDirectoryA(f.dir);
    else
        SetCurrentDirectoryA(cwd);
    return r == 1;
}

EXPORT BOOL WINAPI GetOpenFileNameA(LPOPENFILENAMEA o) { return run(o, 0); }
EXPORT BOOL WINAPI GetSaveFileNameA(LPOPENFILENAMEA o) { return run(o, 1); }

EXPORT short WINAPI GetFileTitleA(LPCSTR file, LPSTR title, WORD n)
{
    const char *b = base(file);
    unsigned l = strlen(b) + 1;
    if (!*b)
        return -1;
    if (!title || n < l)
        return (short)l;
    strncpy_(title, b, n);
    return 0;
}
