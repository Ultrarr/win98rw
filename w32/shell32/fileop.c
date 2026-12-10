/* SHELL32.DLL for win98rw: SHFileOperation and SHBrowseForFolder.
 *
 * SHFileOperation takes the documented double-0-terminated lists. Copy
 * and move take wildcards and whole trees; a move on the same drive is a
 * rename. There is no Recycle Bin: FOF_ALLOWUNDO deletes for good. Unless
 * FOF_NOCONFIRMATION, deleting and replacing ask first (FOF_SILENT only
 * hides progress, which we never show anyway).
 *
 * SHBrowseForFolder is a small dialog (shell32.rc): the current folder,
 * its subfolders and the drives; Enter or a double click goes into a
 * folder, OK returns the one shown.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"

/* ----------------------------------------------------- SHFileOperation */

struct op {
    HWND w;
    FILEOP_FLAGS f;
    int yes_all, aborted;
    int mkdir_ok;                   /* the user let us make a missing folder */
};

static void join(char *d, unsigned n, const char *dir, const char *name)
{
    unsigned l = strlen(dir);
    snprintf_(d, n, (l && dir[l - 1] == '\\') ? "%s%s" : "%s\\%s", dir, name);
}

static const char *base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

static int ask(struct op *o, const char *fmt, const char *a)
{
    if ((o->f & FOF_NOCONFIRMATION) || o->yes_all)
        return 1;
    char t[MAX_PATH + 128];
    snprintf_(t, sizeof t, fmt, a);
    int r = MessageBoxA(o->w, t, "Confirm", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL)
        o->aborted = 1;
    return r == IDYES;
}

static int del_tree(struct op *o, const char *path)
{
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        if (a & FILE_ATTRIBUTE_READONLY)
            SetFileAttributesA(path, a & ~FILE_ATTRIBUTE_READONLY);
        return DeleteFileA(path) ? 0 : (int)GetLastError();
    }
    char pat[MAX_PATH], sub[MAX_PATH];
    join(pat, sizeof pat, path, "*.*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp_(fd.cFileName, ".") || !strcmp_(fd.cFileName, ".."))
                continue;
            join(sub, sizeof sub, path, fd.cFileName);
            int e = del_tree(o, sub);
            if (e) {
                FindClose(h);
                return e;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return RemoveDirectoryA(path) ? 0 : (int)GetLastError();
}

/* the folders above PATH that do not exist yet; a copy or move makes them
 * (after asking, unless FOF_NOCONFIRMMKDIR) */
static int make_parents(struct op *o, const char *path)
{
    char d[MAX_PATH];
    strncpy_(d, path, sizeof d);
    char *b = (char *)base(d);
    if (b <= d + 3)                         /* "C:\file": the root */
        return 0;
    b[-1] = 0;
    if (is_dir_(d))
        return 0;
    if (!(o->f & FOF_NOCONFIRMMKDIR) && !o->mkdir_ok) {
        if (!ask(o, "The folder '%s' does not exist.\n\nDo you want to create it?", d))
            return ERROR_CANCELLED;
        o->mkdir_ok = 1;
    }
    for (char *p = d + 3; *p; p++)
        if (*p == '\\') {
            *p = 0;
            CreateDirectoryA(d, NULL);
            *p = '\\';
        }
    return CreateDirectoryA(d, NULL) || is_dir_(d) ? 0 : (int)GetLastError();
}

static int copy_tree(struct op *o, const char *src, const char *dst, int move)
{
    DWORD a = GetFileAttributesA(src);
    if (a == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;
    int pe = make_parents(o, dst);
    if (pe)
        return pe;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES) {
            if (o->f & FOF_RENAMEONCOLLISION)
                return ERROR_ALREADY_EXISTS;
            if (!ask(o, "This folder already contains a file named '%s'.\n\nReplace it?", base(dst)))
                return o->aborted ? ERROR_CANCELLED : 0;
            SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        }
        if (move && (src[0] | 0x20) == (dst[0] | 0x20) && src[1] == ':' && dst[1] == ':') {
            DeleteFileA(dst);
            if (MoveFileA(src, dst))
                return 0;
        }
        if (!CopyFileA(src, dst, FALSE))
            return (int)GetLastError();
        if (move)
            DeleteFileA(src);
        return 0;
    }
    if (move && (src[0] | 0x20) == (dst[0] | 0x20) && GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES &&
        MoveFileA(src, dst))
        return 0;
    CreateDirectoryA(dst, NULL);
    char pat[MAX_PATH], s2[MAX_PATH], d2[MAX_PATH];
    join(pat, sizeof pat, src, "*.*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp_(fd.cFileName, ".") || !strcmp_(fd.cFileName, ".."))
                continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (o->f & FOF_FILESONLY))
                continue;
            join(s2, sizeof s2, src, fd.cFileName);
            join(d2, sizeof d2, dst, fd.cFileName);
            int e = copy_tree(o, s2, d2, move);
            if (e) {
                FindClose(h);
                return e;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (move)
        RemoveDirectoryA(src);
    return 0;
}

static int has_wild(const char *p)
{
    for (; *p; p++)
        if (*p == '*' || *p == '?')
            return 1;
    return 0;
}

/* one source item (perhaps a wildcard) */
static int one(struct op *o, UINT func, const char *src, const char *dst, int multi_dst)
{
    if (has_wild(src)) {
        char dir[MAX_PATH], s2[MAX_PATH], d2[MAX_PATH];
        strncpy_(dir, src, sizeof dir);
        *(char *)base(dir) = 0;
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(src, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        int e = 0;
        do {
            if (!strcmp_(fd.cFileName, ".") || !strcmp_(fd.cFileName, ".."))
                continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (o->f & FOF_FILESONLY))
                continue;
            snprintf_(s2, sizeof s2, "%s%s", dir, fd.cFileName);
            if (dst)
                join(d2, sizeof d2, dst, fd.cFileName);
            e = one(o, func, s2, dst ? d2 : NULL, 1);
        } while (!e && !o->aborted && FindNextFileA(h, &fd));
        FindClose(h);
        return e;
    }
    switch (func) {
    case FO_DELETE: {
        DWORD a = GetFileAttributesA(src);
        if (a == INVALID_FILE_ATTRIBUTES)
            return ERROR_FILE_NOT_FOUND;
        if (!ask(o, (a & FILE_ATTRIBUTE_DIRECTORY) ? "Are you sure you want to remove the folder '%s' and all its contents?"
                                                   : "Are you sure you want to delete '%s'?", base(src)))
            return o->aborted ? ERROR_CANCELLED : 0;
        return del_tree(o, src);
    }
    case FO_RENAME:
        return MoveFileA(src, dst) ? 0 : (int)GetLastError();
    case FO_COPY:
    case FO_MOVE: {
        char d[MAX_PATH];
        /* into an existing folder, unless the target names each file */
        if (!multi_dst && is_dir_(dst))
            join(d, sizeof d, dst, base(src));
        else
            strncpy_(d, dst, sizeof d);
        return copy_tree(o, src, d, func == FO_MOVE);
    }
    }
    return ERROR_INVALID_PARAMETER;
}

int is_dir_(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

EXPORT int WINAPI SHFileOperationA(LPSHFILEOPSTRUCTA op)
{
    if (!op || !op->pFrom)
        return ERROR_INVALID_PARAMETER;
    struct op o = { op->hwnd, op->fFlags, 0, 0, 0 };
    op->fAnyOperationsAborted = FALSE;
    /* one confirmation for many items */
    int count = 0;
    for (const char *s = op->pFrom; *s; s += strlen(s) + 1)
        count++;
    if (op->wFunc == FO_DELETE && count > 1 && !(o.f & FOF_NOCONFIRMATION)) {
        char t[96];
        snprintf_(t, sizeof t, "Are you sure you want to delete these %d items?", count);
        if (MessageBoxA(o.w, t, "Confirm", MB_YESNO | MB_ICONQUESTION) != IDYES) {
            op->fAnyOperationsAborted = TRUE;
            return 0;
        }
        o.yes_all = 1;
    }
    const char *dst = op->pTo;
    int multi = (o.f & FOF_MULTIDESTFILES) != 0;
    if ((op->wFunc == FO_COPY || op->wFunc == FO_MOVE) && count > 1 && !multi && dst && *dst)
        CreateDirectoryA(dst, NULL);
    int err = 0;
    for (const char *s = op->pFrom; *s && !o.aborted; s += strlen(s) + 1) {
        err = one(&o, op->wFunc, s, dst, multi);
        if (err)
            break;
        if (multi && dst && *dst)
            dst += strlen(dst) + 1;
    }
    if (o.aborted)
        op->fAnyOperationsAborted = TRUE;
    if (err && err != ERROR_CANCELLED && !(o.f & FOF_NOERRORUI)) {
        char t[MAX_PATH + 64];
        snprintf_(t, sizeof t, "Cannot complete the operation (error %d).", err);
        MessageBoxA(o.w, t, "Error", MB_OK | MB_ICONSTOP);
    }
    return err == ERROR_CANCELLED ? 0 : err;
}

/* --------------------------------------------------- SHBrowseForFolder */

struct browse {
    BROWSEINFOA *bi;
    char cur[MAX_PATH];
};

static void br_fill(HWND d, struct browse *b)
{
    HWND l = GetDlgItem(d, IDC_BR_LIST);
    SendMessageA(l, WM_SETREDRAW, FALSE, 0);
    SendMessageA(l, LB_RESETCONTENT, 0, 0);
    char pat[MAX_PATH];
    unsigned n = strlen(b->cur);
    if (n > 3)
        SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"[..]");
    join(pat, sizeof pat, b->cur, "*.*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')
                continue;
            char t[MAX_PATH + 2];
            snprintf_(t, sizeof t, "[%s]", fd.cFileName);
            SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)t);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    SendMessageA(l, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(l, NULL, TRUE);
    SetDlgItemTextA(d, IDC_BR_PATH, b->cur);
    /* select the drive in the combo */
    HWND c = GetDlgItem(d, IDC_BR_DRIVES);
    int cnt = (int)SendMessageA(c, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < cnt; i++) {
        char t[16];
        SendMessageA(c, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
        if ((t[0] | 0x20) == (b->cur[0] | 0x20))
            SendMessageA(c, CB_SETCURSEL, (WPARAM)i, 0);
    }
    if (b->bi->lpfn)
        b->bi->lpfn(d, BFFM_SELCHANGED, (LPARAM)pidl_of_path(b->cur), b->bi->lParam);
}

static void br_enter(HWND d, struct browse *b)
{
    HWND l = GetDlgItem(d, IDC_BR_LIST);
    int i = (int)SendMessageA(l, LB_GETCURSEL, 0, 0);
    if (i < 0)
        return;
    char t[MAX_PATH];
    SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
    unsigned n = strlen(t);
    if (n < 3)
        return;
    t[n - 1] = 0;
    if (!strcmp_(t + 1, "..")) {
        char *bs = (char *)base(b->cur);
        if (bs > b->cur + 3)
            bs[-1] = 0;
        else
            b->cur[3] = 0;
    } else {
        char nw[MAX_PATH];
        join(nw, sizeof nw, b->cur, t + 1);
        strncpy_(b->cur, nw, sizeof b->cur);
    }
    br_fill(d, b);
}

static INT_PTR CALLBACK br_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct browse *b = (struct browse *)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG: {
        b = (struct browse *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)b);
        if (b->bi->lpszTitle)
            SetDlgItemTextA(d, IDC_BR_TITLE, b->bi->lpszTitle);
        HWND c = GetDlgItem(d, IDC_BR_DRIVES);
        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (drives & (1u << i)) {
                char t[8] = { (char)('A' + i), ':', '\\', 0 };
                SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)t);
            }
        br_fill(d, b);
        if (b->bi->lpfn)
            b->bi->lpfn(d, BFFM_INITIALIZED, 0, b->bi->lParam);
        return TRUE;
    }
    case BFFM_SETSELECTIONA:
        if (lp) {
            char p[MAX_PATH];
            if (wp)
                strncpy_(p, (const char *)lp, sizeof p);
            else if (!SHGetPathFromIDListA((LPCITEMIDLIST)lp, p))
                return 0;
            if (is_dir_(p)) {
                strncpy_(b->cur, p, sizeof b->cur);
                br_fill(d, b);
            }
        }
        return 0;
    case BFFM_SETSTATUSTEXTA:
        return 0;
    case BFFM_ENABLEOK:
        EnableWindow(GetDlgItem(d, IDOK), (BOOL)lp);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BR_LIST:
            if (HIWORD(wp) == LBN_DBLCLK)
                br_enter(d, b);
            return TRUE;
        case IDC_BR_DRIVES:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                char t[8];
                int i = (int)SendDlgItemMessageA(d, IDC_BR_DRIVES, CB_GETCURSEL, 0, 0);
                SendDlgItemMessageA(d, IDC_BR_DRIVES, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
                char p[MAX_PATH];
                strncpy_(p, t, sizeof p);
                if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES && !is_dir_(p)) {
                    char probe[8];
                    snprintf_(probe, sizeof probe, "%c:\\*.*", t[0]);
                    WIN32_FIND_DATAA fd;
                    HANDLE h = FindFirstFileA(probe, &fd);
                    if (h == INVALID_HANDLE_VALUE) {
                        MessageBoxA(d, "The drive is not ready.", NULL, MB_OK | MB_ICONEXCLAMATION);
                        br_fill(d, b);
                        return TRUE;
                    }
                    FindClose(h);
                }
                strncpy_(b->cur, p, sizeof b->cur);
                br_fill(d, b);
            }
            return TRUE;
        case IDOK:
            if (GetFocus() == GetDlgItem(d, IDC_BR_LIST) &&
                SendDlgItemMessageA(d, IDC_BR_LIST, LB_GETCURSEL, 0, 0) >= 0) {
                br_enter(d, b);
                return TRUE;
            }
            EndDialog(d, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

EXPORT LPITEMIDLIST WINAPI SHBrowseForFolderA(LPBROWSEINFOA bi)
{
    if (!bi)
        return NULL;
    struct browse b;
    b.bi = bi;
    if (!GetCurrentDirectoryA(sizeof b.cur, b.cur) || !b.cur[0])
        strncpy_(b.cur, "C:\\", sizeof b.cur);
    char root[MAX_PATH];
    if (bi->pidlRoot && SHGetPathFromIDListA(bi->pidlRoot, root) && is_dir_(root))
        strncpy_(b.cur, root, sizeof b.cur);
    if (DialogBoxParamA(shell_inst, MAKEINTRESOURCEA(IDD_BROWSE), bi->hwndOwner, br_proc, (LPARAM)&b) != IDOK)
        return NULL;
    if (bi->pszDisplayName)
        strncpy_(bi->pszDisplayName, base(b.cur)[0] ? base(b.cur) : b.cur, MAX_PATH);
    bi->iImage = 1;
    return pidl_of_path(b.cur);
}
