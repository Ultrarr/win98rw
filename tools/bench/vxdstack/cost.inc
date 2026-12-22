/* SPDX-License-Identifier: GPL-2.0-or-later
 * Diagnostic copy of dioc.c only. One warm call per slot, then rounds
 * of 128 calls per slot. The next ordinary counters query ends the run.
 * This isolates allocation, handoff and clearing. No stack painting,
 * scanning or logging in a timed block. Use only in a disposable VM.
 */
struct v14_call {
    u32 old, returned, flags, restored;         /* handoff.asm */
    struct dioc *device;
    u32 in, out, error, bytes, local;
};
extern void v14_handoff(struct v14_call *, u32);

__attribute__((noinline)) void v14_worker(struct v14_call *j)
{
    u32 got = 0;
    j->local = (u32)&got;
    j->error = send(j->device, 1, j->in, 6, j->out, 16, &got);
    j->bytes = got;
}

/* A: no stack. V14_POLICY=0 prices one 32 KiB allocation and the switch.
 * V14_POLICY=1 compares a stack per call with one that is kept, both
 * with and without clearing all of it after the call. */
static const struct v14_slot { u8 pages, keep, clear, hand; } v14_slots[] = {
    { 0, 0, 0, 0 },
#if V14_POLICY
    { 1, 0, 0, 1 }, { 1, 0, 1, 1 }, { 1, 1, 0, 1 }, { 1, 1, 1, 1 },
    { 8, 0, 0, 1 }, { 8, 0, 1, 1 },
#else
    { 8, 0, 0, 0 }, { 8, 0, 0, 1 },
#endif
};

static int v14_cost(struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out, u32 *error)
{
    enum { slots = sizeof v14_slots / sizeof v14_slots[0], rounds = V14_POLICY ? 7 : 9,
           calls = slots + rounds * slots * 128 };
    static u32 done, by_slot[slots], kept, idle, scan[9];
    if (done > calls || (r->ecx != 1 && r->ecx != 2))
        return 0;
    for (unsigned i = 0; i < 8; i++)
        if (d->ddb->name[i] != "DIOCTEST"[i])
            return 0;
    if (r->ecx == 2) {
        if (done == calls) {
            kprintf("V14 cost");
            for (unsigned i = 0; i < slots; i++)
                kprintf(" %c=%u", 'A' + i, by_slot[i]);
            kprintf(" balanced=%u\n", done);
            if (kept) {
                u32 before = mm_free_frames();
                frame_free_contig(kept, 1);
                if (mm_free_frames() != before + 1)
                    panic("V14 kept stack");
                kept = 0;
                kprintf("V14 policy idle=%u scan=%u,%u top=%u free=%u\n",
                        idle, scan[1], scan[8], mm_top_frame(), before + 1);
            }
            done++;
        }
        return 0;
    }
    if (done == calls || a[1] != 6 || a[3] != 16 || a[4] || !user_ok(in, 6) || !user_ok(out, 16))
        panic("V14 cost request");

    u32 block = (done - slots) / 128;
    u32 mode = done < slots ? done : (block + block / slots) % slots;
    struct v14_slot s = v14_slots[mode];
    if (s.keep && !kept) {
        kept = frame_alloc_contig(s.pages);
        idle = s.pages;
        if (!kept)
            panic("V14 kept allocation");
    }
    u32 free0 = mm_free_frames(), phys0 = mm_phys_free_frames();
    struct v14_call job = { .device = d, .in = in, .out = out };
    u32 page = s.keep ? kept : s.pages && free0 >= s.pages ? frame_alloc_contig(s.pages) : 0;
    if (s.pages && !page)
        panic("V14 cost allocation");
    u32 base = (u32)P2V(page), size = s.pages * 4096u;
    if (s.hand)
        v14_handoff(&job, base + size - 64);
    else
        v14_worker(&job);
    if (s.clear)
        memset((void *)base, 0, size);
    if (page && !s.keep) {
        frame_free_contig(page, s.pages);
        /* frames the allocator looked at from the top of memory */
        scan[s.pages] = mm_top_frame() - page / 4096;
    }
    if ((job.local - base < size) != s.hand ||
        free0 != mm_free_frames() || phys0 != mm_phys_free_frames())
        panic("V14 cost stack or frame count");
    by_slot[mode]++;
    done++;
    r->ecx = job.bytes;
    *error = job.error;
    return 1;
}
