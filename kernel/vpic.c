/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual PIC (a small VPICD), one per VM. The hardware PICs stay at our
 * vectors (20h-2Fh); when DOS code reprograms a PIC (some games and DOS
 * extenders move IRQs elsewhere), we remember the vector base it asked for
 * and reflect IRQs there, while the real PIC keeps our base.
 *
 * The timer (IRQ 0) and keyboard (IRQ 1) belong to the kernel: they stay
 * unmasked in the real PIC and each VM gets its own mask bits for them
 * (vimr), so one VM masking the timer does not stop the others. */
#include "kernel.h"

u32 vpic_prio(u32 irq) { return irq < 2 ? irq : irq >= 8 ? irq - 6 : irq + 7; }

static u8 master_isr(void)
{
    outb(0x20, 0x0B);
    u8 v = inb(0x20);
    outb(0x20, 0x0A);
    return v;
}

u8 vpic_vector(u32 irq)
{
    struct vm *v = vm_cur;
    return irq < 8 ? (u8)(v->vbase[0] + irq) : (u8)(v->vbase[1] + irq - 8);
}

static u32 pic_in(u16 port, int size)
{
    (void)size;
    u8 v = inb(port);
    if (port & 1)
        v = vpicd_mask_read(port >= 0xA0, v);
    if (port == 0x21)
        v = (u8)((v & ~3u) | vm_cur->vimr);
    return v;
}

static void pic_out(u16 port, u32 val, int size)
{
    struct vm *vm = vm_cur;
    int n = port >= 0xA0;
    u8 v = (u8)val;
    (void)size;
    if (!(port & 1)) {
        if (v & 0x10) {             /* ICW1 starts initialisation */
            vm->icw1[n] = v;
            vm->step[n] = 2;
        } else if (!(v & 0x18) && (v & 0x20)) {
            if (!n && vm->tick_isr && (v == 0x20 || v == 0x60)) {
                /* The timer is the most urgent line, so a non-specific
                 * EOI ends its tick. The PIC only hears of it when the
                 * tick is in service there too (not a missed tick). */
                vm->tick_isr = 0;
                if (master_isr() & 1)
                    outb(port, v);
                return;
            }
            if (vpicd_eoi(port, v))
                return;             /* it ended an IRQ that a VxD or the VM owns */
            vm->kbd_isr = 0;        /* an EOI ends a virtual keyboard IRQ too */
        }
        outb(port, v);
        return;
    }
    switch (vm->step[n]) {
    case 2:                         /* ICW2: vector base */
        if (vm->vbase[n] != (v & 0xF8))
            kprintf("vpic: VM %u moved PIC %u to vector %x\n", vm->id, n, v & 0xF8);
        vm->vbase[n] = v & 0xF8;
        outb(port, n ? IRQ_BASE + 8 : IRQ_BASE);
        vm->step[n] = !(vm->icw1[n] & 2) ? 3 : (vm->icw1[n] & 1) ? 4 : 0;
        return;
    case 3:                         /* ICW3: cascade wiring */
        outb(port, v);
        vm->step[n] = (vm->icw1[n] & 1) ? 4 : 0;
        return;
    case 4:                         /* ICW4 */
        outb(port, v);
        vm->step[n] = 0;
        return;
    }
    v = vpicd_mask_write(n, v);     /* OCW1: interrupt mask */
    if (!n) {
        vm->vimr = v & 3;
        v &= ~3u;
    }
    outb(port, v);
}

void vpic_init(void)
{
    static const u16 ports[] = { 0x20, 0x21, 0xA0, 0xA1 };
    for (u32 i = 0; i < 4; i++)
        v86_port_hook(ports[i], pic_in, pic_out);
    u8 m = inb(0x21);
    vm_cur->vmask = (u16)(m | inb(0xA1) << 8);
    vpicd_boot_mask(vm_cur->vmask);
    vm_cur->vimr = m & 3;
    outb(0x21, m & ~3u);
}
