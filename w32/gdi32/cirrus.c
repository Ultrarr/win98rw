/* GDI32.DLL for win98rw: the BitBLT engine of the Cirrus Logic chips
 * (CL-GD5446 in QEMU's cirrus-vga and in many PCI cards, CL-GD5430/5434/
 * 5436, and the CL-GD7548 of the Libretto 20CT), for accel.c.
 *
 * Written from Cirrus Logic's public descriptions of the BitBLT engine
 * (the CL-GD543x/544x technical reference manuals: graphics controller
 * registers GR20-GR39) and from QEMU's emulation of it
 * (hw/display/cirrus_vga.c, GPL-2.0-or-later) as a description of the
 * behaviour; no vendor driver code was looked at.
 *
 * The engine is programmed through the graphics controller registers
 * (port 3CEh index, 3CFh data; one OUTW per register), which every chip
 * of the family has: no memory-mapped I/O, so nothing in the video memory
 * or at B8000h is taken away. Registers:
 *   GR00/GR10/GR12/GR14  background colour, bytes 0-3
 *   GR01/GR11/GR13/GR15  foreground colour, bytes 0-3
 *   GR20-21 width in bytes - 1      GR22-23 height - 1
 *   GR24-25 destination pitch       GR26-27 source pitch
 *   GR28-2A destination address     GR2C-2E source address
 *   GR30 mode: 01 backwards (addresses are the last byte), 08 transparent
 *        compare with GR34-35, 30h pixel width (0 8, 10h 16, 20h 24,
 *        30h 32 bits), 40h pattern source, 80h colour expansion
 *   GR31 status/start: 01 busy, 02 start, 04 reset
 *   GR32 raster operation (0Dh = source)
 *   GR33 mode extensions (5436 and later): 04 solid fill
 *   GR34-35 transparent colour, GR38-39 its mask
 * The CL-GD5436/5446 fill with the solid fill mode. Older chips (5430,
 * 5434, the 7548) fill by expanding an 8x8 pattern of ones in the
 * foreground colour; the pattern lives in the last 64 bytes of the video
 * memory, which then are not given out. Transparent copies need the
 * 5436 or later as well (and 8 or 16 bits per pixel).
 * W98RW_ACCEL=compat makes a 5446 behave like the older chips (tests).
 *
 * The hardware cursor (every chip of the family), through the sequencer
 * (port 3C4h index, 3C5h data):
 *   SR10 x / 8, the low 3 bits of x in bits 5-7 of the index (10h, 30h ...
 *   F0h); SR11 the same for y
 *   SR12 01 shown, 02 the DAC's two hidden entries (index 0: colour 0,
 *        index 0Fh: colour 1) take the writes to 3C8h/3C9h, 04 64x64
 *   SR13 the 32x32 image: 256 bytes at the memory's last 16 KiB + SR13
 *        x 256: plane 0 (4 bytes a row), then plane 1; a pixel is
 *        transparent (0, 0), the screen inverted (1, 0), colour 0 (0, 1)
 *        or colour 1 (1, 1)
 * We use SR13 = 38h: 2 KiB below the end, out of the older chips' pattern.
 *
 * The display start (CRTC, port 3D4h index, 3D5h data), in units of 4
 * bytes: CR0D bits 0-7, CR0C bits 8-15, CR1B bit 0 bit 16, CR1B bits 2-3
 * bits 17-18, CR1D bit 7 bit 19. We set it ourselves for DirectDraw's
 * flips: a VBE 4F07 call costs a trip to real mode, and QEMU's Cirrus VGA
 * BIOS puts bits 17-18 in the wrong place (pages past 512 KiB showed the
 * wrong memory).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#ifndef CHIP_HOST
#include "../lib/portio.h"
#endif
#pragma GCC optimize("Os")        /* waits on port I/O: size matters, not speed */


static void gr(u8 idx, u32 v) { outw(0x3CE, (u16)(idx | (v & 0xFF) << 8)); }
/* bits 0-7 and bits 8-15 of v, in as few instructions as it takes: a short
 * text spends most of its time on these registers */
#ifdef CHIP_HOST
#define gr_lo(idx, v) gr(idx, v)
#define gr_hi(idx, v) gr(idx, (v) >> 8)
#else
static inline __attribute__((always_inline)) void gr_lo(u8 idx, u32 v)
{
    __asm__ volatile("movb %b0,%h0\n\tmovb %1,%b0\n\toutw %w0,%%dx" : "+a"(v) : "i"(idx), "d"((u16)0x3CE));
}
static inline __attribute__((always_inline)) void gr_hi(u8 idx, u32 v)
{
    __asm__ volatile("movb %1,%b0\n\toutw %w0,%%dx" : "+a"(v) : "i"(idx), "d"((u16)0x3CE));
}
#endif
static u8 gr_get(u8 idx) { outb(0x3CE, idx); return inb(0x3CF); }

static void sr(u8 idx, u8 v) { outw(0x3C4, (u16)(idx | v << 8)); }
static u8 sr_get(u8 idx) { outb(0x3C4, idx); return inb(0x3C5); }

static void cr(u8 idx, u8 v) { outw(0x3D4, (u16)(idx | v << 8)); }
static u8 cr_get(u8 idx) { outb(0x3D4, idx); return inb(0x3D5); }

static int solid;                   /* GR33 solid fill (5436 and later) */
static DWORD pattern;               /* older chips: 8 bytes of FFh for pattern fills */

static int c_busy(void) { return gr_get(0x31) & 1; }

static void wait_idle(void)
{
    for (int n = 0; n < 10000000 && (gr_get(0x31) & 1); n++)
        ;
}

static void geometry(int wbytes, int h, DWORD dpitch, DWORD spitch, DWORD dst, DWORD src)
{
    gr_lo(0x20, (u32)(wbytes - 1)); gr_hi(0x21, (u32)(wbytes - 1));
    gr_lo(0x22, (u32)(h - 1)); gr_hi(0x23, (u32)(h - 1));
    gr_lo(0x24, dpitch); gr_hi(0x25, dpitch);
    gr_lo(0x26, spitch); gr_hi(0x27, spitch);
    gr_lo(0x2C, src); gr_hi(0x2D, src); gr_lo(0x2E, src >> 16);
    gr_lo(0x28, dst); gr_hi(0x29, dst); gr_lo(0x2A, dst >> 16);
}

static void c_ready(u8 *vram);

static const u8 pw_bits[5] = { 0, 0x00, 0x10, 0x20, 0x30 };

static BOOL c_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    wait_idle();
    gr(0x01, color); gr(0x11, color >> 8); gr(0x13, color >> 16); gr(0x15, color >> 24);
    gr(0x32, 0x0D);
    if (solid) {
        gr(0x30, 0xC0u | pw_bits[bypp]);
        gr(0x33, 0x04);
        geometry(w * bypp, h, pitch, pitch, off, 0);
    } else {
        gr(0x00, color); gr(0x10, color >> 8); gr(0x12, color >> 16); gr(0x14, color >> 24);
        gr(0x30, 0xC0u | pw_bits[bypp]);
        geometry(w * bypp, h, pitch, 8, off, pattern);
    }
    gr(0x31, 0x02);
    if (solid)
        gr(0x33, 0x00);             /* leave the extensions as the BIOS expects them */
    return TRUE;
}

static BOOL c_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                   DWORD flags, DWORD key)
{
    int wb = w * bypp;
    u8 mode = 0;
    /* overlapping, with the destination after the source: from the end */
    if (doff > soff && doff <= soff + (DWORD)(h - 1) * spitch + (DWORD)wb) {
        mode |= 0x01;
        doff += (DWORD)(h - 1) * dpitch + (DWORD)wb - 1;
        soff += (DWORD)(h - 1) * spitch + (DWORD)wb - 1;
    }
    wait_idle();
    if (flags & W98RW_ACCEL_SRCKEY) {
        mode |= 0x08 | pw_bits[bypp];
        gr(0x34, key); gr(0x35, key >> 8);
        gr(0x38, 0); gr(0x39, 0);
    }
    gr(0x30, mode);
    gr(0x32, 0x0D);
    if (solid)
        gr(0x33, 0x00);
    geometry(wb, h, dpitch, spitch, doff, soff);
    gr(0x31, 0x02);
    return TRUE;
}

/* Bits in the video memory with their colours. Where the zeros leave what
 * is there, the older chips compare the colour that would be written with
 * GR34-35, so the background is one that the foreground is not. */
static BOOL c_expand(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD src, DWORD fg, DWORD bg, int clear)
{
    if (clear)
        bg = ~fg;                       /* the engine is idle: accel.c has just waited to write the bits */
    gr_lo(0x00, bg); gr_lo(0x01, fg);
    if (bypp > 1) {
        gr(0x10, bg >> 8); gr(0x11, fg >> 8);
    }
    if (bypp > 2) {
        gr(0x12, bg >> 16); gr(0x13, fg >> 16);
        gr(0x14, bg >> 24); gr(0x15, fg >> 24);
    }
    if (clear) {
        gr(0x34, bg); gr(0x35, bypp > 1 ? bg >> 8 : bg);
        gr(0x38, 0); gr(0x39, 0);
    }
    gr(0x30, 0x80u | pw_bits[bypp] | (clear ? 0x08u : 0));
    gr(0x32, 0x0D);
    if (solid)
        gr(0x33, 0x00);
    geometry(w * bypp, h, pitch, (DWORD)(w + 7) >> 3, off, src);
    gr(0x31, 0x02);
    return TRUE;
}

/* a Windows cursor's masks as the two planes: plane 0 the XOR mask,
 * plane 1 the AND mask inverted; colour 0 black, colour 1 white */
static void c_cur_load(u8 *img, const u8 *andm, const u8 *xorm)
{
    for (int i = 0; i < 128; i++) {
        img[i] = xorm[i];
        img[128 + i] = (u8)~andm[i];
    }
    u8 a = sr_get(0x12) & ~0x07;
    sr(0x12, a | 0x02);
    outb(0x3C8, 0x00);
    outb(0x3C9, 0); outb(0x3C9, 0); outb(0x3C9, 0);
    outb(0x3C8, 0x0F);
    outb(0x3C9, 0x3F); outb(0x3C9, 0x3F); outb(0x3C9, 0x3F);
    sr(0x12, a);
    sr(0x13, 0x38);
}

static int c_cur_set(int x, int y, int show)
{
    outw(0x3C4, (u16)(0x10 | (x & 7) << 5 | (x >> 3) << 8));
    outw(0x3C4, (u16)(0x11 | (y & 7) << 5 | (y >> 3) << 8));
    sr(0x12, (u8)((sr_get(0x12) & ~0x07) | (show ? 0x01 : 0)));
    return 1;
}

static int c_set_start(DWORD off)
{
    if (off & 3)
        return 0;
    u32 a = off >> 2;
    if (a >> 20)
        return 0;
    cr(0x0D, (u8)a);
    cr(0x0C, (u8)(a >> 8));
    cr(0x1B, (u8)((cr_get(0x1B) & ~0x0D) | ((a >> 16) & 1) | ((a >> 15) & 0x0C)));
    cr(0x1D, (u8)((cr_get(0x1D) & 0x7F) | ((a >> 12) & 0x80)));
    return 1;
}

static int cirrus_bind(u16 device, int legacy, struct w98rw_accel *a, struct accel_ops *o)
{
    const char *name;
    int newer = 0;
    switch (device) {
    case 0x00B8: name = "Cirrus Logic CL-GD5446"; newer = 1; break;
    case 0x00AC: name = "Cirrus Logic CL-GD5436"; newer = 1; break;
    case 0x00A8: name = "Cirrus Logic CL-GD5434"; break;
    case 0x00A0: name = "Cirrus Logic CL-GD5430"; break;
    case 0x0038: name = "Cirrus Logic CL-GD7548"; break;
    default: return 0;
    }
    char v[16];
    if (GetEnvironmentVariableA("W98RW_ACCEL", v, sizeof v) && !stricmp_(v, "compat"))
        newer = 0;
    u32 vram = vbe_vram_bytes();
    if (!vram)
        return 0;
    if (vram > (4u << 20))
        vram = 4u << 20;            /* 22 address bits */
    outw(0x3C4, 0x1206);           /* SR6 = 12h: the extended registers */
    gr(0x31, 0x04);                 /* reset the engine */
    gr(0x31, 0x00);
    strncpy_(a->name, name, sizeof a->name);
    solid = newer;
    a->fill_bpp = newer ? 0x1E : 0x06;
    a->copy_bpp = 0x1E;
    a->srckey_bpp = newer ? 0x06 : 0;
    a->max_wbytes = 8192;
    a->max_h = 2048;
    a->max_pitch = 8191;
    o->cur_off = vram - 16384 + 0x38 * 256;    /* from the real end */
    if (!newer && !legacy) {
        /* the fill pattern: the last 64 bytes, not given out */
        vram -= 64;
        pattern = vram;
        vbe_set_vram_bytes(vram);
    }
    a->vram_size = vram;
    o->cur_load = c_cur_load;
    o->cur_set = c_cur_set;
    o->set_start = c_set_start;
    o->fill = c_fill;
    o->copy = c_copy;
    o->expand = c_expand;
    o->expand_bpp = 0x06;
    o->busy = c_busy;
    o->ready = c_ready;
    if (legacy) {
        /* No pattern reservation (or cursor/flip) on the first VLB path. */
        a->fill_bpp = 0;
        o->fill = NULL;
        o->ready = NULL;
        o->cur_load = NULL;
        o->cur_set = NULL;
        o->set_start = NULL;
    }
    return 1;
}

/* after accel.c mapped the memory: write the fill pattern */
static void c_ready(u8 *vram)
{
    if (!solid)
        memset(vram + pattern, 0xFF, 8);
}

int cirrus_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    return p->vendor == 0x1013 && cirrus_bind(p->device, 0, a, o);
}

/* GD7548 hardware reference, 2.7 / 3.5.1 / 12.76: CR27 identifies the
 * chip, SR22[0] is the PCI strap, SR7[7:4] is the aperture's low nibble
 * (A23:A20). VBE supplies the upper bits, which depend on board wiring. */
int cirrus_vlb_identify(u32 *linear_segment)
{
    if (!(inb(0x3CC) & 1))
        return 0;
    u8 cr_index = inb(0x3D4);
    u8 id = cr_get(0x27);
    outb(0x3D4, cr_index);
    if ((id & 0xFC) != 0x38)
        return 0;
    u8 sr_index = inb(0x3C4);
    u8 lock = sr_get(0x06);
    sr(0x06, 0x12);
    u8 unlocked = sr_get(0x06);
    u8 bus = sr_get(0x22);
    u8 map = sr_get(0x07);
    sr(0x06, lock);
    outb(0x3C4, sr_index);
    if (unlocked != 0x12 || (bus & 1))
        return 0;
    *linear_segment = (u32)(map & 0xF0) << 16;
    return 1;
}

int cirrus_vlb_probe(u32 phys, struct w98rw_accel *a, struct accel_ops *o)
{
    u32 segment;
    if ((phys & 0xFFFFFu) || phys < (16u << 20) || vbe_vram_bytes() != (1u << 20) ||
        !cirrus_vlb_identify(&segment) || !segment || segment != (phys & 0xF00000u))
        return 0;
    u8 sr_index = inb(0x3C4);
    if (!cirrus_bind(0x0038, 1, a, o))
        return 0;
    outb(0x3C4, sr_index);
    strncpy_(a->name, "Cirrus Logic CL-GD7548 (VLB)", sizeof a->name);
    a->vendor = 0x1013;
    a->device = 0x0038;
    return 1;
}
