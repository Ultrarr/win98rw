/* SPDX-License-Identifier: GPL-2.0-or-later
 * Diagnostic copy of dioc.c only. Three warm calls, then nine rounds
 * of 128 calls per mode. The next ordinary counters query ends the run.
 * This isolates allocation and handoff. No stack painting, scanning,
 * logging or 32 KiB scrub in a timed block. Use only in a disposable VM.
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

static int v14_cost(struct dioc *d, struct regs *r, const u32 *a, u32 in, u32 out, u32 *error)
{
    enum { frames = 8, calls = 3 + 9 * 3 * 128 };
    static u32 done, by_mode[3];
    if (done > calls || (r->ecx != 1 && r->ecx != 2))
        return 0;
    for (unsigned i = 0; i < 8; i++)
        if (d->ddb->name[i] != "DIOCTEST"[i])
            return 0;
    if (r->ecx == 2) {
        if (done == calls) {
            kprintf("V14 cost A=%u B=%u C=%u balanced=%u\n",
                    by_mode[0], by_mode[1], by_mode[2], done);
            done++;
        }
        return 0;
    }
    if (done == calls || a[1] != 6 || a[3] != 16 || a[4] || !user_ok(in, 6) || !user_ok(out, 16))
        panic("V14 cost request");

    u32 block = (done - 3u) / 128;
    u32 mode = done < 3 ? done : (block + block / 3) % 3;
    u32 free0 = mm_free_frames(), phys0 = mm_phys_free_frames();
    struct v14_call job = { .device = d, .in = in, .out = out };
    u32 page = mode && free0 >= frames ? frame_alloc_contig(frames) : 0;
    if (mode && !page)
        panic("V14 cost allocation");
    u32 base = (u32)P2V(page);
    if (mode == 2)
        v14_handoff(&job, base + frames * 4096 - 64);
    else
        v14_worker(&job);
    if (page)
        frame_free_contig(page, frames);
    if ((job.local - base < frames * 4096u) != (mode == 2) ||
        free0 != mm_free_frames() || phys0 != mm_phys_free_frames())
        panic("V14 cost stack or frame count");
    by_mode[mode]++;
    done++;
    r->ecx = job.bytes;
    *error = job.error;
    return 1;
}
