/* SPDX-License-Identifier: GPL-2.0-or-later
 * GDT, TSS (with a full I/O permission bitmap) and IDT. */
#include "kernel.h"

struct tss {
    u32 link, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u32 es, cs, ss, ds, fs, gs, ldt;
    u16 trap, iomap;
    u8 iobitmap[8192 + 1];  /* all zero: V86 code may use every port */
} PACKED;

static struct tss tss __attribute__((aligned(16)));

static u64 gdt[64];
static u64 idt[256];
extern const u32 isr_table[256];

#define SEL_TSS 0x28

u64 seg_desc(u32 base, u32 limit, u8 access, u8 flags)
{
    return (u64)(limit & 0xFFFF) | ((u64)(base & 0xFFFFFF) << 16) |
           ((u64)access << 40) | ((u64)((limit >> 16) & 0xF) << 48) |
           ((u64)(flags & 0xF) << 52) | ((u64)(base >> 24) << 56);
}

void io_trap(u16 port, int trap)
{
    if (trap)
        tss.iobitmap[port / 8] |= (u8)(1u << (port % 8));
    else
        tss.iobitmap[port / 8] &= (u8)~(1u << (port % 8));
}

void gdt_set(int idx, u64 desc)
{
    gdt[idx] = desc;
}

/* A GDT selector for a VxD (_Allocate_GDT_Selector); 0 if none left. */
u16 gdt_alloc(u64 desc)
{
    for (u32 i = GDT_FIRST_FREE; i < NELEM(gdt); i++)
        if (!gdt[i]) {
            gdt[i] = desc;
            return (u16)(i << 3 | ((desc >> 45) & 3));
        }
    return 0;
}

u64 gdt_get(u16 sel)
{
    u32 i = sel >> 3;
    return (sel & 4) || i >= NELEM(gdt) ? 0 : gdt[i];
}

int gdt_free(u16 sel)
{
    u32 i = sel >> 3;
    if (i < GDT_FIRST_FREE || i >= NELEM(gdt) || !gdt[i] || (sel & 4))
        return 0;
    gdt[i] = 0;
    return 1;
}

void tss_set_esp0(u32 esp0)
{
    tss.esp0 = esp0;
}

u32 tss_get_esp0(void) { return tss.esp0; }

COLD void gdt_init(void)
{
    struct { u16 limit; u32 base; } PACKED gdtr;

    gdt[0] = 0;
    gdt[1] = seg_desc(0, 0xFFFFF, 0x9A, 0xC);    /* kernel code */
    gdt[2] = seg_desc(0, 0xFFFFF, 0x92, 0xC);    /* kernel data */
    gdt[3] = seg_desc(0, 0xFFFFF, 0xFA, 0xC);    /* user code (for later) */
    gdt[4] = seg_desc(0, 0xFFFFF, 0xF2, 0xC);    /* user data */
    tss.ss0 = SEL_KDATA;
    tss.iomap = (u16)((uptr)tss.iobitmap - (uptr)&tss);
    tss.iobitmap[8192] = 0xFF;
    gdt[5] = seg_desc((u32)&tss, sizeof tss - 1, 0x89, 0x0);
    /* 0040h: the BIOS data area for protected-mode clients, as Windows
     * has it (DOS/4GW reads the timer count with it) */
    gdt[8] = seg_desc(0x400, 0xFFFF, 0xF2, 0x0);

    gdtr.limit = sizeof gdt - 1;
    gdtr.base = (u32)gdt;
    __asm__ volatile(
        "lgdt %0\n"
        "ljmp $0x08, $1f\n"
        "1: mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n mov %%ax, %%es\n mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n mov %%ax, %%ss\n"
        "mov $0x28, %%ax\n ltr %%ax\n"
        :: "m"(gdtr) : "eax", "memory");
}

INIT void idt_init(void)
{
    struct { u16 limit; u32 base; } PACKED idtr;
    for (int i = 0; i < 256; i++) {
        u32 h = isr_table[i];
        /* 32-bit interrupt gate, DPL 0: a software INT from V86 mode
         * raises #GP, which the V86 monitor turns into a real-mode INT. */
        idt[i] = (u64)(h & 0xFFFF) | ((u64)SEL_KCODE << 16) |
                 ((u64)0x8E << 40) | ((u64)(h >> 16) << 48);
    }
    idtr.limit = sizeof idt - 1;
    idtr.base = (u32)idt;
    __asm__ volatile("lidt %0" :: "m"(idtr) : "memory");
}

static const char *const exc_name[20] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound",
    "invalid opcode", "no FPU", "double fault", "FPU segment overrun",
    "invalid TSS", "segment not present", "stack fault",
    "general protection", "page fault", "reserved", "FPU error",
    "alignment check", "machine check", "SIMD"
};

void dump_regs(const struct regs *r)
{
    kprintf("vec=%u err=%x eip=%p cs=%x eflags=%p\n", r->vec, r->err, r->eip, r->cs, r->eflags);
    kprintf("eax=%p ebx=%p ecx=%p edx=%p\n", r->eax, r->ebx, r->ecx, r->edx);
    kprintf("esi=%p edi=%p ebp=%p cr2=%p\n", r->esi, r->edi, r->ebp, read_cr2());
    if (r->eflags & EFL_VM) {
        kprintf("v86 ss:sp=%x:%x ds=%x es=%x\n", r->ss, r->esp, r->v86_ds, r->v86_es);
    } else if (!(r->cs & 3)) {
        const u32 *sp = &r->esp;    /* ring 0: the stack goes on where the frame ends */
        kprintf("stack %p:", sp);
        for (u32 i = 0; i < 16; i++)
            kprintf(" %p", sp[i]);
        kprintf("\n");
    }
}

volatile u32 irq_events;

/* Something a thread waiting for input (318h, ECX bit 0) wants to see,
 * that comes without an interrupt of its own: a USB mouse's movement
 * (polled from the timer), an event for the display owner. It wakes as on
 * a keyboard interrupt, and Sleep(0) asks the scheduler again (31Ch). */
void wake_input_waiters(void)
{
    __atomic_add_fetch(&irq_events, 1, __ATOMIC_RELAXED);   /* an IRQ may count too */
    sched_hint.alone = 0;
}

/* Kernel code that serves the protected-mode client (INT 31h, the vendor
 * API, an interrupt pushed on its stack) reads and writes the client's
 * memory through the pointers and the stack the client has. When such an
 * access faults, the client is at fault, not the kernel: the work for it
 * is dropped where it was and the client gets the page fault
 * (dpmi_kernel_fault). client_armed: the client's frame while that work
 * goes on. */
static struct jbuf client_jb;
static struct regs *client_armed;

/* Another kernel stack is about to run (fsdcall.c): a fault there does not
 * end the client's call. What was armed, to be given back. */
struct regs *client_disarm(struct regs *r)
{
    struct regs *was = client_armed;
    client_armed = r;
    return was;
}
static u32 client_cr2, client_err, client_keip;
extern char vxdcall_text[], vxdcall_end[], iosent_text[], iosent_end[];

/* A page fault with a cause the kernel knows: 1 if it is dealt with. The
 * code that made it is V86 code, the protected-mode client or (neither)
 * the kernel. */
static int page_fault(struct regs *r, int from_v86, int from_client)
{
    uptr at = read_cr2();
    /* planar video memory of a DOS window: first, for every access to it
     * comes here */
    if (at - 0xA0000 < 0x10000 && (from_v86 || from_client) && vvga_fault(r, at, from_client))
        return 1;
    if (!from_v86 && !from_client && mm_lazy_fault(at))
        return 1;                   /* the kernel's own data, touched for the first time */
    if ((from_v86 || from_client) && dpmi_null_fault(r, at))
        return 1;                   /* the null-pointer page, for code that may read it */
    if (from_client && !(r->err & 1) && (vflat_fault(at) || vbank_fault(at, r)))
        return 1;
    /* a page of the swap file or of a file, touched by a Win32 program's
     * own code or by its call of a system DLL: the thread may wait for it
     * while others run (kio.c), and touches it again then */
    int k;
    u8 called;
    if (from_client && !kio_ctx.kind && dpmi_fault_may_wait(r, at, &called)) {
        kio_ctx.kind = KIO_THREAD;
        kio_ctx.rewind = 0;
        kio_ctx.eax = r->eax;
        kio_ctx.r = r;
        kio_ctx.called = called;
        k = mm_fault(at, 1);
        kio_ctx.kind = KIO_NONE;
        kio_ctx.called = 0;
        kio_ctx.r = NULL;
        if (k && dpmi_fault_may_wait(r, read_cr2(), &called))    /* r may be someone else by now */
            dpmi_fault_turn(r);
    } else {
        int disk = from_client && mm_on_disk(at);
        k = mm_fault(at, from_v86 || from_client);
        if (k && disk)
            dpmi_cold_fault(r, at);
    }
    if (k)
        return 1;                   /* first touch of a demand-zero page, or a page in the swap file */
    if (!from_v86 && !from_client && vvga_kfault(at, r->err))
        return 1;                   /* the kernel reads a file there for the VM */
    return vmmv86_fault(at) ||      /* a V86 page a VxD fills in */
           vmm_invalid_page(r, at); /* a VxD's Hook_Invalid_Page_Fault */
}

/* A VxD's own code, or the end of a service it called, when interrupts
 * are on for it again */
static int in_vxd(u32 eip)
{
    return !in_kernel_text(eip) || (eip >= (u32)vxdcall_text && eip < (u32)vxdcall_end) ||
           (eip >= (u32)iosent_text && eip < (u32)iosent_end);
}

/* Hardware interrupt irq */
static void hw_irq(struct regs *r, u32 irq, int from_v86, int from_client)
{
    int in_vm = from_v86 || from_client;
    if (!irq && pcspk.pass) {
        pcspk.pass = 0;         /* a speaker tick, ended (isr.asm) */
        return;
    }
    if (irq && !(ata_lines >> irq & 1) && !(irq == 12 && input_mouse_on())) {  /* the mouse: a packet counts, not each byte */
        irq_events++;           /* wakes threads waiting for input (dpmi.c) */
        sched_hint.alone = 0;
    }
    if (!irq)
        vpicd_sync_sys();       /* the system VM's direct PIC mask writes */
    if (irq > 2) {
        u8 held = vtd_hold;
        vtd_hold = 1;           /* the timer is set once, for what is left after vmmev_run */
        int taken = vpicd_hw_int(irq, in_vm);
        if (taken && (ata_lines >> irq & 1) && in_vm)
            kio_irq_wake(r);    /* a thread or VM whose read just ended */
        if (taken && in_vm)
            vmmev_run();        /* the events its VxD scheduled run now, not at the next tick */
        vtd_hold = held;
        vtd_arm();
        if (taken && from_client && vm_cur == dpmi_vm)
            dpmi_input_turn(r);
        if (taken)
            return;             /* a VxD owns it, or a VM that does not run */
    }
    if (in_vm && irq <= 1) {
        v86_stats_irq++;
        if (irq == 0) {
            vm_irq0(r);         /* virtual timer and scheduler */
            kio_irq_wake(r);    /* a disk wait that ended where nobody could be switched */
        } else {
            vm_irq1(r);         /* keyboard goes to the focused VM */
            if (from_client && vm_cur == dpmi_vm && !(r->eflags & EFL_VM))
                dpmi_input_turn(r);
        }
        return;
    }
    if (from_v86) {
        /* The BIOS/DOS handler in VM 1 does its own EOI (or a DOS
         * VM's client's protected-mode handler, dpmi_rm_irq). */
        v86_stats_irq++;
        vm_raise(r, irq);
        return;
    }
    if (from_client && !dpmi_vif(r)) {
        vm_irq_kernel(irq, 0);  /* a DOS VM's client with interrupts off: held */
        return;
    }
    if (from_client) {
        v86_stats_irq++;
        dpmi_irq(r, vpic_vector(irq));
        return;
    }
    /* The kernel runs with interrupts off, except where it waits; a VxD
     * may have them on (vxdcall.asm) */
    vm_irq_kernel(irq, in_vxd(r->eip));
}

static void dispatch(struct regs *r)
{
    int from_v86 = (r->eflags & EFL_VM) != 0;
    int from_client = !from_v86 && (r->cs & 3) == 3;

    if (from_v86 || from_client)
        mm_pins_clear();            /* what the kernel worked on for a program is done */
    if (r->vec >= IRQ_BASE && r->vec < IRQ_BASE + 16) {
        hw_irq(r, r->vec - IRQ_BASE, from_v86, from_client);
        return;
    }
    if (r->vec == 2 && vmm_nmi(r))
        return;                     /* an NMI that a VxD handles */
    if (r->vec == 14 && page_fault(r, from_v86, from_client))
        return;
    if (r->vec == 1) {
        if (from_client && (vbank_trap(r) || dpmi_null_step(r) || dpmi_if_step(r)))
            return;
#ifdef OPEN_STEP
        if (from_client && dpmi_open_step(r))
            return;
#endif
        if (dpmi_ret_trap(r))
            return;                 /* a system DLL's call is over, and the thread's quantum was */
        if (dpmi_debug_trap(r))
            return;                 /* a DPMI watchpoint the kernel touched */
    }
    if (!from_v86 && !from_client && (r->vec == 0x20 || r->vec == 0x2E)) {
        if (r->vec == 0x20)
            vmm_int20(r);           /* VxD dynalink (VMMCall/VxDCall) */
        else
            vmm_int2e(r);           /* a Windows NT kernel function by number */
        return;
    }
    /* a VxD that uses the FPU saves the state it finds: the running VM's
     * (the kernel's own code has no FPU instruction that can come here) */
    int from_vxd = !from_v86 && !from_client && r->eip >= KBASE && !in_kernel_text(r->eip);
    if (r->vec == 7 && (from_v86 || from_client || from_vxd) && vm_nm(r))
        return;
    if (from_client && dpmi_trap(r))
        return;
    if (from_v86) {
        if ((r->vec == 13 && v86_trap(r)) || (r->vec == 6 && v86_ud(r)))
            return;
        if (vmm_fault(r, FAULT_V86))
            return;
        switch (r->vec) {
        case 0: case 1: case 3: case 4: case 5: case 6: case 7:
            /* What the CPU would do in real mode. */
            v86_reflect(r, (u8)r->vec);
            return;
        }
    }
    if (from_v86 && vm_fault_exit(r, r->vec))
        return;
    if (!from_v86 && !from_client && r->vec == 14 && client_armed && client_armed == vm_frame &&
        !vmm_nesting() && in_kernel_text(r->eip)) {
        client_cr2 = read_cr2();
        client_err = r->err;
        client_keip = r->eip;
        k_longjmp(&client_jb, 1);
    }
    if (!from_v86 && !from_client && vmm_fault(r, FAULT_VMM))
        return;
    if (!from_v86 && !from_client)
        vmm_guard_fault(r, r->vec < 20 ? exc_name[r->vec] : "interrupt");
    dump_regs(r);
    panic("%s %s (vector %u)", from_v86 ? "V86" : "kernel",
          r->vec < 20 ? exc_name[r->vec] : "interrupt", r->vec);
}

/* see isr.asm: .espfix */
u32 espfix_frame[5];
struct { u32 esp; u16 ss; } PACKED espfix_ptr;
#define SEL_ESPFIX 0x48

int isr_dispatch(struct regs *r)
{
    int to_vm = (r->eflags & EFL_VM) || (r->cs & 3) == 3;
    /* The 486 can leave the high halves of segment slots intact on
     * interrupt entry. Clear them before anyone uses a V86 segment as
     * a paragraph address, including the #GP instruction fetch. */
    if (r->eflags & EFL_VM) {
        r->cs &= 0xFFFF;
        r->ss &= 0xFFFF;
        r->v86_es &= 0xFFFF;
        r->v86_ds &= 0xFFFF;
        r->v86_fs &= 0xFFFF;
        r->v86_gs &= 0xFFFF;
    }
    if (to_vm) {
        vm_frame = r;
        vmm_client_enter(r);
    }
    int thread_call = to_vm ? dpmi_thread_call(r) : 0;
    if (thread_call) {
        mm_pins_clear();
        if (thread_call == 2)
            return 0;
    } else if (to_vm && !(r->eflags & EFL_VM)) {
        if (!k_setjmp(&client_jb)) {
            client_armed = r;
            dispatch(r);
            client_armed = NULL;
        } else {
            client_armed = NULL;
            dpmi_kernel_fault(r, client_cr2, client_err, client_keip);
        }
    } else {
        dispatch(r);
    }
    if (to_vm && !(r->eflags & EFL_VM) && (r->cs & 3) != 3)
        dpmi_check_frame(r);        /* what a client's stack said */
    if (!((r->eflags & EFL_VM) || (r->cs & 3) == 3))
        return 0;                   /* back to ring 0 (VxD code) */
    vm_deliver_pending(r);
    dpmi_null_exit(r);
    if (!(r->eflags & EFL_VM))
        dpmi_check_frame(r);
    if ((r->eflags & EFL_VM) || dpmi_ss_big((u16)r->ss))
        return 0;
    u32 lin = (u32)espfix_frame;
    u32 esp = (r->esp & 0xFFFF0000u) | (lin & 0xFFFF);
    espfix_frame[0] = r->eip;
    espfix_frame[1] = r->cs;
    espfix_frame[2] = r->eflags;
    espfix_frame[3] = r->esp;
    espfix_frame[4] = r->ss;
    gdt[SEL_ESPFIX >> 3] = seg_desc(lin - esp, 0xFFFFF, 0x92, 0xC);
    espfix_ptr.esp = esp;
    espfix_ptr.ss = SEL_ESPFIX;
    return 1;
}
