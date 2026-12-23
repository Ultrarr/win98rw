/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GD5429 backend of VFlatD (docs/cleanroom/vdd.md). Keep two independent
 * 32 KiB windows so a word can straddle a bank boundary. The graphics
 * controller index belongs to the interrupted code. GR0B bit 0 enables
 * dual banking; bit 5 selects 16 KiB steps instead of 4 KiB. */
#define VFLAT_WINDOW 0x8000u
static struct {
    u32 base, size, mapped[2], next;
    u32 away;                           /* the page that stands in for it, or 0 */
    u32 last[4], nlast;                 /* the last faults: offsets + 1 */
    u16 sel;
} flat;

static void vflat_invalidate(void)
{
    if (flat.base) {
        mm_window(flat.base, 0, 0, flat.size >> 12);
        flat.mapped[0] = flat.mapped[1] = 0;
        flat.last[0] = flat.last[1] = flat.last[2] = flat.last[3] = 0;
    }
}

/* A full-screen DOS program has the chip and A0000h: until page is 0
 * again the linear range is that page over and over, and the bank
 * registers stay as they are. */
static void vflat_stand_in(u32 page)
{
    vflat_invalidate();
    flat.away = page;
}

/* Windows start at whole banks. One instruction can need more than two of
 * those: a MOVSD whose source or destination crosses from one to the next.
 * It then faults at the same places over and over. An address that comes
 * back within four faults gets a window around the nearest 16 KiB step
 * (both granularities have it), with both halves of the operand in it. The
 * two windows may then overlap: the pages in both belong to the later. */
static u32 vflat_place(u32 off)
{
    int again = 0;
    for (u32 i = 0; i < 4; i++)
        again |= flat.last[i] == off + 1;
    flat.last[flat.nlast++ & 3] = off + 1;
    u32 step = (off + VFLAT_WINDOW / 4) & ~(VFLAT_WINDOW / 2 - 1);
    if (again && step >= VFLAT_WINDOW / 2 && step < flat.size)
        return step - VFLAT_WINDOW / 2;
    return off & ~(VFLAT_WINDOW - 1);
}

static u32 vflat_pages(u32 at)
{
    u32 left = flat.base + flat.size - at;
    return (left < VFLAT_WINDOW ? left : VFLAT_WINDOW) >> 12;
}

/* A line down the screen comes here every 51 rows, so this counts: few
 * port accesses, and mm_window. */
static int vflat_map(uptr lin)
{
    if (lin - flat.base >= flat.size)
        return 0;
    u32 at = flat.base + vflat_place(lin - flat.base), slot = flat.next;
    if (flat.mapped[slot])
        mm_window(flat.mapped[slot], 0, 0, vflat_pages(flat.mapped[slot]));
    flat.mapped[slot] = 0;
    if (!flat.away) {
        u8 idx = inb(0x3ce);
        outb(0x3ce, 0x0b);
        u8 mode = inb(0x3cf);
        if (!(mode & 1))
            outb(0x3cf, mode | 1);
        outw(0x3ce, (u16)((9 + slot) | ((at - flat.base) >> ((mode & 0x20) ? 14 : 12)) << 8));
        outb(0x3ce, idx);
    }
    if (!mm_window(at, flat.away ? flat.away : 0xa0000 + slot * VFLAT_WINDOW, flat.away ? 0 : 4096, vflat_pages(at))) {
        mm_window(at, 0, 0, vflat_pages(at));
        return 0;
    }
    flat.mapped[slot] = at;
    flat.next ^= 1;
    return 1;
}
