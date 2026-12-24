/* COMDLG32.DLL for win98rw: the Open and Save As dialogs of Windows 3.1.
 *
 * Windows 98 shows them to a program that asks for a hook procedure, a
 * template or several files without OFN_EXPLORER; the "Browse" button of
 * InstallShield 3 and 5 is one, with a template of its own that has only
 * the folders and the drives. The hook sees every message of the dialog
 * first and may answer it; the controls are those of dlgs.h, and a template
 * may leave out any of them or hide it.
 *
 * lst2 has the folders of the path, one below the other, and the folders
 * inside the last one; the lists are drawn here when they are owner-drawn.
 * What Windows 98 SE does is in docs/cleanroom/file-dialogs.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"
#include <shellapi.h>

enum { IC_FOLDER, IC_OPEN, IC_FLOPPY, IC_DISK, IC_CD };
#define LINE_HEIGHT 16

/* a name in capitals only (a short one) is shown in small letters */
static void pretty(char *s)
{
    for (const char *p = s; *p; p++)
        if (IsCharLowerA(*p))
            return;
    CharLowerA(s);
}

static int hooked(struct fd *f) { return (f->ofn->Flags & OFN_ENABLEHOOK) != 0; }

/* commdlg_LBSelChangedNotify */
static void tell(HWND d, struct fd *f, int id, int i, int what)
{
    if (hooked(f))
        f->ofn->lpfnHook(d, cd_lbsel, (WPARAM)id, MAKELONG(i, what));
}

/* ----------------------------------------------------------- the lists */

void old_fill(HWND d, struct fd *f)
{
    HWND ld = GetDlgItem(d, lst2), lf = GetDlgItem(d, lst1);
    char **dirs, **files, t[MAX_PATH];
    int nd, nf;
    fd_scan(f, &dirs, &nd, &files, &nf);
    SendMessageA(ld, WM_SETREDRAW, FALSE, 0);
    SendMessageA(lf, WM_SETREDRAW, FALSE, 0);
    SendMessageA(ld, LB_RESETCONTENT, 0, 0);
    SendMessageA(lf, LB_RESETCONTENT, 0, 0);
    /* the path: "c:\", then a line for each folder */
    snprintf_(t, sizeof t, "%c:\\", f->dir[0] | 0x20);
    SendMessageA(ld, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)t);
    f->depth = 1;
    f->picked = 0;
    for (const char *p = f->dir + 3; *p; ) {
        unsigned n = 0;
        while (p[n] && p[n] != '\\')
            n++;
        strncpy_(t, p, n + 1);
        SendMessageA(ld, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)t);
        f->depth++;
        p += n;
        while (*p == '\\')
            p++;
    }
    for (int i = 0; i < nd; i++)
        SendMessageA(ld, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)dirs[i]);
    for (int i = 0; i < nf; i++)
        SendMessageA(lf, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)files[i]);
    fd_scan_free(dirs, nd, files, nf);
    SendMessageA(ld, LB_SETCURSEL, (WPARAM)(f->depth - 1), 0);
    if (!(GetWindowLongA(lf, GWL_STYLE) & (LBS_EXTENDEDSEL | LBS_MULTIPLESEL)))
        SendMessageA(lf, LB_SETCURSEL, (WPARAM)-1, 0);
    SendMessageA(ld, WM_SETREDRAW, TRUE, 0);
    SendMessageA(lf, WM_SETREDRAW, TRUE, 0);
    if (ld)
        InvalidateRect(ld, NULL, TRUE);
    if (lf)
        InvalidateRect(lf, NULL, TRUE);
    SetDlgItemTextA(d, stc1, f->dir);
    HWND c = GetDlgItem(d, cmb2);
    int n = (int)SendMessageA(c, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < n; i++) {
        t[0] = 0;
        SendMessageA(c, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
        if ((t[0] | 0x20) == (f->dir[0] | 0x20))
            SendMessageA(c, CB_SETCURSEL, (WPARAM)i, 0);
    }
}

static void drives(HWND d)
{
    HWND c = GetDlgItem(d, cmb2);
    DWORD have = GetLogicalDrives();
    if (!c)
        return;
    for (int i = 0; i < 26; i++) {
        if (!(have & (1u << i)))
            continue;
        char root[4] = { (char)('A' + i), ':', '\\', 0 }, label[64] = "", t[80];
        /* only a hard disk is asked: a diskette or a CD would start */
        if (GetDriveTypeA(root) == DRIVE_FIXED && GetVolumeInformationA(root, label, sizeof label, NULL, NULL, NULL, NULL, 0))
            pretty(label);
        snprintf_(t, sizeof t, label[0] ? "%c: %s" : "%c:", 'a' + i, label);
        SendMessageA(c, CB_INSERTSTRING, (WPARAM)-1, (LPARAM)t);
    }
}

/* the folder of line i of lst2 */
static int open_line(HWND d, struct fd *f, int i)
{
    char to[MAX_PATH + 2];
    if (i < 0)
        return 0;
    if (i < f->depth) {                 /* one of the path: cut it there */
        strncpy_(to, f->dir, sizeof to);
        char *p = to + 3;
        for (int k = 0; k < i; k++) {
            while (*p && *p != '\\')
                p++;
            if (*p && k + 1 < i)
                p++;
        }
        *p = 0;
    } else {
        SendDlgItemMessageA(d, lst2, LB_GETTEXT, (WPARAM)i, (LPARAM)to);
    }
    if (!fd_go(d, f, to))
        return 0;
    tell(d, f, lst2, f->depth - 1, CD_LBSELCHANGE);
    return 1;
}

static void open_drive(HWND d, struct fd *f)
{
    HWND c = GetDlgItem(d, cmb2);
    int i = (int)SendMessageA(c, CB_GETCURSEL, 0, 0);
    char t[96] = "", drive[4], cur[MAX_PATH];
    char *part;
    if (i < 0 || SendMessageA(c, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t) < 2 || (t[0] | 0x20) == (f->dir[0] | 0x20))
        return;
    snprintf_(drive, sizeof drive, "%c:", t[0]);
    /* the drive's own current folder */
    if (!GetFullPathNameA(drive, sizeof cur, cur, &part) || !fd_go(d, f, cur)) {
        if (!fd_go(d, f, drive)) {
            fd_no_drive(d, drive);
            old_fill(d, f);
            return;
        }
    }
    tell(d, f, cmb2, (int)SendMessageA(c, CB_GETCURSEL, 0, 0), CD_LBSELCHANGE);
}

/* the names chosen in lst1 */
static void chosen(HWND d, struct fd *f)
{
    HWND l = GetDlgItem(d, lst1);
    char t[MAX_PATH];
    if (!(GetWindowLongA(l, GWL_STYLE) & (LBS_EXTENDEDSEL | LBS_MULTIPLESEL))) {
        int i = (int)SendMessageA(l, LB_GETCURSEL, 0, 0);
        if (i < 0 || SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t) < 0)
            return;
        pretty(t);
        SetDlgItemTextA(d, edt1, t);
        tell(d, f, lst1, i, CD_LBSELCHANGE);
        return;
    }
    char all[1024];
    unsigned k = 0;
    int n = (int)SendMessageA(l, LB_GETCOUNT, 0, 0);
    all[0] = 0;
    for (int i = 0; i < n; i++) {
        if (SendMessageA(l, LB_GETSEL, (WPARAM)i, 0) <= 0)
            continue;
        SendMessageA(l, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
        if (k + strlen(t) + 2 > sizeof all)
            break;
        snprintf_(all + k, sizeof all - k, k ? " %s" : "%s", t);
        k += strlen(all + k);
    }
    SetDlgItemTextA(d, edt1, all);
    tell(d, f, lst1, (int)SendMessageA(l, LB_GETCARETINDEX, 0, 0), CD_LBSELADD);
}

/* ------------------------------------------------------------- drawing */

/* SHELL32's small pictures, asked for once a dialog that draws them opens */
static void load_icons(struct fd *f)
{
    static const struct { const char *name; DWORD attr; UINT flags; UINT type; } what[] = {
        { "folder", FILE_ATTRIBUTE_DIRECTORY, 0, 0 },
        { "folder", FILE_ATTRIBUTE_DIRECTORY, SHGFI_OPENICON, 0 },
        { NULL, FILE_ATTRIBUTE_DIRECTORY, 0, DRIVE_REMOVABLE },
        { NULL, FILE_ATTRIBUTE_DIRECTORY, 0, DRIVE_FIXED },
        { NULL, FILE_ATTRIBUTE_DIRECTORY, 0, DRIVE_CDROM },
    };
    HMODULE h = LoadLibraryA("SHELL32.DLL");
    DWORD_PTR (WINAPI *info)(LPCSTR, DWORD, SHFILEINFOA *, UINT, UINT) = h ? (void *)GetProcAddress(h, "SHGetFileInfoA") : NULL;
    for (int i = 0; info && i < 5; i++) {
        SHFILEINFOA fi;
        char root[4] = "A:\\";
        const char *name = what[i].name;
        if (!name) {                    /* the first drive of the kind */
            DWORD have = GetLogicalDrives();
            while (root[0] <= 'Z' && !((have & (1u << (root[0] - 'A'))) && GetDriveTypeA(root) == what[i].type))
                root[0]++;
            if (root[0] > 'Z')
                continue;
            name = root;
        }
        memset(&fi, 0, sizeof fi);
        if (info(name, what[i].attr, &fi, sizeof fi, SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES | what[i].flags))
            f->icons[i] = fi.hIcon;
    }
    if (h)
        FreeLibrary(h);
}

static BOOL draw(struct fd *f, DRAWITEMSTRUCT *q)
{
    char t[MAX_PATH];
    int combo = q->CtlType == ODT_COMBOBOX, icon = -1, x = 4;
    if (q->CtlID != lst1 && q->CtlID != lst2 && q->CtlID != cmb2)
        return FALSE;
    /* the folder shown is marked only while the list has the focus */
    int sel = (q->itemState & ODS_SELECTED) && (q->CtlID != lst2 || (q->itemState & ODS_FOCUS));
    COLORREF bk = SetBkColor(q->hDC, GetSysColor(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    COLORREF fg = SetTextColor(q->hDC, GetSysColor(sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    t[0] = 0;
    if (q->itemID != (UINT)-1)
        SendMessageA(q->hwndItem, combo ? CB_GETLBTEXT : LB_GETTEXT, q->itemID, (LPARAM)t);
    if (q->CtlID == lst2) {
        int in = (int)q->itemID < f->depth;     /* a folder of the path */
        icon = in ? IC_OPEN : IC_FOLDER;
        x += 4 * (in ? (int)q->itemID : f->depth);
    } else if (combo && t[0]) {
        char root[4] = { t[0], ':', '\\', 0 };
        UINT k = GetDriveTypeA(root);
        icon = k == DRIVE_REMOVABLE ? IC_FLOPPY : k == DRIVE_CDROM ? IC_CD : IC_DISK;
    }
    if (q->CtlID != cmb2)
        pretty(t);
    TEXTMETRICA tm;
    GetTextMetricsA(q->hDC, &tm);
    int h = q->rcItem.bottom - q->rcItem.top;
    ExtTextOutA(q->hDC, q->rcItem.left + (icon < 0 ? 2 : x + 20), q->rcItem.top + (h - tm.tmHeight) / 2,
                ETO_OPAQUE | ETO_CLIPPED, &q->rcItem, t, strlen(t), NULL);
    if (icon >= 0 && f->icons[icon])
        DrawIconEx(q->hDC, q->rcItem.left + x, q->rcItem.top + (h - 16) / 2, f->icons[icon], 16, 16, 0, NULL, DI_NORMAL);
    SetBkColor(q->hDC, bk);
    SetTextColor(q->hDC, fg);
    if (q->itemState & ODS_FOCUS)
        DrawFocusRect(q->hDC, &q->rcItem);
    return TRUE;
}

static BOOL measure(HWND d, MEASUREITEMSTRUCT *q)
{
    if (q->CtlID != lst1 && q->CtlID != lst2 && q->CtlID != cmb2)
        return FALSE;
    TEXTMETRICA tm;
    HDC dc = GetDC(d);
    HFONT font = (HFONT)SendMessageA(d, WM_GETFONT, 0, 0), was = font ? SelectObject(dc, font) : NULL;
    GetTextMetricsA(dc, &tm);
    if (was)
        SelectObject(dc, was);
    ReleaseDC(d, dc);
    q->itemHeight = q->CtlID == lst1 ? (UINT)tm.tmHeight : max(LINE_HEIGHT, (UINT)tm.tmHeight);
    return TRUE;
}

/* --------------------------------------------------------- dialog proc */

static INT_PTR init(HWND d, struct fd *f, WPARAM wp)
{
    OPENFILENAMEA *o = f->ofn;
    SetWindowLongA(d, DWL_USER, (LONG)f);
    if ((GetWindowLongA(GetDlgItem(d, lst2), GWL_STYLE) & LBS_OWNERDRAWFIXED) ||
        (GetWindowLongA(GetDlgItem(d, cmb2), GWL_STYLE) & CBS_OWNERDRAWFIXED))
        load_icons(f);
    fd_setup(d, f);
    drives(d);
    fd_types(d, f);
    int filter = o->lpstrFilter && o->lpstrFilter[0];
    if (!filter && o->lpstrFile[0])     /* only what is named */
        strncpy_(f->pat, path_base(o->lpstrFile), sizeof f->pat);
    SetDlgItemTextA(d, edt1, filter ? f->pat : "");
    if (filter)
        tell(d, f, cmb1, (int)SendDlgItemMessageA(d, cmb1, CB_GETCURSEL, 0, 0), CD_LBSELCHANGE);
    fd_start(d, f);
    tell(d, f, cmb2, (int)SendDlgItemMessageA(d, cmb2, CB_GETCURSEL, 0, 0), CD_LBSELCHANGE);
    SendDlgItemMessageA(d, edt1, EM_SETSEL, 0, -1);
    /* last, so that a hook finds the dialog filled */
    return hooked(f) ? (INT_PTR)o->lpfnHook(d, WM_INITDIALOG, wp, (LPARAM)o) : TRUE;
}

static BOOL command(HWND d, struct fd *f, int id, int code)
{
    switch (id) {
    case lst2:
        if (code == LBN_SELCHANGE)
            f->picked = 1;
        else if (code == LBN_DBLCLK)
            open_line(d, f, (int)SendDlgItemMessageA(d, lst2, LB_GETCURSEL, 0, 0));
        return TRUE;
    case lst1:
        if (code == LBN_SELCHANGE)
            chosen(d, f);
        else if (code == LBN_DBLCLK)
            SendMessageA(d, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(d, IDOK));
        return TRUE;
    case cmb1:
        if (code == CBN_SELCHANGE) {
            int i = (int)SendDlgItemMessageA(d, cmb1, CB_GETCURSEL, 0, 0);
            if (i < 0)
                return TRUE;
            fd_type_pattern(f, i);
            SetDlgItemTextA(d, edt1, f->pat);
            old_fill(d, f);
            tell(d, f, cmb1, i, CD_LBSELCHANGE);
        }
        return TRUE;
    case cmb2:
        /* while the list is open the arrows pass over drives */
        if (code == CBN_CLOSEUP || (code == CBN_SELCHANGE && !SendDlgItemMessageA(d, cmb2, CB_GETDROPPEDSTATE, 0, 0)))
            open_drive(d, f);
        return TRUE;
    case pshHelp:
        if (f->ofn->hwndOwner)
            SendMessageA(f->ofn->hwndOwner, cd_help, (WPARAM)d, (LPARAM)f->ofn);
        return TRUE;
    case IDOK: {
        /* Enter on a folder just picked in the list goes there */
        HWND l = GetDlgItem(d, lst2);
        int i = (int)SendMessageA(l, LB_GETCURSEL, 0, 0);
        if (f->picked && l && GetFocus() == l && i >= 0 && i != f->depth - 1) {
            open_line(d, f, i);
            return TRUE;
        }
        if (fd_finish(d, f) == 2)
            EndDialog(d, 1);
        return TRUE;
    }
    case IDCANCEL:
        EndDialog(d, 0);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK old_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct fd *f = (struct fd *)GetWindowLongA(d, DWL_USER);
    if (m == WM_INITDIALOG)
        return init(d, (struct fd *)lp, wp);
    if (!f)                             /* before WM_INITDIALOG: the lists ask for their heights */
        f = TlsGetValue(cd_tls);
    if (!f)
        return FALSE;
    if (hooked(f)) {
        INT_PTR r = (INT_PTR)f->ofn->lpfnHook(d, m, wp, lp);
        if (r)
            return r;
    }
    switch (m) {
    case WM_MEASUREITEM:
        return measure(d, (MEASUREITEMSTRUCT *)lp);
    case WM_DRAWITEM:
        return draw(f, (DRAWITEMSTRUCT *)lp);
    case WM_COMMAND:
        return command(d, f, LOWORD(wp), HIWORD(wp));
    case WM_DESTROY:
        for (int i = 0; i < 5; i++)
            if (f->icons[i])
                DestroyIcon(f->icons[i]);
        break;
    }
    return FALSE;
}
