/* USER32.DLL for win98rw: messages sent, to our own windows and to those of
 * other threads.
 *
 * SendMessage to a window of another process whose procedure is in that
 * process's private memory waits until that process takes the message
 * (in its GetMessage, PeekMessage or own SendMessage). Pointers in the
 * usual messages (text, WINDOWPOS, MINMAXINFO, ...) are copied through
 * the shared heap.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msgint.h"

static int in_send;                 /* inside a message from another process */

/* code address a is in USER32 itself */
static int ours(void *a)
{
    static u32 size;
    u32 base = (u32)&__ImageBase;
    if (!size)
        size = ((IMAGE_NT_HEADERS *)(base + (u32)__ImageBase.e_lfanew))->OptionalHeader.SizeOfImage;
    return (u32)a - base < size;
}

/* A recipient can destroy the next window or even exit its process.
 * EnumWindows snapshots the handles and skips windows that went away. */
struct broadcast {
    UINT m;
    WPARAM wp;
    LPARAM lp;
    UINT flags, ms;
    int async, query;
    SENDASYNCPROC cb;
    ULONG_PTR data;
};

static BOOL CALLBACK broadcast_one(HWND h, LPARAM arg)
{
    struct broadcast *b = (struct broadcast *)arg;
    struct wnd *w = W(h);
    if (!w || w->parent != desktop)
        return TRUE;
    if (b->async) {
        wsend_async(w, b->m, b->wp, b->lp, b->cb, b->data);
        return TRUE;
    }
    LRESULT r;
    wsend_x(w, b->m, b->wp, b->lp, b->flags, b->ms, &r);
    return !b->query || r != BROADCAST_QUERY_DENY;
}

static void broadcast(struct broadcast *b)
{
    if (!bcast_private(b->m))
        EnumWindows(broadcast_one, (LPARAM)b);
}

/* The window a program's message goes to, NULL with the error set if there
 * is none. WH_CALLWNDPROC hears of it here when it is one of our own. */
static inline __attribute__((always_inline)) struct wnd *recipient(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        fail(ERROR_INVALID_WINDOW_HANDLE);
    else if (callwnd_hooks && (!w->tid || w->tid == MET()))
        hooks_callwnd(h, m, wp, lp);
    return w;
}

EXPORT LRESULT WINAPI SendMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (is_bcast(h)) {
        broadcast(&(struct broadcast){ m, wp, lp, .flags = SMTO_ABORTIFHUNG, .ms = INFINITE });
        return 0;
    }
    struct wnd *w = recipient(h, m, wp, lp);
    if (!w)
        return 0;
    /* a program's own waits as long as it takes; USER32's own (activation,
     * focus, text, the default procedures) gives up on a hung thread */
    LRESULT r;
    wsend_x(w, m, wp, lp, ours(__builtin_return_address(0)) ? SMTO_ABORTIFHUNG : 0, INFINITE, &r);
    if (USER_WAITS())
        take_turn();
    return r;
}
/* To the top-level windows when the recipients include applications
 * (BSM_APPLICATIONS or BSM_ALLCOMPONENTS; there are no installable
 * drivers or network drivers to tell); *recipients then says that they
 * got it. BSF_QUERY stops at the first window that answers
 * BROADCAST_QUERY_DENY, and the result is 0 then. */
EXPORT long WINAPI BroadcastSystemMessageA(DWORD flags, LPDWORD to, UINT m, WPARAM wp, LPARAM lp)
{
    DWORD want = to ? *to : BSM_ALLCOMPONENTS;
    if (to)
        *to = want & (BSM_APPLICATIONS | BSM_ALLCOMPONENTS) ? BSM_APPLICATIONS : 0;
    if (!(want & (BSM_APPLICATIONS | BSM_ALLCOMPONENTS)))
        return 1;
    if (flags & BSF_POSTMESSAGE)
        return PostMessageA(HWND_BROADCAST, m, wp, lp) ? 1 : -1;
    struct broadcast b = { m, wp, lp, SMTO_ABORTIFHUNG, INFINITE, .query = flags & BSF_QUERY };
    return EnumWindows(broadcast_one, (LPARAM)&b) ? 1 : 0;
}
#undef BroadcastSystemMessage
EXPORT long WINAPI BroadcastSystemMessage(DWORD flags, LPDWORD to, UINT m, WPARAM wp, LPARAM lp)
{
    return BroadcastSystemMessageA(flags, to, m, wp, lp);
}

/* The answer within t ms (SMTO_NOTIMEOUTIFNOTHUNG: as long as the thread
 * responds) or not at all; SMTO_ABORTIFHUNG gives up at once, or as soon
 * as, the receiver is not responding. A message the receiver took and
 * then did not answer in time is still handled there; its answer goes.
 * 0 and ERROR_TIMEOUT when it gave up. SMTO_BLOCK changes nothing: the
 * sender takes messages sent to it while it waits, as Windows 98 does
 * without it. HWND_BROADCAST: each top-level window gets the same time. */
EXPORT LRESULT WINAPI SendMessageTimeoutA(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT t, PDWORD_PTR r)
{
    LRESULT x = 0;
    if (r) *r = 0;
    if (is_bcast(h)) {
        broadcast(&(struct broadcast){ m, wp, lp, .flags = f, .ms = t });
        return TRUE;
    }
    struct wnd *w = recipient(h, m, wp, lp);
    if (!w)
        return 0;
    if (!wsend_x(w, m, wp, lp, f, t, &x))
        return fail(ERROR_TIMEOUT);
    if (r) *r = (DWORD_PTR)x;
    return TRUE;
}
/* A window of this thread gets the message at once; one of another
 * thread gets it when that thread next takes sent messages, and the
 * sender does not wait (a hung or busy receiver cannot stop it).
 * SendMessageCallback's callback gets the answer in the sending thread
 * when it next takes messages. HWND_BROADCAST: every top-level window. */
static BOOL send_async(HWND h, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    if (m == WM_NOTIFY)             /* the NMHDR belongs to the synchronous caller */
        return FALSE;
    if (is_bcast(h)) {
        broadcast(&(struct broadcast){ m, wp, lp, .async = 1, .cb = cb, .data = d });
        return TRUE;
    }
    struct wnd *w = recipient(h, m, wp, lp);
    return w && wsend_async(w, m, wp, lp, cb, d);
}
EXPORT_TURN BOOL WINAPI SendNotifyMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp) { USER_TURN; return send_async(h, m, wp, lp, NULL, 0); }
EXPORT_TURN BOOL WINAPI SendMessageCallbackA(HWND h, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    USER_TURN;
    return send_async(h, m, wp, lp, cb, d);
}
EXPORT BOOL WINAPI InSendMessage(void) { return in_send > 0; }

/* ------------------------------------------------ to another thread */

#define MAX_XMSG 32
enum { X_FREE, X_WAIT, X_TAKEN, X_DONE, X_CALLBACK };   /* X_CALLBACK: answered, the sender's callback is due */
static struct xmsg {
    int state;
    DWORD from, to;                 /* threads */
    DWORD from_p, to_p;             /* and their processes */
    HWND h;
    UINT m;
    WPARAM wp;
    LPARAM lp;
    LRESULT r;
    LPARAM copy;                    /* lp's copy in the shared heap, or 0, */
    int size;                       /* and its size */
    int timed;                      /* a bounded SendMessageTimeout */
    int orphan;                     /* the sender has ended, gave up or does not wait (frees copy) */
    SENDASYNCPROC cb;               /* SendMessageCallback: called in the sender with the answer */
    ULONG_PTR cbdata;
    u32 seq;                        /* the order the receiver took them in (ReplyMessage) */
    int *replied;                   /* the receiver's: ReplyMessage answered it */
} xq[MAX_XMSG];
static u32 xseq;

/* a copy in the shared heap of what lp points to, for the messages whose
 * lParam is a pointer; copied back after the call */
static int xsize(UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_SETTEXT: case WM_SETTINGCHANGE: case WM_DEVMODECHANGE:
        return lp ? (int)strlen((const char *)lp) + 1 : 0;
    case WM_GETTEXT: return (int)wp;
    case WM_WINDOWPOSCHANGING: case WM_WINDOWPOSCHANGED: return sizeof(WINDOWPOS);
    case WM_GETMINMAXINFO: return sizeof(MINMAXINFO);
    case WM_NCCALCSIZE: return wp ? (int)(sizeof(NCCALCSIZE_PARAMS) + sizeof(WINDOWPOS)) : (int)sizeof(RECT);
    case WM_STYLECHANGING: case WM_STYLECHANGED: return sizeof(STYLESTRUCT);
    case WM_COPYDATA: return lp ? (int)(sizeof(COPYDATASTRUCT) + ((COPYDATASTRUCT *)lp)->cbData) : 0;
    }
    return 0;
}

static LPARAM marshal(UINT m, WPARAM wp, LPARAM lp, int n)
{
    u8 *b = mem_alloc((unsigned)n);
    if (!b)
        return 0;
    if (m == WM_NCCALCSIZE && wp) {
        NCCALCSIZE_PARAMS *p = (NCCALCSIZE_PARAMS *)b;
        *p = *(NCCALCSIZE_PARAMS *)lp;
        if (p->lppos) {
            *(WINDOWPOS *)(p + 1) = *p->lppos;
            p->lppos = (WINDOWPOS *)(p + 1);
        }
    } else if (m == WM_COPYDATA) {
        COPYDATASTRUCT *c = (COPYDATASTRUCT *)b;
        *c = *(COPYDATASTRUCT *)lp;
        if (c->cbData) {
            memcpy(c + 1, c->lpData, c->cbData);
            c->lpData = c + 1;
        } else {
            c->lpData = NULL;
        }
    } else if (m != WM_GETTEXT) {
        memcpy(b, (void *)lp, (unsigned)n);
    }
    return (LPARAM)b;
}

static void unmarshal(UINT m, WPARAM wp, LPARAM lp, LPARAM copy, int n)
{
    switch (m) {
    case WM_GETTEXT:
    case WM_WINDOWPOSCHANGING: case WM_GETMINMAXINFO: case WM_STYLECHANGING:
        memcpy((void *)lp, (void *)copy, (unsigned)n);
        break;
    case WM_NCCALCSIZE:
        if (wp) {
            NCCALCSIZE_PARAMS *o = (NCCALCSIZE_PARAMS *)lp, *c = (NCCALCSIZE_PARAMS *)copy;
            memcpy(o->rgrc, c->rgrc, sizeof o->rgrc);
            if (o->lppos && c->lppos)
                *o->lppos = *c->lppos;
        } else {
            *(RECT *)lp = *(RECT *)copy;
        }
        break;
    }
    mem_free((void *)copy);
}

/* messages other processes sent to this one: called where it waits. The
 * sender goes on as soon as its answer is there (W98RW_Reply switches to
 * it): what this thread has left to do, such as painting, comes after. */
static int xwaiting;                /* messages in xq nobody has taken yet */
static int xcallbacks;              /* answers in xq for SendMessageCallback */

static void xfree(struct xmsg *x)
{
    if (x->copy)
        mem_free((void *)x->copy);
    x->state = X_FREE;
}

/* the receiver's answer to x: to the sender that waits, to the sender's
 * callback, or nowhere */
static void xanswer(struct xmsg *x, LRESULT r)
{
    *x->replied = 1;
    x->r = r;
    if (x->cb) {
        x->state = X_CALLBACK;
        xcallbacks++;
        wake_now(x->from);
    } else if (x->orphan) {
        xfree(x);
    } else {
        x->state = X_DONE;
        sys.reply(x->from);
    }
}

/* An ordinary kernel wait is not a message pump. In particular, a
 * WaitForSingleObject followed by Sleep must not pick up a timed send
 * from another thread here. Keep servicing unbounded sends during
 * kernel waits to avoid deadlocking processes that wait on each other. */
enum pump { PUMP_MESSAGES, PUMP_WAIT, PUMP_SLEEP };
static void take_sent_from(enum pump how)
{
    if (!xwaiting && !xcallbacks)
        return;
    DWORD me = MET();
    for (int i = 0; i < MAX_XMSG; i++) {
        struct xmsg *x = &xq[i];
        if (x->state == X_CALLBACK && x->from == me) {
            /* our SendMessageCallback was answered */
            struct xmsg c = *x;
            xfree(x);
            xcallbacks--;
            c.cb(c.h, c.m, c.cbdata, c.r);
            continue;
        }
        if (!xwaiting)
            continue;
        if (x->state != X_WAIT || x->to != me)
            continue;
        /* No sender waits on an asynchronous notification. An ordinary
         * wait leaves it pending for the next queue read in this process. */
        if (how != PUMP_MESSAGES && (how == PUMP_SLEEP || x->timed || x->orphan) && x->from_p == ME())
            continue;
        x->state = X_TAKEN;
        x->seq = ++xseq;
        xwaiting--;
        int replied = 0;
        x->replied = &replied;
        struct wnd *w = W(x->h);
        in_send++;
        LRESULT r = w && w->proc ? w->proc(x->h, x->m, x->wp, x->lp) : 0;
        in_send--;
        if (!replied)
            xanswer(x, r);
        i = -1;                     /* others may have come meanwhile */
    }
}
void take_sent(void) { take_sent_from(PUMP_MESSAGES); }

/* ReplyMessage: the message from another thread this one is handling
 * (the innermost) is answered now; the sender goes on */
EXPORT BOOL WINAPI ReplyMessage(LRESULT r)
{
    struct xmsg *in = NULL;
    for (int i = 0; i < MAX_XMSG; i++)
        if (xq[i].state == X_TAKEN && xq[i].to == MET() && !*xq[i].replied && (!in || xq[i].seq > in->seq))
            in = &xq[i];
    if (!in)
        return FALSE;
    xanswer(in, r);
    return TRUE;
}

static struct xmsg *xslot(void)
{
    for (int i = 0; i < MAX_XMSG; i++)
        if (xq[i].state == X_FREE)
            return &xq[i];
    return NULL;
}

/* into the free slot x: the message for w's thread. 0 when there is no
 * room for a copy of what lp points to. */
static int xput(struct xmsg *x, struct wnd *w, UINT m, WPARAM wp, LPARAM lp, int orphan, SENDASYNCPROC cb, ULONG_PTR d)
{
    int n = IS_PRIVATE(lp) ? xsize(m, wp, lp) : 0;
    LPARAM copy = n ? marshal(m, wp, lp, n) : 0;
    if (n && !copy)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    x->from = MET();
    x->to = w->tid;
    x->from_p = ME();
    x->to_p = w->pid;
    x->h = w->h;
    x->m = m;
    x->wp = wp;
    x->lp = copy ? copy : lp;
    x->copy = copy;
    x->size = n;
    x->timed = 0;
    x->orphan = orphan;
    x->cb = cb;
    x->cbdata = d;
    x->state = X_WAIT;
    xwaiting++;
    qs_mark(w->tid, QS_SENDMESSAGE);
    return 1;
}

/* SendNotifyMessage and SendMessageCallback to a window of another
 * thread: queued for its thread, and nobody waits for the answer (the
 * callback, if any, gets it in this thread). 0: no free slot. */
int xsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    struct xmsg *x = xslot();
    if (!x || !xput(x, w, m, wp, lp, 1, cb, d))
        return 0;
    wake_now(x->to);
    return 1;
}

/* KERNEL32 calls this when a process waits elsewhere (Sleep,
 * WaitForSingleObject): a process that waits for another one would
 * otherwise never take that one's messages, and both would hang */
EXPORT void WINAPI W98RW_UserTakeSent(void) { take_sent_from(PUMP_WAIT); }
EXPORT void WINAPI W98RW_UserTakeSentOther(void) { take_sent_from(PUMP_SLEEP); }

/* the sender gives up on x: unanswered, or still being handled (then the
 * receiver frees it and the copy) */
static void xgive_up(struct xmsg *x)
{
    if (x->state == X_TAKEN) {
        x->orphan = 1;
        return;
    }
    if (x->state == X_WAIT)
        xwaiting--;
    if (x->state == X_CALLBACK)
        xcallbacks--;
    xfree(x);
}

/* time to stop waiting for tid's thread: f, ms and the start of the wait
 * as SendMessageTimeout's */
static int xtoo_long(DWORD tid, UINT f, UINT ms, DWORD start)
{
    if ((f & SMTO_ABORTIFHUNG) && thread_hung(tid))
        return 1;
    return ms != INFINITE && GetTickCount() - start >= ms && (!(f & SMTO_NOTIMEOUTIFNOTHUNG) || thread_hung(tid));
}

/* wsend to a window of another thread whose procedure must run there: f
 * and ms as SendMessageTimeout's; 0 if it gave up (*r is 0 then) */
int xsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r)
{
    struct xmsg *x;
    DWORD start = GetTickCount(), tid = w->tid;
    *r = 0;
    if ((f & SMTO_ABORTIFHUNG) && thread_hung(tid))
        return 0;
    while (!(x = xslot())) {
        yield();                    /* all slots busy: wait for one */
        if (!W(w->h) || xtoo_long(tid, f, ms, start))
            return 0;
    }
    if (!xput(x, w, m, wp, lp, 0, NULL, 0))
        return 0;
    x->timed = ms != INFINITE;
    int limited = x->timed || (f & SMTO_ABORTIFHUNG);
    DWORD step = 100;
    if (ms != INFINITE && ms < step)
        step = ms ? ms : 1;
    /* straight to the receiver and, with its answer, straight back */
    show_cursor();
    for (int first = 1; x->state != X_DONE; first = 0) {
        if (first ? sys.sendwait(x->to, step) : sys.wait(step, 0, 0))
            display_poll();
        take_sent();                /* messages sent to us meanwhile */
        if (limited && x->state != X_DONE && xtoo_long(tid, f, ms, start)) {
            xgive_up(x);
            return 0;
        }
    }
    *r = x->r;
    x->state = X_FREE;
    if (x->copy)
        unmarshal(m, wp, lp, x->copy, x->size);
    return 1;
}

/* a process or a thread ended (msg_end) */
PROCESS_END void send_end(DWORD pid, DWORD tid)
{
    for (struct xmsg *x = xq; x < xq + MAX_XMSG; x++) {
        int sender = ENDED(x->from_p, x->from);
        if ((x->state == X_WAIT || x->state == X_TAKEN) && ENDED(x->to_p, x->to)) {
            if (x->state == X_WAIT)
                xwaiting--;
            x->r = 0;
            x->state = X_DONE;
            if (x->cb && !sender) {
                x->state = X_CALLBACK;      /* the callback still gets its 0 */
                xcallbacks++;
                wake(x->from);
            } else if (x->orphan) {         /* its sender gave up on it: nobody waits */
                xgive_up(x);
            }
        }
        if (x->state != X_FREE && sender) {
            if (x->state != X_CALLBACK)
                x->cb = NULL;       /* nobody to call back */
            xgive_up(x);
        }
    }
}

/* messages for thread me that it has not taken yet */
int sent_waiting(DWORD me)
{
    for (int i = 0; xwaiting && i < MAX_XMSG; i++)
        if (xq[i].state == X_WAIT && xq[i].to == me)
            return 1;
    return 0;
}
