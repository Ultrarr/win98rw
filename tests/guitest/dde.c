/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"
#include <dde.h>
#include <ddeml.h>

/* ---- DDE between processes: this GUITEST is a DDEML server, a second
 * one (GUITEST /E) its client, first with DDEML, then with the WM_DDE_*
 * messages by hand. The data, the atoms and the handle of the commands
 * cross from one process's memory to the other's. */
static DWORD dde_id;
static HSZ dde_svc, dde_topic, dde_count;
static char dde_poked[32], dde_cmd[32];
static int dde_connects, dde_disconnects, dde_bumps;

static HDDEDATA CALLBACK dde_server_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    char item[32], b[80];
    switch (type) {
    case XTYP_CONNECT:
        dde_connects++;
        return (HDDEDATA)(UINT_PTR)(DdeCmpStringHandles(h1, dde_topic) == 0);
    case XTYP_DISCONNECT:
        dde_disconnects++;
        return 0;
    case XTYP_REQUEST:
    case XTYP_ADVREQ:
        DdeQueryStringA(dde_id, h2, item, sizeof item, CP_WINANSI);
        if (fmt != CF_TEXT)
            return 0;
        if (same(item, "Hello"))
            lstrcpyA(b, "Hello from the server");
        else if (same(item, "State"))
            wsprintfA(b, "%s|%s", dde_poked, dde_cmd);
        else if (same(item, "Count"))
            wsprintfA(b, "%d", dde_bumps);
        else
            return 0;
        return DdeCreateDataHandle(dde_id, (LPBYTE)b, (DWORD)len(b) + 1, 0, h2, CF_TEXT, 0);
    case XTYP_POKE:
        DdeQueryStringA(dde_id, h2, item, sizeof item, CP_WINANSI);
        if (!same(item, "Poked"))
            return (HDDEDATA)DDE_FNOTPROCESSED;
        DdeGetData(d, (LPBYTE)dde_poked, sizeof dde_poked - 1, 0);
        return (HDDEDATA)DDE_FACK;
    case XTYP_EXECUTE:
        DdeGetData(d, (LPBYTE)dde_cmd, sizeof dde_cmd - 1, 0);
        if (same(dde_cmd, "[No]"))
            return (HDDEDATA)DDE_FNOTPROCESSED;
        if (same(dde_cmd, "[Bump]")) {
            dde_bumps++;
            DdePostAdvise(dde_id, dde_topic, dde_count);
        }
        return (HDDEDATA)DDE_FACK;
    case XTYP_ADVSTART:
        return (HDDEDATA)(UINT_PTR)(DdeCmpStringHandles(h2, dde_count) == 0);
    }
    return 0;
}

static int ddec_advised;
static char ddec_adv[16];
static HDDEDATA CALLBACK dde_client_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    if (type == XTYP_ADVDATA) {
        ddec_advised++;
        DdeGetData(d, (LPBYTE)ddec_adv, sizeof ddec_adv - 1, 0);
        return (HDDEDATA)DDE_FACK;
    }
    return 0;
}

/* the client by hand: a window that keeps what the server answers */
static HWND raw_server;
static UINT raw_got, raw_flags;
static UINT_PTR raw_lo, raw_hi;
static char raw_text[40];
static LRESULT CALLBACK raw_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_DDE_ACK:
        if (!raw_server) {              /* the answer to WM_DDE_INITIATE: sent, with two atoms */
            raw_server = (HWND)wp;
            GlobalDeleteAtom(LOWORD(lp));
            GlobalDeleteAtom(HIWORD(lp));
            return 0;
        }
        UnpackDDElParam(m, lp, &raw_lo, &raw_hi);
        FreeDDElParam(m, lp);
        raw_got = m;
        return 0;
    case WM_DDE_DATA: {
        UnpackDDElParam(m, lp, &raw_lo, &raw_hi);
        FreeDDElParam(m, lp);
        raw_text[0] = 0;
        raw_flags = 0;
        DDEDATA *d = raw_lo ? GlobalLock((HGLOBAL)raw_lo) : NULL;
        if (d && GlobalSize((HGLOBAL)raw_lo) >= 5) {
            raw_flags = (d->fResponse ? 1 : 0) | (d->fRelease ? 2 : 0) | (d->cfFormat == CF_TEXT ? 4 : 0);
            lstrcpynA(raw_text, (char *)d->Value, sizeof raw_text);
            GlobalUnlock((HGLOBAL)raw_lo);
            GlobalFree((HGLOBAL)raw_lo);
        }
        raw_got = m;
        return 0;
    }
    case WM_DDE_TERMINATE:
        raw_got = m;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static int raw_wait(UINT m)
{
    for (int i = 0; i < 500 && raw_got != m; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        if (raw_got != m)
            Sleep(10);
    }
    int ok = raw_got == m;
    raw_got = 0;
    return ok;
}

void dde_child_main(HINSTANCE inst)
{
    DWORD id = 0, res = 0;
    char b[64];
    MSG msg;
    if (DdeInitializeA(&id, dde_client_cb, APPCMD_CLIENTONLY, 0) != DMLERR_NO_ERROR)
        ExitProcess(101);
    HSZ svc = DdeCreateStringHandleA(id, "GuiTestDde", CP_WINANSI), topic = DdeCreateStringHandleA(id, "Topic", CP_WINANSI);
    HSZ hello = DdeCreateStringHandleA(id, "Hello", CP_WINANSI), state = DdeCreateStringHandleA(id, "State", CP_WINANSI);
    HSZ poked = DdeCreateStringHandleA(id, "Poked", CP_WINANSI), count = DdeCreateStringHandleA(id, "Count", CP_WINANSI);
    HSZ none = DdeCreateStringHandleA(id, "Nothing", CP_WINANSI);
    HCONV c = DdeConnect(id, svc, topic, NULL);
    if (!c)
        ExitProcess(102);
    /* a request: text from the server's process; an item it does not have */
    HDDEDATA d = DdeClientTransaction(NULL, 0, c, hello, CF_TEXT, XTYP_REQUEST, 5000, &res);
    if (!d || DdeGetData(d, (LPBYTE)b, sizeof b, 0) != 22 || !same(b, "Hello from the server"))
        ExitProcess(103);
    DdeFreeDataHandle(d);
    if (DdeClientTransaction(NULL, 0, c, none, CF_TEXT, XTYP_REQUEST, 5000, &res) || DdeGetLastError(id) != DMLERR_NOTPROCESSED)
        ExitProcess(104);
    /* a poke and commands: our bytes there; commands it refuses */
    if (!DdeClientTransaction((LPBYTE)"poke data", 10, c, poked, CF_TEXT, XTYP_POKE, 5000, &res) || !(res & DDE_FACK))
        ExitProcess(105);
    if (DdeClientTransaction((LPBYTE)"[No]", 5, c, 0, 0, XTYP_EXECUTE, 5000, &res) || DdeGetLastError(id) != DMLERR_NOTPROCESSED)
        ExitProcess(106);
    if (!DdeClientTransaction((LPBYTE)"[Do(1)]", 8, c, 0, 0, XTYP_EXECUTE, 5000, &res) || !(res & DDE_FACK))
        ExitProcess(107);
    d = DdeClientTransaction(NULL, 0, c, state, CF_TEXT, XTYP_REQUEST, 5000, &res);
    if (!d || !DdeGetData(d, (LPBYTE)b, sizeof b, 0) || !same(b, "poke data|[Do(1)]"))
        ExitProcess(108);
    DdeFreeDataHandle(d);
    /* an advise loop: the item comes when the server says it changed, and no longer after its end */
    if (!DdeClientTransaction(NULL, 0, c, count, CF_TEXT, XTYP_ADVSTART, 5000, &res))
        ExitProcess(109);
    if (!DdeClientTransaction((LPBYTE)"[Bump]", 7, c, 0, 0, XTYP_EXECUTE, 5000, &res))
        ExitProcess(110);
    for (int i = 0; i < 200 && !ddec_advised; i++) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(10);
    }
    if (ddec_advised != 1 || !same(ddec_adv, "1"))
        ExitProcess(110);
    if (!DdeClientTransaction(NULL, 0, c, count, CF_TEXT, XTYP_ADVSTOP, 5000, &res) ||
        !DdeClientTransaction((LPBYTE)"[Bump]", 7, c, 0, 0, XTYP_EXECUTE, 5000, &res))
        ExitProcess(111);
    for (int i = 0; i < 10; i++) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(10);
    }
    if (ddec_advised != 1)
        ExitProcess(111);
    if (!DdeDisconnect(c) || !DdeUninitialize(id))
        ExitProcess(112);

    /* the same server, the messages by hand */
    WNDCLASSA wc = { 0, raw_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GuiTestRawDde" };
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(0, "GuiTestRawDde", "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    ATOM asvc = GlobalAddAtomA("GuiTestDde"), atopic = GlobalAddAtomA("Topic");
    SendMessageA(HWND_BROADCAST, WM_DDE_INITIATE, (WPARAM)w, MAKELPARAM(asvc, atopic));
    GlobalDeleteAtom(asvc);
    GlobalDeleteAtom(atopic);
    if (!w || !raw_server)
        ExitProcess(113);
    ATOM aitem = GlobalAddAtomA("Hello");
    PostMessageA(raw_server, WM_DDE_REQUEST, (WPARAM)w, MAKELPARAM(CF_TEXT, aitem));
    if (!raw_wait(WM_DDE_DATA) || raw_flags != 7 || !same(raw_text, "Hello from the server") || (ATOM)raw_hi != aitem)
        ExitProcess(114);
    GlobalDeleteAtom(aitem);
    /* the handle of the commands is ours, and the server's answer names it */
    HGLOBAL cmd = GlobalAlloc(GMEM_FIXED, 8);
    lstrcpyA((char *)cmd, "[Raw]");
    PostMessageA(raw_server, WM_DDE_EXECUTE, (WPARAM)w, (LPARAM)cmd);
    if (!raw_wait(WM_DDE_ACK) || !(raw_lo & 0x8000) || (HGLOBAL)raw_hi != cmd)
        ExitProcess(115);
    GlobalFree(cmd);
    HGLOBAL pk = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 4 + 9);
    ((DDEPOKE *)pk)->fRelease = 1;
    ((DDEPOKE *)pk)->cfFormat = CF_TEXT;
    lstrcpyA((char *)((DDEPOKE *)pk)->Value, "raw poke");
    ATOM apoke = GlobalAddAtomA("Poked");
    if (!PostMessageA(raw_server, WM_DDE_POKE, (WPARAM)w, PackDDElParam(WM_DDE_POKE, (UINT_PTR)pk, apoke)) ||
        !raw_wait(WM_DDE_ACK) || !(raw_lo & 0x8000) || (ATOM)raw_hi != apoke)
        ExitProcess(116);
    GlobalDeleteAtom(apoke);
    PostMessageA(raw_server, WM_DDE_TERMINATE, (WPARAM)w, 0);
    if (!raw_wait(WM_DDE_TERMINATE))
        ExitProcess(117);
    DestroyWindow(w);
    ExitProcess(100);
}

void test_dde(void)
{
    char b[96];
    if (DdeInitializeA(&dde_id, dde_server_cb, CBF_SKIP_REGISTRATIONS | CBF_SKIP_UNREGISTRATIONS, 0) != DMLERR_NO_ERROR)
        fail(176, "DdeInitializeA");
    dde_svc = DdeCreateStringHandleA(dde_id, "GuiTestDde", CP_WINANSI);
    dde_topic = DdeCreateStringHandleA(dde_id, "Topic", CP_WINANSI);
    dde_count = DdeCreateStringHandleA(dde_id, "Count", CP_WINANSI);
    if (!dde_svc || DdeQueryStringA(dde_id, dde_svc, b, sizeof b, CP_WINANSI) != 10 || !same(b, "GuiTestDde") ||
        !DdeNameService(dde_id, dde_svc, 0, DNS_REGISTER))
        fail(176, "DDE string handles, DdeNameService");
    char line[] = "GUITEST.EXE /E";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(177, "CreateProcessA of the DDE client");
    DWORD code = 0;
    for (int i = 0; i < 3000 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++) {
        pump();
        Sleep(10);
    }
    pump();
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != 100) {
        wsprintfA(b, "DDE between processes: the client stopped at %d", (int)code);
        fail(177, b);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (dde_connects != 2 || dde_disconnects != 2 || dde_bumps != 2 || !same(dde_poked, "raw poke") || !same(dde_cmd, "[Raw]")) {
        wsprintfA(b, "DDE server: %d connects, %d disconnects, %d bumps, '%s', '%s'", dde_connects, dde_disconnects,
                  dde_bumps, dde_poked, dde_cmd);
        fail(178, b);
    }
    DdeNameService(dde_id, dde_svc, 0, DNS_UNREGISTER);
    if (!DdeUninitialize(dde_id) || DdeGetLastError(dde_id) != DMLERR_INVALIDPARAMETER)
        fail(179, "DdeUninitialize");
    note("DDE between two processes, with DDEML and by hand: PASS");
}
