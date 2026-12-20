/* SPDX-License-Identifier: GPL-2.0-or-later
 * Appended to the QUEUEVXD lab's dpmi.c. No live C stack points into
 * H->cts across a wait: creating another thread can move the table. */
enum { VQ_PM = __builtin_offsetof(struct regs, v86_es) };
_Static_assert(VQ_PM == 76, "VQ PM frame");

static void vq_host(void)
{
    u32 flags;
    __asm__ volatile("pushfl; popl %0" : "=r"(flags) :: "memory");
    if ((flags & (EFL_IF | 0x400u)) || DOSHOST || !H->active || !H->cl.bits32 ||
        !dpmi_vm || vm_cur != dpmi_vm || H->depth || H->ni16 || H->nup ||
        H->nirqf || null_step || kio_ctx.kind || H->exc_spare_ct >= 0 ||
        !H->as_tab || H->cur_as >= H->as_cap || !H->as_tab[H->cur_as].used ||
        !H->cts || H->ct_cur >= H->ct_top || H->ct_top > H->ct_cap || H->ct_cap > MAX_CT ||
        H->cts[H->ct_cur].state != CT_RUN || H->cts[H->ct_cur].as != H->cur_as)
        panic("VQ unexpected DPMI host");
}

static void vq_pm(const struct ct *t, const struct regs *r)
{
    u16 ss = (u16)r->ss;
    if (t->as != H->cur_as || (r->eflags & (EFL_VM | EFL_IF | EFL_TF)) != EFL_IF ||
        (r->cs & 3) != 3 || (ss & 3) != 3 || !sel_desc(ss) || sel_base(ss) ||
        !dpmi_ss_big(ss) || !user_range(r->esp, 8) ||
        t->fs != (u16)r->fs || !sel_desc(t->fs) || !sel_base(t->fs))
        panic("VQ invalid thread context");
}

static void vq_vendor(const struct ct *t, const struct regs *r, u32 eax, u32 ecx)
{
    vq_pm(t, r);
    if (r->vec != 13 || !(r->err & 2) || (u16)r->cs != SEL_HOSTCODE ||
        r->eip != STUB_VENDOR + 2 || r->eax != eax || r->ecx != ecx)
        panic("VQ invalid vendor frame");
}

/* Check both directions of ct_handoff, including the general registers,
 * selectors and flags that the vendor call does not inspect. The V86
 * tail is outside a PM trap and must not be copied here either. */
static void vq_switch(struct regs *r, u32 next)
{
    struct ct *from = &H->cts[H->ct_cur], *to = &H->cts[next];
    u8 outgoing[VQ_PM], incoming[VQ_PM];
    memcpy(outgoing, r, VQ_PM);
    memcpy(incoming, &to->regs, VQ_PM);
    sched_hint.alone = 0;
    ct_switch(r, next);
    if (H->ct_cur != next || to->state != CT_RUN || H->cur_as != from->as ||
        H->ct_since != to->ran_ms)
        panic("VQ switch state");
    for (u32 i = 0; i < VQ_PM; ++i)
        if (((const u8 *)&from->regs)[i] != outgoing[i] || ((const u8 *)r)[i] != incoming[i])
            panic("VQ switch frame byte %u", i);
}

/* One queue for the lab semaphore. Slot zero is a valid thread.
 * Only indices survive a trip to user mode: H->cts can move. */
static u32 vq_head = MAX_CT, vq_tail = MAX_CT;

int vq_empty(void)
{
    if ((vq_head == MAX_CT) != (vq_tail == MAX_CT))
        panic("VQ inconsistent endpoints");
    return vq_head == MAX_CT;
}

static struct ct *vq_waiter(u32 owner)
{
    if (owner >= H->ct_top || H->cts[owner].state != CT_VXD)
        panic("VQ missing waiter");
    struct ct *o = &H->cts[owner];
    vq_vendor(o, &o->regs, W98RW_VXD_IOCTL, 2);
    if (o->prio < 1 || o->prio > 31)
        panic("VQ invalid priority");
    return o;
}

void vq_park(struct regs *r, u32 owner, struct waiter *w)
{
    vq_host();
    if (!w || owner != H->ct_cur)
        panic("VQ wrong owner");
    struct ct *o = &H->cts[owner];
    vq_vendor(o, r, W98RW_VXD_IOCTL, 2);
    /* The event has already woken the coordinator. Prefer the first
     * runnable slot in this process without waking unrelated timers. */
    u32 next;
    for (next = 0; next < H->ct_top; ++next)
        if (next != owner && H->cts[next].state == CT_RUN && H->cts[next].as == o->as)
            break;
    if (next == H->ct_top)
        panic("VQ no runnable peer");
    struct ct *p = &H->cts[next];
    vq_pm(p, &p->regs);
    if (sel_base(o->fs) == sel_base(p->fs))
        panic("VQ shared TEB");

    /* Append with interrupts masked. CT_WAIT's timing fields are
     * unused while parked, and a VWIN32 broadcast cannot wake CT_VXD. */
    if (vq_empty()) {
        vq_head = owner;
    } else {
        struct ct *tail = vq_waiter(vq_tail);
        if (!tail->vq_call || tail->vq_next != MAX_CT)
            panic("VQ invalid tail");
        tail->vq_next = owner;
    }
    vq_tail = owner;
    o->vq_call = w;
    o->vq_next = MAX_CT;
    o->state = CT_VXD;
    vq_switch(r, next);
    if (o->state != CT_VXD || o->vq_call != w || o->vq_next != MAX_CT)
        panic("VQ park switch");
    vq_pm(p, r);
    vq_vendor(o, &o->regs, W98RW_VXD_IOCTL, 2);
}

struct waiter *vq_pick(u32 held, u32 *level)
{
    vq_host();
    if (!level || !held || held > H->ct_top || vq_empty())
        panic("VQ invalid selection");
    /* A 31Dh call may have changed any priority since enqueue. Walk
     * exactly held nodes, keeping the first at the highest live level.
     * Check the whole chain before changing any link. */
    u32 id = vq_head, prev = MAX_CT, best = MAX_CT, before = MAX_CT, high = 0;
    for (u32 n = 0; n < held; ++n) {
        struct ct *t = vq_waiter(id);
        if (!t->vq_call)
            panic("VQ missing continuation");
        if (t->prio > high) {
            best = id;
            before = prev;
            high = t->prio;
        }
        prev = id;
        id = t->vq_next;
    }
    if (id != MAX_CT || prev != vq_tail || best == MAX_CT)
        panic("VQ queue length");

    struct ct *chosen = &H->cts[best];
    struct waiter *w = chosen->vq_call;
    if (before == MAX_CT)
        vq_head = chosen->vq_next;
    else
        H->cts[before].vq_next = chosen->vq_next;
    if (best == vq_tail)
        vq_tail = before;
    chosen->vq_call = NULL;
    chosen->vq_next = 0;
    /* Keep CT_VXD until No_Switch has returned to the signaller. */
    *level = high;
    return w;
}

void vq_restore(struct regs *r, u32 owner)
{
    /* Code 3 already finished. Save the signaller's actual successful
     * return at RETF and restore only the chosen owner's pending call. */
    vq_host();
    struct ct *p = &H->cts[H->ct_cur], *o = vq_waiter(owner);
    if (o->vq_call || o->vq_next)
        panic("VQ owner still queued");
    vq_vendor(p, r, 0, 0);
    if (sel_base(o->fs) == sel_base(p->fs))
        panic("VQ shared TEB on return");
    o->state = CT_RUN;
    vq_switch(r, owner);
    if (p->state != CT_RUN)
        panic("VQ restore switch");
    vq_vendor(p, &p->regs, 0, 0);
    vq_vendor(o, r, W98RW_VXD_IOCTL, 2);
}
