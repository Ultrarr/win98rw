/* KERNEL32.DLL for win98rw: memory. VirtualAlloc takes pages from the DPMI
 * host (INT 31h/0504h); heaps are first-fit lists inside such memory, and
 * the Global and Local calls are the process heap.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"

#define proc_heap (cur->heap)
#define MAX_REGIONS 16384          /* VirtualAlloc reservations, of all processes */

/* A live region with no owner is shared. It survives the creator and
 * another process can query, commit and release it at the same address. */
struct region {
    u32 base, size, handle;
    struct proc *owner;
    DWORD prot;                     /* it was allocated with (prot_known) */
    u8 *pages;                      /* each page's protection, in the shared heap; NULL: all have page */
    u8 page;
    u8 fresh;                       /* nothing was committed yet */
    u8 watch;                       /* reserved with MEM_WRITE_WATCH */
};
static struct dyntab rg_tab = DYNTAB_INIT(struct region, MAX_REGIONS);
static u32 rg_top;                  /* no region from here on was ever used */
#define regions ((struct region *)rg_tab.base)

static u32 watches;                 /* live regions with a write watch */

static void region_end(struct region *g)
{
    if (g->pages)
        HeapFree(W98RW_SharedHeap(), 0, g->pages);
    if (g->watch)
        watches--;
    g->size = 0;
    g->owner = NULL;
    g->pages = NULL;
    g->watch = 0;
}

/* p ends: its reservations go with its address space */
LOCALCALL void mem_proc_end(struct proc *p)
{
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].size && regions[i].owner == p)
            region_end(&regions[i]);
}

static struct region *region_in(const struct proc *p, u32 a)
{
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].size && (!regions[i].owner || regions[i].owner == p) &&
            a >= regions[i].base && a < regions[i].base + regions[i].size)
            return &regions[i];
    return NULL;
}
static struct region *region_of(u32 a) { return region_in(cur, a); }

/* The protection Windows 98 SE keeps for one that is asked for; 0: it
 * refuses it with error 87. There is no execute right, PAGE_NOCACHE is
 * dropped, and guard and copy-on-write pages are not to be had
 * (tools/apiprobe, group "protect"). */
static u8 prot_known(DWORD prot)
{
    switch (prot & ~PAGE_NOCACHE) {
    case PAGE_NOACCESS: return PAGE_NOACCESS;
    case PAGE_READONLY: case PAGE_EXECUTE: case PAGE_EXECUTE_READ: return PAGE_READONLY;
    case PAGE_READWRITE: case PAGE_EXECUTE_READWRITE: return PAGE_READWRITE;
    }
    return 0;
}

static u8 page_prot(const struct region *g, u32 a)
{
    return g->pages ? g->pages[(a - g->base) >> 12] : g->page;
}

/* the pages of [a, a + pages) that are alike committed or not, from a on */
static u32 commit_run(u32 a, u32 pages, u32 *committed)
{
    *committed = 1;
    if (k32_have_vendor() && k32_vcall(W98RW_QUERY_COMMIT, &a, &pages, committed, NULL, NULL))
        *committed = 1;
    return pages;
}

/* What the program asked for is only written down: the pages stay open.
 * With no memory for the table all pages of the region keep the old one. */
static void set_prot(struct region *g, u32 a, u32 n, u8 prot)
{
    if (!g->pages && prot == g->page)
        return;
    if (n == g->size >> 12) {
        if (g->pages)
            HeapFree(W98RW_SharedHeap(), 0, g->pages);
        g->pages = NULL;
        g->page = prot;
        return;
    }
    if (!g->pages) {
        g->pages = HeapAlloc(W98RW_SharedHeap(), 0, g->size >> 12);
        if (!g->pages)
            return;
        memset(g->pages, g->page, g->size >> 12);
    }
    memset(g->pages + ((a - g->base) >> 12), prot, n);
}

/* The region at base holds the bytes of a mapping, with a view of protection
 * prot now: Windows 98 SE shows PAGE_NOACCESS for the allocation. */
LOCALCALL void mem_view(u32 base, u8 prot)
{
    struct region *g = region_of(base);
    if (!g)
        return;
    g->prot = PAGE_NOACCESS;
    set_prot(g, g->base, g->size >> 12, prot);
}

/* pages [a, a + n) are about to be committed: those that are not yet get
 * prot, the others keep theirs */
static void commit_prot(struct region *g, u32 a, u32 n, u8 prot)
{
    if (g->fresh) {
        g->fresh = 0;
        g->page = prot;
        return;
    }
    for (u32 k, on; n; a += k << 12, n -= k) {
        k = commit_run(a, n, &on);
        if (!k || k > n)
            k = n;
        if (!on)
            set_prot(g, a, k, prot);
    }
}

static u32 va_block(u32 a, u32 len, DWORD type, u32 *h)
{
    return (type & MEM_COMMIT) ? dpmi_alloc(a, len, h) : dpmi_reserve(a, len, h);
}

/* a block at a, or anywhere on a 64 KiB boundary. Windows starts every
 * reservation (and every heap) there, and programs' own heaps count on it
 * (Windows Installer's MSI.DLL finds a block's header by masking an
 * address): when the host's block is not aligned, take one 60 KiB larger
 * to learn where a free aligned range is, then that range */
static u32 va_aligned(u32 a, u32 len, DWORD type, u32 *h)
{
    u32 b = va_block(a, len, type, h);
    if (b & 0xFFFF) {
        dpmi_free(*h);
        b = va_block(0, len + 0xF000, 0, h);
        if (b) {
            dpmi_free(*h);
            b = va_block((b + 0xFFFF) & ~0xFFFFu, len, type, h);
        }
    }
    return b;
}

/* The kernel's disk cache borrows free memory for what a program wrote. A
 * program that asks for so much that the disk has to take that first, or
 * that the swap file has to be made or to grow, lets the others run
 * meanwhile. Only for the program's own calls: the system DLLs' are not interrupted. */
#define ROOM_SHORT 0x40000u         /* our choice: more than SHORT_FRAMES less KERNEL_SPARE (the kernel's) */
#define ROOM_TURN_MS 40             /* our choice: the others' turn after so long */
__attribute__((noinline)) void make_room(u32 size)
{
    u32 since = k32_ms(), waited = 0, rounds = 0;
    if (*k32_lent & LENT_SHORT)
        size = size < 0x7FFFFFFFu - ROOM_SHORT ? size + ROOM_SHORT : size;
    for (u32 c = size; k32_have_vendor() && !k32_vcall(W98RW_MEM_ROOM | KIO_MAYWAIT, &rounds, &c, NULL, NULL, NULL) && c;
         c = size) {
        waited = 1;
        if (k32_ms() - since >= ROOM_TURN_MS) {
            k32_pass();
            since = k32_ms();
        }
    }
    if (waited)
        k32_pass();                 /* the call itself takes a while, too */
}

/* The shared DLLs' own requests for size bytes (w32/lib/ahead.h), in a call the
 * program's own code made, before anything is held or changed */
EXPORT void WINAPI W98RW_RoomAhead(DWORD size)
{
    if (ROOM_WANTED(size) && !cur->loader.OwningThread)
        make_room(size);
}
EXPORT const volatile u32 *WINAPI W98RW_LentAddr(void) { return k32_lent; }

EXPORT LPVOID WINAPI VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot)
{
    if (type & MEM_COMMIT)
        MAKE_ROOM(size);
    /* Windows 98 SE refuses every type and protection it does not know:
     * MEM_RESET, physical and large pages and guard pages among them */
    u8 page = prot_known(prot);
    if (!page || !(type & (MEM_COMMIT | MEM_RESERVE)) ||
        (type & ~(MEM_COMMIT | MEM_RESERVE | MEM_TOP_DOWN | MEM_WRITE_WATCH | MEM_SHARED_)) ||
        ((type & MEM_WRITE_WATCH) && !(type & MEM_RESERVE)))
        return fail_null(ERROR_INVALID_PARAMETER);
    if (!size)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    u32 a = (u32)addr & ~0xFFFu;
    int shared = (type & MEM_SHARED_) && (!addr || a >= SHARED_ARENA);
    if (a) {
        struct region *g = region_of(a);
        if (map_holds(a, g ? g->base : 0) == 1)
            return fail_null(ERROR_NOT_ENOUGH_MEMORY);
        if (g) {                        /* inside a reservation */
            if (type & MEM_RESERVE) {       /* the addresses are taken */
                return fail_null(ERROR_NOT_ENOUGH_MEMORY);
            }
            if (size > g->base + g->size - (u32)addr)
                return fail_null(ERROR_INVALID_ADDRESS);
            commit_prot(g, a, ((u32)addr - a + size + 0xFFF) >> 12, page);
            if (!k32_commit(a, (u32)addr - a + size, 1))
                return fail_null(ERROR_NOT_ENOUGH_MEMORY);
            return addr;
        }
        if (!shared)
            a = (u32)addr & ~0xFFFFu;   /* private reservations are 64 KiB aligned */
    }
    if (size > ~0u - ((u32)addr - a) - 0xFFF)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    struct region *g = NULL;
    for (u32 i = 0; i < rg_top && !g; i++)
        if (!regions[i].size)
            g = &regions[i];
    if (!g && tab_grow(&rg_tab, rg_top + 1))
        g = &regions[rg_top++];
    if (!g)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    u32 len = ((u32)addr - a + size + 0xFFF) & ~0xFFFu;
    /* a reservation alone takes address space; its pages get memory as
     * they are committed (they can be touched before that, as before, but
     * only committed ones are sure to find memory) */
    /* The 9x shared arena allocates whole pages, even for a new
     * reservation. A fixed address there can be reused after release. */
    u32 h, b;
    if (shared)
        b = a ? va_block(a, len, type, &h) : (u32)shared_alloc_as(len, &h, !(type & MEM_COMMIT));
    else
        b = va_aligned(a, len, type, &h);
    if (!b)
        return fail_null(a ? ERROR_INVALID_ADDRESS : ERROR_NOT_ENOUGH_MEMORY);
    g->base = b;
    g->size = len;
    g->handle = h;
    g->owner = shared ? NULL : cur;
    g->prot = g->page = page;
    g->pages = NULL;
    g->fresh = !(type & MEM_COMMIT);
    g->watch = (type & MEM_WRITE_WATCH) != 0;
    watches += g->watch;
    return (LPVOID)b;
}

EXPORT BOOL WINAPI VirtualFree(LPVOID addr, SIZE_T size, DWORD type)
{
    struct region *g = region_of((u32)addr);
    /* A view of a file stays as it is, and the last error too: Age of
     * Empires decommits the parts of its data files it has read, looks at
     * them again and finds them there. */
    if (map_holds((u32)addr, g ? g->base : 0)) {
        if (!size && (type & MEM_DECOMMIT))
            SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!g)
        return fail(ERROR_INVALID_ADDRESS);
    u32 a = (u32)addr & ~0xFFFu;
    if ((type != MEM_RELEASE || size) && (type != MEM_DECOMMIT || (!size && a != g->base)))
        return fail(ERROR_INVALID_PARAMETER);
    if (type == MEM_RELEASE) {
        if (a != g->base)
            return FALSE;               /* and no error is set, there too */
        dpmi_free(g->handle);
        region_end(g);
        return TRUE;
    }
    if (!size)                          /* the pages give their memory back */
        size = g->size;
    if (size > g->base + g->size - (u32)addr)
        return FALSE;                   /* the same */
    k32_commit(a, (u32)addr - a + size, 0);
    return TRUE;
}

/* The protection is kept per page and shown again, but not enforced. All
 * the pages must be committed. */
EXPORT BOOL WINAPI VirtualProtect(LPVOID addr, SIZE_T n, DWORD prot, PDWORD old)
{
    u32 a = (u32)addr & ~0xFFFu, left = ((u32)addr & 0xFFF) + n;
    u8 page = prot_known(prot);
    MEMORY_BASIC_INFORMATION mi;
    DWORD was = 0;
    if (!page || !n || left < n)
        return fail(ERROR_INVALID_PARAMETER);
    left = (left >> 12) + ((left & 0xFFF) != 0);
    for (u32 at = a, k = left, run; k; k -= run, at += run << 12) {
        if (!VirtualQuery((LPCVOID)at, &mi, sizeof mi) || mi.State != MEM_COMMIT)
            return fail(ERROR_INVALID_PARAMETER);
        if (!was)
            was = mi.Protect;
        run = mi.RegionSize >> 12;
        if (!run || run > k)
            run = k;
    }
    struct region *g = region_of(a);
    if (g && left <= (g->base + g->size - a) >> 12)
        set_prot(g, a, left, page);
    if (page == PAGE_NOACCESS)
        stack_guard_again(a);
    if (old)
        *old = was;
    return TRUE;
}

/* ReadFile counts every page of its buffer as written, before it looks at
 * the handle: so does Windows 98 SE */
void watch_touch(void *buf, u32 n)
{
    struct region *g = watches && n ? region_of((u32)buf) : NULL;
    if (!g || !g->watch)
        return;
    u32 a = (u32)buf, end = g->base + g->size;
    if (n < end - a)
        end = a + n;
    for (; a < end; a = (a & ~0xFFFu) + 0x1000)
        __asm__ volatile("lock; orb $0, (%0)" : : "r"(a) : "memory", "cc");
}

/* The pages of a reservation made with MEM_WRITE_WATCH that were written
 * to (Windows 98 SE has it, tools/apiprobe, group "memory"); the CPU's
 * dirty bits tell. Both return 0, for memory without a watch as well, and
 * -1 where nothing is allocated. */
static int watched(u32 a, SIZE_T n, u32 *pages)
{
    struct region *g = region_of(a);
    MEMORY_BASIC_INFORMATION mi;
    *pages = 0;
    if (!g)
        return VirtualQuery((LPCVOID)a, &mi, sizeof mi) && mi.State != MEM_FREE;
    if (g->watch && n) {
        if (n > g->base + g->size - a)
            n = g->base + g->size - a;
        *pages = ((a & 0xFFF) + n + 0xFFF) >> 12;
    }
    return 1;
}

EXPORT UINT WINAPI GetWriteWatch(DWORD flags, PVOID addr, SIZE_T n, PVOID *at, ULONG_PTR *count, PULONG gran)
{
    u32 b = (u32)addr & ~0xFFFu, pages, reset = flags & WRITE_WATCH_FLAG_RESET, room, to = (u32)at;
    if (!count || !gran)
        return 0;
    if (!at)
        return *count ? ERROR_INVALID_PARAMETER : 0;
    if (!watched((u32)addr, n, &pages))
        return (UINT)-1;
    room = *count;
    if (!pages || !room || k32_vcall(W98RW_WRITE_WATCH, &b, &pages, &reset, &room, &to))
        pages = 0;
    *count = pages;
    *gran = 0x1000;
    return 0;
}

EXPORT UINT WINAPI ResetWriteWatch(LPVOID addr, SIZE_T n)
{
    u32 b = (u32)addr & ~0xFFFu, pages, reset = 1, room = ~0u;
    if (!watched((u32)addr, n, &pages))
        return (UINT)-1;
    if (pages)
        k32_vcall(W98RW_WRITE_WATCH, &b, &pages, &reset, &room, NULL);
    return 0;
}

/* a process that runs, from its handle; NULL: err is set */
static struct proc *proc_running(HANDLE h, DWORD err)
{
    struct proc *p = h == GetCurrentProcess() ? cur : h_get(h, H_PROC) ? proc_of(h) : NULL;
    if (p && p->state == P_RUN && p->as_live)
        return p;
    return fail_null(err);
}

/* the image of p at address a: 1 and its base and size */
static int image_at(struct proc *p, u32 a, u32 *base, u32 *size)
{
    static struct module copy;          /* another process's records are in its address space */
    int own = p == cur;
    for (struct module *m = own ? mod_first() : p->mods, *next; m; m = next) {
        struct module *x = m;
        if (own)
            next = mod_next(m);
        else {
            if ((u32)m < SHARED_ARENA) {
                if (!remote_module(p, m, &copy))
                    return 0;
                x = &copy;
            }
            next = x->next ? x->next : x->shared ? NULL : shared_mods;
        }
        if (a >= x->base && a < x->base + x->size) {
            *base = x->base;
            *size = x->size;
            return 1;
        }
    }
    return 0;
}

static SIZE_T query(struct proc *p, LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len);

EXPORT SIZE_T WINAPI VirtualQuery(LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len)
{
    return query(cur, a, mi, len);
}

EXPORT SIZE_T WINAPI VirtualQueryEx(HANDLE h, LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len)
{
    struct proc *p = proc_running(h, ERROR_INVALID_HANDLE);
    return p ? query(p, a, mi, len) : 0;
}

/* another process's pages: nothing of their protection changes */
EXPORT BOOL WINAPI VirtualProtectEx(HANDLE h, LPVOID a, SIZE_T n, DWORD prot, PDWORD old)
{
    struct proc *p = proc_running(h, ERROR_INVALID_PARAMETER);
    if (p == cur)
        return VirtualProtect(a, n, prot, old);
    if (p && old)
        *old = PAGE_EXECUTE_READWRITE;
    return p != NULL;
}

static SIZE_T query(struct proc *who, LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len)
{
    if (len < sizeof *mi)
        return 0;
    memset(mi, 0, sizeof *mi);
    u32 p = (u32)a & ~0xFFFu;
    mi->BaseAddress = (PVOID)p;
    struct region *g = region_in(who, p);
    u32 mb = 0, ms = 0;
    int m = image_at(who, p, &mb, &ms);
    /* memory KERNEL32 took for itself (heaps, stacks, views): the kernel's
     * block that holds it, or the free range there */
    u32 kb = p, ksize = 0, held = 0, as = who == cur ? 0 : who->as + 1;
    if (!g && !m && k32_have_vendor() && k32_vcall(W98RW_QUERY_BLOCK, &kb, &ksize, &held, &as, NULL))
        ksize = 0;
    if (g || m || held) {
        u32 b = g ? g->base : m ? mb : kb, s = g ? g->size : m ? ms : ksize;
        mi->AllocationBase = (PVOID)b;
        mi->RegionSize = b + s - p;
        mi->State = MEM_COMMIT;
        mi->Protect = mi->AllocationProtect = PAGE_EXECUTE_READWRITE;
        if (g) {
            mi->AllocationProtect = g->prot;
            mi->Protect = page_prot(g, p);
        }
        if ((g && (!g->owner || who == cur)) || (!g && !m && (who == cur || p >= SHARED_ARENA))) {
            /* consecutive pages of the same commit state */
            u32 at = p, pages = mi->RegionSize >> 12, committed = 0;
            if (k32_have_vendor() && !k32_vcall(W98RW_QUERY_COMMIT, &at, &pages, &committed, NULL, NULL)) {
                mi->RegionSize = pages << 12;
                if (!committed) {
                    mi->State = MEM_RESERVE;
                    mi->Protect = PAGE_NOACCESS;    /* Windows 98's answer (NT gives 0) */
                }
            }
        }
        if (g && g->pages && mi->State == MEM_COMMIT) {     /* and of the same protection */
            u32 n = 0x1000;
            while (n < mi->RegionSize && page_prot(g, p + n) == mi->Protect)
                n += 0x1000;
            mi->RegionSize = n;
        }
        if (!g && !m)
            mi->Protect = mi->State == MEM_COMMIT ? PAGE_READWRITE : PAGE_NOACCESS, mi->AllocationProtect = PAGE_READWRITE;
        mi->Type = m ? MEM_IMAGE : MEM_PRIVATE;
    } else {
        mi->RegionSize = ksize ? ksize : 0x1000;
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
/* One header per reservation, independent of the block links. Keep the
 * committed prefix so a heap walk never has to probe reserved pages.
 *
 * An arena is searched in chunks (our sizes): where the first block that
 * starts in each is, and a size in 16 bytes that no free block starting
 * there exceeds. HeapAlloc passes the chunks that cannot have what it needs
 * without reading the headers of the blocks in use there, and still finds
 * the first block that fits. Both tables follow the header, which is `head`
 * bytes with them. */
#define CHUNK_SHIFT 13                  /* 8 KiB */
#define CHUNKS 512                      /* at most: a larger arena has larger chunks */
struct arena { u32 handle, size, have; struct heap *owner; u32 head, chunks, shift; struct blk **first; u16 *most; };
/* The sizes HeapAlloc's search has a start of its own for: a small hole
 * near the front must not keep every larger request walking from there. */
#define FITS 8
static const u16 fit_size[FITS] = { 16, 32, 48, 64, 96, 128, 256, 1024 };
struct heap {                       /* at the start of a page of its own */
    u32 magic, flags;
    struct blk *first;
    /* where HeapAlloc's first-fit search starts: no block before ff[i] in
     * the list is free and has fit_size[i] bytes or more (NULL: not known).
     * Blocks that live as long as the system (windows, DCs, bitmaps in the
     * shared heap) are not walked again on every allocation. */
    struct blk *ff[FITS];
    u32 handle;                     /* of this page */
    u32 narenas;
    struct arena *arenas[];
};
#define HEAP_ARENAS ((0x1000 - sizeof(struct heap)) / sizeof(struct arena *))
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

static u32 chunk_of(const struct arena *a, const struct blk *b)
{
    return ((u32)b - (u32)a) >> a->shift;
}
static u32 in_16s(u32 n) { return n >> 4 < 0xFFFF ? n >> 4 : 0xFFFF; }

/* a free block starts at b, or has grown there */
static void chunk_free(struct arena *a, struct blk *b)
{
    u32 c = chunk_of(a, b), n = in_16s(b->size);
    if (!a->first[c] || a->first[c] > b)
        a->first[c] = b;
    if (a->most[c] < n)
        a->most[c] = (u16)n;
}

/* the block at b became part of the one before it; next follows it in the list */
static void chunk_gone(struct arena *a, const struct blk *b, struct blk *next)
{
    u32 c = chunk_of(a, b);
    if (a->first[c] != b)
        return;
    if (next && (u32)next - (u32)a < a->size && chunk_of(a, next) == c) {
        a->first[c] = next;
    } else {
        a->first[c] = NULL;
        a->most[c] = 0;
    }
}

static struct blk *arena_new(struct heap *hp, u32 need)
{
    u32 required = sizeof(struct arena) + CHUNKS * 6 + 16 + sizeof(struct blk) * 2 + need;
    u32 len = required > ARENA ? (required + 0xFFFF) & ~0xFFFFu : ARENA;
    u32 shift = CHUNK_SHIFT;
    while ((len - 1) >> shift >= CHUNKS)
        shift++;
    u32 chunks = ((len - 1) >> shift) + 1;
    u32 head = (sizeof(struct arena) + chunks * 6 + 15) & ~15u;
    if (hp->narenas >= HEAP_ARENAS)
        return NULL;
    u32 h, a = heap_mem(hp->flags, len, &h, 1);
    if (!a)
        return NULL;
    /* committed at once: what the request that made the arena needs, so
     * that an arena no memory can back does not stay behind */
    u32 have = (required + 0xFFF) & ~0xFFFu;
    if (have < ARENA_FIRST)
        have = ARENA_FIRST;
    if (have > len || !k32_have_vendor())
        have = len;
    if (!k32_commit(a, have, 1)) {
        dpmi_free(h);
        return NULL;
    }
    struct arena *ar = (struct arena *)a;
    memset(ar, 0, head);
    ar->handle = h;
    ar->size = len;
    ar->have = have;
    ar->owner = hp;
    ar->head = head;
    ar->chunks = chunks;
    ar->shift = shift;
    ar->first = (struct blk **)(ar + 1);
    ar->most = (u16 *)(ar->first + chunks);
    hp->arenas[hp->narenas++] = ar;
    struct blk *b = (struct blk *)(a + head);
    b->size = len - head - sizeof *b;
    b->used = BLK_FREE | (have - head - sizeof *b);
    b->prev = NULL;
    b->next = hp->first;          /* arenas are not merged with each other */
    if (hp->first)
        hp->first->prev = b;
    hp->first = b;
    chunk_free(ar, b);
    for (int i = 0; i < FITS; i++)
        hp->ff[i] = b;            /* a free block at the head, larger than any fit_size */
    return b;
}

/* Look up the header by address before reading it. The list is newest
 * arena first. A typical heap needs just one range check. */
static struct arena *arena_of(const struct heap *hp, const struct blk *b)
{
    if (((u32)b & 15) || hp->narenas > HEAP_ARENAS)
        return NULL;
    for (u32 i = hp->narenas; i; i--) {
        struct arena *a = hp->arenas[i - 1];
        u32 off = (u32)b - (u32)a;
        if (off >= a->head && off < a->have && a->have - off >= sizeof *b)
            return a->owner == hp ? a : NULL;
    }
    return NULL;
}

static struct heap *heap_of(HANDLE h)
{
    struct heap *hp = (struct heap *)h;
    if (!hp || hp->magic != HEAP_MAGIC)
        return fail_null(ERROR_INVALID_HANDLE);
    return hp;
}

EXPORT HANDLE WINAPI HeapCreate(DWORD flags, SIZE_T init, SIZE_T max)
{
    (void)init; (void)max;
    /* a private heap starts on a 64 KiB boundary, as in Windows */
    u32 h, a = (flags & HEAP_SHARED_) ? heap_mem(flags, 0x1000, &h, 0) : va_aligned(0, 0x1000, MEM_COMMIT, &h);
    if (!a)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    struct heap *hp = (struct heap *)a;
    hp->magic = HEAP_MAGIC;
    hp->flags = flags;
    hp->first = NULL;
    memset(hp->ff, 0, sizeof hp->ff);
    hp->handle = h;
    hp->narenas = 0;
    return (HANDLE)hp;
}

EXPORT BOOL WINAPI HeapDestroy(HANDLE h)
{
    struct heap *hp = heap_of(h);
    if (!hp)
        return FALSE;
    if (hp == (struct heap *)proc_heap || (hp->flags & HEAP_SHARED_))
        return fail(ERROR_INVALID_HANDLE);   /* the process's own heap and the system's stay */
    hp->magic = 0;
    for (u32 i = 0; i < hp->narenas; i++)
        dpmi_free(hp->arenas[i]->handle);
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

static struct blk *blk_of(LPCVOID p) { return p ? (struct blk *)p - 1 : NULL; }

#ifdef K32_HEAPCHECK
/* debugging (docs/TESTING.md, "Heap damage"): every block has at least
 * 16 bytes of slack after what was asked, filled with FDh but for the
 * last 4 (the caller); a freed block's body is FEh after the freeing and
 * the allocating caller; heap calls check the links and guards (and every
 * 32nd the freed bodies), and the first damage found is logged */
static int hc_told;
static void hc_fill(struct blk *b, u32 caller)
{
    u8 *p = (u8 *)(b + 1);
    for (u32 i = b->used; i + 4 < b->size; i++)
        p[i] = 0xFD;
    *(u32 *)(p + b->size - 4) = caller;
}
static void hc_bad(struct heap *hp, struct blk *b, const char *what, u32 caller)
{
    if (hc_told++)
        return;
    u32 made = !((u32)b & 15) && b->size >= 16 && b->size < 0x10000000 ? *(u32 *)((u8 *)(b + 1) + b->size - 4) : 0;
    klog("heapcheck: heap %x block %x (size %x used %x next %x prev %x, made at %x): %s; found at call from %x\n",
         (u32)hp, (u32)b, b->size, b->used, (u32)b->next, (u32)b->prev, made, what, caller);
    const u32 *w = (const u32 *)b - 8;
    klog("heapcheck: before: %x %x %x %x %x %x %x %x\n", w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}
/* a free block's body: the freeing caller, the allocating one, then FEh
 * (or 0: memory committed since) up to what is committed */
static int hc_free_ok(const struct blk *b)
{
    const u8 *p = (const u8 *)(b + 1);
    u32 have = blk_have(b);
    for (u32 i = 8; i < have; i++)
        if (p[i] != 0xFE && p[i] != 0)
            return (int)i;
    return 0;
}
static u32 hc_calls;
static void hc_check(struct heap *hp, u32 caller)
{
    if (hc_told)
        return;
    int frees = !(++hc_calls & 31);
    u32 steps = 0;
    for (struct blk *b = hp->first, *pv = NULL; b; pv = b, b = b->next) {
        if (++steps > 1000000) { hc_bad(hp, b, "list loops", caller); return; }
        if (((u32)b & 15) || b->prev != pv || ((u32)b->next & 15)) { hc_bad(hp, b, "links", caller); return; }
        if (b->next && (u32)b->next < (u32)b && b->next->prev != b) { hc_bad(hp, b, "next's prev", caller); return; }
        if (blk_free(b)) {
            int at = frees && blk_have(b) > 8 ? hc_free_ok(b) : 0;
            if (at) {
                klog("heapcheck: freed block %x written at +%x after it was freed (by %x; made at %x)\n",
                     (u32)b, at, *(u32 *)(b + 1), *((u32 *)(b + 1) + 1));
                hc_bad(hp, b, "use after free", caller);
                return;
            }
            continue;
        }
        if (b->used > b->size || b->size - b->used < 16) { hc_bad(hp, b, "used/size", caller); return; }
        const u8 *p = (const u8 *)(b + 1);
        for (u32 i = b->used; i + 4 < b->size; i++)
            if (p[i] != 0xFD) {
                hc_bad(hp, b, "written past its end", caller);
                return;
            }
    }
}
#endif

/* Keep a clear DWORD after the payload. Some Win9x programs read a
 * count just beyond a DWORD-aligned buffer. Exposing the next block's
 * size there can turn it into a very large count. This pad is private
 * to the allocator and must not increase the reported size. */
#define HEAP_PAD sizeof(u32)
static void heap_used(struct blk *b, u32 n)
{
    b->used = n ? n : 1;
    ((u32 *)(b + 1))[(b->used + 3) / 4] = 0;
}

/* the last of the sizes that n bytes reach (n is 16 or more) */
static int fit_of(u32 n)
{
    int i = FITS - 1;
    while (n < fit_size[i])
        i--;
    return i;
}

/* where the search for a block of fit_size[i] or more starts. No block of
 * a smaller size before a place: none of a larger one either. If the place
 * is stale, from the first block. */
static struct blk *fit_start(struct heap *hp, int i)
{
    while (i && !hp->ff[i])
        i--;
    struct blk *b = hp->ff[i];
    return b && (b->prev ? b->prev->next == b : hp->first == b) ? b : hp->first;
}

/* is b, a block of arena a, before f in the list? The newest arena comes
 * first, the blocks of one arena are in address order. */
static int blk_before(const struct heap *hp, const struct arena *a, const struct blk *b, const struct blk *f)
{
    if ((u32)f - (u32)a < a->size)
        return b < f;
    for (u32 i = hp->narenas; i; i--) {
        const struct arena *x = hp->arenas[i - 1];
        if (x == a)
            return 1;
        if ((u32)f - (u32)x < x->size)
            return 0;
    }
    return 1;                           /* a place in no arena is stale */
}

/* HeapAlloc's way through the chunks */
struct walk {
    struct arena *a;                    /* NULL: b is in none (a damaged heap) */
    u32 c, from, len;                   /* the chunk and its addresses */
    u32 most;                           /* of the free blocks in it so far, in 16 bytes */
};

/* the walk leaves its chunk at the end: what is free there is known now */
static void walk_leave(struct walk *w)
{
    if (w->a)
        w->a->most[w->c] = (u16)w->most;
}

/* The walk comes to b in another chunk. The block to go on with: b, or the
 * first one of the next chunk that may have `need` bytes free. *hint gets
 * the first place that may have `least` (see ff), if it is passed. */
static struct blk *walk_enter(struct heap *hp, struct walk *w, struct blk *b, u32 need, u32 least, struct blk **hint)
{
    int began = !w->len;                /* b follows the block the search began with */
    u32 most = w->most;                 /* and that one has this free */
    walk_leave(w);
    w->most = 0;
    w->from = (u32)b;
    w->len = 0;
    struct arena *a = w->a = arena_of(hp, b);
    if (!a)
        return b;
    u32 c = chunk_of(a, b);
    need = in_16s(need);
    least = in_16s(least);
    while (a->most[c] < need) {
        if (*hint == NULL && a->most[c] >= least)
            *hint = b;
        do {
            if (++c < a->chunks)
                continue;
            u32 i = hp->narenas;        /* the next arena in the list is the one made before */
            while (i && hp->arenas[i - 1] != a)
                i--;
            if (i < 2) {
                w->a = NULL;
                return NULL;
            }
            a = hp->arenas[i - 2];
            c = 0;
        } while (!a->first[c]);
        b = a->first[c];
    }
    w->a = a;
    w->c = c;
    w->from = (u32)a + (c << a->shift);
    w->len = 1u << a->shift;
    /* what is before the search's start is in use or smaller than `least` */
    if (began && b != a->first[c])
        w->most = most > least ? most : least;
    return b;
}

/* What can take longer than a thread's turn, 1 MiB and more, for the
 * program's own calls (open): in the code the timer may interrupt (k32.h) */
OPEN_CODE void mem_fill_open(void *d, u32 v, u32 n)
{
    u32 a, c;
    __asm__ volatile("rep stosl\n\tmovl %4, %%ecx\n\trep stosb"
                     : "=&D"(a), "=&c"(c) : "0"(d), "1"(n >> 2), "r"(n & 3), "a"(v * 0x01010101u) : "memory");
}

/* A block that moves up over itself is moved in parts as long as the way it
 * goes, the last one first: forwards each, as the direction flag must not be
 * set where a fault may call the program's handler. */
#define MOVE_PART 64                /* our choice: below it, dword by dword */
OPEN_CODE void mem_move_open(void *d, const void *s, u32 n)
{
    typedef u32 __attribute__((may_alias, aligned(1))) dw;
    u8 *dp = d;
    const u8 *sp = s;
    u32 way = (u32)(dp - sp), a, b, c;
    if (way < n && way) {
        if (way >= MOVE_PART) {
            for (way &= ~3u; n > way; ) {
                n -= way;
                __asm__ volatile("rep movsl" : "=D"(a), "=S"(b), "=c"(c)
                                 : "0"(dp + n), "1"(sp + n), "2"(way >> 2) : "memory");
            }
        } else {
            for (; n >= 4; n -= 4)
                *(dw *)(dp + n - 4) = *(const dw *)(sp + n - 4);
            while (n--)
                dp[n] = sp[n];
            return;
        }
    }
    __asm__ volatile("rep movsl\n\tmovl %5, %%ecx\n\trep movsb"
                     : "=&D"(a), "=&S"(b), "=&c"(c) : "0"(dp), "1"(sp), "r"(n & 3), "2"(n >> 2) : "memory");
}
#define FILL(open, d, v, n) ((open) ? mem_fill_open(d, v, n) : (void)memset(d, v, n))
#define MOVE(open, d, s, n) ((open) ? mem_move_open(d, s, n) : (void)memmove(d, s, n))

/* A block of n bytes. HEAP_ZERO_MEMORY clears it from byte `keep` on, as
 * the last step: the block is the caller's by then and the heap whole. */
static void *heap_get(struct heap *hp, DWORD flags, SIZE_T n, u32 keep, int open);

EXPORT LPVOID WINAPI HeapAlloc(HANDLE h, DWORD flags, SIZE_T n)
{
    MAKE_ROOM(n);
    struct heap *hp = heap_of(h);
    return hp ? heap_get(hp, flags, n, 0, K32_WAITS() != 0) : NULL;
}

#ifdef K32_HEAPCHECK
static void *heap_alloc(struct heap *hp, DWORD flags, SIZE_T n, u32 keep, int open);
static __attribute__((noinline)) void *heap_get(struct heap *hp, DWORD flags, SIZE_T n, u32 keep, int open)
{
    if (n >= BLK_FREE - 20)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    hc_check(hp, (u32)__builtin_return_address(0));
    u8 *r = heap_alloc(hp, flags, n + 20, keep, open);
    if (r) {
        struct blk *b = blk_of(r);
        b->used = n ? n : 1;
        hc_fill(b, (u32)__builtin_return_address(0));
    }
    return r;
}
static void *heap_alloc(struct heap *hp, DWORD flags, SIZE_T n, u32 keep, int open)
#else
static void *heap_get(struct heap *hp, DWORD flags, SIZE_T n, u32 keep, int open)
#endif
{
    if (n > BLK_FREE - 16 - HEAP_PAD)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    u32 need = (n + HEAP_PAD + 15) & ~15u;
    u32 steps = 0;
    int fit = fit_of(need);
    const struct blk *made = NULL;      /* the block of an arena made for this call */
    for (int pass = 0; pass < 2; pass++) {
        struct blk *hint = NULL;        /* every block before it is in use or smaller than fit_size[fit] */
        struct walk w = { 0 };
        struct blk *start = fit_start(hp, fit);     /* often the one: no need of the chunks */
        for (struct blk *b = start; b; b = b->next) {
            if (b != start && (u32)b - w.from >= w.len) {
                b = walk_enter(hp, &w, b, need, fit_size[fit], &hint);
                if (hint)
                    hp->ff[fit] = hint;
                if (!b)
                    break;
            }
            /* a block list that loops (a program wrote over a header):
             * say so and fail, rather than spin in here for ever */
            if (++steps == 2000000) {
                klog("HeapAlloc: heap %x (%s) is damaged: its block list loops at %x\n", (u32)hp,
                    hp == (struct heap *)proc_heap ? "process" : (hp->flags & HEAP_SHARED_) ? "shared" : "own",
                    (u32)b);
                break;
            }
            if (!blk_free(b))
                continue;
            if (w.most < in_16s(b->size))
                w.most = in_16s(b->size);
            if (b->size < fit_size[fit])
                continue;
            if (!hint)
                hp->ff[fit] = hint = b;
            if (b->size < need)
                continue;
            int split = b->size >= need + sizeof *b + 32;
            /* what must be committed: the body, or the part handed out
             * and the header of the rest */
            u32 have = blk_have(b), want = split ? need + sizeof *b : b->size;
            /* pages never handed out read as zero: clearing them would only
             * take memory for them before the program needs it */
            u32 clear = b == made ? 0 : have;
            if (want > have) {
                struct arena *a = arena_of(hp, b);
                if (!a || (u32)(b + 1) + have != (u32)a + a->have ||
                    b->size != a->size - a->have + have)
                    continue;
                u32 to = (want + ARENA_STEP - 1) & ~(ARENA_STEP - 1);
                if (to > b->size)
                    to = b->size;
                if (!k32_commit((u32)(b + 1) + have, to - have, 1)) {
                    to = want;          /* no room to grow ahead: just this block */
                    if (!k32_commit((u32)(b + 1) + have, to - have, 1))
                        continue;       /* no memory: another block may have some */
                }
                a->have += to - have;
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
                /* on b's page it is in b's chunk, which knows b as free */
                struct arena *a = ((u32)b ^ (u32)r) >> 12 ? arena_of(hp, r) : NULL;
                if (a)
                    chunk_free(a, r);
                /* searches that began at b begin at the rest: b is in use now */
                for (int i = 0; i < FITS; i++)
                    if (hp->ff[i] == b)
                        hp->ff[i] = r;
            }
            heap_used(b, n);
            if (clear > b->size)
                clear = b->size;
            if (flags & HEAP_ZERO_MEMORY && clear > keep)
                FILL(open, (u8 *)(b + 1) + keep, 0, clear - keep);
            return b + 1;
        }
        walk_leave(&w);
        if (pass || steps >= 2000000 || !(made = arena_new(hp, need)))
            break;
    }
    {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        dbg("HeapAlloc(%x) failed: %u KiB free\n", n, ms.dwAvailPhys >> 10);
    }
    return fail_null(ERROR_NOT_ENOUGH_MEMORY);
}


/* a block we handed out: blocks are 16-byte aligned and linked to aligned
 * neighbours. Programs pass other pointers (Windows fails the call, it
 * does not fault), and a freed block is not freed twice. Its arena, or NULL. */
static struct arena *heap_block(const struct heap *hp, const struct blk *b)
{
    struct arena *a = arena_of(hp, b);
    if (!a || !b->used || b->used > b->size || blk_free(b) || (b->size & 15))
        return NULL;
    u32 off = (u32)b - (u32)a;
    if (b->size > a->have - off - sizeof *b)
        return NULL;
    /* Inside the arena neighbours are contiguous. Only at the two
     * boundaries can a link point into a different reservation. */
    u32 end = off + sizeof *b + b->size;
    if (end < a->size) {
        if (a->have - end < sizeof *b || (u32)b->next != (u32)a + end)
            return NULL;
    } else if (b->next && !arena_of(hp, b->next))
        return NULL;
    if (off > a->head) {
        u32 poff = (u32)b->prev - (u32)a;
        if ((poff & 15) || poff < a->head || poff > off - sizeof *b ||
            b->prev->size != off - poff - sizeof *b)
            return NULL;
    } else if (b == hp->first ? b->prev != NULL : !arena_of(hp, b->prev))
        return NULL;
    return (!b->next || b->next->prev == b) && (!b->prev || b->prev->next == b) ? a : NULL;
}

EXPORT BOOL WINAPI HeapFree(HANDLE h, DWORD flags, LPVOID p)
{
    (void)flags;
    if (!p)
        return TRUE;
    if (!heap_of(h))
        return FALSE;
    struct blk *b = blk_of(p);
    struct arena *a = heap_block(h, b);
    if (!a)
        return fail(ERROR_INVALID_PARAMETER);
#ifdef K32_HEAPCHECK
    hc_check(heap_of(h), (u32)__builtin_return_address(0));
    {
        u8 *bp = (u8 *)(b + 1);
        u32 made = *(u32 *)(bp + b->size - 4);
        memset(bp, 0xFE, b->size);
        ((u32 *)bp)[0] = (u32)__builtin_return_address(0);
        ((u32 *)bp)[1] = made;
    }
#endif
    b->used = BLK_FREE | b->size;       /* its body stays committed */
    struct heap *hp = (struct heap *)h;
    struct blk *was = b, *gone = NULL;
    /* merge with free neighbours that are adjacent in memory */
    if (b->next && blk_free(b->next) && (u8 *)(b + 1) + b->size == (u8 *)b->next) {
        struct blk *n = b->next;
        gone = n;
        b->used += sizeof *n + blk_have(n);
        b->size += n->size + sizeof *n;
        b->next = n->next;
        if (n->next)
            n->next->prev = b;
        chunk_gone(a, n, n->next);
#ifdef K32_HEAPCHECK
        {
            u32 nh = blk_have(n);
            memset(n, 0xFE, sizeof *n + (nh >= 8 ? 8 : 0));    /* its header and notes */
        }
#endif
    }
    if (b->prev && blk_free(b->prev) && (u8 *)(b->prev + 1) + b->prev->size == (u8 *)b) {
        struct blk *pv = b->prev;
        if (blk_have(pv) == pv->size)
            pv->used += sizeof *b + blk_have(b);
        pv->size += b->size + sizeof *b;
        pv->next = b->next;
        if (b->next)
            b->next->prev = pv;
        chunk_gone(a, b, b->next);
#ifdef K32_HEAPCHECK
        memset((u8 *)b, 0xFE, sizeof *b + 8);
#endif
        b = pv;
    }
    chunk_free(a, b);
    /* the searches' starts stay in the list and before every free block
     * they are for */
    for (int i = 0; i < FITS; i++) {
        struct blk *f = hp->ff[i];
        if (f && (f == was || f == gone || (b->size >= fit_size[i] && blk_before(hp, a, b, f))))
            hp->ff[i] = b;
    }
    return TRUE;
}

EXPORT SIZE_T WINAPI HeapSize(HANDLE h, DWORD flags, LPCVOID p)
{
    (void)flags;
    struct blk *b = blk_of(p);
    return b && heap_of(h) && heap_block(h, b) ? b->used : (SIZE_T)-1;
}

static void *heap_resize(HANDLE h, DWORD flags, void *p, SIZE_T n, int open)
{
    struct blk *b = blk_of(p);
    if (!b || !heap_of(h) || !heap_block(h, b))
        return fail_null(ERROR_INVALID_PARAMETER);
    u32 old = b->used;
#ifdef K32_HEAPCHECK
    hc_check(heap_of(h), (u32)__builtin_return_address(0));
    if (n < BLK_FREE - 20 && n + 20 <= b->size) {
        if ((flags & HEAP_ZERO_MEMORY) && n > old)
            FILL(open, (u8 *)p + old, 0, n - old);
        b->used = n ? n : 1;
        hc_fill(b, (u32)__builtin_return_address(0));
        return p;
    }
    if (0) {
#else
    if (n <= b->size - HEAP_PAD) {
#endif
        if ((flags & HEAP_ZERO_MEMORY) && n > old)
            FILL(open, (u8 *)p + old, 0, n - old);
        heap_used(b, n);
        return p;
    }
    if (flags & HEAP_REALLOC_IN_PLACE_ONLY)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    void *q = heap_get((struct heap *)h, flags, n, old, open);
    if (!q)
        return NULL;
    MOVE(open, q, p, old);
    HeapFree(h, 0, p);
    return q;
}
EXPORT LPVOID WINAPI HeapReAlloc(HANDLE h, DWORD flags, LPVOID p, SIZE_T n) { MAKE_ROOM(n); return heap_resize(h, flags, p, n, K32_WAITS() != 0); }

/* Derive every block address from the arena bounds and sizes. Check
 * both links against that order without following a damaged link.
 * A non-null pointer has to name the start of a live allocation. */
EXPORT BOOL WINAPI HeapValidate(HANDLE h, DWORD f, LPCVOID p)
{
    (void)f;
    struct heap *hp = heap_of(h);
    if (!hp || hp->narenas > HEAP_ARENAS)
        return FALSE;
    const struct blk *prev = NULL;
    int found = !p;
    u32 hints = 0;                      /* the searches' starts that were passed */
    for (int i = 0; i < FITS; i++)
        hints |= (u32)!hp->ff[i] << i;
    for (u32 i = hp->narenas; i; i--) {
        const struct arena *a = hp->arenas[i - 1];
        if (!a || a->owner != hp || a->have < ARENA_FIRST || a->have > a->size ||
            a->size < ARENA || (a->size & 0xFFFF) || (u32)a + a->size < (u32)a ||
            a->shift > 31 || a->chunks != ((a->size - 1) >> a->shift) + 1 ||
            a->head != ((sizeof *a + a->chunks * 6 + 15) & ~15u) ||
            a->first != (struct blk **)(a + 1) || a->most != (u16 *)(a->first + a->chunks))
            return FALSE;
        u32 off = a->head, c = 0;     /* the first chunk no block was seen in yet */
        while (off < a->size) {
            if (off > a->have - sizeof(struct blk))
                return FALSE;
            const struct blk *b = (const struct blk *)((u32)a + off);
            if ((prev ? prev->next : hp->first) != b || b->prev != prev)
                return FALSE;
            u32 at = chunk_of(a, b);
            while (c < at)
                if (a->first[c++])
                    return FALSE;
            if (c == at && a->first[c++] != b)
                return FALSE;
            off += sizeof *b;
            if (!b->size || (b->size & 15) || b->size > a->size - off)
                return FALSE;
            for (int i = 0; i < FITS; i++)
                hints |= (u32)(b == hp->ff[i]) << i;
            if (blk_free(b)) {
                u32 have = a->have - off;
                u32 fits = (2u << fit_of(b->size)) - 1;
                if (a->most[at] < in_16s(b->size) ||
                    (hints & fits) != fits || blk_have(b) != (have < b->size ? have : b->size))
                    return FALSE;
            } else {
                if (!b->used || b->used > b->size || b->size > a->have - off)
                    return FALSE;
                if (p == b + 1)
                    found = 1;
            }
            prev = b;
            off += b->size;
        }
        while (c < a->chunks)
            if (a->first[c++])
                return FALSE;
    }
    return found && hints == (1u << FITS) - 1 && !(prev ? prev->next : hp->first);
}
EXPORT SIZE_T WINAPI HeapCompact(HANDLE h, DWORD f) { (void)h; (void)f; return 0x100000; }

/* the process heap for the Global and Local calls, whose ZEROINIT and MODIFY are the same bits */
static struct heap *own_heap(void) { return (struct heap *)GetProcessHeap(); }
#define ZEROINIT(f) ((f) & GMEM_ZEROINIT ? HEAP_ZERO_MEMORY : 0)
EXPORT HGLOBAL WINAPI GlobalAlloc(UINT f, SIZE_T n) { MAKE_ROOM(n); return heap_get(own_heap(), ZEROINIT(f), n, 0, K32_WAITS() != 0); }
EXPORT HGLOBAL WINAPI GlobalFree(HGLOBAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI GlobalLock(HGLOBAL p) { return p; }
EXPORT BOOL WINAPI GlobalUnlock(HGLOBAL p) { (void)p; return TRUE; }
/* of what is no block it is 0 */
static SIZE_T block_size(void *p) { SIZE_T n = HeapSize(GetProcessHeap(), 0, p); return n == (SIZE_T)-1 ? 0 : n; }
EXPORT SIZE_T WINAPI GlobalSize(HGLOBAL p) { return block_size(p); }
/* GMEM_MODIFY / LMEM_MODIFY change the flags only: the block stays */
EXPORT HGLOBAL WINAPI GlobalReAlloc(HGLOBAL p, SIZE_T n, UINT f) { if (f & GMEM_MODIFY) return p; MAKE_ROOM(n); return heap_resize(own_heap(), ZEROINIT(f), p, n, K32_WAITS() != 0); }
EXPORT HLOCAL WINAPI LocalAlloc(UINT f, SIZE_T n) { MAKE_ROOM(n); return heap_get(own_heap(), ZEROINIT(f), n, 0, K32_WAITS() != 0); }
EXPORT HLOCAL WINAPI LocalFree(HLOCAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI LocalLock(HLOCAL p) { return p; }
EXPORT BOOL WINAPI LocalUnlock(HLOCAL p) { (void)p; return TRUE; }
EXPORT SIZE_T WINAPI LocalSize(HLOCAL p) { return block_size(p); }
EXPORT HLOCAL WINAPI LocalReAlloc(HLOCAL p, SIZE_T n, UINT f) { if (f & LMEM_MODIFY) return p; MAKE_ROOM(n); return heap_resize(own_heap(), ZEROINIT(f), p, n, K32_WAITS() != 0); }

#define STATUS_PARTS 1000           /* programs that change the FAT all the time start the count again */

/* below 2 GiB (our choice): programs of the time compare them as signed */
static u32 page_bytes(u32 pages) { return pages < 0x80000 ? pages << 12 : 0x7FFFF000; }

/* noinline: K32_WAITS looks at the caller */
EXPORT __attribute__((noinline)) VOID WINAPI GlobalMemoryStatus(LPMEMORYSTATUS ms)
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
    /* The page file as Windows 98 counts it: the memory and the file at the
     * size it may grow to, less what is committed. The drive's free room
     * that takes is counted once, in parts, for a program's own call; until
     * then the file counts as it is. */
    u32 limit = 0, commit = freeb >> 12, room = commit, more = 0, since = k32_ms();
    if (k32_have_vendor()) {
        for (u32 n = 0; n < STATUS_PARTS; n++) {
            more = K32_WAITS() != 0;
            if (k32_vcall(W98RW_MEM_STATUS, &limit, &commit, &room, &more, NULL)) {
                limit = 0;
                commit = room = freeb >> 12;
                break;
            }
            if (!more)
                break;
            if (k32_ms() - since >= ROOM_TURN_MS) {
                k32_pass();
                since = k32_ms();
            }
        }
    }
    limit += total >> 12;
    ms->dwTotalPageFile = page_bytes(limit);
    ms->dwAvailPageFile = page_bytes(commit < limit ? commit : limit);
    ms->dwTotalVirtual = 0x7FC00000;
    ms->dwAvailVirtual = page_bytes(room);
}

EXPORT HGLOBAL WINAPI GlobalHandle(LPCVOID p) { return (HGLOBAL)p; }

/* Windows 98's KERNEL32 has the Rtl memory functions too (forwarded to
 * NTDLL on NT) */
/* (exported under their names by kernel32.def) */
void WINAPI K32RtlZeroMemory(void *d, SIZE_T n) { FILL(K32_WAITS(), d, 0, n); }
void WINAPI K32RtlFillMemory(void *d, SIZE_T n, BYTE v) { FILL(K32_WAITS(), d, v, n); }
void WINAPI K32RtlMoveMemory(void *d, const void *s, SIZE_T n) { MOVE(K32_WAITS(), d, s, n); }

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
    if (h && HeapSize(GetProcessHeap(), 0, h) != (SIZE_T)-1)
        return 0;
    SETERR(ERROR_INVALID_HANDLE);
    return LMEM_INVALID_HANDLE;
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
