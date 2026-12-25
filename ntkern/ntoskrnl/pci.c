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
    return mm_phys(lin);
}

/* MEMORY_CACHING_TYPE as for MmMapIoSpace, set as NTKERN's service 10
 * does. Without MTRRs only write combining is refused (our choice): the
 * miniport's uncached half of the aperture is uncached anyway. */
ULONG __cdecl PCISetPhysicalCacheTypeRange(PVOID phys, ULONG len, ULONG type)
{
    ntk_log("pci: PCISetPhysicalCacheTypeRange(%p, %x, %u)\n", phys, len, type);
    NTSTATUS st = kapi->cache_range((unsigned)phys, 0, len, type);
    return st == STATUS_NOT_SUPPORTED && type != 2 ? STATUS_SUCCESS : st;
}
