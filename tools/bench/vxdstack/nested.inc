/* SPDX-License-Identifier: GPL-2.0-or-later
 * Only DIOCTEST's stateless reverse operation is re-entered. Its VMM call
 * holds the outer driver, VMM control and send frames live across a second
 * dispatch on the same device and client. No user entry or scheduling here.
 */
static struct v14_call *v14_child;
static u32 v14_visits, v14_parent_cr3;

static __attribute__((noinline)) void v14_nested_run(struct v14_call *outer, struct sregs *f)
{
    /* Capture the service frame up to the handoff, including the caller's
     * PUSHAD, return addresses, DIOCParams, cregs and byte count. The copy
     * and both child buffers stay below f on the outer stack. */
    u8 active[1024], saved[offsetof(struct regs, v86_es)], before[16];
    u32 used = outer->high - (u32)f;
    V14_TEST(used <= sizeof active);
    memcpy(active, f, used);
    memcpy(saved, outer->trap, sizeof saved);
    memcpy(before, (void *)outer->out, sizeof before);
    struct v14_call parent = *outer;
    struct vm *owner = vm_cur;
    u32 index = H->ct_cur, as = H->cur_as;
    struct ct *thread = H->cts + index;
    u32 thread_as = thread->as, thread_fs = thread->fs;

    u8 in[6] = {'1', '2', '3', '4', '5', '6'}, out[16];
    memset(out, 0x5A, sizeof out);
    struct v14_call j = { .device = outer->device, .trap = outer->trap, .h = outer->h,
                          .in = (u32)in, .out = (u32)out, .nout = sizeof out };
    V14_TEST(v14_inside(outer, (u32)&j, sizeof j));
    u32 free0 = mm_free_frames(), phys0 = mm_phys_free_frames();
    V14_TEST(free0 >= V14_N && phys0 >= V14_N);
    u32 phys = frame_alloc_contig(V14_N);
    V14_TEST(phys && !(phys & 4095));
    V14_TEST(free0 == mm_free_frames() + V14_N && phys0 == mm_phys_free_frames() + V14_N);
    u8 *base = P2V(phys);
    u32 lo = (u32)base, hi = lo + V14_SIZE, top = (u32)boot_stack_top;
    u32 original = outer->low - V14_EDGE;
    V14_TEST(hi > lo && (hi <= original || lo >= original + V14_SIZE));
    V14_TEST(hi <= top - 32768 || lo >= top);
    j.low = lo + V14_EDGE;
    j.high = hi - V14_EDGE;
    v14_pages(phys);
    memset(base, V14_FILL, V14_SIZE);
    v14_live = v14_child = &j;
    v14_handoff(&j, j.high);
    V14_TEST(v14_live == &j && v14_child == &j && v14_visits == 2);
    v14_live = outer;
    v14_child = NULL;

    V14_TEST(v14_inside(outer, j.old, 48) && j.old + 48 <= (u32)f && j.old == j.restored);
    V14_TEST(j.returned == hi - V14_EDGE - 16 && !(j.flags & (EFL_IF | 0x400u)));
    V14_TEST(j.entered == 1 && j.exited == 1 && !j.error && j.bytes == 6);
    V14_TEST(v14_equal(in, "123456", 6) && v14_equal(out, "654321", 6));
    for (u32 i = 6; i < sizeof out; i++)
        V14_TEST(out[i] == 0x5A);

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
    v14_pages(V2P(original));
    V14_TEST(v14_context() == v14_parent_cr3 && vm_cur == owner && vm_frame == parent.trap);
    V14_TEST(H->cur_as == as && H->ct_cur == index && H->cts + index == thread);
    V14_TEST(thread->as == thread_as && thread->fs == thread_fs);
    V14_TEST(v14_equal(&parent, outer, sizeof parent) && v14_equal(saved, parent.trap, sizeof saved));
    V14_TEST(v14_equal(active, f, used) && v14_equal(before, (void *)parent.out, sizeof before));
    V14_TEST(v14_equal((void *)parent.in, "abcdef", 6) && parent.device->hwin32 == parent.h);
    kprintf("V14N outer=%p inner=%p old=%p back=%p client=%p params=%p countptr=%p regs=%p depth=%u\n",
            original, lo, j.old, j.restored, f->ebp, j.params, j.count, j.regs, depth);
    kprintf("V14N calls=1 visits=%u error=%u count=%u phys=%u free=%u\n",
            v14_visits, j.error, j.bytes, phys0, free0);
}

/* The EDX marker points at the driver's own PUSHAD + PUSHFD immediately
 * above the register service frame. Check both before starting a child. */
void v14_nested_service(struct sregs *f)
{
    struct v14_call *j = v14_live;
    if (!j)
        return;
    V14_TEST(!v14_completed && j->entered == 1 && !j->exited && j->nout == 16);
    V14_TEST(v14_inside(j, (u32)f, sizeof *f + 36) && f->edx == (u32)f + sizeof *f);
    V14_TEST(f->id == 0x10001 && f->esp == (u32)&f->eflags && !(f->eflags & (EFL_IF | 0x400u)));
    V14_TEST(f->esi == j->params && f->ebx == (u32)j->device->ddb);
    V14_TEST(vm_frame == j->trap && f->ebp == (u32)&j->trap->edi);
    const u32 *driver = (const u32 *)f->edx;
    V14_TEST(driver[1] == f->esi && driver[2] == f->ebp && driver[3] == (u32)&driver[8]);
    V14_TEST(driver[4] == f->ebx && driver[7] == 1);
    V14_TEST(f->edx + 36 <= j->params && f->edx + 36 <= j->count && f->edx + 36 <= j->regs);
    if (v14_child) {
        V14_TEST(j == v14_child && v14_visits == 1 && v14_context() == v14_parent_cr3);
        V14_TEST(v14_equal((void *)j->in, "123456", 6));
        v14_visits++;
        return;
    }
    V14_TEST(!v14_visits && v14_equal((void *)j->in, "abcdef", 6));
    v14_parent_cr3 = v14_context();
    v14_visits++;
    v14_nested_run(j, f);
}
