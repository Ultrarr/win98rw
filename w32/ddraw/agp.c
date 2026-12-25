/* agp.c - nonlocal (AGP) video memory: the heap a display driver
 * describes with VIDMEM_ISNONLOCAL in its DDHALINFO, as the DirectDraw
 * DDK's "AGP Support" pages describe it (docs/cleanroom/gart.md,
 * "DirectDraw nonlocal heaps"). The driver gives only the size and the
 * attributes; the runtime reserves address space for the heap through the
 * GART (kernel vendor API 464h-467h, kernel/gart.c), commits pages as
 * surfaces need them and tells the driver the heap's two addresses: the
 * linear one programs use and the one the card uses in the aperture.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"
#include "../lib/vendor.h"
#include "../../common/vendor/platform.h"

/* The DDK's VMEMHEAP (dmemmgr.h): drivers read fpGARTLin and fpGARTDev
 * through a nonlocal surface's lpVidMemHeap. Our allocator keeps its
 * blocks elsewhere; the first fields only describe the heap. */
typedef struct {
    DWORD dwFlags, stride;
    void *freeList, *allocList;
    DWORD dwTotalSize;
    FLATPTR fpGARTLin, fpGARTDev;
    DWORD dwCommitedSize, dwCoalesceCount;
    DWORD alignment[18];                /* HEAPALIGNMENT, unused */
} NLHEAP;

#define PG_UNCACHED 1
#define PG_WRITECOMBINED 2
#define GRAIN 8

struct nlblock { DWORD off, size; int used; };

static NLHEAP heap;
static VIDMEM desc;                     /* the heap as DirectDraw lists it */
static DWORD size, pages;
static BYTE *committed;                 /* one byte per page */
static struct nlblock *blocks;
static int nblocks, max_blocks;

int agp_active(void) { return heap.fpGARTLin != 0; }
const VIDMEM *agp_heap(void) { return agp_active() ? &desc : NULL; }
LPVMEMHEAP agp_vmemheap(void) { return (LPVMEMHEAP)&heap; }

int agp_owns(const VIDMEM *v)
{
    return agp_active() && v && (v->lpHeap == (LPVMEMHEAP)&heap || (v->dwFlags & VIDMEM_ISNONLOCAL));
}

int agp_contains(FLATPTR p)
{
    return agp_active() && p >= heap.fpGARTLin && p - heap.fpGARTLin < size;
}

FLATPTR agp_device_address(FLATPTR p)
{
    return agp_contains(p) ? heap.fpGARTDev + (p - heap.fpGARTLin) : 0;
}

/* Give the address space back. Surfaces in the heap are lost already
 * (a mode change) or gone (the last DirectDraw object). */
void agp_release(void)
{
    if (agp_active()) {
        unsigned lin = (unsigned)heap.fpGARTLin;
        vendor(W98RW_GART_FREE, &lin, NULL, NULL, 0);
        dbgout("ddraw: nonlocal heap at %x released\n", lin);
    }
    if (committed)
        HeapFree(GetProcessHeap(), 0, committed);
    if (blocks)
        HeapFree(GetProcessHeap(), 0, blocks);
    committed = NULL;
    blocks = NULL;
    nblocks = max_blocks = 0;
    memset(&heap, 0, sizeof heap);
    memset(&desc, 0, sizeof desc);
    size = pages = 0;
}

/* Reserve a heap like the driver's template: a linear heap has
 * fpEnd - fpStart + 1 bytes, a rectangular one dwWidth x dwHeight. The
 * start the driver gave has no meaning. 1 with the heap in place. */
int agp_setup(const VIDMEM *t)
{
    agp_release();
    DWORD bytes = (t->dwFlags & VIDMEM_ISRECTANGULAR) ? t->dwWidth * t->dwHeight
                                                       : (DWORD)(t->fpEnd - t->fpStart) + 1;
    if ((t->dwFlags & VIDMEM_ISRECTANGULAR) && t->dwHeight && bytes / t->dwHeight != t->dwWidth)
        return 0;
    if (!bytes || bytes > 256u << 20 || !vendor_have())
        return 0;
    unsigned n = (bytes + 4095) >> 12, flags = (t->dwFlags & VIDMEM_ISWC) ? PG_WRITECOMBINED : PG_UNCACHED;
    unsigned dev = 0, lin = n;
    unsigned got = vendor(W98RW_GART_RESERVE, &lin, &flags, &dev, 0);
    if (!got || got == 1 || !dev) {
        dbgout("ddraw: no GART for a nonlocal heap of %u KiB\n", n * 4);
        return 0;
    }
    lin = got;
    committed = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
    max_blocks = 64;
    blocks = HeapAlloc(GetProcessHeap(), 0, (DWORD)max_blocks * sizeof *blocks);
    if (!committed || !blocks) {
        vendor(W98RW_GART_FREE, &lin, NULL, NULL, 0);
        agp_release();
        return 0;
    }
    pages = n;
    size = n << 12;
    nblocks = 1;
    blocks[0].off = 0;
    blocks[0].size = size;
    blocks[0].used = 0;
    heap.dwFlags = (t->dwFlags & VIDMEM_ISRECTANGULAR) ? 2 : 1;
    heap.stride = (t->dwFlags & VIDMEM_ISRECTANGULAR) ? t->dwWidth : 0;
    heap.dwTotalSize = size;
    heap.fpGARTLin = lin;
    heap.fpGARTDev = dev;
    desc = *t;
    /* DirectDraw manages it as a linear heap at the reserved address */
    desc.dwFlags = VIDMEM_ISLINEAR | VIDMEM_ISNONLOCAL | (t->dwFlags & VIDMEM_ISWC);
    desc.fpStart = lin;
    desc.fpEnd = lin + size - 1;
    desc.lpHeap = (LPVMEMHEAP)&heap;
    dbgout("ddraw: nonlocal heap of %u KiB at %x, aperture %x%s\n", size >> 10, lin, dev,
           (t->dwFlags & VIDMEM_ISWC) ? ", write combining" : "");
    return 1;
}

DWORD agp_total(void) { return agp_active() ? size : 0; }

DWORD agp_free_bytes(void)
{
    DWORD f = 0;
    for (int i = 0; i < nblocks; i++)
        if (!blocks[i].used)
            f += blocks[i].size;
    return f;
}

/* memory behind [off, off + n): commit the pages that have none */
static int commit(DWORD off, DWORD n)
{
    DWORD first = off >> 12, last = (off + n - 1) >> 12;
    for (DWORD p = first; p <= last; p++) {
        if (committed[p])
            continue;
        DWORD k = p;
        while (k <= last && !committed[k])
            k++;
        unsigned lin = (unsigned)heap.fpGARTLin, pg = p, cnt = k - p;
        if (vendor(W98RW_GART_COMMIT, &lin, &pg, &cnt, 0) != 1)
            return 0;
        for (DWORD i = p; i < k; i++)
            committed[i] = 1;
        heap.dwCommitedSize += (k - p) << 12;
        p = k - 1;
    }
    return 1;
}

/* Best fit, the lowest address among equals. The local heap takes the one
 * free the longest (hel.c), as SE does; here it was not compared. */
FLATPTR agp_alloc(DWORD bytes, DWORD align)
{
    if (!agp_active() || !bytes || bytes > size)
        return 0;
    if (align < GRAIN)
        align = GRAIN;
    bytes = (bytes + GRAIN - 1) & ~(GRAIN - 1);
    int best = -1;
    DWORD best_size = 0, best_pad = 0;
    for (int i = 0; i < nblocks; i++) {
        struct nlblock *b = &blocks[i];
        if (b->used)
            continue;
        DWORD pad = (align - (DWORD)(heap.fpGARTLin + b->off) % align) % align;
        if (b->size < pad || b->size - pad < bytes)
            continue;
        if (best < 0 || b->size < best_size) {
            best = i;
            best_size = b->size;
            best_pad = pad;
        }
    }
    if (best < 0)
        return 0;
    if (nblocks + 2 > max_blocks) {
        struct nlblock *n = HeapAlloc(GetProcessHeap(), 0, (DWORD)max_blocks * 2 * sizeof *n);
        if (!n)
            return 0;
        memcpy(n, blocks, (DWORD)nblocks * sizeof *n);
        HeapFree(GetProcessHeap(), 0, blocks);
        blocks = n;
        max_blocks *= 2;
    }
    struct nlblock b = blocks[best];
    if (!commit(b.off + best_pad, bytes))
        return 0;
    /* split into [pad][used][rest] */
    struct nlblock parts[3];
    int np = 0;
    if (best_pad)
        parts[np++] = (struct nlblock){ b.off, best_pad, 0 };
    parts[np++] = (struct nlblock){ b.off + best_pad, bytes, 1 };
    if (b.size - best_pad > bytes)
        parts[np++] = (struct nlblock){ b.off + best_pad + bytes, b.size - best_pad - bytes, 0 };
    memmove(&blocks[best + np], &blocks[best + 1], (DWORD)(nblocks - best - 1) * sizeof *blocks);
    memcpy(&blocks[best], parts, (DWORD)np * sizeof *parts);
    nblocks += np - 1;
    FLATPTR p = heap.fpGARTLin + b.off + best_pad;
    memset((void *)p, 0, bytes);
    return p;
}

void agp_free(FLATPTR p)
{
    if (!agp_contains(p))
        return;
    DWORD off = (DWORD)(p - heap.fpGARTLin);
    for (int i = 0; i < nblocks; i++) {
        if (blocks[i].off != off || !blocks[i].used)
            continue;
        blocks[i].used = 0;
        if (i + 1 < nblocks && !blocks[i + 1].used) {
            blocks[i].size += blocks[i + 1].size;
            memmove(&blocks[i + 1], &blocks[i + 2], (DWORD)(nblocks - i - 2) * sizeof *blocks);
            nblocks--;
        }
        if (i > 0 && !blocks[i - 1].used) {
            blocks[i - 1].size += blocks[i].size;
            memmove(&blocks[i], &blocks[i + 1], (DWORD)(nblocks - i - 1) * sizeof *blocks);
            nblocks--;
        }
        return;
    }
}
