/* SPDX-License-Identifier: GPL-2.0-or-later
 * Synchronous re-entry only. The outer caller owns the register frame.
 * A nested wait runs to completion and never replaces its parent's
 * longjmp target. One 486 CPU, interrupts masked at both boundaries. */
extern void vq_wait_stack(struct sregs *, u32);
extern int vq_inner(struct sregs *, u32);
extern int vq_active(void);
static void s_wait_sem(struct sregs *f)
{
    int inner = vq_inner(f, 0);
    if (!inner && (!VQ_TRACE_WAIT || vq_active())) {
        vq_wait_body(f);
        return;
    }
    /* regsvc_common restores the caller's saved flags, including IF. */
    __asm__ volatile("cli" ::: "memory");
    struct sem *s = sem_of(f->eax);
    if (inner && (!s || s->tokens != 0))
        panic("VQ missing nested wait");
    u32 pages = inner ? 1 : 8;
    u32 bytes = pages * 4096;
    u32 phys = mm_free_frames() < pages ? 0 : frame_alloc_contig(pages);
    if (!inner) {
        char name[96] = {0};
        c_get_vxd_name(f->ret, (u32)name);
        kprintf("VXW from=%p flags=%x tokens=%d module=%s\n",
                f->ret, f->ecx, s ? s->tokens : -1, name);
    }
    if (!phys) {
        if (inner)
            panic("VQ nested stack exhausted");
        kprintf("VXW no stack\n");
        vq_wait_body(f);
        return;
    }
    u8 *stack = P2V(phys);
    struct regs *frame = vm_frame;
    u32 client = vmm_client(vm_cur);
    struct sregs outer = *f;
    memset(stack, 0xa5, bytes);
    vq_wait_stack(f, (u32)stack + bytes - 64);
    __asm__ volatile("cli" ::: "memory");
    if (inner && (sem_of(f->eax) != s || s->tokens != 0))
        panic("VQ nested token");
    if (vm_frame != frame || client != vmm_client(vm_cur))
        panic("VQ nested frame");
    for (u32 i = 0; i < sizeof outer; i++)
        if (((u8 *)&outer)[i] != ((u8 *)f)[i])
            panic("VQ nested registers");
    u32 n = 0;
    while (n < bytes - 64 && stack[n] == 0xa5)
        n++;
    for (u32 i = 0; i < 64; i++)
        if (stack[bytes - 64 + i] != 0xa5)
            panic("VQ nested upper guard");
    if (n < 64 || n == bytes - 64)
        panic("VQ nested depth");
    u32 depth = bytes - 64 - n;
    memset(stack, 0, bytes);
    u32 avail = mm_free_frames(), physical = mm_phys_free_frames();
    frame_free_contig(phys, pages);
    if (mm_free_frames() != avail + pages || mm_phys_free_frames() != physical + pages)
        panic("VQ nested release");
    if (inner)
        vq_inner(f, depth);
    else
        kprintf("VXW return from=%p stack=%u depth=%u\n", f->ret, pages, depth);
}
