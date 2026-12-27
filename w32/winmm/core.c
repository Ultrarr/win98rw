/* WINMM core: the DLL, the pump, callbacks, multimedia timers
 * (timeGetTime, timeSetEvent ...) and error texts.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../../common/vendor/process.h"

/* KERNEL32's clock: the kernel's (vendor 401h), read from its hint page
 * without a call when the PIT runs at 1 ms (k32_ms) */
u32 now_ms(void)
{
    return GetTickCount();
}

DWORD me(void) { return GetCurrentProcessId(); }

FARPROC user32(const char *fn)
{
    HMODULE m = GetModuleHandleA("USER32.DLL");
    return m ? GetProcAddress(m, fn) : NULL;
}

FARPROC kernel32(const char *fn)
{
    return GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), fn);
}

BOOL post_message(HWND w, UINT m, WPARAM a, LPARAM b)
{
    static BOOL (WINAPI *post)(HWND, UINT, WPARAM, LPARAM);
    if (!post)
        post = (void *)user32("PostMessageA");
    return post && w && post(w, m, a, b);
}

void wide_from(WCHAR *d, const char *s, unsigned n)
{
    unsigned i = 0;
    for (; n && s[i] && i + 1 < n; i++)
        d[i] = (u8)s[i];
    if (n)
        d[i] = 0;
}

void ansi_from(char *d, const WCHAR *s, unsigned n)
{
    unsigned i = 0;
    for (; n && s[i] && i + 1 < n; i++)
        d[i] = s[i] < 256 ? (char)s[i] : '?';
    if (n)
        d[i] = 0;
}

/* --------------------------------------------------------------- pump */

/* Processes inside the pump now (callbacks may wait and let others run). */
static DWORD in_pump[8];
static u32 last_look;                   /* when the pump ran or had nothing to do */
static volatile u32 want;               /* some process has work */

void pump_later(void) { want = 1; }

void pump(void)
{
    DWORD pid = me();
    u32 slot = 8;
    for (u32 i = 0; i < 8; i++) {
        if (in_pump[i] == pid)
            return;
        if (!in_pump[i] && slot == 8)
            slot = i;
    }
    if (slot == 8)
        return;
    in_pump[slot] = pid;
    last_look = now_ms();
    wave_pump();
    wavein_pump();
    sound_pump();
    stream_pump();
    midiin_pump();
    /* timers last: their callbacks see the wave state up to date */
    timer_pump();
    in_pump[slot] = 0;
}

/* ------------------------------------------------ the callback thread */

static u32 timer_next(DWORD pid);
static int timer_fire(DWORD pid);
static u32 timer_top;                   /* one past the highest slot ever allocated */

static int busy(void)
{
    return wave_busy() || wavein_busy() || sound_busy() || streams_busy() || midiin_busy();
}

/* ms until this process's sound needs the pump: 1 or more, at most 1000 */
static u32 sound_next(void)
{
    u32 best = 1000, t;
    if ((t = wave_next()) < best)
        best = t;
    if ((t = wavein_next()) < best)
        best = t;
    if ((t = streams_next()) < best)
        best = t;
    if (midiin_busy() && best > 10)     /* the driver's interrupts say nothing to us */
        best = 10;
    return best;
}

/* CALLBACK_FUNCTION callbacks run on a thread of WINMM's own in the
 * program's process, as on Windows 98, never on whichever thread of the
 * program happened to drive the pump: a callback may suspend the program's
 * main thread while it updates the program's queues (the Miles Sound
 * System does), and must not suspend itself doing so. The pump queues
 * the call and wakes the thread; the thread, at the highest priority,
 * makes the calls in order. A close waits until its own callback has
 * been made, so that the program's data is still there for it. Our own
 * callbacks (MCI, inside this DLL) are called at once.
 *
 * The thread runs the pump as well, from the first sound of the process
 * on: a program may start a sound and then only sleep, or wait in the
 * shadow of one that takes the whole processor. It sleeps until a header
 * will have been played, a quarter of the ring is free or an event of a MIDI
 * stream is due (sound_next). The program's calls and waits pump too
 * when that time has passed before the thread got to it. */
#define CBQ_PROCS 32
#define CBQ_LEN 128
typedef void (CALLBACK *mmcb_t)(HANDLE, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR);
static struct cbq {
    DWORD pid, tid;
    volatile u32 head, tail;            /* head: next to call, tail: next free */
    /* fin: the number (tail after it was queued) of the last entry of this
     * slot whose callback has returned */
    struct cbe { mmcb_t cb; HANDLE h; UINT msg; DWORD_PTR inst, p1, p2; UINT timer; volatile u32 fin; } *q; /* stays with the slot */
    u32 at;                             /* when the pump is due (now_ms) */
    u32 until;                          /* asleep: when the thread wakes */
    volatile u8 asleep, pumping;
} cbqs[CBQ_PROCS];
static u32 cbq_top;                     /* one past the highest slot ever used */

extern IMAGE_DOS_HEADER __ImageBase;

/* Timers killed lately: a tick of theirs still in the queue is dropped,
 * so that nothing fires after timeKillEvent returns. */
static volatile UINT killed[16];
static volatile u32 killed_n;

static int was_killed(UINT id)
{
    for (u32 i = 0; i < 16; i++)
        if (killed[i] == id)
            return 1;
    return 0;
}

static int ours(DWORD_PTR a)
{
    u32 b = (u32)&__ImageBase;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(b + __ImageBase.e_lfanew);
    return a >= b && a < b + nt->OptionalHeader.SizeOfImage;
}

static void wake(DWORD tid)
{
    static VOID (WINAPI *fn)(DWORD);
    if (!fn)
        fn = (void *)kernel32("W98RW_Wake");
    if (fn)
        fn(tid);
}

/* Makes a program's callback. Some do not keep to the stdcall rules (an
 * old Miles Sound System timer callback of MechWarrior 2 changes EDI and
 * ESI, or leaves its arguments on the stack): the registers and the stack
 * pointer are put back after it, as Windows 98's callers survive them. */
void cb_call(mmcb_t cb, HANDLE h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2);
__asm__(".text\n"
        "_cb_call:\n\t"
        "push %ebp\n\t"
        "push %ebx\n\t"
        "push %esi\n\t"
        "push %edi\n\t"
        "mov %esp, %ebp\n\t"
        "push 40(%ebp)\n\t"
        "push 36(%ebp)\n\t"
        "push 32(%ebp)\n\t"
        "push 28(%ebp)\n\t"
        "push 24(%ebp)\n\t"
        "call *20(%ebp)\n\t"
        "mov %ebp, %esp\n\t"
        "pop %edi\n\t"
        "pop %esi\n\t"
        "pop %ebx\n\t"
        "pop %ebp\n\t"
        "ret\n");

static struct cbq *cbq_of(DWORD pid, int make);

/* This process has something to play or record: its thread wakes in time. */
void pump_soon(void)
{
    struct cbq *c = cbq_of(me(), 1);
    want = 1;
    if (!c)
        return;                         /* the waits of the program pump */
    c->at = now_ms() + sound_next();
    if (c->asleep && (int)(c->until - c->at) > 0)
        wake(c->tid);
}

/* KERNEL32: the program waits. The thread has everything in hand
 * unless it is late, or does not exist. */
static void WINAPI idle_hook(void)
{
    if (!want)
        return;
    struct cbq *c = cbq_of(me(), 0);
    if (c) {
        u32 now = now_ms();
        if (((int)(now - c->at) < 0 && !midiin_busy() && (!timer_top || timer_next(c->pid))) ||
            c->tid == GetCurrentThreadId()) {
            last_look = now;
            return;
        }
    }
    if (busy() || timers_busy())
        pump();
    if (c)
        c->at = now_ms() + sound_next();
}

static void cbq_run(struct cbq *c)
{
    while (c->head != c->tail) {
        u32 i = c->head % CBQ_LEN;
        mmcb_t cb = c->q[i].cb;
        HANDLE h = c->q[i].h;
        UINT msg = c->q[i].msg;
        DWORD_PTR inst = c->q[i].inst, p1 = c->q[i].p1, p2 = c->q[i].p2;
        UINT timer = c->q[i].timer;
        u32 n = ++c->head;              /* taken before the call: a callback
                                         * that calls WINMM runs the rest */
        if (!timer || !was_killed(timer))
            cb_call(cb, h, msg, inst, p1, p2);
        c->q[i].fin = n;
    }
}

/* This thread is also the process's timer thread, as Windows 98 has one:
 * a due timer fires here even while the program's own threads never stop
 * to wait (Need for Speed II's main thread spins on a counter that its
 * 100 Hz one-shot timer chain advances). */
static DWORD WINAPI cb_thread(LPVOID arg)
{
    struct cbq *c = arg;
    static DWORD (WINAPI *wait)(DWORD);
    if (!wait)
        wait = (void *)kernel32("W98RW_WaitWake");
    for (;;) {
        cbq_run(c);
        if ((int)(now_ms() - c->at) >= 0) {
            c->pumping = 1;             /* callbacks wait in the queue until the pump is done */
            if (busy())
                pump();
            c->pumping = 0;
            c->at = now_ms() + sound_next();
        }
        u32 ms = timer_next(c->pid);
        if (!ms) {
            timer_pump();
            ms = 1;                     /* another thread may be firing them */
        }
        int d = (int)(c->at - now_ms());
        if (d < (int)ms)
            ms = d < 1 ? 1 : (u32)d;
        if (c->head == c->tail) {
            c->until = now_ms() + ms;
            c->asleep = 1;
            if (wait)
                wait(ms);
            else
                Sleep(1);
            c->asleep = 0;
        }
    }
    return 0;
}

PROCESS_END static struct cbq *cbq_of(DWORD pid, int make)
{
    struct cbq *free_ = NULL;
    for (u32 i = 0; i < cbq_top; i++) {
        if (cbqs[i].pid == pid)
            return &cbqs[i];
        if (!cbqs[i].pid && !free_)
            free_ = &cbqs[i];
    }
    if (make && !free_ && cbq_top < CBQ_PROCS)
        free_ = &cbqs[cbq_top++];
    if (!make || !free_ || (!free_->q && !(free_->q = mem_alloc(CBQ_LEN * sizeof *free_->q))))
        return NULL;
    free_->head = free_->tail = 0;
    free_->asleep = free_->pumping = 0;
    free_->at = now_ms();
    for (u32 i = 0; i < CBQ_LEN; i++)
        free_->q[i].fin = 0;
    free_->pid = pid;
    DWORD tid = 0;
    HANDLE t = CreateThread(NULL, 0, cb_thread, free_, CREATE_SUSPENDED, &tid);
    if (!t) {
        free_->pid = 0;
        return NULL;
    }
    free_->tid = tid;
    /* the thread is in our code for good: a program that loads WINMM, plays
     * something and frees it must not take the code away */
    LoadLibraryA("WINMM.DLL");
    SetThreadPriority(t, THREAD_PRIORITY_TIME_CRITICAL);
    ResumeThread(t);
    CloseHandle(t);
    return free_;
}

PROCESS_END void cbq_process_end(DWORD pid)
{
    struct cbq *c = cbq_of(pid, 0);
    if (c)
        c->pid = 0;                     /* the thread ends with the process */
}

/* threads inside a call whose callbacks must be made before it returns
 * (waveOutReset ...): the thread id and how deep */
static volatile struct { DWORD tid; int depth; } syncs[8];

void cb_sync(int on)
{
    DWORD t = GetCurrentThreadId();
    for (u32 i = 0; i < 8; i++)
        if (syncs[i].tid == t) {
            syncs[i].depth += on ? 1 : -1;
            if (syncs[i].depth <= 0)
                syncs[i].tid = 0;
            return;
        }
    if (!on)
        return;
    for (u32 i = 0; i < 8; i++)
        if (InterlockedCompareExchange((LONG *)&syncs[i].tid, (LONG)t, 0) == 0) {
            syncs[i].depth = 1;
            return;
        }
}

static int in_sync(void)
{
    DWORD t = GetCurrentThreadId();
    for (u32 i = 0; i < 8; i++)
        if (syncs[i].tid == t)
            return 1;
    return 0;
}

static void call_queued(mmcb_t cb, HANDLE h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2, UINT timer)
{
    struct cbq *c = ours((DWORD_PTR)cb) ? NULL : cbq_of(me(), 1);
    if (!c || (GetCurrentThreadId() == c->tid && (!c->pumping || c->tail - c->head >= CBQ_LEN))) {
        if (c)
            cbq_run(c);                 /* what was queued before goes first */
        cb_call(cb, h, msg, inst, p1, p2);
        return;
    }
    while (c->tail - c->head >= CBQ_LEN) {     /* full: let the thread catch up */
        wake(c->tid);
        Sleep(1);
    }
    u32 i = c->tail % CBQ_LEN;
    c->q[i].cb = cb;
    c->q[i].h = h;
    c->q[i].msg = msg;
    c->q[i].inst = inst;
    c->q[i].p1 = p1;
    c->q[i].p2 = p2;
    c->q[i].timer = timer;
    u32 mine = ++c->tail;
    if (c->tid == GetCurrentThreadId())
        return;                         /* in its pump: right after that */
    wake(c->tid);
    /* opening and closing are done when the call returns, as on Windows:
     * the program sees its OPEN before waveOutOpen returns and nothing
     * after CLOSE; a reset gives the headers back before it returns */
    if (msg == WOM_OPEN || msg == WIM_OPEN || msg == MOM_OPEN || msg == MIM_OPEN ||
        msg == WOM_CLOSE || msg == WIM_CLOSE || msg == MOM_CLOSE || msg == MIM_CLOSE || in_sync())
        while ((int)(mine - c->q[i].fin) > 0 && c->pid == me())
            Sleep(1);
}

void notify(DWORD flags, DWORD_PTR cb, DWORD_PTR inst, HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2)
{
    switch (flags & CALLBACK_TYPEMASK) {
    case CALLBACK_FUNCTION:
        if (cb)
            call_queued((mmcb_t)cb, h, msg, inst, p1, p2, 0);
        break;
    case CALLBACK_WINDOW:
        post_message((HWND)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    case CALLBACK_THREAD: {
        static BOOL (WINAPI *post)(DWORD, UINT, WPARAM, LPARAM);
        if (!post)
            post = (void *)user32("PostThreadMessageA");
        if (post && cb)
            post((DWORD)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    }
    case CALLBACK_EVENT:
        if (cb)
            SetEvent((HANDLE)cb);
        break;
    }
}

EXPORT BOOL WINAPI DriverCallback(DWORD_PTR cb, DWORD flags, HDRVR dev, DWORD msg, DWORD_PTR inst,
                                  DWORD_PTR p1, DWORD_PTR p2)
{
    notify(flags << 16, cb, inst, (HANDLE)dev, msg, p1, p2);
    return TRUE;
}

/* ------------------------------------------------------------- timers */

EXPORT DWORD WINAPI timeGetTime(void)
{
    u32 t = now_ms();
    if (want && t - last_look >= 2)
        idle_hook();
    return t;
}

EXPORT MMRESULT WINAPI timeGetSystemTime(LPMMTIME t, UINT size)
{
    if (!t || size < sizeof *t)
        return MMSYSERR_INVALPARAM;
    t->wType = TIME_MS;
    t->u.ms = timeGetTime();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI timeGetDevCaps(LPTIMECAPS c, UINT size)
{
    if (!c || size < sizeof *c)
        return MMSYSERR_INVALPARAM;
    c->wPeriodMin = 1;
    c->wPeriodMax = 1000000;
    return MMSYSERR_NOERROR;
}

/* The timer resolution. The kernel's clock counts milliseconds, but the
 * scheduler lets a thread whose wait ended in only at a timer tick, and
 * the PIT ticks 18.2 times a second unless someone wants it faster. As on
 * Windows 98, timeBeginPeriod and the multimedia timers (for as long as
 * they exist, at their resolution) make it tick faster: the kernel is
 * told the shortest period any process wants (vendor 31Fh). Periods over
 * 55 ms change nothing. */
#define MAX_PERIODS 32
static struct { DWORD pid; UINT ms; } periods[MAX_PERIODS];
static volatile UINT res_told;
static void res_update(void);

EXPORT MMRESULT WINAPI timeBeginPeriod(UINT p)
{
    if (!p)
        return TIMERR_NOCANDO;
    if (p > 55)
        return TIMERR_NOERROR;
    for (u32 i = 0; i < MAX_PERIODS; i++)
        if (!periods[i].pid) {
            periods[i].ms = p;
            periods[i].pid = me();
            break;
        }
    res_update();
    return TIMERR_NOERROR;
}

EXPORT MMRESULT WINAPI timeEndPeriod(UINT p)
{
    if (!p)
        return TIMERR_NOCANDO;
    DWORD pid = me();
    for (u32 i = 0; i < MAX_PERIODS; i++)
        if (periods[i].pid == pid && periods[i].ms == p) {
            periods[i].pid = 0;
            break;
        }
    res_update();
    return TIMERR_NOERROR;
}

#define MAX_TIMERS 32
static struct mmtimer {
    UINT id;                            /* 0 = free */
    DWORD pid;
    UINT delay, flags, res;
    u32 due;
    LPTIMECALLBACK fn;
    DWORD_PTR user;
} timers[MAX_TIMERS];
static UINT next_id = 1;

/* tells the kernel the shortest period wanted now, when it changed */
PROCESS_END static void res_update(void)
{
    UINT m = 0;
    for (u32 i = 0; i < MAX_PERIODS && m != 1; i++)
        if (periods[i].pid && (!m || periods[i].ms < m))
            m = periods[i].ms;
    for (u32 i = 0; i < timer_top && m != 1; i++)
        if (timers[i].id && timers[i].res && (!m || timers[i].res < m))
            m = timers[i].res;
    if (m != res_told) {
        res_told = m;
        u32 b = m;
        vendor(W98RW_SET_TIMER_PERIOD, &b, NULL, NULL, 0);
    }
}

int timers_busy(void)
{
    DWORD pid = me();
    for (u32 i = 0; i < timer_top; i++)
        if (timers[i].id && timers[i].pid == pid)
            return 1;
    return 0;
}

EXPORT MMRESULT WINAPI timeSetEvent(UINT delay, UINT res, LPTIMECALLBACK fn, DWORD_PTR user, UINT flags)
{
    if (!fn || delay < 1 || delay > 1000000)
        return 0;
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (!timers[i].id) {
            struct mmtimer *t = &timers[i];
            t->pid = me();
            t->delay = delay;
            t->flags = flags;
            t->res = res > 55 ? 0 : res ? res : 1;
            t->fn = fn;
            t->user = user;
            t->due = now_ms() + delay;
            if (!next_id)
                next_id = 1;
            if (i >= timer_top)
                timer_top = i + 1;
            t->id = next_id++;
            res_update();
            pump_later();
            /* the callback thread times it (cb_thread) */
            struct cbq *c = cbq_of(t->pid, 1);
            if (c && c->tid != GetCurrentThreadId())
                wake(c->tid);
            return t->id;
        }
    return 0;
}

EXPORT MMRESULT WINAPI timeKillEvent(UINT id)
{
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (id && timers[i].id == id && timers[i].pid == me()) {
            timers[i].id = 0;
            killed[killed_n++ % 16] = id;
            res_update();
            return TIMERR_NOERROR;
        }
    return MMSYSERR_INVALPARAM;
}

PROCESS_END void timers_process_end(DWORD pid)
{
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].pid == pid)
            timers[i].id = 0;
    for (u32 i = 0; i < MAX_PERIODS; i++)
        if (periods[i].pid == pid)
            periods[i].pid = 0;
    res_update();
    mci_process_end(pid);
    driver_process_end(pid);
    streams_process_end(pid);
    midi_process_end(pid);
    midiin_process_end(pid);
}

/* Milliseconds until the next timer of process pid is due: 0 when one is
 * due now; at most 1000, or 10 while it has one. */
static u32 timer_next(DWORD pid)
{
    u32 best = 1000, now = timer_top ? now_ms() : 0;
    for (u32 i = 0; i < timer_top; i++) {
        struct mmtimer *t = &timers[i];
        if (!t->id || t->pid != pid)
            continue;
        int d = (int)(t->due - now);
        if (d <= 0)
            return 0;
        if (best > 10)
            best = 10;
        if ((u32)d < best)
            best = d;
    }
    return best;
}

/* Due timers of this process. A periodic timer that fell behind fires up
 * to four times to catch up, then skips (our choice). */
static volatile DWORD in_timers[8];   /* processes firing their timers now */

void timer_pump(void)
{
    if (!timer_top)
        return;
    DWORD pid = me();
    u32 slot = 8;
    for (u32 i = 0; i < 8; i++)
        if (in_timers[i] == pid)
            return;                     /* on another of its threads */
    for (u32 i = 0; i < 8 && slot == 8; i++)
        if (InterlockedCompareExchange((LONG *)&in_timers[i], (LONG)pid, 0) == 0)
            slot = i;
    if (slot == 8)
        return;
    for (u32 i = 0; i < 8; i++)
        if (i != slot && in_timers[i] == pid) {     /* both got in at once */
            in_timers[slot] = 0;
            return;
        }
    int expired = timer_fire(pid);
    in_timers[slot] = 0;
    if (expired)                        /* after callbacks can set the next timer */
        res_update();
}

static int timer_fire(DWORD pid)
{
    int expired = 0;
    for (u32 i = 0; i < timer_top; i++) {
        struct mmtimer *t = &timers[i];
        for (int n = 0; n < 4 && t->id && t->pid == pid; n++) {
            u32 now = now_ms();
            if ((int)(now - t->due) < 0)
                break;
            UINT id = t->id;
            if (t->flags & TIME_PERIODIC)
                t->due += t->delay;
            else {
                t->id = 0;
                expired = 1;
            }
            switch (t->flags & 0x30) {
            case TIME_CALLBACK_EVENT_SET:
                SetEvent((HANDLE)t->fn);
                break;
            case TIME_CALLBACK_EVENT_PULSE:
                PulseEvent((HANDLE)t->fn);
                break;
            default:
                /* on WINMM's callback thread, as Windows 98 runs them on a
                 * timer thread of its own: the Miles Sound System's timer
                 * suspends the program's main thread, which may be the one
                 * driving this pump */
                call_queued((mmcb_t)(void *)t->fn, (HANDLE)(DWORD_PTR)id, 0, t->user, 0, 0, id);
            }
            if (t->id == id && (t->flags & TIME_PERIODIC) && n == 3 && (int)(now_ms() - t->due) > 0)
                t->due = now_ms() + t->delay;
        }
    }
    return expired;
}

/* ------------------------------------------------------- errors, misc */

EXPORT UINT WINAPI mmsystemGetVersion(void) { return 0x030A; }

static const char *const errs[] = {
    "The specified command was carried out.",
    "Undefined external error.",
    "A device ID has been used that is out of range for your system.",
    "The driver was not enabled.",
    "The specified device is already in use. Wait until it is free, and then try again.",
    "The specified device handle is invalid.",
    "There is no driver installed on your system.",
    "There is not enough memory available for this task.",
    "This function is not supported.",
    "An error number was specified that is not defined in the system.",
    "An invalid flag was passed to a system function.",
    "An invalid parameter was passed to a system function.",
};

static MMRESULT err_text(UINT e, char *buf, UINT n, int wave)
{
    const char *s = NULL;
    if (e < sizeof errs / sizeof errs[0])
        s = errs[e];
    else if (wave && e == WAVERR_BADFORMAT)
        s = "The specified format is not supported or cannot be translated.";
    else if (wave && e == WAVERR_STILLPLAYING)
        s = "Cannot perform this operation while media data is still playing.";
    else if (wave && e == WAVERR_UNPREPARED)
        s = "The wave header was not prepared.";
    else if (!wave && e == MIDIERR_NODEVICE)
        s = "No MIDI port was found.";
    if (!buf || !n)
        return MMSYSERR_INVALPARAM;
    strncpy_(buf, s ? s : "Unknown error.", n);
    return s ? MMSYSERR_NOERROR : MMSYSERR_BADERRNUM;
}

static MMRESULT err_textw(UINT e, WCHAR *buf, UINT n, int wave)
{
    char b[128];
    MMRESULT r = err_text(e, b, sizeof b, wave);
    if (!buf || !n)
        return MMSYSERR_INVALPARAM;
    wide_from(buf, b, n);
    return r;
}

EXPORT MMRESULT WINAPI waveOutGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveOutGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveInGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveInGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 1); }
EXPORT MMRESULT WINAPI midiOutGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiOutGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiInGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiInGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 0); }

EXPORT MMRESULT WINAPI midiConnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiDisconnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }

EXPORT HTASK WINAPI mciGetCreatorTask(MCIDEVICEID id) { return NULL; }

/* ------------------------------------------------------------- DLL */

/* processes that have WINMM loaded: our data is shared by all of them,
 * and so is a native 16-bit driver (drv16.c), which stays loaded until the
 * last of them ends, as MMSYSTEM keeps its drivers on Windows 98 */
static LONG users;

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        BOOL (WINAPI *add)(void (WINAPI *)(void)) = (void *)kernel32("W98RW_AddIdleHook");
        if (add)
            add(idle_hook);
        InterlockedIncrement(&users);
    }
    if (why == DLL_PROCESS_DETACH) {    /* a process ends: its devices close; the last one's end takes the drivers */
        W98RW_ProcessEnd(GetCurrentProcessId());
        if (InterlockedDecrement(&users) <= 0) {
            users = 0;
            drv16_unload();
        }
    }
    return TRUE;
}
