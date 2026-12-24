/* APPTEST, checks 70-76: the Open and Save As dialogs of COMDLG32 with a
 * program's hook procedure and template, in the style of Windows 3.1 (what
 * InstallShield's "Browse" button uses) and in the Explorer style.
 * Expected values are those of Windows 98 SE (docs/cleanroom/file-dialogs.md).
 * The hook works the dialogs, which stay hidden or are closed at once.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include <dlgs.h>
#include <stdio.h>
#include <string.h>
#include "filedlg.h"

#define DIR "C:\\APPDLG$"
#define MANY 1100                       /* files in one folder */
#define OLD(check) ((check) < 73 || (check) == 76)     /* the style of Windows 3.1 */
#define WM_WORK (WM_APP + 1)

static OPENFILENAMEA ofn;
static char file[600], title[MAX_PATH];
static UINT lbsel, fileok, helpmsg;
static HWND owner;
static HINSTANCE inst;
static int which, step, veto, nhelp, nfileok, nmeasure, init_ok, last_sel;
static char seen[64];                   /* the CDN_* codes in order */
static struct file_dialog_failure bad;

#define T(n, cond, what, value) \
    do { if (!(cond) && !bad.check) bad.check = (n), bad.name = (what), bad.got = (long)(value); } while (0)

static int count(HWND d, int id, UINT m) { return (int)SendDlgItemMessageA(d, id, m, 0, 0); }

static int text_is(HWND d, int id, const char *want)
{
    char t[MAX_PATH] = "";
    GetDlgItemTextA(d, id, t, sizeof t);
    return !lstrcmpiA(t, want);
}

static int line_is(HWND d, int id, int i, const char *want)
{
    char t[MAX_PATH] = "";
    SendDlgItemMessageA(d, id, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
    return !lstrcmpiA(t, want);
}

static int cwd_is(const char *want)
{
    char t[MAX_PATH] = "";
    GetCurrentDirectoryA(sizeof t, t);
    return !lstrcmpiA(t, want);
}

static void choose(HWND d, int id, int i, int code)
{
    SendDlgItemMessageA(d, id, LB_SETCURSEL, (WPARAM)i, 0);
    SendMessageA(d, WM_COMMAND, MAKEWPARAM(id, code), (LPARAM)GetDlgItem(d, id));
}

static void type(HWND d, const char *name)
{
    SetDlgItemTextA(d, edt1, name);
    SendMessageA(d, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(d, IDOK));
}

/* a folder with many files; SE fills the list by posted messages */
static void work_many(HWND d)
{
    if (step++ < 8 && count(d, lst1, LB_GETCOUNT) < MANY) {
        PostMessageA(d, WM_WORK, 0, 0);
        return;
    }
    T(76, count(d, lst1, LB_GETCOUNT) == MANY, "all files of a large folder", count(d, lst1, LB_GETCOUNT));
    T(76, line_is(d, lst1, 0, "f0000.txt") && line_is(d, lst1, MANY - 1, "f1099.txt"), "sorted by name", 0);
    EndDialog(d, 0);
}

/* the old style with the template: folders, drives, types, names */
static void work_old(HWND d)
{
    int n = 71;
    switch (step++) {
    case 0:
        T(n, count(d, lst2, LB_GETCOUNT) == 4, "folders shown", count(d, lst2, LB_GETCOUNT));
        T(n, line_is(d, lst2, 0, "c:\\") && line_is(d, lst2, 1, "APPDLG$") && line_is(d, lst2, 2, "Alpha") &&
             line_is(d, lst2, 3, "beta"), "the path, then the folders in it", 0);
        T(n, count(d, lst2, LB_GETCURSEL) == 1, "the folder shown is chosen", count(d, lst2, LB_GETCURSEL));
        T(n, count(d, lst1, LB_GETCOUNT) == 1 && line_is(d, lst1, 0, "one.txt"), "files of the type", count(d, lst1, LB_GETCOUNT));
        T(n, count(d, cmb2, CB_GETCOUNT) > 0 && count(d, cmb2, CB_GETCURSEL) >= 0, "drives", count(d, cmb2, CB_GETCOUNT));
        T(n, count(d, cmb1, CB_GETCOUNT) == 2, "types", count(d, cmb1, CB_GETCOUNT));
        T(n, text_is(d, stc1, DIR) && text_is(d, edt1, "*.txt"), "the folder and the pattern", 0);
        T(n, cwd_is(DIR), "the folder shown is the current one", 0);
        T(n, !(GetWindowLongA(GetDlgItem(d, chx1), GWL_STYLE) & WS_VISIBLE), "OFN_HIDEREADONLY", 0);
        T(n, count(d, lst2, LB_GETITEMHEIGHT) == 16, "line height", count(d, lst2, LB_GETITEMHEIGHT));
        break;
    case 1:                             /* into a folder: only the double click goes */
        choose(d, lst2, 3, LBN_SELCHANGE);
        T(n, cwd_is(DIR), "a click only chooses", 0);
        last_sel = -1;
        choose(d, lst2, 3, LBN_DBLCLK);
        T(n, cwd_is(DIR "\\beta") && text_is(d, stc1, DIR "\\beta"), "a double click opens the folder", 0);
        T(n, last_sel == lst2, "commdlg_LBSelChangedNotify", last_sel);
        T(n, count(d, lst2, LB_GETCOUNT) == 4 && line_is(d, lst2, 3, "Long folder name"), "its folders", count(d, lst2, LB_GETCOUNT));
        choose(d, lst2, 1, LBN_DBLCLK);
        T(n, cwd_is(DIR), "back by the path", 0);
        break;
    case 2:                             /* Enter in the list of folders */
        SetFocus(GetDlgItem(d, lst2));
        choose(d, lst2, 2, LBN_SELCHANGE);
        SendMessageA(d, WM_COMMAND, IDOK, 0);
        T(n, cwd_is(DIR "\\Alpha"), "Enter opens the folder", 0);
        type(d, "..");
        T(n, cwd_is(DIR), "a typed folder", 0);
        break;
    case 3: case 4: case 6: case 7:     /* SE fills the lists by posted messages */
        break;
    case 5:
        type(d, "*.dat");
        break;
    case 8:
        T(n, count(d, lst1, LB_GETCOUNT) == 1 && line_is(d, lst1, 0, "two.dat"), "a typed pattern", count(d, lst1, LB_GETCOUNT));
        choose(d, lst1, 0, LBN_SELCHANGE);
        T(n, text_is(d, edt1, "two.dat") && last_sel == lst1, "a file chosen", last_sel);
        break;
    default:
        n = 72;
        SendMessageA(d, WM_COMMAND, pshHelp, 0);
        T(n, nhelp == 1, "commdlg_help to the owner", nhelp);
        veto = 1;
        type(d, "new");
        T(n, nfileok == 1 && IsWindow(d), "commdlg_FileNameOK refused", nfileok);
        T(n, !strcmp(file, DIR "\\new.txt"), "the name at commdlg_FileNameOK", 0);
        veto = 0;
        type(d, "new");
        T(n, nfileok == 2, "commdlg_FileNameOK", nfileok);
        return;
    }
    PostMessageA(d, WM_WORK, 0, 0);
}

/* the Explorer style: d is the child window */
static void work_new(HWND d)
{
    HWND p = GetParent(d);
    char t[MAX_PATH];
    int n = which;
    switch (step++) {
    case 0: {
        RECT c, r, s;
        GetClientRect(p, &c);
        GetWindowRect(d, &r);
        MapWindowPoints(NULL, p, (POINT *)&r, 2);
        T(n, r.left == 0 && r.top == 0, "the child's place", r.top);
        GetWindowRect(GetDlgItem(d, 500), &s);
        MapWindowPoints(NULL, p, (POINT *)&s, 2);
        if (which == 74)                /* below the dialog's controls */
            T(n, s.top >= 239 && s.bottom < c.bottom, "a template without stc32", s.top);
        if (which == 75) {              /* right of stc32, which grew */
            T(n, r.right == c.right && r.bottom == c.bottom, "the child's size", r.right);
            GetWindowRect(GetDlgItem(p, edt1), &r);
            MapWindowPoints(NULL, p, (POINT *)&r, 2);
            T(n, s.left > r.right, "a control right of stc32", s.left);
        }
        T(n, SendMessageA(p, CDM_GETFOLDERPATH, sizeof t, (LPARAM)t) == (LRESULT)sizeof DIR && !lstrcmpiA(t, DIR),
          "CDM_GETFOLDERPATH", 0);
        T(n, SendMessageA(p, CDM_GETSPEC, sizeof t, (LPARAM)t) == 1, "CDM_GETSPEC of no name", 0);
        SendMessageA(p, CDM_SETCONTROLTEXT, edt1, (LPARAM)"two.dat");
        T(n, SendMessageA(p, CDM_GETSPEC, sizeof t, (LPARAM)t) == 8 && !strcmp(t, "two.dat"), "CDM_GETSPEC", 0);
        SendMessageA(p, CDM_GETFILEPATH, sizeof t, (LPARAM)t);
        T(n, !lstrcmpiA(t, DIR "\\two.dat"), "CDM_GETFILEPATH", 0);
        T(n, SendMessageA(p, CDM_GETFOLDERIDLIST, 0, 0) > 2, "CDM_GETFOLDERIDLIST", 0);
        SendMessageA(p, CDM_HIDECONTROL, cmb1, 0);
        T(n, !(GetWindowLongA(GetDlgItem(p, cmb1), GWL_STYLE) & WS_VISIBLE), "CDM_HIDECONTROL", 0);
        SendMessageA(p, CDM_SETDEFEXT, 0, (LPARAM)"zzz");
        break;
    }
    case 1:
        T(n, !strncmp(seen, "021", 3), "CDN_INITDONE, FOLDERCHANGE, SELCHANGE", seen[0]);
        seen[0] = 0;
        SendDlgItemMessageA(p, cmb1, CB_SETCURSEL, 1, 0);
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(cmb1, CBN_SELENDOK), (LPARAM)GetDlgItem(p, cmb1));
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(cmb1, CBN_SELCHANGE), (LPARAM)GetDlgItem(p, cmb1));
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(cmb1, CBN_CLOSEUP), (LPARAM)GetDlgItem(p, cmb1));
        T(n, strchr(seen, '6') != NULL && last_sel == cmb1, "CDN_TYPECHANGE", last_sel);
        seen[0] = 0;
        type(p, "beta");
        T(n, strchr(seen, '2') != NULL && cwd_is(DIR "\\beta"), "CDN_FOLDERCHANGE", 0);
        break;
    default:
        seen[0] = 0;
        SendMessageA(p, WM_COMMAND, pshHelp, 0);
        T(n, !strcmp(seen, "4") && nhelp == 1, "CDN_HELP", nhelp);
        veto = 1;
        type(p, "new");
        T(n, IsWindow(p) && strchr(seen, '5') != NULL && !nfileok, "CDN_FILEOK refused", nfileok);
        veto = 0;
        type(p, "new");
        T(n, nfileok == 1, "commdlg_FileNameOK after CDN_FILEOK", nfileok);
        return;
    }
    PostMessageA(d, WM_WORK, 0, 0);
}

static UINT_PTR CALLBACK hook(HWND d, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITDIALOG) {
        const OPENFILENAMEA *o = (const OPENFILENAMEA *)l;
        init_ok = o && o->lCustData == 0x1234;
        PostMessageA(d, WM_WORK, 0, 0);
        return 1;
    }
    if (m == WM_WORK) {
        if (bad.check)
            EndDialog(OLD(which) ? d : GetParent(d), 0);
        else if (which == 76)
            work_many(d);
        else if (OLD(which))
            work_old(d);
        else
            work_new(d);
        return 1;
    }
    if (m == WM_MEASUREITEM)
        nmeasure++;
    if (m == WM_NOTIFY) {
        const OFNOTIFYA *n = (const OFNOTIFYA *)l;
        int k = lstrlenA(seen), code = (int)(CDN_FIRST - n->hdr.code);
        T(which, n->hdr.hwndFrom == GetParent(d) && n->lpOFN == &ofn, "OFNOTIFY", code);
        if (k < (int)sizeof seen - 1)
            seen[k] = (char)('0' + code), seen[k + 1] = 0;
        if (n->hdr.code == CDN_FILEOK && veto) {
            SetWindowLongA(d, DWL_MSGRESULT, 1);
            return 1;
        }
    }
    if (m == lbsel)
        last_sel = (int)w;
    if (m == fileok) {
        nfileok++;
        return (UINT_PTR)veto;
    }
    return 0;
}

static LRESULT CALLBACK owner_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == helpmsg && m)
        nhelp += l == (LPARAM)&ofn || (which < 73 && ((OPENFILENAMEA *)l)->lCustData == 0x1234);
    return DefWindowProcA(h, m, w, l);
}

/* nothing may wait for a person */
static void CALLBACK too_long(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    HWND d = GetLastActivePopup(owner);
    T(which, 0, "the dialog did not close", step);
    if (d && d != owner)
        EndDialog(d, 0);
}

static BOOL show(int check, int save, DWORD flags, int tpl)
{
    which = check;
    step = veto = nhelp = nfileok = nmeasure = init_ok = last_sel = 0;
    seen[0] = file[0] = title[0] = 0;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hwndOwner = owner;
    ofn.hInstance = inst;
    ofn.lpstrFilter = "Text\0*.txt\0Data\0*.dat\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file;
    ofn.nMaxFile = 300;
    ofn.lpstrFileTitle = title;
    ofn.nMaxFileTitle = sizeof title;
    ofn.lpstrInitialDir = check == 76 ? DIR "\\Many" : DIR;
    ofn.lpstrDefExt = "txt";
    ofn.Flags = flags;
    ofn.lCustData = 0x1234;
    ofn.lpfnHook = hook;
    ofn.lpTemplateName = tpl ? MAKEINTRESOURCEA(tpl) : NULL;
    UINT_PTR t = SetTimer(NULL, 0, 15000, too_long);
    BOOL r = save ? GetSaveFileNameA(&ofn) : GetOpenFileNameA(&ofn);
    KillTimer(NULL, t);
    T(check, init_ok, "WM_INITDIALOG with the OPENFILENAME", 0);
    return r;
}

static DWORD error_of(DWORD flags, int tpl)
{
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hInstance = tpl ? inst : NULL;
    ofn.lpTemplateName = tpl ? MAKEINTRESOURCEA(tpl) : NULL;
    ofn.lpstrFile = file;
    ofn.nMaxFile = 300;
    ofn.Flags = flags;
    file[0] = 0;
    return GetOpenFileNameA(&ofn) ? 0 : CommDlgExtendedError();
}

static void make(const char *name)
{
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
}

/* the large folder: made, or removed again */
static void many_files(int there)
{
    if (there)
        CreateDirectoryA(DIR "\\Many", NULL);
    for (int i = 0; i < MANY; i++) {
        char t[MAX_PATH];
        wsprintfA(t, DIR "\\Many\\f%04d.txt", MANY - 1 - i);
        if (there)
            make(t);
        else
            DeleteFileA(t);
    }
    if (!there)
        RemoveDirectoryA(DIR "\\Many");
}

const struct file_dialog_failure *file_dialogs(void)
{
    char was[MAX_PATH];
    WNDCLASSA wc;
    inst = GetModuleHandleA(NULL);
    GetCurrentDirectoryA(sizeof was, was);
    CreateDirectoryA(DIR, NULL);
    CreateDirectoryA(DIR "\\Alpha", NULL);
    CreateDirectoryA(DIR "\\beta", NULL);
    CreateDirectoryA(DIR "\\beta\\Long folder name", NULL);
    make(DIR "\\one.txt");
    make(DIR "\\two.dat");
    lbsel = RegisterWindowMessageA(LBSELCHSTRINGA);
    fileok = RegisterWindowMessageA(FILEOKSTRINGA);
    helpmsg = RegisterWindowMessageA(HELPMSGSTRINGA);
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = owner_proc;
    wc.hInstance = inst;
    wc.lpszClassName = "AppFileDlg";
    RegisterClassA(&wc);
    owner = CreateWindowExA(0, "AppFileDlg", "File dialogs", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, inst, NULL);

    DWORD e;
    T(70, (e = error_of(OFN_ENABLETEMPLATE, 0)) == CDERR_NOTEMPLATE, "no template name", e);
    T(70, (e = error_of(OFN_ENABLETEMPLATE, 999)) == CDERR_FINDRESFAILURE, "no such template", e);
    T(70, (e = error_of(OFN_ENABLEHOOK, 0)) == CDERR_NOHOOK, "no hook procedure", e);
    T(70, (e = error_of(OFN_ENABLETEMPLATEHANDLE, 0)) == CDERR_LOADRESFAILURE, "no template handle", e);

    BOOL r = show(71, 1, OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_HIDEREADONLY, 200);
    T(72, r && !strcmp(file, DIR "\\new.txt") && !strcmp(title, "new.txt"), "the name returned", r);
    T(72, ofn.nFileOffset == sizeof DIR && ofn.nFileExtension == sizeof DIR + 4, "the offsets", ofn.nFileOffset);
    T(72, nmeasure >= 3, "owner-drawn lists ask the hook", nmeasure);
    T(72, cwd_is(DIR), "the current folder afterwards", 0);
    SetCurrentDirectoryA("C:\\");
    r = show(73, 0, OFN_EXPLORER | OFN_ENABLEHOOK | OFN_SHOWHELP | OFN_NOCHANGEDIR, 0);
    T(73, r && !strcmp(file, DIR "\\beta\\new.zzz"), "the name returned", r);
    T(73, cwd_is("C:\\"), "OFN_NOCHANGEDIR", 0);
    r = show(74, 1, OFN_EXPLORER | OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_HIDEREADONLY, 201);
    T(74, r, "the dialog with a template", r);
    r = show(75, 1, OFN_EXPLORER | OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_HIDEREADONLY, 202);
    T(75, r, "the dialog with stc32", r);
    many_files(1);
    show(76, 0, OFN_ENABLEHOOK, 0);
    SetCurrentDirectoryA(DIR);
    many_files(0);

    DestroyWindow(owner);
    SetCurrentDirectoryA(was);
    DeleteFileA(DIR "\\one.txt");
    DeleteFileA(DIR "\\two.dat");
    RemoveDirectoryA(DIR "\\beta\\Long folder name");
    RemoveDirectoryA(DIR "\\beta");
    RemoveDirectoryA(DIR "\\Alpha");
    RemoveDirectoryA(DIR);
    return bad.check ? &bad : NULL;
}
