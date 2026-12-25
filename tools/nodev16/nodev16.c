/* NODEV16.EXE - a Windows 3.1/9x program (Win16) that logs what 16-bit
 * code is told that looks for a printer or a modem on a machine that has
 * neither, on Windows 98 and win98rw (docs/cleanroom/no-printer.md):
 * GDI's printer DCs, escapes and spooler, COMMDLG's dialogs, USER's
 * serial and parallel ports. Every line is
 *   N16 <call>: <results>
 * (INFO instead of N16 where it depends on the machine's ports) and goes to
 * port E9h, the emulator's debug console. With /C the N16 lines are checked
 * in turn against nodevref.h (mkref.py), what Windows 98 SE logged (and for
 * the known differences what win98rw answers), ending "NODEV16: PASS" or
 * "NODEV16: FAIL"; the exit code is 0 or 1. Built with Open Watcom
 * (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commdlg.h>
#include <string.h>
#include "nodevref.h"

static char line[300];
static int check, bad, known, at;

static void put(const char *s)
{
    int n = lstrlen(s), i;
    for (i = 0; i <= n; i++) {
        char c = i < n ? s[i] : '\n';
        _asm {
            mov dx, 0E9h
            mov al, c
            out dx, al
        }
    }
}

static void note(void)
{
    int n = sizeof refs / sizeof refs[0];
    put(line);
    if (!check || memcmp(line, "N16", 3))
        return;
    if (at < n && lstrcmp(refs[at].se, line) == 0)
        ;
    else if (at < n && refs[at].ours && lstrcmp(refs[at].ours, line) == 0)
        known++;
    else {
        bad++;
        put("NODEV16: the line above differs from Windows 98");
    }
    at++;
}

/* one call whose result is a number */
static void num(const char *what, long r)
{
    wsprintf(line, "N16 %s: %ld", (LPSTR)what, r);
    note();
}

/* ---------------------------------------------------------------- GDI */

static void dcs(void)
{
    static LPCSTR t[][3] = {
        { "HPPCL", "HP LaserJet", "LPT1:" }, { "PSCRIPT", "x", "FILE:" }, { "WINSPOOL", "x", "LPT1:" },
        { "NOSUCH", 0, 0 }, { "", "", "" }, { "DISPLAY", 0, 0 }, { "display", "x", "LPT1:" }, { 0, 0, 0 },
    };
    int i, ic;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        for (ic = 0; ic < 2; ic++) {
            HDC d = ic ? CreateIC(t[i][0], t[i][1], t[i][2], 0) : CreateDC(t[i][0], t[i][1], t[i][2], 0);
            wsprintf(line, "N16 Create%s %s: %s", (LPSTR)(ic ? "IC" : "DC"), t[i][0] ? t[i][0] : (LPCSTR)"NULL",
                     (LPSTR)(d ? "given" : "0"));
            note();
            if (d)
                DeleteDC(d);
        }
}

BOOL CALLBACK __export abort_proc(HDC d, int e)
{
    (void)d; (void)e;
    return TRUE;
}

static void doc_on(HDC d, const char *n)
{
    static const int codes[] = { 1, 2, 3, 6, 7, 9, 10, 11, 12, 13, 14, 15, 17, 18, 19, 20, 25, 30, 38, 4096, 5000 };
    static char in[64], out[256];
    static DOCINFO di;
    int i;
#define D(name, call) \
    do { \
        int r = (int)(call); \
        wsprintf(line, "N16 %s dc " name ": %d", (LPSTR)n, r); \
        note(); \
    } while (0)
    di.cbSize = sizeof di;
    di.lpszDocName = "doc";
    D("SetAbortProc", SetAbortProc(d, abort_proc));
    D("StartDoc", StartDoc(d, &di));
    D("StartPage", StartPage(d));
    D("EndPage", EndPage(d));
    D("EndDoc", EndDoc(d));
    D("AbortDoc", AbortDoc(d));
    for (i = 0; i < sizeof codes / sizeof codes[0]; i++) {
        int r;
        in[0] = (char)codes[i];
        in[1] = (char)(codes[i] >> 8);
        r = Escape(d, QUERYESCSUPPORT, 2, in, 0);
        in[0] = in[1] = 0;
        wsprintf(line, "N16 %s dc escape %d: supported %d", (LPSTR)n, codes[i], r);
        note();
        if (codes[i] == SETABORTPROC)
            continue;
        r = Escape(d, codes[i], 0, in, out);
        wsprintf(line, "N16 %s dc escape %d: %d", (LPSTR)n, codes[i], r);
        note();
    }
}

static void spooler(void)
{
    HMODULE g = GetModuleHandle("GDI");
    HANDLE (WINAPI *open)(LPCSTR, LPCSTR, HDC) = (void FAR *)GetProcAddress(g, "OPENJOB");
    int (WINAPI *write)(HANDLE, LPSTR, int) = (void FAR *)GetProcAddress(g, "WRITESPOOL");
    int (WINAPI *start)(HANDLE) = (void FAR *)GetProcAddress(g, "STARTSPOOLPAGE");
    int (WINAPI *end)(HANDLE) = (void FAR *)GetProcAddress(g, "ENDSPOOLPAGE");
    int (WINAPI *close)(HANDLE) = (void FAR *)GetProcAddress(g, "CLOSEJOB");
    int (WINAPI *del)(HANDLE, int) = (void FAR *)GetProcAddress(g, "DELETEJOB");
    wsprintf(line, "N16 spooler exports: %d %d %d %d %d %d", open != 0, write != 0, start != 0, end != 0, close != 0, del != 0);
    note();
    if (write) num("WriteSpool of no job", write(0, "x", 1));
    if (start) num("StartSpoolPage of no job", start(0));
    if (end) num("EndSpoolPage of no job", end(0));
    if (close) num("CloseJob of no job", close(0));
    if (del) num("DeleteJob of no job", del(0, 0));
}

/* ------------------------------------------------------------ COMMDLG */

static int boxes;

/* closes the message box a dialog function puts up */
void CALLBACK __export box_timer(HWND w, UINT m, UINT id, DWORD t)
{
    HWND b = FindWindow("#32770", 0);
    static char s[80];
    (void)w; (void)m; (void)id; (void)t;
    if (!b)
        return;
    GetWindowText(b, s, sizeof s);
    wsprintf(line, "INFO box [%s]", (LPSTR)s);
    note();
    boxes++;
    PostMessage(b, WM_COMMAND, GetDlgItem(b, IDCANCEL) ? IDCANCEL : IDOK, 0);
}

static void print_dlg(void)
{
    static const DWORD flags[] = { 0, PD_RETURNDEFAULT, PD_RETURNDC, PD_PRINTSETUP, PD_NOWARNING };
    PRINTDLG p;
    int i;
    BOOL r;
    UINT t = SetTimer(0, 0, 300, (TIMERPROC)box_timer);
    for (i = 0; i < sizeof flags / sizeof flags[0]; i++) {
        memset(&p, 0, sizeof p);
        p.lStructSize = sizeof p;
        p.Flags = flags[i];
        p.hDC = 0x1234;
        boxes = 0;
        r = PrintDlg(&p);
        wsprintf(line, "N16 PrintDlg flags %lx: %d ext %lx box %d mode %x names %x dc %x", flags[i], r,
                 CommDlgExtendedError(), boxes != 0, p.hDevMode, p.hDevNames, p.hDC);
        note();
    }
    boxes = 0;
    r = PrintDlg(0);
    wsprintf(line, "N16 PrintDlg of nothing: %d ext %lx box %d", r, CommDlgExtendedError(), boxes != 0);
    note();
    p.lStructSize = 4;
    r = PrintDlg(&p);
    wsprintf(line, "N16 PrintDlg of size 4: %d ext %lx box %d", r, CommDlgExtendedError(), boxes != 0);
    note();
    KillTimer(0, t);
}

/* ---------------------------------------------------- the ports of USER */

static void ports(void)
{
    static const char *const names[] = { "COM1", "COM1:", "LPT1", "LPT1:", "COM2", "COM3", "COM4", "COM9", "LPT2", "LPT3", "LPT9",
                                         "NOSUCH", "" };
    static char b[16], ini[80];
    COMSTAT st;
    DCB d;
    int i, h;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        const char *tag = lstrlen(names[i]) > 3 && (names[i][3] == '1' || names[i][3] == '2') && names[i][0] != 'N' &&
                          lstrcmp(names[i], "LPT2") ? "INFO" : "N16";
        h = OpenComm(names[i], 256, 256);
        wsprintf(line, "%s OpenComm [%s]: %d", (LPSTR)tag, (LPSTR)names[i], h);
        note();
        if (h >= 0) {
            wsprintf(line, "INFO GetCommState %d", GetCommState(h, &d));
            note();
            wsprintf(line, "INFO CloseComm %d", CloseComm(h));
            note();
        }
    }
    for (i = -1; i <= 6; i += 7) {
#define C(name, call) \
        do { \
            long r = (long)(call); \
            wsprintf(line, "N16 port %d " name ": %ld", i, r); \
            note(); \
        } while (0)
        C("CloseComm", CloseComm(i));
        C("ReadComm", ReadComm(i, b, 4));
        C("WriteComm", WriteComm(i, b, 4));
        C("GetCommError", GetCommError(i, &st));
        C("GetCommState", GetCommState(i, &d));
        memset(&d, 0, sizeof d);
        d.Id = (BYTE)i;
        C("SetCommState", SetCommState(&d));
        C("FlushComm", FlushComm(i, 0));
        C("SetCommEventMask", SetCommEventMask(i, 0) != 0);
        C("GetCommEventMask", GetCommEventMask(i, 0));
        C("EscapeCommFunction SETDTR", EscapeCommFunction(i, SETDTR));
        C("TransmitCommChar", TransmitCommChar(i, 'x'));
        C("SetCommBreak", SetCommBreak(i));
        C("ClearCommBreak", ClearCommBreak(i));
        C("UngetCommChar", UngetCommChar(i, 'x'));
        C("EnableCommNotification", EnableCommNotification(i, 0, -1, -1));
        C("EscapeCommFunction GETMAXCOM", EscapeCommFunction(i, GETMAXCOM));
        C("EscapeCommFunction GETMAXLPT", EscapeCommFunction(i, GETMAXLPT));
    }
    num("BuildCommDCB", BuildCommDCB("COM3:9600,n,8,1", &d));
    wsprintf(line, "N16 BuildCommDCB gave: id %d rate %u size %d parity %d stop %d", d.Id, d.BaudRate, d.ByteSize, d.Parity,
             d.StopBits);
    note();
    num("BuildCommDCB of nonsense", BuildCommDCB("nonsense", &d));
    GetProfileString("windows", "device", "none", ini, sizeof ini);
    wsprintf(line, "N16 WIN.INI device: %s", (LPSTR)ini);
    note();
    num("_lopen LPT3", _lopen("LPT3", READ_WRITE) == HFILE_ERROR ? -1 : 0);
    num("_lopen COM3", _lopen("COM3", READ_WRITE) == HFILE_ERROR ? -1 : 0);
}

/* the BIOS, which 16-bit code can ask too: status of LPT and COM ports */
static void bios(void)
{
    WORD i, r;
    for (i = 0; i < 3; i++) {
        WORD p = i;
        _asm {
            mov dx, p
            mov ax, 0200h
            int 17h
            mov r, ax
        }
        wsprintf(line, "INFO INT 17h status of LPT%d: %x", i + 1, r);
        note();
    }
    for (i = 0; i < 4; i++) {
        WORD p = i;
        _asm {
            mov dx, p
            mov ax, 0300h
            int 14h
            mov r, ax
        }
        wsprintf(line, "INFO INT 14h status of COM%d: %x", i + 1, r);
        note();
    }
}

static void library(const char *name)
{
    HINSTANCE h = LoadLibrary(name);
    wsprintf(line, "INFO LoadLibrary %s: %s %d", (LPSTR)name, (LPSTR)(h > HINSTANCE_ERROR ? "there" : "error"),
             h > HINSTANCE_ERROR ? 0 : (int)h);
    note();
    if (h > HINSTANCE_ERROR)
        FreeLibrary(h);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HDC d;
    (void)inst; (void)prev; (void)show;
    check = _fstrstr(cmd, "/C") != NULL;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    dcs();
    d = GetDC(0);
    doc_on(d, "screen");
    ReleaseDC(0, d);
    doc_on(0, "no");
    spooler();
    ports();
    print_dlg();
    bios();
    library("TAPI.DLL");
    library("HPPCL.DRV");
    if (check) {
        if (at != sizeof refs / sizeof refs[0])
            bad++;
        wsprintf(line, "NODEV16: %d known differences", known);
        put(line);
        put(bad ? "NODEV16: FAIL" : "NODEV16: PASS");
    }
    put("NODEV16: ALLDONE");
    return check && bad;
}
