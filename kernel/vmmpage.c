/* SPDX-License-Identifier: GPL-2.0-or-later
 * More VMM services for VxDs: the page services of the Windows 95 memory
 * manager that display mini-VDDs use (reserving linear space, committing
 * memory or a frame buffer's physical pages into it, locking, copying page
 * table entries), _SelectorMapFlat, the AGP GART services (gart.c),
 * _GetRegistryPath, string helpers and the debug services.
 * Specification: docs/cleanroom/vxd-services.md, section 14.
 *
 * Linear space for _PageReserve: 0xE0000000-0xF0000000, between the map
 * of all physical memory (at most 512 MiB from 0xC0000000) and device
 * memory (mm_map_device, from 0xF0000000). All memory here is locked;
 * _LinPageLock on a program's pages keeps them out of the swap file
 * (docs/SWAP.md). */
#include "kernel.h"
#include "vmmint.h"

#define RSV_BASE 0xE0000000u
#define RSV_END 0xF0000000u

#define PR_PRIVATE 0x80000400u
#define PR_SHARED 0x80060000u
#define PR_SYSTEM 0x80080000u
#define PR_4MEG 0x00000001u
#define PC_WRITEABLE 0x00020000u
#define PC_USER 0x00040000u
#define PC_INCR 0x40000000u
#define PAGEZEROINIT 0x00000001u
#define PAGEUSEALIGN 0x00000002u
#define PAGEMAPGLOBAL 0x40000000u
#define PC_FIXED 0x00000008u
#define PC_LOCKED 0x00000080u
#define PC_LOCKEDIFDP 0x00000100u
#define PD_ZEROINIT 1u              /* pagers: swappable and zeroed */
#define PAGEDISCARD 0x00010000u
#define PTE_DISCARD 0x200u          /* in our page table entries: _PageDiscardPages may */
#define PCC_ZEROINIT 0x00000001u
#define PCC_NOLIN 0x10000000u

static void *mmove(void *d, const void *s, u32 n)
{
    u8 *a = d;
    const u8 *b = s;
    if (a < b)
        for (u32 i = 0; i < n; i++)
            a[i] = b[i];
    else
        while (n--)
            a[n] = b[n];
    return d;
}

static struct reservation {
    u32 lin, n;
    u32 *frames;                    /* RAM allocated here, independent of the current mapping */
    int allocated;                  /* _PageAllocate handle as well as a reservation */
} *rsv;                             /* sorted by address */
static u32 nrsv, capacity;

/* the reservation holding pages [lin, lin + n pages), or -1 */
static int rsv_of(u32 lin, u32 n)
{
    if (!n || n > (RSV_END - RSV_BASE) / 4096 || lin < RSV_BASE || lin >= RSV_END)
        return -1;
    for (u32 i = 0; i < nrsv; i++)
        if (lin >= rsv[i].lin && lin + n * 4096 <= rsv[i].lin + rsv[i].n * 4096 && lin + n * 4096 > lin)
            return (int)i;
    return -1;
}

static int rsv_add(u32 lin, u32 n)
{
    /* PG_VM allocations share this table with explicit reservations. */
    if (nrsv == capacity) {
        u32 cap = capacity ? 2 * capacity : 16;
        u32 bytes = cap * sizeof *rsv;
        struct reservation *p = rsv ? heap_realloc(rsv, bytes, 0) : heap_alloc(bytes, 0);
        if (!p)
            return 0;
        rsv = p;
        capacity = cap;
    }
    u32 *frames = heap_alloc(n * sizeof *frames, 1);
    if (!frames)
        return 0;
    u32 i = 0;
    while (i < nrsv && rsv[i].lin < lin)
        i++;
    mmove(&rsv[i + 1], &rsv[i], (nrsv - i) * sizeof rsv[0]);
    rsv[i].lin = lin;
    rsv[i].n = n;
    rsv[i].frames = frames;
    rsv[i].allocated = 0;
    nrsv++;
    return 1;
}

/* _PageReserve(page, nPages, flags): linear space of nPages. page is
 * PR_PRIVATE, PR_SHARED or PR_SYSTEM (all from our range, our choice) or
 * a page number wanted (in our range and free). Returns the linear
 * address, -1 on failure. */
static u32 c_page_reserve(u32 page, u32 n, u32 flags)
{
    if (!n || n > (RSV_END - RSV_BASE) / 4096)
        return (u32)-1;
    u32 align = (flags & PR_4MEG) ? 0x400000u : 4096;
    u32 lin;
    if (page == PR_PRIVATE || page == PR_SHARED || page == PR_SYSTEM) {
        lin = RSV_BASE;
        for (u32 i = 0; i <= nrsv; i++) {
            lin = (lin + align - 1) & ~(align - 1);
            u32 next = i < nrsv ? rsv[i].lin : RSV_END;
            if (lin + n * 4096 <= next && lin + n * 4096 > lin)
                break;
            if (i == nrsv)
                return (u32)-1;
            lin = rsv[i].lin + rsv[i].n * 4096;
        }
    } else {
        lin = page << 12;
        if (page >= RSV_END / 4096 || lin < RSV_BASE || lin + n * 4096 > RSV_END || (lin & (align - 1)))
            return (u32)-1;
        for (u32 i = 0; i < nrsv; i++)
            if (lin < rsv[i].lin + rsv[i].n * 4096 && rsv[i].lin < lin + n * 4096)
                return (u32)-1;
    }
    if (!rsv_add(lin, n))
        return (u32)-1;
    if (vmm_trace)
        kprintf("vmm: _PageReserve(%x, %u) -> %x\n", page, n, lin);
    return lin;
}

static u32 pte_bits(u32 flags)
{
    return 1 | (flags & PC_WRITEABLE ? 2 : 0) | (flags & PC_USER ? 4 : 0);
}

/* Mini-VDDs can replace a PTE's frame number directly while retaining
 * its low bits. Never infer ownership from the PTE they leave behind. */
static u32 *owned_frames(u32 lin, u32 n)
{
    int i = rsv_of(lin, n);
    return i < 0 ? NULL : rsv[i].frames + (lin - rsv[i].lin) / 4096;
}

static void decommit(u32 lin, u32 n, u32 *frames)
{
    for (u32 i = 0; i < n; i++) {
        u32 a = lin + i * 4096;
        if (mm_pte_get(a))
            mm_pte_set(a, 0);
        if (frames[i]) {
            frame_free(frames[i]);
            frames[i] = 0;
        }
    }
}

/* _PageCommit(page, nPages, hpd, PagerData, flags): memory for reserved
 * pages (zeroed, locked: nothing pages here); pages already committed stay
 * as they are. Nonzero on success; on failure what this call committed is
 * given back. */
static u32 c_page_commit(u32 page, u32 n, u32 hpd, u32 pager, u32 flags)
{
    (void)pager;
    u32 bits = pte_bits(flags);
    if (hpd == PD_ZEROINIT && !(flags & (PC_FIXED | PC_LOCKED | PC_LOCKEDIFDP)))
        bits |= PTE_DISCARD;
    u32 lin = page << 12;
    u32 *frames = owned_frames(lin, n);
    if (!frames)
        return 0;
    for (u32 i = 0; i < n; i++) {
        u32 a = lin + i * 4096;
        if (mm_pte_get(a) & 1)
            continue;
        u32 f = frames[i] ? frames[i] : frame_alloc();
        if (!f || !mm_pte_set(a, f | bits)) {
            if (f && !frames[i])
                frame_free(f);
            for (u32 k = 0; k < i; k++)
                if (frames[k] & 1) {
                    frames[k] &= ~1u;
                    decommit(lin + k * 4096, 1, frames + k);
                }
            return 0;
        }
        if (!frames[i]) {
            frames[i] = f | 1;      /* new in this call, for rollback */
            memset(P2V(f), 0, 4096);
        }
    }
    for (u32 i = 0; i < n; i++)
        frames[i] &= ~1u;
    return 1;
}

/* Unlike _PageReserve, _PageAllocate returns immediately usable memory.
 * _PageCommitPhys can then replace selected pages. The normal decommit
 * path releases only RAM allocated here, never a caller's physical page. */
u32 vmmpage_alloc(u32 n)
{
    u32 lin = c_page_reserve(PR_SYSTEM, n, 0);
    if (lin == (u32)-1)
        return 0;
    if (!c_page_commit(lin >> 12, n, 0, 0, PC_WRITEABLE)) {
        vmmpage_free(lin);
        return 0;
    }
    rsv[rsv_of(lin, n)].allocated = 1;
    return lin;
}

/* every _PageAllocate block here user accessible (vmm.c, sys_open) */
void vmmpage_open_to_ring3(void)
{
    for (u32 i = 0; i < nrsv; i++)
        if (rsv[i].allocated)
            mm_user_range(rsv[i].lin, rsv[i].n * 4096);
}

u32 vmmpage_alloc_count(u32 h)
{
    int i = rsv_of(h, 1);
    return i >= 0 && rsv[i].lin == h && rsv[i].allocated ? rsv[i].n : 0;
}

int vmmpage_owned(u32 lin)
{
    u32 *frame = owned_frames(lin, 1);
    u32 pte = mm_pte_get(lin);
    return frame && *frame && (pte & 1) && (pte & ~0xFFFu) == *frame;
}

/* _PageCommitPhys(page, nPages, physpg, flags): physical pages (a frame
 * buffer) at reserved pages, the same page for all of them unless
 * PC_INCR. Cached as the MTRRs say (no PCD, our choice). */
static u32 c_page_commit_phys(u32 page, u32 n, u32 phys, u32 flags)
{
    u32 lin = page << 12;
    u32 *frames = owned_frames(lin, n);
    if (page >= RSV_END / 4096 || !frames)
        return 0;
    u32 nul = vmmv86_nul_frame(phys);
    if (nul) {                      /* _GetNulPageHandle's answer */
        phys = nul >> 12;
        flags &= ~PC_INCR;
    }
    for (u32 i = 0; i < n; i++) {
        u32 p = (phys + ((flags & PC_INCR) ? i : 0)) << 12;
        decommit(lin + i * 4096, 1, frames + i);
        if (!mm_pte_set(lin + i * 4096, p | pte_bits(flags)))
            return 0;
    }
    if (vmm_trace)
        kprintf("vmm: _PageCommitPhys(%x, %u, %x) at %x\n", page, n, phys, lin);
    return 1;
}

static u32 c_page_decommit(u32 page, u32 n, u32 flags)
{
    (void)flags;
    u32 *frames = owned_frames(page << 12, n);
    if (!frames)
        return 0;
    decommit(page << 12, n, frames);
    return 1;
}

/* _PageCommitContig(page, nPages, flags, AlignMask, minPhys, maxPhys):
 * physically contiguous memory for reserved pages (PCC_NOLIN: none
 * mapped). Returns the physical address, 0 on failure. */
static u32 c_page_commit_contig(u32 page, u32 n, u32 flags, u32 align, u32 minp, u32 maxp)
{
    u32 lin = page << 12;
    u32 *frames = (flags & PCC_NOLIN) ? NULL : owned_frames(lin, n);
    if (!(flags & PCC_NOLIN) && !frames)
        return 0;
    u32 lim = maxp && maxp < 0xFFFFFu ? (maxp + 1) * 4096 : 0xFFFFFFFFu;    /* 100000h pages: all 4 GiB */
    u32 phys = frame_alloc_aligned(n, align + 1, 0, lim);
    if (!phys)
        return 0;
    if (phys / 4096 < minp) {
        frame_free_contig(phys, n);
        return 0;
    }
    if (flags & PCC_ZEROINIT)
        memset(P2V(phys), 0, n * 4096);
    if (frames)
        for (u32 i = 0; i < n; i++) {
            decommit(lin + i * 4096, 1, frames + i);
            if (!mm_pte_set(lin + i * 4096, (phys + i * 4096) | 3 | (flags & PC_USER ? 4 : 0))) {
                decommit(lin, i, frames);
                frame_free_contig(phys + i * 4096, n - i);
                return 0;
            }
            frames[i] = phys + i * 4096;
        }
    return phys;
}

/* for gart.c: system linear space (0 if none), memory for it (user
 * writable, zeroed), and that memory given back */
u32 vmmpage_reserve(u32 n)
{
    u32 lin = c_page_reserve(PR_SYSTEM, n, 0);
    return lin == (u32)-1 ? 0 : lin;
}

int vmmpage_commit(u32 lin, u32 n) { return (int)c_page_commit(lin >> 12, n, 0, 0, PC_WRITEABLE | PC_USER); }
void vmmpage_decommit(u32 lin, u32 n) { c_page_decommit(lin >> 12, n, 0); }

/* _PageFree of a reservation (vmm.c's c_page_free asks first): its
 * pages decommitted and the space given back. 1 if it was one. */
int vmmpage_free(u32 h)
{
    for (u32 i = 0; i < nrsv; i++)
        if (rsv[i].lin == h) {
            decommit(h, rsv[i].n, rsv[i].frames);
            heap_free(rsv[i].frames);
            mmove(&rsv[i], &rsv[i + 1], (nrsv - i - 1) * sizeof rsv[0]);
            nrsv--;
            return 1;
        }
    return 0;
}

/* A mini-VDD can redirect a page without going through _PageCommitPhys.
 * Alias two test pages and verify that both original frames return once. */
int vmmpage_selftest(void)
{
    u32 lin = vmmpage_alloc(2);
    if (!lin)
        return 0;
    u32 free = mm_phys_free_frames();
    u32 first = mm_pte_get(lin), second = mm_pte_get(lin + 4096);
    if (!mm_pte_set(lin, (second & ~0xFFFu) | (first & 0xFFFu)))
        return 0;
    return !vmmpage_owned(lin) && vmmpage_owned(lin + 4096) &&
           vmmpage_free(lin) && mm_phys_free_frames() == free + 2;
}

/* _PageModifyPermissions(page, nPages, permandmask, permormask): the
 * PC_WRITEABLE and PC_USER bits of committed pages */
static u32 c_page_modify_perm(u32 page, u32 n, u32 andm, u32 orm)
{
    for (u32 i = 0; i < n; i++) {
        u32 a = (page + i) << 12, v = mm_pte_get(a);
        if (!(v & 1))
            continue;
        u32 f = ((v & 2) ? PC_WRITEABLE : 0) | ((v & 4) ? PC_USER : 0);
        f = (f & andm) | orm;
        mm_pte_set(a, (v & ~6u) | (f & PC_WRITEABLE ? 2 : 0) | (f & PC_USER ? 4 : 0));
    }
    return 1;
}

/* ------------------------------------------------------------- locking */

/* the ring 0 address everyone can use for a linear address of the
 * current VM's first 4 MiB: its High_Linear alias */
static u32 global(u32 lin)
{
    return lin < 0x400000u ? vmm_high_linear(vm_cur) + lin : lin;
}

/* A page a VxD locks is no longer discarded, not even once it is unlocked
 * (our choice: no lock counts) */
static void keep(u32 lin, u32 n)
{
    for (u32 i = 0; i < n && lin >= RSV_BASE && lin + i * 4096 < RSV_END; i++) {
        u32 v = mm_pte_get(lin + i * 4096);
        if (v & PTE_DISCARD)
            mm_pte_set(lin + i * 4096, v & ~PTE_DISCARD);
    }
}

/* _LinPageLock(HLinPgStart, nPages, flags): nonzero; with PAGEMAPGLOBAL
 * the address to use in any context */
static u32 c_lin_page_lock(u32 pg, u32 n, u32 flags)
{
    /* a program's pages (a VxD's DMA buffer, say): brought in from the
     * swap file and never sent there again (mm_lin2phys pins them) */
    for (u32 i = 0; i < n && i < 0x100000; i++) {
        u32 lin = (pg + i) << 12;
        if (lin >= 0x400000u && lin < KBASE)
            mm_lin2phys(lin);
    }
    keep(pg << 12, n);
    if (vdd_registering()) {
        if (!dpmi_video_lock(pg, n))
            return 0;
        if (vmm_trace)
            kprintf("vdd: _LinPageLock page %x count %u\n", pg, n);
    }
    return (flags & PAGEMAPGLOBAL) ? global(pg << 12) : 1;
}

static u32 c_lin_page_unlock(u32 pg, u32 n, u32 flags)
{
    (void)flags;
    if (vdd_registering()) {
        dpmi_video_unlock(pg, n);
        if (vmm_trace)
            kprintf("vdd: _LinPageUnLock page %x count %u\n", pg, n);
    }
    return 1;
}

/* _PageDiscardPages(LinPgNum, VM, nPages, flags): with PAGEDISCARD and
 * PAGEZEROINIT the pages are zero afterwards. Those that a pager keeps the
 * contents of, fixed and locked ones stay as they are, and so does a page
 * only marked as not used lately (no PAGEDISCARD): the contents never
 * leave the memory here. 0 if a page is not committed. */
static u32 c_page_discard(u32 pg, u32 vm, u32 n, u32 flags)
{
    (void)vm;
    for (u32 i = 0; i < n; i++)
        if (!(mm_pte_get((pg + i) << 12) & 1))
            return 0;
    for (u32 i = 0; i < n && (flags & PAGEDISCARD) && (flags & PAGEZEROINIT); i++) {
        u32 lin = (pg + i) << 12;
        if (vmmpage_owned(lin) && (mm_pte_get(lin) & PTE_DISCARD))
            memset(P2V(mm_pte_get(lin) & ~0xFFFu), 0, 4096);
    }
    return 1;
}

static u32 c_one(void) { return 1; }
static u32 c_zero(void) { return 0; }

/* _PageLock(hMem, nPages, PageOff, flags): _PageAllocate returns
 * the linear base as the handle, like _PageReserve. */
static u32 c_page_lock(u32 h, u32 n, u32 off, u32 flags)
{
    keep(h + off * 4096, n);
    if (!(flags & PAGEMAPGLOBAL))
        return 1;
    if (h >= RSV_BASE && h < RSV_END) {
        int i = rsv_of(h, 1);
        if (i < 0 || h != rsv[i].lin || off >= rsv[i].n || n > rsv[i].n - off)
            return 0;
        return h + off * 4096;
    }
    u32 pages = vmm_page_count(h);
    return off < pages && n <= pages - off ? h + off * 4096 : 0;
}

/* _CopyPageTable(LinPgNum, nPages, PageBuf, flags): the page table
 * entries of the pages as the current context maps them (0 where there
 * is no page table). Nonzero. */
static u32 c_copy_page_table(u32 pg, u32 n, u32 *buf, u32 flags)
{
    (void)flags;
    if (!buf)
        return 0;
    for (u32 i = 0; i < n; i++) {
        u32 lin = (pg + i) << 12, v = mm_pte_get(lin);
        if (!v && lin >= KBASE && lin < RSV_BASE && mm_lin2phys(lin) != 0xFFFFFFFFu)
            v = (mm_lin2phys(lin) & ~0xFFFu) | 3;   /* large pages of the physical map */
        buf[i] = v;
    }
    return 1;
}

/* _PageCheckLinRange(HLinPgStart, nPages, flags): how many of the pages
 * may be used; all of them (our choice: no arena boundaries are checked) */
static u32 c_page_check_lin_range(u32 pg, u32 n, u32 flags) { (void)pg; (void)flags; return n; }

/* _GetDemandPageInfo(pDemandInfoStruc, flags) */
static void c_demand_info(u32 *d, u32 flags)
{
    (void)flags;
    if (!d)
        return;
    memset(d, 0, 16 * 4);
    u32 total = mm_total_frames(), free = mm_free_frames();
    d[0] = total;                   /* DILin_Total_Count */
    d[1] = total;                   /* DIPhys_Count */
    d[2] = free;                    /* DIFree_Count */
    d[3] = free;                    /* DIUnlock_Count */
    d[4] = KBASE;                   /* DILinear_Base_Addr */
    d[5] = free;                    /* DILin_Total_Free */
    d[13] = total - free;           /* DICommit_Count */
}

/* _SelectorMapFlat(VM, Selector, flags): the selector's base, -1 for a
 * null selector */
static u32 c_selector_map_flat(u32 vm, u32 sel, u32 flags)
{
    (void)vm; (void)flags;
    if ((sel & 0xFFFC) == 0)
        return (u32)-1;
    return dpmi_sel_base((u16)sel);
}

/* -------------------------------------------------- registry, strings */

static u32 c_get_registry_path(struct ddb *d, char *buf, u32 n)
{
    char path[160];
    u32 len = configmg_registry_path(d, path, sizeof path);
    if (!len)
        return 0;
    if (buf && n >= len)
        memcpy(buf, path, len);
    return len;
}

static void *c_lmemcpy(void *d, const void *s, u32 n) { return mmove(d, s, n); }

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int c_lstrcmpi(const char *a, const char *b)
{
    while (*a && lower((u8)*a) == lower((u8)*b))
        a++, b++;
    return lower((u8)*a) - lower((u8)*b);
}

static char *c_strupr(char *s)
{
    for (char *p = s; p && *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p = (char)(*p - 32);
    return s;
}

/* ----------------------------------------------------------- debugging */

static void s_nop(struct sregs *f) { (void)f; }
static u32 c_trace_out(const char *s)
{
    if (vmm_trace && s)
        kprintf("vxd: %s\n", s);
    return 0;
}

/* Test_Debug_Installed: ZF set, no debugger */
static void s_no_debugger(struct sregs *f) { f->eflags |= EFL_ZF; }

/* In_Debug_Chr: no debugger to read from: AL = 0, ZF set */
static void s_in_debug_chr(struct sregs *f) { f->eax &= ~0xFFu; f->eflags |= EFL_ZF; }

/* The boot log (Open_Boot_Log, Write_Boot_Log, Close_Boot_Log; register
 * based): Open returns EAX = 0, success; Write takes EDX = the text and
 * ECX = its length (0: up to the zero byte, as Windows 98's MSSBLST.VXD
 * passes it) and puts it in the kernel's log (C:\W98RW.LOG with
 * LOGFILE on), one line each, ends of lines dropped; Close does nothing.
 * There is no BOOTLOG.TXT of its own (our choice). */
static void s_open_boot_log(struct sregs *f) { f->eax = 0; }

static void s_write_boot_log(struct sregs *f)
{
    char line[160];
    u32 p = f->edx, n = f->ecx, k = 0;
    if (!n || n > sizeof line - 1)
        n = sizeof line - 1;
    for (u32 i = 0; i < n; i++, p++) {
        if (p >= 0xF0000000u || ((i == 0 || !(p & 0xFFF)) && mm_lin_to_phys(p) == ~0u))
            break;
        char c = *(const char *)p;
        if (!c)
            break;
        line[k++] = c == '\r' || c == '\n' ? ' ' : c;
    }
    while (k && line[k - 1] == ' ')
        k--;
    line[k] = 0;
    if (k)
        kprintf("bootlog: %s\n", line);
}

/* Get_Thread_Win32_Pri: EAX = the normal priority (our choice: 8) */
static void s_get_win32_pri(struct sregs *f) { f->eax = 8; }

/* Map_Lin_To_VM_Addr(EAX linear, ECX limit): CX:EDX = a V86 segment and
 * offset when the current VM runs V86 code and the range is in its first
 * megabyte; CF otherwise (no LDT selectors made for it, our choice) */
static void s_map_lin_to_vm(struct sregs *f)
{
    u32 lin = f->eax, end = lin + f->ecx;
    if (end < lin || end >= 0x110000u) {
        f->eflags |= EFL_CF;
        return;
    }
    f->ecx = (f->ecx & 0xFFFF0000u) | ((lin >> 4) & 0xFFFF);
    f->edx = lin & 15;
    f->eflags &= ~EFL_CF;
}

void vmmpage_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)))
{
    creg(0x11D, c_page_reserve);
    creg(0x11E, c_page_commit);
    creg(0x11F, c_page_decommit);
    creg(0x128, c_page_commit_phys);
    creg(0x156, c_page_commit_contig);
    creg(0x133, c_page_modify_perm);
    creg(0x63, c_lin_page_lock);
    creg(0x64, c_lin_page_unlock);
    creg(0x56, c_page_lock);
    creg(0x57, c_one);              /* _PageUnLock */
    creg(0x69, c_page_discard);     /* _PageDiscardPages */
    creg(0x61, c_copy_page_table);
    creg(0x67, c_page_check_lin_range);
    creg(0x6F, c_demand_info);
    creg(0x6E, c_selector_map_flat);
    /* AGP (gart.c): through the chipset's GART miniport; without one
     * every GART service fails, as in Windows 98 on a machine without AGP */
    creg(0x1AD, gart_svc_register); /* _RegisterGARTHandler */
    creg(0x1AE, gart_svc_reserve);  /* _GARTReserve */
    creg(0x1AF, gart_svc_commit);   /* _GARTCommit */
    creg(0x1B0, gart_svc_uncommit); /* _GARTUnCommit */
    creg(0x1B1, gart_svc_free);     /* _GARTFree */
    creg(0x1B2, gart_svc_attributes); /* _GARTMemAttributes */
    creg(0x16E, c_get_registry_path);
    creg(0x17D, c_lmemcpy);
    creg(0x18E, c_lstrcmpi);
    creg(0x18F, c_strupr);
    creg(0x173, c_one);             /* _Assert_Range */
    creg(0x12D, c_zero);            /* _Debug_Printf_Service */
    creg(0xF3, c_trace_out);        /* _Trace_Out_Service */
    creg(0xF4, c_trace_out);        /* _Debug_Out_Service */
    reg(0xF5, s_nop);               /* _Debug_Flags_Service */
    reg(0xC1, s_no_debugger);       /* Test_Debug_Installed */
    reg(0xC4, s_in_debug_chr);
    reg(0x188, s_open_boot_log);    /* Open_Boot_Log */
    reg(0x189, s_write_boot_log);   /* Write_Boot_Log */
    reg(0x18A, s_nop);              /* Close_Boot_Log */
    reg(0xE2, s_nop);               /* Clear_Mono_Screen */
    reg(0xE4, s_nop);               /* Out_Mono_String */
    reg(0x166, s_get_win32_pri);    /* Get_Thread_Win32_Pri */
    reg(0x167, s_nop);              /* Set_Thread_Win32_Pri */
    reg(0x1D, s_map_lin_to_vm);
    reg(0x22, s_nop);               /* Claim_Critical_Section: one CPU, ring 0 with IF = 0 */
    reg(0x23, s_nop);               /* Release_Critical_Section */
}
