/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------------------ memory blocks */


/* Table t of the running host (n entries of esize bytes, *cap of them
 * now) holds at least n: it doubles, the new entries zeroed. 0 if that
 * is past max or there is no memory (the table stays as it was). The
 * tables move when they grow: hold an index, not a pointer, across a
 * call that may add an entry. */
static int host_grow(void **t, u32 *cap, u32 esize, u32 n, u32 max)
{
    if (n <= *cap)
        return 1;
    if (n > max)
        return 0;
    u32 c = *cap ? *cap : 8;
    while (c < n)
        c *= 2;
    if (c > max)
        c = max;
    if (*t)
        vm_fpu_detach();            /* the threads' FPU images may move */
    void *q = *t ? heap_realloc(*t, c * esize, 1) : heap_alloc(c * esize, 1);
    if (!q)
        return 0;
    *t = q;
    *cap = c;
    return 1;
}
#define GROW(tab, cap, n, max) host_grow((void **)&(tab), &(cap), sizeof *(tab), (n), (max))

static int block_new(void)
{
    int i = 0;
    while (i < H->blocks_top && H->blocks[i].used)
        i++;
    if (!GROW(H->blocks, H->blocks_cap, (u32)i + 1, MAX_BLOCKS))
        return -1;
    if (i >= H->blocks_top)
        H->blocks_top = i + 1;
    return i;
}

/* The used block that overlaps [lin, lin + npages pages), or -1. Private
 * blocks of other address spaces do not count. */
static int block_at(u32 lin, u32 npages)
{
    const struct blk *k = H->blocks;
    u64 end = (u64)lin + (u64)npages * 4096;
    u32 last = end > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)end - 1;     /* the last byte (npages is not 0) */
    for (int b = 0; b < H->blocks_top; b++, k++)
        if (k->lin <= last && lin < k->lin + (k->npages + 1) * 4096 && k->used &&
            (k->as == AS_SHARED || k->as == H->cur_as))
            return b;
    return -1;
}

/* Blocks at a fixed address (INT 31h/0504h): the client range, or the
 * 9x shared arena below the kernel (where KERNEL32 lives in Windows 98). */

/* The next free range of npages pages and an unmapped guard page in
 * [base, end): upwards from *next, and once more from the base when the
 * end is reached, so that freed ranges are used again. */
static u32 range_take(u32 *next, u32 base, u32 end, u32 npages)
{
    for (int pass = 0; pass < 2; pass++) {
        int o;
        while (*next < end && (o = block_at(*next, npages + 1)) >= 0)
            *next = H->blocks[o].lin + (H->blocks[o].npages + 1) * 4096;
        if (fits(*next, npages, end)) {
            u32 lin = *next;
            *next += (npages + 1) * 4096;
            return lin;
        }
        *next = base;
    }
    return 0;
}

static u32 shared_take(u32 npages)
{
    return range_take(&H->shared_next, SHARED_DYN_BASE, SHARED_DYN_END, npages);
}

int dpmi_video_client(void) { return !DOSHOST && !handed_over(); }

/* A pinned physical mapping owned by the display services. VFlatD
 * installs the PTEs on first access. */
u32 dpmi_video_reserve(u32 pages)
{
    if (!dpmi_video_client() || !pages || pages > 4096)
        return 0;
    int b = block_new();
    u32 lin = b < 0 ? 0 : shared_take(pages);
    if (lin)
        H->blocks[b] = (struct blk){ .lin = lin, .size = pages << 12, .npages = pages,
                                    .used = 1, .phys_map = 1, .as = AS_SHARED, .pinned = 1 };
    return lin;
}

/* A mini-VDD can return the LDT to its display driver through the
 * client registers. Give the desktop a read-only view of the live
 * descriptors, with room for the pages it does not have yet (ldt_page).
 * The driver may name a size from before it grew. The block goes away with
 * the DPMI client. */
u32 dpmi_video_ldt(u32 base, u32 limit)
{
    if (base != (u32)host0.ldt || (limit & 4095) != 4095 || limit >= host0.ldt_n * 8 || !dpmi_video_client())
        return base;
    if (!video_ldt) {
        u32 lin = dpmi_video_reserve(LDT_MAX / LDT_PAGE);
        if (!lin)
            return 0;
        for (u32 off = 0; off < host0.ldt_n * 8; off += 4096) {
            u32 phys = mm_lin2phys(base + off);
            if (phys == 0xFFFFFFFFu || !mm_map_user(lin + off, phys, 0)) {
                dpmi_unmap_shared(lin);
                return 0;
            }
        }
        video_ldt = lin;
    }
    return video_ldt;
}

/* The view shows a page the LDT gets after it was made (test boots). */
static INIT int video_ldt_selftest(void)
{
    u32 view = dpmi_video_ldt((u32)host0.ldt, host0.ldt_n * 8 - 1), i = host0.ldt_n;
    if (!view || view == (u32)host0.ldt || !ldt_grow(&host0, i + 1))
        return 0;
    host0.ldt[i] = 0x1234567890ull;
    int ok = *(volatile u64 *)(view + i * 8) == host0.ldt[i];
    ldt_cut(&host0, i);
    return dpmi_unmap_shared(view) && !video_ldt && host0.ldt_n == i && ok;
}

/* Next free client range of npages pages, with an unmapped guard page.
 * A DOS VM's client gets the lowest range that fits (first fit), so a
 * block freed and allocated again with the same size comes back at the
 * same address, as from Windows 98's DPMI host: Fallout's DOS version
 * frees its music stream buffers (0502h) and makes new ones while the
 * HMI sound driver may still hold a pointer into the old ones. */
static u32 lin_take(u32 npages)
{
    if (DOSHOST) {
        u32 at = CLIENT_LIN_BASE;
        return range_take(&at, CLIENT_LIN_BASE, CLIENT_LIN_END, npages);
    }
    return range_take(&LIN_NEXT, CLIENT_LIN_BASE, CLIENT_LIN_END, npages);
}

/* Frames a new block leaves for the kernel's own needs (page tables,
 * its heap, new address spaces). */
#define KERNEL_SPARE 64u
#define MEM_ROOM_TRIES 64           /* our choice (32Ah) */

/* want: a fixed address, 0 for any private one, 1 for any shared one.
 * committed: every page has a frame promised, so the block must fit in
 * free memory; else it is address space whose pages get frames when they
 * are committed (vendor API 305h) or, while memory lasts, touched. */
static COLD int mem_alloc_at(u32 size, u32 want, int committed, u32 *lin)
{
    u32 npages = PAGES(size);
    int b = block_new();
    if (b < 0 || !npages || size > CLIENT_LIN_END - CLIENT_LIN_BASE)
        return 0;
    if (H->dos_quota && npages > H->dos_quota - H->dos_pages)
        return 0;                   /* the VM's DPMI memory is used up */
    /* past the free memory: the swap file backs the promise (made now
     * if it is the first time, grown if it is short) */
    if (committed && npages + KERNEL_SPARE > mm_commit_frames() && !swap_prepare_for(npages + KERNEL_SPARE))
        return 0;
    if (DOSHOST && want == 1)
        want = 0;                   /* a DOS VM's client has no shared arena */
    if (want > 1) {
        if ((want & 0xFFF) ||
            !((want >= CLIENT_LIN_BASE && fits(want, npages, CLIENT_LIN_END)) ||
              (!DOSHOST && want >= SHARED_LIN_BASE && fits(want, npages, SHARED_LIN_END))) ||
            block_at(want, npages) >= 0)
            return 0;
    } else if (!(want = want ? shared_take(npages) : lin_take(npages)))
        return 0;
    u32 p = mm_map_demand_n(want, npages, 1, committed);
    if (p < npages) {               /* no memory for the page tables */
        mm_unmap_n(want, p, 0);
        return 0;
    }
    H->blocks[b] = (struct blk){ .lin = want, .size = size, .npages = npages, .used = H->own,
                                .as = want >= CLIENT_LIN_END ? AS_SHARED : (u8)H->cur_as };
    H->dos_pages += H->dos_quota ? npages : 0;
    *lin = want;
    if (committed)
        swap_timer();               /* the next request may be the one that needs more */
    return b + 1;
}

/* For kdrv.c (vendor API 40Ch-40Eh): a block of the shared area on
 * physical pages, writable, with the caching bits cache (PWT/PCD); own:
 * the frames belong to the block and are freed with it. Returns the
 * linear address of phys, 0 if there is no room. */
static u32 map_shared(u32 phys, u32 size, u32 cache, int own);
/* the same with memory of a VxD's at lin, whose pages may lie anywhere */
static u32 map_vxd(u32 lin, u32 size);

/* the system client's (kdrv.c runs for it), whichever VM runs */
u32 dpmi_map_shared(u32 phys, u32 size, u32 cache, int own)
{
    struct dpmi_host *keep = H;
    H = &host0;
    u32 lin = map_shared(phys, size, cache, own);
    H = keep;
    return lin;
}

u32 dpmi_map_vxd(u32 lin, u32 size)
{
    struct dpmi_host *keep = H;
    H = &host0;
    u32 at = map_vxd(lin, size);
    H = keep;
    return at;
}

/* the pages from phys on, writable, at lin; 0: no memory for the page tables */
static int map_phys(u32 lin, u32 phys, u32 npages, u32 cache)
{
    for (u32 p = 0; p < npages; p++)
        if (!mm_map_user_cache(lin + p * 4096, (phys & ~0xFFFu) + p * 4096, cache)) {
            while (p)
                mm_unmap(lin + --p * 4096);
            return 0;
        }
    return 1;
}

static u32 map_shared(u32 phys, u32 size, u32 cache, int own)
{
    u32 off = phys & 0xFFF, npages = PAGES(off + size);
    int b = block_new();
    u32 lin = b < 0 || !size ? 0 : shared_take(npages);
    if (!lin || !map_phys(lin, phys, npages, cache))
        return 0;
    H->blocks[b] = (struct blk){ .lin = lin, .size = size, .npages = npages, .used = 1,
                                .phys_map = !own, .pinned = (u8)own, .as = AS_SHARED };
    return lin + off;
}

static u32 map_vxd(u32 from, u32 size)
{
    u32 off = from & 0xFFF, npages = PAGES(off + size);
    int b = block_new();
    u32 lin = b < 0 || !size ? 0 : shared_take(npages);
    if (!lin)
        return 0;
    for (u32 p = 0; p < npages; p++) {
        u32 phys = mm_lin_to_phys((from & ~0xFFFu) + p * 4096);
        if (phys == ~0u || !map_phys(lin + p * 4096, phys, 1, 0)) {
            while (p)
                mm_unmap(lin + --p * 4096);
            return 0;
        }
    }
    H->blocks[b] = (struct blk){ .lin = lin, .size = size, .npages = npages, .used = 1,
                                .phys_map = 1, .as = AS_SHARED };
    return lin + off;
}

static void mem_free(int b);

/* a block dpmi_map_shared made: unmapped (and its frames freed if it owns them) */
int dpmi_unmap_shared(u32 lin)
{
    struct dpmi_host *keep = H;
    int ok = 0;
    H = &host0;
    for (int b = 0; b < H->blocks_top && !ok; b++)
        if (H->blocks[b].used && H->blocks[b].as == AS_SHARED && H->blocks[b].lin == (lin & ~0xFFFu)) {
            mem_free(b);
            ok = 1;
        }
    H = keep;
    return ok;
}

/* memory of every address space or of the running one */
static int block_here(const struct blk *k) { return k->used && (k->as == AS_SHARED || k->as == H->cur_as); }

/* [lin, lin + npages pages) lies in one block of memory the caller owns */
static int holds(const struct blk *k, u32 lin, u32 npages)
{
    return lin >= k->lin && npages <= k->npages && (lin - k->lin) / 4096 <= k->npages - npages &&
           block_here(k) && !k->phys_map;
}

static int block_holds(u32 lin, u32 npages)
{
    static int last;                /* a loader asks about one image many times in a row */
    if (last < H->blocks_top && holds(&H->blocks[last], lin, npages))
        return 1;
    for (int b = 0; b < H->blocks_top; b++)
        if (holds(&H->blocks[b], lin, npages)) {
            last = b;
            return 1;
        }
    return 0;
}

static int mem_alloc(u32 size, u32 *lin) { return mem_alloc_at(size, 0, 1, lin); }

static void mem_free(int b)
{
    struct blk *k = &H->blocks[b];
    mm_unmap_n(k->lin, k->npages, !k->phys_map);
    k->used = 0;
    if (H->dos_quota && !k->phys_map)
        H->dos_pages -= k->npages;
    /* the block taken last gives its range back at once (a reservation
     * that could not be committed, a temporary buffer): the same page
     * tables serve the next one */
    u32 end = k->lin + (k->npages + 1) * 4096;
    if (k->as == AS_SHARED) {
        if (dpmi_video_client())
            dpmi_video_forget(k->lin, k->npages);
        if (!DOSHOST && k->lin == video_ldt)
            video_ldt = 0;
        if (H->shared_next == end && k->lin >= SHARED_DYN_BASE)
            H->shared_next = k->lin;
    } else if (k->as == H->cur_as && LIN_NEXT == end) {
        /* and what is free below it: freed in another order than taken, two
         * buffers would move up with each round, and every 4 MiB of
         * addresses keep a page table that each switch has to carry */
        u32 lin = CLIENT_LIN_BASE;
        for (int i = 0; i < H->blocks_top; i++) {
            const struct blk *o = &H->blocks[i];
            u32 e = o->lin + (o->npages + 1) * 4096;
            if (o->lin < k->lin && e > lin && o->used && o->as == H->cur_as)
                lin = e;
        }
        LIN_NEXT = lin;
    }
}

static int handle_ok(u32 h)
{
    const struct blk *k = &H->blocks[h - 1];
    return h >= 1 && h <= (u32)H->blocks_top && block_here(k) && !(k->phys_map && k->pinned);
}

/* -------------------------------------------------------- address spaces */

static void as_switch(u32 a)
{
    if (a == H->cur_as)
        return;
    mm_swap_pdes(H->as_tab[H->cur_as].pdes, H->as_tab[a].pdes, AS_PDE_FIRST, AS_PDE_N);
    H->cur_as = a;
}

/* 0: none free, or no memory */
static u32 as_new(void)
{
    u32 f;
    if (!H->as_tab[0].pdes) {
        if (!(f = frame_alloc()))
            return 0;
        H->as_tab[0].pdes = P2V(f);
    }
    u32 a = 1;
    while (a < H->as_cap && H->as_tab[a].used)
        a++;
    if (!GROW(H->as_tab, H->as_cap, a + 1, MAX_AS) || !(f = frame_alloc()))
        return 0;
    H->as_tab[a].used = 1;
    H->as_tab[a].lin_next = CLIENT_LIN_BASE;
    H->as_tab[a].i21_sel = 0;
    H->as_tab[a].pdes = P2V(f);         /* zeroed: nothing mapped */
    return a;
}

/* 1 if ring 3 may read (write) the n bytes at lin of the running address
 * space: program memory below the kernel, pages there or brought in */
static int prog_ok(u32 lin, u32 n, int write)
{
    if (lin < CLIENT_LIN_BASE || lin + n < lin || lin + n > 0xC0000000u)
        return 0;
    for (u32 p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, write))
            return 0;
    return 1;
}

/* For 324h: n bytes from src to dst, one of them in address space a and
 * the other in the running one (to_other: dst is a's). Copied page by
 * page through a buffer of the kernel's, each side checked in its own
 * address space; returns the bytes copied, up to the first page that is
 * not there. */
static u32 as_copy(u32 a, u32 src, u32 dst, u32 n, int to_other)
{
    static u8 buf[4096] LAZY(move);
    u32 done = 0, mine = H->cur_as;
    while (done < n) {
        u32 s = src + done, d = dst + done, c = n - done;
        if (c > 4096 - (s & 0xFFF))
            c = 4096 - (s & 0xFFF);
        if (c > 4096 - (d & 0xFFF))
            c = 4096 - (d & 0xFFF);
        as_switch(to_other ? mine : a);
        int ok = prog_ok(s, c, 0);
        if (ok)
            memcpy(buf, (const void *)s, c);
        as_switch(to_other ? a : mine);
        ok = ok && prog_ok(d, c, 1);
        if (ok)
            memcpy((void *)d, buf, c);
        as_switch(mine);
        if (!ok)
            break;
        done += c;
    }
    return done;
}

/* Frees address space a (not the current one) with its memory. */
static void as_drop(u32 a)
{
    if (H->front == a + 1)
        H->front = 0;
    gart_as_gone((int)a);           /* its AGP memory (DirectDraw's nonlocal heaps) */
    u32 keep = H->cur_as;
    as_switch(a);
    for (int i = 0; i < H->blocks_top; i++) {
        if (!H->blocks[i].used || H->blocks[i].as != a)
            continue;
        mm_unmap_n(H->blocks[i].lin, H->blocks[i].npages, !H->blocks[i].phys_map);
        H->blocks[i].used = 0;
    }
    as_switch(keep);
    mm_free_pdes(H->as_tab[a].pdes, AS_PDE_N);
    frame_free(V2P(H->as_tab[a].pdes));
    H->as_tab[a].pdes = 0;
    H->as_tab[a].used = 0;
}
