/* DDEML for win98rw: the client side, with no DDE servers.
 *
 * Nothing in the system serves DDE (no Program Manager: the shell makes
 * Start menu entries from shell links), so a client initializes, finds
 * nobody to talk to (DdeConnect: NULL, DMLERR_NO_CONV_ESTABLISHED) and
 * goes its other way. InstallShield 5 links these. String handles are
 * real, so a client that makes and frees them works.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include <ddeml.h>

static UINT dde_err;

EXPORT UINT WINAPI DdeInitializeA(LPDWORD inst, PFNCALLBACK cb, DWORD cmd, DWORD res)
{
    (void)cb; (void)cmd; (void)res;
    if (!inst)
        return DMLERR_INVALIDPARAMETER;
    if (!*inst)
        *inst = GetCurrentThreadId();   /* one instance per thread is enough */
    dde_err = DMLERR_NO_ERROR;
    return DMLERR_NO_ERROR;
}
EXPORT UINT WINAPI DdeInitializeW(LPDWORD inst, PFNCALLBACK cb, DWORD cmd, DWORD res) { return DdeInitializeA(inst, cb, cmd, res); }

EXPORT BOOL WINAPI DdeUninitialize(DWORD inst) { (void)inst; return TRUE; }

EXPORT UINT WINAPI DdeGetLastError(DWORD inst)
{
    (void)inst;
    UINT e = dde_err;
    dde_err = DMLERR_NO_ERROR;
    return e;
}

/* a string handle is a global atom, as in Windows */
EXPORT HSZ WINAPI DdeCreateStringHandleA(DWORD inst, LPCSTR s, int cp)
{
    (void)inst; (void)cp;
    return s && *s ? (HSZ)(UINT_PTR)GlobalAddAtomA(s) : NULL;
}

EXPORT BOOL WINAPI DdeFreeStringHandle(DWORD inst, HSZ h)
{
    (void)inst;
    if (h)
        GlobalDeleteAtom((ATOM)(UINT_PTR)h);
    return TRUE;
}

EXPORT BOOL WINAPI DdeKeepStringHandle(DWORD inst, HSZ h) { (void)inst; (void)h; return TRUE; }

EXPORT DWORD WINAPI DdeQueryStringA(DWORD inst, HSZ h, LPSTR s, DWORD n, int cp)
{
    (void)inst; (void)cp;
    char b[256];
    UINT l = h ? GlobalGetAtomNameA((ATOM)(UINT_PTR)h, b, sizeof b) : 0;
    b[l] = 0;
    if (s && n)
        strncpy_(s, b, n);
    return l;
}

EXPORT int WINAPI DdeCmpStringHandles(HSZ a, HSZ b) { return a == b ? 0 : (UINT_PTR)a < (UINT_PTR)b ? -1 : 1; }

EXPORT HCONV WINAPI DdeConnect(DWORD inst, HSZ service, HSZ topic, PCONVCONTEXT cc)
{
    (void)inst; (void)service; (void)topic; (void)cc;
    dde_err = DMLERR_NO_CONV_ESTABLISHED;
    return NULL;
}

EXPORT HCONVLIST WINAPI DdeConnectList(DWORD inst, HSZ service, HSZ topic, HCONVLIST l, PCONVCONTEXT cc)
{
    (void)inst; (void)service; (void)topic; (void)l; (void)cc;
    dde_err = DMLERR_NO_CONV_ESTABLISHED;
    return NULL;
}

EXPORT BOOL WINAPI DdeDisconnect(HCONV c) { (void)c; dde_err = DMLERR_INVALIDPARAMETER; return FALSE; }
EXPORT BOOL WINAPI DdeDisconnectList(HCONVLIST l) { (void)l; return FALSE; }

EXPORT HDDEDATA WINAPI DdeClientTransaction(LPBYTE data, DWORD n, HCONV c, HSZ item, UINT fmt, UINT type,
                                            DWORD timeout, LPDWORD result)
{
    (void)data; (void)n; (void)c; (void)item; (void)fmt; (void)type; (void)timeout;
    if (result)
        *result = 0;
    dde_err = DMLERR_NO_CONV_ESTABLISHED;
    return NULL;
}

/* data handles: there is no conversation for one to come from */
EXPORT HDDEDATA WINAPI DdeCreateDataHandle(DWORD inst, LPBYTE src, DWORD n, DWORD off, HSZ item, UINT fmt, UINT cmd)
{
    (void)inst; (void)src; (void)n; (void)off; (void)item; (void)fmt; (void)cmd;
    dde_err = DMLERR_MEMORY_ERROR;
    return NULL;
}
EXPORT DWORD WINAPI DdeGetData(HDDEDATA h, LPBYTE dst, DWORD n, DWORD off) { (void)h; (void)dst; (void)n; (void)off; return 0; }
EXPORT LPBYTE WINAPI DdeAccessData(HDDEDATA h, LPDWORD n) { (void)h; if (n) *n = 0; return NULL; }
EXPORT BOOL WINAPI DdeUnaccessData(HDDEDATA h) { (void)h; return FALSE; }
EXPORT BOOL WINAPI DdeFreeDataHandle(HDDEDATA h) { (void)h; return TRUE; }

EXPORT HDDEDATA WINAPI DdeNameService(DWORD inst, HSZ a, HSZ b, UINT cmd)
{
    (void)inst; (void)a; (void)b; (void)cmd;
    return (HDDEDATA)1;
}
