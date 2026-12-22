/* SPDX-License-Identifier: GPL-2.0-or-later
 * LIFEVXD owns a single dynamic DIOC handle and a single outstanding
 * waiter. Its signalling thread is also its only closer. */
static u32 stack_alloc(void);
static void finish_close(void);

/* On a preemptible 28h entry keep the signalling VxD's live call
 * chain on its own page. Its saved frame points to that page too. */
static void signal_yield(struct sregs *f)
{
    struct vq_state *q = &fixture;
    struct waiter *s = q->signaller;
    VQ(s && q->held == 1 && q->pending == 1 && s->owner == H->ct_cur);
    VQ(vm_frame == &s->trap && inside(s, (u32)f, sizeof *f));
    VQ(f->ebp == (u32)&s->trap.edi && !vmm_nesting());
    struct sregs saved = *f;
    if (!k_setjmp(&s->resume))
        k_longjmp(&q->boot, YIELD);
    VQ(s == q->signaller && q->posting && !q->held && !q->pending);
    VQ(s->owner == H->ct_cur && vm_frame == &s->trap);
    VQ(same(&saved, f, sizeof saved));
}

static __attribute__((noinline)) void signal_dispatch(struct regs *r)
{
    struct vq_state *q = &fixture;
    struct waiter *s = q->signaller;
    VQ(!running && !q->selected && !q->posting && s && H->ct_cur == s->owner);
    VQ(context() == q->cr3 && H->cur_as == q->as && same(r, &s->trap, PM));
    guards(s);
    q->posting = 1;
    use_frame(&s->trap);
    int reason = k_setjmp(&q->boot);
    if (!reason) {
        if (q->immediate) {
            VQ(inside(s, s->resume.esp, 4));
            VQ(s->resume.eip >= KBASE && s->resume.eip < (u32)_kernel_end);
            k_longjmp(&s->resume, 1);
        }
        vq_start(s, (u32)s + SIZE - EDGE);
    }
    q->posting = 0;
    use_frame(r);
    guards(s);
    VQ(context() == q->cr3 && same(r, &s->trap, PM));
    if (reason == YIELD) {
        VQ(!q->immediate && q->pending == 1);
        q->immediate = 1;
        /* Save the pending 443h itself. Resume it only when the
         * scheduler next returns to this exact controller frame. */
        drain(q, r, 1);
        return;
    }
    VQ(reason == FINISH && !s->result && !s->got);
    r->eax = 0;
    r->ecx = 0;
    q->signaller = NULL;
    release_waiter(s);
    if (q->handoff) {
        VQ(!q->immediate && q->pending == 1);
        q->immediate = 1;
        drain(q, r, 0);
    }
}

static void start_signal(struct dioc *d, struct regs *r)
{
    struct vq_state *q = &fixture;
    VQ(q->held == 1 && !q->signaller && !q->pending && !q->delayed);
    u32 avail = mm_free_frames(), phys = mm_phys_free_frames();
    u32 addr = stack_alloc();
    if (!addr) {
        r->eax = E_NOT_ENOUGH_MEMORY;
        r->ecx = 0;
        return;
    }
    VQ(mm_free_frames() + PAGES == avail && mm_phys_free_frames() + PAGES == phys);
    struct waiter *s = P2V(addr);
    memset(s, FILL, SIZE);
    *s = (struct waiter){ .queue = q, .owner = H->ct_cur, .d = d, .id = r->ecx };
    memcpy(&s->trap, r, PM);
    q->allocated += PAGES;
    q->signaller = s;
    signal_dispatch(r);
}

/* A lower priority thread may run when its controller actually yields.
 * Return 0 to the controller so its Win32 wait checks the object again. */
int vq_ready(void)
{
    struct vq_state *q = for_as(H->cur_as);
    return q->life && !q->external && q->pending && q->held && !q->signaller && vm_cur == q->vm &&
           H->ct_cur == q->thread && H->cur_as == q->as;
}

int vq_yield_to_waiter(struct regs *r)
{
    struct vq_state *q = for_as(H->cur_as);
    if (!vq_ready())
        return 0;
    VQ(context() == q->cr3);
    r->eax = 0;
    drain(q, r, 1);
    if (q->closing)
        finish_close();
    return 1;
}

/* The parent may request termination, but cannot drain a continuation
 * that refers to user data in a different address space. Wake the
 * child and let its KERNEL32 perform the final 314h in that context. */
int vq_external(u32 as)
{
    struct vq_state *q = for_as(as);
    if (!q->life || !q->held || q->as != as || vm_cur != q->vm)
        return 0;
    VQ(H->cur_as != q->as && !q->signaller && !q->external);
    VQ(q->controlled || (q->delayed && q->held == 1));
    /* A worker may already have returned before the parent requested
     * termination. Only outstanding calls belong to the forced drain. */
    q->held_at_exit = q->held;
    q->external = 1;
    extern u32 vq_request_exit(u32, u32, int);
    q->suspended = vq_request_exit(q->thread, as, q->controlled);
    if (q->suspended == 3) {        /* its disk call ends first */
        q->suspended = 0;
        q->io_exit = 1;
    }
    return 1;
}

/* An accepted exit holds the process open until all driver waits
 * finish. Never wait on the boot stack for a signal from another
 * process. Consume only available tokens and sleep in KERNEL32 again. */
int vq_exit_ready(void)
{
    struct vq_state *q = for_as(H->cur_as);
    return q->controlled && q->external && q->thread == H->ct_cur && H->cur_as == q->as &&
           q->pending && vm_cur == q->vm;
}

int vq_exit_poll(struct regs *r)
{
    struct vq_state *q = for_as(H->cur_as);
    if (!q->controlled || !q->external || H->cur_as != q->as)
        return 0;
    VQ(q->thread == H->ct_cur && vm_cur == q->vm && q->cr3 == context() && vm_frame == r);
    u8 saved[PM];
    memcpy(saved, r, PM);
    while (q->pending) {
        extern void vq_retire(u32);
        VQ(q->held && !running && !q->posting && !timer_irq && !q->selected);
        u32 level;
        struct waiter *w = vq_pick(&q->chain, q->held, &level);
        VQ(w && w->queue == q && w->state == PARKED);
        u32 owner_id = w->owner;
        w->state = CHOSEN;
        q->selected = w;
        r->eax = r->ecx = 0;
        vq_restore(r, owner_id, 0);
        transfer(r, w);
        VQ(H->ct_cur == owner_id);
        vq_back(r, q->thread);
        vq_retire(owner_id);
        q->forced++;
    }
    memcpy(r, saved, PM);
    use_frame(r);
    return q->held != 0;
}

/* Account for the second, synchronous wait on an independent stack.
 * It must not consume a token or alter the outer queued continuation. */
int vq_inner(struct sregs *f, u32 depth)
{
    struct vq_state *q = &fixture;
    struct waiter *s = q->signaller;
    if (!s || s->id != 9 || !q->posting)
        return 0;
    VQ(q->life && s->owner == H->ct_cur && q->held == 1 && !q->pending);
    VQ(f->eax != q->sem && inside(s, (u32)f, sizeof *f) && vm_frame == &s->trap);
    guards(s);
    if (depth) {
        q->allocated++;
        q->released++;
        q->nested++;
        if (depth > q->depth)
            q->depth = depth;
    }
    return 1;
}

/* ExitProcess calls 314h before releasing user memory or handles. The
 * child's one pending call has armed its own completion timer. Give
 * it time to finish, preserving the 314h caller's entire PM context.
 * Return to the exiting controller, never to the worker's user code. */
int vq_exiting(struct regs *r, u32 owner_id)
{
    struct vq_state *q = for_as(H->cur_as);
    if (!q->life)
        return 0;
    VQ(vm_cur == q->vm && q->thread == H->ct_cur && H->cur_as == q->as);
    VQ(q->held == 1 && q->delayed && !q->signaller && !q->exiting);
    VQ(context() == q->cr3 && vm_frame == r);
    q->exiting = 1;
    u32 start = vtd_ms();
    while (!q->pending) {
        __asm__ volatile("sti\n hlt\n cli" ::: "memory");
        vmmev_run_blocked();
        if (vtd_ms() - start > 5000)
            panic("VQ process completion missing");
    }
    u8 saved[PM];
    memcpy(saved, r, PM);
    r->eax = r->ecx = 0;
    drain(q, r, 0);
    VQ(!q->pending && !q->held && H->ct_cur == owner_id);
    vq_back(r, q->thread);
    memcpy(r, saved, PM);
    use_frame(r);
    if (q->closing)
        finish_close();
    return 1;
}

/* Hold the original loader reference through the final callback and
 * the complete wait return. The device slot is not reusable meanwhile. */
int vq_pinned(u32 handle)
{
    for (struct vq_state *v = children; v; v = v->next)
        if (v->control->ldr == handle)
            return 1;
    struct vq_state *q = &fixture;
    return q->life && q->control && handle == q->control->ldr &&
           (q->held || q->signaller || q->line || q->posting || running || q->selected);
}

static void notify_close(struct dioc *d)
{
    u32 got = 0;
    VQ(!send(d, DIOC_CLOSEHANDLE, 0, 0, 0, 0, &got));
}

static void finish_close(void)
{
    struct vq_state *q = &fixture;
    struct dioc *d = q->control;
    VQ(q->life && d && d->ldr && d->unload && !q->signaller && !q->held);
    VQ(!q->pending && !running && !q->selected && !q->line && !timer_irq);
    VQ(vq_empty(&q->chain) && q->posts == 1 && q->resumed == 1 && q->allocated == q->released);
    if (q->aliases || q->nested || q->external)
        kprintf("\nVXK aliases=%u nested=%u external=%u", q->aliases, q->nested, q->external);
    kprintf("\nVLK irq=%u immediate=%u process=%u close=%u pages=%u,%u depth=%u\n",
            q->device_irq, q->immediate, q->exiting, q->closing, q->allocated, q->released, q->depth);
    if (!q->closing) notify_close(d);
    if (!q->closing || VQ_RETRY_UNLOAD)
        VQ(!vq_pinned(d->ldr) && !vxdldr_release(d->ldr));
    d->ddb = NULL;
    clear_fixture();
}

/* Restrict sibling lookup to dynamic opens of the very same module
 * by this process. A closed handle can still own the live DIOC frame. */
static int same_open(const struct dioc *a, const struct dioc *b)
{
    return a && b && a->ddb && a->ddb == b->ddb && a->tag == b->tag &&
           a->ldr && a->ldr == b->ldr && a->unload && b->unload;
}

static int vq_close(struct dioc *d, struct regs *r)
{
    struct vq_state *q = d->vq_kind == VQ_TAIL ? NULL : for_device(d);
    if (d->vq_kind == VQ_TAIL) {
        for (q = children; q && q->control != d; q = q->next)
            ;
        if (!q)
            return 0;               /* an open that owns no calls */
    }
    if (!q)
        q = &fixture;
    if (!q->life || !same_open(d, q->control))
        return 0;
    if (q->controlled) {
        VQ(d == q->control && !q->held && !q->pending && !running && vq_empty(&q->chain));
        VQ((q->parked || q->owned || q->tail) && q->parked == q->resumed && q->posts == q->resumed);
        VQ(q->allocated == q->released && q->forced == q->held_at_exit);
        struct vq_state **link = &children;
        while (*link && *link != q)
            link = &(*link)->next;
        VQ(*link == q);
        *link = q->next;
        update_returns();
        if (q->tail) {
            tail_closed(q);
            VQ(heap_free(q));
            return 0;
        }
        u32 peers = 0, waiting = 0;
        for (struct vq_state *v = children; v; v = v->next) {
            VQ(v->as != q->as && v->sem != q->sem && v->control->ldr != d->ldr);
            peers++;
            waiting += v->held - v->pending;
        }
        kprintf("\nVCK held=0 parked=%u resumed=%u forced=%u pages=%u,%u depth=%u%s",
                q->parked, q->resumed, q->forced, q->allocated, q->released, q->depth,
                q->dispatched ? " active=1" : "");
        if (q->owned)
            kprintf(" faults=%u", q->faults);
        if (q->suspended) {
            VQ(q->external && q->dispatched == (q->suspended == 2));
            kprintf(" suspended=1");
        }
        if (peers)
            kprintf(" peers=%u waiting=%u", peers, waiting);
        kprintf("\n");
        /* The parent still owns a reference. Use normal close dispatch. */
        VQ(heap_free(q));
        return 0;
    }
    VQ(H->ct_cur == q->thread && H->cur_as == q->as && context() == q->cr3);
    VQ(!q->closing && !q->signaller && !running);
    for (u32 i = 0; i < MAX_DIOC; ++i) {
        struct dioc *other = &tab[i];
        if (other == d || other == q->retired || !same_open(other, d))
            continue;
        notify_close(d);
        VQ(!vxdldr_release(d->ldr));
        if (d == q->inflight) {
            VQ(q->held && !q->retired);
            q->retired = d;
        } else
            d->ddb = NULL;
        if (d == q->control)
            q->control = other;
        q->aliases++;
        r->eax = 0;
        return 1;
    }
    VQ(d == q->control);
    if (q->held) {
        VQ(q->held == 1 && q->delayed && !q->exiting);
        q->closing = 1;
        notify_close(d);
        /* A veto keeps the last reference for later opens as on SE.
         * Only the retry experiment drops it after the call returns. */
        VQ(vq_pinned(d->ldr) && vxdldr_release(d->ldr) == 7); /* ERR_DEVICE_REFUSED */
    } else
        finish_close();
    r->eax = 0;
    return 1;
}
