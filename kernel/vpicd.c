/* SPDX-License-Identifier: GPL-2.0-or-later
 * VPICD services for VxDs (device id 3), built on our virtual PIC.
 *
 * A VxD virtualizes an IRQ with VPICD_Virtualize_IRQ and from then on owns
 * it: when the hardware raises it we mask it, end it at the PIC at once and
 * call the VxD's Hw_Int_Proc. The IRQ stays masked until the VxD calls
 * VPICD_Phys_EOI, so the real PIC never has a virtualized IRQ in service
 * while VM code runs. The VxD passes the interrupt on to a VM with
 * VPICD_Set_Int_Request; we simulate it into that VM the next time it runs
 * with interrupts enabled, and the VM's EOI to its virtual PIC goes to the
 * VxD's EOI_Proc instead of the hardware.
 *
 * Per VM we keep the virtual request (virr), in-service (visr) and mask
 * (vmask) bits of all 16 IRQs. The physical mask of a virtualized IRQ
 * follows "auto masking" (masked when every VM masks it) unless the VxD
 * forces it with VPICD_Physically_Mask/Unmask.
 *
 * IRQs 0, 1 and 2 (timer, keyboard, cascade) stay with the kernel.
 *
 * IRQs that no VxD virtualizes (docs/cleanroom/vxd-services.md, section 8):
 * one that was unmasked when the kernel started is global and goes to the
 * VM that runs when it arrives, as before VMs existed. The others belong to
 * nobody until a VM unmasks one at its virtual PIC: that VM owns it from
 * then on (a DOS game in a DOS box driving its Sound Blaster) and gets all
 * its interrupts: straight in while it runs (its handler ends them at the
 * PIC, as in VM 1 alone), and while another VM runs through the same
 * virtual request and in-service bits as a virtualized IRQ. A second VM that tries to
 * unmask it is refused: its mask bit stays set (our choice; Windows ends
 * that VM). Ownership ends when the owner masks the IRQ again with nothing
 * pending, or when the owner VM ends (our choice, as neither is documented);
 * the IRQ is then masked at the PIC. A VxD that virtualizes the IRQ takes
 * it over from any owner.
 */
#include "kernel.h"
#include "vmmint.h"

enum { AUTO, FORCE_MASK, FORCE_UNMASK };

#define STAT_IRET_PENDING 0x01
#define STAT_IN_SERVICE   0x02
#define STAT_PHYS_MASK    0x04
#define STAT_PHYS_IN_SERV 0x08
#define STAT_VIRT_MASK    0x10
#define STAT_VIRT_REQ     0x20
#define STAT_PHYS_REQ     0x40
#define STAT_VIRT_DEV_REQ 0x80
#define OPT_CAN_SHARE     0x02
#define OPT_REF_DATA      0x04

struct vid {                        /* VPICD_IRQ_Descriptor */
    u16 irq, options;
    u32 hw_int, virt_int, eoi, mask_change, iret, iret_timeout, hw_int_ref;
};

/* What VPICD_Virtualize_IRQ returns the address of. VxDs whose
 * descriptors have VPICD_OPT_CAN_SHARE can virtualize one IRQ together. */
struct irqh {
    struct vid d;
    u8 on, irq;
    struct irqh *next;              /* the next that shares the IRQ */
};

struct virq {
    struct irqh *h;                 /* who virtualized it, in that order */
    struct irqh *cur;               /* who requested it last: the virtual callbacks' */
    u8 on, mode, in_phys;
    u16 stub_seg, stub_off;         /* IRET_Proc: where the VM's IRET lands */
    u32 count;                      /* Get_Virtualization_Count */
    u32 hw_seen;                    /* interrupts from the hardware (trace) */
};

static struct virq virqs[16];
static struct irqh irqhs[32];
static u16 virtualized;             /* bit per IRQ that a VxD owns */
static u16 global;                  /* unmasked at start: goes to the running VM */
static u16 klines;                  /* taken by a ring-3 driver through the kernel (kdrv.c) */
static struct vm *owner[16];        /* the VM that owns a default-handled IRQ */
static u32 hw_hook;                 /* Call_When_Hw_Int */
static const u8 ret_insn = 0xC3;    /* the end of the Call_When_Hw_Int chain */

static u32 h_of(u32 irq) { return (u32)virqs[irq].cur; }

static struct irqh *irqh_of(u32 h)
{
    if (h < (u32)irqhs || h >= (u32)(irqhs + 32) || (h - (u32)irqhs) % sizeof irqhs[0])
        return NULL;
    struct irqh *p = (struct irqh *)h;
    return p->on ? p : NULL;
}

static struct virq *virq_of(u32 h)
{
    struct irqh *p = irqh_of(h);
    return p ? &virqs[p->irq] : NULL;
}

static u32 irq_of(const struct virq *q) { return (u32)(q - virqs); }


static u8 pic_reg(u16 cmd, u8 ocw3)
{
    outb(cmd, ocw3);
    u8 v = inb(cmd);
    if (ocw3 != 0x0A)
        outb(cmd, 0x0A);            /* back to reading IRR, the default */
    return v;
}

/* IRQs of VM v that the virtual PIC handles: virtualized or owned by v. */
static u16 virtual_for(const struct vm *v)
{
    u16 m = virtualized;
    for (u32 i = 3; i < 16; i++)
        if (owner[i] == v && v)
            m |= (u16)(1u << i);
    return m;
}

static int phys_masked(const struct virq *q)
{
    u32 bit = 1u << irq_of(q);
    if (klines & bit)
        return 0;
    if (!q->on) {                   /* default handling: owned or nobody's */
        struct vm *o = owner[irq_of(q)];
        return q->in_phys || !o || (o->vmask & bit);
    }
    if (q->in_phys || q->mode == FORCE_MASK)
        return 1;
    if (q->mode == FORCE_UNMASK)
        return 0;
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vm_alive(&vms[i]) && !(vms[i].vmask & bit))
            return 0;
    return 1;
}

static void set_hw(const struct virq *q)
{
    u32 irq = irq_of(q);
    u16 port = irq < 8 ? 0x21 : 0xA1;
    u8 bit = (u8)(1u << (irq & 7)), m = inb(port);
    u8 n = phys_masked(q) ? m | bit : m & ~bit;
    if (n != m)
        outb(port, n);
    if (irq >= 8 && !(n & bit) && (inb(0x21) & 4))
        outb(0x21, inb(0x21) & ~4u);
}

static void cb2(u32 proc, u32 h, u32 vmh, u32 ecx)
{
    struct cregs c = { h, vmh, ecx, 0, 0, 0, 0 };
    vmm_call(proc, &c);
}

/* The system VM's protected-mode code (16-bit drivers of Windows) runs
 * with IOPL 3, so its writes to the PIC's mask ports are not trapped as
 * a DOS VM's are: they reach the PIC directly. In Windows 98 VPICD sees
 * them as the system VM's virtual mask (a .DRV unmasks its IRQ with
 * IN/OUT 21h, its VxD masks and unmasks around register access by that).
 * For a virtualized IRQ we compare the PIC with what VPICD set and take
 * a difference as the system VM's mask write: unmasked at the PIC = the
 * VM unmasked it; masked while VPICD had it unmasked = the VM masked it
 * (a masked bit says nothing while VPICD masks the line itself). Checked
 * on the timer tick, on every interrupt and before VPICD answers a VxD. */
void vpicd_sync_sys(void)
{
    if (!virtualized)
        return;
    u16 hw = (u16)(inb(0x21) | inb(0xA1) << 8);
    struct vm *s = &vms[0];
    for (u32 irq = 3; irq < 16; irq++) {
        u16 bit = (u16)(1u << irq);
        struct virq *q = &virqs[irq];
        if (!(virtualized & bit) || (klines & bit))
            continue;
        int hw_m = (hw & bit) != 0, exp_m = phys_masked(q);
        if (hw_m == exp_m)
            continue;
        u16 old = s->vmask;
        if (!hw_m)
            s->vmask &= (u16)~bit;
        else if (!q->in_phys && q->mode != FORCE_MASK)
            s->vmask |= bit;
        if (s->vmask != old) {
            if (vmm_trace)
                kprintf("vpicd: VM 1 %s IRQ %u at the PIC\n", s->vmask & bit ? "masks" : "unmasks", irq);
            if (q->cur->d.mask_change)
                cb2(q->cur->d.mask_change, h_of(irq), vmm_handle(s), (s->vmask & bit) != 0);
        }
        set_hw(q);
    }
}

/* ------------------------------------------------- hardware and VMs */

static void phys_eoi(u32 irq)
{
    if (irq >= 8) {
        outb(0xA0, (u8)(0x60 | (irq - 8)));
        outb(0x20, 0x62);
    } else {
        outb(0x20, (u8)(0x60 | irq));
    }
}

int vpicd_hw_int(u32 irq, int in_vm)
{
    struct virq *q = &virqs[irq];
    vpicd_sync_sys();
    if ((klines >> irq & 1) && (ata_irq(irq, in_vm) || fdc_irq(irq, in_vm) || com_irq(irq) || kdrv_irq(irq))) {
        phys_eoi(irq);
        return 1;
    }
    if (!q->on && owner[irq] == vm_cur && in_vm && !(vm_cur->visr & (1u << irq)) &&
        (!vm_frame || dpmi_vif(vm_frame)) && !vm_busy_above(vm_cur, irq))
        return 0;                   /* the owner runs: straight in, as in VM 1 */
    if (!q->on && owner[irq]) {
        /* An owned IRQ while another VM (or ring 0) runs, or while the
         * owner is in the handler of a more urgent virtual line (its
         * timer tick, which a real PIC would let finish first: the
         * handler's EOI ends the tick, not this IRQ): masked until the
         * owner's virtual EOI, so it never stays in service at the real
         * PIC meanwhile. */
        q->in_phys = 1;
        set_hw(q);
        phys_eoi(irq);
        owner[irq]->virr |= (u16)(1u << irq);
        return 1;
    }
    if (!q->on)
        return 0;
    if (vmm_trace && (q->hw_seen++ < 4 || !(q->hw_seen & 1023)))
        kprintf("vpicd: IRQ %u from the hardware (%u), to %08x\n", irq, q->hw_seen, q->h->d.hw_int);
    q->in_phys = 1;
    set_hw(q);
    phys_eoi(irq);
    if (hw_hook) {
        struct cregs c = { irq, vmm_handle(vm_cur), 0, 0, 0, 0, 0 };
        vmm_call(hw_hook, &c);
    }
    /* one that shares the line returns CF for an interrupt not its own */
    for (struct irqh *p = q->h, *n; p; p = n) {
        n = p->next;
        struct cregs c = { (u32)p, vmm_handle(vm_cur), 0,
                           (p->d.options & OPT_REF_DATA) ? p->d.hw_int_ref : 0, 0, 0, 0 };
        if (!(vmm_call(p->d.hw_int, &c) & EFL_CF) || !(p->d.options & OPT_CAN_SHARE))
            return 1;
    }
    if (q->h && q->h->next) {       /* nobody's: the line opens again */
        q->in_phys = 0;
        set_hw(q);
    }
    return 1;
}

static void iret_landed(struct regs *r)
{
    uptr at = ((uptr)r->cs << 4) + (r->eip & 0xFFFF);
    struct vm *v = vm_cur;
    for (u32 irq = 0; irq < 16; irq++) {
        struct virq *q = &virqs[irq];
        if (!q->stub_seg || ((uptr)q->stub_seg << 4) + q->stub_off != at)
            continue;
        u32 ret = v->iret_ret[irq];
        v->iret_ret[irq] = 0;
        r->cs = ret >> 16;
        r->eip = ret & 0xFFFF;
        if (q->on && q->cur->d.iret)
            cb2(q->cur->d.iret, h_of(irq), vmm_handle(v), 0);
        return;
    }
    panic("vpicd: IRET stub %x:%x is not ours", r->cs, r->eip);
}

static void virtual_eoi(struct vm *v, u32 irq);

/* The requests of VM v that its virtual PIC could deliver (requested and
 * not masked; in-service bits are vm_deliver_pending's to weigh). */
u16 vpicd_ready(struct vm *v)
{
    if (!v->virr)
        return 0;                   /* the common case: nothing requested */
    u16 ready = v->virr & virtual_for(v) & ~v->vmask;
    if (v->vmask & 4)
        ready &= 0x00FF;
    return ready;
}

/* Simulate IRQ `irq` (one of vpicd_ready's) into vm_cur. */
void vpicd_simulate(struct regs *r, u32 irq)
{
    struct vm *v = vm_cur;
    struct virq *q = &virqs[irq];
    v->visr |= (u16)(1u << irq);
    if (irq >= 8)
        v->visr |= 4;
    if (!q->on) {                   /* owned: one request per interrupt */
        v->virr &= (u16)~(1u << irq);
        if (dpmi_direct(r)) {
            /* a DPMI client writes its EOI straight to the PIC, where we
             * cannot see it: count the IRQ as ended now */
            virtual_eoi(v, irq);
        }
        vm_raise(r, irq);
        return;
    }
    if (q->cur->d.virt_int)
        cb2(q->cur->d.virt_int, h_of(irq), vmm_handle(v), 0);
    vm_raise(r, irq);
    if (q->stub_seg && (r->eflags & EFL_VM)) {
        uptr sp = ((uptr)r->ss << 4) + (r->esp & 0xFFFF);
        v->iret_ret[irq] = (u32)peek16(sp + 2) << 16 | peek16(sp);
        poke16(sp, q->stub_off);
        poke16(sp + 2, q->stub_seg);
    }
}

/* An owned IRQ goes back to nobody once its owner has masked it and has
 * nothing pending for it. */
static void release_if_done(u32 irq)
{
    struct vm *o = owner[irq];
    u16 bit = (u16)(1u << irq);
    if (!o || virqs[irq].on || !(o->vmask & bit) || ((o->virr | o->visr) & bit))
        return;
    owner[irq] = NULL;
    virqs[irq].in_phys = 0;
    set_hw(&virqs[irq]);
    kprintf("vpicd: IRQ %u is free again\n", irq);
}

static void virtual_eoi(struct vm *v, u32 irq)
{
    struct virq *q = &virqs[irq];
    v->visr &= (u16)~(1u << irq);
    if (!(v->visr & 0xFF00))
        v->visr &= ~4u;
    if (!q->on) {
        if (owner[irq] == v) {      /* owned: the PIC may raise it again */
            q->in_phys = 0;
            set_hw(q);
            release_if_done(irq);
        }
        return;
    }
    if (q->cur->d.eoi) {
        cb2(q->cur->d.eoi, h_of(irq), vmm_handle(v), 0);
    } else {                        /* default: done with this request */
        v->virr &= (u16)~(1u << irq);
        q->in_phys = 0;
        set_hw(q);
    }
}

/* A system-VM handler of a virtualized IRQ returned (dpmi.c, 16-bit
 * handlers): its EOI went to the real PIC, so this is the virtual EOI */
void vpicd_handler_done(u32 irq)
{
    struct vm *v = vm_cur;
    if (irq < 16 && virqs[irq].on && (v->visr & (1u << irq)))
        virtual_eoi(v, irq);
}

static u32 lowest(u32 bits) { u32 i = 0; while (!(bits >> i & 1)) i++; return i; }

/* An EOI command from the VM: virtual if it ends one of our interrupts. */
int vpicd_eoi(u32 port, u8 v)
{
    struct vm *vm = vm_cur;
    int slave = port >= 0xA0;
    u16 vis = vm->visr;
    if (!vis)
        return 0;
    if (v & 0x40) {                 /* specific EOI */
        u32 irq = (slave ? 8u : 0u) + (v & 7);
        if (!(vis >> irq & 1))
            return 0;
        if (irq == 2) {
            vm->visr &= ~4u;
            return 1;
        }
        virtual_eoi(vm, irq);
        return 1;
    }
    u32 mine = slave ? (u32)vis >> 8 : vis & 0xFFu;
    if (!mine)
        return 0;
    u32 b = lowest(mine);
    u8 isr = pic_reg(slave ? 0xA0 : 0x20, 0x0B);
    if (isr && lowest(isr) < b)
        return 0;                   /* a real, more urgent IRQ is in service */
    if (!slave && b == 2) {
        vm->visr &= ~4u;
        return 1;
    }
    virtual_eoi(vm, slave ? b + 8 : b);
    return 1;
}

/* Lines whose mask bit each VM has for itself: virtualized ones and the
 * default-handled ones that are not global. */
static u16 own_mask_lines(void) { return (u16)(virtualized | klines | (~global & 0xFFF8u)); }

u8 vpicd_mask_read(u32 n, u8 hw)
{
    u8 virt = (u8)(own_mask_lines() >> (n * 8));
    return (u8)((hw & ~virt) | ((vm_cur->vmask >> (n * 8)) & virt));
}

u8 vpicd_mask_write(u32 n, u8 v)
{
    struct vm *vm = vm_cur;
    u16 old = vm->vmask, sh = (u16)(n * 8);
    vm->vmask = (u16)((old & ~(0xFFu << sh)) | ((u32)v << sh));
    u16 virt = (u16)((own_mask_lines() >> sh) & 0xFF);
    for (u32 i = 0; i < 8 && virt; i++) {
        if (!(virt >> i & 1))
            continue;
        u32 irq = n * 8 + i;
        struct virq *q = &virqs[irq];
        u16 bit = (u16)(1u << irq);
        if (klines & bit) {         /* the kernel's: VMs only see their mask bit */
            v &= (u8)~(1u << i);
            continue;
        }
        if (!q->on && (old & bit) && !(vm->vmask & bit)) {
            if (!owner[irq]) {
                owner[irq] = vm;
                kprintf("vpicd: IRQ %u belongs to VM %u now\n", irq, vm->id);
            } else if (owner[irq] != vm) {
                kprintf("vpicd: VM %u may not unmask IRQ %u: VM %u owns it\n", vm->id, irq, owner[irq]->id);
                vm->vmask |= bit;
            }
        }
        if (!q->on && owner[irq] == vm && (vm->vmask & bit))
            release_if_done(irq);
        if (q->on && ((old ^ vm->vmask) & bit) && vmm_trace)
            kprintf("vpicd: VM %u %s IRQ %u\n", vm->id, vm->vmask & bit ? "masks" : "unmasks", irq);
        if (q->on && ((old ^ vm->vmask) & bit) && q->cur->d.mask_change)
            cb2(q->cur->d.mask_change, h_of(irq), vmm_handle(vm), (vm->vmask & bit) != 0);
        v = phys_masked(q) ? v | (u8)(1u << i) : v & (u8)~(1u << i);
    }
    /* the cascade stays open while a slave IRQ of ours is unmasked */
    if (!n && (~inb(0xA1) & own_mask_lines() >> 8))
        v &= ~4u;
    return v;
}

/* The IRQ mask the BIOS left: unmasked lines are global (VPICD's default
 * handling in Windows starts from the same state). */
INIT void vpicd_boot_mask(u16 mask)
{
    global = (u16)(~mask & 0xFFF8u);
}

/* kdrv.c: IRQ irq goes to a ring-3 driver through the kernel (on), or
 * back to nobody, masked (off). */
void vpicd_kernel_line(u32 irq, int on)
{
    u16 bit = (u16)(1u << irq);
    klines = on ? klines | bit : klines & ~bit;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].vmask |= bit;        /* a VM sees it masked */
    set_hw(&virqs[irq]);
}

/* fdc.c: a line the BIOS left open for the VMs is the kernel's for a
 * while. A VM sees the mask bit that was there, and gets the line back as
 * it was. */
void vpicd_kernel_borrow(u32 irq, int on)
{
    u16 bit = (u16)(1u << irq), port = irq < 8 ? 0x21 : 0xA1;
    u8 b = (u8)(1u << (irq & 7));
    if (on) {
        for (u32 i = 0; i < MAX_VMS; i++)
            vms[i].vmask = inb(port) & b ? vms[i].vmask | bit : vms[i].vmask & ~bit;
        klines |= bit;
        outb(port, (u8)(inb(port) & ~b));
    } else {
        klines &= (u16)~bit;
        outb(port, (u8)(vm_cur->vmask & bit ? inb(port) | b : inb(port) & ~b));
    }
}

int vpicd_line_busy(u32 irq)
{
    return virqs[irq].on || owner[irq];
}

void vpicd_vm_gone(struct vm *v)
{
    for (u32 irq = 3; irq < 16; irq++)
        if (owner[irq] == v) {
            owner[irq] = NULL;
            virqs[irq].in_phys = 0;
            set_hw(&virqs[irq]);
            kprintf("vpicd: IRQ %u is free again (VM %u ended)\n", irq, v->id);
        }
}

void vpicd_vm_created(struct vm *v, const struct vm *parent)
{
    v->virr = v->visr = 0;
    v->vmask = parent->vmask;
    for (u32 i = 3; i < 16; i++)    /* another VM's IRQ starts masked here */
        if (owner[i] && !virqs[i].on)
            v->vmask |= (u16)(1u << i);
    memset(v->iret_ret, 0, sizeof v->iret_ret);
}

/* ---------------------------------------------------------- services */

static struct vm *vm_arg(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (!v)
        f->eflags |= EFL_CF;
    return v;
}

static struct virq *h_arg(struct sregs *f)
{
    struct virq *q = virq_of(f->eax);
    if (!q) {
        kprintf("vpicd: bad IRQ handle %p\n", f->eax);
        f->eflags |= EFL_CF;
    }
    return q;
}

static void s_version(struct sregs *f)
{
    f->eax = 0x0400;
    f->ebx = 0;                     /* PC/AT PICs */
    f->ecx = 15;                    /* highest IRQ */
    f->eflags &= ~EFL_CF;
}

static void s_virtualize(struct sregs *f)
{
    const struct vid *d = (const struct vid *)f->edi;
    u32 irq = d->irq;
    f->eflags |= EFL_CF;
    if (irq > 15 || irq <= 2) {
        kprintf("vpicd: IRQ %u stays with the kernel\n", irq);
        return;
    }
    struct virq *q = &virqs[irq];
    if (q->on && !(d->options & q->h->d.options & OPT_CAN_SHARE)) {
        kprintf("vpicd: IRQ %u is already virtualized and not shared (options %x, %x)\n", irq, q->h->d.options, d->options);
        return;
    }
    struct irqh *p = irqhs, **at = &q->h;
    while (p < irqhs + 32 && p->on)
        p++;
    if (p == irqhs + 32) {
        kprintf("vpicd: no handle left for IRQ %u\n", irq);
        return;
    }
    p->d = *d;
    p->on = 1;
    p->irq = (u8)irq;
    p->next = NULL;
    while (*at)
        at = &(*at)->next;
    *at = p;
    if (d->iret && !q->stub_seg && !v86_callback_try(iret_landed, &q->stub_seg, &q->stub_off))
        kprintf("vpicd: no V86 stub left for the IRET_Proc of IRQ %u\n", irq);
    f->eax = (u32)p;
    f->eflags &= ~EFL_CF;
    if (q->on) {
        kprintf("vpicd: IRQ %u is shared\n", irq);
        return;
    }
    if (owner[irq]) {
        kprintf("vpicd: IRQ %u taken from VM %u\n", irq, owner[irq]->id);
        owner[irq] = NULL;
    }
    q->cur = p;
    q->on = 1;
    q->mode = AUTO;
    q->in_phys = 0;
    q->count++;
    virtualized |= (u16)(1u << irq);
    set_hw(q);
    kprintf("vpicd: IRQ %u virtualized, PIC mask %02x %02x\n", irq, inb(0x21), inb(0xA1));
}

/* the interrupt vector of a VM's IRQ */
static u8 vm_vector(const struct vm *v, u32 irq)
{
    return (u8)(v->vbase[irq >> 3] + (irq & 7));
}

static void s_set_request(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        u16 bit = (u16)(1u << irq_of(q));
        q->cur = irqh_of(f->eax);
        /* A line that the VxD forces open: a driver of the system VM that
         * hooked the vector and looks at the PIC (IOPL 3) finds it
         * unmasked and leaves it so. In Windows it reads the virtual mask
         * there and clears it. */
        if (v == &vms[0] && q->mode == FORCE_UNMASK && (v->vmask & bit) && dpmi_sys_handler(vm_vector(v, irq_of(q)))) {
            v->vmask &= (u16)~bit;
            if (irq_of(q) >= 8)
                v->vmask &= (u16)~4u;
            if (q->cur->d.mask_change)
                cb2(q->cur->d.mask_change, h_of(irq_of(q)), vmm_handle(v), 0);
        }
        v->virr |= bit;
        f->eflags &= ~EFL_CF;
    }
}

static void s_clear_request(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        v->virr &= (u16)~(1u << irq_of(q));
        f->eflags &= ~EFL_CF;
    }
}

static void s_phys_eoi(struct sregs *f)
{
    vpicd_sync_sys();
    struct virq *q = h_arg(f);
    if (!q)
        return;
    q->in_phys = 0;
    set_hw(q);
    f->eflags &= ~EFL_CF;
}

static u32 status(const struct virq *q, u32 irq, const struct vm *v)
{
    u32 bit = 1u << irq, s = 0;
    u16 cmd = irq < 8 ? 0x20 : 0xA0;
    u8 b8 = (u8)(1u << (irq & 7));
    if (v && v->iret_ret[irq])
        s |= STAT_IRET_PENDING;
    if (v && (v->visr & bit))
        s |= STAT_IN_SERVICE;
    if (inb(cmd + 1) & b8)
        s |= STAT_PHYS_MASK;
    if (q && q->in_phys)
        s |= STAT_PHYS_IN_SERV;
    if (v && (v->vmask & bit))
        s |= STAT_VIRT_MASK;
    if (v && (v->virr & bit))
        s |= STAT_VIRT_REQ | STAT_VIRT_DEV_REQ;
    if (pic_reg(cmd, 0x0A) & b8)
        s |= STAT_PHYS_REQ;
    return s;
}

static void trace_status(const char *what, const struct virq *q, u32 s)
{
    static u32 n;
    if (vmm_trace && n++ < 64)
        kprintf("vpicd: %s of IRQ %u -> %x\n", what, irq_of(q), s);
}

static void get_status(struct sregs *f, u32 bits, const char *what)
{
    vpicd_sync_sys();
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        f->ecx = status(q, irq_of(q), v) & bits;
        f->eflags &= ~EFL_CF;
        trace_status(what, q, f->ecx);
    }
}

static void s_complete_status(struct sregs *f) { get_status(f, ~0u, "Get_Complete_Status"); }

static void s_get_status(struct sregs *f)
{
    get_status(f, STAT_IRET_PENDING | STAT_IN_SERVICE | STAT_VIRT_MASK | STAT_VIRT_REQ | STAT_VIRT_DEV_REQ, "Get_Status");
}

static void s_test_phys(struct sregs *f)
{
    struct virq *q = h_arg(f);
    if (q)
        SETF(f, EFL_CF, status(q, irq_of(q), NULL) & STAT_PHYS_REQ);
}

static void set_mode(struct sregs *f, u8 mode)
{
    vpicd_sync_sys();
    struct virq *q = h_arg(f);
    if (!q)
        return;
    u8 b21 = inb(0x21), bA1 = inb(0xA1);
    q->mode = mode;
    set_hw(q);
    if (vmm_trace)
        kprintf("vpicd: IRQ %u %s, PIC mask %02x %02x (was %02x %02x)\n", irq_of(q),
                mode == FORCE_MASK ? "physically masked" : mode == FORCE_UNMASK ? "physically unmasked" : "auto masked",
                inb(0x21), inb(0xA1), b21, bA1);
    f->eflags &= ~EFL_CF;
}
static void s_phys_mask(struct sregs *f) { set_mode(f, FORCE_MASK); }
static void s_phys_unmask(struct sregs *f) { set_mode(f, FORCE_UNMASK); }
static void s_auto_mask(struct sregs *f) { set_mode(f, AUTO); }

static void s_irq_status(struct sregs *f)
{
    vpicd_sync_sys();
    u32 irq = f->eax & 0xF;
    f->ecx = status(virqs[irq].on ? &virqs[irq] : NULL, irq, vm_cur);
    SETF(f, EFL_CF, virqs[irq].on);
    if (virqs[irq].on)
        trace_status("Get_IRQ_Complete_Status", &virqs[irq], f->ecx);
}

static void s_handle_to_irq(struct sregs *f)
{
    struct virq *q = h_arg(f);
    if (q) {
        f->esi = irq_of(q);
        f->eflags &= ~EFL_CF;
    }
}

static void s_irq_to_int(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    u32 irq = f->eax & 0xF;
    if (!v)
        v = vm_cur;
    f->eax = irq < 8 ? v->vbase[0] + irq : v->vbase[1] + irq - 8;
    f->eflags &= ~EFL_CF;
}

static void s_int_to_irq(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    u32 vec = f->eax & 0xFF;
    if (!v)
        v = vm_cur;
    f->eflags |= EFL_CF;
    for (u32 n = 0; n < 2; n++)
        if (vec >= v->vbase[n] && vec < v->vbase[n] + 8u) {
            f->eax = n * 8 + vec - v->vbase[n];
            f->eflags &= ~EFL_CF;
            return;
        }
}

static void s_call_when_hw_int(struct sregs *f)
{
    u32 prev = hw_hook ? hw_hook : (u32)&ret_insn;
    hw_hook = f->esi;
    f->esi = prev;
    f->eflags &= ~EFL_CF;
}

static void s_force_default(struct sregs *f)
{
    struct virq *q = h_arg(f);
    if (!q)
        return;
    u32 irq = irq_of(q), bit = 1u << irq;
    struct irqh *p = irqh_of(f->eax), **at = &q->h;
    while (*at != p)
        at = &(*at)->next;
    *at = p->next;
    p->on = 0;
    if (q->cur == p)
        q->cur = q->h;
    if (q->h) {                     /* the others keep it */
        q->in_phys = 0;
        set_hw(q);
        f->eflags &= ~EFL_CF;
        return;
    }
    q->on = 0;
    q->count++;
    virtualized &= (u16)~bit;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].virr &= (u16)~bit;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].visr &= (u16)~bit;
    q->in_phys = 0;
    if (!(global & bit) && !(vm_cur->vmask & bit))
        owner[irq] = vm_cur;        /* as if it had just unmasked it */
    if (global & bit) {
        u16 port = irq < 8 ? 0x21 : 0xA1;
        u8 b8 = (u8)(1u << (irq & 7)), m = inb(port);
        outb(port, (vm_cur->vmask & bit) ? m | b8 : m & ~b8);
    } else {
        set_hw(q);
    }
    kprintf("vpicd: IRQ %u back to default behaviour\n", irq);
    f->eflags &= ~EFL_CF;
}

/* VPICD_Force_Default_Owner: EAX = IRQ (flags in the high word), EBX =
 * the VM that is to own it, or 0 to make it global. */
static void s_force_owner(struct sregs *f)
{
    u32 irq = f->eax & 0xFFFF;
    if (irq > 15 || irq <= 2 || virqs[irq].on) {
        f->eflags |= EFL_CF;
        return;
    }
    u16 bit = (u16)(1u << irq);
    struct vm *v = f->ebx ? vmm_vm_of(f->ebx) : NULL;
    if (f->ebx && !v) {
        f->eflags |= EFL_CF;
        return;
    }
    owner[irq] = v;
    global = v ? (u16)(global & ~bit) : (u16)(global | bit);
    virqs[irq].in_phys = 0;
    if (v)
        set_hw(&virqs[irq]);
    f->eflags &= ~EFL_CF;
}

static void s_virtual_eoi(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        if (v->visr >> irq_of(q) & 1)
            virtual_eoi(v, irq_of(q));
        f->eflags &= ~EFL_CF;
    }
}

static void s_virt_count(struct sregs *f)
{
    f->eax = virqs[f->eax & 0xF].count;
    f->eflags &= ~EFL_CF;
}


struct ddb vpicd_ddb = { .req_device = 3, .name = "VPICD   " };
static u32 vpicd_tab[32];

INIT void vpicd_services(void)
{
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x01, s_virtualize },
        { 0x02, s_set_request },
        { 0x03, s_clear_request },
        { 0x04, s_phys_eoi },
        { 0x05, s_complete_status },
        { 0x06, s_get_status },
        { 0x07, s_test_phys },
        { 0x08, s_phys_mask },
        { 0x09, s_phys_unmask },
        { 0x0A, s_auto_mask },
        { 0x0B, s_irq_status },
        { 0x0C, s_handle_to_irq },
        { 0x0D, s_irq_to_int },
        { 0x0E, s_int_to_irq },
        { 0x0F, s_call_when_hw_int },
        { 0x10, s_force_owner },
        { 0x11, s_force_default },
        { 0x12, svc_ok },             /* Auto_Mask_At_Inst_Swap */
        { 0x13, svc_ok },             /* Begin_Inst_Page_Swap */
        { 0x14, svc_ok },             /* End_Inst_Page_Swap */
        { 0x15, s_virtual_eoi },
        { 0x16, s_virt_count },
        { 0x17, svc_ok },             /* Post_Sys_Critical_Init */
        { 0x18, svc_ok },             /* VM_SlavePIC_Mask_Change */
    };
    VMM_BUILTIN(&vpicd_ddb, vpicd_tab, s);
}
