/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel services for drivers that run in ring 3 (our WINMM sound drivers
 * in the Win32 client): vendor API functions 400h-40Fh (INT 2Fh AX=168Ah
 * "W98RW", kernel/dpmi.c).
 *
 * A DPMI client runs with IOPL 3, so its drivers program their chips and
 * the DMA controller themselves. What they cannot do from ring 3 is take
 * an interrupt reliably: an IRQ that arrives while VM 1 is in V86 mode
 * (a DOS call, or idle) goes to the real-mode vector, not to the client's
 * protected mode handler. So the kernel takes such an IRQ itself: a driver
 * hands over a short "acknowledge program" (port reads and writes that
 * clear the chip's interrupt), the kernel runs it on each IRQ, ends the
 * IRQ at the PIC and counts it. The driver reads the count when it runs
 * (a sound driver: which half of its DMA buffer finished playing). The
 * IRQ never reaches a VM; VMs see it as masked. (Our design; Windows 98
 * drivers do this in a VxD.)
 *
 *   400h  version: EAX = 0, EBX = 1
 *   401h  time: EBX = milliseconds since boot, EDX:ECX = PIT counts since
 *         boot (1193182 per second)
 *   402h  EBX = linear address in the current VM and address space ->
 *         EBX = physical address (EAX = 87 if not mapped)
 *   403h  take IRQ EBX (3-15, not 2) with the acknowledge program at
 *         linear ESI, ECX operations (at most KIRQ_OPS) of 8 bytes each:
 *         u8 op, u8 0, u16 port, u32 value. Ops: 1 read byte, 2 read word
 *         and write it back (write 1 to clear), 3 read byte and write it
 *         back, 4 write the byte value, 5 write the word value, 6 read
 *         dword and write it back. EAX = 0, or 5 when the IRQ is taken.
 *         EDX = 0, or the physical address of a 64 KiB window of the
 *         chip's memory-mapped registers for the ops below, where the
 *         port field is the offset in the window: 7 read dword, 8 write
 *         the dword value, 9 read dword and write it back (write 1 to
 *         clear), 10 read dword and write it to the offset in the value's
 *         low word (a status register and its acknowledge register).
 *   404h  give IRQ EBX back (masked at the PIC again)
 *   405h  EBX = IRQ -> EBX = interrupts counted, ECX = ms at the last one.
 *         The count is also in the hint page (31Ch, sched_hint.irqs):
 *         read there, it costs no call
 *   406h-40Bh  the PC speaker (pcspk.c)
 *   40Ch  map EBX = physical address, ECX bytes of device memory (a frame
 *         buffer, registers) into the shared area, EDX = caching: 0
 *         uncached, 1 write combining where the CPU can (else uncached),
 *         2 as DPMI 0800h. EBX = linear address, ECX = the caching it got
 *         (0, 1, 2). Write combining: the PAT (Pentium III, Pentium M and
 *         later: entry 1, chosen by PWT, becomes WC on first use), else a free
 *         variable MTRR (Pentium Pro, II; a power of two, aligned).
 *   40Dh  ECX bytes of physically contiguous memory, below EDX (0: 4 GiB),
 *         for a bus master or ISA DMA: EBX = linear address in the shared
 *         area, ECX = physical address. EAX = 8 if there is none.
 *   40Eh  unmap (and free, for 40Dh) the block at linear EBX
 *   41Ch  CD audio: drive EBX (0 = A:), the 12-byte ATAPI command at DS:ESI
 *         (only the audio ones of ata.c's atapi_audio), ECX bytes (at most
 *         2048) of data in at DS:EDX -> EAX = 0, or the sense (key << 16 |
 *         ASC << 8 | ASCQ), 20000h no drive there, 50000h refused; for
 *         WINMM's cdaudio device (w32/winmm/mcicda.c)
 *   41Dh  DirectSound primary buffer on a sound VxD (dsound.c)
 * Errors: EAX = 87 (bad argument). IRQs still taken when the client ends
 * are given back; its 40Ch/40Dh blocks go with its other memory (the
 * DPMI host's cleanup). */
#include "kernel.h"
#include "bootinfo.h"
#include "kfs.h"
#include "ios.h"
#include "../common/vendor/drivers.h"
#pragma GCC optimize("Os")         /* calls from drivers, rarely: size matters */

#define KIRQ_OPS 6
#define KIRQ_WINDOW 0x10000u

struct kop { u8 op, pad; u16 port; u32 val; };

static struct kirq {
    u8 on, nops;
    struct kop ops[KIRQ_OPS];
    u32 mmio_phys;
    volatile u8 *mmio;              /* the window, mapped uncached in kernel space */
    volatile u32 count, last_ms;
} kirqs[16];

/* kernel mappings of register windows, kept (mm_map_device does not unmap) */
static struct { u32 phys; volatile u8 *lin; } windows[8];

static volatile u8 *window(u32 phys)
{
    for (u32 i = 0; i < 8; i++)
        if (windows[i].lin && windows[i].phys == phys)
            return windows[i].lin;
    for (u32 i = 0; i < 8; i++)
        if (!windows[i].lin) {
            u32 lin = mm_map_device(phys, KIRQ_WINDOW);
            if (!lin)
                return 0;
            windows[i].phys = phys;
            windows[i].lin = (volatile u8 *)lin;
            return windows[i].lin;
        }
    return 0;
}


/* From vpicd_hw_int: 1 if a ring-3 driver took this IRQ (it is ended). */
int kdrv_irq(u32 irq)
{
    struct kirq *k = &kirqs[irq];
    if (irq == 12 && input_irq12())
        return 1;                   /* the kernel's own mouse driver */
    if (ntk_irq(irq))
        return 1;                   /* a WDM driver's (ntk.c) */
    if (!k->on)
        return 0;
    for (u32 i = 0; i < k->nops; i++) {
        const struct kop *o = &k->ops[i];
        switch (o->op) {
        case 1: (void)inb(o->port); break;
        case 2: outw(o->port, inw(o->port)); break;
        case 3: outb(o->port, inb(o->port)); break;
        case 4: outb(o->port, (u8)o->val); break;
        case 5: outw(o->port, (u16)o->val); break;
        case 6: outl(o->port, inl(o->port)); break;
        case 7: (void)*(volatile u32 *)(k->mmio + o->port); break;
        case 8: *(volatile u32 *)(k->mmio + o->port) = o->val; break;
        case 9: { volatile u32 *a = (volatile u32 *)(k->mmio + o->port); *a = *a; break; }
        case 10: *(volatile u32 *)(k->mmio + (o->val & 0xFFFC)) = *(volatile u32 *)(k->mmio + o->port); break;
        }
    }
    sched_hint.irqs[irq] = ++k->count;
    k->last_ms = vtd_ms();
    return 1;
}

u16 kdrv_lines(void)
{
    u16 m = 0;
    for (u32 i = 3; i < 16; i++)
        if (kirqs[i].on)
            m |= (u16)(1u << i);
    return m;
}

static void give_back(u32 irq)
{
    kirqs[irq].on = 0;
    vpicd_kernel_line(irq, 0);
    kprintf("kdrv: IRQ %u given back\n", irq);
}

/* -------------------------------------------------- write combining */

static inline u64 rdmsr(u32 m) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return (u64)hi << 32 | lo; }
static inline void wrmsr(u32 m, u64 v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((u32)v), "d"((u32)(v >> 32))); }
static inline u32 read_cr3(void) { u32 v; __asm__ volatile("mov %%cr3,%0" : "=r"(v)); return v; }
static inline void wbinvd(void) { __asm__ volatile("wbinvd" ::: "memory"); }

#define CPUID_MTRR (1u << 12)
#define CPUID_PAT (1u << 16)
#define MSR_MTRRCAP 0xFE
#define MSR_MTRR_BASE 0x200
#define MSR_MTRR_DEFTYPE 0x2FF
#define MSR_PAT 0x277

static int mtrr_wc(u32 phys, u32 size);
static u32 mtrr_count(void);

static int wc_how = -1;             /* 0 none, 1 PAT entry 1 is WC, 2 MTRRs */

/* the cache off and flushed around a change of the memory types (Intel's
 * documented sequence for MTRRs and the PAT, one processor) */
static u32 types_begin(void)
{
    u32 fl;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(fl));
    write_cr0((read_cr0() | 0x40000000u) & ~0x20000000u);      /* CD, not NW */
    wbinvd();
    write_cr3(read_cr3());
    return fl;
}

static void types_end(u32 fl)
{
    wbinvd();
    write_cr3(read_cr3());
    write_cr0(read_cr0() & ~0x40000000u);
    if (fl & EFL_IF)
        __asm__ volatile("sti");
}

static void wc_init(void)
{
    if (wc_how >= 0)
        return;
    wc_how = 0;
    if (!boot.has_cpuid)
        return;
    if (boot.cpu_features & CPUID_PAT) {
        /* PA1 (PWT alone) is write-through after reset; nothing of ours
         * maps with PWT alone, so it becomes write combining */
        u32 fl = types_begin();
        wrmsr(MSR_PAT, (rdmsr(MSR_PAT) & ~0xFF00ull) | 0x0100ull);
        types_end(fl);
        wc_how = 1;
    } else if (mtrr_count()) {
        wc_how = 2;
    }
    kprintf("kdrv: write combining %s\n", wc_how == 1 ? "through the PAT" : wc_how == 2 ? "through MTRRs" : "not available");
}

/* the caching for [phys, phys + size) when write combining is wanted:
 * returns 1 (WC) or 0 (uncached) and the PTE bits for it */
static u32 wc_range(u32 phys, u32 size, u32 *cache)
{
    wc_init();
    *cache = 0x18;
    if (wc_how == 1) {
        *cache = 0x08;              /* PWT: PAT entry 1 */
        return 1;
    }
    if (wc_how != 2)
        return 0;
    if (!mtrr_wc(phys, size))
        return 0;
    *cache = 0;                     /* the MTRR decides */
    return 1;
}

/* PTE caching bits for write-combined RAM pages (gart.c): through the
 * PAT where it is there, else uncached (an MTRR cannot cover scattered
 * pages) */
u32 kdrv_wc_bits(void)
{
    wc_init();
    return wc_how == 1 ? 0x08 : 0x18;
}

/* The variable MTRRs (Pentium Pro and later; also on CPUs that pick the
 * PAT above): their number, 0 if write combining cannot be set there. */
static u32 mtrr_count(void)
{
    static int n = -1;
    if (n < 0) {
        n = 0;
        if (boot.has_cpuid && (boot.cpu_features & CPUID_MTRR)) {
            u64 cap = rdmsr(MSR_MTRRCAP);
            if (cap & 0x400)        /* WC is a supported type */
                n = (int)(cap & 0xFF);
        }
    }
    return (u32)n;
}

/* A service for physical ranges cannot use the per-mapping PAT path. */
int kdrv_has_wc_ranges(void) { return mtrr_count() != 0; }

/* [phys, phys + size) write combining through a free variable MTRR (one
 * aligned power of two covers it): 1 if it is (or was already) */
static int mtrr_wc(u32 phys, u32 size)
{
    u32 nvars = mtrr_count();
    if (!nvars)
        return 0;
    u64 len = 4096;
    while (len < size)
        len <<= 1;
    if (phys & (len - 1))
        return 0;                   /* an MTRR covers an aligned power of two */
    u64 mask = 0xFFFFFFFFFull;      /* 36 address bits (Pentium Pro, II) */
    int free_i = -1;
    for (u32 i = 0; i < nvars; i++) {
        u64 b = rdmsr(MSR_MTRR_BASE + 2 * i), m = rdmsr(MSR_MTRR_BASE + 2 * i + 1);
        if (!(m & 0x800)) {
            if (free_i < 0)
                free_i = (int)i;
            continue;
        }
        u64 rm = m & mask & ~0xFFFull, rb = b & mask & ~0xFFFull, rsize = (~rm & mask) + 1;
        if (rb < (u64)phys + len && (u64)phys < rb + rsize)
            /* already write combining, or another type that wins or mixes */
            return (b & 0xFF) == 1 && rb <= phys && (u64)phys + len <= rb + rsize;
    }
    if (free_i < 0)
        return 0;
    u32 fl = types_begin();
    u64 def = rdmsr(MSR_MTRR_DEFTYPE);
    wrmsr(MSR_MTRR_DEFTYPE, def & ~0x800ull);
    wrmsr(MSR_MTRR_BASE + 2 * (u32)free_i, (u64)phys | 1);
    wrmsr(MSR_MTRR_BASE + 2 * (u32)free_i + 1, (~(len - 1) & mask & ~0xFFFull) | 0x800);
    wrmsr(MSR_MTRR_DEFTYPE, def);
    types_end(fl);
    return 1;
}

/* NTKERN's _NtKernSetPhysicalCacheTypeRange (ntk.c): type 1 is write
 * combining, the only one that changes anything */
int kdrv_cache_range(u32 phys, u32 size, u32 type)
{
    if (type != 1 || !size)
        return 0;
    int ok = mtrr_wc(phys, size);
    kprintf("kdrv: %x, %u KiB write combining: %s\n", phys, size / 1024, ok ? "MTRR" : "not possible");
    return ok;
}

static void cd_audio_call(struct regs *r)
{
    static u8 data[2048];
    u8 cdb[12];
    uptr base = dpmi_sel_base((u16)r->ds);
    int i = r->ebx < 26 ? ios_drive_atapi(r->ebx) : -1;
    u32 n = r->ecx;
    if (n > sizeof data || !mm_user_ok(base + r->esi, 12, 0) || (n && !mm_user_ok(base + r->edx, n, 1))) {
        r->eax = 87;
        return;
    }
    if (i < 0) {
        r->eax = 0x20000;
        return;
    }
    memcpy(cdb, (const void *)(base + r->esi), 12);
    memset(data, 0, n);
    r->eax = atapi_audio((u32)i, cdb, data, n);
    if (n)
        memcpy((void *)(base + r->edx), data, n);
}

void kdrv_vendor_call(struct regs *r)
{
    u32 irq = r->ebx;
    if ((r->eax >= W98RW_SOUND_TRAP_PORTS && r->eax <= W98RW_SOUND_OWNER) ||
        r->eax == W98RW_DS_PRIMARY) {
        sndarb_vendor_call(r);      /* sndarb.c */
        return;
    }
    if (r->eax == W98RW_CD_AUDIO) {
        cd_audio_call(r);
        return;
    }
    if (r->eax >= W98RW_INPUT_VERSION) {
        input_vendor_call(r);       /* input.c */
        return;
    }
    if (r->eax >= W98RW_SPK_PLAY && r->eax <= W98RW_SPK_TAP) {
        pcspk_vendor_call(r);       /* pcspk.c */
        return;
    }
    switch (r->eax) {
    case W98RW_KDRV_VERSION:
        r->ebx = 1;
        r->eax = 0;
        return;
    case W98RW_CLOCK: {
        r->ebx = vtd_ms();
        u64 c = vtd_counts();
        r->ecx = (u32)c;
        r->edx = (u32)(c >> 32);
        r->eax = 0;
        return;
    }
    case W98RW_LINEAR_TO_PHYS: {
        u32 p = mm_lin2phys(dpmi_sel_base((u16)r->ds) + r->ebx);
        if (p == 0xFFFFFFFFu)
            break;
        r->ebx = p;
        r->eax = 0;
        return;
    }
    case W98RW_IRQ_CLAIM: {
        if (irq < 3 || irq > 15 || r->ecx > KIRQ_OPS)
            break;
        if (kirqs[irq].on || vpicd_line_busy(irq) || (irq == 12 && input_mouse_on())) {
            r->eax = 5;
            return;
        }
        struct kirq *k = &kirqs[irq];
        volatile u8 *w = 0;
        for (u32 i = 0; i < r->ecx; i++) {
            uptr p = dpmi_sel_base((u16)r->ds) + r->esi + i * 8;
            u8 op = peek8(p);
            u16 port = peek16(p + 2);
            u32 val = peek32(p + 4);
            if (op < 1 || op > 10 || (op >= 7 && (!r->edx || port > KIRQ_WINDOW - 4 || (port & 3) ||
                                                  (op == 10 && (val & 0xFFFF) > KIRQ_WINDOW - 4)))) {
                r->eax = 87;
                return;
            }
        }
        if (r->edx && !(w = window(r->edx & ~0xFFFu))) {
            r->eax = 8;
            return;
        }
        for (u32 i = 0; i < r->ecx; i++) {
            uptr p = dpmi_sel_base((u16)r->ds) + r->esi + i * 8;
            k->ops[i].op = peek8(p);
            k->ops[i].port = peek16(p + 2);
            k->ops[i].val = peek32(p + 4);
        }
        k->mmio = w;
        k->mmio_phys = r->edx;
        k->nops = (u8)r->ecx;
        k->count = 0;
        sched_hint.irqs[irq] = 0;
        k->last_ms = vtd_ms();
        k->on = 1;
        vpicd_kernel_line(irq, 1);
        kprintf("kdrv: IRQ %u taken by a ring-3 driver\n", irq);
        r->eax = 0;
        return;
    }
    case W98RW_IRQ_RELEASE:
        if (irq < 3 || irq > 15 || !kirqs[irq].on)
            break;
        give_back(irq);
        r->eax = 0;
        return;
    case W98RW_IRQ_COUNT:
        if (irq > 15)
            break;
        r->ebx = kirqs[irq].count;
        r->ecx = kirqs[irq].last_ms;
        r->eax = 0;
        return;
    case W98RW_MAP_PHYS: {
        if (!r->ecx || r->edx > 2 || (u64)r->ebx + r->ecx > 0x100000000ull)
            break;
        u32 got = r->edx, cache = 0x18;         /* uncached: PCD and PWT */
        if (r->edx == 1)
            got = wc_range(r->ebx, r->ecx, &cache);
        else if (r->edx == 2)
            cache = 0;
        u32 lin = dpmi_map_shared(r->ebx, r->ecx, cache, 0);
        if (!lin) {
            r->eax = 8;
            return;
        }
        kprintf("kdrv: %x, %u KiB mapped at %x, %s\n", r->ebx, r->ecx >> 10, lin,
                got == 1 ? "write combining" : got == 0 ? "uncached" : "cached");
        r->ebx = lin;
        r->ecx = got;
        r->eax = 0;
        return;
    }
    case W98RW_ALLOC_DMA: {
        u32 n = (r->ecx + 4095) / 4096;
        if (!n || n > 1024)
            break;
        u32 phys = frame_alloc_aligned(n, 1, 0, r->edx ? r->edx : 0xFFFFFFFFu);
        u32 lin = phys ? dpmi_map_shared(phys, n * 4096, 0, 1) : 0;
        if (!lin) {
            if (phys)
                frame_free_contig(phys, n);
            r->eax = 8;
            return;
        }
        memset((void *)lin, 0, n * 4096);
        r->ebx = lin;
        r->ecx = phys;
        r->eax = 0;
        return;
    }
    case W98RW_UNMAP_PHYS:
        if (!dpmi_unmap_shared(r->ebx))
            break;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}

/* A DOS program takes the machine (dpmi.c): the IRQs go back to the PIC
 * and the program, and are taken again with the same acknowledge
 * programs when the desktop returns. */
static u16 held;

void kdrv_suspend(void)
{
    pcspk_client_gone();
    held = 0;
    for (u32 i = 3; i < 16; i++)
        if (kirqs[i].on) {
            held |= (u16)(1u << i);
            give_back(i);
        }
}

void kdrv_resume(void)
{
    for (u32 i = 3; i < 16; i++)
        if (held >> i & 1) {
            kirqs[i].on = 1;
            kirqs[i].last_ms = vtd_ms();
            vpicd_kernel_line(i, 1);
            kprintf("kdrv: IRQ %u taken again\n", i);
        }
    held = 0;
}

void kdrv_client_gone(void)
{
    dsound_close();
    pcspk_client_gone();
    apm_armed = 0;                  /* its power thread went with it (apm.c) */
    for (u32 i = 3; i < 16; i++)
        if (kirqs[i].on)
            give_back(i);
}
