/* SPDX-License-Identifier: GPL-2.0-or-later
 * Physical frame allocator and the kernel page tables.
 *
 * Linear layout (as in Windows 9x):
 *   0x00000000-0x0010FFFF  VM 1 (DOS): 1 MiB identity + 64 KiB HMA alias
 *                          wrapping to 0 (A20 off, as DOS expects)
 *   0xC0000000-...         all physical memory; kernel image at 0xC0100000
 */
#include "kernel.h"
#include "bootinfo.h"

#define MAX_FRAMES (512u * 1024 * 1024 / 4096)
static u32 bitmap[MAX_FRAMES / 32];
static u32 nframes, nfree;
/* frames promised to demand-zero pages that have not been touched yet:
 * they cannot be given to anyone else (mm_free_frames leaves them out) */
static u32 nreserved;
static u32 *pd;

u32 boot_pd[1024] __attribute__((aligned(4096), section(".bss.pagealigned")));
u32 boot_pt0[1024] __attribute__((aligned(4096), section(".bss.pagealigned")));
extern char _kernel_end[];

static void mark(u32 f, int used)
{
    if (used)
        bitmap[f / 32] |= 1u << (f % 32);
    else
        bitmap[f / 32] &= ~(1u << (f % 32));
}

static int is_used(u32 f) { return (bitmap[f / 32] >> (f % 32)) & 1; }

u32 frame_alloc(void)
{
    static u32 hint;
    for (u32 n = 0; n < nframes; n++) {
        u32 f = (hint + n) % nframes;
        if (!is_used(f)) {
            mark(f, 1);
            nfree--;
            hint = f + 1;
            memset(P2V(f * 4096), 0, 4096);
            return f * 4096;
        }
    }
    panic("out of physical memory");
}

void frame_free(u32 phys)
{
    u32 f = phys / 4096;
    if (f >= nframes || !is_used(f))
        panic("bad frame_free %p", phys);
    mark(f, 0);
    nfree++;
}

/* Frames that can still be promised: free, and not reserved for a
 * demand-zero page. mm_phys_free_frames: frames that hold nothing now. */
u32 mm_free_frames(void) { return nfree - nreserved; }
u32 mm_phys_free_frames(void) { return nfree; }

/* Contiguous runs (XMS blocks), taken from the top of memory down so the
 * low frames stay for page tables and the kernel. */
u32 frame_alloc_contig(u32 n)
{
    u32 run = 0;
    if (!n)
        return 0;
    for (u32 f = nframes; f-- > 0;) {
        run = is_used(f) ? 0 : run + 1;
        if (run == n) {
            for (u32 i = 0; i < n; i++)
                mark(f + i, 1);
            nfree -= n;
            return f * 4096;
        }
    }
    return 0;
}

void frame_free_contig(u32 phys, u32 n)
{
    for (u32 i = 0; i < n; i++)
        frame_free(phys + i * 4096);
}

/* A run of n frames below `limit` whose first frame f satisfies
 * f % align == phase (VM memory for DMA: see vm.c). 0 if none. */
u32 frame_alloc_aligned(u32 n, u32 align, u32 phase, u32 limit)
{
    u32 top = limit / 4096 < nframes ? limit / 4096 : nframes;
    if (!n || n > top)
        return 0;
    for (u32 f = top - n + 1; f-- > 0;) {
        if (f % align != phase % align)
            continue;
        u32 i = 0;
        while (i < n && !is_used(f + i))
            i++;
        if (i == n) {
            for (i = 0; i < n; i++)
                mark(f + i, 1);
            nfree -= n;
            return f * 4096;
        }
    }
    return 0;
}

u32 mm_largest_free_run(void)
{
    u32 run = 0, best = 0;
    for (u32 f = 0; f < nframes; f++) {
        run = is_used(f) ? 0 : run + 1;
        if (run > best)
            best = run;
    }
    return best;
}
u32 mm_total_frames(void) { return nframes; }

/* bit i: pd[i] may be set (see mm_swap_pdes) */
static u32 pd_used[32];

static u32 *pt_for(uptr lin)
{
    u32 *pde = &pd[lin >> 22];
    if (!(*pde & 1)) {
        *pde = frame_alloc() | 7;   /* U/W/P; restrictions are per page */
        pd_used[lin >> 27] |= 1u << ((lin >> 22) & 31);
    }
    return (u32 *)P2V(*pde & ~0xFFFu);
}

static void map(uptr lin, u32 phys, u32 flags)
{
    pt_for(lin)[(lin >> 12) & 1023] = (phys & ~0xFFFu) | flags | 1;
}

/* Remap one page of VM 1 (user accessible). */
void mm_map_vm(uptr lin, u32 phys)
{
    map(lin, phys, 6);
    invlpg(lin);
}

void mm_map_user(uptr lin, u32 phys, int writable)
{
    map(lin, phys, writable ? 6 : 4);
    invlpg(lin);
}

/* Demand-zero pages (DPMI memory blocks): the page table entry is not
 * present and has PTE_DEMAND set; the first access faults and gets a
 * zeroed frame (mm_demand_fault). Programs reserve large stacks and heaps
 * they never touch: those cost neither memory nor the time to clear it. */
#define PTE_DEMAND 0x200u           /* one of the bits the CPU leaves to us */

void mm_map_demand(uptr lin, int writable)
{
    pt_for(lin)[(lin >> 12) & 1023] = PTE_DEMAND | (writable ? 6 : 4);
    nreserved++;
    invlpg(lin);
}

static u32 *pte_of(uptr lin)
{
    u32 pde = pd[lin >> 22];
    if (!(pde & 1) || (pde & 0x80))
        return NULL;
    return &((u32 *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];
}

/* #PF at lin (any ring): 1 if it was a demand-zero page, now mapped */
int mm_demand_fault(uptr lin)
{
    u32 *pte = pte_of(lin);
    if (!pte || (*pte & 1) || !(*pte & PTE_DEMAND))
        return 0;
    nreserved--;
    *pte = frame_alloc() | (*pte & 6) | 1;
    invlpg(lin);
    return 1;
}

u32 mm_unmap(uptr lin)
{
    u32 *pde = &pd[lin >> 22];
    if (!(*pde & 1))
        return 0;
    u32 *pte = &((u32 *)P2V(*pde & ~0xFFFu))[(lin >> 12) & 1023];
    u32 phys = (*pte & 1) ? (*pte & ~0xFFFu) : 0;
    if (!(*pte & 1) && (*pte & PTE_DEMAND))
        nreserved--;
    *pte = 0;
    invlpg(lin);
    return phys;
}

/* VxD views: a VM's first 4 MiB at its High_Linear address (vmm.c),
 * supervisor only. */
void mm_map_pt(uptr lin, u32 pt)
{
    pd[lin >> 22] = pt ? (pt & ~0xFFFu) | 3 : 0;
    write_cr3(V2P(pd));
}

/* Device memory (a frame buffer, say) at 0xF0000000 and up, uncached. */
#define DEV_LIN 0xF0000000u
#define DEV_END 0xFF800000u
u32 mm_map_device(u32 phys, u32 len)
{
    static u32 next = DEV_LIN;
    u32 off = phys & 0xFFF, n = (off + len + 4095) / 4096;
    if (!len || n > (DEV_END - next) / 4096)
        return 0;
    u32 lin = next;
    for (u32 i = 0; i < n; i++)
        map(lin + i * 4096, (phys & ~0xFFFu) + i * 4096, 2 | 0x10);
    next += n * 4096;
    write_cr3(V2P(pd));
    return lin + off;
}

/* Address spaces of the DPMI client (dpmi.c): page directory entries
 * [first, first + n) are saved to save and loaded from load (either may be
 * NULL: not saved / cleared). A saved set is a page: the n <= PDSET_LIST
 * entries, then how many are set and which (or PDSET_ALL when there are
 * more than fit): a switch touches the few page tables a process has
 * instead of all 700 entries of the client range. */
#define PDSET_LIST 992u
#define PDSET_MAX 31u
#define PDSET_ALL 0xFFFFFFFFu
void mm_swap_pdes(u32 *save, const u32 *load, u32 first, u32 n)
{
    if (save) {
        u32 *l = save + PDSET_LIST;
        if (l[0] == PDSET_ALL)
            memset(save, 0, n * 4);
        else
            for (u32 k = 1; k <= l[0]; k++)
                save[l[k]] = 0;
        l[0] = 0;
    }
    for (u32 w = first / 32; w <= (first + n - 1) / 32; w++) {
        u32 bits = pd_used[w];
        if (!bits)
            continue;
        if (w == first / 32)
            bits &= ~0u << (first % 32);
        if (w == (first + n - 1) / 32 && (first + n) % 32)
            bits &= ~(~0u << ((first + n) % 32));
        pd_used[w] &= ~bits;
        for (; bits; bits &= bits - 1) {
            u32 i = w * 32 + (u32)__builtin_ctz(bits);
            if (save && pd[i]) {
                u32 *l = save + PDSET_LIST;
                save[i - first] = pd[i];
                if (l[0] < PDSET_MAX)
                    l[++l[0]] = i - first;
                else
                    l[0] = PDSET_ALL;
            }
            pd[i] = 0;
        }
    }
    if (load) {
        const u32 *l = load + PDSET_LIST;
        u32 all = l[0] == PDSET_ALL, cnt = all ? n : l[0];
        for (u32 k = 0; k < cnt; k++) {
            u32 j = all ? k : l[k + 1];
            if (!load[j])
                continue;
            pd[first + j] = load[j];
            pd_used[(first + j) / 32] |= 1u << ((first + j) % 32);
        }
    }
    write_cr3(V2P(pd));
}

/* Frees the page tables a saved set of entries points to. */
void mm_free_pdes(u32 *pdes, u32 n)
{
    for (u32 i = 0; i < n; i++)
        if (pdes[i] & 1) {
            frame_free(pdes[i] & ~0xFFFu);
            pdes[i] = 0;
        }
}

/* The page table for 0-4 MiB belongs to the running VM (see vm.c). */
u32 mm_vm_pt(void) { return pd[0] & ~0xFFFu; }

void mm_set_vm_pt(u32 pt)
{
    pd[0] = pt | 7;
    write_cr3(V2P(pd));
}

void mm_init(void)
{
    u32 total = 0x100000 + boot.ext_kb * 1024;
    if (total > 512u * 1024 * 1024)
        total = 512u * 1024 * 1024;     /* 9x itself stops caring at 512 MiB */
    nframes = total / 4096;
    nfree = 0;
    u32 used_to = (V2P(_kernel_end) + 4095) / 4096;
    if (boot.load_end > V2P(_kernel_end))
        used_to = (boot.load_end + 4095) / 4096;    /* VxD files from the loader */
    for (u32 f = 0; f < nframes; f++) {
        int used = f < used_to;
        mark(f, used);
        if (!used)
            nfree++;
    }

    pd = (u32 *)P2V(frame_alloc());
    /* kernel: every physical page at KBASE + phys, supervisor only */
    for (u32 p = 0; p < total; p += 4096)
        map(KBASE + p, p, 2);
    /* VM 1: real-mode memory, user accessible (V86 runs at CPL 3) */
    for (u32 p = 0; p < 0x100000; p += 4096)
        map(p, p, 6);
    for (u32 p = 0; p < 0x10000; p += 4096)
        map(0x100000 + p, p, 6);    /* HMA wraps to 0: A20 virtually off */
    write_cr3(V2P(pd));
    write_cr0(read_cr0() | 0x10000);    /* WP: honour read-only pages in ring 0 */
    kprintf("mm: %u KiB total, %u KiB free, kernel ends at %p\n",
            total / 1024, nfree * 4, V2P(_kernel_end));
}

int mm_selftest(void)
{
    volatile u8 *low = (volatile u8 *)P2V(0x500);
    u8 save = *low;
    *low = 0x5A;
    int wrap = peek8(0x100500) == 0x5A;     /* FFFF:0510 == 0000:0500 */
    *low = save;
    u32 before = nfree;
    u32 a = frame_alloc(), b = frame_alloc();
    int distinct = a != b && a >= V2P(_kernel_end);
    frame_free(a);
    frame_free(b);
    int ok = wrap && distinct && nfree == before;
    kprintf("mm: selftest %s (A20 wrap %s, frames %p %p)\n", ok ? "ok" : "FAILED",
            wrap ? "ok" : "bad", a, b);
    return ok;
}

/* Physical address behind a linear one in the current address space, or
 * 0xFFFFFFFF if it is not mapped. */
u32 mm_lin2phys(uptr lin)
{
    u32 pde = pd[lin >> 22];
    if (!(pde & 1))
        return 0xFFFFFFFFu;
    if (pde & 0x80)
        return (pde & 0xFFC00000u) | (lin & 0x3FFFFFu);
    u32 pte = ((u32 *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];
    if (!(pte & 1) && (pte & PTE_DEMAND) && mm_demand_fault(lin))
        pte = ((u32 *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];  /* DMA, checks */
    return (pte & 1) ? (pte & ~0xFFFu) | (lin & 0xFFF) : 0xFFFFFFFFu;
}
