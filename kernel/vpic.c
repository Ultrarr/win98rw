/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual PIC for VM 1 (a small VPICD). The hardware PICs stay at our
 * vectors (20h-2Fh); when DOS code reprograms a PIC (some games and DOS
 * extenders move IRQs elsewhere), we remember the vector base it asked for
 * and reflect IRQs there, while the real PIC keeps our base. */
#include "kernel.h"

static u8 vbase[2] = { 0x08, 0x70 };
static u8 icw1[2];
static u8 step[2];      /* next ICW expected: 2, 3, 4, or 0 for none */

u8 vpic_vector(u32 irq)
{
    return irq < 8 ? (u8)(vbase[0] + irq) : (u8)(vbase[1] + irq - 8);
}

static u32 pic_in(u16 port, int size)
{
    (void)size;
    return inb(port);
}

static void pic_out(u16 port, u32 val, int size)
{
    int n = port >= 0xA0;
    u8 v = (u8)val;
    (void)size;
    if (!(port & 1)) {
        if (v & 0x10) {             /* ICW1 starts initialisation */
            icw1[n] = v;
            step[n] = 2;
        }
        outb(port, v);
        return;
    }
    switch (step[n]) {
    case 2:                         /* ICW2: vector base */
        if (vbase[n] != (v & 0xF8))
            kprintf("vpic: VM 1 moved PIC %u to vector %x\n", n, v & 0xF8);
        vbase[n] = v & 0xF8;
        outb(port, n ? IRQ_BASE + 8 : IRQ_BASE);
        step[n] = !(icw1[n] & 2) ? 3 : (icw1[n] & 1) ? 4 : 0;
        return;
    case 3:                         /* ICW3: cascade wiring */
        outb(port, v);
        step[n] = (icw1[n] & 1) ? 4 : 0;
        return;
    case 4:                         /* ICW4 */
        outb(port, v);
        step[n] = 0;
        return;
    }
    outb(port, v);                  /* OCW1: interrupt mask */
}

void vpic_init(void)
{
    static const u16 ports[] = { 0x20, 0x21, 0xA0, 0xA1 };
    for (u32 i = 0; i < 4; i++)
        v86_port_hook(ports[i], pic_in, pic_out);
}
