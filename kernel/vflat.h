/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GD5429 backend of VFlatD (docs/cleanroom/vdd.md). Keep two independent
 * 32 KiB windows so a word can straddle a bank boundary. The graphics
 * controller index belongs to the interrupted code. GR0B bit 0 enables
 * dual banking; bit 5 selects 16 KiB steps instead of 4 KiB. */
#define VFLAT_WINDOW 0x8000u
static struct { u32 base, size, mapped[2], next; u16 sel; } flat;

static void vflat_invalidate(void)
{
    if (flat.base) {
        mm_unmap_n(flat.base, flat.size >> 12, 0);
        flat.mapped[0] = flat.mapped[1] = 0;
    }
}

static int vflat_map(uptr lin)
{
    if (lin - flat.base >= flat.size)
        return 0;
    u32 at = flat.base + ((lin - flat.base) & ~(VFLAT_WINDOW - 1)), slot = flat.next;
    if (flat.mapped[slot]) {
        u32 left = flat.base + flat.size - flat.mapped[slot];
        mm_unmap_n(flat.mapped[slot], (left < VFLAT_WINDOW ? left : VFLAT_WINDOW) >> 12, 0);
    }
    flat.mapped[slot] = 0;
    u8 idx = inb(0x3ce);
    outb(0x3ce, 0x0b);
    u8 mode = inb(0x3cf);
    outb(0x3cf, mode | 1);
    outb(0x3ce, 9 + slot);
    outb(0x3cf, (at - flat.base) >> ((mode & 0x20) ? 14 : 12));
    outb(0x3ce, idx);
    u32 n = flat.base + flat.size - at;
    for (u32 i = 0; i < VFLAT_WINDOW && i < n; i += 4096)
        if (!mm_map_user(at + i, 0xa0000 + slot * VFLAT_WINDOW + i, 1)) {
            mm_unmap_n(at, i >> 12, 0);
            return 0;
        }
    flat.mapped[slot] = at;
    flat.next ^= 1;
    return 1;
}
