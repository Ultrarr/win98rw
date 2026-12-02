/* GDI32.DLL for win98rw: the BitBLT engine of the Chips and Technologies
 * HiQV chips (65550 of the Libretto 70CT, 65554, 65555, 68554, 69000,
 * 69030), for accel.c.
 *
 * Written from the register descriptions in C&T's public HiQV data books
 * and in the free X.org driver (xf86-video-chips: ct_BltHiQV.h,
 * ct_cursor.c and ct_driver.c, MIT licence) as descriptions of the hardware; no vendor
 * driver code was looked at. No emulator in CI has these chips: accel.c's
 * check at start-up keeps what does not draw as it should away from the
 * screen, and chiptest checks this file against a model on the host.
 *
 * The BitBLT registers are memory-mapped 4 MiB after the start of the
 * linear frame buffer (PCI BAR 0 + 400000h), mapped uncached with the
 * kernel's 40Ch. They are only written: some chips before the 69000 lock
 * up when they are read.
 *   BR00 (00h) pitches in bytes: destination in bits 16-31, source 0-15
 *   BR01 (04h) background colour: the transparent colour of a keyed copy
 *   BR02 (08h) foreground colour: the fill colour
 *   BR03 (0Ch) monochrome source control (0: none of it)
 *   BR04 (10h) ROP (bits 0-7: CCh copy, F0h pattern) and: 100h right to
 *        left, 200h bottom to top, 4000h colour transparency (pixels of
 *        the result equal to BR01 are not written), 40000h mono pattern,
 *        80000h solid pattern; on the 69000 and 69030, bit 31 reads busy
 *   BR06 (18h) source address, BR07 (1Ch) destination address (bytes; the
 *        last byte when going right to left and up)
 *   BR08 (20h) height in bits 16-31, width in bytes in 0-15; starts it
 * and an extension register (index 3D6h, data 3D7h):
 *   XR20 BitBLT configuration: bit 0 busy (the chips before the 69000),
 *        bit 1 reset, bits 4-5 the engine's depth (0 8 bpp, 1 16, 2 24)
 * The depth is set for each blit: a fill or a keyed copy at the pixels',
 * a plain copy at 8 bpp (bytes, so any depth). Fills and keyed copies at
 * 8 and 16 bpp (24 bpp would be the same registers, but nobody has seen
 * it work).
 *
 * The hardware cursor (64x64), in more extension registers:
 *   XRA0 bits 0-2: 5 shown (64x64, two colours), 0 hidden
 *   XRA2, XRA3 where the image is: address bits 8-15, 16-21
 *   XRA4, XRA5 x (bits 0-7, 8-10), XRA6, XRA7 y
 *   XR80 bit 0: the DAC's entries 4 and 5 (colours 0 and 1) take the
 *        writes to 3C8h/3C9h; bit 7: the DAC is 8 bits wide, else 6
 * The image: 64 rows of 16 bytes, 8 bytes of AND mask, then 8 of XOR,
 * the leftmost pixel in bit 7: a Windows cursor as it is. 1 KiB below the
 * end of the memory.
 *
 * The video overlay of the multimedia engine (X.org's ct_video.c), in the
 * MR registers (index 3D2h, data 3D3h), XRD0 bit 4 turning the engine on:
 *   MR1E zoom on (bit 2 across, bit 3 down), MR1F the source format (0
 *        YUY2) and interpolation (bit 5 across, bit 7 down)
 *   MR20 bits 2-5 double buffering (off); MR22-MR24 and MR25-MR27 the two
 *        buffers' addresses (bytes, multiples of 8; both ours the same)
 *   MR28, MR34 a source line in 8-byte units, less 1
 *   MR2A-MR2D the first and last columns, MR2E-MR31 rows (11 bits, the
 *        top three in the low bits of MR2B, 2D, 2F, 31), from where the
 *        chip counts: the "skew", which comes from the panel's timing
 *        registers (FR20, FR23, FR31-FR36) on a flat panel and from the
 *        CRTC's on a monitor
 *   MR32, MR33 the zoom: source pixels per 256 screen pixels (it only
 *        enlarges; 40h, not 100h, on the first 65550s, XR04 below 2)
 *   MR3C bit 0 shown, bits 1-2 through the colour key; MR3D-MR3F the key
 *        (red, green, blue at the top of each byte; the palette index in
 *        MR3F at 8 bpp), MR40-MR42 the low bits of each to ignore
 * Only YUY2, only through the key. FR01 bits 0-1 = 2 (69030: FR02 bit 5)
 * means a flat panel. A mode smaller than the panel, centred on it, would
 * need the centring added to the skew: not done.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")

#ifndef CHIP_HOST                   /* chiptest models the ports */
static inline void outb_(u16 p, u8 v) { __asm__ volatile("outb %0, %w1" :: "a"(v), "Nd"(p)); }
static inline u8 inb_(u16 p) { u8 v; __asm__ volatile("inb %w1, %0" : "=a"(v) : "Nd"(p)); return v; }
#endif

#define BR(n) ((n) * 4u)

static volatile u32 *regs;
static int new_busy;                /* 69000, 69030: BR04 bit 31 */

static void wr(u32 r, u32 v) { regs[r / 4] = v; }
static u8 xr(u8 i) { outb_(0x3D6, i); return inb_(0x3D7); }
static void xr_set(u8 i, u8 v) { outb_(0x3D6, i); outb_(0x3D7, v); }
static u8 fr(u8 i) { outb_(0x3D0, i); return inb_(0x3D1); }
static u8 mr(u8 i) { outb_(0x3D2, i); return inb_(0x3D3); }
static void mr_set(u8 i, u8 v) { outb_(0x3D2, i); outb_(0x3D3, v); }
static u8 cr(u8 i) { outb_(0x3D4, i); return inb_(0x3D5); }

static int t_busy(void)
{
    if (new_busy)
        return (regs[BR(4) / 4] & 0x80000000u) != 0;
    return xr(0x20) & 1;
}

/* idle, then the engine's depth in bytes per pixel */
static void ready(int bypp)
{
    for (int i = 0; i < 1000000 && t_busy(); i++)
        ;
    u8 v = xr(0x20), want = (u8)((v & ~0x32u) | (u32)(bypp - 1) << 4);
    if (v != want)
        xr_set(0x20, want);
    wr(BR(3), 0);
}

static BOOL t_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    u32 wb = (u32)(w * bypp);
    if (bypp > 2 || wb > 0xFFFF || h > 0xFFFF || pitch > 0xFFFF || off > 0x7FFFFF)
        return FALSE;
    ready(bypp);
    wr(BR(1), color);
    wr(BR(2), color);
    wr(BR(4), 0xF0u | 0x80000u | 0x40000u);
    wr(BR(0), pitch << 16);
    wr(BR(7), off);
    wr(BR(8), (u32)h << 16 | wb);
    return TRUE;
}

static BOOL t_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                   DWORD flags, DWORD key)
{
    u32 wb = (u32)(w * bypp), cmd = 0xCC;
    int keyed = (flags & W98RW_ACCEL_SRCKEY) != 0;
    if ((keyed && bypp > 2) || wb > 0xFFFF || h > 0xFFFF || dpitch > 0xFFFF || spitch > 0xFFFF)
        return FALSE;
    /* overlapping, with the destination after the source: from the end
     * (bytes; a keyed copy compares whole pixels, so only forwards) */
    if (doff > soff && doff <= soff + (DWORD)(h - 1) * spitch + wb) {
        if (keyed)
            return FALSE;
        cmd |= 0x300;
        doff += (DWORD)(h - 1) * dpitch + wb - 1;
        soff += (DWORD)(h - 1) * spitch + wb - 1;
    }
    if (doff > 0x7FFFFF || soff > 0x7FFFFF)
        return FALSE;
    ready(keyed ? bypp : 1);
    if (keyed) {
        wr(BR(1), key);
        cmd |= 0x4000;
    }
    wr(BR(4), cmd);
    wr(BR(0), dpitch << 16 | spitch);
    wr(BR(6), soff);
    wr(BR(7), doff);
    wr(BR(8), (u32)h << 16 | wb);
    return TRUE;
}

static u32 cur_at;

static void t_cur_load(u8 *img, const u8 *andm, const u8 *xorm)
{
    for (int y = 0; y < 64; y++)
        for (int i = 0; i < 8; i++) {
            int in = y < 32 && i < 4;
            img[y * 16 + i] = in ? andm[y * 4 + i] : 0xFF;
            img[y * 16 + 8 + i] = in ? xorm[y * 4 + i] : 0;
        }
    xr_set(0xA2, (u8)(cur_at >> 8));
    xr_set(0xA3, (u8)(cur_at >> 16 & 0x3F));
    u8 x80 = xr(0x80), white = (x80 & 0x80) ? 0xFF : 0x3F;
    xr_set(0x80, x80 | 1);
    outb_(0x3C8, 4);
    for (int i = 0; i < 6; i++)
        outb_(0x3C9, i < 3 ? 0 : white);
    xr_set(0x80, x80);
}

static int t_cur_set(int x, int y, int show)
{
    xr_set(0xA4, (u8)x); xr_set(0xA5, (u8)(x >> 8 & 7));
    xr_set(0xA6, (u8)y); xr_set(0xA7, (u8)(y >> 8 & 7));
    xr_set(0xA0, (u8)((xr(0xA0) & 0xF8) | (show ? 5 : 0)));
    return 1;
}

/* ---------------------------------------------------------- overlay */

static int is_69030, zoom_max;

/* where the overlay's (0, 0) is in the chip's counting */
static void skew(int *x, int *y)
{
    int lcd = is_69030 ? (fr(0x00) & 0x20) && (fr(0x02) & 0x20) : (fr(0x01) & 3) == 2;
    if (lcd) {
        *x = ((fr(0x23) - fr(0x20) + 3) << 3) - 1;
        *y = fr(0x33) + ((fr(0x36) & 0x0F) << 8) - (fr(0x31) & 0xF0) - (fr(0x32) & 0x0F) - ((fr(0x35) & 0xF0) << 4);
    } else {
        u8 ov = cr(0x07);
        int htotal = (cr(0x00) + 5) * 8, hblank = (cr(0x02) + 1) * 8;
        int vtotal = (cr(0x06) | (ov & 1) << 8 | (ov & 0x20) << 4) + 2;
        int vs = cr(0x10) | (ov & 4) << 6 | (ov & 0x80) << 2, vse = (vs & ~0xF) | (cr(0x11) & 0xF);
        if (vse < vs)
            vse += 16;
        *x = htotal - hblank - 9;
        *y = vtotal - vse - 1;
    }
}

static void edge(u8 lo, int v)
{
    mr_set(lo, (u8)v);
    mr_set((u8)(lo + 1), (u8)((mr((u8)(lo + 1)) & 0xF8) | (v >> 8 & 7)));
}

static int t_ovl_set(const struct w98rw_ovl *o)
{
    if (!o) {
        mr_set(0x3C, mr(0x3C) & 0xFE);
        xr_set(0xD0, xr(0xD0) & 0x0F);
        return 1;
    }
    if (o->fourcc != W98RW_FOURCC_YUY2 || o->hscale > 0x10000 || o->vscale > 0x10000 || o->pitch > 2048)
        return 0;
    int sx, sy;
    skew(&sx, &sy);
    xr_set(0xD0, xr(0xD0) | 0x10);
    u8 m1e = mr(0x1E) & 0xE0, m1f = mr(0x1F) & 0x14;
    for (u8 i = 0x22; i <= 0x25; i += 3) {
        mr_set(i, (u8)(o->off & 0xF8));
        mr_set((u8)(i + 1), (u8)(o->off >> 8));
        mr_set((u8)(i + 2), (u8)(o->off >> 16));
    }
    mr_set(0x20, mr(0x20) & 0xC3);
    mr_set(0x28, (u8)(o->pitch / 8 - 1));
    mr_set(0x34, (u8)(o->pitch / 8 - 1));
    edge(0x2A, sx + o->dx);
    edge(0x2C, sx + o->dx + o->dw - 1);
    edge(0x2E, sy + o->dy);
    edge(0x30, sy + o->dy + o->dh - 1);
    if (o->hscale < 0x10000) {
        m1f |= 0x20;
        m1e |= 0x04;
        mr_set(0x32, (u8)((u32)zoom_max * o->hscale >> 16));
    }
    if (o->vscale < 0x10000) {
        m1f |= 0x80;
        m1e |= 0x08;
        mr_set(0x33, (u8)((256 * o->vscale >> 16) & 0xFC));
    }
    mr_set(0x1F, m1f);
    mr_set(0x1E, m1e);
    u32 k = o->key;
    if (o->bpp == 8) {
        static const u8 m[6] = { 0, 0, 0, 0xFF, 0xFF, 0 };
        for (int i = 0; i < 6; i++)
            mr_set((u8)(0x3D + i), i == 2 ? (u8)k : m[i]);
    } else if (o->bpp == 15 || o->bpp == 16) {
        int g6 = o->bpp == 16;
        mr_set(0x3D, (u8)((k >> (g6 ? 11 : 10) & 0x1F) << 3));
        mr_set(0x3E, (u8)(g6 ? (k >> 5 & 0x3F) << 2 : (k >> 5 & 0x1F) << 3));
        mr_set(0x3F, (u8)((k & 0x1F) << 3));
        mr_set(0x40, 0x07);
        mr_set(0x41, g6 ? 0x03 : 0x07);
        mr_set(0x42, 0x07);
    } else {
        mr_set(0x3D, (u8)(k >> 16));
        mr_set(0x3E, (u8)(k >> 8));
        mr_set(0x3F, (u8)k);
        mr_set(0x40, 0);
        mr_set(0x41, 0);
        mr_set(0x42, 0);
    }
    mr_set(0x3C, mr(0x3C) | 0x07);
    return 1;
}

int ct_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    if (p->vendor != 0x102C)
        return 0;
    const char *name;
    switch (p->device) {
    case 0x00E0: name = "C&T 65550"; break;
    case 0x00E4: name = "C&T 65554"; break;
    case 0x00E5: name = "C&T 65555"; break;
    case 0x00F4: name = "C&T 68554"; break;
    case 0x00C0: name = "C&T 69000"; break;
    case 0x0C30: name = "C&T 69030"; break;
    default: return 0;
    }
    u32 vram = vbe_vram_bytes(), fb = p->bar[0] & ~0xFu;
    if (vram < 65536 || !fb)
        return 0;
    regs = kdrv_map(fb + 0x400000u, 4096, 0);
    if (!regs)
        return 0;
    new_busy = p->device == 0x00C0 || p->device == 0x0C30;
    strncpy_(a->name, name, sizeof a->name);
    if (vram > (8u << 20))
        vram = 8u << 20;            /* 23 address bits */
    a->fill_bpp = 0x06;             /* 8, 16 bpp */
    a->copy_bpp = 0x1E;
    a->srckey_bpp = 0x06;
    a->max_wbytes = 0xFFFF;
    a->max_h = 0xFFFF;
    a->max_pitch = 0xFFFF;
    a->vram_size = vram;
    cur_at = vram - 1024;
    o->cur_off = cur_at;
    o->cur_load = t_cur_load;
    o->cur_set = t_cur_set;
    is_69030 = p->device == 0x0C30;
    zoom_max = p->device == 0x00E0 && xr(0x04) < 2 ? 0x40 : 0x100;
    a->ovl_fourcc[0] = W98RW_FOURCC_YUY2;
    a->ovl_nfourcc = 1;
    a->ovl_min_stretch = 1000;
    a->ovl_max_stretch = 8000;
    a->ovl_max_w = 1024;
    a->ovl_align = 16;
    o->ovl_set = t_ovl_set;
    o->fill = t_fill;
    o->copy = t_copy;
    o->busy = t_busy;
    return 1;
}
