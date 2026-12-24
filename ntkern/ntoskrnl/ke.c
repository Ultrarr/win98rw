/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel core for WDM drivers (docs/WDM.md): IRQL, spin locks,
 * dispatcher objects and waits, threads, DPCs, timers, interrupts and
 * time. Written from the Windows DDK documentation of these functions.
 *
 * One processor, and ring 0 runs with interrupts off, so a spin lock only
 * raises the IRQL and an IRQL above DISPATCH_LEVEL is "interrupts off".
 *
 * Threads (PsCreateSystemThread, the worker thread of work items) are our
 * own and cooperative: each has a stack, runs until it waits and is
 * resumed by the scheduler (ke_run_threads) when what it waits for is
 * there. The scheduler runs when NTOSKRNL is entered from the kernel and
 * waits there, after an interrupt and on each timer tick. Whoever called
 * NTOSKRNL from the kernel (the boot, a Win32 program's DeviceIoControl)
 * is "thread 0" (ntk_sys0): when it waits, it lets the threads, DPCs and
 * timers run and rests the processor with interrupts on until its
 * objects are signalled. Our design. */
#include "ntk.h"

struct _KTHREAD ntk_sys0;
struct _EPROCESS ntk_system_process = { .name = "System" };
int ntk_depth;

/* The processor control region, as x86 Windows lays it out: FS points
 * at it while drivers run, since their compilers reach fs:[0] (the SEH
 * frames of __try), fs:[24h] (the IRQL) and fs:[124h] (the thread). */
UCHAR ntk_pcr[0x1000] __attribute__((aligned(16)));
static USHORT pcr_sel;

USHORT ntk_fs_enter(void)
{
    USHORT o;
    __asm__ volatile("movw %%fs, %0" : "=r"(o));
    if (pcr_sel)
        __asm__ volatile("movw %0, %%fs" :: "r"(pcr_sel) : "memory");
    return o;
}

void ntk_fs_leave(USHORT o) { __asm__ volatile("movw %0, %%fs" :: "r"(o) : "memory"); }

static struct _KTHREAD *threads;
static ULONG sched_esp;
static int in_sched, in_dpc, in_isr;
static LIST_ENTRY dpc_queue;
static LIST_ENTRY timer_list;
static int fast_count;
static ULONGLONG boot_systime;          /* 100 ns since 1601 at boot */

#define STACK_SIZE (16 * 1024)
#define NO_DUE (~0ULL)

/* ------------------------------------------------------------- time */

ULONGLONG ke_time(void)
{
    ULONGLONG c = kapi->counts();
    /* 1193182 counts a second: 100 ns = c * 10^7 / 1193182 */
    return c / 1193182ULL * 10000000ULL + (c % 1193182ULL) * 10000000ULL / 1193182ULL;
}

static int bcd(int v) { return (v & 15) + (v >> 4) * 10; }

static int cmos(int r)
{
    __asm__ volatile("outb %b0, $0x70" :: "a"(r));
    unsigned char v;
    __asm__ volatile("inb $0x71, %0" : "=a"(v));
    return v;
}

/* The RTC's time (local time, as DOS keeps it) as the system time. */
static void read_rtc(void)
{
    for (int i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++)
        ;
    int s = cmos(0), mi = cmos(2), h = cmos(4), d = cmos(7), mo = cmos(8), y = cmos(9), b = cmos(0x0B);
    int cent = cmos(0x32);
    if (!(b & 4)) {
        s = bcd(s); mi = bcd(mi); h = bcd(h & 0x7F); d = bcd(d); mo = bcd(mo); y = bcd(y);
        cent = bcd(cent);
    }
    if (cent < 19 || cent > 21)
        cent = y < 80 ? 20 : 19;
    TIME_FIELDS tf = { (CSHORT)(cent * 100 + y), (CSHORT)mo, (CSHORT)d, (CSHORT)h, (CSHORT)mi, (CSHORT)s, 0, 0 };
    LARGE_INTEGER t;
    if (RtlTimeFieldsToTime(&tf, &t))
        boot_systime = (ULONGLONG)t.QuadPart;
}

VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER t) { t->QuadPart = (LONGLONG)(boot_systime + ke_time()); }
ULONGLONG NTAPI KeQueryInterruptTime(void) { return ke_time(); }
ULONG NTAPI KeQueryTimeIncrement(void) { return 100000; }   /* 10 ms, in 100 ns */
VOID NTAPI KeQueryTickCountW98(PLARGE_INTEGER t) { t->QuadPart = (LONGLONG)(ke_time() / 100000); }

/* x86 drivers read the tick count from this exported variable (ntoskrnl.def) */
volatile KSYSTEM_TIME KeTickCountW98;

static void update_tick_count(void)
{
    ULONGLONG t = ke_time() / 100000;
    KeTickCountW98.High2Time = (LONG)(t >> 32);
    KeTickCountW98.LowPart = (ULONG)t;
    KeTickCountW98.High1Time = (LONG)(t >> 32);
}

LARGE_INTEGER NTAPI KeQueryPerformanceCounter(PLARGE_INTEGER freq)
{
    LARGE_INTEGER r;
    if (freq)
        freq->QuadPart = 1193182;
    r.QuadPart = (LONGLONG)kapi->counts();
    return r;
}

VOID NTAPI ExSystemTimeToLocalTime(PLARGE_INTEGER s, PLARGE_INTEGER l) { *l = *s; }  /* the RTC is local */
VOID NTAPI ExLocalTimeToSystemTime(PLARGE_INTEGER l, PLARGE_INTEGER s) { *s = *l; }

/* A wait's timeout as an absolute interrupt time. */
static ULONGLONG due_of(const LARGE_INTEGER *timeout)
{
    if (!timeout)
        return NO_DUE;
    if (timeout->QuadPart < 0)
        return ke_time() + (ULONGLONG)(-timeout->QuadPart);
    /* absolute system time */
    ULONGLONG now = boot_systime + ke_time();
    return (ULONGLONG)timeout->QuadPart <= now ? ke_time() : ke_time() + ((ULONGLONG)timeout->QuadPart - now);
}

/* ------------------------------------------------------------- IRQL */

KIRQL NTAPI KeGetCurrentIrql(void) { return ntk_irql; }

static void lower_to(KIRQL n)
{
    ntk_irql = n;
    if (n < DISPATCH_LEVEL && !in_isr && !in_dpc && !IsListEmpty(&dpc_queue))
        ke_drain_dpcs();
}

KIRQL FASTCALL KfRaiseIrql(KIRQL n)
{
    KIRQL o = ntk_irql;
    if (n < o)
        kapi->panic("ntoskrnl: KfRaiseIrql from %u to %u\n", o, n);
    ntk_irql = n;
    return o;
}

VOID FASTCALL KfLowerIrql(KIRQL n)
{
    if (n > ntk_irql)
        kapi->panic("ntoskrnl: KfLowerIrql from %u to %u\n", ntk_irql, n);
    lower_to(n);
}

/* the stdcall forms Windows 2000 and later export */
VOID NTAPI KeRaiseIrqlW98(KIRQL n, PKIRQL o) { *o = KfRaiseIrql(n); }
VOID NTAPI KeLowerIrqlW98(KIRQL n) { KfLowerIrql(n); }
KIRQL NTAPI KeRaiseIrqlToDpcLevel(void) { return KfRaiseIrql(DISPATCH_LEVEL); }
KIRQL NTAPI KeRaiseIrqlToSynchLevel(void) { return KfRaiseIrql(DISPATCH_LEVEL); }

KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK l) { (void)l; return KfRaiseIrql(DISPATCH_LEVEL); }
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK l, KIRQL o) { (void)l; KfLowerIrql(o); }
VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK l) { (void)l; }
VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK l) { (void)l; }
VOID NTAPI KeAcquireSpinLockAtDpcLevelW98(PKSPIN_LOCK l) { (void)l; }
VOID NTAPI KeReleaseSpinLockFromDpcLevelW98(PKSPIN_LOCK l) { (void)l; }
VOID NTAPI KeAcquireSpinLockW98(PKSPIN_LOCK l, PKIRQL o) { (void)l; *o = KfRaiseIrql(DISPATCH_LEVEL); }
KIRQL NTAPI KeAcquireSpinLockRaiseToDpc(PKSPIN_LOCK l) { (void)l; return KfRaiseIrql(DISPATCH_LEVEL); }
VOID NTAPI KeReleaseSpinLockW98(PKSPIN_LOCK l, KIRQL o) { (void)l; KfLowerIrql(o); }
VOID NTAPI KeInitializeSpinLockW98(PKSPIN_LOCK l) { *l = 0; }
BOOLEAN FASTCALL KeTestSpinLock(PKSPIN_LOCK l) { (void)l; return TRUE; }
VOID FASTCALL KeAcquireInStackQueuedSpinLock(PKSPIN_LOCK l, PKLOCK_QUEUE_HANDLE h)
{
    h->LockQueue.Lock = l;
    h->OldIrql = KfRaiseIrql(DISPATCH_LEVEL);
}
VOID FASTCALL KeReleaseInStackQueuedSpinLock(PKLOCK_QUEUE_HANDLE h) { KfLowerIrql(h->OldIrql); }
VOID FASTCALL KeAcquireInStackQueuedSpinLockAtDpcLevel(PKSPIN_LOCK l, PKLOCK_QUEUE_HANDLE h) { h->LockQueue.Lock = l; }
VOID FASTCALL KeReleaseInStackQueuedSpinLockFromDpcLevel(PKLOCK_QUEUE_HANDLE h) { (void)h; }

/* ------------------------------------------------------ dispatcher objects */

/* DISPATCHER_HEADER.Type */
#define T_NOTIF_EVENT 0
#define T_SYNC_EVENT 1
#define T_MUTANT 2
#define T_PROCESS 3
#define T_QUEUE 4
#define T_SEMAPHORE 5
#define T_THREAD 6
#define T_NOTIF_TIMER 8
#define T_SYNC_TIMER 9

static void init_header(DISPATCHER_HEADER *h, UCHAR type, UCHAR size, LONG state)
{
    h->Type = type;
    h->Size = size;
    h->SignalState = state;
    InitializeListHead(&h->WaitListHead);
}

static int signalled(DISPATCHER_HEADER *h)
{
    if (h->Type == T_MUTANT)
        return h->SignalState > 0 || ((PKMUTANT)h)->OwnerThread == ntk_cur;
    return h->SignalState > 0;
}

static void satisfy(DISPATCHER_HEADER *h)
{
    switch (h->Type) {
    case T_SYNC_EVENT:
    case T_SYNC_TIMER:
        h->SignalState = 0;
        break;
    case T_SEMAPHORE:
        h->SignalState--;
        break;
    case T_MUTANT: {
        PKMUTANT m = (PKMUTANT)h;
        h->SignalState--;
        m->OwnerThread = ntk_cur;
        break;
    }
    }
}

/* -1, or the index of the object that ends the wait (0 for WaitAll),
 * the objects then taken */
static int try_wait(ULONG n, PVOID *objs, WAIT_TYPE type, int take)
{
    if (type == WaitAll) {
        for (ULONG i = 0; i < n; i++)
            if (!signalled(objs[i]))
                return -1;
        if (take)
            for (ULONG i = 0; i < n; i++)
                satisfy(objs[i]);
        return 0;
    }
    for (ULONG i = 0; i < n; i++)
        if (signalled(objs[i])) {
            if (take)
                satisfy(objs[i]);
            return (int)i;
        }
    return -1;
}

static void sched_yield(void);

/* lets the others run until the wait is satisfied (try_wait's result) or
 * its time is up (-1); with no objects, just until then */
static int wait_until(ULONG n, PVOID *objs, WAIT_TYPE type, ULONGLONG due)
{
    int r;
    if (due != NO_DUE)
        ke_fast(1);
    for (;;) {
        struct _KTHREAD *t = ntk_cur;
        if (t != &ntk_sys0) {
            t->state = TH_WAIT;
            t->wcount = n;
            t->wobjs = objs;
            t->wtype = type;
            t->wdue = due;
            sched_yield();
            t->state = TH_READY;
        } else {
            ke_service();
        }
        r = try_wait(n, objs, type, 1);
        if (r >= 0 || (due != NO_DUE && ke_time() >= due))
            break;
        if (t == &ntk_sys0)
            kapi->idle();       /* interrupts on until the next one */
    }
    if (due != NO_DUE)
        ke_fast(0);
    return r;
}

NTSTATUS NTAPI KeWaitForMultipleObjects(ULONG n, PVOID objs[], WAIT_TYPE type, KWAIT_REASON reason,
                                        KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout,
                                        PKWAIT_BLOCK blocks)
{
    (void)reason; (void)mode; (void)alertable; (void)blocks;
    ULONGLONG due = due_of(timeout);
    int r = try_wait(n, objs, type, 1);
    if (r >= 0)
        return STATUS_WAIT_0 + r;
    if (due != NO_DUE && ke_time() >= due)
        return STATUS_TIMEOUT;
    if (ntk_irql >= DISPATCH_LEVEL && ntk_cur == &ntk_sys0 && (in_isr || in_dpc))
        kapi->panic("ntoskrnl: a wait at DISPATCH_LEVEL\n");
    r = wait_until(n, objs, type, due);
    return r >= 0 ? STATUS_WAIT_0 + r : STATUS_TIMEOUT;
}

NTSTATUS NTAPI KeWaitForSingleObject(PVOID obj, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                                     BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    return KeWaitForMultipleObjects(1, &obj, WaitAny, reason, mode, alertable, timeout, NULL);
}

NTSTATUS NTAPI KeWaitForMutexObjectW98(PRKMUTEX m, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                                    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    return KeWaitForSingleObject(m, reason, mode, alertable, timeout);
}

NTSTATUS NTAPI KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    (void)mode; (void)alertable;
    ULONGLONG due = due_of(interval);
    if (due != NO_DUE)
        wait_until(0, NULL, WaitAny, due);
    return STATUS_SUCCESS;
}

/* events */
VOID NTAPI KeInitializeEvent(PRKEVENT e, EVENT_TYPE type, BOOLEAN state)
{
    init_header(&e->Header, type == NotificationEvent ? T_NOTIF_EVENT : T_SYNC_EVENT,
                sizeof(KEVENT) / sizeof(ULONG), state ? 1 : 0);
}

LONG NTAPI KeSetEvent(PRKEVENT e, KPRIORITY incr, BOOLEAN wait)
{
    (void)incr; (void)wait;
    LONG o = e->Header.SignalState;
    e->Header.SignalState = 1;
    return o;
}

LONG NTAPI KeResetEvent(PRKEVENT e)
{
    LONG o = e->Header.SignalState;
    e->Header.SignalState = 0;
    return o;
}

VOID NTAPI KeClearEvent(PRKEVENT e) { e->Header.SignalState = 0; }
LONG NTAPI KeReadStateEvent(PRKEVENT e) { return e->Header.SignalState; }
LONG NTAPI KePulseEvent(PRKEVENT e, KPRIORITY incr, BOOLEAN wait)
{
    (void)incr; (void)wait;
    LONG o = e->Header.SignalState;
    e->Header.SignalState = 0;          /* nobody waits while this runs */
    return o;
}

/* semaphores */
VOID NTAPI KeInitializeSemaphore(PRKSEMAPHORE s, LONG count, LONG limit)
{
    init_header(&s->Header, T_SEMAPHORE, sizeof(KSEMAPHORE) / sizeof(ULONG), count);
    s->Limit = limit;
}

LONG NTAPI KeReleaseSemaphore(PRKSEMAPHORE s, KPRIORITY incr, LONG adj, BOOLEAN wait)
{
    (void)incr; (void)wait;
    LONG o = s->Header.SignalState;
    if (o + adj > s->Limit || o + adj < o) {
        ExRaiseStatus(STATUS_SEMAPHORE_LIMIT_EXCEEDED);
        return o;
    }
    s->Header.SignalState = o + adj;
    return o;
}

LONG NTAPI KeReadStateSemaphore(PRKSEMAPHORE s) { return s->Header.SignalState; }

/* mutexes */
VOID NTAPI KeInitializeMutex(PRKMUTEX m, ULONG level)
{
    (void)level;
    init_header(&m->Header, T_MUTANT, sizeof(KMUTEX) / sizeof(ULONG), 1);
    m->OwnerThread = NULL;
    m->Abandoned = FALSE;
    m->ApcDisable = 1;
}

LONG NTAPI KeReleaseMutex(PRKMUTEX m, BOOLEAN wait)
{
    (void)wait;
    LONG o = m->Header.SignalState;
    if (m->OwnerThread != ntk_cur && o <= 0)
        ntk_log("ntoskrnl: KeReleaseMutex %p by a thread that does not own it\n", m);
    if (++m->Header.SignalState == 1)
        m->OwnerThread = NULL;
    return o;
}

LONG NTAPI KeReadStateMutex(PRKMUTEX m) { return m->Header.SignalState; }

/* ------------------------------------------------------------- DPCs */

VOID NTAPI KeInitializeDpc(PRKDPC d, PKDEFERRED_ROUTINE fn, PVOID ctx)
{
    d->Type = 19;               /* DpcObject */
    d->Importance = MediumImportance;
    d->Number = 0;
    d->DeferredRoutine = fn;
    d->DeferredContext = ctx;
    d->DpcData = NULL;
    d->DpcListEntry.Flink = d->DpcListEntry.Blink = NULL;
}

VOID NTAPI KeInitializeThreadedDpc(PRKDPC d, PKDEFERRED_ROUTINE fn, PVOID ctx) { KeInitializeDpc(d, fn, ctx); }
VOID NTAPI KeSetImportanceDpc(PRKDPC d, KDPC_IMPORTANCE i) { d->Importance = (UCHAR)i; }
VOID NTAPI KeSetTargetProcessorDpc(PRKDPC d, CCHAR n) { (void)d; (void)n; }

BOOLEAN NTAPI KeInsertQueueDpc(PRKDPC d, PVOID a1, PVOID a2)
{
    if (d->DpcData)
        return FALSE;
    d->SystemArgument1 = a1;
    d->SystemArgument2 = a2;
    d->DpcData = &dpc_queue;
    if (d->Importance == HighImportance)
        InsertHeadList(&dpc_queue, &d->DpcListEntry);
    else
        InsertTailList(&dpc_queue, &d->DpcListEntry);
    if (ntk_irql < DISPATCH_LEVEL && !in_isr && !in_dpc)
        ke_drain_dpcs();
    return TRUE;
}

BOOLEAN NTAPI KeRemoveQueueDpc(PRKDPC d)
{
    if (!d->DpcData)
        return FALSE;
    RemoveEntryList(&d->DpcListEntry);
    d->DpcData = NULL;
    return TRUE;
}

VOID NTAPI KeFlushQueuedDpcs(void)
{
    if (ntk_irql < DISPATCH_LEVEL && !in_dpc)
        ke_drain_dpcs();
}

void ke_drain_dpcs(void)
{
    if (in_dpc)
        return;
    in_dpc = 1;
    KIRQL o = ntk_irql;
    while (!IsListEmpty(&dpc_queue)) {
        PLIST_ENTRY e = RemoveHeadList(&dpc_queue);
        PKDPC d = CONTAINING_RECORD(e, KDPC, DpcListEntry);
        d->DpcData = NULL;
        ntk_irql = DISPATCH_LEVEL;
        d->DeferredRoutine(d, d->DeferredContext, d->SystemArgument1, d->SystemArgument2);
        if (ntk_irql != DISPATCH_LEVEL)
            ntk_log("ntoskrnl: DPC %p returned at IRQL %u\n", d->DeferredRoutine, ntk_irql);
    }
    ntk_irql = o;
    in_dpc = 0;
}

/* ------------------------------------------------------------- timers */

static ULONG armed;

void ke_fast(int on)
{
    int was = fast_count > 0;
    fast_count += on ? 1 : -1;
    if (fast_count < 0)
        fast_count = 0;
    if ((fast_count > 0) != was)
        kapi->set_tick(ke_tick, fast_count > 0 ? 1000 : 0);
}

VOID NTAPI KeInitializeTimerEx(PKTIMER t, TIMER_TYPE type)
{
    init_header(&t->Header, type == NotificationTimer ? T_NOTIF_TIMER : T_SYNC_TIMER,
                sizeof(KTIMER) / sizeof(ULONG), 0);
    t->DueTime.QuadPart = 0;
    t->TimerListEntry.Flink = t->TimerListEntry.Blink = NULL;
    t->Dpc = NULL;
    t->Period = 0;
}

VOID NTAPI KeInitializeTimer(PKTIMER t) { KeInitializeTimerEx(t, NotificationTimer); }

BOOLEAN NTAPI KeCancelTimer(PKTIMER t)
{
    if (!t->TimerListEntry.Flink)
        return FALSE;
    RemoveEntryList(&t->TimerListEntry);
    t->TimerListEntry.Flink = t->TimerListEntry.Blink = NULL;
    if (!--armed)
        ke_fast(0);
    return TRUE;
}

BOOLEAN NTAPI KeSetTimerEx(PKTIMER t, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    BOOLEAN was = KeCancelTimer(t);
    t->DueTime.QuadPart = due_of(&due);
    t->Period = (ULONG)period;
    t->Dpc = dpc;
    t->Header.SignalState = 0;
    InsertTailList(&timer_list, &t->TimerListEntry);
    if (!armed++)
        ke_fast(1);
    return was;
}

BOOLEAN NTAPI KeSetTimer(PKTIMER t, LARGE_INTEGER due, PKDPC dpc) { return KeSetTimerEx(t, due, 0, dpc); }
BOOLEAN NTAPI KeReadStateTimer(PKTIMER t) { return t->Header.SignalState > 0; }

static void run_timers(void)
{
    ULONGLONG now = ke_time();
    PLIST_ENTRY e = timer_list.Flink;
    while (e != &timer_list) {
        PKTIMER t = CONTAINING_RECORD(e, KTIMER, TimerListEntry);
        e = e->Flink;
        if (t->DueTime.QuadPart > now)
            continue;
        RemoveEntryList(&t->TimerListEntry);
        t->TimerListEntry.Flink = t->TimerListEntry.Blink = NULL;
        armed--;
        t->Header.SignalState = 1;
        ULONGLONG due = t->DueTime.QuadPart;
        if (t->Period) {
            ULONGLONG p = (ULONGLONG)t->Period * 10000;
            t->DueTime.QuadPart = due + p > now ? due + p : now + p;
            InsertTailList(&timer_list, &t->TimerListEntry);
            armed++;
        }
        if (t->Dpc)
            KeInsertQueueDpc(t->Dpc, (PVOID)(ULONG)due, (PVOID)(ULONG)(due >> 32));
    }
}

/* --------------------------------------------------------- threads */

static void __attribute__((naked, used)) ke_switch(ULONG *save, ULONG to)
{
    (void)save; (void)to;
    __asm__ volatile(
        "movl 4(%esp), %eax\n\t"
        "movl 8(%esp), %edx\n\t"
        "pushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\t"
        "movl %esp, (%eax)\n\t"
        "movl %edx, %esp\n\t"
        "popl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\t"
        "ret");
}

static void sched_yield(void)
{
    if (ntk_cur == &ntk_sys0)
        return;
    ke_switch(&ntk_cur->esp, sched_esp);
}

static void __attribute__((noreturn)) thread_end(NTSTATUS st)
{
    struct _KTHREAD *t = ntk_cur;
    t->exit = st;
    t->state = TH_DONE;
    t->Header.SignalState = 1;
    ke_switch(&t->esp, sched_esp);
    for (;;)
        ;
}

static void __attribute__((noreturn, used)) thread_start(void)
{
    struct _KTHREAD *t = ntk_cur;
    ntk_irql = PASSIVE_LEVEL;
    t->start(t->ctx);
    thread_end(STATUS_SUCCESS);
}

static ULONG next_tid = 8;

NTSTATUS ke_create_thread(PKSTART_ROUTINE start, PVOID ctx, struct _KTHREAD **out)
{
    struct _KTHREAD *t = ob_create(OBT_THREAD, sizeof(struct _ETHREAD), NULL);
    if (!t)
        return STATUS_INSUFFICIENT_RESOURCES;
    t->stack = pool_alloc(STACK_SIZE);
    if (!t->stack) {
        ObDereferenceObject(t);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    init_header(&t->Header, T_THREAD, sizeof(struct _ETHREAD) / sizeof(ULONG), 0);
    t->start = start;
    t->ctx = ctx;
    t->state = TH_READY;
    t->system = TRUE;
    t->wdue = NO_DUE;
    t->exlist = 0xFFFFFFFFu;
    t->cid.UniqueProcess = (HANDLE)4;
    t->cid.UniqueThread = (HANDLE)(ULONG_PTR)next_tid;
    next_tid += 4;
    ULONG *sp = (ULONG *)((char *)t->stack + STACK_SIZE);
    *--sp = 0;                          /* thread_start's return address */
    *--sp = (ULONG)thread_start;
    for (int i = 0; i < 4; i++)
        *--sp = 0;                      /* ebp, ebx, esi, edi */
    t->esp = (ULONG)sp;
    ObReferenceObject(t);               /* the list's */
    t->next = threads;
    threads = t;
    if (out)
        *out = t;
    else
        ObDereferenceObject(t);
    return STATUS_SUCCESS;
}

static int can_run(struct _KTHREAD *t)
{
    if (t->state == TH_READY)
        return 1;
    if (t->state != TH_WAIT)
        return 0;
    if (t->wdue != NO_DUE && ke_time() >= t->wdue)
        return 1;
    struct _KTHREAD *o = ntk_cur;
    ntk_cur = t;                        /* a mutex it owns counts as signalled */
    int r = t->wcount && try_wait(t->wcount, t->wobjs, t->wtype, 0) >= 0;
    ntk_cur = o;
    return r;
}

static void ke_run_threads(void)
{
    if (ntk_cur != &ntk_sys0 || in_sched || in_isr || in_dpc || ntk_irql >= DISPATCH_LEVEL)
        return;
    in_sched = 1;
    for (int round = 0; round < 16; round++) {
        int ran = 0;
        for (struct _KTHREAD *t = threads; t; t = t->next) {
            if (!can_run(t))
                continue;
            ULONG ex = PCR_U32(PCR_EXCEPTION_LIST);   /* each thread has its SEH chain */
            PCR_U32(PCR_EXCEPTION_LIST) = t->exlist;
            ntk_cur = t;
            ke_switch(&sched_esp, t->esp);
            t->exlist = PCR_U32(PCR_EXCEPTION_LIST);
            PCR_U32(PCR_EXCEPTION_LIST) = ex;
            ntk_cur = &ntk_sys0;
            ntk_irql = PASSIVE_LEVEL;
            ran = 1;
            run_timers();
            ke_drain_dpcs();
        }
        if (!ran)
            break;
    }
    /* ended threads: their stacks go, the objects when nobody holds them */
    for (struct _KTHREAD **p = &threads; *p;) {
        struct _KTHREAD *t = *p;
        if (t->state == TH_DONE) {
            *p = t->next;
            pool_free(t->stack);
            t->stack = NULL;
            ObDereferenceObject(t);
        } else {
            p = &t->next;
        }
    }
    in_sched = 0;
}

void ke_service(void)
{
    update_tick_count();
    run_timers();
    ke_drain_dpcs();
    ke_run_threads();
}

PKTHREAD NTAPI KeGetCurrentThread(void) { return ntk_cur; }
PETHREAD NTAPI PsGetCurrentThreadW98(void) { return (PETHREAD)ntk_cur; }
KPRIORITY NTAPI KeQueryPriorityThread(PKTHREAD t) { return t->prio; }
KPRIORITY NTAPI KeSetPriorityThread(PKTHREAD t, KPRIORITY p) { KPRIORITY o = t->prio; t->prio = p; return o; }
LONG NTAPI KeSetBasePriorityThread(PKTHREAD t, LONG p) { (void)t; (void)p; return 0; }
VOID NTAPI KeEnterCriticalRegion(void) { ntk_cur->crit++; }
VOID NTAPI KeLeaveCriticalRegion(void) { ntk_cur->crit--; }
BOOLEAN NTAPI KeAreApcsDisabled(void) { return ntk_cur->crit > 0 || ntk_irql >= APC_LEVEL; }
VOID NTAPI KeEnterGuardedRegion(void) { ntk_cur->crit++; }
VOID NTAPI KeLeaveGuardedRegion(void) { ntk_cur->crit--; }
ULONG NTAPI KeGetCurrentProcessorNumberW98(void) { return 0; }
ULONG NTAPI KeGetCurrentProcessorNumberExW98(PVOID n) { if (n) memset(n, 0, 8); return 0; }
KAFFINITY NTAPI KeQueryActiveProcessors(void) { return 1; }
ULONG NTAPI KeQueryActiveProcessorCount(PKAFFINITY a) { if (a) *a = 1; return 1; }
VOID NTAPI KeSetSystemAffinityThread(KAFFINITY a) { (void)a; }
VOID NTAPI KeRevertToUserAffinityThread(void) {}
CCHAR KeNumberProcessorsW98 = 1;  /* exported as KeNumberProcessors */

NTSTATUS NTAPI PsCreateSystemThread(PHANDLE h, ULONG access, POBJECT_ATTRIBUTES attr, HANDLE proc,
                                    PCLIENT_ID cid, PKSTART_ROUTINE start, PVOID ctx)
{
    (void)access; (void)attr; (void)proc;
    struct _KTHREAD *t;
    NTSTATUS st = ke_create_thread(start, ctx, &t);
    if (st)
        return st;
    if (cid)
        *cid = t->cid;
    *h = ob_handle(t, OBT_THREAD);
    ObDereferenceObject(t);
    return *h ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI PsTerminateSystemThread(NTSTATUS st)
{
    if (ntk_cur == &ntk_sys0)
        return STATUS_INVALID_PARAMETER;
    thread_end(st);
}

HANDLE NTAPI PsGetCurrentThreadId(void) { return ntk_cur->cid.UniqueThread; }
HANDLE NTAPI PsGetCurrentProcessId(void) { return (HANDLE)4; }
HANDLE NTAPI PsGetThreadId(PETHREAD t) { return ((struct _KTHREAD *)t)->cid.UniqueThread; }
HANDLE NTAPI PsGetThreadProcessId(PETHREAD t) { (void)t; return (HANDLE)4; }
BOOLEAN NTAPI PsIsSystemThread(PETHREAD t) { return ((struct _KTHREAD *)t)->system; }
PEPROCESS NTAPI IoGetCurrentProcess(void) { return &ntk_system_process; }
PEPROCESS NTAPI PsGetCurrentProcessW98(void) { return &ntk_system_process; }
HANDLE NTAPI PsGetProcessId(PEPROCESS p) { (void)p; return (HANDLE)4; }
PEPROCESS PsInitialSystemProcess = &ntk_system_process;
KPROCESSOR_MODE NTAPI ExGetPreviousMode(void) { return ntk_cur->previous_mode; }
KPROCESSOR_MODE NTAPI KeGetPreviousMode(void) { return ntk_cur->previous_mode; }

/* Windows 98 is version 4.10 to drivers; IoIsWdmVersionAvailable says 1.0 */
BOOLEAN NTAPI PsGetVersion(PULONG maj, PULONG min, PULONG build, PUNICODE_STRING csd)
{
    if (maj) *maj = 4;
    if (min) *min = 10;
    if (build) *build = 2222;
    if (csd) csd->Length = 0;
    return FALSE;
}

/* the worker thread of work items (IoQueueWorkItem, ExQueueWorkItem) */
struct work { struct work *next; void (*fn)(PVOID); PVOID ctx, code; };   /* code: the driver's routine that fn runs */
static struct work *work_head, *work_tail, *work_now;     /* waiting, and the one that runs */
static KEVENT work_event;
static int worker_up;

static VOID NTAPI worker(PVOID unused)
{
    (void)unused;
    for (;;) {
        KeWaitForSingleObject(&work_event, Executive, KernelMode, FALSE, NULL);
        while (work_head) {
            struct work *w = work_head;
            work_head = w->next;
            if (!work_head)
                work_tail = NULL;
            work_now = w;
            w->fn(w->ctx);
            work_now = NULL;
            pool_free(w);
            if (ntk_irql != PASSIVE_LEVEL) {
                ntk_log("ntoskrnl: a work item returned at IRQL %u\n", ntk_irql);
                ntk_irql = PASSIVE_LEVEL;
            }
        }
    }
}

void ke_queue_work(void (*fn)(PVOID), PVOID ctx, PVOID code)
{
    struct work *w = pool_alloc(sizeof *w);
    if (!w) {
        ntk_log("ntoskrnl: no memory for a work item\n");
        return;
    }
    w->next = NULL;
    w->fn = fn;
    w->ctx = ctx;
    w->code = code;
    if (work_tail)
        work_tail->next = w;
    else
        work_head = w;
    work_tail = w;
    if (!worker_up) {
        worker_up = 1;
        ke_create_thread(worker, NULL, NULL);
    }
    KeSetEvent(&work_event, 0, FALSE);
}

VOID NTAPI ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)type;
    ke_queue_work((void (*)(PVOID))item->WorkerRoutine, item->Parameter, item->WorkerRoutine);
}

/* ------------------------------------------------------- interrupts */

struct _KINTERRUPT {
    struct _KINTERRUPT *next;
    PKSERVICE_ROUTINE isr;
    PVOID ctx;
    ULONG irq;
    KIRQL irql, sync_irql;
    BOOLEAN shared;
    KINTERRUPT_MODE mode;
    ULONG count;
};

static struct _KINTERRUPT *lines[16];

int ke_isr(uint32_t irq)
{
    int claimed = 0;
    USHORT fs = ntk_fs_enter();
    in_isr++;
    for (struct _KINTERRUPT *i = lines[irq]; i; i = i->next) {
        KIRQL o = ntk_irql;
        ntk_irql = i->sync_irql;
        BOOLEAN r = i->isr(i, i->ctx);
        ntk_irql = o;
        if (r) {
            i->count++;
            claimed = 1;
            if (i->mode == LevelSensitive)
                break;
        }
    }
    in_isr--;
    if (!in_isr && ntk_irql < DISPATCH_LEVEL && !in_dpc) {
        ke_drain_dpcs();
        if (!ntk_depth)
            ke_run_threads();
    }
    ntk_fs_leave(fs);
    return claimed;
}

void ke_tick(void)
{
    if (in_isr || in_dpc || ntk_irql >= DISPATCH_LEVEL)
        return;
    USHORT fs = ntk_fs_enter();
    update_tick_count();
    run_timers();
    ke_drain_dpcs();
    if (!ntk_depth)
        ke_run_threads();
    ntk_fs_leave(fs);
}

/* the IRQ of a translated vector (io.c gives IRQ_BASE + IRQ, as the kernel's IDT) */
static ULONG irq_of_vector(ULONG v) { return v >= 0x50 && v < 0x60 ? v - 0x50 : v; }

NTSTATUS NTAPI IoConnectInterrupt(PKINTERRUPT *out, PKSERVICE_ROUTINE isr, PVOID ctx, PKSPIN_LOCK lock,
                                  ULONG vector, KIRQL irql, KIRQL sync_irql, KINTERRUPT_MODE mode,
                                  BOOLEAN shared, KAFFINITY affinity, BOOLEAN floating_save)
{
    (void)lock; (void)affinity; (void)floating_save;
    ULONG irq = irq_of_vector(vector);
    if (irq > 15 || irq == 2 || irq < 3)
        return STATUS_INVALID_PARAMETER;
    if (lines[irq] && (!shared || !lines[irq]->shared))
        return STATUS_INVALID_PARAMETER;
    struct _KINTERRUPT *i = pool_alloc(sizeof *i);
    if (!i)
        return STATUS_INSUFFICIENT_RESOURCES;
    memset(i, 0, sizeof *i);
    i->isr = isr;
    i->ctx = ctx;
    i->irq = irq;
    i->irql = irql;
    i->sync_irql = sync_irql > irql ? sync_irql : irql;
    i->shared = shared;
    i->mode = mode;
    if (!lines[irq] && !kapi->irq_take(irq, ke_isr)) {
        pool_free(i);
        ntk_log("ntoskrnl: IRQ %u is taken\n", irq);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    i->next = lines[irq];
    lines[irq] = i;
    *out = i;
    if (NTK_TRACE)
        ntk_log("ntoskrnl: IRQ %u connected to %p\n", irq, isr);
    return STATUS_SUCCESS;
}

VOID NTAPI IoDisconnectInterrupt(PKINTERRUPT i)
{
    for (struct _KINTERRUPT **p = &lines[i->irq]; *p; p = &(*p)->next)
        if (*p == i) {
            *p = i->next;
            break;
        }
    if (!lines[i->irq])
        kapi->irq_give(i->irq);
    pool_free(i);
}

KIRQL NTAPI KeAcquireInterruptSpinLock(PKINTERRUPT i)
{
    KIRQL o = ntk_irql;
    if (i->sync_irql > o)
        ntk_irql = i->sync_irql;
    return o;
}

BOOLEAN NTAPI KeSynchronizeExecution(PKINTERRUPT i, PKSYNCHRONIZE_ROUTINE fn, PVOID ctx)
{
    KIRQL o = KeAcquireInterruptSpinLock(i);
    BOOLEAN r = fn(ctx);
    ntk_irql = o;
    return r;
}

VOID NTAPI KeReleaseInterruptSpinLock(PKINTERRUPT i, KIRQL o) { (void)i; ntk_irql = o; }

/* A driver that gives up must stop these itself. If it left one behind,
 * its memory cannot go (io.c, may_unload). */
const char *ke_uses(ULONG base, ULONG size)
{
#define INSIDE(p) ((ULONG)(p) - base < size)
    for (int n = 0; n < 16; n++)
        for (struct _KINTERRUPT *i = lines[n]; i; i = i->next)
            if (INSIDE(i->isr))
                return "an interrupt";
    for (PLIST_ENTRY e = timer_list.Flink; e != &timer_list; e = e->Flink) {
        PKTIMER t = CONTAINING_RECORD(e, KTIMER, TimerListEntry);
        if (INSIDE(t) || INSIDE(t->Dpc) || (t->Dpc && INSIDE(t->Dpc->DeferredRoutine)))
            return "a timer";
    }
    for (PLIST_ENTRY e = dpc_queue.Flink; e != &dpc_queue; e = e->Flink) {
        PKDPC d = CONTAINING_RECORD(e, KDPC, DpcListEntry);
        if (INSIDE(d) || INSIDE(d->DeferredRoutine))
            return "a DPC";
    }
    for (struct _KTHREAD *t = threads; t; t = t->next)
        if (t->state != TH_DONE && INSIDE(t->start))
            return "a thread";
    if (work_now && INSIDE(work_now->code))
        return "a work item";
    for (struct work *w = work_head; w; w = w->next)
        if (INSIDE(w->code))
            return "a work item";
    return NULL;
#undef INSIDE
}

/* ------------------------------------------------------- bug checks */

VOID NTAPI KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    void *ret = __builtin_return_address(0);
    kapi->panic("ntoskrnl: KeBugCheck %x (%x, %x, %x, %x) from %p (%s)\n", code, a, b, c, d, ret, ntk_where(ret));
    for (;;);
}

VOID NTAPI KeBugCheck(ULONG code)
{
    void *ret = __builtin_return_address(0);
    kapi->panic("ntoskrnl: KeBugCheck %x from %p (%s)\n", code, ret, ntk_where(ret));
    for (;;);
}

/* ------------------------------------------------------------ init */

void ke_init(void)
{
    PCR_U32(PCR_EXCEPTION_LIST) = 0xFFFFFFFFu;
    PCR_U32(0x18) = (ULONG)ntk_pcr;             /* NtTib.Self */
    PCR_U32(0x1C) = (ULONG)ntk_pcr;             /* SelfPcr */
    PCR_U32(0x20) = (ULONG)ntk_pcr + 0x120;     /* Prcb */
    *(USHORT *)(ntk_pcr + 0x44) = 1;            /* MajorVersion */
    *(USHORT *)(ntk_pcr + 0x46) = 1;
    PCR_U32(0x48) = 1;                          /* SetMember */
    *(USHORT *)(ntk_pcr + 0x120) = 1;           /* Prcb MinorVersion, MajorVersion */
    *(USHORT *)(ntk_pcr + 0x122) = 1;
    ntk_irql = PASSIVE_LEVEL;
    ntk_cur = &ntk_sys0;
    ntk_sys0.exlist = 0xFFFFFFFFu;
    pcr_sel = kapi->pcr_selector((uint32_t)ntk_pcr, sizeof ntk_pcr - 1);
    InitializeListHead(&dpc_queue);
    InitializeListHead(&timer_list);
    init_header(&ntk_sys0.Header, T_THREAD, sizeof(struct _ETHREAD) / sizeof(ULONG), 0);
    ntk_sys0.state = TH_READY;
    ntk_sys0.system = TRUE;
    ntk_sys0.wdue = NO_DUE;
    ntk_sys0.cid.UniqueProcess = (HANDLE)4;
    ntk_sys0.cid.UniqueThread = (HANDLE)4;
    init_header(&ntk_system_process.Header, T_PROCESS, sizeof(struct _EPROCESS) / sizeof(ULONG), 0);
    KeInitializeEvent(&work_event, SynchronizationEvent, FALSE);
    read_rtc();
    kapi->set_tick(ke_tick, 0);
}
