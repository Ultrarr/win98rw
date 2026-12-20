/* SPDX-License-Identifier: GPL-2.0-or-later
 * First V14NEG request only, with interrupts still disabled by the trap.
 * Force fragmentation without borrowing promised pages or touching RAM
 * through the physical addresses returned by the allocator.
 */
#if !V14_PRESSURE || V14_REFUSE
#error "Select pressure separately from the simulated refusal"
#endif

static u32 v14_pressure(u32 free0, u32 phys0)
{
    /* Each possible aligned frame needs one bit. At 20 MiB and a stride
     * of eight frames this costs 80 bytes on the original boot stack. */
    enum { max_frames = 20 * 1024 * 1024 / 4096, spare = 64 };
    u32 taken[(max_frames + 32 * V14_N - 1) / (32 * V14_N)] = { 0 };
    u32 top = mm_top_frame(), largest0 = mm_largest_free_run();
    V14_TEST(top && top <= max_frames && largest0 >= V14_N);
    u32 groups = (top + V14_N - 1) / V14_N;
    /* Even if every group contributes a page, stay above SWAP_LOW (48). */
    V14_TEST(free0 >= groups + spare && phys0 >= free0);

    /* Every run of eight frames contains a multiple of eight. The
     * allocator skips occupied frames and holes. Its limit is an
     * exclusive byte address, initially the end of physical memory. */
    u32 held = 0, limit = top * 4096u, page;
    while ((page = frame_alloc_aligned(1, V14_N, 0, limit)) != 0) {
        V14_TEST(page < limit && page % V14_SIZE == 0);
        u32 i = page / V14_SIZE;
        taken[i / 32] |= 1u << (i % 32);
        held++;
        limit = page;
    }

    u32 largest = mm_largest_free_run();
    u32 left = mm_free_frames(), physical = mm_phys_free_frames();
    u32 result = frame_alloc_contig(V14_N);
    if (result)
        frame_free_contig(result, V14_N);
    for (u32 i = 0; i < groups; i++)
        if (taken[i / 32] & (1u << (i % 32)))
            frame_free(i * V14_SIZE);

    V14_TEST(held && left >= spare && left + held == free0 && physical + held == phys0);
    V14_TEST(largest < V14_N && !result);
    V14_TEST(mm_free_frames() == free0 && mm_phys_free_frames() == phys0);
    V14_TEST(mm_largest_free_run() == largest0);
    kprintf("V14 pressure held=%u largest=%u free=%u phys=%u restored=%u,%u\n",
            held, largest, free0, phys0, mm_free_frames(), mm_phys_free_frames());
    return result;
}
