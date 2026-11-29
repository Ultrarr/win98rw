/* SPDX-License-Identifier: GPL-2.0-or-later
 * Move the PICs off the CPU exception vectors (the BIOS puts IRQ 0-7 on
 * INT 08h-0Fh). The BIOS interrupt masks are kept. */
#include "kernel.h"

void pic_init(void)
{
    u8 m1 = inb(0x21), m2 = inb(0xA1);
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, IRQ_BASE); io_wait();
    outb(0xA1, IRQ_BASE + 8); io_wait();
    outb(0x21, 4); io_wait();
    outb(0xA1, 2); io_wait();
    outb(0x21, 1); io_wait();
    outb(0xA1, 1); io_wait();
    outb(0x21, m1);
    outb(0xA1, m2);
}
