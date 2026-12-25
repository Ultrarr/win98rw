/* SPDX-License-Identifier: GPL-2.0-or-later
 * Move the PICs off the CPU exception vectors (the BIOS puts IRQ 0-7 on
 * INT 08h-0Fh). The BIOS interrupt masks are kept. */
#include "kernel.h"

/* the PICs at master, slave (a VCPI client's own bases while it runs,
 * vcpi.c); the masks stay */
void pic_bases(u8 master, u8 slave)
{
    u8 m1 = inb(0x21), m2 = inb(0xA1);
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, master); io_wait();
    outb(0xA1, slave); io_wait();
    outb(0x21, 4); io_wait();
    outb(0xA1, 2); io_wait();
    outb(0x21, 1); io_wait();
    outb(0xA1, 1); io_wait();
    outb(0x21, m1);
    outb(0xA1, m2);
}

/* the lines requested at the PICs and not masked, the cascade left out.
 * A reprogramming (pic_bases) forgets them: the 8259 starts its edge
 * detection again, so a device that keeps its line up (a byte in the
 * keyboard controller) would never interrupt again. */
u16 pic_pending(void)
{
    outb(0x20, 0x0A);
    outb(0xA0, 0x0A);
    u16 irr = (u16)(inb(0x20) | inb(0xA0) << 8);
    u16 imr = (u16)(inb(0x21) | inb(0xA1) << 8);
    return irr & ~imr & ~4u;
}

INIT void pic_init(void)
{
    pic_bases(IRQ_BASE, IRQ_BASE + 8);
}
