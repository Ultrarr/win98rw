/* W16APP.EXE - a 16-bit Windows program in C (Open Watcom, Win16 large
 * model) for W16TEST: KERNEL32's CreateProcess runs it as a Win16 task
 * (W16RUN.EXE, w16/task16.c). It checks its command line, module name,
 * environment and local heap, sends a message to its own window (a call
 * back into the task on its own stack) and runs a message loop; it ends
 * with exit code 42, or 10 + the number of the check that failed.
 * With the command line "devices" it checks SETUPX's device installation
 * functions instead (devices below), ending with 43 or 50 + the check.
 * With "dde" it talks to W16TEST's DDE server "W16Dde" with WM_DDE_*
 * messages and with DDEML, then serves W16TEST as the DDEML server
 * "W16Srv" and as a window that answers the messages itself ("W16Raw"),
 * ending with 44 or 60 + the check. With "progman" it asks the shell's
 * Program Manager DDE server for a group, as setup programs do (SHELL
 * /T starts it), ending with 45 or 90 + the check.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <dde.h>
#include <ddeml.h>
#include <stdlib.h>
#include <string.h>

static int bad;

/* ------------------------------------------------------------- DDE */

static HWND dde_srv;
static int dde_init, dde_acks, dde_datas, dde_terms, dde_quit;
static WORD dde_status, dde_ackhi;
static char dde_text[32];
static DWORD dde_inst;
static int srv_connects, srv_reqs, srv_pokes, srv_execs;

/* the client window of the conversation by messages */
LRESULT FAR PASCAL __export DdeClientProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_DDE_ACK:
        if (dde_init) {
            dde_srv = (HWND)w;
            GlobalDeleteAtom(LOWORD(l));
            GlobalDeleteAtom(HIWORD(l));
        } else {
            dde_status = LOWORD(l);
            dde_ackhi = HIWORD(l);
            dde_acks++;
        }
        return 0;
    case WM_DDE_DATA: {
        HGLOBAL g = (HGLOBAL)LOWORD(l);
        DDEDATA FAR *d = g ? (DDEDATA FAR *)GlobalLock(g) : NULL;
        if (d) {
            int ack = d->fAckReq, rel = d->fRelease;
            if (d->cfFormat == CF_TEXT)
                lstrcpyn(dde_text, (LPCSTR)d->Value, sizeof dde_text);
            GlobalUnlock(g);
            if (ack)
                PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELONG(0x8000, HIWORD(l)));
            else
                GlobalDeleteAtom(HIWORD(l));
            if (rel)
                GlobalFree(g);
        }
        dde_datas++;
        return 0;
    }
    case WM_DDE_TERMINATE:
        dde_terms++;
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/* the server window that answers the messages itself */
LRESULT FAR PASCAL __export DdeRawProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char name[16];
    switch (m) {
    case WM_DDE_INITIATE:
        name[0] = 0;
        if (LOWORD(l))
            GlobalGetAtomName(LOWORD(l), name, sizeof name);
        if (lstrcmpi(name, "W16Raw") == 0)
            SendMessage((HWND)w, WM_DDE_ACK, (WPARAM)h,
                        MAKELONG(GlobalAddAtom("W16Raw"), GlobalAddAtom("T")));
        return 0;
    case WM_DDE_EXECUTE: {
        HGLOBAL g = (HGLOBAL)HIWORD(l);
        LPSTR p = (LPSTR)GlobalLock(g);
        WORD ok = 0;
        if (p && lstrcmp(p, "[Quit]") == 0) {
            dde_quit = 1;
            ok = 0x8000;
        }
        if (p)
            GlobalUnlock(g);
        PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELONG(ok, HIWORD(l)));
        return 0;
    }
    case WM_DDE_TERMINATE:
        PostMessage((HWND)w, WM_DDE_TERMINATE, (WPARAM)h, 0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

HDDEDATA FAR PASCAL __export DdeCallback(UINT type, UINT fmt, HCONV conv, HSZ s1, HSZ s2, HDDEDATA data,
                                         DWORD d1, DWORD d2)
{
    char b[32];
    DWORD n;
    LPBYTE p;
    switch (type) {
    case XTYP_CONNECT:
        /* the client's CONVCONTEXT in its 16-bit form */
        if (d1 && ((PCONVCONTEXT)d1)->cb == sizeof(CONVCONTEXT))
            srv_connects++;
        return (HDDEDATA)TRUE;
    case XTYP_REQUEST:
        srv_reqs++;
        return DdeCreateDataHandle(dde_inst, "sixteen", 8, 0, s2, CF_TEXT, 0);
    case XTYP_POKE:
        b[0] = 0;
        DdeGetData(data, b, sizeof b - 1, 0);
        if (lstrcmp(b, "poke32") == 0)
            srv_pokes++;
        return (HDDEDATA)DDE_FACK;
    case XTYP_EXECUTE:
        /* the result is a far pointer (Open Watcom's header says PBYTE, near in Win16) */
        p = ((LPBYTE (FAR PASCAL *)(HDDEDATA, LPDWORD))DdeAccessData)(data, &n);
        if (p && n >= 10 && lstrcmp((LPCSTR)p, "[Run(32)]") == 0)
            srv_execs++;
        DdeUnaccessData(data);
        return (HDDEDATA)DDE_FACK;
    }
    return 0;
}

/* run the message loop until *flag is at least want, five seconds at most */
static int dde_wait(int *flag, int want)
{
    MSG msg;
    DWORD t0 = GetTickCount();
    while (*flag < want && GetTickCount() - t0 < 5000)
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessage(&msg);
        else
            Yield();
    return *flag >= want;
}

static HGLOBAL dde_block(WORD flags, WORD format, LPCSTR text, int header)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, lstrlen(text) + 1 + (header ? 4 : 0));
    LPSTR p = g ? (LPSTR)GlobalLock(g) : NULL;
    if (!p)
        return 0;
    if (header) {
        *(WORD FAR *)p = flags;
        *(WORD FAR *)(p + 2) = format;
        p += 4;
    }
    lstrcpy(p, text);
    GlobalUnlock(g);
    return g;
}

/* "progman": what a 16-bit setup program does at its end. It asks the
 * shell for a group with one item, by messages: 45, or 90 + the check */
static int progman(HINSTANCE inst)
{
    WNDCLASS wc;
    HWND h;
    ATOM a;
    HGLOBAL g;
    memset(&wc, 0, sizeof wc);
    wc.hInstance = inst;
    wc.lpfnWndProc = DdeClientProc;
    wc.lpszClassName = "W16DDEC";
    if (!RegisterClass(&wc))
        return 91;
    h = CreateWindow("W16DDEC", "", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    if (!h)
        return 91;
    a = GlobalAddAtom("PROGMAN");
    dde_init = 1;
    SendMessage((HWND)0xFFFF, WM_DDE_INITIATE, (WPARAM)h, MAKELONG(a, a));
    dde_init = 0;
    GlobalDeleteAtom(a);
    if (!dde_srv)
        return 92;
    g = dde_block(0, 0, "[CreateGroup(W98RW Sixteen)][ShowGroup(W98RW Sixteen,1)][AddItem(W16APP.EXE,Sixteen Bits)]",
                  0);
    PostMessage(dde_srv, WM_DDE_EXECUTE, (WPARAM)h, MAKELONG(0, g));
    if (!dde_wait(&dde_acks, 1) || dde_ackhi != (WORD)g)
        return 93;
    if (!(dde_status & 0x8000))
        return 94;
    GlobalFree(g);
    /* a command the shell refuses comes back without the bit */
    g = dde_block(0, 0, "[NoSuchCommand(16)]", 0);
    PostMessage(dde_srv, WM_DDE_EXECUTE, (WPARAM)h, MAKELONG(0, g));
    if (!dde_wait(&dde_acks, 2) || dde_ackhi != (WORD)g || (dde_status & 0x8000))
        return 95;
    GlobalFree(g);
    PostMessage(dde_srv, WM_DDE_TERMINATE, (WPARAM)h, 0);
    if (!dde_wait(&dde_terms, 1))
        return 96;
    DestroyWindow(h);
    return 45;
}

static int dde(HINSTANCE inst)
{
    WNDCLASS wc;
    HWND h, raw;
    ATOM app, topic, item;
    HGLOBAL g;
    HSZ hs, ht, hi, hsrv;
    HCONV cv;
    HDDEDATA hd;
    DWORD res, t0;
    MSG msg;
    char b[32];
    memset(&wc, 0, sizeof wc);
    wc.hInstance = inst;
    wc.lpfnWndProc = DdeClientProc;
    wc.lpszClassName = "W16DDEC";
    if (!RegisterClass(&wc))
        return 61;
    wc.lpfnWndProc = DdeRawProc;
    wc.lpszClassName = "W16DDES";
    if (!RegisterClass(&wc))
        return 61;
    h = CreateWindow("W16DDEC", "", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    if (!h)
        return 61;
    /* by messages */
    app = GlobalAddAtom("W16Dde");
    topic = GlobalAddAtom("T");
    item = GlobalAddAtom("Item");
    dde_init = 1;
    SendMessage((HWND)0xFFFF, WM_DDE_INITIATE, (WPARAM)h, MAKELONG(app, topic));
    dde_init = 0;
    GlobalDeleteAtom(app);
    GlobalDeleteAtom(topic);
    if (!dde_srv)
        return 62;
    PostMessage(dde_srv, WM_DDE_REQUEST, (WPARAM)h, MAKELONG(CF_TEXT, item));
    if (!dde_wait(&dde_datas, 1) || lstrcmp(dde_text, "thirty-two") != 0)
        return 63;
    g = dde_block(0x2000, CF_TEXT, "poke16", 1);        /* fRelease */
    PostMessage(dde_srv, WM_DDE_POKE, (WPARAM)h, MAKELONG(g, item));
    if (!dde_wait(&dde_acks, 1) || !(dde_status & 0x8000) || dde_ackhi != item)
        return 64;
    g = dde_block(0, 0, "[Hello(16)]", 0);
    PostMessage(dde_srv, WM_DDE_EXECUTE, (WPARAM)h, MAKELONG(0, g));
    if (!dde_wait(&dde_acks, 2) || !(dde_status & 0x8000) || dde_ackhi != (WORD)g)
        return 65;
    if (GlobalFree(g))
        return 66;
    PostMessage(dde_srv, WM_DDE_TERMINATE, (WPARAM)h, 0);
    if (!dde_wait(&dde_terms, 1))
        return 67;
    GlobalDeleteAtom(item);
    DestroyWindow(h);
    /* through DDEML */
    if (DdeInitialize(&dde_inst, (PFNCALLBACK)DdeCallback, APPCLASS_STANDARD, 0) != DMLERR_NO_ERROR || !dde_inst)
        return 68;
    hs = DdeCreateStringHandle(dde_inst, "W16Dde", CP_WINANSI);
    ht = DdeCreateStringHandle(dde_inst, "T", CP_WINANSI);
    hi = DdeCreateStringHandle(dde_inst, "Item", CP_WINANSI);
    b[0] = 0;
    if (!hs || DdeQueryString(dde_inst, hs, b, sizeof b, CP_WINANSI) != 6 || lstrcmp(b, "W16Dde") != 0)
        return 69;
    cv = DdeConnect(dde_inst, hs, ht, NULL);
    if (!cv)
        return 70;
    hd = DdeClientTransaction(NULL, 0, cv, hi, CF_TEXT, XTYP_REQUEST, 5000, NULL);
    b[0] = 0;
    if (!hd || DdeGetData(hd, b, sizeof b, 0) != 11 || lstrcmp(b, "thirty-two") != 0)
        return 71;
    DdeFreeDataHandle(hd);
    res = 0;
    if (!DdeClientTransaction("poke16", 7, cv, hi, CF_TEXT, XTYP_POKE, 5000, &res) || !(res & DDE_FACK))
        return 72;
    if (!DdeClientTransaction("[Hello(16)]", 12, cv, 0, 0, XTYP_EXECUTE, 5000, &res))
        return 73;
    if (!DdeDisconnect(cv))
        return 74;
    /* as servers, until W16TEST tells the window to quit */
    raw = CreateWindow("W16DDES", "", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    hsrv = DdeCreateStringHandle(dde_inst, "W16Srv", CP_WINANSI);
    if (!raw || !DdeNameService(dde_inst, hsrv, 0, DNS_REGISTER))
        return 75;
    t0 = GetTickCount();
    while (!dde_quit && GetTickCount() - t0 < 30000)
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessage(&msg);
        else
            Yield();
    if (!dde_quit)
        return 76;
    /* let the answer to [Quit] and the end of the conversation go out */
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 500)
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessage(&msg);
        else
            Yield();
    if (srv_connects != 1)
        return 77;
    if (srv_reqs != 1 || srv_pokes != 1 || srv_execs != 1)
        return 79;
    DdeNameService(dde_inst, hsrv, 0, DNS_UNREGISTER);
    if (!DdeUninitialize(dde_inst))
        return 78;
    DestroyWindow(raw);
    return 44;
}

/* SETUPX's device installation (w16/setupx16.c): the layouts of
 * docs/cleanroom/setupx.md, imported by ordinal (the wlink line in the
 * Makefile) */
#pragma pack(1)
typedef struct DEVICE_INFO {
    WORD cbSize;
    struct DEVICE_INFO FAR *lpNextDi;
    char szDescription[256];
    DWORD dnDevnode;
    DWORD hRegKey;
    char szRegSubkey[256];
    char szClassName[32];
    DWORD Flags;
    WORD hwndParent;
    struct DRIVER_NODE FAR *lpCompatDrvList, FAR *lpClassDrvList, FAR *lpSelectedDriver;
    WORD atDriverPath, atTempInfFile;
    char rest[120];
} DEVICE_INFO, FAR *LPDEVICE_INFO;
typedef struct DRIVER_NODE {
    struct DRIVER_NODE FAR *lpNextDN;
    WORD Rank, InfType, InfDate;
    LPSTR lpszDescription, lpszSectionName;
    WORD atInfFileName, atMfgName, atProviderName;
    DWORD Flags, dwPrivateData;
    LPSTR lpszDrvDescription, lpszHardwareID, lpszCompatIDs;
} DRIVER_NODE, FAR *LPDRIVER_NODE;
#pragma pack()
WORD FAR PASCAL DiGetClassDevs(LPDEVICE_INFO FAR *, LPCSTR, WORD, WORD);
WORD FAR PASCAL DiBuildCompatDrvList(LPDEVICE_INFO);
WORD FAR PASCAL DiBuildClassDrvList(LPDEVICE_INFO);
WORD FAR PASCAL DiCallClassInstaller(WORD, LPDEVICE_INFO);
WORD FAR PASCAL DiDestroyDeviceInfoList(LPDEVICE_INFO);
#define DI_ENUMSINGLEINF 0x00010000L
#define DIF_INSTALLDEVICE 2
#define DIF_SELECTBESTCOMPATDRV 0x17

/* TESTDRV.INF's second device (ROOT\W98RW0001\0000, which DRVINST /T
 * installed before) in the MEDIA class: its compatible drivers from that
 * INF alone, the best of them selected and installed again */
static int devices(void)
{
    LPDEVICE_INFO list, d;
    LPDRIVER_NODE n;
    int k, count = 0;
    if (DiGetClassDevs(&list, "MEDIA", 0, 0) != 0 || !list)
        return 51;
    for (d = list; d; d = d->lpNextDi) {
        k = lstrlen(d->szRegSubkey);
        if (d->cbSize >= 600 && k > 15 && lstrcmpi(d->szRegSubkey + k - 15, "\\W98RW0001\\0000") == 0)
            break;
    }
    if (!d)
        return 52;
    d->atDriverPath = GlobalAddAtom("C:\\TESTDRV.INF");
    d->Flags |= DI_ENUMSINGLEINF;
    if (DiBuildCompatDrvList(d) != 0 || !d->lpCompatDrvList)
        return 53;
    for (n = d->lpCompatDrvList; n; n = n->lpNextDN)
        count++;
    n = d->lpCompatDrvList;
    if (count != 1 || n->Rank != 0 || lstrcmpi(n->lpszSectionName, "TestOther") != 0 ||
        lstrcmpi(n->lpszHardwareID, "ROOT\\W98RW0001") != 0)
        return 54;
    if (DiBuildClassDrvList(d) != 0)
        return 55;
    count = 0;
    for (n = d->lpClassDrvList; n; n = n->lpNextDN)
        count++;
    if (count != 2)
        return 56;
    if (DiCallClassInstaller(DIF_SELECTBESTCOMPATDRV, d) != 0 || d->lpSelectedDriver != d->lpCompatDrvList)
        return 57;
    if (DiCallClassInstaller(DIF_INSTALLDEVICE, d) != 0)
        return 58;
    if (DiDestroyDeviceInfoList(list) != 0)
        return 59;
    return 43;
}

LRESULT FAR PASCAL __export AppProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_USER + 5:
        return (LRESULT)w * 3;
    case WM_USER + 6:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(bad ? bad : 42);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/* "pair PATH": two copies of this program from two directories run at
 * once, with one module name and one class name. Each has its own path,
 * data and window procedure. 45 if so */
static int hits;

LRESULT FAR PASCAL __export PairProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_USER + 5) {
        hits++;
        return (LRESULT)w * 3;
    }
    return DefWindowProc(h, m, w, l);
}

static int pair(HINSTANCE inst, LPCSTR want)
{
    char path[128];
    WNDCLASS wc;
    HWND h;
    MSG msg;
    int n = 0;
    DWORD t0 = GetTickCount();
    if (hits)
        return 70;                      /* another copy's data */
    if (!GetModuleFileName(inst, path, sizeof path) || lstrcmpi(path, want) != 0)
        return 71;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = PairProc;
    wc.hInstance = inst;
    wc.lpszClassName = "W16PAIR";
    if (!RegisterClass(&wc))
        return 72;
    h = CreateWindow("W16PAIR", "W16PAIR", WS_OVERLAPPEDWINDOW, 0, 0, 100, 80, NULL, NULL, inst, NULL);
    if (!h)
        return 73;
    while (GetTickCount() - t0 < 2500) {
        if (SendMessage(h, WM_USER + 5, 7, 0) != 21)
            return 74;
        if (hits != ++n)
            return 75;
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessage(&msg);
    }
    if (GetModuleHandle("W16APP") != GetModuleHandle("W16APP.EXE"))
        return 76;
    return 45;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char path[128];
    WNDCLASS wc;
    HWND h;
    MSG msg;
    HLOCAL l;
    int n;
    if (prev)
        return 10;
    if (lstrcmp(cmd, "devices") == 0)
        return devices();
    if (memcmp(cmd, "pair ", 5) == 0)
        return pair(inst, cmd + 5);
    if (lstrcmp(cmd, "dde") == 0)
        return dde(inst);
    if (lstrcmp(cmd, "progman") == 0)
        return progman(inst);
    if (lstrcmp(cmd, "hello 16") != 0)
        return cmd[0] == ' ' ? 18 : cmd[0] == 'h' ? 19 : 17;
    if (hits++)
        return 20;
    n = GetModuleFileName(inst, path, sizeof path);
    if (n < 10 || lstrcmpi(path + n - 10, "W16APP.EXE") != 0)
        return 11;
    l = LocalAlloc(LMEM_FIXED, 100);
    if (!l)
        return 12;
    LocalFree(l);
    if (!getenv("PATH"))
        return 13;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = AppProc;
    wc.hInstance = inst;
    wc.lpszClassName = "W16APP";
    if (!RegisterClass(&wc))
        return 14;
    h = CreateWindow("W16APP", "W16APP", WS_OVERLAPPEDWINDOW, 0, 0, 100, 80, NULL, NULL, inst, NULL);
    if (!h)
        return 15;
    if (SendMessage(h, WM_USER + 5, 7, 0) != 21)
        bad = 16;
    PostMessage(h, WM_USER + 6, 0, 0);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}
