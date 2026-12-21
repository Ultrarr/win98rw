/* SPDX-License-Identifier: GPL-2.0-or-later
 * Disposable IOS probe. The private stack ends when the calldown
 * returns, even if the request itself will complete asynchronously. */
#if VQ_TRACE_WAIT
extern char _kernel_end[];
extern void vq_ios_stack(u32 proc, u32 arg, u32 top, u32 flags);

static void vq_ios_down(u32 proc, u32 arg)
{
    if (proc >= KBASE && proc < (u32)_kernel_end) {
        ios_call1(proc, arg);
        return;
    }
    enum { pages = 8, bytes = pages * 4096, edge = 64 };
    static u32 calls;
    u32 flags;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    u32 seq = ++calls;
    u32 phys = mm_free_frames() < pages ? 0 : frame_alloc_contig(pages);
    if (!phys) {
        kprintf("VXI from=%p n=%u no stack\n", proc, seq);
        __asm__ volatile("pushl %0; popfl" :: "r"(flags) : "memory", "cc");
        ios_call1(proc, arg);
        return;
    }
    u8 *stack = P2V(phys);
    memset(stack, 0xa5, bytes);
    vq_ios_stack(proc, arg, (u32)stack + bytes - edge, flags);
    u32 n = 0;
    while (n < bytes - edge && stack[n] == 0xa5)
        n++;
    if (n < edge || n == bytes - edge)
        panic("VXI bad stack depth");
    for (u32 i = bytes - edge; i < bytes; i++)
        if (stack[i] != 0xa5)
            panic("VXI upper guard");
    u32 depth = bytes - edge - n;
    memset(stack, 0, bytes);
    u32 avail = mm_free_frames(), free_phys = mm_phys_free_frames();
    frame_free_contig(phys, pages);
    if (mm_free_frames() != avail + pages || mm_phys_free_frames() != free_phys + pages)
        panic("VXI stack release");
    if (seq <= 12 || !(seq & (seq - 1)))
        kprintf("VXI from=%p n=%u stack=%u if=%u depth=%u\n",
                proc, seq, pages, !!(flags & EFL_IF), depth);
    __asm__ volatile("pushl %0; popfl" :: "r"(flags) : "memory", "cc");
}
#else
#define vq_ios_down ios_call1
#endif
