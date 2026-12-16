/* TESTMP.PCI - a GART miniport for the CI test (docs/cleanroom/gart.md):
 * the interface of the Windows 98 DDK's pci.h/gart.h on QEMU's i440FX host
 * bridge, which has no GART. Its "GART" is a table in memory from
 * PCIAllocatePages for a pretend aperture of 4 MiB at E8000000h: free
 * entries 0, reserved ones the invalid page, mapped ones the page's
 * physical address from PCILinToPhys. Map also writes a mark into each
 * page (GART + its number in the reservation), which GARTTEST reads at
 * the linear address the kernel gave it: so the miniport and the program
 * see the same memory. Every call is logged.
 * SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned long ULONG;
typedef unsigned char UCHAR;
typedef void *PVOID;
typedef ULONG *PULONG;

#define CDECL __attribute__((cdecl))
#define PCIMP_SUCCESS 0
#define PCIMP_FAILURE 1
#define PCIPAGEZEROINIT 1
#define PCIPAGECACHEDISABLE 2
#define PCIPAGECONTIG 4
#define APERTURE 0xE8000000u
#define ENTRIES 1024u

__declspec(dllimport) ULONG CDECL PCIGetVersion(void);
__declspec(dllimport) void CDECL PCIGetHandleInfo(PVOID h, PULONG bus, PULONG devfn);
__declspec(dllimport) ULONG CDECL PCIReadConfig(ULONG bus, ULONG devfn, ULONG off);
__declspec(dllimport) PVOID CDECL PCIAllocatePages(ULONG n, ULONG align, ULONG flags);
__declspec(dllimport) ULONG CDECL PCILinToPhys(PVOID lin);
__declspec(dllimport) ULONG CDECL DbgPrint(const char *fmt, ...);
__declspec(dllimport) PVOID __stdcall ExAllocatePoolWithTag(int type, ULONG n, ULONG tag);

struct inst {
    ULONG instance, bus, devfn;
    ULONG invalid, maps, unmaps, flushes;
    ULONG *table;
};

long __stdcall DriverEntry(PVOID drv, PVOID path)
{
    (void)drv; (void)path;
    DbgPrint("TESTMP: DriverEntry, PCI version %lx\n", PCIGetVersion());
    return 0;
}

ULONG CDECL PCIMP_GARTInit(ULONG instance, PVOID h, PVOID *ref)
{
    ULONG bus = 0xFF, devfn = 0xFF;
    PCIGetHandleInfo(h, &bus, &devfn);
    ULONG id = PCIReadConfig(bus, devfn, 0);
    struct inst *g = ExAllocatePoolWithTag(0, sizeof *g, 'TMPG');
    if (!g)
        return PCIMP_FAILURE;
    for (ULONG i = 0; i < sizeof *g / sizeof(ULONG); i++)
        ((ULONG *)g)[i] = 0;
    g->instance = instance;
    g->bus = bus;
    g->devfn = devfn;
    *ref = g;
    DbgPrint("TESTMP: GARTInit instance %lu, bridge %lx:%lx id %08lx\n", instance, bus, devfn, id);
    return PCIMP_SUCCESS;
}

void CDECL PCIMP_GARTExit(PVOID h, PVOID ref) { (void)h; (void)ref; }

ULONG CDECL PCIMP_GARTReset(PVOID h, struct inst *g, ULONG pages, ULONG inv1, ULONG inv2, PULONG features)
{
    (void)h;
    *features = 0;
    g->invalid = inv1;
    g->table = PCIAllocatePages(ENTRIES * 4 / 4096, 0, PCIPAGECONTIG | PCIPAGEZEROINIT | PCIPAGECACHEDISABLE);
    if (!g->table || !inv1 || (inv1 & 0xFFF) || inv1 != inv2 || pages < 1024)
        return PCIMP_FAILURE;
    for (ULONG i = 0; i < ENTRIES; i++)
        if (g->table[i])
            return PCIMP_FAILURE;
    DbgPrint("TESTMP: GARTReset, %lu pages of memory, table at %08lx\n", pages, PCILinToPhys(g->table));
    return PCIMP_SUCCESS;
}

ULONG CDECL PCIMP_GARTReserve(PVOID h, struct inst *g, ULONG n, ULONG align, PVOID *map, PULONG dev, ULONG flags)
{
    (void)h;
    for (ULONG at = 0; at + n <= ENTRIES; at += align + 1) {
        ULONG i = 0;
        while (i < n && !g->table[at + i])
            i++;
        if (i < n)
            continue;
        for (i = 0; i < n; i++)
            g->table[at + i] = g->invalid;
        *map = &g->table[at];
        *dev = APERTURE + at * 4096;
        DbgPrint("TESTMP: reserve %lu at %08lx, flags %lx\n", n, *dev, flags);
        return PCIMP_SUCCESS;
    }
    return PCIMP_FAILURE;
}

void CDECL PCIMP_GARTMap(PVOID h, struct inst *g, ULONG n, ULONG *map, ULONG off, UCHAR *lin)
{
    (void)h;
    map += off >> 12;
    int bad = 0;
    for (ULONG i = 0; i < n; i++, lin += 4096) {
        ULONG p = PCILinToPhys(lin);
        if (!p || (p & 0xFFF) || p == g->invalid || map[i] != g->invalid)
            bad = 1;
        map[i] = p;
        *(ULONG *)lin = 0x47410000u | ((off >> 12) + i);
    }
    g->maps += n;
    DbgPrint("TESTMP: map %lu at +%lx%s\n", n, off, bad ? ": BAD" : "");
}

void CDECL PCIMP_GARTFlush(PVOID h, struct inst *g, ULONG n, ULONG *map, ULONG off, PVOID lin)
{
    (void)h; (void)n; (void)map; (void)off; (void)lin;
    g->flushes++;
}

void CDECL PCIMP_GARTUnMap(PVOID h, struct inst *g, ULONG n, ULONG *map, ULONG off)
{
    (void)h;
    map += off >> 12;
    int bad = 0;
    for (ULONG i = 0; i < n; i++) {
        if (map[i] == g->invalid || !map[i])
            bad = 1;
        map[i] = g->invalid;
    }
    g->unmaps += n;
    DbgPrint("TESTMP: unmap %lu at +%lx%s\n", n, off, bad ? ": BAD" : "");
}

void CDECL PCIMP_GARTFree(PVOID h, struct inst *g, ULONG n, ULONG *map)
{
    (void)h;
    int bad = 0;
    for (ULONG i = 0; i < n; i++) {
        if (map[i] != g->invalid)
            bad = 1;
        map[i] = 0;
    }
    DbgPrint("TESTMP: free %lu, %lu mapped, %lu unmapped, %lu flushes in all%s\n", n, g->maps, g->unmaps,
             g->flushes, bad ? ": BAD" : "");
}
