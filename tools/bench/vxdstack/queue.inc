/* SPDX-License-Identifier: GPL-2.0-or-later
 * G10c/d, disposable probes only. Private state per controlled process and semaphore.
 * LIFEVXD can close its last handle while a call still owns the driver. */
#include "dpmi.h"
#include "queue_chain.h"
#include <stddef.h>

#define VQ(x) do { if (!(x)) panic("VQ invariant %u", (u32)__LINE__); } while (0)
enum { PAGES = VQ_STACK_PAGES, SIZE = PAGES * 4096, EDGE = 64, FILL = 0xa5,
       HEADER = 192, LOW = HEADER + EDGE,
       PM = offsetof(struct regs, v86_es) };
enum { ENTERING, PARKED, CHOSEN, TAKEN };
enum { YIELD = 1, FINISH, FAULT };
extern u32 boot_stack_top[];
extern char _kernel_end[];
extern NORETURN void vq_start(void *, u32);
extern void vq_restore(struct regs *, u32, int);
extern int vq_can_irq(struct regs *, u32);
extern void vq_back(struct regs *, u32);

struct waiter {
    struct regs trap;
    struct jbuf resume;
    struct dioc *d;
    struct vq_state *queue;
    u32 owner, id, event, in, handle, result, got, state, terminating;
    u32 nin, out, nout;             /* checked before entry, OWNRVXD has output */
    u32 cr2, err, eip;              /* the page fault that ended the call */
    u32 seq;                        /* TAILVXD, order of arrival across processes */
};
_Static_assert(sizeof(struct waiter) <= HEADER && PM == 76, "VQ header");
_Static_assert(PAGES == 1 || PAGES == 2 || PAGES == 8, "VQ stack size");

struct vq_state {
    struct vq_state *next;
    struct vq_chain chain;
    struct waiter *selected, *signaller;
    u32 life, handoff, immediate, line, device_irq, closing, exiting, delayed;
    struct jbuf boot;
    struct vm *vm;
    struct dioc *control, *retired, *inflight;
    u32 aliases, nested, external, controlled, forced, held_at_exit, dispatched;
    u32 thread, as, cr3, sem, posting, suspended;
    u32 held, peak, parked, resumed, allocated, released, depth, rejected, scale;
    u32 burst, pending, posts, irq_posts, cancelled, abandoned;
    u32 owned, faults;               /* OWNRVXD, calls ended by a page fault */
    u32 race, early, in_event;       /* RACEVXD, returns that never parked, nested waits */
    u32 tail, self, io_exit, io_freed;  /* TAILVXD, see tail.inc */
    u32 picks, levels[3];            /* original three-way SE trace only */
};

/* The older single-controller probes share a fixture. Controlled
 * process exits may overlap. Link an entry only after DIOC 1 succeeds
 * and drop it on the owning close after the final waiter is retired. */
static struct vq_state fixture = { .chain = { MAX_CT, MAX_CT } };
static struct vq_state *children;

/* Skip the return hook entirely outside a probe. Recompute this bit
 * whenever we publish or remove a controller with interrupts off. */
int vq_return_enabled;
static void update_returns(void)
{
    vq_return_enabled = fixture.control || children;
}

static void clear_fixture(void)
{
    memset(&fixture, 0, sizeof fixture);
    fixture.chain.head = fixture.chain.tail = MAX_CT;
    update_returns();
}
/* Only the currently executing private stack owns the boot return.
 * Nothing parked is reachable through this CPU-local pointer. */
static struct waiter *running;
static int tail_post(u32 sem);
static void start_wait(struct vq_state *, struct dioc *, struct regs *, const u32 *, u32, u32);
static u32 tail_seq;

int vq_active(void) { return running || (fixture.signaller && fixture.posting); }

static struct vq_state *for_as(u32 as)
{
    for (struct vq_state *v = children; v; v = v->next)
        if (v->vm == vm_cur && v->as == as)
            return v;
    return &fixture;
}

static struct vq_state *for_device(const struct dioc *d)
{
    for (struct vq_state *v = children; v; v = v->next)
        if (v->control->ddb == d->ddb && v->control->ldr == d->ldr)
            return v;
    return NULL;
}

static int same(const void *p, const void *r, u32 n)
{
    const u8 *a = p, *b = r;
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

/* The DDB is fixed for the lifetime of an open. Keep ordinary IOCTLs
 * off the diagnostic path without rescanning probe names on each call. */
enum { VQ_NORMAL, VQ_QUEUE, VQ_SCALE, VQ_BURST, VQ_LIFE, VQ_CONTROLLED, VQ_OWNER, VQ_RACE, VQ_TAIL };
static u8 vq_kind(const void *name)
{
    if (same(name, "QUEUEVXD", 8)) return VQ_QUEUE;
    if (same(name, "SCALEVXD", 8)) return VQ_SCALE;
    if (same(name, "BURSTVXD", 8)) return VQ_BURST;
    if (same(name, "LIFEVXD ", 8)) return VQ_LIFE;
    if (same(name, "RACEVXD ", 8)) return VQ_RACE;
    if (same(name, "TAILVXD ", 8)) return VQ_TAIL;
    if (same(name, "EXITVXD ", 8) || same(name, "EXITVXB ", 8)) return VQ_CONTROLLED;
    if (same(name, "OWNRVXD ", 8) || same(name, "OWNRVXB ", 8)) return VQ_OWNER;
    return VQ_NORMAL;
}

static u32 context(void)
{
    u32 flags, cr3;
    __asm__ volatile("pushfl; popl %0; mov %%cr3,%1" : "=r"(flags), "=r"(cr3) :: "memory");
    VQ(!(flags & (EFL_IF | 0x400)) && !DOSHOST && H->active && !H->depth);
    VQ(vm_cur == dpmi_vm && !vmm_nesting() && !kio_ctx.kind);
    VQ(tss_get_esp0() == (u32)boot_stack_top - 16);
    return cr3;
}

static void use_frame(struct regs *r)
{
    vm_frame = r;
    vmm_client_enter(r);
    VQ(vmm_client(vm_cur) == (u32)&r->edi);
}

static int inside(struct waiter *w, u32 addr, u32 size)
{
    return !(addr & 3) && addr >= (u32)w + LOW && addr <= (u32)w + SIZE - EDGE - size;
}

static void guards(struct waiter *w)
{
    const u8 *p = (const u8 *)w;
    for (u32 i = 0; i < EDGE; i++)
        VQ(p[HEADER + i] == FILL && p[SIZE - 1 - i] == FILL);
    for (u32 i = 0; i < SIZE; i += 4096)
        VQ((mm_pte_get((u32)w + i) & 0xfffff007u) == (V2P((u32)w + i) | 3u));
}

static void owner(struct waiter *w)
{
    struct vq_state *q = w->queue;
    VQ(vm_cur == q->vm && context() == q->cr3 && H->cur_as == q->as && H->ct_cur == w->owner);
    VQ(w->d->ddb == q->control->ddb && w->d->hwin32 == w->handle);
    VQ(user_ok(w->in, 8) && *(u32 *)w->in == w->id && *(u32 *)(w->in + 4) == w->event);
    guards(w);
}

/* Leave the wait on its private stack until a post selects this call. */
static void park(struct vq_state *q, struct waiter *w, struct sregs *f)
{
    q->parked++;
    w->state = PARKED;
    struct sregs saved = *f;
    if (!k_setjmp(&w->resume))
        k_longjmp(&q->boot, YIELD);

    owner(w);
    VQ(running == w && q->selected == w && w->state == CHOSEN);
    VQ(vm_frame == &w->trap && vmm_client(q->vm) == (u32)&w->trap.edi);
    VQ(same(&saved, f, sizeof saved));
    VQ(q->pending);
}

/* Lab only: request a COM1 interrupt here. IF is clear, so it stays
 * pending until the CPU next runs with interrupts on. */
static void inject(struct waiter *w, u32 point)
{
    if (w->event == point)
        outb(0x3f9, 2);
}

/* RACEVXD needs no gate. Called for an empty semaphore before the first
 * halt. First serve what is already pending: interrupts, then events. A
 * token posted there goes to the highest live priority, counting this
 * caller, which wins a tie as on SE. Otherwise link the caller. From the
 * last look at the count until another thread's frame is restored,
 * interrupts stay off, so a post is seen either here or by the scan of
 * the queue. A wait made by an event callback cannot be parked: the
 * event dispatcher below it has not finished. It runs to completion on
 * the stack it is on. */
int vq_enter(struct sregs *f, const volatile s32 *tokens)
{
    extern int vq_in_event(void);
    struct waiter *w = running;
    if (!w || !w->queue->race)
        return 0;
    struct vq_state *q = w->queue;
    if (vq_in_event() || f->eax != q->sem) {
        q->in_event++;
        return 0;
    }
    VQ(w->state == ENTERING && f->id == 0x10027 && f->ecx == 5);
    __asm__ volatile("sti\n nop\n cli" ::: "memory");
    vmmev_run_blocked();
    __asm__ volatile("cli" ::: "memory");
    VQ(running == w && !q->selected && *tokens == (s32)q->pending);
    if (q->pending > vq_outranked(&q->chain, q->held - 1, w->owner))
        return 1;
    VQ(inside(w, (u32)f, sizeof *f));
    owner(w);
    VQ(vm_frame == &w->trap);
    inject(w, 7);
    park(q, w, f);
    return 1;
}

/* No pointer to an outer interrupt handler or thread table entry is
 * retained here. Only this private chain survives the return to user mode. */
int vq_wait(struct sregs *f, s32 tokens)
{
    struct waiter *w = running;
    if (!w || w->queue->race)
        return 0;
    struct vq_state *q = w->queue;
    VQ(w->state == ENTERING && (q->tail || !tokens) && f->id == 0x10027 && f->ecx == 5);
    /* TAILVXD uses EBP itself, as a driver may. */
    VQ(inside(w, (u32)f, sizeof *f) && (q->tail || f->ebp == (u32)&w->trap.edi));
    VQ(user_ok(w->event, 3));
    const volatile u8 *gate = (const volatile u8 *)w->event;
    VQ(gate[0] == 6 && !gate[1]);
    if (!gate[2])
        return 0;

    owner(w);
    VQ(vm_frame == &w->trap && (!q->sem || q->sem == f->eax));
    q->sem = f->eax;
    if (q->life && !q->controlled) {
        VQ(!q->inflight);
        q->inflight = w->d;
    }
    if (q->tail)
        w->seq = ++tail_seq;
    park(q, w, f);
    return 1;
}

/* IRQ posts only record tokens. Service 28h in a thread may also
 * hand control to a higher priority waiter before the service returns. */
static int timer_irq;

void vq_irq_enter(void)
{
    VQ(!timer_irq);
    timer_irq = 1;
}

void vq_irq_return(void)
{
    VQ(timer_irq);
    timer_irq = 0;
}

int vq_device_irq(u32 line, int in_vm)
{
    struct vq_state *q = &fixture;
    if (!q->life || (line != 3 && line != 4))
        return vpicd_hw_int(line, in_vm);
    VQ(!q->line);
    q->line = line;
    int handled = vpicd_hw_int(line, in_vm);
    q->line = 0;
    return handled;
}

static void signal_yield(struct sregs *f);

void vq_post(struct sregs *f, s32 tokens)
{
    struct vq_state *q = &fixture;
    if (tail_post(f->eax))
        return;
    for (struct vq_state *v = children; v; v = v->next)
        if (v->sem == f->eax) {
            q = v;
            break;
        }
    if (!q->sem || f->eax != q->sem)
        return;
    if (q->race) {
        /* From any thread, event or interrupt, also while a caller is
         * running towards its wait. Only a later safe point selects. */
        VQ(f->id == 0x10131 && tokens > 0 && (u32)tokens == q->pending + 1);
        q->pending++;
        q->posts++;
        return;
    }
    VQ(!running && !q->selected);
    VQ(tokens > 0 && (u32)tokens == q->pending + 1);
    q->pending++;
    q->posts++;
    if (f->id == 0x10028) {
        VQ(q->life && q->posting && !timer_irq && !q->line);
        f->eflags |= EFL_IF;
        if (vq_preempts(&q->chain, q->held)) {
            /* In the SE DIOC trace the driver finishes its signal first.
             * An explicitly preemptible service can suspend even that call. */
            if (VQ_PREEMPTIBLE)
                signal_yield(f);
            else
                q->handoff = 1;
        }
        return;
    }
    VQ(f->id == 0x10131);
    VQ(q->posting || (q->burst && timer_irq) ||
       (q->life && (q->line || q->delayed)));
    if (q->line) {
        VQ(!q->device_irq);
        q->device_irq = q->line;
    }
    if (timer_irq)
        q->irq_posts++;
}

void vq_taken(struct sregs *f, s32 tokens)
{
    struct waiter *w = running;
    if (!w)
        return;
    struct vq_state *q = w->queue;
    if (q->race) {
        if (f->eax != q->sem)
            return;                 /* a nested wait on another semaphore */
        if (w->state == ENTERING) {
            /* The token was there first. This call never parks. */
            VQ(!q->selected && q->pending && (u32)tokens == q->pending - 1);
            q->pending--;
            q->early++;
            w->state = TAKEN;
            return;
        }
    }
    if (q->tail && w->state == ENTERING) {
        q->early++;                 /* a loose token, this call never parks */
        w->state = TAKEN;
        return;
    }
    VQ(w == q->selected && w->state == CHOSEN && f->eax == q->sem);
    VQ(q->pending && (q->tail ? tokens >= (s32)q->pending - 1 : (u32)tokens == q->pending - 1));
    q->pending--;
    VQ(H->ct_cur == w->owner && inside(w, (u32)f, sizeof *f));
    w->state = TAKEN;
}

/* Called on the private stack for a ring-0 page fault nobody could
 * resolve. The ordinary kernel gives a fault of its own code on client
 * memory to the client and drops the work (cpu.c). Do the same for the
 * call that runs here. A driver may also touch its caller's buffer after
 * a peer has freed it, which cannot happen while calls are synchronous.
 * Any other fault returns and stops the machine as before. */
void vq_fault(const struct regs *k, u32 cr2)
{
    struct waiter *w = running;
    extern int vq_in_event(void);   /* its dispatcher would never finish */
    if (!w || timer_irq || vmm_nesting() || vq_in_event() || vm_frame != &w->trap || cr2 >= KBASE ||
        (u32)k < (u32)w + LOW || (u32)k >= (u32)w + SIZE - EDGE ||
        (w->state != ENTERING && w->state != TAKEN))
        return;
    if (!(k->eip >= KBASE && k->eip < (u32)_kernel_end) &&
        !(cr2 - w->in < w->nin) && !(cr2 - w->out < w->nout))
        return;
    w->cr2 = cr2;
    w->err = k->err;
    w->eip = k->eip;
    k_longjmp(&w->queue->boot, FAULT);
}

NORETURN void vq_worker(void *ptr)
{
    struct waiter *w = ptr;
    struct vq_state *q = w->queue;
    if (w == q->signaller) {
        VQ(q->posting && w->owner == H->ct_cur);
        w->result = send(w->d, w->id, 0, 0, 0, 0, &w->got);
        VQ(!w->result && !w->got);
        k_longjmp(&q->boot, FINISH);
    }
    VQ(w == running && w->state == ENTERING);
    w->result = send(w->d, 2, w->in, w->nin, w->out, w->nout, &w->got);
    __asm__ volatile("cli\n cld" ::: "memory");   /* a driver may return with interrupts on */
    VQ(w == running && w->state == TAKEN && !w->result && w->got == w->nout);
    k_longjmp(&q->boot, FINISH);
}

static void release_waiter(struct waiter *w);

/* Every entry saves a fresh destination on the current boot stack.
 * On FINISH this is the signaller's dispatch with the waiter's PM frame. */
static __attribute__((noinline)) int transfer(struct regs *r, struct waiter *w)
{
    struct vq_state *q = w->queue;
    u32 id = w->id;
    owner(w);
    VQ(!running && same(r, &w->trap, PM));
    running = w;
    use_frame(&w->trap);
    int reason = k_setjmp(&q->boot);
    if (!reason) {
        if (w->state == CHOSEN) {
            VQ(inside(w, w->resume.esp, 4));
            VQ(w->resume.eip >= KBASE && w->resume.eip < (u32)_kernel_end);
            k_longjmp(&w->resume, 1);
        }
        vq_start(w, (u32)w + SIZE - EDGE);
    }
    VQ(running == w && same(r, &w->trap, PM));
    running = NULL;
    use_frame(r);
    owner(w);
    if (reason == YIELD) {
        VQ(w->state == PARKED && !q->selected);
        vq_park(&q->chain, r, w->owner, w);
        if (q->race)
            inject(w, 8);
        return 1;
    }

    /* A fault before the wait has consumed no token and was never
     * queued. After the wait it ends a selected call like a return. */
    int early = q->selected != w &&
                (reason == FAULT ? w->state == ENTERING : (q->race || q->tail) && w->state == TAKEN);
    VQ(q->held && (early ? !q->selected : q->selected == w && w->state == TAKEN));
    VQ(reason == FINISH || reason == FAULT);
    u32 cr2 = w->cr2, err = w->err, eip = w->eip;
    r->eax = reason == FAULT ? r->eax : w->result;
    r->ecx = reason == FAULT ? r->ecx : w->got;
    if (w->terminating)
        q->cancelled++;
    q->selected = NULL;
    release_waiter(w);
    q->held--;
    if (q->life && !q->held)
        q->inflight = NULL;
    if (q->retired && !q->held) {
        q->retired->ddb = NULL;
        q->retired = NULL;
    }
    if (!early)
        q->resumed++;
    if (q->external)
        r->eax = r->ecx = 0;        /* this thread never sees the result */
    if (reason != FAULT)
        return 1;

    /* The driver's frames are gone with the stack. The thread is current
     * on its own trap frame again, so its exception handlers can run.
     * A terminating thread has no application code to return to. */
    q->faults++;
    kprintf("\nVOF call=%u early=%u kernel=%u held=%u pending=%u\n", id, early,
            eip >= KBASE && eip < (u32)_kernel_end, q->held, q->pending);
    if (q->external)
        return 1;
    dpmi_kernel_fault(r, cr2, err, eip);
    VQ(!(r->eflags & EFL_VM));      /* no handler: the whole Win32 host ended */
    return 0;
}

/* Once the swap file backs part of the promises there is no unpromised
 * frame left to count, only the physical ones move. */
static int accounted(u32 free)
{
    return mm_free_frames() == free || (free == PAGES && mm_free_frames() < PAGES);
}

static void release_waiter(struct waiter *w)
{
    struct vq_state *q = w->queue;
    VQ(!running && !q->selected);
    guards(w);
    u32 avail = mm_free_frames(), phys = mm_phys_free_frames();
    /* On the boot stack again. Measure before wiping the continuation
     * and the stack together. Do not touch w after frame_free_contig. */
    u32 off = LOW;
    while (off < SIZE - EDGE && ((const u8 *)w)[off] == FILL)
        off++;
    VQ(off > LOW && off < SIZE - EDGE);
    u32 depth = SIZE - EDGE - off;
    if (depth > q->depth)
        q->depth = depth;
    memset(w, 0, SIZE);
    frame_free_contig(V2P((u32)w), PAGES);
    VQ(accounted(avail + PAGES) && mm_phys_free_frames() == phys + PAGES);
    q->released += PAGES;
}

/* SE exposes the requested exit code immediately but the thread
 * remains unsignalled while its synchronous VxD call is outstanding.
 * Keep the thread and its priority in the queue. The paired lab DLL
 * exits at the IOCTL boundary before returning to application code. */
void vq_terminate(struct waiter *w)
{
    struct vq_state *q = for_as(H->cur_as);
    VQ(q->control && !running && !q->selected && !q->posting && !timer_irq);
    VQ(w && w->queue == q && w->state == PARKED && w->owner != H->ct_cur);
    VQ(q->vm == vm_cur && q->as == H->cur_as && q->cr3 == context());
    guards(w);
    w->terminating = 1;
}

/* A blocked probe owns no external resources after its gate has fired.
 * Unlink it before the host reuses its thread slot. Never re-enter a
 * terminated caller or use its input or event on this path. */
void vq_cancel(u32 owner_id)
{
    struct vq_state *q = for_as(H->cur_as);
    VQ(q->control && !running && !q->selected && !q->posting && !timer_irq);
    VQ(q->vm == vm_cur && q->as == H->cur_as && q->cr3 == context());
    struct waiter *w = vq_unlink(&q->chain, owner_id);
    VQ(w && w->queue == q && w->owner == owner_id && w->state == PARKED);
    release_waiter(w);
    q->held--;
    q->abandoned++;
}

/* Only the boot stack may drain posts. Each completed wait leaves a
 * real DIOC return frame in r. Save it before entering the next one. */
static void drain(struct vq_state *q, struct regs *r, int irq)
{
    VQ(!running && !q->posting && !timer_irq && !q->selected);
    while (q->pending && q->held) {
        u32 level;
        struct waiter *w = vq_pick(&q->chain, q->held, &level);
        VQ(w && w->queue == q && w->state == PARKED);
        w->state = CHOSEN;
        q->selected = w;
        if (!q->scale && q->resumed < 3) {
            q->levels[q->resumed] = level;
            q->picks = q->picks * 10 + w->id;
        }
        vq_restore(r, w->owner, irq);
        /* After a fault this frame leads to an exception handler. Leave
         * the other tokens to the controller's next safe return. */
        if (!transfer(r, w))
            return;
        irq = q->owned;             /* its result includes a byte count */
    }
}

#include "tail.inc"
#include "life.inc"

/* IRQ 0 may have sent the client into the V86 BIOS. Wait until a
 * protected-mode return to the interrupted controller is available. */
void vq_safe_return(struct regs *r)
{
    tail_settle();
    struct vq_state *q = for_as(H->cur_as);
    if (!q->control)
        return;
    if (q->controlled && q->external && !q->dispatched && !running && !q->selected &&
        !q->posting && !timer_irq && vm_cur == q->vm && H->cur_as == q->as &&
        vq_can_irq(r, q->thread)) {
        extern int vq_exit_dispatch(struct regs *);
        VQ(context() == q->cr3 && vq_exit_dispatch(r));
        q->dispatched = 1;
        return;
    }
    if (q->life && q->signaller && !q->posting && vm_cur == q->vm &&
        H->ct_cur == q->thread && H->cur_as == q->as && !(r->eflags & EFL_VM) &&
        !H->depth && !H->ni16) {
        signal_dispatch(r);
        return;
    }
    if ((q->burst || q->race || (q->life && !q->external)) && q->pending && q->held && !timer_irq && !running &&
        !q->posting && vm_cur == q->vm && vq_can_irq(r, q->thread)) {
        VQ((q->irq_posts || q->life || q->race) && vm_frame == r && q->cr3 == context());
        drain(q, r, 1);
        if (q->closing)
            finish_close();
    }
}

static u32 stack_alloc(void)
{
    return mm_free_frames() >= PAGES ? frame_alloc_contig(PAGES) : 0;
}

/* SCALEVXD requests one physical shortage while other calls are parked.
 * Stay on the boot stack with interrupts off. The temporary list uses
 * only unpromised frames. Restore it before returning to the caller. */
static u32 shortage(u32 avail)
{
    struct vq_state *q = &fixture;
    VQ(q->held && avail >= PAGES && !q->rejected);
    u32 list = 0;
    for (u32 i = 0; i < avail; ++i) {
        u32 page = frame_alloc();
        VQ(page);
        *(u32 *)P2V(page) = list;
        list = page;
    }
    VQ(!mm_free_frames());
    u32 addr = stack_alloc();
    VQ(!addr);
    while (list) {
        u32 page = list;
        list = *(u32 *)P2V(page);
        frame_free(page);
    }
    return addr;
}

static void start_wait(struct vq_state *q, struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out)
{
    u32 avail = mm_free_frames(), phys = mm_phys_free_frames();
    u32 id = *(u32 *)in;
    /* With a swap file the allocator may go below the promises. */
    u32 addr = q->scale && id == 0xffff ? shortage(avail) :
               q->tail ? frame_alloc_contig(PAGES) : stack_alloc();
    if (!addr) {
        VQ(mm_free_frames() == avail && mm_phys_free_frames() == phys);
        q->rejected++;
        r->eax = E_NOT_ENOUGH_MEMORY;
        r->ecx = 0;
        return;
    }
    VQ((!avail || mm_free_frames() + PAGES == avail) && mm_phys_free_frames() + PAGES == phys);
    struct waiter *w = P2V(addr);
    memset(w, FILL, SIZE);
    *w = (struct waiter){ .queue = q, .d = d, .owner = H->ct_cur,
                          .id = id, .event = *(u32 *)(in + 4), .in = in,
                          .handle = d->hwin32, .state = ENTERING,
                          .nin = a[1], .out = out, .nout = a[3] };
    VQ(q->race || (user_ok(w->event, 3) && !((const volatile u8 *)w->event)[2]));
    memcpy(&w->trap, r, PM);
    q->allocated += PAGES;
    if (++q->held > q->peak)
        q->peak = q->held;
    transfer(r, w);
}

/* RACEVXD after code 1. Any request may leave posts behind, from its own
 * code, an event or a device. Serve the queue before returning. */
static int race_command(struct vq_state *q, struct dioc *d, struct regs *r, const u32 *a, u32 out)
{
    u32 got = 0, code = r->ecx;
    q->posting = 1;
    r->eax = send(d, code, 0, 0, out, a[3], &got);
    q->posting = 0;
    r->ecx = got;
    if (r->eax)
        return 1;
    VQ(got == (code == 4 ? a[3] : 0));
    if (code == 5) {
        VQ(!q->held && !q->pending && q->allocated == q->released && vq_empty(&q->chain));
        VQ(q->parked == q->resumed && q->posts == q->resumed + q->early);
        kprintf("\nVRK peak=%u parked=%u early=%u posts=%u held=%u pages=%u,%u nested=%u depth=%u\n",
                q->peak, q->parked, q->early, q->posts, q->held, q->allocated, q->released,
                q->in_event, q->depth);
        clear_fixture();
    } else if (!got)
        drain(q, r, 0);
    return 1;
}

static int vq_route(struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out)
{
    if (d->vq_kind == VQ_TAIL)
        return tail_route(d, r, a, in, out);
    int scale = d->vq_kind == VQ_SCALE;
    int burst = d->vq_kind == VQ_BURST;
    int race = d->vq_kind == VQ_RACE;
    int owned = d->vq_kind == VQ_OWNER;
    int controlled = owned || d->vq_kind == VQ_CONTROLLED;
    int life = controlled || d->vq_kind == VQ_LIFE;
    VQ(!running && !a[4] && vm_frame == r);
    VQ((u32)r == (u32)boot_stack_top - 16 - PM);
    u32 code = r->ecx;
    struct vq_state *q = &fixture;
    if (owned && code == 4)
        return 0;                   /* the control: a fault on the boot stack */
    if (controlled) {
        q = for_device(d);
        if (code == 1) {
            /* The probe implements one semaphore per DDB. A second
             * owner or a second controller in one AS is unsupported. */
            if (q || for_as(H->cur_as) != &fixture ||
                (fixture.control && fixture.as == H->cur_as)) {
                r->eax = 170;       /* ERROR_BUSY */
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
        } else if (!q) {
            r->eax = E_INVALID_HANDLE;
            r->ecx = 0;
            return 1;
        }
    }
    VQ(!q->selected);
    d->hwin32 = a[5];
    if (code == 1) {
        VQ(!q->control && !q->held && d->ldr && d->unload && vq_empty(&q->chain));
        memset(q, 0, sizeof *q);
        q->chain.head = q->chain.tail = MAX_CT;
        q->scale = scale;
        q->burst = burst;
        q->race = race;
        q->life = life;
        q->controlled = controlled;
        q->owned = owned;
        q->control = d;
        q->thread = H->ct_cur;
        q->as = H->cur_as;
        q->cr3 = context();
        q->vm = vm_cur;
    }
    VQ(q->life == (u32)life);
    VQ(q->control && q->scale == (u32)scale && q->burst == (u32)burst && q->race == (u32)race);
    u32 tokens = code == 3 ? 1 : owned && code == 5 ? 2 : 0;
    if (controlled && tokens) {
        /* Post in the parent's address space. Only the child can touch
         * the parked DIOC frames or dereference their user buffers. */
        extern void vq_wake_child(u32, u32);
        VQ(q->controlled && vm_cur == q->vm && q->as != H->cur_as && q->held >= q->pending + tokens);
        VQ(d->ddb == q->control->ddb && d->tag != q->control->tag && d->ldr == q->control->ldr);
        VQ(!in && !a[1] && !out && !a[3] && !q->posting);
        u32 got = 0, before = q->posts;
        q->posting = 1;
        r->eax = send(d, code, 0, 0, 0, 0, &got);
        q->posting = 0;
        VQ(!r->eax && !got && q->posts == before + tokens);
        r->ecx = got;
        vq_wake_child(q->thread, q->as);
        return 1;
    }
    VQ(vm_cur == q->vm && H->cur_as == q->as && context() == q->cr3);
    if (code == 2) {
        VQ(life ? same_open(d, q->control) : (!d->ldr && !d->unload));
        VQ(d->tag == q->control->tag && d->ddb == q->control->ddb);
        VQ(H->ct_cur != q->thread && a[1] == (owned ? 48u : 8u) && user_ok(in, a[1]));
        VQ(owned ? a[3] == 64 && user_ok(out, 64) : !out && !a[3]);
        start_wait(q, d, r, a, in, out);
        return 1;
    }

    VQ((life ? same_open(d, q->control) : d == q->control) &&
       H->ct_cur == q->thread && !in && !a[1]);
    VQ(code == 4 || (race && code == 1) || (!out && !a[3]));
    if (race && code != 1)
        return race_command(q, d, r, a, out);
    u32 got = 0;
    if (life && (code == 3 || code == 9)) {
        start_signal(d, r);
        return 1;
    }
    int direct = code == 3 || (burst && (code == 6 || code == 8));
    q->posting = direct;
    r->eax = send(d, code, 0, 0, out, a[3], &got);
    q->posting = 0;
    r->ecx = got;
    if (race) {
        /* Its first post can come before any wait has named the semaphore. */
        if (r->eax) {
            clear_fixture();
            return 1;
        }
        VQ(got == 4 && a[3] == 4 && user_ok(out, 4));
        q->sem = *(u32 *)out;
        update_returns();
        return 1;
    }
    if (controlled && code == 1) {
        if (r->eax) {
            VQ(heap_free(q));
            return 1;
        }
        q->next = children;
        children = q;
    }
    if (code == 1)
        update_returns();
    if (life) {
        if (code == 6 || code == 7) {
            if (r->eax == E_NOT_SUPPORTED) {
                VQ(!q->pending && !q->device_irq);
                return 1;
            }
            VQ(!r->eax && !q->line && q->device_irq == (code == 6 ? 4u : 3u));
            VQ(q->pending == 1);
            drain(q, r, 0);
        } else if (code == 8) {
            VQ(!r->eax && q->held == 1);
            q->delayed = 1;
        } else
            VQ(!r->eax && (code == 1 || code == 5));
        return 1;
    }
    VQ(!r->eax);
    if (direct) {
        VQ(!got && q->pending);
        drain(q, r, 0);
    } else if (code == 5) {
        VQ(!q->held && q->allocated == q->released && vq_empty(&q->chain));
        VQ(q->parked == q->resumed + q->abandoned && q->posts == q->resumed + q->pending);
        if (burst) {
            VQ(!q->pending && !q->abandoned);
            kprintf("\nVBK peak=%u parked=%u posts=%u irq=%u resumed=%u cancelled=%u "
                    "held=%u pages=%u,%u depth=%u\n", q->peak, q->parked, q->posts, q->irq_posts,
                    q->resumed, q->cancelled, q->held, q->allocated, q->released, q->depth);
            clear_fixture();
            return 1;
        }
        kprintf("\nVQK peak=%u parked=%u resumed=%u held=%u pages=%u,%u ",
                q->peak, q->parked, q->resumed, q->held, q->allocated, q->released);
        if (q->scale)
            kprintf("rejected=%u ", q->rejected);
        else
            kprintf("picks=%u prio=%u,%u,%u ", q->picks, q->levels[0], q->levels[1], q->levels[2]);
        kprintf("depth=%u\n", q->depth);
        clear_fixture();
    }
    return 1;
}
