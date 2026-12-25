/* APIPROBE, groups printer, spool and modem: what a program is told that
 * looks for a printer or a modem on a machine that has neither
 * (docs/cleanroom/no-printer.md). The calls run on threads of their own:
 * one that faults or does not come back costs only its line. A watcher
 * answers the message boxes with No or Cancel and says what they were.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commdlg.h>
#include <winspool.h>
#include <setupapi.h>
#include "probe.h"

DWORD __cdecl call_zero(FARPROC fn, int *popped);

static volatile LONG guarded;           /* the thread whose fault is only a result */
static volatile DWORD fault;

/* in the exception filter: ends a guarded thread, returns for others */
void nodev_fault(EXCEPTION_POINTERS *e)
{
    if ((DWORD)guarded != GetCurrentThreadId())
        return;
    fault = e->ExceptionRecord->ExceptionCode;
    ExitThread(0);
}

/* ------------------------------------------------- the boxes on the way */

static volatile LONG boxes, watching;
static char box[160];

static BOOL CALLBACK child(HWND w, LPARAM lp)
{
    char c[16];
    GetClassNameA(w, c, sizeof c);
    if (!lstrcmpiA(c, "Button"))
        ++*(int *)lp;
    return TRUE;
}

static BOOL CALLBACK top(HWND w, LPARAM lp)
{
    char c[16], t[80];
    DWORD pid;
    (void)lp;
    GetWindowThreadProcessId(w, &pid);
    GetClassNameA(w, c, sizeof c);
    if (pid != GetCurrentProcessId() || lstrcmpA(c, "#32770") || !IsWindowVisible(w))
        return TRUE;
    int n = 0;
    EnumChildWindows(w, child, (LPARAM)&n);
    GetWindowTextA(w, t, sizeof t);
    BOOL no = GetDlgItem(w, IDNO) != 0;
    if (!boxes)
        wsprintfA(box, "%d buttons%s", n, no ? " yes/no" : "");
    boxes++;
    say("INFO box title: %s", t);
    /* the words are the system's own: for a reader, not for the check */
    for (HWND k = GetWindow(w, GW_CHILD); k; k = GetWindow(k, GW_HWNDNEXT)) {
        char s[400];
        if (GetWindowTextA(k, s, sizeof s))
            say("INFO box: %d %s", GetDlgCtrlID(k), s);
    }
    PostMessageA(w, WM_COMMAND, (WPARAM)(no ? IDNO : IDCANCEL), 0);
    if (!no)
        PostMessageA(w, WM_COMMAND, IDOK, 0);
    Sleep(300);
    return TRUE;
}

static DWORD WINAPI watcher(LPVOID x)
{
    (void)x;
    while (watching) {
        EnumWindows(top, 0);
        Sleep(50);
    }
    return 0;
}

/* ------------------------------------------------------- one call's thread */

struct call { void (*fn)(void *); void *arg; };

static DWORD WINAPI runner(LPVOID p)
{
    struct call *c = p;
    guarded = (LONG)GetCurrentThreadId();
    c->fn(c->arg);
    guarded = 0;
    return 0;
}

/* fn on its own thread; 0: it faulted or hung, which what's line tells */
static int run(const char *what, void (*fn)(void *), void *arg)
{
    static struct call c;
    DWORD id;
    c.fn = fn;
    c.arg = arg;
    fault = 0;
    boxes = 0;
    HANDLE t = CreateThread(0, 0, runner, &c, 0, &id);
    DWORD w = WaitForSingleObject(t, 40000);
    if (w == WAIT_TIMEOUT)
        TerminateThread(t, 0);
    CloseHandle(t);
    guarded = 0;
    if (w == WAIT_TIMEOUT)
        say("API %s: does not return", what);
    else if (fault)
        say("API %s: faults %lx", what, fault);
    if (boxes)
        say("API %s box: %s", what, box);
    return w != WAIT_TIMEOUT && !fault;
}

static void watch(int on)
{
    static HANDLE t;
    DWORD id;
    watching = on;
    if (on) {
        t = CreateThread(0, 0, watcher, 0, 0, &id);
    } else {
        WaitForSingleObject(t, 5000);
        CloseHandle(t);
    }
}

/* ------------------------------------------- every export with only zeros */

static const char *const spool[] = {
    "AbortPrinter", "AddFormA", "AddFormW", "AddJobA", "AddJobW", "AddMonitorA", "AddMonitorW",
    "AddPortA", "AddPortW", "AddPrintProcessorA", "AddPrintProcessorW", "AddPrintProvidorA",
    "AddPrintProvidorW", "AddPrinterA", "AddPrinterConnectionA", "AddPrinterConnectionW",
    "AddPrinterDriverA", "AddPrinterDriverW", "AddPrinterW", "AdvancedDocumentPropertiesA",
    "AdvancedDocumentPropertiesW", "ClosePrinter", "ConfigurePortA", "ConfigurePortW",
    "ConnectToPrinterDlg", "CreatePrinterIC", "DeleteFormA", "DeleteFormW", "DeleteMonitorA",
    "DeleteMonitorW", "DeletePortA", "DeletePortW", "DeletePrintProcessorA",
    "DeletePrintProcessorW", "DeletePrintProvidorA", "DeletePrintProvidorW", "DeletePrinter",
    "DeletePrinterConnectionA", "DeletePrinterConnectionW", "DeletePrinterDriverA",
    "DeletePrinterDriverW", "DeletePrinterIC", "DeviceCapabilitiesA", "DeviceCapabilitiesW",
    "DocumentPropertiesA", "DocumentPropertiesW", "EndDocPrinter", "EndPagePrinter", "EnumFormsA",
    "EnumFormsW", "EnumJobsA", "EnumJobsW", "EnumMonitorsA", "EnumMonitorsW", "EnumPortsA",
    "EnumPortsW", "EnumPrintProcessorDatatypesW",
    "EnumPrintProcessorsA", "EnumPrintProcessorsW", "EnumPrinterDriversA", "EnumPrinterDriversW",
    "EnumPrintersA", "EnumPrintersW", "FindClosePrinterChangeNotification",
    "FindFirstPrinterChangeNotification", "FindNextPrinterChangeNotification",
    "FreePrinterNotifyInfo", "GetFormA", "GetFormW", "GetJobA", "GetJobW",
    "GetPrintProcessorDirectoryA", "GetPrintProcessorDirectoryW", "GetPrinterA",
    "GetPrinterDataA", "GetPrinterDataW", "GetPrinterDriverA", "GetPrinterDriverDirectoryA",
    "GetPrinterDriverDirectoryW", "GetPrinterDriverW", "GetPrinterW", "OpenPrinterA",
    "OpenPrinterW", "PlayGdiScriptOnPrinterIC", "PrinterMessageBoxA", "PrinterMessageBoxW",
    "PrinterProperties", "ReadPrinter", "ResetPrinterA", "ResetPrinterW", "ScheduleJob",
    "SetFormA", "SetFormW", "SetJobA", "SetJobW", "SetPrinterA", "SetPrinterDataA",
    "SetPrinterDataW", "SetPrinterW", "StartDocPrinterA", "StartDocPrinterW", "StartPagePrinter",
    "WaitForPrinterChange", "WritePrinter",
};

struct zero { FARPROC p; DWORD r; int pop; const char *e; };
static void zero_run(void *a)
{
    struct zero *z = a;
    CLR;
    z->r = call_zero(z->p, &z->pop);
    z->e = err();
}

static void zeros(const char *group, HMODULE m, const char *const *t, int n)
{
    for (int i = 0; i < n; i++) {
        static struct zero z;
        char what[80];
        wsprintfA(what, "%s zeros %s", group, t[i]);
        if (!(z.p = GetProcAddress(m, t[i])))
            say("API %s: not exported", what);
        else if (run(what, zero_run, &z))
            say("API %s: %ld %s args %d", what, z.r, z.e, z.pop);
    }
}

/* ------------------------------------------------ the spooler's own calls */

static HMODULE sp;
#define S(ret, name, ...) ret (WINAPI *p##name)(__VA_ARGS__) = (void *)GetProcAddress(sp, #name)

static void enum_printers(void *x)
{
    static const DWORD flags[] = { 0, PRINTER_ENUM_DEFAULT | PRINTER_ENUM_LOCAL, PRINTER_ENUM_DEFAULT, PRINTER_ENUM_LOCAL, PRINTER_ENUM_CONNECTIONS, PRINTER_ENUM_NAME,
                                   PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, PRINTER_ENUM_REMOTE, PRINTER_ENUM_NETWORK };
    static const DWORD levels[] = { 1, 2, 4, 5, 3, 0, 9 };
    static BYTE b[4096];
    S(BOOL, EnumPrintersA, DWORD, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    (void)x;
    for (int f = 0; f < 9; f++)
        for (int l = 0; l < 7; l++) {
            DWORD need = 77, got = 77;
            CLR;
            BOOL r = pEnumPrintersA(flags[f], 0, levels[l], b, sizeof b, &need, &got);
            const char *e = err();
            say("API printer EnumPrinters flags %lx level %lu: %d %s need %ld got %ld", flags[f], levels[l], r, e, need, got);
            PRINTER_INFO_1A *p = (void *)b;
            if (r && got && levels[l] == 1)
                say("API printer EnumPrinters flags %lx entry: %lx [%s] [%s] [%s]", flags[f], p->Flags, p->pDescription, p->pName,
                    p->pComment);
        }
    DWORD need = 77, got = 77;
    CLR;
    BOOL r = pEnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, 0, 0, &need, &got);
    const char *e = err();
    say("API printer EnumPrinters no room: %d %s need %ld got %ld", r, e, need, got);
}

static void open_printer(void *x)
{
    static char *const names[] = { 0, "", "HP LaserJet", "LPT1:", "LPT1", "\\\\server\\printer", ",XcvMonitor Local Port", "FILE:" };
    S(BOOL, OpenPrinterA, LPSTR, LPHANDLE, LPVOID);
    S(BOOL, ClosePrinter, HANDLE);
    (void)x;
    for (int i = 0; i < 8; i++) {
        HANDLE h = (HANDLE)77;
        CLR;
        BOOL r = pOpenPrinterA(names[i], &h, 0);
        const char *e = err();
        say("API printer OpenPrinter %s: %d %s handle %s", names[i] ? names[i] : "NULL", r, e,
            h == (HANDLE)77 ? "kept" : h ? "given" : "0");
        if (r) {
            CLR;
            r = pClosePrinter(h);
            e = err();
            say("API printer ClosePrinter %s: %d %s", names[i] ? names[i] : "NULL", r, e);
        }
    }
}

/* the lists that do not depend on a printer: ports, monitors, drivers */
static void lists(void *x)
{
    static const char *const fn[] = { "EnumPortsA", "EnumMonitorsA" };
    static BYTE b[4096];
    (void)x;
    for (int i = 0; i < 2; i++)
        for (DWORD l = 1; l <= 2; l++) {
            BOOL (WINAPI *p)(LPSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD) = (void *)GetProcAddress(sp, fn[i]);
            DWORD need = 77, got = 77;
            CLR;
            BOOL r = p(0, l, b, sizeof b, &need, &got);
            const char *e = err();
            say("API printer %s level %lu: %d %s", fn[i], l, r, e);
            say("%s printer %s level %lu: got %ld", i ? "API" : "INFO", fn[i], l, got);
            DWORD size = i ? (l == 1 ? sizeof(MONITOR_INFO_1A) : sizeof(MONITOR_INFO_2A))
                           : (l == 1 ? sizeof(PORT_INFO_1A) : sizeof(PORT_INFO_2A));
            for (DWORD k = 0; r && k < got && k < 16; k++) {
                char **s = (char **)(b + k * size);
                const char *tag = i || !k ? "API" : "INFO";     /* the ports are the machine's */
                say("%s printer %s level %lu entry %lu: %s | %s", tag, fn[i], l, k, s[0] ? s[0] : "NULL",
                    l == 2 ? s[1] ? s[1] : "NULL" : "");
                if (!i && l == 2)
                    say("%s printer EnumPortsA entry %lu: %s type %lx %lx", tag, k, s[2] ? s[2] : "NULL", (DWORD)s[3], (DWORD)s[4]);
            }
            need = got = 77;
            CLR;
            r = p(0, l, 0, 0, &need, &got);
            e = err();
            say("API printer %s level %lu no room: %d %s need %s got %ld", fn[i], l, r, e, need == 77 ? "kept" : need ? "some" : "0", got);
        }
    S(BOOL, EnumPrinterDriversA, LPSTR, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    for (DWORD l = 1; l <= 3; l++) {
        DWORD need = 77, got = 77;
        CLR;
        BOOL r = pEnumPrinterDriversA(0, 0, l, b, sizeof b, &need, &got);
        const char *e = err();
        say("API printer EnumPrinterDrivers level %lu: %d %s need %ld got %ld", l, r, e, need, got);
    }
    S(BOOL, EnumPrintProcessorsA, LPSTR, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    DWORD need = 77, got = 77;
    CLR;
    BOOL r = pEnumPrintProcessorsA(0, 0, 1, b, sizeof b, &need, &got);
    const char *e = err();
    say("API printer EnumPrintProcessors: %d %s got %ld [%s]", r, e, got, r && got ? *(char **)b : "");
    S(BOOL, EnumPrintProcessorDatatypesA, LPSTR, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    need = got = 77;
    CLR;
    r = pEnumPrintProcessorDatatypesA(0, "WinPrint", 1, b, sizeof b, &need, &got);
    e = err();
    say("API printer EnumPrintProcessorDatatypes: %d %s got %ld", r, e, got);
    for (DWORD k = 0; r && k < got && k < 8; k++)
        say("API printer EnumPrintProcessorDatatypes %lu: %s", k, ((char **)b)[k]);
    S(BOOL, GetPrinterDriverDirectoryA, LPSTR, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD);
    S(BOOL, GetPrintProcessorDirectoryA, LPSTR, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD);
    b[0] = 0;
    need = 77;
    CLR;
    r = pGetPrinterDriverDirectoryA(0, 0, 1, b, sizeof b, &need);
    e = err();
    say("API printer GetPrinterDriverDirectory: %d %s need %ld [%s]", r, e, need, b);
    b[0] = 0;
    need = 77;
    CLR;
    r = pGetPrintProcessorDirectoryA(0, 0, 1, b, sizeof b, &need);
    e = err();
    say("API printer GetPrintProcessorDirectory: %d %s need %ld [%s]", r, e, need, b);
}

static void by_name(void *x)
{
    static char *const names[] = { "", "HP LaserJet" };
    static BYTE b[2048];
    S(LONG, DocumentPropertiesA, HWND, HANDLE, LPSTR, PDEVMODEA, PDEVMODEA, DWORD);
    S(LONG, AdvancedDocumentPropertiesA, HWND, HANDLE, LPSTR, PDEVMODEA, PDEVMODEA);
    S(int, DeviceCapabilitiesA, LPCSTR, LPCSTR, WORD, LPSTR, const DEVMODEA *);
    S(BOOL, AddPrinterConnectionA, LPSTR);
    S(BOOL, DeletePrinterConnectionA, LPSTR);
    (void)x;
    for (int i = 0; i < 2; i++) {
        static const DWORD mode[] = { 0, DM_OUT_BUFFER, DM_IN_PROMPT | DM_OUT_BUFFER };
        const char *e;
        LONG r;
        for (int k = 0; k < 3; k++) {
            CLR;
            r = pDocumentPropertiesA(0, 0, names[i], (PDEVMODEA)b, 0, mode[k]);
            e = err();
            say("API printer DocumentProperties [%s] mode %lu: %ld %s", names[i], mode[k], r, e);
        }
        CLR;
        r = pAdvancedDocumentPropertiesA(0, 0, names[i], (PDEVMODEA)b, 0);
        e = err();
        say("API printer AdvancedDocumentProperties [%s]: %ld %s", names[i], r, e);
        for (WORD c = DC_FIELDS; c <= DC_COPIES; c++) {
            CLR;
            r = pDeviceCapabilitiesA(names[i], "LPT1:", c, 0, 0);
            e = err();
            say("API printer DeviceCapabilities [%s] %u: %ld %s", names[i], c, r, e);
        }
    }
    CLR;
    BOOL r = pAddPrinterConnectionA("\\\\server\\printer");
    const char *e = err();
    say("API printer AddPrinterConnection: %d %s", r, e);
    CLR;
    r = pDeletePrinterConnectionA("\\\\server\\printer");
    e = err();
    say("API printer DeletePrinterConnection: %d %s", r, e);
}

/* the calls that want a handle, with one that is none */
static void by_handle(void *x)
{
    HANDLE h = (HANDLE)x;
    static BYTE b[1024];
    DWORD need, got;
    const char *e;
    LONG r;
#define H(name, call) \
    do { \
        need = got = 77; \
        CLR; \
        r = (LONG)(call); \
        e = err(); \
        say("API printer bad handle %lx " name ": %ld %s", (DWORD)h, r, e); \
    } while (0)
    S(BOOL, ClosePrinter, HANDLE);
    S(BOOL, GetPrinterA, HANDLE, DWORD, LPBYTE, DWORD, LPDWORD);
    S(BOOL, SetPrinterA, HANDLE, DWORD, LPBYTE, DWORD);
    S(BOOL, GetPrinterDriverA, HANDLE, LPSTR, DWORD, LPBYTE, DWORD, LPDWORD);
    S(DWORD, GetPrinterDataA, HANDLE, LPSTR, LPDWORD, LPBYTE, DWORD, LPDWORD);
    S(BOOL, EnumJobsA, HANDLE, DWORD, DWORD, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    S(BOOL, EnumFormsA, HANDLE, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    S(DWORD, StartDocPrinterA, HANDLE, DWORD, LPBYTE);
    S(BOOL, StartPagePrinter, HANDLE);
    S(BOOL, WritePrinter, HANDLE, LPVOID, DWORD, LPDWORD);
    S(BOOL, ReadPrinter, HANDLE, LPVOID, DWORD, LPDWORD);
    S(BOOL, EndPagePrinter, HANDLE);
    S(BOOL, EndDocPrinter, HANDLE);
    S(BOOL, AbortPrinter, HANDLE);
    S(BOOL, DeletePrinter, HANDLE);
    S(BOOL, PrinterProperties, HWND, HANDLE);
    S(BOOL, ResetPrinterA, HANDLE, LPVOID);
    DOC_INFO_1A di = { "doc", 0, 0 };
    H("GetPrinter", pGetPrinterA(h, 2, b, sizeof b, &need));
    H("SetPrinter", pSetPrinterA(h, 0, 0, PRINTER_CONTROL_PAUSE));
    H("GetPrinterDriver", pGetPrinterDriverA(h, 0, 1, b, sizeof b, &need));
    H("GetPrinterData", pGetPrinterDataA(h, "x", 0, b, sizeof b, &need));
    H("EnumJobs", pEnumJobsA(h, 0, 10, 1, b, sizeof b, &need, &got));
    H("EnumForms", pEnumFormsA(h, 1, b, sizeof b, &need, &got));
    H("StartDocPrinter", pStartDocPrinterA(h, 1, (LPBYTE)&di));
    H("StartPagePrinter", pStartPagePrinter(h));
    H("WritePrinter", pWritePrinter(h, b, 4, &need));
    H("ReadPrinter", pReadPrinter(h, b, 4, &need));
    H("EndPagePrinter", pEndPagePrinter(h));
    H("EndDocPrinter", pEndDocPrinter(h));
    H("AbortPrinter", pAbortPrinter(h));
    H("DeletePrinter", pDeletePrinter(h));
    H("PrinterProperties", pPrinterProperties(0, h));
    H("ResetPrinter", pResetPrinterA(h, 0));
    H("ClosePrinter", pClosePrinter(h));
#undef H
}

/* ------------------------------------------------------ the common dialogs */

static HMODULE cd;
static void print_dlg(void *x)
{
    DWORD flags = (DWORD)x;
    BOOL (WINAPI *p)(LPPRINTDLGA) = (void *)GetProcAddress(cd, "PrintDlgA");
    DWORD (WINAPI *ce)(void) = (void *)GetProcAddress(cd, "CommDlgExtendedError");
    PRINTDLGA d;
    memset(&d, 0, sizeof d);
    d.lStructSize = sizeof d;
    d.Flags = flags;
    d.nCopies = 3;
    d.hDC = (HDC)77;
    CLR;
    BOOL r = p(&d);
    const char *e = err();
    say("API printer PrintDlg flags %lx: %d ext %lx %s mode %lx names %lx dc %lx copies %u flags %lx", flags, r, ce(), e,
        (DWORD)d.hDevMode, (DWORD)d.hDevNames, (DWORD)d.hDC, d.nCopies, d.Flags);
}

static void print_bad(void *x)
{
    BOOL (WINAPI *p)(LPPRINTDLGA) = (void *)GetProcAddress(cd, (char *)x);
    DWORD (WINAPI *ce)(void) = (void *)GetProcAddress(cd, "CommDlgExtendedError");
    static BYTE d[200];
    CLR;
    BOOL r = p(0);
    const char *e = err();
    say("API printer %s of nothing: %d ext %lx %s", (char *)x, r, ce(), e);
    CLR;
    r = p((LPPRINTDLGA)d);
    e = err();
    say("API printer %s of size 0: %d ext %lx %s", (char *)x, r, ce(), e);
    if (lstrcmpA(x, "PrintDlgA"))
        return;
    PRINTDLGA q;
    memset(&q, 0, sizeof q);
    q.lStructSize = sizeof q;
    q.Flags = PD_RETURNDEFAULT;
    q.hDevMode = GlobalAlloc(GHND, 200);
    CLR;
    r = p(&q);
    e = err();
    say("API printer PrintDlgA default with a mode: %d ext %lx %s mode %s", r, ce(), e, q.hDevMode ? "kept" : "0");
}

static void print_mode(void *x)
{
    BOOL (WINAPI *p)(LPPRINTDLGA) = (void *)GetProcAddress(cd, "PrintDlgA");
    DWORD (WINAPI *ce)(void) = (void *)GetProcAddress(cd, "CommDlgExtendedError");
    PRINTDLGA d;
    (void)x;
    memset(&d, 0, sizeof d);
    d.lStructSize = sizeof d;
    d.Flags = PD_NOWARNING;
    d.hDevMode = GlobalAlloc(GHND, 200);
    d.hDevNames = GlobalAlloc(GHND, 200);
    BOOL r = p(&d);
    say("API printer PrintDlg with a mode: %d ext %lx mode %s names %s", r, ce(), d.hDevMode ? "kept" : "0", d.hDevNames ? "kept" : "0");
}

static void page_dlg(void *x)
{
    DWORD flags = (DWORD)x;
    BOOL (WINAPI *p)(LPPAGESETUPDLGA) = (void *)GetProcAddress(cd, "PageSetupDlgA");
    DWORD (WINAPI *ce)(void) = (void *)GetProcAddress(cd, "CommDlgExtendedError");
    PAGESETUPDLGA d;
    memset(&d, 0, sizeof d);
    d.lStructSize = sizeof d;
    d.Flags = flags;
    CLR;
    BOOL r = p(&d);
    const char *e = err();
    say("API printer PageSetupDlg flags %lx: %d ext %lx %s mode %lx names %lx size %ld %ld flags %lx", flags, r, ce(), e,
        (DWORD)d.hDevMode, (DWORD)d.hDevNames, d.ptPaperSize.x, d.ptPaperSize.y, d.Flags);
}

static void wide_dlg(void *x)
{
    BOOL (WINAPI *p)(LPVOID) = (void *)GetProcAddress(cd, (char *)x);
    DWORD (WINAPI *ce)(void) = (void *)GetProcAddress(cd, "CommDlgExtendedError");
    static DWORD d[60];
    d[0] = x && *((char *)x + 1) == 'r' ? sizeof(PRINTDLGA) : sizeof(PAGESETUPDLGA);
    CLR;
    BOOL r = p(d);
    const char *e = err();
    say("API printer %s: %d ext %lx %s", (char *)x, r, ce(), e);
}

/* ----------------------------------------------------- device contexts, INI */

static void dcs(void *x)
{
    static const char *const t[][3] = {
        { "WINSPOOL", "HP LaserJet", 0 }, { "WINSPOOL", "", "LPT1:" }, { "WINSPOOL", 0, 0 }, { 0, "HP LaserJet", 0 },
        { "HPPCL5MS", "HP LaserJet", "LPT1:" }, { "PSCRIPT", "x", "FILE:" }, { 0, 0, 0 }, { "", "", "" }, { 0, "DISPLAY", 0 },
        { "DISPLAY", "HP LaserJet", "LPT1:" }, { "display", 0, 0 }, { "NOSUCH.DRV", 0, 0 }, { "C:\\NOSUCH.DRV", "x", "y" },
        { 0, "\\\\.\\DISPLAY1", 0 }, { "\\\\.\\DISPLAY1", 0, 0 },
        { "\\\\.\\Display1", 0, 0 }, { "DISPLAY.DRV", 0, 0 }, { "DISPLAY ", 0, 0 }, { "WINSPOOL.DRV", "x", 0 }, { "winspool", "x", 0 },
    };
    (void)x;
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        for (int ic = 0; ic < 2; ic++) {
            CLR;
            HDC d = (ic ? CreateICA : CreateDCA)(t[i][0], t[i][1], t[i][2], 0);
            const char *e = err();
            say("API printer Create%s %s,%s,%s: %s %s technology %d", ic ? "IC" : "DC", t[i][0] ? t[i][0] : "NULL",
                t[i][1] ? t[i][1] : "NULL", t[i][2] ? t[i][2] : "NULL", d ? "given" : "0", e,
                d ? GetDeviceCaps(d, TECHNOLOGY) : -1);
            if (d)
                DeleteDC(d);
        }
}

/* not asked for: "\\\\.\\DISPLAY2" and "SYSTEM", from which CreateDC does not return on SE */

/* printing on a DC that is none for it */
static BOOL CALLBACK abort_proc(HDC d, int e)
{
    (void)d, (void)e;
    return TRUE;
}
static void doc_on(HDC d, const char *n)
{
    DOCINFOA di = { sizeof di, "doc", 0, 0, 0 };
    static BYTE b[64];
    const char *e;
    LONG r;
#define D(name, call) \
    do { \
        CLR; \
        r = (LONG)(call); \
        e = err(); \
        say("API printer %s dc " name ": %ld %s", n, r, e); \
    } while (0)
    D("SetAbortProc", SetAbortProc(d, abort_proc));
    D("StartDoc", StartDocA(d, &di));
    D("StartPage", StartPage(d));
    D("EndPage", EndPage(d));
    D("EndDoc", EndDoc(d));
    D("AbortDoc", AbortDoc(d));
    D("ResetDC", ResetDCA(d, (DEVMODEA *)0) != 0);
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    HDC same = ResetDCA(d, &dm);
    say("API printer %s dc ResetDC with a mode: %s", n, !same ? "0" : same == d ? "itself" : "another value");
    static const int codes[] = { NEWFRAME, ABORTDOC, NEXTBAND, FLUSHOUTPUT, STARTDOC, ENDDOC, GETPHYSPAGESIZE,
                                 GETPRINTINGOFFSET, GETSCALINGFACTOR, PASSTHROUGH, GETTECHNOLOGY, SETCOPYCOUNT, 4, 5, 7, 9,
                                 15, 16, 18, 21, 25, 30, 38, 4096, 4097, 5000 };
    for (unsigned i = 0; i < sizeof codes / sizeof codes[0]; i++) {
        CLR;
        r = Escape(d, QUERYESCSUPPORT, sizeof(int), (LPCSTR)&codes[i], 0);
        e = err();
        say("API printer %s dc escape %d supported: %ld %s", n, codes[i], r, e);
        CLR;
        r = Escape(d, codes[i], 0, 0, b);
        e = err();
        say("API printer %s dc escape %d: %ld %s", n, codes[i], r, e);
        CLR;
        r = ExtEscape(d, codes[i], 0, 0, sizeof b, (LPSTR)b);
        e = err();
        say("API printer %s dc ExtEscape %d: %ld %s", n, codes[i], r, e);
    }
#undef D
}
static void docs(void *x)
{
    HDC s = CreateDCA("DISPLAY", 0, 0, 0), m = CreateCompatibleDC(s);
    (void)x;
    doc_on(s, "screen");
    doc_on(m, "memory");
    doc_on(0, "no");
    DeleteDC(m);
    DeleteDC(s);
}

static void ini(void *x)
{
    static const char *const t[][2] = { { "windows", "device" }, { "devices", 0 }, { "PrinterPorts", 0 }, { "ports", 0 },
                                        { "devices", "HP LaserJet" } };
    char b[400];
    (void)x;
    for (int i = 0; i < 5; i++) {
        DWORD n = GetProfileStringA(t[i][0], t[i][1], "none", b, sizeof b);
        for (DWORD k = 0; k < n; k++)
            if (!b[k])
                b[k] = '|';
        say("%s printer WIN.INI %s %s: %lu [%s]", lstrcmpA(t[i][0], "ports") ? "API" : "INFO", t[i][0], t[i][1] ? t[i][1] : "all", n, b);
    }
    static const char *const keys[] = {
        "System\\CurrentControlSet\\Control\\Print", "System\\CurrentControlSet\\Control\\Print\\Printers",
        "System\\CurrentControlSet\\Control\\Print\\Monitors",
        "System\\CurrentControlSet\\Services\\Class\\Modem", "System\\CurrentControlSet\\Services\\Class\\Printer",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Telephony", "Hardware\\DeviceMap\\SerialComm",
        "System\\CurrentControlSet\\Services\\RemoteAccess" };
    for (int i = 0; i < 8; i++) {
        HKEY k;
        DWORD sub = 0;
        LONG r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_READ, &k);
        if (!r) {
            RegQueryInfoKeyA(k, 0, 0, 0, &sub, 0, 0, 0, 0, 0, 0, 0);
            RegCloseKey(k);
        }
        say("API printer registry %s: %ld subkeys %lu", keys[i], r, sub);
    }
}

/* -------------------------------------------------------------- the ports */

static void ports(void *x)
{
    static const char *const t[] = { "LPT1", "LPT1:", "\\\\.\\LPT1", "PRN", "LPT2", "LPT3", "LPT4", "LPT9", "\\\\.\\LPT2",
                                     "COM1", "COM1:", "\\\\.\\COM1", "AUX", "COM2", "COM3", "COM4", "COM5", "COM9", "\\\\.\\COM3",
                                     "\\\\.\\MODEM0" };
    (void)x;
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        /* does a PC of the tests have it, maybe? Then only for a reader */
        const char *n = t[i][0] == '\\' ? t[i] + 4 : t[i];
        const char *tag = !lstrcmpA(n, "PRN") || !lstrcmpA(n, "AUX") || n[3] == '1' || !lstrcmpA(n, "COM2") ? "INFO" : "API";
        CLR;
        HANDLE h = CreateFileA(t[i], GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
        const char *e = err();
        if (h == INVALID_HANDLE_VALUE) {
            say("%s modem open %s: fails %s", tag, t[i], e);
        } else {
            DCB d;
            DWORD st = 0;
            CLR;
            BOOL c = GetCommState(h, &d);
            const char *e2 = err();
            CLR;
            BOOL m = GetCommModemStatus(h, &st);
            const char *e3 = err();
            say("%s modem open %s: opens %s type %lu GetCommState %d %s GetCommModemStatus %d %s", tag, t[i], e, GetFileType(h), c, e2, m, e3);
            CloseHandle(h);
        }
        CLR;
        DWORD a = GetFileAttributesA(t[i]);
        e = err();
        say("%s modem attributes %s: %lx %s", tag, t[i], a, e);
        char to[80] = "";
        CLR;
        DWORD q = QueryDosDeviceA(t[i], to, sizeof to);
        e = err();
        say("%s modem QueryDosDevice %s: %lu %s [%s]", tag, t[i], q, e, to);
    }
    static const char *const cfg[] = { "COM1", "COM3", "LPT1", "Standard Modem" };
    for (int i = 0; i < 4; i++) {
        static BYTE cc[1024];
        DWORD n = sizeof cc;
        CLR;
        BOOL r = GetDefaultCommConfigA(cfg[i], (LPCOMMCONFIG)cc, &n);
        const char *e = err();
        say("%s modem GetDefaultCommConfig %s: %d %s", i ? "API" : "INFO", cfg[i], r, e);
    }
}

static void comm_dlg(void *x)
{
    static BYTE cc[1024];
    CLR;
    BOOL r = CommConfigDialogA(x, 0, (LPCOMMCONFIG)cc);
    const char *e = err();
    say("API modem CommConfigDialog %s: %d %s", (char *)x, r, e);
}

/* ------------------------------------------------- the devices, by class */

static void setup(void *x)
{
    static const GUID modem = { 0x4d36e96d, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const GUID printer = { 0x4d36e979, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    HMODULE m = LoadLibraryA("SETUPAPI.DLL");
    HDEVINFO (WINAPI *get)(const GUID *, PCSTR, HWND, DWORD) = (void *)GetProcAddress(m, "SetupDiGetClassDevsA");
    BOOL (WINAPI *en)(HDEVINFO, DWORD, PSP_DEVINFO_DATA) = (void *)GetProcAddress(m, "SetupDiEnumDeviceInfo");
    BOOL (WINAPI *guids)(PCSTR, LPGUID, DWORD, PDWORD) = (void *)GetProcAddress(m, "SetupDiClassGuidsFromNameA");
    const char *e;
    (void)x;
    say("API modem setup exports: %d %d %d", get != 0, en != 0, guids != 0);
    if (!get || !en)
        return;
    for (int i = 0; i < 4; i++) {
        const GUID *g = i & 1 ? &printer : &modem;
        CLR;
        HDEVINFO h = get(g, 0, 0, i & 2 ? DIGCF_PRESENT : 0);
        e = err();
        SP_DEVINFO_DATA d;
        d.cbSize = sizeof d;
        CLR;
        BOOL r = en(h, 0, &d);
        const char *e2 = err();
        say("API modem setup class %s%s: list %d %s first %d %s", i & 1 ? "Printer" : "Modem", i & 2 ? " present" : "",
            h != INVALID_HANDLE_VALUE, e, r, e2);
    }
    static const char *const names[] = { "Modem", "Printer", "NoSuchClass" };
    for (int i = 0; guids && i < 3; i++) {
        GUID g[4];
        DWORD n = 77;
        CLR;
        BOOL r = guids(names[i], g, 4, &n);
        e = err();
        say("API modem setup guids of %s: %d %s %lu %lx", names[i], r, e, n, r && n ? g[0].Data1 : 0);
    }
}

/* ------------------------------------------------------------ dial-up */

static const char *const ras_names[] = {
    "RasConnectionNotificationA", "RasConnectionNotificationW", "RasCreatePhonebookEntryA", "RasCreatePhonebookEntryW",
    "RasDeleteEntry", "RasDeleteEntryA", "RasDialA", "RasDialW", "RasEditPhonebookEntryA", "RasEditPhonebookEntryW",
    "RasEnumConnectionsA", "RasEnumConnectionsW", "RasEnumDevices", "RasEnumDevicesA", "RasEnumEntriesA", "RasEnumEntriesW",
    "RasGetConnectStatusA", "RasGetConnectStatusW", "RasGetCountryInfo", "RasGetCountryInfoA", "RasGetEntryDialParamsA",
    "RasGetEntryDialParamsW", "RasGetEntryProperties", "RasGetEntryPropertiesA", "RasGetErrorStringA", "RasGetErrorStringW",
    "RasGetProjectionInfoA", "RasGetProjectionInfoW", "RasHangUpA", "RasHangUpW", "RasRenameEntry", "RasRenameEntryA",
    "RasSetEntryDialParamsA", "RasSetEntryDialParamsW", "RasSetEntryProperties", "RasSetEntryPropertiesA",
    "RasValidateEntryName", "RasValidateEntryNameA",
};
static HMODULE ra;
#define R(name, ...) DWORD (WINAPI *p##name)(__VA_ARGS__) = (void *)GetProcAddress(ra, #name)

static void ras_calls(void *x)
{
    static DWORD b[1024];
    DWORD size, n, r;
    const char *e;
    (void)x;
#define Q(what, call) \
    do { \
        n = 77; \
        CLR; \
        r = (call); \
        e = err(); \
        say("API modem " what ": %lu %s size %ld count %ld", r, e, size, n); \
    } while (0)
#define SIZED(t) (memset(b, 0, sizeof b), b[0] = (t))
    R(RasEnumConnectionsA, LPVOID, LPDWORD, LPDWORD);
    R(RasEnumEntriesA, LPSTR, LPSTR, LPVOID, LPDWORD, LPDWORD);
    R(RasEnumDevicesA, LPVOID, LPDWORD, LPDWORD);
    R(RasGetConnectStatusA, HANDLE, LPVOID);
    R(RasHangUpA, HANDLE);
    R(RasDialA, LPVOID, LPSTR, LPVOID, DWORD, LPVOID, HANDLE *);
    R(RasGetEntryDialParamsA, LPSTR, LPVOID, BOOL *);
    R(RasSetEntryDialParamsA, LPSTR, LPVOID, BOOL);
    R(RasGetEntryPropertiesA, LPSTR, LPSTR, LPVOID, LPDWORD, LPVOID, LPDWORD);
    R(RasValidateEntryNameA, LPSTR, LPSTR);
    R(RasDeleteEntryA, LPSTR, LPSTR);
    R(RasRenameEntryA, LPSTR, LPSTR, LPSTR);
    R(RasGetCountryInfoA, LPVOID, LPDWORD);
    R(RasGetErrorStringA, UINT, LPSTR, DWORD);
    /* the sizes of Windows 95's and 98's structures, not the header's later ones */
    size = sizeof b;
    SIZED(412);
    Q("RasEnumConnections", pRasEnumConnectionsA(b, &size, &n));
    size = 0;
    Q("RasEnumConnections no room", pRasEnumConnectionsA(0, &size, &n));
    size = 4;
    SIZED(412);
    Q("RasEnumConnections little room", pRasEnumConnectionsA(b, &size, &n));
    size = sizeof b;
    SIZED(3);
    Q("RasEnumConnections bad size", pRasEnumConnectionsA(b, &size, &n));
    size = sizeof b;
    SIZED(264);
    Q("RasEnumEntries", pRasEnumEntriesA(0, 0, b, &size, &n));
    size = 0;
    Q("RasEnumEntries no room", pRasEnumEntriesA(0, 0, 0, &size, &n));
    size = sizeof b;
    SIZED(3);
    Q("RasEnumEntries bad size", pRasEnumEntriesA(0, 0, b, &size, &n));
    size = sizeof b;
    SIZED(152);
    Q("RasEnumDevices", pRasEnumDevicesA(b, &size, &n));
    for (DWORD i = 0; !r && i < n && i < 8; i++)
        say("API modem RasEnumDevices %lu: %s, %s", i, (char *)b + i * 152 + 4, (char *)b + i * 152 + 21);
    size = 0;
    Q("RasEnumDevices no room", pRasEnumDevicesA(0, &size, &n));
    size = 0;
    SIZED(160);
    Q("RasGetConnectStatus", pRasGetConnectStatusA((HANDLE)0x1234, b));
    Q("RasHangUp", pRasHangUpA((HANDLE)0x1234));
    Q("RasHangUp of nothing", pRasHangUpA(0));
    HANDLE c = 0;
    SIZED(1052);
    lstrcpyA((char *)b + 4, "No such entry");
    Q("RasDial no such entry", pRasDialA(0, 0, b, 0, 0, &c));
    say("API modem RasDial handle: %d", c != 0);
    if (c)
        pRasHangUpA(c);
    c = 0;
    SIZED(1052);
    lstrcpyA((char *)b + 4 + 257, "5551234");
    Q("RasDial a number", pRasDialA(0, 0, b, 0, 0, &c));
    say("API modem RasDial a number, handle: %d", c != 0);
    if (c)
        pRasHangUpA(c);
    BOOL pw = 77;
    SIZED(1052);
    lstrcpyA((char *)b + 4, "No such entry");
    Q("RasGetEntryDialParams", pRasGetEntryDialParamsA(0, b, &pw));
    Q("RasSetEntryDialParams", pRasSetEntryDialParamsA(0, b, FALSE));
    size = sizeof b;
    SIZED(1768);
    Q("RasGetEntryProperties", pRasGetEntryPropertiesA(0, "No such entry", b, &size, 0, 0));
    size = 0;
    Q("RasGetEntryProperties size", pRasGetEntryPropertiesA(0, "", 0, &size, 0, 0));
    size = 0;
    Q("RasValidateEntryName", pRasValidateEntryNameA(0, "A new entry"));
    Q("RasValidateEntryName empty", pRasValidateEntryNameA(0, ""));
    Q("RasValidateEntryName bad", pRasValidateEntryNameA(0, "a\\b*?"));
    Q("RasDeleteEntry", pRasDeleteEntryA(0, "No such entry"));
    Q("RasRenameEntry", pRasRenameEntryA(0, "No such entry", "Other"));
    size = sizeof b;
    SIZED(20);
    b[1] = 7;
    Q("RasGetCountryInfo", pRasGetCountryInfoA(b, &size));
    say("API modem RasGetCountryInfo gave: country %lu next %lu code %lu", b[1], b[2], b[3]);
    size = sizeof b;
    SIZED(20);
    b[1] = 9999;
    Q("RasGetCountryInfo of none", pRasGetCountryInfoA(b, &size));
    static const UINT codes[] = { 0, 5, 599, 600, 601, 602, 603, 608, 615, 623, 632, 633, 668, 678, 680, 692, 752, 900 };
    for (unsigned i = 0; i < sizeof codes / sizeof codes[0]; i++) {
        char s[300] = "";
        r = pRasGetErrorStringA(codes[i], s, sizeof s);
        say("API modem RasGetErrorString %u: %lu text %d", codes[i], r, s[0] != 0);
        say("INFO ras %u %s", codes[i], s);
    }
    DWORD with = 0, first = 0, last = 0;
    for (UINT c = 0; c < 1000; c++) {
        char s[300] = "";
        if (!pRasGetErrorStringA(c, s, sizeof s)) {
            with++;
            first = first ? first : c;
            last = c;
        }
    }
    say("API modem RasGetErrorString: %lu numbers from %lu to %lu", with, first, last);
    char s[4];
    r = pRasGetErrorStringA(600, s, 4);
    say("API modem RasGetErrorString no room: %lu", r);
#undef Q
}

static void ras_ui(void *x)
{
    const char *e;
    DWORD r;
    R(RasCreatePhonebookEntryA, HWND, LPSTR);
    R(RasEditPhonebookEntryA, HWND, LPSTR, LPSTR);
    CLR;
    r = x ? pRasEditPhonebookEntryA(0, 0, "No such entry") : pRasCreatePhonebookEntryA(0, 0);
    e = err();
    say("API modem %s: %lu %s", x ? "RasEditPhonebookEntry" : "RasCreatePhonebookEntry", r, e);
}

/* ---------------------------------------------------------------- the groups */

void spooler(void)
{
    if (!(sp = LoadLibraryA("WINSPOOL.DRV"))) {
        say("API spool: no WINSPOOL.DRV");
        return;
    }
    watch(1);
    zeros("spool", sp, spool, sizeof spool / sizeof spool[0]);
    watch(0);
}

void printer(void)
{
    static const DWORD pd[] = { 0, PD_RETURNDEFAULT, PD_RETURNDC, PD_PRINTSETUP, PD_RETURNDEFAULT | PD_RETURNDC, PD_NOWARNING,
                                PD_PRINTSETUP | PD_NOWARNING };
    static const DWORD ps[] = { 0, PSD_RETURNDEFAULT, PSD_NOWARNING };
    sp = LoadLibraryA("WINSPOOL.DRV");
    cd = LoadLibraryA("COMDLG32.DLL");
    say("API printer modules: %d %d", sp != 0, cd != 0);
    watch(1);
    run("printer EnumPrinters", enum_printers, 0);
    run("printer OpenPrinter", open_printer, 0);
    run("printer lists", lists, 0);
    run("printer names", by_name, 0);
    run("printer handle 0", by_handle, 0);
    run("printer handle 1234", by_handle, (void *)0x1234);
    char what[60];
    for (int i = 0; i < 7; i++) {
        wsprintfA(what, "printer PrintDlg flags %lx", pd[i]);
        run(what, print_dlg, (void *)pd[i]);
    }
    for (int i = 0; i < 3; i++) {
        wsprintfA(what, "printer PageSetupDlg flags %lx", ps[i]);
        run(what, page_dlg, (void *)ps[i]);
    }
    run("printer PrintDlg with a mode", print_mode, 0);
    run("printer PrintDlgA bad", print_bad, "PrintDlgA");
    run("printer PageSetupDlgA bad", print_bad, "PageSetupDlgA");
    run("printer PrintDlgW", wide_dlg, "PrintDlgW");
    run("printer PageSetupDlgW", wide_dlg, "PageSetupDlgW");
    run("printer device contexts", dcs, 0);
    run("printer documents", docs, 0);
    run("printer settings", ini, 0);
    watch(0);
}

void modem(void)
{
    watch(1);
    run("modem ports", ports, 0);
    run("modem CommConfigDialog COM3", comm_dlg, "COM3");
    run("modem CommConfigDialog modem", comm_dlg, "Standard Modem");
    run("modem setup", setup, 0);
    ra = LoadLibraryA("RASAPI32.DLL");
    say("API modem RASAPI32: %d", ra != 0);
    if (ra) {
        zeros("modem", ra, ras_names, sizeof ras_names / sizeof ras_names[0]);
        run("modem ras", ras_calls, 0);
        run("modem RasCreatePhonebookEntry", ras_ui, 0);
        run("modem RasEditPhonebookEntry", ras_ui, (void *)1);
    }
    watch(0);
}
