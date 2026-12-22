/* DDEML for win98rw: the DDE management library that Windows 98 has in
 * USER32, written from the SDK's description of its functions and of the
 * DDE message protocol (docs/cleanroom/dde.md).
 *
 * Everything goes over WM_DDE_* messages between hidden windows, as the
 * protocol says, so a DDEML client finds a server that answers the
 * messages by hand and the other way round:
 *
 *   - each instance (DdeInitialize) has one top-level window, the event
 *     window: it hears WM_DDE_INITIATE for the instance's service names
 *     and the registrations of other instances;
 *   - each conversation has a window of its own on either side, a child
 *     of the event window. A message is told apart by its window and the
 *     partner's window in wParam.
 *
 * A string handle is an atom of the process's local table; on the way to
 * the partner it becomes a global atom, as the protocol wants. A data
 * handle is an object of ours; on the way it becomes global memory with
 * the protocol's four-byte header (dde.c copies that to the other
 * process).
 *
 * USER32's data is one copy for all processes: instances and
 * conversations of all of them are in these lists, each used only by its
 * own thread.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include <dde.h>
#include <ddeml.h>
#include "ddepriv.h"

#define WM_DDEML_REGISTER (WM_USER + 0x200)     /* wParam: the name's global atom, lParam: the server's event window */
#define WM_DDEML_UNREGISTER (WM_USER + 0x201)
#define WM_DDEML_REPLAY (WM_USER + 0x202)       /* messages held back are due */

#define ACK_OK 0x8000u                          /* DDEACK.fAck */
#define ACK_BUSY 0x4000u                        /* DDEACK.fBusy */
#define D_ACKREQ 0x8000u                        /* DDEDATA / DDEADVISE.fAckReq */
#define D_DEFER 0x4000u                         /* DDEADVISE.fDeferUpd */
#define D_RELEASE 0x2000u                       /* DDEDATA / DDEPOKE.fRelease */
#define D_RESPONSE 0x1000u                      /* DDEDATA.fResponse */
#define DISCONNECT_MS 2000                      /* how long DdeDisconnect waits for the partner's WM_DDE_TERMINATE */

struct dinst;
struct dhsz { struct dhsz *next; ATOM a; int n; };
#define DATA_MAGIC 0x54414444u
struct ddata {
    u32 magic;
    struct ddata *next;
    struct dinst *inst;
    UINT fmt, flags;
    u32 size;
    u8 *p;
};
struct dlink { struct dlink *next; HSZ item; UINT fmt, flags; };    /* flags: XTYPF_NODATA, XTYPF_ACKREQ */
struct dxact {
    struct dxact *next;
    DWORD id;
    UINT type, fmt, flags;
    HSZ item;
    ATOM aitem;                     /* the item's global atom as posted */
    HGLOBAL mem;                    /* ours to free: the commands, or what the server did not take */
    int sync, done, abandoned, dead;
    HDDEDATA result;
    UINT status;
    DWORD_PTR user;
};
struct dname { struct dname *next; char name[1]; };
struct ddefer { struct ddefer *next; HWND h; UINT m; WPARAM wp; LPARAM lp; };
struct dlist;
struct dconv {
    struct dconv *next;
    struct dinst *inst;
    HCONV h;
    int client;
    HWND wnd, partner;
    HSZ service, service_req, topic;
    CONVCONTEXT cc;
    DWORD_PTR user;
    UINT status, err;
    struct dlink *links;
    struct dxact *xacts;
    struct dlist *list;
    int term_sent, term_got;
    int blocked;                    /* EC_DISABLE; 2: again after the next callback (EC_ENABLEONE) */
    int busy;                       /* a synchronous transaction is waiting */
    int shared_wnd;                 /* the window is a list's: not destroyed with the conversation */
};
#define LIST_MAGIC 0x54534c44u
struct dlist { u32 magic; struct dlist *next; struct dinst *inst; HWND wnd; int n; HCONV h[1]; };
#define MAX_INIT 16
struct dinst {
    struct dinst *next;
    DWORD id, pid, tid;
    PFNCALLBACK cb;
    DWORD cmd;
    UINT err;
    int unicode;
    HWND event;
    struct dname *names;
    int filter;
    struct dhsz *hszs;
    struct ddata *datas;
    struct dconv *convs;
    struct ddefer *defer;
    struct dlist *lists;
    int blocked;                    /* DdeEnableCallback(hConv 0) */
    int in_cb, dead;
    DWORD xid;
    /* a connection being made */
    HWND init_wnd;
    CONVCONTEXT init_cc;
    int init_n;
    struct { HWND server; ATOM svc, topic; } init[MAX_INIT];
};

static struct dinst *insts;
static DWORD inst_seq;
#define MAX_CONV 512
static struct dconv *convs[MAX_CONV];
static u16 conv_gen[MAX_CONV];
static int conv_top;                /* no conversation at or above this slot has ever been */

static LRESULT WINAPI event_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
static LRESULT WINAPI conv_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
static void conv_free(struct dconv *c, int local);

static struct dinst *inst_get(DWORD id)
{
    for (struct dinst *i = insts; id && i; i = i->next)
        if (i->id == id && i->tid == MET() && !i->dead)
            return i;
    return NULL;
}

/* an error with no valid instance to keep it: every instance of the thread gets it */
static void thread_err(UINT e)
{
    for (struct dinst *i = insts; i; i = i->next)
        if (i->tid == MET())
            i->err = e;
}

static struct dconv *conv_get(HCONV h)
{
    u32 idx = ((u32)(UINT_PTR)h & 0xFFFF) - 1;
    return h && idx < MAX_CONV && convs[idx] && convs[idx]->h == h ? convs[idx] : NULL;
}
static struct dconv *conv_mine(HCONV h)
{
    struct dconv *c = conv_get(h);
    return c && c->inst->tid == MET() && !c->inst->dead ? c : NULL;
}

/* the instance that window h (an event window or a conversation's) belongs to */
static struct dinst *inst_of_window(HWND h)
{
    if (!h)
        return NULL;
    for (struct dinst *i = insts; i; i = i->next) {
        if (i->event == h || i->init_wnd == h)
            return i;
        for (struct dconv *c = i->convs; c; c = c->next)
            if (c->wnd == h)
                return i;
    }
    return NULL;
}

static void classes(void)
{
    static int done;
    if (done)
        return;
    wnd_init();
    register_builtin("DDEMLEvent", event_proc, 0, 0, NULL);
    register_builtin("DDEMLAnsiClient", conv_proc, 0, 0, NULL);
    register_builtin("DDEMLAnsiServer", conv_proc, 0, 0, NULL);
    done = 1;
}

/* ------------------------------------------------------ string handles */

static int hsz_name(HSZ h, char *b, int n)
{
    b[0] = 0;
    return h ? (int)GetAtomNameA((ATOM)(UINT_PTR)h, b, n) : 0;
}
static HSZ hsz_of_name(const char *s) { return s && *s ? (HSZ)(UINT_PTR)AddAtomA(s) : 0; }
static void hsz_free(HSZ h) { if (h) DeleteAtom((ATOM)(UINT_PTR)h); }
static HSZ hsz_dup(HSZ h)
{
    char b[256];
    return hsz_name(h, b, sizeof b) ? hsz_of_name(b) : 0;
}
/* a string handle for a global atom of a message (0: none) */
static HSZ hsz_of_gatom(ATOM g)
{
    char b[256];
    return g && GlobalGetAtomNameA(g, b, sizeof b) ? hsz_of_name(b) : 0;
}
/* a new global atom for a string handle (0: none) */
static ATOM gatom_of_hsz(HSZ h)
{
    char b[256];
    return hsz_name(h, b, sizeof b) ? GlobalAddAtomA(b) : 0;
}
static int hsz_same_gatom(HSZ h, ATOM g)
{
    char a[256], b[256];
    if (!h || !g)
        return !h && !g;
    return hsz_name(h, a, sizeof a) && GlobalGetAtomNameA(g, b, sizeof b) && !stricmp_(a, b);
}

/* what the instance made or kept, to give back when it ends */
static void hsz_track(struct dinst *i, HSZ h, int d)
{
    ATOM a = (ATOM)(UINT_PTR)h;
    for (struct dhsz **pp = &i->hszs; *pp; pp = &(*pp)->next)
        if ((*pp)->a == a) {
            struct dhsz *t = *pp;
            t->n += d;
            if (t->n <= 0) {
                *pp = t->next;
                mem_free(t);
            }
            return;
        }
    if (d > 0) {
        struct dhsz *t = mem_alloc(sizeof *t);
        if (t) {
            t->a = a;
            t->n = d;
            t->next = i->hszs;
            i->hszs = t;
        }
    }
}
static int hsz_tracked(struct dinst *i, HSZ h)
{
    for (struct dhsz *t = i->hszs; t; t = t->next)
        if (t->a == (ATOM)(UINT_PTR)h)
            return t->n;
    return 0;
}

/* the code page says what s is: CP_WINANSI bytes, CP_WINUNICODE wide
 * characters; 0 is the kind of the function called */
static HSZ create_hsz(DWORD id, const void *s, int cp, int wide)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (!cp)
        cp = wide ? CP_WINUNICODE : CP_WINANSI;
    char b[256];
    b[0] = 0;
    if (cp == CP_WINUNICODE) {
        if (s && !WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)s, -1, b, sizeof b, NULL, NULL))
            b[sizeof b - 1] = 0;
    } else if (cp == CP_WINANSI) {
        if (s)
            strncpy_(b, (const char *)s, sizeof b);
    } else {
        i->err = DMLERR_INVALIDPARAMETER;
        return 0;
    }
    if (!b[0])
        return 0;
    HSZ h = hsz_of_name(b);
    if (!h) {
        i->err = DMLERR_SYS_ERROR;
        return 0;
    }
    hsz_track(i, h, 1);
    return h;
}
EXPORT HSZ WINAPI DdeCreateStringHandleA(DWORD id, LPCSTR s, int cp) { return create_hsz(id, s, cp, 0); }
EXPORT HSZ WINAPI DdeCreateStringHandleW(DWORD id, LPCWSTR s, int cp) { return create_hsz(id, s, cp, 1); }

/* the number of characters, without the ending zero; buf of max
 * characters gets as much as fits. No handle is the empty string, whose
 * length Windows gives as 1. */
static DWORD query_hsz(DWORD id, HSZ h, void *buf, DWORD max, int cp, int wide)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (!cp)
        cp = wide ? CP_WINUNICODE : CP_WINANSI;
    char b[256];
    DWORD n = (DWORD)hsz_name(h, b, sizeof b);
    if (!h)
        n = 1;
    else if (!n) {
        i->err = DMLERR_INVALIDPARAMETER;
        return 0;
    }
    if (cp == CP_WINUNICODE) {
        WCHAR w[256];
        int wn = MultiByteToWideChar(CP_ACP, 0, b, -1, w, 256);
        if (h)
            n = wn > 0 ? (DWORD)wn - 1 : 0;
        if (buf && max) {
            DWORD k = n < max - 1 ? n : max - 1;
            if (!h)
                k = 0;
            memcpy(buf, w, k * sizeof(WCHAR));
            ((WCHAR *)buf)[k] = 0;
            if (h)
                n = k;
        }
    } else if (buf && max) {
        strncpy_((char *)buf, b, max);
        if (h && n > max - 1)
            n = max - 1;
    }
    return n;
}
EXPORT DWORD WINAPI DdeQueryStringA(DWORD id, HSZ h, LPSTR s, DWORD n, int cp) { return query_hsz(id, h, s, n, cp, 0); }
EXPORT DWORD WINAPI DdeQueryStringW(DWORD id, HSZ h, LPWSTR s, DWORD n, int cp) { return query_hsz(id, h, s, n, cp, 1); }

EXPORT BOOL WINAPI DdeFreeStringHandle(DWORD id, HSZ h)
{
    struct dinst *i = inst_get(id);
    char b[4];
    if (!i || !h || !GetAtomNameA((ATOM)(UINT_PTR)h, b, sizeof b))
        return FALSE;
    if (hsz_tracked(i, h)) {        /* a handle of a callback that was not kept is not ours to free */
        hsz_track(i, h, -1);
        hsz_free(h);
    }
    return TRUE;
}

EXPORT BOOL WINAPI DdeKeepStringHandle(DWORD id, HSZ h)
{
    struct dinst *i = inst_get(id);
    HSZ k = i ? hsz_dup(h) : 0;
    if (!k)
        return FALSE;
    hsz_track(i, k, 1);
    return TRUE;
}

EXPORT int WINAPI DdeCmpStringHandles(HSZ a, HSZ b)
{
    char x[256], y[256];
    if (a == b)
        return 0;
    hsz_name(a, x, sizeof x);
    hsz_name(b, y, sizeof y);
    int r = stricmp_(x, y);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}

/* -------------------------------------------------------- data handles */

static struct ddata *data_get(HDDEDATA h)
{
    u32 v = (u32)(UINT_PTR)h;
    if (v < 0xB8000000u || v > 0xBFFFFFF0u || IsBadReadPtr((void *)h, sizeof(struct ddata)))
        return NULL;
    struct ddata *d = (struct ddata *)h;
    return d->magic == DATA_MAGIC ? d : NULL;
}

static HDDEDATA data_new(struct dinst *i, const void *src, u32 n, u32 off, UINT fmt, UINT flags)
{
    struct ddata *d = mem_alloc(sizeof *d);
    u8 *p = d ? mem_alloc(n + off) : NULL;
    if (!p) {
        mem_free(d);
        return 0;
    }
    if (src && n)
        memcpy(p + off, src, n);
    d->magic = DATA_MAGIC;
    d->inst = i;
    d->fmt = fmt;
    d->flags = flags;
    d->size = n + off;
    d->p = p;
    d->next = i->datas;
    i->datas = d;
    return (HDDEDATA)d;
}

static void data_free(struct ddata *d)
{
    for (struct ddata **pp = &d->inst->datas; *pp; pp = &(*pp)->next)
        if (*pp == d) {
            *pp = d->next;
            break;
        }
    d->magic = 0;
    mem_free(d->p);
    mem_free(d);
}
/* a handle the program gave to DDEML (a callback's answer): DDEML's to free */
static void data_given(HDDEDATA h)
{
    struct ddata *d = data_get(h);
    if (d && !(d->flags & HDATA_APPOWNED))
        data_free(d);
}

EXPORT HDDEDATA WINAPI DdeCreateDataHandle(DWORD id, LPBYTE src, DWORD n, DWORD off, HSZ item, UINT fmt, UINT cmd)
{
    (void)item;
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    HDDEDATA h = data_new(i, src, n, off, fmt, cmd & HDATA_APPOWNED);
    if (!h)
        i->err = DMLERR_MEMORY_ERROR;
    return h;
}

EXPORT HDDEDATA WINAPI DdeAddData(HDDEDATA h, LPBYTE src, DWORD n, DWORD off)
{
    struct ddata *d = data_get(h);
    if (!d) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (off + n > d->size) {
        u8 *p = mem_alloc(off + n);
        if (!p) {
            d->inst->err = DMLERR_MEMORY_ERROR;
            return 0;
        }
        memcpy(p, d->p, d->size);
        mem_free(d->p);
        d->p = p;
        d->size = off + n;
    }
    if (src && n)
        memcpy(d->p + off, src, n);
    return h;
}

EXPORT DWORD WINAPI DdeGetData(HDDEDATA h, LPBYTE dst, DWORD max, DWORD off)
{
    struct ddata *d = data_get(h);
    if (!d) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (!dst)
        return d->size;
    if (off >= d->size)
        return 0;
    DWORD n = d->size - off < max ? d->size - off : max;
    memcpy(dst, d->p + off, n);
    return n;
}

EXPORT LPBYTE WINAPI DdeAccessData(HDDEDATA h, LPDWORD n)
{
    struct ddata *d = data_get(h);
    if (!d) {
        thread_err(DMLERR_INVALIDPARAMETER);
        if (n)
            *n = 0;
        return NULL;
    }
    if (n)
        *n = d->size;
    return d->p;
}

EXPORT BOOL WINAPI DdeUnaccessData(HDDEDATA h)
{
    if (data_get(h))
        return TRUE;
    thread_err(DMLERR_INVALIDPARAMETER);
    return FALSE;
}

EXPORT BOOL WINAPI DdeFreeDataHandle(HDDEDATA h)
{
    struct ddata *d = data_get(h);
    if (d)
        data_free(d);
    return d || !h || h == (HDDEDATA)TRUE;
}

/* global memory for a message: a header word of flags, the format, the bytes */
static HGLOBAL global_of(const void *bytes, u32 n, UINT flags, UINT fmt)
{
    u8 *g = (u8 *)GlobalAlloc(GMEM_DDESHARE, 4 + n);
    if (!g)
        return NULL;
    *(WORD *)g = (WORD)flags;
    *(WORD *)(g + 2) = (WORD)fmt;
    if (n)
        memcpy(g + 4, bytes, n);
    return (HGLOBAL)g;
}

/* h is global memory of this process with a DDE header */
static int global_ok(HGLOBAL h, u32 *n)
{
    SIZE_T size = IS_PRIVATE(h) ? GlobalSize(h) : (SIZE_T)-1;
    if (size == (SIZE_T)-1 || size < 4)
        return 0;
    *n = (u32)size - 4;
    return 1;
}

/* ------------------------------------------------------------ instances */

static void seterr(struct dconv *c, UINT e)
{
    c->err = e;
    c->inst->err = e;
}

static HDDEDATA call(struct dinst *i, UINT type, UINT fmt, HCONV hc, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1,
                     ULONG_PTR d2)
{
    if (!i->cb || i->dead)
        return 0;
    i->in_cb++;
    HDDEDATA r = i->cb(type, fmt, hc, h1, h2, d, d1, d2);
    i->in_cb--;
    return r;
}

static void inst_free(struct dinst *i)
{
    for (struct dinst **pp = &insts; *pp; pp = &(*pp)->next)
        if (*pp == i) {
            *pp = i->next;
            break;
        }
    mem_free(i);
}

static UINT initialize(LPDWORD id, PFNCALLBACK cb, DWORD cmd, DWORD res, int unicode)
{
    if (!id || res)
        return DMLERR_INVALIDPARAMETER;
    if (cmd & APPCMD_CLIENTONLY)
        cmd |= CBF_FAIL_ALLSVRXACTIONS;
    if (*id) {                      /* an instance again: its filters change */
        struct dinst *i = inst_get(*id);
        if (!i)
            return DMLERR_INVALIDPARAMETER;
        i->cmd = cmd;
        return DMLERR_NO_ERROR;
    }
    classes();
    struct dinst *i = mem_alloc(sizeof *i);
    if (!i)
        return DMLERR_SYS_ERROR;
    i->pid = ME();
    i->tid = MET();
    i->cb = cb;
    i->cmd = cmd;
    i->unicode = unicode;
    i->filter = 1;
    i->event = CreateWindowExA(0, "DDEMLEvent", "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL);
    if (!i->event) {
        mem_free(i);
        return DMLERR_SYS_ERROR;
    }
    if (!(++inst_seq & 0x7FFF))
        inst_seq++;
    i->id = ((inst_seq & 0x7FFF) << 16) | 0x0DDE;
    i->next = insts;
    insts = i;
    *id = i->id;
    return DMLERR_NO_ERROR;
}
EXPORT UINT WINAPI DdeInitializeA(LPDWORD id, PFNCALLBACK cb, DWORD cmd, DWORD res) { return initialize(id, cb, cmd, res, 0); }
EXPORT UINT WINAPI DdeInitializeW(LPDWORD id, PFNCALLBACK cb, DWORD cmd, DWORD res) { return initialize(id, cb, cmd, res, 1); }

EXPORT UINT WINAPI DdeGetLastError(DWORD id)
{
    struct dinst *i = inst_get(id);
    if (!i)
        return DMLERR_INVALIDPARAMETER;
    UINT e = i->err;
    i->err = DMLERR_NO_ERROR;
    return e;
}

/* --------------------------------------------------------- conversations */

static struct dconv *conv_new(struct dinst *i, int client, HWND wnd, HWND partner)
{
    int idx = 0;
    while (idx < MAX_CONV && convs[idx])
        idx++;
    struct dconv *c = idx < MAX_CONV ? mem_alloc(sizeof *c) : NULL;
    if (!c)
        return NULL;
    if (!(++conv_gen[idx] & 0x7FFF))
        conv_gen[idx] = 1;
    c->h = (HCONV)(UINT_PTR)(((u32)(conv_gen[idx] & 0x7FFF) << 16) | (u32)(idx + 1));
    convs[idx] = c;
    if (idx >= conv_top)
        conv_top = idx + 1;
    c->inst = i;
    c->client = client;
    c->wnd = wnd;
    c->partner = partner;
    c->cc.cb = sizeof c->cc;
    c->cc.iCodePage = i->unicode ? CP_WINUNICODE : CP_WINANSI;
    c->status = ST_CONNECTED | (client ? ST_CLIENT : 0);
    struct dinst *pi = inst_of_window(partner);
    if (pi)
        c->status |= ST_ISLOCAL | (pi == i ? ST_ISSELF : 0);
    c->next = i->convs;
    i->convs = c;
    return c;
}

static struct dconv *conv_of(HWND wnd, HWND partner)
{
    for (int k = 0; partner && k < MAX_CONV; k++)
        if (convs[k] && convs[k]->wnd == wnd && convs[k]->partner == partner)
            return convs[k];
    return NULL;
}

/* the conversation at the other end, when it is DDEML's too */
static struct dconv *conv_partner(struct dconv *c) { return conv_of(c->partner, c->wnd); }

static void xact_free(struct dxact *x, int local)
{
    if (local) {
        if (x->mem)
            GlobalFree(x->mem);
        hsz_free(x->item);
        data_given(x->result);
    }
    mem_free(x);
}

/* local: called by the conversation's own process (its atoms and global
 * memory can be given back) */
static void conv_free(struct dconv *c, int local)
{
    struct dinst *i = c->inst;
    for (struct dconv **pp = &i->convs; *pp; pp = &(*pp)->next)
        if (*pp == c) {
            *pp = c->next;
            break;
        }
    for (struct ddefer **pp = &i->defer; *pp; ) {
        struct ddefer *d = *pp;
        if (d->h == c->wnd && (HWND)d->wp == c->partner) {
            *pp = d->next;
            mem_free(d);
        } else {
            pp = &d->next;
        }
    }
    while (c->links) {
        struct dlink *l = c->links;
        c->links = l->next;
        if (local)
            hsz_free(l->item);
        mem_free(l);
    }
    for (struct dxact *x = c->xacts, *n; x; x = n) {
        n = x->next;
        if (x->sync && !x->done)    /* its DdeClientTransaction still waits: it frees it */
            x->dead = 1;
        else
            xact_free(x, local);
    }
    if (local) {
        hsz_free(c->service);
        hsz_free(c->service_req);
        hsz_free(c->topic);
        if (c->wnd && !c->shared_wnd)
            DestroyWindow(c->wnd);
    }
    convs[((u32)(UINT_PTR)c->h & 0xFFFF) - 1] = NULL;
    c->h = 0;
    mem_free(c);
}

/* post a message of the conversation; the pack is freed if it cannot go */
static int cpost(struct dconv *c, UINT m, UINT_PTR lo, UINT_PTR hi)
{
    LPARAM lp = PackDDElParam(m, lo, hi);
    if (PostMessageA(c->partner, m, (WPARAM)c->wnd, lp))
        return 1;
    FreeDDElParam(m, lp);
    return 0;
}

/* the partner is in another process: what we post there is copied */
static int remote(struct dconv *c)
{
    DWORD pid = 0;
    return GetWindowThreadProcessId(c->partner, &pid) && pid != ME();
}

/* post memory the receiver is to free (fRelease). It gets a copy when it
 * is in another process, so ours is freed here; if the post fails too. */
static int cpost_mem(struct dconv *c, UINT m, HGLOBAL mem, ATOM item)
{
    int ok = cpost(c, m, (UINT_PTR)mem, item);
    if (mem && (!ok || remote(c)))
        GlobalFree(mem);
    if (!ok && item)
        GlobalDeleteAtom(item);
    return ok;
}

static void terminate(struct dconv *c)
{
    if (!c->term_sent && IsWindow(c->partner))
        PostMessageA(c->partner, WM_DDE_TERMINATE, (WPARAM)c->wnd, 0);
    c->term_sent = 1;
    c->status &= ~(UINT)(ST_CONNECTED | ST_ADVISE);
    c->status |= ST_TERMINATED;
}

/* ------------------------------------------------- held back messages */

static int held(struct dconv *c) { return c->blocked == 1 || c->inst->blocked == 1; }

static void defer(struct dinst *i, HWND h, UINT m, WPARAM wp, LPARAM lp, int front)
{
    struct ddefer *d = mem_alloc(sizeof *d);
    if (!d)
        return;
    d->h = h; d->m = m; d->wp = wp; d->lp = lp;
    if (front) {
        d->next = i->defer;
        i->defer = d;
    } else {
        struct ddefer **pp = &i->defer;
        while (*pp)
            pp = &(*pp)->next;
        *pp = d;
    }
}

static void conv_message(struct dconv *c, UINT m, LPARAM lp);

/* give the held messages that may go now to their conversations */
static void replay(struct dinst *i)
{
    for (int guard = 0; guard < 1000; guard++) {
        struct ddefer **pp = &i->defer, *d = NULL;
        struct dconv *c = NULL;
        for (; *pp; pp = &(*pp)->next) {
            c = conv_of((*pp)->h, (HWND)(*pp)->wp);
            if (!c || !held(c)) {
                d = *pp;
                break;
            }
        }
        if (!d)
            return;
        *pp = d->next;
        struct ddefer m = *d;
        mem_free(d);
        if (c) {
            if (c->blocked == 2)
                c->blocked = 1;
            if (i->blocked == 2)
                i->blocked = 1;
            conv_message(c, m.m, m.lp);
            if (i->dead || !inst_of_window(i->event))
                return;
        }
    }
}

/* --------------------------------------------------------- the server */

static UINT ack_of(HDDEDATA r)
{
    UINT v = (UINT)(UINT_PTR)r;
    return v & (ACK_OK | ACK_BUSY | 0xFF);
}

/* the conversation may be gone, or the instance, after a callback */
#define ALIVE(c, h) (conv_get(h) == (c))

/* 1: handled; 0: the callback asked to be called again later (CBR_BLOCK) */
static int server_message(struct dconv *c, UINT m, LPARAM lp)
{
    struct dinst *i = c->inst;
    HCONV hc = c->h;
    UINT_PTR lo = 0, hi = 0;
    switch (m) {
    case WM_DDE_REQUEST: {
        UINT fmt = LOWORD(lp);
        ATOM a = HIWORD(lp);
        HSZ item = hsz_of_gatom(a);
        HDDEDATA r = (i->cmd & CBF_FAIL_REQUESTS) ? 0 : call(i, XTYP_REQUEST, fmt, hc, c->topic, item, 0, 0, 0);
        if (r == CBR_BLOCK) {
            hsz_free(item);
            return 0;
        }
        hsz_free(item);
        if (!ALIVE(c, hc))
            return 1;
        struct ddata *d = data_get(r);
        HGLOBAL mem = d ? global_of(d->p, d->size, D_RESPONSE | D_RELEASE, d->fmt ? d->fmt : fmt) : NULL;
        if (d)
            data_given(r);
        if (mem)
            cpost_mem(c, WM_DDE_DATA, mem, a);
        else if (!cpost(c, WM_DDE_ACK, 0, a) && a)
            GlobalDeleteAtom(a);
        return 1;
    }
    case WM_DDE_POKE: {
        UnpackDDElParam(m, lp, &lo, &hi);
        HGLOBAL mem = (HGLOBAL)lo;
        ATOM a = (ATOM)hi;
        u32 n = 0;
        if (!mem || !global_ok(mem, &n)) {      /* nothing poked: nothing to tell the program */
            FreeDDElParam(m, lp);
            if (!cpost(c, WM_DDE_ACK, 0, a) && a)
                GlobalDeleteAtom(a);
            return 1;
        }
        UINT flags = *(WORD *)mem, fmt = *(WORD *)((u8 *)mem + 2);
        UINT st = 0;
        if (!(i->cmd & CBF_FAIL_POKES)) {
            HSZ item = hsz_of_gatom(a);
            HDDEDATA d = data_new(i, (u8 *)mem + 4, n, 0, fmt, 0);
            HDDEDATA r = call(i, XTYP_POKE, fmt, hc, c->topic, item, d, 0, 0);
            if (data_get(d))
                data_free(data_get(d));
            hsz_free(item);
            if (r == CBR_BLOCK)
                return 0;
            st = ack_of(r);
        }
        FreeDDElParam(m, lp);
        if (!ALIVE(c, hc))
            return 1;
        if (((st & ACK_OK) && (flags & D_RELEASE)) || remote(c))
            GlobalFree(mem);
        if (!cpost(c, WM_DDE_ACK, st, a) && a)
            GlobalDeleteAtom(a);
        return 1;
    }
    case WM_DDE_EXECUTE: {
        HGLOBAL mem = (HGLOBAL)lp;
        SIZE_T n = mem && IS_PRIVATE(mem) ? GlobalSize(mem) : (SIZE_T)-1;
        if (n == (SIZE_T)-1)
            return 1;                           /* no commands: not a transaction */
        UINT st = 0;
        if (!(i->cmd & CBF_FAIL_EXECUTES)) {
            /* the commands are text: in the server's kind of characters,
             * whatever the client's (an instance of DdeInitializeW has
             * wide ones; a client that speaks DDE by hand has bytes) */
            struct dconv *pc = conv_partner(c);
            int wide = pc && pc->inst->unicode;
            HDDEDATA d = 0;
            if (wide && !i->unicode) {
                int k = WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)mem, (int)(n / 2), NULL, 0, NULL, NULL);
                d = data_new(i, NULL, (u32)k + 1, 0, 0, 0);
                if (d) {
                    char *t = (char *)data_get(d)->p;
                    WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)mem, (int)(n / 2), t, k, NULL, NULL);
                    t[k] = 0;
                    data_get(d)->size = (u32)strlen(t) + 1;
                }
            } else if (!wide && i->unicode) {
                int k = MultiByteToWideChar(CP_ACP, 0, (const char *)mem, (int)n, NULL, 0);
                d = data_new(i, NULL, ((u32)k + 1) * 2, 0, 0, 0);
                if (d) {
                    WCHAR *t = (WCHAR *)data_get(d)->p;
                    MultiByteToWideChar(CP_ACP, 0, (const char *)mem, (int)n, t, k);
                    t[k] = 0;
                    k = 0;
                    while (t[k])
                        k++;
                    data_get(d)->size = ((u32)k + 1) * 2;
                }
            } else {
                d = data_new(i, mem, (u32)n, 0, 0, 0);
            }
            HDDEDATA r = call(i, XTYP_EXECUTE, 0, hc, c->topic, 0, d, 0, 0);
            if (data_get(d))
                data_free(data_get(d));
            if (r == CBR_BLOCK)
                return 0;
            st = ack_of(r);
        }
        if (ALIVE(c, hc))
            cpost(c, WM_DDE_ACK, st, (UINT_PTR)mem);
        return 1;
    }
    case WM_DDE_ADVISE: {
        UnpackDDElParam(m, lp, &lo, &hi);
        HGLOBAL mem = (HGLOBAL)lo;
        ATOM a = (ATOM)hi;
        SIZE_T n = mem && IS_PRIVATE(mem) ? GlobalSize(mem) : (SIZE_T)-1;
        UINT st = 0;
        if (n != (SIZE_T)-1 && n >= 4 && !(i->cmd & CBF_FAIL_ADVISES)) {
            UINT flags = *(WORD *)mem, fmt = *(WORD *)((u8 *)mem + 2);
            HSZ item = hsz_of_gatom(a);
            HDDEDATA r = call(i, XTYP_ADVSTART, fmt, hc, c->topic, item, 0, 0, 0);
            if (r == CBR_BLOCK) {
                hsz_free(item);
                return 0;
            }
            struct dlink *l = r && ALIVE(c, hc) ? mem_alloc(sizeof *l) : NULL;
            if (l) {
                l->item = item;
                l->fmt = fmt;
                l->flags = ((flags & D_ACKREQ) ? XTYPF_ACKREQ : 0) | ((flags & D_DEFER) ? XTYPF_NODATA : 0);
                l->next = c->links;
                c->links = l;
                c->status |= ST_ADVISE;
                st = ACK_OK;
            } else {
                hsz_free(item);
            }
        }
        FreeDDElParam(m, lp);
        if (!ALIVE(c, hc))
            return 1;
        if (n != (SIZE_T)-1 && ((st & ACK_OK) || remote(c)))
            GlobalFree(mem);                    /* the options are ours once we agree */
        if (!cpost(c, WM_DDE_ACK, st, a) && a)
            GlobalDeleteAtom(a);
        return 1;
    }
    case WM_DDE_UNADVISE: {
        UINT fmt = LOWORD(lp);
        ATOM a = HIWORD(lp);
        UINT st = 0;
        for (struct dlink **pp = &c->links; *pp; ) {
            struct dlink *l = *pp;
            if ((a && !hsz_same_gatom(l->item, a)) || (fmt && l->fmt != fmt)) {
                pp = &l->next;
                continue;
            }
            *pp = l->next;
            st = ACK_OK;
            if (!(i->cmd & CBF_FAIL_ADVISES))
                call(i, XTYP_ADVSTOP, l->fmt, hc, c->topic, l->item, 0, 0, 0);
            hsz_free(l->item);
            mem_free(l);
            if (!ALIVE(c, hc))
                return 1;
            pp = &c->links;                     /* the callback may have changed the list */
        }
        if (!c->links)
            c->status &= ~(UINT)ST_ADVISE;
        if (!cpost(c, WM_DDE_ACK, st, a) && a)
            GlobalDeleteAtom(a);
        return 1;
    }
    case WM_DDE_ACK:                            /* the client took, or did not take, advise data */
        UnpackDDElParam(m, lp, &lo, &hi);
        FreeDDElParam(m, lp);
        if (hi && hi <= 0xFFFF)
            GlobalDeleteAtom((ATOM)hi);
        return 1;
    }
    return 1;
}

/* a client asks who serves service and topic (0: any) */
static void server_initiate(struct dinst *i, HWND client, ATOM asvc, ATOM atopic)
{
    if (!client || (i->cmd & (APPCMD_CLIENTONLY | CBF_FAIL_CONNECTIONS)))
        return;
    struct dinst *ci = inst_of_window(client);
    int self = ci == i;
    if (self && (i->cmd & CBF_FAIL_SELFCONNECTIONS))
        return;
    char svc[300];
    svc[0] = 0;
    if (asvc && !GlobalGetAtomNameA(asvc, svc, 256))
        return;
    if (i->filter || (i->cmd & APPCMD_FILTERINITS)) {
        /* only the names it registered, or with (0xhwnd) after one: this instance of it alone */
        int ok = 0;
        for (struct dname *n = i->names; n && !ok; n = n->next) {
            char inst[300];
            snprintf_(inst, sizeof inst, "%s(0x%08x)", n->name, (unsigned)(UINT_PTR)i->event);
            ok = !asvc || !stricmp_(n->name, svc) || !stricmp_(inst, svc);
        }
        if (!ok)
            return;
    }
    HSZ hsvc = hsz_of_gatom(asvc), htopic = hsz_of_gatom(atopic);
    /* a DDEML client's context; a client that speaks DDE by hand has none */
    CONVCONTEXT *cc = ci && ci->init_wnd == client ? &ci->init_cc : NULL;
    HSZPAIR one[2], *pairs = one;
    HDDEDATA wild = 0;
    memset(one, 0, sizeof one);
    if (asvc && atopic) {
        if (!call(i, XTYP_CONNECT, 0, 0, htopic, hsvc, 0, (ULONG_PTR)cc, (ULONG_PTR)self))
            pairs = NULL;
        one[0].hszSvc = hsvc;
        one[0].hszTopic = htopic;
    } else {
        wild = call(i, XTYP_WILDCONNECT, 0, 0, htopic, hsvc, 0, (ULONG_PTR)cc, (ULONG_PTR)self);
        struct ddata *d = data_get(wild);
        pairs = d && d->size >= sizeof(HSZPAIR) ? (HSZPAIR *)d->p : NULL;
    }
    for (int k = 0; pairs && !i->dead && (pairs[k].hszSvc || pairs[k].hszTopic); k++) {
        if (wild && (u32)(k + 1) * sizeof(HSZPAIR) > data_get(wild)->size)
            break;
        if (!IsWindow(client))
            break;
        HWND w = CreateWindowExA(0, "DDEMLAnsiServer", "", WS_CHILD, 0, 0, 0, 0, i->event, NULL, NULL, NULL);
        struct dconv *c = w ? conv_new(i, 0, w, client) : NULL;
        if (!c) {
            if (w)
                DestroyWindow(w);
            break;
        }
        c->service = hsz_dup(pairs[k].hszSvc);
        c->service_req = hsz_dup(hsvc);
        c->topic = hsz_dup(pairs[k].hszTopic);
        if (cc)
            c->cc = *cc;
        HCONV hc = c->h;
        /* the atoms of the answer are the client's to delete */
        ATOM a1 = gatom_of_hsz(c->service), a2 = gatom_of_hsz(c->topic);
        SendMessageA(client, WM_DDE_ACK, (WPARAM)w, MAKELPARAM(a1, a2));
        if (ALIVE(c, hc) && !(i->cmd & CBF_SKIP_CONNECT_CONFIRMS))
            call(i, XTYP_CONNECT_CONFIRM, 0, hc, c->topic, c->service, 0, 0, (ULONG_PTR)self);
    }
    if (wild)
        data_given(wild);
    hsz_free(hsvc);
    hsz_free(htopic);
}

/* ---------------------------------------------------------- the client */

static struct dlink *link_find(struct dconv *c, HSZ item, UINT fmt)
{
    for (struct dlink *l = c->links; l; l = l->next)
        if (l->fmt == fmt && !DdeCmpStringHandles(l->item, item))
            return l;
    return NULL;
}

/* transaction x has its answer */
static void complete(struct dconv *c, struct dxact *x)
{
    x->done = 1;
    if (x->sync || x->dead)
        return;                     /* DdeClientTransaction is waiting for it */
    for (struct dxact **pp = &c->xacts; *pp; pp = &(*pp)->next)
        if (*pp == x) {
            *pp = x->next;
            break;
        }
    if (!x->abandoned) {
        HDDEDATA r = x->type == XTYP_REQUEST ? x->result : (HDDEDATA)(UINT_PTR)((x->status & ACK_OK) != 0);
        call(c->inst, XTYP_XACT_COMPLETE, x->fmt, c->h, c->topic, x->item, r, x->id, x->status);
    }
    xact_free(x, 1);
}

static void client_message(struct dconv *c, UINT m, LPARAM lp)
{
    struct dinst *i = c->inst;
    HCONV hc = c->h;
    UINT_PTR lo = 0, hi = 0;
    UnpackDDElParam(m, lp, &lo, &hi);
    FreeDDElParam(m, lp);
    if (m == WM_DDE_ACK) {
        /* the oldest transaction that waits for this: an EXECUTE is named by its commands, the others by their item */
        struct dxact *x = c->xacts;
        for (; x; x = x->next) {
            if (x->done)
                continue;
            if (hi > 0xFFFF ? x->type == XTYP_EXECUTE : (x->type != XTYP_EXECUTE && x->aitem == (ATOM)hi))
                break;
        }
        if (!x) {
            for (x = c->xacts; x && x->done; x = x->next)
                ;
            if (!x)
                return;
        }
        x->status = (UINT)lo;
        if (x->type != XTYP_EXECUTE && hi && hi <= 0xFFFF)
            GlobalDeleteAtom((ATOM)hi);
        if (x->type == XTYP_EXECUTE || (lo & ACK_OK)) {
            if (x->type == XTYP_EXECUTE && x->mem)
                GlobalFree(x->mem);
            x->mem = NULL;          /* the server has freed what it took */
        }
        if (lo & ACK_OK) {
            if (x->type == XTYP_ADVSTART && !link_find(c, x->item, x->fmt)) {
                struct dlink *l = mem_alloc(sizeof *l);
                if (l) {
                    l->item = hsz_dup(x->item);
                    l->fmt = x->fmt;
                    l->flags = x->flags;
                    l->next = c->links;
                    c->links = l;
                    c->status |= ST_ADVISE;
                }
            } else if (x->type == XTYP_ADVSTOP) {
                for (struct dlink **pp = &c->links; *pp; pp = &(*pp)->next) {
                    struct dlink *l = *pp;
                    if (l->fmt == x->fmt && !DdeCmpStringHandles(l->item, x->item)) {
                        *pp = l->next;
                        hsz_free(l->item);
                        mem_free(l);
                        break;
                    }
                }
                if (!c->links)
                    c->status &= ~(UINT)ST_ADVISE;
            }
        }
        complete(c, x);
        return;
    }
    if (m != WM_DDE_DATA)
        return;
    HGLOBAL mem = (HGLOBAL)lo;
    ATOM a = (ATOM)hi;
    u32 n = 0;
    UINT flags = 0, fmt = 0;
    if (mem) {
        if (!global_ok(mem, &n)) {
            if (a)
                GlobalDeleteAtom(a);
            return;
        }
        flags = *(WORD *)mem;
        fmt = *(WORD *)((u8 *)mem + 2);
    }
    struct dxact *x = NULL;
    if (mem && (flags & D_RESPONSE))
        for (x = c->xacts; x; x = x->next)
            if (!x->done && x->type == XTYP_REQUEST && x->aitem == a)
                break;
    UINT st = ACK_OK;
    if (x) {
        x->result = data_new(i, (u8 *)mem + 4, n, 0, fmt, 0);
        x->status = 0;
    } else {
        HSZ item = hsz_of_gatom(a);
        struct dlink *l = link_find(c, item, fmt);
        if (!l && !mem)             /* a warm link's notice has no format: any link of the item */
            for (l = c->links; l && DdeCmpStringHandles(l->item, item); l = l->next)
                ;
        if (l) {
            HDDEDATA d = mem ? data_new(i, (u8 *)mem + 4, n, 0, fmt, 0) : 0;
            st = ack_of(call(i, XTYP_ADVDATA, l->fmt, hc, c->topic, item, d, 0, 0));
            if (data_get(d))
                data_free(data_get(d));
        } else {
            st = 0;
        }
        hsz_free(item);
        if (!ALIVE(c, hc))
            return;
    }
    if (flags & D_ACKREQ) {
        if (!cpost(c, WM_DDE_ACK, st, a) && a)
            GlobalDeleteAtom(a);
    } else if (a) {
        GlobalDeleteAtom(a);
    }
    /* ours when the server let it go and we took it; a copy from another process is ours anyway */
    if (mem && (((flags & D_RELEASE) && ((st & ACK_OK) || !(flags & D_ACKREQ))) || remote(c)))
        GlobalFree(mem);
    if (x)
        complete(c, x);
}

/* ------------------------------------------------- both ends' windows */

static void conv_terminated(struct dconv *c)
{
    struct dinst *i = c->inst;
    HCONV hc = c->h;
    int asked = c->term_sent;       /* we ended it: this is the partner's answer */
    c->term_got = 1;
    terminate(c);
    if (asked)
        return;                     /* DdeDisconnect goes on from here */
    /* transactions without an answer get none */
    for (struct dxact *x = c->xacts, *n; x; x = n) {
        n = x->next;
        if (!x->done && !x->sync) {
            x->abandoned = 1;
            complete(c, x);
        }
    }
    if (!(i->cmd & CBF_SKIP_DISCONNECTS))
        call(i, XTYP_DISCONNECT, 0, hc, 0, 0, 0, 0, (c->status & ST_ISSELF) != 0);
    /* a server's conversation ends here; a client's handle stays until
     * DdeDisconnect (DdeReconnect may want it) */
    if (ALIVE(c, hc) && !c->client && !c->busy)
        conv_free(c, 1);
}

static void conv_message(struct dconv *c, UINT m, LPARAM lp)
{
    if (m == WM_DDE_TERMINATE) {
        conv_terminated(c);
        return;
    }
    if (!(c->status & ST_CONNECTED))
        return;
    if (c->client)
        client_message(c, m, lp);
    else if (!server_message(c, m, lp)) {
        /* CBR_BLOCK: the same message again when the program enables the callback */
        c->blocked = 1;
        defer(c->inst, c->wnd, m, (WPARAM)c->partner, lp, 1);
    }
}

static LRESULT WINAPI conv_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (!IS_DDE_MSG(m))
        return DefWindowProcA(h, m, wp, lp);
    if (m == WM_DDE_INITIATE)
        return 0;
    struct dconv *c = conv_of(h, (HWND)wp);
    if (!c) {
        if (m == WM_DDE_ACK) {
            /* an answer to the WM_DDE_INITIATE this window sent */
            struct dinst *i = inst_of_window(h);
            if (i && i->init_wnd == h && wp) {
                if (i->init_n < MAX_INIT) {
                    i->init[i->init_n].server = (HWND)wp;
                    i->init[i->init_n].svc = LOWORD(lp);
                    i->init[i->init_n].topic = HIWORD(lp);
                    i->init_n++;
                } else {
                    PostMessageA((HWND)wp, WM_DDE_TERMINATE, (WPARAM)h, 0);
                }
            }
        }
        return 0;
    }
    if (held(c) && m != WM_DDE_TERMINATE) {
        defer(c->inst, h, m, wp, lp, 0);
        return 0;
    }
    conv_message(c, m, lp);
    return 0;
}

/* another instance registered or unregistered a service name */
static void name_event(struct dinst *i, int reg, ATOM a, HWND server)
{
    char name[256], inst[300];
    if (a && GlobalGetAtomNameA(a, name, sizeof name) &&
        !(i->cmd & (reg ? CBF_SKIP_REGISTRATIONS : CBF_SKIP_UNREGISTRATIONS))) {
        snprintf_(inst, sizeof inst, "%s(0x%08x)", name, (unsigned)(UINT_PTR)server);
        HSZ h1 = hsz_of_name(name), h2 = hsz_of_name(inst);
        call(i, reg ? XTYP_REGISTER : XTYP_UNREGISTER, 0, 0, h1, h2, 0, 0, 0);
        hsz_free(h1);
        hsz_free(h2);
    }
    if (a)
        GlobalDeleteAtom(a);
}

static LRESULT WINAPI event_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct dinst *i = NULL;
    for (struct dinst *k = insts; k; k = k->next)
        if (k->event == h)
            i = k;
    if (!i || i->dead)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_DDE_INITIATE:
        server_initiate(i, (HWND)wp, LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_DDEML_REGISTER:
    case WM_DDEML_UNREGISTER:
        name_event(i, m == WM_DDEML_REGISTER, (ATOM)wp, (HWND)lp);
        return 0;
    case WM_DDEML_REPLAY:
        replay(i);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* tell every instance that takes such news that name is (no longer) served by i */
static void name_broadcast(struct dinst *i, const char *name, int reg)
{
    for (struct dinst *k = insts; k; k = k->next) {
        if (k->dead || (k->cmd & (reg ? CBF_SKIP_REGISTRATIONS : CBF_SKIP_UNREGISTRATIONS)))
            continue;
        ATOM a = GlobalAddAtomA(name);
        if (a && !PostMessageA(k->event, reg ? WM_DDEML_REGISTER : WM_DDEML_UNREGISTER, a, (LPARAM)i->event))
            GlobalDeleteAtom(a);
    }
}

EXPORT HDDEDATA WINAPI DdeNameService(DWORD id, HSZ h1, HSZ h2, UINT cmd)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    char name[256];
    if (h2 || ((cmd & DNS_REGISTER) && !hsz_name(h1, name, sizeof name))) {
        i->err = DMLERR_INVALIDPARAMETER;
        return 0;
    }
    if ((cmd & (DNS_REGISTER | DNS_UNREGISTER)) && (i->cmd & APPCMD_CLIENTONLY)) {
        i->err = DMLERR_DLL_USAGE;
        return 0;
    }
    if (cmd & DNS_REGISTER) {
        struct dname *n = i->names;
        while (n && stricmp_(n->name, name))
            n = n->next;
        if (!n) {
            n = mem_alloc(sizeof *n + strlen(name));
            if (!n) {
                i->err = DMLERR_MEMORY_ERROR;
                return 0;
            }
            memcpy(n->name, name, strlen(name) + 1);
            n->next = i->names;
            i->names = n;
            name_broadcast(i, name, 1);
        }
    }
    if (cmd & DNS_UNREGISTER) {
        hsz_name(h1, name, sizeof name);
        for (struct dname **pp = &i->names; *pp; ) {
            struct dname *n = *pp;
            if (h1 && stricmp_(n->name, name)) {
                pp = &n->next;
                continue;
            }
            *pp = n->next;
            name_broadcast(i, n->name, 0);
            mem_free(n);
        }
    }
    if (cmd & DNS_FILTERON)
        i->filter = 1;
    if (cmd & DNS_FILTEROFF)
        i->filter = 0;
    return (HDDEDATA)TRUE;
}

/* ---------------------------------------------------------- connecting */

/* ask every top-level window for service and topic; the answers are in
 * i->init[] when this returns (the servers answer inside SendMessage) */
static HWND initiate(struct dinst *i, HWND wnd, HSZ svc, HSZ topic, const CONVCONTEXT *cc)
{
    if (!wnd)
        wnd = CreateWindowExA(0, "DDEMLAnsiClient", "", WS_CHILD, 0, 0, 0, 0, i->event, NULL, NULL, NULL);
    if (!wnd)
        return NULL;
    i->init_wnd = wnd;
    i->init_n = 0;
    if (cc) {
        i->init_cc = *cc;
    } else {                        /* the context a client has that names none */
        memset(&i->init_cc, 0, sizeof i->init_cc);
        i->init_cc.cb = sizeof i->init_cc;
        i->init_cc.iCodePage = i->unicode ? CP_WINUNICODE : CP_WINANSI;
    }
    ATOM a1 = gatom_of_hsz(svc), a2 = gatom_of_hsz(topic);
    SendMessageA(HWND_BROADCAST, WM_DDE_INITIATE, (WPARAM)wnd, MAKELPARAM(a1, a2));
    if (a1)
        GlobalDeleteAtom(a1);
    if (a2)
        GlobalDeleteAtom(a2);
    if (!i->dead)
        i->init_wnd = NULL;
    return wnd;
}

/* the conversation that answer k of the initiation began */
static struct dconv *conv_from_answer(struct dinst *i, HWND wnd, int k, HSZ svc, const CONVCONTEXT *cc)
{
    struct dconv *c = conv_new(i, 1, wnd, i->init[k].server);
    if (c) {
        c->service = hsz_of_gatom(i->init[k].svc);
        c->topic = hsz_of_gatom(i->init[k].topic);
        c->service_req = hsz_dup(svc);
        if (cc)
            c->cc = *cc;
    } else {
        PostMessageA(i->init[k].server, WM_DDE_TERMINATE, (WPARAM)wnd, 0);
    }
    /* the server made these atoms for us */
    if (i->init[k].svc)
        GlobalDeleteAtom(i->init[k].svc);
    if (i->init[k].topic)
        GlobalDeleteAtom(i->init[k].topic);
    return c;
}

EXPORT HCONV WINAPI DdeConnect(DWORD id, HSZ svc, HSZ topic, PCONVCONTEXT cc)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    HWND wnd = initiate(i, NULL, svc, topic, cc);
    if (i->dead || !inst_get(id))
        return 0;
    struct dconv *c = wnd && i->init_n ? conv_from_answer(i, wnd, 0, svc, cc) : NULL;
    /* one conversation was asked for: the other servers that answered are let go */
    for (int k = 1; k < i->init_n; k++) {
        PostMessageA(i->init[k].server, WM_DDE_TERMINATE, (WPARAM)wnd, 0);
        if (i->init[k].svc)
            GlobalDeleteAtom(i->init[k].svc);
        if (i->init[k].topic)
            GlobalDeleteAtom(i->init[k].topic);
    }
    i->init_n = 0;
    if (!c) {
        if (wnd)
            DestroyWindow(wnd);
        i->err = DMLERR_NO_CONV_ESTABLISHED;
        return 0;
    }
    return c->h;
}

static void list_free(struct dlist *l)
{
    for (struct dlist **pp = &l->inst->lists; *pp; pp = &(*pp)->next)
        if (*pp == l) {
            *pp = l->next;
            break;
        }
    l->magic = 0;
    mem_free(l);
}

static struct dlist *list_get(HCONVLIST h)
{
    u32 v = (u32)(UINT_PTR)h;
    if (v < 0xB8000000u || v > 0xBFFFFFF0u || IsBadReadPtr((void *)h, sizeof(struct dlist)))
        return NULL;
    struct dlist *l = (struct dlist *)h;
    return l->magic == LIST_MAGIC && l->inst->tid == MET() ? l : NULL;
}

EXPORT HCONVLIST WINAPI DdeConnectList(DWORD id, HSZ svc, HSZ topic, HCONVLIST old, PCONVCONTEXT cc)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    struct dlist *ol = old ? list_get(old) : NULL;
    if (old && !ol) {
        i->err = DMLERR_INVALIDPARAMETER;
        return 0;
    }
    HWND wnd = initiate(i, ol ? ol->wnd : NULL, svc, topic, cc);
    if (i->dead || !inst_get(id) || !wnd)
        return 0;
    int nold = 0;
    for (int k = 0; ol && k < ol->n; k++) {
        struct dconv *c = conv_get(ol->h[k]);
        if (c && (c->status & ST_CONNECTED))
            nold++;
    }
    struct dlist *l = mem_alloc(sizeof *l + (unsigned)(nold + i->init_n) * sizeof(HCONV));
    if (!l) {
        i->err = DMLERR_MEMORY_ERROR;
        return 0;
    }
    l->magic = LIST_MAGIC;
    l->inst = i;
    l->wnd = wnd;
    l->next = i->lists;
    i->lists = l;
    /* the conversations of the old list that still stand stay, the ended ones go */
    for (int k = 0; ol && k < ol->n; k++) {
        struct dconv *c = conv_get(ol->h[k]);
        if (c && (c->status & ST_CONNECTED)) {
            c->list = l;
            l->h[l->n++] = c->h;
        } else if (c) {
            c->shared_wnd = 1;
            conv_free(c, 1);
        }
    }
    for (int k = 0; k < i->init_n; k++) {
        /* a server of the old list answers again, with a new window of the
         * same instance: that second conversation is let go */
        int twice = 0;
        HWND inst = GetParent(i->init[k].server);
        for (int j = 0; inst && j < l->n && !twice; j++) {
            struct dconv *o = conv_get(l->h[j]);
            twice = o && GetParent(o->partner) == inst && hsz_same_gatom(o->topic, i->init[k].topic) &&
                    hsz_same_gatom(o->service, i->init[k].svc);
        }
        if (twice) {
            PostMessageA(i->init[k].server, WM_DDE_TERMINATE, (WPARAM)wnd, 0);
            if (i->init[k].svc)
                GlobalDeleteAtom(i->init[k].svc);
            if (i->init[k].topic)
                GlobalDeleteAtom(i->init[k].topic);
            continue;
        }
        struct dconv *c = conv_from_answer(i, wnd, k, svc, cc);
        if (c) {
            c->shared_wnd = 1;
            c->status |= ST_INLIST;
            c->list = l;
            l->h[l->n++] = c->h;
        }
    }
    i->init_n = 0;
    if (ol)
        list_free(ol);
    if (!l->n) {
        list_free(l);
        DestroyWindow(wnd);
        i->err = DMLERR_NO_CONV_ESTABLISHED;
        return 0;
    }
    return (HCONVLIST)l;
}

EXPORT HCONV WINAPI DdeQueryNextServer(HCONVLIST h, HCONV prev)
{
    struct dlist *l = list_get(h);
    if (!l)
        return 0;
    int k = 0;
    if (prev) {
        while (k < l->n && l->h[k] != prev)
            k++;
        k++;
    }
    for (; k < l->n; k++)
        if (conv_get(l->h[k]))
            return l->h[k];
    return 0;
}

/* wait until the partner answers our WM_DDE_TERMINATE, a short while */
static void disconnect(struct dconv *c)
{
    HCONV hc = c->h;
    if (c->status & ST_CONNECTED) {
        terminate(c);
        DWORD t0 = GetTickCount();
        while (ALIVE(c, hc) && !c->term_got && IsWindow(c->partner) && GetTickCount() - t0 < DISCONNECT_MS) {
            MSG msg;
            if (PeekMessageA(&msg, c->wnd, WM_DDE_FIRST, WM_DDE_LAST, PM_REMOVE))
                DispatchMessageA(&msg);
            else
                MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_POSTMESSAGE | QS_SENDMESSAGE);
        }
    }
    if (ALIVE(c, hc))
        conv_free(c, 1);
}

EXPORT BOOL WINAPI DdeDisconnect(HCONV h)
{
    struct dconv *c = conv_mine(h);
    if (!c) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    if (c->busy) {
        seterr(c, DMLERR_REENTRANCY);
        return FALSE;
    }
    if (c->list) {                  /* out of its list; the list keeps the window */
        for (int k = 0; k < c->list->n; k++)
            if (c->list->h[k] == h)
                c->list->h[k] = 0;
    }
    disconnect(c);
    return TRUE;
}

EXPORT BOOL WINAPI DdeDisconnectList(HCONVLIST h)
{
    struct dlist *l = list_get(h);
    if (!l) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    for (int k = 0; k < l->n; k++) {
        struct dconv *c = conv_get(l->h[k]);
        if (c)
            disconnect(c);
    }
    if (l->wnd)
        DestroyWindow(l->wnd);
    list_free(l);
    return TRUE;
}

/* ---------------------------------------------------------- transactions */

static struct dxact *xact_new(struct dconv *c, UINT type, UINT fmt, HSZ item, int sync)
{
    struct dxact *x = mem_alloc(sizeof *x);
    if (!x)
        return NULL;
    if (!++c->inst->xid || c->inst->xid == QID_SYNC)
        c->inst->xid = 1;
    x->id = c->inst->xid;
    x->type = type;
    x->fmt = fmt;
    x->item = hsz_dup(item);
    x->sync = sync;
    struct dxact **pp = &c->xacts;
    while (*pp)
        pp = &(*pp)->next;
    *pp = x;
    return x;
}

static void xact_unlink(struct dconv *c, struct dxact *x)
{
    for (struct dxact **pp = &c->xacts; *pp; pp = &(*pp)->next)
        if (*pp == x) {
            *pp = x->next;
            return;
        }
}

EXPORT HDDEDATA WINAPI DdeClientTransaction(LPBYTE data, DWORD n, HCONV h, HSZ item, UINT fmt, UINT type,
                                            DWORD timeout, LPDWORD result)
{
    struct dconv *c = conv_mine(h);
    if (!c || !c->client) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    struct dinst *i = c->inst;
    UINT flags = type & (XTYPF_NODATA | XTYPF_ACKREQ);
    UINT kind = type & ~(UINT)(XTYPF_NODATA | XTYPF_ACKREQ);
    if (kind == (XTYP_ADVSTART & ~(UINT)(XTYPF_NODATA | XTYPF_ACKREQ)))
        kind = XTYP_ADVSTART;
    else
        flags = 0, kind = type;
    if (kind != XTYP_REQUEST && kind != XTYP_POKE && kind != XTYP_EXECUTE && kind != XTYP_ADVSTART &&
        kind != XTYP_ADVSTOP) {
        seterr(c, DMLERR_INVALIDPARAMETER);
        return 0;
    }
    /* the bytes to send: a buffer, or a data handle when the size is -1 */
    const u8 *bytes = data;
    u32 size = n;
    if (n == 0xFFFFFFFFu) {
        struct ddata *d = data_get((HDDEDATA)data);
        if (!d && (kind == XTYP_EXECUTE || kind == XTYP_POKE)) {
            seterr(c, DMLERR_INVALIDPARAMETER);     /* a handle was promised */
            return 0;
        }
        bytes = d ? d->p : NULL;
        size = d ? d->size : 0;
        if (d && kind == XTYP_POKE && !fmt)
            fmt = d->fmt;
    } else if (data_get((HDDEDATA)data)) {  /* a handle with a size: the handle's bytes, that many */
        struct ddata *d = data_get((HDDEDATA)data);
        bytes = d->p;
        if (size > d->size)
            size = d->size;
    }
    if (kind == XTYP_EXECUTE) {
        if (!bytes) {
            seterr(c, DMLERR_MEMORY_ERROR);
            return 0;
        }
        item = 0;
        fmt = 0;
    } else if (!item || (kind == XTYP_POKE && !bytes)) {
        seterr(c, DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (!(c->status & ST_CONNECTED) || !IsWindow(c->partner)) {
        seterr(c, (c->status & ST_TERMINATED) || !IsWindow(c->partner) ? DMLERR_SERVER_DIED : DMLERR_NO_CONV_ESTABLISHED);
        return 0;
    }
    int sync = timeout != TIMEOUT_ASYNC;
    if (sync && c->busy) {
        seterr(c, DMLERR_REENTRANCY);
        return 0;
    }
    struct dxact *x = xact_new(c, kind, fmt, item, sync);
    if (!x) {
        seterr(c, DMLERR_MEMORY_ERROR);
        return 0;
    }
    x->flags = flags;
    int ok = 0;
    switch (kind) {
    case XTYP_REQUEST:
        x->aitem = gatom_of_hsz(item);
        ok = PostMessageA(c->partner, WM_DDE_REQUEST, (WPARAM)c->wnd, MAKELPARAM(fmt, x->aitem));
        break;
    case XTYP_ADVSTOP:
        x->aitem = gatom_of_hsz(item);
        ok = PostMessageA(c->partner, WM_DDE_UNADVISE, (WPARAM)c->wnd, MAKELPARAM(fmt, x->aitem));
        break;
    case XTYP_EXECUTE:
        x->mem = GlobalAlloc(GMEM_DDESHARE, size ? size : 1);
        if (x->mem) {
            memcpy(x->mem, bytes, size);
            ok = PostMessageA(c->partner, WM_DDE_EXECUTE, (WPARAM)c->wnd, (LPARAM)x->mem);
        }
        break;
    case XTYP_POKE:
    case XTYP_ADVSTART:
        x->aitem = gatom_of_hsz(item);
        if (kind == XTYP_POKE)
            x->mem = global_of(bytes, size, D_RELEASE, fmt);
        else
            x->mem = global_of(NULL, 0, ((flags & XTYPF_ACKREQ) ? D_ACKREQ : 0) | ((flags & XTYPF_NODATA) ? D_DEFER : 0), fmt);
        if (x->mem) {
            ok = cpost(c, kind == XTYP_POKE ? WM_DDE_POKE : WM_DDE_ADVISE, (UINT_PTR)x->mem, x->aitem);
            if (ok && remote(c)) {              /* the server has its copy */
                GlobalFree(x->mem);
                x->mem = NULL;
            }
        }
        break;
    }
    if (!ok) {
        if (x->aitem)
            GlobalDeleteAtom(x->aitem);
        xact_unlink(c, x);
        xact_free(x, 1);
        seterr(c, DMLERR_POSTMSG_FAILED);
        return 0;
    }
    if (!sync) {
        if (result)
            *result = x->id;
        return (HDDEDATA)TRUE;
    }
    /* wait for the answer; the program's other messages go on meanwhile */
    c->busy = 1;
    DWORD t0 = GetTickCount();
    int quit = 0, quit_code = 0;
    while (!x->done && !x->dead) {
        MSG msg;
        if (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = 1;
                quit_code = (int)msg.wParam;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
            continue;
        }
        if (x->done || x->dead)
            break;
        DWORD gone = GetTickCount() - t0;
        if (gone >= timeout || !(c->status & ST_CONNECTED) || !IsWindow(c->partner))
            break;
        MsgWaitForMultipleObjects(0, NULL, FALSE, timeout - gone < 100 ? timeout - gone : 100, QS_ALLINPUT);
    }
    if (quit)
        PostQuitMessage(quit_code);
    if (x->dead) {                  /* the conversation went away under us */
        xact_free(x, 1);
        i->err = DMLERR_SERVER_DIED;
        return 0;
    }
    c->busy = 0;
    HDDEDATA r = 0;
    if (!x->done) {
        x->sync = 0;
        x->abandoned = 1;           /* a late answer is taken and dropped */
        seterr(c, (c->status & ST_TERMINATED) || !IsWindow(c->partner) ? DMLERR_SERVER_DIED :
               kind == XTYP_REQUEST ? DMLERR_DATAACKTIMEOUT : kind == XTYP_POKE ? DMLERR_POKEACKTIMEOUT :
               kind == XTYP_EXECUTE ? DMLERR_EXECACKTIMEOUT : kind == XTYP_ADVSTART ? DMLERR_ADVACKTIMEOUT :
               DMLERR_UNADVACKTIMEOUT);
        if ((c->status & ST_TERMINATED) && !c->client)
            conv_free(c, 1);
        return 0;
    }
    xact_unlink(c, x);
    if (result)
        *result = x->status;
    if (kind == XTYP_REQUEST && x->result) {
        r = x->result;
        x->result = 0;
    } else if (kind != XTYP_REQUEST && (x->status & ACK_OK)) {
        r = (HDDEDATA)TRUE;
    } else {
        seterr(c, (x->status & ACK_BUSY) ? DMLERR_BUSY : DMLERR_NOTPROCESSED);
    }
    xact_free(x, 1);
    return r;
}

EXPORT BOOL WINAPI DdeAbandonTransaction(DWORD id, HCONV h, DWORD xid)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    struct dconv *only = h ? conv_mine(h) : NULL;
    if (h && (!only || only->inst != i)) {
        i->err = DMLERR_INVALIDPARAMETER;
        return FALSE;
    }
    int found = 0;
    for (struct dconv *c = i->convs; c; c = c->next) {
        if (only && c != only)
            continue;
        for (struct dxact *x = c->xacts; x; x = x->next)
            if (!x->sync && !x->done && (!xid || x->id == xid)) {
                x->abandoned = 1;
                found = 1;
            }
    }
    if (!found && xid) {
        i->err = DMLERR_UNFOUND_QUEUE_ID;
        return FALSE;
    }
    return TRUE;
}

EXPORT BOOL WINAPI DdePostAdvise(DWORD id, HSZ topic, HSZ item)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    if (i->cmd & APPCMD_CLIENTONLY) {
        i->err = DMLERR_DLL_USAGE;
        return FALSE;
    }
    /* count first: the callback is told how many more are to come */
    int left = 0;
    for (struct dconv *c = i->convs; c; c = c->next)
        if (!c->client && (c->status & ST_CONNECTED) && (!topic || !DdeCmpStringHandles(topic, c->topic)))
            for (struct dlink *l = c->links; l; l = l->next)
                left += !item || !DdeCmpStringHandles(item, l->item);
    for (int k = 0; k < MAX_CONV && left > 0; k++) {
        struct dconv *c = convs[k];
        if (!c || c->inst != i || c->client || !(c->status & ST_CONNECTED) ||
            (topic && DdeCmpStringHandles(topic, c->topic)))
            continue;
        HCONV hc = c->h;
        int nth = 0;                /* links of this conversation done so far */
        for (;;) {
            struct dlink *l = c->links;
            for (int skip = 0; l; l = l->next) {
                if (item && DdeCmpStringHandles(item, l->item))
                    continue;
                if (skip++ == nth)
                    break;
            }
            if (!l)
                break;
            nth++;
            left--;
            ATOM a = gatom_of_hsz(l->item);
            if (l->flags & XTYPF_NODATA) {
                cpost_mem(c, WM_DDE_DATA, NULL, a);
            } else {
                UINT fmt = l->fmt, ackreq = (l->flags & XTYPF_ACKREQ) ? D_ACKREQ : 0;
                HDDEDATA r = call(i, XTYP_ADVREQ, fmt, hc, c->topic, l->item, 0, (ULONG_PTR)(left > 0 ? left : 0), 0);
                struct ddata *d = data_get(r);
                HGLOBAL mem = d ? global_of(d->p, d->size, D_RELEASE | ackreq, fmt) : NULL;
                if (d)
                    data_given(r);
                if (!ALIVE(c, hc) || i->dead) {
                    if (mem)
                        GlobalFree(mem);
                    if (a)
                        GlobalDeleteAtom(a);
                    break;
                }
                if (mem)
                    cpost_mem(c, WM_DDE_DATA, mem, a);
                else if (a)
                    GlobalDeleteAtom(a);
            }
        }
        if (i->dead)
            break;
    }
    return TRUE;
}

/* ------------------------------------------------- the smaller calls */

EXPORT BOOL WINAPI DdeEnableCallback(DWORD id, HCONV h, UINT cmd)
{
    struct dinst *i = inst_get(id);
    if (!i) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    struct dconv *c = h ? conv_mine(h) : NULL;
    if (h && (!c || c->inst != i)) {
        i->err = DMLERR_INVALIDPARAMETER;
        return FALSE;
    }
    if (cmd == EC_QUERYWAITING) {
        for (struct ddefer *d = i->defer; d; d = d->next)
            if (!c || (d->h == c->wnd && (HWND)d->wp == c->partner))
                return TRUE;
        return FALSE;
    }
    int v = cmd == EC_DISABLE ? 1 : cmd == EC_ENABLEONE ? 2 : cmd == EC_ENABLEALL ? 0 : -1;
    if (v < 0) {
        i->err = DMLERR_INVALIDPARAMETER;
        return FALSE;
    }
    if (c) {
        c->blocked = v;
        if (v)
            c->status |= ST_BLOCKED;
        else
            c->status &= ~(UINT)ST_BLOCKED;
    } else {
        i->blocked = v;
        for (struct dconv *k = i->convs; k; k = k->next) {
            k->blocked = v;
            if (v)
                k->status |= ST_BLOCKED;
            else
                k->status &= ~(UINT)ST_BLOCKED;
        }
    }
    if (v != 1 && i->defer)         /* what was held back comes once the program is back in its message loop */
        PostMessageA(i->event, WM_DDEML_REPLAY, 0, 0);
    return TRUE;
}

EXPORT UINT WINAPI DdeQueryConvInfo(HCONV h, DWORD xid, PCONVINFO out)
{
    struct dconv *c = conv_mine(h);
    if (!c || !out) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (c->client && (c->status & ST_TERMINATED)) {
        seterr(c, DMLERR_INVALIDPARAMETER);     /* the server ended it: only DdeDisconnect and DdeReconnect take it */
        return 0;
    }
    CONVINFO ci;
    memset(&ci, 0, sizeof ci);
    ci.cb = sizeof ci;
    ci.hUser = c->user;
    struct dconv *p = conv_partner(c);
    ci.hConvPartner = p && p->inst == c->inst ? p->h : 0;
    ci.hszSvcPartner = c->service;
    ci.hszServiceReq = c->service_req;
    ci.hszTopic = c->topic;
    ci.wStatus = c->status;
    ci.wConvst = XST_CONNECTED;
    ci.wLastError = c->err;
    ci.hConvList = (HCONVLIST)c->list;
    ci.ConvCtxt = c->cc;
    ci.hwnd = c->wnd;
    ci.hwndPartner = c->partner;
    struct dxact *x = c->xacts;
    if (xid == QID_SYNC)
        while (x && !(x->sync && !x->done))
            x = x->next;
    else
        while (x && x->id != xid)
            x = x->next;
    if (xid != QID_SYNC && !x) {
        seterr(c, DMLERR_UNFOUND_QUEUE_ID);
        return 0;
    }
    if (x) {
        ci.hszItem = x->item;
        ci.wFmt = x->fmt;
        ci.wType = x->type;
        ci.wConvst = x->type == XTYP_REQUEST ? XST_REQSENT : x->type == XTYP_POKE ? XST_POKESENT :
                     x->type == XTYP_EXECUTE ? XST_EXECSENT : x->type == XTYP_ADVSTART ? XST_ADVSENT : XST_UNADVSENT;
        if (xid != QID_SYNC)
            ci.hUser = x->user;
    }
    DWORD n = out->cb < sizeof ci ? out->cb : sizeof ci;
    ci.cb = n;
    memcpy(out, &ci, n);
    return n;
}

EXPORT BOOL WINAPI DdeSetUserHandle(HCONV h, DWORD xid, DWORD_PTR user)
{
    struct dconv *c = conv_mine(h);
    if (!c) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return FALSE;
    }
    if (xid == QID_SYNC) {
        c->user = user;
        return TRUE;
    }
    for (struct dxact *x = c->xacts; x; x = x->next)
        if (x->id == xid) {
            x->user = user;
            return TRUE;
        }
    seterr(c, DMLERR_UNFOUND_QUEUE_ID);
    return FALSE;
}

/* a client's conversation that its server ended, begun again with the
 * same service and topic; its advise loops are asked for again */
EXPORT HCONV WINAPI DdeReconnect(HCONV h)
{
    struct dconv *c = conv_mine(h);
    if (!c || !c->client) {
        thread_err(DMLERR_INVALIDPARAMETER);
        return 0;
    }
    if (c->status & ST_CONNECTED) {
        seterr(c, DMLERR_INVALIDPARAMETER);
        return 0;
    }
    struct dinst *i = c->inst;
    HWND wnd = initiate(i, c->shared_wnd ? NULL : c->wnd, c->service_req ? c->service_req : c->service, c->topic,
                        &c->cc);
    if (i->dead || !ALIVE(c, h))
        return 0;
    for (int k = 0; k < i->init_n; k++) {
        if (k)
            PostMessageA(i->init[k].server, WM_DDE_TERMINATE, (WPARAM)wnd, 0);
        if (i->init[k].svc)
            GlobalDeleteAtom(i->init[k].svc);
        if (i->init[k].topic)
            GlobalDeleteAtom(i->init[k].topic);
    }
    if (!wnd || !i->init_n) {
        if (wnd && wnd != c->wnd)
            DestroyWindow(wnd);
        i->init_n = 0;
        seterr(c, DMLERR_NO_CONV_ESTABLISHED);
        return 0;
    }
    c->wnd = wnd;
    c->shared_wnd = 0;
    c->partner = i->init[0].server;
    i->init_n = 0;
    c->term_sent = c->term_got = 0;
    c->status = (c->status & ~(UINT)ST_TERMINATED) | ST_CONNECTED;
    for (struct dlink *l = c->links; l; l = l->next) {
        ATOM a = gatom_of_hsz(l->item);
        HGLOBAL mem = global_of(NULL, 0, ((l->flags & XTYPF_ACKREQ) ? D_ACKREQ : 0) |
                                ((l->flags & XTYPF_NODATA) ? D_DEFER : 0), l->fmt);
        struct dxact *x = mem ? xact_new(c, XTYP_ADVSTART, l->fmt, l->item, 0) : NULL;
        if (x) {
            x->aitem = a;
            x->flags = l->flags;
            x->abandoned = 1;       /* nobody asked: no XTYP_XACT_COMPLETE */
            x->mem = mem;
            if (cpost(c, WM_DDE_ADVISE, (UINT_PTR)mem, a) && remote(c)) {
                GlobalFree(mem);
                x->mem = NULL;
            }
        } else if (a) {
            GlobalDeleteAtom(a);
        }
    }
    if (c->links)
        c->status |= ST_ADVISE;
    return h;
}

EXPORT BOOL WINAPI DdeImpersonateClient(HCONV h)
{
    if (conv_mine(h))
        return TRUE;                /* Windows 98 has no security to take over */
    thread_err(DMLERR_INVALIDPARAMETER);
    return FALSE;
}

/* --------------------------------------------------------------- the end */

EXPORT BOOL WINAPI DdeUninitialize(DWORD id)
{
    struct dinst *i = inst_get(id);
    if (!i)
        return FALSE;
    i->dead = 1;                    /* no callbacks from here on */
    while (i->names) {
        struct dname *n = i->names;
        i->names = n->next;
        name_broadcast(i, n->name, 0);
        mem_free(n);
    }
    while (i->convs) {
        struct dconv *c = i->convs;
        terminate(c);
        conv_free(c, 1);
    }
    while (i->lists)
        list_free(i->lists);
    while (i->defer) {
        struct ddefer *d = i->defer;
        i->defer = d->next;
        mem_free(d);
    }
    while (i->datas)
        data_free(i->datas);
    while (i->hszs) {
        struct dhsz *t = i->hszs;
        i->hszs = t->next;
        for (int k = 0; k < t->n; k++)
            DeleteAtom(t->a);
        mem_free(t);
    }
    if (i->event)
        DestroyWindow(i->event);
    i->event = NULL;
    if (i->in_cb)
        return TRUE;                /* called from its callback: freed by ddeml_end or never used again */
    inst_free(i);
    return TRUE;
}

/* a process (tid 0) or a thread ended without DdeUninitialize: its
 * partners are told, its objects in the shared heap freed. Its windows,
 * atoms and global memory go with it. */
PROCESS_END void ddeml_end(DWORD pid, DWORD tid)
{
    for (struct dinst *i = insts, *n; i; i = n) {
        n = i->next;
        if (tid ? i->tid != tid : i->pid != pid)
            continue;
        i->dead = 1;
        while (i->convs) {
            struct dconv *c = i->convs;
            struct wnd *p = c->term_sent ? NULL : W(c->partner);
            if (p)
                post(p->h, WM_DDE_TERMINATE, (WPARAM)c->wnd, 0);
            conv_free(c, 0);
        }
        while (i->lists)
            list_free(i->lists);
        while (i->names) {
            struct dname *nm = i->names;
            i->names = nm->next;
            mem_free(nm);
        }
        while (i->defer) {
            struct ddefer *d = i->defer;
            i->defer = d->next;
            mem_free(d);
        }
        while (i->datas)
            data_free(i->datas);
        while (i->hszs) {
            struct dhsz *t = i->hszs;
            i->hszs = t->next;
            mem_free(t);
        }
        inst_free(i);
    }
}

/* window h is gone: a conversation whose partner it was has ended, as if
 * the partner had said so */
void ddeml_window_gone(HWND h)
{
    for (int k = 0; k < conv_top; k++) {
        struct dconv *c = convs[k];
        if (c && c->partner == h && c->wnd != h && !c->term_got && W(c->wnd))
            post(c->wnd, WM_DDE_TERMINATE, (WPARAM)h, 0);
    }
}
