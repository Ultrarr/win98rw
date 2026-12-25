/* SPDX-License-Identifier: GPL-2.0-or-later
 * A display driver can ask its mini-VDD for the page directory, then
 * translate individual table addresses through the same VDD call. Give
 * the desktop a separate read-only directory. Its only translations
 * are shared buffers locked by the display mini-VDD, what VxDs got from
 * _PageAllocate in one piece, and committed GART pages, which translate
 * to their address in the AGP aperture. See docs/cleanroom/ati-base.md. */
#include "dpmi.h"

#define FIRST (SHARED_DYN_BASE >> 22)
#define GROUPS ((SHARED_DYN_END - SHARED_DYN_BASE) >> 22)
#define PRESENT_RO 5u
#define XG 20                       /* tables for GART pages and VxDs' memory: 80 MiB */
#define SLOTS (2 + GROUPS + XG)

/* Slot 0 is the directory, slot 1 an empty table for every other
 * address (including zero). Allocate the rest a table at a time.
 * The per-page lock counts stay private. All frames are zeroed on
 * allocation and kept until the desktop exits, so a cached table
 * address remains valid through unlock and reuse. */
static struct {
    u32 base, frame[SLOTS];
    u32 *refs[GROUPS];
    u32 xpde[XG];                   /* directory index of slot 2 + GROUPS + i */
} view;

static u32 *data(u32 slot) { return P2V(view.frame[slot]); }

static int add_slot(u32 slot)
{
    u32 f = frame_alloc();
    if (!f)
        return 0;
    if (!mm_map_user(view.base + slot * 4096, f, 0)) {
        frame_free(f);
        return 0;
    }
    view.frame[slot] = f;
    return 1;
}

void dpmi_video_reset(void)
{
    if (view.base)
        dpmi_unmap_shared(view.base);       /* mem_free calls dpmi_video_forget */
}

static int directory(void)
{
    if (view.base)
        return 1;
    view.base = dpmi_video_reserve(SLOTS);
    if (!view.base || !add_slot(0) || !add_slot(1)) {
        dpmi_video_reset();
        return 0;
    }
    for (u32 i = 0; i < 1024; i++)
        data(0)[i] = view.frame[1] | PRESENT_RO;
    gart_view_replay();
    vmm_view_replay();
    return 1;
}

/* The table for a published range's directory index, allocated on
 * demand (0: none free). Shared buffers have their own tables. */
static u32 *range_table(u32 pde, int alloc)
{
    if (pde >= FIRST && pde < FIRST + GROUPS)
        return 0;
    for (u32 i = 0; i < XG; i++)
        if (view.frame[2 + GROUPS + i] && view.xpde[i] == pde)
            return data(2 + GROUPS + i);
    if (!alloc)
        return 0;
    for (u32 i = 0; i < XG; i++)
        if (!view.frame[2 + GROUPS + i]) {
            if (!add_slot(2 + GROUPS + i))
                return 0;
            view.xpde[i] = pde;
            data(0)[pde] = view.frame[2 + GROUPS + i] | PRESENT_RO;
            return data(2 + GROUPS + i);
        }
    return 0;
}

/* n pages at lin are at bus address dev: in the GART's aperture (gart.c)
 * or in RAM (vmm.c); dev 0: no longer. */
void dpmi_video_publish(u32 lin, u32 n, u32 dev)
{
    if (!view.base)
        return;
    for (u32 i = 0; i < n; i++) {
        u32 a = lin + i * 4096;
        u32 *t = range_table(a >> 22, dev != 0);
        if (t)
            t[(a >> 12) & 1023] = dev ? (dev + i * 4096) | PRESENT_RO : 0;
    }
}

/* Match the returned pair, or the exact translation of one of our
 * table frames. Other mini-VDD replies belong to the driver. */
void dpmi_video_reply(struct regs *r, u32 arg)
{
    if ((r->eflags & (EFL_VM | EFL_CF)) || !dpmi_video_client())
        return;
    if (mm_directory_pair(r->esi, r->edi)) {
        if (!directory())
            r->eflags |= EFL_CF;
        r->esi = view.base;
        r->edi = view.frame[0];
    } else if (view.base && arg && r->edi == (u32)P2V(arg)) {
        for (u32 i = 1; i < SLOTS; i++)
            if (arg == view.frame[i]) {
                r->edi = view.base + i * 4096;
                return;
            }
    }
}

static int shared_buffer(u32 pg, u32 n)
{
    if (!n || pg < SHARED_DYN_BASE / 4096 || pg >= SHARED_DYN_END / 4096 ||
        n > SHARED_DYN_END / 4096 - pg)
        return 0;
    for (int i = 0; i < H->blocks_top; i++) {
        struct blk *b = &H->blocks[i];
        if (b->used && b->as == AS_SHARED && !b->phys_map && !b->pinned &&
            pg >= b->lin / 4096 && n <= b->npages && pg - b->lin / 4096 <= b->npages - n)
            return 1;
    }
    return 0;
}

/* _LinPageLock has already brought the pages in and pinned them.
 * Do not publish part of a range if a page or table is unavailable. */
int dpmi_video_lock(u32 pg, u32 n)
{
    if (!view.base || !dpmi_video_client() || !shared_buffer(pg, n))
        return 1;
    for (u32 p = pg; p < pg + n; p++) {
        u32 v = mm_pte_get(p << 12), g = (p >> 10) - FIRST;
        if ((v & 7) != 7 || !mm_pte_pinned(v) || !mm_frame_is_ram(v >> 12) ||
            (view.refs[g] && view.refs[g][p & 1023] == ~0u))
            return 0;
    }
    for (u32 g = (pg >> 10) - FIRST; g <= ((pg + n - 1) >> 10) - FIRST; g++) {
        if (view.refs[g])
            continue;
        u32 f = frame_alloc();
        if (!f)
            return 0;
        if (!add_slot(2 + g)) {
            frame_free(f);
            return 0;
        }
        view.refs[g] = P2V(f);
        data(0)[FIRST + g] = view.frame[2 + g] | PRESENT_RO;
    }
    for (u32 p = pg; p < pg + n; p++) {
        u32 g = (p >> 10) - FIRST, k = p & 1023;
        view.refs[g][k]++;
        data(2 + g)[k] = (mm_pte_get(p << 12) & ~0xFFFu) | PRESENT_RO;
    }
    return 1;
}

int dpmi_video_locked(u32 lin)
{
    if (lin < SHARED_DYN_BASE || lin >= SHARED_DYN_END)
        return 0;
    u32 *refs = view.refs[(lin >> 22) - FIRST];
    return refs && refs[(lin >> 12) & 1023];
}

static void drop(u32 pg, u32 n, int all)
{
    if (!view.base || pg < SHARED_DYN_BASE / 4096 || pg >= SHARED_DYN_END / 4096)
        return;
    if (n > SHARED_DYN_END / 4096 - pg)
        n = SHARED_DYN_END / 4096 - pg;
    for (u32 p = pg; p < pg + n; p++) {
        u32 g = (p >> 10) - FIRST, k = p & 1023;
        if (!view.refs[g] || !view.refs[g][k])
            continue;
        view.refs[g][k] = all ? 0 : view.refs[g][k] - 1;
        if (!view.refs[g][k])
            data(2 + g)[k] = 0;
    }
}

void dpmi_video_unlock(u32 pg, u32 n)
{
    if (dpmi_video_client())
        drop(pg, n, 0);
}

/* A decommit or release ends all locks. For the view itself, the
 * display aliases have already been unmapped by mem_free. */
void dpmi_video_forget(u32 lin, u32 n)
{
    if (!view.base)
        return;
    if (lin != view.base) {
        drop(lin >> 12, n, 1);
        return;
    }
    for (u32 g = 0; g < GROUPS; g++)
        if (view.refs[g])
            frame_free(V2P(view.refs[g]));
    for (u32 i = 0; i < SLOTS; i++)
        if (view.frame[i])
            frame_free(view.frame[i]);
    memset(&view, 0, sizeof view);
}

/* Three ordinary shared pages straddling a directory boundary. */
INIT int dpmi_video_selftest(u32 lin)
{
    u32 pg = lin >> 12, a = mm_lin2phys(lin), b = mm_lin2phys(lin + 4096);
    /* The third page is committed but has no physical address yet. */
    u32 free = mm_phys_free_frames();
    if (!directory() || dpmi_video_lock(pg, 3) || dpmi_video_locked(lin) ||
        !dpmi_video_lock(pg, 2) || !dpmi_video_lock(pg + 1, 1) ||
        !view.frame[2] || !view.frame[3])
        return 0;
    struct regs r = { .edi = (u32)data(2) };
    dpmi_video_reply(&r, view.frame[2]);
    if (r.edi != view.base + 8192 || !mm_user_ok(view.base, 4 * 4096, 0) ||
        mm_user_ok(view.base, 4, 1) || mm_user_ok(r.edi, 4, 1) ||
        data(0)[0] != (view.frame[1] | PRESENT_RO) ||
        data(1)[0] || data(0)[FIRST] != (view.frame[2] | PRESENT_RO) ||
        data(2)[1023] != (a | PRESENT_RO) || data(3)[0] != (b | PRESENT_RO) ||
        data(3)[1] || shared_buffer(view.base >> 12, 1) || shared_buffer(pg, 4))
        return 0;
    /* GART pages across a directory boundary translate to the aperture;
     * the shared range keeps its own tables. */
    u32 g = SLOTS - XG;
    dpmi_video_publish(0xE03FF000u, 2, 0xE6000000u);
    dpmi_video_publish(SHARED_DYN_BASE, 1, 0xE6000000u);
    r.edi = (u32)data(g + 1);
    dpmi_video_reply(&r, view.frame[g + 1]);
    if (data(0)[0x380] != (view.frame[g] | PRESENT_RO) || data(g)[1023] != (0xE6000000u | PRESENT_RO) ||
        data(g + 1)[0] != (0xE6001000u | PRESENT_RO) || r.edi != view.base + (g + 1) * 4096 ||
        data(2)[0])
        return 0;
    dpmi_video_publish(0xE03FF000u, 2, 0);
    if (data(g)[1023] || data(g + 1)[0] || data(0)[0x381] != (view.frame[g + 1] | PRESENT_RO))
        return 0;
    dpmi_video_unlock(pg, 2);
    if (data(2)[1023] || !dpmi_video_locked(lin + 4096) || !data(3)[0])
        return 0;
    dpmi_video_forget(lin + 4096, 1);
    if (data(3)[0] || dpmi_video_locked(lin + 4096))
        return 0;
    u32 base = view.base;
    dpmi_video_reset();
    return !view.base && !mm_pte_get(base) && mm_phys_free_frames() == free;
}
