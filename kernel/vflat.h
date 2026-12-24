/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GD5429 backend of VFlatD (docs/cleanroom/vdd.md). Keep two independent
 * 32 KiB windows so a word can straddle a bank boundary. The graphics
 * controller index belongs to the interrupted code. GR0B bit 0 enables
 * dual banking; bit 5 selects 16 KiB steps instead of 4 KiB, which reach
 * 1 MiB only (GR9 and GR0A have 8 bits). */
#define VFLAT_FINE 0x100000u
#define VFLAT_WINDOW 0x8000u
#define NOWHERE 0xffffffffu
struct vflat {
    u32 base, size;                     /* first: isr.asm (page_fault) looks here */
    u32 mapped[2], next;                /* window n shows mapped[n] - 1 on; the slot to give up */
    u32 was[2];                         /* mapped before the last fault */
    u32 lo, hi;                         /* the windows of the last fault */
    int run, down;                      /* how many faults in a row went on to the next bank, and which way */
    u32 away;                           /* the page that stands in for it, or 0 */
    u32 last[4], nlast;                 /* the last faults: offsets + 1 */
    u32 *pt[2], first, split;           /* its page tables, where it begins in the first, and its pages in that */
    u16 sel;
} vflat;

/* The pages of the window at off show the card from phys on; step 0: all of
 * them its first page; phys 0: nothing */
static void vflat_put(u32 off, u32 phys, u32 step)
{
    u32 i = off >> 12, n = VFLAT_WINDOW / 4096, v = phys ? phys | 7 : 0;
    if (i + n <= vflat.split && i + n <= vflat.size >> 12) {
        u32 *p = vflat.pt[0] + vflat.first + i;
        p[0] = v; p[1] = v += step; p[2] = v += step; p[3] = v += step;
        p[4] = v += step; p[5] = v += step; p[6] = v += step; p[7] = v + step;
        return;
    }
    for (; n-- && i < vflat.size >> 12; i++, v += step)
        vflat.pt[i >= vflat.split][(vflat.first + i) & 1023] = v;
}

/* The CPU may hold the entries until mm_flush: a line has used most of
 * them, and one INVLPG for each takes a 486 as long as to load again the few
 * others that drawing needs. */
static int vflat_drop(u32 slot)
{
    u32 at = vflat.mapped[slot];
    if (at)
        vflat_put(at - 1, 0, 0);
    vflat.mapped[slot] = 0;
    return at != 0;
}

static void vflat_invalidate(void)
{
    if (vflat.base) {
        vflat_drop(0);
        vflat_drop(1);
        mm_flush();
        vflat.last[0] = vflat.last[1] = vflat.last[2] = vflat.last[3] = 0;
        vflat.was[0] = vflat.was[1] = 0;
        vflat.lo = vflat.hi = NOWHERE;
        vflat.run = 0;
        sched_hint.bank.base = 0;           /* until the next fault */
    }
}

/* A new range, all of it not present yet. 0: no memory for its page tables */
static int vflat_begin(u32 base, u32 pages)
{
    vflat.first = (base >> 12) & 1023;
    vflat.split = 1024 - vflat.first;
    vflat.pt[0] = mm_ptes(base);
    vflat.pt[1] = mm_ptes(base + ((pages - 1) << 12));
    if (!vflat.pt[0] || !vflat.pt[1])
        return 0;
    vflat.base = base;
    vflat.size = pages << 12;
    vflat_invalidate();
    return 1;
}

/* A full-screen DOS program has the chip and A0000h: until page is 0
 * again the linear range is that page over and over, and the bank
 * registers stay as they are. */
static void vflat_stand_in(u32 page)
{
    vflat_invalidate();
    vflat.away = page;
}

/* Windows start at whole banks. One instruction can need more than two of
 * those: a MOVSD whose source or destination crosses from one to the next.
 * It then faults at the same places over and over. An address that comes
 * back within four faults gets a window around the nearest 16 KiB step
 * (both granularities have it), with both halves of the operand in it. The
 * two windows may then overlap: the pages in both belong to the later. */
static u32 vflat_place(u32 off)
{
    const u32 *last = vflat.last, key = off + 1;
    int again = last[0] == key || last[1] == key || last[2] == key || last[3] == key;
    vflat.last[vflat.nlast++ & 3] = key;
    u32 step = (off + VFLAT_WINDOW / 4) & ~(VFLAT_WINDOW / 2 - 1);
    if (again && step >= VFLAT_WINDOW / 2 && step < vflat.size)
        return step - VFLAT_WINDOW / 2;
    return off & ~(VFLAT_WINDOW - 1);
}

/* Are both windows to move for a fault at window at, to it and the bank
 * after it? What goes through the frame buffer in one direction, a tall line
 * above all, then faults every other bank only. It takes two steps to the
 * next bank in a row to begin with that; a jump to somewhere else (the next
 * line) keeps it. It ends when a window is wanted that the last fault took
 * away: a copy, which needs its source and its destination. */
static int vflat_both(u32 at)
{
    if (at & (VFLAT_WINDOW - 1))
        return vflat.run = 0;
    int up = at == vflat.hi + VFLAT_WINDOW, down = at + VFLAT_WINDOW == vflat.lo;
    if (up | down) {
        vflat.run = vflat.run && vflat.down == down ? vflat.run + 1 : 1;
        vflat.down = down;
    } else if (at + 1 == vflat.was[0] || at + 1 == vflat.was[1] || vflat.run < 2) {
        vflat.run = 0;
    }
    return vflat.run >= 2 && (vflat.down ? at >= VFLAT_WINDOW : at + VFLAT_WINDOW < vflat.size);
}

static void vflat_show(u32 slot, u32 at)
{
    vflat_put(at, vflat.away ? vflat.away : 0xa0000 + slot * VFLAT_WINDOW, vflat.away ? 0 : 4096);
    vflat.mapped[slot] = at + 1;
}

/* A line down the screen comes here every 51 or 102 rows, so this counts:
 * few port accesses, and no more page table entries than the windows have. */
static int vflat_map(uptr lin)
{
    u32 off = lin - vflat.base;
    if (off >= vflat.size)
        return 0;
    u32 at = vflat_place(off), slot = vflat.next, other = at;
    int both = vflat_both(at);
    vflat.was[0] = vflat.mapped[0];
    vflat.was[1] = vflat.mapped[1];
    int used = vflat_drop(slot);
    if (both) {
        used |= vflat_drop(slot ^ 1);
        other = vflat.down ? at - VFLAT_WINDOW : at + VFLAT_WINDOW;
    }
    sched_hint.bank.base = 0;
    if (!vflat.away) {
        u8 idx = inb(0x3ce);
        outb(0x3ce, 0x0b);
        u8 mode = inb(0x3cf);
        u8 want = mode | 1 | (vflat.size > VFLAT_FINE ? 0x20 : 0);
        if (mode != want)
            outb(0x3cf, want);
        mode = want;
        u32 shift = mode & 0x20 ? 14 : 12;
        outw(0x3ce, (u16)((9 + slot) | (at >> shift) << 8));
        if (both)
            outw(0x3ce, (u16)((9 + (slot ^ 1)) | (other >> shift) << 8));
        outb(0x3ce, idx);
        sched_hint.bank.mode = mode;
        sched_hint.bank.size = vflat.size;
        sched_hint.bank.base = vflat.base;
    }
    vflat_show(slot, at);
    if (both)
        vflat_show(slot ^ 1, other);
    sched_hint.bank.at[0] = vflat.mapped[0];
    sched_hint.bank.at[1] = vflat.mapped[1];
    if (used || at & (VFLAT_WINDOW - 1))    /* what replaces pages of the other window */
        mm_flush();
    vflat.next = slot ^ 1;              /* the one that nobody has asked for yet, or the older */
    vflat.lo = at < other ? at : other;
    vflat.hi = at < other ? other : at;
    return 1;
}
