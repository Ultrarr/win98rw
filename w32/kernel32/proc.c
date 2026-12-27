/* KERNEL32.DLL for win98rw: processes.
 *
 * All Win32 processes live in one DPMI client, as in Windows 9x where they
 * share one system VM. Each process has its own address space for the
 * client range (from 400000h, so every program gets its image base) that
 * the DPMI host switches on request (vendor API 300h-304h, kernel/dpmi.c).
 * KERNEL32, USER32, GDI32 and the rest of the system DLLs sit in the
 * shared arena above it, so their code and data are the same for every
 * process; what one process owns is in its struct proc.
 *
 * Each thread is a thread of the DPMI host (thread.c). Between processes
 * scheduling is cooperative: a thread gives the CPU away when it waits
 * (GetMessage, WaitForSingleObject, Sleep) through k32_yield, round robin
 * over all threads; the host's timer moves only between the threads of
 * the running process.
 *
 * A new process's first thread runs child_boot on the kstack in its struct proc:
 * that maps a loader stack at the top of its address space, loads the
 * program there (its image base is still free) and starts it as
 * k32_run_exe does for the first one. A process that ends switches away;
 * whoever runs next frees its address space.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/bankwin.h"
#include "../../common/vendor/clock.h"
#include "../../common/vendor/drivers.h"
#include "../../common/vendor/platform.h"
#include "../../common/vendor/process.h"
#include "../../common/vendor/dosstd.h"

struct dyntab proc_tab = DYNTAB_INIT(struct proc, MAX_PROCS);
static u32 gen;

/* the DPMI host's vendor entry point (INT 2Fh AX=168Ah "W98RW") */
struct { u32 off; u16 sel; } __attribute__((packed)) k32_vendor;
static int have_vendor;
u32 k32_cpu_sig, k32_cpu_features;

/* The kernel's scheduler hint (vendor API 31Ch), read only: when it says
 * that no other thread can run and none wakes soon, a yield would come
 * straight back, so it is not made (k32_alone). */
static const volatile struct {
    u32 ms, slack, alone, due;
    u32 cad, stuck;                 /* Ctrl+Alt+Del presses, the watchdog's stuck thread */
    u32 input;                      /* the kernel's input queue: its next event number */
    u32 irqs[16];                   /* interrupts counted per IRQ a ring-3 driver took (405h) */
    u32 power;                      /* APM events the kernel posted (kernel/apm.c, 462h) */
    u32 turn;                       /* not 0: this thread's quantum ended in a system DLL (327h) */
    u32 msgsrv, msgsrv_start;       /* the message server: requests queued, 1: to be started (kernel/appy.c) */
    struct w98rw_bankwin bank;      /* the windows of a banked frame buffer (kernel/vflat.h) */
    u32 lent;                       /* an allocation calls 32Ah first (k32_lent) */
    u32 cold;                       /* messages whose pages are known (32Dh) */
    u32 removable;                  /* a file on a removable disk was written to (k32_removable) */
    struct w98rw_clock clock;       /* what the kernel's clock goes on from (pit_clock) */
    u32 dosstd;                     /* DOS programs want something of the processes that run them (kernel/dosstd.c) */
} *hint;
static const u32 not_lent;
const volatile u32 *k32_lent = &not_lent, *k32_removable = &not_lent;

/* 64 KiB for a new process until its program runs: the DLLs' DllMain
 * runs on it, so it is below 2 GiB, where Windows 98 keeps a process's
 * own memory (Diablo's STORM.DLL tells its list ends from pointers by
 * the sign of ~address) */
#define LOADER_STACK 0x7FFE0000u

int k32_have_vendor(void) { return have_vendor; }

/* A vendor call; it may switch threads (the far call's return address is
 * on this thread's stack, which goes with it) */
u32 k32_vcall(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 *esi, u32 *edi)
{
    u32 eax = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0;
    u32 si = esi ? *esi : 0, di = edi ? *edi : 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(eax), "+b"(b), "+c"(c), "+d"(d), "+S"(si), "+D"(di)
                     : [ep] "m"(k32_vendor) : "memory", "cc");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    if (esi) *esi = si;
    if (edi) *edi = di;
    return eax;
}

static u32 vcall(u32 fn, u32 *ebx)
{
    return k32_vcall(fn, ebx, NULL, NULL, NULL, NULL);
}

LOCALCALL u32 k32_vcall1(u32 fn, u32 ebx) { return vcall(fn, &ebx); }

/* the kernel's registry (kernel/regapi.c), as ADVAPI32 calls it: fn with
 * the argument array; a Win32 error code */
u32 k32_kcall(u32 fn, const u32 *args)
{
    return k32_vendor.sel ? k32_vcall1(fn, (u32)args) : ERROR_CALL_NOT_IMPLEMENTED;
}

static void set_fs(u16 fs)
{
    __asm__ volatile("mov %0, %%fs" :: "r"((u32)fs));
}

/* the first process and its thread: FS gets its TEB before anything
 * else, since cur and last_error are found through it. The vendor API
 * comes first all the same: the tables of processes and threads are
 * reserved in the shared arena through it. */
void proc_init(void)
{
    u32 eax = 0x168A, edi = 0, as = 0, kid = 0;
    u16 es = 0;
    __asm__ volatile("push %%es\n\t"
                     "int $0x2f\n\t"
                     "movw %%es, %w1\n\t"
                     "pop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi)
                     : "S"("W98RW")
                     : "memory", "cc");
    if (!(eax & 0xFF) && es) {
        k32_vendor.sel = es;
        k32_vendor.off = edi;
        if (vcall(W98RW_AS_CURRENT, &as) == 0 && vcall(W98RW_THREAD_CURRENT, &kid) == 0)
            have_vendor = 1;
    }
    tab_grow(&proc_tab, 1);
    procs[0].state = P_RUN;
    procs[0].pid = boot.psp;
    procs[0].refs = 1;              /* never freed */
    struct thread *t = thread_new(&procs[0]);
    set_fs(t->fs);
    if (!have_vendor)
        return;
    procs[0].as = as;
    procs[0].as_live = 1;
    t->kid = kid;
    u32 h = 0;
    if (k32_vcall(W98RW_SCHED_HINT, &h, &k32_cpu_sig, &k32_cpu_features, NULL, NULL) == 0)
        hint = (void *)h;
    if (hint) {
        k32_lent = &hint->lent;
        k32_removable = &hint->removable;
    }
    exc_init();
    nls_open_code();
}

/* The kernel's clock (pit_clock, vendor API 401h): ms and PIT counts since boot.
 * Without it, the BIOS tick count at 40:6C (55 ms steps). */
static u32 bios_ticks(void)
{
    u32 a = 0x46C, t;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movl (%1), %0" : "=r"(t) : "r"(a) : "memory");
    return t;
}

static int have_clock = -1;
#define CLOCK_INVERSE (u32)(((1ull << 51) + 1193181) / 1193182)

static u32 told;                        /* counts, the low half, as last given to anyone */

/* t / 1193182 for t < 2^27, without a division: 2^51 / 1193182 */
static inline u32 frac_ms(u32 t) { return (u32)((u64)t * CLOCK_INVERSE >> 32) >> 19; }

/* The clock while the PC speaker plays samples: the PIT runs at their rate,
 * and its interrupts count the time in steps of a sample (54 us). That is
 * enough for the ms, without a look at the PIT. The kernel, which reads
 * it, may be a part of a step ahead: then it is the kernel's time. */
static __attribute__((noinline)) int sample_clock(u32 *ms, u64 *counts)
{
    u32 flags, d, t, p, now, left;
    __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(flags) :: "memory");
    p = hint->clock.sample;
    d = hint->clock.sub * p;
    if (p && counts) {
        __asm__ volatile("outb %b0, $0x43\n\tinb $0x40, %b0\n\tmovb %b0, %h0\n\tinb $0x40, %b0\n\txchgb %b0, %h0"
                         : "=a"(left) : "0"(0));
        if (left - 1 < p)
            d += p - left;
    }
    t = hint->clock.last;
    d = d < t ? 0 : d - t;              /* the counter started over and its interrupt has not come yet */
    if (counts) {
        u32 lo32 = (u32)hint->clock.counts + d;
        if (told - lo32 - 1 < 65535)
            d += told - lo32;
        else
            told = lo32;
        *counts = hint->clock.counts + d;
    }
    t = hint->clock.frac;
    now = hint->ms;
    __asm__ volatile("pushl %0\n\tpopfl" :: "r"(flags) : "memory", "cc");
    *ms = now + frac_ms(t + d * 1000);
    return p != 0;
}

/* The same from the PIT, without a call into the kernel: programs ask for
 * the time thousands of times a second. Interrupts are off meanwhile: IRQ 0
 * moves the numbers on the page, and the kernel reads the counter too. The
 * counter can start over a moment before its IRQ 0 comes: from last on it
 * may then look less far than it did to the call before. Until the kernel
 * knows, the time stands still (told), and never goes back. After the PIT
 * got another period last is 0 and shows nothing: a count this small may be
 * of a period that the kernel does not know yet, and the time would be up to
 * 5 ms late, once. At 0 the interrupt may not even be there: QEMU's PIT
 * raises it one count later. */
#define CLOCK_JUST 64                   /* PIT counts, 54 us: longer than interrupts are off here */
static inline __attribute__((always_inline)) int pit_clock(u32 *ms, u64 *counts)
{
    u32 flags, d, t, p, now, lo32, looks = 64;
    if (!hint)
        return 0;
    __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(flags) :: "memory");
    p = hint->clock.period;
    if (!p) {
        __asm__ volatile("pushl %0\n\tpopfl" :: "r"(flags) : "memory", "cc");
        return sample_clock(ms, counts);
    }
again:
    __asm__ volatile("outb %b0, $0x43\n\tinb $0x40, %b0\n\tmovb %b0, %h0\n\tinb $0x40, %b0\n\txchgb %b0, %h0"
                     : "=a"(d) : "0"(0));   /* latch channel 0: what is left of the period, 0: 65536 */
    if (d - 1 < p)
        d = p - d;                      /* how far into it */
    else {                              /* 0 or, just after a change, more than the period */
        d = (d ? d : 65536) % p;
        d = d ? p - d : 0;
    }
    t = hint->clock.last;
    if (d >= t && d < CLOCK_JUST && looks && (flags & 0x200)) {
        looks = d ? 0 : looks - 1;      /* let IRQ 0 in, if it waits, and look again */
        __asm__ volatile("sti\n\tnop\n\tcli" ::: "memory");
        p = hint->clock.period;
        if (p)
            goto again;
        __asm__ volatile("sti");
        return sample_clock(ms, counts);
    }
    d = d < t ? p - t + d : d - t;      /* since then: the counter may have started over once */
    t = hint->clock.frac;
    now = hint->ms;
    lo32 = (u32)hint->clock.counts + d;
    if (told - lo32 - 1 < 65535)        /* the one before was later */
        d += told - lo32;
    else
        told = lo32;
    if (counts)
        *counts = hint->clock.counts + d;
    __asm__ volatile("pushl %0\n\tpopfl" :: "r"(flags) : "memory", "cc");
    *ms = now + frac_ms(t + d * 1000);
    return 1;
}

static __attribute__((noinline)) int vendor_clock(u32 *ms, u64 *counts)
{
    if (have_clock == 0 || !have_vendor)
        return 0;
    u32 eax = W98RW_CLOCK, b = 0, c = 0, d = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(eax), "+b"(b), "+c"(c), "+d"(d)
                     : [ep] "m"(k32_vendor) : "memory", "cc", "esi", "edi");
    if (eax) {
        have_clock = 0;
        return 0;
    }
    have_clock = 1;
    *ms = b;
    if (counts)
        *counts = ((u64)d << 32) | c;
    return 1;
}

/* With the PIT at 1 ms or faster (a program asked timeBeginPeriod, or
 * sound), the kernel's clock on the hint page is never more than a
 * millisecond behind the PIT: it is read there, without a vendor call.
 * The kernel updates it at least once a period (IRQ 0), on each 401h and
 * before the PIT gets another period, so the time never goes back between
 * the ways. */
u32 k32_ms(void)
{
    u32 ms;
    if (hint && hint->slack <= 2)
        return hint->ms;
    if (pit_clock(&ms, NULL) || vendor_clock(&ms, NULL))
        return ms;
    return (u32)((u64)bios_ticks() * 54925 / 1000);
}

u64 k32_counts(void)
{
    u32 ms;
    u64 c;
    if (pit_clock(&ms, &c) || vendor_clock(&ms, &c))
        return c;
    return (u64)bios_ticks() * 65536;
}

/* Idle hooks (W98RW_AddIdleHook): system DLLs that keep devices running
 * from the program's own waits (WINMM mixing ahead of the sound card)
 * until there are threads for it. Each runs in the waiting process, never
 * nested. */
#define MAX_HOOKS 8
static void (WINAPI *hooks[MAX_HOOKS])(void);
static u32 nhooks;

EXPORT BOOL WINAPI W98RW_AddIdleHook(void (WINAPI *fn)(void))
{
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (hooks[i] == fn)
            return TRUE;
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (!hooks[i]) {
            hooks[i] = fn;
            nhooks = i + 1 > nhooks ? i + 1 : nhooks;
            return TRUE;
        }
    return FALSE;
}

/* the hooks end at the last one there is: no wait looks past it */
static void hooks_trim(void)
{
    while (nhooks && !hooks[nhooks - 1])
        nhooks--;
}

/* fn has nothing to do until it is added again. It may say so itself. */
EXPORT void WINAPI W98RW_RemoveIdleHook(void (WINAPI *fn)(void))
{
    for (u32 i = 0; i < nhooks; i++)
        if (hooks[i] == fn)
            hooks[i] = NULL;
    hooks_trim();
}

/* A module leaves memory: its idle hooks go with it (a shared DLL such as
 * WINMM that a failed load brought in and dropped again would leave one
 * behind for every other process to call) */
void idle_hooks_forget(u32 base, u32 size)
{
    for (u32 i = 0; i < nhooks; i++)
        if ((u32)hooks[i] - base < size)
            hooks[i] = NULL;
    hooks_trim();
}

static void run_hooks(void)
{
    if (!nhooks)
        return;
    struct proc *p = cur;
    if (p->in_hooks)
        return;
    p->in_hooks = 1;
    for (u32 i = 0; i < nhooks; i++)
        if (hooks[i])
            hooks[i]();
    p->in_hooks = 0;
}

/* reserve: address space only, for k32_commit (see dpmi_reserve) */
void *shared_alloc_as(u32 size, u32 *handle, int reserve)
{
    u32 b = size, c = (u32)reserve, h = 0;
    if (!have_vendor || k32_vcall(W98RW_ALLOC_SHARED, &b, &c, NULL, &h, NULL))
        return NULL;
    if (handle)
        *handle = h;
    return (void *)b;
}

void *shared_alloc(u32 size, u32 *handle) { return shared_alloc_as(size, handle, 0); }

/* address spaces of processes that have ended (not the running one) */
u32 k32_reap_due;                   /* a process or thread has ended since the last reap */

void proc_reap(void)
{
    if (!k32_reap_due)
        return;
    k32_reap_due = 0;
    for (u32 i = 1; i < proc_tab.cap; i++) {
        struct proc *p = &procs[i];
        if (p->state != P_DONE || p == cur)
            continue;
        if (p->as_live) {
            k32_vcall1(W98RW_AS_FREE, p->as);
            p->as_live = 0;
        }
        if (!p->refs)
            p->state = P_FREE;
    }
    thread_reap();
    /* what could not go yet (the running one's own) is tried next time */
    for (u32 i = 1; i < proc_tab.cap; i++)
        if (procs[i].state == P_DONE && procs[i].as_live)
            k32_reap_due = 1;
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_DONE && (threads[i].fs || threads[i].stack_h))
            k32_reap_due = 1;
}

static void idle(void)
{
    __asm__ volatile("int $0x2f" :: "a"(0x1680) : "memory", "cc");
}

/* USER32's W98RW_UserTakeSent: messages other threads sent to this one */
static void take_sent(void)
{
    static void (WINAPI *fn)(void), (WINAPI *other)(void);
    if (!fn) {
        for (struct module *m = shared_mods; m && !fn; m = m->next)
            if (!stricmp_(m->name, "USER32.DLL")) {
                fn = (void (WINAPI *)(void))pe_export(m, "W98RW_UserTakeSent", 0);
                other = (void (WINAPI *)(void))pe_export(m, "W98RW_UserTakeSentOther", 0);
            }
        if (!fn)
            return;
    }
    /* in Sleep only other processes' messages: a thread of this one that
     * sends waits until we look for messages, as in Windows */
    if (k32_self()->sleeping && other)
        other();
    else
        fn();
}

/* the kernel's 312h would find no other thread to run: it was the last
 * vendor call that touched threads, and no waiting thread can be due yet
 * (ms lags the kernel's clock by at most slack) */
static int k32_alone(void)
{
    if (!hint || hint->alone != k32_self()->kid + 1)
        return 0;
    u32 due = hint->due;
    return due == 0xFFFFFFFFu || (int)(due - hint->ms) > (int)hint->slack;
}

/* the end of a turn of the others: what may be done between two calls */
static void turn_over(void)
{
    proc_reap();
    take_sent();
    run_hooks();
}

/* Gives the CPU to the next thread that runs; once per round (and when
 * no other runs) the CPU rests until the next interrupt. Then the
 * messages sent to this thread meanwhile are taken. */
void k32_yield(void)
{
    if (!have_vendor) {
        idle();
        run_hooks();
        return;
    }
    if (k32_alone() || k32_vcall1(W98RW_YIELD, 0))
        idle();
    turn_over();
}

/* win98rw: for USER32's message loop and other waits */
EXPORT VOID WINAPI W98RW_Yield(void) { k32_yield(); }

/* USER32's MsgWaitForMultipleObjects: while on, the thread's waits take
 * only what other processes send; returns the old setting */
EXPORT DWORD WINAPI W98RW_QuietWaits(DWORD on)
{
    struct thread *t = k32_self();
    DWORD was = t->sleeping;
    t->sleeping = on != 0;
    return was;
}

EXPORT VOID WINAPI W98RW_YieldQuiet(void)
{
    DWORD was = W98RW_QuietWaits(1);
    k32_yield();
    W98RW_QuietWaits(was);
}

/* The thread waits without being run: until another thread wakes it
 * (k32_wake, USER32 when it posts, sends or invalidates something), until
 * GetTickCount() reaches due (INFINITE: never) or, with input, until a
 * hardware interrupt other than the timer comes (a key, the mouse). When
 * no thread runs at all the CPU rests between the checks. Other threads
 * that run meanwhile never pass through this one's message loop. */
static u32 nwaiting;

/* how: 318h's ECX (1: until input too, 4-16: until the count seen changes, WAIT_ABOUT).
 * With to that thread is woken first and runs at once. The kernel's answer. */
static u32 kernel_wait(u32 ms, u32 how, u32 seen, const struct thread *to)
{
    struct thread *t = k32_self();
    u32 b = to ? to->kid : ms, c = how, d = to ? ms : seen, e;
    t->waiting = 1;
    nwaiting++;
    e = k32_vcall(to ? W98RW_WAKE_AND_WAIT : W98RW_WAIT, &b, &c, &d, NULL, NULL);
    while (e == 1) {
        idle();                     /* nothing runs: other VMs may */
        run_hooks();
        b = ms;
        c = how | 2;                /* the same wait goes on */
        d = seen;
        e = k32_vcall(W98RW_WAIT, &b, &c, &d, NULL, NULL);
    }
    t->waiting = 0;
    nwaiting--;
    return e;
}

/* 0: another thread woke it (USER32: a message), 1: its time came or an
 * interrupt did */
static u32 wait_seen(u32 ms, u32 how, u32 seen)
{
    if (!have_vendor) {
        k32_yield();
        return 1;
    }
    u32 e = kernel_wait(ms, how, seen, NULL);
    turn_over();
    return e ? 1 : 0;
}

u32 k32_wait(u32 ms, int how) { return wait_seen(ms, (u32)how, 0); }

static __attribute__((noreturn)) void wait_forever(void)
{
    for (;;)
        k32_wait(INFINITE, 0);
}

struct thread *thread_by_tid(u32 tid)
{
    if (tid & 0x80000000u) {            /* not a process's first: its slot is in the id */
        if ((tid & TID_SLOT) >= threads_top)
            return NULL;
        struct thread *t = &threads[tid & TID_SLOT];
        return t->state == T_RUN && t->tid == tid ? t : NULL;
    }
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].tid == tid)
            return &threads[i];
    return NULL;
}

/* tid's thread (0: every thread) goes on if it waits in k32_wait */
static void wake_thread(const struct thread *t, u32 signal)
{
    if (t && t->waiting) {
        u32 k = t->kid;
        k32_vcall(W98RW_WAKE, &k, &signal, NULL, NULL, NULL);
    }
}
static void wake_one(u32 tid, u32 signal) { wake_thread(nwaiting ? thread_by_tid(tid) : NULL, signal); }

/* tid's thread goes on if it waits in k32_wait: something it waits for was
 * signalled. It runs as soon as the call that did so returns to the program
 * (K32_TURN, USER32's USER_TURN), not when this thread's quantum ends. */
void k32_signal(u32 tid) { wake_one(tid, 1); }
void thread_signal(const struct thread *t) { wake_thread(t, 1); }

void k32_wake(u32 tid)
{
    if (!nwaiting)
        return;
    if (tid) {
        wake_one(tid, 0);
        return;
    }
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].waiting)
            k32_vcall1(W98RW_WAKE, threads[i].kid);
}

/* For a message sent to a thread of another process (USER32's xsend):
 * wakes tid's thread, gives it the CPU at once and waits as k32_wait does
 * until a thread wakes this one (k32_reply) or ms have passed. One trip
 * to the kernel, and the thread that answers is the next to run, not the
 * next in the round. 0: woken by a thread, 1: the time came. */
u32 k32_send_wait(u32 tid, u32 ms)
{
    struct thread *to = thread_by_tid(tid);
    if (!have_vendor || !to || to == k32_self()) {
        k32_wake(tid);
        return k32_wait(ms, 0);
    }
    return kernel_wait(ms, 0, 0, to) ? 1 : 0;
}

/* The answer to it: tid's thread, if it waits, goes on at once; this one
 * runs again when its turn comes (what it has left to do, such as
 * painting, does not hold the sender up) */
void k32_reply(u32 tid)
{
    struct thread *to = nwaiting ? thread_by_tid(tid) : NULL;
    if (to && to->waiting && to != k32_self())
        k32_vcall1(W98RW_WAKE_AND_SWITCH, to->kid);
}

/* win98rw, for USER32: GetMessage with nothing to do waits here for at
 * most ms (its next timer; INFINITE: no limit) or until something happens
 * for it: 0 when another thread woke it, 1 for its time or an interrupt.
 * how: W98RW_WAIT_KEYS if it looks at the input queue then, seen = the
 * event it wants next, and W98RW_WAIT_FRONT with the active window.
 * W98RW_Wake(tid) after posting to a thread, sending to it or
 * invalidating its windows (0: all threads) */
EXPORT DWORD WINAPI W98RW_WaitMessage(DWORD ms, DWORD how, DWORD seen) { return wait_seen(ms, 1 | how, seen); }
EXPORT VOID WINAPI W98RW_Wake(DWORD tid) { k32_wake(tid); }
/* the same without input: for ms or until W98RW_Wake (WINMM's thread) */
EXPORT DWORD WINAPI W98RW_WaitWake(DWORD ms) { return wait_seen(ms, 0, 0); }
/* the same for one thread, when a message came for it (k32_signal) */
EXPORT VOID WINAPI W98RW_Signal(DWORD tid) { k32_signal(tid); }
/* the active window is this thread's (0: there is none) */
EXPORT VOID WINAPI W98RW_SetFront(DWORD tid)
{
    const struct thread *t = tid ? thread_by_tid(tid) : NULL;
    k32_vcall1(W98RW_SET_FRONT, t ? t->kid : 0xFFFFFFFFu);
}
EXPORT DWORD WINAPI W98RW_SendWait(DWORD tid, DWORD ms) { return k32_send_wait(tid, ms); }
EXPORT VOID WINAPI W98RW_Reply(DWORD tid) { k32_reply(tid); }

/* "Not responding", for USER32 (SendMessageTimeout's SMTO_ABORTIFHUNG,
 * IsHungAppWindow, Close Program): USER32 notes each time a thread looks
 * for messages (W98RW_ThreadAlive); a thread that has not done so for ms
 * and does not wait in k32_wait (where messages sent to it are taken), or
 * waits there for a critical section, is hung. A thread that waits for an
 * object takes sent messages there too,
 * so it is not; one stopped until a disc is back (k32_wait_stopped) is. */
EXPORT VOID WINAPI W98RW_ThreadAlive(void)
{
    if (hint)
        k32_self()->alive_ms = hint->ms;
}
EXPORT BOOL WINAPI W98RW_ThreadHung(DWORD tid, DWORD ms)
{
    struct thread *t = thread_by_tid(tid);
    return t && hint && (t->stopped || ((!t->waiting || t->cs_wait) && (int)(hint->ms - t->alive_ms) >= (int)ms));
}

/* Not run at all until the count at n is no longer seen, or *also (if
 * given) is not 0: bit is 318h's in ECX for that count */
static void wait_count(const volatile u32 *n, u32 seen, u32 bit, const volatile u32 *also)
{
    while (*n == seen && !(also && *also)) {
        kernel_wait(INFINITE, bit, seen, NULL);
        turn_over();
    }
}

/* The thread stops in the middle of an instruction of the program until
 * thread tid has ended (exc.c, disc_box). It cannot run a window procedure
 * now, so it takes no sent messages and counts as hung: USER32 does not
 * wait for it. */
void k32_wait_stopped(DWORD tid)
{
    struct thread *t = k32_self();
    t->stopped = 1;
    while (thread_by_tid(tid))
        kernel_wait(50, 0, 0, NULL);
    t->stopped = 0;
}

/* The Close Program thread (USER32) waits here, not run at all, until
 * Ctrl+Alt+Del's count in the kernel is no longer seen; it returns the
 * new count. The first such wait makes the kernel take Ctrl+Alt+Del
 * from the BIOS (kernel/input.c). It also returns, the count unchanged,
 * when the message server is wanted (W98RW_MSGSRV_CLAIM). */
EXPORT DWORD WINAPI W98RW_WaitCtrlAltDel(DWORD seen)
{
    if (!have_vendor || !hint)
        wait_forever();
    wait_count(&hint->cad, seen, 4, &hint->msgsrv_start);
    return hint->cad;
}

/* USER32's power thread waits here, not run at all, until the count of
 * the kernel's APM events is no longer seen; it returns the new count
 * (kernel/apm.c, vendor 462h reads the events). The first such wait tells
 * the kernel that the BIOS's standby and suspend requests are answered
 * here. Without APM it never returns. */
EXPORT DWORD WINAPI W98RW_WaitPower(DWORD seen)
{
    if (!have_vendor || !hint || k32_vcall1(W98RW_APM_VERSION, 0))
        wait_forever();
    wait_count(&hint->power, seen, 8, NULL);
    return hint->power;
}

/* The message server's thread (w16/msgsrv16.c) waits here for work from
 * the kernel (kernel/appy.c). */
EXPORT DWORD WINAPI W98RW_WaitMsgSrv(DWORD seen)
{
    if (!have_vendor || !hint)
        wait_forever();
    wait_count(&hint->msgsrv, seen, 16, NULL);
    return hint->msgsrv;
}

/* dosstd.c: the count of what DOS programs wanted so far, and the wait
 * until it is another than seen */
u32 k32_dosstd(void) { return hint ? hint->dosstd : 0; }
void k32_wait_dosstd(u32 seen)
{
    if (have_vendor && hint)
        wait_count(&hint->dosstd, seen, DOSSTD_WAIT, NULL);
    else
        k32_wait(50, 0);
}

/* For USER32: where the kernel's input queue keeps its next event number
 * (vendor 410h), read only; NULL without the kernel. USER32 calls 411h
 * only when it is not the one it wants next. */
EXPORT const volatile u32 *WINAPI W98RW_InputSeqAddr(void)
{
    return hint ? &hint->input : NULL;
}

/* For DINPUT: the queue's events themselves (common/vendor/input.h), the
 * page behind the hint page */
EXPORT const volatile void *WINAPI W98RW_InputRing(void)
{
    return hint ? (const volatile u8 *)hint + 4096 : NULL;
}

/* For USER32, at the end of a call the program made: while the word at
 * W98RW_TurnAddr is not 0, the timer found the thread's quantum over (or
 * a thread of a higher priority due) inside the call, where it switches
 * no threads. W98RW_TakeTurn lets the others run then, as the timer does
 * in the program's own code. Only where nothing is left to do but return
 * to the program: no lock held, no window looked at again. */
EXPORT const volatile u32 *WINAPI W98RW_TurnAddr(void)
{
    return hint ? &hint->turn : NULL;
}
/* For GDI32: the frame buffer's windows on a banked card */
EXPORT const volatile struct w98rw_bankwin *WINAPI W98RW_BankWindows(void)
{
    return hint ? &hint->bank : NULL;
}
/* For USER32, at the start of a DispatchMessage the program made: if the word at
 * W98RW_ColdAddr has the bit of the message's key, the pages that this message
 * had to read inside the system DLLs are brought in, while others may run
 * (kernel/cold.c). Nothing may be held or looked up yet. */
EXPORT const volatile u32 *WINAPI W98RW_ColdAddr(void)
{
    return hint ? &hint->cold : NULL;
}
EXPORT void WINAPI W98RW_ColdAhead(DWORD key)
{
    if (have_vendor && !cur->loader.OwningThread)
        k32_vcall1(W98RW_COLD_AHEAD | KIO_MAYWAIT, key);
}
EXPORT void WINAPI W98RW_TakeTurn(void)
{
    if (have_vendor)
        k32_vcall1(W98RW_TAKE_TURN, 0);
}

void k32_turn(void)
{
    if (hint && hint->turn)
        W98RW_TakeTurn();
}

/* For WINMM's sound drivers: the count of IRQ irq that the kernel takes
 * for a ring-3 driver (vendor 403h/405h), read only; NULL without the
 * kernel's hint page. Reading it costs no vendor call. */
EXPORT const volatile u32 *WINAPI W98RW_IrqCountAddr(DWORD irq)
{
    return hint && irq < 16 ? &hint->irqs[irq] : NULL;
}

/* Test mode only (W98RW /T, GUITEST): the kernel presses Ctrl+Alt+Del
 * in ms (kernel/input.c, 415h). FALSE when it refuses (not test mode). */
EXPORT BOOL WINAPI W98RW_TestCtrlAltDel(DWORD ms)
{
    u32 b = 1, c = ms;
    return have_vendor && !k32_vcall(W98RW_INPUT_CTRL_ALT_DEL, &b, &c, NULL, NULL, NULL);
}

/* The same, and the thread loops here, in system code, until then: the
 * watchdog must find it and end its process. */
EXPORT BOOL WINAPI W98RW_TestStuck(DWORD ms)
{
    if (!W98RW_TestCtrlAltDel(ms))
        return FALSE;
    for (;;)
        __asm__ volatile("" ::: "memory");
}

/* In the middle of a long system call (ReadFile and WriteFile of many
 * chunks): the threads that can run go first, as the timer would let
 * them in a program's own code. Nothing else happens here: no sent
 * messages are taken and no hooks run, so the call stays a call. */
void k32_pass(void)
{
    if (have_vendor && !k32_alone())
        k32_vcall1(W98RW_YIELD, 0);
}

/* Sleep: Sleep(0) only lets the threads that can run go first; a longer
 * sleep waits without being run until its time */
void k32_sleep(u32 ms)
{
    struct thread *t = k32_self();
    t->sleeping = 1;
    if (!ms) {
        k32_pass();
        turn_over();
    } else if (ms == INFINITE)
        wait_forever();
    else {
        u32 end = k32_ms() + ms;
        for (int left = (int)ms; left > 0; left = (int)(end - k32_ms()))
            k32_wait((u32)left, 0);
    }
    t->sleeping = 0;
}

static u32 child_main(void)
{
    DWORD err = 0;
    /* no module of the process is there yet: the others may run while
     * the disk brings what is about to be loaded (pe.c) */
    pe_ahead(cur->path, cur->path);
    cur->static_load = 1;
    struct module *m = pe_load(cur->path, &err);
    cur->static_load = 0;
    if (!m) {
        note("W32RUN: cannot load %s%s\r\n", cur->path,
             err == ERROR_BAD_EXE_FORMAT ? " (not a Win32 program)" :
             err == ERROR_NOT_ENOUGH_MEMORY ? " (no memory)" : " (a DLL or function is missing)");
        /* no memory for its image: STATUS_NO_MEMORY, as Windows NT's loader
         * ends such a process; the shell tells the user (shell.c) */
        proc_exit(err == ERROR_NOT_ENOUGH_MEMORY ? 0xC0000017u : 255);
    }
    if (m->is_dll)
        proc_exit(254);
    thread_held();                      /* CREATE_SUSPENDED */
    dbg_initial_break();                /* a debugger that started it stops it here */
    return k32_run_exe(m);
}

/* a new process starts here, in its own address space, on its kstack */
static void child_boot(void)
{
    proc_reap();
    u32 h, st = dpmi_alloc(LOADER_STACK, 0x10000, &h);
    if (!st)
        proc_exit(252);
    k32_call_on_stack((u32)child_main, st + 0x10000 - 16);
    proc_exit(252);
}

HANDLE WINAPI W98RW_SharedHeap(void);

HANDLE spawn_std[3];
int spawn_std_set;
int spawn_std_dup;

/* NAME=value strings and an empty one. A block with no variables may be a
 * single 0 to its owner: only that is read, and it counts as two. */
u32 env_size(const char *env)
{
    u32 n = 0;
    while (env[n])
        n += strlen(env + n) + 1;
    return n ? n + 1 : 2;
}

u32 env_copy(char *dst, const char *env)
{
    u32 n = env_size(env);
    if (env[0])
        memcpy(dst, env, n);
    else
        dst[0] = dst[1] = 0;
    return n;
}

/* a STARTUPINFO with what it points at, in one block of the shared heap.
 * Programs leave rubbish in lpReserved and lpDesktop, and Windows 98 passes
 * these on unread: left out here if they cannot be read (CreateProcessA has
 * looked at the other two). */
static STARTUPINFOA *si_copy(const STARTUPINFOA *si)
{
    const char *from[3] = { si->lpReserved, si->lpDesktop, si->lpTitle };
    for (u32 i = 0; i < 2; i++)
        if (from[i] && k32_probe_strlen(from[i], 0) < 0)
            from[i] = NULL;
    u32 len[3], n = sizeof *si, r2 = si->lpReserved2 ? si->cbReserved2 : 0;
    for (u32 i = 0; i < 3; i++)
        n += len[i] = from[i] ? strlen(from[i]) + 1 : 0;
    STARTUPINFOA *c = HeapAlloc(W98RW_SharedHeap(), 0, n + 3 + r2);
    if (!c)
        return NULL;
    *c = *si;
    char *at = (char *)(c + 1), *to[3];
    for (u32 i = 0; i < 3; i++) {
        to[i] = from[i] ? at : NULL;
        memcpy(at, from[i], len[i]);
        at += len[i];
    }
    c->lpReserved = to[0];
    c->lpDesktop = to[1];
    c->lpTitle = to[2];
    if (r2) {
        at = (char *)(((u32)at + 3) & ~3u);
        memcpy(at, si->lpReserved2, r2);
        c->lpReserved2 = (BYTE *)at;
    }
    return c;
}

/* what proc_spawn copied for the process */
static void spawn_free(struct proc *p)
{
    if (p->env_own)
        HeapFree(W98RW_SharedHeap(), 0, p->env);
    if (p->si)
        HeapFree(W98RW_SharedHeap(), 0, p->si);
    p->env_own = 0;
    p->si = NULL;
}

/* For USER32: the first window that can use it takes flag of the
 * process's STARTUPINFO: STARTF_USEPOSITION (v: dwX, dwY), STARTF_USESIZE
 * (dwXSize, dwYSize) or STARTF_USESHOWWINDOW (wShowWindow). FALSE: not
 * given, or taken before. GetStartupInfo still shows it. */
EXPORT BOOL WINAPI W98RW_StartUse(DWORD flag, DWORD v[2])
{
    struct proc *p = cur;
    if (!(p->si_left & flag))
        return FALSE;
    /* once a window is shown that way, no later one gets the place or the
     * size either */
    p->si_left &= flag == STARTF_USESHOWWINDOW ? 0 : ~flag;
    v[0] = flag == STARTF_USEPOSITION ? p->si->dwX : flag == STARTF_USESIZE ? p->si->dwXSize : p->si->wShowWindow;
    v[1] = flag == STARTF_USEPOSITION ? p->si->dwY : flag == STARTF_USESIZE ? p->si->dwYSize : 0;
    return TRUE;
}

struct proc *proc_spawn(const char *path, const char *cmd, const char *envb, const STARTUPINFOA *si, BOOL inherit)
{
    if (!have_vendor)
        return fail_null(ERROR_NOT_SUPPORTED);
    struct proc *p = NULL;
    for (u32 i = 1; i < proc_tab.cap && !p; i++)
        if (procs[i].state == P_FREE)
            p = &procs[i];
    u32 old = proc_tab.cap;
    if (!p && tab_grow(&proc_tab, old + 1))
        p = &procs[old];                    /* the table's new part: zeroed, free */
    u32 as = 0;
    struct proc *me = cur;
    /* the block it is given, or variables the parent has set: the child
     * gets a copy of its own */
    char *env = me->env;
    int env_own = envb || me->env_own;
    if (!envb)
        envb = env;
    if (p && env_own) {
        env = HeapAlloc(W98RW_SharedHeap(), 0, env_size(envb));
        if (env)
            env_copy(env, envb);
    }
    STARTUPINFOA *sic = p && si ? si_copy(si) : NULL;
    if (!p || !env || (si && !sic) || strlen(path) >= sizeof p->path || vcall(W98RW_AS_CREATE, &as)) {
        if (p && env && env_own)
            HeapFree(W98RW_SharedHeap(), 0, env);
        if (sic)
            HeapFree(W98RW_SharedHeap(), 0, sic);
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    }
    memset(p, 0, sizeof *p);
    p->state = P_RUN;
    p->as = as;
    p->as_live = 1;
    p->pid = 0x100000 | (++gen & 0xFFF) << 8 | (u32)(p - procs);
    p->exit_code = STILL_ACTIVE;
    p->parent = me->pid;
    p->start_ms = GetTickCount();
    p->error_mode = me->error_mode;     /* inherited, as SetErrorMode says */
    dbg_spawned(p, me);                 /* DEBUG_PROCESS: its debugger's too */
    for (u32 i = 0; i < 3; i++) {
        /* inherited: the same handles, or those CreateProcess was given
         * (STARTF_USESTDHANDLES). A pipe's end gets a handle of the
         * child's own, so that the parent may close its copy and the
         * pipe ends when the child does (a reader sees the end). */
        HANDLE h = spawn_std_set ? spawn_std[i] : me->std_h[i];
        if (pipe_is(h) || (spawn_std_dup && con_obj(h) < 0)) {
            HANDLE d = h_dup(h, p);
            if (d)
                h = d;
        }
        p->std_h[i] = h;
    }
    p->env = env;
    p->si = sic;
    if (sic) {
        p->si_left = sic->dwFlags & (STARTF_USEPOSITION | STARTF_USESIZE | STARTF_USESHOWWINDOW);
        if (spawn_std_set) {            /* its own handles, not the parent's */
            sic->hStdInput = p->std_h[0];
            sic->hStdOutput = p->std_h[1];
            sic->hStdError = p->std_h[2];
        }
    }
    if (!me->cwd[0] && cwd_owner == me)
        cwd_read(me);
    strcpy_(p->cwd, me->cwd);      /* starts in its parent's directory */
    strcpy_(p->lcwd, me->lcwd);
    strcpy_(p->lcwd_of, me->lcwd_of);
    p->env_own = (u8)env_own;
    strcpy_(p->path, path);
    u32 n = strlen(cmd);
    if (n >= sizeof p->cmdline)
        n = sizeof p->cmdline - 1;
    memcpy(p->cmdline, cmd, n);
    p->cmdline[n] = 0;
    struct thread *t = !inherit || heirs_new(p) ? thread_new(p) : NULL;
    u32 *sp = p->kstack + sizeof p->kstack / 4;
    *--sp = 0;                          /* child_boot's return address */
    if (!t || !thread_start(t, child_boot, sp, as)) {
        if (t)
            thread_drop(t);
        heirs_end(p);
        k32_vcall1(W98RW_AS_FREE, as);
        spawn_free(p);
        p->state = P_FREE;
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    }
    dbg("k32: process %x for %s, address space %u\n", p->pid, path, as);
    return p;
}

/* What shared DLL m wants called when a process ends, 0 if nothing: looked
 * up once. USER32's name differs, since it goes first. */
static u32 end_fn(struct module *m)
{
    if (!m->end_known) {
        m->end_known = 1;
        m->end_first = !stricmp_(m->name, "USER32.DLL");
        m->end_fn = pe_export(m, m->end_first ? "W98RW_UserProcessEnd" : "W98RW_ProcessEnd", 0);
    }
    return m->end_fn;
}

/* A process is about to end, in a call its own code made (wait:
 * K32_WAITS()): the code of the shared DLLs that proc_end runs is brought
 * in now, while the others may run during the read. Nothing is held or
 * changed yet: the thread may be ended here. The addresses are taken
 * first, since a DLL may go meanwhile (the kernel skips what is not there). */
#define PROCESS_END_PAGES 2             /* w32/lib/mini.h */
void end_ahead(u32 wait)
{
    u32 at[8], n = 0;
    if (!wait || !have_vendor || !pe_file_pages())
        return;
    for (struct module *m = shared_mods; m && n < 8; m = m->next)
        if (end_fn(m))
            at[n++] = m->end_fn & ~0xFFFu;
    while (n--) {
        u32 b = at[n], c = PROCESS_END_PAGES;
        k32_vcall(W98RW_FMAP_TOUCH | wait, &b, &c, NULL, NULL, NULL);
    }
}

/* For the shared DLLs (w32/lib/ahead.h), in a call the program's own code
 * made, before anything is held or changed: the same for n pages of the
 * DLL's from the one that holds p on. */
EXPORT void WINAPI W98RW_CodeAhead(const void *p, DWORD n)
{
    u32 b = (u32)p & ~0xFFFu, c = n;
    if (have_vendor && !cur->loader.OwningThread && pe_file_pages())
        k32_vcall(W98RW_FMAP_TOUCH | KIO_MAYWAIT, &b, &c, NULL, NULL, NULL);
}

static void proc_end(struct proc *p, u32 code)
{
    /* USER32 destroys its windows first, while the DLLs are attached;
     * then the other shared DLLs that keep per-process state (WINMM's devices) */
    for (int first = 1; first >= 0; first--)
        for (struct module *m = shared_mods; m; m = m->next)
            if (end_fn(m) && m->end_first == first && (first || m->attached))
                ((void (WINAPI *)(DWORD))m->end_fn)(p->pid);
    pe_release_shared(p);
    api_proc_end(p);
    p->exit_code = code;
    p->state = P_DONE;
    obj_wake();                         /* its handle is signalled now */
    spawn_free(p);
    k32_reap_due = 1;
    dbg("k32: process %x ends with %u\n", p->pid, code);
}

/* The running process (not the first) ends with all its threads */
void proc_exit(u32 code)
{
    struct proc *me = cur;
    if (me == procs)
        k32_exit_to_dos(code & 0xFF);
    dbg_process_exit(code);             /* its debugger, while its threads are still there */
    me->ending = 1;
    thread_kill_others(me, code);
    proc_end(me, code);
    dbg_thread_gone(k32_self());        /* the processes it debugged end too */
    thread_leave(code);
}

/* proc_exit itself faulted: what it has not given back stays, but the
 * process is over for those who wait for it, and the others go on */
void proc_abandon(u32 code)
{
    struct proc *me = cur;
    if (me == procs)
        k32_exit_to_dos(code & 0xFF);
    thread_stop_others(me, code);
    me->exit_code = code;
    me->state = P_DONE;
    thread_leave(code);
}

/* TerminateProcess on another process: it never runs again */
void proc_kill(struct proc *p, u32 code)
{
    if (p == cur)
        proc_exit(code);
    if (p->state != P_RUN || p == procs)
        return;
    dbg_process_killed(p, code);
    thread_kill_others(p, code);
    proc_end(p, code);
    proc_reap();
}

void proc_release(struct proc *p)
{
    if (p->refs)
        p->refs--;
    if (!p->refs && p->state == P_DONE && !p->as_live)
        p->state = P_FREE;
}

/* a process with this id has not ended */
int k32_proc_alive(u32 pid) { return proc_by_pid(pid) != NULL; }
