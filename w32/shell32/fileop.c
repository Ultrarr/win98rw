/* SHELL32.DLL for win98rw: SHFileOperation and SHBrowseForFolder.
 *
 * SHFileOperation takes the documented double-0-terminated lists. Copy
 * and move take wildcards and whole trees; a move on the same drive is a
 * rename. A file that is replaced goes only when the new one is complete
 * and in its place, and the source of a copy to another drive only when
 * the copy is on the disk (H34, docs/testing/shell.md). There is no
 * Recycle Bin: FOF_ALLOWUNDO deletes for good. Unless
 * FOF_NOCONFIRMATION, deleting and replacing ask first (FOF_SILENT only
 * hides progress, which we never show anyway).
 *
 * SHBrowseForFolder is a small dialog (shell32.rc): the current folder,
 * its subfolders and the drives; Enter or a double click goes into a
 * folder, OK returns the one shown.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"
#define PUT_PREFIX "SH"
#include "../../common/putfile.h"

/* ----------------------------------------------------- SHFileOperation */

struct op {
    HWND w;
    FILEOP_FLAGS f;
    int yes_all, aborted;
    int mkdir_ok;                   /* the user let us make a missing folder */
    /* What a move has copied and may delete: paths one after another, a
     * folder after what was in it. They go in the end, after one flush. */
    char *moved;
    unsigned moved_len, moved_size;
    unsigned item;                  /* where the part of this name in pFrom begins */
    int flush;                      /* some went to another drive */
    struct replaced put;            /* old files that wait for a flush */
};

/* dir\name in MAX_PATH bytes; 0 if it does not fit: a cut path is another file */
static int join(char *d, const char *dir, const char *name)
{
    if (strlen(dir) + 1 + strlen(name) >= MAX_PATH) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return 0;
    }
    path_join(d, MAX_PATH, dir, name);
    return 1;
}

/* why FindFirstFile or FindNextFile gave no file; 0: there are no more */
static int list_error(void)
{
    DWORD e = GetLastError();
    return e == ERROR_NO_MORE_FILES || e == ERROR_FILE_NOT_FOUND ? 0 : (int)e;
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

int del_tree(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY))
        return remove_entry(path, a) ? 0 : (int)GetLastError();
    char pat[MAX_PATH], sub[MAX_PATH];
    path_join(pat, sizeof pat, path, "*.*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (is_dots(fd.cFileName))
                continue;
            int e = join(sub, path, fd.cFileName) ? del_tree(sub) : ERROR_FILENAME_EXCED_RANGE;
            if (e) {
                FindClose(h);
                return e;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return remove_entry(path, a) ? 0 : (int)GetLastError();
}

int make_dirs(const char *path)
{
    char d[MAX_PATH];
    strncpy_(d, path, sizeof d);
    for (char *p = d + 3; *p; p++)
        if (*p == '\\') {
            *p = 0;
            CreateDirectoryA(d, NULL);
            *p = '\\';
        }
    return CreateDirectoryA(d, NULL) || is_dir(d);
}

/* the folders above PATH that do not exist yet; a copy or move makes them
 * (after asking, unless FOF_NOCONFIRMMKDIR) */
static int make_parents(struct op *o, const char *path)
{
    char d[MAX_PATH];
    strncpy_(d, path, sizeof d);
    char *b = (char *)path_base(d);
    if (b <= d + 3)                         /* "C:\file": the root */
        return 0;
    b[-1] = 0;
    if (is_dir(d))
        return 0;
    if (!(o->f & FOF_NOCONFIRMMKDIR) && !o->mkdir_ok) {
        if (!ask(o, "The folder '%s' does not exist.\n\nDo you want to create it?", d))
            return ERROR_CANCELLED;
        o->mkdir_ok = 1;
    }
    return make_dirs(d) ? 0 : (int)GetLastError();
}

/* Is b the folder a or inside it, by name? */
static int inside(const char *a, const char *b)
{
    unsigned n = strlen(a);
    if (n && a[n - 1] == '\\')
        n--;
    return !strncmp_i(a, b, n) && (!b[n] || b[n] == '\\');
}

/* a move is done with PATH; 0 or the error */
static int moved(struct op *o, const char *path)
{
    unsigned n = strlen(path) + 1;
    if (o->moved_len + n > o->moved_size) {
        unsigned size = o->moved_size * 2 + 4096;
        char *p = o->moved ? HeapReAlloc(GetProcessHeap(), 0, o->moved, size) : HeapAlloc(GetProcessHeap(), 0, size);
        if (!p)
            return ERROR_NOT_ENOUGH_MEMORY;
        o->moved = p;
        o->moved_size = size;
    }
    memcpy(o->moved + o->moved_len, path, n);
    o->moved_len += n;
    return 0;
}

/* the user must know where an old file is that could not get its name back */
static void left_as(struct op *o, const char *dst, const char *stranded)
{
    char t[MAX_PATH * 2 + 64];
    if (o->f & FOF_NOERRORUI)
        return;
    snprintf_(t, sizeof t, "Cannot replace '%s'. The old file is now '%s'.", dst, stranded);
    MessageBoxA(o->w, t, "Error", MB_OK | MB_ICONSTOP);
}

/* settle(): 0 or the error. If the old files had to come back, no source of
 * a copy may go. */
static int settle_put(struct op *o, const char *also)
{
    char stranded[MAX_PATH];
    int restored;
    if (settle(&o->put, also, stranded, &restored))
        return 0;
    int e = (int)GetLastError();
    o->moved_len = 0;
    if (stranded[0])
        left_as(o, "a file", stranded);
    return e;
}

/* Deletes them after one flush of the drive of dst, the target of pTo; all
 * stay if the copies did not reach the disk, and those of the last name if
 * the user stopped the operation there. */
static int remove_moved(struct op *o, const char *dst)
{
    int e = 0;
    if (o->aborted && o->moved_len > o->item)
        o->moved_len = o->item;
    if (o->moved_len) {
        if (o->flush && (e = settle_put(o, dst)) != 0)
            ;
        else
            for (const char *p = o->moved; p < o->moved + o->moved_len; p += strlen(p) + 1)
                if (!remove_entry(p, GetFileAttributesA(p)) && !e)
                    e = (int)GetLastError();
    }
    o->moved_len = o->item = 0;
    o->flush = 0;
    return e;
}

/* put_file; 0 or the error */
static int replace(struct op *o, const char *from, const char *dst, int is_moved)
{
    char stranded[MAX_PATH];
    int e = put_room(&o->put, dst) ? 0 : settle_put(o, NULL);
    if (e || put_file(&o->put, from, dst, is_moved, stranded))
        return e;
    e = (int)GetLastError();
    if (stranded[0])
        left_as(o, dst, stranded);
    return e;
}

/* a copy of src next to the file dst, then in its place; 0 or the error */
static int copy_over(struct op *o, const char *src, const char *dst)
{
    char temp[MAX_PATH];
    int e = 0;
    /* refused if a program uses dst, or if it is src by another path */
    HANDLE s = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (s == INVALID_HANDLE_VALUE)
        return (int)GetLastError();
    HANDLE d = CreateFileA(dst, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (d == INVALID_HANDLE_VALUE)
        e = (int)GetLastError();
    else
        CloseHandle(d);
    CloseHandle(s);
    if (e)
        return e;
    if (!temp_beside(temp, dst))
        return (int)GetLastError();
    e = CopyFileA(src, temp, FALSE) ? replace(o, temp, dst, 0) : (int)GetLastError();
    if (e) {
        SetFileAttributesA(temp, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(temp);
    }
    return e;
}

static int copy_new(struct op *o, const char *src, const char *dst, int exists)
{
    return exists ? copy_over(o, src, dst) : CopyFileA(src, dst, TRUE) ? 0 : (int)GetLastError();
}

static int copy_file(struct op *o, const char *src, const char *dst, int move, int same_drive, int *skipped)
{
    DWORD there = GetFileAttributesA(dst);
    int e, exists = there != INVALID_FILE_ATTRIBUTES;
    if (exists) {
        if ((o->f & FOF_RENAMEONCOLLISION) || (there & FILE_ATTRIBUTE_DIRECTORY))
            return ERROR_ALREADY_EXISTS;
        if (!ask(o, "This folder already contains a file named '%s'.\n\nReplace it?", path_base(dst))) {
            *skipped = 1;
            return o->aborted ? ERROR_CANCELLED : 0;
        }
    }
    if (move && same_drive)
        return replace(o, src, dst, 1);
    e = copy_new(o, src, dst, exists);
    if (settle_helps(&o->put, (DWORD)e)) {
        int e2 = settle_put(o, NULL);
        e = e2 ? e2 : copy_new(o, src, dst, exists);
    }
    if (e || !move)
        return e;
    o->flush = 1;
    return moved(o, src);
}

/* Copies or moves a file or a folder; 0 or the error. A move that is not a
 * rename notes what may be deleted after it: a file with its copy, and a
 * folder with nothing else in it. SKIPPED is set if something stays. */
static int copy_tree(struct op *o, const char *src, const char *dst, int move, int *skipped)
{
    DWORD a = GetFileAttributesA(src);
    if (a == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;
    int pe = make_parents(o, dst);
    if (pe)
        return pe;
    int same_drive = (src[0] | 0x20) == (dst[0] | 0x20) && src[1] == ':' && dst[1] == ':';
    if (!(a & FILE_ATTRIBUTE_DIRECTORY))
        return copy_file(o, src, dst, move, same_drive, skipped);
    if (inside(src, dst))
        return ERROR_ACCESS_DENIED;
    if (move && same_drive && GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES && MoveFileA(src, dst))
        return 0;
    if (!CreateDirectoryA(dst, NULL)) {
        int e = (int)GetLastError();
        if (!is_dir(dst))
            return e;
    }
    char pat[MAX_PATH], s2[MAX_PATH], d2[MAX_PATH];
    if (!join(pat, src, "*.*"))
        return ERROR_FILENAME_EXCED_RANGE;
    WIN32_FIND_DATAA fd;
    int e = 0, stays = 0;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        e = list_error();
    } else {
        do {
            if (is_dots(fd.cFileName))
                continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (o->f & FOF_FILESONLY)) {
                stays = 1;
                continue;
            }
            if (join(s2, src, fd.cFileName) && join(d2, dst, fd.cFileName))
                e = copy_tree(o, s2, d2, move, &stays);
            else
                e = ERROR_FILENAME_EXCED_RANGE;
        } while (!e && FindNextFileA(h, &fd));
        if (!e)
            e = list_error();       /* the rest of the folder was not read */
        FindClose(h);
    }
    if (stays)
        *skipped = 1;
    return e || stays || !move ? e : moved(o, src);
}

/* one source item (perhaps a wildcard) */
static int one(struct op *o, UINT func, const char *src, const char *dst, int multi_dst)
{
    if (has_wild(src)) {
        char dir[MAX_PATH], s2[MAX_PATH], d2[MAX_PATH];
        strncpy_(dir, src, sizeof dir);
        *(char *)path_base(dir) = 0;
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(src, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        int e = 0;
        do {
            if (is_dots(fd.cFileName))
                continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (o->f & FOF_FILESONLY))
                continue;
            if (strlen(dir) + strlen(fd.cFileName) >= sizeof s2 || (dst && !join(d2, dst, fd.cFileName))) {
                e = ERROR_FILENAME_EXCED_RANGE;
                break;
            }
            snprintf_(s2, sizeof s2, "%s%s", dir, fd.cFileName);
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
                                                   : "Are you sure you want to delete '%s'?", path_base(src)))
            return o->aborted ? ERROR_CANCELLED : 0;
        return del_tree(src);
    }
    case FO_RENAME:
        return MoveFileA(src, dst) ? 0 : (int)GetLastError();
    case FO_COPY:
    case FO_MOVE: {
        char d[MAX_PATH];
        /* into an existing folder, unless the target names each file */
        if (multi_dst || !is_dir(dst))
            strncpy_(d, dst, sizeof d);
        else if (!join(d, dst, path_base(src)))
            return ERROR_FILENAME_EXCED_RANGE;
        int skipped = 0;
        return copy_tree(o, src, d, func == FO_MOVE, &skipped);
    }
    }
    return ERROR_INVALID_PARAMETER;
}

EXPORT int WINAPI SHFileOperationA(LPSHFILEOPSTRUCTA op)
{
    if (!op || !op->pFrom)
        return ERROR_INVALID_PARAMETER;
    struct op o = { .w = op->hwnd, .f = op->fFlags };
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
    int err = 0;
    if ((op->wFunc == FO_COPY || op->wFunc == FO_MOVE) && count > 1 && !multi && dst && *dst &&
        !CreateDirectoryA(dst, NULL) && !is_dir(dst))
        err = ERROR_ALREADY_EXISTS;     /* a file: each source would replace the one before */
    for (const char *s = op->pFrom; !err && *s && !o.aborted; s += strlen(s) + 1) {
        /* Targets named one by one may be sources too: then what waits goes
         * first, for a folder with files under a temporary name in it. */
        if (multi && (has_wild(s) || is_dir(s)) && (err = settle_put(&o, NULL)) != 0)
            break;
        o.item = o.moved_len;
        err = one(&o, op->wFunc, s, dst, multi);
        if (multi && dst && *dst) {
            int e = remove_moved(&o, dst);
            if (!err)
                err = e;
            dst += strlen(dst) + 1;
        }
    }
    /* also after an error: these have their copies */
    int e = remove_moved(&o, dst);
    if (!e)
        e = settle_put(&o, NULL);
    if (e && (!err || err == ERROR_CANCELLED))
        err = e;
    if (o.put.names)
        HeapFree(GetProcessHeap(), 0, o.put.names);
    if (o.moved)
        HeapFree(GetProcessHeap(), 0, o.moved);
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
    path_join(pat, sizeof pat, b->cur, "*.*");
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
        path_up(b->cur);
    } else {
        char nw[MAX_PATH];
        path_join(nw, sizeof nw, b->cur, t + 1);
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
            if (is_dir(p)) {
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
                if (GetFileAttributesA(t) == INVALID_FILE_ATTRIBUTES) {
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
                strncpy_(b->cur, t, sizeof b->cur);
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
    if (bi->pidlRoot && SHGetPathFromIDListA(bi->pidlRoot, root) && is_dir(root))
        strncpy_(b.cur, root, sizeof b.cur);
    if (DialogBoxParamA(shell_inst, MAKEINTRESOURCEA(IDD_BROWSE), bi->hwndOwner, br_proc, (LPARAM)&b) != IDOK)
        return NULL;
    if (bi->pszDisplayName)
        strncpy_(bi->pszDisplayName, path_base(b.cur)[0] ? path_base(b.cur) : b.cur, MAX_PATH);
    bi->iImage = 1;
    return pidl_of_path(b.cur);
}
