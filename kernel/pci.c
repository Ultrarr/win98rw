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

/* Is there a PCI bus? The address register keeps what is written to it.
 * The host bridge need not be device 0: the SiS 85C496 of 486 boards is
 * device 5, and device 0 does not answer there. */
int pci_present(void)
{
    u32 old = inl(0xCF8);
    outl(0xCF8, 0x80000000u);
    int yes = inl(0xCF8) == 0x80000000u;
    outl(0xCF8, old);
    return yes;
}

/* A device has one function or, with bit 7 of its header type, up to
 * eight. One without a function 0 is looked at whole as well. */
int pci_next(u32 bus, int devfn)
{
    while (++devfn < 32 * 8) {
        u32 dev = (u32)devfn >> 3;
        if ((devfn & 7) == 1 && !(pci_read(bus, dev, 0, 0x0C) >> 16 & 0x80)) {
            devfn |= 7;
            continue;
        }
        if ((pci_read(bus, dev, (u32)devfn & 7, 0) & 0xFFFF) != 0xFFFF)
            return devfn;
    }
    return -1;
}
