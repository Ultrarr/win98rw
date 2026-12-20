/* SPDX-License-Identifier: GPL-2.0-or-later
 * One isolated ring-0 timer interruption before the first driver call.
 * The ordinary handler owns the EOI and all timer work. Other IRQs and
 * timer callbacks interrupting their own waits cannot satisfy this test.
 */
struct v14_irq_sample {
    u32 hits, sp;                       /* irq.asm */
    u32 armed, active, frame;
};
static volatile struct v14_irq_sample v14_irq;
extern u32 v14_irq_wait(volatile struct v14_irq_sample *, u32);
extern char v14_irq_cli[];

_Static_assert(offsetof(struct v14_irq_sample, sp) == 4, "IRQ probe ABI");
_Static_assert(offsetof(struct regs, esp) == 68, "ring-0 interrupt frame");

/* Called on both sides of vm_irq_kernel in the ring-0 branch only.
 * The CPU did not push SS or ESP. isr_common saves the address of its
 * EAX slot as esp0. Keep this observer free of printing on success.
 */
void v14_irq_observe(struct regs *r, int after)
{
    if (!v14_irq.armed || r->vec != IRQ_BASE || r->eip != (u32)v14_irq_cli)
        return;
    struct v14_call *j = v14_live;
    V14_TEST(j && j->entered && !j->exited && vm_frame == j->trap);
    V14_TEST((u16)r->cs == SEL_KCODE && (r->eflags & (EFL_VM | EFL_IF)) == EFL_IF);
    V14_TEST(!r->err && r->esp0 == (u32)&r->eax && r->edx == (u32)&v14_irq && r->ecx);
    V14_TEST(v14_inside(j, (u32)r, offsetof(struct regs, esp)));
    V14_TEST((u32)r + offsetof(struct regs, esp) == v14_irq.sp);
    if (!after) {
        V14_TEST(!v14_irq.active);
        v14_irq.frame = (u32)r;
        v14_irq.active = 1;
    } else {
        V14_TEST(v14_irq.active && v14_irq.frame == (u32)r);
        v14_irq.active = 0;
        v14_irq.hits++;
    }
}

static void v14_irq_window(struct v14_call *j)
{
    if (v14_completed)
        return;
    V14_TEST(!v14_irq.armed && !v14_irq.hits && v14_live == j);
    V14_TEST(!pcspk.on && !pcspk.pass && !ata_waiting && !(inb(0x21) & 1));
    u32 cr3 = v14_context();
    v14_irq.armed = 1;
    u32 back = v14_irq_wait(&v14_irq, 1u << 24);
    v14_irq.armed = 0;
    V14_TEST(v14_context() == cr3 && back == v14_irq.sp && v14_live == j);
    V14_TEST(v14_irq.hits && !v14_irq.active);
    V14_TEST(back < j->params && back < j->count && back < j->regs);
    kprintf("V14 irq=0 frame=%p sp=%p resume=%p hits=%u\n",
            v14_irq.frame, back, (u32)v14_irq_cli, v14_irq.hits);
}
