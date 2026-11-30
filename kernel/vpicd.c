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
 * IRQs no VxD owns go to the VM that is running, as the BIOS and DOS
 * handlers installed before us are the same in every VM. But a program in
 * another VM that hooks an IRQ vector itself and unmasks the IRQ (a game
 * driving a Sound Blaster) owns it, as with WIN386's VPICD: we virtualize
 * the IRQ for that VM (an internal virtualization with the default EOI)
 * until VM 1 unmasks it again, a VxD takes it or the VM ends. */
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
#define OPT_REF_DATA      0x04

struct vid {                        /* VPICD_IRQ_Descriptor */
    u16 irq, options;
    u32 hw_int, virt_int, eoi, mask_change, iret, iret_timeout, hw_int_ref;
};

struct virq {
    struct vid d;
    u8 on, mode, in_phys;
    u8 internal;                    /* owned by a VM (owner), not a VxD */
    struct vm *owner;
    u16 stub_seg, stub_off;         /* IRET_Proc: where the VM's IRET lands */
    u32 count;                      /* Get_Virtualization_Count */
};

static struct virq virqs[16];
static u16 virtualized;             /* bit per IRQ that a VxD owns */
static u32 hw_hook;                 /* Call_When_Hw_Int */
static const u8 ret_insn = 0xC3;    /* the end of the Call_When_Hw_Int chain */

static u32 h_of(u32 irq) { return (u32)&virqs[irq]; }

static struct virq *virq_of(u32 h)
{
    if (h < (u32)virqs || h >= (u32)(virqs + 16) || (h - (u32)virqs) % sizeof virqs[0])
        return NULL;
    struct virq *q = (struct virq *)h;
    return q->on && !q->internal ? q : NULL;
}

static u32 irq_of(const struct virq *q) { return (u32)(q - virqs); }

static int alive(const struct vm *v) { return v->state != VM_FREE && v->state != VM_ZOMBIE; }

/* Priority of an IRQ at the cascaded PICs: 0, 1, 8-15, 3-7. */
static u32 prio(u32 irq) { return irq < 2 ? irq : irq >= 8 ? irq - 6 : irq + 7; }

static u8 pic_reg(u16 cmd, u8 ocw3)
{
    outb(cmd, ocw3);
    u8 v = inb(cmd);
    if (ocw3 != 0x0A)
        outb(cmd, 0x0A);            /* back to reading IRR, the default */
    return v;
}

static int phys_masked(const struct virq *q)
{
    u32 bit = 1u << irq_of(q);
    if (q->in_phys || q->mode == FORCE_MASK)
        return 1;
    if (q->mode == FORCE_UNMASK)
        return 0;
    for (u32 i = 0; i < MAX_VMS; i++)
        if (alive(&vms[i]) && !(vms[i].vmask & bit))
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

/* ------------------------------------------------- hardware and VMs */

static u32 boot_vec[16];            /* IRQ vectors when the kernel started */

void vpicd_boot_ivt(void)
{
    for (u32 i = 0; i < 16; i++)
        boot_vec[i] = peek32((i < 8 ? 0x08u + i : 0x70u + i - 8) * 4);
}

static void own_end(struct virq *q)
{
    u32 irq = irq_of(q), bit = 1u << irq;
    q->on = q->internal = q->in_phys = 0;
    q->owner = NULL;
    virtualized &= (u16)~bit;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].virr &= (u16)~bit;
    u16 port = irq < 8 ? 0x21 : 0xA1;
    u8 b8 = (u8)(1u << (irq & 7)), m = inb(port);
    outb(port, (vm_cur->vmask & bit) ? m | b8 : m & ~b8);
}

/* VM v unmasked IRQ irq at its virtual PIC. */
static void own_unmask(struct vm *v, u32 irq)
{
    struct virq *q = &virqs[irq];
    if (irq <= 2 || (q->on && !q->internal))
        return;                     /* the kernel's, or a VxD's */
    u32 vec = v->vbase[irq >> 3] + (irq & 7);
    int local = v->id != 1 && peek32(vec * 4) != boot_vec[irq];
    if (!local) {
        if (q->internal)
            own_end(q);
        return;
    }
    if (q->internal && q->owner == v)
        return;
    memset(&q->d, 0, sizeof q->d);
    q->d.irq = (u16)irq;
    q->on = q->internal = 1;
    q->owner = v;
    q->mode = AUTO;
    q->in_phys = 0;
    virtualized |= (u16)(1u << irq);
    kprintf("vpicd: IRQ %u belongs to VM %u\n", irq, v->id);
}

int vpicd_hw_int(u32 irq)
{
    struct virq *q = &virqs[irq];
    if (!q->on)
        return 0;
    if (q->internal && !alive(q->owner)) {
        own_end(q);
        return 0;
    }
    q->in_phys = 1;
    set_hw(q);
    if (irq >= 8) {
        outb(0xA0, (u8)(0x60 | (irq - 8)));
        outb(0x20, 0x62);
    } else {
        outb(0x20, (u8)(0x60 | irq));
    }
    if (hw_hook) {
        struct cregs c = { irq, vmm_handle(vm_cur), 0, 0, 0, 0, 0 };
        vmm_call(hw_hook, &c);
    }
    if (q->internal) {
        q->owner->virr |= (u16)(1u << irq);
        return 1;
    }
    struct cregs c = { h_of(irq), vmm_handle(vm_cur), 0,
                       (q->d.options & OPT_REF_DATA) ? q->d.hw_int_ref : 0, 0, 0, 0 };
    vmm_call(q->d.hw_int, &c);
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
        if (q->on && q->d.iret)
            cb2(q->d.iret, h_of(irq), vmm_handle(v), 0);
        return;
    }
    panic("vpicd: IRET stub %x:%x is not ours", r->cs, r->eip);
}

/* Simulate the most urgent virtual request into vm_cur, if it may run. */
void vpicd_deliver(struct regs *r)
{
    struct vm *v = vm_cur;
    u16 ready = v->virr & virtualized & ~v->visr & ~v->vmask;
    if (v->vmask & 4)
        ready &= 0x00FF;
    if (!ready)
        return;
    u32 best = 16;
    for (u32 i = 0; i < 16; i++)
        if ((ready >> i & 1) && (best == 16 || prio(i) < prio(best)))
            best = i;
    for (u32 i = 0; i < 16; i++)
        if (i != 2 && (v->visr >> i & 1) && prio(i) < prio(best))
            return;                 /* a more urgent one is in service */
    struct virq *q = &virqs[best];
    v->visr |= (u16)(1u << best);
    if (best >= 8)
        v->visr |= 4;
    if (q->d.virt_int)
        cb2(q->d.virt_int, h_of(best), vmm_handle(v), 0);
    vm_raise(r, best);
    if (q->stub_seg && (r->eflags & EFL_VM)) {
        uptr sp = ((uptr)r->ss << 4) + (r->esp & 0xFFFF);
        v->iret_ret[best] = (u32)peek16(sp + 2) << 16 | peek16(sp);
        poke16(sp, q->stub_off);
        poke16(sp + 2, q->stub_seg);
    }
}

static void virtual_eoi(struct vm *v, u32 irq)
{
    struct virq *q = &virqs[irq];
    v->visr &= (u16)~(1u << irq);
    if (!(v->visr & 0xFF00))
        v->visr &= ~4u;
    if (!q->on)
        return;
    if (q->d.eoi) {
        cb2(q->d.eoi, h_of(irq), vmm_handle(v), 0);
    } else {                        /* default: done with this request */
        v->virr &= (u16)~(1u << irq);
        q->in_phys = 0;
        set_hw(q);
    }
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

u8 vpicd_mask_read(u32 n, u8 hw)
{
    u8 virt = (u8)(virtualized >> (n * 8));
    return (u8)((hw & ~virt) | ((vm_cur->vmask >> (n * 8)) & virt));
}

u8 vpicd_mask_write(u32 n, u8 v)
{
    struct vm *vm = vm_cur;
    u16 old = vm->vmask, sh = (u16)(n * 8);
    vm->vmask = (u16)((old & ~(0xFFu << sh)) | ((u32)v << sh));
    u16 unmasked = old & ~vm->vmask;
    for (u32 i = 0; i < 16; i++)
        if (unmasked >> i & 1)
            own_unmask(vm, i);
    u16 virt = (u16)((virtualized >> sh) & 0xFF);
    if (!virt)
        return v;
    for (u32 i = 0; i < 8; i++) {
        if (!(virt >> i & 1))
            continue;
        struct virq *q = &virqs[n * 8 + i];
        u32 bit = 1u << (n * 8 + i);
        if (((old ^ vm->vmask) & bit) && q->d.mask_change)
            cb2(q->d.mask_change, h_of(n * 8 + i), vmm_handle(vm), (vm->vmask & bit) != 0);
        v = phys_masked(q) ? v | (u8)(1u << i) : v & (u8)~(1u << i);
    }
    return v;
}

void vpicd_vm_created(struct vm *v, const struct vm *parent)
{
    v->virr = v->visr = 0;
    v->vmask = parent->vmask;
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
    if (q->on && q->internal)
        own_end(q);
    if (q->on) {
        kprintf("vpicd: IRQ %u is already virtualized (sharing is not supported)\n", irq);
        return;
    }
    q->d = *d;
    q->on = 1;
    q->mode = AUTO;
    q->in_phys = 0;
    q->count++;
    if (d->iret && !q->stub_seg && !v86_callback_try(iret_landed, &q->stub_seg, &q->stub_off))
        kprintf("vpicd: no V86 stub left for the IRET_Proc of IRQ %u\n", irq);
    virtualized |= (u16)(1u << irq);
    set_hw(q);
    kprintf("vpicd: IRQ %u virtualized\n", irq);
    f->eax = h_of(irq);
    f->eflags &= ~EFL_CF;
}

static void s_set_request(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        v->virr |= (u16)(1u << irq_of(q));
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

static void s_complete_status(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        f->ecx = status(q, irq_of(q), v);
        f->eflags &= ~EFL_CF;
    }
}

static void s_get_status(struct sregs *f)
{
    struct virq *q = h_arg(f);
    struct vm *v = vm_arg(f);
    if (q && v) {
        f->ecx = status(q, irq_of(q), v) & (STAT_IRET_PENDING | STAT_IN_SERVICE | STAT_VIRT_MASK | STAT_VIRT_REQ | STAT_VIRT_DEV_REQ);
        f->eflags &= ~EFL_CF;
    }
}

static void s_test_phys(struct sregs *f)
{
    struct virq *q = h_arg(f);
    if (q)
        SETF(f, EFL_CF, status(q, irq_of(q), NULL) & STAT_PHYS_REQ);
}

static void set_mode(struct sregs *f, u8 mode)
{
    struct virq *q = h_arg(f);
    if (!q)
        return;
    q->mode = mode;
    set_hw(q);
    f->eflags &= ~EFL_CF;
}
static void s_phys_mask(struct sregs *f) { set_mode(f, FORCE_MASK); }
static void s_phys_unmask(struct sregs *f) { set_mode(f, FORCE_UNMASK); }
static void s_auto_mask(struct sregs *f) { set_mode(f, AUTO); }

static void s_irq_status(struct sregs *f)
{
    u32 irq = f->eax & 0xF;
    f->ecx = status(virqs[irq].on ? &virqs[irq] : NULL, irq, vm_cur);
    SETF(f, EFL_CF, virqs[irq].on);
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
    q->on = 0;
    q->count++;
    virtualized &= (u16)~bit;
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].virr &= (u16)~bit;
    u16 port = irq < 8 ? 0x21 : 0xA1;
    u8 b8 = (u8)(1u << (irq & 7)), m = inb(port);
    outb(port, (vm_cur->vmask & bit) ? m | b8 : m & ~b8);
    kprintf("vpicd: IRQ %u back to default behaviour\n", irq);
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

static void s_ok(struct sregs *f) { f->eflags &= ~EFL_CF; }

struct ddb vpicd_ddb = { .req_device = 3, .name = "VPICD   " };
static u32 vpicd_tab[32];

void vpicd_services(void)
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
        { 0x10, s_ok },             /* Force_Default_Owner */
        { 0x11, s_force_default },
        { 0x12, s_ok },             /* Auto_Mask_At_Inst_Swap */
        { 0x13, s_ok },             /* Begin_Inst_Page_Swap */
        { 0x14, s_ok },             /* End_Inst_Page_Swap */
        { 0x15, s_virtual_eoi },
        { 0x16, s_virt_count },
        { 0x17, s_ok },             /* Post_Sys_Critical_Init */
        { 0x18, s_ok },             /* VM_SlavePIC_Mask_Change */
    };
    vmm_builtin(&vpicd_ddb, vpicd_tab, sizeof vpicd_tab / sizeof vpicd_tab[0], s, sizeof s / sizeof s[0]);
}
