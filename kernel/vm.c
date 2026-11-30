/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual machines: the part of the 9x VMM that runs several DOS boxes.
 *
 * Memory. VM 1 is the DOS that loaded us, identity mapped. A new VM is a
 * copy of its parent from the caller's memory block up to the top of
 * conventional memory, as WIN386 treats the memory below WIN.COM: the DOS
 * kernel, drivers and TSRs below that point are global (the same frames in
 * every VM), the rest is private, up to and with the page that holds the
 * BIOS's extended data area (whose bytes vm_switch carries from VM to VM,
 * so the EBDA itself stays global). Free blocks below that point are marked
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
 * Scheduling. Round robin on the timer, about 20 ms per slice, never while
 * a VM is inside a hardware interrupt handler. HLT, INT 2Fh AX=1680h and
 * waiting for DOS give the CPU away early.
 *
 * Screen and keyboard (VDD/VKD). One VM has the focus: it owns the real
 * text screen and gets the keys. The others write to shadow copies of the
 * text video memory and their CRTC writes are kept for later. Ctrl+Alt+F1
 * .. F8 move the focus to VM 1..8, between text-mode VMs.
 *
 * API: INT 2Fh AH=D9h, see vm_int2f. */
#include "kernel.h"
#include "bootinfo.h"

struct vm vms[MAX_VMS];
struct vm *vm_cur, *vm_focus;
u32 vm_count;

#define SLICE 23864                 /* PIT counts in 20 ms */
#define INST_MAX 4096
static u32 slice_used;
int vm_trace;                         /* log every VM switch */
static u32 scratch;                 /* background VMs' graphics memory */
static struct vm *fpu_owner;
static int fpu_present;

static uptr lin(u32 seg, u32 off) { return (seg << 4) + (off & 0xFFFF); }
static void *low(uptr a) { LAUNDER(a); return (void *)a; }
#define SET16(f, v) ((f) = ((f) & 0xFFFF0000u) | ((v) & 0xFFFF))

/* ------------------------------------------------------- instance data */

static struct { uptr lin; u32 len; } inst[10];
static u32 ninst, inst_len;
static uptr sda_lin, lol_lin;

static void inst_add(uptr a, u32 len)
{
    if (ninst < 10 && inst_len + len <= INST_MAX) {
        inst[ninst].lin = a;
        inst[ninst++].len = len;
        inst_len += len;
    }
}

static void inst_init(void)
{
    inst_add(0x000, 0x400);         /* interrupt vectors */
    inst_add(0x417, 0x27);          /* keyboard flags and buffer */
    inst_add(0x449, 0x1E);          /* video mode, cursor, CRTC base */
    inst_add(0x46C, 0x05);          /* timer ticks: each VM's BIOS counts its own */
    inst_add(0x480, 0x0B);          /* keyboard buffer bounds, EGA info */
    inst_add(0x496, 0x02);          /* enhanced keyboard flags */
    inst_add(0x4A8, 0x04);          /* video save pointer */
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
    }
    if (boot.lol_seg) {
        lol_lin = lin(boot.lol_seg, boot.lol_off);
        u16 co = peek16(lol_lin + 0x16), cs = peek16(lol_lin + 0x18);
        u8 n = peek8(lol_lin + 0x21);
        if (cs && n && n <= 26)
            inst_add(lin(cs, co), n * 0x58u);   /* current directories */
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

static int alive(struct vm *v) { return v->state != VM_FREE && v->state != VM_ZOMBIE; }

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
    return (ip >= 0xC0000 && ip < 0x100000) || (sp >= 0xC0000 && sp < 0x100000);
}

/* May the running VM be switched out now? Not while a hardware interrupt
 * handler (other than own_irq's) is still running, nor inside the BIOS. */
int vm_switchable(u32 own_irq)
{
    if (in_bios(vm_frame) || vmm_nesting())
        return 0;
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
    if (r->eflags & EFL_VM)
        v86_reflect(r, vpic_vector(irq));
    else
        dpmi_irq(r, vpic_vector(irq));
}

static int kbd_due(struct regs *r)
{
    struct vm *v = vm_cur;
    if (!v->kbd_pending || v->kbd_isr || (v->vimr & 2))
        return 0;
    v->kbd_pending = 0;
    if (vm_count > 1 && !v->kq_n && (r->eflags & EFL_VM))
        return 0;
    if ((vm_count == 1 || !(r->eflags & EFL_VM)) && (inb(0x64) & 0x21) != 0x01)
        return 0;                   /* the VM polled the byte meanwhile */
    v->kbd_isr = 1;
    return 1;
}

/* Virtual interrupts that wait for the VM to enable interrupts. A V86 VM
 * in a loop without traps gives us one event per timer tick, so there we
 * deliver all that are due at once, nested: the least urgent first, so the
 * most urgent handler runs first and returns into the next one with
 * interrupts off, as a real PIC would have it. (Before, a VM that had
 * missed timer ticks got only those, one per tick, and a VxD's or its own
 * IRQ behind them could wait for ever.) */
void vm_deliver_pending(struct regs *r)
{
    struct vm *v = vm_cur;
    if (!(r->eflags & EFL_IF))
        return;
    if (!(r->eflags & EFL_VM)) {    /* protected mode: one at a time */
        if (v->tick_pending && !(v->vimr & 1)) {
            v->tick_pending--;
            vm_raise(r, 0);
        } else if (kbd_due(r)) {
            vm_raise(r, 1);
        } else if (v->virr) {
            vpicd_deliver(r);
        }
        return;
    }
    if (v->virr)
        vpicd_deliver(r);
    if (kbd_due(r))
        vm_raise(r, 1);
    if (v->tick_pending && !(v->vimr & 1)) {
        v->tick_pending--;
        vm_raise(r, 0);
    }
}

/* --------------------------------------------------- I/O trap policy */

static void kbd_traps(int on);
static void vga_traps(int on);

static void apply_traps(void)
{
    kbd_traps(vm_count > 1);
    vga_traps(vm_cur != vm_focus);
    vdmad_trap(vm_cur->id != 1);
    vmm_apply_traps(vm_cur);
}

/* ---------------------------------------------------------- switching */

static void vm_switch(struct regs *r, struct vm *next)
{
    struct vm *v = vm_cur;
    if (next == v)
        return;
    if (vm_trace)
        kprintf("vm: %u(%u) -> %u(%u) at %x:%x\n", v->id, v->state, next->id, next->state, next->regs.cs, next->regs.eip);
    v->regs = *r;
    inst_save(v);
    /* The page with the EBDA is private (DOS memory reaches into it) but
     * the EBDA itself is the BIOS's, one for all VMs: it moves along. */
    static u8 ebda[4096];
    uptr eb = boot.conv_kb * 1024u, ee = (eb + 0xFFFu) & ~0xFFFu;
    if (ee > eb)
        memcpy(ebda, low(eb), ee - eb);
    vm_cur = next;
    mm_set_vm_pt(next->pt);
    if (ee > eb)
        memcpy(low(eb), ebda, ee - eb);
    inst_load(next);
    *r = next->regs;
    next->state = VM_READY;
    slice_used = 0;
    if (fpu_present)
        write_cr0(read_cr0() | 8);  /* TS: the FPU follows on first use */
    apply_traps();
    vm_deliver_pending(r);
}

/* May VM v enter DOS for function fn now? Not while another VM is inside
 * DOS, unless that VM is parked in DOS's idle loop. */
static int gate_open(struct vm *v, u8 fn)
{
    (void)fn;                       /* kept for per-function rules */
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w == v || !alive(w) || !in_dos(w))
            continue;
        if (w->state != VM_PARKED)
            return 0;
    }
    return 1;
}

static int eligible(struct vm *v)
{
    switch (v->state) {
    case VM_READY:
        return 1;
    case VM_BLOCKED:
        return gate_open(v, v->blocked_fn);
    case VM_PARKED:
        if (!gate_open(v, 0))
            return 0;
        for (u32 i = 0; i < MAX_VMS; i++)
            if (vms[i].state == VM_BLOCKED && gate_open(&vms[i], vms[i].blocked_fn))
                return 0;           /* let the waiting VM use DOS first */
        return 1;
    }
    return 0;
}

/* The focused VM has keys waiting: it should run soon. */
static int urgent(struct vm *w)
{
    return w == vm_focus && (w->kq_n || w->kbd_pending);
}

static struct vm *pick_next(void)
{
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
    if (vm_count < 2 || !vm_switchable(0xFF))
        return;
    struct vm *n = pick_next();
    if (n)
        vm_switch(r, n);
}

/* INT 21h (fn = AH) or another DOS entry: 1 if the VM has to wait; then r
 * is another VM. rewind = bytes to step back so the VM retries the call. */
int vm_dos_gate(struct regs *r, u8 fn, u32 rewind)
{
    struct vm *v = vm_cur;
    if (vm_count < 2 || in_dos(v) || !vm_switchable(0xFF))
        return 0;
    if (gate_open(v, fn)) {
        /* A VM parked inside DOS can only go on while no other VM is in
         * DOS. One that keeps calling DOS hands over here, outside DOS,
         * once its slice is used up. */
        for (u32 i = 0; i < MAX_VMS; i++) {
            struct vm *w = &vms[i];
            if (w != v && w->state == VM_PARKED && eligible(w) &&
                (slice_used >= SLICE || urgent(w))) {
                v->state = VM_BLOCKED;
                v->blocked_fn = fn;
                r->eip -= rewind;
                vm_switch(r, w);
                return 1;
            }
        }
        return 0;
    }
    v->state = VM_BLOCKED;
    v->blocked_fn = fn;
    struct vm *n = pick_next();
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
 * loop too (another console reader) gets its turn after a while. */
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
            (w->state == VM_PARKED && (slice_used >= SLICE / 4 || urgent(w) || v != vm_focus)))
            to = w;
    }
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
 * parks there when another VM wants DOS. */
int vm_int16(struct regs *r)
{
    struct vm *v = vm_cur;
    u8 ah = (u8)(r->eax >> 8);
    if (vm_count < 2 || (ah != 0x00 && ah != 0x10) || peek16(0x41A) != peek16(0x41C) ||
        !vm_switchable(0xFF))
        return 0;
    struct vm *to = NULL;
    if (in_dos(v)) {
        v->state = VM_PARKED;
        for (u32 i = 0; i < MAX_VMS && !to; i++) {
            struct vm *w = &vms[i];
            if (w != v && eligible(w) && (w->state != VM_PARKED ||
                slice_used >= SLICE / 4 || urgent(w) || v != vm_focus))
                to = w;
        }
    } else {
        to = pick_next();
    }
    if (to)
        vm_switch(r, to);
    else
        v->state = VM_READY;
    return 1;                       /* retry the INT 16h */
}

#define TICK_BACKLOG 4

void vm_irq0(struct regs *r)
{
    struct vm *v = vm_cur;
    vtd_ms();                       /* keeps the system clock going */
    /* Every VM's timer runs in real time, as with VTD in 9x: a VM that is
     * not running collects its ticks and gets them when it runs again
     * (at most TICK_BACKLOG, so a long wait does not turn into a burst). */
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *w = &vms[i];
        if (w != v && w->state != VM_FREE && w->state != VM_ZOMBIE &&
            vtd_tick(w) && w->tick_pending < TICK_BACKLOG)
            w->tick_pending++;
    }
    int due = vtd_tick(v);
    if (due && v->tick_pending < TICK_BACKLOG)
        v->tick_pending++;
    due = v->tick_pending != 0;
    if (due)
        v->tick_pending--;
    if (slice_used < SLICE * 64)
        slice_used += vtd_real_period;
    if (vm_count > 1 && slice_used >= SLICE) {
        struct vm *n = vm_switchable(0) ? pick_next() : NULL;
        if (n) {
            outb(0x20, 0x60);       /* specific EOI, IRQ 0 */
            v->tick_pending += (u8)due;
            vm_switch(r, n);
            return;
        }
    }
    if (due && !(v->vimr & 1)) {
        vm_raise(r, 0);             /* the VM's handler sends the EOI */
        return;
    }
    outb(0x20, 0x60);
}

/* ------------------------------------------------------------------ FPU */

static void fpu_init(void)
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
    fpu_owner = vm_cur;
}

int vm_nm(struct regs *r)
{
    (void)r;
    if (!fpu_present || !(read_cr0() & 8))
        return 0;
    __asm__ volatile("clts");
    struct vm *v = vm_cur;
    if (fpu_owner != v) {
        if (fpu_owner) {
            __asm__ volatile("fnsave %0" : "=m"(fpu_owner->fpu));
            fpu_owner->fpu_valid = 1;
        }
        if (v->fpu_valid)
            __asm__ volatile("frstor %0" :: "m"(v->fpu));
        else
            __asm__ volatile("fninit");
        fpu_owner = v;
    }
    return 1;
}

/* ------------------------------------------------- screen focus (VDD) */

static int vga_trapped = -1;
static u32 vga_in(u16 port, int size);
static void vga_out(u16 port, u32 val, int size);

static void vga_traps(int on)
{
    if (on == vga_trapped)
        return;
    vga_trapped = on;
    for (u16 p = 0x3B0; p < 0x3E0; p++)
        io_trap(p, on);
}

static u32 vga_in(u16 port, int size)
{
    struct vm *v = vm_cur;
    (void)size;
    switch (port) {
    case 0x3B4: case 0x3D4: return v->crtc_idx;
    case 0x3B5: case 0x3D5: return v->crtc[v->crtc_idx & 31];
    case 0x3BA: case 0x3DA: v->vflip ^= 9; return v->vflip; /* retrace toggles */
    case 0x3CC: return 0x67;
    }
    return 0xFFFF;
}

static void vga_out(u16 port, u32 val, int size)
{
    struct vm *v = vm_cur;
    if (port == 0x3B4 || port == 0x3D4) {
        v->crtc_idx = (u8)val;
        if (size >= 2)
            v->crtc[val & 31] = (u8)(val >> 8);
    } else if (port == 0x3B5 || port == 0x3D5) {
        v->crtc[v->crtc_idx & 31] = (u8)val;
    }
}

static void map_video(struct vm *v, int real)
{
    u32 *pt = P2V(v->pt);
    for (u32 p = 0xA0000; p < 0xB8000; p += 4096)
        pt[p >> 12] = (real ? p : scratch) | 7;
    for (u32 i = 0; i < 8; i++)
        pt[(0xB8000 >> 12) + i] = (real ? 0xB8000 + i * 4096 : v->shadow[i]) | 7;
}

static int text_mode(struct vm *v)
{
    u8 m = *inst_ptr(v, 0x449) & 0x7F;
    return m <= 3 || m == 7;
}

static void crtc_save(struct vm *v)
{
    for (u8 i = 0x0A; i <= 0x0F; i++) {
        outb(0x3D4, i);
        v->crtc[i] = inb(0x3D5);
    }
}

static void crtc_load(struct vm *v)
{
    for (u8 i = 0x0A; i <= 0x0F; i++) {
        outb(0x3D4, i);
        outb(0x3D5, v->crtc[i]);
    }
}

static void clear_shift(struct vm *v)
{
    u8 *f = inst_ptr(v, 0x417), *g = inst_ptr(v, 0x418), *e = inst_ptr(v, 0x496);
    *f &= ~0x0Cu;                   /* Ctrl, Alt */
    *g &= ~0x03u;
    *e &= ~0x0Cu;
}

static int set_focus(struct vm *n, int force)
{
    struct vm *o = vm_focus;
    if (!n || n == o || (!force && !alive(n)))
        return 0;
    if (!force && (!text_mode(o) || !text_mode(n))) {
        kprintf("vm: focus stays on VM %u (graphics mode)\n", o->id);
        return 0;
    }
    if (alive(o) || o->state == VM_ZOMBIE) {
        for (u32 i = 0; i < 8; i++)
            memcpy(P2V(o->shadow[i]), P2V(0xB8000 + i * 4096), 4096);
        crtc_save(o);
        map_video(o, 0);
        clear_shift(o);
    }
    for (u32 i = 0; i < 8; i++)
        memcpy(P2V(0xB8000 + i * 4096), P2V(n->shadow[i]), 4096);
    crtc_load(n);
    map_video(n, 1);
    vm_focus = n;
    mm_set_vm_pt(vm_cur->pt);       /* flush the TLB */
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
    io_trap(0x60, on);
    io_trap(0x64, on);
    mod_ctrl = mod_alt = 0;
    if (!on)
        for (u32 i = 0; i < MAX_VMS; i++)
            vms[i].kq_n = 0;
}

static u32 kbd_in(u16 port, int size)
{
    struct vm *v = vm_cur;
    (void)size;
    if (port == 0x64) {
        u8 s = inb(0x64);
        if (v != vm_focus)
            return s & ~0x21u;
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
    return v == vm_focus ? inb(0x60) : v->klast;
}

static void kbd_out(u16 port, u32 val, int size)
{
    (void)size;
    outb(port, (u8)val);
}

static int hotkey(u8 b)
{
    u8 make = b & 0x7F;
    if (make == 0x1D)
        mod_ctrl = !(b & 0x80);
    else if (make == 0x38)
        mod_alt = !(b & 0x80);
    if (!mod_ctrl || !mod_alt || make < 0x3B || make > 0x42)
        return 0;
    if (!(b & 0x80)) {
        u32 id = make - 0x3B + 1u;
        if (id <= MAX_VMS)
            set_focus(&vms[id - 1], 0);
    }
    return 1;
}

static int in_pm(struct vm *v, struct regs *r)
{
    return !((v == vm_cur ? r->eflags : v->regs.eflags) & EFL_VM);
}

void vm_irq1(struct regs *r)
{
    struct vm *v = vm_cur, *f = vm_focus;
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
    if (hotkey(b))
        return;
    if (f->kq_n < 16) {
        f->kq[(f->kq_r + f->kq_n) & 15] = b;
        f->kq_n++;
    }
    f->kbd_pending = 1;
    if (f != v && vm_switchable(0xFF) && eligible(f))
        vm_switch(r, f);
    else if (f == v)
        vm_deliver_pending(r);
}

/* ------------------------------------------------------ create / exit */

static int ensure_extra(struct vm *v)
{
    if (!v->inst)
        v->inst = P2V(frame_alloc());
    if (!v->shadow[0])
        for (u32 i = 0; i < 8; i++)
            v->shadow[i] = frame_alloc();
    return 1;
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
    SET16(r->eax, code);
    r->eflags |= EFL_CF;
    v86_iret(r);
}

static void vm_fork(struct regs *r)
{
    struct vm *p = vm_cur, *c = NULL;
    for (u32 i = 1; i < MAX_VMS && !c; i++)
        if (vms[i].state == VM_FREE)
            c = &vms[i];
    if (!c) { api_fail(r, 1); return; }
    if (dpmi_active && dpmi_vm == p) { api_fail(r, 2); return; }
    if (in_dos(p)) { api_fail(r, 3); return; }
    if (!sda_lin) { api_fail(r, 4); return; }

    u16 psp = peek16(sda_lin + 0x10);
    uptr b = ((uptr)(psp - 1) << 4) & ~0xFFFu;
    uptr end = (boot.conv_kb * 1024u + 0xFFFu) & ~0xFFFu;   /* with the EBDA page */
    if (b >= end) { api_fail(r, 4); return; }
    u32 n = (end - b) / 4096;
    u32 phys = frame_alloc_aligned(n, 32, (b / 4096) % 32, 16u << 20);
    if (!phys) { api_fail(r, 5); return; }

    u32 id = c->id;
    memset(c, 0, sizeof *c);
    c->id = id;
    ensure_extra(p);
    ensure_extra(c);
    c->pt = frame_alloc();
    memcpy(P2V(c->pt), P2V(p->pt), 4096);
    u32 *pt = P2V(c->pt);
    for (u32 i = 0; i < n; i++) {
        memcpy(P2V(phys + i * 4096), low(b + i * 4096), 4096);
        pt[(b >> 12) + i] = (phys + i * 4096) | 7;
    }
    c->priv = phys;
    c->priv_lin = b;
    c->priv_pages = n;
    reserve_holes((u16)(psp - 1));
    for (u32 i = 0; i < 8; i++)     /* its screen starts as the parent's */
        memcpy(P2V(c->shadow[i]), low(0xB8000 + i * 4096), 4096);
    if (p == vm_focus)
        crtc_save(c);
    else
        memcpy(c->crtc, p->crtc, sizeof c->crtc);
    map_video(c, 0);
    inst_save(c);

    memcpy(c->vbase, p->vbase, 2);
    c->vimr = p->vimr;
    c->pit = p->pit;
    c->parent = p->id;
    c->state = VM_READY;
    c->regs = *r;
    v86_iret(&c->regs);
    SET16(c->regs.eax, 0);
    c->regs.eflags &= ~EFL_CF;
    vm_count++;

    kprintf("vm: VM %u created by VM %u, %u KiB private from %p\n",
            c->id, p->id, n * 4, b);
    vpicd_vm_created(c, p);
    vmm_vm_created(c);
    SET16(r->eax, c->id);
    r->eflags &= ~EFL_CF;
    v86_iret(r);
    apply_traps();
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
            frame_free_contig(v->priv, v->priv_pages);
            for (u32 k = 0; k < 8; k++)
                frame_free(v->shadow[k]);
            frame_free(V2P(v->inst));
            frame_free(v->pt);
            if (fpu_owner == v)
                fpu_owner = NULL;
            v->state = VM_FREE;
            again = 1;
        }
    }
}

static void vm_exit(struct regs *r)
{
    struct vm *v = vm_cur;
    if (v->id == 1) { api_fail(r, 1); return; }
    if (dpmi_active && dpmi_vm == v)
        dpmi_vm_gone();
    kprintf("vm: VM %u exits\n", v->id);
    v->state = VM_ZOMBIE;
    vm_count--;
    if (vm_focus == v) {
        struct vm *t = &vms[v->parent - 1];
        while (!alive(t) && t->parent)
            t = &vms[t->parent - 1];
        set_focus(alive(t) ? t : &vms[0], 1);
    }
    struct vm *n = pick_next();
    if (!n)
        n = &vms[0];
    vm_switch(r, n);
    reap();
    vtd_recalc();
    apply_traps();
}

/* INT 2Fh AH=D9h:
 *   AL=00 install check: AL=FFh, BX='W9'
 *   AL=01 create a VM as a copy of this one: CF=0, AX=new VM id in the
 *         caller and AX=0 in the new VM (which runs on from the same point)
 *   AL=02 end this VM (not VM 1); does not return
 *   AL=03 AX=this VM's id, BX=number of VMs, CX=focused VM
 *   AL=04 BX=VM to focus; CF=1 if not possible (no such VM, graphics mode)
 *   AL=05 give up the rest of the time slice
 * Errors: CF=1, AX=1 no free VM, 2 DPMI client running, 3 called inside
 * DOS, 4 DOS not supported, 5 not enough memory. INT 2Fh AX=1680h (release
 * time slice) also yields. */
int vm_int2f(struct regs *r)
{
    u16 ax = (u16)r->eax;
    if (ax == 0x1680) {
        r->eax &= ~0xFFu;
        v86_iret(r);
        vm_yield(r);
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
    case 0x03:
        SET16(r->eax, vm_cur->id);
        SET16(r->ebx, vm_count);
        SET16(r->ecx, vm_focus->id);
        break;
    case 0x04: {
        u16 id = (u16)r->ebx;
        int ok = id >= 1 && id <= MAX_VMS && set_focus(&vms[id - 1], 0);
        if (!ok && id >= 1 && id <= MAX_VMS && &vms[id - 1] == vm_focus)
            ok = 1;
        if (ok) r->eflags &= ~EFL_CF; else r->eflags |= EFL_CF;
        break;
    }
    case 0x05:
        v86_iret(r);
        vm_yield(r);
        return 1;
    default:
        r->eflags |= EFL_CF;
        break;
    }
    v86_iret(r);
    return 1;
}

/* --------------------------------------------------------------- init */

void vm_init(void)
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
    scratch = frame_alloc();
    inst_init();
    fpu_init();
    v86_port_hook_off(0x60, kbd_in, kbd_out);
    v86_port_hook_off(0x64, kbd_in, kbd_out);
    for (u16 p = 0x3B0; p < 0x3E0; p++)
        v86_port_hook_off(p, vga_in, vga_out);
    kbd_traps(0);
    vga_traps(0);
    kprintf("vm: VM 1 ready, %u bytes of instance data, FPU %s\n",
            inst_len, fpu_present ? "yes" : "no");
}
