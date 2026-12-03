/* SPDX-License-Identifier: GPL-2.0-or-later
 * Memory for WDM drivers (docs/WDM.md): pool from the kernel heap (no
 * paging here, so paged and nonpaged pool are the same), physically
 * contiguous memory for bus masters, device memory, MDLs and physical
 * addresses. Kernel memory is all physical memory mapped at 0xC0000000
 * by our kernel; a Win32 program's buffer is only mapped while that
 * program's call is in progress, which is when its MDL is used. Written
 * from the Windows DDK documentation of these functions. */
#include "ntk.h"

void *pool_alloc(SIZE_T n) { return kapi->alloc(n ? n : 1, 0); }
void pool_free(void *p) { if (p) kapi->free(p); }

PVOID NTAPI ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T n, ULONG tag)
{
    (void)tag;
    void *p = pool_alloc(n);
    if (!p && (type & POOL_RAISE_IF_ALLOCATION_FAILURE))
        ExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
    return p;
}

PVOID NTAPI ExAllocatePool(POOL_TYPE type, SIZE_T n) { return ExAllocatePoolWithTag(type, n, 0); }
PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE type, SIZE_T n) { return ExAllocatePoolWithTag(type, n, 0); }
PVOID NTAPI ExAllocatePoolWithQuotaTag(POOL_TYPE type, SIZE_T n, ULONG tag) { return ExAllocatePoolWithTag(type, n, tag); }
PVOID NTAPI ExAllocatePoolWithTagPriority(POOL_TYPE type, SIZE_T n, ULONG tag, EX_POOL_PRIORITY p) { (void)p; return ExAllocatePoolWithTag(type, n, tag); }
VOID NTAPI ExFreePoolWithTag(PVOID p, ULONG tag) { (void)tag; pool_free(p); }
VOID NTAPI ExFreePool(PVOID p) { pool_free(p); }

/* physical address of a kernel address (or of the caller's buffer) */
ULONG mm_phys(const void *va)
{
    ULONG v = (ULONG)va;
    ULONG p = kapi->lin2phys(v & ~0xFFFu);
    return p == 0xFFFFFFFFu ? 0 : (p & ~0xFFFu) | (v & 0xFFF);
}

PHYSICAL_ADDRESS NTAPI MmGetPhysicalAddress(PVOID va)
{
    PHYSICAL_ADDRESS r;
    r.QuadPart = mm_phys(va);
    return r;
}

BOOLEAN NTAPI MmIsAddressValid(PVOID va) { return kapi->lin2phys((ULONG)va & ~0xFFFu) != 0xFFFFFFFFu; }
BOOLEAN NTAPI MmIsNonPagedSystemAddressValid(PVOID va) { return MmIsAddressValid(va); }

/* contiguous memory: whole pages; their count is kept by address */
#define MAX_CONTIG 64
static struct { ULONG lin, pages; } contig[MAX_CONTIG];

static PVOID contig_alloc(SIZE_T n, ULONGLONG highest, ULONG align_pages)
{
    ULONG pages = (ULONG)((n + 4095) / 4096), phys;
    ULONG below = highest >= 0xFFFFFFFFull ? 0 : (ULONG)highest + 1;
    for (int i = 0; i < MAX_CONTIG; i++)
        if (!contig[i].lin) {
            ULONG lin = kapi->pages(pages, below, align_pages ? align_pages : 1, (uint32_t *)&phys);
            if (!lin)
                return NULL;
            contig[i].lin = lin;
            contig[i].pages = pages;
            return (PVOID)lin;
        }
    ntk_log("ntoskrnl: too many blocks of contiguous memory\n");
    return NULL;
}

static void contig_free(PVOID p)
{
    for (int i = 0; i < MAX_CONTIG; i++)
        if (contig[i].lin && contig[i].lin == (ULONG)p) {
            kapi->pages_free(contig[i].lin, contig[i].pages);
            contig[i].lin = 0;
            return;
        }
    ntk_log("ntoskrnl: %p is not contiguous memory\n", p);
}

PVOID NTAPI MmAllocateContiguousMemory(SIZE_T n, PHYSICAL_ADDRESS highest)
{
    return contig_alloc(n, (ULONGLONG)highest.QuadPart, 1);
}

PVOID NTAPI MmAllocateContiguousMemorySpecifyCache(SIZE_T n, PHYSICAL_ADDRESS lowest, PHYSICAL_ADDRESS highest,
                                                   PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    (void)lowest; (void)cache;
    ULONG align = 1;
    if (boundary.QuadPart && boundary.QuadPart <= 0x10000 * 4096LL)
        align = (ULONG)(boundary.QuadPart / 4096);   /* aligned to the boundary: never crosses it */
    return contig_alloc(n, (ULONGLONG)highest.QuadPart, align);
}

PVOID NTAPI MmAllocateNonCachedMemory(SIZE_T n)
{
    PHYSICAL_ADDRESS h;
    h.QuadPart = 0xFFFFFFFF;
    return MmAllocateContiguousMemory(n, h);
}

VOID NTAPI MmFreeContiguousMemory(PVOID p) { contig_free(p); }
VOID NTAPI MmFreeContiguousMemorySpecifyCache(PVOID p, SIZE_T n, MEMORY_CACHING_TYPE c) { (void)n; (void)c; contig_free(p); }
VOID NTAPI MmFreeNonCachedMemory(PVOID p, SIZE_T n) { (void)n; contig_free(p); }

/* device memory: mapped uncached, once per range (the kernel never unmaps) */
PVOID NTAPI MmMapIoSpace(PHYSICAL_ADDRESS pa, SIZE_T n, MEMORY_CACHING_TYPE cache)
{
    (void)cache;
    static struct { ULONG phys, len, lin; } maps[32];
    ULONG p = (ULONG)pa.QuadPart;
    for (int i = 0; i < 32; i++)
        if (maps[i].lin && p >= maps[i].phys && p + n <= maps[i].phys + maps[i].len)
            return (PVOID)(maps[i].lin + (p - maps[i].phys));
    /* RAM is mapped already */
    if (mm_phys((void *)(0xC0000000u + p)) == p && p < 0x30000000u)
        return (PVOID)(0xC0000000u + p);
    ULONG lin = kapi->map_device(p, n);
    if (!lin)
        return NULL;
    for (int i = 0; i < 32; i++)
        if (!maps[i].lin) {
            maps[i].phys = p;
            maps[i].len = n;
            maps[i].lin = lin;
            break;
        }
    return (PVOID)lin;
}

VOID NTAPI MmUnmapIoSpace(PVOID p, SIZE_T n) { (void)p; (void)n; }

PVOID NTAPI MmMapIoSpaceEx(PHYSICAL_ADDRESS pa, SIZE_T n, ULONG prot) { (void)prot; return MmMapIoSpace(pa, n, MmNonCached); }

/* ------------------------------------------------------------- MDLs */

PMDL NTAPI MmCreateMdl(PMDL mdl, PVOID va, SIZE_T n)
{
    if (!mdl) {
        mdl = pool_alloc(MmSizeOfMdl(va, n));
        if (!mdl)
            return NULL;
    }
    MmInitializeMdl(mdl, va, n);
    return mdl;
}

SIZE_T NTAPI MmSizeOfMdl(PVOID va, SIZE_T n)
{
    return sizeof(MDL) + sizeof(PFN_NUMBER) * ADDRESS_AND_SIZE_TO_SPAN_PAGES(va, n);
}

static void fill_pfns(PMDL mdl)
{
    PPFN_NUMBER pfn = MmGetMdlPfnArray(mdl);
    ULONG va = (ULONG)mdl->StartVa;
    ULONG n = ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(mdl), mdl->ByteCount);
    for (ULONG i = 0; i < n; i++)
        pfn[i] = mm_phys((void *)(va + i * 4096)) >> 12;
}

VOID NTAPI MmBuildMdlForNonPagedPool(PMDL mdl)
{
    fill_pfns(mdl);
    mdl->MappedSystemVa = (char *)mdl->StartVa + mdl->ByteOffset;
    mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
}

VOID NTAPI MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION op)
{
    (void)mode; (void)op;
    fill_pfns(mdl);
    mdl->MdlFlags |= MDL_PAGES_LOCKED;
}

VOID NTAPI MmUnlockPages(PMDL mdl) { mdl->MdlFlags &= ~MDL_PAGES_LOCKED; }

/* one address space at a time: the buffer's own address serves as the
 * system address while its program's call is in progress */
PVOID NTAPI MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE cache, PVOID req,
                                         ULONG bugcheck, MM_PAGE_PRIORITY prio)
{
    (void)mode; (void)cache; (void)req; (void)bugcheck; (void)prio;
    mdl->MappedSystemVa = (char *)mdl->StartVa + mdl->ByteOffset;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    return mdl->MappedSystemVa;
}

PVOID NTAPI MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    return MmMapLockedPagesSpecifyCache(mdl, mode, MmCached, NULL, TRUE, NormalPagePriority);
}

VOID NTAPI MmUnmapLockedPages(PVOID va, PMDL mdl) { (void)va; mdl->MdlFlags &= ~MDL_MAPPED_TO_SYSTEM_VA; }

PMDL NTAPI MmAllocatePagesForMdl(PHYSICAL_ADDRESS lo, PHYSICAL_ADDRESS hi, PHYSICAL_ADDRESS skip, SIZE_T n)
{
    (void)lo; (void)skip;
    PVOID p = contig_alloc(n, (ULONGLONG)hi.QuadPart, 1);
    if (!p)
        return NULL;
    PMDL mdl = MmCreateMdl(NULL, p, n);
    if (mdl)
        MmBuildMdlForNonPagedPool(mdl);
    return mdl;
}

VOID NTAPI MmFreePagesFromMdl(PMDL mdl) { contig_free(mdl->StartVa); }

PVOID NTAPI MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    char a[64];
    reg_name_a(name, a, sizeof a);
    struct ntk_module *m = ldr->find("NTOSKRNL.EXE");
    ULONG r = m ? ldr->export(m, a) : 0;
    if (!r && (m = ldr->find("HAL.DLL")))
        r = ldr->export(m, a);
    return (PVOID)r;
}

/* no paging: nothing to lock or page */
PVOID NTAPI MmLockPagableDataSection(PVOID a) { return a; }
#undef MmLockPagableCodeSection
PVOID NTAPI MmLockPagableCodeSection(PVOID a) { return a; }
VOID NTAPI MmLockPagableSectionByHandle(PVOID h) { (void)h; }
VOID NTAPI MmUnlockPagableImageSection(PVOID h) { (void)h; }
PVOID NTAPI MmPageEntireDriver(PVOID a) { return a; }
VOID NTAPI MmResetDriverPaging(PVOID a) { (void)a; }
BOOLEAN NTAPI MmIsThisAnNtAsSystem(void) { return FALSE; }
MM_SYSTEMSIZE NTAPI MmQuerySystemSize(void) { return MmSmallSystem; }

/* ------------------------------------------------------------ probes */

VOID NTAPI ProbeForRead(CONST VOID *p, SIZE_T n, ULONG align)
{
    if (n && (((ULONG)p & (align - 1)) || (ULONG)p + n < (ULONG)p))
        ExRaiseStatus(STATUS_DATATYPE_MISALIGNMENT);
}

VOID NTAPI ProbeForWrite(PVOID p, SIZE_T n, ULONG align) { ProbeForRead(p, n, align); }
