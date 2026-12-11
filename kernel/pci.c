/* PCI configuration space, by configuration mechanism #1 (ports CF8h and
 * CFCh): the one place the kernel's drivers read and write it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel.h"

static u32 address(u32 bus, u32 dev, u32 fn, u32 reg)
{
    return 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC);
}

/* the dword of register reg (its low two bits are dropped) */
u32 pci_read(u32 bus, u32 dev, u32 fn, u32 reg)
{
    outl(0xCF8, address(bus, dev, fn, reg));
    return inl(0xCFC);
}

void pci_write(u32 bus, u32 dev, u32 fn, u32 reg, u32 v)
{
    outl(0xCF8, address(bus, dev, fn, reg));
    outl(0xCFC, v);
}
