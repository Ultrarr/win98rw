/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel services for drivers that run in ring 3 (our WINMM sound drivers
 * in the Win32 client): vendor API functions 400h-40Fh (INT 2Fh AX=168Ah
 * "W98RW", kernel/dpmi.c).
 *
 * A DPMI client runs with IOPL 3, so its drivers program their chips and
 * the DMA controller themselves. What they cannot do from ring 3 is take
 * an interrupt reliably: an IRQ that arrives while VM 1 is in V86 mode
 * (a DOS call, or idle) goes to the real-mode vector, not to the client's
 * protected mode handler. So the kernel takes such an IRQ itself: a driver
 * hands over a short "acknowledge program" (port reads and writes that
 * clear the chip's interrupt), the kernel runs it on each IRQ, ends the
 * IRQ at the PIC and counts it. The driver reads the count when it runs
 * (a sound driver: which half of its DMA buffer finished playing). The
 * IRQ never reaches a VM; VMs see it as masked. (Our design; Windows 98
 * drivers do this in a VxD.)
 *
 *   400h  version: EAX = 0, EBX = 1
 *   401h  time: EBX = milliseconds since boot, EDX:ECX = PIT counts since
 *         boot (1193182 per second)
 *   402h  EBX = linear address in the current VM and address space ->
 *         EBX = physical address (EAX = 87 if not mapped)
 *   403h  take IRQ EBX (3-15, not 2) with the acknowledge program at
 *         linear ESI, ECX operations (at most KIRQ_OPS) of 8 bytes each:
 *         u8 op, u8 0, u16 port, u32 value. Ops: 1 read byte, 2 read word
 *         and write it back (write 1 to clear), 3 read byte and write it
 *         back, 4 write the byte value, 5 write the word value, 6 read
 *         dword and write it back. EAX = 0, or 5 when the IRQ is taken.
 *   404h  give IRQ EBX back (masked at the PIC again)
 *   405h  EBX = IRQ -> EBX = interrupts counted, ECX = ms at the last one
 *   406h-40Ah  the PC speaker (pcspk.c)
 * Errors: EAX = 87 (bad argument). IRQs still taken when the client ends
 * are given back. */
#include "kernel.h"

#define KIRQ_OPS 6

struct kop { u8 op, pad; u16 port; u32 val; };

static struct kirq {
    u8 on, nops;
    struct kop ops[KIRQ_OPS];
    volatile u32 count, last_ms;
} kirqs[16];

static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }

/* From vpicd_hw_int: 1 if a ring-3 driver took this IRQ (it is ended). */
int kdrv_irq(u32 irq)
{
    struct kirq *k = &kirqs[irq];
    if (irq == 12 && input_irq12())
        return 1;                   /* the kernel's own mouse driver */
    if (!k->on)
        return 0;
    for (u32 i = 0; i < k->nops; i++) {
        const struct kop *o = &k->ops[i];
        switch (o->op) {
        case 1: (void)inb(o->port); break;
        case 2: outw(o->port, inw(o->port)); break;
        case 3: outb(o->port, inb(o->port)); break;
        case 4: outb(o->port, (u8)o->val); break;
        case 5: outw(o->port, (u16)o->val); break;
        case 6: outl(o->port, inl(o->port)); break;
        }
    }
    k->count++;
    k->last_ms = vtd_ms();
    return 1;
}

u16 kdrv_lines(void)
{
    u16 m = 0;
    for (u32 i = 3; i < 16; i++)
        if (kirqs[i].on)
            m |= (u16)(1u << i);
    return m;
}

static void give_back(u32 irq)
{
    kirqs[irq].on = 0;
    vpicd_kernel_line(irq, 0);
    kprintf("kdrv: IRQ %u given back\n", irq);
}

void kdrv_vendor_call(struct regs *r)
{
    u32 irq = r->ebx;
    if (r->eax >= 0x410) {
        input_vendor_call(r);       /* input.c */
        return;
    }
    if (r->eax >= 0x406 && r->eax <= 0x40A) {
        pcspk_vendor_call(r);       /* pcspk.c */
        return;
    }
    switch (r->eax) {
    case 0x400:
        r->ebx = 1;
        r->eax = 0;
        return;
    case 0x401: {
        r->ebx = vtd_ms();
        u64 c = vtd_counts();
        r->ecx = (u32)c;
        r->edx = (u32)(c >> 32);
        r->eax = 0;
        return;
    }
    case 0x402: {
        u32 p = mm_lin2phys(dpmi_sel_base((u16)r->ds) + r->ebx);
        if (p == 0xFFFFFFFFu)
            break;
        r->ebx = p;
        r->eax = 0;
        return;
    }
    case 0x403: {
        if (irq < 3 || irq > 15 || r->ecx > KIRQ_OPS)
            break;
        if (kirqs[irq].on || vpicd_line_busy(irq) || (irq == 12 && input_mouse_on())) {
            r->eax = 5;
            return;
        }
        struct kirq *k = &kirqs[irq];
        for (u32 i = 0; i < r->ecx; i++) {
            uptr p = dpmi_sel_base((u16)r->ds) + r->esi + i * 8;
            k->ops[i].op = peek8(p);
            k->ops[i].port = peek16(p + 2);
            k->ops[i].val = peek32(p + 4);
        }
        k->nops = (u8)r->ecx;
        k->count = 0;
        k->last_ms = vtd_ms();
        k->on = 1;
        vpicd_kernel_line(irq, 1);
        kprintf("kdrv: IRQ %u taken by a ring-3 driver\n", irq);
        r->eax = 0;
        return;
    }
    case 0x404:
        if (irq < 3 || irq > 15 || !kirqs[irq].on)
            break;
        give_back(irq);
        r->eax = 0;
        return;
    case 0x405:
        if (irq > 15)
            break;
        r->ebx = kirqs[irq].count;
        r->ecx = kirqs[irq].last_ms;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}

void kdrv_client_gone(void)
{
    pcspk_client_gone();
    for (u32 i = 3; i < 16; i++)
        if (kirqs[i].on)
            give_back(i);
}
