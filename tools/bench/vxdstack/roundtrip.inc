/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private diagnostic only. Included in the generated copy of dioc.c after send.
 * Keep the trap, return address and descriptor live on the boot stack.
 */
#include "dpmi.h"
#include <stddef.h>

#if !defined(V14_REFUSE) || (V14_REFUSE != 0 && V14_REFUSE != 1)
#error "Choose the lab roundtrip or refusal build explicitly"
#endif
#define V14_CODE (V14_WAIT ? 11u : 1u)
#define V14_INPUT (V14_WAIT ? 0u : 6u)
#define V14_N 8u
#define V14_SIZE (4096u * V14_N)
#define V14_EDGE 64u
#define V14_FILL 0xA5u
#define V14_TEST(x) do { if (!(x)) panic("V14 invariant %u", (u32)__LINE__); } while (0)

#if V14_PRESSURE
#include "pressure.inc"
#endif

extern u32 boot_stack_top[];
struct v14_call {
    u32 old, returned, flags, restored;       /* handoff.asm */
    struct dioc *device;
    struct regs *trap;
    u32 in, out, nout, h, low, high;
    u32 params, count, regs, entered, exited, error, bytes;
};

_Static_assert(offsetof(struct v14_call, restored) == 12, "handoff ABI");
_Static_assert(sizeof(struct diocparams) == 48 && sizeof(struct cregs) == 28, "DIOC ABI");
_Static_assert(offsetof(struct regs, v86_es) == 76, "protected client frame");

extern void v14_handoff(struct v14_call *, u32);
static struct v14_call *v14_live;
static u32 v14_completed, v14_rejected;
static struct dioc *v14_device;

/* A client fault would otherwise jump over the release and leave a stale
 * descriptor. Fail this isolated boot instead of continuing with it. */
int v14_on_stack(void) { return v14_live != NULL; }

static int v14_equal(const void *p, const void *q, u32 size)
{
    const u8 *a = p, *b = q;
    while (size--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

/* No STI, CLD, address-space change or selector reload in this path. */
static u32 v14_context(void)
{
    u32 flags, cr3;
    u16 ss, ds, es, fs, gs;
    __asm__ volatile("pushfl; popl %0; mov %%cr3,%1" : "=r"(flags), "=r"(cr3) :: "memory");
    __asm__ volatile("mov %%ss,%0; mov %%ds,%1; mov %%es,%2; mov %%fs,%3; mov %%gs,%4"
                     : "=rm"(ss), "=rm"(ds), "=rm"(es), "=rm"(fs), "=rm"(gs));
    V14_TEST(!(flags & (EFL_IF | 0x400u)));
    V14_TEST(ss == SEL_KDATA && ds == ss && es == ss && fs == ss && gs == ss);
    V14_TEST(tss_get_esp0() == (u32)boot_stack_top - 16);
    V14_TEST(!DOSHOST && !vmm_nesting() && H->cts && H->ct_cur < H->ct_cap);
    return cr3;
}

static int v14_inside(const struct v14_call *j, u32 ptr, u32 len)
{
    return !(ptr & 3) && ptr >= j->low && ptr <= j->high - len;
}

static void v14_pages(u32 phys)
{
    for (u32 off = 0; off < V14_SIZE; off += 4096) {
        u32 page = phys + off;
        V14_TEST((mm_pte_get((u32)P2V(page)) & 0xfffff007u) == (page | 3u));
    }
}

#if V14_IRQ
static struct v14_call *v14_outer;
#include "irq.inc"
#endif

/* Called immediately around the real VMM control call in the lab's vmm.c. */
void v14_observe(struct ddb *dev, struct cregs *c, int result)
{
    struct v14_call *j = v14_live;
    if (!j)
        return;
    V14_TEST(j->device->ddb == dev && v14_inside(j, (u32)c, sizeof *c));
    V14_TEST(c->ebp == (u32)&j->trap->edi && c->ebx == (u32)dev);
    if (result < 0) {
        V14_TEST(!j->entered && c->eax == W32_DEVICEIOCONTROL);
        struct diocparams *p = (struct diocparams *)c->esi;
        V14_TEST(v14_inside(j, (u32)p, sizeof *p) && p->pgot == j->count);
        V14_TEST(p->vm == vmm_handle(vm_cur) && p->code == V14_CODE && p->hdevice == j->h);
        V14_TEST(p->in == j->in && p->nin == V14_INPUT && p->out == j->out && p->nout == j->nout);
        V14_TEST(!p->overlapped && p->tag == j->device->tag && p->internal2 == (u32)dev);
        j->params = c->esi;
        j->regs = (u32)c;
        j->entered = 1;
#if V14_IRQ
        if (j == v14_outer && !v14_completed)
            v14_irq_window(j);
#endif
    } else {
        V14_TEST(j->entered == 1 && !j->exited && result == 1);
        V14_TEST(j->regs == (u32)c && j->params == c->esi);
        V14_TEST(c->eax == (V14_WAIT || j->nout == 16 ? 0u : 122u));
        j->exited = 1;
    }
}

void v14_worker(struct v14_call *j)
{
    u32 got = 0;
    V14_TEST(v14_live == j && v14_inside(j, (u32)&got, sizeof got));
    j->count = (u32)&got;
    j->error = send(j->device, V14_CODE, j->in, V14_INPUT, j->out, j->nout, &got);
    j->bytes = got;
}

#if V14_NESTED
#include "nested.inc"
#endif

/* One serial pair in a fresh test VM. No retry after a driver dispatch. */
static __attribute__((noinline)) int v14_route(struct dioc *d, struct regs *r,
                                               const u32 *a, u32 in, u32 out, u32 *error)
{
    V14_TEST(!v14_live);
    if (v14_completed == 2 || r->ecx != V14_CODE || !v14_equal(d->ddb->name, "DIOCTEST", 8))
        return 0;
#if V14_WAIT
    V14_TEST(d->ddb->control && !a[4] && a[3] == 4 && user_ok(out, 4));
    /* Code 11 reopens the resident device by name. Its first request
     * supplies the Win32 handle to the driver for the first time. */
    V14_TEST(!d->ldr && !d->unload && d->hwin32 == (v14_completed ? a[5] : 0));
    V14_TEST(!in && !a[1] && !*(const u32 *)out);
#else
    V14_TEST(d->ldr && d->unload && d->ddb->control && d->hwin32 == a[5]);
    V14_TEST(a[1] == 6 && a[3] == (v14_completed ? 4u : 16u) && !a[4]);
    V14_TEST(user_ok(in, 6) && user_ok(out, a[3]) && v14_equal((void *)in, "abcdef", 6));
#endif
    V14_TEST(!v14_device || v14_device == d);
    v14_device = d;
    u32 top = (u32)boot_stack_top, cr3 = v14_context();
    V14_TEST(vm_frame == r && (u32)r == top - 92 && !(r->eflags & EFL_VM) && (r->cs & 3) == 3);
    struct vm *owner = vm_cur;
    u32 index = H->ct_cur, as = H->cur_as;
    struct ct *thread = H->cts + index;
    u32 thread_as = thread->as, thread_fs = thread->fs;
    u8 saved[offsetof(struct regs, v86_es)], before[16];
    memcpy(saved, r, sizeof saved);
    memcpy(before, (void *)out, a[3]);
    struct v14_call j = { .device = d, .trap = r, .in = in, .out = out, .nout = a[3], .h = a[5] };
    u32 free0 = mm_free_frames(), phys0 = mm_phys_free_frames();
    /* Refuse a run backed only by swap promises in this experiment. */
    u32 phys;
#if V14_PRESSURE
    if (!v14_rejected)
        phys = v14_pressure(free0, phys0);
    else
#endif
        phys = ((V14_REFUSE && !v14_rejected) || free0 < V14_N) ? 0 : frame_alloc_contig(V14_N);
    if (!phys) {
        V14_TEST(!v14_live && !j.entered && v14_equal(saved, r, sizeof saved));
        V14_TEST(free0 == mm_free_frames() && phys0 == mm_phys_free_frames());
        V14_TEST(v14_equal(before, (void *)out, j.nout));
        kprintf("V14 refusal forced=%u entered=0 error=8 count=0\n",
                (u32)(V14_REFUSE && !v14_rejected));
        v14_rejected++;
        r->ecx = 0;
        *error = E_NOT_ENOUGH_MEMORY;
        return 1;
    }
    V14_TEST(free0 == mm_free_frames() + V14_N && phys0 == mm_phys_free_frames() + V14_N);
    u8 *base = P2V(phys);
    j.low = (u32)base + V14_EDGE;
    j.high = (u32)base + V14_SIZE - V14_EDGE;
    V14_TEST(!(phys & 4095) && ((u32)base >= top || (u32)base + V14_SIZE <= top - 32768));
    v14_pages(phys);
    memset(base, V14_FILL, V14_SIZE);
    d->hwin32 = j.h;
    v14_live = &j;
#if V14_IRQ
    v14_outer = &j;
#endif
    v14_handoff(&j, j.high);
    V14_TEST(v14_live == &j);
#if V14_IRQ
    v14_outer = NULL;
#endif
    v14_live = NULL;
    V14_TEST(j.old >= top - 32768 && j.old < (u32)r && j.old == j.restored);
    V14_TEST(j.returned == j.high - 16 && !(j.flags & (EFL_IF | 0x400u)));
    V14_TEST(v14_context() == cr3 && vm_cur == owner && vm_frame == r);
    V14_TEST(H->cur_as == as && H->ct_cur == index && H->cts + index == thread);
    V14_TEST(thread->as == thread_as && thread->fs == thread_fs && v14_equal(saved, r, sizeof saved));
    V14_TEST(j.entered == 1 && j.exited == 1);
#if V14_WAIT
    V14_TEST(!j.error && j.bytes == 4 && *(const u32 *)out == v14_completed + 1);
#else
    V14_TEST(j.error == (j.nout == 16 ? 0u : 122u) && j.bytes == (j.nout == 16 ? 6u : 0u));
    V14_TEST(j.bytes ? v14_equal((void *)out, "fedcba", 6) : v14_equal(before, (void *)out, j.nout));
#endif
    V14_TEST(v14_equal((const u8 *)out + j.bytes, before + j.bytes, j.nout - j.bytes));
    v14_pages(phys);
    for (u32 i = 0; i < V14_EDGE; i++)
        V14_TEST(base[i] == V14_FILL && base[V14_SIZE - 1 - i] == V14_FILL);
    u32 first = V14_EDGE;
    while (first < V14_SIZE - V14_EDGE && base[first] == V14_FILL)
        first++;
    u32 depth = V14_SIZE - V14_EDGE - first;
    V14_TEST(depth > 0 && depth < V14_SIZE - 2 * V14_EDGE);
    memset(base, 0, V14_SIZE);
    frame_free_contig(phys, V14_N);
    V14_TEST(free0 == mm_free_frames() && phys0 == mm_phys_free_frames());
    v14_completed++;
    kprintf("V14 call=%u base=%p old=%p back=%p client=%p params=%p countptr=%p regs=%p depth=%u\n",
            v14_completed, (u32)base, j.old, j.restored, (u32)&r->edi, j.params, j.count, j.regs, depth);
    kprintf("V14 return=%u error=%u count=%u phys=%u free=%u\n",
            v14_completed, j.error, j.bytes, phys0, free0);
    r->ecx = j.bytes;
    *error = j.error;
    return 1;
}
