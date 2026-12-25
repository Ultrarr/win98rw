/* SPDX-License-Identifier: GPL-2.0-or-later
 * Handing the machine to a DOS program, part of the DPMI host (dpmi.h).
 *
 * A DOS program that KERNEL32 starts (CreateProcess, an INT 21h AH=4Bh
 * through 0300h) and that asks for DPMI while the desktop is the client
 * gets the whole machine (docs/DOSRUN.md): when it calls the entry point,
 * the desktop goes out of memory and the program becomes the client; when
 * the real-mode call that started it returns, the desktop comes back.
 *
 * Going out: the disk cache is written; the host's state of the desktop
 * (descriptors, vectors, memory blocks, address spaces, threads) is kept
 * aside; the real-mode vectors it hooked and its PSP's environment get
 * their DOS values back; the IRQs ring-3 drivers took and the kernel's
 * mouse driver are given back; then every page of the desktop's memory
 * blocks (not the frame buffers and other physical maps, not the pinned
 * buffers of bus masters) is compressed with LZ4 into an image and its
 * frame freed. The page tables stay, out of the page directory. When at
 * least dosrun_min_kb (20 MiB) is free with the image in memory, it stays
 * there; otherwise it is written to a file on one of the kernel's drives
 * and its frames are freed too.
 *
 * Coming back is the same in reverse, after the program's own leftovers
 * (page tables, XMS blocks) are freed. KERNEL32 then gives the screen
 * back to USER32, as after any DOS program.
 *
 * Vendor API: 320h arms it for the next real-mode call (EBX bit 0 on,
 * bit 1 image always in memory, bit 2 always on disk; ECX the free memory
 * in KiB below which it goes to disk, 0: 20 MiB; ESI the file's full path
 * on one of our drives, 0: none). 321h, ESI = 32 bytes: what the last
 * handover did (struct dosrun_info). */
#include "dpmi.h"
#include "kfs.h"
#include "ifs.h"
#include "../common/vendor/process.h"

struct dosrun_info {
    u32 flags;                      /* 1 it happened, 2 on disk, 4 the file failed: in memory */
    u32 out_us, back_us;            /* the switches, in microseconds */
    u32 pages_kb, image_kb;         /* the desktop's memory and its image */
    u32 free_kb;                    /* free for the program */
    u32 count, left_kb;             /* handovers since boot; XMS the program left */
};
static struct dosrun_info dri;
static u32 dr_armed, dr_want, dr_min_kb, dr_count;
static char dr_path[128];

#define IMG_DATA 4092u              /* image bytes in a frame of the chain, then the next frame */
struct dsave {
    struct dpmi_host h;                  /* the desktop's */
    u16 rmvec_cur[256][2];
    u32 *cur_pdes, *shared_pdes;    /* the page tables, out of the directory */
    struct pit pit;
    u16 vmask, pic;
    u32 xms;
    u8 fpu[FPU_IMG] __attribute__((aligned(16)));
    u8 fpu_valid;
    u32 npages, npromised;
    /* the image */
    u32 first, cur, pos, bytes, frames;
    void *file;
    u32 fpos;
    u8 rec[4096];                   /* a page's record */
    u8 fbuf[4096];                  /* the file, read back */
    u32 work[LZ4_WORK / 4];
};
struct dsave *dr_save;              /* not NULL: a DOS program has the machine */
static u32 ds_phys, ds_pages;

#define SH_PDE_FIRST (SHARED_LIN_BASE >> 22)
#define SH_PDE_N ((SHARED_LIN_END >> 22) - SH_PDE_FIRST)

static u32 us_since(u64 t0)
{
    u32 d = (u32)(vtd_counts() - t0);
    return (u32)(((u64)d * 54926u) >> 16);  /* PIT counts (1.193182 MHz) to us */
}

/* the image, written in order and read back in the same order */
static int img_put(const void *src, u32 n)
{
    const u8 *s = src;
    while (n) {
        if (!dr_save->cur || dr_save->pos == IMG_DATA) {
            u32 f = frame_alloc();
            if (!f)
                return 0;
            *(u32 *)((u8 *)P2V(f) + IMG_DATA) = 0;
            if (dr_save->cur)
                *(u32 *)((u8 *)P2V(dr_save->cur) + IMG_DATA) = f;
            else
                dr_save->first = f;
            dr_save->cur = f;
            dr_save->pos = 0;
            dr_save->frames++;
        }
        u32 k = IMG_DATA - dr_save->pos < n ? IMG_DATA - dr_save->pos : n;
        memcpy((u8 *)P2V(dr_save->cur) + dr_save->pos, s, k);
        dr_save->pos += k;
        dr_save->bytes += k;
        s += k;
        n -= k;
    }
    return 1;
}

/* from the chain in memory (each frame freed once read) or the file */
static int img_get(void *dst, u32 n)
{
    u8 *d = dst;
    while (n) {
        u32 k;
        if (dr_save->file) {
            if (dr_save->pos == IMG_DATA || !dr_save->cur) {
                u32 left = dr_save->bytes - dr_save->fpos, c = left < IMG_DATA ? left : IMG_DATA;
                if (!c || kfs_kio(dr_save->file, dr_save->fpos, dr_save->fbuf, c, 0))
                    return 0;
                dr_save->fpos += c;
                dr_save->pos = 0;
                dr_save->cur = 1;
            }
            k = IMG_DATA - dr_save->pos < n ? IMG_DATA - dr_save->pos : n;
            memcpy(d, dr_save->fbuf + dr_save->pos, k);
        } else {
            if (dr_save->pos == IMG_DATA) {
                u32 next = *(u32 *)((u8 *)P2V(dr_save->cur) + IMG_DATA);
                frame_free(dr_save->cur);
                dr_save->frames--;
                dr_save->cur = next;
                dr_save->pos = 0;
            }
            if (!dr_save->cur)
                return 0;
            k = IMG_DATA - dr_save->pos < n ? IMG_DATA - dr_save->pos : n;
            memcpy(d, (u8 *)P2V(dr_save->cur) + dr_save->pos, k);
        }
        dr_save->pos += k;
        d += k;
        n -= k;
    }
    return 1;
}

static void img_drop(void)
{
    while (dr_save->first) {
        u32 next = *(u32 *)((u8 *)P2V(dr_save->first) + IMG_DATA);
        frame_free(dr_save->first);
        dr_save->first = next;
    }
    dr_save->cur = 0;
    dr_save->frames = 0;
}

/* A page's record: u16 0 a page of zeros, FFFFh the page as it is, else
 * that many bytes of LZ4 */
static int page_put(const u8 *p)
{
    u16 len = 0;
    const u32 *w = (const u32 *)p;
    u32 any = 0;
    for (u32 i = 0; i < 1024 && !any; i++)
        any = w[i];
    if (!any)
        return img_put(&len, 2);
    u32 n = lz4_pack(p, 4096, dr_save->rec, 4000, dr_save->work);
    len = n ? (u16)n : 0xFFFF;
    return img_put(&len, 2) && img_put(n ? dr_save->rec : p, n ? n : 4096);
}

static int page_get(u8 *p)
{
    u16 len;
    if (!img_get(&len, 2))
        return 0;
    if (!len)
        return 1;                   /* the frame is zeroed already */
    if (len == 0xFFFF)
        return img_get(p, 4096);
    return len <= sizeof dr_save->rec && img_get(dr_save->rec, len) && !lz4_unpack(dr_save->rec, len, p, 4096);
}

/* the entry of lin's page in the page tables kept aside, NULL if none */
static u32 *out_pte(u32 b, u32 lin)
{
    u32 *pdes, i;
    if (H->blocks[b].as == AS_SHARED) {
        pdes = dr_save->shared_pdes;
        i = (lin >> 22) - SH_PDE_FIRST;
    } else {
        pdes = H->blocks[b].as == H->cur_as ? dr_save->cur_pdes : H->as_tab[H->blocks[b].as].pdes;
        i = (lin >> 22) - AS_PDE_FIRST;
    }
    if (!pdes || !(pdes[i] & 1))
        return NULL;
    return &((u32 *)P2V(pdes[i] & ~0xFFFu))[(lin >> 12) & 1023];
}

static u32 *pdes_new(void)
{
    u32 f = frame_alloc();
    return f ? P2V(f) : NULL;
}


/* The desktop goes out; 1 if the program calling the entry point (r) may
 * now become the client. */
int dosrun_out(struct regs *r)
{
    (void)r;
    if (!dr_armed || dr_save || !H->depth || vm_cur != dpmi_vm || vm_count > 1 || client_psp() == H->cl.psp)
        return 0;
    if (swap_used() || mm_overcommitted()) {
        /* the desktop's image is made of the pages in memory, and its
         * promises must come back without the swap file */
        kprintf("dosrun: pages of the desktop are in the swap file: no handover\n");
        return 0;
    }
    u64 t0 = vtd_counts();
    ds_pages = PAGES(sizeof *dr_save);
    if (mm_free_frames() < ds_pages + 16 || !(ds_phys = frame_alloc_contig(ds_pages))) {
        kprintf("dosrun: no memory to hand the machine over\n");
        return 0;
    }
    dr_save = P2V(ds_phys);
    memset(dr_save, 0, sizeof *dr_save);
    dr_save->cur_pdes = pdes_new();
    dr_save->shared_pdes = pdes_new();
    if (!dr_save->cur_pdes || !dr_save->shared_pdes) {
        if (dr_save->cur_pdes) frame_free(V2P(dr_save->cur_pdes));
        frame_free_contig(ds_phys, ds_pages);
        dr_save = NULL;
        return 0;
    }
    dr_save->h = *H;
    if (!host_tabs_dup(H)) {        /* the program gets copies: the desktop's stay in dr_save->h */
        *H = dr_save->h;
        ldt_load();
        frame_free(V2P(dr_save->cur_pdes));
        frame_free(V2P(dr_save->shared_pdes));
        frame_free_contig(ds_phys, ds_pages);
        dr_save = NULL;
        kprintf("dosrun: no memory to hand the machine over\n");
        return 0;
    }
    ifs_flush();
    kfs_flush();
    dr_armed = 0;
    memset(&dri, 0, sizeof dri);
    dri.count = ++dr_count;

    /* DOS gets its vectors and the PSP its environment segment */
    for (u32 v = 0; v < 256; v++)
        if (H->rmvec_saved[v]) {
            dr_save->rmvec_cur[v][1] = peek16(v * 4);
            dr_save->rmvec_cur[v][0] = peek16(v * 4 + 2);
            poke16(v * 4, H->rmvec_orig[v][1]);
            poke16(v * 4 + 2, H->rmvec_orig[v][0]);
        }
    if (H->cl.psp)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_seg);
    kdrv_suspend();
    input_suspend();
    dr_save->pic = (u16)(inb(0x21) | inb(0xA1) << 8);
    dr_save->pit = vm_cur->pit;
    dr_save->vmask = vm_cur->vmask;
    dr_save->xms = xms_handles_used();
    static u8 none[FPU_IMG] __attribute__((aligned(16)));
    vm_fpu_switch(dr_save->fpu, &dr_save->fpu_valid, none, 0);

    /* the pages */
    mm_swap_pdes(dr_save->cur_pdes, NULL, AS_PDE_FIRST, AS_PDE_N);
    mm_swap_pdes(dr_save->shared_pdes, NULL, SH_PDE_FIRST, SH_PDE_N);
    for (int b = 0; b < H->blocks_top; b++) {
        if (!H->blocks[b].used || H->blocks[b].phys_map || H->blocks[b].pinned)
            continue;
        for (u32 p = 0; p < H->blocks[b].npages; p++) {
            u32 lin = H->blocks[b].lin + p * 4096;
            /* A display command buffer must keep its physical addresses
             * even across a desktop handoff. Leave those frames in place. */
            if (H->blocks[b].as == AS_SHARED && dpmi_video_locked(lin))
                continue;
            u32 *pte = out_pte((u32)b, lin);
            if (!pte)
                continue;
            u32 f = mm_pte_out(pte);
            if (f) {
                if (!page_put(P2V(f)))
                    panic("dosrun: no memory for the desktop's image");
                frame_free(f);
                dr_save->npages++;
            } else if (mm_pte_is_out(*pte)) {
                dr_save->npromised++;
            }
        }
    }

    /* in memory, or on disk when that leaves too little for the program */
    u32 min = dr_min_kb ? dr_min_kb : 20 * 1024, free_kb = mm_free_frames() * 4;
    int disk = dr_path[0] && ((dr_want & 4) || (!(dr_want & 2) && free_kb < min));
    if (disk) {
        void *fh = kfs_kopen(dr_path, 1);
        u32 left = dr_save->bytes, pos = 0;
        int ok = fh != NULL;
        for (u32 f = dr_save->first; ok && f; ) {
            u32 c = left < IMG_DATA ? left : IMG_DATA, next = *(u32 *)((u8 *)P2V(f) + IMG_DATA);
            ok = !kfs_kio(fh, pos, P2V(f), c, 1);
            pos += c;
            left -= c;
            f = next;
        }
        if (fh)
            kfs_kclose(fh);
        if (ok) {
            img_drop();
            dri.flags |= 2;
        } else {
            kprintf("dosrun: the image could not be written to %s, it stays in memory\n", dr_path);
            kfs_kdelete(dr_path);
            dri.flags |= 4;
        }
    }

    /* a clean host for the program */
    memset(H->ldt, 0, H->ldt_n * 8);
    memset(H->ldt_used, 0, H->ldt_n);
    H->ldt_low = LDT_SPECIFIC;
    H->nest_sel = H->irq16_sel = 0;
    H->nseg_cache = 0;
    memset(H->rmvec_saved, 0, sizeof H->rmvec_saved);
    memset(H->blocks, 0, H->blocks_cap * sizeof *H->blocks);
    H->blocks_top = 0;
    memset(H->as_tab, 0, H->as_cap * sizeof *H->as_tab);
    H->as_tab[0].used = 1;
    H->as_tab[0].lin_next = CLIENT_LIN_BASE;
    H->cur_as = 0;
    H->shared_next = SHARED_DYN_BASE;
    H->depth = 0;
    ct_reset();
    H->active = 0;
    if (!DOSHOST && mm_period) {    /* its timers went with it */
        mm_period = 0;
        vtd_recalc();
    }

    dri.flags |= 1;
    dri.out_us = us_since(t0);
    dri.pages_kb = (dr_save->npages + dr_save->npromised) * 4;
    dri.image_kb = (dr_save->bytes + 1023) / 1024;
    dri.free_kb = mm_free_frames() * 4;
    kprintf("dosrun: the desktop is out: %u KiB in %u pages, %u KiB of LZ4 image %s, %u KiB free, %u us\n",
            dr_save->npages * 4, dr_save->npages, dri.image_kb, (dri.flags & 2) ? "on disk" : "in memory",
            dri.free_kb, dri.out_us);
    return 1;
}

/* The program has ended and its real-mode call returns: the desktop comes
 * back, as it was. */
void dosrun_back(void)
{
    u64 t0 = vtd_counts();
    /* what the program left: page tables, XMS blocks */
    u32 *t = pdes_new();
    if (t) {
        mm_swap_pdes(t, NULL, AS_PDE_FIRST, AS_PDE_N);
        mm_free_pdes(t, AS_PDE_N);
        memset(t, 0, 4096);
        mm_swap_pdes(t, NULL, SH_PDE_FIRST, SH_PDE_N);
        mm_free_pdes(t, SH_PDE_N);
        frame_free(V2P(t));
    }
    if (H->as_tab[0].pdes)
        frame_free(V2P(H->as_tab[0].pdes));
    dri.left_kb = xms_free_since(dr_save->xms);
    if (dri.left_kb)
        kprintf("dosrun: the program left %u KiB of XMS memory, freed\n", dri.left_kb);
    if (bc_borrowed())
        bc_reclaim(~0u);
    if (mm_free_frames() < dr_save->npages + dr_save->npromised)
        panic("dosrun: %u KiB are missing to bring the desktop back", (dr_save->npages + dr_save->npromised - mm_free_frames()) * 4);

    host_tabs_free(H);              /* the program's copies */
    *H = dr_save->h;
    ldt_load();
    if (dri.flags & 2) {
        dr_save->file = kfs_kopen(dr_path, 0);
        if (!dr_save->file)
            panic("dosrun: the desktop's image %s is gone", dr_path);
        dr_save->fpos = 0;
        dr_save->cur = 0;
    } else {
        dr_save->cur = dr_save->first;
        dr_save->first = 0;              /* img_get frees the frames as it goes */
    }
    dr_save->pos = 0;
    for (int b = 0; b < H->blocks_top; b++) {
        if (!H->blocks[b].used || H->blocks[b].phys_map || H->blocks[b].pinned)
            continue;
        for (u32 p = 0; p < H->blocks[b].npages; p++) {
            u32 *pte = out_pte((u32)b, H->blocks[b].lin + p * 4096), f;
            if (pte && mm_pte_in(pte, &f) && !page_get(P2V(f)))
                panic("dosrun: the desktop's image is damaged");
        }
    }
    if (dr_save->file) {
        kfs_kclose(dr_save->file);
        kfs_kdelete(dr_path);
    } else if (dr_save->cur) {
        frame_free(dr_save->cur);
    }
    mm_swap_pdes(NULL, dr_save->cur_pdes, AS_PDE_FIRST, AS_PDE_N);
    mm_swap_pdes(NULL, dr_save->shared_pdes, SH_PDE_FIRST, SH_PDE_N);
    frame_free(V2P(dr_save->cur_pdes));
    frame_free(V2P(dr_save->shared_pdes));

    for (u32 v = 0; v < 256; v++)
        if (H->rmvec_saved[v]) {
            poke16(v * 4, dr_save->rmvec_cur[v][1]);
            poke16(v * 4 + 2, dr_save->rmvec_cur[v][0]);
        }
    if (H->cl.psp && H->cl.env_sel)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_sel);
    outb(0x21, (u8)dr_save->pic);
    outb(0xA1, (u8)(dr_save->pic >> 8));
    vm_cur->pit = dr_save->pit;
    vm_cur->vmask = dr_save->vmask;
    vtd_resync();
    kdrv_resume();
    input_resume();
    static u8 junk[FPU_IMG] __attribute__((aligned(16))), junk_valid;
    vm_fpu_switch(junk, &junk_valid, dr_save->fpu, dr_save->fpu_valid);
    vm_fpu_detach();                /* dr_save goes */
    H->active = 1;
    frame_free_contig(ds_phys, ds_pages);
    dr_save = NULL;
    dri.back_us = us_since(t0);
    kprintf("dosrun: the desktop is back, %u us, %u KiB free\n", dri.back_us, mm_free_frames() * 4);
}

void dosrun_vendor(struct regs *r)
{
    if (r->eax == W98RW_DOSRUN_ARM) {
        dr_armed = r->ebx & 1;
        dr_want = r->ebx & 6;
        dr_min_kb = r->ecx;
        dr_path[0] = 0;
        if (dr_armed && r->esi) {
            uptr p = sel_ptr((u16)r->ds, r->esi);
            u32 i = 0;
            while (i < sizeof dr_path - 1 && client_mem(p + i, 1, 0) && peek8(p + i)) {
                dr_path[i] = (char)peek8(p + i);
                i++;
            }
            dr_path[i] = 0;
        }
        r->eax = 0;
        return;
    }
    uptr p = sel_ptr((u16)r->ds, r->esi);
    if (!client_mem(p, sizeof dri, 1)) {
        r->eax = 87;
        return;
    }
    memcpy((void *)p, &dri, sizeof dri);
    r->eax = 0;
}

