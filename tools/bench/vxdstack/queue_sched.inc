/* SPDX-License-Identifier: GPL-2.0-or-later
 * Appended to the QUEUEVXD lab's dpmi.c. No live C stack points into
 * H->cts across a wait: creating another thread can move the table. */
enum { VQ_PM = __builtin_offsetof(struct regs, v86_es) };
_Static_assert(VQ_PM == 76, "VQ PM frame");

static int vq_host_ok(void)
{
    u32 flags;
    __asm__ volatile("pushfl; popl %0" : "=r"(flags) :: "memory");
    return !(flags & (EFL_IF | 0x400u)) && !DOSHOST && H->active && H->cl.bits32 &&
           dpmi_vm && vm_cur == dpmi_vm && !H->depth && !H->ni16 && !H->nup &&
           !H->nirqf && !null_step && !kio_ctx.kind && H->exc_spare_ct < 0 &&
           H->as_tab && H->cur_as < H->as_cap && H->as_tab[H->cur_as].used &&
           H->cts && H->ct_cur < H->ct_top && H->ct_top <= H->ct_cap && H->ct_cap <= MAX_CT &&
           H->cts[H->ct_cur].state == CT_RUN && H->cts[H->ct_cur].as == H->cur_as;
}

static void vq_host(void)
{
    if (!vq_host_ok())
        panic("VQ unexpected DPMI host");
}

static int vq_pm_ok(const struct ct *t, const struct regs *r)
{
    u16 ss = (u16)r->ss;
    return t->as == H->cur_as && (r->eflags & (EFL_VM | EFL_IF | EFL_TF)) == EFL_IF &&
           (r->cs & 3) == 3 && (ss & 3) == 3 && sel_desc(ss) && !sel_base(ss) &&
           dpmi_ss_big(ss) && prog_ok(r->esp, 8, 0) &&
           t->fs == (u16)r->fs && sel_desc(t->fs) && sel_base(t->fs);
}

static void vq_pm(const struct ct *t, const struct regs *r)
{
    if (!vq_pm_ok(t, r))
        panic("VQ invalid thread context");
}

/* IRQ0 can first reflect into the BIOS. Its eventual V86 -> PM return
 * occupies the longer trap slot. Judge the destination after dispatch,
 * never the vector or mode of the original entry. */
int vq_can_irq(struct regs *r, u32 controller)
{
    extern u32 boot_stack_top[];
    u32 top = (u32)boot_stack_top - 16;
    if (!r || r != vm_frame || !vq_host_ok() || controller != H->ct_cur ||
        vm_cur->state != VM_READY || vm_cur->tick_isr || vmm_nesting() ||
        tss_get_esp0() != top ||
        ((u32)r != top - VQ_PM && (u32)r != top - sizeof *r))
        return 0;
    const struct ct *t = &H->cts[controller];
    if (!vq_pm_ok(t, r) || !vm_fpu_present() ||
        (vm_cur->fpu_at && (vm_cur->fpu_at != t->fpu || !t->fpu_valid || !vm_cur->fpu_valid)))
        return 0;
    u16 cs = (u16)r->cs;
    return sel_desc(cs) && !sel_base(cs) && sel_big(cs) &&
           r->eip >= CLIENT_LIN_BASE && r->eip < SHARED_LIN_BASE && prog_ok(r->eip, 1, 0);
}

/* Called only for an interrupted EXE, with the selected child's CR3.
 * Unlike a fatal exception, this dispatch can wait indefinitely. Never
 * take the shared spare stack or ask a user exception handler to run. */
int vq_exit_dispatch(struct regs *r)
{
    enum { reserve = 16384, vec = 0x400 };
    u16 cs = H->exc_cs, ds = H->exc_ds;
    u64 *code = sel_desc(cs), *data = sel_desc(ds);
    if (!code || !data || (cs & 3) != 3 || (ds & 3) != 3 ||
        /* W32RUN uses a flat expand-down DS/SS to guard low addresses.
         * The CPU may already have set the accessed bit on either. */
        ((*code >> 40) & 0xfe) != 0xfa || ((*data >> 40) & 0xfe) != 0xf6 ||
        (u16)r->ss != ds || desc_limit(*data) >= CLIENT_LIN_BASE ||
        H->exc_eip > desc_limit(*code) ||
        sel_base(cs) || sel_base(ds) || !sel_big(cs) || !sel_big(ds) ||
        H->exc_eip < SHARED_DYN_END || H->exc_eip >= SHARED_LIN_END ||
        !prog_ok(H->exc_eip, 1, 0)) {
        kprintf("VQ exit target %x:%x ds=%x rights=%x,%x\n", cs, H->exc_eip, ds,
                code ? (u8)(*code >> 40) : 0, data ? (u8)(*data >> 40) : 0);
        return 0;
    }
    u32 need = reserve + sizeof(struct exc_block) + 8 + 3;
    if (r->esp < CLIENT_LIN_BASE + need || r->esp > SHARED_LIN_BASE ||
        !prog_ok(r->esp - need, need, 1)) {
        kprintf("VQ exit stack %x:%x needs %u bytes\n", r->ss, r->esp, need);
        return 0;
    }
    return exc_push(r, vec);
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
        (s32)(to->ran_ms - H->ct_since) < 0)    /* earlier: the rest of a quantum */
        panic("VQ switch state");
    for (u32 i = 0; i < VQ_PM; ++i)
        if (((const u8 *)&from->regs)[i] != outgoing[i] || ((const u8 *)r)[i] != incoming[i])
            panic("VQ switch frame byte %u", i);
}

#include "queue_chain.h"

int vq_empty(const struct vq_chain *chain)
{
    if ((chain->head == MAX_CT) != (chain->tail == MAX_CT))
        panic("VQ inconsistent endpoints");
    return chain->head == MAX_CT;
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

void vq_park(struct vq_chain *chain, struct regs *r, u32 owner, struct waiter *w)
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
    if (vq_empty(chain)) {
        chain->head = owner;
    } else {
        struct ct *tail = vq_waiter(chain->tail);
        if (!tail->vq_call || tail->vq_next != MAX_CT)
            panic("VQ invalid tail");
        tail->vq_next = owner;
    }
    chain->tail = owner;
    o->vq_call = w;
    o->vq_next = MAX_CT;
    o->state = CT_VXD;
    vq_switch(r, next);
    if (o->state != CT_VXD || o->vq_call != w || o->vq_next != MAX_CT)
        panic("VQ park switch");
    vq_pm(p, r);
    vq_vendor(o, &o->regs, W98RW_VXD_IOCTL, 2);
}

static struct waiter *vq_detach(struct vq_chain *chain, u32 id, u32 before)
{
    struct ct *chosen = &H->cts[id];
    struct waiter *w = chosen->vq_call;
    if (before == MAX_CT)
        chain->head = chosen->vq_next;
    else
        H->cts[before].vq_next = chosen->vq_next;
    if (id == chain->tail)
        chain->tail = before;
    chosen->vq_call = NULL;
    chosen->vq_next = 0;
    return w;
}

/* 314h runs before the slot is freed. A selected waiter is no longer on
 * the list; its continuation belongs to the caller of vq_pick. */
struct waiter *vq_unlink(struct vq_chain *chain, u32 owner)
{
    vq_host();
    struct ct *o = vq_waiter(owner);
    u32 prev = MAX_CT, before = MAX_CT, id = chain->head;
    for (u32 n = 0; id != MAX_CT; ++n) {
        if (n >= H->ct_top)
            panic("VQ cyclic queue");
        struct ct *t = vq_waiter(id);
        if (!t->vq_call)
            panic("VQ detached node in queue");
        if (id == owner)
            before = prev;
        prev = id;
        id = t->vq_next;
    }
    if (prev != chain->tail || (!o->vq_call && o->vq_next))
        panic("VQ invalid cancellation");
    if (!o->vq_call)
        return NULL;
    if (before == MAX_CT && owner != chain->head)
        panic("VQ owner missing from queue");
    return vq_detach(chain, owner, before);
}

/* Inspect and dequeue through the same scan. An ordinary signal may
 * preempt only if the winner outranks the running controller. */
static u32 vq_best(struct vq_chain *chain, u32 held, u32 *before)
{
    vq_host();
    if (held > H->ct_top || vq_empty(chain) != !held)
        panic("VQ invalid selection");
    if (!held)
        return MAX_CT;
    /* A 31Dh call may have changed any priority since enqueue. Walk
     * exactly held nodes, keeping the first at the highest live level.
     * Check the whole chain before changing any link. */
    u32 id = chain->head, prev = MAX_CT, best = MAX_CT, high = 0;
    for (u32 n = 0; n < held; ++n) {
        struct ct *t = vq_waiter(id);
        if (!t->vq_call)
            panic("VQ missing continuation");
        if (t->prio > high) {
            best = id;
            *before = prev;
            high = t->prio;
        }
        prev = id;
        id = t->vq_next;
    }
    if (id != MAX_CT || prev != chain->tail || best == MAX_CT)
        panic("VQ queue length");
    return best;
}

/* How many of the held callers rank above one that is not queued yet. */
u32 vq_outranked(struct vq_chain *chain, u32 held, u32 owner)
{
    u32 before, n = 0, prio = H->cts[owner].prio;
    if (!prio || prio > 31)
        panic("VQ invalid priority");
    if (vq_best(chain, held, &before) != MAX_CT)
        for (u32 id = chain->head; id != MAX_CT; id = H->cts[id].vq_next)
            n += H->cts[id].prio > prio;
    return n;
}

/* A parked caller of any process. Its selectors and stack mean something
 * only in its own address space, so check just what the kernel owns. */
static struct ct *vq_foreign(u32 owner)
{
    if (DOSHOST || !H->active || owner >= H->ct_top)
        panic("VQ no caller");
    struct ct *t = &H->cts[owner];
    if (t->state != CT_VXD || !t->vq_call || t->regs.eip != STUB_VENDOR + 2 ||
        t->prio < 1 || t->prio > 31)
        panic("VQ foreign caller");
    return t;
}

/* The caller that gets the next token once taken others are spoken for:
 * highest live priority, then arrival. Return its priority. Unlike
 * vq_best this also runs while the CPU idles inside a waiting thread. */
u32 vq_rank(const struct vq_chain *chain, u32 held, u32 taken, struct waiter **w)
{
    if (taken >= held)
        panic("VQ invalid rank");
    for (u32 prio = 31; prio; --prio) {
        u32 id = chain->head;
        for (u32 n = 0; n < held; ++n) {
            struct ct *t = vq_foreign(id);
            if (t->prio == prio && !taken--) {
                *w = t->vq_call;
                return prio;
            }
            id = t->vq_next;
        }
        if (id != MAX_CT)
            panic("VQ rank length");
    }
    panic("VQ no rank");
}

int vq_nudge(u32 owner, u32 as)
{
    if (owner >= H->ct_top || H->cts[owner].as != as)
        panic("VQ lost controller");
    ct_wake(H, owner);
    return H->cts[owner].state == CT_RUN;
}

int vq_preempts(struct vq_chain *chain, u32 held)
{
    u32 before;
    u32 best = vq_best(chain, held, &before);
    u32 running = H->cts[H->ct_cur].prio;
    if (!running || running > 31)
        panic("VQ invalid controller priority");
    return best != MAX_CT && H->cts[best].prio > running;
}

/* The Win32 session is over. Forget the first caller and its thread. */
struct waiter *vq_drop(struct vq_chain *chain)
{
    u32 id = chain->head;
    struct waiter *w = vq_foreign(id)->vq_call;
    vq_detach(chain, id, MAX_CT);
    H->cts[id].state = CT_FREE;
    return w;
}

struct waiter *vq_pick(struct vq_chain *chain, u32 held, u32 *level)
{
    u32 before = MAX_CT;
    u32 best = vq_best(chain, held, &before);
    if (best == MAX_CT || !level)
        panic("VQ missing selection");
    *level = H->cts[best].prio;
    return vq_detach(chain, best, before);
}

void vq_restore(struct regs *r, u32 owner, int irq)
{
    /* Save either the completed IOCTL or the interrupted controller
     * before restoring the chosen owner's pending call. */
    vq_host();
    struct ct *p = &H->cts[H->ct_cur], *o = vq_waiter(owner);
    if (o->vq_call || o->vq_next)
        panic("VQ owner still queued");
    if (irq)
        vq_pm(p, r);
    else
        vq_vendor(p, r, 0, 0);
    if (sel_base(o->fs) == sel_base(p->fs))
        panic("VQ shared TEB on return");
    o->state = CT_RUN;
    vq_switch(r, owner);
    if (p->state != CT_RUN)
        panic("VQ restore switch");
    if (irq)
        vq_pm(p, &p->regs);
    else
        vq_vendor(p, &p->regs, 0, 0);
    vq_vendor(o, r, W98RW_VXD_IOCTL, 2);
}

/* Termination is already accepted. Only its designated controller
 * may leave suspension to unwind a wait or enter the exit dispatcher.
 * Never change the parent's context or the ordinary ResumeThread path.
 * Return 1 for an interrupted 318h, 2 for an interrupted EXE and 3 for
 * a thread that waits for the disk: its call is made again when the
 * request ends and leads back to KERNEL32 or to the EXE, where the exit
 * is noticed. Nothing of the request points at the thread. */
u32 vq_request_exit(u32 owner, u32 as, int controlled)
{
    if (owner >= H->ct_top || H->cts[owner].as != as || H->cur_as == as)
        panic("VQ lost child");
    struct ct *t = &H->cts[owner];
    int wait = (u16)t->regs.cs == SEL_HOSTCODE && t->regs.eip == STUB_VENDOR + 2 &&
               t->regs.eax == 1;
    u32 suspended = 0;
    if (controlled && t->state == CT_SUSPENDED) {
        /* SuspendThread replaced the old state but left its saved
         * registers intact. Preserve the EXE registers for exc_push. */
        suspended = wait ? 1 : 2;
        t->state = wait ? CT_WAIT : CT_RUN;
    }
    if (controlled && t->state == CT_IOWAIT)
        return 3;
    if (t->state == CT_WAIT && !wait)
        panic("VQ wrong child wait frame");
    ct_wake(H, owner);
    if (t->state != CT_RUN)
        panic("VQ child not runnable");
    return suspended;
}

/* The completion service belongs to a different process than the
 * signaller. Wake it without changing the signaller's address space. */
void vq_wake_child(u32 owner, u32 as)
{
    vq_host();
    if (owner >= H->ct_top || H->cts[owner].as != as || H->cur_as == as)
        panic("VQ bad post target");
    ct_wake(H, owner);
    if (H->cts[owner].state != CT_RUN)
        panic("VQ blocked post target");
}

/* Keep the slot reserved until KERNEL32's thread_kill_others reaches
 * it. No intervening scheduler decision may return to its user code. */
void vq_retire(u32 owner)
{
    vq_host();
    if (owner >= H->ct_top || owner == H->ct_cur || H->cts[owner].as != H->cur_as ||
        H->cts[owner].state != CT_RUN || H->cts[owner].vq_call)
        panic("VQ invalid stopped waiter");
    H->cts[owner].state = CT_VXD_DONE;
}

/* The wait completed synchronously on its private stack. Leave its
 * real success at RETF, then continue the controller's live driver call.
 * The caller owns the original controller registers across this pair. */
void vq_back(struct regs *r, u32 controller)
{
    vq_host();
    if (controller >= H->ct_top || controller == H->ct_cur)
        panic("VQ wrong controller");
    struct ct *w = &H->cts[H->ct_cur], *c = &H->cts[controller];
    if (c->state != CT_RUN || c->as != w->as || sel_base(c->fs) == sel_base(w->fs))
        panic("VQ invalid controller");
    vq_vendor(w, r, 0, 0);
    vq_vendor(c, &c->regs, 0, 0);
    vq_switch(r, controller);
    if (w->state != CT_RUN)
        panic("VQ waiter lost on return");
    vq_vendor(w, &w->regs, 0, 0);
    vq_vendor(c, r, 0, 0);
}
