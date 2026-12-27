/* SPDX-License-Identifier: GPL-2.0-or-later
 * Physical frame allocator and the kernel page tables.
 *
 * Linear layout (as in Windows 9x):
 *   0x00000000-0x0010FFFF  VM 1 (DOS): 1 MiB identity + 64 KiB HMA alias
 *                          wrapping to 0 until xms.c gives it an HMA
 *   0xC0000000-...         all physical memory; kernel image at 0xC0100000
 */
#include "kernel.h"
#include "usb.h"
#include "bootinfo.h"

#define MAX_FRAMES (512u * 1024 * 1024 / 4096)
static u32 bitmap[MAX_FRAMES / 32] __attribute__((aligned(4096)));
static u32 nframes, nfree, nhole;
/* Frames promised to committed demand-zero pages that have not been
 * touched yet. Nobody else may take them: every allocation below leaves
 * nreserved frames free, so the first touch of a committed page always
 * finds one (nfree >= nreserved at all times). */
static u32 nreserved;
static u32 *pd;
static u32 lin2phys(uptr lin, int pin);

u32 boot_pd[1024] __attribute__((aligned(4096), section(".bss.init.page")));
u32 boot_pt0[1024] __attribute__((aligned(4096), section(".bss.init.page")));
extern char _init_end[], _text_end[], _bss_start[], _usb_end[], _init_bss_end[], _usb_bss_end[], _kernel_end[], _lazy_start[], _lazy_end[];

static void mark(u32 f, int used)
{
    if (used)
        bitmap[f / 32] |= 1u << (f % 32);
    else
        bitmap[f / 32] &= ~(1u << (f % 32));
}

static int is_used(u32 f) { return (bitmap[f / 32] >> (f % 32)) & 1; }

/* The last frames below 16 MiB, for DOS windows (conv_alloc in vm.c), DMA
 * buffers and drivers: single frames come from there last. */
#define DMA_KEEP 3584u
#define DMA_TOP  4096u

/* no free frame outside of these is below it */
static u32 lowest;

static u32 free_in(u32 f, u32 end)
{
    while (f < end) {
        if (!(f % 32) && bitmap[f / 32] == ~0u)
            f += 32;
        else if (is_used(f))
            f++;
        else
            return f;
    }
    return ~0u;
}

/* The lowest free frame (frame_take: zeroed); the caller has checked that one may be
 * taken. A page that stays for long then lies among others, not in the
 * middle of the free memory that contiguous blocks come from. */
static u32 frame_take_raw(void)
{
    u32 f = ~0u;
    if (nframes <= DMA_TOP + 2048) {
        f = free_in(lowest, nframes);
        if (f != ~0u)
            lowest = f + 1;
    } else {
        if (lowest < DMA_KEEP)
            f = free_in(lowest, DMA_KEEP);
        if (f == ~0u)
            f = free_in(lowest > DMA_TOP ? lowest : DMA_TOP, nframes);
        if (f != ~0u)
            lowest = f + 1;
        else {
            lowest = nframes;
            f = free_in(DMA_KEEP, DMA_TOP);
        }
    }
    if (f != ~0u) {
        mark(f, 1);
        nfree--;
        return f * 4096;
    }
    panic("mm: frame accounting is broken (%u free, %u promised)", nfree, nreserved);
}

static u32 frame_take(void)
{
    u32 phys = frame_take_raw();
    memset(P2V(phys), 0, 4096);
    return phys;
}

/* A zeroed frame, or 0 when all free frames are promised: the caller
 * fails its own request. */
/* With a swap file (swap.c), promises may go past the free frames as far
 * as the file has free slots (swap_backing): a promised page that is
 * touched with no frame free gets one by paging another out. The kernel
 * then takes frames only while KFLOOR are left, for the faults that page
 * out (mm_fault). */
#define KFLOOR 16u
#define SWAP_LOW 48u                /* a fault with this few frames free pages out first */
static int can_take(u32 n)
{
    return nfree >= nreserved + n || (nfree >= KFLOOR + n && nfree + swap_backing() >= nreserved + n);
}

/* the disk cache gives back what it borrowed (bcache.c) before anybody
 * goes without */
static int may_take(u32 n)
{
    return can_take(n) || (bc_borrowed() && bc_reclaim(nreserved + n - nfree) && can_take(n));
}

u32 frame_alloc(void)
{
    return may_take(1) ? frame_take() : 0;
}

/* Free frames that are promised to nobody, for the disk cache to borrow */
u32 mm_spare_frames(void) { return nfree > nreserved ? nfree - nreserved : 0; }

/* A frame for the cache, not zeroed: the lowest free one, so that borrowing
 * neither moves the others' next frame nor breaks up the high memory that
 * contiguous blocks come from. */
u32 frame_alloc_raw(void)
{
    static u32 at;
    if (!mm_spare_frames())
        return 0;
    if (!bc_borrowed())
        at = 0;
    for (u32 n = 0; n < nframes; n++, at++) {
        if (at >= nframes)
            at = 0;
        if (!(at % 32) && bitmap[at / 32] == ~0u && nframes - n > 32) {
            at += 31;
            n += 31;
        } else if (!is_used(at)) {
            mark(at, 1);
            nfree--;
            return at * 4096;
        }
    }
    return 0;
}

/* The same for boot code that cannot go on without it. */
INIT u32 frame_must(void)
{
    u32 f = frame_alloc();
    if (!f)
        panic("not enough memory to start");
    return f;
}

/* frame f holds a clean copy of a page of segment frame_seg[f] of a file
 * (fmap.c), 0 if it holds anything else; made with the first segment */
static u16 *frame_seg;

/* frame f is nobody's again */
static void frame_back(u32 f)
{
    mark(f, 0);
    nfree++;
    if (f < lowest)
        lowest = f;
}

void frame_free(u32 phys)
{
    u32 f = phys / 4096;
    if (f >= nframes || !is_used(f))
        panic("bad frame_free %p", phys);
    if (frame_seg && frame_seg[f]) {
        fmap_unref(frame_seg[f]);   /* the page goes: its segment has one page less */
        frame_seg[f] = 0;
    }
    frame_back(f);
}

/* Frames that can still be promised: free, and not reserved for a
 * demand-zero page, with those the disk cache gives back when asked.
 * mm_phys_free_frames: frames that hold nothing now. */
u32 mm_free_frames(void) { return mm_spare_frames() + bc_borrowed(); }

/* What may still be promised to committed pages: the free frames and the
 * swap file's free slots, less the promises */
u32 mm_commit_frames(void)
{
    u32 s = nfree + swap_backing();
    return s > nreserved ? s - nreserved : 0;
}

/* more is promised than memory holds: some of it rests on the swap file */
int mm_overcommitted(void) { return nreserved > nfree; }
u32 mm_phys_free_frames(void) { return nfree; }

/* the n free frames from f on, now used: their address */
static u32 run_take(u32 f, u32 n)
{
    for (u32 i = 0; i < n; i++)
        mark(f + i, 1);
    nfree -= n;
    return f * 4096;
}

/* No run of n frames: the cache's borrowed ones may lie in the way. 1: they
 * are back, worth another look. */
static int run_retry(u32 n) { return n && bc_borrowed() && bc_reclaim(~0u); }

/* Contiguous runs, taken from the top of memory down so the low frames
 * stay for page tables and the kernel. */
static u32 take_contig(u32 n)
{
    u32 run = 0;
    if (!n || !may_take(n))
        return 0;
    for (u32 f = nframes; f-- > 0;) {
        run = is_used(f) ? 0 : run + 1;
        if (run == n)
            return run_take(f, n);
    }
    return 0;
}

u32 frame_alloc_contig(u32 n)
{
    u32 f = take_contig(n);
    return !f && run_retry(n) ? take_contig(n) : f;
}

/* XMS blocks: from the highest free run that holds one, but at that
 * run's start, as HIMEM.SYS puts blocks low in extended memory. Some DOS
 * programs depend on it: Flashback's swapper moves its memory to the
 * offset that equals the block's locked physical address, which fits in
 * the block only when the block starts low. */
static u32 take_xms(u32 n)
{
    u32 run = 0;
    if (!n || !may_take(n))
        return 0;
    for (u32 f = nframes + 1; f-- > 0;) {
        if (f && !is_used(f - 1)) {
            run++;
            continue;
        }
        if (run >= n)               /* frames f .. f + run - 1 are free */
            return run_take(f, n);
        run = 0;
    }
    return 0;
}

u32 frame_alloc_xms(u32 n)
{
    u32 f = take_xms(n);
    return !f && run_retry(n) ? take_xms(n) : f;
}

void frame_free_contig(u32 phys, u32 n)
{
    for (u32 i = 0; i < n; i++)
        frame_free(phys + i * 4096);
}

/* A run of n frames below `limit` whose first frame f satisfies
 * f % align == phase (VM memory for DMA: see vm.c). 0 if none. */
static u32 take_aligned(u32 n, u32 align, u32 phase, u32 limit)
{
    u32 top = limit / 4096 < nframes ? limit / 4096 : nframes;
    if (!n || n > top || !may_take(n))
        return 0;
    for (u32 f = top - n + 1; f-- > 0;) {
        if (f % align != phase % align)
            continue;
        u32 i = 0;
        while (i < n && !is_used(f + i))
            i++;
        if (i == n)
            return run_take(f, n);
    }
    return 0;
}

u32 frame_alloc_aligned(u32 n, u32 align, u32 phase, u32 limit)
{
    u32 f = take_aligned(n, align, phase, limit);
    return !f && run_retry(n) ? take_aligned(n, align, phase, limit) : f;
}

u32 mm_largest_free_run(void)
{
    u32 run = 0, best = 0;
    if (bc_borrowed())
        bc_reclaim(~0u);
    for (u32 f = 0; f < nframes; f++) {
        run = is_used(f) ? 0 : run + 1;
        if (run > best)
            best = run;
    }
    return best;
}
u32 mm_total_frames(void) { return nframes - nhole; }   /* how much memory */
u32 mm_top_frame(void) { return nframes; }              /* where it ends */
static u32 hole_first, hole_end;
int mm_frame_is_ram(u32 f) { return f < nframes && !(f >= hole_first && f < hole_end); }

/* The page directory's entries below the kernel that are in use, each
 * once, in no order (see mm_swap_pdes) */
static u16 pd_live[KBASE >> 22];
static u32 pd_nlive;

static void pd_note(u32 i)
{
    if (i < KBASE >> 22 && pd_nlive < NELEM(pd_live))
        pd_live[pd_nlive++] = (u16)i;
}

/* entry i is cleared */
static void pd_drop(u32 i)
{
    pd[i] = 0;
    for (u32 k = 0; k < pd_nlive; k++)
        if (pd_live[k] == i) {
            pd_live[k] = pd_live[--pd_nlive];
            return;
        }
}

/* the page table for lin, made if need be; NULL if there is no frame for it */
static u32 *pt_for(uptr lin)
{
    u32 *pde = &pd[lin >> 22];
    if (!(*pde & 1)) {
        u32 f = frame_alloc();
        if (!f)
            return NULL;
        *pde = f | 7;               /* U/W/P; restrictions are per page */
        pd_note(lin >> 22);
    }
    return (u32 *)P2V(*pde & ~0xFFFu);
}

static int map(uptr lin, u32 phys, u32 flags)
{
    u32 *pt = pt_for(lin);
    if (!pt)
        return 0;
    pt[(lin >> 12) & 1023] = (phys & ~0xFFFu) | flags | 1;
    return 1;
}

/* the same for a page that may have been mapped; 0: no memory for a page table */
static int map_now(uptr lin, u32 phys, u32 flags)
{
    if (!map(lin, phys, flags))
        return 0;
    invlpg(lin);
    return 1;
}

int mm_map_user(uptr lin, u32 phys, int writable) { return map_now(lin, phys, writable ? 6 : 4); }

/* The page table that lin is in, for who changes entries often (vflat.h);
 * NULL: no frame for it */
u32 *mm_ptes(uptr lin) { return pt_for(lin); }
void mm_flush(void) { write_cr3(V2P(pd)); }

/* mm_map_user with the page's caching bits: 08h PWT, 10h PCD (with the PAT
 * as kdrv.c sets it: 08h write combining, 10h uncached) */
int mm_map_user_cache(uptr lin, u32 phys, u32 cache) { return map_now(lin, phys, 6 | (cache & 0x18)); }

/* Demand-zero pages (DPMI memory blocks): the page table entry is not
 * present; the first access faults and gets a zeroed frame
 * (mm_demand_fault). Programs reserve large stacks and heaps they never
 * touch: those cost neither memory nor the time to clear it.
 *
 * A committed page (PTE_DEMAND) has a frame promised to it, so its first
 * touch cannot fail. An uncommitted one (PTE_LAZY: address space a
 * program reserved, a stack below what it committed) has not: it gets a
 * frame on first touch while memory lasts, and when none is left the
 * access is an ordinary page fault of the program. */
#define PTE_DEMAND 0x200u           /* two of the bits the CPU leaves to us */
#define PTE_LAZY 0x400u
#define LAZY_SPARE 64u              /* frames an uncommitted page does not take */
/* A page in the swap file (swap.c): not present, the slot in bits 12-31,
 * the permission and caching bits as they were. Bit 6 (dirty) means
 * nothing in an entry that is not present; no other entry here sets it. */
#define PTE_SWAP 0x40u
/* In a present entry: a device may have its physical address (mm_lin2phys
 * gave it out), so it never goes to the swap file. */
#define PTE_PIN 0x200u
/* A page of a file (fmap.c: a program's image, a view of a file mapping):
 * not present, bit 8 set (the global bit, meaningless in an entry that is
 * not present), the file segment in bits 12-31, the permission and caching
 * bits as they were. It has a frame promised, as a committed demand-zero
 * page has: its first touch reads it from the file into that frame. The
 * frame then holds a clean copy (frame_seg); while the page stays
 * unwritten (the dirty bit clear) the swap file's eviction gives the frame
 * back without writing it, and the entry becomes the file's again. */
#define PTE_FILE 0x100u
#define PTE_OUT 0x800u              /* put away for a DOS program (mm_pte_out) */
#define PTE_DIRTY 0x40u
/* in an entry whose page is in the swap file or put away (PTE_OUT): it had
 * no PTE_DIRTY. The bit comes back with the page, for mm_written */
#define PTE_CLEAN 0x20u
static u32 clean_note(u32 v) { return v & PTE_DIRTY ? 0 : PTE_CLEAN; }
static u32 dirty_back(u32 v) { return v & PTE_CLEAN ? 0 : PTE_DIRTY; }

/* n pages that get a zero page on first touch (committed: sure to; else
 * while there is memory), a page table at a time: how many were
 * mapped (fewer: no memory for a page table, or for the promises). An
 * entry that was not present needs no INVLPG: the TLB keeps only present
 * ones. */
u32 mm_map_demand_n(uptr lin, u32 n, int writable, int committed)
{
    u32 done = 0, v = (committed ? PTE_DEMAND : PTE_LAZY) | (writable ? 6 : 4);
    while (done < n) {
        u32 *pt = pt_for(lin);
        if (!pt)
            return done;
        u32 i = (lin >> 12) & 1023, m = 1024 - i;
        if (m > n - done)
            m = n - done;
        if (committed) {
            u32 left = mm_commit_frames();
            if (left < m && bc_borrowed() && bc_reclaim(n - done))
                left = mm_commit_frames();
            if (left < m)
                m = left;
            if (!m)
                return done;
            nreserved += m;
        }
        for (u32 k = 0; k < m; k++) {
            if (pt[i + k] & 1)
                invlpg(lin + k * 4096);
            pt[i + k] = v;
        }
        done += m;
        lin += m * 4096;
    }
    return done;
}

static u32 *pte_of(uptr lin)
{
    u32 pde = pd[lin >> 22];
    if (!(pde & 1) || (pde & 0x80))
        return NULL;
    return &((u32 *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];
}

/* The kernel's LAZY data (types.h). Each page has a frame promised from
 * mm_init on, so the first touch, wherever in the kernel it is, takes one
 * and nothing else: no cache is asked, nothing is paged out. 1: lin had
 * none until now. */
int mm_lazy_fault(uptr lin)
{
    if (lin < (u32)_lazy_start || lin >= (u32)_lazy_end)
        return 0;
    u32 *pte = pte_of(lin);
    if (*pte & 1)
        return 0;
    if (!nfree)
        panic("no memory for the kernel's data at %p", lin);
    nreserved--;
    *pte = frame_take() | 3;
    return 1;
}

/* The frame behind a linear address, plus the offset; ~0 if not mapped. */
u32 mm_lin_to_phys(uptr lin)
{
    u32 pde = pd[lin >> 22];
    if (!(pde & 1))
        return ~0u;
    if (pde & 0x80)
        return (pde & 0xFFC00000u) | (lin & 0x3FFFFFu);
    if (lin >= (u32)_lazy_start && lin < (u32)_lazy_end)
        mm_lazy_fault(lin);         /* a device is about to use it */
    u32 pte = *pte_of(lin);
    return pte & 1 ? (pte & ~0xFFFu) | (lin & 0xFFFu) : ~0u;
}

/* An entry that is not present goes: the slot of the swap file, the page
 * of a file and the promise it stands for are given back. 0: it stands
 * for nothing. */
static int entry_drop(u32 v)
{
    if (v & PTE_SWAP) {
        swap_slot_free(v >> 12);
        return 1;
    }
    if (!(v & (PTE_FILE | PTE_DEMAND)))
        return 0;
    if (v & PTE_FILE)
        fmap_unref(v >> 12);
    nreserved--;
    return 1;
}

/* #PF at lin (any ring): 1 if it was a demand-zero page or a page in the
 * swap file, now mapped. user: the fault came from a program (ring 3 or
 * V86), not from kernel code that was in the middle of something: the
 * swap file may then be made. */
int mm_fault(uptr lin, int user)
{
    u32 *pte = pte_of(lin);
    if (!pte || (*pte & 1))
        return 0;
    u32 v = *pte;
    if (!(v & (PTE_SWAP | PTE_DEMAND | PTE_LAZY | PTE_FILE)))
        return 0;
    if (user && !(v & 4))
        return 0;                   /* closed to programs (mm_set_access) */
    if ((v & PTE_LAZY) && !(v & PTE_SWAP) && mm_commit_frames() <= LAZY_SPARE &&
        !(bc_borrowed() && bc_reclaim(LAZY_SPARE) && mm_commit_frames() > LAZY_SPARE))
        return 0;
    /* a program's thread may wait for the read while others run (kio.c):
     * then the fault is done (the thread touches the page again later) */
    if (kio_ctx.kind && kio_ctx.r) {
        if (v & PTE_SWAP)
            KIO_GATE(kio_ctx.r, swap_probe(v >> 12, 1), return 1);
        else if (v & PTE_FILE)
            KIO_GATE(kio_ctx.r, fmap_probe(v >> 12, lin), return 1);
    }
    /* few frames left: the disk cache gives back what it borrowed, while
     * others run if the thread may wait */
    if (nfree <= SWAP_LOW && bc_borrowed() && kio_ctx.kind && kio_ctx.r) {
        static u8 rounds;           /* others may fill the cache as fast */
        while (nfree <= SWAP_LOW && rounds < 64 && bc_room(SWAP_LOW + 16)) {
            rounds++;
            int w = kio_wait_write(kio_ctx.r, 0);
            if (w == KIO_SWITCHED)
                return 1;
            if (w == KIO_GO)
                break;
        }
        rounds = 0;
    }
    /* then pages go to the swap file (nothing happens without one) */
    if (nfree <= SWAP_LOW && bc_borrowed())
        bc_reclaim(SWAP_LOW + 16);
    if (nfree <= SWAP_LOW)
        swap_make_free(SWAP_LOW + 16, user);
    if (!nfree)
        return 0;
    if (v & PTE_SWAP) {
        u32 f = frame_take_raw();
        if (swap_read(v >> 12, f)) {
            frame_free(f);
            return 0;
        }
        swap_slot_free(v >> 12);
        *pte = f | (v & 0x1Eu) | dirty_back(v) | 1;
    } else if (v & PTE_FILE) {
        /* the promised frame, all of it filled by fmap_read; on failure the
         * promise stays and the fault is the program's */
        u32 f = frame_take_raw();
        nreserved--;
        if (fmap_read(v >> 12, lin, P2V(f))) {
            frame_free(f);
            nreserved++;
            return 0;
        }
        frame_seg[f / 4096] = (u16)(v >> 12);   /* the entry's reference is the frame's now */
        *pte = f | (v & 0x1Eu) | 1;
    } else {
        if (v & PTE_DEMAND)
            nreserved--;
        *pte = frame_take() | (v & 6) | 1;
    }
    invlpg(lin);
    return 1;
}

/* a page that waits for its first touch gets its frame: 1 if lin was one */
static int mm_demand_fault(uptr lin) { return mm_fault(lin, 0); }

/* swap.c: the entry of lin in the running context's page tables, NULL if
 * it has no page table */
u32 *mm_pte_ptr(uptr lin) { return pte_of(lin); }

/* swap.c: a present page whose contents are now in slot: the entry
 * becomes the slot's, the frame is freed */
void mm_pte_to_swap(u32 *pte, u32 slot)
{
    u32 v = *pte;
    *pte = slot << 12 | (v & 0x1Eu) | clean_note(v) | PTE_SWAP;
    frame_free(v & ~0xFFFu);
}


/* fmap.c: segment id (1-65535) for the frame table, made the first time */
COLD int mm_file_pages_init(void)
{
    if (!frame_seg)
        frame_seg = heap_alloc(nframes * sizeof *frame_seg, 1);
    return frame_seg != NULL;
}

/* fmap.c: the committed pages not touched yet of n from lin on become pages
 * of file segment id; they keep their promise. Anything else keeps what it
 * has (touched already). How many became the file's. */
u32 mm_pages_to_file(uptr lin, u32 n, u32 id)
{
    u32 got = 0;
    while (n) {
        u32 *pte = pte_of(lin), m = 1024 - ((lin >> 12) & 1023);
        if (m > n)
            m = n;
        for (u32 k = 0; pte && k < m; k++) {
            u32 v = pte[k];
            if ((v & (1 | PTE_DEMAND | PTE_SWAP | PTE_FILE | PTE_OUT)) != PTE_DEMAND)
                continue;
            pte[k] = id << 12 | (v & 0x1Eu) | PTE_FILE;
            got++;
        }
        lin += m * 4096;
        n -= m;
    }
    return got;
}

int mm_pte_swapped(u32 pte) { return !(pte & 1) && (pte & PTE_SWAP); }

/* The page is still what its file holds: not read yet, or an unwritten
 * copy in memory (fmap.c 307h) */
int mm_pte_files(u32 pte)
{
    if (!(pte & 1))
        return (pte & (PTE_FILE | PTE_SWAP)) == PTE_FILE;
    return !(pte & PTE_DIRTY) && frame_seg && frame_seg[(pte & ~0xFFFu) / 4096];
}

/* swap.c: a present page that is an unwritten copy of a page of a file
 * that can be read again: its frame can go without being written */
int mm_pte_clean_file(u32 pte)
{
    if ((pte & 1) == 0 || (pte & PTE_DIRTY) || !frame_seg)
        return 0;
    u32 id = frame_seg[(pte & ~0xFFFu) / 4096];
    return id && fmap_rereadable(id);
}

/* swap.c: such a page goes: the frame is freed, the entry is the file's
 * again, with a frame promised to it (its next touch reads it again) */
void mm_pte_to_file_again(u32 *pte)
{
    u32 v = *pte, f = (v & ~0xFFFu) / 4096;
    *pte = (u32)frame_seg[f] << 12 | (v & 0x1Eu) | PTE_FILE;
    frame_seg[f] = 0;               /* the reference goes back to the entry */
    frame_back(f);
    nreserved++;
}
int mm_pte_pinned(u32 pte) { return (pte & PTE_PIN) != 0; }

/* Pages kernel code is working on for a program (a buffer it checked, a
 * disk transfer into it): they stay in memory until the kernel is entered
 * from a program again (cpu.c: mm_pins_clear). */
#define MAX_PINS 8
static struct { uptr lo, hi; } pins[MAX_PINS];
static u32 npins;

void mm_pins_clear(void) { npins = 0; }

static void pin_add(uptr lin, u32 n)
{
    if (!swap_active())
        return;
    if (npins == MAX_PINS) {
        for (u32 i = 1; i < MAX_PINS; i++)
            pins[i - 1] = pins[i];
        npins--;
    }
    pins[npins].lo = lin & ~0xFFFu;
    pins[npins].hi = lin + n;
    npins++;
}

int mm_pinned(uptr lin)
{
    for (u32 i = 0; i < npins; i++)
        if (lin >= pins[i].lo && lin < pins[i].hi)
            return 1;
    return 0;
}

/* n bytes at lin that a disk transfer is about to move (kfsvol.c disk_rw):
 * every page in memory, and kept there; 0 if one cannot be */
int mm_user_hold(uptr lin, u32 n, int write)
{
    if (lin >= KBASE || !n)
        return 1;
    pin_add(lin, n);
    for (uptr a = lin & ~0xFFFu; a < lin + n && a >= (lin & ~0xFFFu); a += 4096) {
        u32 *pte = pte_of(a);
        if (!pte)
            return 0;
        if (!(*pte & 1) && !mm_fault(a, 0))
            return 0;
        if (write && !(*pte & 2))
            return 0;
    }
    return 1;
}

/* VirtualQuery on one allocation. Look at the page tables without
 * touching the data: even a read could bring a reserved page to life.
 * A swapped-out page and a promise both count as committed. */
u32 mm_commit_run(uptr lin, u32 n, u32 *committed)
{
    u32 i;
    for (i = 0; i < n; i++) {
        u32 *pte = pte_of(lin + i * 4096);
        if (!pte || !*pte)
            break;
        u32 on = (*pte & 1) || !(*pte & PTE_LAZY);
        if (i && on != *committed)
            break;
        *committed = on;
    }
    return i;
}

/* Commits n pages from lin (pages of one memory block): each uncommitted
 * page gets a frame promised. 0 and nothing changed if fewer than
 * `spare` frames would be left. */
int mm_commit(uptr lin, u32 n, u32 spare)
{
    u32 need = 0;
    for (u32 i = 0; i < n; i++) {
        u32 *pte = pte_of(lin + i * 4096);
        if (pte && !(*pte & 1) && (*pte & PTE_LAZY))
            need++;
    }
    if (need + spare > mm_commit_frames())
        return 0;
    for (u32 i = 0; i < n; i++) {
        u32 *pte = pte_of(lin + i * 4096);
        if (pte && !(*pte & 1) && (*pte & PTE_LAZY))
            *pte = (*pte & ~PTE_LAZY) | PTE_DEMAND;
    }
    nreserved += need;
    return 1;
}

/* The opposite: the pages give their frames and promises back and read
 * as zero when touched again. */
void mm_decommit(uptr lin, u32 n)
{
    for (u32 i = 0; i < n; i++) {
        u32 *pte = pte_of(lin + i * 4096);
        if (!pte)
            continue;
        if (*pte & 1)
            frame_free(*pte & ~0xFFFu);
        else if (!entry_drop(*pte))
            continue;
        *pte = PTE_LAZY | (*pte & 6);
        invlpg(lin + i * 4096);
    }
}

u32 mm_unmap(uptr lin)
{
    u32 *pte = pte_of(lin), phys = 0;
    if (!pte)
        return 0;
    if (*pte & 1)
        phys = *pte & ~0xFFFu;
    else
        entry_drop(*pte);
    *pte = 0;
    invlpg(lin);
    return phys;
}

/* mm_unmap for n pages, a page table at a time; page tables that are not
 * there are skipped whole, and only present entries need an INVLPG. A
 * page table of the client range emptied whole is freed: a reservation
 * of 1 GiB has 256 of them, 1 MiB that would otherwise stay until the
 * address space ends. */
void mm_unmap_n(uptr lin, u32 n, int free_frames)
{
    int dropped = 0;
    u32 promised = 0;
    while (n) {
        u32 pde = pd[lin >> 22], i = (lin >> 12) & 1023, m = 1024 - i;
        if (m > n)
            m = n;
        if (pde & 1) {
            u32 *pt = (u32 *)P2V(pde & ~0xFFFu) + i;
            for (u32 k = 0; k < m; k++) {
                u32 e = pt[k];
                if (!(e & (1 | PTE_SWAP | PTE_FILE))) {     /* most of them: never touched */
                    promised += (e & PTE_DEMAND) != 0;
                    pt[k] = 0;
                    continue;
                }
                if (e & 1) {
                    if (free_frames)
                        frame_free(e & ~0xFFFu);
                    invlpg(lin + k * 4096);
                } else {
                    entry_drop(e);
                }
                pt[k] = 0;
            }
            if (m == 1024 && lin >= 0x400000u && lin < 0xB0000000u) {
                pd_drop(lin >> 22);
                frame_free(pde & ~0xFFFu);
                dropped = 1;
            }
        }
        lin += m * 4096;
        n -= m;
    }
    nreserved -= promised;
    if (dropped)
        write_cr3(V2P(pd));     /* the CPU may keep the table's entries */
}

/* The desktop's pages going out while a DOS program has the machine
 * (dpmi.c, docs/DOSRUN.md). pte is an entry of a page table that is not
 * in the page directory now. A page with contents: the entry keeps its
 * permission and caching bits with PTE_OUT, and its frame is returned for
 * the caller to save and free. A committed page not yet touched gives
 * its promise back and keeps PTE_DEMAND with PTE_OUT. Other entries stay
 * as they are; 0 is returned for them. */
u32 mm_pte_out(u32 *pte)
{
    u32 v = *pte;
    if (v & 1) {
        *pte = (v & 0x1Eu) | clean_note(v) | PTE_OUT;
        return v & ~0xFFFu;
    }
    if (v & (PTE_DEMAND | PTE_FILE)) {
        nreserved--;
        *pte = v | PTE_OUT;
    }
    return 0;
}

/* The way back: 1 and a fresh frame in *frame for a page with contents
 * (the caller fills it), 0 for any other entry (a committed page has its
 * promise again). The caller has checked that the frames and promises
 * are there (mm_free_frames). */
int mm_pte_in(u32 *pte, u32 *frame)
{
    u32 v = *pte;
    if (!(v & PTE_OUT))
        return 0;
    if (v & (PTE_DEMAND | PTE_FILE)) {
        nreserved++;
        *pte = v & ~PTE_OUT;
        return 0;
    }
    if (nfree <= nreserved)
        panic("mm: no frame for a page of the desktop (%u free, %u promised)", nfree, nreserved);
    *frame = frame_take();
    *pte = *frame | (v & 0x1Eu) | dirty_back(v) | 1;
    return 1;
}

/* what mm_pte_in will ask for: 1 for a page with contents or a promise */
int mm_pte_is_out(u32 pte) { return (pte & PTE_OUT) != 0; }

/* VxD views: a VM's first 4 MiB at its High_Linear address (vmm.c),
 * supervisor only. */
void mm_map_pt(uptr lin, u32 pt)
{
    pd[lin >> 22] = pt ? (pt & ~0xFFFu) | 3 : 0;
    write_cr3(V2P(pd));
}

/* VxD page services (vmmpage.c): one page table entry by hand. The PTE
 * of lin, 0 if it has no page table; setting one makes the table. */
u32 mm_pte_get(uptr lin)
{
    u32 *pte = pte_of(lin);
    return pte ? *pte : 0;
}

int mm_pte_set(uptr lin, u32 v)
{
    u32 *pt = pt_for(lin);
    if (!pt)
        return 0;
    pt[(lin >> 12) & 1023] = v;
    invlpg(lin);
    return 1;
}

/* A VxD gave ring-3 code a selector onto system memory (DPL 3 descriptor
 * with a base in the system arena): as on Windows 9x, whose system pages
 * are reachable through such selectors, its present pages become user
 * accessible. Pages not mapped yet are left alone. */
void mm_user_range(uptr lin, u32 len)
{
    if (lin < KBASE || !len)
        return;
    uptr end = lin + len - 1;
    if (end < lin)
        end = 0xFFFFFFFFu;
    for (uptr a = lin & ~0xFFFu; a <= end && a >= KBASE; a += 4096) {
        u32 *pte = pte_of(a);
        if (pte && (*pte & 1) && !(*pte & 4)) {
            *pte |= 4;
            invlpg(a);
        }
        if (a > 0xFFFFE000u)
            break;
    }
}

/* The pages of lin (len bytes) are the system's alone again: what
 * mm_user_range or mm_user_share had opened. The page directory entry
 * keeps its user bit; the page table's entries decide. */
void mm_kernel_range(uptr lin, u32 len)
{
    if (lin < KBASE || !len)
        return;
    for (uptr a = lin & ~0xFFFu; a < lin + len && a >= KBASE; a += 4096) {
        u32 *pte = pte_of(a);
        if (pte && (*pte & 4)) {
            *pte &= ~4u;
            invlpg(a);
        }
        if (a > 0xFFFFE000u)
            break;
    }
}

/* Device memory (a frame buffer, say) at 0xF0000000 and up, uncached. */
#define DEV_LIN 0xF0000000u
#define DEV_END ((u32)_lazy_start)     /* the kernel's own data from there (LAZY) */
static u32 dev_end = DEV_END;               /* above it: mm_reserve's */
u32 mm_map_device(u32 phys, u32 len)
{
    static u32 next = DEV_LIN;
    if (!len || len - 1 > ~phys)
        return 0;
    u32 off = phys & 0xFFF, n = ((off + (len - 1)) >> 12) + 1;
    if (n > (dev_end - next) / 4096)
        return 0;
    u32 lin = next;
    for (u32 i = 0; i < n; i++)
        if (!map(lin + i * 4096, (phys & ~0xFFFu) + i * 4096, 2 | 0x10))
            return 0;
    next += n * 4096;
    write_cr3(V2P(pd));
    return lin + off;
}

/* n pages of linear memory for the kernel, from the end of that range down;
 * they get frames one at a time (mm_page_in) and lose them again */
u32 mm_reserve(u32 n)
{
    if (!n || n > (dev_end - DEV_LIN) / 8192)
        return 0;
    return dev_end -= n * 4096;
}

int mm_page_in(uptr lin)
{
    u32 f = frame_alloc();
    if (!f)
        return 0;
    if (!map_now(lin, f, 2)) {
        frame_free(f);
        return 0;
    }
    return 1;
}

void mm_page_out(uptr lin)
{
    u32 *pte = pte_of(lin);
    if (!pte || !(*pte & 1))
        return;
    u32 f = *pte & ~0xFFFu;
    *pte = 0;
    invlpg(lin);
    frame_free(f);
}

/* n pages from lin are in that range */
int mm_is_device(u32 lin, u32 n)
{
    return lin >= DEV_LIN && lin < DEV_END && n <= (DEV_END - lin) / 4096;
}

/* A mapped page's permission and caching bits, and another frame for it
 * with them. */
u32 mm_page_flags(uptr lin)
{
    u32 *pt = pt_for(lin);
    return pt ? pt[(lin >> 12) & 1023] & 0x1E : 0;
}

void mm_remap(uptr lin, u32 phys, u32 flags) { map_now(lin, phys, flags); }

/* INT 15h AH=87h from V86 code (the VGA BIOS clearing a linear frame
 * buffer, say): n bytes from src to dst, each either in VM 1's first
 * megabyte and HMA (its own linear addresses) or device memory (not RAM,
 * through a window of two pages); RAM above that is the kernel's and is
 * refused. */
static u8 *side(u32 a, u32 n, int slot)
{
    static u32 win;
    if (a + n >= a && a + n <= 0x110000u)
        return (u8 *)a;
    if (mm_frame_is_ram(a >> 12) || ((a & 0xFFF) + n > 4096))
        return NULL;
    if (!win && !(win = mm_map_device(0, 8192)))
        return NULL;
    uptr l = win + (u32)slot * 4096;
    map_now(l, a, 2 | 0x10);
    return (u8 *)l + (a & 0xFFF);
}

int mm_block_move(u32 dst, u32 src, u32 n)
{
    while (n) {
        u32 c = n, ds = 4096 - (dst & 0xFFF), ss = 4096 - (src & 0xFFF);
        if (c > ds) c = ds;
        if (c > ss) c = ss;
        u8 *d = side(dst, c, 0), *s = side(src, c, 1);
        if (!d || !s)
            return 0;
        memcpy(d, s, c);
        dst += c; src += c; n -= c;
    }
    return 1;
}

/* Address spaces of the DPMI client (dpmi.c): page directory entries
 * [first, first + n) are saved to save and loaded from load (either may be
 * NULL: not saved / cleared). A saved set is a page: the n <= PDSET_LIST
 * entries, then as 16-bit numbers how many are set and which (or PDSET_ALL
 * when there are more than fit): a switch touches the few page tables a
 * process has instead of all 700 entries of the client range. A program
 * that has used 128 MiB of addresses has more than 32 already. */
#define PDSET_LIST 736u
#define PDSET_MAX ((1024u - PDSET_LIST) * 2 - 1)
#define PDSET_ALL 0xFFFFu
static u16 *pdset_list(const u32 *set) { return (u16 *)(set + PDSET_LIST); }
void mm_swap_pdes(u32 *save, const u32 *load, u32 first, u32 n)
{
    if (save) {
        u16 *l = pdset_list(save);
        if (l[0] == PDSET_ALL)
            memset(save, 0, n * 4);
        else
            for (u32 k = 1; k <= l[0]; k++)
                save[l[k]] = 0;
        l[0] = 0;
    }
    u32 kept = 0;
    for (u32 k = 0; k < pd_nlive; k++) {
        u32 i = pd_live[k];
        if (i - first >= n) {
            pd_live[kept++] = (u16)i;
            continue;
        }
        if (save && pd[i]) {
            u16 *l = pdset_list(save);
            save[i - first] = pd[i];
            if (l[0] < PDSET_MAX)
                l[++l[0]] = (u16)(i - first);
            else
                l[0] = PDSET_ALL;
        }
        pd[i] = 0;
    }
    pd_nlive = kept;
    if (load) {
        const u16 *l = pdset_list(load);
        u32 all = l[0] == PDSET_ALL, cnt = all ? n : l[0];
        for (u32 k = 0; k < cnt; k++) {
            u32 j = all ? k : l[k + 1];
            if (!load[j])
                continue;
            pd[first + j] = load[j];
            pd_note(first + j);
        }
    }
    write_cr3(V2P(pd));
}

/* Frees the page tables a set that mm_swap_pdes saved points to. */
void mm_free_pdes(u32 *pdes, u32 n)
{
    const u16 *l = pdset_list(pdes);
    if (l[0] != PDSET_ALL) {
        for (u32 k = 1; k <= l[0]; k++)
            if (pdes[l[k]] & 1) {
                frame_free(pdes[l[k]] & ~0xFFFu);
                pdes[l[k]] = 0;
            }
        return;
    }
    for (u32 i = 0; i < n; i++)
        if (pdes[i] & 1) {
            frame_free(pdes[i] & ~0xFFFu);
            pdes[i] = 0;
        }
}

/* The page table for 0-4 MiB belongs to the running VM (see vm.c). */
INIT u32 mm_vm_pt(void) { return pd[0] & ~0xFFFu; }

void mm_set_vm_pt(u32 pt)
{
    pd[0] = pt | 7;
    write_cr3(V2P(pd));
}

INIT void mm_init(void)
{
    u32 total = 0x100000 + boot.ext_kb * 1024;
    if (total > 512u * 1024 * 1024)
        total = 512u * 1024 * 1024;     /* 9x itself stops caring at 512 MiB */
    nframes = total / 4096;
    nfree = 0;
    u32 used_to = (V2P(_kernel_end) + 4095) / 4096;
    if (boot.load_end > V2P(_kernel_end))
        used_to = (boot.load_end + 4095) / 4096;    /* VxD files from the loader */
    /* a hole below 16 MiB (a BIOS setting for ISA cards): its frames are
     * never handed out */
    u32 hole = 0x1000;
    if (boot.low_kb && boot.low_kb < 15 * 1024 && nframes > 0x1000)
        hole = 0x100 + boot.low_kb / 4;
    for (u32 f = 0; f < nframes; f++) {
        int absent = f >= hole && f < 0x1000;
        int used = f < used_to || absent;
        mark(f, used);
        if (!used)
            nfree++;
        nhole += (u32)absent;
    }
    if (nhole) {
        hole_first = hole;
        hole_end = 0x1000;
    }

    pd = (u32 *)P2V(frame_must());
    /* kernel: every physical page at KBASE + phys, supervisor only */
    int ok = 1;
    for (u32 p = 0; p < total; p += 4096)
        ok &= map(KBASE + p, p, 2);
    /* VM 1: real-mode memory, user accessible (V86 runs at CPL 3) */
    for (u32 p = 0; p < 0x100000; p += 4096)
        ok &= map(p, p, 6);
    for (u32 p = 0; p < 0x10000; p += 4096)
        ok &= map(0x100000 + p, p, 6);  /* HMA wraps to 0: A20 virtually off */
    if (!ok || !pt_for((u32)_lazy_start))
        panic("not enough memory for the page tables");
    nreserved += PAGES((u32)(_lazy_end - _lazy_start));
    write_cr3(V2P(pd));
    write_cr0(read_cr0() | 0x10000);    /* WP: honour read-only pages in ring 0 */
    kprintf("mm: %u KiB total, %u KiB free, kernel ends at %p\n",
            (nframes - nhole) * 4, nfree * 4, V2P(_kernel_end));
    if (nhole)
        kprintf("mm: no memory from %p to 16 MiB\n", hole * 4096);
}

/* The kernel's own code: until mm_init_free with what only the start
 * runs, after it without (a VxD's image may be there) */
static u32 text_start = KBASE + 0x100000;
int in_kernel_text(u32 eip) { return eip >= text_start && eip < (u32)_text_end; }

/* whole pages of [from, to), kernel addresses, become free memory */
static u32 give_back(u32 from, u32 to)
{
    u32 n = 0;
    for (u32 p = (from + 4095) & ~4095u; p + 4096 <= to; p += 4096, n++)
        frame_free(V2P(p));
    return n;
}

/* VM 1 is about to start: the code and the data of the start are not
 * needed any more (common/init.h) */
void mm_init_free(void)
{
    /* without a USB controller also the stack for it (usbgate.c) */
    text_start = (u32)(usb_nhc ? _init_end : _usb_end);
    u32 n = give_back(KBASE + 0x100000, text_start) +
            give_back((u32)_bss_start, (u32)(usb_nhc ? _init_bss_end : _usb_bss_end));
    n += give_back((u32)(bitmap + (nframes + 31) / 32), (u32)(bitmap + NELEM(bitmap)));
    if (klog_on()) {
        u32 from, to;
        con_ring_shrink(&from, &to);
        n += give_back(from, to);
    }
    kprintf("mm: %u KiB of the kernel's start freed, %u KiB free\n", n * 4, nfree * 4);
}

INIT int mm_selftest(void)
{
    volatile u8 *low = (volatile u8 *)P2V(0x500);
    u8 save = *low;
    *low = 0x5A;
    int wrap = peek8(0x100500) == 0x5A;     /* FFFF:0510 == 0000:0500 */
    *low = save;
    u32 before = nfree;
    u32 a = frame_must(), b = frame_must();
    int distinct = a != b && a >= V2P(_kernel_end);
    frame_free(a);
    frame_free(b);
    int ok = wrap && distinct && nfree == before;
    kprintf("mm: selftest %s (A20 wrap %s, frames %p %p)\n", ok ? "ok" : "FAILED",
            wrap ? "ok" : "bad", a, b);
    return ok;
}

/* Lets ring 3 use mapped system pages, as Windows 9x does for its shared
 * system arena: a mini-VDD may point a display driver's selector at its
 * own data. Returns the pages it opened. */
COLD u32 mm_user_share(uptr lin, u32 len)
{
    u32 n = 0;
    for (uptr p = lin & ~0xFFFu; len && p < lin + len; p += 0x1000) {
        u32 *pte = pte_of(p);
        if (!pte || !(*pte & 1))
            continue;
        pd[p >> 22] |= 4;
        if (!(*pte & 4)) {
            *pte |= 4;
            invlpg(p);
            n++;
        }
    }
    return n;
}

/* 1 if ring 3 may read (write: and write) the page at lin; a demand-zero
 * page gets its frame first */
int mm_user_access(uptr lin, int write)
{
    u32 *pte = pte_of(lin), need = write ? 7 : 5;
    if (pte && !(*pte & 1) && (*pte & 4))
        mm_demand_fault(lin);
    return pte && (pd[lin >> 22] & need) == need && (*pte & need) == need;
}

/* GetWriteWatch and ResetWriteWatch (vendor API 32Bh): the pages of
 * lin, n that were written to since the last call that cleared them, up
 * to room of them, their addresses at at (NULL: only counted). The CPU
 * notes the writes in the entries (the dirty bit); clear takes the note
 * off the pages found. */
u32 mm_written(uptr lin, u32 n, u32 *at, u32 room, int clear)
{
    u32 found = 0;
    for (; n && found < room; n--, lin += 4096) {
        u32 *pte = pte_of(lin);
        if (!pte)
            continue;
        if (*pte & 1) {
            if (!(*pte & PTE_DIRTY))
                continue;
            if (clear) {
                *pte &= ~PTE_DIRTY;
                invlpg(lin);
            }
        } else {
            if (!(*pte & PTE_SWAP) || (*pte & PTE_CLEAN))
                continue;
            if (clear)
                *pte |= PTE_CLEAN;
        }
        if (at)
            at[found] = lin;
        found++;
    }
    return found;
}

/* Closes n pages of a program's memory to it (on = 0) or opens them
 * again. What a page holds and whether it is committed stay as they are. */
void mm_set_access(uptr lin, u32 n, int on)
{
    for (u32 i = 0; i < n; i++) {
        u32 *pte = pte_of(lin + i * 4096);
        if (!pte || !*pte)
            continue;
        *pte = on ? *pte | 4 : *pte & ~4u;
        invlpg(lin + i * 4096);
    }
}

/* What a program hands the kernel as a buffer: not NULL, below the kernel
 * and every page ring 3's to read (write). */
int mm_user_ok(uptr lin, u32 n, int write)
{
    if (!n)
        return 1;
    if (!lin || lin >= KBASE || n > KBASE - lin)
        return 0;
    pin_add(lin, n);                /* it stays in memory while the kernel uses it */
    for (uptr a = lin & ~0xFFFu; a < lin + n; a += 4096)
        if (!mm_user_access(a, write))
            return 0;
    return 1;
}

/* The same buffer before the call changed anything: its pages in the swap
 * file, or in a program's own, are read while others run (kio.c), as many
 * at once as lie together. 1: the caller was given up, r is someone else.
 * What is not in memory after this mm_user_ok brings in, or refuses. */
COLD int mm_user_wait(struct regs *r, uptr lin, u32 n)
{
    if (kio_ctx.kind != KIO_THREAD || !swap_used() || !n || !lin || lin >= KBASE || n > KBASE - lin)
        return 0;
    pin_add(lin, n);
    for (uptr a = lin & ~0xFFFu; a < lin + n; a += 4096) {
        u32 *pte = pte_of(a);
        if (!pte || (*pte & 1) || !(*pte & 4) || !(*pte & (PTE_SWAP | PTE_FILE)))
            continue;
        u32 v = *pte;
        if (v & PTE_SWAP) {
            u32 k = 1, *q;
            while (k < 16 && a + k * 4096 < lin + n && (q = pte_of(a + k * 4096)) && !(*q & 1) && (*q & PTE_SWAP) &&
                   *q >> 12 == (v >> 12) + k)
                k++;
            KIO_GATE(r, swap_probe(v >> 12, k), return 1);
        } else
            KIO_GATE(r, fmap_probe(v >> 12, a), return 1);
        mm_fault(a, 0);
    }
    return 0;
}

/* cold.c: the page at lin, if it is in the swap file or a file, is read
 * now, while others run if the caller may wait. 1: r is someone else. */
int mm_bring(struct regs *r, uptr lin)
{
    u32 *pte = pte_of(lin), v = pte ? *pte : 1;
    if ((v & 1) || !(v & 4) || !(v & (PTE_SWAP | PTE_FILE)))
        return 0;
    if (v & PTE_SWAP)
        KIO_GATE(r, swap_probe(v >> 12, 1), return 1);
    else
        KIO_GATE(r, fmap_probe(v >> 12, lin), return 1);
    mm_fault(lin, 1);
    return 0;
}

/* whether the page at lin has to be read from a disk */
int mm_on_disk(uptr lin)
{
    const u32 *pte = pte_of(lin);
    return pte && !(*pte & 1) && (*pte & (PTE_SWAP | PTE_FILE));
}

/* n bytes at any address that ring 3 itself may read (write): VxD memory
 * a mini-VDD has opened to ring 3 counts (vmm.c), the rest of the kernel
 * does not. */
int mm_ring3_range(uptr lin, u32 n, int write)
{
    if (!n || n - 1 > ~lin)
        return 0;
    for (uptr a = lin & ~0xFFFu;; a += 4096) {
        if (!mm_user_access(a, write))
            return 0;
        if (a >= ((lin + n - 1) & ~0xFFFu))
            return 1;
    }
}

/* n bytes below the kernel that are mapped, for whichever ring */
int mm_mapped_range(uptr lin, u32 n)
{
    if (lin >= KBASE || n > KBASE - lin)
        return 0;
    for (uptr a = lin & ~0xFFFu; n && a < lin + n; a += 4096)
        if (lin2phys(a, 0) == 0xFFFFFFFFu)
            return 0;
    return 1;
}

/* Physical address behind a linear one in the current address space, or
 * 0xFFFFFFFF if it is not mapped. */
static u32 lin2phys(uptr lin, int pin)
{
    u32 *pte = pte_of(lin);
    if (pte && !(*pte & 1))
        mm_demand_fault(lin);       /* DMA, checks */
    if (pte && (*pte & 1) && pin && lin >= 0x400000u && lin < KBASE)
        *pte |= PTE_PIN;            /* a device may use the address: never swapped */
    return mm_lin_to_phys(lin);
}

u32 mm_lin2phys(uptr lin) { return lin2phys(lin, 1); }

/* Recognize the two addresses returned together by a display mini-VDD. */
int mm_directory_pair(u32 lin, u32 phys) { return lin == (u32)pd && phys == V2P(pd); }
