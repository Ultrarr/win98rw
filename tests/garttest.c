/* GARTTEST.EXE - AGP memory through the kernel's GART services (vendor
 * API 464h-467h, kernel/gart.c, docs/cleanroom/gart.md) as DirectDraw
 * uses them for a nonlocal heap: reserve, commit, uncommit and free, on
 * the CI's test miniport TESTMP.PCI (tests/gart/testmp.c). The miniport
 * marks each page it maps with "GA" and the page's number in the
 * reservation; this program reads the marks at the linear address the
 * kernel returned (with a real chipset miniport the pages read as zero:
 * "/T" runs there too). One reservation is left for the end of the process to
 * free. "GARTTEST /T" writes to the debug console; the exit code is the
 * failed check, 0 = pass.
 *
 * "GARTTEST /A" is for a real GART (or an emulator's, 86Box): it commits
 * pages, writes them at the linear address and reads them through the
 * aperture (the device address mapped uncached with vendor API 40Ch), then
 * the other way round. The chipset translates the CPU's aperture accesses
 * through the same table the display adapter uses.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/drivers.h"
#include "../common/vendor/platform.h"
#define TEST "GARTTEST"
#include "lib/test.h"
#include "lib/vendor.h"

typedef unsigned int u32;

#define PG_UNCACHED 1
#define PG_WRITECOMBINED 2
/* TESTMP.PCI writes 0x4741nnnn into the first dword of each page it maps;
 * a real chipset's pages stay zeroed */
static int fake;
#define MARK(i) (fake ? 0x47410000u | (i) : 0u)

/* a GART service: reservation, page, and count, then device address */
static u32 gart(u32 fn, u32 b, u32 c, u32 *d) { return vendor(fn, &b, &c, d, 0); }

static volatile u32 *page(u32 lin, u32 i) { return (volatile u32 *)(lin + i * 4096); }

/* the aperture against the linear view, on a real GART */
static void aperture(void)
{
    u32 dev = 0, d;
    u32 lin = gart(W98RW_GART_RESERVE, 16, PG_WRITECOMBINED, &dev);
    CHECK(lin && dev, "reserve 16 pages: %x, aperture %x", lin, dev);
    d = 4;
    CHECK(gart(W98RW_GART_COMMIT, lin, 3, &d) == 1 && d == dev + 3 * 4096, "commit 4 at page 3: %x", d);
    u32 b = dev, c = 16 * 4096, e = 0, ap;
    u32 err = vendor(W98RW_MAP_PHYS, &b, &c, &e, 0);
    CHECK(err == 0, "40Ch on the aperture %x failed: %x", dev, err);
    ap = b;
    for (u32 i = 3; i < 7; i++)
        for (u32 w = 0; w < 1024; w++)
            page(lin, i)[w] = (i << 16 | w) ^ 0x5A5A0000u;
    __asm__ volatile("lock orl $0, (%%esp)" ::: "memory");    /* write combining buffers out */
    u32 bad = 0, first = 0;
    for (u32 i = 3; i < 7; i++)
        for (u32 w = 0; w < 1024; w++)
            if (page(ap, i)[w] != ((i << 16 | w) ^ 0x5A5A0000u) && !bad++)
                first = i << 16 | w;
    CHECK(!bad, "%u words differ through the aperture, the first page %u word %u: %x", bad, first >> 16, first & 0xFFFF,
          page(ap, first >> 16)[first & 0xFFFF]);
    for (u32 w = 0; w < 1024; w++)
        page(ap, 5)[w] = ~w;
    for (u32 w = 0; w < 1024; w++)
        CHECK(page(lin, 5)[w] == ~w, "page 5 word %u written through the aperture reads %x", w, page(lin, 5)[w]);
    b = ap;
    vendor(W98RW_UNMAP_PHYS, &b, NULL, NULL, 0);
    CHECK(gart(W98RW_GART_FREE, lin, 0, NULL) == 1, "free");
    note("aperture %x: 4 pages written at %x read the same through the aperture, and back", dev, lin);
}

void __stdcall start(void)
{
    CHECK(vendor_have(), "no W98RW vendor entry");
    if (has(GetCommandLineA(), 'a')) {
        aperture();
        note("PASS");
        ExitProcess(0);
    }
    u32 dev = 0, dev2 = 0, d;
    u32 lin = gart(W98RW_GART_RESERVE, 16, PG_UNCACHED, &dev);
    CHECK(lin && !(lin & 0xFFF) && dev && !(dev & 0xFFF), "reserve 16 pages: %x, aperture %x", lin, dev);
    u32 lin2 = gart(W98RW_GART_RESERVE, 8, PG_WRITECOMBINED, &dev2);
    CHECK(lin2 && lin2 != lin && dev2 && !(dev2 & 0xFFF) &&
          (dev2 >= dev + 16 * 4096 || dev2 + 8 * 4096 <= dev), "second reservation: %x, aperture %x overlaps %x", lin2, dev2, dev);

    d = 3;
    CHECK(gart(W98RW_GART_COMMIT, lin, 2, &d) == 1 && d == dev + 2 * 4096, "commit 3 at page 2: aperture %x", d);
    fake = *page(lin, 2) == (0x47410000u | 2);
    note("%s miniport", fake ? "the test" : "a chipset");
    for (u32 i = 2; i < 5; i++)
        CHECK(*page(lin, i) == MARK(i) && page(lin, i)[1] == 0 && page(lin, i)[1023] == 0,
              "page %u: %x %x, not the miniport's mark on a zeroed page", i, *page(lin, i), page(lin, i)[1]);
    for (u32 i = 0; i < 1024; i++)
        page(lin, 2)[i] = i * 2654435761u;
    for (u32 i = 0; i < 1024; i++)
        CHECK(page(lin, 2)[i] == i * 2654435761u, "page 2 word %u reads %x", i, page(lin, 2)[i]);

    d = 5;                      /* pages 1 and 5 are new, 2-4 stay as they are */
    CHECK(gart(W98RW_GART_COMMIT, lin, 1, &d) == 1 && d == dev + 4096, "commit 5 at page 1: aperture %x", d);
    CHECK(*page(lin, 1) == MARK(1) && *page(lin, 5) == MARK(5), "new pages 1, 5: %x %x", *page(lin, 1), *page(lin, 5));
    CHECK(page(lin, 2)[7] == 7 * 2654435761u, "page 2 was mapped again: %x", page(lin, 2)[7]);

    d = 1;
    CHECK(gart(W98RW_GART_UNCOMMIT, lin, 2, &d) == 1, "uncommit page 2");
    d = 1;
    CHECK(gart(W98RW_GART_COMMIT, lin, 2, &d) == 1 && *page(lin, 2) == MARK(2) && page(lin, 2)[7] == 0,
          "page 2 committed again: %x %x", *page(lin, 2), page(lin, 2)[7]);

    d = 2;
    CHECK(gart(W98RW_GART_COMMIT, lin, 15, &d) == 0, "commit past the end succeeded");
    d = 1;
    CHECK(gart(W98RW_GART_COMMIT, lin + 4096, 0, &d) == 0, "commit on an address that is not a reservation succeeded");

    d = 2;
    CHECK(gart(W98RW_GART_COMMIT, lin2, 0, &d) == 1 && *page(lin2, 0) == MARK(0) && *page(lin2, 1) == MARK(1),
          "second reservation: %x %x", *page(lin2, 0), *page(lin2, 1));

    CHECK(gart(W98RW_GART_FREE, lin, 0, NULL) == 1, "free");
    CHECK(gart(W98RW_GART_FREE, lin, 0, NULL) == 0, "freed twice");
    note("reserved %x and %x at %x and %x, committed, uncommitted, freed; the second is left to the end of the process",
         lin, lin2, dev, dev2);
    note("PASS");
    ExitProcess(0);
}
