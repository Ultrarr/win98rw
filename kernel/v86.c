/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual 8086 monitor for VM 1 (DOS), in the spirit of the 9x VMM.
 *
 * V86 code runs with IOPL 3, so CLI/STI/PUSHF/POPF/IRET and port I/O run
 * natively. All IDT gates have DPL 0, so INT n raises #GP; we then do what
 * a real-mode CPU would: push FLAGS/CS/IP on the V86 stack and jump through
 * the real-mode IVT. Hardware IRQs are reflected the same way. */
#include "kernel.h"
#include "bootinfo.h"

u32 v86_stats_int, v86_stats_irq, v86_stats_gp;
extern u32 boot_stack_top[];

static uptr lin(u32 seg, u32 off) { return (seg << 4) + (off & 0xFFFF); }

void v86_reflect(struct regs *r, u8 vec)
{
    u16 sp = (u16)(r->esp - 6);
    uptr st = r->ss << 4;
    poke16(st + (u16)(sp + 4), (u16)r->eflags);
    poke16(st + (u16)(sp + 2), (u16)r->cs);
    poke16(st + sp, (u16)r->eip);
    r->esp = (r->esp & 0xFFFF0000u) | sp;
    r->eflags &= ~(EFL_IF | EFL_TF | EFL_AC);
    r->eip = peek16(vec * 4u);
    r->cs = peek16(vec * 4u + 2);
}

/* #GP from V86 mode. Returns 1 if handled. */
int v86_trap(struct regs *r)
{
    uptr ip = lin(r->cs, r->eip);
    u8 op = peek8(ip);

    v86_stats_gp++;
    switch (op) {
    case 0xCD:                          /* INT imm8 */
        v86_stats_int++;
        r->eip = (u16)(r->eip + 2);
        v86_reflect(r, peek8(ip + 1));
        return 1;
    case 0xCC:                          /* INT3 */
        r->eip = (u16)(r->eip + 1);
        v86_reflect(r, 3);
        return 1;
    case 0xCE:                          /* INTO */
        r->eip = (u16)(r->eip + 1);
        if (r->eflags & EFL_OF)
            v86_reflect(r, 4);
        return 1;
    case 0xF4:                          /* HLT: idle; the next IRQ wakes us */
        r->eip = (u16)(r->eip + 1);
        return 1;
    }
    kprintf("v86: unhandled instruction %x %x %x at %x:%x\n",
            op, peek8(ip + 1), peek8(ip + 2), r->cs, r->eip);
    return 0;
}

NORETURN void v86_enter_dos(void)
{
    static u32 frame[9];
    frame[0] = boot.rm_ip;
    frame[1] = boot.rm_cs;
    frame[2] = EFL_VM | EFL_IOPL3 | EFL_IF | 2;
    frame[3] = boot.rm_sp;
    frame[4] = boot.rm_ss;
    frame[5] = boot.rm_ds;          /* es */
    frame[6] = boot.rm_ds;          /* ds */
    frame[7] = 0;                   /* fs */
    frame[8] = 0;                   /* gs */
    tss_set_esp0((u32)boot_stack_top);
    kprintf("v86: entering VM 1 at %x:%x\n", boot.rm_cs, boot.rm_ip);
    enter_v86_frame(frame);
}
