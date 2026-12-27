/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

#define NO_DUE 0xFFFFFFFFu          /* a wait without a time */
u32 mm_period;                       /* PIT counts the Win32 programs' timers want (31Fh), 0: none */

/* ------------------------------------------------------------ threads */

/* Threads of the client (made by KERNEL32 through the vendor API): each
 * is a saved ring-3 protected-mode context with its own FPU state, in one
 * of the address spaces. Thread 0 is the client as it entered protected
 * mode. KERNEL32 switches between them when one waits (312h, round robin
 * over all of them); the timer switches to the next one while a thread
 * runs the program's own code (from CLIENT_LIN_BASE to the shared arena),
 * so the system DLLs above it need no locks (our choice): only the few
 * functions KERNEL32 names with 325h are interrupted (ct_open), and a
 * thread whose quantum ends in a DLL is asked to give the CPU away when
 * the program's call is over (327h, ct_take_turn). When a quantum ends,
 * the ready thread of the highest priority (31Dh, 1-31 as Win32 counts them, 8 normal) runs next, round
 * robin among equals. One of a lower priority gets a short turn now and
 * then, as on Windows 98 (ct_low_turn), and one that has waited CT_STARVED
 * ms runs before them all, once. A thread that starts to wait (318h) hands the CPU on by
 * priority too (ct_next_wait). Among equals, one whose wait has just
 * ended runs before those that only wait for their turn, as long as it has
 * not run more than its share (ct_ahead). Yields (312h) go round robin, whatever
 * the priority: a thread that polls (a critical section held by another)
 * must let the others run (our choice). A thread whose wait ends, by its
 * time or by another one's signal (319h), does not wait for the end of the
 * running one's quantum, as on Windows 98 (ct_early): one of a higher
 * priority runs at once, one of the same priority too while it has not run
 * more than its share, by a signal once in CT_AGAIN ms. The timer comes
 * every 5 ms while two threads want the CPU, and for the end of a wait
 * (dpmi_tick_due), whatever period the programs asked for. */
#define CT_QUANTUM 20               /* ms */
#define CT_AGAIN 5                  /* ms */
#define CT_STARVED 2000             /* ms */
#define CT_BEHIND 5                 /* ms, a turn next to the program in front that is ready too */
#define CT_LOW 10                   /* ms, the turn of a thread of a lower priority */
/* CT_IOWAIT: given up in a call that waits for the disk (kio.c), its
 * registers back at the call; it runs (and makes the call again) when a
 * background request of the disk ends. */
enum { CT_FREE, CT_RUN, CT_SUSPENDED, CT_WAIT, CT_IOWAIT };

/* The VM that runs is the Win32 programs', with their host */
static int programs_run(void) { return !DOSHOST && H->active && vm_cur == dpmi_vm; }

/* r is a client's own code, not inside a call to DOS or the BIOS */
static int in_client(const struct regs *r) { return !H->depth && !(r->eflags & EFL_VM) && (r->cs & 3) == 3; }

/* r is a Win32 thread's own code with interrupts on: threads may be switched there */
static int thread_open(const struct regs *r) { return programs_run() && in_client(r) && (r->eflags & EFL_IF); }

/* r is just behind the vendor API's INT, at the stub's RETF, with where
 * that returns to on its flat stack */
static int in_vendor_stub(const struct regs *r)
{
    return is_host32(r->cs) && r->eip == STUB_VENDOR + 2 && !sel_base((u16)r->ss) && prog_ok(r->esp, 8, 0);
}

void ct_reset(void)
{
    vm_fpu_detach();
    memset(H->cts, 0, H->ct_cap * sizeof *H->cts);
    H->cts[0].state = CT_RUN;
    H->cts[0].prio = CT_PRIO_NORMAL;
    H->ct_cur = 0;
    H->ct_top = 1;
    H->ct_idle = 0;
    H->exc_eip = H->exc_spare = 0;  /* no exception, no page open */
    H->open_len = 0;
    H->exc_spare_ct = -1;
    sched_hint.alone = 0;
}

/* The running thread may lose the CPU at eip: in the program's own code,
 * or in the part of KERNEL32 that 325h named. That part computes on the
 * caller's memory only, and only a call from the program's own code enters
 * it (a system DLL that calls the same API gets another copy of the code),
 * so no shared object is half changed there. Where the thread is says it
 * all: an exception, a jump out of a handler or the thread's end leaves
 * nothing to undo. Not in the one instruction for which the page at 0 is
 * open (dpmi_null_fault): its trap has to find the same thread. */
static u8 null_step;
static u32 null_step_ct;
static int ct_open(u32 eip)
{
    return (eip >= CLIENT_LIN_BASE && eip < SHARED_LIN_BASE) ||
           (eip - H->open_lin < H->open_len && !(null_step && null_step_ct == H->ct_cur));
}

/* Breakpoints on the return addresses of a system DLL's call (ret_arm) */
static u32 ret_set;                 /* how many are in the debug registers */
static void ret_drop(void)
{
    if (ret_set) {
        ret_set = 0;
        __asm__ volatile("mov %0, %%dr7" :: "r"(0));
    }
}

/* The hint page's turn when nobody waits for the thread to leave the
 * system DLL. TURN_ALWAYS, a diagnostic build (H08c): every place that
 * asks gives the CPU away, as if a quantum ended there each time. */
#ifdef TURN_ALWAYS
#define TURN_NONE 0xFFFFFFFFu
#else
#define TURN_NONE 0u
#endif

/* what the running thread ran since the last switch */
static void ct_charge(u32 now)
{
    struct ct *t = &H->cts[H->ct_cur];
    u32 ran = now - H->ct_from;
    t->cpu_ms += ran;
    t->ahead_ms += ran;
    H->ct_from = now;
    if (t->low) {
        /* on top of what it owes for the first part of an interrupted turn.
         * One that waits within 1 ms hardly ran: the clock only went on. */
        u32 owes = ran == 1 && t->state != CT_RUN ? 0 : ran * t->low;
        u32 left = (s32)(t->low_due - now) > 0 ? t->low_due - now : 0;
        t->low_due = now + (owes + left < CT_STARVED ? owes + left : CT_STARVED);
        H->low_ms = now;
    }
}

/* r (the frame we return to) becomes thread n's context. The quantum
 * goes on: for a thread that hands the CPU to the one it waits for (31Ah,
 * 31Bh), which works on its behalf. */
static struct ct *ct_handoff(struct regs *r, u32 n)
{
    struct ct *o = &H->cts[H->ct_cur], *t = &H->cts[n];
    /* These switches are between protected-mode clients. The four
     * V86 segment registers are not part of their interrupt frame. */
    enum { bytes = __builtin_offsetof(struct regs, v86_es) };
    _Static_assert(bytes % 4 == 0, "protected-mode frame in dwords");
    ret_drop();
    o->held = o->fresh = t->fresh = o->ask = t->ask = 0;
    t->wake_no = 0;
    ct_charge(vtd_ms_seen());
    o->low = 0;
    H->ct_idle = 0;
    copy_dwords(&o->regs, r, bytes / 4);
    vm_fpu_switch(o->fpu, &o->fpu_valid, t->fpu, t->fpu_valid);
    as_switch(t->as);
    copy_dwords(r, &t->regs, bytes / 4);
    H->ct_cur = n;
    sched_hint.turn = TURN_NONE;
    return t;
}

/* t is a thread of the program with the active window. When it computes next
 * to others of its priority it gets 65 to 80% of the CPU on Windows 98 SE, in
 * long turns. Here the others' turns are short instead (CT_BEHIND), so a game
 * that waits for the next picture does not miss it. */
static int ct_front(const struct ct *t) { return H->front && t->as == H->front - 1; }

/* one of its threads, not n, waits for the CPU, of n's priority */
static int ct_front_ready(u32 n)
{
    for (u32 i = 0; i < H->ct_top; i++)
        if (i != n && H->cts[i].state == CT_RUN && H->cts[i].prio == H->cts[n].prio && ct_front(&H->cts[i]))
            return 1;
    return 0;
}

static u8 ct_more;                  /* ct_next_wait saw another ready thread than the one it chose */

/* The thread that runs is not alone any more, or one waits for a time that
 * is near: the timer has to come sooner than for an idle desktop. */
static void ct_tick_soon(void)
{
    if (vtd_far())
        vtd_want();
}

/* ct_handoff, and thread n gets a quantum of its own, or the rest of the one
 * that another one interrupted, less what it ran too long last time (used) */
static void ct_switch(struct regs *r, u32 n)
{
    const struct ct *o = &H->cts[H->ct_cur];
    int soon = o->state == CT_RUN || ct_more || H->ct_idle ||
               (o->state == CT_WAIT && o->wake_ms != NO_DUE && (int)(o->wake_ms - vtd_ms_seen()) < 60);
    int behind = soon && H->front && !H->cts[n].low && !ct_front(&H->cts[n]) && ct_front_ready(n);
    if (behind)
        vtd_ms();                   /* so short a turn needs the exact time */
    u32 gone = H->cts[n].fresh && !H->cts[n].held && !H->cts[n].low ? 0 : H->cts[n].used;
    struct ct *t = ct_handoff(r, n);
    ct_more = 0;
    if (soon)
        ct_tick_soon();
    H->ct_since = t->ran_ms = vtd_ms_seen();
    if (behind && gone < CT_QUANTUM - CT_BEHIND)
        gone = CT_QUANTUM - CT_BEHIND;
    H->ct_since -= gone;
    t->held = t->used = 0;
    t->low_rest = 0;
}

/* Thread n, which ct_turn found, takes the CPU from the running one. If it
 * did so before the quantum ended, the rest of it is still the running
 * thread's (ct_next_wait), and so is the rest of a turn below a busy
 * thread (ct_low_goes_on). */
static void ct_preempt(struct regs *r, u32 n)
{
    struct ct *o = &H->cts[H->ct_cur];
    u32 used = vtd_ms_seen() - H->ct_since, low = o->low;
    ct_switch(r, n);
    if (low && used < CT_QUANTUM) {
        o->low_rest = low;
        o->used = (u8)used;
    } else if (used < CT_QUANTUM && H->cts[n].prio >= o->prio) {
        if (!++H->nheld)
            H->nheld = 1;
        o->held = H->nheld;
        o->used = (u8)used;
    } else if (used > CT_QUANTUM) {
        used -= CT_QUANTUM;
        o->used = (u8)(used < CT_QUANTUM / 2 ? used : CT_QUANTUM / 2);
    }
}

/* A thread waiting for messages (318h) does not run until it is woken
 * (319h), its time comes or, if it asked for it, a hardware interrupt
 * other than the timer arrives (input, a sound card). So an idle GUI
 * program costs nothing while another one works, instead of a trip
 * through its message loop at every yield. */
/* Only scans without a clock sample need the slack check. Keep this
 * path out of the per-thread test in the timer and wait loops. */
static __attribute__((noinline)) int ct_due(u32 due, u32 *now)
{
    if ((int)(due - vtd_ms_seen()) > (int)vtd_ms_slack())
        return 0;
    *now = vtd_ms();
    return (int)(*now - due) >= 0;
}

static inline __attribute__((always_inline)) int ct_ready(struct ct *t, u32 *now)
{
    if (t->state == CT_RUN)
        return 1;
    if (t->state == CT_IOWAIT && t->io_gen != kio_gen) {
        t->fresh = 1;
        t->state = CT_RUN;          /* its call is made again */
        return 1;
    }
    if (t->state != CT_WAIT)
        return 0;
    if (t->wake_input && t->wake_irqs != irq_events)
        goto wake;
    if (t->wake_rare && ((t->wake_cad && (t->cad_seen != sched_hint.cad || sched_hint.msgsrv_start)) ||
                         (t->wake_power && t->power_seen != sched_hint.power) ||
                         (t->wake_msgsrv && t->msgsrv_seen != sched_hint.msgsrv) ||
                         (t->wake_dosstd && t->dosstd_seen != sched_hint.dosstd)))
        goto wake;
    if (t->wake_ms == NO_DUE)
        return 0;
    if (*now == NO_DUE) {
        if (!ct_due(t->wake_ms, now))
            return 0;
    } else if ((int)(*now - t->wake_ms) < 0)
        return 0;
    t->ask = 1;
    t->wake_no = 0;
wake:
    t->state = CT_RUN;
    t->fresh = 1;
    t->woke = 2;
    t->regs.eax = 2;                /* what its 318h returns when it runs again */
    return 1;
}

/* the next thread that may run after the current one (same address space
 * only if same_as); -1 if none. *wrapped: the search passed thread 0.
 * any: a waiting thread too when none can run (one has to be current). */
static int ct_next_any(int same_as, int *wrapped, int any)
{
    u32 now = NO_DUE;
    int waiting = -1;
    while (H->ct_top > 1 && H->cts[H->ct_top - 1].state == CT_FREE && H->ct_top - 1 != H->ct_cur)
        H->ct_top--;
    for (u32 k = 1; k < H->ct_top; k++) {
        u32 j = H->ct_cur + k < H->ct_top ? H->ct_cur + k : H->ct_cur + k - H->ct_top;
        if (H->cts[j].state == CT_FREE || (same_as && H->cts[j].as != H->cts[H->ct_cur].as))
            continue;
        if (!ct_ready(&H->cts[j], &now)) {
            if ((H->cts[j].state == CT_WAIT || H->cts[j].state == CT_IOWAIT) && waiting < 0)
                waiting = (int)j;
            continue;
        }
        if (wrapped)
            *wrapped = j <= H->ct_cur;
        return (int)j;
    }
    if (any && waiting >= 0) {
        if (wrapped)
            *wrapped = 1;
        if (H->cts[waiting].state == CT_IOWAIT)
            H->cts[waiting].state = CT_RUN;     /* it makes its call again and waits there */
        return waiting;
    }
    return -1;
}

static int ct_next(int same_as, int *wrapped) { return ct_next_any(same_as, wrapped, 0); }

/* Whether thread t, whose wait has just ended, goes before the other ready
 * threads of its priority (n with it) instead of behind them all: next to
 * two busy programs one that sleeps would run two quanta late each time.
 * It may while it has run less than its share, 1/n of the time, or not a
 * quantum more. So one that computes and sleeps a millisecond in between
 * takes nothing from the others: it gets its turns, as they do. Two quanta
 * more count at most: what it did alone or in a long call is soon forgotten. */
static int ct_ahead(struct ct *t, u32 n)
{
    u32 now = vtd_ms_seen();
    if (t->ahead_ms) {
        u32 part = ct_front(t) ? 4 : 1;     /* the front one's share is four times theirs */
        n += part - 1;
        u32 share = (now - t->ahead_at) * part / n;
        if (share < t->ahead_ms) {
            t->ahead_ms -= share;
            t->ahead_at += share * n / part;
            if (t->ahead_ms > 2 * CT_QUANTUM)
                t->ahead_ms = 2 * CT_QUANTUM;
            return t->ahead_ms < CT_QUANTUM;
        }
        t->ahead_ms = 0;
    }
    t->ahead_at = now;
    return 1;
}

/* of two such threads, the one to ask: of two that were signalled the
 * first (KERNEL32 signals those that wait for an object in the order in
 * which they came), else the one that ran less, or longer ago */
static int ct_before(const struct ct *a, const struct ct *b)
{
    int da = a->ahead_ms >= CT_QUANTUM, db = b->ahead_ms >= CT_QUANTUM;
    if (da != db)
        return db;
    if (a->wake_no && b->wake_no)
        return (s32)(a->wake_no - b->wake_no) < 0;
    return a->ahead_ms != b->ahead_ms ? a->ahead_ms < b->ahead_ms : (s32)(a->ran_ms - b->ran_ms) < 0;
}

/* t may run now although one of priority p is ready (ct_low_turn) */
static int ct_low_may(const struct ct *t, u32 p, u32 now)
{
    return t->prio < p && p < 16 && now - H->low_ms >= CT_QUANTUM && (s32)(now - t->low_due) >= 0;
}

/* The ready thread that gets a turn at now although some of priority p are
 * ready, a higher one: -1 if none. Windows 98 does this too, so a program
 * that computes does not stop those of a lower priority. A turn is CT_LOW ms.
 * For what it ran of them the thread then waits, by how far its priority is
 * below: next to one busy thread it gets about 30% of the CPU one level
 * below, 8% two, 3% four and 1% from seven on, as measured there. Next to n
 * it waits n * n times as long; one whose wait has just ended is not counted,
 * most of those wait again at once. One that hardly runs owes nothing: it gets
 * the CPU when the running one's quantum ends. All of them together get one
 * turn between two quanta. The realtime class keeps the CPU. Nobody gets such
 * a turn before one of a higher priority than the last whose wait has just
 * ended: the callers see to that. passed: the last thread waits after it
 * signalled one of its priority, or was let in by such a signal. Two that
 * take turns like that are one busy thread more than are ready, and Windows
 * 98 gives half as much then. */
static int ct_low_turn(u32 p, u32 now, int passed)
{
    struct ct *best = NULL, *end = H->cts + H->ct_top, *cur = H->cts + H->ct_cur;
    u32 n = 0;
    for (struct ct *t = H->cts; t < end; t++) {
        if (t->state != CT_RUN)
            continue;
        if (t->prio >= p)
            n += !t->fresh;
        else if (t != cur && ct_low_may(t, p, now) &&
                 (!best || t->prio > best->prio || (t->prio == best->prio && (s32)(t->ran_ms - best->ran_ms) < 0)))
            best = t;
    }
    if (!best)
        return -1;
    u32 below = p - best->prio, times = below == 1 ? 2 : below < 7 ? 10 * (below - 1) : 60;
    if (passed)
        times += 3;
    n = !n ? 1 : n > 8 ? 8 : n;
    best->low = times * n * n;
    best->used = CT_QUANTUM - CT_LOW;
    H->low_ms = now;
    return (int)(best - H->cts);
}

/* The thread that has the rest of such a turn left, ahead of those of
 * priority p: another one took the CPU from it, and that one waits now. Most
 * wake for less than a ms, a timer thread say, and one below a busy thread
 * lost half of its turns to them. Not if the other one ran for a quantum. */
static int ct_low_goes_on(struct ct *t, u32 p, u32 now)
{
    if (!t || t->prio >= p || p >= 16 || now - H->low_ms >= CT_QUANTUM)
        return -1;
    t->low = t->low_rest;
    return (int)(t - H->cts);
}

/* When a quantum ends: the ready thread that runs next by priority (see
 * above), or -1 when the current one goes on (nothing ready of its
 * priority or higher). Of equals the one that got the CPU longest ago, as
 * ct_next when they all just compute. Not simply the next one: behind a
 * thread that went ahead of its turn (ct_ahead) stands somebody who had his. */
static int ct_next_prio(u32 now)
{
    int best = -1, best_p = H->cts[H->ct_cur].prio;
    struct ct *woken = NULL;
    int lower = 0;
    u32 best_age = 0, equals = 1;    /* the current one is ready too */
    for (u32 k = 1; k < H->ct_top; k++) {
        u32 j = H->ct_cur + k < H->ct_top ? H->ct_cur + k : H->ct_cur + k - H->ct_top;
        if (H->cts[j].state == CT_FREE || !ct_ready(&H->cts[j], &now))
            continue;
        u32 age = now - H->cts[j].ran_ms;
        int p = (int)age >= CT_STARVED ? 32 : H->cts[j].prio;
        lower |= p != best_p;
        if (p < best_p)
            continue;
        if (p > best_p) {
            best = -1;
            woken = NULL;
            best_p = p;
            equals = 0;
        }
        equals++;
        if (best < 0 || age > best_age) {
            best = (int)j;
            best_age = age;
        }
        if (H->cts[j].fresh && (!woken || ct_before(&H->cts[j], woken)))
            woken = &H->cts[j];
    }
    int low = lower && best_p == H->cts[H->ct_cur].prio ? ct_low_turn((u32)best_p, now, 0) : -1;
    if (low >= 0)
        return low;
    return woken && ct_ahead(woken, equals) ? (int)(woken - H->cts) : best;
}

/* When the current thread starts to wait (318h): the ready thread of the
 * highest priority, and of those the one that got the CPU longest ago
 * (one starved for CT_STARVED ms counts as the highest); -1 if none. As
 * Windows does when a thread blocks: with plain round robin here, a
 * time-critical thread that waits for its next tick handed the CPU back
 * to the busy thread it had just interrupted, and a waiting thread of the
 * same priority as that one never got its turn (Need for Speed II's
 * timer thread, behind its spinning main thread). The interrupted thread
 * does go on, though, for the rest of its quantum, if it has run less than
 * the one that has waited for its turn: otherwise two busy threads get
 * unequal parts when a third one wakes every 30 ms, always in the quantum
 * of the same one. A thread whose own wait has just ended still goes first,
 * ahead of its turn too (ct_ahead). */
static int ct_next_wait(u32 now)
{
    u32 seen = now == NO_DUE ? vtd_ms_seen() : now;
    struct ct *base = H->cts, *end = base + H->ct_top, *cur = base + H->ct_cur;
    struct ct *best = NULL;
    int best_p = -1, lower = 0;
    struct ct *held = NULL, *woken = NULL, *rest = NULL;
    u32 best_age = 0, equals = 0, ready = 0;
    /* Walk the array in round-robin order. Only the winner needs an index. */
    for (struct ct *t = cur + 1; ; t++) {
        if (t == end)
            t = base;
        if (t == cur)
            break;
        if (!ct_ready(t, &now))
            continue;
        ready++;
        u32 age = seen - t->ran_ms;
        int p = (int)age >= CT_STARVED ? 32 : t->prio;
        if (t->held && (!held || (s32)(t->held - held->held) > 0))
            held = t;                   /* the last one: it began its turn after the others */
        if (t->low_rest && (!rest || (s32)(t->ran_ms - rest->ran_ms) > 0))
            rest = t;
        lower |= best && p != best_p;
        if (p < best_p)
            continue;
        if (p > best_p) {
            woken = NULL;
            equals = 0;
        }
        if (p > best_p || age > best_age) {
            best = t;
            best_p = p;
            best_age = age;
        }
        equals++;
        if (t->fresh && (!woken || ct_before(t, woken)))
            woken = t;
    }
    ct_more = ready > 1;
    int passed = best_p == cur->prio && seen != cur->ran_ms &&
                 ((woken && woken->wake_no) || cur->let_ms == cur->ran_ms);
    int low = -1;
    if (lower && !(woken && best_p > cur->prio)) {
        low = ct_low_goes_on(rest, (u32)best_p, seen);
        if (low < 0)
            low = ct_low_turn((u32)best_p, seen, passed);
    }
    if (low >= 0)
        return low;
    if (woken && woken != best && ct_ahead(woken, equals))
        return (int)(woken - base);
    if (held && best_p == held->prio && !best->fresh && best != held) {
        /* By how much it was ahead when its quantum began. What they ran
         * before they met does not count: the one far behind is brought up
         * to the other (never down, or two others would disagree). */
        s32 more = (s32)(held->cpu_ms - held->used - best->cpu_ms);
        if (ct_front(held) && !ct_front(best))
            return (int)(held - base);
        if (more > CT_QUANTUM)
            best->cpu_ms += (u32)(more - CT_QUANTUM);
        else if (more < -CT_QUANTUM)
            held->cpu_ms += (u32)(-more - CT_QUANTUM);
        if (more <= CT_QUANTUM / 2)
            best = held;
    }
    return best ? (int)(best - base) : -1;
}

static void ct_wake(struct dpmi_host *h, u32 i)
{
    struct ct *t = &h->cts[i];
    if (t->state == CT_WAIT) {
        t->state = CT_RUN;
        t->fresh = 1;
        t->woke = 0;
        if (i != h->ct_cur) {
            t->regs.eax = 0;
            if (h->cts[h->ct_cur].state == CT_RUN)
                ct_tick_soon();
        }
    }
}

/* 319h with a signal: thread i, which waits, goes on, before the end of the
 * running one's quantum if it may (ct_early). It gets the CPU when the call
 * that signalled returns to the program (327h) or at the next tick. */
static void ct_signal(u32 i)
{
    struct ct *t = &H->cts[i];
    ct_wake(H, i);
    if (i == H->ct_cur || t->state != CT_RUN || !t->fresh)
        return;
    t->ask = 1;
    if (!t->wake_no) {
        if (!++H->nsignals)
            H->nsignals = 1;
        t->wake_no = H->nsignals;
    }
    if (t->prio < H->cts[H->ct_cur].prio)
        return;
    /* 327h would let it wait (ct_early): two threads that wake each other in
     * turn made that call each time for nothing. The next tick looks again. */
    if (t->prio == H->cts[H->ct_cur].prio && vtd_ms_seen() - H->ct_since < CT_QUANTUM &&
        (vtd_ms_slack() <= CT_AGAIN ? vtd_ms_seen() : vtd_ms()) - t->let_ms < CT_AGAIN)
        return;
    sched_hint.turn = H->ct_cur + 1;
}

/* input.c: a key or a mouse event is in the queue. One thread that waits to
 * look there (USER32's GetMessage) goes on as if another had signalled it:
 * a program that computes with the same priority does not hold it up until
 * its quantum ends, as on Windows 98. That with the active window comes
 * first, since most input is its own; what is not, it hands on (319h). The
 * others see irq_events when their turn comes. A thread that asked for every
 * event (wake_event) is woken as well. The CPU changes hands at the
 * end of the interrupt (dpmi_input_turn), of the system call or at a tick. */
static u8 input_turn;

static void input_wake(struct ct *t, const struct ct *cur)
{
    if (t->state == CT_WAIT) {
        t->state = CT_RUN;
        t->fresh = 1;
        t->woke = 2;
        if (t != cur)
            t->regs.eax = 2;
    }
    if (t == cur || cur->state != CT_RUN)
        return;
    t->ask = 1;
    if (!t->wake_no) {
        if (!++host0.nsignals)
            host0.nsignals = 1;
        t->wake_no = host0.nsignals;
    }
    if (t->prio >= cur->prio)
        input_turn = 1;
}

void dpmi_input(void)
{
    struct ct *best = NULL, *cur = &host0.cts[host0.ct_cur];
    if (!host0.active)
        return;
    for (struct ct *t = host0.cts; t < host0.cts + host0.ct_top; t++) {
        if (t->wake_event && t->state == CT_WAIT)
            input_wake(t, cur);
        if (t->wake_keys && (!best || t->wake_keys > best->wake_keys) &&
            (t->state == CT_WAIT || (t->state == CT_RUN && t->fresh && t->woke == 2)))
            best = t;
    }
    if (best)
        input_wake(best, cur);
}

/* cpu.c, at the end of an interrupt, and where a call into DOS or the BIOS
 * is over (the BIOS reads the key): as a tick, for that thread */
void dpmi_input_turn(struct regs *r)
{
    if (!input_turn)
        return;
    input_turn = 0;
    dpmi_preempt(r, vtd_ms_seen());
}

static void ct_wake_all(struct dpmi_host *h)
{
    for (u32 i = 0; i < h->ct_top; i++)
        ct_wake(h, i);
}

/* Every waiting thread of the Win32 programs (host0) runs again, as 319h
 * with -1: for an event set from ring 0 (VWIN32), which KERNEL32's
 * blocked waits do not hear of otherwise. */
void dpmi_wake_all(void)
{
    if (host0.active)
        ct_wake_all(&host0);
}

/* kio.c: the running thread waits for the disk (a background read, gen
 * as kio_gen was): if another thread can run, it does, and this one's
 * registers go back to its call (rewind bytes, EAX as made). 0 if none
 * can (the caller then waits as before, or gives the whole VM up). */
int dpmi_io_block(struct regs *r, u32 gen, u32 rewind, u32 eax)
{
    if (!programs_run() || H->depth)
        return 0;
    struct ct *t = &H->cts[H->ct_cur];
    int n = ct_next_wait(NO_DUE);
    if (n < 0)
        return 0;
    t->state = CT_IOWAIT;
    t->io_gen = gen;
    r->eip -= rewind;
    r->eax = eax;
    ct_switch(r, (u32)n);
    return 1;
}

u32 dpmi_ct_cur(u32 *prio)
{
    *prio = H->cts[H->ct_cur].prio;
    return H->ct_cur;
}

/* kio.c, at the drive's interrupt: a thread whose wait for the disk
 * ended, of the running one's priority or higher, gets the CPU now, if
 * the running thread may be preempted here (as on the timer). 1 it has it,
 * 0 there is none, -1 the running one is in a system DLL: later. */
int dpmi_io_wake(struct regs *r)
{
    if (!programs_run())
        return 0;
    int best = -1;
    u32 bp = H->cts[H->ct_cur].prio;
    for (u32 j = 0; j < H->ct_top; j++)
        if (j != H->ct_cur && H->cts[j].state == CT_IOWAIT && kio_due(H->cts[j].io_gen) &&
            H->cts[j].prio >= bp) {
            best = (int)j;
            bp = H->cts[j].prio;
        }
    if (best < 0)
        return 0;
    if (!in_client(r) || !(r->eflags & EFL_IF) || !ct_open(r->eip))
        return -1;
    H->cts[best].state = CT_RUN;
    ct_switch(r, (u32)best);
    return 1;
}

/* vm.c: the disk wait of a Win32 thread ended while another VM ran */
int dpmi_host0_io_done(void)
{
    struct dpmi_host *h = &host0;
    for (u32 i = 0; h->active && i < h->ct_top; i++)
        if (h->cts[i].state == CT_IOWAIT && kio_due(h->cts[i].io_gen))
            return 1;
    return 0;
}

/* vm.c: a thread of the Win32 programs other than the current one can
 * run (VM 1 given up for the disk runs again then) */
COLD int dpmi_host0_ready(void)
{
    struct dpmi_host *h = &host0;
    u32 now = NO_DUE;
    if (!h->active)
        return 0;
    for (u32 i = 0; i < h->ct_top; i++)
        if (i != h->ct_cur && h->cts[i].state != CT_FREE && ct_ready(&h->cts[i], &now))
            return 1;
    return 0;
}

/* kfs.c: another thread is computing: its quantum ended in the program's
 * own code or right after a call of a system DLL (327h). One that just woke
 * from a wait is not counted: most of them wait again at once. */
int dpmi_peer_computes(void)
{
    if (DOSHOST || !H->active)
        return 0;
    for (u32 i = 0; i < H->ct_top; i++) {
        const struct ct *t = &H->cts[i];
        if (i != H->ct_cur && t->state == CT_RUN && (ct_open(t->regs.eip) || t->regs.eax == W98RW_TAKE_TURN))
            return 1;
    }
    return 0;
}

/* n bytes of the program's memory at lin that are there now */
static int there(uptr lin, u32 n)
{
    if (lin < CLIENT_LIN_BASE || lin > 0xC0000000u - n)
        return 0;
    const u32 *a = mm_pte_ptr(lin), *b = mm_pte_ptr(lin + n - 1);
    return a && b && (*a & 5) == 5 && (*b & 5) == 5;
}

static int leads_to(uptr at, u32 eip) { return there(at, 4) && *(const u32 *)at == eip; }

/* A thread at the first instruction of a function of a shared DLL that the
 * program's own code has just called: nothing of the function has run, so
 * it may wait there as it may at the call. That its return address is the
 * program's is not enough: a DLL's function that ends in a jump to another
 * one leaves the same stack. So the call in front of the return address
 * must lead to this very place. */
static int ct_just_called(const struct regs *r)
{
    u32 ret, eip = r->eip;
    if (eip < SHARED_LIN_BASE || !dpmi_ss_big((u16)r->ss) || !there(r->esp, 4))
        return 0;
    ret = *(const u32 *)(uptr)r->esp;
    if (!ct_open(ret) || ret >= SHARED_LIN_BASE || !there(ret - 6, 6))
        return 0;
    const u8 *p = (const u8 *)(uptr)ret;
    const u32 reg[8] = { r->eax, r->ecx, r->edx, r->ebx, 0, r->ebp, r->esi, r->edi };
    if (p[-5] == 0xE8) {                                /* CALL rel32, to it or to a JMP [mem32] */
        u32 to = ret + *(const u32 *)(p - 4);
        if (to == eip || (there(to, 6) && *(const u16 *)(uptr)to == 0x25FF && leads_to(*(const u32 *)(uptr)(to + 2), eip)))
            return 1;
    }
    if (p[-6] == 0xFF && p[-5] == 0x15 && leads_to(*(const u32 *)(p - 4), eip))
        return 1;                                       /* CALL [mem32] */
    if (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0 && p[-1] != 0xD4 && reg[p[-1] & 7] == eip)
        return 1;                                       /* CALL reg */
    if (p[-2] == 0xFF && (p[-1] & 0xF8) == 0x10 && p[-1] != 0x14 && p[-1] != 0x15 && leads_to(reg[p[-1] & 7], eip))
        return 1;                                       /* CALL [reg] */
    if (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50 && p[-2] != 0x54 && leads_to(reg[p[-2] & 7] + (u32)(s8)p[-1], eip))
        return 1;                                       /* CALL [reg+d8] */
    return p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90 && p[-5] != 0x94 &&
           leads_to(reg[p[-5] & 7] + *(const u32 *)(p - 4), eip);   /* CALL [reg+d32] */
}

/* cpu.c: a page fault of the running thread where the timer could switch
 * threads anyway (ct_open), or on a function's first instruction
 * (ct_just_called: *called is set): it may wait for the disk as another
 * thread runs (kio.c) */
int dpmi_fault_may_wait(const struct regs *r, uptr at, u8 *called)
{
    *called = 0;
    if (!thread_open(r))
        return 0;
    if (ct_open(r->eip))
        return 1;
    return *called = at == r->eip && ct_just_called(r);
}

/* The earliest time a waiting thread wakes, NO_DUE if none has one. */
static u32 ct_first_due(void)
{
    u32 due = NO_DUE, now = vtd_ms_seen();
    for (u32 i = 0; i < H->ct_top; i++)
        if (H->cts[i].state == CT_WAIT && H->cts[i].wake_ms != NO_DUE &&
            (due == NO_DUE || (int)(H->cts[i].wake_ms - now) < (int)(due - now)))
            due = H->cts[i].wake_ms;
    return due;
}

/* vtd.c: when the timer has to come for the Win32 programs' threads: in 5 ms
 * while one of them waits for the CPU, else when the first wait with a time
 * ends. Windows 98's timer always runs at 5 ms. With ours at the 55 ms of an
 * idle desktop a program that computes kept the CPU for 55 ms at a time, and
 * a game next to it made 18 frames a second. 0: whenever it comes. */
int dpmi_tick_due(u32 *due)
{
    const struct dpmi_host *h = &host0;
    u32 now = vtd_ms_seen();
    int any = 0;
    if (!h->active || vm_cur != dpmi_vm)
        return 0;
    for (const struct ct *t = h->cts, *end = t + h->ct_top; t < end; t++) {
        if (t->state == CT_RUN && t != h->cts + h->ct_cur) {
            *due = now + 1;             /* the next step */
            return 1;
        }
        if (t->state == CT_WAIT && t->wake_ms != NO_DUE && (!any || (int)(t->wake_ms - *due) < 0)) {
            *due = t->wake_ms;
            any = 1;
        }
    }
    return any;
}

/* The watchdog. The timer does not preempt a thread inside the system
 * DLLs (but for ct_open), so one that loops there (a bug of ours) holds
 * up every program.
 * When the timer finds the same thread in the shared area on every tick
 * for WD_MS, with no vendor call (a wait, a yield, a message handed over)
 * in between, the kernel says so in its log once and leaves the thread's
 * id + 1 in the hint page (stuck). Ctrl+Alt+Del pressed meanwhile ends
 * that thread's process: the thread gets an exception that KERNEL32 does
 * not offer to the program's handlers (EXC_KILL, exc.c), as Windows 98's
 * Close Program ends a program that does not answer. Without the
 * watchdog only a restart would help; the system DLLs' state may be left
 * half changed, so this is the last resort, not a cure. */
#define WD_MS 5000
#define EXC_KILL 0x200u             /* in vec: end the process, ask no handler */
static u32 wd_ct = 0xFFFFFFFFu, wd_calls, wd_since, wd_cad, wd_told;
static int exc_push(struct regs *r, u32 vec);

static void watchdog(struct regs *r)
{
    if (!in_client(r) || r->eip < SHARED_LIN_BASE || ct_open(r->eip)) {
        wd_ct = 0xFFFFFFFFu;        /* in the program's code, DOS or the kernel */
        sched_hint.stuck = 0;
        return;
    }
    u32 now = vtd_ms_seen();
    if (wd_ct != H->ct_cur || wd_calls != H->vcalls) {
        wd_ct = H->ct_cur;
        wd_calls = H->vcalls;
        wd_since = now;
        wd_cad = sched_hint.cad;
        wd_told = 0;
        sched_hint.stuck = 0;
        return;
    }
    if (now - wd_since < WD_MS)
        return;
    if (!wd_told) {
        wd_told = 1;
        sched_hint.stuck = wd_ct + 1;
        kprintf("watchdog: thread %u has been in system code for %u s, at %x:%x; Ctrl+Alt+Del ends it\n",
                wd_ct, (now - wd_since) / 1000, r->cs, r->eip);
    }
    if (sched_hint.cad != wd_cad && (r->eflags & EFL_IF) && exc_push(r, EXC_KILL)) {
        kprintf("watchdog: thread %u ended by Ctrl+Alt+Del\n", wd_ct);
        wd_ct = 0xFFFFFFFFu;
        sched_hint.stuck = 0;
    }
}

#ifdef OPEN_STEP
/* H08b, a diagnostic build: each address of the open code (325h) where
 * another thread took over, once, to the debug port. */
static void open_trace(u32 eip, const char *how)
{
    static u8 seen[2][8192 / 8];
    u32 at = eip - H->open_lin, w = *how == 's';
    if (at >= H->open_len || at >= 8192 || (seen[w][at / 8] >> at % 8 & 1))
        return;
    seen[w][at / 8] |= (u8)(1u << at % 8);
    kprintf("OPENPC %s at=%x\n", how, at);
}

/* cpu.c: a single step in the open code (the program set the trap flag)
 * takes the CPU away as the timer does, at every instruction. */
int dpmi_open_step(struct regs *r)
{
    if (!programs_run() || !in_client(r) || r->eip - H->open_lin >= H->open_len || !ct_open(r->eip))
        return 0;
    int n = ct_next_wait(NO_DUE);
    if (n >= 0) {
        open_trace(r->eip, "step");
        ct_switch(r, (u32)n);
    }
    return 1;
}
#else
#define open_trace(eip, how) ((void)0)
#endif

/* Before the quantum ends: the thread that takes the CPU, or NULL.
 * One of a higher priority whose wait has ended runs at once, as Windows
 * lets a timer thread in (WINMM's, ticking a game's clock at 100 Hz, behind
 * a main thread that computes). One of the same priority does so when its
 * time came or a thread signalled it (ask), as Windows 98 does with nearly
 * all: while it has not run more than its share (ct_ahead), and for a
 * signal once in CT_AGAIN ms, or a program that posts 300 messages in a row would change
 * threads 300 times (SE handles one meanwhile). Input counts as a signal
 * for one thread (dpmi_input); other interrupts and a wake of everybody do
 * not count: many threads wait for those. */
static struct ct *ct_early(u32 now)
{
    struct ct *base = H->cts, *end = base + H->ct_top, *cur = base + H->ct_cur, *best = NULL;
    u32 cp = cur->prio, equals = 1, at = 0;
    for (struct ct *t = base; t < end; t++) {
        if (t == cur || t->prio < cp)
            continue;
        if (t->prio > cp) {
            if (t->state == CT_RUN ? !t->fresh : !ct_ready(t, &now))
                continue;
        } else if (t->state == CT_RUN) {
            equals++;
            if (!t->ask)
                continue;
        } else if (t->state == CT_WAIT && t->wake_ms != NO_DUE && (int)(now - t->wake_ms) >= 0 && ct_ready(t, &now)) {
            equals++;
            if (!t->ask)
                continue;
        } else {
            continue;
        }
        if (t->prio == cp && t->wake_no) {
            if (!at)
                at = vtd_ms();
            if (at - t->let_ms < CT_AGAIN)
                continue;
        } else if (t->prio == cp && now - H->ct_from < CT_AGAIN) {
            continue;
        }
        if (!best || t->prio > best->prio || (t->prio == best->prio && ct_before(t, best)))
            best = t;
    }
    if (!best || best->prio > cp)
        return best;
    if (!ct_ahead(best, equals)) {
        best->ask = 0;                  /* it has had its share: at its turn */
        return NULL;
    }
    return best;
}

/* The thread that gets the CPU from the running one at now, if the place
 * allows it; -1: the running one goes on. */
static int ct_turn(u32 now)
{
    if (now - H->ct_since < CT_QUANTUM) {
        struct ct *t = ct_early(now);
        if (!t)
            return -1;
        if (t->wake_no)
            t->let_ms = vtd_ms();
        return (int)(t - H->cts);
    }
    int n = ct_next_prio(now);
    if (n < 0) {
        ct_charge(now);
        H->ct_since = H->cts[H->ct_cur].ran_ms = now;  /* it goes on: a new quantum */
        H->cts[H->ct_cur].low = 0;
    }
    return n;
}

/* Whether ct_turn would look for another thread now, for a tick where the
 * thread cannot be switched. */
static int ct_owes(u32 now)
{
    return now - H->ct_since >= CT_QUANTUM || ct_early(now);
}

/* Vendor API 327h: the program's call into a system DLL is over, and the
 * timer found its quantum over meanwhile (sched_hint.turn). The DLL calls
 * this as its last act, so this is the switch the timer would make at the
 * program's next instruction. A program that makes one short call after
 * another is hardly ever found in its own code, and held everyone up. */
static void ct_take_turn(struct regs *r)
{
    sched_hint.turn = TURN_NONE;
    if (DOSHOST || H->depth || !(r->eflags & EFL_IF))
        return;
#ifdef TURN_ALWAYS
    int n = ct_next_wait(NO_DUE);
#else
    int n = ct_turn(vtd_ms_seen());
#endif
    if (n >= 0)
        ct_preempt(r, (u32)n);
}

/* A quantum that ended in a system DLL, where the timer switches nobody.
 * Most such calls are short, and a program that makes one after another is
 * hardly ever found in its own code: it kept two thirds of the CPU next to
 * a program that computes, or all of it. So the CPU stops the thread where
 * the call returns to the program: the first addresses on its stack that
 * follow a call instruction in the program's own code get a breakpoint
 * each. One of them is the call's. Another may be left over from an earlier
 * call, which does no harm: it is in the program's own code too, where the
 * timer could switch as well. Nothing in memory changes. A program that
 * has watchpoints of its own (INT 31h AX=0B00h) keeps them, one that is
 * stepped through is left alone, and a CPU that
 * ignores breakpoints (86Box by default) leaves it at the timer and 327h. */
#define RET_SCAN 384                /* dwords of the stack */
static int after_call(u32 at)
{
    if (at < CLIENT_LIN_BASE + 7 || at >= SHARED_LIN_BASE || !there(at - 7, 7))
        return 0;
    const u8 *p = (const u8 *)(uptr)at;
    if (p[-5] == 0xE8)
        return 1;                                       /* CALL rel32 */
    for (u32 n = 2; n <= 7; n++)                        /* CALL r/m32 */
        if (p[-(int)n] == 0xFF && (p[1 - (int)n] >> 3 & 7) == 2) {
            u32 mod = p[1 - (int)n] >> 6, rm = p[1 - (int)n] & 7, len = 2;
            if (mod != 3 && rm == 4)
                len++;
            if (mod == 2 || (mod == 0 && (rm == 5 || (rm == 4 && (p[2 - (int)n] & 7) == 5))))
                len += 4;
            else if (mod == 1)
                len++;
            if (len == n)
                return 1;
        }
    return 0;
}

/* t is ready, or would be if ct_ready looked (which wakes it) */
static int ct_would_run(const struct ct *t, u32 now)
{
    return t->state == CT_RUN || (t->state == CT_IOWAIT && t->io_gen != kio_gen) ||
           (t->state == CT_WAIT && ((t->wake_ms != NO_DUE && (int)(now - t->wake_ms) >= 0) ||
                                    (t->wake_input && t->wake_irqs != irq_events)));
}

/* whether a thread would run now if the current one, which owes a turn
 * (ct_owes), could be switched */
static int ct_wanted(u32 now)
{
    u32 cp = H->cts[H->ct_cur].prio;
    for (u32 i = 0; i < H->ct_top; i++) {
        const struct ct *t = &H->cts[i];
        if (i != H->ct_cur && (t->prio >= cp || now - t->ran_ms >= CT_STARVED || ct_low_may(t, cp, now)) &&
            ct_would_run(t, now))
            return 1;
    }
    return 0;
}

static void ret_arm(const struct regs *r, u32 now)
{
    u32 at[4], n = 0, sp = r->esp;
    if (ret_set || dr7_now || (r->eflags & EFL_TF) || (sp & 3) || sel_base((u16)r->ss) || !sel_big((u16)r->ss) || !ct_wanted(now))
        return;
    /* A program that starts is found in the loader every time, with nothing
     * of its own on the stack: the whole scan. So a page at a time, and the
     * many addresses of the stack itself (frames) are passed at once. */
    const u32 low = sp & ~0xFFFu, scan_end = sp + RET_SCAN * 4;
    while (sp != scan_end && n < 4 && there(sp, 4)) {
        const u32 *p = (const u32 *)(uptr)sp;
        u32 end = (sp | 0xFFF) + 1;
        if (end - sp > scan_end - sp)
            end = scan_end;
        sp = end;
        for (const u32 *e = (const u32 *)(uptr)end; p != e; p++) {
            u32 v = *p, i = 0;
            if (v - CLIENT_LIN_BASE >= SHARED_LIN_BASE - CLIENT_LIN_BASE || v - low < 0x2000)
                continue;
            while (i < n && at[i] != v)
                i++;
            if (i == n && after_call(v)) {
                at[n++] = v;
                if (n == 4)
                    break;
            }
        }
    }
    if (!n)
        return;
    ret_set = n;
    __asm__ volatile("mov %0, %%dr6" :: "r"(0));      /* no old step in it (dpmi_ret_trap) */
    for (u32 i = 0; i < n; i++)
        dr_set(i, at[i]);
    __asm__ volatile("mov %0, %%dr7" :: "r"(0x55u & ((1u << n * 2) - 1)));  /* L0-L3, execute */
}

/* cpu.c: a debug exception. 1: one of ret_arm's, and the quantum ends. */
int dpmi_ret_trap(struct regs *r)
{
    u32 d6;
    if (!ret_set)
        return 0;
    __asm__ volatile("mov %%dr6, %0" : "=r"(d6));
    if (!(d6 & ((1u << ret_set) - 1))) {
        __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0x4000u));
        return 0;                   /* a single step; the CPU leaves BS set for the next trap */
    }
    ret_drop();
    __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0xFu));
    if (d6 & 0x4000)
        return 0;                   /* BS: the program steps too, and sees the step */
    if (!thread_open(r) || !ct_open(r->eip))
        return 1;
    int n = ct_turn(vtd_ms_seen());
    if (n >= 0)
        ct_preempt(r, (u32)n);
    return 1;
}

/* A call into DOS or the BIOS is over (v86.inc), or a step through the page
 * at 0 (dpmi_null_step). A quantum that ended there met no tick that could
 * note it. */
static void ct_trap_over(struct regs *r)
{
    if (!thread_open(r))
        return;
    if (input_turn) {
        dpmi_input_turn(r);
        return;
    }
    u32 now = vtd_ms_seen();
    if (now - H->ct_since < CT_QUANTUM)
        return;
    if (sched_hint.turn != H->ct_cur + 1)
        sched_hint.turn = H->ct_cur + 1;
    ret_arm(r, now);
}

/* the timer, while the client's VM runs: another thread, of any process,
 * gets the CPU after a quantum in the program's own code. So a program
 * that computes without waiting for messages does not stop the others,
 * and the work a thread has left after answering a message (31Bh) is
 * done at the latest then. In a system DLL the thread goes on, and the
 * hint page says that it owes the others a turn (327h). */
void dpmi_preempt(struct regs *r, u32 now)
{
    if (programs_run())
        watchdog(r);
    if (!thread_open(r))
        return;
    u32 eip = r->eip;
    /* Just back from the vendor API, at its RETF: the timer's interrupt,
     * held while the call ran, comes in here. A thread that calls the
     * kernel in a loop (Need for Speed II reads DirectInput while it waits
     * for its timer thread) is mostly found here, so where the RETF
     * returns to counts. */
    if (in_vendor_stub(r))
        eip = *(u32 *)r->esp;
#ifdef WAIT_PC_TRACE
    /* H08a, QEMU only. Observe a runnable peer in another address
     * space without calling ct_ready (which can wake it). Use a second
     * port so an IRQ cannot split a line being written to debugcon. */
    if (eip >= SHARED_LIN_BASE) {
        for (u32 j = 0; j < H->ct_top; j++) {
            if (H->cts[j].state != CT_RUN || H->cts[j].as == H->cts[H->ct_cur].as)
                continue;
            char line[100];
            snprintf(line, sizeof line, "WAITPC ms=%u ct=%u peer=%u pc=%x vendor=%u\n",
                     now, H->ct_cur, j, eip, eip != r->eip);
            for (const char *p = line; *p; p++)
                outb(0xe8, (u8)*p);
            break;
        }
    }
#endif
    if (!ct_open(eip)) {
        if (ct_owes(now)) {
            sched_hint.turn = H->ct_cur + 1;
            ret_arm(r, now);
        }
        return;
    }
    int n = ct_turn(now);
    if (n >= 0) {
        open_trace(r->eip, "tick");
        ct_preempt(r, (u32)n);
    }
}

/* vm.c: the same tick, but the kernel is waiting for the disk, for this
 * thread as a rule: a page of the swap file that a system DLL touched, say.
 * Nobody can be switched here either, and a thread whose calls all wait
 * like that never met a tick anywhere else: it kept the CPU for seconds. */
void dpmi_kernel_tick(void)
{
    u32 now = vtd_ms_seen();
    if (!programs_run() || H->depth || sched_hint.turn == H->ct_cur + 1 || !ct_owes(now))
        return;
    /* only if somebody would take it: a drawing call in parts stops and
     * begins again for it, and the disk is a turn further by then */
    for (u32 i = 0; i < H->ct_top; i++) {
        if (i != H->ct_cur && ct_would_run(&H->cts[i], now)) {
            sched_hint.turn = H->ct_cur + 1;
            return;
        }
    }
}

/* cpu.c: a page was read where nobody could be switched (cold.c) */
void dpmi_cold_fault(const struct regs *r, uptr at)
{
    if (!programs_run() || H->depth || r->eip < SHARED_LIN_BASE)
        return;
    const struct ct *t = &H->cts[H->ct_cur];
    uptr key = sel_base(t->fs) + W98RW_TEB_COLD;
    if (there(key, 4) && *(const u32 *)key)
        cold_note(*(const u32 *)key, t->as, at);
}

/* cpu.c: the running thread's page fault is served, where the timer could
 * switch threads (dpmi_fault_may_wait). Most ticks of a program that
 * brings in one page after another, each with a write to the swap file,
 * come while the kernel works for it, and nobody can be switched there:
 * the others waited for several quanta. A quantum that ended then ends now. */
void dpmi_fault_turn(struct regs *r)
{
    u32 now = vtd_ms_seen();
    if (now - H->ct_since < CT_QUANTUM)
        return;
    int n = ct_turn(now);
    if (n >= 0)
        ct_preempt(r, (u32)n);
}

/* ------------------------------------------------- client exceptions */

/* What the host leaves on the faulting thread's stack for KERNEL32's
 * exception dispatcher (316h), and what 317h continues from. */
struct exc_block {
    u32 vec, err, cr2;
    u32 eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    u32 cs, ss, ds, es, fs, gs;
};
#define EXC_FLAGS (EFL_CF | 0x4 | 0x10 | 0x40 | 0x80 | EFL_TF | 0x400 | EFL_OF | EFL_AC)

/* the general registers, where the thread is, and its selectors */
static void exc_save(struct exc_block *b, const struct regs *r)
{
    b->eax = r->eax; b->ebx = r->ebx; b->ecx = r->ecx; b->edx = r->edx;
    b->esi = r->esi; b->edi = r->edi; b->ebp = r->ebp; b->esp = r->esp;
    b->eip = r->eip; b->eflags = r->eflags;
    b->cs = r->cs; b->ss = r->ss; b->ds = r->ds; b->es = r->es; b->fs = r->fs; b->gs = r->gs;
}

/* back: what a program may set, all but the selectors */
static void exc_load(struct regs *r, const struct exc_block *b)
{
    r->eax = b->eax; r->ebx = b->ebx; r->ecx = b->ecx; r->edx = b->edx;
    r->esi = b->esi; r->edi = b->edi; r->ebp = b->ebp; r->esp = b->esp;
    r->eip = b->eip;
    r->eflags = (r->eflags & ~EXC_FLAGS) | (b->eflags & EXC_FLAGS) | EFL_IF;
}

#define EXC_NO_STACK 0x100u         /* in vec: delivered on the spare stack */
#define EXC_ROOM 0x800u             /* what the dispatcher's first steps need under the block */

/* A fault in a thread of a Win32 program goes to KERNEL32's dispatcher,
 * on the thread's own stack: [ESP] a zero return address, [ESP+4] the
 * block's address, then the block. A thread whose stack cannot take it
 * (ESP is garbage, or the stack ran out) gets it on KERNEL32's spare
 * stack with EXC_NO_STACK set. KERNEL32 opens the guard at the end of the
 * thread's stack and goes on there, or ends the process; one thread at a
 * time, until it has left that stack or ended. 0: not ours to deliver. */
static int exc_deliver(struct regs *r)
{
    /* 1 (a single step or a debug register's breakpoint) and 3 (INT 3)
     * too: a debugger of the program sees them as exceptions */
    static const u8 ok[] = { 0, 1, 3, 4, 5, 6, 12, 13, 14, 16, 17, 19 };
    int known = 0;
    for (u32 i = 0; i < sizeof ok; i++)
        known |= r->vec == ok[i];
    return known && exc_push(r, r->vec);
}

/* a thread still runs on the spare stack (KERNEL32 goes from there to the
 * top of the thread's own as its first step) */
static int spare_busy(const struct regs *r)
{
    int n = H->exc_spare_ct;
    if (n < 0)
        return 0;
    u32 sp = n == (int)H->ct_cur ? r->esp : H->cts[n].regs.esp;
    return sp <= H->exc_spare && H->exc_spare - sp <= W98RW_SPARE_STACK;
}

static u8 by_kernel;                /* dpmi_kernel_fault: going back to r does not touch the page again */

/* where the current thread's flat stack is free while it runs on a Win16
 * one (W98RW_TEB_FLAT_ESP), 0 if it does not say */
static u32 flat_esp(void)
{
    u32 teb = H->cts[H->ct_cur].fs ? sel_base(H->cts[H->ct_cur].fs) : 0;
    if (!teb || !prog_ok(teb + W98RW_TEB_FLAT_ESP, 4, 1))
        return 0;
    u32 sp = peek32(teb + W98RW_TEB_FLAT_ESP);
    return sp & 3 ? 0 : sp;
}

/* exception vec (or EXC_KILL) for the current thread, at r */
static int exc_push(struct regs *r, u32 vec)
{
    if (!H->exc_eip || !in_client(r) || !H->cl.bits32 ||
        sel_base(H->exc_ds))
        return 0;
    u32 top = r->esp;
    if (sel_base((u16)r->ss) || !sel_big((u16)r->ss)) {
        /* 16-bit code (a display driver's): the thread's flat stack */
        top = vmm_nesting() ? 0 : flat_esp();
        if (!top)
            return 0;
    }
    u32 sp = (top - sizeof(struct exc_block) - 8) & ~3u, flag = 0;
    if (!prog_ok(sp - EXC_ROOM, sizeof(struct exc_block) + 8 + EXC_ROOM, 1)) {
        sp = (H->exc_spare - sizeof(struct exc_block) - 8) & ~3u;
        if (!H->exc_spare || spare_busy(r) || !prog_ok(sp, sizeof(struct exc_block) + 8, 0))
            return 0;               /* nowhere to deliver: the whole client ends */
        H->exc_spare_ct = (int)H->ct_cur;
        flag = EXC_NO_STACK;
    }
    struct exc_block *b = (struct exc_block *)(sp + 8);
    if (vec == 14 && !(r->err & 1))
        flag |= fmap_page_error(fault_addr) & ~(by_kernel ? W98RW_EXC_DISC : 0);
    b->vec = vec | flag; b->err = vec == EXC_KILL ? 0 : r->err; b->cr2 = vec == 14 ? fault_addr : 0;
    exc_save(b, r);
    ((u32 *)sp)[0] = 0;
    ((u32 *)sp)[1] = (u32)b;
    r->esp = sp;
    r->eip = H->exc_eip;
    r->cs = H->exc_cs;
    r->ss = r->ds = r->es = H->exc_ds;
    if (H->cts[H->ct_cur].fs)
        r->fs = H->cts[H->ct_cur].fs;
    r->eflags &= ~(EFL_TF | 0x400u | EFL_AC);
    return 1;
}
