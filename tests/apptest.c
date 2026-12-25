/* APPTEST.EXE - the calls that programs of the Windows 98 era (Winamp 2,
 * IrfanView 4) need beyond the core: KERNEL32 file mappings, profile
 * structures and the 16-bit file calls; GDI32 polygon regions, region data
 * and RLE bitmaps; USER32 hooks and dialog fonts; the common controls
 * (list view, tree view, tabs, status bar, toolbar, trackbar, progress,
 * up-down, header, image lists, property sheets); COMDLG32, SHELL32,
 * OLE32, VERSION, WSOCK32, WINSPOOL.DRV and a few MSVCRT exports.
 * Everything runs without a person: windows stay hidden, the property
 * sheet presses its own buttons. Prints "APPTEST: PASS"; the exit code is
 * the number of the failed check. /T also sends the result line to the
 * QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include "apptest/filedlg.h"
#include <objbase.h>
#include <winsock.h>
#include <winspool.h>
#include <string.h>
#define TEST "APPTEST"
#include "lib/crt.h"

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* ------------------------------------------------------------ KERNEL32 */

static char tmpdir[MAX_PATH];

static void kernel(void)
{
    CHECK(1, MulDiv(7, 3, 2) == 11, "MulDiv rounds half up", MulDiv(7, 3, 2));
    CHECK(1, MulDiv(-7, 3, 2) == -11, "MulDiv rounds half away from zero", MulDiv(-7, 3, 2));
    CHECK(1, MulDiv(5, 5, 0) == -1, "MulDiv by zero", MulDiv(5, 5, 0));
    CHECK(1, MulDiv(0x40000000, 8, 16) == 0x20000000, "MulDiv keeps 64 bits", MulDiv(0x40000000, 8, 16));

    DWORD n = GetTempPathA(sizeof tmpdir, tmpdir);
    CHECK(2, n > 0 && n < sizeof tmpdir && tmpdir[n - 1] == '\\', "GetTempPathA", n);
    char tf[MAX_PATH];
    UINT u = GetTempFileNameA(tmpdir, "APT", 0, tf);
    CHECK(2, u != 0, "GetTempFileNameA", u);
    CHECK(2, GetFileAttributesA(tf) != INVALID_FILE_ATTRIBUTES, "temporary file made", GetLastError());

    /* a mapping of a file: views read it and write changes back */
    HANDLE f = CreateFileA(tf, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(3, f != INVALID_HANDLE_VALUE, "CreateFileA", GetLastError());
    DWORD put;
    WriteFile(f, "hello, mapping", 14, &put, NULL);
    HANDLE m = CreateFileMappingA(f, NULL, PAGE_READWRITE, 0, 0, NULL);
    CHECK(3, m != NULL, "CreateFileMappingA of a file", GetLastError());
    char *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    CHECK(3, v && !memcmp(v, "hello, mapping", 14), "view shows the file", v ? v[0] : 0);
    char *v2 = MapViewOfFile(m, FILE_MAP_READ, 0, 7, 7);
    CHECK(3, v2 && !memcmp(v2, "mapping", 7), "view at an offset", v2 ? v2[0] : 0);
    v[0] = 'J';
    CHECK(3, FlushViewOfFile(v, 0), "FlushViewOfFile", GetLastError());
    CHECK(3, UnmapViewOfFile(v2) && UnmapViewOfFile(v), "UnmapViewOfFile", GetLastError());
    CHECK(3, !UnmapViewOfFile(v), "second UnmapViewOfFile fails", 1);
    CloseHandle(m);
    char back[16] = "";
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    DWORD got = 0;
    ReadFile(f, back, 14, &got, NULL);
    CHECK(3, got == 14 && !memcmp(back, "Jello, mapping", 14), "change written back", back[0]);
    CloseHandle(f);

    /* a named mapping without a file, opened again by name */
    HANDLE a = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "APPTEST.MAP");
    CHECK(4, a && GetLastError() == 0, "named mapping", GetLastError());
    HANDLE b = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "APPTEST.MAP");
    CHECK(4, b && GetLastError() == ERROR_ALREADY_EXISTS, "same name: ERROR_ALREADY_EXISTS", GetLastError());
    HANDLE c = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, "APPTEST.MAP");
    CHECK(4, c != NULL, "OpenFileMappingA", GetLastError());
    char *pa = MapViewOfFile(a, FILE_MAP_WRITE, 0, 0, 0), *pc = MapViewOfFile(c, FILE_MAP_READ, 0, 0, 0);
    CHECK(4, pa && pc && pa[100] == 0, "zeroed views", pa ? pa[100] : -1);
    strcpy(pa + 100, "shared");
    CHECK(4, !strcmp(pc + 100, "shared"), "views agree", pc[100]);
    UnmapViewOfFile(pa);
    UnmapViewOfFile(pc);
    CloseHandle(a);
    CloseHandle(b);
    CloseHandle(c);
    CHECK(4, !OpenFileMappingA(FILE_MAP_READ, FALSE, "APPTEST.MAP"), "gone with its last handle", 1);

    /* the 16-bit file calls */
    HFILE h = _lcreat(tf, 0);
    CHECK(5, h != HFILE_ERROR, "_lcreat", h);
    CHECK(5, _lwrite(h, "0123456789", 10) == 10, "_lwrite", 0);
    CHECK(5, _llseek(h, 4, 0) == 4, "_llseek", 0);
    char buf[16] = "";
    CHECK(5, _lread(h, buf, 3) == 3 && !memcmp(buf, "456", 3), "_lread", buf[0]);
    CHECK(5, _llseek(h, 0, 2) == 10, "_llseek to the end", 0);
    _lclose(h);
    OFSTRUCT of;
    CHECK(5, OpenFile(tf, &of, OF_EXIST) != HFILE_ERROR, "OpenFile OF_EXIST", of.nErrCode);
    char cp[MAX_PATH];
    snprintf(cp, sizeof cp, "%sAPTCOPY.TMP", tmpdir);
    CHECK(5, CopyFileA(tf, cp, FALSE), "CopyFileA", GetLastError());
    CHECK(5, !CopyFileA(tf, cp, TRUE), "CopyFileA refuses to overwrite", 1);
    DeleteFileA(cp);
    /* a plain name is looked for in the program's folder, the current one,
     * SYSTEM, WINDOWS and PATH; one that says where it is, is not */
    char cur[MAX_PATH], full[MAX_PATH];
    const char *base = strrchr(tf, '\\') + 1;
    GetCurrentDirectoryA(sizeof cur, cur);
    SetCurrentDirectoryA(tmpdir);
    CHECK(5, OpenFile(base, &of, OF_EXIST) != HFILE_ERROR, "OpenFile in the current folder", of.nErrCode);
    GetWindowsDirectoryA(full, sizeof full);
    snprintf(full + strlen(full), sizeof full - strlen(full), "\\APTFIND.TMP");
    SetCurrentDirectoryA("C:\\");
    CHECK(5, CopyFileA(tf, full, FALSE), "CopyFileA to WINDOWS", GetLastError());
    CHECK(5, OpenFile("APTFIND.TMP", &of, OF_EXIST) != HFILE_ERROR && !lstrcmpiA(of.szPathName, full),
          "OpenFile finds a file of WINDOWS", of.nErrCode);
    CHECK(5, OpenFile(".\\APTFIND.TMP", &of, OF_EXIST) == HFILE_ERROR && of.nErrCode == ERROR_FILE_NOT_FOUND,
          "OpenFile does not look for .\\NAME", of.nErrCode);
    CHECK(5, OpenFile("APTFIND.TMP", &of, OF_PARSE) != HFILE_ERROR && lstrcmpiA(of.szPathName, full),
          "OF_PARSE does not look for the file", of.nErrCode);
    DeleteFileA(full);
    SetCurrentDirectoryA(cur);
    DeleteFileA(tf);
    CHECK(5, OpenFile(tf, &of, OF_EXIST) == HFILE_ERROR, "deleted", 1);

    /* a structure in a profile, with its checksum */
    char ini[MAX_PATH];
    snprintf(ini, sizeof ini, "%sAPPTEST.INI", tmpdir);
    struct { int a, b; char s[6]; } st = { 1234, -5, "abc" }, rd;
    CHECK(6, WritePrivateProfileStructA("S", "K", &st, sizeof st, ini), "WritePrivateProfileStructA", 0);
    memset(&rd, 0, sizeof rd);
    CHECK(6, GetPrivateProfileStructA("S", "K", &rd, sizeof rd, ini), "GetPrivateProfileStructA", 0);
    CHECK(6, !memcmp(&st, &rd, sizeof st), "structure back", rd.a);
    CHECK(6, !GetPrivateProfileStructA("S", "K", &rd, sizeof rd - 1, ini), "wrong size refused", 1);
    WritePrivateProfileStringA("S", "K", "0102030405", ini);
    CHECK(6, !GetPrivateProfileStructA("S", "K", &rd, 4, ini), "bad checksum refused", 1);
    DeleteFileA(ini);

    CHECK(7, GetDriveTypeA("C:\\") == DRIVE_FIXED, "GetDriveTypeA C:", GetDriveTypeA("C:\\"));
    CHECK(7, GetDriveTypeA("Q:\\") == DRIVE_NO_ROOT_DIR, "GetDriveTypeA Q:", GetDriveTypeA("Q:\\"));
    char found[MAX_PATH], *fp = NULL;
    n = SearchPathA(NULL, "APPTEST", ".EXE", sizeof found, found, &fp);
    CHECK(7, n && fp && !_stricmp(fp, "APPTEST.EXE"), "SearchPathA", n);
    char sp[MAX_PATH];
    CHECK(7, GetShortPathNameA(found, sp, sizeof sp) && !_stricmp(sp, found), "GetShortPathNameA", 0);

    FILETIME t1 = { 100, 5 }, t2 = { 200, 5 }, t3 = { 0, 6 };
    CHECK(8, CompareFileTime(&t1, &t2) == -1 && CompareFileTime(&t3, &t2) == 1 && !CompareFileTime(&t1, &t1),
          "CompareFileTime", CompareFileTime(&t1, &t2));
    SYSTEMTIME s = { 2001, 7, 0, 24, 13, 45, 30, 0 };
    FILETIME ft;
    WORD dd, dt;
    SystemTimeToFileTime(&s, &ft);
    CHECK(8, FileTimeToDosDateTime(&ft, &dd, &dt), "FileTimeToDosDateTime", 0);
    CHECK(8, dd == ((21 << 9) | (7 << 5) | 24) && dt == ((13 << 11) | (45 << 5) | 15), "DOS date and time", dd);

    HANDLE heap = GetProcessHeap();
    char *hp = HeapAlloc(heap, 0, 64);
    CHECK(9, hp && !HeapFree(heap, 0, hp + 4), "HeapFree of an inner pointer fails", 1);
    CHECK(9, HeapFree(heap, 0, hp), "HeapFree", GetLastError());
    HGLOBAL g = GlobalAlloc(GMEM_FIXED, 32);
    CHECK(9, GlobalFree((HGLOBAL)((char *)g + 8)) != NULL, "GlobalFree of a bad pointer returns it", 0);
    CHECK(9, GlobalFree(g) == NULL, "GlobalFree", 0);
}

/* ------------------------------------------------------------- GDI32 */

static void gdi(void)
{
    static const POINT tri[] = { { 0, 0 }, { 20, 0 }, { 0, 20 } };
    HRGN r = CreatePolygonRgn(tri, 3, ALTERNATE);
    CHECK(10, r != NULL, "CreatePolygonRgn", 0);
    CHECK(10, PtInRegion(r, 1, 1) && PtInRegion(r, 15, 2) && !PtInRegion(r, 15, 15) && !PtInRegion(r, 25, 1),
          "triangle", 0);
    RECT box;
    GetRgnBox(r, &box);
    CHECK(10, box.left == 0 && box.top == 0 && box.right >= 19 && box.right <= 20 && box.bottom >= 19 && box.bottom <= 20, "triangle box", box.bottom);

    static const POINT sq[] = { { 2, 2 }, { 12, 2 }, { 12, 9 }, { 2, 9 } };
    HRGN q = CreatePolygonRgn(sq, 4, WINDING);
    GetRgnBox(q, &box);
    CHECK(11, box.left == 2 && box.top == 2 && box.right == 12 && box.bottom == 9, "square box", box.right);
    HRGN cmp = CreateRectRgn(2, 2, 12, 9);
    CHECK(11, EqualRgn(q, cmp), "square is a rectangle", 0);

    /* two squares, one inside the other: WINDING fills the hole, ALTERNATE not */
    static const POINT two[] = { { 0, 0 }, { 30, 0 }, { 30, 30 }, { 0, 30 }, { 10, 10 }, { 20, 10 }, { 20, 20 }, { 10, 20 } };
    static const INT cnt[] = { 4, 4 };
    HRGN w = CreatePolyPolygonRgn(two, cnt, 2, WINDING), al = CreatePolyPolygonRgn(two, cnt, 2, ALTERNATE);
    CHECK(11, PtInRegion(w, 15, 15) && !PtInRegion(al, 15, 15) && PtInRegion(al, 5, 15), "fill modes", 0);

    DWORD need = GetRegionData(al, 0, NULL);
    CHECK(12, need > sizeof(RGNDATAHEADER), "GetRegionData size", need);
    RGNDATA *d = malloc(need);
    CHECK(12, GetRegionData(al, need, d) == need && d->rdh.iType == RDH_RECTANGLES && d->rdh.nCount >= 4,
          "GetRegionData", d->rdh.nCount);
    HRGN copy = ExtCreateRegion(NULL, need, d);
    CHECK(12, copy && EqualRgn(copy, al), "ExtCreateRegion", 0);
    free(d);
    DeleteObject(r); DeleteObject(q); DeleteObject(cmp); DeleteObject(w); DeleteObject(al); DeleteObject(copy);

    /* an RLE8 picture: lines from the bottom, a run, then absolute pixels */
    static const BYTE rle[] = { 4, 1, 0, 0,  0, 4, 2, 3, 2, 3,  0, 1 };
    struct { BITMAPINFOHEADER h; RGBQUAD c[4]; } bi;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 4;
    bi.h.biHeight = 2;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 8;
    bi.h.biCompression = BI_RLE8;
    bi.h.biSizeImage = sizeof rle;
    bi.h.biClrUsed = 4;
    bi.c[1].rgbRed = 255;
    bi.c[2].rgbRed = bi.c[2].rgbGreen = bi.c[2].rgbBlue = 255;
    bi.c[3].rgbBlue = 255;
    HDC scr = GetDC(NULL), dc = CreateCompatibleDC(scr);
    HBITMAP bm = CreateCompatibleBitmap(scr, 8, 8);
    HGDIOBJ ob = SelectObject(dc, bm);
    PatBlt(dc, 0, 0, 8, 8, BLACKNESS);
    int lines = SetDIBitsToDevice(dc, 0, 0, 4, 2, 0, 0, 0, 2, rle, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    CHECK(13, lines == 2, "SetDIBitsToDevice RLE8", lines);
    CHECK(13, GetPixel(dc, 0, 1) == RGB(255, 0, 0) && GetPixel(dc, 3, 1) == RGB(255, 0, 0), "RLE8 run", GetPixel(dc, 0, 1));
    CHECK(13, GetPixel(dc, 0, 0) == RGB(255, 255, 255) && GetPixel(dc, 1, 0) == RGB(0, 0, 255), "RLE8 absolute",
          GetPixel(dc, 1, 0));
    /* RLE4: two colours taken in turn */
    static const BYTE rle4[] = { 4, 0x13, 0, 0,  0, 4, 0x23, 0x21, 0, 1 };
    bi.h.biBitCount = 4;
    bi.h.biCompression = BI_RLE4;
    bi.h.biSizeImage = sizeof rle4;
    PatBlt(dc, 0, 0, 8, 8, BLACKNESS);
    lines = StretchDIBits(dc, 0, 0, 4, 2, 0, 0, 4, 2, rle4, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    CHECK(14, lines == 2, "StretchDIBits RLE4", lines);
    CHECK(14, GetPixel(dc, 0, 1) == RGB(255, 0, 0) && GetPixel(dc, 1, 1) == RGB(0, 0, 255), "RLE4 run", GetPixel(dc, 1, 1));
    CHECK(14, GetPixel(dc, 0, 0) == RGB(255, 255, 255) && GetPixel(dc, 3, 0) == RGB(255, 0, 0), "RLE4 absolute",
          GetPixel(dc, 3, 0));
    SelectObject(dc, ob);
    DeleteObject(bm);
    DeleteDC(dc);
    ReleaseDC(NULL, scr);
}

/* ------------------------------------------------------------ USER32 */

static HWND mainw;
static int hook_seen, nnotes;
static UINT notes[8];
static LPARAM sel_lp, selling_lp;

static LRESULT CALLBACK main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)lp;
        if (n->code == TVN_SELCHANGINGA)
            selling_lp = ((NMTREEVIEWA *)lp)->itemNew.lParam;
        if (n->code == TVN_SELCHANGEDA)
            sel_lp = ((NMTREEVIEWA *)lp)->itemNew.lParam;
        if (nnotes < 8)
            notes[nnotes++] = n->code;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static LRESULT CALLBACK callwnd_hook(int code, WPARAM wp, LPARAM lp)
{
    const CWPSTRUCT *c = (const CWPSTRUCT *)lp;
    if (code == HC_ACTION && c->message == WM_USER + 5 && c->wParam == 77)
        hook_seen++;
    return CallNextHookEx(NULL, code, wp, lp);
}

static LRESULT CALLBACK getmsg_hook(int code, WPARAM wp, LPARAM lp)
{
    MSG *m = (MSG *)lp;
    if (code == HC_ACTION && m->message == WM_USER + 6) {
        hook_seen += 10;
        m->wParam = 99;             /* the hook may change the message */
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

/* WH_KEYBOARD that eats Q, as Fallout's hook eats Esc */
static int kbd_noremove, kbd_action;
static LRESULT CALLBACK kbd_hook(int code, WPARAM wp, LPARAM lp)
{
    if (wp == 'Q') {
        if (code == HC_NOREMOVE) kbd_noremove++;
        if (code == HC_ACTION) kbd_action++;
        return 1;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

/* a dialog template in memory: no controls, optionally a font */
static int cbt_create, cbt_destroy;
static LRESULT CALLBACK cbt_hook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HCBT_CREATEWND && ((CBT_CREATEWNDA *)lp)->lpcs->lpCreateParams == (LPVOID)0x5A5A)
        cbt_create++;
    if (code == HCBT_DESTROYWND)
        cbt_destroy++;
    return CallNextHookEx(NULL, code, wp, lp);
}

static int mdi_acts;
static LRESULT CALLBACK mdi_child(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_MDIACTIVATE && (HWND)lp == h)
        mdi_acts++;
    if (m == WM_CREATE) {
        /* an MDI child's lpCreateParams is the MDICREATESTRUCT (MFC reads its lParam) */
        MDICREATESTRUCTA *mc = ((CREATESTRUCTA *)lp)->lpCreateParams;
        if (!mc || mc->lParam != 0x77)
            return -1;
    }
    return DefMDIChildProcA(h, m, wp, lp);
}

static WORD tmpl[64];
static DLGTEMPLATE *make_tmpl(DWORD style, int font)
{
    memset(tmpl, 0, sizeof tmpl);
    DLGTEMPLATE *t = (DLGTEMPLATE *)tmpl;
    t->style = style | (font ? DS_SETFONT : 0);
    t->cx = 100;
    t->cy = 50;
    WORD *p = (WORD *)(t + 1);
    p += 3;                         /* no menu, the default class, no title */
    if (font) {
        *p++ = 8;
        for (const char *s = "MS Sans Serif"; ; s++) {
            *p++ = (WORD)*s;
            if (!*s)
                break;
        }
    }
    return t;
}

/* the parent of a toolbar: it draws red, and then says that it did or did not */
static int ground_drawn;

static LRESULT CALLBACK ground_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m != WM_ERASEBKGND)
        return DefWindowProcA(h, m, wp, lp);
    RECT r = { 0, 0, 200, 60 };
    HBRUSH b = CreateSolidBrush(RGB(255, 0, 0));
    FillRect((HDC)wp, &r, b);
    DeleteObject(b);
    return ground_drawn;
}

static HFONT sent_font, during_set, at_init;

static INT_PTR CALLBACK font_dlg(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_SETFONT) {
        sent_font = (HFONT)wp;
        during_set = (HFONT)SendMessageA(d, WM_GETFONT, 0, 0);
    }
    if (m == WM_INITDIALOG)
        at_init = (HFONT)SendMessageA(d, WM_GETFONT, 0, 0);
    return m == WM_INITDIALOG;
}

static void user(void)
{
    HHOOK h1 = SetWindowsHookExA(WH_CALLWNDPROC, callwnd_hook, NULL, GetCurrentThreadId());
    HHOOK h2 = SetWindowsHookExA(WH_GETMESSAGE, getmsg_hook, NULL, GetCurrentThreadId());
    CHECK(20, h1 && h2, "SetWindowsHookExA", 0);
    SendMessageA(mainw, WM_USER + 5, 77, 0);
    CHECK(20, hook_seen == 1, "WH_CALLWNDPROC", hook_seen);
    PostMessageA(mainw, WM_USER + 6, 1, 0);
    MSG m;
    BOOL got = PeekMessageA(&m, mainw, WM_USER + 6, WM_USER + 6, PM_REMOVE);
    CHECK(20, got && hook_seen == 11 && m.wParam == 99, "WH_GETMESSAGE", hook_seen);
    CHECK(20, UnhookWindowsHookEx(h1) && UnhookWindowsHookEx(h2), "UnhookWindowsHookEx", 0);
    SendMessageA(mainw, WM_USER + 5, 77, 0);
    CHECK(20, hook_seen == 11, "unhooked", hook_seen);

    /* a key the keyboard hook eats is gone for PeekMessage(PM_NOREMOVE)
     * too, so GetMessage does not wait for it */
    HHOOK kh = SetWindowsHookExA(WH_KEYBOARD, kbd_hook, NULL, GetCurrentThreadId());
    PostMessageA(mainw, WM_KEYDOWN, 'Q', 0x00100001);
    BOOL seen = PeekMessageA(&m, mainw, WM_KEYDOWN, WM_KEYDOWN, PM_NOREMOVE);
    BOOL left = PeekMessageA(&m, mainw, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE);
    UnhookWindowsHookEx(kh);
    CHECK(57, kh && !seen && !left && kbd_noremove == 1 && kbd_action == 0, "WH_KEYBOARD eats with HC_NOREMOVE",
          kbd_noremove * 10 + kbd_action);

    /* DS_SETFONT: dialog units come from the dialog's own font */
    HWND sys = CreateDialogIndirectParamA(NULL, make_tmpl(WS_POPUP, 0), NULL, font_dlg, 0);
    CHECK(21, sys && !sent_font && !at_init && !SendMessageA(sys, WM_GETFONT, 0, 0), "no template font", sent_font);
    HWND sml = CreateDialogIndirectParamA(NULL, make_tmpl(WS_POPUP, 1), NULL, font_dlg, 0);
    CHECK(21, sys && sml, "CreateDialogIndirectParamA", 0);
    HFONT font = (HFONT)SendMessageA(sml, WM_GETFONT, 0, 0);
    CHECK(21, font && font == sent_font && font == during_set && font == at_init, "dialog template font", font);
    SendMessageA(sml, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
    CHECK(21, (HFONT)SendMessageA(sml, WM_GETFONT, 0, 0) == font, "dialog keeps template font", font);
    RECT a = { 0, 0, 4, 8 }, b = { 0, 0, 4, 8 };
    MapDialogRect(sys, &a);
    MapDialogRect(sml, &b);
    CHECK(21, b.right > 0 && b.bottom > 0 && b.right <= a.right && b.bottom < a.bottom, "dialog font units", b.bottom);
    RECT wa, wb;
    GetClientRect(sys, &wa);
    GetClientRect(sml, &wb);
    CHECK(21, wb.right < wa.right || wb.bottom < wa.bottom, "smaller dialog", wb.right);
    DestroyWindow(sys);
    DestroyWindow(sml);

    /* DS_3DLOOK as on Windows 98 SE (Worms Armageddon's menu, 86Box):
     * a bordered control gets a client edge instead, the dialog
     * WS_CLIPSIBLINGS and WS_EX_CONTROLPARENT */
    {
        static WORD t3[32];
        memset(t3, 0, sizeof t3);
        DLGTEMPLATE *t = (DLGTEMPLATE *)t3;
        t->style = WS_POPUP | DS_3DLOOK;
        t->cdit = 1;
        t->cx = 100;
        t->cy = 50;
        WORD *q = (WORD *)(t + 1) + 3;      /* no menu, class or title */
        q = (WORD *)(((DWORD)q + 3) & ~3u);
        DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)q;
        it->style = WS_CHILD | WS_VISIBLE | WS_BORDER | SS_LEFT;
        it->dwExtendedStyle = WS_EX_TRANSPARENT;
        it->cx = 40;
        it->cy = 20;
        it->id = 1753;
        q = (WORD *)(it + 1);
        *q++ = 0xFFFF;
        *q++ = 0x0082;                      /* STATIC */
        *q++ = 0;                           /* no text, no creation data */
        *q++ = 0;
        HWND d3 = CreateDialogIndirectParamA(NULL, t, NULL, font_dlg, 0);
        HWND st = d3 ? GetDlgItem(d3, 1753) : NULL;
        LONG cs = st ? GetWindowLongA(st, GWL_STYLE) : 0, cx = st ? GetWindowLongA(st, GWL_EXSTYLE) : 0;
        CHECK(60, st && !(cs & WS_BORDER) && (cx & (WS_EX_CLIENTEDGE | WS_EX_TRANSPARENT)) ==
                      WS_EX_CLIENTEDGE, "DS_3DLOOK control edge", cs);
        RECT cr, wr;
        if (st) {
            GetClientRect(st, &cr);
            GetWindowRect(st, &wr);
        }
        CHECK(60, st && wr.right - wr.left - cr.right == 4, "DS_3DLOOK client edge width", cr.right);
        CHECK(60, d3 && (GetWindowLongA(d3, GWL_STYLE) & WS_CLIPSIBLINGS) &&
                      (GetWindowLongA(d3, GWL_EXSTYLE) & WS_EX_CONTROLPARENT), "DS_3DLOOK dialog styles",
              d3 ? GetWindowLongA(d3, GWL_EXSTYLE) : 0);
        DestroyWindow(d3);
    }

    /* WH_CBT: MFC creates every window under it */
    HHOOK cb = SetWindowsHookExA(WH_CBT, cbt_hook, NULL, GetCurrentThreadId());
    HWND cw = CreateWindowExA(0, "STATIC", "", WS_CHILD, 0, 0, 10, 10, mainw, NULL, NULL, (LPVOID)0x5A5A);
    DestroyWindow(cw);
    UnhookWindowsHookEx(cb);
    CHECK(54, cb && cw && cbt_create == 1 && cbt_destroy >= 1, "WH_CBT create and destroy", cbt_create * 10 + cbt_destroy);

    /* MDI: a client in the main window, two children, activation */
    WNDCLASSA mc;
    memset(&mc, 0, sizeof mc);
    mc.lpfnWndProc = mdi_child;
    mc.hInstance = GetModuleHandleA(NULL);
    mc.lpszClassName = "AppTestMDI";
    RegisterClassA(&mc);
    CLIENTCREATESTRUCT ccs = { NULL, 500 };
    HWND cl = CreateWindowExA(0, "MDICLIENT", NULL, WS_CHILD | WS_CLIPCHILDREN | WS_VISIBLE, 0, 0, 300, 150,
                              mainw, (HMENU)1, NULL, &ccs);
    CHECK(55, cl != NULL, "MDICLIENT", GetLastError());
    MDICREATESTRUCTA mcs = { "AppTestMDI", "one", mc.hInstance, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, 0, 0x77 };
    HWND k1 = (HWND)SendMessageA(cl, WM_MDICREATE, 0, (LPARAM)&mcs);
    mcs.szTitle = "two";
    HWND k2 = (HWND)SendMessageA(cl, WM_MDICREATE, 0, (LPARAM)&mcs);
    BOOL maxed = TRUE;
    CHECK(55, k1 && k2 && GetParent(k1) == cl && GetDlgCtrlID(k1) == 500 && GetDlgCtrlID(k2) == 501,
          "WM_MDICREATE", GetDlgCtrlID(k2));
    CHECK(55, (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, (LPARAM)&maxed) == k2 && !maxed, "WM_MDIGETACTIVE", maxed);
    SendMessageA(cl, WM_MDIACTIVATE, (WPARAM)k1, 0);
    CHECK(55, (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, 0) == k1 && mdi_acts == 3, "WM_MDIACTIVATE", mdi_acts);
    SendMessageA(cl, WM_MDIMAXIMIZE, (WPARAM)k1, 0);
    SendMessageA(cl, WM_MDIGETACTIVE, 0, (LPARAM)&maxed);
    RECT kr;
    GetClientRect(k1, &kr);
    CHECK(55, maxed && kr.right >= 300, "WM_MDIMAXIMIZE", kr.right);
    SendMessageA(cl, WM_MDIDESTROY, (WPARAM)k1, 0);
    CHECK(55, !IsWindow(k1) && (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, 0) == k2 && GetDlgCtrlID(k2) == 500,
          "WM_MDIDESTROY", GetDlgCtrlID(k2));
    DestroyWindow(cl);

    /* MDIS_ALLCHILDSTYLES (MFC's clients): a child created hidden stays
     * hidden and is not activated until the program does it */
    cl = CreateWindowExA(0, "MDICLIENT", NULL, WS_CHILD | WS_CLIPCHILDREN | WS_VISIBLE | MDIS_ALLCHILDSTYLES, 0, 0, 300, 150,
                         mainw, (HMENU)1, NULL, &ccs);
    mcs.style = WS_CAPTION | WS_SYSMENU;
    mdi_acts = 0;
    k1 = (HWND)SendMessageA(cl, WM_MDICREATE, 0, (LPARAM)&mcs);
    CHECK(55, k1 && !(GetWindowLongA(k1, GWL_STYLE) & (WS_VISIBLE | WS_THICKFRAME)) && !mdi_acts &&
              !SendMessageA(cl, WM_MDIGETACTIVE, 0, 0), "a hidden MDI child", mdi_acts);
    ShowWindow(k1, SW_SHOWNORMAL);
    SendMessageA(cl, WM_MDIACTIVATE, (WPARAM)k1, 0);
    CHECK(55, mdi_acts == 1 && (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, 0) == k1, "its activation", mdi_acts);
    DestroyWindow(cl);

    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    CHECK(22, EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth == (DWORD)GetSystemMetrics(SM_CXSCREEN),
          "EnumDisplaySettingsA", dm.dmPelsWidth);
}

/* ---------------------------------------------------------- COMCTL32 */

static int CALLBACK by_lparam(LPARAM a, LPARAM b, LPARAM s) { return (int)(a - b) * (int)s; }

static int pages_active[2], pages_enabled, applied;

static INT_PTR CALLBACK page_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_INITDIALOG) {
        SetWindowLongA(d, DWL_USER, ((PROPSHEETPAGEA *)lp)->lParam);
        return TRUE;
    }
    if (m == WM_NOTIFY) {
        int i = (int)GetWindowLongA(d, DWL_USER);
        switch (((NMHDR *)lp)->code) {
        case PSN_SETACTIVE:
            pages_enabled += IsWindowEnabled(d) != 0;
            if (pages_active[i]++ == 0) {
                HWND sheet = GetParent(d);
                if (i == 0)
                    PostMessageA(sheet, PSM_SETCURSEL, 1, 0);
                else
                    PostMessageA(sheet, PSM_PRESSBUTTON, PSBTN_OK, 0);
            }
            SetWindowLongA(d, DWL_MSGRESULT, 0);
            return TRUE;
        case PSN_APPLY:
            applied++;
            SetWindowLongA(d, DWL_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
    }
    return FALSE;
}

static void comctl(void)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES };
    CHECK(30, InitCommonControlsEx(&icc), "InitCommonControlsEx", 0);
    HINSTANCE cc = GetModuleHandleA("COMCTL32.DLL");
    struct { DWORD cbSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformID; } dv = { sizeof dv, 0, 0, 0, 0 };
    HRESULT (WINAPI *ver)(void *) = (void *)GetProcAddress(cc, "DllGetVersion");
    CHECK(30, ver && ver(&dv) == S_OK && dv.dwMajorVersion >= 4, "DllGetVersion", dv.dwMajorVersion);

    HIMAGELIST il = ImageList_Create(16, 16, ILC_COLOR, 2, 2);
    HDC scr = GetDC(NULL);
    HBITMAP bm = CreateCompatibleBitmap(scr, 32, 16);
    ReleaseDC(NULL, scr);
    CHECK(31, il && ImageList_Add(il, bm, NULL) == 0 && ImageList_GetImageCount(il) == 2, "ImageList_Add",
          ImageList_GetImageCount(il));
    int cx, cy;
    CHECK(31, ImageList_GetIconSize(il, &cx, &cy) && cx == 16 && cy == 16, "ImageList_GetIconSize", cx);
    CHECK(31, ImageList_Remove(il, 0) && ImageList_GetImageCount(il) == 1, "ImageList_Remove", 0);
    ImageList_Destroy(il);
    DeleteObject(bm);

    /* list view: columns, items, sorting, finding */
    HWND lv = CreateWindowExA(0, WC_LISTVIEWA, "", WS_CHILD | LVS_REPORT, 0, 0, 200, 100, mainw, (HMENU)1, NULL, NULL);
    CHECK(32, lv != NULL, "list view", 0);
    LVCOLUMNA col = { .mask = LVCF_TEXT | LVCF_WIDTH, .cx = 80, .pszText = (char *)"Name" };
    CHECK(32, SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col) == 0, "LVM_INSERTCOLUMNA", 0);
    col.pszText = (char *)"Size";
    CHECK(32, SendMessageA(lv, LVM_INSERTCOLUMNA, 1, (LPARAM)&col) == 1, "second column", 0);
    static const char *names[] = { "beta", "alpha", "gamma" };
    for (int i = 0; i < 3; i++) {
        LVITEMA it = { .mask = LVIF_TEXT | LVIF_PARAM, .iItem = i, .pszText = (char *)names[i],
                       .lParam = (LPARAM)names[i][0] };
        CHECK(32, SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it) == i, "LVM_INSERTITEMA", i);
        it.mask = LVIF_TEXT;
        it.iSubItem = 1;
        it.pszText = (char *)"1";
        SendMessageA(lv, LVM_SETITEMA, 0, (LPARAM)&it);
    }
    CHECK(32, SendMessageA(lv, LVM_GETITEMCOUNT, 0, 0) == 3, "LVM_GETITEMCOUNT", 0);
    CHECK(32, SendMessageA(lv, LVM_SORTITEMS, 1, (LPARAM)by_lparam), "LVM_SORTITEMS", 0);
    char t[32];
    LVITEMA gt = { .pszText = t, .cchTextMax = sizeof t };
    SendMessageA(lv, LVM_GETITEMTEXTA, 0, (LPARAM)&gt);
    CHECK(32, !strcmp(t, "alpha"), "sorted first", t[0]);
    SendMessageA(lv, LVM_GETITEMTEXTA, 2, (LPARAM)&gt);
    CHECK(32, !strcmp(t, "gamma"), "sorted last", t[0]);
    gt.iSubItem = 1;
    SendMessageA(lv, LVM_GETITEMTEXTA, 2, (LPARAM)&gt);
    CHECK(32, !strcmp(t, "1"), "subitem", t[0]);
    LVFINDINFOA fi = { .flags = LVFI_STRING, .psz = "beta" };
    CHECK(32, SendMessageA(lv, LVM_FINDITEMA, (WPARAM)-1, (LPARAM)&fi) == 1, "LVM_FINDITEMA", 0);
    CHECK(32, SendMessageA(lv, LVM_DELETEITEM, 0, 0) && SendMessageA(lv, LVM_GETITEMCOUNT, 0, 0) == 2, "LVM_DELETEITEM", 0);
    DestroyWindow(lv);

    /* tree view: the parent sees the selection change; TVM_GETITEM gives
     * the lParam even with TVIF_HANDLE alone, as Winamp's preferences expect */
    HWND tv = CreateWindowExA(0, WC_TREEVIEWA, "", WS_CHILD | TVS_HASLINES | TVS_HASBUTTONS, 0, 0, 200, 100, mainw,
                              (HMENU)2, NULL, NULL);
    CHECK(33, tv != NULL, "tree view", 0);
    TVINSERTSTRUCTA is;
    memset(&is, 0, sizeof is);
    is.hParent = TVI_ROOT;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT | TVIF_PARAM;
    is.item.pszText = (char *)"Setup";
    is.item.lParam = 5;
    HTREEITEM root = (HTREEITEM)SendMessageA(tv, TVM_INSERTITEMA, 0, (LPARAM)&is);
    is.hParent = root;
    is.item.pszText = (char *)"File types";
    is.item.lParam = 7;
    HTREEITEM kid = (HTREEITEM)SendMessageA(tv, TVM_INSERTITEMA, 0, (LPARAM)&is);
    CHECK(33, root && kid && SendMessageA(tv, TVM_GETCOUNT, 0, 0) == 2, "TVM_INSERTITEMA", 0);
    CHECK(33, (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)root) == kid, "TVGN_CHILD", 0);
    CHECK(33, (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)kid) == root, "TVGN_PARENT", 0);
    nnotes = 0;
    SendMessageA(tv, TVM_EXPAND, TVE_EXPAND, (LPARAM)root);
    CHECK(33, nnotes == 2 && notes[0] == TVN_ITEMEXPANDINGA && notes[1] == TVN_ITEMEXPANDEDA, "expand notifications", nnotes);
    nnotes = 0;
    CHECK(33, SendMessageA(tv, TVM_SELECTITEM, TVGN_CARET, (LPARAM)kid), "TVM_SELECTITEM", 0);
    CHECK(33, nnotes == 2 && notes[0] == TVN_SELCHANGINGA && notes[1] == TVN_SELCHANGEDA, "selection notifications", nnotes);
    CHECK(33, selling_lp == 7 && sel_lp == 7, "itemNew.lParam", sel_lp);
    HTREEITEM cur = (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TVITEMA ti;
    memset(&ti, 0, sizeof ti);
    ti.mask = TVIF_HANDLE;
    ti.hItem = cur;
    CHECK(33, cur == kid && SendMessageA(tv, TVM_GETITEMA, 0, (LPARAM)&ti) && ti.lParam == 7, "TVM_GETITEMA lParam",
          ti.lParam);
    ti.mask = TVIF_TEXT;
    ti.pszText = t;
    ti.cchTextMax = sizeof t;
    SendMessageA(tv, TVM_GETITEMA, 0, (LPARAM)&ti);
    CHECK(33, !strcmp(t, "File types"), "TVM_GETITEMA text", t[0]);
    CHECK(33, SendMessageA(tv, TVM_DELETEITEM, 0, (LPARAM)root) && SendMessageA(tv, TVM_GETCOUNT, 0, 0) == 0,
          "TVM_DELETEITEM", 0);
    DestroyWindow(tv);

    /* tabs */
    HWND tab = CreateWindowExA(0, WC_TABCONTROLA, "", WS_CHILD, 0, 0, 200, 100, mainw, (HMENU)3, NULL, NULL);
    TCITEMA tc = { .mask = TCIF_TEXT, .pszText = (char *)"One" };
    for (int i = 0; i < 3; i++)
        SendMessageA(tab, TCM_INSERTITEMA, i, (LPARAM)&tc);
    CHECK(34, SendMessageA(tab, TCM_GETITEMCOUNT, 0, 0) == 3, "TCM_GETITEMCOUNT", 0);
    CHECK(34, SendMessageA(tab, TCM_SETCURSEL, 2, 0) == 0 && SendMessageA(tab, TCM_GETCURSEL, 0, 0) == 2, "TCM_SETCURSEL", 0);
    RECT rc = { 0, 0, 200, 100 };
    SendMessageA(tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&rc);
    CHECK(34, rc.top > 10 && rc.left > 0 && rc.right < 200 && rc.bottom < 100, "TCM_ADJUSTRECT", rc.top);
    SendMessageA(tab, TCM_ADJUSTRECT, TRUE, (LPARAM)&rc);
    CHECK(34, rc.left == 0 && rc.top == 0 && rc.right == 200 && rc.bottom == 100, "TCM_ADJUSTRECT back", rc.top);
    DestroyWindow(tab);

    /* status bar */
    HWND sb = CreateStatusWindowA(WS_CHILD, "ready", mainw, 4);
    int parts[] = { 50, -1 };
    CHECK(35, sb && SendMessageA(sb, SB_SETPARTS, 2, (LPARAM)parts), "SB_SETPARTS", 0);
    SendMessageA(sb, SB_SETTEXTA, 1, (LPARAM)"xyz");
    LRESULT lr = SendMessageA(sb, SB_GETTEXTA, 1, (LPARAM)t);
    CHECK(35, LOWORD(lr) == 3 && !strcmp(t, "xyz"), "SB_GETTEXTA", lr);
    CHECK(35, SendMessageA(sb, SB_GETPARTS, 0, 0) == 2, "SB_GETPARTS", 0);
    DestroyWindow(sb);

    /* toolbar */
    HWND tb = CreateWindowExA(0, TOOLBARCLASSNAMEA, "", WS_CHILD, 0, 0, 0, 0, mainw, (HMENU)5, NULL, NULL);
    SendMessageA(tb, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    TBBUTTON btn[2];
    memset(btn, 0, sizeof btn);
    btn[0].idCommand = 101; btn[0].fsState = TBSTATE_ENABLED; btn[0].fsStyle = TBSTYLE_CHECK;
    btn[1].idCommand = 102; btn[1].fsState = TBSTATE_ENABLED; btn[1].fsStyle = TBSTYLE_BUTTON;
    CHECK(36, SendMessageA(tb, TB_ADDBUTTONSA, 2, (LPARAM)btn) && SendMessageA(tb, TB_BUTTONCOUNT, 0, 0) == 2,
          "TB_ADDBUTTONS", 0);
    SendMessageA(tb, TB_CHECKBUTTON, 101, TRUE);
    CHECK(36, SendMessageA(tb, TB_ISBUTTONCHECKED, 101, 0), "TB_CHECKBUTTON", 0);
    SendMessageA(tb, TB_ENABLEBUTTON, 102, FALSE);
    CHECK(36, !SendMessageA(tb, TB_ISBUTTONENABLED, 102, 0), "TB_ENABLEBUTTON", 0);
    CHECK(36, SendMessageA(tb, TB_COMMANDTOINDEX, 102, 0) == 1, "TB_COMMANDTOINDEX", 0);
    DestroyWindow(tb);

    /* a transparent toolbar fills itself if its parent did not draw */
    WNDCLASSA wc = { .lpfnWndProc = ground_proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "Ground" };
    RegisterClassA(&wc);
    HWND gr = CreateWindowExA(WS_EX_TOPMOST, "Ground", "", WS_POPUP | WS_VISIBLE, 0, 0, 200, 60, NULL, NULL, wc.hInstance, NULL);
    tb = CreateWindowExA(0, TOOLBARCLASSNAMEA, "", WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | CCS_NODIVIDER, 0, 0, 0, 0, gr,
                         (HMENU)5, NULL, NULL);
    SendMessageA(tb, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageA(tb, TB_AUTOSIZE, 0, 0);
    HDC tdc = GetDC(tb);
    for (ground_drawn = 0; ground_drawn < 2; ground_drawn++) {
        COLORREF want = ground_drawn ? RGB(255, 0, 0) : GetSysColor(COLOR_3DFACE), got;
        RedrawWindow(tb, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
        got = GetPixel(tdc, 100, 5);
        CHECK(67, got == want, ground_drawn ? "a toolbar over its parent" : "a toolbar without its parent's ground", got);
    }
    ReleaseDC(tb, tdc);
    DestroyWindow(gr);

    /* trackbar, progress bar, up-down */
    HWND tk = CreateWindowExA(0, TRACKBAR_CLASSA, "", WS_CHILD, 0, 0, 100, 30, mainw, (HMENU)6, NULL, NULL);
    SendMessageA(tk, TBM_SETRANGE, FALSE, MAKELPARAM(0, 100));
    SendMessageA(tk, TBM_SETPOS, TRUE, 40);
    CHECK(37, SendMessageA(tk, TBM_GETPOS, 0, 0) == 40, "TBM_GETPOS", SendMessageA(tk, TBM_GETPOS, 0, 0));
    SendMessageA(tk, TBM_SETPOS, TRUE, 150);
    CHECK(37, SendMessageA(tk, TBM_GETPOS, 0, 0) == 100, "trackbar clamps", SendMessageA(tk, TBM_GETPOS, 0, 0));
    DestroyWindow(tk);
    HWND pb = CreateWindowExA(0, PROGRESS_CLASSA, "", WS_CHILD, 0, 0, 100, 20, mainw, (HMENU)7, NULL, NULL);
    SendMessageA(pb, PBM_SETRANGE32, 10, 20);
    SendMessageA(pb, PBM_SETPOS, 15, 0);
    SendMessageA(pb, PBM_SETSTEP, 2, 0);
    SendMessageA(pb, PBM_STEPIT, 0, 0);
    CHECK(37, SendMessageA(pb, PBM_GETPOS, 0, 0) == 17, "PBM_STEPIT", SendMessageA(pb, PBM_GETPOS, 0, 0));
    DestroyWindow(pb);
    HWND ud = CreateWindowExA(0, UPDOWN_CLASSA, "", WS_CHILD, 0, 0, 20, 20, mainw, (HMENU)8, NULL, NULL);
    SendMessageA(ud, UDM_SETRANGE, 0, MAKELPARAM(9, 1));
    SendMessageA(ud, UDM_SETPOS, 0, MAKELPARAM(5, 0));
    CHECK(37, LOWORD(SendMessageA(ud, UDM_GETPOS, 0, 0)) == 5, "UDM_GETPOS", SendMessageA(ud, UDM_GETPOS, 0, 0));
    DestroyWindow(ud);

    /* header */
    HWND hd = CreateWindowExA(0, WC_HEADERA, "", WS_CHILD, 0, 0, 200, 20, mainw, (HMENU)9, NULL, NULL);
    HDITEMA hi = { .mask = HDI_TEXT | HDI_WIDTH, .cxy = 60, .pszText = (char *)"A" };
    SendMessageA(hd, HDM_INSERTITEMA, 0, (LPARAM)&hi);
    SendMessageA(hd, HDM_INSERTITEMA, 1, (LPARAM)&hi);
    CHECK(38, SendMessageA(hd, HDM_GETITEMCOUNT, 0, 0) == 2, "HDM_GETITEMCOUNT", 0);
    RECT ir;
    CHECK(38, SendMessageA(hd, HDM_GETITEMRECT, 1, (LPARAM)&ir) && ir.left == 60 && ir.right == 120, "HDM_GETITEMRECT", ir.left);
    DestroyWindow(hd);

    /* a modal property sheet of two pages that runs itself: page 1 moves
     * on to page 2, page 2 presses OK, both apply */
    PROPSHEETPAGEA pg[2];
    memset(pg, 0, sizeof pg);
    for (int i = 0; i < 2; i++) {
        pg[i].dwSize = sizeof pg[i];
        pg[i].dwFlags = PSP_DLGINDIRECT | PSP_USETITLE;
        pg[i].pResource = make_tmpl(WS_CHILD | WS_DISABLED, 1);   /* as Visual C++ makes page templates */
        pg[i].pfnDlgProc = page_proc;
        pg[i].pszTitle = i ? "Second" : "First";
        pg[i].lParam = i;
    }
    /* both pages share the template buffer, which stays as it is */
    PROPSHEETHEADERA ph;
    memset(&ph, 0, sizeof ph);
    ph.dwSize = sizeof ph;
    ph.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW;
    ph.hwndParent = mainw;
    ph.pszCaption = "APPTEST";
    ph.nPages = 2;
    ph.ppsp = pg;
    INT_PTR res = PropertySheetA(&ph);
    CHECK(39, pages_active[0] == 1 && pages_active[1] == 1, "pages activated", pages_active[0] * 10 + pages_active[1]);
    CHECK(39, applied == 2 && res == 1, "PropertySheetA applied", res);
    CHECK(39, pages_enabled == 2, "a WS_DISABLED page template is shown enabled", pages_enabled);
}

/* What the pages of a sheet or wizard are told, as "0a": the page and
 * i WM_INITDIALOG, a PSN_SETACTIVE, k PSN_KILLACTIVE, s shown, h hidden,
 * q PSN_QUERYINITIALFOCUS, n PSN_WIZNEXT, b PSN_WIZBACK, f PSN_WIZFINISH,
 * y PSN_APPLY, r PSN_RESET, d destroyed. The orders below are those of
 * Windows 98 SE (docs/testing/win32.md#property-sheets-and-wizards). */
static char told[256];
static int skipped = -1;            /* the page that answers PSN_SETACTIVE with -1 */

static void tell(int page, char what)
{
    int n = (int)strlen(told);
    if (n + 3 < (int)sizeof told)
        sprintf(told + n, "%d%c", page, what);
}

static INT_PTR CALLBACK told_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    int i = (int)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG:
        i = (int)((PROPSHEETPAGEA *)lp)->lParam;
        SetWindowLongA(d, DWL_USER, i);
        /* the second page has a control to type in */
        if (i == 1)
            CreateWindowExA(0, "Edit", "text", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 5, 5, 60, 20, d, (HMENU)100, NULL, NULL);
        tell(i, 'i');
        return FALSE;
    case WM_SHOWWINDOW:
        tell(i, wp ? 's' : 'h');
        break;
    case WM_DESTROY:
        tell(i, 'd');
        break;
    case WM_NOTIFY: {
        static const struct { UINT code; char c; } n[] = { { PSN_SETACTIVE, 'a' }, { PSN_KILLACTIVE, 'k' },
            { PSN_QUERYINITIALFOCUS, 'q' }, { PSN_WIZNEXT, 'n' }, { PSN_WIZBACK, 'b' }, { PSN_WIZFINISH, 'f' },
            { PSN_APPLY, 'y' }, { PSN_RESET, 'r' } };
        UINT code = ((NMHDR *)lp)->code;
        for (unsigned k = 0; k < sizeof n / sizeof n[0]; k++)
            if (n[k].code == code)
                tell(i, n[k].c);
        SetWindowLongA(d, DWL_MSGRESULT, code == PSN_SETACTIVE && i == skipped ? -1 : 0);
        return TRUE;
    }
    }
    return FALSE;
}

static HWND told_sheet(DWORD flags, PROPSHEETPAGEA *pg)
{
    PROPSHEETHEADERA ph;
    memset(&ph, 0, sizeof ph);
    ph.dwSize = sizeof ph;
    ph.dwFlags = PSH_PROPSHEETPAGE | PSH_MODELESS | flags;
    ph.pszCaption = "APPTEST";
    ph.nPages = 3;
    ph.ppsp = pg;
    told[0] = 0;
    return (HWND)PropertySheetA(&ph);
}

static void expect(int n, const char *want, const char *what)
{
    if (strcmp(told, want))
        printf("told %s, expected %s\r\n", told, want);
    CHECK(n, !strcmp(told, want), what, strlen(told));
    told[0] = 0;
}

/* MFC names the next page by the address of its template, and a page asks
 * the tabs which one it is while it is made. The setup program of IrfanView does both. */
static LPARAM next_page;
static int tab_at_init;

static INT_PTR CALLBACK named_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (m == WM_INITDIALOG)
        tab_at_init = (int)SendMessageA((HWND)SendMessageA(GetParent(d), PSM_GETTABCONTROL, 0, 0), TCM_GETCURSEL, 0, 0);
    if (m != WM_NOTIFY)
        return FALSE;
    SetWindowLongA(d, DWL_MSGRESULT, ((NMHDR *)lp)->code == PSN_WIZNEXT ? next_page : 0);
    return TRUE;
}

static void named_pages(PROPSHEETPAGEA *pg)
{
    static WORD copy[3][sizeof tmpl / sizeof tmpl[0]];
    for (int i = 0; i < 3; i++) {
        memcpy(copy[i], make_tmpl(WS_CHILD, 1), sizeof tmpl);
        pg[i].dwFlags = PSP_DLGINDIRECT;
        pg[i].pResource = (DLGTEMPLATE *)copy[i];
        pg[i].pfnDlgProc = named_proc;
    }
    HWND w = told_sheet(PSH_WIZARD, pg);
    HWND tabs = (HWND)SendMessageA(w, PSM_GETTABCONTROL, 0, 0);
    next_page = (LPARAM)copy[2];
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    int cur = (int)SendMessageA(tabs, TCM_GETCURSEL, 0, 0);
    CHECK(66, cur == 2, "PSN_WIZNEXT answered with a template's address", cur);
    CHECK(66, tab_at_init == 2, "the tab of a page that is being made", tab_at_init);
    DestroyWindow(w);
}

static int defid(HWND d) { return LOWORD(SendMessageA(d, DM_GETDEFID, 0, 0)); }

static void sheets(void)
{
    PROPSHEETPAGEA pg[3];
    memset(pg, 0, sizeof pg);
    for (int i = 0; i < 3; i++) {
        pg[i].dwSize = sizeof pg[i];
        pg[i].dwFlags = PSP_DLGINDIRECT | PSP_USETITLE;
        pg[i].pResource = make_tmpl(WS_CHILD, 1);
        pg[i].pfnDlgProc = told_proc;
        pg[i].pszTitle = i ? "Later" : "First";
        pg[i].lParam = i;
    }
    char t[32];
    HWND w = told_sheet(PSH_WIZARD, pg);
    CHECK(61, w && IsWindowVisible(w), "a modeless wizard", w);
    expect(61, "0i0a0s", "the first page of a wizard");
    GetWindowTextA(w, t, sizeof t);
    CHECK(61, !strcmp(t, "First") && defid(w) == 0x3024, "its title and Next button", defid(w));
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    expect(62, "0n0k1i1a1s0h1q", "Next");
    HWND p = (HWND)SendMessageA(w, PSM_GETCURRENTPAGEHWND, 0, 0), f = GetFocus();
    CHECK(62, GetDlgItem(p, 100) == f, "the focus on the page's first control", f);
    skipped = 0;
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    expect(63, "1n1k2i2a2s1h2n2k2a", "Next on the last page stays there");
    SendMessageA(w, PSM_SETCURSEL, 0, 0);
    expect(63, "2k0a1a1s2h1q", "a page that gives -1 is passed");
    SendMessageA(w, PSM_SETWIZBUTTONS, 0, PSWIZB_BACK | PSWIZB_FINISH);
    HWND fin = GetDlgItem(w, 0x3025);
    CHECK(64, IsWindowVisible(fin) && IsWindowEnabled(fin) && !IsWindowVisible(GetDlgItem(w, 0x3024)) &&
          defid(w) == 0x3025, "PSWIZB_FINISH", defid(w));
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_FINISH, 0);
    expect(64, "1f", "Finish");
    CHECK(64, !SendMessageA(w, PSM_GETCURRENTPAGEHWND, 0, 0) && SendMessageA(w, PSM_GETRESULT, 0, 0) == 1,
          "a finished wizard", SendMessageA(w, PSM_GETRESULT, 0, 0));
    DestroyWindow(w);

    /* an ordinary sheet: a premature page, Apply by the changed pages, Cancel */
    skipped = -1;
    pg[2].dwFlags |= PSP_PREMATURE;
    w = told_sheet(0, pg);
    expect(65, "0i0a0s2i", "a sheet with a PSP_PREMATURE page");
    HWND a = GetDlgItem(w, 0x3021);
    HWND p0 = (HWND)SendMessageA(w, PSM_INDEXTOHWND, 0, 0), p2 = (HWND)SendMessageA(w, PSM_INDEXTOHWND, 2, 0);
    SendMessageA(w, PSM_CHANGED, (WPARAM)p0, 0);
    SendMessageA(w, PSM_CHANGED, (WPARAM)p2, 0);
    SendMessageA(w, PSM_UNCHANGED, (WPARAM)p0, 0);
    CHECK(65, IsWindowEnabled(a), "Apply while a page is changed", 0);
    CHECK(65, SendMessageA(w, PSM_APPLY, 0, 0) == 1 && !IsWindowEnabled(a), "PSM_APPLY", 0);
    expect(65, "0k0y2y0a", "the pages at Apply");
    SendMessageA(w, PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
    expect(65, "0r2r", "the pages at Cancel");
    CHECK(65, SendMessageA(w, PSM_GETRESULT, 0, 0) == 1, "Cancel after Apply", 0);
    DestroyWindow(w);
    named_pages(pg);
}

/* ------------------------------------------------- the other libraries */

static void others(void)
{
    char t[MAX_PATH];
    CHECK(40, CommDlgExtendedError() == 0, "CommDlgExtendedError", CommDlgExtendedError());
    CHECK(40, GetFileTitleA("C:\\WINAMP\\DEMO.MP3", t, sizeof t) == 0 && !strcmp(t, "DEMO.MP3"), "GetFileTitleA", t[0]);

    int argc = 0;
    LPWSTR *av = CommandLineToArgvW(L"prog \"two words\" three", &argc);
    CHECK(41, av && argc == 3 && !wcscmp(av[1], L"two words") && !wcscmp(av[2], L"three"), "CommandLineToArgvW", argc);
    LocalFree(av);
    SHFILEINFOA sfi;
    memset(&sfi, 0, sizeof sfi);
    CHECK(41, SHGetFileInfoA("C:\\", 0, &sfi, sizeof sfi, SHGFI_ATTRIBUTES | SHGFI_DISPLAYNAME), "SHGetFileInfoA", 0);
    /* "C:x" is a folder in C:'s current one, not the drive */
    CHECK(41, SHGetFileInfoA("C:x", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof sfi, SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) &&
              !lstrcmpA(sfi.szTypeName, "File Folder"), "the type of C:x", 0);
    CHECK(41, SHGetFileInfoA("C:\\", 0, &sfi, sizeof sfi, SHGFI_TYPENAME) && !lstrcmpA(sfi.szTypeName, "Local Disk"), "the type of C:", 0);
    CHECK(41, (INT_PTR)ShellExecuteA(NULL, "open", "C:\\NOFILE.XYZ", NULL, NULL, SW_SHOW) <= 32, "ShellExecuteA fails", 0);

    /* a copy into a folder that is not there yet makes it (Parkan's
     * installer copies WIN.INI into its new folder first) */
    {
        char tmp[MAX_PATH], from[MAX_PATH + 2], to[MAX_PATH + 2], top[MAX_PATH + 2];
        GetTempPathA(sizeof tmp, tmp);
        memset(from, 0, sizeof from);
        memset(to, 0, sizeof to);
        memset(top, 0, sizeof top);
        snprintf(from, MAX_PATH, "%sAPTSRC.TXT", tmp);
        snprintf(top, MAX_PATH, "%sAPTNEW", tmp);
        snprintf(to, MAX_PATH, "%sAPTNEW\\SUB\\COPY.TXT", tmp);
        HANDLE f = CreateFileA(from, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD w = 0;
        WriteFile(f, "abc", 3, &w, NULL);
        CloseHandle(f);
        SHFILEOPSTRUCTA op;
        memset(&op, 0, sizeof op);
        op.wFunc = FO_COPY;
        op.pFrom = from;
        op.pTo = to;
        op.fFlags = FOF_SILENT | FOF_NOCONFIRMMKDIR;
        int r = SHFileOperationA(&op);
        CHECK(58, r == 0 && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES, "SHFileOperation copy makes the folders", r);
        memset(&op, 0, sizeof op);
        op.wFunc = FO_DELETE;
        op.pFrom = top;
        op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI;
        r = SHFileOperationA(&op);
        CHECK(58, r == 0 && GetFileAttributesA(top) == INVALID_FILE_ATTRIBUTES, "SHFileOperation delete of a folder", r);
        DeleteFileA(from);
    }

    /* GRPCONV -o: SETUP.INI's [progman.groups] into Start Menu\\Programs
     * (old setup programs, Parkan's among them) */
    {
        char ini[MAX_PATH], exe[MAX_PATH + 16], prg[MAX_PATH], lnk[MAX_PATH * 2], top[MAX_PATH + 2];
        /* GRPCONV.EXE is in the Windows directory (the system disk); the
         * test disks have no C:\WINDOWS, so there the directory of APPTEST
         * (C:\, with GRPCONV.EXE) stands in as %WINDIR%, for the child too */
        char olddir[MAX_PATH];
        DWORD hadwin = GetEnvironmentVariableA("WINDIR", olddir, sizeof olddir);
        GetWindowsDirectoryA(ini, sizeof ini);
        size_t k = strlen(ini);
        if (k && ini[k - 1] == '\\')
            ini[--k] = 0;
        snprintf(exe, sizeof exe, "%s\\GRPCONV.EXE", ini);
        if (GetFileAttributesA(exe) == INVALID_FILE_ATTRIBUTES) {
            GetModuleFileNameA(NULL, ini, sizeof ini);
            char *bs = strrchr(ini, '\\');
            if (bs)
                *bs = 0;
            k = strlen(ini);
            if (k && ini[k - 1] == '\\')
                ini[--k] = 0;
            SetEnvironmentVariableA("WINDIR", k == 2 ? strcat(strcpy(top, ini), "\\") : ini);
        }
        snprintf(exe, sizeof exe, "%s\\GRPCONV.EXE -o", ini);
        strcat(ini, "\\SETUP.INI");
        FILE *f = fopen(ini, "w");
        if (f) {
            fputs("[progman.groups]\ngroupX=APTGRP\\Sub\n[groupX]\n"
                  "\"App Item (CD!)\",\"C:\\APP\\APP.EXE /a\",,,,\"C:\\APP\\\"\n\"Gone\"\n", f);
            fclose(f);
        }
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        DWORD code = 99;
        if (CreateProcessA(NULL, exe, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 20000);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else
            code = 1000 + GetLastError();
        CHECK(59, code == 0, exe, code);
        SHGetSpecialFolderPathA(NULL, prg, CSIDL_PROGRAMS, FALSE);
        snprintf(lnk, sizeof lnk, "%s\\APTGRP\\Sub\\App Item (CD!).lnk", prg);
        CHECK(59, GetFileAttributesA(lnk) != INVALID_FILE_ATTRIBUTES, "GRPCONV made the shortcut", GetLastError());
        CoInitialize(NULL);
        IShellLinkA *sl = NULL;
        char path[MAX_PATH] = "", args[MAX_PATH] = "", wd[MAX_PATH] = "";
        if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl))) {
            IPersistFile *pf = NULL;
            if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
                WCHAR w[MAX_PATH];
                MultiByteToWideChar(CP_ACP, 0, lnk, -1, w, MAX_PATH);
                pf->lpVtbl->Load(pf, w, 0);
                pf->lpVtbl->Release(pf);
            }
            sl->lpVtbl->GetPath(sl, path, sizeof path, NULL, 0);
            sl->lpVtbl->GetArguments(sl, args, sizeof args);
            sl->lpVtbl->GetWorkingDirectory(sl, wd, sizeof wd);
            sl->lpVtbl->Release(sl);
        }
        CoUninitialize();
        CHECK(59, !lstrcmpiA(path, "C:\\APP\\APP.EXE") && !strcmp(args, "/a") && !lstrcmpiA(wd, "C:\\APP\\"),
              "GRPCONV shortcut's target", path[0]);
        /* a shortcut's icon has the arrow without being asked, another file's
         * with SHGFI_LINKOVERLAY; the target is not there: a program's icon */
        {
            DWORD in[4], out[4];        /* sums of the arrow's corner and of the rest */
            static const char *const what[4] = { "x.exe", "x.exe", "", "" };
            static const UINT fl[4] = { SHGFI_USEFILEATTRIBUTES, SHGFI_USEFILEATTRIBUTES | SHGFI_LINKOVERLAY, 0, SHGFI_LINKOVERLAY };
            HDC sdc = GetDC(NULL), m = CreateCompatibleDC(sdc);
            HBITMAP b = CreateCompatibleBitmap(sdc, 32, 32);
            HGDIOBJ ob = SelectObject(m, b);
            for (int i = 0; i < 4; i++) {
                SHFILEINFOA fi;
                memset(&fi, 0, sizeof fi);
                in[i] = out[i] = 0;
                CHECK(68, SHGetFileInfoA(what[i][0] ? what[i] : lnk, 0, &fi, sizeof fi, fl[i] | SHGFI_ICON) && fi.hIcon, "a file's icon", i);
                PatBlt(m, 0, 0, 32, 32, WHITENESS);
                DrawIconEx(m, 0, 0, fi.hIcon, 32, 32, 0, NULL, DI_NORMAL);
                for (int y = 0; y < 32; y++)
                    for (int x = 0; x < 32; x++) {
                        DWORD *s = x < 11 && y >= 21 ? &in[i] : &out[i];
                        *s = *s * 31 + GetPixel(m, x, y);
                    }
                DestroyIcon(fi.hIcon);
            }
            SelectObject(m, ob);
            DeleteObject(b);
            DeleteDC(m);
            ReleaseDC(NULL, sdc);
            CHECK(68, in[0] != in[1] && out[0] == out[1], "the arrow of SHGFI_LINKOVERLAY", 0);
            CHECK(68, in[2] == in[1] && out[2] == out[1], "a shortcut's icon", 0);
            CHECK(68, in[3] == in[2] && out[3] == out[2], "a shortcut's icon with SHGFI_LINKOVERLAY", 0);
        }
        memset(top, 0, sizeof top);
        snprintf(top, MAX_PATH, "%s\\APTGRP", prg);
        SHFILEOPSTRUCTA op;
        memset(&op, 0, sizeof op);
        op.wFunc = FO_DELETE;
        op.pFrom = top;
        op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI;
        SHFileOperationA(&op);
        DeleteFileA(ini);
        RemoveDirectoryA(prg);                       /* left only if empty */
        char *sm = strrchr(prg, '\\');
        if (sm) {
            *sm = 0;
            RemoveDirectoryA(prg);
        }
        SetEnvironmentVariableA("WINDIR", hadwin && hadwin < sizeof olddir ? olddir : NULL);
    }

    CHECK(42, SUCCEEDED(CoInitialize(NULL)), "CoInitialize", 0);
    static const GUID g = { 0x12345678, 0x9abc, 0xdef0, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    WCHAR ws[40];
    CHECK(42, StringFromGUID2(&g, ws, 40) == 39 && !wcscmp(ws, L"{12345678-9ABC-DEF0-0102-030405060708}"), "StringFromGUID2", 0);
    GUID back;
    CHECK(42, CLSIDFromString(ws, &back) == S_OK && !memcmp(&back, &g, sizeof g), "CLSIDFromString", 0);
    void *obj = (void *)1;
    HRESULT hr = CoCreateInstance(&g, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &obj);
    CHECK(42, hr == REGDB_E_CLASSNOTREG && obj == NULL, "CoCreateInstance", hr);
    void *p = CoTaskMemAlloc(100);
    CHECK(42, p != NULL, "CoTaskMemAlloc", 0);
    p = CoTaskMemRealloc(p, 200);
    CHECK(42, p != NULL, "CoTaskMemRealloc", 0);
    CoTaskMemFree(p);
    CoUninitialize();

    /* this program's own version resource */
    char me[MAX_PATH];
    GetModuleFileNameA(NULL, me, sizeof me);
    DWORD hnd = 1, n = GetFileVersionInfoSizeA(me, &hnd);
    CHECK(43, n > sizeof(VS_FIXEDFILEINFO) && hnd == 0, "GetFileVersionInfoSizeA", n);
    BYTE *vi = malloc(n + 2);
    CHECK(43, GetFileVersionInfoA(me, 0, n, vi), "GetFileVersionInfoA", 0);
    VS_FIXEDFILEINFO *ff;
    UINT len;
    CHECK(43, VerQueryValueA(vi, "\\", (void **)&ff, &len) && len == sizeof *ff && ff->dwSignature == 0xFEEF04BD,
          "VerQueryValueA root", len);
    CHECK(43, ff->dwFileVersionMS == MAKELONG(2, 1) && ff->dwFileVersionLS == MAKELONG(4, 3), "file version",
          ff->dwFileVersionMS);
    char *s;
    CHECK(43, VerQueryValueA(vi, "\\StringFileInfo\\040904E4\\ProductName", (void **)&s, &len) && !strcmp(s, "APPTEST"),
          "VerQueryValueA string", len);
    WORD *tr;
    CHECK(43, VerQueryValueA(vi, "\\VarFileInfo\\Translation", (void **)&tr, &len) && len == 4 && tr[0] == 0x409 &&
          tr[1] == 1252, "VerQueryValueA translation", len);
    /* The same resource in a WORD-aligned Win16 caller's buffer. */
    BYTE *wordbuf = vi + 2;
    CHECK(43, GetFileVersionInfoA(me, 0, n, wordbuf), "word-aligned version", 0);
    CHECK(43, VerQueryValueA(wordbuf, "\\", (void **)&ff, &len) && len == sizeof *ff &&
              ff->dwSignature == 0xFEEF04BD && ff->dwFileVersionMS == MAKELONG(2, 1) &&
              ff->dwFileVersionLS == MAKELONG(4, 3), "word-aligned version root", len);
    CHECK(43, VerQueryValueA(wordbuf, "\\StringFileInfo\\040904E4\\ProductName", (void **)&s, &len) &&
              !strcmp(s, "APPTEST"), "word-aligned version string", len);
    WCHAR *product;
    CHECK(43, VerQueryValueW(wordbuf, L"\\StringFileInfo\\040904E4\\ProductName", (void **)&product, &len) &&
              !memcmp(product, L"APPTEST", sizeof L"APPTEST"), "word-aligned version string W", len);
    CHECK(43, VerQueryValueW(wordbuf, L"\\VarFileInfo\\Translation", (void **)&tr, &len) &&
              len == 4 && tr[0] == 0x409 && tr[1] == 1252, "word-aligned translation W", len);
    free(vi);
    CHECK(43, GetFileVersionInfoSizeA("C:\\NOFILE.DLL", &hnd) == 0, "no file, no version", 0);
    /* a 16-bit file: its own block, ANSI (as on Windows 98 SE) */
    DWORD n16 = GetFileVersionInfoSizeA("GDI.EXE", &hnd);
    vi = malloc(n16 + 1);
    CHECK(43, n16 > sizeof *ff && GetFileVersionInfoA("GDI.EXE", 0, n16, vi) && *(WORD *)vi == n16 &&
              !memcmp(vi + 4, "VS_VERSION_INFO", 16), "16-bit version block", n16);
    CHECK(43, VerQueryValueA(vi, "\\", (void **)&ff, &len) && len == sizeof *ff && ff->dwSignature == 0xFEEF04BD &&
              ff->dwFileVersionMS == MAKELONG(10, 4), "16-bit version root", len);
    CHECK(43, VerQueryValueA(vi, "\\VarFileInfo\\Translation", (void **)&tr, &len) && len == 4 && tr[0] == 0x409 &&
              tr[1] == 1252, "16-bit version translation", len);
    CHECK(43, VerQueryValueA(vi, "\\StringFileInfo\\040904E4\\originalfilename", (void **)&s, &len) && len == 8 &&
              !strcmp(s, "GDI.EXE"), "16-bit version string", len);
    CHECK(43, !VerQueryValueA(vi, "\\StringFileInfo\\040904E4\\Original", (void **)&s, &len), "part of a key", 0);
    free(vi);
    /* a bare name is looked for as LoadLibrary would: the program's directory first */
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(sizeof cwd, cwd);
    CreateDirectoryA("C:\\VERTMP", NULL);
    SetCurrentDirectoryA("C:\\VERTMP");
    const char *base = me + strlen(me);
    while (base > me && base[-1] != '\\')
        base--;
    CHECK(43, GetFileVersionInfoSizeA(base, &hnd) == n, "GetFileVersionInfoSizeA by bare name", 0);
    SetCurrentDirectoryA(cwd);
    RemoveDirectoryA("C:\\VERTMP");

    /* the system disk as Windows 98's registry shows it: HKLM\Enum and
     * the dynamic key Config Manager hands out for its node */
    HKEY dk;
    char v[64];
    DWORD vl = sizeof v;
    const char *disk = "ESDI\\GENERIC_IDE__DISK_TYPE47_\\0";
    char dpath[64] = "Enum\\";
    strcat(dpath, disk);
    CHECK(56, RegOpenKeyExA(HKEY_LOCAL_MACHINE, dpath, 0, KEY_READ, &dk) == ERROR_SUCCESS, "disk in HKLM\\Enum", 0);
    CHECK(56, RegQueryValueExA(dk, "Class", NULL, NULL, (BYTE *)v, &vl) == ERROR_SUCCESS && !strcmp(v, "DiskDrive"),
          "disk Class", 0);
    vl = sizeof v;
    CHECK(56, RegQueryValueExA(dk, "CurrentDriveLetterAssignment", NULL, NULL, (BYTE *)v, &vl) == ERROR_SUCCESS &&
          v[0] == 'C', "disk CurrentDriveLetterAssignment", v[0]);
    RegCloseKey(dk);
    int found = 0;
    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &dk) == ERROR_SUCCESS) {
        char sub[32];
        for (DWORD i = 0; RegEnumKeyA(dk, i, sub, sizeof sub) == ERROR_SUCCESS; i++) {
            HKEY nk;
            vl = sizeof v;
            if (RegOpenKeyExA(dk, sub, 0, KEY_READ, &nk) == ERROR_SUCCESS) {
                if (RegQueryValueExA(nk, "HardWareKey", NULL, NULL, (BYTE *)v, &vl) == ERROR_SUCCESS && !strcmp(v, disk))
                    found = 1;
                RegCloseKey(nk);
            }
        }
        RegCloseKey(dk);
    }
    CHECK(56, found, "disk node in Config Manager\\Enum", 0);

    WSADATA wd;
    CHECK(44, WSAStartup(MAKEWORD(1, 1), &wd) == 0 && wd.wVersion == MAKEWORD(1, 1), "WSAStartup", wd.wVersion);
    CHECK(44, htons(0x1234) == 0x3412 && ntohl(0x01020304) == 0x04030201, "byte order", htons(0x1234));
    CHECK(44, inet_addr("10.1.2.3") == 0x0302010A, "inet_addr", inet_addr("10.1.2.3"));
    struct in_addr ia;
    ia.s_addr = 0x0302010A;
    CHECK(44, !strcmp(inet_ntoa(ia), "10.1.2.3"), "inet_ntoa", 0);
    CHECK(44, gethostbyname("example.com") == NULL, "no name lookups", 0);
    WSACleanup();

    DWORD need = 1, cnt = 1;
    CHECK(45, EnumPrintersA(PRINTER_ENUM_LOCAL, NULL, 2, NULL, 0, &need, &cnt) && cnt == 0, "EnumPrintersA: none", cnt);
    HANDLE pr;
    CHECK(45, !OpenPrinterA((char *)"Printer", &pr, NULL), "OpenPrinterA fails", 0);

    /* MSVCRT exports that C and C++ programs of the time import */
    HMODULE crt = GetModuleHandleA("MSVCRT.DLL");
    CHECK(46, crt != NULL, "MSVCRT.DLL", 0);
    void *(__cdecl *nw)(size_t) = (void *)GetProcAddress(crt, "??2@YAPAXI@Z");
    void (__cdecl *dl)(void *) = (void *)GetProcAddress(crt, "??3@YAXPAX@Z");
    CHECK(46, nw && dl, "operator new and delete", 0);
    void *q = nw(16);
    CHECK(46, q != NULL, "operator new", 0);
    dl(q);
    unsigned (__cdecl *cfp)(unsigned, unsigned) = (void *)GetProcAddress(crt, "_controlfp");
    CHECK(46, cfp && (cfp(0, 0) & 0x0008001F) == 0x0008001F, "_controlfp: exceptions masked", cfp ? cfp(0, 0) : 0);
    size_t (__cdecl *m2w)(wchar_t *, const char *, size_t) = (void *)GetProcAddress(crt, "mbstowcs");
    wchar_t wb[8];
    CHECK(46, m2w && m2w(wb, "abc", 8) == 3 && !wcscmp(wb, L"abc"), "mbstowcs", 0);
    unsigned char *(__cdecl *mss)(const unsigned char *, const unsigned char *) = (void *)GetProcAddress(crt, "_mbsstr");
    const unsigned char hay[] = "winamp skin";
    CHECK(46, mss && mss(hay, (const unsigned char *)"skin") == hay + 7, "_mbsstr", 0);
    CHECK(46, GetProcAddress(crt, "_except_handler3") && GetProcAddress(crt, "_CxxThrowException") &&
          GetProcAddress(crt, "__CxxFrameHandler") && GetProcAddress(crt, "_adjust_fdiv"), "exception exports", 0);
}

/* ------------------------------------- what Winamp and IrfanView need */

/* takes the whole window as client area, as skinned windows do */
static LRESULT CALLBACK full_client(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NCCALCSIZE)
        return 0;
    return DefWindowProcA(h, m, wp, lp);
}

static DWORD seen_tid;
static INT_PTR CALLBACK tid_dlg(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_APP)
        seen_tid = GetCurrentThreadId();
    return m == WM_INITDIALOG;
}
static DWORD WINAPI send_from_thread(LPVOID d)
{
    SendMessageA((HWND)d, WM_APP, 0, 0);
    return 0;
}

static void apps(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = full_client;
    wc.hInstance = inst;
    wc.lpszClassName = "AppFull";
    RegisterClassA(&wc);
    HWND f = CreateWindowExA(0, "AppFull", "full", WS_OVERLAPPEDWINDOW, 10, 10, 200, 100, NULL, NULL, inst, NULL);
    RECT r;
    GetClientRect(f, &r);
    CHECK(47, f && r.right == 200 && r.bottom == 100, "WM_NCCALCSIZE at creation", r.right);
    SetWindowPos(f, NULL, 0, 0, 150, 80, SWP_NOMOVE | SWP_NOZORDER);
    GetClientRect(f, &r);
    CHECK(47, r.right == 150 && r.bottom == 80, "WM_NCCALCSIZE on resize", r.bottom);
    POINT o = { 0, 0 };
    ClientToScreen(f, &o);
    GetWindowRect(f, &r);
    CHECK(47, o.x == r.left && o.y == r.top, "client at the window corner", o.x - r.left);
    GetClientRect(mainw, &r);
    CHECK(47, r.right < 320 && r.bottom < 200, "standard frame", r.bottom);

    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "AppMenu";
    wc.lpszMenuName = MAKEINTRESOURCEA(100);
    RegisterClassA(&wc);
    HWND mw = CreateWindowExA(0, "AppMenu", "menu", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, inst, NULL);
    HMENU mn = GetMenu(mw);
    CHECK(48, mn && GetMenuItemCount(mn) == 1 && GetMenuItemID(GetSubMenu(mn, 0), 0) == 101, "class menu", 0);

    /* an owned window stays above its owner */
    HWND own = CreateWindowExA(0, "AppFull", "owned", WS_POPUP, 0, 0, 50, 50, f, NULL, inst, NULL);
    SetWindowPos(f, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    CHECK(49, own && GetWindow(own, GW_HWNDNEXT) == f, "owned window above its owner", 0);
    DestroyWindow(own);
    DestroyWindow(mw);
    DestroyWindow(f);

    /* the colours of a screen-compatible bitmap on a palette screen */
    HDC scr = GetDC(NULL), dc = CreateCompatibleDC(scr);
    HBITMAP bm = CreateCompatibleBitmap(scr, 4, 4);
    HGDIOBJ ob = SelectObject(dc, bm);
    RGBQUAD q[256];
    UINT n = GetDIBColorTable(dc, 0, 256, q);
    if (GetDeviceCaps(scr, BITSPIXEL) == 8) {
        PALETTEENTRY pe[256];
        GetSystemPaletteEntries(scr, 0, 256, pe);
        CHECK(50, n == 256 && q[255].rgbRed == pe[255].peRed && q[9].rgbBlue == pe[9].peBlue,
              "GetDIBColorTable: screen palette", n);
    } else
        CHECK(50, n == 0, "GetDIBColorTable: no table", n);
    SelectObject(dc, ob);
    DeleteObject(bm);
    DeleteDC(dc);

    /* the dialog face is proportional: text is measured by its letters */
    HGDIOBJ of = SelectObject(scr, GetStockObject(DEFAULT_GUI_FONT));
    RECT a = { 0, 0, 1000, 100 }, b = a, c = { 0, 0, 40, 100 };
    DrawTextA(scr, "iiii", -1, &a, DT_CALCRECT | DT_SINGLELINE);
    DrawTextA(scr, "WWWW", -1, &b, DT_CALCRECT | DT_SINGLELINE);
    CHECK(51, a.right > 0 && a.right < b.right, "DrawText widths", a.right);
    SIZE sz;
    GetTextExtentPoint32A(scr, "iiii", 4, &sz);
    CHECK(51, a.right == sz.cx, "DrawText as GetTextExtentPoint32", sz.cx);
    SIZE ww;
    GetTextExtentPoint32A(scr, "WWWW", 4, &ww);
    DrawTextA(scr, "iiii WWWW iiii", -1, &c, DT_CALCRECT | DT_WORDBREAK);
    CHECK(51, c.bottom > a.bottom, "DT_WORDBREAK by width", c.bottom);
    SelectObject(scr, of);
    ReleaseDC(NULL, scr);
    /* (the letter after the last W: the end of the text has no position) */
    HWND ed = CreateWindowExA(0, "EDIT", "iiiiWWWWi", WS_CHILD, 0, 0, 200, 20, mainw, NULL, inst, NULL);
    SendMessageA(ed, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
    int x4 = LOWORD(SendMessageA(ed, EM_POSFROMCHAR, 4, 0)), x8 = LOWORD(SendMessageA(ed, EM_POSFROMCHAR, 8, 0));
    CHECK(52, x4 > 0 && x8 - x4 == ww.cx, "EDIT positions by letter width", x8 - x4);
    CHECK(52, LOWORD(SendMessageA(ed, EM_CHARFROMPOS, 0, MAKELPARAM(x4 + 1, 2))) == 4, "EM_CHARFROMPOS", x4);
    CHECK(52, SendMessageA(ed, EM_POSFROMCHAR, 9, 0) == -1, "EM_POSFROMCHAR at the end of the text", 9);
    DestroyWindow(ed);

    /* SendMessage from another thread runs the procedure in the window's
     * thread, ours too (DefDlgProc) */
    HWND dl = CreateDialogIndirectParamA(inst, make_tmpl(WS_POPUP, 0), NULL, tid_dlg, 0);
    HANDLE th = CreateThread(NULL, 0, send_from_thread, dl, 0, NULL);
    DWORD t0 = GetTickCount();
    MSG mm;
    while (WaitForSingleObject(th, 0) == WAIT_TIMEOUT && GetTickCount() - t0 < 3000)
        if (PeekMessageA(&mm, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&mm);
        else
            Sleep(1);
    CHECK(53, seen_tid == GetCurrentThreadId(), "SendMessage between threads", seen_tid);
    CloseHandle(th);
    DestroyWindow(dl);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
    printf("APPTEST: application support test running\n");
    kernel();
    gdi();
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = main_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "AppTest";
    RegisterClassA(&wc);
    mainw = CreateWindowExA(0, "AppTest", "APPTEST", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, NULL, NULL, wc.hInstance, NULL);
    CHECK(19, mainw != NULL, "main window", 0);
    user();
    apps();
    comctl();
    sheets();
    pump();
    others();
    const struct file_dialog_failure *f = file_dialogs();
    if (!f)
        f = color_font_dialogs();
    if (f)
        fail(f->check, f->name, f->got);
    DestroyWindow(mainw);
    const char *ok = "APPTEST: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
