/* COMDLG32.DLL for win98rw: the Open and Save As dialogs.
 *
 * Two styles, as on Windows 98 (docs/cleanroom/file-dialogs.md):
 *  - the Explorer style here: the drive and the folder shown on top, one
 *    list with the parent folder "[..]", the subfolders "[name]" and the
 *    files that match the chosen type, then the file name and the types. A
 *    hook procedure or a template gets a child window over the dialog,
 *    the CDN_* notifications and the CDM_* messages;
 *  - the style of Windows 3.1 in olddlg.c, for a program that asks for a
 *    hook, a template or several files without OFN_EXPLORER.
 *
 * Both honour what programs set in OPENFILENAME: the filter pairs and
 * nFilterIndex, lpstrInitialDir, lpstrTitle, lpstrDefExt,
 * OFN_ALLOWMULTISELECT (Explorer-style "folder\0file\0...\0\0" with
 * OFN_EXPLORER, space-separated otherwise), OFN_FILEMUSTEXIST,
 * OFN_PATHMUSTEXIST, OFN_OVERWRITEPROMPT, OFN_NOCHANGEDIR,
 * OFN_HIDEREADONLY, OFN_READONLY, OFN_SHOWHELP, and return nFileOffset,
 * nFileExtension, lpstrFileTitle.
 *
 * Typing a pattern ("*.mp3") filters, a folder or ".." goes there, a drive
 * ("a:") changes the drive.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

UINT cd_lbsel, cd_fileok, cd_help;

/* a message to the dialog itself: tell the hook about a selection */
#define WM_FD_SELCHANGE (WM_APP + 0x3F00)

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

/* the folders and the files of f->dir that match f->pat, each sorted */
int fd_scan(struct fd *f, char ***pdirs, int *pnd, char ***pfiles, int *pnf)
{
    enum { MAXN = 1024 };
    char pat[MAX_PATH];
    join(pat, sizeof pat, f->dir, "*.*");
    char **dirs = mem_alloc(MAXN * sizeof(char *)), **files = mem_alloc(MAXN * sizeof(char *));
    int nd = 0, nf = 0;
    int shorts = f->old && (f->ofn->Flags & OFN_ALLOWMULTISELECT);
    WIN32_FIND_DATAA fd;
    HANDLE h = dirs && files ? FindFirstFileA(pat, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.')
                continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
                continue;
            unsigned n = strlen(fd.cFileName) + 1;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (nd < MAXN && (dirs[nd] = mem_alloc(n)))
                    strncpy_(dirs[nd++], fd.cFileName, n);
            } else if (matches(f->pat, fd.cFileName)) {
                /* names separated by spaces: a name with a space is short */
                const char *s = shorts && strchr_(fd.cFileName, ' ') && fd.cAlternateFileName[0]
                    ? fd.cAlternateFileName : fd.cFileName;
                n = strlen(s) + 1;
                if (nf < MAXN && (files[nf] = mem_alloc(n)))
                    strncpy_(files[nf++], s, n);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    sort(dirs, nd);
    sort(files, nf);
    *pdirs = dirs, *pnd = nd, *pfiles = files, *pnf = nf;
    return nd + nf;
}

void fd_scan_free(char **dirs, int nd, char **files, int nf)
{
    for (int i = 0; i < nd; i++)
        mem_free(dirs[i]);
    for (int i = 0; i < nf; i++)
        mem_free(files[i]);
    mem_free(dirs);
    mem_free(files);
}

static void fill(HWND d, struct fd *f)
{
    if (f->old) {
        old_fill(d, f);
        return;
    }
    HWND l = GetDlgItem(d, lst1);
    SendMessageA(l, WM_SETREDRAW, FALSE, 0);
    SendMessageA(l, LB_RESETCONTENT, 0, 0);
    if (strlen(f->dir) > 3)
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"[..]");
    char **dirs, **files;
    int nd, nf;
    fd_scan(f, &dirs, &nd, &files, &nf);
    for (int i = 0; i < nd; i++) {
        char t[MAX_PATH + 3];
        snprintf_(t, sizeof t, "[%s]", dirs[i]);
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)t);
    }
    for (int i = 0; i < nf; i++)
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)files[i]);
    fd_scan_free(dirs, nd, files, nf);
    SendMessageA(l, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(l, NULL, TRUE);
    SetDlgItemTextA(d, stc1, f->dir);
    HWND c = GetDlgItem(d, cmb2);
    int cnt = (int)SendMessageA(c, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < cnt; i++) {
        char t[8];
        SendMessageA(c, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
        if ((t[0] | 0x20) == (f->dir[0] | 0x20))
            SendMessageA(c, CB_SETCURSEL, (WPARAM)i, 0);
    }
}

/* the patterns of filter pair i (0-based) */
void fd_type_pattern(struct fd *f, int i)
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

/* tell the hook of the Explorer style; what it answered */
static LRESULT notify(HWND d, struct fd *f, UINT code)
{
    if (!f->child)
        return 0;
    OFNOTIFYA n;
    memset(&n, 0, sizeof n);
    n.hdr.hwndFrom = d;
    n.hdr.code = code;
    n.lpOFN = f->ofn;
    return SendMessageA(f->child, WM_NOTIFY, 0, (LPARAM)&n);
}

int fd_go(HWND d, struct fd *f, const char *to)
{
    char nd[MAX_PATH];
    if (!strcmp_(to, "..")) {
        strncpy_(nd, f->dir, sizeof nd);
        char *b = (char *)path_base(nd);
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
    /* the folder shown is the current one while the dialog is open: hook
     * procedures (InstallShield's) ask for it */
    SetCurrentDirectoryA(f->dir);
    fill(d, f);
    if (f->ready) {
        notify(d, f, CDN_FOLDERCHANGE);
        PostMessageA(d, WM_FD_SELCHANGE, 0, 0);
    }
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
    o->nFileOffset = (WORD)(path_base(full) - full);
    const char *e = NULL;
    for (const char *p = full + o->nFileOffset; *p; p++)
        if (*p == '.')
            e = p;
    o->nFileExtension = (WORD)(e ? (unsigned)(e - full) + 1 : n);
    set_title(f, full + o->nFileOffset);
    return 0;
}

/* the name is stored in OPENFILENAME: the hook may refuse it */
static int approve(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    int i = (int)SendDlgItemMessageA(d, cmb1, CB_GETCURSEL, 0, 0);
    if (i >= 0)
        o->nFilterIndex = (DWORD)i + 1;
    if (!(o->Flags & OFN_HIDEREADONLY) && GetDlgItem(d, chx1)) {
        if (IsDlgButtonChecked(d, chx1))
            o->Flags |= OFN_READONLY;
        else
            o->Flags &= ~OFN_READONLY;
    }
    if (f->old)
        return (o->Flags & OFN_ENABLEHOOK) && o->lpfnHook(d, cd_fileok, 0, (LPARAM)o) ? 0 : 2;
    if (!f->child)
        return 2;
    if (notify(d, f, CDN_FILEOK))
        return 0;
    return SendMessageA(f->child, cd_fileok, 0, (LPARAM)o) ? 0 : 2;
}

/* OK: 2 when the dialog may close with TRUE */
int fd_finish(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    char name[MAX_PATH];
    GetDlgItemTextA(d, edt1, name, sizeof name);
    char *s = name;
    while (*s == ' ')
        s++;
    for (unsigned l = strlen(s); l && s[l - 1] == ' '; )
        s[--l] = 0;

    /* several files picked in the list */
    HWND l = GetDlgItem(d, lst1);
    if ((o->Flags & OFN_ALLOWMULTISELECT) && !f->save) {
        int cnt = (int)SendMessageA(l, LB_GETSELCOUNT, 0, 0);
        if (cnt > 1) {
            int *sel = mem_alloc((unsigned)cnt * sizeof(int));
            cnt = (int)SendMessageA(l, LB_GETSELITEMS, (WPARAM)cnt, (LPARAM)sel);
            unsigned need = strlen(f->dir) + 2;
            char t[MAX_PATH];
            for (int i = 0; i < cnt; i++) {
                SendMessageA(l, LB_GETTEXT, (WPARAM)sel[i], (LPARAM)t);
                if (f->old || t[0] != '[')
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
            for (int i = 0; i < cnt; i++) {
                SendMessageA(l, LB_GETTEXT, (WPARAM)sel[i], (LPARAM)t);
                if (!f->old && t[0] == '[')
                    continue;
                out[k++] = expl ? 0 : ' ';
                strncpy_(out + k, t, o->nMaxFile - k);
                k += strlen(t);
            }
            out[k++] = 0;
            out[k] = 0;
            o->nFileExtension = 0;
            mem_free(sel);
            return approve(d, f);
        }
    }

    if (!*s)
        return 0;
    if (has_wild(s)) {                      /* a new pattern */
        strncpy_(f->pat, path_base(s), sizeof f->pat);
        if (path_base(s) != s) {
            char dir[MAX_PATH];
            strncpy_(dir, s, (unsigned)(path_base(s) - s) + 1);
            fd_go(d, f, dir);
        } else {
            fill(d, f);
        }
        SetDlgItemTextA(d, edt1, f->pat);
        PostMessageA(d, WM_FD_SELCHANGE, 0, 0);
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
        if (fd_go(d, f, s))
            SetDlgItemTextA(d, edt1, f->old && o->lpstrFilter ? f->pat : "");
        return 0;
    }
    /* the extension: from lpstrDefExt when the name has none */
    const char *defext = f->defext_set ? f->defext : o->lpstrDefExt;
    if (defext && *defext && !strchr_(path_base(full), '.')) {
        unsigned n = strlen(full);
        snprintf_(full + n, sizeof full - n, ".%s", defext);
    }
    char msg[MAX_PATH + 128], fmt[128];
    DWORD a = GetFileAttributesA(full);
    if ((o->Flags & OFN_PATHMUSTEXIST) || (o->Flags & OFN_FILEMUSTEXIST)) {
        char dir[MAX_PATH];
        strncpy_(dir, full, (unsigned)(path_base(full) - full) + 1);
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
    if (f->old && defext && *defext && stricmp_(o->lpstrFile + o->nFileExtension, defext))
        o->Flags |= OFN_EXTENSIONDIFFERENT;
    return approve(d, f);
}

/* ----------------------------------------------- parts of both styles */

/* the types of lpstrFilter in cmb1, nFilterIndex chosen */
void fd_types(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    HWND ty = GetDlgItem(d, cmb1);
    int n = 0;
    for (const char *p = o->lpstrFilter; p && *p; n++) {
        SendMessageA(ty, CB_ADDSTRING, 0, (LPARAM)p);
        const char *pat = p + strlen(p) + 1;
        if (!*pat)
            break;
        p = pat + strlen(pat) + 1;
    }
    int i = o->nFilterIndex ? (int)o->nFilterIndex - 1 : 0;
    if (i >= n)
        i = 0;
    fd_type_pattern(f, i);
    if (n)
        SendMessageA(ty, CB_SETCURSEL, (WPARAM)i, 0);
}

/* the starting folder and name; fills the lists */
void fd_start(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    char init[MAX_PATH] = "";
    if (o->lpstrFile[0] && path_base(o->lpstrFile) != o->lpstrFile) {
        strncpy_(init, o->lpstrFile, (unsigned)(path_base(o->lpstrFile) - o->lpstrFile) + 1);
        SetDlgItemTextA(d, edt1, path_base(o->lpstrFile));
    } else if (o->lpstrFile[0]) {
        SetDlgItemTextA(d, edt1, o->lpstrFile);
    }
    if (!init[0] && o->lpstrInitialDir && o->lpstrInitialDir[0])
        strncpy_(init, o->lpstrInitialDir, sizeof init);
    strncpy_(f->dir, "C:\\", sizeof f->dir);
    GetCurrentDirectoryA(sizeof f->dir, f->dir);
    if (!init[0] || !fd_go(d, f, init))
        fill(d, f);
}

void fd_no_drive(HWND d, const char *drive)
{
    char msg[64], fmt[64];
    load_str(IDS_NODRIVE, fmt, sizeof fmt, "Drive %s is not ready.");
    snprintf_(msg, sizeof msg, fmt, drive);
    MessageBoxA(d, msg, NULL, MB_OK | MB_ICONEXCLAMATION);
}

/* the button pshHelp: the hook and the owner are told */
static void help(HWND d, struct fd *f)
{
    notify(d, f, CDN_HELP);
    if (f->ofn->hwndOwner)
        SendMessageA(f->ofn->hwndOwner, cd_help, (WPARAM)d, (LPARAM)f->ofn);
}

/* the title, the check box and the help button */
static void frame(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    char t[64];
    if (o->lpstrTitle) {
        SetWindowTextA(d, o->lpstrTitle);
    } else if (!f->tpl || !f->old) {    /* a template keeps its own title */
        load_str(f->save ? IDS_SAVE : IDS_OPEN, t, sizeof t, f->save ? "Save As" : "Open");
        SetWindowTextA(d, t);
    }
    CheckDlgButton(d, chx1, (o->Flags & OFN_READONLY) ? BST_CHECKED : BST_UNCHECKED);
    HWND w = GetDlgItem(d, chx1);
    if (w && (o->Flags & OFN_HIDEREADONLY)) {
        ShowWindow(w, SW_HIDE);
        EnableWindow(w, FALSE);
    }
    w = GetDlgItem(d, pshHelp);
    if (w && !(o->Flags & OFN_SHOWHELP)) {
        ShowWindow(w, SW_HIDE);
        EnableWindow(w, FALSE);
    }
    SendDlgItemMessageA(d, edt1, EM_LIMITTEXT, MAX_PATH - 1, 0);
}

/* one file at a time: the lists of the dialog templates here take several */
static void one_file(HWND d, struct fd *f)
{
    HWND l = GetDlgItem(d, lst1);
    if (f->save || !(f->ofn->Flags & OFN_ALLOWMULTISELECT))
        SetWindowLongA(l, GWL_STYLE, GetWindowLongA(l, GWL_STYLE) & ~LBS_EXTENDEDSEL);
}

void fd_setup(HWND d, struct fd *f)
{
    if (!f->old || !f->tpl)
        one_file(d, f);
    frame(d, f);
}

/* ------------------------------------- the child of the Explorer style */

static INT_PTR CALLBACK no_hook(HWND d, UINT m, WPARAM wp, LPARAM lp) { return FALSE; }

static void rect_in(HWND w, HWND parent, RECT *r)
{
    GetWindowRect(w, r);
    MapWindowPoints(NULL, parent, (POINT *)r, 2);
}

/* The program's window lies under the controls of the dialog and is as
 * large as its client area. The dialog's own controls go where the template
 * has stc32, which grows to their size and pushes the controls right of it
 * and below it away; without stc32 the template goes below them. */
static void make_child(HWND d, struct fd *f)
{
    OPENFILENAMEA *o = f->ofn;
    RECT c, r;
    GetClientRect(d, &c);
    int cw = c.right, ch = c.bottom, sw = cw, sh = ch, dx = 0, dy = 0;
    if ((o->Flags & OFN_HIDEREADONLY) && !(o->Flags & OFN_SHOWHELP)) {
        rect_in(GetDlgItem(d, chx1), d, &r);    /* the last row is empty */
        sh = r.top + 3;
    }
    int nw = sw, nh = sh;
    if (f->tpl || ((o->Flags & OFN_ENABLEHOOK) && o->lpfnHook)) {
        DLGPROC p = (o->Flags & OFN_ENABLEHOOK) && o->lpfnHook ? (DLGPROC)o->lpfnHook : no_hook;
        HWND own[32];                           /* the dialog's controls */
        int n = 0;
        for (HWND w = GetWindow(d, GW_CHILD); w && n < 32; w = GetWindow(w, GW_HWNDNEXT))
            own[n++] = w;
        f->child = f->tpl ? CreateDialogIndirectParamA(o->hInstance, f->tpl, d, p, (LPARAM)o)
                          : CreateDialogParamA(cd_inst, MAKEINTRESOURCEA(IDD_NOTEMPLATE), d, p, (LPARAM)o);
        if (f->child && f->tpl) {
            GetClientRect(f->child, &r);
            int tw = r.right, th = r.bottom;
            HWND s = GetDlgItem(f->child, stc32);
            if (s) {
                RECT q;
                rect_in(s, f->child, &r);
                dx = max(0, sw - (r.right - r.left));
                dy = max(0, sh - (r.bottom - r.top));
                for (HWND w = GetWindow(f->child, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
                    rect_in(w, f->child, &q);
                    int mx = q.left >= r.right ? dx : 0, my = q.top >= r.bottom ? dy : 0;
                    if (w != s && (mx || my))
                        SetWindowPos(w, NULL, q.left + mx, q.top + my, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                SetWindowPos(s, NULL, 0, 0, r.right - r.left + dx, r.bottom - r.top + dy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                for (int i = 0; i < n; i++) {
                    rect_in(own[i], d, &q);
                    SetWindowPos(own[i], NULL, q.left + r.left, q.top + r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                nw = tw + dx;
                nh = th + dy;
            } else {
                for (HWND w = GetWindow(f->child, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
                    rect_in(w, f->child, &r);
                    SetWindowPos(w, NULL, r.left, r.top + sh, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                nw = max(sw, tw);
                nh = sh + th;
            }
            SetWindowPos(f->child, HWND_BOTTOM, 0, 0, s ? nw : tw, nh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    }
    if (nw != cw || nh != ch) {
        GetWindowRect(d, &r);
        SetWindowPos(d, NULL, 0, 0, r.right - r.left + nw - cw, r.bottom - r.top + nh - ch,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

/* the answer to a CDM_* message that asks for a text: its size with the 0 */
static LRESULT give(const char *s, WPARAM n, LPARAM b)
{
    if (n && b)
        strncpy_((char *)b, s, (unsigned)n);
    return (LRESULT)strlen(s) + 1;
}

/* the names chosen: the edit field, or the list when it has several */
static void spec(HWND d, struct fd *f, char *b, unsigned n)
{
    HWND l = GetDlgItem(d, lst1);
    int cnt = (f->ofn->Flags & OFN_ALLOWMULTISELECT) ? (int)SendMessageA(l, LB_GETSELCOUNT, 0, 0) : 0;
    GetDlgItemTextA(d, edt1, b, (int)n);
    if (cnt < 2)
        return;
    int *sel = mem_alloc((unsigned)cnt * sizeof(int));
    if (!sel)
        return;
    cnt = (int)SendMessageA(l, LB_GETSELITEMS, (WPARAM)cnt, (LPARAM)sel);
    unsigned k = 0;
    char t[MAX_PATH + 3];
    for (int i = 0; i < cnt; i++) {
        SendMessageA(l, LB_GETTEXT, (WPARAM)sel[i], (LPARAM)t);
        if (t[0] == '[' || k + strlen(t) + 4 > n)
            continue;
        snprintf_(b + k, n - k, k ? " \"%s\"" : "\"%s\"", t);
        k += strlen(b + k);
    }
    mem_free(sel);
}

/* the folder shown as an item ID list; SHELL32 is there for a program
 * that asks for one */
static LRESULT idlist(struct fd *f, WPARAM n, LPARAM b)
{
    HMODULE h = LoadLibraryA("SHELL32.DLL");
    LPVOID (WINAPI *make)(LPCSTR) = h ? (void *)GetProcAddress(h, (LPCSTR)189) : NULL;
    UINT (WINAPI *size)(LPCVOID) = h ? (void *)GetProcAddress(h, (LPCSTR)152) : NULL;
    void (WINAPI *drop)(LPVOID) = h ? (void *)GetProcAddress(h, (LPCSTR)155) : NULL;
    UINT l = 0;
    LPVOID p = make && size && drop ? make(f->dir) : NULL;
    if (p) {
        l = size(p);
        if (b && n >= l)
            memcpy((void *)b, p, l);
        drop(p);
    }
    if (h)
        FreeLibrary(h);
    return p ? (LRESULT)l : -1;
}

/* CDM_*: 0 when the message is another one */
static int cdm(HWND d, struct fd *f, UINT m, WPARAM wp, LPARAM lp)
{
    enum { ROOM = 4096 };
    LRESULT r = 0;
    if (m < CDM_FIRST || m > CDM_LAST)
        return 0;
    switch (m) {
    case CDM_GETSPEC:
    case CDM_GETFILEPATH: {
        char *t = mem_alloc(ROOM + MAX_PATH), *s = t ? t + MAX_PATH : NULL;
        if (!t)
            break;
        spec(d, f, s, ROOM);
        if (m == CDM_GETFILEPATH && !*s) {
            s = f->dir;
        } else if (m == CDM_GETFILEPATH && s[1] != ':' && s[0] != '\\') {
            char dir[MAX_PATH + 2];
            join(dir, sizeof dir, f->dir, "");
            unsigned n = strlen(dir);
            s -= n;
            memcpy(s, dir, n);
        }
        r = give(s, wp, lp);
        mem_free(t);
        break;
    }
    case CDM_GETFOLDERPATH:
        r = give(f->dir, wp, lp);
        break;
    case CDM_GETFOLDERIDLIST:
        r = idlist(f, wp, lp);
        break;
    case CDM_SETCONTROLTEXT:
        SetDlgItemTextA(d, (int)wp, (LPCSTR)lp);
        break;
    case CDM_HIDECONTROL:
        ShowWindow(GetDlgItem(d, (int)wp), SW_HIDE);
        break;
    case CDM_SETDEFEXT:
        strncpy_(f->defext, lp ? (const char *)lp : "", sizeof f->defext);
        f->defext_set = 1;
        break;
    }
    SetWindowLongA(d, DWL_MSGRESULT, (LONG)r);
    return 1;
}

/* ------------------------------------------------------- dialog proc */

static INT_PTR CALLBACK fd_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct fd *f = (struct fd *)GetWindowLongA(d, DWL_USER);
    if (f && cdm(d, f, m, wp, lp))
        return TRUE;
    switch (m) {
    case WM_INITDIALOG: {
        f = (struct fd *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)f);
        fd_setup(d, f);
        make_child(d, f);
        fd_types(d, f);
        HWND ty = GetDlgItem(d, cmb1);
        if (!SendMessageA(ty, CB_GETCOUNT, 0, 0)) {
            char t[64];
            load_str(IDS_ALLFILES, t, sizeof t, "All files (*.*)");
            SendMessageA(ty, CB_ADDSTRING, 0, (LPARAM)t);
            SendMessageA(ty, CB_SETCURSEL, 0, 0);
        }
        /* drives */
        HWND c = GetDlgItem(d, cmb2);
        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (drives & (1u << i)) {
                char dn[8] = { (char)('A' + i), ':', 0 };
                SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)dn);
            }
        fd_start(d, f);
        f->ready = 1;
        notify(d, f, CDN_INITDONE);
        notify(d, f, CDN_FOLDERCHANGE);
        if (f->child)
            PostMessageA(d, WM_FD_SELCHANGE, 0, 0);
        SetFocus(GetDlgItem(d, edt1));
        return FALSE;
    }
    case WM_FD_SELCHANGE:
        notify(d, f, CDN_SELCHANGE);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case lst1:
            if (HIWORD(wp) == LBN_SELCHANGE || HIWORD(wp) == LBN_DBLCLK) {
                HWND l = GetDlgItem(d, lst1);
                int i = (int)SendMessageA(l, LB_GETCARETINDEX, 0, 0);
                if (i < 0)
                    i = (int)SendMessageA(l, LB_GETCURSEL, 0, 0);
                if (i < 0)
                    return TRUE;
                char t[MAX_PATH + 3];
                SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
                if (t[0] == '[') {
                    if (HIWORD(wp) == LBN_DBLCLK) {
                        t[strlen(t) - 1] = 0;
                        fd_go(d, f, t + 1);
                    } else {
                        notify(d, f, CDN_SELCHANGE);
                    }
                } else {
                    SetDlgItemTextA(d, edt1, t);
                    if (HIWORD(wp) == LBN_SELCHANGE)
                        notify(d, f, CDN_SELCHANGE);
                    else if (fd_finish(d, f) == 2)
                        EndDialog(d, 1);
                }
            }
            return TRUE;
        case cmb1:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                int i = (int)SendDlgItemMessageA(d, cmb1, CB_GETCURSEL, 0, 0);
                fd_type_pattern(f, i);
                f->ofn->nFilterIndex = (DWORD)i + 1;
                notify(d, f, CDN_TYPECHANGE);
                if (f->child)
                    SendMessageA(f->child, cd_lbsel, cmb1, MAKELONG(i, CD_LBSELCHANGE));
                fill(d, f);
                notify(d, f, CDN_SELCHANGE);
            }
            return TRUE;
        case cmb2:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                char t[8];
                int i = (int)SendDlgItemMessageA(d, cmb2, CB_GETCURSEL, 0, 0);
                SendDlgItemMessageA(d, cmb2, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
                if (!fd_go(d, f, t)) {
                    fd_no_drive(d, t);
                    fill(d, f);
                }
            }
            return TRUE;
        case pshHelp:
            help(d, f);
            return TRUE;
        case IDOK: {
            /* Enter on a folder in the list goes into it */
            HWND l = GetDlgItem(d, lst1);
            if (GetFocus() == l) {
                int i = (int)SendMessageA(l, LB_GETCARETINDEX, 0, 0);
                char t[MAX_PATH + 3];
                if (i >= 0 && SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t) > 0 && t[0] == '[') {
                    t[strlen(t) - 1] = 0;
                    fd_go(d, f, t + 1);
                    return TRUE;
                }
            }
            if (fd_finish(d, f) == 2)
                EndDialog(d, 1);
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

/* the program's template, when it has one: 0 or the error */
static DWORD find_template(OPENFILENAMEA *o, const void **t)
{
    if (o->Flags & OFN_ENABLETEMPLATEHANDLE) {
        *t = o->hInstance ? LockResource((HGLOBAL)o->hInstance) : NULL;
        return *t ? 0 : CDERR_LOADRESFAILURE;
    }
    if (o->Flags & OFN_ENABLETEMPLATE) {
        if (!o->lpTemplateName)
            return CDERR_NOTEMPLATE;
        HRSRC r = FindResourceA(o->hInstance, o->lpTemplateName, (LPCSTR)RT_DIALOG);
        if (!r)
            return CDERR_FINDRESFAILURE;
        HGLOBAL g = LoadResource(o->hInstance, r);
        *t = g ? LockResource(g) : NULL;
        return *t ? 0 : CDERR_LOADRESFAILURE;
    }
    return 0;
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
    f.old = !(o->Flags & OFN_EXPLORER) &&
        (o->Flags & (OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE | OFN_ALLOWMULTISELECT));
    DWORD e = find_template(o, &f.tpl);
    if (!e && f.old && (o->Flags & OFN_ENABLEHOOK) && !o->lpfnHook)
        e = CDERR_NOHOOK;
    if (e) {
        cd_error(e);
        return FALSE;
    }
    if (!cd_help) {
        cd_lbsel = RegisterWindowMessageA(LBSELCHSTRINGA);
        cd_fileok = RegisterWindowMessageA(FILEOKSTRINGA);
        cd_help = RegisterWindowMessageA(HELPMSGSTRINGA);
    }
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(sizeof cwd, cwd);
    INT_PTR r;
    if (f.old) {
        void *outer = TlsGetValue(cd_tls);
        TlsSetValue(cd_tls, &f);
        r = f.tpl ? DialogBoxIndirectParamA(o->hInstance && !(o->Flags & OFN_ENABLETEMPLATEHANDLE) ? o->hInstance : cd_inst,
                                            f.tpl, o->hwndOwner, old_proc, (LPARAM)&f)
                  : DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(IDD_OLDOPEN), o->hwndOwner, old_proc, (LPARAM)&f);
        TlsSetValue(cd_tls, outer);
        o->Flags |= OFN_LONGNAMES;
    } else {
        r = DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(IDD_OPEN), o->hwndOwner, fd_proc, (LPARAM)&f);
    }
    if (r == -1)
        cd_error(CDERR_DIALOGFAILURE);
    /* the folder looked at last stays the current one, after Cancel too */
    if (o->Flags & OFN_NOCHANGEDIR)
        SetCurrentDirectoryA(cwd);
    return r == 1;
}

EXPORT BOOL WINAPI GetOpenFileNameA(LPOPENFILENAMEA o) { return run(o, 0); }
EXPORT BOOL WINAPI GetSaveFileNameA(LPOPENFILENAMEA o) { return run(o, 1); }

EXPORT short WINAPI GetFileTitleA(LPCSTR file, LPSTR title, WORD n)
{
    const char *b = path_base(file);
    unsigned l = strlen(b) + 1;
    if (!*b)
        return -1;
    if (!title || n < l)
        return (short)l;
    strncpy_(title, b, n);
    return 0;
}
