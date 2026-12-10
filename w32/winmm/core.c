/* WINMM core: the DLL, the kernel vendor API, the pump, callbacks,
 * multimedia timers (timeGetTime, timeSetEvent ...), error texts and the
 * stubs for the parts we do not have (aux, MIDI input,
 * installable drivers).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

/* ---------------------------------------------------------- vendor API */

static struct { u32 off; u16 sel; } __attribute__((packed)) ventry;
static int vstate;                      /* 0 not looked, 1 have it, -1 none */

u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 esi)
{
    if (!vstate) {
        u32 eax = 0x168A, edi = 0;
        u16 es = 0;
        __asm__ volatile("push %%es\n\t"
                         "int $0x2f\n\t"
                         "movw %%es, %w1\n\t"
                         "pop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi)
                         : "S"("W98RW")
                         : "memory", "cc");
        vstate = (eax & 0xFF) || !es ? -1 : 1;
        ventry.sel = es;
        ventry.off = edi;
    }
    if (vstate < 0)
        return 1;
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

u32 now_ms(void)
{
    u32 ms;
    if (vendor(0x401, &ms, NULL, NULL, 0) == 0)
        return ms;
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
static u32 last_pump;
static volatile u32 want;               /* some process has work */

void pump_soon(void) { want = 1; }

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
    last_pump = now_ms();
    wave_pump();
    wavein_pump();
    extern void (WINAPI *ext_pump)(void);
    extern DWORD ext_pid;
    if (ext_pump && ext_pid == pid)
        ext_pump();                     /* DirectSound's mixer */
    sound_pump();
    stream_pump();
    /* timers last: their callbacks see the wave state up to date */
    extern void timer_pump(void);
    timer_pump();
    in_pump[slot] = 0;
}

static void WINAPI idle_hook(void)
{
    extern DWORD ext_pid;
    if (want && (wave_busy() || wavein_busy() || timers_busy() || sound_busy() || streams_busy() || ext_pid == me()))
        pump();
}

/* ------------------------------------------------ the callback thread */

static u32 timer_next(DWORD pid);
void timer_pump(void);
static void timer_fire(DWORD pid);

/* CALLBACK_FUNCTION callbacks run on a thread of WINMM's own in the
 * program's process, as on Windows 98, never on whichever thread of the
 * program happened to drive the pump: a callback may suspend the program's
 * main thread while it updates the program's queues (the Miles Sound
 * System does), and must not suspend itself doing so. The pump queues
 * the call and wakes the thread; the thread, at the highest priority,
 * makes the calls in order. A close waits until its own callback has
 * been made, so that the program's data is still there for it. Our own
 * callbacks (MCI, inside this DLL) are called at once. */
#define CBQ_PROCS 8
#define CBQ_LEN 128
typedef void (CALLBACK *mmcb_t)(HANDLE, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR);
static struct cbq {
    DWORD pid, tid;
    volatile u32 head, tail;            /* head: next to call, tail: next free */
    /* fin: the number (tail after it was queued) of the last entry of this
     * slot whose callback has returned */
    struct { mmcb_t cb; HANDLE h; UINT msg; DWORD_PTR inst, p1, p2; UINT timer; volatile u32 fin; } q[CBQ_LEN];
} cbqs[CBQ_PROCS];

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
        wait = (void *)kernel32("W98RW_WaitMessage");
    for (;;) {
        cbq_run(c);
        u32 ms = timer_next(c->pid);
        if (!ms) {
            timer_pump();
            ms = 1;                     /* another thread may be firing them */
        }
        /* a wake that came between the check and the wait is caught by
         * the timeout at the latest */
        if (c->head == c->tail) {
            if (wait)
                wait(ms);
            else
                Sleep(1);
        }
    }
    return 0;
}

static struct cbq *cbq_of(DWORD pid, int make)
{
    struct cbq *free_ = NULL;
    for (u32 i = 0; i < CBQ_PROCS; i++) {
        if (cbqs[i].pid == pid)
            return &cbqs[i];
        if (!cbqs[i].pid && !free_)
            free_ = &cbqs[i];
    }
    if (!make || !free_)
        return NULL;
    free_->head = free_->tail = 0;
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
    SetThreadPriority(t, THREAD_PRIORITY_TIME_CRITICAL);
    ResumeThread(t);
    CloseHandle(t);
    return free_;
}

void cbq_process_end(DWORD pid)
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
    if (!c || GetCurrentThreadId() == c->tid) {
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
    wake(c->tid);
    /* opening and closing are done when the call returns, as on Windows:
     * the program sees its OPEN before waveOutOpen returns and nothing
     * after CLOSE; a reset gives the headers back before it returns */
    if (msg == WOM_OPEN || msg == WIM_OPEN || msg == MOM_OPEN || msg == MIM_OPEN ||
        msg == WOM_CLOSE || msg == WIM_CLOSE || msg == MOM_CLOSE || msg == MIM_CLOSE || in_sync())
        while ((int)(mine - c->q[i].fin) > 0 && c->pid == me())
            Sleep(1);
}

static void call_function(mmcb_t cb, HANDLE h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    call_queued(cb, h, msg, inst, p1, p2, 0);
}

void notify(DWORD flags, DWORD_PTR cb, DWORD_PTR inst, HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2)
{
    switch (flags & CALLBACK_TYPEMASK) {
    case CALLBACK_FUNCTION:
        if (cb)
            call_function((mmcb_t)cb, h, msg, inst, p1, p2);
        break;
    case CALLBACK_WINDOW: {
        static BOOL (WINAPI *post)(HWND, UINT, WPARAM, LPARAM);
        if (!post)
            post = (void *)user32("PostMessageA");
        if (post && cb)
            post((HWND)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    }
    case CALLBACK_THREAD: {
        static BOOL (WINAPI *post)(DWORD, UINT, WPARAM, LPARAM);
        if (!post)
            post = (void *)user32("PostThreadMessageA");
        if (post && cb)
            post((DWORD)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    }
    case CALLBACK_EVENT: {
        static BOOL (WINAPI *set)(HANDLE);
        if (!set)
            set = (void *)kernel32("SetEvent");
        if (set && cb)
            set((HANDLE)cb);
        break;
    }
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
    if (want && t - last_pump >= 2)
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
static void res_update(void)
{
    UINT m = 0;
    for (u32 i = 0; i < MAX_PERIODS; i++)
        if (periods[i].pid && (!m || periods[i].ms < m))
            m = periods[i].ms;
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].id && timers[i].res && (!m || timers[i].res < m))
            m = timers[i].res;
    if (m != res_told) {
        res_told = m;
        u32 b = m;
        vendor(0x31F, &b, NULL, NULL, 0);
    }
}

int timers_busy(void)
{
    DWORD pid = me();
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].id && timers[i].pid == pid)
            return 1;
    return 0;
}

EXPORT MMRESULT WINAPI timeSetEvent(UINT delay, UINT res, LPTIMECALLBACK fn, DWORD_PTR user, UINT flags)
{
    (void)res;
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
            t->id = next_id++;
            res_update();
            pump_soon();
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

void timers_process_end(DWORD pid)
{
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].pid == pid)
            timers[i].id = 0;
    for (u32 i = 0; i < MAX_PERIODS; i++)
        if (periods[i].pid == pid)
            periods[i].pid = 0;
    res_update();
    extern void midi_process_end(DWORD pid);
    extern void mci_process_end(DWORD pid);
    extern void driver_process_end(DWORD pid);
    mci_process_end(pid);
    driver_process_end(pid);
    streams_process_end(pid);
    midi_process_end(pid);
}

/* Milliseconds until the next timer of process pid is due: 0 when one is
 * due now, at most 10 (the callback thread looks again by then anyway). */
static u32 timer_next(DWORD pid)
{
    u32 best = 10, now = now_ms();
    for (u32 i = 0; i < MAX_TIMERS; i++) {
        struct mmtimer *t = &timers[i];
        if (!t->id || t->pid != pid)
            continue;
        int d = (int)(t->due - now);
        if (d <= 0)
            return 0;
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
    timer_fire(pid);
    in_timers[slot] = 0;
    res_update();                       /* one-shot timers that ended (after
                                         * their callbacks set the next) */
}

static void timer_fire(DWORD pid)
{
    for (u32 i = 0; i < MAX_TIMERS; i++) {
        struct mmtimer *t = &timers[i];
        for (int n = 0; n < 4 && t->id && t->pid == pid; n++) {
            u32 now = now_ms();
            if ((int)(now - t->due) < 0)
                break;
            UINT id = t->id;
            if (t->flags & TIME_PERIODIC)
                t->due += t->delay;
            else
                t->id = 0;
            switch (t->flags & 0x30) {
            case TIME_CALLBACK_EVENT_SET:
            case TIME_CALLBACK_EVENT_PULSE: {
                BOOL (WINAPI *ev)(HANDLE) = (void *)kernel32(
                    (t->flags & 0x30) == TIME_CALLBACK_EVENT_SET ? "SetEvent" : "PulseEvent");
                if (ev)
                    ev((HANDLE)t->fn);
                break;
            }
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

/* ---------------------------------------------------- MIDI input: none */

EXPORT UINT WINAPI midiInGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI midiInGetDevCapsA(UINT_PTR d, LPMIDIINCAPSA c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI midiInGetDevCapsW(UINT_PTR d, LPMIDIINCAPSW c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI midiInOpen(LPHMIDIIN h, UINT d, DWORD_PTR cb, DWORD_PTR i, DWORD fl)
{
    if (h)
        *h = NULL;
    return MMSYSERR_BADDEVICEID;
}
EXPORT MMRESULT WINAPI midiInClose(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInStart(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInStop(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInReset(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInPrepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInAddBuffer(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInGetID(HMIDIIN h, LPUINT id) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInMessage(HMIDIIN h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_INVALHANDLE; }

EXPORT MMRESULT WINAPI midiConnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiDisconnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }

/* ------------------------------------------- auxiliary devices: none */

EXPORT UINT WINAPI auxGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI auxGetDevCapsA(UINT_PTR d, LPAUXCAPSA c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxGetDevCapsW(UINT_PTR d, LPAUXCAPSW c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxGetVolume(UINT d, LPDWORD v) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxSetVolume(UINT d, DWORD v) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxOutMessage(UINT d, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_BADDEVICEID; }

/* joysticks: joy.c */

/* ------------------------------------- MCI: the sequencer is mciseq.c */

EXPORT BOOL WINAPI mciSetYieldProc(MCIDEVICEID id, YIELDPROC p, DWORD d) { return FALSE; }
EXPORT YIELDPROC WINAPI mciGetYieldProc(MCIDEVICEID id, LPDWORD d) { return NULL; }
EXPORT HTASK WINAPI mciGetCreatorTask(MCIDEVICEID id) { return NULL; }

/* ------------------------------------------------------------- DLL */

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        BOOL (WINAPI *add)(void (WINAPI *)(void)) = (void *)kernel32("W98RW_AddIdleHook");
        if (add)
            add(idle_hook);
    }
    if (why == DLL_PROCESS_DETACH) {    /* W32RUN ends: the devices close, the drivers go */
        W98RW_ProcessEnd(GetCurrentProcessId());
        drv16_unload();
    }
    return TRUE;
}
