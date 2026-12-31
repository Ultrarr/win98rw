/* USER32.DLL for win98rw: the message queue, timers and the message loop.
 * Sending messages is in send.c, the keyboard in keys.c, the mouse in mouse.c.
 *
 * One queue for all processes (each has one thread), each message marked
 * with the process it is for: the owner of its window. GetMessage looks,
 * in this order, at messages sent from other processes, posted messages,
 * new input, WM_QUIT, the process's windows that need painting and its
 * timers that are due; with nothing to do it lets the other processes run
 * (KERNEL32's W98RW_Yield), which gives the time slice back (INT 2Fh
 * AX=1680h) once all of them wait, so idle programs cost no CPU.
 *
 * Not responding: a thread that has not looked for messages for HUNG_MS
 * and does not wait in KERNEL32 (W98RW_ThreadHung) is hung. USER32's own
 * messages to its windows give up at once (wsend), SendMessageTimeout
 * keeps its time and SMTO_ABORTIFHUNG, and one thread may hold at most
 * QCAP of the queue's QLEN posted messages, so a hung program cannot fill
 * the queue for everyone. Ctrl+Alt+Del opens Close Program (taskman.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "msgint.h"
#include "ddepriv.h"
#include "../../common/vendor/process.h"

#define QLEN 512
#define QCAP (QLEN / 2)             /* posted messages one thread may have waiting */
static struct qmsg {
    MSG m;
    DWORD pid, tid;                 /* the process and thread it is for */
    unsigned key : 1;               /* hardware key */
    signed hit : 7;                 /* hit test for a mouse message */
    unsigned mouse : 24;            /* serial for a mouse message, zero for posted messages */
} q[QLEN];
static int qhead;
int qlen;
#define Q(i) (&q[(qhead + (i)) % QLEN])     /* the i-th waiting message */
#define MAX_QUITS 16
static struct { DWORD pid, tid; int code; } quits[MAX_QUITS];   /* PostQuitMessage */
static DWORD last_time;
static POINT last_pos;
int dos_screen;                       /* a DOS VM has the whole screen: no painting (all is repainted when it ends) */
HWND shell_hook;
static UINT shell_msg;

struct system_calls sys;
static const u32 no_word;
const volatile u32 *user_owed = &no_word;           /* the others are due (take_turn) */
static const volatile u32 *cold_bits = &no_word;    /* dispatch_begin */

void link_system(void)
{
    static const char names[] =
        "Wake\0" "Signal\0" "WaitMessage\0" "SendWait\0" "Reply\0" "Yield\0" "QuietWaits\0" "RunApcs\0"
        "TakeTurn\0" "TurnAddr\0" "ColdAhead\0" "ColdAddr\0" "ThreadAlive\0" "ThreadHung\0" "StartUse\0"
        "ProcessId\0" "RealModeInt\0" "InputSeqAddr\0" "DisplayEvents\0" "DosVmFullScreen\0" "DosVmScreen\0"
        "SetFront\0"
        "GdiPoll\0" "GdiScreenAway\0";
    if (sys.wake)
        return;                     /* another process has loaded it */
    u32 at = 0;
    for (const char *n = names; *n; n += strlen(n) + 1, at += sizeof(void *)) {
        char b[32];
        snprintf_(b, sizeof b, "W98RW_%s", n);
        void *f = sys_proc(at < offsetof(__typeof__(sys), gdi_poll) ? "KERNEL32.DLL" : "GDI32.DLL", b);
        memcpy((char *)&sys + at, &f, sizeof f);
    }
    const volatile u32 *a = sys.turn_addr();
    if (a)
        user_owed = a;
    if ((a = sys.cold_addr()) != NULL)
        cold_bits = a;
}

/* takes flag (STARTF_*) of what this process was started with, once */
BOOL k32_start_use(DWORD flag, DWORD v[2])
{
    return sys.startuse(flag, v);
}

/* The last act of a call that the program itself made (USER_WAITS): if
 * the timer found the thread's quantum over during the call, the others
 * run now. The timer switches no threads in USER32, so without this a
 * program that makes one short call after another (it fills a list) held
 * every other one up until it was done. It is the same as a switch at the
 * program's next instruction: USER32 has nothing left to do here. */
void take_turn(void)
{
    if (*user_owed)
        sys.turn();
}

/* tid's thread is not responding (see the top) */
int thread_hung(DWORD tid)
{
    return tid && tid != MET() && sys.hung(tid, HUNG_MS);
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
    if (tid != MET())
        sys.wake(tid);
}
/* the same when a message came for it: it runs once the call is over
 * (USER_TURN), as on Windows 98, not when this thread's quantum ends */
void wake_now(DWORD tid)
{
    if (tid != MET())
        sys.signal(tid);
}

/* GetQueueStatus' "new since the last look" bits, per thread: set when
 * something comes for the thread, cleared by GetMessage/PeekMessage and,
 * for the kinds asked about, by GetQueueStatus. A timer is new when it
 * came due after the last look; painting is new until GetQueueStatus
 * has reported it. */
static struct qs {
    DWORD tid, cleared;
    WORD changed, painted;
    int hookdepth, ntimers;
    ULONGLONG attached;             /* one bit per directly attached queue */
} qs[MAX_QS];
_Static_assert(MAX_QS <= 64, "input queue mask");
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

/* GetFocus can see a directly attached thread's focus on SE. This
 * does not change keyboard routing, activation or capture. */
static ULONGLONG queue_bit(const struct qs *e) { return 1ULL << (e - qs); }

int focus_attached(DWORD tid)
{
    struct qs *self = qs_of(MET(), 0);
    if (!self || !self->attached)
        return 0;
    struct qs *owner = qs_of(tid, 0);
    return owner && (self->attached & queue_bit(owner));
}

EXPORT BOOL WINAPI AttachThreadInput(DWORD from, DWORD to, BOOL attach)
{
    if (!from || !to || from == to)
        return FALSE;
    struct qs *a = qs_of(from, from == MET());
    struct qs *b = qs_of(to, to == MET());
    if (!a || !b)
        return FALSE;
    if (attach) {
        a->attached |= queue_bit(b);
        b->attached |= queue_bit(a);
    } else {
        a->attached &= ~queue_bit(b);
        b->attached &= ~queue_bit(a);
    }
    return TRUE;
}

static void input_idle(void);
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
static UINT qs_kind(const struct qmsg *x)
{
    UINT m = x->m.message;
    /* SE counts a key press or release as input. A posted key message,
     * a translated character and WM_HOTKEY are posted messages. */
    if (x->key)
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
static int enqueue(HWND h, DWORD pid, DWORD tid, UINT m, WPARAM wp, LPARAM lp, int key)
{
    if (qlen == QLEN)
        return 0;
    if (qlen >= QCAP) {             /* only then can one thread have QCAP */
        int n = 0;
        for (int i = 0; i < qlen; i++)
            n += Q(i)->tid == tid;
        if (n >= QCAP)
            return 0;
    }
    if (no_hurry)
        wake(tid);
    else
        wake_now(tid);
    struct qmsg *x = Q(qlen++);
    x->m = (MSG){ h, m, wp, lp, GetTickCount(), { mouse_x, mouse_y } };
    x->pid = pid;
    x->tid = tid;
    x->key = key;
    x->mouse = 0;
    x->hit = 0;
    qs_mark(tid, qs_kind(x));
    return 1;
}

int post_to(HWND h, DWORD pid, DWORD tid, UINT m, WPARAM wp, LPARAM lp)
{
    return enqueue(h, pid, tid, m, wp, lp, 0);
}

void last_to(int at)
{
    struct qmsg c = *Q(qlen - 1);
    for (int i = qlen - 1; i > at; i--)
        *Q(i) = *Q(i - 1);
    *Q(at) = c;
}

static int queue_window(HWND h, struct wnd *w, UINT m, WPARAM wp, LPARAM lp, int key)
{
    if (w && w->tid)
        return enqueue(h, w->pid, w->tid, m, wp, lp, key);
    return enqueue(h, ME(), MET(), m, wp, lp, key);  /* the desktop's (or a thread message): ours */
}

int post(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return queue_window(h, h ? W(h) : NULL, m, wp, lp, 0);
}

/* A hook can read the very same mouse message again. Identify it even
 * when another thread changes the queue while the hook is running. */
void post_mouse(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, int hit)
{
    static unsigned serial;
    struct qmsg *x = qlen ? Q(qlen - 1) : NULL;
    if ((m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE) && x && x->mouse &&
        x->m.message == m && x->m.hwnd == w->h && x->m.wParam == wp && x->hit == hit) {
        /* Consecutive moves over the same target coalesce, including
         * after a non-removing peek. Keep posted messages distinct. */
        x->m = (MSG){ w->h, m, wp, lp, GetTickCount(), { mouse_x, mouse_y } };
        qs_mark(x->tid, QS_MOUSEMOVE);
        wake_now(x->tid);
    } else {
        if (!queue_window(w->h, w, m, wp, lp, 0))
            return;
        x = Q(qlen - 1);
    }
    serial = serial == 0xffffff ? 1 : serial + 1;
    x->mouse = serial;
    x->hit = hit;
}

void post_key(struct wnd *t, UINT m, int vk, LPARAM lp)
{
    queue_window(t ? t->h : NULL, t, m, (WPARAM)vk, lp, 1);
}

/* a message that is read before the keys already pressed, as posted ones
 * are: a key's character, the command of a menu */
int post_first(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (!post(h, m, wp, lp))
        return 0;
    last_before_keys();
    return 1;
}

/* the message posted last, before the keys its thread has not read */
void last_before_keys(void)
{
    int last = qlen - 1, at = 0;
    DWORD tid = Q(last)->tid;
    while (at < last && !(Q(at)->key && Q(at)->tid == tid))
        at++;
    last_to(at);
}

/* has the thread keys to read? */
int key_waiting(void)
{
    DWORD me = MET();
    for (int i = 0; i < qlen; i++)
        if (Q(i)->tid == me && Q(i)->key)
            return 1;
    return 0;
}

EXPORT_TURN BOOL WINAPI PostMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    /* SE accepts WM_DEVICECHANGE through SendMessage, but refuses
     * posting it for both the configuration and device notifications. */
    if (m == WM_DEVICECHANGE || m == WM_NOTIFY)
        return FALSE;
    if (is_bcast(h)) {
        wnd_init();
        for (struct wnd *c = bcast_private(m) ? NULL : desktop->child; c; c = c->next)
            post(c->h, m, wp, lp);
        return TRUE;
    }
    struct wnd *w = h ? W(h) : NULL;
    if (h && !w)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    /* a DDE message's memory is the sender's: a copy goes to another process (dde.c) */
    if (w && IS_DDE_MSG(m) && w->tid && w->pid != ME())
        return dde_post_remote(w, m, wp, lp);
    return post_first(h, m, wp, lp) || fail(ERROR_NOT_ENOUGH_QUOTA);
}
EXPORT_TURN BOOL WINAPI PostThreadMessageA(DWORD t, UINT m, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    if (m == WM_NOTIFY)
        return FALSE;
    return post_to(NULL, t == MET() ? ME() : 0, t, m, wp, lp) || fail(ERROR_NOT_ENOUGH_QUOTA);
}

static int quit_of(DWORD tid)
{
    for (int i = 0; i < MAX_QUITS; i++)
        if (quits[i].tid == tid)
            return i;
    return -1;
}
static void thread_quit(DWORD pid, DWORD tid, int code)
{
    int k = quit_of(tid);
    if (k < 0)
        k = quit_of(0);             /* a free one */
    if (k >= 0) {
        quits[k].pid = pid;
        quits[k].tid = tid;
        quits[k].code = code;
    }
}

EXPORT void WINAPI PostQuitMessage(int code) { thread_quit(ME(), MET(), code); }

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

static struct timer *timer_of(HWND h, UINT_PTR id)     /* this process's */
{
    for (struct timer *t = timers; t < timers + MAX_TIMERS; t++)
        if (t->used && t->h == h && t->id == id && t->pid == ME())
            return t;
    return NULL;
}
static int timer_due(const struct timer *t, DWORD me, DWORD now)
{
    return t->used && t->tid == me && (int)(now - t->due) >= 0;
}

EXPORT UINT_PTR WINAPI SetTimer(HWND h, UINT_PTR id, UINT ms, TIMERPROC fn)
{
    if (h && !W(h))
        return 0;
    if (ms < 10) ms = 10;
    /* SE replaces an existing thread timer when given its returned ID.
     * Unrecognised IDs still request a fresh system-assigned one. */
    struct timer *t = timer_of(h, id);
    if (!h && t && t->tid != MET())
        t = NULL;
    int fresh = !t;
    if (t)
        timer_counted(t, -1);       /* set again: counted below */
    for (int i = 0; !t && i < MAX_TIMERS; i++)
        if (!timers[i].used)
            t = &timers[i];
    if (!t)
        return 0;
    if (!h && fresh)
        id = next_tid++;
    struct wnd *tw = h ? W(h) : NULL;
    *t = (struct timer){ h, id, ms, GetTickCount() + ms, fn, 1, ME(), tw && tw->tid ? tw->tid : MET() };
    timer_counted(t, 1);
    wake(t->tid);                   /* its wait may end earlier now */
    return h ? (id ? id : 1) : id;
}

EXPORT BOOL WINAPI KillTimer(HWND h, UINT_PTR id)
{
    struct timer *t = timer_of(h, id);
    if (t)
        timer_free(t);
    return t != NULL;
}

PROCESS_END void kill_timers(HWND h)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].h == h)
            timer_free(&timers[i]);
}

/* ------------------------------------------------------ the message loop */

/* the display shared with DOS VMs (KERNEL32's W98RW_DisplayEvents) */
void display_poll(void)
{
    sys.gdi_poll();                     /* an installed display driver has shown that it runs */
    DWORD vm = 0, focus = 0, e = sys.display_events(&vm, &focus);
    if (e & 2) {                        /* a VM wants the whole screen */
        gdi_cursor(mouse_x, mouse_y, 0);
        sys.gdi_away();                 /* GDI's accelerator keeps off the VM's picture */
        struct rm r = { .eax = 0x0003 };
        BYTE h[16];
        /* a VM in a graphics mode in its window (kernel/vvga.c): that mode,
         * without clearing; the kernel brings its picture and registers */
        if (sys.vm_screen(vm, h, sizeof h) >= 16 && (h[3] & 0x20))
            r.eax = (h[0] & 0x7F) | 0x80;
        bios(0x10, &r);
        if (sys.vm_full(vm, TRUE))
            dos_screen = 1;
    }
    if (e & 8) {                        /* a VM went full screen: the mouse is its */
        sys.gdi_away();
        dos_screen = 1;
    }
    if (e & 1) {                        /* the screen is ours again */
        dos_screen = 0;
        W98RW_UserScreenRestored();
    }
}

void tell_front(DWORD tid) { sys.front(tid); }

/* other processes run here (our KERNEL32's W98RW_Yield), or the CPU rests */
void yield(void)
{
    show_cursor();
    sys.yield();
    display_poll();
    take_sent();
}

/* sys.wait for a thread that then calls input_poll: a key or the mouse
 * wakes one of these at once, the active window's first (dpmi_input in
 * kernel/dpmi/threads.inc) */
static DWORD wait_input(DWORD ms)
{
    DWORD how = kin_keys > 0 || mouse_kernel ? W98RW_WAIT_KEYS : 0;
    if (how && active_w && active_w->tid == MET())
        how |= W98RW_WAIT_FRONT;
    return sys.wait(ms, how, mouse_seq);
}

/* nothing to do: wait until something happens for this thread, its
 * next timer, an animated pointer's next step or, to be
 * safe, a second. Another thread wakes
 * it for a message, an interrupt for input, and the kernel for the DOS
 * display's events (a VM wants the screen, gave it back, ended) and for
 * USB mice, which have no interrupt of their own. Woken by another thread
 * (a message for us), the DOS display needs no look. A shorter guard made
 * the idle desktop wake ten times a second for nothing. */
static void wait_for_message(void)
{
    show_cursor();
    DWORD ms = cursor_tick(), me = MET(), now = 0;    /* an animated pointer's next step */
    if (ms > 1000)
        ms = 1000;
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].tid == me) {
            if (!now)
                now = GetTickCount() | 1;
            int left = (int)(timers[i].due - now);
            if (left < (int)ms)
                ms = left > 0 ? (DWORD)left : 0;
        }
    if (!ms || wait_input(ms))
        display_poll();
    take_sent();
}

static int matches(const MSG *m, HWND h, UINT lo, UINT hi)
{
    if (h == (HWND)-1 ? m->hwnd != NULL : h && m->hwnd != h && !IsChild(h, m->hwnd))
        return 0;
    return (!lo && !hi) || (m->message >= lo && m->message <= hi);
}

/* A window is gone: what was posted to it must not reach the next one with
 * the same handle. */
#define NO_HWND ((HWND)0xFFFFFFFEu)
PROCESS_END void queue_window_gone(HWND h)
{
    track_gone(h, 0, 0);
    int quit = 0;
    for (int i = 0; i < qlen; i++) {
        MSG *m = &Q(i)->m;
        if (m->hwnd != h)
            continue;
        /* The first posted quit becomes the thread's quit. Later
         * ones keep their parameters and position, including the HWND. */
        if (m->message == WM_QUIT) {
            if (quit)
                continue;
            thread_quit(Q(i)->pid, Q(i)->tid, (int)m->wParam);
            quit = 1;
        }
        if (Q(i)->key) {                            /* its thread reads it all the same */
            m->hwnd = NULL;
            continue;
        }
        if (IS_DDE_MSG(m->message))
            dde_msg_dropped(m);
        m->hwnd = NO_HWND;                          /* peek drops it */
        m->message = WM_NULL;
    }
}

/* A key goes to the window of its thread that has the focus when it is
 * read, not when it was pressed: what is typed ahead of a change of the
 * focus reaches the new control, and the release of a key whose window is
 * gone still ends it for GetKeyState. */
static void key_to_focus(MSG *m)
{
    struct wnd *t = key_target();
    if (t && t->tid == MET())
        m->hwnd = t->h;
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

/* The next window to get WM_PAINT; those that lack only their frame get it
 * drawn on the way. NULL: none (or drawing goes on and on). */
static struct wnd *paint_next(void)
{
    for (int guard = 0; guard < 256; guard++) {
        struct wnd *w = paint_pending(NULL);
        if (!w || !w->need_nc || w->upd.n || w->upd.internal)
            return w;
        nc_paint(w);
    }
    return NULL;
}

static int peek(MSG *out, HWND h, UINT lo, UINT hi, UINT flags)
{
    if (h == (HWND)1 || h == (HWND)0xFFFF)
        h = (HWND)-1;               /* 16-bit -1 and 1: thread messages, as in Windows */
    wnd_init();
    sys.alive();                    /* responding (thread_hung) */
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
            struct qmsg *x = Q(i);
            MSG *m = &x->m;
            if (x->key && x->tid == me)
                key_to_focus(m);
            if (m->hwnd && m->message != WM_QUIT && !W(m->hwnd)) {
                if (IS_DDE_MSG(m->message))
                    dde_msg_dropped(m);
                if (i == 0) { qhead = (qhead + 1) % QLEN; qlen--; i--; }
                continue;
            }
            if (x->tid != me)
                continue;
            if (m->message == WM_SHOWASYNC) {
                HWND sw = m->hwnd;
                int cmd = (int)m->wParam;
                m->hwnd = NO_HWND;                  /* dropped above */
                m->message = WM_NULL;
                ShowWindow(sw, cmd);
                i = -1;
                continue;
            }
            if (!matches(m, h, lo, hi))
                continue;
            if (IS_DDE_MSG(m->message))
                dde_msg_in(m);                      /* memory from another process becomes ours */
            *out = *m;
            /* a key a WH_KEYBOARD hook eats is gone even for PM_NOREMOVE
             * (HC_NOREMOVE), or GetMessage would wait for a message that
             * PeekMessage said was there (Fallout's hook eats Esc) */
            unsigned serial = x->mouse;
            int hit = x->hit;
            int eaten = serial && hooks_mouse(out, remove, hit);
            if (serial && (i >= qlen || Q(i)->mouse != serial)) {
                i = -1;                 /* consumed or moved in the hook */
                continue;
            }
            if (!remove && !eaten)
                eaten = !hooks_filter(out, 0);
            if (remove || eaten) {
                for (int j = i; j > 0; j--)
                    *Q(j) = *Q(j - 1);
                qhead = (qhead + 1) % QLEN;
                qlen--;
                last_time = out->time;
                last_pos = out->pt;
                key_read(out);
                if (eaten || !hooks_filter(out, 1)) {
                    if (serial)
                        mouse_skipped(out, hit);
                    else
                        hooks_cbt(HCBT_KEYSKIPPED, out->wParam, out->lParam);
                    i = -1;
                    continue;
                }
                /* F1: after the key, whatever the window does with that,
                 * DefWindowProc is asked for help */
                if (out->message == WM_KEYDOWN && out->wParam == VK_F1 && out->hwnd)
                    post_first(out->hwnd, WM_KEYF1, 0, 0);
            }
            return 1;
        }
        if (pass == 0)
            input_poll();
    }
    int qi = quit_of(me);
    if (qi >= 0 && ((!lo && !hi) || (lo <= WM_QUIT && hi >= WM_QUIT))) {
        *out = (MSG){ .message = WM_QUIT, .wParam = (WPARAM)quits[qi].code };
        if (remove)
            quits[qi].pid = quits[qi].tid = 0;
        return 1;
    }
    if (!lo || (lo <= WM_PAINT && hi >= WM_PAINT)) {
        struct wnd *w;
        for (int guard = 0; (w = paint_next()) == desktop && guard < 64; guard++) {
            PAINTSTRUCT ps;
            BeginPaint(w->h, &ps);
            EndPaint(w->h, &ps);
        }
        if (w && w != desktop && (!h || h == (HWND)-1 || w->h == h || IsChild(h, w->h))) {
            *out = (MSG){ .hwnd = w->h, .message = WM_PAINT, .time = GetTickCount() };
            return 1;
        }
    }
    if (!lo || (lo <= WM_TIMER && hi >= WM_TIMER)) {
        DWORD now = GetTickCount();
        for (int i = 0; i < MAX_TIMERS; i++) {
            struct timer *t = &timers[i];
            if (!timer_due(t, me, now))
                continue;
            MSG m = { t->h, WM_TIMER, t->id, (LPARAM)t->fn, now, { mouse_x, mouse_y } };
            if (!matches(&m, h, lo, hi))
                continue;
            /* Once seen, WM_TIMER has a place in the queue. Later posts
             * follow it, even when the peek was filtered by message. */
            if (remove || enqueue(m.hwnd, t->pid, me, WM_TIMER, m.wParam, m.lParam, 0)) {
                t->due = now + t->ms;
                if (remove) {
                    last_time = now;
                    last_pos = m.pt;
                } else
                    Q(qlen - 1)->m = m;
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
    /* GetMessage and PeekMessage leave the last error alone on SE. */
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
    if (!(flags & PM_NOYIELD)) {
        if (h != HWND_BOTTOM)
            input_idle();
        yield();
    }
    return FALSE;
}

EXPORT BOOL WINAPI GetMessageA(MSG *m, HWND h, UINT lo, UINT hi)
{
    while (!peek(m, h, lo, hi, PM_REMOVE)) {
        if (bad_filter(h))      /* the window went (or never was) */
            return -1;
        input_idle();
        wait_for_message();
    }
    return m->message != WM_QUIT;
}

EXPORT BOOL WINAPI WaitMessage(void)
{
    MSG m;
    while (!peek(&m, NULL, 0, 0, PM_NOREMOVE)) {
        input_idle();
        wait_for_message();
    }
    return TRUE;
}

/* Returns when one of the objects is signalled or, as in Windows, when
 * input of a kind in mask came since the thread last looked at its
 * queue (MWMO_INPUTAVAILABLE: when there is any) */
static DWORD msgwait(DWORD n, const HANDLE *h, BOOL all, DWORD ms, DWORD mask, DWORD f)
{
    DWORD end = GetTickCount() + ms;
    DWORD me = MET();
    wnd_init();
    for (;;) {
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
        /* SE leaves a queued APC for the next alertable wait when
         * a posted message already satisfies this one. */
        if ((f & MWMO_ALERTABLE) && sys.run_apcs())
            return WAIT_IO_COMPLETION;
        DWORD now = GetTickCount();
        if (!ms || (ms != INFINITE && (int)(now - end) >= 0))
            return WAIT_TIMEOUT;
        /* a real wait (a busy one kept the threads that wait with a time
         * limit from running), in short steps for timers and input; what
         * this process's threads send waits for GetMessage or PeekMessage,
         * as in Windows (QS_SENDMESSAGE wakes us) */
        DWORD step = ms == INFINITE || end - now > 10 ? 10 : end - now;
        DWORD was = sys.quiet(1);
        DWORD r = WAIT_TIMEOUT;
        if (n)
            r = WaitForMultipleObjects(n, h, all, step);
        else
            wait_input(step);
        sys.quiet(was);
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
static struct {
    DWORD pid;
    int seen;                       /* startup feedback has ended */
    int waiting, ready;             /* WaitForInputIdle requested, then satisfied */
} idle[MAX_IDLE];
static DWORD idle_last;             /* the one that went idle last: nothing to note */

/* Start feedback, as in Windows: from W98RW_StartFeedback (the shell, as
 * it starts a program) until that program first looks for input, ends or
 * 5 s pass, the arrow is the "starting" pointer (res.c, SetCursor) */
#define FEEDBACK_MS 5000
static DWORD fb_pid, fb_until;

/* index of pid, or -1 if neither side has asked about input */
static int idle_find(DWORD pid)
{
    for (int i = 0; i < MAX_IDLE; i++)
        if (idle[i].pid == pid)
            return i;
    return -1;
}

static int idle_slot(DWORD pid)
{
    int i = idle_find(pid);
    if (i < 0) {
        i = idle_find(0);
        if (i >= 0)
            idle[i].pid = pid;
    }
    return i;
}

static int took_input(DWORD pid)
{
    int i = idle_find(pid);
    return i >= 0 && idle[i].seen;
}

int start_feedback(void)
{
    if (fb_pid && ((int)(GetTickCount() - fb_until) >= 0 || took_input(fb_pid)))
        fb_pid = 0;
    return fb_pid != 0;
}

EXPORT void WINAPI W98RW_StartFeedback(DWORD pid)
{
    if (!pid || took_input(pid))    /* already took input */
        return;
    fb_until = GetTickCount() + FEEDBACK_MS;
    fb_pid = pid;
    SetCursor(GetCursor());             /* the arrow becomes the starting pointer now */
}

/* SE remembers success, but an empty peek before the first wait
 * only clears startup feedback. A non-yielding peek cannot signal it. */
static void input_idle(void)
{
    DWORD p = ME();
    if (p == idle_last)
        return;
    int i = idle_slot(p);
    if (i < 0)
        return;
    idle_last = p;
    idle[i].seen = 1;
    if (idle[i].waiting && !idle[i].ready) {
        idle[i].ready = 1;
        wake(0);
    }
}

EXPORT DWORD WINAPI WaitForInputIdle(HANDLE h, DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    DWORD p = sys.pid_of(h);
    if (!p || p == ME())
        return WAIT_FAILED;
    int i = idle_slot(p);
    if (i < 0)
        return WAIT_FAILED;
    if (!idle[i].waiting) {
        idle[i].waiting = 1;
        if (idle_last == p)
            idle_last = 0;
    }
    while (idle[i].pid == p && !idle[i].ready) {
        int left = ms == INFINITE ? 100 : (int)(end - GetTickCount());
        if (left <= 0)
            return WAIT_TIMEOUT;
        sys.wait((DWORD)imin(left, 100), 0, 0);
        take_sent();
    }
    return 0;                       /* also when the process exited */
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
        sys.cold(key);
    cold_key(key);
}

static LRESULT dispatch(const MSG *m);
LRESULT dispatch_program(const MSG *m)
{
    dispatch_begin(m);
    LRESULT r = dispatch(m);
    cold_key(0);
    return r;
}
EXPORT LRESULT WINAPI DispatchMessageA(const MSG *m)
{
    return USER_WAITS() ? dispatch_program(m) : dispatch(m);
}

static LRESULT dispatch(const MSG *m)
{
    struct wnd *o = m->hwnd ? W(m->hwnd) : NULL;
    /* SE leaves last error alone even for WM_GETTEXT to another thread. */
    if (o && o->tid && o->tid != MET())
        return 0;
    if (m->message == WM_SYSTIMER && m->wParam == HOVER_TIMER) {
        hover_timer(m->hwnd);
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
    /* Without BeginPaint the frame and background still get their turn,
     * but the client remains invalid until the application validates it. */
    if (m->message == WM_PAINT && W(m->hwnd) == w && !w->painting && w->upd.n && w->need_nc)
        GetUpdateRect(m->hwnd, NULL, TRUE);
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
        if (Q(i)->tid == me)
            b |= qs_kind(Q(i));
    if (quit_of(me) >= 0)
        b |= QS_POSTMESSAGE | QS_ALLPOSTMESSAGE;
    if (sent_waiting(me))
        b |= QS_SENDMESSAGE;
    DWORD now = GetTickCount();
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timer_due(&timers[i], me, now))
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
            if (timer_due(&timers[i], me, now) && (int)(timers[i].due - e->cleared) > 0)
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

#define MAX_REGMSG 1024
#define FIRST_REGMSG 0xC001u
static char *regmsg[MAX_REGMSG];

EXPORT UINT WINAPI RegisterWindowMessageA(LPCSTR name)
{
    if (!name || !*name)
        return 0;
    if (*name == '#') {                 /* a number, as with atoms */
        UINT n = 0;
        const char *p = name + 1;
        while (*p >= '0' && *p <= '9' && n < 0xC000)
            n = n * 10 + (UINT)(*p++ - '0');
        if (p > name + 1 && !*p && n && n < 0xC000)
            return n;
    }
    for (int i = 0; i < MAX_REGMSG; i++) {
        if (!regmsg[i]) {
            const unsigned n = strlen(name) + 1;
            if (!(regmsg[i] = mem_alloc(n)))
                return 0;
            memcpy(regmsg[i], name, n);
            return FIRST_REGMSG + (UINT)i;
        }
        if (!stricmp_(regmsg[i], name))
            return FIRST_REGMSG + (UINT)i;
    }
    return 0;
}
EXPORT UINT WINAPI RegisterClipboardFormatA(LPCSTR name) { return RegisterWindowMessageA(name); }

/* the name of a registered message or clipboard format, NULL if none */
const char *regmsg_name(UINT m)
{
    return m >= FIRST_REGMSG && m - FIRST_REGMSG < MAX_REGMSG ? regmsg[m - FIRST_REGMSG] : NULL;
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

void process_paints(void)
{
    struct wnd *w;
    for (int guard = 0; guard < 256 && (w = paint_next()) != NULL; guard++) {
        SendMessageA(w->h, WM_PAINT, 0, 0);
        if (W(w->h) == w && w->upd.n)
            ValidateRect(w->h, NULL);
    }
}

/* a process (tid 0: W98RW_UserProcessEnd) or a thread (W98RW_UserThreadEnd)
 * ended: its messages, timers and waits go */
PROCESS_END void msg_end(DWORD pid, DWORD tid)
{
    hooks_thread_end(pid, tid);
    track_gone(NULL, pid, tid);
    ev_end(pid, tid);
    rare_end(pid, tid);
    hotkeys_gone(NULL, pid, tid);
    if (tid) {
        struct qs *e = qs_of(tid, 0);
        if (e) {
            if (e->attached)
                for (int i = 0; i < MAX_QS; i++)
                    qs[i].attached &= ~queue_bit(e);
            e->tid = 0;
        }
    } else {
        colours_end(pid);
        int i = idle_find(pid);
        if (i >= 0)
            memset(&idle[i], 0, sizeof idle[i]);
        if (idle_last == pid)
            idle_last = 0;
        if (fb_pid == pid)
            fb_pid = 0;                 /* ended before it took input */
    }
    for (int i = 0; i < qlen; i++) {
        struct qmsg *x = Q(i);
        if (ENDED(x->pid, x->tid)) {
            x->m.hwnd = NO_HWND;            /* peek drops it */
            x->pid = x->tid = 0;
        }
    }
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && ENDED(timers[i].pid, timers[i].tid))
            timer_free(&timers[i]);
    for (int i = 0; i < MAX_QUITS; i++)
        if (ENDED(quits[i].pid, quits[i].tid))
            quits[i].pid = quits[i].tid = 0;
    send_end(pid, tid);
}
