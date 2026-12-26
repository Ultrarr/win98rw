/* SPDX-License-Identifier: GPL-2.0-or-later
 * The APM BIOS: battery and mains, standby and suspend (Advanced Power
 * Management 1.0-1.2, docs/cleanroom/apm.md).
 *
 * The loader connects the BIOS's 32-bit protected-mode interface while it
 * still runs in real mode (INT 15h AX=5303h) and passes the segments; the
 * kernel makes three consecutive GDT descriptors for them (SEL_APM*) and
 * far calls the entry point with interrupts off (apmcall.asm). Like the
 * APM driver of Windows 98 it tells the BIOS its version (530Eh), turns
 * power management on (5308h) and engages it (530Fh), then asks for the
 * BIOS's events once a second (530Bh), as the specification wants of a
 * driver. Battery and mains come from 530Ah when a program asks.
 *
 * Events go into a ring the hint page counts (sched_hint.power): USER32's
 * power thread waits for the count to change (318h ECX bit 3) and turns
 * them into WM_POWERBROADCAST; it asks the programs before the machine
 * sleeps and answers the BIOS's request (463h). While nobody waits for
 * them (DOS alone, no desktop), the kernel answers a request itself and
 * the machine sleeps at once.
 *
 * Before the machine sleeps the disk cache goes out; when it wakes the
 * PICs get our vectors back, the PIT its rate, and the clocks (the file
 * system's and every VM's BIOS tick count) the RTC's time.
 *
 * Vendor API (KERNEL32, USER32):
 *   460h  EAX = 0: EBX = the connection's APM version (BCD) | the BIOS's
 *         flags (5300h CX) << 16. EAX = 1: no APM
 *   461h  power status: EBX = AC line (530Ah BH) | battery status (BL) << 8
 *         | battery flag (CH) << 16 | percent (CL) << 24, ECX = time left
 *         (DX: seconds, or minutes with bit 15). EAX = 0, 1 no APM, or
 *         100h | the BIOS's error code
 *   462h  event number EBX -> EBX = its code (0: gone from the ring or not
 *         there yet), ECX = the number of the next event to come
 *   463h  EBX = 1 standby, 2 suspend: the machine sleeps now; returns when
 *         it has woken. 4 a request of the BIOS is being worked on, 5 it is
 *         refused. 10000h | code: an event as if the BIOS had sent it (the
 *         tests). EAX as 461h
 */
#include "kernel.h"
#include "pccard.h"
#include "bootinfo.h"
#include "kfs.h"
#include "ifs.h"
#include "vmmint.h"
#include "settings.h"
#include "../common/vendor/platform.h"
#pragma GCC optimize("Os")         /* rarely called: size matters */

/* GDT 12-14: the BIOS's 32-bit code, 16-bit code and data, in this order
 * (its entry finds the data selector after the code ones) */
#define SEL_APM32 0x60
#define SEL_APM16 0x68
#define SEL_APMDS 0x70

u32 apm_bios_call(struct apm_regs *r);      /* apmcall.asm: EFLAGS after */
struct { u32 off; u16 sel; } PACKED apm_entry;

static int on;                      /* connected and in use */
static u16 ver;                     /* the connection's version (BCD) */
static u32 next_poll, next_status;  /* ms */
static u32 last_status;             /* AC and battery flag at the last look */
static u32 woke_ms;                 /* when the machine last woke (its BIOS events then are ours) */
static int woke;
static u16 pending;                 /* a request of the BIOS the power thread has */
static u32 pending_ms, pending_told;
int apm_armed;                      /* a power thread waits (dpmi.c 318h) */

#define RING 16
static u16 ring[RING];
#define POLL_MS 1000
#define STATUS_MS 5000
#define PENDING_MS 30000            /* our choice: then the kernel answers the request itself */
#define TELL_MS 4000                /* "still working on it" (5307h CX=4) this often, 1.1 and later */

/* 0, or the BIOS's error code (AH) */
static u32 bios(struct apm_regs *a)
{
    u32 fl;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(fl) :: "memory");
    u32 f = apm_bios_call(a);
    __asm__ volatile("push %0; popf" :: "r"(fl) : "memory", "cc");
    return f & 1 ? ((a->eax >> 8) & 0xFF) | 0x100 : 0;
}

static u32 call3(u32 ax, u32 bx, u32 cx, struct apm_regs *a)
{
    memset(a, 0, sizeof *a);
    a->eax = ax;
    a->ebx = bx;
    a->ecx = cx;
    return bios(a);
}

/* for VPOWERD: the connection's version, 0 when there is none in use */
u32 apm_version(void) { return on ? ver : 0; }
u32 apm_call(u32 ax, u32 bx, u32 cx, struct apm_regs *a) { return call3(ax, bx, cx, a); }

static u16 all_devices(void) { return ver >= 0x0101 ? 0x0001 : 0xFFFF; }

static void post(u16 code)
{
    ring[sched_hint.power % RING] = code;
    sched_hint.power++;             /* the power thread sees it (ct_ready) */
}

/* the BIOS's tick count (0040:006Ch) of every VM from the RTC's time,
 * with the midnight flag when a day went by */
static void bda_clock(u32 before, u32 now)
{
    u32 sec = now % 86400, ticks = sec * 18 + sec * 20648 / 100000;    /* 1573040 a day */
    int day = now / 86400 != before / 86400;
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *v = &vms[i];
        if (v->state == VM_FREE || v->state == VM_ZOMBIE)
            continue;
        for (u32 k = 0; k < 4; k++)
            *vm_inst(v, 0x46C + k) = (u8)(ticks >> (8 * k));
        if (day)
            *vm_inst(v, 0x470) = 1;
    }
}

/* the machine sleeps (state 1 standby, 2 suspend) and wakes; 0 or the
 * BIOS's error */
/* 0, 100h | the BIOS's code, or what a VxD's power handler refused with */
u32 apm_sleep(u32 state, int flush)
{
    struct apm_regs a;
    int critical = pending == 0x0008;
    u32 no = vpower_suspend(state == 1, critical);
    if (no) {
        if (pending && ver >= 0x0101)
            call3(0x5307, all_devices(), 0x0005, &a);   /* last request rejected */
        pending = 0;
        return no;
    }
    if (flush) {                    /* nothing waits in the caches while the battery may run out */
        ifs_flush();
        kfs_flush();
    }
    u32 before = kfs_clock_reset();
    u8 m1 = inb(0x21), m2 = inb(0xA1);
    kprintf("apm: %s\n", state == 1 ? "standby" : "suspend");
    int cut = vpower_handlers();
    u32 fl;
    __asm__ volatile("pushf; pop %0" : "=r"(fl));
    if (cut) {
        cli();
        vpower_ints_off(state == 1, 0);
    }
    if (state != 1)
        pccard_sleep();
    u32 e = call3(0x5307, all_devices(), state, &a);
    pic_bases(IRQ_BASE, IRQ_BASE + 8);  /* a BIOS may have put back its own vectors */
    outb(0x21, m1);
    outb(0xA1, m2);
    vtd_resync();                   /* and the PIT's rate */
    pccard_wake();
    if (cut) {
        vpower_ints_off(state == 1, 1);
        __asm__ volatile("push %0; popf" :: "r"(fl) : "memory", "cc");
        vpower_resume(state == 1, critical);
    }
    u32 now = kfs_clock_reset();
    bda_clock(before, now);
    pending = 0;
    if (e) {
        kprintf("apm: 5307h %x refused: %x\n", state, e & 0xFF);
        return e;
    }
    kprintf("apm: woke after %u s\n", now - before);
    woke_ms = vtd_ms();
    woke = 1;
    post(critical ? 0x0004 : state == 1 ? 0x000B : 0x0003);    /* critical, standby, normal resume */
    return 0;
}

/* The timer wants the machine to sleep. VxDs' power handlers are not for
 * an interrupt: with any, an event does it. */
static u32 sleep_proc, sleep_queued;
static void sleep_run(struct sregs *f)
{
    sleep_queued = 0;
    apm_sleep(f->edx, 0);
}

static void sleep_from_timer(u32 state)
{
    if (!vpower_handlers()) {
        apm_sleep(state, 0);
        return;
    }
    if (!sleep_proc)
        sleep_proc = vmm_thunk(0x26FFFE, sleep_run);
    if (!sleep_queued)
        sleep_queued = vmmev_global_event(sleep_proc, state);
}

/* an event of the BIOS (or one a test makes) */
static void event(u16 code)
{
    switch (code) {
    case 0x0001: case 0x0009:       /* standby request (system, user) */
    case 0x0002: case 0x000A:       /* suspend request (system, user) */
    case 0x0008:                    /* critical suspend */
        if (!apm_armed) {           /* nobody to ask: sleep now */
            pending = code;
            sleep_from_timer(code == 0x0001 || code == 0x0009 ? 1 : 2);
            return;
        }
        pending = code;
        pending_ms = pending_told = vtd_ms();
        post(code);
        return;
    case 0x0003: case 0x0004: case 0x000B:  /* resumes */
        if (woke && vtd_ms() - woke_ms < 10000)
            return;                 /* we posted it already, when 5307h came back */
        {                           /* the BIOS slept by itself: our clocks stood still */
            u32 before = kfs_clock_now();
            vtd_resync();
            pccard_wake();
            bda_clock(before, kfs_clock_reset());
        }
        post(code);
        return;
    case 0x0007:                    /* update time */
        {
            u32 before = kfs_clock_now();
            bda_clock(before, kfs_clock_reset());
        }
        return;
    default:
        post(code);
    }
}

static u32 status(struct apm_regs *a)
{
    return call3(0x530A, 0x0001, 0, a);
}

/* IRQ 0 (vm_irq0) */
void apm_timer(void)
{
    if (!on)
        return;
    u32 now = vtd_ms_seen();
    if ((int)(now - next_poll) < 0)
        return;
    next_poll = now + POLL_MS;
    struct apm_regs a;
    for (int i = 0; i < 8; i++) {   /* the BIOS's events (80h: no more) */
        if (call3(0x530B, 0, 0, &a))
            break;
        event((u16)a.ebx);
    }
    if (pending && ver >= 0x0101 && now - pending_told >= TELL_MS) {
        pending_told = now;
        call3(0x5307, all_devices(), 0x0004, &a);
    }
    if (pending && now - pending_ms >= PENDING_MS) {
        kprintf("apm: request %x not answered: sleeping\n", pending);
        pending_ms = now;
        sleep_from_timer(pending == 0x0001 || pending == 0x0009 ? 1 : 2);
    }
    if ((int)(now - next_status) >= 0) {    /* mains or battery changed without an event */
        next_status = now + STATUS_MS;
        if (!status(&a)) {
            u32 s = (a.ebx >> 8 & 0xFF) | (a.ecx >> 8 & 0xFF) << 8;
            if (s != last_status) {
                if (last_status != 0xFFFFFFFFu)
                    post(0x0006);
                last_status = s;
            }
        }
    }
}

void apm_vendor_call(struct regs *r)
{
    struct apm_regs a;
    u32 e;
    if (!on) {
        r->eax = 1;
        return;
    }
    switch (r->eax) {
    case W98RW_APM_VERSION:
        r->ebx = ver | (u32)boot.apm_flags << 16;
        r->eax = 0;
        return;
    case W98RW_APM_STATUS:
        e = status(&a);
        r->ebx = (a.ebx >> 8 & 0xFF) | (a.ebx & 0xFF) << 8 | (a.ecx >> 8 & 0xFF) << 16 | (a.ecx & 0xFF) << 24;
        r->ecx = a.edx & 0xFFFF;
        r->eax = e;
        return;
    case W98RW_APM_EVENT: {
        u32 n = r->ebx, last = sched_hint.power;
        r->ebx = n < last && last - n <= RING ? ring[n % RING] : 0;
        r->ecx = last;
        r->eax = 0;
        return;
    }
    case W98RW_APM_SET_STATE:
        if (r->ebx == 1 || r->ebx == 2) {
            r->eax = apm_sleep(r->ebx, 1);
            return;
        }
        if (r->ebx == 4 || r->ebx == 5) {
            e = ver >= 0x0101 ? call3(0x5307, all_devices(), r->ebx, &a) : 0;
            if (r->ebx == 5)
                pending = 0;
            else
                pending_ms = vtd_ms();
            r->eax = e;
            return;
        }
        if (r->ebx >> 16 == 1) {
            event((u16)r->ebx);
            r->eax = 0;
            return;
        }
        break;
    }
    r->eax = 87;
}

INIT void apm_init(void)
{
    struct apm_regs a;
    if (!boot.apm_ver)
        return;
    gdt_set(SEL_APM32 >> 3, seg_desc(0xC0000000u + ((u32)boot.apm_cs32 << 4), 0xFFFF, 0x9A, 0x4));
    gdt_set(SEL_APM16 >> 3, seg_desc(0xC0000000u + ((u32)boot.apm_cs16 << 4), 0xFFFF, 0x9A, 0x0));
    gdt_set(SEL_APMDS >> 3, seg_desc(0xC0000000u + ((u32)boot.apm_ds << 4), 0xFFFF, 0x92, 0x0));
    apm_entry.off = boot.apm_entry;
    apm_entry.sel = SEL_APM32;
    ver = 0x0100;
    if (setting_is_off(vmm_getenv("W98RW_APM"))) {
        call3(0x5304, 0, 0, &a);    /* the BIOS manages power by itself again */
        kprintf("apm: BIOS %x, off (W98RW_APM)\n", boot.apm_ver);
        return;
    }
    if (boot.apm_ver >= 0x0101 && !call3(0x530E, 0, 0x0102, &a))
        ver = (u16)a.eax;           /* the version both of us speak */
    if (ver > 0x0102)
        ver = 0x0102;
    call3(0x5308, all_devices(), 1, &a);    /* power management on */
    if (ver >= 0x0101)
        call3(0x530F, 0x0001, 1, &a);       /* engaged */
    last_status = 0xFFFFFFFFu;
    on = 1;
    u32 e = status(&a);
    kprintf("apm: BIOS %x, version %x, flags %x; AC %x battery %x flag %x %u%% time %x (%x)\n",
            boot.apm_ver, ver, boot.apm_flags, a.ebx >> 8 & 0xFF, a.ebx & 0xFF, a.ecx >> 8 & 0xFF,
            a.ecx & 0xFF, a.edx & 0xFFFF, e);
}
