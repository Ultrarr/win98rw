/* W16DLG.DLL - a 16-bit Windows DLL written in C (Open Watcom, Win16
 * large model) for W16TEST.EXE: what 16-bit drivers' configuration pages
 * and helper code do with W16HOST's built-in modules. DlgTest runs a
 * dialog box from this module's template, DrawTest and MiscTest call
 * GDI, KERNEL, USER, VER, LZEXPAND and MMSYSTEM functions. Each returns
 * 0 when everything behaved, else the number of the first thing that
 * did not (W16TEST reports it). EnumPropPages is a device property page
 * provider in the Windows 95 way: one page through COMMCTRL's
 * CreatePropertySheetPage, which on Apply marks the device as needing a
 * restart when everything it saw was right.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include <ver.h>
#include <lzexpand.h>
#include <string.h>
#include "w16dlg.h"

static HINSTANCE inst;
static int bad;                 /* first failed check in the dialog */
static volatile int ticks;

#define CHECK(n, c) do { if (!(c) && !bad) bad = (n); } while (0)

static int same(LPCSTR a, LPCSTR b) { return lstrcmp(a, b) == 0; }

BOOL FAR PASCAL __export TestDlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char buf[32];
    BOOL ok;
    RECT r;
    switch (m) {
    case WM_INITDIALOG:
        CHECK(1, l == 41L);
        SetDlgItemText(h, IDC_TEXT, "16-bit");
        GetDlgItemText(h, IDC_TEXT, buf, sizeof buf);
        CHECK(2, same(buf, "16-bit"));
        CheckDlgButton(h, IDC_CHECK, 1);
        CHECK(3, IsDlgButtonChecked(h, IDC_CHECK) == 1);
        /* control messages have Win16 numbers and 16:16 strings */
        SendDlgItemMessage(h, IDC_COMBO, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"one");
        SendDlgItemMessage(h, IDC_COMBO, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"two");
        SendDlgItemMessage(h, IDC_COMBO, CB_SETCURSEL, 1, 0);
        CHECK(4, SendDlgItemMessage(h, IDC_COMBO, CB_GETCURSEL, 0, 0) == 1);
        buf[0] = 0;
        SendDlgItemMessage(h, IDC_COMBO, CB_GETLBTEXT, 1, (LPARAM)(LPSTR)buf);
        CHECK(5, same(buf, "two"));
        SendDlgItemMessage(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"alpha");
        CHECK(6, SendDlgItemMessage(h, IDC_LIST, LB_GETCOUNT, 0, 0) == 1);
        SetDlgItemInt(h, IDC_NUMBER, (UINT)-5, TRUE);
        CHECK(7, (int)GetDlgItemInt(h, IDC_NUMBER, &ok, TRUE) == -5 && ok);
        SendDlgItemMessage(h, IDC_NUMBER, EM_SETSEL, 0, MAKELPARAM(0, 1));
        CHECK(8, LOWORD(SendDlgItemMessage(h, IDC_NUMBER, EM_GETSEL, 0, 0)) == 0);
        GetWindowRect(h, &r);
        CHECK(9, r.right > r.left && r.bottom > r.top);
        CHECK(10, GetDlgCtrlID(GetDlgItem(h, IDC_CHECK)) == IDC_CHECK);
        /* a WM_COMMAND posted here comes back in the 16-bit packing */
        PostMessage(h, WM_COMMAND, IDC_GO, MAKELPARAM(GetDlgItem(h, IDC_GO), BN_CLICKED));
        return TRUE;
    case WM_COMMAND:
        if (w == IDC_GO) {
            CHECK(11, HIWORD(l) == BN_CLICKED && (HWND)LOWORD(l) == GetDlgItem(h, IDC_GO));
            EndDialog(h, 42);
        }
        return TRUE;
    }
    return FALSE;
}

/* DlgTest(parent): the dialog's result, 42, or 100 + the failed check */
int FAR PASCAL __export DlgTest(HWND parent)
{
    int r;
    bad = 0;
    r = DialogBoxParam(inst, "TESTDLG", parent, (DLGPROC)TestDlgProc, 41L);
    return bad ? 100 + bad : r;
}

/* DrawTest(): GDI objects, a memory DC and its pixels */
int FAR PASCAL __export DrawTest(void)
{
    HBRUSH br;
    LOGBRUSH lb;
    HDC dc;
    HBITMAP bm, old;
    BITMAP bi;
    RECT r;
    br = CreateSolidBrush(RGB(10, 20, 30));
    if (!br)
        return 1;
    if (GetObject(br, sizeof lb, &lb) != sizeof lb || lb.lbColor != RGB(10, 20, 30))
        return 2;
    dc = CreateCompatibleDC(NULL);
    if (!dc)
        return 3;
    bm = CreateCompatibleBitmap(dc, 16, 8);
    if (!bm || GetObject(bm, sizeof bi, &bi) != sizeof bi || bi.bmWidth != 16 || bi.bmHeight != 8)
        return 4;
    old = SelectObject(dc, bm);
    SetRect(&r, 0, 0, 16, 8);
    FillRect(dc, &r, GetStockObject(WHITE_BRUSH));
    SetPixel(dc, 3, 4, RGB(0, 0, 0));
    if (GetPixel(dc, 3, 4) != RGB(0, 0, 0) || GetPixel(dc, 5, 5) != RGB(255, 255, 255))
        return 5;
    SelectObject(dc, old);
    if (!DeleteObject(bm) || !DeleteObject(br) || !DeleteDC(dc))
        return 6;
    return 0;
}

void CALLBACK __export tick(UINT id, UINT msg, DWORD user, DWORD a, DWORD b)
{
    if (user == 0x1234L)
        ticks++;
}

/* an SZDD file of "HELLO W16!" (flag bytes, then literals) */
static const char packed[] = {
    'S', 'Z', 'D', 'D', (char)0x88, (char)0xF0, 0x27, 0x33, 'A', 'T', 10, 0, 0, 0,
    (char)0xFF, 'H', 'E', 'L', 'L', 'O', ' ', 'W', '1', 0x03, '6', '!'
};

static int fonts;
int FAR PASCAL __export FontProc(const LOGFONT FAR *l, const TEXTMETRIC FAR *t, int type, LPARAM lp)
{
    if (lp != 0x12345678L || !l->lfFaceName[0] || t->tmHeight <= 0)
        return 0;
    return ++fonts;
}

/* ShowTest(): what the starting film of a Delphi 1 program uses: its form
 * from the file (AccessResource), the fonts, a film through mciSendCommand */
int FAR PASCAL __export ShowTest(void)
{
    HRSRC r = FindResource(inst, "TESTDLG", RT_DIALOG);
    HGLOBAL g = LoadResource(inst, r);
    BYTE FAR *want = LockResource(g);
    BYTE got[16];
    HDC dc;
    MCI_OPEN_PARMS o;
    MCI_GETDEVCAPS_PARMS c;
    int f, i;
    if (!r || !want)
        return 1;
    f = AccessResource(inst, r);
    if (f == -1 || _lread(f, got, sizeof got) != sizeof got)
        return 2;
    _lclose(f);
    for (i = 0; i < sizeof got; i++)
        if (got[i] != want[i])
            return 3;
    dc = GetDC(NULL);
    fonts = 0;
    i = EnumFonts(dc, NULL, (OLDFONTENUMPROC)FontProc, (LPSTR)0x12345678L);
    if (!fonts || i != fonts)
        return 4;
    fonts = 0;
    i = EnumFontFamilies(dc, NULL, (FONTENUMPROC)FontProc, (LPSTR)0x12345678L);
    ReleaseDC(NULL, dc);
    if (!fonts || i != fonts)
        return 5;
    o.dwCallback = 0;
    o.wDeviceID = 77;
    o.lpstrDeviceType = "nosuchdevice";
    o.lpstrElementName = NULL;
    o.lpstrAlias = "show";
    if (!mciSendCommand(0, MCI_OPEN, MCI_OPEN_TYPE, (DWORD)(LPVOID)&o) || mciGetDeviceID("nosuchdevice"))
        return 6;
    o.lpstrDeviceType = "waveaudio";
    if (mciSendCommand(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_ALIAS, (DWORD)(LPVOID)&o) || !o.wDeviceID ||
        mciGetDeviceID("show") != o.wDeviceID)
        return 7;
    c.dwCallback = 0;
    c.dwReturn = 0;
    c.dwItem = MCI_GETDEVCAPS_DEVICE_TYPE;
    if (mciSendCommand(o.wDeviceID, MCI_GETDEVCAPS, MCI_GETDEVCAPS_ITEM, (DWORD)(LPVOID)&c) ||
        c.dwReturn != MCI_DEVTYPE_WAVEFORM_AUDIO)
        return 8;
    if (mciSendCommand(o.wDeviceID, MCI_CLOSE, 0, 0L) || mciGetDeviceID("show"))
        return 9;
    return 0;
}

/* MiscTest(): KERNEL, USER, VER, LZEXPAND, MMSYSTEM, and a call to a
 * function W16HOST does not have */
int FAR PASCAL __export MiscTest(void)
{
    HGLOBAL g;
    char FAR *p;
    char path[128], text[32];
    DWORD hv, n;
    HGLOBAL vb;
    HINSTANCE sysmod;
    void FAR *vp;
    LPSTR val;
    UINT vl;
    HFILE f;
    OFSTRUCT of;
    int lzh;
    UINT id;
    DWORD t0;
    g = GlobalAlloc(GMEM_MOVEABLE, 64);
    p = GlobalWire(g);
    if (!p)
        return 1;
    p[0] = 'x';
    GlobalUnWire(g);
    GlobalFree(g);
    if (MakeProcInstance((FARPROC)MiscTest, inst) != (FARPROC)MiscTest)
        return 2;
    if (GetSystemMetrics(SM_CXSCREEN) < 320)
        return 3;
    lstrcpy(text, "abc");
    AnsiUpper(text);
    if (!same(text, "ABC"))
        return 4;
    if (GetDriveType(2) != DRIVE_FIXED)
        return 5;
    /* GrayString is not built in: its stub returns 0 and pops 22 bytes */
    if (GrayString(NULL, NULL, NULL, 0L, 0, 0, 0, 0, 0))
        return 6;
    /* VER: this module's own version resource (NE layout) */
    GetModuleFileName(inst, path, sizeof path);
    n = GetFileVersionInfoSize(path, &hv);
    if (!n)
        return 7;
    vb = GlobalAlloc(GMEM_FIXED, n);
    vp = GlobalLock(vb);
    if (!GetFileVersionInfo(path, hv, n, vp))
        return 8;
    if (!VerQueryValue(vp, "\\StringFileInfo\\040904E4\\ProductName", (void FAR * FAR *)&val, &vl) ||
        !same(val, "W16DLG"))
        return 9;
    GlobalFree(vb);
    /* GDI's own file by its bare name: InstallShield 5's SETUP.EXE takes
     * the language from it. KERNEL is the module of KRNL386.EXE. */
    n = GetFileVersionInfoSize("GDI.EXE", &hv);
    if (!n)
        return 50;
    vb = GlobalAlloc(GMEM_FIXED, n);
    vp = GlobalLock(vb);
    if (!GetFileVersionInfo("GDI.EXE", hv, n, vp) ||
        !VerQueryValue(vp, "\\VarFileInfo\\Translation", (void FAR * FAR *)&val, &vl) || vl != 4 ||
        *(DWORD FAR *)val != 0x04E40409L)
        return 51;
    GlobalFree(vb);
    sysmod = LoadLibrary("C:\\GDI.EXE");      /* the file there has no code */
    if (sysmod < HINSTANCE_ERROR || GetModuleHandle("GDI.EXE") != GetModuleHandle("GDI") ||
        GetModuleHandle("KRNL386.EXE") != GetModuleHandle("KERNEL"))
        return 52;
    FreeLibrary(sysmod);
    vl = GetModuleFileName(GetModuleHandle("GDI"), path, sizeof path);
    if (vl < 15 || !same(path + vl - 15, "\\SYSTEM\\GDI.EXE"))
        return 53;
    /* LZEXPAND: a packed file read back */
    f = _lcreat("W16LZ.TX_", 0);
    _lwrite(f, packed, sizeof packed);
    _lclose(f);
    lzh = LZOpenFile("W16LZ.TX_", &of, OF_READ);
    if (lzh < 0)
        return 10;
    text[LZRead(lzh, text, sizeof text - 1)] = 0;
    LZClose(lzh);
    if (!same(text, "HELLO W16!"))
        return 11;
    GetExpandedName("W16LZ.TX_", path);
    if (!same(path, "W16LZ.TXT"))
        return 12;
    /* MMSYSTEM: a timer whose 16-bit callback runs on another thread */
    ticks = 0;
    id = timeSetEvent(10, 1, (LPTIMECALLBACK)tick, 0x1234L, TIME_PERIODIC);
    if (!id)
        return 13;
    t0 = GetTickCount();
    while (ticks < 3 && GetTickCount() - t0 < 3000)
        Yield();
    timeKillEvent(id);
    if (ticks < 3)
        return 14;
    return 0;
}

/* ApiTest(): what installers' SETUP.EXEs and sound drivers use: the
 * rectangle helpers, GetTextExtentPoint, MulDiv, IsTask, Win95's file
 * functions (imported by ordinal, the Makefile) and an installable driver
 * (W16MID.DRV) through OpenDriver */
BOOL FAR PASCAL CreateDirectory(LPCSTR path, LPVOID sec);
BOOL FAR PASCAL RemoveDirectory(LPCSTR path);
BOOL FAR PASCAL DeleteFile(LPCSTR path);
BOOL FAR PASCAL IsTask(HTASK t);
HDRVR FAR PASCAL OpenDriver(LPCSTR name, LPCSTR sect, LPARAM l);
LRESULT FAR PASCAL CloseDriver(HDRVR h, LPARAM l1, LPARAM l2);
LRESULT FAR PASCAL SendDriverMessage(HDRVR h, UINT msg, LPARAM l1, LPARAM l2);
HINSTANCE FAR PASCAL GetDriverModuleHandle(HDRVR h);

int FAR PASCAL __export ApiTest(void)
{
    RECT a, b, c;
    SIZE sz;
    HDC dc;
    HDRVR d;
    HFILE f;
    SetRect(&a, 0, 0, 10, 10);
    SetRect(&b, 5, 5, 20, 20);
    if (!IntersectRect(&c, &a, &b) || c.left != 5 || c.right != 10 || c.bottom != 10)
        return 1;
    SetRect(&b, 20, 20, 30, 30);
    if (IntersectRect(&c, &a, &b) || !IsRectEmpty(&c))
        return 2;
    InflateRect(&a, 2, 3);
    OffsetRect(&a, 1, 1);
    if (a.left != -1 || a.top != -2 || a.right != 13 || a.bottom != 14)
        return 3;
    SetRect(&a, 0, 0, 10, 10);
    SetRect(&b, 0, 0, 10, 5);
    if (!SubtractRect(&c, &a, &b) || c.top != 5 || c.bottom != 10)
        return 4;
    UnionRect(&c, &a, &b);
    CopyRect(&b, &c);
    SetRectEmpty(&c);
    if (!EqualRect(&a, &b) || !IsRectEmpty(&c))
        return 5;
    dc = GetDC(NULL);
    if (!GetTextExtentPoint(dc, "Setup", 5, &sz) || sz.cx <= 0 || sz.cy <= 0)
        return 6;
    ReleaseDC(NULL, dc);
    if (MulDiv(10, 3, 4) != 8 || MulDiv(-10, 3, 4) != -8 || MulDiv(1, 2, 0) != -32768)
        return 7;
    if (!IsTask(GetCurrentTask()) || IsTask((HTASK)0x1234))
        return 8;
    /* the handle is the task database's selector: the module name, "TD" */
    {
        const char FAR *t = (const char FAR *)MAKELP(GetCurrentTask(), 0xF2);
        if (t[8] != 'T' || t[9] != 'D' || t[0] < '0' || t[0] > 'Z')
            return 15;
    }
    if (!CreateDirectory("W16DIR", NULL))
        return 9;
    f = _lcreat("W16DIR\\A.TXT", 0);
    _lclose(f);
    if (!DeleteFile("W16DIR\\A.TXT") || DeleteFile("W16DIR\\A.TXT") || !RemoveDirectory("W16DIR"))
        return 10;
    d = OpenDriver("W16MID.DRV", NULL, 0L);
    if (!d)
        return 11;
    if (!GetDriverModuleHandle(d) || SendDriverMessage(d, DRV_USER, 41L, 0L) != 42L)
        return 12;
    if (!CloseDriver(d, 0L, 0L))
        return 13;
    if (OpenDriver("NOSUCH.DRV", NULL, 0L))
        return 14;
    return 0;
}

/* Windows 95 COMMCTRL's 16-bit page (field order of the SDK's
 * PROPSHEETPAGE, 16-bit sizes), imported by ordinal (the Makefile) */
typedef struct {
    DWORD dwSize, dwFlags;
    HINSTANCE hInstance;
    LPCSTR pszTemplate;
    LPCSTR pszIcon;
    LPCSTR pszTitle;
    DLGPROC pfnDlgProc;
    LPARAM lParam;
    FARPROC pfnCallback;
    UINT FAR *pcRefParent;
} PSP16;
typedef BOOL (FAR PASCAL *ADDPAGE)(DWORD hpage, LPARAM l);
DWORD FAR PASCAL CreatePropertySheetPage(PSP16 FAR *p);
BOOL FAR PASCAL DestroyPropertySheetPage(DWORD hpage);
typedef struct { HWND hwndFrom; UINT idFrom; UINT code; LPARAM lParam; } PSHNOTIFY16;
#define PSN_SETACTIVE (-200)
#define PSN_APPLY (-202)
#define PSM_CHANGED (WM_USER + 104)
#define DI_NEEDRESTART 0x80L
#ifndef WM_NOTIFY
#define WM_NOTIFY 0x004E
#endif
#define DI_FLAGS 558                    /* DEVICE_INFO: Flags */
#define DI_SUBKEY 270                   /* szRegSubkey */

static int page_bad = 1, page_active;

BOOL FAR PASCAL __export PageProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static LPSTR lpdi;
    switch (m) {
    case WM_INITDIALOG:
        lpdi = (LPSTR)((PSP16 FAR *)l)->lParam;
        page_bad = lstrcmpi(lpdi + DI_SUBKEY, "Enum\\ROOT\\W98RW0001\\0000") != 0 ? 2 : 0;
        if (!GetDlgItem(h, IDC_CHECK) && !page_bad)
            page_bad = 3;
        CheckDlgButton(h, IDC_CHECK, 1);
        SendMessage(GetParent(h), PSM_CHANGED, (WPARAM)h, 0);
        return TRUE;
    case WM_NOTIFY: {
        PSHNOTIFY16 FAR *n = (PSHNOTIFY16 FAR *)l;
        if ((int)n->code == PSN_SETACTIVE)
            page_active = 1;
        if ((int)n->code == PSN_APPLY) {
            if (!page_active && !page_bad)
                page_bad = 4;
            if (!IsDlgButtonChecked(h, IDC_CHECK) && !page_bad)
                page_bad = 5;
            if (!page_bad)
                *(DWORD FAR *)(lpdi + DI_FLAGS) |= DI_NEEDRESTART;
            SetWindowLong(h, DWL_MSGRESULT, 0);
            return TRUE;
        }
        return FALSE;
    }
    }
    return FALSE;
}

/* EnumPropPages(lpdi, lpfnAddPropSheetPage, lParam) */
BOOL FAR PASCAL __export EnumPropPages(LPVOID lpdi, ADDPAGE add, LPARAM l)
{
    PSP16 p;
    DWORD hp;
    _fmemset(&p, 0, sizeof p);
    p.dwSize = sizeof p;
    p.hInstance = inst;
    p.pszTemplate = "TESTPAGE";
    p.pfnDlgProc = (DLGPROC)PageProc;
    p.lParam = (LPARAM)lpdi;
    hp = CreatePropertySheetPage(&p);
    if (!hp)
        return FALSE;
    if (!add(hp, l))
        DestroyPropertySheetPage(hp);
    return TRUE;
}

/* what the page saw: 0 all right */
int FAR PASCAL __export PageResult(void) { return page_bad; }

int FAR PASCAL LibMain(HINSTANCE hi, WORD ds, WORD heap, LPSTR cmd)
{
    inst = hi;
    return 1;
}
