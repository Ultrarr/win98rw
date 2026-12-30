/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual machines: the part of the 9x VMM that runs several DOS boxes.
 *
 * Memory. VM 1 is the DOS that loaded us, identity mapped. A new VM is a
 * copy of its parent from the caller's memory block up to the top of
 * conventional memory, as WIN386 treats the memory below WIN.COM: the DOS
 * kernel, drivers and TSRs below that point are global (the same frames in
 * every VM), the rest is private. Free blocks below that point are marked
 * used, so two VMs never allocate the same global memory. A small set of
 * instance data (the IVT, the keyboard and video parts of the BIOS data
 * area, DOS's per-task swappable data and the current directories) is
 * swapped on every VM switch, as DOSMGR does.
 *
 * DOS sharing. DOS is not reentrant, so only one VM may be inside it. A VM
 * calling INT 21h while another VM is in DOS waits (VM_BLOCKED). A VM that
 * waits in DOS for console input calls INT 28h; DOS allows other DOS calls
 * at that point (TSRs use it), so we park the VM there (VM_PARKED) while a
 * blocked VM runs its call, except for the console functions 01h-0Ch,
 * whose stack the parked VM is using.
 *
 * Scheduling. Round robin on the timer, 20 ms per slice (a VxD may change it), never while
 * a VM is inside a hardware interrupt handler. HLT, INT 2Fh AX=1680h and
 * waiting for DOS give the CPU away early.
 *
 * Screen and keyboard (VDD/VKD). One VM has the focus: it owns the real
 * text screen and gets the keys. The others write to shadow copies of the
 * text video memory and their CRTC writes are kept for later. Ctrl+Alt+F1
 * .. F8 move the focus to VM 1..8, between text-mode VMs. With several
 * VMs a VM in V86 mode reads port 60h from its own queue of bytes; one
 * in protected mode reads the controller itself. A key must never stay
 * unread in the controller, which raises no IRQ 1 for the next key until
 * then: the keyboard would be dead (kbd_fetch, kbd_watch).
 *
 * DOS windows. A GUI registers as the display owner (AL=09h). The DOS VMs
 * it creates start in windows (dosbox): they run in the background on
 * their shadow text memory; the GUI reads their screens (AL=06h) and
 * feeds them keys (AL=07h). AL=08h puts a VM full screen or back into its window. Alt+
 * Enter in a full-screen DOS VM gives the screen back to the GUI. A
 * windowed VM that sets a standard VGA graphics mode gets a virtual VGA
 * and stays in its window (vvga.c); one that sets another graphics mode
 * waits until the GUI has made it full screen. The GUI learns about all this from its events (AL=0Ah)
 * and sets its own video mode again when the screen comes back, as the
 * display driver does in 9x. Its frame buffer is mapped to a scratch page
 * meanwhile, so late drawing cannot spoil a DOS screen.
 *
 * API: INT 2Fh AH=D9h, see vm_int2f. */
#include "kernel.h"
#include "usb.h"
#include "pccard.h"
#include "bootinfo.h"
#include "kfs.h"
#include "ios.h"
#include "ifs.h"

struct vm vms[MAX_VMS];
struct vm *vm_cur, *vm_focus;
u32 vm_count;

static u32 slice_ms = 20;           /* Set_Time_Slice_Granularity */
#define SLICE (slice_ms * 11932 / 10)   /* the same in PIT counts */
u32 vm_slice_ms(void) { return slice_ms; }
void vm_set_slice_ms(u32 ms) { slice_ms = ms < 1 ? 1 : ms > 1000 ? 1000 : ms; }
/* Instance data: the IVT, BIOS bytes, DOS's swappable data area and its
 * current directory structures (88 bytes a drive, 2288 with LASTDRIVE=Z) */
#define INST_PAGES 2
#define INST_MAX (INST_PAGES * 4096)
static s32 slice_used;              /* below 0: a slice made longer */
static u32 switched_at;             /* vtd_ms() of the last VM switch */
static u8 tick_before;              /* the tick that waits is of the VM before this one */
static u8 ticks_skipped;            /* so many in a row were not counted */
#define LONG_CALL 5                 /* ms */
int vm_trace;                         /* log every VM switch */
static u32 scratch;                 /* background VMs' graphics memory */
static struct vm *fpu_owner;
static int fpu_present;

static uptr lin(u32 seg, u32 off) { return (seg << 4) + (off & 0xFFFF); }
static void *low(uptr a) { LAUNDER(a); return (void *)a; }

/* ------------------------------------------------------- instance data */

#define INST_ITEMS 16
static struct { uptr lin; u32 len; } inst[INST_ITEMS];
static u8 text_ext[5];              /* 4B9h-4BDh in text mode, see inst_init */
static u32 ninst, inst_len;
static uptr sda_lin, lol_lin;

static void inst_add(uptr a, u32 len)
{
    if (ninst < INST_ITEMS && inst_len + len <= INST_MAX) {
        inst[ninst].lin = a;
        inst[ninst++].len = len;
        inst_len += len;
    } else {
        /* shared by all VMs: one VM's change shows in the others */
        kprintf("vm: no room for %u bytes of instance data at %x\n", len, a);
    }
}

/* A VxD's instanced global V86 data (vmm.c, GVDAInstance): VM 1 is the
 * only VM while VxDs initialise, so the others start from its copy. */
void vm_add_instance(uptr a, u32 len)
{
    if (vm_count == 1)
        inst_add(a, len);
    else
        kprintf("vm: instance data at %x asked for with %u VMs, shared\n", a, vm_count);
}

static INIT void inst_init(void)
{
    inst_add(0x000, 0x400);         /* interrupt vectors */
    inst_add(0x417, 0x27);          /* keyboard flags and buffer */
    inst_add(0x449, 0x1E);          /* video mode, cursor, CRTC base */
    inst_add(0x46C, 0x05);          /* timer ticks: each VM's BIOS counts its own */
    inst_add(0x480, 0x0B);          /* keyboard buffer bounds, EGA info */
    inst_add(0x496, 0x02);          /* enhanced keyboard flags */
    inst_add(0x4A8, 0x04);          /* video save pointer */
    /* SeaVGABIOS keeps its own mode state here (flags, VBE mode, mode
     * table entry) and its teletype goes by it, not by 449h; other video
     * BIOSes leave these bytes alone. Saved while DOS is in text mode, for
     * DOS windows made by a GUI in a graphics mode (text_reset). */
    inst_add(0x4B9, 0x05);
    if (peek8(0x449) <= 3 || peek8(0x449) == 7)
        for (u32 i = 0; i < 5; i++)
            text_ext[i] = peek8(0x4B9 + i);
    if (boot.sda_seg) {
        /* The whole swappable data area, with DOS's own stacks: a VM parked
         * inside DOS keeps its DOS call while another VM makes its own.
         * FreeDOS reports its whole data segment as the in-DOS part; its
         * SDA proper ends at 7D8h (the DOS 4 layout plus FAT32 fields). */
        u32 n = boot.sda_indos;
        if (n < boot.sda_always || n > 0x800)
            n = boot.sda_always <= 0x7D8 ? 0x7D8 : boot.sda_always;
        sda_lin = lin(boot.sda_seg, boot.sda_off);
        inst_add(sda_lin, n);
        /* FreeDOS keeps the memory allocation strategy (INT 21h AX=5801h)
         * 1Eh bytes before the SDA: each VM has its own, as each has its
         * own upper memory link state (below) */
        inst_add(sda_lin - 0x1E, 1);
    }
    if (boot.lol_seg) {
        lol_lin = lin(boot.lol_seg, boot.lol_off);
        u16 co = peek16(lol_lin + 0x16), cs = peek16(lol_lin + 0x18);
        u8 n = peek8(lol_lin + 0x21);
        if (cs && n && n <= 26)
            inst_add(lin(cs, co), n * 0x58u);   /* current directories */
        inst_add(lol_lin + 0x63, 1);    /* upper memory blocks linked (AX=5803h) */
    }
}

static void inst_save(struct vm *v)
{
    u8 *p = v->inst;
    for (u32 i = 0; i < ninst; i++) {
        memcpy(p, low(inst[i].lin), inst[i].len);
        p += inst[i].len;
    }
}

static void inst_load(struct vm *v)
{
    const u8 *p = v->inst;
    for (u32 i = 0; i < ninst; i++) {
        memcpy(low(inst[i].lin), p, inst[i].len);
        p += inst[i].len;
    }
}

/* An instance byte of any VM, running or not. */
static u8 *inst_ptr(struct vm *v, uptr a)
{
    if (v == vm_cur || !v->inst)
        return low(a);
    u32 o = 0;
    for (u32 i = 0; i < ninst; i++) {
        if (a >= inst[i].lin && a < inst[i].lin + inst[i].len)
            return v->inst + o + (a - inst[i].lin);
        o += inst[i].len;
    }
    return low(a);
}

static int in_dos(struct vm *v)
{
    if (!sda_lin)
        return 0;
    u8 *p = inst_ptr(v, sda_lin);
    return p[0] || p[1];            /* ErrorMode, InDOS */
}

/* ------------------------------------------------------------ helpers */

void vm_inst_mod16(uptr a, u16 clear, u16 set)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vms[i].state != VM_FREE) {
            u8 *p = inst_ptr(&vms[i], a);
            u16 w = (u16)((p[0] | p[1] << 8) & ~clear) | set;
            p[0] = (u8)w;
            p[1] = (u8)(w >> 8);
        }
}

void vm_inst_put(uptr a, const void *src, u32 n)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vms[i].state != VM_FREE)
            for (u32 k = 0; k < n; k++)
                *inst_ptr(&vms[i], a + k) = ((const u8 *)src)[k];
}

int vm_any_in_dos(void)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vms[i].state != VM_FREE && in_dos(&vms[i]))
            return 1;
    return 0;
}


void vm_map_low_all(uptr a, u32 phys)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vms[i].state != VM_FREE)
            ((u32 *)P2V(vms[i].pt))[a >> 12] = (phys & ~0xFFFu) | 7;
    invlpg(a);
}

/* The running VM's registers (set on every entry from V86 or ring 3). */
struct regs *vm_frame;

/* Inside the ROM BIOS (code or stack at C0000h and up)? BIOS code is not
 * reentrant: SeaBIOS, for one, runs its interrupt handlers on one shared
 * stack in the D-segment, so a second VM entering the BIOS would overwrite
 * the frames of a VM preempted there. */
static int in_bios(const struct regs *r)
{
    if (!r || !(r->eflags & EFL_VM))
        return 0;
    uptr ip = (r->cs << 4) + (r->eip & 0xFFFF), sp = (r->ss << 4) + (r->esp & 0xFFFF);
    /* upper memory blocks and the EMS page frame are RAM of the VM's own */
    return (ip >= 0xC0000 && ip < 0x100000 && !ems_ram_page(ip)) ||
           (sp >= 0xC0000 && sp < 0x100000 && !ems_ram_page(sp));
}

/* INT 2Fh AX=1681h holds the VM switch at most this long (our choice) */
#define CRIT_MAX_MS 2000

/* May the running VM be switched out now? Not while a hardware interrupt
 * handler (other than own_irq's) is still running, nor inside the BIOS. */
static int vm_switchable(u32 own_irq)
{
    if (in_bios(vm_frame) || vmm_nesting())
        return 0;
    if (vm_cur && vm_cur->crit && vm_count > 1) {
        if (vtd_ms() - vm_cur->crit_at < CRIT_MAX_MS)
            return 0;
        /* our safety limit: a program that never ends its critical
         * section must not stop every other VM for good */
        kprintf("vm: VM %u held a critical section (INT 2Fh 1681h) for %u ms: ended\n",
                vm_cur->id, CRIT_MAX_MS);
        vm_cur->crit = 0;
    }
    outb(0x20, 0x0B);
    u8 m = inb(0x20);
    outb(0x20, 0x0A);
    outb(0xA0, 0x0B);
    u8 s = inb(0xA0);
    outb(0xA0, 0x0A);
    if (own_irq < 8) {
        m &= (u8)~(1u << own_irq);
    } else if (own_irq < 16) {
        s &= (u8)~(1u << (own_irq - 8));
        m &= ~4u;
    }
    return !m && !s;
}

void vm_raise(struct regs *r, u32 irq)
{
    if (!(r->eflags & EFL_VM))
        dpmi_irq(r, vpic_vector(irq));
    else if (!dpmi_rm_irq(r, vpic_vector(irq)))
        v86_reflect(r, vpic_vector(irq));
}

static u16 held;                    /* global IRQs that came while ring 0 waited */
static u8 kbd_lose_next;            /* test hook, AL=0Dh */
static int kbd_fetch(struct vm *f);
/* a byte from the keyboard, not the mouse, waits in the controller */
static int kbd_byte(void) { return (inb(0x64) & 0x21) == 0x01; }
static void kq_push(struct vm *f, u8 b);
static void kbd_watch(void);

/* May a tick go to VM v now, in V86 mode? A handler that ends the interrupt
 * at the PIC before it is done can be interrupted by the next tick. If it
 * needs longer than the timer's period every time (Flashback draws in its
 * handler, 400 times a second, and planar video memory in a window is slow),
 * each tick would come inside the one before until the stack is full. As
 * with VTD in 9x, the next one then waits for the handler's IRET; we let
 * a few in first, for a fast sample player under slow music. A handler that
 * never returns is forgotten after a BIOS tick's time. */
#define TICKS_IN 4
static int tick_room(const struct regs *r, struct vm *v, int take)
{
    u32 now = vtd_ms_seen(), sp = r->esp & 0xFFFF;
    if (!(r->eflags & EFL_VM))
        return 1;
    for (u32 i = 0; i < TICKS_IN; i++) {
        u32 at = v->tick_in[i].at;
        if (at && now - at <= 55 && !(v->tick_in[i].ss == (u16)r->ss && v->tick_in[i].sp <= sp))
            continue;               /* still in it */
        if (take) {
            v->tick_in[i].ss = (u16)r->ss;
            v->tick_in[i].sp = sp;
            v->tick_in[i].at = now | 1;
        }
        return 1;
    }
    return 0;
}

static void raise_tick(struct regs *r, struct vm *v, int at_pic)
{
    tick_room(r, v, 1);
    v->tick_isr = !dpmi_direct(r) ? (u8)(at_pic ? 2 : 1) : 0;
    v->tick_at = vtd_ms();
    v->tick_last = 1;
    vm_raise(r, 0);
}

static u32 most_urgent(u16 lines)   /* 16: none */
{
    u32 best = 16;
    for (u32 i = 0; i < 16; i++)
        if ((lines >> i & 1) && (best == 16 || vpic_prio(i) < vpic_prio(best)))
            best = i;
    return best;
}

u16 vm_in_service(const struct vm *v)
{
    return (u16)(v->visr | (v->tick_isr ? 1 : 0) | (v->kbd_isr ? 2 : 0));
}

u16 vm_requested(const struct vm *v)
{
    return (u16)(v->virr | (v->tick_pending ? 1 : 0) | (v->kbd_pending ? 2 : 0));
}

/* the lines in service at VM v's virtual PIC, the cascade apart */
static u16 in_service(const struct vm *v)
{
    return vm_in_service(v) & (u16)~4u;
}

/* The lines of VM v that its virtual PIC could deliver now: requested,
 * unmasked and more urgent than every line in service (8259 nested mode,
 * docs/cleanroom/vxd-services.md section 10). */
static u16 deliverable(struct vm *v)
{
    u16 ready = vpicd_ready(v), isr = in_service(v);
    if (v->tick_pending && !v->tick_isr && !(v->vimr & 1))
        ready |= 1;
    if (v->kbd_pending && !v->kbd_isr && !(v->vimr & 2))
        ready |= 2;
    if (!ready || !isr)
        return ready;               /* nothing to hold back */
    u32 top = most_urgent(isr);
    for (u32 i = 0; i < 16; i++)
        if (vpic_prio(i) >= vpic_prio(top))
            ready &= (u16)~(1u << i);
    return ready;
}

/* Whether VM v has a line in service, at its virtual PIC, that is more
 * urgent than `irq` (a real 8259 would hold irq back until its EOI). */
int vm_busy_above(struct vm *v, u32 irq)
{
    u32 top = most_urgent(in_service(v));
    return top < 16 && vpic_prio(top) < vpic_prio(irq);
}

/* VCPI (vcpi.c): does VM 1 owe its programs an interrupt before the
 * client takes the machine? Lines held at the real PIC, or requested at
 * the virtual one, would wait there (the device unanswered) for as long
 * as the client runs. */
int vm_irq_owed(void)
{
    return held || deliverable(vm_cur);
}

/* Virtual interrupts that wait for the VM to enable interrupts: one per
 * call, the most urgent deliverable line. Missed timer ticks are owed one
 * at a time: after a tick the other lines go first (our choice), so a VM
 * that collected ticks while it did not run still gets its keyboard and
 * its devices' IRQs. */
void vm_deliver_pending(struct regs *r)
{
    struct vm *v = vm_cur;
    if (!held && !v->virr && !v->tick_pending && !v->kbd_pending) {
        if (v->ms.nq && dpmi_vif(r))
            vmouse_deliver(r);      /* the DOS mouse's event handler */
        return;                     /* the common case: nothing requested */
    }
    if (!dpmi_vif(r))
        return;
    if (held) {                     /* already in service at the real PIC */
        u32 irq = most_urgent(held);
        held &= (u16)~(1u << irq);
        vm_raise(r, irq);
        return;
    }
    u16 lines = deliverable(v);
    if ((lines & 1) && !tick_room(r, v, 0))
        lines &= (u16)~1u;
    if (!lines)
        return;
    u32 best = most_urgent(lines);
    if (best == 0 && v->tick_last && (lines & ~1u))
        best = most_urgent(lines & ~1u);
    if (best == 0) {
        v->tick_pending--;
        raise_tick(r, v, 0);
        return;
    }
    v->tick_last = 0;
    if (best == 1) {
        v->kbd_pending = 0;
        /* A key that came while the focused VM ran in protected mode, or
         * while it could not take it, is still in the keyboard controller.
         * In V86 mode the VM reads port 60h from its queue, so the byte
         * goes there now: left in the controller it would stop the
         * keyboard for good (no new IRQ 1 until the byte is read). */
        if (vm_count > 1 && !v->kq_n && !dpmi_direct(r) && (v != vm_focus || !kbd_fetch(v)))
            return;
        if (!v->kq_n && (vm_count == 1 || dpmi_direct(r)) && !kbd_byte())
            return;                 /* the VM polled the byte meanwhile */
        /* a client that writes its EOI straight to the PIC: ended now, as
         * nothing would tell us (raise_tick does the same) */
        v->kbd_isr = !dpmi_direct(r);
        vm_raise(r, 1);
        return;
    }
    vpicd_simulate(r, best);
}

/* --------------------------------------------------- I/O trap policy */

static void kbd_traps(int on);
static void vga_traps(int how);
static int vga_how(void);

static void apply_traps(void)
{
    kbd_traps(vm_count > 1);
    vga_traps(vga_how());
    vdmad_trap(vm_cur->id != 1);
    vmm_io_traps(vm_cur);           /* ports VxDs trap per VM (local trapping) */
    sndarb_traps(vm_cur);           /* the sound card: direct for the VM that has it */
}

/* ----------------------------------------------------------- the EBDA
 * The extended BIOS data area sits at the top of conventional memory, in
 * the page that also holds the end of DOS's memory, which each VM has a
 * private copy of. The EBDA itself is the BIOS's (PS/2 mouse state and
 * the like) and must look the same in every VM, so its bytes go from the
 * VM that ran to the VM that runs next on every switch; the rest of the
 * page stays private (docs/cleanroom/vxd-services.md, section 9). The
 * kernel never calls the BIOS on behalf of a VM other than the running
 * one, so the switch is the only place that needs the copy. */
static uptr ebda_lin;
static u32 ebda_len;

static INIT void ebda_init(void)
{
    uptr a = (uptr)peek16(0x40E) << 4;
    u32 kb = a ? peek8(a) : 0;
    if (a < 0x80000 || a >= 0xA0000 || !kb)
        return;                     /* none, or not where the BIOS puts one */
    ebda_lin = a;
    ebda_len = kb * 1024u;
    if (ebda_lin + ebda_len > 0xA0000)
        ebda_len = 0xA0000 - ebda_lin;
    kprintf("vm: EBDA at %p, %u KiB\n", ebda_lin, kb);
}

static u32 phys_in(const struct vm *v, uptr a)
{
    return ((const u32 *)P2V(v->pt))[a >> 12] & ~0xFFFu;
}

static void ebda_carry(const struct vm *from, const struct vm *to)
{
    for (uptr a = ebda_lin; a < ebda_lin + ebda_len;) {
        u32 n = 4096 - (a & 0xFFF);
        if (n > ebda_lin + ebda_len - a)
            n = ebda_lin + ebda_len - a;
        u32 src = phys_in(from, a), dst = phys_in(to, a);
        if (src != dst)
            memcpy((u8 *)P2V(dst) + (a & 0xFFF), (const u8 *)P2V(src) + (a & 0xFFF), n);
        a += n;
    }
}

/* ---------------------------------------------------------- switching */

static void close_programs(struct regs *r);

static void vm_switch(struct regs *r, struct vm *next)
{
    struct vm *v = vm_cur;
    if (next == v)
        return;
    if (vm_trace)
        kprintf("vm: %u(%u) -> %u(%u) at %x:%x\n", v->id, v->state, next->id, next->state, next->regs.cs, next->regs.eip);
    v->regs = *r;
    v->computes = slice_used >= (s32)SLICE;
    inst_save(v);
    ebda_carry(v, next);
    vm_cur = next;
    mm_set_vm_pt(next->pt);
    dpmi_vm_switch(next);           /* its DPMI client's descriptors and memory */
    inst_load(next);
    *r = next->regs;
    int parked = next->state == VM_PARKED;
    next->state = VM_READY;
    slice_used = -next->slice_adj;
    u32 now = vtd_ms();
    tick_before = now - switched_at >= LONG_CALL && (pic_pending() & 1);
    switched_at = now;
    next->slice_adj = 0;
    if (fpu_present)
        write_cr0(read_cr0() | 8);  /* TS: the FPU follows on first use */
    apply_traps();
    if (next->close_req == 1 && (parked || !in_dos(next))) {   /* it gave way where it can end */
        close_programs(r);
        return;
    }
    vm_deliver_pending(r);
}

/* May VM v enter DOS now? Not while another VM is inside
 * DOS, unless that VM is parked in DOS's idle loop. */
static int gate_open(struct vm *v)
{
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w == v || !vm_alive(w) || !in_dos(w))
            continue;
        if (w->state != VM_PARKED)
            return 0;
    }
    return 1;
}

static int eligible(struct vm *v)
{
    if ((v->wants_full && v != vm_focus) || v->suspended)
        return 0;
    if (v->fg_only && v != vm_focus && !v->dosbox && !v->crit && !in_dos(v))
        return 0;                   /* a VxD took its VMStat_Background away */
    if (v->io_wait) {
        /* waits for the disk: until a background request ends (or, for
         * the Win32 programs' VM, one of their other threads can run) */
        if (kio_gen == v->io_gen && !(v->io_wait == 2 && dpmi_host0_ready()))
            return 0;
        v->io_wait = 0;
    }
    if ((v->wx_state == 1 || v->wx_state == 2) && !v->close_req)
        return 0;                   /* starting a Windows program (winexec.c) */
    if (v->std_wait && !v->close_req)
        return 0;                   /* the process that runs its program has something to do (dosstd.c) */
    switch (v->state) {
    case VM_READY:
        return 1;
    case VM_BLOCKED:
        return gate_open(v);
    case VM_PARKED:
        if (!gate_open(v))
            return 0;
        for (u32 i = 0; i < MAX_VMS; i++)
            if (vms[i].state == VM_BLOCKED && gate_open(&vms[i]))
                return 0;           /* let the waiting VM use DOS first */
        return 1;
    }
    return 0;
}

/* The focused VM (or a DOS window) has keys waiting: it should run soon. */
static int urgent(struct vm *w)
{
    return (w == vm_focus || w->dosbox) && (w->kq_n || w->kbd_pending || w->ms.nq);
}

struct vm *vm_wake_next;

/* Adjust_Execution_Time: at most a second either way (our choice) */
void vm_adjust_slice(struct vm *v, s32 ms)
{
    s32 n = (ms < -1000 ? -1000 : ms > 1000 ? 1000 : ms) * 11932 / 10;
    if (v == vm_cur)
        slice_used -= n;
    else
        v->slice_adj = n;
}

void vm_end_slice(void) { slice_used = (s32)SLICE; }

static struct vm *pick_next(void)
{
    struct vm *w = vm_wake_next;
    vm_wake_next = NULL;
    if (w && w != vm_cur && eligible(w))
        return w;
    u32 c = (u32)(vm_cur - vms);
    for (u32 n = 1; n <= MAX_VMS; n++) {
        struct vm *v = &vms[(c + n) % MAX_VMS];
        if (v != vm_cur && eligible(v))
            return v;
    }
    return NULL;
}

void vm_yield(struct regs *r)
{
    if (vmm_idle_procs)
        vmm_idle();
    if (vm_count < 2 || !vm_switchable(0xFF))
        return;
    struct vm *n = pick_next();
    if (n)
        vm_switch(r, n);
}

/* kio.c: the running VM waits for the disk (gen: kio_gen then): another
 * VM runs, and this one's registers go back to its call (rewind bytes,
 * EAX as made). threads: the call is a Win32 thread's (VM 1 may run as
 * soon as another of its threads can). 0 if no other VM can run now. */
int vm_io_block(struct regs *r, u32 gen, u32 rewind, u32 eax, int threads)
{
    struct vm *v = vm_cur;
    if (vm_count < 2 || !vm_switchable(0xFF))
        return 0;
    v->io_wait = (u8)(threads ? 2 : 1);
    v->io_gen = gen;
    struct vm *n = pick_next();
    if (!n) {
        v->io_wait = 0;
        return 0;
    }
    r->eip -= rewind;
    r->eax = eax;
    vm_switch(r, n);
    return 1;
}

/* kio.c, at the drive's interrupt: a VM whose wait for the disk ended
 * runs now, if the running one may be switched out. So does VM 1 when a
 * Win32 thread's wait ended: the others were idle and gave the time away
 * (INT 2Fh 1680h), and a DOS window at its prompt takes a whole slice. */
void vm_io_wake(struct regs *r)
{
    if (vm_count < 2 || !vm_switchable(0xFF))
        return;
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w != vm_cur && (w->io_wait ? kio_due(w->io_gen) : !i && dpmi_host0_io_done()) && eligible(w)) {
            struct vm *v = vm_cur;
            u8 computes = v->computes;
            vm_switch(r, w);
            v->computes |= computes;    /* cut short by the drive */
            if (!i)
                dpmi_io_wake(r);        /* that thread, not the idle one */
            return;
        }
    }
}

/* kfsdos.c, as dpmi_peer_computes: another VM uses all the time it gets */
int vm_peer_computes(void)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (&vms[i] != vm_cur && vms[i].computes && eligible(&vms[i]))
            return 1;
    return 0;
}

/* vm_dos_gate with no other VM to run: a VM inside DOS that waits for
 * the disk (kio.c) is not eligible until its read ends, but v must not
 * enter DOS before it has left: the kernel waits for that read here (as it
 * waited for the disk before) and that VM goes on. NULL if there is none. */
static struct vm *io_holder(struct vm *v)
{
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w == v || !vm_alive(w) || !w->io_wait || !in_dos(w))
            continue;
        u32 t0 = vtd_ms();
        while (kio_gen == w->io_gen && vtd_ms() - t0 < 15000) {
            ata_waiting++;
            __asm__ volatile("sti; hlt; cli" ::: "memory");
            ata_waiting--;
            ata_watch();
        }
        w->io_wait = 0;
        return w;
    }
    return NULL;
}

/* INT 21h or another DOS entry: 1 if the VM has to wait; then r is another
 * VM. rewind = bytes to step back so the VM retries the call. */
COLD int vm_dos_gate(struct regs *r, u32 rewind)
{
    struct vm *v = vm_cur;
    if (vm_count < 2 || in_dos(v) || !vm_switchable(0xFF))
        return 0;
    if (gate_open(v)) {
        /* A VM parked inside DOS can only go on while no other VM is in
         * DOS. One that keeps calling DOS hands over here, outside DOS,
         * once its slice is used up. */
        for (u32 i = 0; i < MAX_VMS; i++) {
            struct vm *w = &vms[i];
            if (w != v && w->state == VM_PARKED && eligible(w) &&
                (slice_used >= (s32)SLICE || urgent(w))) {
                v->state = VM_BLOCKED;
                r->eip -= rewind;
                vm_switch(r, w);
                return 1;
            }
        }
        return 0;
    }
    v->state = VM_BLOCKED;
    struct vm *n = pick_next();
    if (!n)
        n = io_holder(v);           /* DOS's owner waits for the disk: it goes on first */
    if (!n) {
        v->state = VM_READY;
        return 0;
    }
    r->eip -= rewind;
    vm_switch(r, n);
    return 1;
}

/* INT 28h from DOS's idle loop: park there if another VM wants DOS. The
 * INT 28h itself is reflected first, so the parked VM goes on from the
 * idle callback when it runs again. A VM that only waits in DOS's idle
 * loop too (another console reader) gets its turn after a while. A VM that
 * has work of its own runs at once: a DOS window at its prompt has nothing
 * to do with a time slice, and a Win32 program that gives time away
 * between steps (PeekMessage in a copy loop) would lose 50 ms each time. */
int vm_int28(struct regs *r)
{
    struct vm *v = vm_cur;
    if (vm_count < 2 || !in_dos(v) || !vm_switchable(0xFF))
        return 0;
    struct vm *to = NULL;
    v->state = VM_PARKED;
    for (u32 i = 0; i < MAX_VMS && !to; i++) {
        struct vm *w = &vms[i];
        if (w == v || !eligible(w))
            continue;
        if (w->state == VM_BLOCKED ||
            (w->state == VM_PARKED && (slice_used >= (s32)SLICE / 4 || urgent(w) || v != vm_focus)))
            to = w;
    }
    for (u32 i = 0; i < MAX_VMS && !to && !v->kq_n; i++)
        if (&vms[i] != v && vms[i].state == VM_READY && eligible(&vms[i]))
            to = &vms[i];
    if (!to) {
        v->state = VM_READY;
        return 0;
    }
    r->eip = (u16)(r->eip + 2);
    v86_reflect(r, 0x28);
    vm_switch(r, to);
    return 1;
}

/* INT 16h AH=00h/10h with an empty keyboard buffer: the VM waits for a
 * key. The BIOS would loop on HLT inside the call, which we cannot tell
 * from a wait for the disk; instead the VM retries the INT until a key is
 * there, and meanwhile other VMs run. A VM that waits for a key inside DOS
 * (a console read) is at a safe point for DOS, like at INT 28h, so it
 * parks there when another VM wants DOS.
 * AH=01h/11h (is there a key?) with an empty buffer: a background VM
 * that polls outside DOS is idle, so the others go first, once for each
 * poll: then it hears "no key" and goes on (Flashback empties the buffer
 * this way before its first picture). Keys queued for a VM (a DOS
 * window's) go in before either call, as an IRQ 1 on the way out: a VM
 * that loops inside the BIOS (SeaBIOS spins in AH=11h) never traps. */
int vm_int16(struct regs *r)
{
    struct vm *v = vm_cur;
    u8 ah = (u8)(r->eax >> 8);
    int poll = ah == 0x01 || ah == 0x11;
    if (vm_count < 2 || (ah != 0x00 && ah != 0x10 && !poll) || peek16(0x41A) != peek16(0x41C) ||
        !vm_switchable(0xFF))
        return 0;
    if (v->kq_n && !(v->vimr & 2) && (r->eflags & EFL_IF))
        return 1;                   /* retry after the keyboard IRQ */
    if (poll && (v == vm_focus || in_dos(v))) {
        /* DOS checks for Ctrl+C in any call, so this is no idle point.
         * But a VM waiting for a key polls here in a loop, and SeaBIOS
         * takes the timer IRQ inside its own code (where we never switch),
         * so a used-up time slice ends here, at the INT 16h. */
        struct vm *n = slice_used >= (s32)SLICE ? pick_next() : NULL;
        if (!n)
            return 0;
        vm_switch(r, n);
        return 1;                   /* retry the INT 16h */
    }
    struct vm *to = NULL;
    if (in_dos(v)) {
        v->state = VM_PARKED;
        for (u32 i = 0; i < MAX_VMS && !to; i++) {
            struct vm *w = &vms[i];
            if (w != v && eligible(w) && (w->state != VM_PARKED ||
                slice_used >= (s32)SLICE / 4 || urgent(w) || v != vm_focus))
                to = w;
        }
    } else {
        to = pick_next();
    }
    if (to && !(poll && v->polled)) {
        v->polled = 1;              /* the others have run: its next try is answered */
        vm_switch(r, to);
        return 1;                   /* retry the INT 16h */
    }
    v->polled = 0;
    v->state = VM_READY;
    return !poll;
}

#define TICK_BACKLOG 4

static void owe_tick(struct vm *v)
{
    if (vtd_tick(v) && v->tick_pending < TICK_BACKLOG)
        v->tick_pending++;
}

static void vm_exit(struct regs *r);
static int close_tick(struct regs *r);

/* Ring-0 code called from vm_irq0 (a driver's event) is about to wait
 * for another interrupt: the timer's own ends at the PIC now, or neither
 * the next tick nor any other line would get through. */
static u8 tick_open;

void vm_tick_waits(void)
{
    if (tick_open) {
        tick_open = 0;
        outb(0x20, 0x60);
    }
}

void vm_irq0(struct regs *r)
{
    u32 now = vtd_ms_irq0();        /* one PIT sample for this scheduling decision */
    if (vm_cur == dpmi_vm)
        dpmi_preempt(r, now);
    struct vm *v = vm_cur;
    tick_open = 1;
    pcspk_timer();
    klog_timer();                   /* the log file (klog.c), every 2 s */
    kfs_timer();                    /* writes the disk cache out a second after a change */
    ios_timer();                    /* the IOS drivers' time-outs and timer events */
    ifs_timer();                    /* the FSDs' events */
    ntk_tick();                     /* WDM timers and DPCs (ntk.c) */
    vmmev_run();                    /* VxD events and time-outs (vmmev.c) */
    vtd_irq0_end();                 /* when the next interrupt comes */
    vmm_nmi_events();
    v->idled = 0;                   /* until it says so again */
    tick_open = 0;
    kbd_watch();                    /* a key nobody takes (kbd_watch) */
    input_timer();                  /* a test press of Ctrl+Alt+Del */
    usb_tick();                     /* USB mice, keyboards, serial, ports (usb.c) */
    pccard_tick();                  /* cards that come and go (pccard.c) */
    com_tick();                     /* the serial port (com.c) */
    apm_timer();                    /* the APM BIOS's events (apm.c) */
    kbd_inject_tick();              /* keys the test agent typed (usbhid.c) */
    dpmi_vif_watch(r);              /* a DOS VM's client that left interrupts off */
    if (v->close_req && close_tick(r))
        return;
    /* Every VM's timer runs in real time, as with VTD in 9x: a VM that is
     * not running collects its ticks and gets them when it runs again
     * (at most TICK_BACKLOG, so a long wait does not turn into a burst). */
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w == v || vm_alive(w))
            owe_tick(w);
    }
    /* Only one tick in service at a time. One that is in service at the
     * PIC too has been ended there, or this IRQ would not have come (a DOS
     * extender's handler may write the EOI where we do not see it); a
     * missed tick that the VM never ended is given up after a BIOS tick's
     * time (our choice). */
    if (v->tick_isr == 2 || (v->tick_isr && vtd_ms_seen() - v->tick_at > 55))
        v->tick_isr = 0;
    int due = v->tick_pending != 0 && !v->tick_isr;
    if (due && v->tick_last && (deliverable(v) & ~1u))
        due = 0;                    /* the other lines first (vm_deliver_pending) */
    if (due)
        v->tick_pending--;
    /* A tick that waited for the end of a long call in the kernel, and comes
     * when the CPU has just gone to another VM, stands for time that the VM
     * before had. Not after a short stay: VMs that keep yielding to each
     * other never use up a slice, and only the ticks let a third one in. For
     * the same reason some ticks count in any case. */
    if (tick_before && ticks_skipped < 3) {
        ticks_skipped++;
    } else {
        ticks_skipped = 0;
        if (slice_used < (s32)SLICE * 64)
            slice_used += (s32)vtd_tick_counts;
    }
    tick_before = 0;
    if (vm_count > 1 && slice_used >= (s32)SLICE) {
        struct vm *n = vm_switchable(0) ? pick_next() : NULL;
        if (n) {
            outb(0x20, 0x60);       /* specific EOI, IRQ 0 */
            v->tick_pending += (u8)due;
            vm_switch(r, n);
            return;
        }
    }
    if (due && !(v->vimr & 1) && dpmi_vif(r) && tick_room(r, v, 0)) {
        raise_tick(r, v, 1);        /* the VM's handler sends the EOI */
        return;
    }
    if (due && !v->tick_pending)
        v->tick_pending = 1;        /* masked: one request waits, as at a PIC */
    outb(0x20, 0x60);
}

/* An IRQ that came while ring-0 code had interrupts on (a VxD waiting on a
 * semaphore, the kernel waiting for the disk: ata.c; in_vxd: a VxD's own
 * code, which does not wait). The timer only counts; a key is kept for the focused VM;
 * other IRQs stay in service at the PIC and go to the running VM as soon
 * as it runs with interrupts on. */
void vm_irq_kernel(u32 irq, int in_vxd)
{
    if (irq == 0) {
        static u8 in_tick;
        vtd_ms_irq0();
        pcspk_timer();
        dpmi_kernel_tick();
        for (u32 i = 0; i < MAX_VMS; i++) {
            struct vm *w = &vms[i];
            if (vm_alive(w))
                owe_tick(w);
        }
        /* the end of the interrupt first: what runs below may wait for
         * the disk's or the timer's next interrupt itself (an event that
         * sends a synchronous IOS request); it does not run nested */
        outb(0x20, 0x60);
        if (!ata_waiting && !in_tick) { /* a disk request may come from any of these */
            in_tick = 1;
            if (in_vxd) {
                ios_poll_async();
                ntk_tick();
                vmmev_run_async();
            } else {
                ios_timer();
                ntk_tick();
                vmmev_run();        /* a VxD may wait for its own time-out */
            }
            in_tick = 0;
        }
        vtd_irq0_end();
    } else if (irq == 1 && kbd_lose_next) {
        kbd_lose_next = 0;
        outb(0x20, 0x61);
    } else if (irq == 1) {
        struct vm *f = vm_focus;
        const struct regs *fr = f == vm_cur ? vm_frame : &f->regs;
        if (vm_count > 1 && fr && ((fr->eflags & EFL_VM) || f->dh)) {
            u8 b = inb(0x60);       /* the VMs read their keys from queues */
            if (input_kbd_byte(b))
                b = 0xD3;           /* Ctrl+Alt+Del, taken: the VM sees Del go up */
            kq_push(f, b);
        }
        f->kbd_pending = 1;
        outb(0x20, 0x61);
    } else if (irq != 2) {
        held |= (u16)(1u << irq);
    }
}

/* ------------------------------------------------------------------ FPU */

/* CPUID 1 EDX: FXSAVE/FXRSTOR, SSE. CR4: OSFXSR, OSXMMEXCPT. */
#define CPUID_FXSR (1u << 24)
#define CPUID_SSE  (1u << 25)
#define CR4_OSFXSR (1u << 9)
#define CR4_OSXMMEXCPT (1u << 10)
static u8 fpu_fx;                   /* images are FXSAVE's (FPU_IMG) */
static u8 fpu_sse;                  /* SSE is on: MXCSR starts at 1F80h */
/* the bytes of an image that hold state: FNSAVE's 108, or FXSAVE's
 * x87/MMX and XMM part (bytes 288-511 are reserved) */
static u32 fpu_dwords = 108 / 4;

static inline void fpu_save(void *p)
{
    if (fpu_fx)
        __asm__ volatile("fxsave %0" : "=m"(*(u8 (*)[FPU_IMG])p));
    else
        __asm__ volatile("fnsave %0" : "=m"(*(u8 (*)[108])p));
}

static inline void fpu_load(const void *p)
{
    if (fpu_fx)
        __asm__ volatile("fxrstor %0" :: "m"(*(const u8 (*)[FPU_IMG])p));
    else
        __asm__ volatile("frstor %0" :: "m"(*(const u8 (*)[108])p));
}

/* a context that has not used the FPU yet: as after reset */
static inline void fpu_fresh(void)
{
    static const u32 mxcsr = 0x1F80;
    __asm__ volatile("fninit");
    if (fpu_sse)
        __asm__ volatile("ldmxcsr %0" :: "m"(mxcsr));
}

/* where VM v's FPU image is while another has the FPU: the running
 * thread's own (vm_fpu_switch) or the VM's */
#define FPU_AT(v) ((v)->fpu_at ? (v)->fpu_at : (v)->fpu)

/* the owner's state goes to its image (TS is clear) */
static void fpu_put(void)
{
    if (fpu_owner) {
        fpu_save(FPU_AT(fpu_owner));
        fpu_owner->fpu_valid = 1;
    }
}

static void fpu_get(const struct vm *v)
{
    if (v->fpu_valid)
        fpu_load(FPU_AT(v));
    else
        fpu_fresh();
}

static INIT void fpu_init(void)
{
    u16 sw = 0xFFFF;
    write_cr0(read_cr0() & ~0xCu);
    if (boot.has_cpuid) {
        fpu_present = boot.cpu_features & 1;
    } else {
        __asm__ volatile("fninit\n fnstsw %0" : "=m"(sw));
        fpu_present = (sw & 0xFF) == 0;
    }
    if (fpu_present)
        write_cr0(read_cr0() | 2);  /* MP: WAIT also notices a switch */
    /* A CPU with FXSAVE (Pentium II, Pentium III, Athlon and later) saves
     * the FPU with it, and with SSE the OS says so (CR4), as Windows 98
     * Second Edition does: programs can then use SSE, its registers go
     * with their thread, and an unmasked SSE exception is #XM (19), which
     * a Win32 program sees as STATUS_FLOAT_MULTIPLE_TRAPS. The 486, the
     * Pentium MMX and the Crusoe keep FNSAVE. */
    if (fpu_present && boot.has_cpuid && (boot.cpu_features & CPUID_FXSR)) {
        u32 cr4, on = CR4_OSFXSR;
        fpu_sse = (boot.cpu_features & CPUID_SSE) != 0;
        if (fpu_sse)
            on |= CR4_OSXMMEXCPT;
        __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
        cr4 |= on;
        __asm__ volatile("mov %0, %%cr4" :: "r"(cr4));
        fpu_fx = 1;
        fpu_dwords = 288 / 4;
        fpu_fresh();
    }
    fpu_owner = vm_cur;
}

int vm_fpu_present(void)
{
    return fpu_present;
}

int vm_nm(struct regs *r)
{
    (void)r;
    if (!fpu_present || !(read_cr0() & 8))
        return 0;
    __asm__ volatile("clts");
    struct vm *v = vm_cur;
    if (fpu_owner != v) {
        fpu_put();
        fpu_get(v);
        fpu_owner = v;
    }
    return 1;
}

/* Threads of a DPMI client (dpmi.c): the running VM's FPU state goes to
 * save, load becomes its state; the FPU follows on first use as after a
 * VM switch. Both are FPU_IMG bytes, 16-byte aligned, and load stays
 * where it is while its thread runs: the VM's image is there (fpu_at),
 * so a switch copies nothing (on a CPU with FXSAVE an image is 288
 * bytes). */
void vm_fpu_switch(u8 *save, u8 *save_valid, const u8 *load, u8 load_valid)
{
    struct vm *v = vm_cur;
    if (!fpu_present)
        return;
    if (fpu_owner == v) {
        /* The live state goes straight to the outgoing thread. */
        __asm__ volatile("clts");
        fpu_save(save);
        *save_valid = 1;
        fpu_owner = NULL;
        write_cr0(read_cr0() | 8);
    } else {
        /* TS is already set. A thread that never used the FPU has
         * no image to copy: vm_nm starts it fresh. */
        *save_valid = v->fpu_valid;
        if (v->fpu_valid && FPU_AT(v) != save)
            copy_dwords(save, FPU_AT(v), fpu_dwords);
    }
    v->fpu_at = load_valid ? (u8 *)load : NULL;
    v->fpu_valid = load_valid;
}

/* VMCPD's thread states: buf holds or gets the 108 bytes of FNSAVE,
 * whatever form v's image has. The FPU is nobody's afterwards and each
 * state is in its image. */
void vm_fpu_copy(struct vm *v, void *buf, int set)
{
    if (!fpu_present)
        return;
    __asm__ volatile("clts");
    fpu_put();
    fpu_owner = NULL;
    fpu_get(v);
    if (set) {
        __asm__ volatile("frstor %0" :: "m"(*(const u8 (*)[108])buf));
        fpu_save(FPU_AT(v));
        v->fpu_valid = 1;
    } else {
        __asm__ volatile("fnsave %0" : "=m"(*(u8 (*)[108])buf));
    }
    write_cr0(read_cr0() | 8);
}

/* Before the threads' images move, are cleared or freed, and before a
 * load given to vm_fpu_switch goes: each VM's image goes back to its own
 * place. */
void vm_fpu_detach(void)
{
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *v = &vms[i];
        if (!v->fpu_at)
            continue;
        if (v->fpu_valid && fpu_owner != v)
            copy_dwords(v->fpu, v->fpu_at, fpu_dwords);
        v->fpu_at = NULL;
    }
}

/* ------------------------------------------------- screen focus (VDD) */

/* What is trapped of 3B0h-3DFh in the running VM: all of it unless the VM
 * has the screen, and for the VM that has it nothing, or the ports a
 * mini-VDD took over while the BIOS sets a mode (vdd.md,
 * "Taking over a VGA port"). */
enum { VGA_FREE, VGA_TAKEN, VGA_ALL };
static int vga_trapped = -1;
static u32 vga_taken;               /* bit n: port 3C0h + n belongs to a VxD */

static void vga_traps(int how)
{
    if (how == vga_trapped)
        return;
    vga_trapped = how;
    for (u16 p = 0x3B0; p < 0x3E0; p++)
        io_trap(p, how == VGA_ALL || (how == VGA_TAKEN && p >= 0x3C0 && (vga_taken >> (p - 0x3C0) & 1)));
}

static int vga_how(void)
{
    return vm_cur != vm_focus ? VGA_ALL : vm_cur->vga_bios && vga_taken ? VGA_TAKEN : VGA_FREE;
}

/* The BIOS sets a mode (INT 10h AH=00h) for the VM that has the screen: the
 * mini-VDD's ports are trapped until it is done. 1 if this call began it. */
int vm_mode_set_begin(u8 vec, u32 eax)
{
    if (!vga_taken || vec != 0x10 || (eax & 0xFF00) || vm_cur != vm_focus || vm_cur->vga_bios)
        return 0;
    vm_cur->vga_bios = 1;
    vga_traps(vga_how());
    return 1;
}

void vm_mode_set_end(void)
{
    vm_cur->vga_bios = 0;
    vga_traps(vga_how());
}

/* Input status 1 (3DAh) of a windowed VM. Bit 3, the vertical retrace,
 * follows the clock: 70 frames a second, the retrace about 1 ms of each
 * (a real card's is shorter, but a trapped read takes a while). Programs
 * time things in frames: the Sound Blaster drivers of The 7th Guest and
 * Privateer wait 34 frames for the card's test interrupt, which never
 * came when every other read was a new frame. Bit 0 (display disabled,
 * the horizontal retrace) toggles on every read and is on during the
 * vertical retrace. */
#define VGA_FRAME (1193182u / 70u)          /* PIT counts a frame */
#define VGA_VRETRACE (1193182u / 1000u)     /* about 1 ms */

static u8 vga_status(struct vm *v)
{
    u32 phase = (u32)vtd_counts() % VGA_FRAME;
    v->vflip ^= 1;
    return phase < VGA_VRETRACE ? 9 : (v->vflip & 1);
}

/* A DOS window in a text mode keeps its own VGA registers: a program reads
 * back what it wrote, as on a VGA (an EGA's registers are write-only, and
 * setup programs tell the two apart that way). The text mode on screen
 * is still drawn by the window from the BDA and the text memory. */
static void tregs(struct vm *v)
{
    static const u8 seq[5] = { 0x03, 0x00, 0x03, 0x00, 0x02 };
    static const u8 gc[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x0E, 0x00, 0xFF };
    static const u8 att[21] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07, 0x38, 0x39, 0x3A,
                                0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x0C, 0x00, 0x0F, 0x08, 0x00 };
    if (v->tregs_ok)
        return;
    memset(v->tseq, 0, sizeof v->tseq);
    memset(v->tgc, 0, sizeof v->tgc);
    memset(v->tatt, 0, sizeof v->tatt);
    memcpy(v->tseq, seq, sizeof seq);
    memcpy(v->tgc, gc, sizeof gc);
    memcpy(v->tatt, att, sizeof att);
    for (u32 i = 0; i < sizeof v->tdac; i++)
        v->tdac[i] = vvga_text_dac(i);
    v->tseq_idx = v->tgc_idx = v->tatt_idx = v->tatt_ff = 0;
    v->tdac_widx = v->tdac_wsub = 0;
    v->tmisc = 0x67;
    v->tregs_ok = 1;
}

static inline u32 vga_rd(struct vm *v, u16 port)
{
    switch (port) {
    case 0x3B4: case 0x3D4: return v->crtc_idx;
    case 0x3B5: case 0x3D5: return v->crtc_idx < 32 ? v->crtc[v->crtc_idx] : 0xFF;
    case 0x3BA: case 0x3DA:
        vvga_status_read(v);
        v->tatt_ff = 0;                     /* the attribute controller's flip-flop is reset */
        return vga_status(v);
    }
    if (v->vga)
        return vvga_in(v, port);
    tregs(v);
    switch (port) {
    case 0x3C0: return v->tatt_idx;
    case 0x3C1: return v->tatt[v->tatt_idx & 31];
    case 0x3C4: return v->tseq_idx;
    case 0x3C5: return v->tseq[v->tseq_idx & 7];
    case 0x3C6: return 0xFF;
    case 0x3C7: return 3;
    case 0x3C8: return v->tdac_widx;
    case 0x3C9: {                   /* the text modes' DAC, read back */
        u8 x = v->tdac[v->tdac_idx * 3u + v->tdac_sub];
        if (++v->tdac_sub == 3) {
            v->tdac_sub = 0;
            v->tdac_idx++;
        }
        return x;
    }
    case 0x3CC: return v->tmisc;
    case 0x3CE: return v->tgc_idx;
    case 0x3CF: return v->tgc[v->tgc_idx & 15];
    }
    return 0xFFFF;
}

static void crtc_set(struct vm *v, u8 i, u8 x)
{
    if (i >= 32 || v->crtc[i] == x)     /* a chip's own registers are not the VM's */
        return;
    v->crtc[i] = x;
    if (v->vga)
        v->vga->dirty = 1;              /* another page, a scrolled picture */
}

static inline void vga_wr(struct vm *v, u16 port, u32 val, int size)
{
    if (port == 0x3B4 || port == 0x3D4) {
        v->crtc_idx = (u8)val;
        if (size >= 2)
            crtc_set(v, (u8)val, (u8)(val >> 8));
        return;
    }
    if (port == 0x3B5 || port == 0x3D5) {
        crtc_set(v, v->crtc_idx, (u8)val);
        return;
    }
    if (v->vga) {
        vvga_out(v, port, val, size);
        return;
    }
    tregs(v);
    if (size >= 2 && (port == 0x3C4 || port == 0x3CE)) {
        vga_wr(v, port, val & 0xFF, 1);
        vga_wr(v, (u16)(port + 1), (val >> 8) & 0xFF, 1);
        return;
    }
    u8 b = (u8)val;
    switch (port) {
    case 0x3C0:
        if (!v->tatt_ff)
            v->tatt_idx = b & 0x3F;
        else
            v->tatt[v->tatt_idx & 31] = b;
        v->tatt_ff ^= 1;
        break;
    case 0x3C2: v->tmisc = b; break;
    case 0x3C4: v->tseq_idx = b; break;
    case 0x3C5: v->tseq[v->tseq_idx & 7] = b; break;
    case 0x3C7: v->tdac_idx = b; v->tdac_sub = 0; break;
    case 0x3C8: v->tdac_widx = b; v->tdac_wsub = 0; break;
    case 0x3C9:
        v->tdac[v->tdac_widx * 3u + v->tdac_wsub] = b & 0x3F;
        if (++v->tdac_wsub == 3) {
            v->tdac_wsub = 0;
            v->tdac_widx++;
        }
        break;
    case 0x3CE: v->tgc_idx = b; break;
    case 0x3CF: v->tgc[v->tgc_idx & 15] = b; break;
    }
}

/* What the VDD itself does with one byte for a VGA port: the card for the
 * VM that has the screen, else the VM's own registers. */
u8 vm_vga_byte(struct vm *v, u16 port, int out, u8 val)
{
    if (v == vm_focus) {
        if (!out)
            return inb(port);
        outb(port, val);
    } else if (out) {
        vga_wr(v, port, val, 1);
    } else {
        return (u8)vga_rd(v, port);
    }
    return val;
}

/* A trapped access while no VxD has a port: programs in a window make many */
static u32 vga_in(u16 port, int size)
{
    (void)size;
    return vga_rd(vm_cur, port);
}

static void vga_out(u16 port, u32 val, int size)
{
    vga_wr(vm_cur, port, val, size);
}

/* While one has: an access that touches such a port goes on byte by byte,
 * from the lowest port up, as on Windows 98. */
static int vga_vxd(u16 port, int size)
{
    return port + size > 0x3C0 && ((u64)vga_taken << 4 >> (port - 0x3BC) & ((1u << size) - 1));
}

static u32 vga_in_taken(u16 port, int size)
{
    if (!vga_vxd(port, size))
        return vga_rd(vm_cur, port);
    u32 v = 0;
    for (int i = 0; i < size; i++)
        v |= (u32)vdd_port(vm_cur, (u16)(port + i), 0, 0) << (8 * i);
    return v;
}

static void vga_out_taken(u16 port, u32 val, int size)
{
    if (!vga_vxd(port, size)) {
        vga_wr(vm_cur, port, val, size);
        return;
    }
    for (int i = 0; i < size; i++)
        vdd_port(vm_cur, (u16)(port + i), 1, (u8)(val >> (8 * i)));
}

void vm_vga_taken(u32 ports)
{
    vga_taken = ports;
    for (u16 p = 0x3B0; p < 0x3E0; p++)
        v86_port_hook_off(p, ports ? vga_in_taken : vga_in, ports ? vga_out_taken : vga_out);
    vga_trapped = -1;
    vga_traps(vga_how());
}

static void port_regs(struct vm *v, u16 index, u16 data, const u8 *t, u32 n)
{
    for (u32 i = 0; i < n; i++) {
        vdd_port(v, index, 1, (u8)i);
        vdd_port(v, data, 1, t[i]);
    }
}

/* The kernel has set a mode in a DOS window instead of the BIOS. A VxD that
 * took VGA ports over sees the registers the BIOS would have written. */
static void vga_mode_writes(struct vm *v)
{
    u8 seq[5], gc[9], att[21], dac[768], crtc[25], misc;
    if (!vga_taken)
        return;
    if (vvga_on(v)) {
        vvga_regs(v, seq, gc, att, dac, &misc);
    } else {
        tregs(v);
        memcpy(seq, v->tseq, sizeof seq);
        memcpy(gc, v->tgc, sizeof gc);
        memcpy(att, v->tatt, sizeof att);
        memcpy(dac, v->tdac, sizeof dac);
        misc = v->tmisc;
    }
    memcpy(crtc, v->crtc, sizeof crtc);
    vdd_port(v, 0x3C2, 1, misc);
    port_regs(v, 0x3C4, 0x3C5, seq, sizeof seq);
    port_regs(v, 0x3D4, 0x3D5, crtc, sizeof crtc);
    port_regs(v, 0x3CE, 0x3CF, gc, sizeof gc);
    vdd_port(v, 0x3C6, 1, 0xFF);
    vdd_port(v, 0x3C8, 1, 0);
    for (u32 i = 0; i < sizeof dac; i++)
        vdd_port(v, 0x3C9, 1, dac[i]);
    vdd_port(v, 0x3DA, 0, 0);
    port_regs(v, 0x3C0, 0x3C0, att, sizeof att);
    vdd_port(v, 0x3C0, 1, 0x20);
}

static void map_video(struct vm *v, int real)
{
    u32 *pt = P2V(v->pt);
    for (u32 p = 0xA0000; p < 0xB8000; p += 4096)
        pt[p >> 12] = (real ? p : scratch) | 7;
    for (u32 i = 0; i < 8; i++)
        pt[(0xB8000 >> 12) + i] = (real ? 0xB8000 + i * 4096 : v->shadow[i]) | 7;
    if (!real && v->vga)
        vvga_map(v, scratch);       /* graphics in its window */
}

u32 vm_scratch(void) { return scratch; }

static int text_mode(struct vm *v)
{
    u8 m = *inst_ptr(v, 0x449) & 0x7F;
    return m <= 3 || m == 7;
}

/* Initialise mode 3 without touching the desktop's VGA. INT 10h AH=00h
 * resets the page and cursor even when AL bit 7 preserves video memory. */
static COLD void text_reset(struct vm *v, int clear)
{
    static const u8 bda[0x1E] = {
        0x03, 80, 0, 0x00, 0x10, 0, 0,      /* 449 mode, 44A columns, 44C page size 4 KiB, 44E start */
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,    /* 450 cursor of pages 0-7 */
        0x07, 0x06, 0,                      /* 460 cursor end/start, 462 page */
        0xD4, 0x03, 0x29, 0x30,             /* 463 CRTC port, 465 mode control, 466 palette */
    };
    for (u32 i = 0; i < sizeof bda; i++)
        *inst_ptr(v, 0x449 + i) = bda[i];
    *inst_ptr(v, 0x484) = 24;               /* rows - 1 */
    *inst_ptr(v, 0x485) = 16;               /* character height */
    *inst_ptr(v, 0x486) = 0;
    *inst_ptr(v, 0x487) = (u8)((*inst_ptr(v, 0x487) & 0x7F) | (clear ? 0 : 0x80));
    for (u32 i = 0; i < 5; i++)
        *inst_ptr(v, 0x4B9 + i) = text_ext[i];
    if (clear) {
        for (u32 i = 0; i < 8; i++) {
            u16 *w = P2V(v->shadow[i]);
            for (u32 k = 0; k < 2048; k++)
                w[k] = 0x0720;
        }
    }
    memset(v->crtc + 0x0C, 0, 4);
    v->crtc[0x0A] = 0x0D;
    v->crtc[0x0B] = 0x0E;
    v->tregs_ok = 0;                        /* the mode's VGA registers again (tregs) */
}

/* A DOS window's VM starts with these 80 x 25 cells and the cursor at cx, cy */
void vm_text_start(struct vm *v, const u16 *cells, u32 cx, u32 cy)
{
    if (v == vm_cur || v == vm_focus || cx >= 80 || cy >= 25)
        return;
    memcpy(P2V(v->shadow[0]), cells, 80 * 25 * 2);  /* within its first page */
    *inst_ptr(v, 0x450) = (u8)cx;
    *inst_ptr(v, 0x451) = (u8)cy;
    u32 at = cy * 80 + cx;
    v->crtc[0x0E] = (u8)(at >> 8);
    v->crtc[0x0F] = (u8)at;
    vm_text_dirty(v, 0);
}

/* the card's CRTC answers at 3B4h in the monochrome modes (0Fh) */
u16 vm_crtc_port(void) { return inb(0x3CC) & 1 ? 0x3D4 : 0x3B4; }

/* the card's cursor shape, start address and cursor position (0Ah-0Fh) */
static void crtc_read(u8 *crtc)
{
    u16 p = vm_crtc_port();
    for (u8 i = 0x0A; i <= 0x0F; i++) {
        outb(p, i);
        crtc[i] = inb((u16)(p + 1));
    }
}

static void crtc_load(struct vm *v)
{
    u16 p = vm_crtc_port();
    for (u8 i = 0x0A; i <= 0x0F; i++) {
        outb(p, i);
        outb((u16)(p + 1), v->crtc[i]);
    }
}

static void clear_shift(struct vm *v)
{
    u8 *f = inst_ptr(v, 0x417), *g = inst_ptr(v, 0x418), *e = inst_ptr(v, 0x496);
    *f &= ~0x0Cu;                   /* Ctrl, Alt */
    *g &= ~0x03u;
    *e &= ~0x0Cu;
}

static struct vm *owner;            /* display owner: the GUI */
static int display_depth;
static u32 display_res;              /* GDI's resolution, height << 16 | width, or 0 */
static int owner_pm;                /* registered from protected mode */
static u32 owner_ev;
#define EV_SCREEN 1                 /* the screen is the owner's again */
#define EV_WANTFULL 2               /* a DOS window wants to go full screen */
#define EV_ENDED 4                  /* a DOS window's VM ended */
#define EV_LOST 8                   /* a VM went full screen */

static void owner_event(u32 ev)
{
    owner_ev |= ev;
    wake_input_waiters();
}

static u32 lfb_lin, lfb_phys, lfb_pages, lfb_flags;
static int lfb_fenced;
static int lfb_banked;              /* it is VFlatD's window on a banked card (vdd.c) */

/* The owner's frame buffer: real while it has the screen, else scratch. */
static void lfb_fence(int on)
{
    if ((!lfb_pages && !lfb_banked) || on == lfb_fenced)
        return;
    lfb_fenced = on;
    if (lfb_banked)
        vflat_fence(on ? scratch : 0);
    for (u32 i = 0; i < lfb_pages; i++)
        mm_remap(lfb_lin + i * 4096, on ? scratch : lfb_phys + i * 4096, lfb_flags);
}

static COLD int set_focus(struct vm *n, int force)
{
    struct vm *o = vm_focus;
    if (!n || n == o || (!force && !vm_alive(n)))
        return 0;
    /* text modes only, except that the GUI sets a windowed VM's graphics
     * mode before giving it the screen (vvga.c) */
    if (!force && (!(text_mode(o) || (o == owner && vvga_on(n))) || !(text_mode(n) || vvga_on(n)))) {
        kprintf("vm: focus stays on VM %u (graphics mode)\n", o->id);
        return 0;
    }
    /* a DOS window's VM leaves the screen in a graphics mode: it goes on
     * in its window if the virtual VGA has that mode, else it is stopped
     * there (its INT 10h waits) as before */
    if (o != owner && o->dosbox && vm_alive(o)) {
        vmouse_focus(o, 0);         /* save the screen without the software pointer */
        if (text_mode(o))
            vvga_off(o);
        else
            vvga_capture(o);
    }
    if (vm_alive(o) || o->state == VM_ZOMBIE) {
        for (u32 i = 0; i < 8; i++)
            memcpy(P2V(o->shadow[i]), P2V(0xB8000 + i * 4096), 4096);
        crtc_read(o->crtc);
        map_video(o, 0);
        clear_shift(o);
    }
    for (u32 i = 0; i < 8; i++)
        memcpy(P2V(0xB8000 + i * 4096), P2V(n->shadow[i]), 4096);
    crtc_load(n);
    map_video(n, 1);
    if (vvga_on(n)) {
        /* the GUI has set its mode with the BIOS: that BIOS's own state
         * goes with it, then the picture and the registers */
        if (vm_cur == owner && n != owner)
            for (u32 i = 0; i < 5; i++)
                *inst_ptr(n, 0x4B9 + i) = peek8(0x4B9 + i);
        vvga_to_hw(n);
    }
    vm_focus = n;
    n->wants_full = 0;
    if (owner && o == owner && n != owner) {
        lfb_fence(1);
        owner_event(EV_LOST);
    } else if (owner && n == owner && o != owner) {
        lfb_fence(0);
        owner_event(EV_SCREEN);
    }
    mm_set_vm_pt(vm_cur->pt);       /* flush the TLB */
    if (n->dosbox)
        vmouse_focus(n, 1);         /* video memory now belongs to the incoming VM */
    apply_traps();
    kprintf("vm: focus on VM %u\n", n->id);
    return 1;
}

/* ------------------------------------------------------ keyboard (VKD) */

static int kbd_trapped = -1;
static u8 mod_ctrl, mod_alt;

static void kbd_traps(int on)
{
    if (on == kbd_trapped)
        return;
    kbd_trapped = on;
    io_trap(0x60, 1);               /* always: the keys for DirectInput (input.c) */
    io_trap(0x64, on);
    mod_ctrl = mod_alt = 0;
    if (!on)
        for (u32 i = 0; i < MAX_VMS; i++)
            vms[i].kq_n = 0;
}

/* Ctrl and Alt for hotkey(), from every byte that comes out of the
 * controller. The desktop's bytes come either way: through vm_irq1 while it
 * is in V86 mode, else its BIOS reads them (kbd_in). Alt pressed one way
 * and released the other stayed down, and the first Enter in full screen
 * then went back into the window. */
static void mod_key(u8 b)
{
    if ((b & 0x7F) == 0x1D)
        mod_ctrl = !(b & 0x80);
    else if ((b & 0x7F) == 0x38)
        mod_alt = !(b & 0x80);
}

static u32 kbd_in(u16 port, int size)
{
    struct vm *v = vm_cur;
    (void)size;
    if (port == 0x64) {
        u8 s = inb(0x64);
        if (v != vm_focus)         /* keys from the GUI for a DOS window */
            return v->kq_n ? (s | 1u) & ~0x20u : s & ~0x21u;
        return v->kq_n ? (s | 1u) & ~0x20u : s;
    }
    if (v->kq_n) {
        u8 b = v->kq[v->kq_r];
        v->kq_r = (v->kq_r + 1) & 15;
        v->klast = b;
        if (--v->kq_n)
            v->kbd_pending = 1;
        return b;
    }
    if (v != vm_focus)
        return v->klast;
    u8 st = inb(0x64), b = inb(0x60);
    if ((st & 0x21) == 0x01) {      /* a new byte from the keyboard */
        mod_key(b);
        if (input_kbd_byte(b))
            v->klast = b = 0xD3;    /* Ctrl+Alt+Del, taken: the BIOS sees Del go up */
    }
    return b;
}

static void kbd_out(u16 port, u32 val, int size)
{
    (void)size;
    outb(port, (u8)val);
}

static COLD int hotkey(u8 b)
{
    u8 make = b & 0x7F;
    mod_key(b);
    if (make == 0x1C && mod_alt && !mod_ctrl && owner && vm_focus != owner && vm_focus->dosbox) {
        /* Alt+Enter: back into the window (graphics modes stay full screen) */
        /* The Enter that opened full screen can come up here with Alt
         * still down. Finish its desktop press without giving the DOS
         * program an unmatched break or switching the screen again. */
        if (b & 0x80)
            input_kbd_byte(b);
        else if (text_mode(vm_focus) || vvga_can_capture(vm_focus)) {
            /* Alt goes up on the desktop's side: the VM sees it go up now */
            kq_push(vm_focus, 0xB8);
            vm_focus->kbd_pending = 1;
            set_focus(owner, 1);
        }
        return 1;
    }
    if (!mod_ctrl || !mod_alt || make < 0x3B || make > 0x42)
        return 0;
    if (!(b & 0x80)) {
        u32 id = make - 0x3B + 1u;
        if (id <= MAX_VMS)
            set_focus(&vms[id - 1], 0);
    }
    return 1;
}

/* The kernel took Ctrl+Alt+Del (input.c): the desktop gets the screen
 * back from a DOS program that had it, as with Ctrl+Alt+F1, so that the
 * Close Program window can be seen; the VM gets Del's release instead */
static u8 cad_taken(void)
{
    if (owner && vm_focus != owner)
        set_focus(owner, 0);
    return 0xD3;
}

static void kq_push(struct vm *f, u8 b)
{
    if (f->kq_n < 16) {
        f->kq[(f->kq_r + f->kq_n) & 15] = b;
        f->kq_n++;
    }
}

/* the keyboard's byte waiting in the controller into the queue of the
 * focused VM f: 1 if it is there now */
static int kbd_fetch(struct vm *f)
{
    if (!kbd_byte())
        return 0;
    u8 b = inb(0x60);
    if (hotkey(b)) {
        input_kbd_skip();           /* discard any pending E0 prefix */
        return 0;
    }
    if (input_kbd_byte(b))
        b = cad_taken();
    kq_push(f, b);
    return 1;
}

/* Timer: a keyboard byte that nobody takes. The controller raises no IRQ
 * for the next key until it is read, so a byte left there stops the
 * keyboard. When one has waited KBD_STUCK_MS while the focused VM has no
 * keyboard IRQ requested, queued or in service, it is requested again
 * (an IRQ in service that long without an EOI is given up). */
#define KBD_STUCK_MS 250
static u32 kbd_wait_since;
static u8 kbd_waiting;

static void kbd_watch(void)
{
    struct vm *f = vm_focus;
    if (vm_count < 2 || !f || f->kbd_pending || f->kq_n || !kbd_byte()) {
        kbd_waiting = 0;
        return;
    }
    u32 now = vtd_ms();
    if (!kbd_waiting) {
        kbd_waiting = 1;
        kbd_wait_since = now;
        return;
    }
    if (now - kbd_wait_since < KBD_STUCK_MS)
        return;
    kbd_waiting = 0;
    kprintf("vm: a key waited %u ms in the controller, IRQ 1 to VM %u again\n", now - kbd_wait_since, f->id);
    f->kbd_isr = 0;
    f->kbd_pending = 1;
}

/* VM v runs a protected-mode client that reads the keyboard itself (the
 * system VM's, at IOPL 3; a DOS VM's reads its queue as its V86 code does) */
static int in_pm(struct vm *v, struct regs *r)
{
    return !((v == vm_cur ? r->eflags : v->regs.eflags) & EFL_VM) && !v->dh;
}

void vm_irq1(struct regs *r)
{
    struct vm *v = vm_cur, *f = vm_focus;
    if (kbd_lose_next) {
        kbd_lose_next = 0;
        outb(0x20, 0x61);
        return;
    }
    if (vm_count == 1 || in_pm(f, r)) {
        /* The VM reads the keyboard itself (a DPMI client cannot be
         * trapped). Only move to the focused VM when that is safe. */
        if (f != v) {
            if (!vm_switchable(1) || !eligible(f)) {
                outb(0x20, 0x61);
                f->kbd_pending = 1;
                return;
            }
            vm_switch(r, f);
        }
        if ((f->vimr & 2) || f->kbd_isr || !(r->eflags & EFL_IF)) {
            outb(0x20, 0x61);
            f->kbd_pending = 1;
            return;
        }
        vm_raise(r, 1);
        return;
    }
    u8 b = inb(0x60);
    outb(0x20, 0x61);
    if (hotkey(b)) {
        /* Alt+Enter or Ctrl+Alt+Fn: the desktop must not see the key go
         * down either, or USER32 would send it on to the window that has
         * just got the VM back, and Alt+Enter would go full screen again */
        input_kbd_skip();
        return;
    }
    if (input_kbd_byte(b))
        b = cad_taken();
    kq_push(f, b);
    f->kbd_pending = 1;
    if (f != v && vm_switchable(0xFF) && eligible(f))
        vm_switch(r, f);
    else if (f == v)
        vm_deliver_pending(r);
}

/* ------------------------------------------------------ create / exit */

/* The instance data page and the screen copy of a VM that shares the
 * CPU with others; 0 (and nothing kept) if there is no memory. */
static COLD int ensure_extra(struct vm *v)
{
    if (v->inst && v->shadow[0])
        return 1;
    u32 f[8], n = 0;
    while (n < 8 && (f[n] = frame_alloc()))
        n++;
    u32 in = v->inst ? 0 : frame_alloc_contig(INST_PAGES);
    if (n < 8 || (!v->inst && !in)) {
        while (n)
            frame_free(f[--n]);
        if (in)
            frame_free_contig(in, INST_PAGES);
        return 0;
    }
    if (!v->inst) {
        v->inst = P2V(in);
        memset(v->inst, 0, INST_MAX);
    }
    for (u32 i = 0; i < 8; i++)
        v->shadow[i] = f[i];
    return 1;
}

/* the instance data page is only there with the screen copy */
static void free_extra(struct vm *v)
{
    if (!v->inst)
        return;
    frame_free_contig(V2P(v->inst), INST_PAGES);
    for (u32 i = 0; i < 8; i++)
        frame_free(v->shadow[i]);
}

static void reserve_holes(u16 upto)
{
    if (!lol_lin)
        return;
    u16 m = peek16(lol_lin - 2);
    for (u32 guard = 0; guard < 4096 && m < upto; guard++) {
        uptr a = (uptr)m << 4;
        u8 sig = peek8(a);
        if (sig != 'M' && sig != 'Z')
            break;
        if (!peek16(a + 1)) {
            poke16(a + 1, 0x0008);  /* owned by DOS: global, never reused */
            kprintf("vm: reserved free block at %x (%u paragraphs)\n", m + 1, peek16(a + 3));
        }
        if (sig == 'Z')
            break;
        m = (u16)(m + peek16(a + 3) + 1);
    }
}

static void api_fail(struct regs *r, u16 code)
{
    v86_iret(r);                    /* CF after the IRET frame's flags */
    SET16(r->eax, code);
    r->eflags |= EFL_CF;
}

/* The VM's own conventional memory, pages pg to end - 1, below 16 MiB. A
 * transfer of the ISA DMA controller stays within 64 KiB (128 KiB on the
 * 16-bit channels), and VDMAD translates its page register, so only each
 * 128 KiB of addresses has to be one run with the same low address bits.
 * When memory is too broken up for that, each 64 KiB: VDMAD then keeps back
 * a 16-bit transfer across the middle. */
static void conv_free(struct vm *v)
{
    for (u32 pg = v->priv_lin >> 12, end = pg + v->priv_pages; pg < end; pg++)
        if (v->priv[pg / 16])
            frame_free(v->priv[pg / 16] + (pg % 16) * 4096);
}

static int conv_alloc(struct vm *v, u32 pg, u32 end)
{
    v->priv_lin = pg << 12;
    v->priv_pages = end - pg;
    memset(v->priv, 0, sizeof v->priv);
    while (pg < end) {
        u32 h = pg / 16, next = (h + 1) * 16, both = (pg / 32 + 1) * 32, f = 0;
        u32 at = pg % 16;
        if (both > end)
            both = end;
        if (next < both && (f = frame_alloc_aligned(both - pg, 32, pg % 32, 16u << 20))) {
            v->priv[h] = f - at * 4096;
            v->priv[h + 1] = f + (next - pg) * 4096;
            pg = both;
            continue;
        }
        if (next > end)
            next = end;
        /* a lone 64 KiB keeps bit 16 too: a 16-bit channel's address has it */
        if (!(f = frame_alloc_aligned(next - pg, 32, pg % 32, 16u << 20))) {
            conv_free(v);
            return 0;
        }
        v->priv[h] = f - at * 4096;
        pg = next;
    }
    return 1;
}

static void vm_fork(struct regs *r)
{
    struct vm *p = vm_cur, *c = NULL;
    for (u32 i = 1; i < MAX_VMS && !c; i++)
        if (vms[i].state == VM_FREE)
            c = &vms[i];
    if (!c) { api_fail(r, 1); return; }
    if (in_dos(p)) { api_fail(r, 3); return; }
    if (!sda_lin) { api_fail(r, 4); return; }

    u16 psp = peek16(sda_lin + 0x10);
    uptr b = ((uptr)(psp - 1) << 4) & ~0xFFFu;
    /* up to the top of conventional memory: DOS's last block may share
     * its page with the EBDA, so that page is private too */
    uptr end = (boot.conv_kb * 1024u + 0xFFFu) & ~0xFFFu;
    if (b >= end) { api_fail(r, 4); return; }
    u32 n = (end - b) / 4096;
    u32 id = c->id;
    memset(c, 0, sizeof *c);
    c->id = id;
    if (!vmm_vm_room(c))
        goto fail;
    if (!conv_alloc(c, b >> 12, end >> 12)) {
        kprintf("vm: no %u KiB below 16 MiB for a new VM, %u KiB free\n", n * 4, mm_phys_free_frames() * 4);
        goto fail;
    }
    if (!ensure_extra(p) || !ensure_extra(c) || !(c->pt = frame_alloc()))
        goto fail_pages;
    memcpy(P2V(c->pt), P2V(p->pt), 4096);
    if (!ems_vm_fork(p, c))             /* its own upper memory, EMS fresh */
        goto fail_pages;
    u32 *pt = P2V(c->pt);
    for (u32 i = 0; i < n; i++) {
        u32 pg = (b >> 12) + i, f = c->priv[pg / 16] + (pg % 16) * 4096;
        memcpy(P2V(f), low(pg * 4096), 4096);
        pt[pg] = f | 7;
    }
    reserve_holes((u16)(psp - 1));
    for (u32 i = 0; i < 8; i++)     /* its screen starts as the parent's */
        memcpy(P2V(c->shadow[i]), low(0xB8000 + i * 4096), 4096);
    if (p == vm_focus)
        crtc_read(c->crtc);
    else
        memcpy(c->crtc, p->crtc, sizeof c->crtc);
    map_video(c, 0);
    inst_save(c);
    for (u32 v = 0; v < 256; v++) {     /* no calls back into a DPMI client */
        u16 seg, off;
        if (dpmi_vm_client(p) && dpmi_rm_vector_orig((u8)v, &seg, &off)) {
            memcpy(inst_ptr(c, v * 4), &off, 2);
            memcpy(inst_ptr(c, v * 4 + 2), &seg, 2);
        }
    }

    memcpy(c->vbase, p->vbase, 2);
    c->vimr = p->vimr;
    c->pit = p->pit;
    c->parent = p->id;
    c->root_psp = psp;
    c->dosbox = owner && p == owner;    /* the GUI's VMs start in windows */
    /* A DOS window starts with an empty screen. The parent's BIOS may say
     * text mode while the desktop is up (a display driver that sets its
     * mode without INT 10h); B8000h is then a piece of the desktop. */
    if (c->dosbox)
        text_reset(c, 1);
    if (c->dosbox)
        vmouse_vm_created(c);           /* its INT 33h is the kernel's */
    c->commit = c->room = 0;
    c->computes = 0;
    c->state = VM_READY;
    c->regs = *r;
    v86_iret(&c->regs);
    SET16(c->regs.eax, 0);
    c->regs.eflags &= ~EFL_CF;
    vm_count++;

    kprintf("vm: VM %u created by VM %u, %u KiB private from %p\n",
            c->id, p->id, n * 4, b);
    vpicd_vm_created(c, p);
    vmmv86_vm_created(c, p);
    vmm_vm_created(c);
    v86_iret(r);
    SET16(r->eax, c->id);
    r->eflags &= ~EFL_CF;
    apply_traps();
    return;

fail_pages:                         /* no memory: the caller gets an error */
    free_extra(c);
    if (c->pt)
        frame_free(c->pt);
    conv_free(c);
fail:
    memset(c, 0, sizeof *c);
    c->id = id;
    api_fail(r, 5);
}

static void reap(void)
{
    for (int again = 1; again;) {
        again = 0;
        for (u32 i = 1; i < MAX_VMS; i++) {
            struct vm *v = &vms[i];
            if (v->state != VM_ZOMBIE || v == vm_cur)
                continue;
            int kids = 0;
            for (u32 j = 0; j < MAX_VMS; j++)
                kids |= vms[j].state != VM_FREE && vms[j].parent == v->id;
            if (kids)
                continue;
            vmm_vm_destroyed(v);
            ems_vm_gone(v);
            conv_free(v);
            free_extra(v);
            vvga_free(v);
            frame_free(v->pt);
            if (fpu_owner == v)
                fpu_owner = NULL;
            v->fpu_at = NULL;
            v->state = VM_FREE;
            again = 1;
        }
    }
}

static COLD void vm_exit(struct regs *r)
{
    struct vm *v = vm_cur;
    if (v->id == 1) { api_fail(r, 1); return; }
    dpmi_vm_exit(v);                /* its DPMI client and host, if any */
    kfs_vm_gone(v);                 /* its files and searches on FSD drives */
    sndarb_exit(v, 0);              /* the sound card, if it had it */
    xms_vm_gone(v);
    kprintf("vm: VM %u exits\n", v->id);
    vpicd_vm_gone(v);
    v->state = VM_ZOMBIE;
    v->wants_full = 0;
    v->wants_vcpi = 0;
    v->vcpi_psp = 0;
    winx_reset(v);
    dstd_vm_gone(v);
    vmclip_vm_gone(v);
    vm_count--;
    if (owner && v->dosbox)
        owner_event(EV_ENDED);
    v->dosbox = 0;
    if (vm_focus == v) {
        struct vm *t = &vms[v->parent - 1];
        while (!vm_alive(t) && t->parent)
            t = &vms[t->parent - 1];
        if (owner)
            t = owner;
        set_focus(vm_alive(t) ? t : &vms[0], 1);
    }
    struct vm *n = pick_next();
    if (!n)
        n = &vms[0];
    vm_switch(r, n);
    reap();
    vtd_recalc();
    apply_traps();
}

/* A DOS VM's V86 program did something we cannot do for it (an
 * exception with nobody to take it, a privileged instruction): that VM
 * ends, the rest of the machine goes on (Windows 98 shows "This program
 * has performed an illegal operation" and closes the DOS box). Returns 0
 * for the system VM, which has nobody to fall back to. */
int vm_fault_exit(struct regs *r, u32 vec)
{
    struct vm *v = vm_cur;
    if (v->id == 1)
        return 0;
    kprintf("vm: VM %u: exception %u at %x:%x that nobody handles: the VM ends\n",
            v->id, vec, r->cs, r->eip);
    vm_exit(r);
    return 1;
}

/* Suspend_VM / Resume_VM (on = 1 / 0): a count; a suspended VM is not
 * picked by the scheduler (one that runs now goes on until its slice
 * ends). The system VM and a VM that is not alive cannot be suspended. */
int vm_suspend(struct vm *v, int on)
{
    if (!vm_alive(v) || (on && v->id == 1))
        return 0;
    if (on) {
        if (v->suspended == 0xFF)
            return 0;
        v->suspended++;
    } else {
        if (!v->suspended)
            return 0;
        v->suspended--;
    }
    return 1;
}

/* Close_VM. DOS keeps one table of open files for all VMs, so the VM's
 * programs end as DOS ends a program, with their files closed, and then
 * the VM does. That starts where the VM next runs after it gave way (also
 * while it waits for a key inside DOS), or at a timer tick outside DOS, so
 * DOS's shared state stays whole. A suspended VM is resumed for it. The
 * system VM cannot be closed. */
#define CLOSE_BUSY_MS 2000          /* our choice: so long an interrupt handler or the BIOS may finish */
#define CLOSE_MAX_MS 5000           /* our choice: so long DOS may take to end the programs */

COLD int vm_close(struct vm *v)
{
    if (!vm_alive(v) || v->id == 1)
        return 0;
    if (v->close_req)
        return 1;
    v->close_req = 1;
    v->close_at = vtd_ms();
    v->suspended = 0;
    v->wants_vcpi = 0;
    v->wants_full = 0;              /* neither is waited for any more */
    v->fg_only = 0;
    return 1;
}

/* The running VM, at a point where its program may be dropped, goes on
 * with DOS function 4Ch in the program that runs now, and from there in
 * each of its parents (none of them runs its own code again). The code for
 * it lies in the FCBs of their PSPs, which the program loader filled and
 * nobody needs at the end. */
#define PSP_END 0x5C                /* MOV AX,4CFFh; INT 21h; JMP PSP_END */
#define PSP_FAIL 0x63               /* INT 24h: MOV AL,3; IRET */

static void psp_code(u16 psp, int root)
{
    static const u8 child[] = { 0xB8, 0xFF, 0x4C, 0xCD, 0x21, 0xEB, 0xF9, 0xB0, 0x03, 0xCF };
    static const u8 last[] = { 0xB8, 0x02, 0xD9, 0xCD, 0x2F, 0xEB, 0xF9, 0xB0, 0x03, 0xCF };  /* ends the VM */
    memcpy(low(((uptr)psp << 4) + PSP_END), root ? last : child, sizeof child);
}

static COLD void close_programs(struct regs *r)
{
    struct vm *v = vm_cur;
    kprintf("vm: VM %u is closed: its programs end\n", v->id);
    v->close_req = 2;
    v->close_at = vtd_ms();
    dpmi_vm_exit(v);                /* the program is a real-mode one again */
    winx_reset(v);
    v->crit = 0;
    v->tick_isr = v->kbd_isr = 0;
    u16 psp = vm_psp(), p = psp, root = v->root_psp;
    for (u32 guard = 0; p != root && p && guard < 32; guard++) {
        uptr a = (uptr)p << 4;
        u16 up = peek16(a + 0x16);
        if (up == p || !up || guard == 31)
            poke16(a + 0x16, up = root);    /* a shell that is its own parent */
        psp_code(p, 0);
        poke16(a + 0x0A, PSP_END);          /* where DOS goes on after it, */
        poke16(a + 0x0C, up);
        poke16(a + 0x12, PSP_FAIL);         /* with this INT 24h */
        poke16(a + 0x14, up);
        p = up;
    }
    psp_code(root, 1);
    if (!psp)
        psp = root;
    if (sda_lin)
        poke16(sda_lin, 0);         /* ErrorMode, InDOS: the call it waited in is dropped */
    poke16(0x24 * 4, PSP_FAIL);
    poke16(0x24 * 4 + 2, psp);
    r->eflags = EFL_VM | EFL_IOPL3 | EFL_IF | 2;
    r->cs = r->ss = r->v86_ds = r->v86_es = psp;
    r->v86_fs = r->v86_gs = 0;
    r->ds = r->es = r->fs = r->gs = 0;
    r->eip = PSP_END;
    r->esp = 0x100;                 /* its command tail is the stack */
}

/* IRQ 0 in a VM that is to be closed: 1 if r is another VM's now */
static int close_tick(struct regs *r)
{
    struct vm *v = vm_cur;
    u32 ms = vtd_ms() - v->close_at;
    if (v->id == 1 || in_dos(v) || vmm_nesting() || !((r->eflags & EFL_VM) || v->dh))
        return 0;
    if (v->close_req == 1) {
        if (ms >= CLOSE_BUSY_MS || vm_switchable(0))
            close_programs(r);
        return 0;
    }
    if (ms < CLOSE_MAX_MS)
        return 0;
    kprintf("vm: VM %u: DOS did not end its programs in %u ms\n", v->id, ms);
    outb(0x20, 0x60);
    vm_exit(r);
    return 1;
}

/* VCPI asked for in a DOS window (vcpi.c): there is none next to the
 * desktop, and the answer is no at once, as in a Windows 98 DOS box.
 * Many extenders (PMODE/W: Rayman) then use DPMI. A program that needs
 * VCPI (Privateer's JEMM) gives up and ends soon after: then its window
 * sees flag 40h in the screen header and offers MS-DOS mode, and clears
 * the flag with AL=0Fh (CL=1 ends the VM). */
#define VCPI_GIVES_UP_MS 15000

void vm_wants_vcpi(struct regs *r)
{
    struct vm *v = vm_cur;
    (void)r;
    if (!v->vcpi_psp)
        kprintf("vcpi: VM %u asks for VCPI in a window: none\n", v->id);
    v->vcpi_psp = vm_psp();
    v->vcpi_at = vtd_ms();
}

/* (dpmi.c) a client starts in this VM: its program went on without VCPI */
void vm_vcpi_dpmi(void)
{
    vm_cur->vcpi_psp = 0;
}

void vm_vcpi_end(u16 psp)
{
    struct vm *v = vm_cur;
    if (!v->vcpi_psp || v->vcpi_psp != psp)
        return;
    v->vcpi_psp = 0;
    if (vtd_ms() - v->vcpi_at >= VCPI_GIVES_UP_MS)
        return;
    kprintf("vcpi: VM %u's program ended without VCPI: its window offers MS-DOS mode\n", v->id);
    v->wants_vcpi = 1;
    wake_input_waiters();
}

/* ------------------------------------------------- DOS windows (API) */

u8 *vm_inst(struct vm *v, uptr a) { return inst_ptr(v, a); }

u16 vm_psp(void) { return sda_lin ? peek16(sda_lin + 0x10) : 0; }

struct vm *vm_display_owner(void) { return owner; }
int vm_display_depth(void) { return display_depth; }
u32 vm_display_res(void) { return display_res; }

u8 *vm_text(struct vm *v, u32 off)
{
    off &= 0x7FFF;
    if (v == vm_cur)
        return low(0xB8000 + off);
    if (v == vm_focus)
        return P2V(0xB8000 + off);
    return (u8 *)P2V(v->shadow[off >> 12]) + (off & 0xFFF);
}

void vm_text_dirty(struct vm *v, u32 off)
{
    u32 *pt = P2V(v->pt);
    pt[(0xB8000 >> 12) + ((off & 0x7FFF) >> 12)] |= 0x40;
}


static struct vm *vm_by_id(u32 id)
{
    return id >= 1 && id <= MAX_VMS && vm_alive(&vms[id - 1]) ? &vms[id - 1] : NULL;
}

/* AL=06h: a VM's text screen as the GUI draws it. A 16-byte header (mode,
 * columns, rows, flags, cursor column and row, cursor start and end line
 * as in CRTC registers 0Ah/0Bh, start offset in bytes, VM id, mouse
 * flags) and then the
 * character/attribute pairs. Changes are seen through the dirty bits of
 * the VM's video pages, so an idle window costs nothing to watch. */
static u32 api_screen(struct vm *t, u8 *dst, u32 size)
{
    u8 c[16], h[16], seen[12];
    if (t == vm_focus)
        crtc_read(c);
    else
        memcpy(c + 0x0A, t->crtc + 0x0A, 6);
    u32 cols = *inst_ptr(t, 0x44A), rows = *inst_ptr(t, 0x484) + 1u;
    if (cols < 40 || cols > 132)
        cols = 80;
    if (rows < 12 || rows > 60)
        rows = 25;
    u32 start = ((u32)c[0x0C] << 8 | c[0x0D]) * 2, cur = ((u32)c[0x0E] << 8 | c[0x0F]) * 2;
    if (start >= 0x8000)
        start = 0;
    u32 cells = cols * rows * 2;
    if (start + cells > 0x8000)
        cells = (0x8000 - start) & ~1u;
    u32 pos = cur >= start ? (cur - start) / 2 : 0;
    u8 mode = *inst_ptr(t, 0x449);

    int changed = 0;
    u32 *pt = P2V(t->pt);
    int gfx = vvga_on(t) && t != vm_focus;
    for (u32 i = 0; i < 8 && !gfx; i++) {
        u32 *e = &pt[(0xB8000 >> 12) + i];
        if (*e & 0x40) {
            *e &= ~0x40u;
            changed = 1;
        }
    }
    if (changed)
        mm_set_vm_pt(vm_cur->pt);   /* drop TLB entries with the dirty bit */
    if (gfx)
        changed = vvga_changed(t);  /* the picture is read with AL=0Eh */
    seen[0] = mode; seen[1] = (u8)cols; seen[2] = (u8)rows; seen[3] = (u8)(1 | t->wants_vcpi << 1 | (t->wx_state == 1) << 2);
    memcpy(seen + 4, c + 0x0A, 6);
    seen[10] = t == vm_focus; seen[11] = (u8)(t->wants_full | vmouse_flags(t) << 1);
    for (u32 i = 0; i < sizeof seen; i++)
        if (seen[i] != t->scr_seen[i]) {
            memcpy(t->scr_seen, seen, sizeof seen);
            changed = 1;
            break;
        }

    memset(h, 0, sizeof h);
    h[0] = mode;
    h[1] = (u8)cols;
    h[2] = (u8)rows;
    h[3] = (text_mode(t) ? 1 : 0) | (t == vm_focus ? 2 : 0) | (changed ? 4 : 0) |
           (t->dosbox ? 8 : 0) | (t->wants_full ? 0x10 : 0) | (gfx ? 0x20 : 0) |
           (t->wants_vcpi ? 0x40 : 0) | (t->wx_state == 1 ? 0x80 : 0);
    h[4] = (u8)(pos % cols);
    h[5] = (u8)(pos / cols < 255 ? pos / cols : 255);
    h[6] = c[0x0A];
    h[7] = c[0x0B];
    h[8] = (u8)start;
    h[9] = (u8)(start >> 8);
    h[10] = (u8)t->id;
    h[11] = vmouse_flags(t);
    h[12] = t->title_gen;
    u32 n = size < 16 ? size : 16;
    memcpy(dst, h, n);
    if (!(h[3] & 1))
        return n;                   /* graphics: the header only */
    for (u32 o = 0; o < cells && n < size;) {
        u32 a = start + o, k = 4096 - (a & 0xFFF);
        if (k > cells - o)
            k = cells - o;
        if (k > size - n)
            k = size - n;
        const u8 *src = t == vm_focus ? (const u8 *)P2V(0xB8000 + a)
                                      : (const u8 *)P2V(t->shadow[a >> 12]) + (a & 0xFFF);
        memcpy(dst + n, src, k);
        n += k;
        o += k;
    }
    return n;
}

/* AL=0Ch: characters (OEM code page) into the BIOS keyboard buffer of VM
 * t, as typed keys; how many fit. The scan code goes with the characters
 * of the US layout, 0 with the others (programs read AL). */
static u32 paste(struct vm *t, const u8 *c, u32 n)
{
    static const char row[4][14] = { "1234567890-=", "qwertyuiop[]", "asdfghjkl;'`", "zxcvbnm,./" };
    static const u8 row_scan[4] = { 0x02, 0x10, 0x1E, 0x2C };
    static const char shifted[] = "!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:\"~ZXCVBNM<>?";
    static const char plain[] = "1234567890-=qwertyuiop[]asdfghjkl;'`zxcvbnm,./";
    u16 start = *(u16 *)inst_ptr(t, 0x480), end = *(u16 *)inst_ptr(t, 0x482);
    if (start < 0x1E || end > 0x3E || end < start + 4)
        start = 0x1E, end = 0x3E;   /* outside the instance data: the usual buffer */
    u16 *head = (u16 *)inst_ptr(t, 0x41A), *tail = (u16 *)inst_ptr(t, 0x41C);
    u32 k = 0;
    for (; k < n; k++) {
        u16 nt = (u16)(*tail + 2);
        if (nt >= end)
            nt = start;
        if (nt == *head || *tail < start || *tail >= end)
            break;
        u8 ch = c[k], sc = 0;
        if (ch == '\r') sc = 0x1C;
        else if (ch == '\t') sc = 0x0F;
        else if (ch == ' ') sc = 0x39;
        else if (ch == 8) sc = 0x0E;
        else if (ch == 27) sc = 0x01;
        else if (ch >= 0x21 && ch < 0x7F) {
            u8 low_ch = ch;
            for (u32 i = 0; shifted[i]; i++)
                if ((u8)shifted[i] == ch)
                    low_ch = (u8)plain[i];
            for (u32 r = 0; r < 4 && !sc; r++)
                for (u32 i = 0; row[r][i]; i++)
                    if ((u8)row[r][i] == low_ch) {
                        sc = (u8)(row_scan[r] + i);
                        break;
                    }
            if (low_ch == '\\') sc = 0x2B;
        }
        *(u16 *)inst_ptr(t, 0x400 + *tail) = (u16)(ch | sc << 8);
        *tail = nt;
    }
    return k;
}

static void drop_owner(void)
{
    if (!owner)
        return;
    lfb_fence(0);
    lfb_pages = 0;
    lfb_banked = 0;
    kprintf("vm: display owner VM %u leaves\n", owner->id);
    owner = NULL;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].wants_full = 0;
}

void vm_owner_gone(void)
{
    display_depth = 0;
    display_res = 0;
    if (owner && owner_pm)
        drop_owner();
}

static void put_reg(u32 *reg, u32 v, int pm)
{
    if (pm)
        *reg = v;
    else
        SET16(*reg, v);
}

/* The DOS window functions, for V86 and protected-mode callers. es/ds are
 * the callers' segment bases, so ES:DI and DS:SI are flat addresses for a
 * 32-bit client. 0 on success, else an error code for AX. */
static u32 api(struct regs *r, uptr es_base, uptr ds_base, int pm)
{
    u32 di = pm ? r->edi : (r->edi & 0xFFFF), si = pm ? r->esi : (r->esi & 0xFFFF);
    u32 cx = pm ? r->ecx : (r->ecx & 0xFFFF);
    struct vm *t = vm_by_id(r->ebx & 0xFFFF);
    switch (r->eax & 0xFF) {
    case 0x03:
        SET16(r->eax, vm_cur->id);
        SET16(r->ebx, vm_count);
        SET16(r->ecx, vm_focus->id);
        return 0;
    case 0x04:
        if (!t)
            return 6;
        return t == vm_focus || set_focus(t, 0) ? 0 : 8;
    case 0x06: {
        uptr d = es_base + di;
        if (!t)
            return 6;
        if (!below_kernel(d, cx))
            return 7;
        u32 n = api_screen(t, (u8 *)d, cx);
        put_reg(&r->eax, n, pm);
        return 0;
    }
    case 0x07: {
        uptr a = ds_base + si;
        u32 k = 0;

        if (!t)
            return 6;
        if (!below_kernel(a, cx))
            return 7;
        while (k < cx && t->kq_n < 16)
            kq_push(t, ((const u8 *)a)[k++]);
        if (k)
            t->kbd_pending = 1;
        put_reg(&r->ecx, k, pm);
        return 0;
    }
    case 0x08:
        if (!t || t == owner)
            return 6;
        t->dosbox = 1;
        if (r->ecx & 2) {           /* ask the display owner for full screen */
            if (!owner || t == vm_focus)
                return t == vm_focus ? 0 : 8;
            t->wants_full = 1;      /* the owner sees EV_WANTFULL */
            wake_input_waiters();
            return 0;
        }
        if (r->ecx & 1)
            return t == vm_focus || set_focus(t, 0) ? 0 : 8;
        if (t != vm_focus)
            return 0;
        return owner && set_focus(owner, 1) ? 0 : 8;
    case 0x0F:                      /* a program ended for want of VCPI (vm_vcpi_end): CL=0 seen, 1 end the VM */
        if (!t || t->id == 1 || !t->wants_vcpi)
            return 6;
        t->wants_vcpi = 0;
        if (r->ecx & 1) {
            kprintf("vm: VM %u ends: its program runs without the desktop\n", t->id);
            vm_close(t);
        }
        return 0;
    case 0x18:                      /* the program with the window of a VM the caller created is gone: the VM ends too */
        if (!t || t->parent != vm_cur->id)
            return 6;
        kprintf("vm: VM %u has no window any more\n", t->id);
        vm_close(t);
        return 0;
    case 0x17:                      /* mode for the driver's next VDD queries */
        /* ECX depth (0: the boot setting, and the boot resolution too),
         * EDX height << 16 | width (0: keep the resolution) */
        if (!pm || vm_cur->id != 1 || vm_cur != vm_focus || (owner && owner != vm_cur))
            return 8;
        if (cx && cx != 8 && cx != 16 && cx != 24 && cx != 32)
            return 7;
        if (r->edx && ((r->edx & 0xFFFF) < 320 || (r->edx & 0xFFFF) > 4096 ||
                       (r->edx >> 16) < 100 || (r->edx >> 16) > 4096))
            return 7;
        display_depth = (int)cx;
        if (!cx)
            display_res = 0;
        else if (r->edx)
            display_res = r->edx;
        return 0;
    case 0x09:
        if (!(r->ecx & 1)) {
            if (owner != vm_cur)
                return 8;
            drop_owner();
            return 0;
        }
        if (owner && owner != vm_cur)
            return 8;
        drop_owner();
        if (pm && r->edx && vflat_has(r->edx, r->esi)) {
            lfb_banked = 1;         /* its pages come and go with the bank */
            lfb_fenced = 0;
        } else if (pm && r->edx && r->esi) {
            u32 lin = r->edx & ~0xFFFu, np = ((r->edx & 0xFFF) + r->esi + 4095) / 4096;
            u32 phys = mm_lin2phys(lin);
            /* A driver whose mini-VDD mapped the frame buffer draws in the
             * system arena: at the kernel's device mapping (_MapPhysToLinear)
             * or in pages the VxD reserved itself (ATI2VXAA.VXD). There the
             * range has to be a card's memory. */
            if (lin < 0x400000u || np - 1 > (0xFFFFFFFFu - lin) / 4096 || phys == 0xFFFFFFFFu)
                return 7;
            if (!below_kernel(lin, np * 4096) && !mm_is_device(lin, np) && mm_frame_is_ram(phys >> 12))
                return 7;
            for (u32 i = 1; i < np; i++)
                if (mm_lin2phys(lin + i * 4096) != phys + i * 4096)
                    return 7;       /* must be one physical range */
            lfb_lin = lin;
            lfb_phys = phys;
            lfb_pages = np;
            lfb_flags = mm_page_flags(lin);
            lfb_fenced = 0;
        }
        owner = vm_cur;
        owner_pm = pm;
        owner_ev = 0;
        if (vm_focus != owner)
            lfb_fence(1);
        kprintf("vm: VM %u is the display owner%s\n", owner->id, lfb_pages || lfb_banked ? ", frame buffer fenced while away" : "");
        return 0;
    case 0x0B:                      /* the mouse in a DOS window */
        if (!t || !t->dosbox || t == owner)
            return 6;
        if (t != vm_focus)
            vmouse_abs(t, (s16)r->ecx, (s16)r->edx, r->edi & 0xFFFF, (u8)(r->esi & 7), (s8)(r->esi >> 8));
        return 0;
    case 0x0C: {                    /* characters for a VM's keyboard buffer (paste) */
        uptr a = ds_base + si;
        u32 k = 0;
        if (!t || t == owner)
            return 6;
        if (!below_kernel(a, cx))
            return 7;
        k = paste(t, (const u8 *)a, cx);  /* the VM sees them at its next INT 16h */
        put_reg(&r->ecx, k, pm);
        return 0;
    }
    case 0x0E: {                    /* the picture of a window in a graphics mode */
        uptr d = es_base + di;
        if (!t)
            return 6;
        if (!below_kernel(d, cx))
            return 7;
        if (!vvga_on(t) || t == vm_focus)
            return 8;
        u32 n = vvga_frame(t, (u8 *)d, cx, r->edx & 1);
        put_reg(&r->eax, n, pm);
        return 0;
    }
    case 0x10: case 0x11: case 0x12: case 0x13:     /* Windows programs from DOS VMs */
        return winx_api(t, r->eax & 0xFF, r, es_base, ds_base, pm);
    case 0x19: case 0x1A: case 0x1B:    /* a Win32 process runs its program */
        return pm ? 9 : dstd_api(r->eax & 0xFF, r);
    case 0x15: case 0x16:           /* the DOS programs' clipboard and the desktop's */
        return vmclip_api(r->eax & 0xFF, r, es_base, ds_base, pm);
    case 0x14: {                    /* the titles its programs set (INT 2Fh AX=168Eh) */
        uptr d = es_base + di;
        u32 a, b;
        if (!t)
            return 6;
        if (!below_kernel(d, cx))
            return 7;
        a = strlen(t->app_title) + 1;
        b = strlen(t->vm_title) + 1;
        if (cx < a + b)
            return 7;
        memcpy((char *)d, t->app_title, a);
        memcpy((char *)d + a, t->vm_title, b);
        put_reg(&r->eax, a + b, pm);
        return 0;
    }
    case 0x0D:                      /* test mode: lose the next keyboard IRQ */
        if (!boot.testmode)
            return 1;
        kbd_lose_next = 1;
        return 0;
    case 0x0A: {
        if (owner != vm_cur)
            return 8;
        u32 ev = owner_ev, req = 0;
        owner_ev = 0;
        for (u32 i = 0; i < MAX_VMS; i++)
            if (vms[i].wants_full && vm_alive(&vms[i]) && &vms[i] != vm_focus) {
                ev |= EV_WANTFULL;  /* until it is done: level, not edge */
                req = vms[i].id;
            }
        SET16(r->eax, ev);
        SET16(r->ebx, req);
        SET16(r->ecx, vm_focus->id);
        return 0;
    }
    }
    return 1;
}

/* VBE bank switching through the window function. A program that takes
 * the far pointer from the mode information (4F01h, WinFuncPtr at 0Ch)
 * calls it with BX = window and DX = position, as 4F05h. SeaVGABIOS's
 * entry for that call starts with CLI and ends with RETF, so the caller
 * goes on with interrupts off: The 7th Guest then waits for ever for a
 * frame its timer interrupt counts. A VESA BIOS leaves IF as it was. So
 * mode information that names a window function gets the kernel's own
 * instead: it makes the call as INT 10h AX=4F05h, whose IRET gives the
 * caller its flags back. */
static u16 vbe_seg, vbe_info_off, vbe_win_off, vbe_call_off;
static u16 mode_seg, mode_off;

static void vbe_info_back(struct regs *r)
{
    u32 wf = r->v86_es * 16u + (u16)r->edi + 0x0C;
    if ((u16)r->eax == 0x004F && peek32(wf))
        poke32(wf, (u32)vbe_seg << 16 | vbe_win_off);
    v86_iret(r);                        /* the frame vbe_int10 pushed */
}

static void vbe_win(struct regs *r)
{
    SET16(r->eax, 0x4F05);
    r->cs = vbe_seg;                    /* the caller's far return stays */
    r->eip = vbe_call_off;
}

static void vbe_call_back(struct regs *r)
{
    v86_retf(r);
}

static void mode_back(struct regs *r)
{
    vm_mode_set_end();
    v86_iret(r);
}

/* r is at an INT vec instruction in V86 mode: make the call from the stub
 * at seg:off, whose callback returns behind the instruction */
static void int_by_stub(struct regs *r, u16 seg, u16 off)
{
    u16 sp = (u16)(r->esp - 6);
    uptr st = r->ss << 4;
    poke16(st + sp, (u16)(r->eip + 2));
    poke16(st + (u16)(sp + 2), (u16)r->cs);
    poke16(st + (u16)(sp + 4), (u16)r->eflags);
    SET16(r->esp, sp);
    r->cs = seg;
    r->eip = off;
}

/* INT 10h AH=00h of the VM that has the screen, while a VxD has VGA ports */
int vga_mode_int10(struct regs *r)
{
    if (!mode_seg || !vm_mode_set_begin(0x10, r->eax))
        return 0;
    int_by_stub(r, mode_seg, mode_off);
    return 1;
}

static INIT void vbe_init(void)
{
    u16 s1, s2, s3;
    if (!v86_int_stub(0x10, mode_back, &mode_seg, &mode_off))
        mode_seg = 0;
    if (!v86_int_stub(0x10, vbe_info_back, &s1, &vbe_info_off) ||
        !v86_callback_try(vbe_win, &s2, &vbe_win_off) ||
        !v86_int_stub(0x10, vbe_call_back, &s3, &vbe_call_off) || s1 != s2 || s2 != s3) {
        kprintf("vm: no V86 stubs: VBE window functions go to the BIOS\n");
        return;
    }
    vbe_seg = s1;
}

/* INT 10h AX=4F01h (any VM): through the stub, so that vbe_info_back
 * sees the mode information. r is at the INT instruction. */
int vbe_int10(struct regs *r)
{
    if ((u16)r->eax != 0x4F01 || !vbe_seg || (r->cs == vbe_seg && (u16)r->eip == vbe_info_off))
        return 0;
    int_by_stub(r, vbe_seg, vbe_info_off);
    return 1;
}

/* The running VM waits until the GUI has made it full screen; what it did
 * runs again then. Returns 1: the trap is dealt with. */
int vm_want_full(struct regs *r)
{
    vm_cur->wants_full = 1;
    wake_input_waiters();
    vm_yield(r);
    return 1;
}

/* the INT n (or other two-byte instruction) is done */
static int skip_int(struct regs *r)
{
    SET16(r->eip, r->eip + 2);
    return 1;
}

/* INT 10h from a VM in a DOS window: a graphics mode needs the real
 * screen. The VM waits (retrying the INT) until the GUI has made it full
 * screen, as 9x suspends a windowed DOS box that cannot run in a window. */
COLD int vm_int10(struct regs *r)
{
    struct vm *v = vm_cur;
    if (!owner || v == vm_focus || !v->dosbox)
        return 0;
    u16 ax = (u16)r->eax;
    u8 m = ax & 0x7F;
    if ((ax >> 8) == 0x00 && vvga_mode_ok(m) && vvga_set_mode(v, (u8)ax)) {
        vga_mode_writes(v);
        return skip_int(r);         /* a graphics mode the window can show */
    }
    /* a text mode: from a graphics mode back to text, or text again (a
     * setup program's mode 3 at its start). Never through the BIOS: its
     * mode set would program the real VGA under the desktop. */
    if ((ax >> 8) == 0x00 && (m <= 3 || m == 7)) {
        if (vvga_on(v))
            vvga_off(v);
        text_reset(v, !(ax & 0x80));
        if (m <= 1) {
            *inst_ptr(v, 0x449) = m;
            *inst_ptr(v, 0x44A) = 40;
            *inst_ptr(v, 0x44C) = 0x08;
        }
        vga_mode_writes(v);
        return skip_int(r);
    }
    if ((ax >> 8) == 0x05 && !vvga_on(v)) {
        /* the display page of a text mode. The BIOS would also move the
         * card's own display start (SeaVGABIOS writes QEMU's VBE offset
         * registers), shifting the desktop: set what it sets in the VM */
        u8 pg = (u8)ax;
        if (pg < 8) {
            u32 size = *inst_ptr(v, 0x44C) | (u32)*inst_ptr(v, 0x44D) << 8;
            u32 start = (pg * size) & 0xFFFF, cols = *inst_ptr(v, 0x44A);
            u32 at = start / 2 + *inst_ptr(v, 0x451 + pg * 2u) * cols + *inst_ptr(v, 0x450 + pg * 2u);
            *inst_ptr(v, 0x44E) = (u8)start;
            *inst_ptr(v, 0x44F) = (u8)(start >> 8);
            *inst_ptr(v, 0x462) = pg;
            v->crtc[0x0C] = (u8)(start >> 9);
            v->crtc[0x0D] = (u8)(start >> 1);
            v->crtc[0x0E] = (u8)(at >> 8);
            v->crtc[0x0F] = (u8)at;
        }
        return skip_int(r);
    }
    if (vvga_on(v) && ax != 0x4F02 && (ax >> 8) != 0x00 && vvga_int10(r)) {
        if ((ax >> 8) == 0x0B || ax == 0x1000 || ax == 0x1001 || ax == 0x1002 || ax == 0x1003 || ax == 0x1010 ||
            ax == 0x1012 || ax == 0x1013 || ax == 0x101B)
            vga_mode_writes(v);     /* it changed colours */
        return 1;
    }
    if (ax == 0x4F05 && !vvga_on(v)) {
        /* The bank of a window at A000h: the VM has none in text mode, and
         * the bank register is the desktop's. The BIOS would work it out
         * from registers of its chip, which are not in the VM (a MediaGX's
         * divides by the bank size it reads there, and never returns). */
        SET16(r->eax, 0x004F);
        if ((r->ebx >> 8 & 0xFF) == 1)
            SET16(r->edx, 0);
        return skip_int(r);
    }
    if (!((ax >> 8) == 0x00 && m > 3 && m != 7) && ax != 0x4F02)
        return 0;
    if (!v->wants_full)
        kprintf("vm: VM %u sets a graphics mode in a window, waits for full screen\n", v->id);
    return vm_want_full(r);
}

/* INT 2Fh AX=1681h/1682h (begin and end a critical section: the VM is
 * not switched out meanwhile) and AX=168Eh (DX=0 set the program's title
 * from ES:DI, DX=1 set the VM's title, DX=2 and 3 read them into ES:DI,
 * CX bytes; AX=1 done, 0 not), in the VM as in Windows 98's DOS boxes.
 * es: ES's base, di: DI or EDI. 1 if done here. */
static COLD int title_call(struct regs *r, uptr es, u32 di)
{
    struct vm *v = vm_cur;
    u32 fn = r->edx & 0xFFFF, cx = r->ecx & 0xFFFF;
    char *t = fn & 1 ? v->vm_title : v->app_title;
    u32 max = fn & 1 ? sizeof v->vm_title : sizeof v->app_title;
    uptr a = es + di;
    SET16(r->eax, 0);
    if (fn > 3)
        return 1;
    if (fn < 2) {
        u32 n = 0;
        while (n < max - 1 && below_kernel(a + n, 1) && *(const char *)(a + n))
            n++;
        if (!below_kernel(a, n + 1))
            return 1;
        memcpy(t, (const char *)a, n);
        t[n] = 0;
        if (fn == 0)
            v->app_title_psp = vm_psp();
        v->title_gen++;
        wake_input_waiters();
    } else {
        if (!cx || !below_kernel(a, cx))
            return 1;
        u32 n = strlen(t);
        if (n > cx - 1)
            n = cx - 1;
        memcpy((char *)a, t, n);
        ((char *)a)[n] = 0;
    }
    SET16(r->eax, 1);
    return 1;
}

static void crit_call(struct regs *r)
{
    struct vm *v = vm_cur;
    if ((u8)r->eax == 0x81) {
        if (!v->crit)
            v->crit_at = vtd_ms();
        if (v->crit < 255)
            v->crit++;
    } else if (v->crit) {
        v->crit--;
    }
}

int vm_int2f_pm(struct regs *r)
{
    u16 ax = (u16)r->eax;
    if (!vm_cur || vm_cur->id == 1)
        return 0;
    if (ax == 0x1681 || ax == 0x1682) {
        crit_call(r);
        return 1;
    }
    if (ax == 0x168E)
        return title_call(r, dpmi_sel_base((u16)r->es), dpmi_ss_big((u16)r->cs) ? r->edi : (r->edi & 0xFFFF));
    if ((ax >> 8) == 0x17)          /* the clipboard */
        return vmclip_call(r, dpmi_sel_base((u16)r->es), dpmi_ss_big((u16)r->cs) ? r->ebx : (r->ebx & 0xFFFF));
    return 0;
}

/* A DOS program ends: what it held of the VM goes. */
void vm_prog_end(u16 psp)
{
    struct vm *v = vm_cur;
    if (!v)
        return;
    v->crit = 0;
    if (v->app_title[0] && v->app_title_psp == psp) {
        v->app_title[0] = 0;
        v->title_gen++;
        wake_input_waiters();
    }
}

/* a DOS VM runs under Windows 98 (4.10, enhanced mode), as its programs
 * see in a Windows 98 DOS box: setup programs then write their Windows
 * shortcuts */
int vm_win_version(struct regs *r)
{
    u16 ax = (u16)r->eax;
    if (ax != 0x1600 && ax != 0x160A)
        return 0;
    if (ax == 0x1600) {
        SET16(r->eax, 0x0A04);
    } else {
        SET16(r->eax, 0);
        SET16(r->ebx, 0x040A);
        SET16(r->ecx, 3);
    }
    return 1;
}

/* INT 2Fh AH=D9h:
 *   AL=00 install check: AL=FFh, BX='W9'
 *   AL=01 create a VM as a copy of this one: CF=0, AX=new VM id in the
 *         caller and AX=0 in the new VM (which runs on from the same point).
 *         Also from a DPMI client's real-mode code (INT 31h/0301h): the
 *         new VM gets the real-mode vectors as they were before the client
 *   AL=02 end this VM (not VM 1); does not return
 *   AL=03 AX=this VM's id, BX=number of VMs, CX=focused VM
 *   AL=04 BX=VM to focus; CF=1 if not possible (no such VM, graphics mode)
 *   AL=05 give up the rest of the time slice
 * DOS windows (also from protected mode, with flat ES:EDI and DS:ESI):
 *   AL=06 BX=VM, ES:DI=buffer, CX=size: read the VM's screen (api_screen),
 *         AX=bytes stored
 *   AL=07 BX=VM, DS:SI=scan codes (set 1), CX=count: queue keys for the VM,
 *         CX=bytes taken (the queue holds 16)
 *   AL=08 BX=VM, CL=1 full screen (the current screen must be in a text
 *         mode: the GUI sets mode 3 first), CL=0 back into its window,
 *         CL=2 ask the GUI to make it full screen (Alt+Enter in a DOS
 *         window program): the GUI gets event 2 as for a graphics mode
 *   AL=09 CL=1 make this VM the display owner (the GUI); from protected
 *         mode EDX=frame buffer linear address, ESI=size (0: none). CL=0
 *         unregister. A DPMI owner is unregistered when the client ends
 *   AL=0A owner only: AX=events (1 the screen is yours again: set your
 *         mode and repaint, 2 VM BX wants full screen, 4 a DOS window's VM
 *         ended, 8 a VM went full screen), CX=focused VM
 *   AL=0B BX=VM in a window, CX, DX = the mouse pointer in the window
 *         (pixels, signed), SI = buttons (bit 0 left, 1 right, 2 middle) |
 *         wheel notches << 8 (signed, toward the user positive), DI = the
 *         character cell's width | height << 8: its INT 33h (vmouse.c)
 *         gets the position and the buttons
 *   AL=0C BX=VM, DS:SI=characters (OEM code page), CX=count: into the
 *         VM's BIOS keyboard buffer (paste), CX=characters taken
 *   AL=0D test mode only (W98RW /T): the next keyboard IRQ is lost, its
 *         byte stays in the controller (DOSWTEST checks that the kernel
 *         still delivers it, kbd_watch); AX=1 otherwise
 *   AL=0E BX=VM in a window in a graphics mode, ES:DI=buffer, CX=size,
 *         DX bit 0 = only if it changed: its picture (vvga_frame: 16-byte
 *         header, the DAC, a byte per pixel), AX=bytes stored
 *   AL=0F BX=VM whose program asked for VCPI (screen header flag 40h):
 *         CL=0 no (VCPI answers 84h until the program ends), CL=1 end the
 *         VM (its program is to run without the desktop)
 *   AL=10h-13h a Windows program that a DOS VM starts (winexec.c,
 *         winx_api): the window takes the request (10h) and answers (11h);
 *         START.COM asks (12h) and gets the answer (13h)
 *   AL=14h BX=VM, ES:DI=buffer, CX=size: the titles its programs set
 *         with INT 2Fh AX=168Eh, the program's and the VM's, each ended
 *         by a zero (empty: none); AX=bytes stored. The screen header's
 *         byte 12 changes when one does
 *   AL=17h protected mode, foreground system VM: ECX=8 or 16 for
 *         VDD's DISPLAYINFO, 0 to use the boot setting again. A driver
 *         may map its frame buffer above the range accepted by AL=09.
 *   AL=19h-1Bh the first program of a VM that a Win32 process runs a DOS
 *         program in (dosstd.c, dstd_api)
 * The screen header's byte 3 has flag 80h while the VM waits for its
 * window to start a Windows program (AL=10h).
 * The screen header's byte 11 (AL=06h) is the VM's mouse: 1 a program
 * reset INT 33h, 2 its cursor is shown.
 * Errors: CF=1, AX=1 no free VM or unknown function, 3 called inside
 * DOS, 4 DOS not supported, 5 not enough memory, 6 no such VM, 7 bad
 * buffer, 8 not possible now, 9 not from protected mode. INT 2Fh AX=1680h
 * (release time slice) also yields. */
int vm_int2f(struct regs *r)
{
    u16 ax = (u16)r->eax;
    if ((ax == 0x1681 || ax == 0x1682 || ax == 0x168E) && vm_cur && vm_cur->id != 1) {
        if (ax == 0x168E)
            title_call(r, (uptr)r->v86_es << 4, r->edi & 0xFFFF);
        else
            crit_call(r);
        v86_iret(r);
        return 1;
    }
    if ((ax >> 8) == 0x17 && vmclip_call(r, (uptr)r->v86_es << 4, r->ebx & 0xFFFF)) {
        v86_iret(r);
        return 1;
    }
    if (ax == 0x1680) {
        r->eax &= ~0xFFu;
        v86_iret(r);
        vm_yield(r);
        return 1;
    }
    /* VM 1 (the desktop's, or a program that runs without it) answers as
     * plain DOS */
    if (vm_cur && vm_cur->id != 1 && vm_win_version(r)) {
        v86_iret(r);
        return 1;
    }
    if ((ax >> 8) != 0xD9)
        return 0;
    switch (ax & 0xFF) {
    case 0x00:
        SET16(r->eax, 0xD9FF);
        SET16(r->ebx, 0x5739);
        break;
    case 0x01:
        vm_fork(r);
        return 1;
    case 0x02:
        vm_exit(r);
        return 1;
    case 0x05:
        v86_iret(r);
        vm_yield(r);
        return 1;
    default: {
        u32 e = api(r, (uptr)r->v86_es << 4, (uptr)r->v86_ds << 4, 0);
        v86_iret(r);                /* the flags come from the INT frame */
        if (e) {
            SET16(r->eax, e);
            r->eflags |= EFL_CF;
        } else {
            r->eflags &= ~EFL_CF;
        }
        return 1;
    }
    }
    v86_iret(r);
    return 1;
}

/* INT 2Fh AH=D9h from a DPMI client (EIP is past the INT already). */
void vm_api_pm(struct regs *r, uptr es_base, uptr ds_base)
{
    u32 e = 0;
    switch (r->eax & 0xFF) {
    case 0x00:
        SET16(r->eax, 0xD9FF);
        SET16(r->ebx, 0x5739);
        break;
    case 0x01: case 0x02:
        e = 9;
        break;
    case 0x05:
        r->eflags &= ~EFL_CF;
        vm_yield(r);
        return;
    default:
        e = api(r, es_base, ds_base, 1);
        break;
    }
    if (e) {
        SET16(r->eax, e);
        r->eflags |= EFL_CF;
    } else {
        r->eflags &= ~EFL_CF;
    }
}

/* --------------------------------------------------------------- init */

INIT void vm_init(void)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].id = i + 1;
    struct vm *v = &vms[0];
    v->state = VM_READY;
    v->pt = mm_vm_pt();
    v->vbase[0] = 0x08;
    v->vbase[1] = 0x70;
    vm_cur = vm_focus = v;
    vm_count = 1;
    scratch = frame_must();
    inst_init();
    ebda_init();
    fpu_init();
    v86_port_hook_off(0x60, kbd_in, kbd_out);
    v86_port_hook_off(0x64, kbd_in, kbd_out);
    for (u16 p = 0x3B0; p < 0x3E0; p++)
        v86_port_hook_off(p, vga_in, vga_out);
    kbd_traps(0);
    vga_traps(VGA_FREE);
    vmouse_init();
    vbe_init();
    kprintf("vm: VM 1 ready, %u bytes of instance data, FPU %s\n",
            inst_len, fpu_present ? "yes" : "no");
}
