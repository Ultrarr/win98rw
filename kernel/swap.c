/* SPDX-License-Identifier: GPL-2.0-or-later
 * Paging to disk: the swap file (docs/SWAP.md).
 *
 * When a program asks for more memory than is free, pages of the desktop's
 * memory (the system client's blocks: the processes' private memory and
 * the shared arena, dpmi.c) are written to a file and their frames given
 * to the request; a page in the file comes back on its next touch (a page
 * fault, mm_fault). The kernel's own memory, page tables, VM 1, the DOS
 * VMs' clients, physical maps, bus master buffers and pages whose physical
 * address a driver was given never go out.
 *
 * The file is C:\pagefile.swap by default (Egor's choice; the kernel
 * makes its long name with an 8.3 alias), made the first time it is needed
 * (not at start, so that a machine that never runs short pays nothing),
 * hidden and system, with its clusters allocated but not written, and kept
 * for the next start. Its sectors are read and written straight on the
 * ATA disk, past the cache, as runs found once from the FAT. A page in the
 * file has a slot (4 KiB, the slot number in its page table entry); free
 * slots are a bitmap.
 *
 * Which page goes: the clock over the blocks (dpmi_swap_victim), with the
 * accessed bit as the second chance. Pages go in batches of up to
 * SWAP_BATCH, one disk request for each run of slots that follow each
 * other. A page comes back alone, read straight into its new frame.
 *
 * When: a page fault (a first touch, or a page of the file touched) finds
 * SWAP_LOW frames or fewer free (mm.c mm_fault). Committing memory only
 * promises it (mm.c: nreserved); with the file, promises may go as far
 * as the free frames and the file's free slots together (swap_backing),
 * and the file is made when a commit first needs it (swap_prepare, from
 * dpmi.c). The kernel's own allocations never wait for the disk: they
 * stop KFLOOR frames short of the end instead.
 *
 * Growth: when a program commits more than the file and the free memory
 * can back, the file grows (swap_prepare_part: a part at a time while the
 * others run; swap_prepare_for: in one piece where nobody may wait): by
 * what is missing, at least GROW_MIN, while it stays within half of the
 * drive's room (its free room and the file itself) and MAX_MB. A request that would not fit even then grows nothing. The
 * next start of win98rw makes it its set size again.
 *
 * Settings (docs/SETTINGS.md): W98RW_SWAP=OFF turns it off;
 * W98RW_SWAPSIZE the file's size in MiB (default 32, at most half of the
 * free room on the drive); W98RW_SWAPGROW=OFF keeps it at that size;
 * W98RW_SWAPFILE another full path on a drive of the kernel's ATA disks. */
#include "kernel.h"
#include "kfs.h"

#define SWAP_BATCH 16               /* pages written in one go (our choice) */
#define MAX_EXT 1024                /* runs of the file on the disk */
#define MAX_MB 1024                 /* the most the file is made or grows to */
#define GROW_MIN 2048               /* pages (8 MiB) the file grows by at least (our choice) */
#define SLOT_SECS 8                 /* 4 KiB in 512-byte sectors */

static char name[128];              /* its 8.3 name, which kfs opens */
static u32 held;                    /* pages it has on the disk: nslots, or more while it grows */
static u32 want_pages;              /* the size asked for (0: off) */
static int grow = 1;                /* W98RW_SWAPGROW */
static char path[128] = "C:\\pagefile.swap";
static int opened, failed, busy;
static u32 dev, vol;
static struct swext *ext;           /* MAX_EXT of them, from the heap once the file is made */
static u32 next;                    /* runs */
static u32 nslots, nfree, hint;
static u32 *bits;                   /* bit set: slot in use */
static u8 *bounce;                  /* SWAP_BATCH pages */
static u32 st_dropped;

static int slot_used(u32 s) { return (bits[s / 32] >> (s % 32)) & 1; }

INIT void swap_init(void)
{
    if (setting_off_or_zero(vmm_getenv("W98RW_SWAP"))) {
        kprintf("swap: off (W98RW_SWAP)\n");
        return;
    }
    u32 mb = 0;
    const char *e = vmm_getenv("W98RW_SWAPSIZE");
    if (e)
        for (; *e >= '0' && *e <= '9'; e++)
            mb = mb * 10 + (u32)(*e - '0');
    if (!mb)
        mb = 32;                    /* Egor's default (06.12) */
    if (mb > MAX_MB)
        mb = MAX_MB;
    if (setting_off_or_zero(vmm_getenv("W98RW_SWAPGROW")))
        grow = 0;
    if ((e = vmm_getenv("W98RW_SWAPFILE")) != NULL && e[0] && e[1] == ':' && strlen(e) < sizeof path)
        memcpy(path, e, strlen(e) + 1);
    want_pages = mb * 256;
    kprintf("swap: %u MiB in %s, made when first needed%s\n", mb, path, grow ? ", grows when short" : "");
}

static u32 file_drive(void) { return (u32)((path[0] | 0x20) - 'a'); }

int swap_active(void) { return want_pages && !failed; }

/* the size the file is to get, in pages: the one asked for, or half of the
 * drive's room; have: what there is of it, from an earlier start or
 * swap_prepare_part */
static u32 file_pages(u32 drive, u64 *room, u32 *have)
{
    u32 pages = want_pages;
    struct dirent de;
    char sp[128];
    *have = 0;
    *room = kfs_free_bytes(drive);
    if (!lfn_kernel_short(path, sp, sizeof sp, 0, 0) && !kfs_lfn_getattr(sp, &de)) {
        *room += de.size;           /* it is opened, not made again */
        *have = de.size / 4096;
    }
    return (u64)pages * 4096 > *room / 2 ? (u32)(*room / 2 / 4096) & ~255u : pages;
}

/* the file, made or opened: 1 if it can be used */
static int swap_open(void)
{
    if (opened)
        return 1;
    if (!want_pages || failed)
        return 0;
    failed = 1;                     /* until it works: tried once */
    u32 drive = file_drive();
    if (!kfs_ata_drive(drive)) {
        kprintf("swap: %s is not on an ATA disk of the kernel's: not used\n", path);
        return 0;
    }
    u64 room;
    u32 have, pages = file_pages(drive, &room, &have);
    if (pages < 256) {
        kprintf("swap: no room on %c: for a swap file (%u KiB free)\n", path[0], (u32)(room >> 10));
        return 0;
    }
    u32 t0 = vtd_ms();
    if (!ext && !(ext = heap_alloc(MAX_EXT * sizeof *ext, 0)))
        return 0;
    /* a long name (pagefile.swap) is made with its 8.3 alias */
    int k = lfn_kernel_short(path, name, sizeof name, A_HID | A_SYS, 1);
    if (!k)
        k = kfs_swapfile(name, pages * 4096, &dev, &vol, ext, MAX_EXT, &next);
    if (k) {
        kprintf("swap: %s cannot be made (error %u)\n", path, k);
        return 0;
    }
    nslots = pages;
    bits = heap_alloc((nslots + 31) / 32 * 4, 1);
    bounce = heap_alloc(SWAP_BATCH * 4096, 0);
    if (!bits || !bounce) {
        heap_free(bits);
        heap_free(bounce);
        kprintf("swap: no memory for the slot table\n");
        return 0;
    }
    nfree = held = nslots;
    opened = 1;
    failed = 0;
    kprintf("swap: %s, %u MiB in %u pieces on disk %u, %u ms\n", path, nslots / 256, next, dev, vtd_ms() - t0);
    return 1;
}

/* nsec sectors of the file from file sector fsec */
static int fio(u32 fsec, u32 nsec, u8 *buf, int write)
{
    for (const struct swext *e = swext_at(ext, next, fsec); nsec && e < ext + next; e++) {
        u32 off = fsec - e->fsec, k = e->n - off;
        if (k > nsec)
            k = nsec;
        if (ata_rw(dev, e->lba + off, k, buf, write))
            return -1;
        fsec += k;
        nsec -= k;
        buf += k * 512;
    }
    return nsec ? -1 : 0;
}

/* A batch goes to slots that follow each other, in one request, while the
 * file has such a place. Pages that came back leave holes all over it, and
 * a batch spread over them cost a seek for each page. */
static void slot_run(void)
{
    u32 words = nslots / 32, k = 0;
    while (k < SWAP_BATCH && hint + k < nslots && !slot_used(hint + k))
        k++;
    if (k == SWAP_BATCH)
        return;
    for (u32 n = 0; n < words; n++) {
        u32 w = (hint / 32 + n) % words, free = ~bits[w];
        for (u32 half = 0; half < 32; half += SWAP_BATCH)
            if ((free >> half & 0xFFFF) == 0xFFFF) {
                hint = w * 32 + half;
                return;
            }
    }
}

static u32 slot_take(void)
{
    for (u32 n = 0; n < nslots; n++) {
        u32 s = (hint + n) % nslots;
        if (!slot_used(s)) {
            bits[s / 32] |= 1u << (s % 32);
            nfree--;
            hint = s + 1;
            return s;
        }
    }
    return ~0u;
}

void swap_slot_free(u32 slot)
{
    if (!opened || slot >= nslots || !slot_used(slot))
        panic("swap: freeing slot %u, which is not in use", slot);
    bits[slot / 32] &= ~(1u << (slot % 32));
    nfree++;
}

/* Up to SWAP_BATCH frames freed: how many. A page that is an unwritten
 * copy of a page of a file (a program's code, say: fmap.c) is not written:
 * its entry becomes the file's again. Other pages are written first; only
 * then do the entries change and the frames go, so a failed write loses
 * nothing (the swap file is then given up). */
static u32 evict_batch(u32 want)
{
    u32 *pte[SWAP_BATCH], slot[SWAP_BATCH], n = 0, dropped = 0;
    uptr lin[SWAP_BATCH];
    int live[SWAP_BATCH];
    if (want > SWAP_BATCH)
        want = SWAP_BATCH;
    slot_run();
    for (u32 tries = 0; n + dropped < want && tries < 4 * SWAP_BATCH; tries++) {
        u32 *p = dpmi_swap_victim(&lin[n], &live[n]);
        if (!p)
            break;
        for (u32 i = 0; i < n; i++)
            if (pte[i] == p)
                p = NULL;           /* the hand went round: it was taken already */
        if (!p)
            break;
        if (mm_pte_clean_file(*p)) {
            mm_pte_to_file_again(p);
            if (live[n])
                invlpg(lin[n]);
            dropped++;
            continue;
        }
        if (!nfree)
            continue;               /* the file is full: only clean pages can go */
        pte[n] = p;
        slot[n] = slot_take();
        memcpy(bounce + n * 4096, P2V(*p & ~0xFFFu), 4096);
        n++;
    }
    /* runs of slots that follow each other: one request each */
    for (u32 i = 0; i < n;) {
        u32 j = i + 1;
        while (j < n && slot[j] == slot[j - 1] + 1)
            j++;
        if (fio(slot[i] * SLOT_SECS, (j - i) * SLOT_SECS, bounce + i * 4096, 1)) {
            kprintf("swap: writing %s failed: no more paging out\n", path);
            failed = 1;
            for (u32 k = 0; k < n; k++)
                swap_slot_free(slot[k]);
            return dropped;
        }
        i = j;
    }
    if (n + dropped)
        cold_begin();
    for (u32 i = 0; i < n; i++) {
        mm_pte_to_swap(pte[i], slot[i]);
        if (live[i])
            invlpg(lin[i]);
    }
    st_dropped += dropped;
    return n + dropped;
}

/* Pages out until want frames are free (mm_phys_free_frames). may_open:
 * the caller is not inside the file system, so the file may be made now.
 * 1 if want are free. */
int swap_make_free(u32 want, int may_open)
{
    if (mm_phys_free_frames() >= want)
        return 1;
    if (!want_pages || failed || busy || ata_sync_busy() || !dpmi_swap_possible())
        return 0;
    if (!opened && (!may_open || !swap_open()))
        return 0;
    if (!kfs_vol_ours(vol))
        return 0;                   /* a DOS program locked the volume */
    busy = 1;
    while (mm_phys_free_frames() < want && !failed)
        if (!evict_batch(SWAP_BATCH))
            break;
    busy = 0;
    return mm_phys_free_frames() >= want;
}

/* The file, made now if it is to be and is not yet: from a place where
 * the file system may be used (an allocation for a program). 1 if it is
 * there. */
static int swap_prepare(void)
{
    if (opened)
        return !failed;
    if (busy || ata_sync_busy())
        return 0;
    busy = 1;
    int ok = swap_open();
    busy = 0;
    return ok;
}

/* the most pages the file may have, with room bytes free and have pages of it */
static u64 grow_limit(u64 room, u32 have)
{
    u64 limit = (room + (u64)have * 4096) / 2 / 4096;
    return limit > (u64)MAX_MB * 256 ? (u64)MAX_MB * 256 : limit;
}

/* the pages the file should have so that need can be promised: 0 if even
 * all it may get would not do. Not asked for: at least GROW_MIN more. */
#define REFUSED_MS 2000             /* our choice: so long swap_timer asks for no more */
static u32 refused;                 /* when a file that is short could not grow (0: it could) */
static u32 grow_target(u32 need)
{
    u32 missing = need - mm_commit_frames(), add = missing < GROW_MIN ? GROW_MIN : missing;
    u64 limit = grow_limit(kfs_free_bytes(file_drive()), held);
    add = (add + 255) & ~255u;
    refused = 0;
    if ((u64)nslots + add > limit) {
        if ((u64)nslots + missing > limit) {
            refused = vtd_ms() | 1;
            return 0;
        }
        add = (u32)limit - nslots;
    }
    return nslots + add > held ? nslots + add : held;
}

/* The pages the file got since swap_open become slots. The runs that were
 * there stay as they are: pages are out in them. r, settled: as in
 * grow_part and kfs_swapfile_runs. 1 done, 0 not, -1 r is someone else now. */
static int grow_use(struct regs *r, int settled)
{
    u32 n = next, pages = held;
    int k;
    if (r)
        KIO_TRY(r, k = kfs_swapfile_runs(name, settled, ext, MAX_EXT, &n), return -1);
    else
        k = kfs_swapfile_runs(name, settled, ext, MAX_EXT, &n);
    if (!k && n > MAX_EXT) {        /* too many pieces: no further than the last one that has room */
        n = MAX_EXT;
        pages = (ext[n - 1].fsec + ext[n - 1].n) / SLOT_SECS;
        grow = 0;
    }
    u32 *nb = k ? NULL : heap_alloc((pages + 31) / 32 * 4, 1);
    if (!nb) {
        kprintf("swap: %s cannot grow to %u MiB (error %u)\n", path, held / 256, k);
        refused = vtd_ms() | 1;
        return 0;
    }
    memcpy(nb, bits, (nslots + 31) / 32 * 4);
    heap_free(bits);
    bits = nb;
    next = n;
    nfree += pages - nslots;
    nslots = pages;
    kprintf("swap: %s grew to %u MiB in %u pieces%s\n", path, nslots / 256, next, grow ? "" : ", no further");
    return 1;
}

#define PART_PAGES 1024             /* our choice: the file grows by 4 MiB */
#define SETTLE_MS 30000             /* our choice: an older wait begins again (its caller was ended) */

/* 32Ah with a file that is there: a part of what it has to grow by. Only
 * the clusters first (what the FAT reads for it comes in while others
 * run), then all that is changed goes to the disk in the background, since
 * the cache may still hold changes of a deleted file whose clusters these
 * were: written later they would destroy pages. Only then are they slots.
 * As nothing but held remembers how far it is, any caller can go on
 * where one was ended. 1: call again, 0: enough, or it cannot,
 * -1: r is someone else now. */
static int grow_part(struct regs *r, u32 need)
{
    static u32 settling, since;     /* bc_commit_step's state */
    if (!grow || !kfs_vol_ours(vol))
        return 0;
    u32 pages = grow_target(need), d, v;
    if (!pages)
        return 0;
    if (held < pages) {
        u32 size = held + PART_PAGES < pages ? held + PART_PAGES : pages;
        KIO_GATE(r, kfs_swapfile_ahead(name, size * 4096), return -1);
        busy = 1;
        int k = kfs_swapfile(name, size * 4096, &d, &v, NULL, 0, NULL);
        busy = 0;
        if (k)
            return 0;               /* swap_grow tells */
        held = size;
        settling = 0;
        return 1;
    }
    int step = BC_OLD_WAY;
    if (kio_ctx.kind == KIO_THREAD) {
        if (!settling || vtd_ms() - since > SETTLE_MS) {
            settling = kfs_commit_begin(vol);
            since = vtd_ms();
        }
        while (settling && (step = bc_commit_step(&settling)) == BC_WAIT) {
            int w = kio_wait_write(r, 0);
            if (w == KIO_SWITCHED)
                return -1;
            if (w == KIO_GO)
                break;
        }
    }
    int k = grow_use(r, step == BC_DONE);
    if (k >= 0)
        settling = 0;
    return k;
}

/* The same a part at a time (32Ah): making the file takes 0.2 s on a 486
 * with an old disk, more on a big one, and nobody else runs meanwhile. A
 * caller that may wait (kio.c) lets the others run while the disk brings
 * what a part reads, and at the end while it takes the FAT's changes; r's
 * EBX counts those rounds. A file that is there grows by a part (grow_part)
 * until need pages can be promised. 1: call again for the next part, -1: r is
 * someone else now. A part that fails is left to swap_prepare, which tells. */
#define PART_MS 15                  /* our choice: of counting free clusters */
#define PARTS 1000                  /* programs that change the FAT all the time start the count again */
#define PART_WAITS 64               /* our choice */
int swap_prepare_part(struct regs *r, u32 need)
{
    static u32 parts;
    u32 drive = file_drive();
    if (opened && !failed && !busy && !ata_sync_busy())
        return grow_part(r, need);
    if (opened || failed || !want_pages || busy || ata_sync_busy() || !kfs_ata_drive(drive))
        return 0;
    if (parts++ < PARTS) {
        int more;
        KIO_TRY(r, more = kfs_count_free(drive, PART_MS), return -1);
        if (more)
            return 1;
        u64 room;
        u32 have, d, v;
        static char sp[128];
        KIO_GATE(r, file_pages(drive, &room, &have), return -1);
        u32 pages = file_pages(drive, &room, &have), size = have + PART_PAGES < pages ? have + PART_PAGES : pages;
        if (pages >= 256 && have < pages) {
            busy = 1;
            more = !lfn_kernel_short(path, sp, sizeof sp, A_HID | A_SYS, 1);
            busy = 0;
            if (more)
                KIO_GATE(r, kfs_swapfile_ahead(sp, size * 4096), return -1);
            busy = 1;
            more = more && !kfs_swapfile(sp, size * 4096, &d, &v, NULL, 0, NULL);
            busy = 0;
            if (more)
                return 1;
        } else if (pages >= 256 && !lfn_kernel_short(path, sp, sizeof sp, 0, 0))
            KIO_GATE(r, kfs_swapfile_ahead(sp, pages * 4096), return -1);
        /* swap_open writes out what is changed and waits for it */
        while (kio_ctx.kind == KIO_THREAD && bc_dirty_count() && r->ebx < PART_WAITS && bc_pump()) {
            r->ebx++;
            int w = kio_wait_write(r, 0);
            if (w == KIO_SWITCHED)
                return -1;
            if (w == KIO_GO)
                break;
        }
    }
    return swap_prepare();          /* it may be too small */
}

/* Every tick and when memory was promised: KERNEL32 calls 32Ah for every
 * block, however small, while the memory is nearly promised and the file is
 * not made or may grow (sched_hint.lent) */
#define SHORT_FRAMES 128u           /* our choice: 512 KiB */
void swap_timer(void)
{
    if (want_pages && !failed && mm_commit_frames() < SHORT_FRAMES &&
        (!opened || (grow && (!refused || vtd_ms_seen() - refused > REFUSED_MS))))
        sched_hint.lent |= HINT_SHORT;
    else
        sched_hint.lent &= ~HINT_SHORT;
}

/* The pages the file may have in the end (GlobalMemoryStatus, 32Ch): its
 * size, or with SWAPGROW as far as swap_grow would take it now. Its size
 * alone while the file system may not be used. count: the drive's free
 * clusters may be counted, a part at a time; *more is 1 if there is more to
 * count, and the answer is then the size, too. */
u32 swap_limit_pages(int count, int *more)
{
    static u32 found;               /* 1 + the pages of a file from an earlier start */
    u32 drive = file_drive(), now = swap_total_pages(), have = held;
    *more = 0;
    if (!now || failed || busy || ata_sync_busy() || (opened ? !grow || !kfs_vol_ours(vol) : !kfs_ata_drive(drive)))
        return now;
    busy = 1;
    int left = kfs_count_free(drive, count ? PART_MS : 0);
    busy = 0;
    if (left) {
        *more = count;
        return now;
    }
    u64 room = kfs_free_bytes(drive);
    if (!opened) {
        if (!found) {
            busy = 1;
            file_pages(drive, &room, &found);
            busy = 0;
            found++;
        }
        have = found - 1;
        room = kfs_free_bytes(drive);
    }
    u64 limit = grow_limit(room, have);
    if (!opened && (!grow || limit < now))
        return limit < now ? limit < 256 ? 0 : (u32)limit & ~255u : now;    /* as file_pages has it */
    return limit < now ? now : (u32)limit;
}

/* The file grows in one piece so that `need` more pages can be promised.
 * Only from a place where the file system may be used. 1 if it grew. */
static int swap_grow(u32 need)
{
    if (!grow || !opened || failed || busy || ata_sync_busy() || !kfs_vol_ours(vol))
        return 0;
    u32 pages = grow_target(need), d, v;
    if (!pages)
        return 0;
    busy = 1;
    int k = held < pages ? kfs_swapfile(name, pages * 4096, &d, &v, NULL, 0, NULL) : 0;
    if (k) {
        kprintf("swap: %s cannot grow to %u MiB (error %u)\n", path, pages / 256, k);
        refused = vtd_ms() | 1;
    } else {
        held = pages;
        k = !grow_use(NULL, 0);
    }
    busy = 0;
    return !k && mm_commit_frames() >= need;
}

/* swap_prepare, and the file grown if `need` pages cannot be promised
 * yet (dpmi.c: a commit that failed). 1 if they can now. */
int swap_prepare_for(u32 need)
{
    u32 have = mm_commit_frames();
    if (have < need && bc_borrowed() && bc_reclaim(need - have) && mm_commit_frames() >= need)
        return 1;
    if (!swap_prepare())
        return 0;
    return mm_commit_frames() >= need || swap_grow(need);
}

/* Free slots that may back promises of frames (mm.c): none while the
 * desktop's pages cannot go out (dosrun has them), or after a failure. A
 * few are kept back for the pages of the kernel's own needs. */
u32 swap_backing(void)
{
    if (!opened || failed || !dpmi_swap_possible())
        return 0;
    return nfree > 64 ? nfree - 64 : 0;
}

/* A page of the swap file touched (mm_fault): its slot into frame. -1 if
 * that cannot be done now (the fault is then the program's, or the
 * kernel's). */
int swap_read(u32 slot, u32 frame)
{
    if (!opened || busy || ata_sync_busy() || slot >= nslots || !slot_used(slot))
        return -1;
    busy = 1;
    int k = fio(slot * SLOT_SECS, SLOT_SECS, P2V(frame), 0);
    busy = 0;
    if (k) {
        kprintf("swap: reading slot %u of %s failed\n", slot, path);
        return -1;
    }
    return 0;
}

/* kio.c's probe of swap_read for so many pages: the first piece fio would
 * read that no slot of kio.c holds */
void swap_probe(u32 slot, u32 pages)
{
    if (!opened || busy || slot >= nslots || !slot_used(slot))
        return;
    u32 fsec = slot * SLOT_SECS, nsec = pages * SLOT_SECS;
    for (const struct swext *e = swext_at(ext, next, fsec); nsec && e < ext + next; e++) {
        u32 off = fsec - e->fsec, k = e->n - off;
        if (k > nsec)
            k = nsec;
        if (!kio_has(dev, e->lba + off, k)) {
            kio_miss(dev, e->lba + off, k);
            return;
        }
        fsec += k;
        nsec -= k;
    }
}

u32 swap_dropped(void) { return st_dropped; }

u32 swap_total_pages(void) { return opened ? nslots : failed ? 0 : want_pages; }

/* the file is there (its pages count in mm_commit_frames) */
u32 swap_made_pages(void) { return opened ? nslots : 0; }

int swap_used(void) { return opened && nfree < nslots; }

/* free room in the file (all of it before it is made) */
u32 swap_free_pages(void)
{
    if (opened)
        return failed ? 0 : nfree;
    return failed ? 0 : want_pages;
}
