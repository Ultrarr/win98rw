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

typedef unsigned int u32;

static int check_no;

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "GARTTEST: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

static struct { u32 off; unsigned short sel; } __attribute__((packed)) ventry;

static int vendor_init(void)
{
    u32 eax = 0x168A, edi = 0;
    unsigned short es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return 0;
    ventry.sel = es;
    ventry.off = edi;
    return 1;
}

static u32 vendor(u32 fn, u32 b, u32 c, u32 *d)
{
    u32 a = fn, dd = d ? *d : 0, s = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(dd), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (d) *d = dd;
    return a;
}

#define PG_UNCACHED 1
#define PG_WRITECOMBINED 2
/* TESTMP.PCI writes 0x4741nnnn into the first dword of each page it maps;
 * a real chipset's pages stay zeroed */
static int fake;
#define MARK(i) (fake ? 0x47410000u | (i) : 0u)

static volatile u32 *page(u32 lin, u32 i) { return (volatile u32 *)(lin + i * 4096); }

static int has_arg(char c)
{
    const char *p = GetCommandLineA();
    for (; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == (c | 0x20))
            return 1;
    return 0;
}

/* the aperture against the linear view, on a real GART */
static void aperture(void)
{
    u32 dev = 0, d;
    u32 lin = vendor(W98RW_GART_RESERVE, 16, PG_WRITECOMBINED, &dev);
    CHECK(lin && dev, "reserve 16 pages: %x, aperture %x", lin, dev);
    d = 4;
    CHECK(vendor(W98RW_GART_COMMIT, lin, 3, &d) == 1 && d == dev + 3 * 4096, "commit 4 at page 3: %x", d);
    u32 b = dev, c = 16 * 4096, e = 0, ap;
    { u32 a = W98RW_MAP_PHYS, s = 0;
      __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(e), "+S"(s) : [ep] "m"(ventry) : "memory", "cc", "edi");
      CHECK(a == 0, "40Ch on the aperture %x failed: %x", dev, a); }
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
    { u32 a = W98RW_UNMAP_PHYS, z = 0, s = 0;
      __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(z), "+d"(z), "+S"(s) : [ep] "m"(ventry) : "memory", "cc", "edi"); }
    CHECK(vendor(W98RW_GART_FREE, lin, 0, NULL) == 1, "free");
    note("aperture %x: 4 pages written at %x read the same through the aperture, and back", dev, lin);
}

void __stdcall start(void)
{
    CHECK(vendor_init(), "no W98RW vendor entry");
    if (has_arg('A')) {
        aperture();
        note("PASS");
        ExitProcess(0);
    }
    u32 dev = 0, dev2 = 0, d;
    u32 lin = vendor(W98RW_GART_RESERVE, 16, PG_UNCACHED, &dev);
    CHECK(lin && !(lin & 0xFFF) && dev && !(dev & 0xFFF), "reserve 16 pages: %x, aperture %x", lin, dev);
    u32 lin2 = vendor(W98RW_GART_RESERVE, 8, PG_WRITECOMBINED, &dev2);
    CHECK(lin2 && lin2 != lin && dev2 && !(dev2 & 0xFFF) &&
          (dev2 >= dev + 16 * 4096 || dev2 + 8 * 4096 <= dev), "second reservation: %x, aperture %x overlaps %x", lin2, dev2, dev);

    d = 3;
    CHECK(vendor(W98RW_GART_COMMIT, lin, 2, &d) == 1 && d == dev + 2 * 4096, "commit 3 at page 2: aperture %x", d);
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
    CHECK(vendor(W98RW_GART_COMMIT, lin, 1, &d) == 1 && d == dev + 4096, "commit 5 at page 1: aperture %x", d);
    CHECK(*page(lin, 1) == MARK(1) && *page(lin, 5) == MARK(5), "new pages 1, 5: %x %x", *page(lin, 1), *page(lin, 5));
    CHECK(page(lin, 2)[7] == 7 * 2654435761u, "page 2 was mapped again: %x", page(lin, 2)[7]);

    d = 1;
    CHECK(vendor(W98RW_GART_UNCOMMIT, lin, 2, &d) == 1, "uncommit page 2");
    d = 1;
    CHECK(vendor(W98RW_GART_COMMIT, lin, 2, &d) == 1 && *page(lin, 2) == MARK(2) && page(lin, 2)[7] == 0,
          "page 2 committed again: %x %x", *page(lin, 2), page(lin, 2)[7]);

    d = 2;
    CHECK(vendor(W98RW_GART_COMMIT, lin, 15, &d) == 0, "commit past the end succeeded");
    d = 1;
    CHECK(vendor(W98RW_GART_COMMIT, lin + 4096, 0, &d) == 0, "commit on an address that is not a reservation succeeded");

    d = 2;
    CHECK(vendor(W98RW_GART_COMMIT, lin2, 0, &d) == 1 && *page(lin2, 0) == MARK(0) && *page(lin2, 1) == MARK(1),
          "second reservation: %x %x", *page(lin2, 0), *page(lin2, 1));

    CHECK(vendor(W98RW_GART_FREE, lin, 0, NULL) == 1, "free");
    CHECK(vendor(W98RW_GART_FREE, lin, 0, NULL) == 0, "freed twice");
    note("reserved %x and %x at %x and %x, committed, uncommitted, freed; the second is left to the end of the process",
         lin, lin2, dev, dev2);
    note("PASS");
    ExitProcess(0);
}
