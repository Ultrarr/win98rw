/* KERNEL32.DLL for win98rw: memory. VirtualAlloc takes pages from the DPMI
 * host (INT 31h/0504h); heaps are first-fit lists inside such memory, and
 * the Global and Local calls are the process heap.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define proc_heap (cur->heap)
#define MAX_REGIONS 16384          /* VirtualAlloc reservations, of all processes */

struct region { u32 base, size, handle; struct proc *owner; };
static struct dyntab rg_tab = DYNTAB_INIT(struct region, MAX_REGIONS);
static u32 rg_top;                  /* no region from here on was ever used */
#define regions ((struct region *)rg_tab.base)

/* p ends: its reservations go with its address space */
LOCALCALL void mem_proc_end(struct proc *p)
{
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].owner == p)
            regions[i].size = 0, regions[i].owner = NULL;
}

static struct region *region_of(u32 a)
{
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].size && regions[i].owner == cur &&
            a >= regions[i].base && a < regions[i].base + regions[i].size)
            return &regions[i];
    return NULL;
}

static u32 va_block(u32 a, u32 len, DWORD type, u32 *h)
{
    return (type & MEM_COMMIT) ? dpmi_alloc(a, len, h) : dpmi_reserve(a, len, h);
}

EXPORT LPVOID WINAPI VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot)
{
    (void)prot;
    if (!size) {
        SETERR(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    u32 a = (u32)addr & ~0xFFFu;
    if (a) {
        struct region *g = region_of(a);
        if (g) {                        /* inside a reservation */
            if (size > g->base + g->size - a) {
                SETERR(ERROR_INVALID_ADDRESS);
                return NULL;
            }
            if ((type & MEM_COMMIT) && !k32_commit(a, (u32)addr - a + size, 1)) {
                SETERR(ERROR_NOT_ENOUGH_MEMORY);
                return NULL;
            }
            if (type & MEM_COMMIT)
                return (LPVOID)((type & MEM_RESERVE) ? a : (u32)addr);
            return (LPVOID)a;
        }
        if (!(type & MEM_RESERVE) && !(type & MEM_COMMIT)) {
            SETERR(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        a = (u32)addr & ~0xFFFFu;       /* reservations are 64 KiB aligned */
    }
    struct region *g = NULL;
    for (u32 i = 0; i < rg_top && !g; i++)
        if (!regions[i].size)
            g = &regions[i];
    if (!g && tab_grow(&rg_tab, rg_top + 1))
        g = &regions[rg_top++];
    if (!g) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    u32 len = ((u32)addr - a + size + 0xFFF) & ~0xFFFu;
    /* a reservation alone takes address space; its pages get memory as
     * they are committed (they can be touched before that, as before, but
     * only committed ones are sure to find memory) */
    u32 h, b = va_block(a, len, type, &h);
    if (b & 0xFFFF) {
        /* Windows starts every reservation on a 64 KiB boundary, and
         * programs' own heaps count on it (Windows Installer's MSI.DLL
         * finds a block's header by masking an address): take a block
         * 60 KiB larger to learn where a free aligned range is, then
         * that range */
        dpmi_free(h);
        b = va_block(0, len + 0xF000, 0, &h);
        if (b) {
            dpmi_free(h);
            b = va_block((b + 0xFFFF) & ~0xFFFFu, len, type, &h);
        }
    }
    if (!b) {
        SETERR(a ? ERROR_INVALID_ADDRESS : ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    g->base = b;
    g->size = len;
    g->handle = h;
    g->owner = cur;
    return (LPVOID)b;
}

EXPORT BOOL WINAPI VirtualFree(LPVOID addr, SIZE_T size, DWORD type)
{
    struct region *g = region_of((u32)addr);
    if (!g) {
        SETERR(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    if (type & MEM_RELEASE) {
        dpmi_free(g->handle);
        g->size = 0;
    } else if (type & MEM_DECOMMIT) {   /* the pages give their memory back */
        u32 a = (u32)addr & ~0xFFFu;
        if (!size && a == g->base)
            size = g->size;
        if (size > g->base + g->size - a) {
            SETERR(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        k32_commit(a, (u32)addr - a + size, 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI VirtualProtect(LPVOID a, SIZE_T n, DWORD prot, PDWORD old)
{
    (void)a; (void)n; (void)prot;
    if (old)
        *old = PAGE_EXECUTE_READWRITE;
    return TRUE;
}

EXPORT SIZE_T WINAPI VirtualQuery(LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len)
{
    if (len < sizeof *mi)
        return 0;
    memset(mi, 0, sizeof *mi);
    u32 p = (u32)a & ~0xFFFu;
    mi->BaseAddress = (PVOID)p;
    struct region *g = region_of(p);
    struct module *m = NULL;
    for (struct module *x = mod_first(); x; x = mod_next(x))
        if (p >= x->base && p < x->base + x->size)
            m = x;
    if (g || m) {
        u32 b = g ? g->base : m->base, s = g ? g->size : m->size;
        mi->AllocationBase = (PVOID)b;
        mi->RegionSize = b + s - p;
        mi->State = MEM_COMMIT;
        mi->Protect = mi->AllocationProtect = PAGE_EXECUTE_READWRITE;
        mi->Type = m ? MEM_IMAGE : MEM_PRIVATE;
    } else {
        mi->RegionSize = 0x1000;
        mi->State = MEM_FREE;
        mi->Protect = PAGE_NOACCESS;
    }
    return sizeof *mi;
}

/* Heaps: a list of arenas, each a list of blocks with a 16-byte header.
 *
 * An arena is address space (dpmi_reserve); memory is committed to it as
 * blocks are handed out, so a heap costs what the program uses of it and
 * not the megabyte of the arena. Headers and the bodies of used blocks
 * are always committed. A free block's `used` is BLK_FREE plus how many
 * bytes at the start of its body are committed. */
struct blk { u32 size; u32 used; struct blk *next, *prev; };  /* size without header */
struct heap {                       /* at the start of a page of its own */
    u32 magic, flags;
    struct blk *first;
    /* where HeapAlloc's first-fit search starts: no block before it in
     * the list is free (NULL: from the first). Blocks that live as long as
     * the system (windows, DCs, bitmaps in the shared heap) are not walked
     * again on every allocation. */
    struct blk *ff;
    u32 handle;                     /* of this page */
    u32 narenas, arenas[];          /* the arenas' handles, for HeapDestroy */
};
#define HEAP_ARENAS ((0x1000 - sizeof(struct heap)) / sizeof(u32))
#define HEAP_MAGIC 0x50414548u
#define ARENA (1u << 20)
#define BLK_FREE 0x80000000u
#define ARENA_FIRST 0x4000u         /* committed with a new arena */
#define ARENA_STEP 0x10000u         /* and at least this much more when it runs out */
#define blk_free(b) (((b)->used & BLK_FREE) != 0)
#define blk_have(b) ((b)->used & ~BLK_FREE)

/* HEAP_SHARED_: in the shared arena, for every process */
static u32 heap_mem(u32 flags, u32 len, u32 *h, int reserve)
{
    if (flags & HEAP_SHARED_)
        return (u32)shared_alloc_as(len, h, reserve);
    return reserve ? dpmi_reserve(0, len, h) : dpmi_alloc(0, len, h);
}

static struct blk *arena_new(struct heap *hp, u32 need)
{
    u32 len = need + sizeof(struct blk) * 2 > ARENA ? (need + sizeof(struct blk) * 2 + 0xFFFF) & ~0xFFFFu : ARENA;
    if (hp->narenas >= HEAP_ARENAS)
        return NULL;
    u32 h, a = heap_mem(hp->flags, len, &h, 1);
    if (!a)
        return NULL;
    /* committed at once: what the request that made the arena needs, so
     * that an arena no memory can back does not stay behind */
    u32 have = (need + sizeof(struct blk) * 2 + 0xFFF) & ~0xFFFu;
    if (have < ARENA_FIRST)
        have = ARENA_FIRST;
    if (have > len || !k32_have_vendor())
        have = len;
    if (!k32_commit(a, have, 1)) {
        dpmi_free(h);
        return NULL;
    }
    hp->arenas[hp->narenas++] = h;
    struct blk *b = (struct blk *)a;
    b->size = len - sizeof *b;
    b->used = BLK_FREE | (have - sizeof *b);
    b->prev = NULL;
    b->next = hp->first;          /* arenas are not merged with each other */
    if (hp->first)
        hp->first->prev = b;
    hp->first = b;
    hp->ff = NULL;                /* a free block at the head */
    return b;
}

static struct heap *heap_of(HANDLE h)
{
    struct heap *hp = (struct heap *)h;
    if (!hp || hp->magic != HEAP_MAGIC) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return hp;
}

EXPORT HANDLE WINAPI HeapCreate(DWORD flags, SIZE_T init, SIZE_T max)
{
    (void)init; (void)max;
    u32 h, a = heap_mem(flags, 0x1000, &h, 0);
    if (!a) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    struct heap *hp = (struct heap *)a;
    hp->magic = HEAP_MAGIC;
    hp->flags = flags;
    hp->first = NULL;
    hp->ff = NULL;
    hp->handle = h;
    hp->narenas = 0;
    return (HANDLE)hp;
}

EXPORT BOOL WINAPI HeapDestroy(HANDLE h)
{
    struct heap *hp = heap_of(h);
    if (!hp)
        return FALSE;
    if (hp == (struct heap *)proc_heap || (hp->flags & HEAP_SHARED_)) {
        SETERR(ERROR_INVALID_HANDLE);   /* the process's own heap and the system's stay */
        return FALSE;
    }
    hp->magic = 0;
    for (u32 i = 0; i < hp->narenas; i++)
        dpmi_free(hp->arenas[i]);
    dpmi_free(hp->handle);
    return TRUE;
}

/* made on first use, so that the program's image base is still free
 * when KERNEL32 maps the program */
EXPORT HANDLE WINAPI GetProcessHeap(void)
{
    if (!proc_heap)
        proc_heap = HeapCreate(0, 0, 0);
    return (HANDLE)proc_heap;
}

/* win98rw: the heap of our system DLLs (USER32, GDI32): windows, DCs and
 * bitmaps are seen by every process */
EXPORT HANDLE WINAPI W98RW_SharedHeap(void)
{
    static HANDLE h;
    if (!h)
        h = HeapCreate(HEAP_SHARED_, 0, 0);
    return h;
}

EXPORT LPVOID WINAPI HeapAlloc(HANDLE h, DWORD flags, SIZE_T n)
{
    struct heap *hp = heap_of(h);
    if (!hp)
        return NULL;
    u32 need = (n + 15) & ~15u;
    if (!need)
        need = 16;
    if (n >= BLK_FREE) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    u32 steps = 0;
    for (int pass = 0; pass < 2; pass++) {
        int seen_free = 0;
        /* a start that is no longer in the list (a block freed with
         * another heap's handle merged it away): from the first */
        struct blk *st = hp->ff;
        if (st && (st->prev ? st->prev->next != st : hp->first != st))
            st = NULL;
        for (struct blk *b = st ? st : hp->first; b; b = b->next) {
            /* a block list that loops (a program wrote over a header):
             * say so and fail, rather than spin in here for ever */
            if (++steps == 2000000) {
                dbg("HeapAlloc: heap %x (%s) is damaged: its block list loops at %x\n", (u32)hp,
                    hp == (struct heap *)proc_heap ? "process" : (hp->flags & HEAP_SHARED_) ? "shared" : "own",
                    (u32)b);
                break;
            }
            if (!blk_free(b))
                continue;
            if (!seen_free) {
                seen_free = 1;
                hp->ff = b;             /* every block before it is in use */
            }
            if (b->size < need)
                continue;
            int split = b->size >= need + sizeof *b + 32;
            /* what must be committed: the body, or the part handed out
             * and the header of the rest */
            u32 have = blk_have(b), want = split ? need + sizeof *b : b->size;
            if (want > have) {
                u32 to = (want + ARENA_STEP - 1) & ~(ARENA_STEP - 1);
                if (to > b->size)
                    to = b->size;
                if (!k32_commit((u32)(b + 1) + have, to - have, 1)) {
                    to = want;          /* no room to grow ahead: just this block */
                    if (!k32_commit((u32)(b + 1) + have, to - have, 1))
                        continue;       /* no memory: another block may have some */
                }
                have = to;
            }
            if (split) {
                struct blk *r = (struct blk *)((u8 *)(b + 1) + need);
                r->size = b->size - need - sizeof *b;
                r->used = BLK_FREE | (have - need - sizeof *b);
                r->next = b->next;
                r->prev = b;
                if (b->next)
                    b->next->prev = r;
                b->next = r;
                b->size = need;
            }
            b->used = n ? n : 1;
            if (flags & HEAP_ZERO_MEMORY)
                memset(b + 1, 0, b->size);
            return b + 1;
        }
        if (pass || steps >= 2000000 || !arena_new(hp, need))
            break;
    }
    {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        dbg("HeapAlloc(%x) failed: %u KiB free\n", n, ms.dwAvailPhys >> 10);
    }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

static struct blk *blk_of(LPCVOID p) { return p ? (struct blk *)p - 1 : NULL; }

/* a block we handed out: blocks are 16-byte aligned and linked to aligned
 * neighbours. Programs pass other pointers (Windows fails the call, it
 * does not fault), and a freed block is not freed twice. */
static int heap_block(const struct blk *b)
{
    return !((u32)b & 15) && b->used && !blk_free(b) && !((u32)b->next & 15) && !((u32)b->prev & 15) &&
           (!b->next || b->next->prev == b) && (!b->prev || b->prev->next == b);
}

EXPORT BOOL WINAPI HeapFree(HANDLE h, DWORD flags, LPVOID p)
{
    (void)flags;
    if (!p)
        return TRUE;
    if (!heap_of(h))
        return FALSE;
    struct blk *b = blk_of(p);
    if (!heap_block(b)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    b->used = BLK_FREE | b->size;       /* its body stays committed */
    struct heap *hp = (struct heap *)h;
    /* the search's start stays before every free block: within one arena
     * the list is in address order; with several, start from the first */
    if (hp->ff && (b < hp->ff || hp->narenas > 1))
        hp->ff = NULL;
    /* merge with free neighbours that are adjacent in memory */
    if (b->next && blk_free(b->next) && (u8 *)(b + 1) + b->size == (u8 *)b->next) {
        struct blk *n = b->next;
        if (hp->ff == n)
            hp->ff = b;
        b->used += sizeof *n + blk_have(n);
        b->size += n->size + sizeof *n;
        b->next = n->next;
        if (n->next)
            n->next->prev = b;
    }
    if (b->prev && blk_free(b->prev) && (u8 *)(b->prev + 1) + b->prev->size == (u8 *)b) {
        struct blk *pv = b->prev;
        if (hp->ff == b)
            hp->ff = pv;
        if (blk_have(pv) == pv->size)
            pv->used += sizeof *b + blk_have(b);
        pv->size += b->size + sizeof *b;
        pv->next = b->next;
        if (b->next)
            b->next->prev = pv;
    }
    return TRUE;
}

EXPORT SIZE_T WINAPI HeapSize(HANDLE h, DWORD flags, LPCVOID p)
{
    (void)h; (void)flags;
    struct blk *b = blk_of(p);
    return b ? b->used : (SIZE_T)-1;
}

EXPORT LPVOID WINAPI HeapReAlloc(HANDLE h, DWORD flags, LPVOID p, SIZE_T n)
{
    if (!p)
        return HeapAlloc(h, flags, n);
    struct blk *b = blk_of(p);
    u32 old = b->used;
    if (n <= b->size) {
        if ((flags & HEAP_ZERO_MEMORY) && n > old)
            memset((u8 *)p + old, 0, n - old);
        b->used = n ? n : 1;
        return p;
    }
    if (flags & HEAP_REALLOC_IN_PLACE_ONLY) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    void *q = HeapAlloc(h, flags, n);
    if (!q)
        return NULL;
    memcpy(q, p, old);
    HeapFree(h, 0, p);
    return q;
}

EXPORT BOOL WINAPI HeapValidate(HANDLE h, DWORD f, LPCVOID p) { (void)f; (void)p; return heap_of(h) != NULL; }
EXPORT SIZE_T WINAPI HeapCompact(HANDLE h, DWORD f) { (void)h; (void)f; return 0x100000; }

EXPORT HGLOBAL WINAPI GlobalAlloc(UINT f, SIZE_T n) { return HeapAlloc(GetProcessHeap(), (f & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, n); }
EXPORT HGLOBAL WINAPI GlobalFree(HGLOBAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI GlobalLock(HGLOBAL p) { return p; }
EXPORT BOOL WINAPI GlobalUnlock(HGLOBAL p) { (void)p; return TRUE; }
EXPORT SIZE_T WINAPI GlobalSize(HGLOBAL p) { return HeapSize(GetProcessHeap(), 0, p); }
/* GMEM_MODIFY / LMEM_MODIFY change the flags only: the block stays */
EXPORT HGLOBAL WINAPI GlobalReAlloc(HGLOBAL p, SIZE_T n, UINT f) { if (f & GMEM_MODIFY) return p; return HeapReAlloc(GetProcessHeap(), (f & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, p, n); }
EXPORT HLOCAL WINAPI LocalAlloc(UINT f, SIZE_T n) { return HeapAlloc(GetProcessHeap(), (f & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, n); }
EXPORT HLOCAL WINAPI LocalFree(HLOCAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI LocalLock(HLOCAL p) { return p; }
EXPORT BOOL WINAPI LocalUnlock(HLOCAL p) { (void)p; return TRUE; }
EXPORT SIZE_T WINAPI LocalSize(HLOCAL p) { return HeapSize(GetProcessHeap(), 0, p); }
EXPORT HLOCAL WINAPI LocalReAlloc(HLOCAL p, SIZE_T n, UINT f) { if (f & LMEM_MODIFY) return p; return HeapReAlloc(GetProcessHeap(), (f & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, p, n); }

EXPORT VOID WINAPI GlobalMemoryStatus(LPMEMORYSTATUS ms)
{
    u8 info[48];
    memset(info, 0xFF, sizeof info);
    __asm__ volatile("int $0x31" :: "a"(0x0500), "D"(info) : "memory", "cc");
    /* free physical memory (0x14: pages that hold nothing now, as Windows
     * counts it; 0: what can still be allocated, less where memory is
     * promised to untouched pages, or an older host without 0x14) */
    u32 freeb = *(u32 *)(info + 0x14) != 0xFFFFFFFFu ? *(u32 *)(info + 0x14) * 4096 : *(u32 *)info;
    u32 total = *(u32 *)(info + 0x18) * 4096;
    ms->dwLength = sizeof *ms;
    ms->dwTotalPhys = total;
    ms->dwAvailPhys = freeb;
    ms->dwMemoryLoad = total ? 100 - (u32)((u64)freeb * 100 / total) : 0;
    /* the swap file (0x20: its pages, 0x24: ours, the free ones; FFFFFFFFh
     * from a host without one). As Windows 98 counts it, the page file is
     * the memory a program can have: the free memory and the file's room */
    u32 swt = *(u32 *)(info + 0x20), swf = *(u32 *)(info + 0x24);
    if (swt == 0xFFFFFFFFu || swf == 0xFFFFFFFFu)
        swt = swf = 0;
    ms->dwTotalPageFile = total + swt * 4096;
    ms->dwAvailPageFile = freeb + swf * 4096;
    ms->dwTotalVirtual = 0x7FC00000;
    ms->dwAvailVirtual = freeb;
}

EXPORT HGLOBAL WINAPI GlobalHandle(LPCVOID p) { return (HGLOBAL)p; }

/* Windows 98's KERNEL32 has the Rtl memory functions too (forwarded to
 * NTDLL on NT) */
/* (exported under their names by kernel32.def) */
void WINAPI K32RtlZeroMemory(void *d, SIZE_T n) { memset(d, 0, n); }
void WINAPI K32RtlFillMemory(void *d, SIZE_T n, BYTE v) { memset(d, v, n); }
void WINAPI K32RtlMoveMemory(void *d, const void *s, SIZE_T n) { memmove(d, s, n); }

EXPORT UINT WINAPI GlobalFlags(HGLOBAL h) { (void)h; return 0; }
/* Win32 memory does not move: the largest free block is what is free */
EXPORT SIZE_T WINAPI GlobalCompact(DWORD min)
{
    (void)min;
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return m.dwAvailPhys;
}

/* every page stays in memory: nothing is swapped out */
EXPORT BOOL WINAPI VirtualLock(LPVOID p, SIZE_T n) { return p != NULL; }
EXPORT BOOL WINAPI VirtualUnlock(LPVOID p, SIZE_T n) { return p != NULL; }

/* ------------------------------------------- local and global memory
 * Our local and global handles are the blocks' addresses: there
 * is no lock count and nothing moves, so these answer for fixed blocks. */
EXPORT HLOCAL WINAPI LocalHandle(LPCVOID p) { return (HLOCAL)p; }
EXPORT UINT WINAPI LocalFlags(HLOCAL h)
{
    if (!h || HeapSize(GetProcessHeap(), 0, h) == (SIZE_T)-1) {
        SETERR(ERROR_INVALID_HANDLE);
        return LMEM_INVALID_HANDLE;
    }
    return 0;
}
EXPORT SIZE_T WINAPI LocalCompact(UINT n) { (void)n; return HeapCompact(GetProcessHeap(), 0); }
EXPORT SIZE_T WINAPI LocalShrink(HLOCAL h, UINT n) { (void)h; (void)n; return 0x10000; }
EXPORT VOID WINAPI GlobalFix(HGLOBAL h) { (void)h; }
EXPORT VOID WINAPI GlobalUnfix(HGLOBAL h) { (void)h; }
EXPORT LPVOID WINAPI GlobalWire(HGLOBAL h) { return GlobalLock(h); }
EXPORT BOOL WINAPI GlobalUnWire(HGLOBAL h) { return GlobalUnlock(h); }
EXPORT BOOL WINAPI IsBadHugeReadPtr(LPCVOID p, UINT_PTR n) { return IsBadReadPtr(p, n); }
EXPORT BOOL WINAPI IsBadHugeWritePtr(LPVOID p, UINT_PTR n) { return IsBadWritePtr(p, n); }

EXPORT DWORD WINAPI GetProcessHeaps(DWORD n, PHANDLE h)
{
    if (n >= 1 && h)
        h[0] = GetProcessHeap();
    return 1;
}
