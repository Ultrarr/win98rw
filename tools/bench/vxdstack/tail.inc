/* SPDX-License-Identifier: GPL-2.0-or-later
 * TAILVXD: any number of processes own calls in one driver, each on one
 * of its semaphores, and several may share a semaphore. A post can come
 * from any process, from a timer, or never.
 *
 * The VMM's count of a semaphore holds two kinds of token. Those given
 * to a process (its pending) wait for its controller, which alone can
 * enter its address space. The others are loose. Loose tokens are given
 * out at the first safe point after a post, each to the waiter of the
 * highest live priority among all processes, the longest waiting one
 * among equals. A caller that finds a loose token takes it at once. */
extern s32 *vq_tokens(u32 sem);     /* the private vmm.c: NULL once destroyed */
extern u32 vq_rank(const struct vq_chain *, u32 held, u32 taken, struct waiter **);
extern int vq_nudge(u32 owner, u32 as);

static int tail_due;                /* posted since tail_settle looked */

static struct vq_state *tail_of(u32 as)
{
    struct vq_state *q = for_as(as);
    return q->tail ? q : NULL;
}

/* Tokens of sem that already belong to a parked caller */
s32 vq_promised(u32 sem)
{
    if (!running || !running->queue->tail || running->state != ENTERING)
        return 0;
    s32 n = 0;
    for (struct vq_state *v = children; v; v = v->next)
        if (v->tail && v->sem == sem)
            n += (s32)v->pending;
    return n;
}

static int tail_post(u32 sem)
{
    for (struct vq_state *v = children; v; v = v->next)
        if (v->tail && v->sem == sem)
            return tail_due = 1;
    return 0;                       /* nobody waits: the VMM keeps the token */
}

/* On the boot stack with interrupts off, in any address space and also
 * while the CPU idles. Only marks tokens and wakes controllers. */
static void tail_settle(void)
{
    if (!tail_due || running || timer_irq || fixture.posting)
        return;
    tail_due = 0;
    for (struct vq_state *q = children; q; q = q->next) {
        if (!q->tail || !q->sem)
            continue;
        const s32 *tokens = vq_tokens(q->sem);
        VQ(tokens);
        s32 loose = *tokens;
        for (struct vq_state *v = children; v; v = v->next)
            if (v->tail && v->sem == q->sem)
                loose -= (s32)v->pending;
        VQ(loose >= 0);
        while (loose--) {
            struct vq_state *best = NULL;
            u32 high = 0, first = 0;
            for (struct vq_state *v = children; v; v = v->next) {
                struct waiter *w;
                if (!v->tail || v->sem != q->sem || v->pending == v->held)
                    continue;
                u32 prio = vq_rank(&v->chain, v->held, v->pending, &w);
                VQ(w->queue == v && w->state == PARKED);
                if (!best || prio > high || (prio == high && (s32)(w->seq - first) < 0)) {
                    best = v;
                    high = prio;
                    first = w->seq;
                }
            }
            if (!best)
                break;
            best->pending++;
            best->posts++;
            if (!best->posting)
                vq_nudge(best->thread, best->as);
        }
    }
}

/* The process ends itself while its calls are out: its last thread now
 * waits for them as after a request from another process. */
int vq_self_exit(void)
{
    struct vq_state *q = for_as(H->cur_as);
    if (!q->controlled || !q->held || q->external)
        return 0;
    VQ(vm_cur == q->vm && context() == q->cr3 && H->cts[H->ct_cur].state == 1);
    q->thread = H->ct_cur;
    q->held_at_exit = q->held;
    q->external = q->self = q->dispatched = 1;  /* already inside KERNEL32 */
    return 1;
}

/* 314h frees the slot of a thread whose file call waits for the disk.
 * The request goes on into the kernel's own buffer (kio.c). Its end only
 * wakes slots in CT_IOWAIT, so a new thread in this one is not touched. */
static u32 io_slot, io_gen_was;
void vq_io_freed(u32 owner)
{
    struct vq_state *q = tail_of(H->cts[owner].as);
    if (!q)
        return;
    q->io_freed++;
    io_slot = owner;
    io_gen_was = kio_gen;
}

void vq_thread_made(u32 owner)
{
    if (io_slot && io_slot == owner && kio_gen == io_gen_was)
        kprintf("\nVTR reused=1 busy=1\n");
    io_slot = 0;
}

static int tail_route(struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out)
{
    VQ(!running && !a[4] && !out && !a[3] && vm_frame == r);
    VQ((u32)r == (u32)boot_stack_top - 16 - PM);
    u32 code = r->ecx, got = 0;
    struct vq_state *q = tail_of(H->cur_as);
    d->hwin32 = a[5];
    if (code == 1) {
        if (for_as(H->cur_as) != &fixture || fixture.control) {
            r->eax = 170;           /* ERROR_BUSY: one controller per process */
            r->ecx = 0;
            return 1;
        }
        q = heap_alloc(sizeof *q, 1);
        if (!q) {
            r->eax = E_NOT_ENOUGH_MEMORY;
            r->ecx = 0;
            return 1;
        }
        q->chain.head = q->chain.tail = MAX_CT;
        q->life = q->controlled = q->tail = 1;
        q->control = d;
        q->thread = H->ct_cur;
        q->as = H->cur_as;
        q->cr3 = context();
        q->vm = vm_cur;
        q->next = children;
        children = q;
        update_returns();
    }
    if (code == 2) {
        if (!q || q->control != d || q->external || H->ct_cur == q->thread) {
            r->eax = E_INVALID_HANDLE;
            r->ecx = 0;
            return 1;
        }
        VQ(a[1] == 16 && user_ok(in, 16) && !q->selected);
        start_wait(q, d, r, a, in, out);
        tail_settle();
        return 1;
    }
    r->eax = send(d, code, in, a[1], 0, 0, &got);
    __asm__ volatile("cli\n cld" ::: "memory");
    r->ecx = got;
    tail_settle();
    return 1;
}

static void tail_closed(struct vq_state *q)
{
    u32 owners = 0, waiting = 0;
    for (struct vq_state *v = children; v; v = v->next)
        if (v->tail) {
            owners++;
            waiting += v->held - v->pending;
        }
    kprintf("\nVTK parked=%u resumed=%u early=%u forced=%u pages=%u,%u depth=%u active=%u io=%u freed=%u "
            "self=%u owners=%u waiting=%u\n",
            q->parked, q->resumed, q->early, q->forced, q->allocated, q->released, q->depth,
            q->dispatched && !q->self, q->io_exit, q->io_freed, q->self, owners, waiting);
}

/* The Win32 session ends with calls that never got their post. Nothing
 * may run them again: their threads, buffers and address spaces go now.
 * Give back the stacks. The driver still counts these calls as its own,
 * so it stays loaded for good, with the semaphores its timers may post. */
void vq_session_end(void)
{
    if (!children)
        return;
    VQ(!running && !timer_irq);
    u32 calls = 0, pages = 0;
    while (children) {
        struct vq_state *q = children;
        VQ(!q->selected && !q->posting);
        u32 released = q->released;
        while (!vq_empty(&q->chain)) {
            struct waiter *w = vq_drop(&q->chain);
            VQ(w->queue == q && w->state == PARKED);
            release_waiter(w);
            q->held--;
            calls++;
        }
        VQ(!q->held && q->allocated == q->released);
        pages += q->released - released;
        q->control->ddb = NULL;
        children = q->next;
        VQ(heap_free(q));
    }
    tail_due = 0;
    update_returns();
    kprintf("\nVTE abandoned=%u pages=%u\n", calls, pages);
}
