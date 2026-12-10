/* SPDX-License-Identifier: GPL-2.0-or-later
 * VCPI 1.0 server (INT 67h AH=DEh) for a DOS program that has the machine
 * to itself, as EMM386 gives it in plain DOS (docs/VCPI.md). DOS extenders
 * that know only VCPI (Origin's JEMM in Privateer and Strike Commander,
 * old Phar Lap and Rational ones) switch the CPU into protected mode of
 * their own with it: their GDT, IDT and page tables, ring 0. While such a
 * client runs, the kernel does not: no other VM, no desktop, no kernel
 * interrupt handlers. So VCPI is there only in VM 1, with no other VM and
 * no protected-mode client in it (the desktop handed the machine over, or
 * there is no desktop), and W98RW_VCPI is not OFF. Windows 98 has no VCPI
 * in its DOS boxes at all: such programs ran in MS-DOS mode there.
 *
 * Switches. The client's page tables map the kernel's trampoline pages at
 * VCPI_TRAMP (110000h, in the copy of VM 1's first page table DE01h gives
 * it); VM 1's page table maps them there too, so the code there can load
 * either CR3 and go on (vcpisw.asm). Into the client (DE0Ch from V86 mode):
 * the kernel fills in the client's CR3, GDTR, IDTR, LDTR, TR and entry
 * and jumps to the trampoline, which loads them. Back (DE0Ch from
 * protected mode, a far call to the trampoline): it keeps the client's V86
 * frame and registers, loads the kernel's CR3, GDT and IDT and jumps to
 * vcpi_from_client, which takes the kernel stack and returns to V86 mode
 * through vcpi_back.
 *
 * Interrupts. DE0Ah gives the PIC's bases as VM 1 sees them (08h and 70h
 * unless DOS moved them): clients check that nothing moved the PIC (JEMM
 * stops with "VCPI server has reprogrammed the interrupt controller"). So
 * while the client runs the real PIC is at those bases, or where DE0Bh
 * says the client put it, and back at IRQ_BASE while V86 code runs under
 * the kernel. While the client runs, hardware interrupts go to its IDT; it
 * reflects them to V86 mode itself, where the real-mode handlers end them
 * at the PIC as usual. In V86 mode the kernel handles them as for any VM.
 * The disk's background write is waited for before each switch into the
 * client, so no kernel request waits for an interrupt the client takes.
 *
 * Memory. DE04h hands out frames of the kernel's own; the kernel keeps a
 * bitmap of them and frees them all when a client sets up again (DE01h)
 * or the machine goes back to the desktop (vcpi_reset). The client's
 * protected-mode DE03h-DE05h are served by the trampoline from a pool of
 * frames that the kernel tops up at each switch into the client. */
#include "kernel.h"

const char *vmm_getenv(const char *name);   /* vmm.c */
void ata_quiesce(void);                     /* ata.c */

#define VCPI_TRAMP 0x110000u           /* vcpisw.asm: TRAMP, to_client at +200h */
#define SEL_TSS 0x28
#define TRAMP_PAGES 2
#define POOL_MAX 1023
#define POOL_KEEP 256               /* our choice: frames the pool holds for the client */
#define RESERVE 256                 /* our choice: frames always left to the kernel */
#define MAX_FRAMES (512u * 1024 * 1024 / 4096)

struct vcpi_tdata {                 /* vcpisw.asm: D */
    u32 k_cr3;
    u16 k_gdtr[3], pad0;
    u16 k_idtr[3], pad1;
    u32 k_entry; u16 k_sel, pad2;
    u32 c_cr3;
    u16 c_gdtr[3], pad3;
    u16 c_idtr[3], pad4;
    u16 c_ldt, c_tr;
    u32 c_eip; u16 c_cs, pad5;
    u32 ebx, ecx, edx, esi, edi, ebp;
    u32 frame[9];                   /* EIP CS EFLAGS ESP SS ES DS FS GS */
} PACKED;

extern u8 vcpi_tramp[], vcpi_tramp_end[];
void vcpi_from_client(void);
u32 vcpi_kstack;                    /* vcpisw.asm */

static u32 tramp_phys[TRAMP_PAGES];
static struct vcpi_tdata *td;
static u32 *pool;                   /* count, then frames */
static u32 owned[MAX_FRAMES / 32];  /* frames the client has (or the pool) */
static u32 nowned;
static u16 pic_client[2];           /* DE0Bh: where the client says the PIC is */
u32 vcpi_switches;

static void own(u32 phys, int on)
{
    u32 f = phys >> 12;
    if (on) {
        owned[f / 32] |= 1u << (f % 32);
        nowned++;
    } else {
        owned[f / 32] &= ~(1u << (f % 32));
        nowned--;
    }
}

static int is_owned(u32 phys)
{
    u32 f = phys >> 12;
    return f < MAX_FRAMES && (owned[f / 32] >> (f % 32) & 1);
}

static int vmm_getenv_on(void)
{
    const char *e = vmm_getenv("W98RW_VCPI");
    return !(e && (e[0] | 0x20) == 'o' && (e[1] | 0x20) == 'f');
}

static int enabled(void)
{
    if (!vmm_getenv_on())
        return 0;
    return vm_cur->id == 1 && vm_count == 1 && !dpmi_vm_client(vm_cur);
}

/* the trampoline pages, in VM 1's page table at VCPI_TRAMP */
static int tramp_init(void)
{
    if (td)
        return 1;
    u32 *pt = P2V(vm_cur->pt);
    for (u32 i = 0; i < TRAMP_PAGES; i++)
        if (pt[(VCPI_TRAMP >> 12) + i] & 1) {
            kprintf("vcpi: %p is in use in VM 1\n", VCPI_TRAMP + i * 4096);
            return 0;
        }
    for (u32 i = 0; i < TRAMP_PAGES; i++)
        if (!(tramp_phys[i] = frame_alloc())) {
            while (i)
                frame_free(tramp_phys[--i]);
            return 0;
        }
    u8 *p = P2V(tramp_phys[0]);
    memset(p, 0, 4096);
    memcpy(p, vcpi_tramp, (u32)(vcpi_tramp_end - vcpi_tramp));
    td = (struct vcpi_tdata *)(p + (vcpi_tramp_end - vcpi_tramp));
    pool = P2V(tramp_phys[1]);
    memset(pool, 0, 4096);
    for (u32 i = 0; i < TRAMP_PAGES; i++) {
        pt[(VCPI_TRAMP >> 12) + i] = tramp_phys[i] | 3;   /* supervisor */
        invlpg(VCPI_TRAMP + i * 4096);
    }
    u32 cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    td->k_cr3 = cr3;
    __asm__ volatile("sgdt %0" : "=m"(td->k_gdtr));
    __asm__ volatile("sidt %0" : "=m"(td->k_idtr));
    td->k_entry = (u32)vcpi_from_client;
    td->k_sel = SEL_KCODE;
    /* vcpi_back's stack: below the V86 frame it builds at the top */
    vcpi_kstack = (tss_get_esp0() - sizeof(struct regs) - 16) & ~15u;
    return 1;
}

/* frames of a client that went away: all of them back */
void vcpi_reset(void)
{
    if (!nowned)
        return;
    u32 n = 0;
    for (u32 w = 0; w < MAX_FRAMES / 32; w++)
        while (owned[w]) {
            u32 b = (u32)__builtin_ctz(owned[w]);
            owned[w] &= owned[w] - 1;
            frame_free((w * 32 + b) << 12);
            n++;
        }
    nowned = 0;
    if (pool)
        pool[0] = 0;
    kprintf("vcpi: %u KiB of the client's memory freed\n", n * 4);
}

static u32 take(void)
{
    if (mm_free_frames() <= RESERVE)
        return 0;
    u32 f = frame_alloc();
    if (f)
        own(f, 1);
    return f;
}

/* ------------------------------------------------------ the switches */

/* V86 -> the client's protected mode (DE0Ch, ESI = its switch structure) */
/* Before the PICs move to the client's bases: the interrupts requested
 * now come in first (a moment with interrupts on, in ring 0), and what
 * VM 1 is owed goes to it (the BIOS reads the byte the mouse or keyboard
 * left in the controller, a tick is counted): its handler returns to the
 * DE0Ch call, which comes again. 1: r is that handler now. */
static int owed_first(struct regs *r)
{
    for (u32 n = 0; pic_pending() && n < 64; n++)
        __asm__ volatile("sti\n nop\n nop\n cli" ::: "memory");
    if (!vm_irq_owed())
        return 0;
    u32 cs = r->cs, eip = r->eip;
    r->eflags |= EFL_IF;            /* whatever the caller had: the switch turns them off */
    vm_deliver_pending(r);
    return r->cs != cs || r->eip != eip;
}

/* 0: not now (owed_first) */
static int to_client(struct regs *r)
{
    uptr s = r->esi;
    if ((u32)r + sizeof *r != tss_get_esp0())
        panic("vcpi: a switch from a nested V86 call");
    ata_quiesce();                  /* no disk interrupt for us while the client runs */
    if (read_cr0() & 8)
        vm_nm(r);                   /* the FPU holds VM 1's state */
    while (pool[0] < POOL_KEEP) {   /* pages for DE04h in protected mode */
        u32 f = take();
        if (!f)
            break;
        pool[1 + pool[0]++] = f;
    }
    td->c_cr3 = peek32(s);
    uptr g = peek32(s + 4), i = peek32(s + 8);
    for (u32 k = 0; k < 3; k++) {
        td->c_gdtr[k] = peek16(g + k * 2);
        td->c_idtr[k] = peek16(i + k * 2);
    }
    td->c_ldt = peek16(s + 12);
    td->c_tr = peek16(s + 14);
    td->c_eip = peek32(s + 16);
    td->c_cs = peek16(s + 20);
    td->ebx = r->ebx;
    td->ecx = r->ecx;
    td->edx = r->edx;
    td->edi = r->edi;
    td->ebp = r->ebp;
    __asm__ volatile("cli");
    if (owed_first(r))
        return 0;
    vcpi_switches++;
    pic_bases((u8)pic_client[0], (u8)pic_client[1]);
    __asm__ volatile("cli\n ljmp $0x08, $0x110200" ::: "memory");
    __builtin_unreachable();
}

/* An IRQ that came between pic_pending() and the reprogramming is lost,
 * and the keyboard controller raises no new one while its byte waits: a
 * byte that has waited KBC_STUCK_MS gets its IRQ (1, or 12 for the mouse)
 * to VM 1 again. Checked at each switch back, which comes often. */
#define KBC_STUCK_MS 20
static u32 kbc_since;

static void kbc_watch(void)
{
    u8 st = inb(0x64);
    if (!(st & 1) || st == 0xFF) {
        kbc_since = 0;
        return;
    }
    u32 now = vtd_ms() | 1;
    if (!kbc_since) {
        kbc_since = now;
        return;
    }
    if (now - kbc_since < KBC_STUCK_MS)
        return;
    kbc_since = 0;
    vm_irq_kernel(st & 0x20 ? 12 : 1);
}

/* the client's protected mode -> V86 (DE0Ch by far call): from
 * vcpi_from_client, on the kernel's stack */
NORETURN void isr_resume(struct regs *r);
NORETURN void vcpi_back(void)
{
    u16 came = pic_pending();       /* for the client: they go to VM 1 now */
    pic_bases(IRQ_BASE, IRQ_BASE + 8);
    for (u32 i = 0; i < 16; i++)
        if (came >> i & 1)
            vm_irq_kernel(i);
    kbc_watch();
    u64 d = gdt_get(SEL_TSS) & ~(2ull << 40);      /* our TSS, not busy */
    gdt_set(SEL_TSS >> 3, d);
    __asm__ volatile("ltr %w0" :: "r"(SEL_TSS));
    __asm__ volatile("lldt %w0" :: "r"(SEL_LDT));
    struct regs *r = (struct regs *)(tss_get_esp0() - sizeof *r);
    memset(r, 0, sizeof *r);
    r->ebx = td->ebx;
    r->ecx = td->ecx;
    r->edx = td->edx;
    r->esi = td->esi;
    r->edi = td->edi;
    r->ebp = td->ebp;
    r->eip = td->frame[0] & 0xFFFF;
    r->cs = td->frame[1] & 0xFFFF;
    r->eflags = (td->frame[2] & ~(EFL_IOPL3 | 0x4000u)) | EFL_VM | EFL_IOPL3 | 2;
    r->esp = td->frame[3] & 0xFFFF;
    r->ss = td->frame[4] & 0xFFFF;
    r->v86_es = td->frame[5] & 0xFFFF;
    r->v86_ds = td->frame[6] & 0xFFFF;
    r->v86_fs = td->frame[7] & 0xFFFF;
    r->v86_gs = td->frame[8] & 0xFFFF;
    r->ds = r->es = r->fs = r->gs = SEL_KDATA;
    while (pool[0] > 2 * POOL_KEEP) {  /* what the client gave back */
        u32 f = pool[pool[0]--];
        if (is_owned(f)) {
            own(f, 0);
            frame_free(f);
        }
    }
    vm_frame = r;
    vm_deliver_pending(r);
    isr_resume(r);
}

/* ------------------------------------------------------ INT 67h AH=DEh */

/* the EMS error code, 0 for success; 0xFF: answered (a switch) */
u8 vcpi_call(struct regs *r)
{
    u8 al = (u8)r->eax;
    uptr esdi = ((r->v86_es & 0xFFFF) << 4) + (r->edi & 0xFFFF);
    if (!enabled()) {
        if (al == 0 && vm_cur->dosbox && vm_cur->id != 1 && !vm_cur->vcpi_no && vmm_getenv_on()) {
            vm_wants_vcpi(r);       /* a DOS window: it asks the user */
            return 0xFF;
        }
        if (al == 0)
            kprintf("vcpi: a program asks for VCPI where there is none (VM %u)\n", vm_cur->id);
        return 0x84;
    }
    switch (al) {
    case 0x00:                      /* presence */
        if (!tramp_init())
            return 0x84;
        if (!pic_client[0]) {
            pic_client[0] = vm_cur->vbase[0];
            pic_client[1] = vm_cur->vbase[1];
        }
        SET16(r->ebx, 0x0100);
        return 0;
    case 0x01: {                    /* protected-mode interface */
        if (!tramp_init())
            return 0x84;
        vcpi_reset();               /* a client sets up: an old one's pages go */
        pic_client[0] = vm_cur->vbase[0];
        pic_client[1] = vm_cur->vbase[1];
        u32 *pt = P2V(vm_cur->pt);
        u32 n = (VCPI_TRAMP >> 12) + TRAMP_PAGES;
        for (u32 k = 0; k < n; k++)
            poke32(esdi + k * 4, pt[k] & (k < (VCPI_TRAMP >> 12) ? 0xFFFFF007u : 0xFFFFF003u));
        SET16(r->edi, (r->edi & 0xFFFF) + n * 4);
        uptr gd = ((r->v86_ds & 0xFFFF) << 4) + (r->esi & 0xFFFF);
        u64 code = seg_desc(VCPI_TRAMP, TRAMP_PAGES * 4096 - 1, 0x9A, 0x4);
        u64 data = seg_desc(VCPI_TRAMP, TRAMP_PAGES * 4096 - 1, 0x92, 0x4);
        poke32(gd, (u32)code); poke32(gd + 4, (u32)(code >> 32));
        poke32(gd + 8, (u32)data); poke32(gd + 12, (u32)(data >> 32));
        poke32(gd + 16, (u32)data); poke32(gd + 20, (u32)(data >> 32));
        r->ebx = 0;                 /* the entry: offset 0 of the code segment */
        kprintf("vcpi: a client sets up\n");
        return 0;
    }
    case 0x02:                      /* highest physical page */
        r->edx = (mm_top_frame() - 1) << 12;
        return 0;
    case 0x03:                      /* free pages */
        r->edx = (mm_free_frames() > RESERVE ? mm_free_frames() - RESERVE : 0) + (pool ? pool[0] : 0);
        return 0;
    case 0x04: {                    /* allocate a page */
        u32 f = pool && pool[0] ? pool[pool[0]--] : take();
        if (!f)
            return 0x88;
        r->edx = f;
        return 0;
    }
    case 0x05:                      /* free a page */
        if (!is_owned(r->edx & ~0xFFFu))
            return 0x8A;
        own(r->edx & ~0xFFFu, 0);
        frame_free(r->edx & ~0xFFFu);
        return 0;
    case 0x06: {                    /* physical address of a page in the first megabyte */
        u32 p = r->ecx & 0xFFFF;
        if (p >= 0x110)
            return 0x8B;
        r->edx = ((u32 *)P2V(vm_cur->pt))[p] & ~0xFFFu;
        return 0;
    }
    case 0x07:                      /* CR0 */
        r->ebx = read_cr0();
        return 0;
    case 0x08: {                    /* debug registers */
        u32 d[8] = {0};
        __asm__ volatile("mov %%dr0, %0" : "=r"(d[0]));
        __asm__ volatile("mov %%dr1, %0" : "=r"(d[1]));
        __asm__ volatile("mov %%dr2, %0" : "=r"(d[2]));
        __asm__ volatile("mov %%dr3, %0" : "=r"(d[3]));
        __asm__ volatile("mov %%dr6, %0" : "=r"(d[6]));
        __asm__ volatile("mov %%dr7, %0" : "=r"(d[7]));
        for (u32 k = 0; k < 8; k++)
            poke32(esdi + k * 4, d[k]);
        return 0;
    }
    case 0x09:                      /* the debug registers are the kernel's: kept */
        return 0;
    case 0x0A:                      /* the PIC's vectors */
        SET16(r->ebx, pic_client[0]);
        SET16(r->ecx, pic_client[1]);
        return 0;
    case 0x0B:                      /* the client moves the PIC */
        pic_client[0] = (u16)(r->ebx & 0xF8);
        pic_client[1] = (u16)(r->ecx & 0xF8);
        kprintf("vcpi: the client puts the PIC at %x, %x\n", pic_client[0], pic_client[1]);
        return 0;
    case 0x0C:                      /* into protected mode */
        if (!td || r->esi + 24 > 0x110000u)
            return 0x8F;
        to_client(r);
        return 0xFF;              /* switched, or VM 1's handler first */
    }
    return 0x8F;
}
