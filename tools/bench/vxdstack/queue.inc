/* SPDX-License-Identifier: GPL-2.0-or-later
 * G10c, disposable QUEUEVXD guest only. One process, one semaphore,
 * one outstanding post. No teardown or cancellation while parked. */
#include "dpmi.h"
#include <stddef.h>

#define VQ(x) do { if (!(x)) panic("VQ invariant %u", (u32)__LINE__); } while (0)
enum { LIMIT = 3, PAGES = 8, SIZE = PAGES * 4096, EDGE = 64, FILL = 0xa5,
       PM = offsetof(struct regs, v86_es) };
enum { FREE, ENTERING, PARKED, CHOSEN, TAKEN };
enum { YIELD = 1, FINISH };
extern u32 boot_stack_top[];
extern char _kernel_end[];
extern NORETURN void vq_start(void *, u32);
extern void vq_park(struct regs *, u32);
extern void vq_restore(struct regs *, u32);
extern u32 vq_priority(u32);

struct waiter {
    struct regs trap;
    struct jbuf resume;
    struct dioc *d;
    u32 owner, base, id, event, in, handle, result, got, state, ticket;
};
static struct {
    struct waiter slots[LIMIT], *active, *selected;
    struct jbuf boot;
    struct vm *vm;
    struct dioc *control;
    u32 thread, as, cr3, sem, posting;
    u32 held, peak, parked, resumed, allocated, released, picks, levels[LIMIT];
} q;

int vq_active(void) { return q.active != NULL; }

static int same(const void *p, const void *r, u32 n)
{
    const u8 *a = p, *b = r;
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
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
    return !(addr & 3) && addr >= w->base + EDGE && addr <= w->base + SIZE - EDGE - size;
}

static void guards(struct waiter *w)
{
    const u8 *p = (const u8 *)w->base;
    for (u32 i = 0; i < EDGE; i++)
        VQ(p[i] == FILL && p[SIZE - 1 - i] == FILL);
    for (u32 i = 0; i < SIZE; i += 4096)
        VQ((mm_pte_get(w->base + i) & 0xfffff007u) == (V2P(w->base + i) | 3u));
}

static void owner(struct waiter *w)
{
    VQ(vm_cur == q.vm && context() == q.cr3 && H->cur_as == q.as && H->ct_cur == w->owner);
    VQ(w->d->ddb == q.control->ddb && w->d->hwin32 == w->handle);
    VQ(user_ok(w->in, 8) && *(u32 *)w->in == w->id && *(u32 *)(w->in + 4) == w->event);
    guards(w);
}

/* No pointer to an outer interrupt handler or thread table entry is
 * retained here. Only this private chain survives the return to user mode. */
void vq_wait(struct sregs *f, s32 tokens)
{
    struct waiter *w = q.active;
    if (!w)
        return;
    VQ(w->state == ENTERING && !tokens && f->id == 0x10027 && f->ecx == 5);
    VQ(inside(w, (u32)f, sizeof *f) && f->ebp == (u32)&w->trap.edi);
    VQ(user_ok(w->event, 3));
    const volatile u8 *gate = (const volatile u8 *)w->event;
    VQ(gate[0] == 6 && !gate[1]);
    if (!gate[2])
        return;

    owner(w);
    VQ(vm_frame == &w->trap && (!q.sem || q.sem == f->eax));
    q.sem = f->eax;
    w->ticket = ++q.parked;
    w->state = PARKED;
    struct sregs saved = *f;
    if (!k_setjmp(&w->resume))
        k_longjmp(&q.boot, YIELD);

    owner(w);
    VQ(q.active == w && q.selected == w && w->state == CHOSEN);
    VQ(vm_frame == &w->trap && vmm_client(q.vm) == (u32)&w->trap.edi);
    VQ(same(&saved, f, sizeof saved));
}

/* Reserve the token. Signal_Semaphore_No_Switch must return to the
 * driver before switching. A bounded scan observes priority changes
 * even when all three calls are already asleep. */
void vq_post(struct sregs *f, s32 tokens)
{
    if (!q.sem || f->eax != q.sem)
        return;
    VQ(q.posting && !q.active && !q.selected && tokens == 1 && f->id == 0x10131);
    VQ(H->ct_cur == q.thread && q.resumed < LIMIT);
    struct waiter *best = NULL;
    u32 level = 0;
    for (u32 i = 0; i < LIMIT; ++i) {
        struct waiter *w = &q.slots[i];
        if (w->state != PARKED)
            continue;
        u32 prio = vq_priority(w->owner);
        if (!best || prio > level || (prio == level && w->ticket < best->ticket)) {
            best = w;
            level = prio;
        }
    }
    VQ(best);
    best->state = CHOSEN;
    q.selected = best;
    q.levels[q.resumed] = level;
    q.picks = q.picks * 10 + best->id;
}

void vq_taken(struct sregs *f, s32 tokens)
{
    struct waiter *w = q.active;
    if (!w)
        return;
    VQ(w == q.selected && w->state == CHOSEN && !tokens && f->eax == q.sem);
    VQ(H->ct_cur == w->owner && inside(w, (u32)f, sizeof *f));
    w->state = TAKEN;
}

NORETURN void vq_worker(void *ptr)
{
    struct waiter *w = ptr;
    VQ(w == q.active && w->state == ENTERING);
    w->result = send(w->d, 2, w->in, 8, 0, 0, &w->got);
    VQ(w == q.active && w->state == TAKEN && !w->result && !w->got);
    k_longjmp(&q.boot, FINISH);
}

/* Every entry saves a fresh destination on the current boot stack.
 * On FINISH this is the signaller's dispatch with the waiter's PM frame. */
static __attribute__((noinline)) void transfer(struct regs *r, struct waiter *w)
{
    owner(w);
    VQ(!q.active && same(r, &w->trap, PM));
    q.active = w;
    use_frame(&w->trap);
    int reason = k_setjmp(&q.boot);
    if (!reason) {
        if (w->state == CHOSEN) {
            VQ(inside(w, w->resume.esp, 4));
            VQ(w->resume.eip >= KBASE && w->resume.eip < (u32)_kernel_end);
            k_longjmp(&w->resume, 1);
        }
        vq_start(w, w->base + SIZE - EDGE);
    }
    VQ(q.active == w && same(r, &w->trap, PM));
    q.active = NULL;
    use_frame(r);
    owner(w);
    if (reason == YIELD) {
        VQ(w->state == PARKED && !q.selected);
        vq_park(r, w->owner);
        return;
    }

    VQ(reason == FINISH && q.selected == w && w->state == TAKEN && q.held);
    r->eax = w->result;
    r->ecx = w->got;
    u32 avail = mm_free_frames(), phys = mm_phys_free_frames();
    memset((void *)w->base, 0, SIZE);
    frame_free_contig(V2P(w->base), PAGES);
    VQ(mm_free_frames() == avail + PAGES && mm_phys_free_frames() == phys + PAGES);
    memset(w, 0, sizeof *w);
    q.selected = NULL;
    q.released += PAGES;
    q.held--;
    q.resumed++;
}

static void start_wait(struct dioc *d, struct regs *r, u32 in)
{
    struct waiter *w = NULL;
    for (u32 i = 0; i < LIMIT; ++i) {
        struct waiter *s = &q.slots[i];
        if (s->state == FREE)
            w = s;
        else
            VQ(s->d != d && s->owner != H->ct_cur);
    }
    u32 avail = mm_free_frames(), phys = mm_phys_free_frames();
    u32 addr = w && avail >= PAGES ? frame_alloc_contig(PAGES) : 0;
    if (!addr) {
        VQ(mm_free_frames() == avail && mm_phys_free_frames() == phys);
        r->eax = E_NOT_ENOUGH_MEMORY;
        r->ecx = 0;
        return;
    }
    VQ(mm_free_frames() + PAGES == avail && mm_phys_free_frames() + PAGES == phys);
    *w = (struct waiter){ .d = d, .owner = H->ct_cur, .base = (u32)P2V(addr),
                          .id = *(u32 *)in, .event = *(u32 *)(in + 4), .in = in,
                          .handle = d->hwin32, .state = ENTERING };
    VQ(user_ok(w->event, 3) && !((const volatile u8 *)w->event)[2]);
    memcpy(&w->trap, r, PM);
    memset((void *)w->base, FILL, SIZE);
    q.allocated += PAGES;
    if (++q.held > q.peak)
        q.peak = q.held;
    transfer(r, w);
}

static int vq_route(struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out)
{
    if (!same(d->ddb->name, "QUEUEVXD", 8))
        return 0;
    VQ(!q.active && !q.selected && !a[4] && vm_frame == r);
    VQ((u32)r == (u32)boot_stack_top - 16 - PM);
    u32 code = r->ecx;
    d->hwin32 = a[5];
    if (code == 1) {
        VQ(!q.control && !q.held && d->ldr && d->unload);
        memset(&q, 0, sizeof q);
        q.control = d;
        q.thread = H->ct_cur;
        q.as = H->cur_as;
        q.cr3 = context();
        q.vm = vm_cur;
    }
    VQ(q.control && vm_cur == q.vm && H->cur_as == q.as && context() == q.cr3);
    if (code == 2) {
        VQ(!d->ldr && !d->unload && d->tag == q.control->tag && d->ddb == q.control->ddb);
        VQ(H->ct_cur != q.thread && a[1] == 8 && user_ok(in, 8) && !out && !a[3]);
        start_wait(d, r, in);
        return 1;
    }

    VQ(d == q.control && H->ct_cur == q.thread && !in && !a[1]);
    VQ(code == 4 || (!out && !a[3]));
    u32 got = 0;
    q.posting = code == 3;
    r->eax = send(d, code, 0, 0, out, a[3], &got);
    q.posting = 0;
    r->ecx = got;
    VQ(!r->eax);
    if (code == 3) {
        struct waiter *w = q.selected;
        VQ(w && !got);
        vq_restore(r, w->owner);
        transfer(r, w);
    } else if (code == 5) {
        VQ(!q.held && q.allocated == q.released);
        kprintf("\nVQK peak=%u parked=%u resumed=%u held=%u pages=%u,%u picks=%u prio=%u,%u,%u\n",
                q.peak, q.parked, q.resumed, q.held, q.allocated, q.released, q.picks,
                q.levels[0], q.levels[1], q.levels[2]);
        q.control = NULL;
        q.sem = 0;
    }
    return 1;
}
