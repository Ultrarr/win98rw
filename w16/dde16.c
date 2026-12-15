/* DDE for 16-bit programs: the WM_DDE_* messages between 16-bit window
 * procedures and our 32-bit USER32 (their lParam is packed differently
 * and their memory handles are of another kind), and Win16's DDEML.DLL
 * on USER32's DDEML.
 * Specification: docs/cleanroom/dde.md, "16-bit programs".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include <dde.h>
#include <ddeml.h>

int w16_is_dde(u32 m) { return m >= WM_DDE_FIRST && m <= WM_DDE_LAST; }

/* ---------------------------------------------------------- messages */

/* A block that crossed: the 16-bit handle, its 32-bit copy (or the other
 * way round), who has to hear the answer and what the answer decides.
 * to16: the block went from a 32-bit poster to a 16-bit window. */
#define NX 48
enum { X_FREE, X_EXEC, X_DATA };
static struct xb {
    u8 kind, to16, release;
    u16 h16, item;
    HGLOBAL h32;
    HWND from, to;
} xb[NX];
static int xnext;

static struct xb *x_new(int kind, int to16, HWND from, HWND to)
{
    for (int n = 0; n < NX; n++) {
        struct xb *x = &xb[(xnext + n) % NX];
        if (x->kind == X_FREE) {
            memset(x, 0, sizeof *x);
            x->kind = (u8)kind;
            x->to16 = (u8)to16;
            x->from = from;
            x->to = to;
            return x;
        }
    }
    /* full: the oldest entry is of a conversation that never answered */
    struct xb *x = &xb[xnext];
    xnext = (xnext + 1) % NX;
    memset(x, 0, sizeof *x);
    x->kind = (u8)kind;
    x->to16 = (u8)to16;
    x->from = from;
    x->to = to;
    return x;
}

static HGLOBAL copy32(u16 h)
{
    u32 n = 0;
    void *p = w16_gmem(h, &n);
    if (!p)
        return NULL;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n);
    void *q = g ? GlobalLock(g) : NULL;
    if (q) {
        memcpy(q, p, n);
        GlobalUnlock(g);
    }
    return g;
}

static u16 copy16(HGLOBAL g)
{
    if (!g)
        return 0;
    SIZE_T n = GlobalSize(g);
    void *p = GlobalLock(g);
    if (!p)
        return 0;
    u16 h = w16_gcopy(p, (u32)n);
    GlobalUnlock(g);
    return h;
}

/* the first word of a DDEDATA, DDEPOKE or DDEADVISE: must the receiver
 * answer, and does a positive answer leave the block to the receiver */
static void flags_of(u32 m, u16 w, int *ack, int *release)
{
    switch (m) {
    case WM_DDE_DATA:
        *ack = !!(w & 0x8000);
        *release = !!(w & 0x2000);
        break;
    case WM_DDE_POKE:
        *ack = 1;
        *release = !!(w & 0x2000);
        break;
    default:                    /* WM_DDE_ADVISE: the server keeps or frees the options */
        *ack = 1;
        *release = 1;
    }
}

/* The answer to a block: who made the copy is its receiver on one side
 * and its poster on the other. Accepted: the original is ours to free
 * when the poster gave it away. Refused: the poster keeps the original
 * and the copy is ours. */
static void settle(struct xb *x, int ok)
{
    if (x->to16) {
        if (ok) {
            if (x->release && x->h32)
                GlobalFree(x->h32);
        } else if (x->h16) {
            w16_gfree(x->h16);
        }
    } else {
        if (ok) {
            if (x->release && x->h16)
                w16_gfree(x->h16);
        } else if (x->h32) {
            GlobalFree(x->h32);
        }
    }
    x->kind = X_FREE;
}

/* lParam of a WM_DDE_* message of 16-bit code, for USER32 */
u32 w16_dde_to32(HWND to, u16 m, u16 from16, u32 lp, int posted)
{
    HWND from = (HWND)(u32)from16;
    u16 lo = LOWORD(lp), hi = HIWORD(lp);
    switch (m) {
    case WM_DDE_ACK: {
        if (!posted)
            return lp;                  /* the answer to WM_DDE_INITIATE: two atoms */
        u32 val = hi;
        for (int i = 0; i < NX; i++) {
            struct xb *x = &xb[i];
            if (x->kind == X_EXEC && x->to16 && x->h16 == hi && x->to == from) {
                val = (u32)x->h32;      /* its poster frees it */
                w16_gfree(x->h16);
                x->kind = X_FREE;
                goto packed;
            }
        }
        for (int n = 0; n < NX; n++) {
            struct xb *x = &xb[(xnext + n) % NX];
            if (x->kind == X_DATA && x->to16 && x->item == hi && x->to == from && x->from == to) {
                settle(x, lo & 0x8000);
                break;
            }
        }
    packed:
        return (u32)U(LPARAM, PackDDElParam, (UINT, UINT_PTR, UINT_PTR), m, lo, val);
    }
    case WM_DDE_EXECUTE: {
        HGLOBAL g = copy32(hi);
        if (!g)
            return 0;
        struct xb *x = x_new(X_EXEC, 0, from, to);
        x->h16 = hi;
        x->h32 = g;
        return (u32)g;
    }
    case WM_DDE_DATA: case WM_DDE_POKE: case WM_DDE_ADVISE: {
        HGLOBAL g = NULL;
        if (lo) {
            u16 *p = (u16 *)w16_gmem(lo, NULL);
            g = copy32(lo);
            if (p && g) {
                int ack, release;
                flags_of(m, *p, &ack, &release);
                if (ack) {
                    struct xb *x = x_new(X_DATA, 0, from, to);
                    x->h16 = lo;
                    x->h32 = g;
                    x->item = hi;
                    x->release = (u8)release;
                } else if (release) {
                    w16_gfree(lo);      /* nobody answers: it is the receiver's now */
                }
            }
        }
        return (u32)U(LPARAM, PackDDElParam, (UINT, UINT_PTR, UINT_PTR), m, (UINT_PTR)g, hi);
    }
    }
    return lp;
}

/* lParam of a WM_DDE_* message from USER32, for a 16-bit procedure */
u32 w16_dde_to16(HWND to, u32 m, u32 from32, u32 lp)
{
    HWND from = (HWND)from32;
    UINT_PTR lo = 0, hi = 0;
    switch (m) {
    case WM_DDE_ACK: {
        U(BOOL, UnpackDDElParam, (UINT, LPARAM, PUINT_PTR, PUINT_PTR), m, (LPARAM)lp, &lo, &hi);
        U(BOOL, FreeDDElParam, (UINT, LPARAM), m, (LPARAM)lp);
        for (int i = 0; i < NX && hi > 0xFFFF; i++) {
            struct xb *x = &xb[i];
            if (x->kind == X_EXEC && !x->to16 && x->h32 == (HGLOBAL)hi && x->from == to) {
                hi = x->h16;            /* its poster frees it */
                GlobalFree(x->h32);
                x->kind = X_FREE;
                return MAKELONG(lo, hi);
            }
        }
        for (int n = 0; n < NX; n++) {
            struct xb *x = &xb[(xnext + n) % NX];
            if (x->kind == X_DATA && !x->to16 && x->item == (u16)hi && x->to == from && x->from == to) {
                settle(x, lo & 0x8000);
                break;
            }
        }
        return MAKELONG(lo, hi);
    }
    case WM_DDE_EXECUTE: {
        u16 h = copy16((HGLOBAL)lp);
        if (!h)
            return 0;
        struct xb *x = x_new(X_EXEC, 1, from, to);
        x->h16 = h;
        x->h32 = (HGLOBAL)lp;
        return MAKELONG(0, h);
    }
    case WM_DDE_DATA: case WM_DDE_POKE: case WM_DDE_ADVISE: {
        U(BOOL, UnpackDDElParam, (UINT, LPARAM, PUINT_PTR, PUINT_PTR), m, (LPARAM)lp, &lo, &hi);
        U(BOOL, FreeDDElParam, (UINT, LPARAM), m, (LPARAM)lp);
        u16 h = 0;
        if (lo) {
            h = copy16((HGLOBAL)lo);
            u16 *p = (u16 *)w16_gmem(h, NULL);
            if (p) {
                int ack, release;
                flags_of(m, *p, &ack, &release);
                if (ack) {
                    struct xb *x = x_new(X_DATA, 1, from, to);
                    x->h16 = h;
                    x->h32 = (HGLOBAL)lo;
                    x->item = (u16)hi;
                    x->release = (u8)release;
                } else if (release) {
                    GlobalFree((HGLOBAL)lo);
                }
            }
        }
        return MAKELONG(h, hi);
    }
    }
    return lp;
}

/* ------------------------------------------------------------- DDEML */

/* HCONV, HSZ, HDDEDATA and the instance are 32 bits wide in Win16 too
 * and pass as they are. A 16-bit callback is called through one of a
 * few 32-bit ones, one for each instance. */
#define NINST 8
static struct { DWORD inst; segptr cb; } insts[NINST];

static HDDEDATA call_cb(int i, UINT type, UINT fmt, HCONV conv, HSZ s1, HSZ s2, HDDEDATA data, ULONG_PTR d1,
                        ULONG_PTR d2)
{
    if (!insts[i].cb)
        return NULL;
    u8 cc[16];
    u16 sel = 0;
    if ((type == XTYP_CONNECT || type == XTYP_WILDCONNECT) && d1) {
        /* CONVCONTEXT with 16-bit cb, wFlags, wCountryID and iCodePage */
        const CONVCONTEXT *c = (const CONVCONTEXT *)d1;
        *(u16 *)cc = sizeof cc;
        *(u16 *)(cc + 2) = (u16)c->wFlags;
        *(u16 *)(cc + 4) = (u16)c->wCountryID;
        *(u16 *)(cc + 6) = (u16)c->iCodePage;
        *(u32 *)(cc + 8) = c->dwLangID;
        *(u32 *)(cc + 12) = c->dwSecurity;
        sel = w16_sel_new((u32)cc, sizeof cc - 1, 0);
        d1 = SEGPTR(sel, 0);
    }
    u32 v[6] = { (u32)conv, (u32)s1, (u32)s2, (u32)data, (u32)d1, (u32)d2 };
    u16 a[14] = { (u16)type, (u16)fmt };
    for (int k = 0; k < 6; k++) {
        a[2 + 2 * k] = (u16)(v[k] >> 16);
        a[3 + 2 * k] = (u16)v[k];
    }
    u32 r = w16_call(insts[i].cb, NULL, a, 14);
    if (sel)
        w16_sel_free(sel);
    return (HDDEDATA)r;
}

#define CB(n)                                                                                        \
    static HDDEDATA CALLBACK cb##n(UINT t, UINT f, HCONV c, HSZ a, HSZ b, HDDEDATA d, ULONG_PTR x,   \
                                   ULONG_PTR y)                                                      \
    { return call_cb(n, t, f, c, a, b, d, x, y); }
CB(0) CB(1) CB(2) CB(3) CB(4) CB(5) CB(6) CB(7)
static const PFNCALLBACK cbs[NINST] = { cb0, cb1, cb2, cb3, cb4, cb5, cb6, cb7 };

static void cc_from16(segptr p, CONVCONTEXT *c)
{
    const u8 *s = (const u8 *)w16_lin(p);
    memset(c, 0, sizeof *c);
    c->cb = sizeof *c;
    c->wFlags = *(const u16 *)(s + 2);
    c->wCountryID = *(const u16 *)(s + 4);
    c->iCodePage = *(const s16 *)(s + 6);
    c->dwLangID = *(const u32 *)(s + 8);
    c->dwSecurity = *(const u32 *)(s + 12);
}

/* DdeInitialize(LPDWORD inst, callback, afCmd, reserved) */
static u32 DdeInitialize16(struct w16frame *f)
{
    DWORD *pi = (DWORD *)P(f, 12);
    if (!pi)
        return DMLERR_INVALIDPARAMETER;
    int i;
    for (i = 0; i < NINST; i++)
        if (*pi ? insts[i].inst == *pi : !insts[i].inst && !insts[i].cb)
            break;
    if (i == NINST)
        return *pi ? DMLERR_INVALIDPARAMETER : DMLERR_SYS_ERROR;
    segptr old = insts[i].cb;
    insts[i].cb = D(f, 8);
    DWORD inst = *pi;
    /* callbacks during the call (registrations of other servers) wait:
     * the lock is ours */
    UINT r = U(UINT, DdeInitializeA, (LPDWORD, PFNCALLBACK, DWORD, DWORD), &inst, cbs[i], D(f, 4), 0);
    if (r != DMLERR_NO_ERROR) {
        insts[i].cb = old;
        return r;
    }
    insts[i].inst = inst;
    *pi = inst;
    return r;
}

static u32 DdeUninitialize16(struct w16frame *f)
{
    DWORD inst = D(f, 0);
    BOOL r = U(BOOL, DdeUninitialize, (DWORD), inst);
    for (int i = 0; i < NINST; i++)
        if (insts[i].inst == inst && inst) {
            insts[i].inst = 0;
            insts[i].cb = 0;
        }
    return (u16)r;
}

/* DdeConnectList(inst, service, topic, list, context) */
static u32 DdeConnectList16(struct w16frame *f)
{
    CONVCONTEXT c;
    if (D(f, 0))
        cc_from16(D(f, 0), &c);
    return (u32)U(HCONVLIST, DdeConnectList, (DWORD, HSZ, HSZ, HCONVLIST, PCONVCONTEXT), D(f, 16), (HSZ)D(f, 12),
                  (HSZ)D(f, 8), (HCONVLIST)D(f, 4), D(f, 0) ? &c : NULL);
}

static u32 DdeQueryNextServer16(struct w16frame *f)
{
    return (u32)U(HCONV, DdeQueryNextServer, (HCONVLIST, HCONV), (HCONVLIST)D(f, 4), (HCONV)D(f, 0));
}

static u32 DdeDisconnectList16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeDisconnectList, (HCONVLIST), (HCONVLIST)D(f, 0));
}

/* DdeConnect(inst, service, topic, context) */
static u32 DdeConnect16(struct w16frame *f)
{
    CONVCONTEXT c;
    if (D(f, 0))
        cc_from16(D(f, 0), &c);
    /* the server may be a 16-bit task that needs the lock to answer */
    int l = w16_lock_drop();
    HCONV h = U(HCONV, DdeConnect, (DWORD, HSZ, HSZ, PCONVCONTEXT), D(f, 12), (HSZ)D(f, 8), (HSZ)D(f, 4),
                D(f, 0) ? &c : NULL);
    w16_lock_take(l);
    return (u32)h;
}

static u32 DdeDisconnect16(struct w16frame *f) { return (u16)U(BOOL, DdeDisconnect, (HCONV), (HCONV)D(f, 0)); }

/* DdeQueryConvInfo(conv, transaction, CONVINFO FAR *): Win16's CONVINFO
 * has 16-bit wFmt, wType, wStatus, wConvst and wLastError, the 16-bit
 * CONVCONTEXT and no window handles */
static u32 DdeQueryConvInfo16(struct w16frame *f)
{
    CONVINFO ci;
    memset(&ci, 0, sizeof ci);
    ci.cb = sizeof ci;
    UINT r = U(UINT, DdeQueryConvInfo, (HCONV, DWORD, PCONVINFO), (HCONV)D(f, 8), D(f, 4), &ci);
    u8 *o = (u8 *)P(f, 0);
    if (!r || !o)
        return (u16)r;
    u8 t[58];
    u32 cb = *(u32 *)o;
    *(u32 *)t = cb;
    *(u32 *)(t + 4) = (u32)ci.hUser;
    *(u32 *)(t + 8) = (u32)ci.hConvPartner;
    *(u32 *)(t + 12) = (u32)ci.hszSvcPartner;
    *(u32 *)(t + 16) = (u32)ci.hszServiceReq;
    *(u32 *)(t + 20) = (u32)ci.hszTopic;
    *(u32 *)(t + 24) = (u32)ci.hszItem;
    *(u16 *)(t + 28) = (u16)ci.wFmt;
    *(u16 *)(t + 30) = (u16)ci.wType;
    *(u16 *)(t + 32) = (u16)ci.wStatus;
    *(u16 *)(t + 34) = (u16)ci.wConvst;
    *(u16 *)(t + 36) = (u16)ci.wLastError;
    *(u32 *)(t + 38) = (u32)ci.hConvList;
    *(u16 *)(t + 42) = 16;
    *(u16 *)(t + 44) = (u16)ci.ConvCtxt.wFlags;
    *(u16 *)(t + 46) = (u16)ci.ConvCtxt.wCountryID;
    *(u16 *)(t + 48) = (u16)ci.ConvCtxt.iCodePage;
    *(u32 *)(t + 50) = ci.ConvCtxt.dwLangID;
    *(u32 *)(t + 54) = ci.ConvCtxt.dwSecurity;
    if (cb > sizeof t)
        cb = sizeof t;
    if (cb > 4)
        memcpy(o + 4, t + 4, cb - 4);
    return (u16)cb;
}

static u32 DdeSetUserHandle16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeSetUserHandle, (HCONV, DWORD, DWORD_PTR), (HCONV)D(f, 8), D(f, 4), D(f, 0));
}

/* DdeClientTransaction(data, size, conv, item, format, type, timeout,
 * LPDWORD result): data is a data handle when size is -1 */
static u32 DdeClientTransaction16(struct w16frame *f)
{
    DWORD res = 0;
    u32 size = D(f, 20);
    void *data = size == 0xFFFFFFFFu ? (void *)D(f, 24) : w16_lin(D(f, 24));
    /* a synchronous transaction waits for the partner, which may be a
     * 16-bit task that needs the lock to answer */
    int l = w16_lock_drop();
    HDDEDATA h = U(HDDEDATA, DdeClientTransaction, (LPBYTE, DWORD, HCONV, HSZ, UINT, UINT, DWORD, LPDWORD),
                   (LPBYTE)data, size, (HCONV)D(f, 16), (HSZ)D(f, 12), A(f, 10), A(f, 8), D(f, 4), &res);
    w16_lock_take(l);
    DWORD *pr = (DWORD *)P(f, 0);
    if (pr)
        *pr = res;
    return (u32)h;
}

static u32 DdeAbandonTransaction16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeAbandonTransaction, (DWORD, HCONV, DWORD), D(f, 8), (HCONV)D(f, 4), D(f, 0));
}

static u32 DdePostAdvise16(struct w16frame *f)
{
    return (u16)U(BOOL, DdePostAdvise, (DWORD, HSZ, HSZ), D(f, 8), (HSZ)D(f, 4), (HSZ)D(f, 0));
}

/* DdeCreateDataHandle(inst, source, size, offset, item, format, flags) */
static u32 DdeCreateDataHandle16(struct w16frame *f)
{
    return (u32)U(HDDEDATA, DdeCreateDataHandle, (DWORD, LPBYTE, DWORD, DWORD, HSZ, UINT, UINT), D(f, 20),
                  (LPBYTE)P(f, 16), D(f, 12), D(f, 8), (HSZ)D(f, 4), A(f, 2), A(f, 0));
}

static u32 DdeAddData16(struct w16frame *f)
{
    return (u32)U(HDDEDATA, DdeAddData, (HDDEDATA, LPBYTE, DWORD, DWORD), (HDDEDATA)D(f, 12), (LPBYTE)P(f, 8),
                  D(f, 4), D(f, 0));
}

static u32 DdeGetData16(struct w16frame *f)
{
    return U(DWORD, DdeGetData, (HDDEDATA, LPBYTE, DWORD, DWORD), (HDDEDATA)D(f, 12), (LPBYTE)P(f, 8), D(f, 4),
             D(f, 0));
}

/* DdeAccessData gives a 16:16 pointer: selectors over the data until
 * DdeUnaccessData or DdeFreeDataHandle */
#define NACC 16
static struct { HDDEDATA h; u16 sel, tiles; } acc[NACC];

static void acc_drop(HDDEDATA h)
{
    for (int i = 0; i < NACC; i++)
        if (acc[i].sel && acc[i].h == h) {
            for (u32 t = 0; t < acc[i].tiles; t++)
                w16_sel_free((u16)(acc[i].sel + 8 * t));
            acc[i].sel = 0;
        }
}

static u32 DdeAccessData16(struct w16frame *f)
{
    HDDEDATA h = (HDDEDATA)D(f, 4);
    DWORD n = 0;
    LPBYTE p = U(LPBYTE, DdeAccessData, (HDDEDATA, LPDWORD), h, &n);
    DWORD *pn = (DWORD *)P(f, 0);
    if (pn)
        *pn = n;
    if (!p)
        return 0;
    for (int i = 0; i < NACC; i++)
        if (acc[i].sel && acc[i].h == h)
            return SEGPTR(acc[i].sel, 0);
    for (int i = 0; i < NACC; i++)
        if (!acc[i].sel) {
            u32 tiles = n ? (n + 0xFFFF) >> 16 : 1;
            u16 sel = tiles > 1 ? w16_sel_tiles((u32)p, n, tiles) : w16_sel_new((u32)p, n ? n - 1 : 0, 0);
            if (!sel)
                break;
            acc[i].h = h;
            acc[i].sel = sel;
            acc[i].tiles = (u16)tiles;
            return SEGPTR(sel, 0);
        }
    U(BOOL, DdeUnaccessData, (HDDEDATA), h);
    return 0;
}

static u32 DdeUnaccessData16(struct w16frame *f)
{
    HDDEDATA h = (HDDEDATA)D(f, 0);
    acc_drop(h);
    return (u16)U(BOOL, DdeUnaccessData, (HDDEDATA), h);
}

static u32 DdeFreeDataHandle16(struct w16frame *f)
{
    HDDEDATA h = (HDDEDATA)D(f, 0);
    acc_drop(h);
    return (u16)U(BOOL, DdeFreeDataHandle, (HDDEDATA), h);
}

static u32 DdeGetLastError16(struct w16frame *f) { return (u16)U(UINT, DdeGetLastError, (DWORD), D(f, 0)); }

/* DdeCreateStringHandle(inst, string, code page) */
static u32 DdeCreateStringHandle16(struct w16frame *f)
{
    return (u32)U(HSZ, DdeCreateStringHandleA, (DWORD, LPCSTR, int), D(f, 6), P(f, 2), CP_WINANSI);
}

static u32 DdeFreeStringHandle16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeFreeStringHandle, (DWORD, HSZ), D(f, 4), (HSZ)D(f, 0));
}

/* DdeQueryString(inst, hsz, buffer, DWORD size, code page) */
static u32 DdeQueryString16(struct w16frame *f)
{
    return U(DWORD, DdeQueryStringA, (DWORD, HSZ, LPSTR, DWORD, int), D(f, 14), (HSZ)D(f, 10), P(f, 6), D(f, 2),
             CP_WINANSI);
}

static u32 DdeKeepStringHandle16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeKeepStringHandle, (DWORD, HSZ), D(f, 4), (HSZ)D(f, 0));
}

static u32 DdeEnableCallback16(struct w16frame *f)
{
    return (u16)U(BOOL, DdeEnableCallback, (DWORD, HCONV, UINT), D(f, 6), (HCONV)D(f, 2), A(f, 0));
}

static u32 DdeNameService16(struct w16frame *f)
{
    return (u32)U(HDDEDATA, DdeNameService, (DWORD, HSZ, HSZ, UINT), D(f, 10), (HSZ)D(f, 6), (HSZ)D(f, 2), A(f, 0));
}

static u32 DdeCmpStringHandles16(struct w16frame *f)
{
    return (u16)U(int, DdeCmpStringHandles, (HSZ, HSZ), (HSZ)D(f, 4), (HSZ)D(f, 0));
}

static u32 DdeReconnect16(struct w16frame *f) { return (u32)U(HCONV, DdeReconnect, (HCONV), (HCONV)D(f, 0)); }

static const struct w16entry ddeml_e[] = {
    { 2, 16, "DdeInitialize", DdeInitialize16, 0 },
    { 3, 4, "DdeUninitialize", DdeUninitialize16, 0 },
    { 4, 20, "DdeConnectList", DdeConnectList16, 0 },
    { 5, 8, "DdeQueryNextServer", DdeQueryNextServer16, 0 },
    { 6, 4, "DdeDisconnectList", DdeDisconnectList16, 0 },
    { 7, 16, "DdeConnect", DdeConnect16, 0 },
    { 8, 4, "DdeDisconnect", DdeDisconnect16, 0 },
    { 9, 12, "DdeQueryConvInfo", DdeQueryConvInfo16, 0 },
    { 10, 12, "DdeSetUserHandle", DdeSetUserHandle16, 0 },
    { 11, 28, "DdeClientTransaction", DdeClientTransaction16, 0 },
    { 12, 12, "DdeAbandonTransaction", DdeAbandonTransaction16, 0 },
    { 13, 12, "DdePostAdvise", DdePostAdvise16, 0 },
    { 14, 24, "DdeCreateDataHandle", DdeCreateDataHandle16, 0 },
    { 15, 16, "DdeAddData", DdeAddData16, 0 },
    { 16, 16, "DdeGetData", DdeGetData16, 0 },
    { 17, 8, "DdeAccessData", DdeAccessData16, 0 },
    { 18, 4, "DdeUnaccessData", DdeUnaccessData16, 0 },
    { 19, 4, "DdeFreeDataHandle", DdeFreeDataHandle16, 0 },
    { 20, 4, "DdeGetLastError", DdeGetLastError16, 0 },
    { 21, 10, "DdeCreateStringHandle", DdeCreateStringHandle16, 0 },
    { 22, 8, "DdeFreeStringHandle", DdeFreeStringHandle16, 0 },
    { 23, 18, "DdeQueryString", DdeQueryString16, 0 },
    { 24, 8, "DdeKeepStringHandle", DdeKeepStringHandle16, 0 },
    { 26, 10, "DdeEnableCallback", DdeEnableCallback16, 0 },
    { 27, 14, "DdeNameService", DdeNameService16, 0 },
    { 36, 8, "DdeCmpStringHandles", DdeCmpStringHandles16, 0 },
    { 37, 4, "DdeReconnect", DdeReconnect16, 0 },
};
const struct w16builtin w16_ddeml = { "DDEML", ddeml_e, sizeof ddeml_e / sizeof ddeml_e[0] };
