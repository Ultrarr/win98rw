/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private WAITVXD experiment in dioc.c. One synchronous call, one peer
 * in the same address space, no outstanding user output, no teardown
 * while asleep. A violated assumption stops the disposable test guest.
 */
#include "dpmi.h"
#include <stddef.h>

#define V15(x) do { if (!(x)) panic("V15 invariant %u", (u32)__LINE__); } while (0)
enum { PAGES = 8, SIZE = PAGES * 4096, EDGE = 64, FILL = 0xa5,
       PM = offsetof(struct regs, v86_es) };
enum { IDLE, WAITING, RUNNING_PEER, SIGNALLING, SIGNALLED, RESUMING, CONSUMED };

extern u32 boot_stack_top[];
extern char _kernel_end[];
struct v14_peer_sp { u32 saved, back; };

struct v15_call {
    u32 old, returned, flags, restored;       /* handoff.asm */
    struct v14_peer_sp sp;
    struct regs *trap, *other;
    struct vm *vm;
    struct dioc *device;
    u32 base, second, owner, peer, as, cr3, event, in, sem;
    u32 phase, entries, signals, tokens, result, count;
};
_Static_assert(offsetof(struct v15_call, restored) == 12 && PM == 76, "stack ABI");

extern void v14_handoff(struct v15_call *, u32);
extern void v14_peer_enter(struct v14_peer_sp *, struct regs *);
extern NORETURN void v14_peer_resume(struct v14_peer_sp *);
extern void v15_cpu_save(struct regs *);
extern void v15_cpu_restore(struct regs *);
extern u32 v15_to_peer(struct regs *);
extern void v15_to_owner(struct regs *, u32, u32);

static struct v15_call *live;

int v15_active(void) { return live != NULL; }

static int equal_bytes(const void *p, const void *q, u32 n)
{
    const u8 *a = p, *b = q;
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

static u32 context(void)
{
    u32 flags, cr3;
    __asm__ volatile("pushfl; popl %0; mov %%cr3,%1" : "=r"(flags), "=r"(cr3) :: "memory");
    V15(!(flags & (EFL_IF | 0x400)) && !DOSHOST && H->active && !H->depth);
    V15(vm_cur == dpmi_vm && !vmm_nesting() && !kio_ctx.kind);
    return cr3;
}

static int inside(u32 base, u32 ptr, u32 size)
{
    return !(ptr & 3) && ptr >= base + EDGE && ptr <= base + SIZE - EDGE - size;
}

static void use_frame(struct regs *r)
{
    vm_frame = r;
    vmm_client_enter(r);
    V15(vmm_client(vm_cur) == (u32)&r->edi);
}

static void guards(u32 base)
{
    u8 *p = (u8 *)base;
    for (u32 i = 0; i < EDGE; i++)
        V15(p[i] == FILL && p[SIZE - 1 - i] == FILL);
    for (u32 i = 0; i < SIZE; i += 4096)
        V15((mm_pte_get(base + i) & 0xfffff007u) == (V2P(base + i) | 3u));
}

static u32 release_stack(u32 base)
{
    u8 *p = (u8 *)base;
    guards(base);
    u32 off = EDGE;
    while (off < SIZE - EDGE && p[off] == FILL)
        off++;
    V15(off > EDGE && off < SIZE - EDGE);
    memset(p, 0, SIZE);
    frame_free_contig(V2P(base), PAGES);
    return SIZE - EDGE - off;
}

/* Called with IF clear after the ordinary blocked event pump returns.
 * The timer that opens the gate is not the semaphore fallback. Wait
 * for the actual VWIN32 event byte, even if a polling slice expired. */
void v15_wait(struct sregs *f, s32 tokens)
{
    struct v15_call *j = live;
    if (!j)
        return;
    V15(j->phase == WAITING && !tokens && f->id == 0x10027 && f->ecx == 5);
    V15(inside(j->base, (u32)f, sizeof *f) && f->ebp == (u32)&j->trap->edi);
    V15(!j->sem || j->sem == f->eax);
    j->sem = f->eax;
    V15(user_ok(j->event, 3));
    const volatile u8 *gate = (const volatile u8 *)j->event;
    V15(gate[0] == 6 && !gate[1]);
    if (!gate[2])
        return;

    V15(context() == j->cr3 && vm_frame == j->trap && H->ct_cur == j->owner);
    V15(tss_get_esp0() == (u32)boot_stack_top - 16);
    struct sregs before = *f;
    memcpy(j->other, j->trap, PM);
    v15_cpu_save(j->trap);
    j->peer = v15_to_peer(j->other);
    V15(j->peer != j->owner && H->ct_cur == j->peer && H->cur_as == j->as);
    /* Keep the boot stack exclusively for the dormant outer chain.
     * All ring-3 entries while the peer runs use the second stack. */
    tss_set_esp0((u32)j->other + PM);
    use_frame(j->other);
    j->phase = RUNNING_PEER;
    v14_peer_enter(&j->sp, j->other);

    V15(live == j && j->phase == RESUMING && j->sp.saved == j->sp.back);
    V15(context() == j->cr3 && H->ct_cur == j->owner && H->cur_as == j->as);
    V15(vm_frame == j->trap && vm_cur == j->vm && tss_get_esp0() == (u32)boot_stack_top - 16);
    V15(vmm_client(j->vm) == (u32)&j->trap->edi && equal_bytes(&before, f, sizeof before));
}

/* Signal_Semaphore_No_Switch only posts the token. Do not leave the
 * driver, the VMM register service or the peer's DIOC half executed. */
void v15_signal(struct sregs *f, s32 tokens)
{
    struct v15_call *j = live;
    if (!j || f->eax != j->sem)
        return;
    V15(j->phase == SIGNALLING && H->ct_cur == j->peer && !j->signals);
    V15(f->id == 0x10131 && !tokens && inside(j->second, (u32)f, sizeof *f));
    V15(f->ebp == (u32)&j->other->edi);
    j->signals++;
}

void v15_take(struct sregs *f, s32 tokens)
{
    struct v15_call *j = live;
    if (!j)
        return;
    V15(j->phase == RESUMING && H->ct_cur == j->owner && f->eax == j->sem);
    V15(!tokens && j->signals == 1);
    j->tokens = (u32)tokens;
    j->phase = CONSUMED;
}

/* After the peer's full protected-mode dispatch and before pending
 * delivery. Save its completed vendor return, never replay the IOCTL. */
void v15_return(struct regs *r, int from_v86)
{
    struct v15_call *j = live;
    if (!j)
        return;
    V15(vm_frame == r && vm_cur == j->vm);
    V15(tss_get_esp0() == (u32)j->other + PM && H->ct_cur == j->peer && H->cur_as == j->as);
    j->entries++;
    if (j->phase == RUNNING_PEER) {
        /* A pending tick may enter the BIOS after e.g. the peer's #NM.
         * The V86 hardware frame includes four extra segment dwords.
         * DPMI may convert that frame back to PM in place before IRET. */
        V15((u32)r + (from_v86 ? sizeof *r : PM) == tss_get_esp0());
        V15(inside(j->second, (u32)r, sizeof *r));
        return;
    }
    V15(!from_v86 && r == j->other && context() == j->cr3 && (r->cs & 3) == 3 && !(r->eflags & EFL_VM));
    V15(j->phase == SIGNALLED && j->signals == 1 && !r->eax && !r->ecx);
    guards(j->base);
    guards(j->second);
    u32 saved = j->sp.saved;
    V15(!j->sp.back && inside(j->base, saved, 48));
    const u32 *words = (const u32 *)saved;
    V15(words[3] == saved + 32 && !(words[8] & (EFL_IF | 0x400)));
    V15(words[9] >= KBASE && words[9] < (u32)_kernel_end);
    V15(words[10] == (u32)&j->sp && words[11] == (u32)r);
    v15_to_owner(r, j->owner, j->peer);
    V15(equal_bytes(r, j->trap, PM));
    tss_set_esp0((u32)boot_stack_top - 16);
    use_frame(j->trap);
    v15_cpu_restore(j->trap);
    j->phase = RESUMING;
    v14_peer_resume(&j->sp);
}

void v14_worker(struct v15_call *j)
{
    u32 got = 0;
    V15(j == live && inside(j->base, (u32)&got, sizeof got));
    j->result = send(j->device, 2, j->in, 4, 0, 0, &got);
    j->count = got;
}

static __attribute__((noinline)) int v15_route(struct dioc *d, struct regs *r,
                                               const u32 *a, u32 in, u32 out, u32 *error)
{
    if (live) {
        struct v15_call *j = live;
        V15(j->phase == RUNNING_PEER && r == j->other && H->ct_cur == j->peer);
        V15(d != j->device && d->ddb == j->device->ddb && r->ecx == 3);
        V15(!in && !a[1] && !out && !a[3] && !a[4]);
        V15(!d->ldr && !d->unload && d->tag == j->device->tag && a[5] != j->device->hwin32);
        V15(user_ok(j->event, 3) && !((const volatile u8 *)j->event)[2]);
        d->hwin32 = a[5];
        j->phase = SIGNALLING;
        u32 got = 0;
        *error = send(d, 3, 0, 0, 0, 0, &got);
        V15(!*error && !got && j->signals == 1 && j->phase == SIGNALLING);
        r->ecx = got;
        j->phase = SIGNALLED;
        return 1;
    }
    if (r->ecx != 2 || !equal_bytes(d->ddb->name, "WAITVXD ", 8))
        return 0;
    V15(d->ldr && d->unload && d->ddb->control && !a[4]);
    V15(a[1] == 4 && user_ok(in, 4) && !out && !a[3]);
    V15(vm_frame == r && (u32)r == (u32)boot_stack_top - 16 - PM);
    struct v15_call j = { .device = d, .trap = r, .owner = H->ct_cur, .as = H->cur_as,
                          .vm = vm_cur, .cr3 = context(), .in = in, .event = *(const u32 *)in };
    V15(user_ok(j.event, 3) && !((const u8 *)j.event)[2]);
    u8 before[PM];
    memcpy(before, r, PM);
    u32 free0 = mm_free_frames(), phys0 = mm_phys_free_frames();
    u32 first = free0 >= 2 * PAGES ? frame_alloc_contig(PAGES) : 0;
    u32 second = first ? frame_alloc_contig(PAGES) : 0;
    if (!second) {
        if (first)
            frame_free_contig(first, PAGES);
        V15(mm_free_frames() == free0 && mm_phys_free_frames() == phys0);
        r->ecx = 0;
        *error = E_NOT_ENOUGH_MEMORY;
        return 1;
    }
    V15(first + SIZE <= second || second + SIZE <= first);
    V15(mm_free_frames() + 2 * PAGES == free0 && mm_phys_free_frames() + 2 * PAGES == phys0);
    j.base = (u32)P2V(first);
    j.second = (u32)P2V(second);
    j.other = (struct regs *)(j.second + SIZE - EDGE - 16 - PM);
    memset((void *)j.base, FILL, SIZE);
    memset((void *)j.second, FILL, SIZE);
    guards(j.base);
    guards(j.second);
    d->hwin32 = a[5];
    j.phase = WAITING;
    live = &j;
    v14_handoff(&j, j.base + SIZE - EDGE);
    V15(live == &j && j.phase == CONSUMED && !j.result && !j.count);
    V15(user_ok(j.in, 4) && *(const u32 *)j.in == j.event);
    V15(j.old == j.restored && j.returned == j.base + SIZE - EDGE - 16);
    V15(!(j.flags & (EFL_IF | 0x400)) && equal_bytes(before, r, PM));
    V15(H->ct_cur == j.owner && H->cur_as == j.as && context() == j.cr3);
    live = NULL;
    u32 peer_depth = release_stack(j.second);
    u32 depth = release_stack(j.base);
    u32 free1 = mm_free_frames(), phys1 = mm_phys_free_frames();
    V15(free0 == free1 && phys0 == phys1);
    kprintf("\nV15 owner=%u peer=%u back=%u trap=%p other=%p stack=%p saved=%p restored=%p "
            "entries=%u signals=%u tokens=%u depth=%u peer_depth=%u free=%u,%u phys=%u,%u\n",
            j.owner, j.peer, H->ct_cur, (u32)r, (u32)j.other, j.base, j.sp.saved, j.sp.back,
            j.entries, j.signals, j.tokens, depth, peer_depth, free0, free1, phys0, phys1);
    r->ecx = j.count;
    *error = j.result;
    return 1;
}
