/* SPDX-License-Identifier: GPL-2.0-or-later
 * PCI, the PCI bus device (VxD id 43h), built into the kernel: the
 * configuration space services a mini-VDD asks for.
 * Specification: docs/cleanroom/vxd-services.md 25.7. */
#include "vmmint.h"

struct ddb pci_ddb = { .req_device = 0x43, .name = "PCI     " };
static u32 pci_tab[4];

static void s_version(struct sregs *f) { f->eax = 0x040A; }

/* _PCI_Read_Config(bus, devfn, offset): each argument is a byte. The bytes
 * from the offset to the end of its DWORD, ones above them. */
static u32 c_read(u32 bus, u32 devfn, u32 off)
{
    u32 sh = (off & 3) * 8;
    if (!pci_present())
        return 0xFFFFFFFFu;
    u32 v = pci_read((u8)bus, (u8)devfn >> 3, devfn & 7, (u8)off) >> sh;
    return sh ? v | 0xFFFFFFFFu << (32 - sh) : v;
}

/* _PCI_Write_Config(bus, devfn, offset, value): 1. Only the bytes up to
 * the end of the DWORD are written. */
static u32 c_write(u32 bus, u32 devfn, u32 off, u32 v)
{
    if (!pci_present())
        return 0;                   /* our choice */
    if (!(off & 3)) {
        pci_write((u8)bus, (u8)devfn >> 3, devfn & 7, (u8)off, v);
        return 1;
    }
    pci_read((u8)bus, (u8)devfn >> 3, devfn & 7, (u8)off);  /* selects the DWORD */
    for (u32 i = off & 3; i < 4; i++, v >>= 8)
        outb((u16)(0xCFC + i), (u8)v);
    return 1;
}

void pcivxd_services(void)
{
    static const struct builtin_svc s[] = { { 0x00, s_version } };
    vmm_builtin(&pci_ddb, pci_tab, sizeof pci_tab / 4, s, 1);
    TAB_FN(pci_tab, 0x01, c_read);
    TAB_FN(pci_tab, 0x02, c_write);
}
