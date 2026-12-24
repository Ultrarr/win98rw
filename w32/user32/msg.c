/* USER32.DLL for win98rw: the message queue, timers, keyboard and mouse.
 *
 * One queue for all processes (each has one thread), each message marked
 * with the process it is for: the owner of its window. GetMessage looks,
 * in this order, at messages sent from other processes, posted messages,
 * new input, WM_QUIT, the process's windows that need painting and its
 * timers that are due; with nothing to do it lets the other processes run
 * (KERNEL32's W98RW_Yield), which gives the time slice back (INT 2Fh
 * AX=1680h) once all of them wait, so idle programs cost no CPU.
 *
 * SendMessage to a window of another process whose procedure is in that
 * process's private memory waits until that process takes the message
 * (in its GetMessage, PeekMessage or own SendMessage). Pointers in the
 * usual messages (text, WINDOWPOS, MINMAXINFO, ...) are copied through
 * the shared heap.
 *
 * Not responding: a thread that has not looked for messages for HUNG_MS
 * and does not wait in KERNEL32 (W98RW_ThreadHung) is hung. USER32's own
 * messages to its windows give up at once (wsend), SendMessageTimeout
 * keeps its time and SMTO_ABORTIFHUNG, and one thread may hold at most
 * QCAP of the queue's QLEN posted messages, so a hung program cannot fill
 * the queue for everyone. Ctrl+Alt+Del opens Close Program (taskman.c).
 *
 * Keyboard input comes from the kernel's queue of key events (vendor API
 * 411h, kernel/input.c), the same one DirectInput reads: each change of a
 * key gives WM_KEYDOWN or WM_KEYUP with its own scan code, Shift, Ctrl and
 * Alt included, USER32 repeats a held key itself, TranslateMessage adds
 * WM_CHAR from USER32's layouts (kbd.c), and GetAsyncKeyState is the keys'
 * state as the kernel last said. Without the kernel's queue the keys come
 * from the BIOS (INT 16h) as before. The mouse comes from a DOS
 * mouse driver (INT 33h) when one is loaded, else from the kernel's own
 * PS/2 mouse driver (vendor API 411h-413h, kernel/input.c), as Windows 98
 * has its own; USER32 draws the cursor. While a DOS VM has the whole
 * screen, the mouse is that VM's (the kernel feeds it) and makes no
 * messages here.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "ddepriv.h"
#include "../lib/vendor.h"
#include "../../common/vendor/drivers.h"
#include "../../common/vendor/process.h"

#define QLEN 512
#define QCAP (QLEN / 2)             /* posted messages one thread may have waiting */
static MSG q[QLEN];
static DWORD qpid[QLEN], qtid[QLEN];   /* the process and thread each message is for */
static u8 qkey[QLEN];               /* a key pressed or let go, not posted by a program */
static int qhead, qlen;
#define MAX_QUITS 16
static struct { DWORD pid, tid; int code; } quits[MAX_QUITS];   /* PostQuitMessage */
static DWORD last_time;
static POINT last_pos;
int mouse_x, mouse_y, mouse_ok, cursor_count;
static int mouse_inited, mouse_btn;
static int mouse_kernel;             /* the kernel's PS/2 driver, not INT 33h */
static u32 mouse_seq;                 /* its next event wanted (vendor API 411h) */
int dos_screen;                       /* a DOS VM has the whole screen: no painting (all is repainted when it ends) */
static u8 keystate[256];
static u8 char_of[256];             /* scan code (80h: after E0h) -> character, for TranslateMessage */
static HWND shell_hook;
static UINT shell_msg;

struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));
static int (WINAPI *rm_int)(int, void *);

static void bios(int vec, struct rm *r)
{
    if (!rm_int)
        rm_int = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_RealModeInt");
    if (rm_int)
        rm_int(vec, r);
}

static u8 bios_flags(void)
{
    u32 a = 0x417;
    u8 v;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movb (%1), %0" : "=q"(v) : "r"(a) : "memory");
    return v;
}

/* KERNEL32's W98RW_Wake and W98RW_WaitMessage: a thread whose GetMessage
 * has nothing to do waits without being run until something happens for
 * it, so it costs nothing while other threads work. Whatever makes work
 * for another thread wakes it: a message posted or sent to it, its
 * windows invalidated, a timer set. */
static void (WINAPI *k32_wake)(DWORD);
static void (WINAPI *k32_signal)(DWORD);            /* W98RW_Signal: a message came for it, it need not wait for its turn */
static DWORD (WINAPI *k32_waitmsg)(DWORD);
static DWORD (WINAPI *k32_sendwait)(DWORD, DWORD);  /* W98RW_SendWait: wake, switch to it, wait */
static void (WINAPI *k32_reply)(DWORD);             /* W98RW_Reply: wake and switch to it */
static const u32 not_linked = 1, no_turns = 0;
const volatile u32 *user_owed = &not_linked;        /* W98RW_TurnAddr: the others are due; take_turn finds it the first time */
static void (WINAPI *k32_turn)(void);               /* W98RW_TakeTurn */
static void (WINAPI *k32_alive)(void);              /* W98RW_ThreadAlive: we look for messages */
static BOOL (WINAPI *k32_hung)(DWORD, DWORD);       /* W98RW_ThreadHung */
static BOOL (WINAPI *k32_startuse)(DWORD, DWORD *); /* W98RW_StartUse */
static const volatile u32 *cold_bits = &no_turns;   /* W98RW_ColdAddr */
static void (WINAPI *k32_cold)(DWORD);              /* W98RW_ColdAhead */
static void link_wait(void)
{
    static int looked;
    if (looked)
        return;
    looked = 1;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    k32_wake = (void *)GetProcAddress(k, "W98RW_Wake");
    k32_signal = (void *)GetProcAddress(k, "W98RW_Signal");
    k32_waitmsg = (void *)GetProcAddress(k, "W98RW_WaitMessage");
    k32_sendwait = (void *)GetProcAddress(k, "W98RW_SendWait");
    k32_reply = (void *)GetProcAddress(k, "W98RW_Reply");
    k32_alive = (void *)GetProcAddress(k, "W98RW_ThreadAlive");
    k32_turn = (void *)GetProcAddress(k, "W98RW_TakeTurn");
    const volatile u32 *(WINAPI *addr)(void) = (void *)GetProcAddress(k, "W98RW_TurnAddr");
    const volatile u32 *owed = addr && k32_turn ? addr() : NULL;
    user_owed = owed ? owed : &no_turns;
    k32_hung = (void *)GetProcAddress(k, "W98RW_ThreadHung");
    k32_startuse = (void *)GetProcAddress(k, "W98RW_StartUse");
    k32_cold = (void *)GetProcAddress(k, "W98RW_ColdAhead");
    const volatile u32 *(WINAPI *bits)(void) = (void *)GetProcAddress(k, "W98RW_ColdAddr");
    const volatile u32 *cold = bits && k32_cold ? bits() : NULL;
    if (cold)
        cold_bits = cold;
}

/* takes flag (STARTF_*) of what this process was started with, once */
BOOL k32_start_use(DWORD flag, DWORD v[2])
{
    link_wait();
    return k32_startuse && k32_startuse(flag, v);
}

/* The last act of a call that the program itself made (USER_WAITS): if
 * the timer found the thread's quantum over during the call, the others
 * run now. The timer switches no threads in USER32, so without this a
 * program that makes one short call after another (it fills a list) held
 * every other one up until it was done. It is the same as a switch at the
 * program's next instruction: USER32 has nothing left to do here. */
void take_turn(void)
{
    link_wait();
    if (*user_owed)
        k32_turn();
}

/* tid's thread is not responding (see the top) */
int thread_hung(DWORD tid)
{
    link_wait();
    return tid && tid != MET() && k32_hung && k32_hung(tid, HUNG_MS);
}

/* Windows XP's way to ask; Windows 98 has none, programs that look for it
 * find it */
EXPORT BOOL WINAPI IsHungAppWindow(HWND h)
{
    struct wnd *w = W(h);
    return w && thread_hung(w->tid);
}

PROCESS_END void wake(DWORD tid)
{
    link_wait();
    if (k32_wake && tid != MET())
        k32_wake(tid);
}
/* the same when a message came for it: it runs once the call is over
 * (USER_TURN), as on Windows 98, not when this thread's quantum ends */
void wake_now(DWORD tid)
{
    link_wait();
    if (!k32_signal)
        wake(tid);
    else if (tid != MET())
        k32_signal(tid);
}

/* GetQueueStatus' "new since the last look" bits, per thread: set when
 * something comes for the thread, cleared by GetMessage/PeekMessage and,
 * for the kinds asked about, by GetQueueStatus. A timer is new when it
 * came due after the last look; painting is new until GetQueueStatus
 * has reported it. */
#define MAX_QS 64
static struct qs { DWORD tid, cleared; WORD changed; WORD painted; int hookdepth; int ntimers; } qs[MAX_QS];
static int qs_last;                 /* the entry found last: most looks are for the same thread */
static int timers_untracked;        /* a timer was set with no entry to count it in */

static struct qs *qs_of(DWORD tid, int make)
{
    struct qs *free_s = NULL;
    if (qs[qs_last].tid == tid)
        return &qs[qs_last];
    for (int i = 0; i < MAX_QS; i++) {
        if (qs[i].tid == tid) {
            qs_last = i;
            return &qs[i];
        }
        if (!qs[i].tid && !free_s)
            free_s = &qs[i];
    }
    if (!make || !free_s)
        return NULL;
    memset(free_s, 0, sizeof *free_s);
    free_s->tid = tid;
    free_s->cleared = GetTickCount();
    return free_s;
}

/* asked for the first time while there are WinEvent hooks */
int has_queue(int make) { return qs_of(MET(), make) != NULL; }

static void qs_clear(DWORD me, UINT f);
static UINT qs_now(DWORD me);
static UINT qs_new(DWORD me, UINT now_bits);

/* how deep this thread is in hook calls (hook.c) */
int *hook_depth_of_thread(void)
{
    static int spare;
    struct qs *e = qs_of(MET(), 1);
    return e ? &e->hookdepth : &spare;
}

void qs_mark(DWORD tid, UINT bits)
{
    struct qs *e = tid ? qs_of(tid, 1) : NULL;
    if (e)
        e->changed |= (WORD)bits;
}

/* the kind of a queued message, as GetQueueStatus names it */
static UINT qs_kind(UINT m)
{
    if (m == WM_HOTKEY)
        return QS_HOTKEY;
    if (m >= WM_KEYFIRST && m <= WM_KEYLAST)
        return QS_KEY;
    if (m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE)
        return QS_MOUSEMOVE;
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_NCLBUTTONDOWN && m <= WM_NCMBUTTONDBLCLK))
        return QS_MOUSEBUTTON;
    if (m == WM_TIMER)
        return QS_TIMER;
    if (m == WM_PAINT)
        return QS_PAINT;
    return QS_POSTMESSAGE | QS_ALLPOSTMESSAGE;
}

static int no_hurry;                    /* what is posted now waits for its thread's turn (shell_notify) */

/* 0 when the queue, or tid's share of it (QCAP), is full */
static int post_to(HWND h, DWORD pid, DWORD tid, UINT m, WPARAM wp, LPARAM lp)
{
    if (qlen == QLEN)
        return 0;
    if (qlen >= QCAP) {             /* only then can one thread have QCAP */
        int n = 0;
        for (int i = 0; i < qlen; i++)
            n += qtid[(qhead + i) % QLEN] == tid;
        if (n >= QCAP)
            return 0;
    }
    if (no_hurry)
        wake(tid);
    else
        wake_now(tid);
    qs_mark(tid, qs_kind(m));
    qpid[(qhead + qlen) % QLEN] = pid;
    qtid[(qhead + qlen) % QLEN] = tid;
    MSG *x = &q[(qhead + qlen++) % QLEN];
    x->hwnd = h; x->message = m; x->wParam = wp; x->lParam = lp;
    x->time = GetTickCount();
    x->pt.x = mouse_x; x->pt.y = mouse_y;
    qkey[(qhead + qlen - 1) % QLEN] = 0;
    return 1;
}

static void q_copy(int to, int from)
{
    to = (qhead + to) % QLEN;
    from = (qhead + from) % QLEN;
    q[to] = q[from];
    qpid[to] = qpid[from];
    qtid[to] = qtid[from];
    qkey[to] = qkey[from];
}

int post(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = h ? W(h) : NULL;
    if (w && w->tid)
        return post_to(h, w->pid, w->tid, m, wp, lp);
    return post_to(h, ME(), MET(), m, wp, lp);  /* the desktop's (or a thread message): ours */
}

static void post_key(struct wnd *t, UINT m, int vk, LPARAM lp)
{
    if (post(t ? t->h : NULL, m, (WPARAM)vk, lp))
        qkey[(qhead + qlen - 1) % QLEN] = 1;
}

/* a message that is read before the keys already pressed, as posted ones
 * are: a key's character, the command of a menu */
void post_first(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (!post(h, m, wp, lp))
        return;
    int last = qlen - 1, at = 0;
    DWORD tid = qtid[(qhead + last) % QLEN], pid = qpid[(qhead + last) % QLEN];
    while (at < last && !(qkey[(qhead + at) % QLEN] && qtid[(qhead + at) % QLEN] == tid))
        at++;
    if (at == last)
        return;
    MSG c = q[(qhead + last) % QLEN];
    for (int i = last; i > at; i--)
        q_copy(i, i - 1);
    at = (qhead + at) % QLEN;
    q[at] = c;
    qpid[at] = pid;
    qtid[at] = tid;
    qkey[at] = 0;
}

/* has the thread keys to read? */
int key_waiting(void)
{
    DWORD me = MET();
    for (int i = 0; i < qlen; i++)
        if (qtid[(qhead + i) % QLEN] == me && qkey[(qhead + i) % QLEN])
            return 1;
    return 0;
}

/* HWND_BROADCAST, and HWND_TOPMOST (-1) as Windows 98 takes it: every
 * top-level window. Private messages (WM_USER to 0BFFFh) mean nothing
 * to other windows: a broadcast of one goes nowhere and succeeds. */
static int is_bcast(HWND h) { return h == HWND_BROADCAST || h == HWND_TOPMOST; }
static int bcast_private(UINT m) { return m >= WM_USER && m < 0xC000; }

EXPORT_TURN BOOL WINAPI PostMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    if (is_bcast(h)) {
        wnd_init();
        for (struct wnd *c = bcast_private(m) ? NULL : desktop->child; c; c = c->next)
            post(c->h, m, wp, lp);
        return TRUE;
    }
    struct wnd *w = h ? W(h) : NULL;
    if (h && !w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    /* a DDE message's memory is the sender's: a copy goes to another process (dde.c) */
    if (w && IS_DDE_MSG(m) && w->tid && w->pid != ME())
        return dde_post_remote(w, m, wp, lp);
    if (!post(h, m, wp, lp)) {
        SetLastError(ERROR_NOT_ENOUGH_QUOTA);
        return FALSE;
    }
    return TRUE;
}
EXPORT_TURN BOOL WINAPI PostThreadMessageA(DWORD t, UINT m, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    if (!post_to(NULL, t == MET() ? ME() : 0, t, m, wp, lp)) {
        SetLastError(ERROR_NOT_ENOUGH_QUOTA);
        return FALSE;
    }
    return TRUE;
}
EXPORT void WINAPI PostQuitMessage(int code)
{
    int k = -1;
    for (int i = 0; i < MAX_QUITS; i++)
        if (quits[i].tid == MET() || (!quits[i].tid && k < 0))
            k = i;
    if (k >= 0) {
        quits[k].pid = ME();
        quits[k].tid = MET();
        quits[k].code = code;
    }
}

static int in_send;                 /* inside a message from another process */

static int quit_of(DWORD tid)
{
    for (int i = 0; i < MAX_QUITS; i++)
        if (quits[i].tid == tid)
            return i;
    return -1;
}

/* code address a is in USER32 itself */
extern IMAGE_DOS_HEADER __ImageBase;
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

EXPORT LRESULT WINAPI SendMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (is_bcast(h)) {
        if (!bcast_private(m)) {
            struct broadcast b = { m, wp, lp, .flags = SMTO_ABORTIFHUNG, .ms = INFINITE };
            EnumWindows(broadcast_one, (LPARAM)&b);
        }
        return 0;
    }
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    if (callwnd_hooks && (!w->tid || w->tid == MET()))
        hooks_callwnd(h, m, wp, lp);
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
long WINAPI BroadcastSystemMessage(DWORD flags, LPDWORD to, UINT m, WPARAM wp, LPARAM lp);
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
        if (!bcast_private(m)) {
            struct broadcast b = { m, wp, lp, .flags = f, .ms = t };
            EnumWindows(broadcast_one, (LPARAM)&b);
        }
        return TRUE;
    }
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    if (callwnd_hooks && (!w->tid || w->tid == MET()))
        hooks_callwnd(h, m, wp, lp);
    if (!wsend_x(w, m, wp, lp, f, t, &x)) {
        SetLastError(ERROR_TIMEOUT);
        return 0;
    }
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
    if (is_bcast(h)) {
        if (!bcast_private(m)) {
            struct broadcast b = { m, wp, lp, .async = 1, .cb = cb, .data = d };
            EnumWindows(broadcast_one, (LPARAM)&b);
        }
        return TRUE;
    }
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (callwnd_hooks && (!w->tid || w->tid == MET()))
        hooks_callwnd(h, m, wp, lp);
    return wsend_async(w, m, wp, lp, cb, d);
}
EXPORT_TURN BOOL WINAPI SendNotifyMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp) { USER_TURN; return send_async(h, m, wp, lp, NULL, 0); }
EXPORT_TURN BOOL WINAPI SendMessageCallbackA(HWND h, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    USER_TURN;
    return send_async(h, m, wp, lp, cb, d);
}
EXPORT BOOL WINAPI InSendMessage(void) { return in_send > 0; }

/* ------------------------------------------- messages between processes */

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
    LPARAM copy;                    /* lp's copy in the shared heap, or 0 */
    int orphan;                     /* the sender has ended, gave up or does not wait (frees copy) */
    SENDASYNCPROC cb;               /* SendMessageCallback: called in the sender with the answer */
    ULONG_PTR cbdata;
    u32 seq;                        /* the order the receiver took them in (ReplyMessage) */
    int *replied;                   /* the receiver's: ReplyMessage answered it */
} xq[MAX_XMSG];
static u32 xseq;
static void yield(void);
static void wait_for(int use_timers);
static void show_cursor(void);
static void display_poll(void);
static void input_idle(void);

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
        memcpy(c + 1, c->lpData, c->cbData);
        c->lpData = c + 1;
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
static void xanswer(struct xmsg *x, LRESULT r);
static void take_sent_from(int other_only);
static void take_sent(void) { take_sent_from(0); }
/* other_only: only what other processes sent (KERNEL32's Sleep; a
 * thread of this process that sends waits until we look for messages,
 * as in Windows) */
static void take_sent_from(int other_only)
{
    if (!xwaiting && !xcallbacks)
        return;
    DWORD me = MET();
    for (int i = 0; i < MAX_XMSG; i++) {
        struct xmsg *x = &xq[i];
        if (x->state == X_CALLBACK && x->from == me) {
            /* our SendMessageCallback was answered */
            SENDASYNCPROC cb = x->cb;
            HWND h = x->h;
            UINT m = x->m;
            ULONG_PTR d = x->cbdata;
            LRESULT r = x->r;
            if (x->copy)
                mem_free((void *)x->copy);
            x->state = X_FREE;
            xcallbacks--;
            cb(h, m, d, r);
            continue;
        }
        if (!xwaiting)
            continue;
        if (x->state != X_WAIT || x->to != me || (other_only && x->from_p == ME()))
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
        return;
    }
    if (x->orphan) {
        if (x->copy)
            mem_free((void *)x->copy);
        x->state = X_FREE;
        return;
    }
    x->state = X_DONE;
    link_wait();
    if (k32_reply)
        k32_reply(x->from);
    else
        wake(x->from);
}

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

/* SendNotifyMessage and SendMessageCallback to a window of another
 * thread: queued for its thread, and nobody waits for the answer (the
 * callback, if any, gets it in this thread). 0: no free slot. */
int xsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    struct xmsg *x = NULL;
    for (int i = 0; i < MAX_XMSG && !x; i++)
        if (xq[i].state == X_FREE)
            x = &xq[i];
    if (!x)
        return 0;
    int n = IS_PRIVATE(lp) ? xsize(m, wp, lp) : 0;
    LPARAM copy = n ? marshal(m, wp, lp, n) : 0;
    if (n && !copy) {               /* no room for a copy: not sent */
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    x->from = MET();
    x->to = w->tid;
    x->from_p = ME();
    x->to_p = w->pid;
    x->h = w->h;
    x->m = m;
    x->wp = wp;
    x->lp = copy ? copy : lp;
    x->r = 0;
    x->copy = copy;
    x->orphan = 1;
    x->cb = cb;
    x->cbdata = d;
    x->state = X_WAIT;
    xwaiting++;
    qs_mark(x->to, QS_SENDMESSAGE);
    wake_now(x->to);
    return 1;
}

/* KERNEL32 calls this when a process waits elsewhere (Sleep,
 * WaitForSingleObject): a process that waits for another one would
 * otherwise never take that one's messages, and both would hang */
EXPORT void WINAPI W98RW_UserTakeSent(void) { take_sent(); }
EXPORT void WINAPI W98RW_UserTakeSentOther(void) { take_sent_from(1); }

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
    x->state = X_FREE;
    if (x->copy)
        mem_free((void *)x->copy);
}

/* wsend to a window of another thread whose procedure must run there: f
 * and ms as SendMessageTimeout's; 0 if it gave up (*r is 0 then) */
int xsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r)
{
    struct xmsg *x = NULL;
    DWORD start = GetTickCount(), tid = w->tid;
    int hung_only = (f & SMTO_NOTIMEOUTIFNOTHUNG) != 0;
    *r = 0;
    if ((f & SMTO_ABORTIFHUNG) && thread_hung(tid))
        return 0;
    for (;;) {
        for (int i = 0; i < MAX_XMSG && !x; i++)
            if (xq[i].state == X_FREE)
                x = &xq[i];
        if (x)
            break;
        yield();                    /* all slots busy: wait for one */
        if (!W(w->h))
            return 0;
        if ((f & SMTO_ABORTIFHUNG) && thread_hung(tid))
            return 0;
        if (ms != INFINITE && GetTickCount() - start >= ms && (!hung_only || thread_hung(tid)))
            return 0;
    }
    int n = IS_PRIVATE(lp) ? xsize(m, wp, lp) : 0;
    LPARAM copy = n ? marshal(m, wp, lp, n) : 0;
    if (n && !copy) {               /* no room for a copy: not sent */
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    x->from = MET();
    x->to = w->tid;
    x->from_p = ME();
    x->to_p = w->pid;
    x->h = w->h;
    x->m = m;
    x->wp = wp;
    x->lp = copy ? copy : lp;
    x->r = 0;
    x->copy = copy;
    x->orphan = 0;
    x->cb = NULL;
    x->state = X_WAIT;
    xwaiting++;
    qs_mark(x->to, QS_SENDMESSAGE);
    link_wait();
    int limited = ms != INFINITE || (f & SMTO_ABORTIFHUNG);
    DWORD step = 100;
    if (ms != INFINITE && ms < step)
        step = ms ? ms : 1;
    if (k32_sendwait) {
        /* straight to the receiver and, with its answer, straight back */
        show_cursor();
        for (int first = 1; x->state != X_DONE; first = 0) {
            if (first ? k32_sendwait(x->to, step) : k32_waitmsg(step))
                display_poll();
            take_sent();            /* messages sent to us meanwhile */
            if (x->state == X_DONE || !limited)
                continue;
            if (((f & SMTO_ABORTIFHUNG) && thread_hung(tid)) ||
                (ms != INFINITE && GetTickCount() - start >= ms && (!hung_only || thread_hung(tid)))) {
                xgive_up(x);
                return 0;
            }
        }
    } else {
        wake(x->to);
        while (x->state != X_DONE)
            wait_for(0);            /* takes messages sent to us meanwhile */
    }
    *r = x->r;
    x->state = X_FREE;
    if (copy)
        unmarshal(m, wp, lp, copy, n);
    return 1;
}

/* --------------------------------------------------------------- timers */

#define MAX_TIMERS 64
static struct timer { HWND h; UINT_PTR id; UINT ms; DWORD due; TIMERPROC fn; int used; DWORD pid, tid; } timers[MAX_TIMERS];
static UINT_PTR next_tid = 0x7F00;

/* each thread's entry counts its timers: GetMessage and PeekMessage read
 * the clock for GetQueueStatus' "new timer" only when there are some */
static void timer_counted(struct timer *t, int d)
{
    struct qs *e = qs_of(t->tid, d > 0);
    if (!e) {
        if (d > 0)
            timers_untracked = 1;
    } else if (d > 0 || e->ntimers > 0) {
        e->ntimers += d;
    }
}
static void timer_free(struct timer *t)
{
    t->used = 0;
    timer_counted(t, -1);
}

EXPORT UINT_PTR WINAPI SetTimer(HWND h, UINT_PTR id, UINT ms, TIMERPROC fn)
{
    if (h && !W(h))
        return 0;
    if (ms < 10) ms = 10;
    int free_i = -1;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (timers[i].used && h && timers[i].h == h && timers[i].id == id && timers[i].pid == ME()) {
            free_i = i;
            break;
        }
        if (!timers[i].used && free_i < 0)
            free_i = i;
    }
    if (free_i < 0)
        return 0;
    if (!h)
        id = next_tid++;
    struct timer *t = &timers[free_i];
    if (t->used)
        timer_counted(t, -1);       /* set again: counted below */
    t->h = h; t->id = id; t->ms = ms; t->fn = fn; t->used = 1; t->pid = ME();
    struct wnd *tw = h ? W(h) : NULL;
    t->tid = tw && tw->tid ? tw->tid : MET();
    timer_counted(t, 1);
    t->due = GetTickCount() + ms;
    wake(t->tid);                   /* its wait may end earlier now */
    return h ? (id ? id : 1) : id;
}

EXPORT BOOL WINAPI KillTimer(HWND h, UINT_PTR id)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].h == h && timers[i].id == id && timers[i].pid == ME()) {
            timer_free(&timers[i]);
            return TRUE;
        }
    return FALSE;
}

void kill_timers(HWND h)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].h == h)
            timer_free(&timers[i]);
}

/* -------------------------------------------------------------- keyboard */

static const u8 scan_vk[0x59] = {
    0, VK_ESCAPE, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', VK_OEM_MINUS, VK_OEM_PLUS, VK_BACK, VK_TAB,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', VK_OEM_4, VK_OEM_6, VK_RETURN, VK_CONTROL, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', VK_OEM_1, VK_OEM_7, VK_OEM_3, VK_SHIFT, VK_OEM_5, 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2, VK_SHIFT, VK_MULTIPLY, VK_MENU, VK_SPACE, VK_CAPITAL,
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5,
    VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_NUMLOCK, VK_SCROLL, VK_HOME, VK_UP, VK_PRIOR, VK_SUBTRACT, VK_LEFT,
    VK_CLEAR, VK_RIGHT, VK_ADD, VK_END, VK_DOWN, VK_NEXT, VK_INSERT, VK_DELETE, 0, 0, 0, VK_F11, VK_F12,
};

/* BIOS keys (INT 16h AH=10h) -> virtual key and the scan code to report */
static int bios_vk(u8 scan, u8 ch, int *ext, u8 *rscan)
{
    *ext = ch == 0xE0;
    *rscan = scan;
    if (scan >= 0x54 && scan <= 0x5D) { *rscan = scan - 0x54 + 0x3B; return VK_F1 + scan - 0x54; }   /* shift-F1.. */
    if (scan >= 0x5E && scan <= 0x67) { *rscan = scan - 0x5E + 0x3B; return VK_F1 + scan - 0x5E; }   /* ctrl-F1.. */
    if (scan >= 0x68 && scan <= 0x71) { *rscan = scan - 0x68 + 0x3B; return VK_F1 + scan - 0x68; }   /* alt-F1.. */
    if (scan >= 0x78 && scan <= 0x83) { static const u8 r[] = {2,3,4,5,6,7,8,9,10,11,12,13}; *rscan = r[scan - 0x78]; return scan_vk[*rscan]; }
    switch (scan) {
    case 0x85: case 0x87: case 0x89: case 0x8B: *rscan = 0x57; return VK_F11;
    case 0x86: case 0x88: case 0x8A: case 0x8C: *rscan = 0x58; return VK_F12;
    case 0x73: *rscan = 0x4B; *ext = 1; return VK_LEFT;
    case 0x74: *rscan = 0x4D; *ext = 1; return VK_RIGHT;
    case 0x75: *rscan = 0x4F; *ext = 1; return VK_END;
    case 0x76: *rscan = 0x51; *ext = 1; return VK_NEXT;
    case 0x77: *rscan = 0x47; *ext = 1; return VK_HOME;
    case 0x84: *rscan = 0x49; *ext = 1; return VK_PRIOR;
    case 0x8D: *rscan = 0x48; *ext = 1; return VK_UP;
    case 0x91: *rscan = 0x50; *ext = 1; return VK_DOWN;
    case 0x92: *rscan = 0x52; *ext = 1; return VK_INSERT;
    case 0x93: *rscan = 0x53; *ext = 1; return VK_DELETE;
    case 0x94: case 0xA5: *rscan = 0x0F; return VK_TAB;        /* Ctrl+Tab, Alt+Tab */
    case 0x97: *rscan = 0x47; *ext = 1; return VK_HOME;
    case 0x98: *rscan = 0x48; *ext = 1; return VK_UP;
    case 0x99: *rscan = 0x49; *ext = 1; return VK_PRIOR;
    case 0x9B: *rscan = 0x4B; *ext = 1; return VK_LEFT;
    case 0x9D: *rscan = 0x4D; *ext = 1; return VK_RIGHT;
    case 0x9F: *rscan = 0x4F; *ext = 1; return VK_END;
    case 0xA0: *rscan = 0x50; *ext = 1; return VK_DOWN;
    case 0xA1: *rscan = 0x51; *ext = 1; return VK_NEXT;
    case 0xA2: *rscan = 0x52; *ext = 1; return VK_INSERT;
    case 0xA3: *rscan = 0x53; *ext = 1; return VK_DELETE;
    case 0xA6: *rscan = 0x1C; *ext = 1; return VK_RETURN;
    case 0xE0: *rscan = 0x1C; *ext = 1; return ch == 0x0A ? VK_RETURN : VK_RETURN;
    }
    if (scan < sizeof scan_vk)
        return scan_vk[scan];
    return 0;
}

static struct wnd *key_target(void)
{
    if (focus_w && W(focus_w->h))
        return focus_w;
    if (active_w && W(active_w->h))
        return active_w;
    return NULL;
}

void kbd_shift_state(u8 fl, int key);   /* kbd.c */
u8 kbd_char(u8 scan, u8 ch, u8 fl);
int kbd_scan_of(u8 c);

/* The process that set SPI_SETSCREENSAVERRUNNING: Alt+Tab, Alt+Esc and
 * Ctrl+Esc do nothing meanwhile, in any program, and the program gets the
 * key's release only (Windows 98 SE, SCRPROBE /K). SE leaves the parameter
 * set when that process ends without clearing it; here the keys come back. */
DWORD keys_locked;
static int locked_vk, locked_back;      /* the last such key, for W98RW_UserSwitchKey */
int alt_alone;

/* Ctrl+Esc: SC_TASKLIST to the shell hook window. The key is the user's
 * input to the shell, so the shell's process may take the foreground
 * (open the Start menu over a full-screen game, which then gets
 * WM_ACTIVATEAPP FALSE), as in Windows 98; without that right the foreground
 * lock kept the game active and the menu opened behind it. */
static void tasklist_key(void)
{
    struct wnd *s = W(shell_hook);
    fg_input_pid = s->pid;
    fg_input_ms = GetTickCount();
    post(shell_hook, WM_SYSCOMMAND, SC_TASKLIST, 0);
}

/* Alt+Tab (Shift+Alt+Tab back) goes to the next task window: the active
 * window first, then the other windows of the taskbar in Z order when Alt
 * went down, so that tapping Alt+Tab goes back and forth between the last
 * two and holding Alt walks the list. A minimized window is activated and
 * then gets SC_RESTORE, as on Windows 98 SE (FSPROBE: a full-screen
 * DirectDraw window that minimized itself, still topmost in Z order, comes
 * back on the second Alt+Tab). From the desktop or the taskbar the first
 * window of the list is next. There is no switcher box (yet). */
static HWND tab_list[32];
static int tab_n, tab_i, tab_seq;
static struct wnd *active_task(void)
{
    struct wnd *a = active_w;
    while (a && a->owner)
        a = a->owner;
    return a;
}

static void alt_tab(int back)
{
    alt_alone = 0;
    struct wnd *a = active_task();
    if (!tab_seq) {
        tab_n = 0;
        if (a && SHELL_TOP(a) && (a->style & WS_VISIBLE) && !(a->style & WS_DISABLED))
            tab_list[tab_n++] = a->h;
        tab_i = tab_n - 1;
        for (struct wnd *s = desktop->child; s && tab_n < 32; s = s->next)
            if (s != a && SHELL_TOP(s) && (s->style & WS_VISIBLE) && !(s->style & WS_DISABLED))
                tab_list[tab_n++] = s->h;
        tab_seq = 1;
    }
    if (!tab_n)
        return;
    tab_i = tab_i < 0 ? (back ? tab_n - 1 : 0) : (tab_i + (back ? tab_n - 1 : 1)) % tab_n;
    struct wnd *t = W(tab_list[tab_i]);
    if (!t || (t == a && !t->iconic))
        return;
    activate(t, ACT_USER);
    if ((t = W(tab_list[tab_i])) != NULL && t->iconic)
        post(t->h, WM_SYSCOMMAND, SC_RESTORE, 0);
}

/* The kernel's keyboard state (vendor API 412h, kernel/input.c): which
 * keys are down, as DirectInput key codes (the scan code, 80h after E0h).
 * The BIOS only says that a key was typed, so a key goes up (WM_KEYUP)
 * when the kernel sees it released: games that move while an arrow is
 * held (GTA) need the time between down and up. Without the kernel's
 * queue the up follows the down at once, as before. */
static int kernel_keys(u8 keys[32])
{
    static int broken;
    u8 buf[52];
    if (broken || vendor(W98RW_INPUT_STATE, NULL, NULL, NULL, (u32)buf)) {
        broken = 1;
        return 0;
    }
    memcpy(keys, buf, 32);
    return 1;
}

/* the keys we said went down and not yet up, by DirectInput key code:
 * the message's virtual key, 0 for none */
static struct { u16 vk; LPARAM lp; } held[256];
static u8 mods;                     /* BIOS shift flags last seen: 1-2 Shift, 4 Ctrl, 8 Alt */
static int nheld;                   /* how many keys other than Shift, Ctrl, Alt are held */
#define IS_MOD(dik) ((dik) == 0x2A || (dik) == 0x36 || (dik) == 0x1D || (dik) == 0x38)

/* Alt pressed and released with nothing between opens the menu
 * (DefWindowProc); another key, a click or Alt+Tab makes it a shift key */
int alt_released;
static void alt_watch(int vk, int down, int others)
{
    if (vk != VK_MENU)
        alt_alone = down ? 0 : alt_alone;
    else if (down)
        alt_alone = !others;
    else {
        alt_released = alt_alone;
        alt_alone = 0;
    }
}

/* Is it one of the system's (WM_SYSKEYDOWN, WM_SYSKEYUP)? alt and ctrl as
 * they are after the key. F10 is, a key with Alt but without Ctrl, and one
 * for a window without the focus. Alt let go is one only when no other key
 * was pressed meanwhile (alt_alone, before alt_watch). */
static int key_sys(int vk, int down, int alt, int ctrl)
{
    if (vk == VK_F10 || !focus_w)
        return 1;
    if (vk == VK_MENU && !down)
        return alt_alone && !ctrl;
    return alt && !ctrl;
}

static void key_up(int dik)
{
    int vk = held[dik].vk;
    if (!vk)
        return;
    held[dik].vk = 0;
    int alt = held[0x38].vk || held[0xB8].vk, ctrl = held[0x1D].vk || held[0x9D].vk;
    int sys = key_sys(vk, 0, alt, ctrl);
    alt_watch(vk, 0, 0);
    post_key(key_target(), sys ? WM_SYSKEYUP : WM_KEYUP, vk,
             (held[dik].lp & ~(1 << 29)) | 0xC0000000 | (alt ? 1 << 29 : 0));
    if (!IS_MOD(dik))
        nheld--;
}

static void key_down(int dik, int vk, int alt, int ctrl, LPARAM lp)
{
    int sys = key_sys(vk, 1, alt, ctrl);
    struct wnd *t = key_target();
    if (t) {
        fg_input_pid = t->pid;
        fg_input_ms = GetTickCount();
    }
    if (held[dik].vk && held[dik].vk != vk)
        key_up(dik);
    if (!held[dik].vk)                  /* not a repeat */
        alt_watch(vk, 1, nheld || held[0x2A].vk || held[0x36].vk || held[0x1D].vk || held[0x9D].vk);
    post_key(t, sys ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, lp | (held[dik].vk ? 0x40000000 : 0));
    if (!held[dik].vk && !IS_MOD(dik))
        nheld++;
    held[dik].vk = (u16)vk;
    held[dik].lp = lp;
}

static int locked_key(int dik, int vk, u8 shifts, LPARAM lp)
{
    int alt = (shifts & 8) != 0, ctrl = (shifts & 4) != 0;
    if (!keys_locked || !((alt && !ctrl && (vk == VK_TAB || vk == VK_ESCAPE)) || (ctrl && vk == VK_ESCAPE)))
        return 0;
    alt_alone = 0;
    locked_vk = vk;
    locked_back = (shifts & 3) != 0;
    if (!held[dik].vk) {
        nheld++;
        held[dik].vk = (u16)vk;
        held[dik].lp = lp;
    }
    return 1;
}

/* DDRAW.DLL holds the keys in exclusive mode and does what the user asked
 * for when the release reaches the program's window. A program that keeps
 * the release from its window cannot be left (Windows 98 SE, SCRPROBE /D).
 * With no other window Alt+Tab goes to the desktop (SCRPROBE /A); a window
 * alone that is not in exclusive mode stays. */
EXPORT void WINAPI W98RW_UserSwitchKey(int vk)
{
    if (!keys_locked || vk != locked_vk)
        return;
    keys_locked = 0;
    locked_vk = 0;
    if (vk == VK_TAB) {
        struct wnd *a = active_task();
        alt_tab(locked_back);
        if (tab_n == 1 && a && a->h == tab_list[0] && active_task() == a && W(GetShellWindow()) != desktop)
            activate(W(GetShellWindow()), ACT_USER);
        if (!held[0x38].vk && !held[0xB8].vk)
            tab_seq = 0;
    } else if ((held[0x1D].vk || held[0x9D].vk) && shell_hook && W(shell_hook))
        tasklist_key();
}

/* Shift, Ctrl and Alt alone never reach the BIOS's buffer: their messages
 * come from the BIOS's shift flags */
static void mod_keys(u8 f)
{
    static const struct { u8 mask, dik, vk; } m[] = {
        { 2, 0x2A, VK_SHIFT }, { 1, 0x36, VK_SHIFT }, { 4, 0x1D, VK_CONTROL }, { 8, 0x38, VK_MENU },
    };
    u8 ch = (u8)((f ^ mods) & 0x0F);
    mods = (u8)(f & 0x0F);
    for (u32 i = 0; i < sizeof m / sizeof *m; i++) {
        if (!(ch & m[i].mask))
            continue;
        int alt = (f & 8) != 0;
        if (f & m[i].mask) {
            if (!held[m[i].dik].vk)
                key_down(m[i].dik, m[i].vk, alt, (f & 4) != 0, 1 | (LPARAM)m[i].dik << 16 | (alt ? 1 << 29 : 0));
        } else
            key_up(m[i].dik);
    }
}

static void kbd_poll_bios(void)
{
    u8 f0 = bios_flags();
    if (!(f0 & 8))
        tab_seq = 0;                    /* Alt is up: the next Alt+Tab starts over */
    kbd_shift_state(f0, 0);
    mod_keys(f0);
    for (int n = 0; n < 16; n++) {
        struct rm r = { 0 };
        r.eax = 0x1100;
        r.flags = 0x40;
        bios(0x16, &r);
        if (r.flags & 0x40)                     /* ZF: no key */
            break;
        memset(&r, 0, sizeof r);
        r.eax = 0x1000;
        bios(0x16, &r);
        u8 scan = (u8)(r.eax >> 8), ch = (u8)r.eax;
        int ext;
        u8 rs;
        int vk = bios_vk(scan, ch, &ext, &rs);
        if (ch == 0xE0 || ch == 0xF0)
            ch = 0;
        if (!vk)
            continue;
        u8 fl = bios_flags();
        kbd_shift_state(fl, 1);
        ch = kbd_char(rs, ch, fl);
        int alt = (fl & 8) != 0, ctrl = (fl & 4) != 0;
        LPARAM lp = 1 | (LPARAM)rs << 16 | (ext ? 1 << 24 : 0) | (alt ? 1 << 29 : 0);
        if (locked_key((rs & 0x7F) | (ext ? 0x80 : 0), vk, fl, lp))
            continue;
        if (vk == VK_TAB && alt && !ctrl) {
            alt_tab((fl & 3) != 0);
            continue;
        }
        if (vk == VK_ESCAPE && ctrl && shell_hook && W(shell_hook)) {
            tasklist_key();
            continue;
        }
        char_of[(rs & 0x7F) | (ext ? 0x80 : 0)] = ch;
        key_down((rs & 0x7F) | (ext ? 0x80 : 0), vk, alt, ctrl, lp);
    }
    /* up: what the kernel no longer sees down (without it, at once) */
    if (!nheld)
        return;
    u8 k[32];
    int have = kernel_keys(k);
    for (int i = 0; i < 256 && nheld; i++)
        if (held[i].vk && !IS_MOD(i) && (!have || !(k[i >> 3] & 1 << (i & 7))))
            key_up(i);
}

/* ------------------------------------- keys from the kernel's queue */

static int kin_keys = -1;           /* keys from the kernel's queue: 1, the BIOS's: 0, -1 not looked */
static const volatile u32 *kin_next;    /* the kernel's next event number (hint page), or NULL */
static u8 kdown[32];                /* the keys down, by DirectInput code */
static u8 async_ks[256];            /* GetAsyncKeyState: 80h down, 1 pressed since the last look */
static u8 rep_dik;                  /* the key USER32 repeats, 0 none */
static DWORD rep_at;                /* when it repeats next */
#define KDOWN(d) (kdown[(d) >> 3] & (1u << ((d) & 7)))

static void kin_init(void)
{
    if (kin_keys >= 0)
        return;
    u32 b = 0, c = 0;
    kin_keys = vendor(W98RW_INPUT_VERSION, &b, &c, NULL, 0) == 0;
    if (!kin_keys)
        return;
    if (!mouse_kernel)
        mouse_seq = c;              /* one reader for keys and the kernel's mouse */
    const volatile u32 *(WINAPI *addr)(void) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_InputSeqAddr");
    kin_next = addr ? addr() : NULL;
}

/* Shift, Ctrl, Alt as the BIOS's flags have them (1 right Shift, 2 left
 * Shift, 4 Ctrl, 8 Alt), from the keys down; the locks from the BIOS,
 * which still sees every key the desktop's VM gets */
static u8 kin_flags(void)
{
    return (u8)((KDOWN(0x36) ? 1 : 0) | (KDOWN(0x2A) ? 2 : 0) | (KDOWN(0x1D) || KDOWN(0x9D) ? 4 : 0) |
                (KDOWN(0x38) || KDOWN(0xB8) ? 8 : 0) | (bios_flags() & 0x70));
}

/* the virtual key of DirectInput key d (fl: kin_flags) */
static int dik_vk(u8 d, u8 fl)
{
    static const u8 pad[13] = { VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9, VK_SUBTRACT, VK_NUMPAD4, VK_NUMPAD5,
                                VK_NUMPAD6, VK_ADD, VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3, VK_NUMPAD0, VK_DECIMAL };
    if (d >= 0x47 && d <= 0x53 && (fl & 0x20))
        return pad[d - 0x47];       /* the keypad with Num Lock */
    if (d < sizeof scan_vk)
        return scan_vk[d];
    switch (d) {
    case 0x9C: return VK_RETURN;
    case 0x9D: return VK_CONTROL;
    case 0xB5: return VK_DIVIDE;
    case 0xB7: return VK_SNAPSHOT;
    case 0xB8: return VK_MENU;
    case 0xC5: return VK_PAUSE;
    case 0xDB: return VK_LWIN;
    case 0xDC: return VK_RWIN;
    case 0xDD: return VK_APPS;
    }
    if (d >= 0xC7 && d <= 0xD3)
        return scan_vk[d & 0x7F];   /* the grey keys: Home ... Delete */
    return 0;
}

/* the character of key d on the US keyboard (kbd.c puts the active
 * layout's over it): Shift and Caps Lock, Ctrl's control characters,
 * the keypad's with Num Lock; 0 with Alt (TranslateMessage asks the
 * layout for Alt+letter) */
static const char us_lo[] = "\0\x1b" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\" "zxcvbnm,./\0*\0 ";
static const char us_hi[] = "\0\x1b" "!@#$%^&*()_+\b\t" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?\0*\0 ";
_Static_assert(sizeof us_lo == 0x3B && sizeof us_hi == 0x3B, "the US keys 00h-39h");
static u8 us_char(u8 d, u8 fl)
{
    int shift = (fl & 3) != 0, ctrl = (fl & 4) != 0, alt = (fl & 8) != 0;
    if (alt)
        return 0;
    if (d == 0x9C)
        return ctrl ? '\n' : '\r';
    if (d == 0xB5)
        return ctrl ? 0 : '/';
    if (d >= 0x47 && d <= 0x53) {
        static const char pad[] = "789-456+1230.";
        return ctrl ? 0 : (fl & 0x20) || d == 0x4A || d == 0x4E ? (u8)pad[d - 0x47] : 0;
    }
    if (d >= 0x3A)
        return 0;
    u8 c = (u8)us_lo[d];
    if (c >= 'a' && c <= 'z')
        return ctrl ? (u8)(c & 0x1F) : shift ^ ((fl & 0x40) != 0) ? (u8)(c - 32) : c;
    if (ctrl) {
        switch (c) {
        case '[': return 0x1B;
        case ']': return 0x1D;
        case '\\': return 0x1C;
        case '\b': return 0x7F;
        case '\r': return '\n';
        }
        return 0;
    }
    return shift ? (u8)us_hi[d] : c;
}

static void async_set(int vk, int down)
{
    if (down)
        async_ks[vk] = 0x81;
    else
        async_ks[vk] &= (u8)~0x80;
}

/* a key went down or up (DirectInput code d) */
static void kin_key(u8 d, int down)
{
    u8 bit = (u8)(1u << (d & 7));
    int was = KDOWN(d) != 0;
    kdown[d >> 3] = down ? kdown[d >> 3] | bit : kdown[d >> 3] & (u8)~bit;
    u8 fl = kin_flags();
    int vk = dik_vk(d, fl), mod = vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU;
    if (!vk)
        return;
    if (mod) {                      /* the side's key and both together */
        int side = vk == VK_SHIFT ? (d == 0x36 ? VK_RSHIFT : VK_LSHIFT) :
                   vk == VK_CONTROL ? (d & 0x80 ? VK_RCONTROL : VK_LCONTROL) : (d & 0x80 ? VK_RMENU : VK_LMENU);
        async_set(side, down);
        async_set(vk, down || (vk == VK_SHIFT ? (fl & 3) : vk == VK_CONTROL ? (fl & 4) : (fl & 8)));
    } else
        async_set(vk, down);
    if (!(fl & 8))
        tab_seq = 0;                /* Alt is up: the next Alt+Tab starts over */
    if (!down) {
        if (rep_dik == d)
            rep_dik = 0;
        key_up(d);
        if (mod)
            kbd_shift_state(fl, 0);     /* a layout switch (Alt+Shift) */
        return;
    }
    if (was)
        return;
    int alt = (fl & 8) != 0, ctrl = (fl & 4) != 0, ext = (d & 0x80) && d != 0xC5;
    u8 rs = d & 0x7F;
    LPARAM lp = 1 | (LPARAM)rs << 16 | (ext ? 1 << 24 : 0) | (alt ? 1 << 29 : 0);
    if (mod) {
        kbd_shift_state(fl, 0);
        key_down(d, vk, alt, ctrl, lp);
        return;
    }
    kbd_shift_state(fl, 1);
    if (locked_key(d, vk, fl, lp))
        return;
    if (vk == VK_TAB && alt && !ctrl) {
        alt_tab((fl & 3) != 0);
        return;
    }
    if (vk == VK_ESCAPE && ctrl && shell_hook && W(shell_hook)) {
        tasklist_key();
        return;
    }
    u8 ch = us_char(d, fl);
    if (!(d & 0x80))
        ch = kbd_char(rs, ch, fl);
    char_of[rs | (ext ? 0x80 : 0)] = ch;
    key_down(d, vk, alt, ctrl, lp);
    if (vk != VK_CAPITAL && vk != VK_NUMLOCK && vk != VK_SCROLL && vk != VK_PAUSE) {
        rep_dik = d;
        rep_at = GetTickCount() + key_delay_ms();
    }
}

/* the held key repeats as the keyboard's own repeat would (the kernel
 * passes on changes only): SPI_GETKEYBOARDDELAY, then SPI_GETKEYBOARDSPEED */
static void kin_repeat(void)
{
    if (!rep_dik || !held[rep_dik].vk || (int)(GetTickCount() - rep_at) < 0)
        return;
    rep_at = GetTickCount() + key_repeat_ms();
    u8 fl = kin_flags();
    key_down(rep_dik, held[rep_dik].vk, (fl & 8) != 0, (fl & 4) != 0, held[rep_dik].lp);
}

/* The BIOS of the desktop's VM still reads every key into its buffer;
 * nobody takes them from there now, so it is emptied (head = tail) */
static void bios_kbd_flush(void)
{
    u32 a = 0x41A;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movw 2(%0), %%ax\n\tmovw %%ax, (%0)" :: "r"(a) : "eax", "memory");
}

EXPORT BOOL WINAPI TranslateMessage(const MSG *m)
{
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN)
        return FALSE;
    u8 scan = (u8)(m->lParam >> 16);
    u8 ch = char_of[(scan & 0x7F) | (m->lParam & (1 << 24) ? 0x80 : 0)];
    /* a key of keybd_event or of a program, without its place */
    if (!scan && ((m->wParam >= 'A' && m->wParam <= 'Z') || (m->wParam >= '0' && m->wParam <= '9') ||
                  m->wParam == VK_SPACE || m->wParam == VK_RETURN || m->wParam == VK_TAB || m->wParam == VK_BACK || m->wParam == VK_ESCAPE))
        ch = (u8)(m->wParam >= 'A' && !(GetKeyState(VK_SHIFT) & 0x8000) ? m->wParam + 32 : m->wParam);
    if (m->message == WM_SYSKEYDOWN && !ch && m->wParam >= 'A' && m->wParam <= 'Z')
        ch = kbd_char(scan, (u8)(m->wParam + 32), 0);     /* Alt+letter in the active layout */
    if (!ch)
        return FALSE;
    post_first(m->hwnd, m->message == WM_SYSKEYDOWN ? WM_SYSCHAR : WM_CHAR, ch, m->lParam);
    return TRUE;
}

/* the keys as the messages read so far say (with the kernel's queue;
 * from the BIOS's flags without it) */
/* The mouse buttons as GetKeyState tells them: a program's own
 * SetKeyboardState counts until the real ones change. */
static int btn_set, btn_real;
static int btn_now(void) { return mouse_btn == btn_real ? btn_set : mouse_btn; }

EXPORT SHORT WINAPI GetKeyState(int vk)
{
    u8 f = bios_flags();
    if (kin_keys > 0) {
        if (vk == VK_LSHIFT || vk == VK_RSHIFT) vk = VK_SHIFT;
        if (vk == VK_LCONTROL || vk == VK_RCONTROL) vk = VK_CONTROL;
        if (vk == VK_LMENU || vk == VK_RMENU) vk = VK_MENU;
        f &= 0x70;
        f |= keystate[VK_SHIFT] & 0x80 ? 3 : 0;
        f |= keystate[VK_CONTROL] & 0x80 ? 4 : 0;
        f |= keystate[VK_MENU] & 0x80 ? 8 : 0;
    }
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return (f & 3) ? (SHORT)0xFF80 : 0;
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return (f & 4) ? (SHORT)0xFF80 : 0;
    case VK_MENU: case VK_LMENU: case VK_RMENU: return (f & 8) ? (SHORT)0xFF80 : 0;
    case VK_CAPITAL: return (f & 0x40) ? 1 : 0;
    case VK_NUMLOCK: return (f & 0x20) ? 1 : 0;
    case VK_SCROLL: return (f & 0x10) ? 1 : 0;
    case VK_LBUTTON: return (btn_now() & 1) ? (SHORT)0xFF80 : 0;
    case VK_RBUTTON: return (btn_now() & 2) ? (SHORT)0xFF80 : 0;
    case VK_MBUTTON: return (btn_now() & 4) ? (SHORT)0xFF80 : 0;
    }
    if (vk < 0 || vk > 255)
        return 0;
    return (SHORT)((keystate[vk] & 0x80 ? 0xFF80 : 0) | (keystate[vk] & 1));
}
/* The key now, whether or not the program reads its messages (games that
 * only poll): from the kernel's events, looked at here; the low bit says
 * it went down since the last look, as in Windows 98 */
EXPORT SHORT WINAPI GetAsyncKeyState(int vk)
{
    input_poll();
    if (kin_keys <= 0 || vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk < 0 || vk > 255)
        return (GetKeyState(vk) & 0x80) ? (SHORT)0x8000 : 0;
    u8 s = async_ks[vk];
    async_ks[vk] &= (u8)~1;
    return (SHORT)((s & 0x80 ? 0x8000 : 0) | (s & 1));
}
EXPORT BOOL WINAPI GetKeyboardState(BYTE *k)
{
    for (int i = 0; i < 256; i++)
        k[i] = (BYTE)(GetKeyState(i) & 0x81);
    return TRUE;
}
EXPORT BOOL WINAPI SetKeyboardState(BYTE *k)
{
    memcpy(keystate, k, 256);
    btn_real = mouse_btn;
    btn_set = (k[VK_LBUTTON] & 0x80 ? 1 : 0) | (k[VK_RBUTTON] & 0x80 ? 2 : 0) | (k[VK_MBUTTON] & 0x80 ? 4 : 0);
    return TRUE;
}
EXPORT int WINAPI GetKeyboardType(int t) { return t == 0 ? 4 : t == 2 ? 12 : 0; }
EXPORT UINT WINAPI MapVirtualKeyA(UINT code, UINT type)
{
    if (type == 0 || type == 3) {               /* vk -> scan */
        for (UINT s = 1; s < sizeof scan_vk; s++)
            if (scan_vk[s] == code)
                return s;
        return 0;
    }
    if (type == 1)                              /* scan -> vk */
        return code < sizeof scan_vk ? scan_vk[code] : 0;
    if (type == 2)                              /* vk -> character */
        return (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z') || code == ' ' ? code : 0;
    return 0;
}
EXPORT SHORT WINAPI VkKeyScanA(CHAR c)
{
    if (c >= 'a' && c <= 'z') return (SHORT)(c - 32);
    if (c >= 'A' && c <= 'Z') return (SHORT)(0x100 | c);
    if (c >= '0' && c <= '9') return c;
    if (c == ' ') return VK_SPACE;
    if (c == '\r') return VK_RETURN;
    if (c == 27) return VK_ESCAPE;
    if (c == 8) return VK_BACK;
    if (c == 9) return VK_TAB;
    int k = kbd_scan_of((u8)c);         /* the Russian layout */
    if (k >= 0 && (k & 0xFF) < (int)sizeof scan_vk)
        return (SHORT)((k & 0x100) | scan_vk[k & 0xFF]);
    return -1;
}
EXPORT int WINAPI ToAscii(UINT vk, UINT scan, const BYTE *ks, LPWORD out, UINT f)
{
    u8 ch = scan < 256 ? char_of[scan & 0xFF] : 0;
    if (!ch && vk >= 'A' && vk <= 'Z')
        ch = (u8)(ks && (ks[VK_SHIFT] & 0x80) ? vk : vk + 32);
    if (!ch && ((vk >= '0' && vk <= '9') || vk == ' '))
        ch = (u8)vk;
    if (!ch)
        return 0;
    *out = ch;
    return 1;
}
EXPORT int WINAPI GetKeyNameTextA(LONG lp, LPSTR s, int n)
{
    UINT vk = MapVirtualKeyA((lp >> 16) & 0xFF, 1);
    char b[8];
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) { b[0] = (char)vk; b[1] = 0; }
    else snprintf_(b, sizeof b, "#%u", vk);
    strncpy_(s, b, (unsigned)n);
    return (int)strlen(s);
}
EXPORT void WINAPI keybd_event(BYTE vk, BYTE scan, DWORD f, ULONG_PTR x)
{
    static int alt, ctrl;               /* down by this call */
    if (input_blocker)
        return;
    struct wnd *t = key_target();
    int up = (f & KEYEVENTF_KEYUP) != 0;
    if (vk == VK_MENU)
        alt = !up;
    else if (vk == VK_CONTROL)
        ctrl = !up;
    int sys = key_sys(vk, !up, alt, ctrl);
    if (vk)
        async_set(vk, !up);
    alt_watch(vk, !up, nheld || ctrl);
    post_key(t, sys ? (up ? WM_SYSKEYUP : WM_SYSKEYDOWN) : up ? WM_KEYUP : WM_KEYDOWN, vk,
             1 | (LPARAM)scan << 16 | (alt ? 1 << 29 : 0) | (up ? 0xC0000000 : 0));
}

/* ----------------------------------------------------------------- mouse */

static void mouse_init(void)
{
    if (mouse_inited)
        return;
    mouse_inited = 1;
    wnd_init();
    struct rm r = { 0 };
    r.eax = 0;
    bios(0x33, &r);
    mouse_ok = (r.eax & 0xFFFF) == 0xFFFF;
    mouse_x = scr_w / 2;
    mouse_y = scr_h / 2;
    if (!mouse_ok) {
        /* no DOS driver: the kernel's, from its next event on */
        u32 on = 1, b = 0, c = 0;
        if (vendor(W98RW_INPUT_PS2_MOUSE, &on, NULL, NULL, 0) == 0 &&
            vendor(W98RW_INPUT_VERSION, &b, &c, NULL, 0) == 0) {
            mouse_ok = mouse_kernel = 1;
            mouse_seq = c;
        }
        return;
    }
    memset(&r, 0, sizeof r); r.eax = 7; r.ecx = 0; r.edx = (u32)(scr_w - 1); bios(0x33, &r);
    memset(&r, 0, sizeof r); r.eax = 8; r.ecx = 0; r.edx = (u32)(scr_h - 1); bios(0x33, &r);
    memset(&r, 0, sizeof r); r.eax = 4; r.ecx = (u32)mouse_x; r.edx = (u32)mouse_y; bios(0x33, &r);
}

/* after a DOS program ran: it may have reset the driver's ranges */
void mouse_restore(void)
{
    if (!mouse_inited || !mouse_ok || mouse_kernel)
        return;
    struct rm r = { 0 };
    r.eax = 7; r.ecx = 0; r.edx = (u32)(scr_w - 1); bios(0x33, &r);
    memset(&r, 0, sizeof r); r.eax = 8; r.ecx = 0; r.edx = (u32)(scr_h - 1); bios(0x33, &r);
    memset(&r, 0, sizeof r); r.eax = 4; r.ecx = (u32)mouse_x; r.edx = (u32)mouse_y; bios(0x33, &r);
}

static int mouse_read(int *x, int *y)
{
    struct rm r = { 0 };
    r.eax = 3;
    bios(0x33, &r);
    *x = (int)(short)r.ecx;
    *y = (int)(short)r.edx;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
    if (*x >= scr_w) *x = scr_w - 1;
    if (*y >= scr_h) *y = scr_h - 1;
    return (int)(r.ebx & 7);
}

static RECT clip_cur;
static int clip_on;
static struct { HWND h; UINT msg; DWORD t; int x, y; } last_click, click_before;


static int mk_flags(int b)
{
    u8 f = bios_flags();
    return (b & 1 ? MK_LBUTTON : 0) | (b & 2 ? MK_RBUTTON : 0) | (b & 4 ? MK_MBUTTON : 0) |
           (f & 3 ? MK_SHIFT : 0) | (f & 4 ? MK_CONTROL : 0);
}

/* one mouse event: a move, or a button going down (0, 2, 4) or up (1, 3, 5) */
static void mouse_event_at(int x, int y, int ev, int buttons)
{
    if (ev < 0)
        pointer_place(x, y);
    int hit = HTCLIENT;
    struct wnd *t = capture_w && W(capture_w->h) ? capture_w : window_hit(x, y, 1, &hit);
    if (!t)
        return;
    if (hit == HTTRANSPARENT)
        hit = HTNOWHERE;
    static const UINT downs[3] = { WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN };
    static const UINT ups[3] = { WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP };
    int b = ev / 2, up = ev & 1;
    UINT m = ev < 0 ? WM_MOUSEMOVE : up ? ups[b] : downs[b];
    if (hit == HTERROR) {
        /* A disabled top-level window (its child, too) hears only of the
         * cursor. A click there brings its modal dialog to the front. */
        HWND h = t->h;
        if (ev < 0)
            track_mouse(t, hit);
        SendMessageA(h, WM_SETCURSOR, (WPARAM)h, MAKELPARAM(HTERROR, m));
        if (ev >= 0 && !up) {
            struct wnd *p = W(GetLastActivePopup(h));
            if (p && p->h != h && p != active_w && ISVIS(p) && !(p->style & WS_DISABLED)) {
                fg_input_pid = p->pid;
                fg_input_ms = GetTickCount();
                activate(p, ACT_CLICK | ACT_USER);
            }
        }
        return;
    }
    if (ev < 0) {
        track_mouse(t, hit);
        if (capture_w) {
            /* no WM_SETCURSOR while a window has the mouse: Age of Empires
             * gives it to a hidden static control as a match loads, whose
             * class's arrow then stayed over the game's own pointer */
            if (track_cursor)
                SetCursor(track_cursor);    /* moving or sizing: its pointer stays */
        } else
            SendMessageA(t->h, WM_SETCURSOR, (WPARAM)t->h, MAKELPARAM(hit, WM_MOUSEMOVE));
        if (hit == HTCLIENT)
            post(t->h, WM_MOUSEMOVE, (WPARAM)mk_flags(buttons), MAKELPARAM(x - t->cr.left, y - t->cr.top));
        else
            post(t->h, WM_NCMOUSEMOVE, (WPARAM)hit, MAKELPARAM(x, y));
        return;
    }
    UINT said = m;                      /* for WM_SETCURSOR: the button's message, also at a double click */
    HWND th = t->h;
    if (!up) {
        alt_alone = 0;
        struct wnd *top = t;
        while (ISCHILD(top))
            top = top->parent;
        fg_input_pid = top->pid;
        fg_input_ms = GetTickCount();
        if (top != desktop && top != active_w && !capture_w) {
            LRESULT a = SendMessageA(t->h, WM_MOUSEACTIVATE, (WPARAM)top->h, MAKELPARAM(hit, m));
            if (a == MA_ACTIVATE || a == MA_ACTIVATEANDEAT)
                activate(top, ACT_CLICK | ACT_USER);
            if (a == MA_ACTIVATEANDEAT || a == MA_NOACTIVATEANDEAT)
                return;
        }
        DWORD now = GetTickCount();
        click_before = last_click;
        if (last_click.h == t->h && last_click.msg == m && now - last_click.t <= GetDoubleClickTime() &&
            iabs(last_click.x - x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
            iabs(last_click.y - y) <= GetSystemMetrics(SM_CYDOUBLECLK) &&
            (hit != HTCLIENT || (t->cls->wc.style & CS_DBLCLKS))) {
            m += WM_LBUTTONDBLCLK - WM_LBUTTONDOWN;
            last_click.h = NULL;
        } else {
            last_click.h = t->h; last_click.msg = m; last_click.t = now; last_click.x = x; last_click.y = y;
        }
    }
    if (!capture_w) {
        SendMessageA(th, WM_SETCURSOR, (WPARAM)th, MAKELPARAM(hit, said));
        if (!(t = W(th)))
            return;
    }
    if (hit == HTCLIENT)
        post(t->h, m, (WPARAM)mk_flags(buttons), MAKELPARAM(x - t->cr.left, y - t->cr.top));
    else
        post(t->h, m - WM_LBUTTONDOWN + WM_NCLBUTTONDOWN, (WPARAM)hit, MAKELPARAM(x, y));
}

/* A button message a loop with the capture took, for the window that is
 * under p now that the capture is gone; it stays ahead of what came since.
 * It is one press, not a second one that makes a double click. */
void mouse_again(const MSG *m, POINT p)
{
    int ev;
    switch (m->message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK: ev = 0; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONDBLCLK: ev = 2; break;
    default: ev = 4;
    }
    int had = qlen;
    last_click = click_before;
    mouse_event_at(p.x, p.y, ev, 1 << ev / 2);
    if (qlen != had + 1)
        return;
    int last = (qhead + qlen - 1) % QLEN;
    MSG c = q[last];
    DWORD pid = qpid[last], tid = qtid[last];
    for (int i = qlen - 1; i > 0; i--)
        q_copy(i, i - 1);
    q[qhead] = c;
    qpid[qhead] = pid;
    qtid[qhead] = tid;
    qkey[qhead] = 0;
}

/* DirectInput (DINPUT.DLL) takes the keyboard (0) or the mouse (1) for one
 * process. While the mouse is taken the cursor is hidden and no mouse
 * messages are made; given back, the cursor is where it was. */
static DWORD excl_pid[2];

/* USER32 shares one display count. Keep each process's contribution
 * so unbalanced ShowCursor calls cannot outlive their caller. */
static struct cursor_user {
    struct cursor_user *next;
    DWORD pid;
    int balance;
} *cursor_users;
static LONG raw_x, raw_y;

static void show_cursor(void);

EXPORT BOOL WINAPI W98RW_InputExclusive(int dev, BOOL on)
{
    DWORD pid = GetCurrentProcessId();
    if (dev < 0 || dev > 1)
        return FALSE;
    if (on) {
        if (excl_pid[dev] && excl_pid[dev] != pid)
            return FALSE;
        excl_pid[dev] = pid;
    } else if (excl_pid[dev] == pid) {
        excl_pid[dev] = 0;
        if (dev == 1)
            mouse_restore();        /* the DOS driver's position back to ours */
    }
    if (dev == 1)
        show_cursor();
    return TRUE;
}

PROCESS_END void input_process_end(DWORD pid)
{
    for (struct cursor_user **p = &cursor_users; *p; p = &(*p)->next) {
        struct cursor_user *u = *p;
        if (u->pid == pid) {
            *p = u->next;
            cursor_count -= u->balance;
            mem_free(u);
            show_cursor();
            break;
        }
    }
    for (int i = 0; i < 2; i++)
        if (excl_pid[i] == pid) {
            excl_pid[i] = 0;
            if (i == 1) {
                mouse_restore();
                show_cursor();
            }
        }
}

/* The DOS mouse driver's movement for DirectInput: running sums of its
 * motion counters (INT 33h AX=0Bh, mickeys) and the buttons. FALSE
 * without a DOS mouse driver (DINPUT then has the kernel's). */
EXPORT BOOL WINAPI W98RW_MouseRaw(LONG *sum, DWORD *buttons)
{
    mouse_init();
    if (!mouse_ok || mouse_kernel)
        return FALSE;               /* DINPUT reads the kernel's queue itself */
    struct rm r = { 0 };
    r.eax = 0x0B;
    bios(0x33, &r);
    raw_x += (short)r.ecx;
    raw_y += (short)r.edx;
    memset(&r, 0, sizeof r);
    r.eax = 3;
    bios(0x33, &r);
    sum[0] = raw_x;
    sum[1] = raw_y;
    sum[2] = 0;
    *buttons = r.ebx & 7;
    return TRUE;
}

/* Into ClipCursor's rectangle, or the screen without one: the right and
 * bottom edges win when it is empty, as on Windows 98 SE */
static void pointer_keep_in(int *x, int *y)
{
    RECT r = { 0, 0, scr_w, scr_h };
    if (clip_on)
        r = clip_cur;
    *x = imin(imax(*x, r.left), r.right - 1);
    *y = imin(imax(*y, r.top), r.bottom - 1);
}

static void mouse_moved(int x, int y, int b)
{
    pointer_keep_in(&x, &y);
    if (x != mouse_x || y != mouse_y) {
        mouse_x = x; mouse_y = y;
        mouse_event_at(x, y, -1, b);
    }
}

static void mouse_buttons(int b)
{
    for (int i = 0; i < 3; i++)
        if ((b ^ mouse_btn) & (1 << i))
            mouse_event_at(mouse_x, mouse_y, i * 2 + !(b & (1 << i)), b);
    mouse_btn = b;
}

/* Two thresholds and an acceleration level. The reference SE desktop
 * starts with all three zero. Absolute coordinates bypass this step. */
static void mouse_relative(int *x, int *y, int dx, int dy)
{
    unsigned scale = 1;
    if (mouse_params[2]) {              /* any level but 0 and 2 works as 1 */
        unsigned ax = dx < 0 ? 0u - dx : (unsigned)dx;
        unsigned ay = dy < 0 ? 0u - dy : (unsigned)dy;
        unsigned d = ax > ay ? ax : ay;
        if (d > (unsigned)mouse_params[0]) {
            scale = 2;
            if (mouse_params[2] == 2 && d > (unsigned)mouse_params[1])
                scale = 4;
        }
    }
    /* The speed: that many 32nds of the way (10: all of it), as measured on
     * Windows 98 SE. What is left over counts with the next move. */
    static const u8 speeds[20] = { 1, 2, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112 };
    static int restx, resty, last = 10;
    int sp = mouse_speed();
    if (sp != last)
        restx = resty = 0;
    last = sp;
    restx += dx * (int)scale * speeds[sp - 1];
    resty += dy * (int)scale * speeds[sp - 1];
    *x += restx / 32;
    *y += resty / 32;
    restx %= 32;
    resty %= 32;
}

/* the buttons as the programs see them */
static int buttons_seen(int b) { return mouse_swapped() ? (b & ~3) | (b & 1) << 1 | (b >> 1 & 1) : b; }

struct kmev { u32 seq, ms; u8 type, code; short dx, dy, dz; };

/* the kernel's events since the last look, in order: moves, buttons and
 * the wheel (WM_MOUSEWHEEL to the window with the focus) */
static void kin_key(u8 d, int down);
static void bios_kbd_flush(void);

/* the kernel's events since the last look: the mouse's (mouse_kernel)
 * and, with kin_keys, the keys' */
static void mouse_poll_kernel(void)
{
    struct kmev e[32];
    for (int round = 0; round < 8; round++) {
        u32 from = mouse_seq, n = 32, lost = 0;
        if (vendor(W98RW_INPUT_READ, &from, &n, &lost, (u32)e))
            return;
        mouse_seq = from;
        int x = mouse_x, y = mouse_y, moved = 0, keys = 0;
        for (u32 i = 0; i < n; i++) {
            if (e[i].type == 1 || e[i].type == 2) {
                /* A key pressed on the desktop (Alt+Enter in particular)
                 * can come up after DOS takes the screen. Finish that
                 * press, but leave keys first pressed in DOS to the VM. */
                if (kin_keys > 0 && ((!dos_screen && !input_blocker) || (e[i].type == 2 && KDOWN(e[i].code)))) {
                    if (moved) {        /* in order with the mouse */
                        mouse_moved(x, y, mouse_btn);
                        x = mouse_x; y = mouse_y; moved = 0;
                    }
                    kin_key(e[i].code, e[i].type == 1);
                    keys = 1;
                }
                continue;
            }
            if (e[i].type != 3 || !mouse_kernel)
                continue;
            if (dos_screen || excl_pid[1] || input_blocker) {
                mouse_btn = buttons_seen(e[i].code & 7);
                continue;           /* not ours now */
            }
            mouse_relative(&x, &y, e[i].dx, e[i].dy);
            moved = 1;
            int b = buttons_seen(e[i].code & 7);
            if (b != mouse_btn) {
                mouse_moved(x, y, mouse_btn);
                x = mouse_x; y = mouse_y; moved = 0;
                mouse_buttons(b);
            }
            if (e[i].dz) {
                mouse_moved(x, y, mouse_btn);
                x = mouse_x; y = mouse_y; moved = 0;
                struct wnd *t = key_target();
                if (t)
                    post(t->h, WM_MOUSEWHEEL, MAKEWPARAM(mk_flags(mouse_btn), (WORD)(short)e[i].dz),
                         MAKELPARAM(mouse_x, mouse_y));
            }
        }
        if (moved)
            mouse_moved(x, y, mouse_btn);
        if (keys)
            bios_kbd_flush();
        if (n < 32)
            return;
    }
}

static void mouse_poll(void)
{
    mouse_init();
    if (kin_keys > 0 || mouse_kernel) {
        /* one look at the kernel's queue for both; none while nothing
         * came (the hint page's number), so an empty PeekMessage costs
         * no trip to the kernel */
        if (!kin_next || *kin_next != mouse_seq)
            mouse_poll_kernel();
        if (mouse_kernel)
            return;
    }
    if (!mouse_ok)
        return;
    if (excl_pid[1] || dos_screen || input_blocker)
        return;
    int x, y, b = buttons_seen(mouse_read(&x, &y));
    mouse_moved(x, y, b);
    mouse_buttons(b);
}

/* A window was shown, hidden, moved, sized or went, or a process ended: the
 * next thread that looks for messages makes a move where the pointer is, so
 * the window now under it sets its shape (WM_SETCURSOR), as Windows does.
 * Else the hourglass of a program that ended stays until the mouse moves
 * (InstallShield's setup), and the arrow stays over a game's full-screen
 * window that takes it away in WM_SETCURSOR (Tomb Raider II). */
static volatile int pointer_stale;
PROCESS_END void pointer_recheck(void) { pointer_stale = 1; }

void input_poll(void)
{
    mouse_init();
    kin_init();
    if (pointer_stale && desktop && mouse_ok && !excl_pid[1] && !dos_screen) {
        /* by the thread of the window there: another one would wait for it
         * in WM_NCHITTEST and WM_SETCURSOR (a film's thread while the
         * program sleeps) */
        struct wnd *t = capture_w && W(capture_w->h) ? capture_w : window_at(mouse_x, mouse_y);
        if (!t || !t->tid || t->tid == MET()) {
            pointer_stale = 0;
            mouse_event_at(mouse_x, mouse_y, -1, mouse_btn);
        } else if (pointer_stale == 1) {
            pointer_stale = 2;
            wake(t->tid);
        }
    }
    if (kin_keys > 0) {
        mouse_poll();               /* the keys come with the mouse's events */
        if (!dos_screen)
            kin_repeat();
        return;
    }
    kbd_poll_bios();
    mouse_poll();
}

static void show_cursor(void)
{
    if (desktop)
        gdi_cursor(mouse_x, mouse_y, mouse_ok && cursor_count >= 0 && !excl_pid[1] && !dos_screen);
}

EXPORT BOOL WINAPI GetCursorPos(POINT *p) { mouse_init(); p->x = mouse_x; p->y = mouse_y; return TRUE; }
EXPORT BOOL WINAPI SetCursorPos(int x, int y)
{
    mouse_init();
    pointer_keep_in(&x, &y);
    int moved = x != mouse_x || y != mouse_y;
    mouse_x = x; mouse_y = y;
    if (moved && desktop)
        mouse_event_at(x, y, -1, mouse_btn);    /* a move as any other: WM_SETCURSOR, WM_MOUSEMOVE */
    if (mouse_ok && !mouse_kernel) {
        struct rm r = { 0 };
        r.eax = 4; r.ecx = (u32)x; r.edx = (u32)y;
        bios(0x33, &r);
    }
    show_cursor();
    return TRUE;
}
EXPORT BOOL WINAPI GetCursorInfo(PCURSORINFO ci)
{
    if (!ci)
        return FALSE;
    mouse_init();
    ci->flags = cursor_count >= 0 ? CURSOR_SHOWING : 0;
    ci->hCursor = GetCursor();
    ci->ptScreenPos.x = mouse_x;
    ci->ptScreenPos.y = mouse_y;
    return TRUE;
}
EXPORT int WINAPI ShowCursor(BOOL on)
{
    DWORD pid = ME();
    struct cursor_user *u = cursor_users;
    while (u && u->pid != pid)
        u = u->next;
    if (!u) {
        u = mem_alloc(sizeof *u);
        if (!u)
            return cursor_count;
        u->pid = pid;
        u->balance = 0;
        u->next = cursor_users;
        cursor_users = u;
    }
    int delta = on ? 1 : -1;
    u->balance += delta;
    cursor_count += delta;
    show_cursor();
    if (cursor_count == (on ? 0 : -1))
        ev(on ? EVENT_OBJECT_SHOW : EVENT_OBJECT_HIDE, NULL, OBJID_CURSOR, 0);
    return cursor_count;
}
EXPORT BOOL WINAPI ClipCursor(const RECT *r)
{
    clip_on = r != NULL;
    if (r) clip_cur = *r;
    return SetCursorPos(mouse_x, mouse_y);  /* into the rectangle at once */
}
EXPORT BOOL WINAPI GetClipCursor(RECT *r)
{
    if (clip_on) *r = clip_cur;
    else rc_set(r, 0, 0, scr_w, scr_h);
    return TRUE;
}
EXPORT void WINAPI mouse_event(DWORD f, DWORD dx, DWORD dy, DWORD data, ULONG_PTR x)
{
    if (input_blocker)
        return;
    mouse_init();
    pointer_extra = x;
    if (f & MOUSEEVENTF_MOVE) {
        if (f & MOUSEEVENTF_ABSOLUTE) { mouse_x = (int)(dx * (DWORD)scr_w / 65536); mouse_y = (int)(dy * (DWORD)scr_h / 65536); }
        else mouse_relative(&mouse_x, &mouse_y, (int)dx, (int)dy);
        pointer_keep_in(&mouse_x, &mouse_y);
        mouse_event_at(mouse_x, mouse_y, -1, mouse_btn);
    }
    if (f & MOUSEEVENTF_LEFTDOWN) { mouse_btn |= 1; mouse_event_at(mouse_x, mouse_y, 0, mouse_btn); }
    if (f & MOUSEEVENTF_LEFTUP) { mouse_btn &= ~1; mouse_event_at(mouse_x, mouse_y, 1, mouse_btn); }
    if (f & MOUSEEVENTF_RIGHTDOWN) { mouse_btn |= 2; mouse_event_at(mouse_x, mouse_y, 2, mouse_btn); }
    if (f & MOUSEEVENTF_RIGHTUP) { mouse_btn &= ~2; mouse_event_at(mouse_x, mouse_y, 3, mouse_btn); }
    pointer_extra = 0;
}

/* ------------------------------------------------------ the message loop */

/* the display shared with DOS VMs (KERNEL32's W98RW_DisplayEvents) */
static void display_poll(void)
{
    static int looked;
    static DWORD (WINAPI *events)(LPDWORD, LPDWORD);
    static BOOL (WINAPI *full)(DWORD, BOOL);
    static DWORD (WINAPI *screen)(DWORD, LPVOID, DWORD);
    static void (WINAPI *away)(void), (WINAPI *poll)(void);
    if (!looked) {
        poll = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiPoll");
        away = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiScreenAway");
        looked = 1;
        HMODULE k = GetModuleHandleA("KERNEL32.DLL");
        events = (void *)GetProcAddress(k, "W98RW_DisplayEvents");
        full = (void *)GetProcAddress(k, "W98RW_DosVmFullScreen");
        screen = (void *)GetProcAddress(k, "W98RW_DosVmScreen");
    }
    if (poll)                           /* an installed display driver has shown that it runs */
        poll();
    if (!events)
        return;
    DWORD vm = 0, focus = 0, e = events(&vm, &focus);
    if ((e & 2) && full) {              /* a VM wants the whole screen */
        gdi_cursor(mouse_x, mouse_y, 0);
        if (away)                       /* GDI's accelerator keeps off the VM's picture */
            away();
        struct rm r = { 0 };
        BYTE h[16];
        r.eax = 0x0003;
        /* a VM in a graphics mode in its window (kernel/vvga.c): that mode,
         * without clearing; the kernel brings its picture and registers */
        if (screen && screen(vm, h, sizeof h) >= 16 && (h[3] & 0x20))
            r.eax = (h[0] & 0x7F) | 0x80;
        bios(0x10, &r);
        if (full(vm, TRUE))
            dos_screen = 1;
    }
    if (e & 8) {                        /* a VM went full screen: the mouse is its */
        if (away)
            away();
        dos_screen = 1;
    }
    if (e & 1) {                        /* the screen is ours again */
        dos_screen = 0;
        W98RW_UserScreenRestored();
    }
}

/* other processes run here (our KERNEL32's W98RW_Yield), or the CPU rests */
static void yield_how(int quiet)
{
    static void (WINAPI *ky)(void), (WINAPI *kq)(void);
    static int looked;
    show_cursor();
    if (!looked) {
        HMODULE k = GetModuleHandleA("KERNEL32.DLL");
        ky = (void *)GetProcAddress(k, "W98RW_Yield");
        kq = (void *)GetProcAddress(k, "W98RW_YieldQuiet");
        looked = 1;
    }
    if (quiet && kq)
        kq();
    else if (ky)
        ky();
    else
        __asm__ volatile("int $0x2f" :: "a"(0x1680) : "memory", "cc");
    display_poll();
    if (!quiet)
        take_sent();
}
static void yield(void) { yield_how(0); }

/* nothing to do: wait until something happens for this thread, its
 * next timer (use_timers), an animated pointer's next step or, to be
 * safe, a second. Another thread wakes
 * it for a message, an interrupt for input, and the kernel for the DOS
 * display's events (a VM wants the screen, gave it back, ended) and for
 * USB mice, which have no interrupt of their own. Woken by another thread
 * (a message for us), the DOS display needs no look. A shorter guard made
 * the idle desktop wake ten times a second for nothing. */
static void wait_for(int use_timers)
{
    link_wait();
    if (!k32_waitmsg) {
        yield();
        return;
    }
    show_cursor();
    DWORD ms = cursor_tick(), me = MET(), now = 0;    /* an animated pointer's next step */
    if (ms > 1000)
        ms = 1000;
    for (int i = 0; use_timers && i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].tid == me) {
            if (!now)
                now = GetTickCount() | 1;
            int left = (int)(timers[i].due - now);
            if (left < (int)ms)
                ms = left > 0 ? (DWORD)left : 0;
        }
    if (ms && !k32_waitmsg(ms))
        take_sent();
    else {
        display_poll();
        take_sent();
    }
}

static int matches(const MSG *m, HWND h, UINT lo, UINT hi)
{
    if (h == (HWND)-1) {
        if (m->hwnd) return 0;
    } else if (h && m->hwnd != h && !IsChild(h, m->hwnd))
        return 0;
    if ((lo || hi) && (m->message < lo || m->message > hi))
        return 0;
    return 1;
}

static void note_keys(const MSG *m)
{
    last_time = m->time;
    last_pos = m->pt;
    if (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) {
        if (!(keystate[m->wParam & 255] & 0x80))
            keystate[m->wParam & 255] ^= 1;
        keystate[m->wParam & 255] |= 0x80;
    } else if (m->message == WM_KEYUP || m->message == WM_SYSKEYUP)
        keystate[m->wParam & 255] &= ~0x80;
}

/* A window is gone: what was posted to it must not reach the next one with
 * the same handle. */
#define NO_HWND ((HWND)0xFFFFFFFEu)
void queue_window_gone(HWND h)
{
    for (int i = 0; i < qlen; i++) {
        MSG *m = &q[(qhead + i) % QLEN];
        if (m->hwnd != h)
            continue;
        if (IS_DDE_MSG(m->message))
            dde_msg_dropped(m);
        m->hwnd = NO_HWND;                          /* peek drops it */
        m->message = WM_NULL;
    }
}

/* What a look with this filter leaves new, as on Windows 98 SE: input it
 * does not ask for, and a mouse move it does not take out of the queue.
 * MsgWaitForMultipleObjects returns for these again. */
static UINT qs_kept(UINT lo, UINT hi, int remove)
{
    UINT keep = remove ? 0 : QS_MOUSEMOVE;
    if (!lo && !hi)
        return keep;
    if (lo > WM_KEYLAST || hi < WM_KEYFIRST)
        keep |= QS_KEY;
    int nc = lo <= WM_NCMBUTTONDBLCLK && hi >= WM_NCMOUSEMOVE;
    if ((lo > WM_MOUSELAST || hi < WM_MOUSEFIRST) && !nc)
        keep |= QS_MOUSEMOVE | QS_MOUSEBUTTON;
    return keep;
}

static int peek(MSG *out, HWND h, UINT lo, UINT hi, UINT flags)
{
    if (h == (HWND)1 || h == (HWND)0xFFFF)
        h = (HWND)-1;               /* 16-bit -1 and 1: thread messages, as in Windows */
    wnd_init();
    link_wait();
    if (k32_alive)
        k32_alive();                /* responding (thread_hung) */
    take_sent();
    int remove = flags & PM_REMOVE;
    DWORD me = MET();
    qs_clear(me, 0xFFFF & ~qs_kept(lo, hi, remove));
    if (ev_hooks) {
        qs_of(me, 1);
        ev_deliver();
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < qlen; i++) {
            MSG *m = &q[(qhead + i) % QLEN];
            if (m->hwnd && !W(m->hwnd)) {           /* window gone: drop */
                if (IS_DDE_MSG(m->message))
                    dde_msg_dropped(m);
                if (i == 0) { qhead = (qhead + 1) % QLEN; qlen--; i--; }
                continue;
            }
            if (qtid[(qhead + i) % QLEN] == me && m->message == WM_SHOWASYNC) {
                HWND sw = m->hwnd;
                int cmd = (int)m->wParam;
                m->hwnd = NO_HWND;                  /* dropped above */
                m->message = WM_NULL;
                ShowWindow(sw, cmd);
                i = -1;
                continue;
            }
            if (qtid[(qhead + i) % QLEN] != me || !matches(m, h, lo, hi))
                continue;
            if (IS_DDE_MSG(m->message))
                dde_msg_in(m);                      /* memory from another process becomes ours */
            *out = *m;
            /* a key a WH_KEYBOARD hook eats is gone even for PM_NOREMOVE
             * (HC_NOREMOVE), or GetMessage would wait for a message that
             * PeekMessage said was there (Fallout's hook eats Esc) */
            int eaten = !remove && !hooks_filter(out, 0);
            if (remove || eaten) {
                for (int j = i; j > 0; j--)
                    q_copy(j, j - 1);
                qhead = (qhead + 1) % QLEN;
                qlen--;
                note_keys(out);
                if (eaten || !hooks_filter(out, 1)) {
                    i--;
                    continue;
                }
                /* F1: after the key, whatever the window does with that,
                 * DefWindowProc is asked for help */
                if (out->message == WM_KEYDOWN && out->wParam == VK_F1 && out->hwnd)
                    post_first(out->hwnd, WM_KEYF1, 0, 0);
            }
            return 1;
        }
        if (pass == 0 && !(flags & PM_NOYIELD))
            input_poll();
        else if (pass == 0)
            input_poll();
    }
    int qi = quit_of(me);
    if (qi >= 0 && ((!lo && !hi) || (lo <= WM_QUIT && hi >= WM_QUIT))) {
        memset(out, 0, sizeof *out);
        out->message = WM_QUIT;
        out->wParam = (WPARAM)quits[qi].code;
        if (remove)
            quits[qi].pid = quits[qi].tid = 0;
        return 1;
    }
    if (!lo || (lo <= WM_PAINT && hi >= WM_PAINT)) {
        for (int guard = 0; guard < 64; guard++) {
            struct wnd *w = paint_pending(NULL);
            if (!w)
                break;
            if (w->need_nc && !w->upd.n && !w->upd.internal) {
                nc_paint(w);
                continue;
            }
            if (w == desktop || (h && h != (HWND)-1 && w->h != h && !IsChild(h, w->h))) {
                if (w == desktop) {
                    PAINTSTRUCT ps;
                    BeginPaint(w->h, &ps);
                    EndPaint(w->h, &ps);
                    continue;
                }
                break;
            }
            memset(out, 0, sizeof *out);
            out->hwnd = w->h;
            out->message = WM_PAINT;
            out->time = GetTickCount();
            return 1;
        }
    }
    if (!lo || (lo <= WM_TIMER && hi >= WM_TIMER)) {
        DWORD now = GetTickCount();
        for (int i = 0; i < MAX_TIMERS; i++) {
            struct timer *t = &timers[i];
            if (!t->used || t->tid != me || (int)(now - t->due) < 0)
                continue;
            MSG m;
            memset(&m, 0, sizeof m);
            m.hwnd = t->h; m.message = WM_TIMER; m.wParam = t->id; m.lParam = (LPARAM)t->fn; m.time = now;
            m.pt.x = mouse_x; m.pt.y = mouse_y;
            if (!matches(&m, h, lo, hi))
                continue;
            if (remove) {
                t->due = now + t->ms;
                last_time = now;
                last_pos = m.pt;
            }
            *out = m;
            return 1;
        }
    }
    return 0;
}

/* a filter window that is no window: GetMessage would wait for ever */
static int bad_filter(HWND h)
{
    if (!h || h == (HWND)-1 || h == (HWND)1 || h == (HWND)0xFFFF || W(h))
        return 0;
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return 1;
}

EXPORT BOOL WINAPI PeekMessageA(MSG *m, HWND h, UINT lo, UINT hi, UINT flags)
{
    if (bad_filter(h))
        return FALSE;
    if (!m) {                       /* fails, but PM_REMOVE still takes the message */
        MSG t;
        if (flags & PM_REMOVE)
            peek(&t, h, lo, hi, flags);
        return FALSE;
    }
    cursor_tick();
    if (peek(m, h, lo, hi, flags))
        return TRUE;
    input_idle();
    if (!(flags & PM_NOYIELD))
        yield();
    return FALSE;
}

EXPORT BOOL WINAPI GetMessageA(MSG *m, HWND h, UINT lo, UINT hi)
{
    while (!peek(m, h, lo, hi, PM_REMOVE)) {
        if (bad_filter(h))      /* the window went (or never was) */
            return -1;
        input_idle();
        wait_for(1);
    }
    return m->message != WM_QUIT;
}

EXPORT BOOL WINAPI WaitMessage(void)
{
    MSG m;
    while (!peek(&m, NULL, 0, 0, PM_NOREMOVE)) {
        input_idle();
        wait_for(1);
    }
    return TRUE;
}

/* Returns when one of the objects is signalled or, as in Windows, when
 * input of a kind in mask came since the thread last looked at its
 * queue (MWMO_INPUTAVAILABLE: when there is any) */
static DWORD msgwait(DWORD n, const HANDLE *h, BOOL all, DWORD ms, DWORD mask, DWORD f)
{
    static DWORD (WINAPI *quiet)(DWORD);
    static DWORD (WINAPI *run_apcs)(void);
    static int looked;
    if (!looked) {
        HMODULE k = GetModuleHandleA("KERNEL32.DLL");
        quiet = (void *)GetProcAddress(k, "W98RW_QuietWaits");
        run_apcs = (void *)GetProcAddress(k, "W98RW_RunApcs");
        looked = 1;
    }
    DWORD end = GetTickCount() + ms;
    DWORD me = MET();
    wnd_init();
    for (;;) {
        /* MWMO_ALERTABLE: QueueUserAPC calls and the completion routines
         * of waitable timers run here, and end the wait */
        if ((f & MWMO_ALERTABLE) && run_apcs && run_apcs())
            return WAIT_IO_COMPLETION;
        if (n) {
            DWORD r = WaitForMultipleObjects(n, h, all, 0);
            if (r != WAIT_TIMEOUT)
                return r;
        }
        input_poll();
        UINT now_bits = qs_now(me);
        UINT got = (f & MWMO_INPUTAVAILABLE) ? now_bits : qs_new(me, now_bits);
        if (got & mask)
            return WAIT_OBJECT_0 + n;
        DWORD now = GetTickCount();
        if (!ms || (ms != INFINITE && (int)(now - end) >= 0))
            return WAIT_TIMEOUT;
        /* a real wait (a busy one kept the threads that wait with a time
         * limit from running), in short steps for timers and input; what
         * this process's threads send waits for GetMessage or PeekMessage,
         * as in Windows (QS_SENDMESSAGE wakes us) */
        DWORD step = ms == INFINITE || end - now > 10 ? 10 : end - now;
        DWORD was = quiet ? quiet(1) : 0;
        DWORD r = WAIT_TIMEOUT;
        if (n)
            r = WaitForMultipleObjects(n, h, all, step);
        else if (k32_waitmsg)
            k32_waitmsg(step);
        else
            yield_how(1);
        if (quiet)
            quiet(was);
        if (r != WAIT_TIMEOUT)
            return r;
        show_cursor();
        display_poll();
    }
}

EXPORT DWORD WINAPI MsgWaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms, DWORD mask)
{
    return msgwait(n, h, all, ms, mask, 0);
}
EXPORT DWORD WINAPI MsgWaitForMultipleObjectsEx(DWORD n, const HANDLE *h, DWORD ms, DWORD mask, DWORD f)
{
    return msgwait(n, h, (f & MWMO_WAITALL) != 0, ms, mask, f);
}

/* Processes that have looked for a message and found none: they are
 * through with their start and wait for input (WaitForInputIdle) */
#define MAX_IDLE 16                 /* KERNEL32 runs no more processes */
static DWORD idle_pids[MAX_IDLE];
static DWORD idle_last;             /* the one that went idle last: nothing to note */

/* Start feedback, as in Windows: from W98RW_StartFeedback (the shell, as
 * it starts a program) until that program first looks for input, ends or
 * 5 s pass, the arrow is the "starting" pointer (res.c, SetCursor) */
#define FEEDBACK_MS 5000
static DWORD fb_pid, fb_until;

int start_feedback(void)
{
    DWORD p = fb_pid;
    if (!p)
        return 0;
    int on = (int)(GetTickCount() - fb_until) < 0;
    for (int i = 0; on && i < MAX_IDLE; i++)
        if (idle_pids[i] == p)
            on = 0;
    if (!on)
        fb_pid = 0;
    return on;
}

EXPORT void WINAPI W98RW_StartFeedback(DWORD pid)
{
    if (!pid)
        return;
    for (int i = 0; i < MAX_IDLE; i++)
        if (idle_pids[i] == pid)
            return;                     /* already took input */
    fb_until = GetTickCount() + FEEDBACK_MS;
    fb_pid = pid;
    SetCursor(GetCursor());             /* the arrow becomes the starting pointer now */
}

static void input_idle(void)
{
    DWORD p = ME();
    if (p == idle_last)
        return;
    idle_last = p;
    int free_i = -1;
    for (int i = 0; i < MAX_IDLE; i++) {
        if (idle_pids[i] == p)
            return;
        if (!idle_pids[i] && free_i < 0)
            free_i = i;
    }
    if (free_i >= 0)
        idle_pids[free_i] = p;
    wake(0);                        /* whoever waits for it looks again */
}

EXPORT DWORD WINAPI WaitForInputIdle(HANDLE h, DWORD ms)
{
    static DWORD (WINAPI *pid_of)(HANDLE);
    if (!pid_of)
        pid_of = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_ProcessId");
    DWORD end = GetTickCount() + ms;
    for (;;) {
        DWORD p = pid_of ? pid_of(h) : 0;
        if (!p || p == ME())
            return WAIT_FAILED;
        for (int i = 0; i < MAX_IDLE; i++)
            if (idle_pids[i] == p)
                return 0;
        int left = ms == INFINITE ? 100 : (int)(end - GetTickCount());
        if (left <= 0)
            return WAIT_TIMEOUT;
        link_wait();
        if (k32_waitmsg)
            k32_waitmsg(left < 100 ? (DWORD)left : 100);
        else
            yield();
        take_sent();
    }
}

/* A timer procedure runs under a handler that ends an exception it
 * raises, as in Windows: DispatchMessage returns 0 then. guard_call(fn,
 * n, args) calls the stdcall fn with n arguments; on an exception the
 * handler unwinds the frames inside and resumes at the landing with
 * EAX = 0. Frame on the stack: next, handler, esp, ebp, landing. */
struct guard { struct guard *next; void *handler; u32 esp, ebp, landing; };

EXCEPTION_DISPOSITION __attribute__((used, cdecl)) guard_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *dc)
{
    (void)dc;
    if (rec->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND))
        return ExceptionContinueSearch;
    struct guard *g = frame;
    RtlUnwind(frame, NULL, rec, 0);
    ctx->Esp = g->esp;
    ctx->Ebp = g->ebp;
    ctx->Eip = g->landing;
    ctx->Eax = 0;
    return ExceptionContinueExecution;
}

LRESULT guard_call(void *fn, int n, const u32 *args);
__asm__(".text\n"
        "_guard_call:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "subl $20, %esp\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, (%esp)\n\t"
        "movl $_guard_handler, 4(%esp)\n\t"
        "movl %esp, 8(%esp)\n\t"
        "movl %ebp, 12(%esp)\n\t"
        "movl $1f, 16(%esp)\n\t"
        "movl %esp, %fs:0\n\t"
        "movl 12(%ebp), %ecx\n\t"
        "movl 16(%ebp), %esi\n"
        "2:\n\t"
        "decl %ecx\n\t"
        "js 3f\n\t"
        "pushl (%esi,%ecx,4)\n\t"
        "jmp 2b\n"
        "3:\n\t"
        "call *8(%ebp)\n"
        "1:\n\t"
        "leal -32(%ebp), %esp\n\t"
        "movl (%esp), %ecx\n\t"
        "movl %ecx, %fs:0\n\t"
        "addl $20, %esp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret\n");

/* The program's own DispatchMessage: the kernel notes under the message's
 * key which pages of ours it had to read, and brings them in here the next
 * time if they went meanwhile. Others may run then, so nothing has been
 * looked up yet. A timer's message differs by its number. Keys and the mouse
 * are not kept waiting for that: somebody sits there. */
static void cold_key(u32 key) { __asm__ volatile("movl %0, %%fs:%c1" :: "r"(key), "i"(W98RW_TEB_COLD)); }
static void dispatch_begin(const MSG *m)
{
    u32 key = (((u32)m->hwnd * 31 + m->message) * 31 + (m->message == WM_TIMER ? m->wParam : 0)) * 0x9E3779B1u | 1;
    if ((*cold_bits & W98RW_COLD_BIT(key)) && !(m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST) &&
        !(m->message >= WM_MOUSEFIRST && m->message <= WM_MOUSELAST) && !(m->message >= WM_NCMOUSEMOVE && m->message <= WM_NCMBUTTONDBLCLK))
        k32_cold(key);
    cold_key(key);
}

static LRESULT dispatch(const MSG *m);
EXPORT LRESULT WINAPI DispatchMessageA(const MSG *m)
{
    if (!USER_WAITS())
        return dispatch(m);
    dispatch_begin(m);
    LRESULT r = dispatch(m);
    cold_key(0);
    return r;
}
LRESULT dispatch_w(const MSG *m)        /* DispatchMessageW, for the program */
{
    dispatch_begin(m);
    LRESULT r = dispatch(m);
    cold_key(0);
    return r;
}

static LRESULT dispatch(const MSG *m)
{
    struct wnd *o = m->hwnd ? W(m->hwnd) : NULL;
    if (o && o->tid && o->tid != MET()) {
        /* another thread's window: its messages go through its queue */
        if (xsize(m->message, m->wParam, m->lParam))
            SetLastError(ERROR_MESSAGE_SYNC_ONLY);
        return 0;
    }
    if (m->message == WM_TIMER && m->lParam) {
        u32 a[4] = { (u32)m->hwnd, WM_TIMER, (u32)m->wParam, GetTickCount() };
        guard_call((void *)m->lParam, 4, a);
        return 0;
    }
    struct wnd *w = W(m->hwnd);
    if (!w)
        return 0;
    LRESULT r = wsend(w, m->message, m->wParam, m->lParam);
    if (m->message == WM_PAINT && W(m->hwnd) && !w->painting && w->upd.n) {
        /* the program painted without BeginPaint: Windows keeps sending
         * WM_PAINT; we validate to keep the loop from spinning */
        ValidateRect(m->hwnd, NULL);
    }
    return r;
}

EXPORT LONG WINAPI GetMessageTime(void) { return (LONG)last_time; }
EXPORT DWORD WINAPI GetMessagePos(void) { return MAKELONG(last_pos.x, last_pos.y); }
EXPORT LPARAM WINAPI GetMessageExtraInfo(void) { return msg_extra_info(); }
/* what is there for thread me now, as QS_* bits */
static UINT qs_now(DWORD me)
{
    UINT b = 0;
    for (int i = 0; i < qlen; i++)
        if (qtid[(qhead + i) % QLEN] == me && q[(qhead + i) % QLEN].hwnd != (HWND)1)
            b |= qs_kind(q[(qhead + i) % QLEN].message);
    if (quit_of(me) >= 0)
        b |= QS_POSTMESSAGE | QS_ALLPOSTMESSAGE;
    if (xwaiting)
        for (int i = 0; i < MAX_XMSG; i++)
            if (xq[i].state == X_WAIT && xq[i].to == me)
                b |= QS_SENDMESSAGE;
    DWORD now = GetTickCount();
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].tid == me && (int)(now - timers[i].due) >= 0)
            b |= QS_TIMER;
    if (paint_pending(NULL))
        b |= QS_PAINT;
    return b;
}

/* the new bits: what was marked, timers that came due and painting that
 * appeared since the last look */
static UINT qs_new(DWORD me, UINT now_bits)
{
    struct qs *e = qs_of(me, 1);
    if (!e)
        return now_bits;
    UINT b = e->changed;
    if (now_bits & QS_TIMER) {
        DWORD now = GetTickCount();
        for (int i = 0; i < MAX_TIMERS; i++)
            if (timers[i].used && timers[i].tid == me && (int)(now - timers[i].due) >= 0 &&
                (int)(timers[i].due - e->cleared) > 0)
                b |= QS_TIMER;
    }
    if ((now_bits & QS_PAINT) && !e->painted)
        b |= QS_PAINT;
    return b;
}

static void qs_clear(DWORD me, UINT f)
{
    struct qs *e = qs_of(me, 0);
    if (!e)
        return;
    e->changed &= (WORD)~f;
    /* with no timer the time of the look does not matter: one set later
     * comes due after it anyway */
    if ((f & QS_TIMER) && (e->ntimers || timers_untracked))
        e->cleared = GetTickCount();
}

EXPORT DWORD WINAPI GetQueueStatus(UINT f)
{
    input_poll();
    DWORD me = MET();
    f &= QS_ALLINPUT | QS_ALLPOSTMESSAGE;
    UINT now_bits = qs_now(me);
    UINT new_bits = qs_new(me, now_bits);
    qs_clear(me, f);
    /* painting is new until GetQueueStatus has seen it (a program that
     * never asks finds it new, as MsgWaitForMultipleObjects did) */
    struct qs *e = qs_of(me, 0);
    if (e && (f & QS_PAINT))
        e->painted = (now_bits & QS_PAINT) != 0;
    return MAKELONG(new_bits & f & ~QS_ALLPOSTMESSAGE, now_bits & f & ~QS_ALLPOSTMESSAGE);
}
EXPORT BOOL WINAPI GetInputState(void)
{
    input_poll();
    return (qs_now(MET()) & (QS_KEY | QS_MOUSEBUTTON)) != 0;
}

/* -------------------------------------------- window messages by name */

#define MAX_REGMSG 64
static char regmsg[MAX_REGMSG][48];

EXPORT UINT WINAPI RegisterWindowMessageA(LPCSTR name)
{
    if (!name || !*name)
        return 0;
    for (int i = 0; i < MAX_REGMSG; i++) {
        if (!regmsg[i][0]) {
            strncpy_(regmsg[i], name, sizeof regmsg[i]);
            return 0xC000 + (UINT)i;
        }
        if (!stricmp_(regmsg[i], name))
            return 0xC000 + (UINT)i;
    }
    return 0;
}
EXPORT UINT WINAPI RegisterClipboardFormatA(LPCSTR name) { return RegisterWindowMessageA(name); }

/* the name of a registered message or clipboard format, NULL if none */
const char *regmsg_name(UINT m)
{
    u32 i = m - 0xC000;
    return m >= 0xC000 && i < MAX_REGMSG && regmsg[i][0] ? regmsg[i] : NULL;
}

/* ------------------------------------------------------------- shell hook */

EXPORT BOOL WINAPI RegisterShellHookWindow(HWND h)
{
    shell_hook = h;
    shell_msg = RegisterWindowMessageA("SHELLHOOK");
    return TRUE;
}
EXPORT BOOL WINAPI DeregisterShellHookWindow(HWND h)
{
    if (shell_hook == h)
        shell_hook = NULL;
    return TRUE;
}

void shell_notify(int code, HWND h)
{
    if (!shell_hook || h == shell_hook || !W(shell_hook))
        return;
    /* the taskbar need not interrupt a program at each window that it
     * creates, activates and destroys: most are gone when its turn comes */
    no_hurry = 1;
    post(shell_hook, shell_msg, (WPARAM)code, (LPARAM)h);
    no_hurry = 0;
}

/* --------------------------------------------------- moving and sizing */

void process_paints(void)
{
    for (int guard = 0; guard < 256; guard++) {
        struct wnd *w = paint_pending(NULL);
        if (!w)
            return;
        if (w->need_nc && !w->upd.n && !w->upd.internal) {
            nc_paint(w);
            continue;
        }
        SendMessageA(w->h, WM_PAINT, 0, 0);
        if (W(w->h) == w && w->upd.n)
            ValidateRect(w->h, NULL);
    }
}

/* the buttons down now (size_move: let go while nobody looked) */
int mouse_buttons_down(void) { return mouse_btn; }

/* a process (tid 0: W98RW_UserProcessEnd) or a thread (W98RW_UserThreadEnd)
 * ended: its messages, timers and waits go */
#define ENDED(p, t) (tid ? (t) == tid : (p) == pid)
PROCESS_END void msg_end(DWORD pid, DWORD tid)
{
    hooks_thread_end(pid, tid);
    ev_end(pid, tid);
    rare_end(pid, tid);
    if (!tid)
        colours_end(pid);
    if (tid) {
        struct qs *e = qs_of(tid, 0);
        if (e)
            e->tid = 0;
    }
    if (!tid) {
        for (int i = 0; i < MAX_IDLE; i++)
            if (idle_pids[i] == pid)
                idle_pids[i] = 0;
        if (idle_last == pid)
            idle_last = 0;
        if (fb_pid == pid)
            fb_pid = 0;                 /* ended before it took input */
    }
    for (int i = 0; i < qlen; i++)
        if (ENDED(qpid[(qhead + i) % QLEN], qtid[(qhead + i) % QLEN]))
            q[(qhead + i) % QLEN].hwnd = (HWND)1, qpid[(qhead + i) % QLEN] = qtid[(qhead + i) % QLEN] = 0;
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && ENDED(timers[i].pid, timers[i].tid))
            timer_free(&timers[i]);
    for (int i = 0; i < MAX_QUITS; i++)
        if (ENDED(quits[i].pid, quits[i].tid))
            quits[i].pid = quits[i].tid = 0;
    for (int i = 0; i < MAX_XMSG; i++) {
        if ((xq[i].state == X_WAIT || xq[i].state == X_TAKEN) && ENDED(xq[i].to_p, xq[i].to)) {
            if (xq[i].state == X_WAIT)
                xwaiting--;
            xq[i].r = 0, xq[i].state = X_DONE;
            if (xq[i].cb && !ENDED(xq[i].from_p, xq[i].from)) {
                xq[i].state = X_CALLBACK;   /* the callback still gets its 0 */
                xcallbacks++;
                wake(xq[i].from);
            } else if (xq[i].orphan) {      /* its sender gave up on it: nobody waits */
                xgive_up(&xq[i]);
            }
        }
        if (xq[i].state != X_FREE && ENDED(xq[i].from_p, xq[i].from)) {
            if (xq[i].state != X_CALLBACK)
                xq[i].cb = NULL;    /* nobody to call back */
            if (xq[i].state == X_TAKEN)
                xq[i].orphan = 1;   /* the receiver frees it and the copy */
            else
                xgive_up(&xq[i]);
        }
    }
}

/* DirectDraw set a display mode of w x h at bpp bits, or gave the display
 * back to GDI (w 0; W98RW_UserScreenRestored follows), or
 * ChangeDisplaySettings set another desktop mode: the screen size for
 * metrics, the desktop window and the mouse, and WM_DISPLAYCHANGE for the
 * top-level windows, as Windows does on a mode change */
int scr_bpp;
EXPORT void WINAPI W98RW_UserDisplayChange(int w, int h, int bpp) { display_change(w, h, bpp, 1, w > 0); }
/* the same with every window's WM_DISPLAYCHANGE posted: for DDRAW giving
 * the screen back while its process ends (DLL_PROCESS_DETACH), when the
 * program's window procedures may be gone with their DLLs */
EXPORT void WINAPI W98RW_UserDisplayChangePosted(int w, int h, int bpp) { display_change(w, h, bpp, 0, 0); }
/* centre: a program's own mode (SetDisplayMode, CDS_FULLSCREEN) puts the
 * pointer in the middle, be it only another depth; the desktop's mode
 * leaves it where it is. Either ends ClipCursor's rectangle. */
void display_change(int w, int h, int bpp, int send, int centre)
{
    wnd_init();
    if (!scr_bpp) {
        HDC dc = GetDC(NULL);
        scr_bpp = GetDeviceCaps(dc, BITSPIXEL);
        ReleaseDC(NULL, dc);
    }
    if (w <= 0 || h <= 0) {
        gdi_screen_size(&w, &h);
        HDC dc = GetDC(NULL);
        bpp = GetDeviceCaps(dc, BITSPIXEL);
        ReleaseDC(NULL, dc);
    }
    if (w == scr_w && h == scr_h && bpp == scr_bpp)
        return;
    scr_w = w; scr_h = h; scr_bpp = bpp;
    saves_drop();
    rc_set(&desktop->wr, 0, 0, w, h);
    desktop->cr = desktop->wr;
    clip_on = 0;
    if (centre) {
        mouse_x = w / 2;
        mouse_y = h / 2;
        pointer_recheck();
    }
    pointer_keep_in(&mouse_x, &mouse_y);
    mouse_restore();
    /* The calling thread's own windows get it sent, before the mode change
     * returns, as from Windows 98's ChangeDisplaySettings: DirectDraw
     * wrappers (Age of Wonders' DCPACK) raise a flag around their own
     * SetDisplayMode and take a WM_DISPLAYCHANGE that comes without the
     * flag for someone else's change, and leave full screen. The other
     * threads' windows get it posted (no cross-process round trip). */
    HWND own[64];
    int n = 0;
    for (struct wnd *c = desktop->child; c; c = c->next)
        if (send && c->tid == MET() && n < 64)
            own[n++] = c->h;
        else
            post(c->h, WM_DISPLAYCHANGE, (WPARAM)bpp, MAKELPARAM(w, h));
    for (int i = 0; i < n; i++)
        if (W(own[i]))
            SendMessageA(own[i], WM_DISPLAYCHANGE, (WPARAM)bpp, MAKELPARAM(w, h));
}
