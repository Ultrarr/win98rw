/* SPDX-License-Identifier: GPL-2.0-or-later
 * What a GART miniport imports from PCI.DLL (the Windows 98 DDK's pci.h):
 * configuration space, the handle of the GART's PCI device, pages and
 * caching. PCI.DLL only forwards these to NTOSKRNL.EXE (ntkern/pci).
 * kernel/gart.c loads the miniport and calls it; docs/cleanroom/gart.md.
 * Our code. */
#include "ntk.h"

/* The version a miniport sees. The DDK does not give its value; we answer
 * Windows 98's version number (our choice). */
ULONG __cdecl PCIGetVersion(void)
{
    return 0x0410;
}

/* bus and device/function of the handle; both written as ULONGs, as the
 * prototype says */
VOID __cdecl PCIGetHandleInfo(PVOID h, PULONG bus, PULONG devfn)
{
    unsigned b = 0, d = 0;
    if (!kapi->gart_handle(h, &b, &d))
        ntk_log("pci: PCIGetHandleInfo(%p): not a handle we gave\n", h);
    if (bus)
        *bus = b;
    if (devfn)
        *devfn = d;
}

/* the dword at a dword offset of configuration space */
ULONG __cdecl PCIReadConfig(ULONG bus, ULONG devfn, ULONG off)
{
    return kapi->pci_read(bus & 0xFF, devfn >> 3 & 31, devfn & 7, off & 0xFC);
}

VOID __cdecl PCIWriteConfig(ULONG bus, ULONG devfn, ULONG off, ULONG v)
{
    kapi->pci_write(bus & 0xFF, devfn >> 3 & 31, devfn & 7, off & 0xFC, v);
}

/* physically contiguous zeroed pages (every allocation is: the flags
 * PCIPAGEZEROINIT and PCIPAGECONTIG need nothing more); uncached for
 * PCIPAGECACHEDISABLE */
PVOID __cdecl PCIAllocatePages(ULONG n, ULONG align, ULONG flags)
{
    return (PVOID)kapi->gart_pages(n, align, flags);
}

VOID __cdecl PCIFreePages(PVOID lin)
{
    kapi->gart_pages_free((unsigned)lin);
}

ULONG __cdecl PCILinToPhys(PVOID lin)
{
    unsigned v = (unsigned)lin, p = kapi->lin2phys(v & ~0xFFFu);
    return p == 0xFFFFFFFFu ? 0 : p + (v & 0xFFF);
}

/* MEMORY_CACHING_TYPE as for MmMapIoSpace: write combining (2, 5) through
 * a variable MTRR, the others need nothing. 0 or STATUS_UNSUCCESSFUL. */
ULONG __cdecl PCISetPhysicalCacheTypeRange(PVOID phys, ULONG len, ULONG type)
{
    ntk_log("pci: PCISetPhysicalCacheTypeRange(%p, %x, %u)\n", phys, len, type);
    if (type == 2 || type == 5)
        return kapi->cache_range((unsigned)phys, len, 1) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    return STATUS_SUCCESS;
}
