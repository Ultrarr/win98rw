/* SPDX-License-Identifier: GPL-2.0-or-later
 * Appended to the WAITVXD lab's dpmi.c. Only the alternate trap frame
 * travels through ct_switch. The live owner frame remains on its stack. */
_Static_assert(__builtin_offsetof(struct regs, v86_es) == 76, "V15 PM frame");

static void v15_host(void)
{
    u32 flags;
    __asm__ volatile("pushfl; popl %0" : "=r"(flags) :: "memory");
    if ((flags & (EFL_IF | 0x400u)) || DOSHOST || !H->active || !H->cl.bits32 ||
        !dpmi_vm || vm_cur != dpmi_vm || H->depth || H->ni16 || H->nup ||
        H->nirqf || null_step || kio_ctx.kind || H->exc_spare_ct >= 0 ||
        !H->as_tab || H->cur_as >= H->as_cap || !H->as_tab[H->cur_as].used ||
        !H->cts || H->ct_cur >= H->ct_top || H->ct_top > H->ct_cap || H->ct_cap > MAX_CT)
        panic("V15 unexpected DPMI host");
}

static void v15_pm(const struct ct *t, const struct regs *r)
{
    u16 ss = (u16)r->ss;
    if (t->as != H->cur_as || (r->eflags & (EFL_VM | EFL_IF | EFL_TF)) != EFL_IF ||
        (r->cs & 3) != 3 || (ss & 3) != 3 || !sel_desc(ss) || sel_base(ss) ||
        !dpmi_ss_big(ss) || !user_range(r->esp, 8) ||
        t->fs != (u16)r->fs || !sel_desc(t->fs) || !sel_base(t->fs))
        panic("V15 invalid thread context");
}

static void v15_vendor(const struct ct *t, const struct regs *r, u32 eax, u32 ecx)
{
    v15_pm(t, r);
    if (r->vec != 13 || !(r->err & 2) || (u16)r->cs != SEL_HOSTCODE ||
        r->eip != STUB_VENDOR + 2 || r->eax != eax || r->ecx != ecx)
        panic("V15 invalid vendor frame");
}

u32 v15_to_peer(struct regs *copy)
{
    v15_host();
    u32 owner = H->ct_cur, peer = MAX_CT;
    struct ct *o = &H->cts[owner];
    if (o->state != CT_RUN)
        panic("V15 invalid owner state");
    v15_vendor(o, copy, W98RW_VXD_IOCTL, 2);
    /* The driver's gate already woke the waiter. Do not call ct_ready
     * here: even looking for another candidate could wake a timer. */
    for (u32 i = 0; i < H->ct_top; ++i) {
        if (i == owner || H->cts[i].state != CT_RUN)
            continue;
        if (peer != MAX_CT || H->cts[i].as != H->cur_as)
            panic("V15 extra runnable thread");
        peer = i;
    }
    if (peer == MAX_CT)
        panic("V15 no runnable peer");
    struct ct *p = &H->cts[peer];
    v15_pm(p, &p->regs);
    if (sel_base(o->fs) == sel_base(p->fs))
        panic("V15 shared TEB");

    /* CT_WAIT would let VWIN32's broadcast or a deadline resume the
     * owner's vendor stub while its kernel call is still pending. */
    o->state = CT_SUSPENDED;
    sched_hint.alone = 0;
    ct_switch(copy, peer);
    if (H->ct_cur != peer || p->state != CT_RUN)
        panic("V15 peer switch");
    v15_pm(p, copy);
    return peer;
}

void v15_to_owner(struct regs *copy, u32 owner, u32 peer)
{
    v15_host();
    if (H->ct_cur != peer || owner >= H->ct_top || owner == peer)
        panic("V15 wrong returning thread");
    struct ct *o = &H->cts[owner], *p = &H->cts[peer];
    if (o->state != CT_SUSPENDED || p->state != CT_RUN || sel_base(o->fs) == sel_base(p->fs))
        panic("V15 unexpected return state");
    for (u32 i = 0; i < H->ct_top; ++i)
        if (i != peer && H->cts[i].state == CT_RUN)
            panic("V15 extra runnable thread on return");
    /* The peer's 443h dispatch has finished. Save its real success
     * result at RETF so it can finish DeviceIoControl on its next turn. */
    v15_vendor(p, copy, 0, 0);
    v15_vendor(o, &o->regs, W98RW_VXD_IOCTL, 2);
    o->state = CT_RUN;
    sched_hint.alone = 0;
    ct_switch(copy, owner);
    if (H->ct_cur != owner || o->state != CT_RUN || p->state != CT_RUN)
        panic("V15 owner switch");
    v15_vendor(p, &p->regs, 0, 0);
    v15_vendor(o, copy, W98RW_VXD_IOCTL, 2);
}
