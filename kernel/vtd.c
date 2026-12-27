/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual timer (VTD): each VM has its own PIT channel 0.
 *
 * Games reprogram channel 0 (fast ticks for music and timing) and read its
 * counter. Each VM sees its own rate and count; the real PIT runs in mode 2
 * at the fastest rate any VM asked for, and a VM's timer IRQ is due when
 * enough real counts have passed while it ran (like 9x, a VM that is not
 * running does not collect ticks). Channels 1 and 2 (PC speaker) stay real.
 *
 * DPMI clients run with IOPL 3 and reach the real PIT directly; that is
 * fine while they run alone in VM 1.
 *
 * While the PC speaker plays samples (pcspk.c) the PIT runs at the sample
 * rate instead, and the interrupt's fast path (isr.asm) comes here only
 * every pcspk.k-th interrupt: the period the rest of the kernel sees
 * (vtd_real_period) is k sample periods, and the count into it is made of
 * the fast interrupts since the last slow one (clock.sub on the hint page,
 * where KERNEL32 finds it too) and the PIT's count in the current sample
 * period.
 *
 * Time-outs of VxDs (vmmev.c, ios.c) are exact to 5 ms, as on Windows 98 SE,
 * whose PIT always runs at 5 ms. Ours keeps the period the VMs want (the
 * base period, 55 ms on an idle desktop) and gets one interrupt more
 * where a time-out is due (vtd_arm): one PIT period that is shorter, one
 * up to the end of the base period, then the base period again. The
 * threads of the Win32 programs get the same: 5 ms steps while two of them
 * want the CPU, and one step where a wait with a time ends (dpmi_tick_due). */
#include "kernel.h"
#include "usb.h"

static u32 vtd_real_period = 65536; /* from one IRQ 0 to the next, the one that runs now */
static u32 want_period = 65536;     /* what the VMs asked for (at least 64) */
static u32 base_period = 65536;     /* the same as the PIT can do it (whole samples) */
static u32 hw_period = 65536;       /* what the PIT runs at */
/* clock_ms is the hint page's ms: time since boot in ms; clock_frac: PIT
 * counts * 1000 not yet in it. The rest is there too: KERNEL32 reads the PIT
 * itself (common/vendor/clock.h), a call into the kernel cost it more. */
struct sched_hint sched_hint __attribute__((aligned(4096), section(".bss.pagealigned")));
#define clock_ms sched_hint.ms
#define clock_frac sched_hint.clock.frac
#define clock_last sched_hint.clock.last
#define clock_counts sched_hint.clock.counts    /* PIT counts since boot */
#define clock_sub sched_hint.clock.sub  /* fast interrupts since the last slow one */
static u32 clock_wraps;              /* pcspk.slow at clock_last */
static u8 clock_early;              /* a read saw the counter start over before that IRQ 0 came */
static u32 restart_cost;            /* PIT counts that pass while restart() programs it */

/* When interrupts come, in PIT counts since boot (the low half of
 * clock_counts), as the PIT was programmed: free of the handler's delay */
static u32 start_at;                /* the PIT period that runs now began */
static u32 next_at = 65536;         /* its IRQ 0 */
static u32 late_at;                 /* the one of the period before, still waiting (late) */
static u32 base_next = 65536;       /* the end of the base period */
static u32 tick_at;                 /* the last IRQ 0 that came */
u32 vtd_tick_counts;                /* from the one before to it */
static u8 late;
static u8 started;                  /* restart() ran before */
static u8 samples;                  /* the PIT runs at the sample rate */
u8 vtd_hold;                        /* vtd_arm waits: IRQ 0's end, or a VxD's interrupt's, calls it */

static u32 clock_read(int irq);

static void clock_add(u32 d)
{
    clock_counts += d;
    clock_frac += d * 1000;
    clock_ms += clock_frac / 1193182;
    clock_frac %= 1193182;
}

/* Channel 0 starts over now: at the sample rate while the PC speaker
 * plays samples, else at p counts. Interrupts are off. */
static void restart(u32 p)
{
    u32 hw = p, k = 1;
    outb(0x20, 0x0A);
    u8 waits = inb(0x20) & 1;       /* an interrupt still waiting is of the old period */
    if (started) {                  /* the time up to now, before the counter starts over */
        clock_read(waits && !clock_early);
        if (hw_period == vtd_real_period)
            waits |= clock_early;
    }
    if (waits && !late) {
        late = 1;
        late_at = next_at;
    }
    if (pcspk_div) {                /* PC speaker samples: the PIT at the sample rate */
        hw = pcspk_div;
        k = p / hw ? p / hw : 1;
    }
    samples = pcspk_div != 0;
    outb(0x43, 0x34);               /* channel 0, low/high byte, mode 2 */
    outb(0x40, (u8)hw);
    outb(0x40, (u8)(hw >> 8));      /* 65536 is written as 0 */
    clock_early = waits;
    clock_add(restart_cost);
    hw_period = hw;
    pcspk.k = k;
    clock_sub = 0;
    vtd_real_period = hw * k;
    start_at = (u32)clock_counts;
    next_at = start_at + vtd_real_period;
    started = 1;
    clock_last = 0;                 /* the counter starts over */
    sched_hint.clock.period = samples ? 0 : hw;
    sched_hint.clock.sample = samples ? hw : 0;
    clock_wraps = pcspk.slow;
}

static void program_real(u32 p)
{
    want_period = p;
    restart(p);
    base_period = vtd_real_period;
    base_next = next_at;
    /* vtd_ms() runs at least once per period (IRQ 0), and each call adds
     * less than a period: so it is never more than this past clock_ms */
    sched_hint.slack = (base_period * 1000 + 1193181) / 1193182 + 1;
    vtd_arm();
}

#define TO_STEP 5u                  /* ms, as SE's timer */
#define TO_STEP_COUNTS 5965u
#define TO_NEAR 1193u               /* this close to the end of the base period, that will do */

/* The next IRQ 0 comes at at, if it does not already. Interrupts are off. */
static void aim(u32 at)
{
    int off = (int)(at - next_at);
    if (off >= -(int)TO_NEAR && off <= 64)  /* restart() below may be later than asked */
        return;
    vtd_ms();
    if (samples) {                  /* only how many samples it takes changes */
        u32 k = (at - start_at + hw_period - 1) / hw_period;
        if ((int)(at - start_at) <= 0 || k <= clock_sub)
            k = clock_sub + 1;
        if (k < 2)                  /* 1 is what vtd.c takes for no samples */
            k = 2;
        pcspk.k = k;
        vtd_real_period = hw_period * k;
        next_at = start_at + vtd_real_period;
        return;
    }
    u32 left = at - (u32)clock_counts - restart_cost;
    if (at == base_next && (int)(left + TO_NEAR) >= (int)base_period) {
        restart(base_period);       /* a whole one, from now */
        base_next = next_at;
    } else {
        restart((int)left < (int)TO_NEAR / 2 ? TO_NEAR / 2 : left);
    }
}

/* When the timer has to come for a VxD or a thread (vtd_ms); 0: never */
static int first_due(u32 *due)
{
    u32 d;
    int ev = vmmev_next(due);
    if (dpmi_tick_due(&d) && (!ev || (int)(d - *due) < 0))
        ev = 1, *due = d;
    if (fdc_due(&d) && (!ev || (int)(d - *due) < 0))
        ev = 1, *due = d;
    return ev;
}

/* The next interrupt: the end of the base period or, before it, the 5 ms
 * step at which the first time-out is due. Called when that may have
 * changed: at the end of IRQ 0, when a time-out is made and when a second
 * thread wants the CPU (vtd_want). A base period of 5 ms or less serves
 * them itself. */
void vtd_arm(void)
{
    u32 due, at = base_next;
    if (vtd_hold)
        return;
    u32 fl = irq_off();
    if (base_period > TO_STEP_COUNTS && first_due(&due)) {
        if ((int)(due - clock_ms) <= 0)
            due = clock_ms + 1;     /* also one that could not run at this tick */
        due += TO_STEP - 1;
        due -= due % TO_STEP;
        u32 ms = due - clock_ms;
        if (ms <= 60) {
            u32 t = (u32)clock_counts + (ms * 1193182u - clock_frac + 999) / 1000;
            if ((int)(base_next - t) > (int)TO_NEAR)
                at = t;
        }
    }
    aim(at);
    irq_restore(fl);
}

/* The next IRQ 0 may be too far off for a thread that waits for the CPU:
 * dpmi.c asks before it looks whether there is one */
int vtd_far(void) { return vtd_real_period > TO_STEP_COUNTS + TO_NEAR; }

/* There is one. Reads the clock, so vtd_ms_seen() is exact behind it. */
void vtd_want(void)
{
    vtd_ms();
    vtd_arm();
}

/* what is left in counter 0 of its period, 1 to 65536 */
static u32 latched_count(void)
{
    outb(0x43, 0x00);               /* latch channel 0 */
    u32 c = inb(0x40);
    c |= (u32)inb(0x40) << 8;
    return c ? c : 65536;
}

/* the count left in vtd_real_period, 1 to vtd_real_period (mode 2 counts
 * down to 1 and reloads) */
static u32 real_count(void)
{
    u32 c = latched_count();
    if (hw_period == vtd_real_period)
        return c;
    if (c > hw_period)
        c = hw_period;
    return vtd_real_period - clock_sub * hw_period - (hw_period - c);
}

/* PIT counts since *last, a counter value from the call before, read
 * from the counter itself: for a short busy wait with interrupts off.
 * vtd_ms stands still then while the PIT ticks at the PC speaker's sample
 * rate (the periods are counted by IRQ 0), this does not. Call it more
 * often than once per PIT period; a period missed only makes the wait
 * longer. *last = 0 starts a measurement. */
u32 vtd_elapsed(u32 *last)
{
    u32 c = latched_count();
    if (c > hw_period)
        c = hw_period;
    u32 d = !*last ? 0 : *last >= c ? *last - c : *last + hw_period - c;
    *last = c;
    return d;
}

/* the time vtd_ms last saw, without reading the PIT: for bookkeeping
 * that can be a PIT period late (a thread's quantum) */
u32 vtd_ms_seen(void) { return clock_ms; }
u32 vtd_ms_slack(void) { return sched_hint.slack; }

/* The clock from the real PIT. The counter alone does not tell whether a
 * period passed since the last read when it is again as far into its
 * period or farther: IRQ 0 does (irq = 1), once for each time the counter
 * started over, before or after a read saw that. Without that a clock that
 * only IRQ 0 reads loses a period whenever an interrupt is served no
 * sooner after the reload than the one before. */
static u32 clock_read(int irq)
{
    /* c: how far into the period, 0 (just reloaded) to p - 1. The modulo
     * is for a count outside the expected period. */
    u32 p = vtd_real_period, left = real_count();
    if (left > p)
        left %= p;
    u32 c = left ? p - left : 0;
    u32 d;
    if (hw_period == p) {
        int over = c < clock_last;
        if (irq && !clock_early)
            over = 1;
        else if (irq)               /* seen already; a second one may be waiting */
            clock_early = over && (pic_pending() & 1);
        else if (over)
            clock_early = 1;
        d = over ? p - clock_last + c : c - clock_last;
    } else {
        /* PC speaker samples: the fast path counts the periods that
         * ended (pcspk.slow). A sample period that ended while interrupts
         * were off is not counted yet, though the PIT started over: the
         * time stands still until it is. */
        u32 w = pcspk.slow;
        if (w == clock_wraps && c < clock_last)
            return clock_ms;
        d = w == clock_wraps ? c - clock_last : (w - clock_wraps - 1) * p + p - clock_last + c;
        clock_wraps = w;
    }
    clock_last = c;
    clock_add(d);
    return clock_ms;
}

/* Milliseconds since boot: works with interrupts off as long as it is
 * called at least once per PIT period. */
u32 vtd_ms(void) { return clock_read(0); }
/* the same from the IRQ 0 handler, once for each interrupt */
u32 vtd_ms_irq0(void)
{
    u32 at = next_at, ms = clock_read(1);
    if (late) {
        late = 0;
        at = late_at;
    } else {
        /* Interrupts were off for longer than a period: the PIC keeps one
         * IRQ 0 of several, and this one is of the PIT period that runs. */
        u32 began = (u32)clock_counts - clock_last;
        if (!samples && (int)(began - at) > (int)(vtd_real_period / 2) && !(pic_pending() & 1))
            at = began;
        start_at = at;
        next_at = at + vtd_real_period;
    }
    vtd_tick_counts = at - tick_at;
    tick_at = at;
    if ((int)(at - base_next) >= 0) {
        base_next += base_period;
        if ((int)(at - base_next) >= 0)
            base_next = at + base_period;
    }
    /* A short period would repeat, and the clock miss it, while the
     * time-outs run with interrupts off: the base period goes on first */
    if (vtd_real_period < TO_STEP_COUNTS / 2 && base_period > TO_STEP_COUNTS)
        aim(base_next);
    vtd_hold = 1;                   /* until vtd_irq0_end */
    return ms;
}

/* the end of what IRQ 0 does: the time-outs that were due have run */
void vtd_irq0_end(void)
{
    vtd_hold = 0;
    vtd_arm();
}

/* The period VxDs are told (VTD_Get_Interrupt_Period): how exact their
 * time-outs are */
u32 vtd_period_counts(void) { return base_period < TO_STEP_COUNTS ? base_period : TO_STEP_COUNTS; }

/* The clock was late by ms (pcspk.c: interrupts were lost while the PIT
 * ticked at the sample rate): it jumps ahead. */
void vtd_add_ms(u32 ms)
{
    u32 d = ms * 1193u + ms * 182u / 1000;  /* 1193.182 PIT counts a ms */
    clock_ms += ms;
    clock_counts += d;
    start_at += d;                  /* the VMs' ticks and the PIT go on as before */
    next_at += d;
    late_at += d;
    tick_at += d;
    base_next += d;
}

u64 vtd_counts(void)
{
    vtd_ms();
    return clock_counts;
}

/* The PIT as the VMs want it, whatever was written to it directly (a
 * DOS program that had the machine, dpmi.c) */
void vtd_resync(void)
{
    vtd_recalc();
    program_real(want_period);
}

/* the shorter period; p = 0: nobody asks */
static u32 faster(u32 m, u32 p) { return p && p < m ? p : m; }

void vtd_recalc(void)
{
    u32 m = 65536;
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *v = &vms[i];
        if (vm_alive(v) && !v->pit.stopped && v->pit.period < m)
            m = v->pit.period;
    }
    m = faster(m, ntk_period);      /* WDM timers (ntk.c) */
    m = faster(m, mm_period);       /* multimedia timers of Win32 programs (dpmi.c) */
    m = faster(m, vxd_period);      /* VTD_Begin_Min_Int_Period (vxdsys.c) */
    m = faster(m, usb_period);      /* USB input and serial devices (usb.c) */
    m = faster(m, spk_period);      /* silence on the PC speaker: sound may follow (pcspk.c) */
    if (m < 64)
        m = 64;                     /* about 18.6 kHz, enough for PC speaker sound */
    if (m != want_period)
        program_real(m);
}

/* The PC speaker starts (div: PIT counts a sample) or stops (0) playing
 * samples: the PIT runs at their rate (pcspk.c). */
void vtd_speaker_rate(u32 div)
{
    pcspk_div = div;
    program_real(want_period);
}

int vtd_tick(struct vm *v)
{
    struct pit *t = &v->pit;
    if (t->stopped)
        return 0;
    t->acc += vtd_tick_counts;
    if (t->acc < t->period)
        return 0;
    t->acc %= t->period;
    if (t->mode == 0 || t->mode == 1 || t->mode == 4 || t->mode == 5)
        t->stopped = 1;             /* one-shot modes fire once */
    return 1;
}

/* The count the VM would read now. */
static u16 vcount(struct pit *t)
{
    if (t->stopped)
        return 0;
    u32 p = t->period;
    u32 e = (t->acc + (start_at - tick_at) + vtd_real_period - real_count()) % p;
    if (t->mode == 3 || t->mode == 7) { /* square wave counts down by 2, twice */
        u32 h = p / 2 ? p / 2 : 1;
        return (u16)(p - 2 * (e % h));
    }
    return (u16)(p - e);
}

static void set_count(struct pit *t, u32 c)
{
    t->period = c > 1 ? c : 65536;
    if (c == 1)
        t->period = 2;
    t->acc = 0;
    t->stopped = 0;
    vtd_recalc();
}

static u32 pit_in(u16 port, int size)
{
    struct pit *t = &vm_cur->pit;
    (void)size;
    if (port != 0x40)
        return inb(port);
    u16 val = t->latched ? t->latch : vcount(t);
    u8 b;
    switch (t->rw) {
    case 1: b = (u8)val; t->latched = 0; break;
    case 2: b = (u8)(val >> 8); t->latched = 0; break;
    default:
        b = t->rflip ? (u8)(val >> 8) : (u8)val;
        if (t->rflip)
            t->latched = 0;
        t->rflip ^= 1;
        break;
    }
    return b;
}

static void latch(struct pit *t)
{
    if (!t->latched) {
        t->latch = vcount(t);
        t->latched = 1;
        t->rflip = 0;
    }
}

static void pit_out(u16 port, u32 val, int size)
{
    struct pit *t = &vm_cur->pit;
    u8 v = (u8)val;
    (void)size;
    if (port == 0x43) {
        u8 sc = v >> 6;
        if (sc == 3) {              /* read-back: we latch counts only */
            if (!(v & 0x20) && (v & 2))
                latch(t);
            if (v & 0x0C)
                outb(0x43, v & ~2u);
            return;
        }
        if (sc) {                   /* channels 1 and 2 are real */
            outb(0x43, v);
            return;
        }
        u8 rw = (v >> 4) & 3;
        if (!rw) {
            latch(t);
            return;
        }
        t->rw = rw;
        t->mode = (v >> 1) & 7;
        t->wflip = t->rflip = t->latched = 0;
        return;
    }
    switch (t->rw) {
    case 1: set_count(t, v); break;
    case 2: set_count(t, (u32)v << 8); break;
    default:
        if (!t->wflip) {
            t->wlo = v;
            t->wflip = 1;
        } else {
            t->wflip = 0;
            set_count(t, t->wlo | ((u32)v << 8));
        }
        break;
    }
}

INIT void vtd_init(void)
{
    struct pit *t = &vm_cur->pit;
    t->period = 65536;              /* what the BIOS set up */
    t->mode = 3;
    t->rw = 3;
    program_real(65536);
    /* what restart() loses between reading the counter and starting it
     * again: five port accesses, timed on 21 */
    u32 best = 0xFFFF;              /* the quickest of a few: the first runs from cold caches */
    for (u32 n = 0; n < 4; n++) {
        u32 c = real_count(), d = c;
        for (u32 i = 0; i < 7; i++)
            d = real_count();
        if (c > d && c - d < best)
            best = c - d;
    }
    restart_cost = best < 0xFFFF ? best * 5 / 21 : 0;
    v86_port_hook(0x40, pit_in, pit_out);
    v86_port_hook(0x43, pit_in, pit_out);
}
