/* chiptest: the chip files of our 2D accelerator drivers that no emulator
 * in CI has (w32/gdi32/mach64.c, ct.c,
 * neomagic.c; and radeon.c's overlay, which QEMU's ATI card lacks), on the build machine, against a
 * model of the chip's blitter written from the same public register
 * descriptions: the registers a fill or a copy leaves behind are carried
 * out pixel by pixel in the order the chip walks them (so overlapping
 * copies show whether the driver chose the direction right), and the
 * memory must then be what the same drawing by the CPU gives, with
 * nothing touched outside the rectangles. It checks the driver's
 * arithmetic (offsets, pitches, coordinates, directions, the key), not
 * the chip: that is accel.c's check at start-up, on the laptops.
 * The hardware cursors too: random Windows cursors through cur_load, read
 * back from the image the way the chip reads it, pixel by pixel, and the
 * registers cur_load and cur_set leave (where the image is, the colours,
 * the position, shown or not). And the video overlays: random pictures,
 * places and scales through ovl_set, read back from the registers the way
 * the chip reads them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "chip/gdi.h"

int mach64_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int cirrus_vlb_identify(u32 *linear_segment);
int ct_vlb_identify(u32 *linear_base);
int cirrus_vlb_probe(u32 phys, struct w98rw_accel *a, struct accel_ops *o);
int cirrus_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int ct_vlb_probe(u32 phys, struct w98rw_accel *a, struct accel_ops *o);
int ct_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int neomagic_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int radeon_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);

#define VRAM (4u << 20)
static u8 vram[VRAM], ref[VRAM];
static u32 regs[4096];               /* the mapped registers */
static int radeon;                  /* chip_written is the Radeon's */
static u32 vram_bytes = VRAM, last_phys, map_count;

void *kdrv_map(u32 phys, u32 size, u32 cache)
{
    last_phys = phys;
    map_count++;
    (void)size; (void)cache;
    return regs;
}
u32 vbe_vram_bytes(void) { return vram_bytes; }
void vbe_set_vram_bytes(u32 n) { vram_bytes = n; }

static int fails;
#define EXPECT(c, ...) do { if (!(c)) { printf("chiptest: " __VA_ARGS__); printf("\n"); if (++fails > 5) exit(1); } } while (0)

/* the extension registers of C&T (index 3D6h, data 3D7h), the VGA
 * graphics controller's (3CEh, 3CFh) */
static u8 xr_index, xrs[256], gr_index, grs[256], sr_index, srs[256];
static u8 fr_index, frs[256], mr_index, mrs[256], cr_index, crs[256];   /* C&T */
static u8 dac_index, dac_n, dac_ext[256 * 3];   /* C&T: the DAC with XR80 bit 0 */
void outb(u16 p, u8 v)
{
    if (p == 0x3C8)
        dac_index = v, dac_n = 0;
    else if (p == 0x3C9) {
        EXPECT(xrs[0x80] & 1, "DAC written without XR80 bit 0");
        dac_ext[dac_index * 3 + dac_n] = v;
        if (++dac_n == 3)
            dac_n = 0, dac_index++;
    } else if (p == 0x3CE)
        gr_index = v;
    else if (p == 0x3CF)
        grs[gr_index] = v;
    else if (p == 0x3C4)
        sr_index = v;
    else if (p == 0x3C5)
        srs[sr_index] = v;
    else if (p == 0x3D0)
        fr_index = v;
    else if (p == 0x3D2)
        mr_index = v;
    else if (p == 0x3D3)
        mrs[mr_index] = v;
    else if (p == 0x3D4)
        cr_index = v;
    else if (p == 0x3D6)
        xr_index = v;
    else if (p == 0x3D7)
        xrs[xr_index] = v;
    else
        printf("chiptest: out %x\n", p), exit(1);
}
void outw(u16 p, u16 v)
{
    outb(p, v & 0xFF);
    outb(p + 1, v >> 8);
}
u8 inb(u16 p)
{
    if (p == 0x3CC)
        return 1;
    if (p == 0x3C4)
        return sr_index;
    if (p == 0x3C5)
        return srs[sr_index];
    if (p == 0x3D4)
        return cr_index;
    if (p == 0x3D6)
        return xr_index;
    if (p == 0x3D7)
        return xrs[xr_index];
    if (p == 0x3D1)
        return frs[fr_index];
    if (p == 0x3D3)
        return mrs[mr_index];
    if (p == 0x3D5)
        return crs[cr_index];
    if (p == 0x3CF)
        return grs[gr_index];
    printf("chiptest: in %x\n", p), exit(1);
}

static uint32_t seed = 4242;
static uint32_t rnd(uint32_t n)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 8) % n;
}

static u32 getpx(const u8 *m, u32 a, int bypp)
{
    u32 v = 0;
    for (int i = 0; i < bypp; i++)
        v |= (u32)m[a + i] << (8 * i);
    return v;
}

static void putpx(u8 *m, u32 a, int bypp, u32 v)
{
    for (int i = 0; i < bypp; i++)
        m[a + i] = (u8)(v >> (8 * i));
}


/* ------------------------------------------------- the Mach64 model */

static u32 m64(u32 off) { return regs[(0x400 + off) / 4]; }

static void mach64_run(void)
{
    static const int bypp_of[16] = { [2] = 1, [4] = 2, [6] = 4 };
    u32 pw = m64(0x2D0), dst_op = m64(0x100), src_op = m64(0x180), cntl = m64(0x130);
    int bypp = bypp_of[pw & 15];
    EXPECT(bypp && ((pw >> 8) & 15) == (pw & 15), "Mach64: pixel width %x", pw);
    if (!bypp)
        return;
    u32 dbase = (dst_op & 0xFFFFF) * 8, dpitch = (dst_op >> 22) * 8 * (u32)bypp;
    u32 sbase = (src_op & 0xFFFFF) * 8, spitch = (src_op >> 22) * 8 * (u32)bypp;
    int dx = (int)(m64(0x10C) >> 16), dy = (int)(m64(0x10C) & 0xFFFF);
    int sx = (int)(m64(0x18C) >> 16), sy = (int)(m64(0x18C) & 0xFFFF);
    int w = (int)(m64(0x118) >> 16), h = (int)(m64(0x118) & 0xFFFF);
    int xs = (cntl & 1) ? 1 : -1, ys = (cntl & 2) ? 1 : -1;
    u32 src = (m64(0x2D8) >> 8) & 7, cmp = m64(0x308), key = m64(0x300), mask = m64(0x304);
    EXPECT(src == 1 || src == 3, "Mach64: source %u", src);
    EXPECT(m64(0x2D4) == 0x00070003, "Mach64: mix %x", m64(0x2D4));
    EXPECT((cmp & 7) == 0 || cmp == 0x01000005u, "Mach64: compare %x", cmp);
    if (src == 3)
        EXPECT(m64(0x198) == m64(0x118), "Mach64: source size %x", m64(0x198));
    int right = (int)((m64(0x2A8) >> 16) & 0x1FFF), bottom = (int)((m64(0x2B4) >> 16) & 0x7FFF);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int x = dx + i * xs, y = dy + j * ys;
            EXPECT(x >= 0 && y >= 0 && x <= right && y <= bottom, "Mach64: (%d, %d) outside the scissors", x, y);
            u32 v = m64(0x2C4);
            if (src == 3) {
                int u = sx + i * xs, t = sy + j * ys;
                EXPECT(u >= 0 && t >= 0, "Mach64: source (%d, %d)", u, t);
                v = getpx(vram, sbase + (u32)t * spitch + (u32)u * (u32)bypp, bypp);
                if ((cmp & 7) == 5 && ((v ^ key) & mask & (bypp == 4 ? ~0u : (1u << (8 * bypp)) - 1)) == 0)
                    continue;
            }
            putpx(vram, dbase + (u32)y * dpitch + (u32)x * (u32)bypp, bypp, v);
        }
}

/* ------------------------------------------------ the C&T HiQV model */

static u32 br(int n) { return regs[n]; }

static void ct_run(void)
{
    u32 cmd = br(4), rop = cmd & 0xFF, xr20 = xrs[0x20];
    int bypp = (int)((xr20 >> 4) & 3) + 1;
    EXPECT(!(xr20 & 2) && bypp <= 3, "C&T: XR20 %x", xr20);
    EXPECT(br(3) == 0, "C&T: BR03 %x", br(3));
    EXPECT(!(cmd & ~0xC43FFu), "C&T: BR04 %x", cmd);
    u32 dpitch = br(0) >> 16, spitch = br(0) & 0xFFFF, src = br(6) & 0x7FFFFF, dst = br(7) & 0x7FFFFF;
    u32 h = br(8) >> 16, wb = br(8) & 0xFFFF;
    EXPECT(wb % (u32)bypp == 0, "C&T: %u bytes at %d bytes a pixel", wb, bypp);
    u32 mask = bypp == 3 ? 0xFFFFFF : bypp == 2 ? 0xFFFF : 0xFF;
    if (rop == 0xF0) {
        EXPECT((cmd & 0xC0000) == 0xC0000 && !(cmd & 0x4300), "C&T: fill %x", cmd);
        for (u32 j = 0; j < h; j++)
            for (u32 i = 0; i < wb; i += (u32)bypp)
                putpx(vram, dst + j * dpitch + i, bypp, br(2) & mask);
        return;
    }
    EXPECT(rop == 0xCC && !(cmd & 0xC0000), "C&T: ROP %x", cmd);
    int back = (cmd & 0x100) != 0, up = (cmd & 0x200) != 0, keyed = (cmd & 0x4000) != 0;
    EXPECT(!(keyed && back), "C&T: keyed right to left");
    /* right to left the addresses are of the last byte: walk the bytes */
    for (u32 j = 0; j < h; j++) {
        u32 s = up ? src - j * spitch : src + j * spitch, d = up ? dst - j * dpitch : dst + j * dpitch;
        if (back) {
            for (u32 i = 0; i < wb; i++)
                vram[d - i] = vram[s - i];
            continue;
        }
        for (u32 i = 0; i < wb; i += (u32)bypp) {
            u32 v = getpx(vram, s + i, bypp);
            if (!keyed || v != (br(1) & mask))
                putpx(vram, d + i, bypp, v);
        }
    }
}

/* ---------------------------------------------- the NeoMagic model */

static void neo_run(void)
{
    u32 stat = regs[0], cntl = regs[1], xp = regs[2], fg = regs[3], pitch = regs[5];
    int bypp = (int)(stat >> 24 & 3);
    EXPECT(grs[9] == 0x26, "NeoMagic: locked");
    EXPECT(bypp && !(stat & 0xFCFFFFFFu), "NeoMagic: BLTSTAT %x", stat);
    EXPECT((pitch >> 16) == (pitch & 0xFFFF), "NeoMagic: pitch %x", pitch);
    EXPECT((cntl & 0xFFFF0000u) == 0x800C0000u && !(cntl & ~0x800C001Fu), "NeoMagic: BLTCNTL %x", cntl);
    if (!bypp)
        return;
    pitch &= 0xFFFF;
    u32 src = regs[0x24 / 4], dst = regs[0x2C / 4], h = regs[0x30 / 4] >> 16, w = regs[0x30 / 4] & 0xFFFF;
    u32 mask = bypp == 3 ? 0xFFFFFF : bypp == 2 ? 0xFFFF : 0xFF;
    if (cntl & 8) {
        EXPECT(!(cntl & 0x17), "NeoMagic: fill %x", cntl);
        for (u32 j = 0; j < h; j++)
            for (u32 i = 0; i < w; i++)
                putpx(vram, dst + j * pitch + i * (u32)bypp, bypp, fg & mask);
        return;
    }
    int dec = (cntl & 0x13) != 0, keyed = (cntl & 4) != 0;
    EXPECT(!dec || (cntl & 0x13) == 0x13, "NeoMagic: directions %x", cntl);
    EXPECT(w <= 64, "NeoMagic: a copy %u pixels wide", w);
    for (u32 j = 0; j < h; j++)
        for (u32 i = 0; i < w; i++) {
            u32 o = dec ? (u32)bypp * i + pitch * j : 0, s = dec ? src - o : src + (u32)bypp * i + pitch * j;
            u32 d = dec ? dst - o : dst + (u32)bypp * i + pitch * j;
            u32 v = getpx(vram, s, bypp);
            if (!keyed || v != (xp & mask))
                putpx(vram, d, bypp, v);
        }
}

/* the NeoMagic engine starts on XYEXT */
void chip_written(u32 r)
{
    if (radeon) {                   /* the overlay's registers lock at once */
        if (r == 0x410)
            regs[0x410 / 4] = regs[0x410 / 4] & 1 ? 9 : 0;
        return;
    }
    if (r == 0x30)
        neo_run();
}

static void nothing(void) { }

/* ------------------------------------------------- the cursors */

/* what the chip shows for pixel (x, y) of its image: 0 colour 0, 1 colour
 * 1, 2 transparent, 3 the screen inverted */
static int bit(const u8 *p, int x) { return p[x / 8] >> (7 - x % 8) & 1; }
static int mach64_px(const u8 *img, int x, int y) { return img[y * 16 + x / 4] >> (2 * (x % 4)) & 3; }
static int andxor_px(const u8 *img, int x, int y)       /* C&T, Radeon: AND, XOR */
{
    int a = bit(img + y * 16, x), b = bit(img + y * 16 + 8, x);
    return a ? 2 + b : b;
}
static int neo_px(const u8 *img, int x, int y)
{
    int a = bit(img + y * 16, x), b = bit(img + y * 16 + 8, x);
    return b ? !a : 2 + a;
}

static void cursor(const char *chip, struct accel_ops *o, int (*px)(const u8 *, int, int), u32 (*where)(void),
                   void (*state)(int *x, int *y, int *shown))
{
    EXPECT(o->cur_load && o->cur_set, "%s: no hardware cursor", chip);
    if (!o->cur_load)
        return;
    EXPECT(o->cur_off >= 65536 && o->cur_off + 1024 <= VRAM && !(o->cur_off & 1023), "%s: the cursor at %x", chip,
           o->cur_off);
    for (int n = 0; n < 50; n++) {
        u8 andm[128], xorm[128];
        for (int i = 0; i < 128; i++)
            andm[i] = (u8)rnd(256), xorm[i] = (u8)rnd(256);
        memset(vram, 0x5A, VRAM);
        o->cur_load(vram + o->cur_off, andm, xorm);
        for (u32 i = 0; i < VRAM; i++)
            if (vram[i] != 0x5A && (i < o->cur_off || i >= o->cur_off + 1024)) {
                EXPECT(0, "%s: the cursor's image wrote byte %x", chip, i);
                break;
            }
        EXPECT(where() == o->cur_off, "%s: the chip looks for the image at %x, it is at %x", chip, where(), o->cur_off);
        int bad = 0;
        for (int y = 0; y < 64 && !bad; y++)
            for (int x = 0; x < 64; x++) {
                int want = 2;
                if (x < 32 && y < 32)
                    want = bit(andm + y * 4, x) ? 2 + bit(xorm + y * 4, x) : bit(xorm + y * 4, x);
                int got = px(vram + o->cur_off, x, y);
                if (got != want) {
                    EXPECT(0, "%s: cursor pixel (%d, %d) is %d, want %d", chip, x, y, got, want);
                    bad = 1;
                    break;
                }
            }
        int x = (int)rnd(1600), y = (int)rnd(1200), on = (int)rnd(2), gx, gy, gon;
        EXPECT(o->cur_set(x, y, on), "%s: cur_set refused", chip);
        state(&gx, &gy, &gon);
        EXPECT(gx == x && gy == y && gon == on, "%s: cursor at (%d, %d) shown %d, want (%d, %d) %d", chip, gx, gy, gon,
               x, y, on);
    }
    printf("chiptest: %s: 50 cursors\n", chip);
}

static u32 mach64_where(void) { return m64(0x068) * 8; }
static void mach64_state(int *x, int *y, int *on)
{
    EXPECT(m64(0x060) == 0 && m64(0x064) >> 8 == 0xFFFFFF && (m64(0x064) & 0xFF) == 0xFF && m64(0x070) == 0,
           "Mach64: cursor colours %x %x, offset %x", m64(0x060), m64(0x064), m64(0x070));
    *x = (int)(m64(0x06C) & 0x7FF); *y = (int)(m64(0x06C) >> 16 & 0x7FF); *on = (m64(0x0D0) & 0x80) != 0;
}
static u32 ct_where(void) { return (u32)xrs[0xA2] << 8 | (u32)xrs[0xA3] << 16; }
static void ct_state(int *x, int *y, int *on)
{
    EXPECT(!(xrs[0x80] & 1), "C&T: XR80 left at %x", xrs[0x80]);
    for (int i = 0; i < 6; i++)
        EXPECT(dac_ext[4 * 3 + i] == (i < 3 ? 0 : 0x3F), "C&T: cursor colour byte %d is %x", i, dac_ext[4 * 3 + i]);
    *x = xrs[0xA4] | (xrs[0xA5] & 7) << 8; *y = xrs[0xA6] | (xrs[0xA7] & 7) << 8;
    u8 m = xrs[0xA0] & 7;
    EXPECT(m == 0 || m == 5, "C&T: XRA0 %x", xrs[0xA0]);
    *on = m == 5;
}
#define NEO(r) regs[(r) / 4]
static u32 neo_where(void) { return ((NEO(0x1014) >> 8 & 0xF) | (NEO(0x1014) & 0xFF) << 4) << 10; }
static void neo_state(int *x, int *y, int *on)
{
    EXPECT(NEO(0x100C) == 0 && NEO(0x1010) == 0xFFFFFF, "NeoMagic: cursor colours %x %x", NEO(0x100C), NEO(0x1010));
    *x = (int)NEO(0x1004); *y = (int)NEO(0x1008); *on = NEO(0x1000) & 1;
}

/* ---------------------------------------------------------- the test */

#define PITCH 1536u
/* ------------------------------------------------- the overlays */

/* what the chip shows, read back from its registers; sw, sh -1 when the
 * chip takes no source size (it follows from the scale) */
struct seen {
    int on, sw, sh, dx, dy, dw, dh, keyed;
    u32 off, pitch, fourcc, h, v, key;
    u32 tolh, tolv;                 /* how far the scales may be off (coarser registers) */
};
static u32 dist(u32 a, u32 b) { return a > b ? a - b : b - a; }

static void overlay(const char *chip, const struct w98rw_accel *a, struct accel_ops *o, void (*state)(struct seen *, int bpp))
{
    EXPECT(o->ovl_set && a->ovl_nfourcc && a->ovl_max_w, "%s: no overlay", chip);
    if (!o->ovl_set)
        return;
    static const int bpps[3] = { 15, 16, 32 };
    int n = 0;
    for (int i = 0; i < 200; i++) {
        struct w98rw_ovl v;
        memset(&v, 0, sizeof v);
        v.bpp = bpps[rnd(3)];
        v.fourcc = a->ovl_fourcc[rnd(a->ovl_nfourcc)];
        v.sw = 2 + (int)rnd(a->ovl_max_w - 1);
        v.sh = 1 + (int)rnd(480);
        /* screen pixels per 1000 source pixels within the chip's limits */
        u32 sx = a->ovl_min_stretch + rnd(4000 - a->ovl_min_stretch), sy = a->ovl_min_stretch + rnd(4000 - a->ovl_min_stretch);
        v.dw = (int)((u32)v.sw * sx / 1000);
        v.dh = (int)((u32)v.sh * sy / 1000);
        if (v.dw < v.sw * (int)a->ovl_min_stretch / 1000 + 1 || v.dh < 1 || v.dw > 1600 || v.dh > 1200)
            continue;
        v.dx = (int)rnd(1600 - (u32)v.dw + 1);
        v.dy = (int)rnd(1200 - (u32)v.dh + 1);
        v.hscale = (u32)(((u64)v.sw << 16) / (u32)v.dw);
        v.vscale = (u32)(((u64)v.sh << 16) / (u32)v.dh);
        if (a->ovl_min_stretch >= 1000 && (v.hscale > 0x10000 || v.vscale > 0x10000))
            continue;
        v.pitch = ((u32)v.sw * 2 + 15 + rnd(4) * 16) & ~15u;
        v.off = (rnd(VRAM / 2) & ~(a->ovl_align ? a->ovl_align - 1 : 1));
        v.flags = (a->ovl_nokey && rnd(2)) ? 0 : W98RW_OVL_KEY;
        v.key = rnd(0xFFFFFF) & (v.bpp == 32 ? 0xFFFFFF : v.bpp == 16 ? 0xFFFF : 0x7FFF);
        EXPECT(o->ovl_set(&v), "%s: overlay %dx%d to %d,%d %dx%d at %d bpp refused", chip, v.sw, v.sh, v.dx, v.dy,
               v.dw, v.dh, v.bpp);
        struct seen s;
        memset(&s, 0, sizeof s);
        state(&s, v.bpp);
        EXPECT(s.on && s.off == v.off && s.pitch == v.pitch && s.fourcc == v.fourcc, "%s: overlay on %d at %x pitch %u %08x, want %x %u %08x",
               chip, s.on, s.off, s.pitch, s.fourcc, v.off, v.pitch, v.fourcc);
        EXPECT(s.dx == v.dx && s.dy == v.dy && s.dw == v.dw && s.dh == v.dh, "%s: overlay at %d,%d %dx%d, want %d,%d %dx%d",
               chip, s.dx, s.dy, s.dw, s.dh, v.dx, v.dy, v.dw, v.dh);
        EXPECT(s.sw < 0 || (s.sw == v.sw && s.sh == v.sh), "%s: overlay source %dx%d, want %dx%d", chip, s.sw, s.sh, v.sw, v.sh);
        EXPECT(dist(s.h, v.hscale >> 4) <= s.tolh && dist(s.v, v.vscale >> 4) <= s.tolv, "%s: overlay scale %x %x, want %x %x",
               chip, s.h, s.v, v.hscale >> 4, v.vscale >> 4);
        EXPECT(s.keyed == !!(v.flags & W98RW_OVL_KEY) && (!s.keyed || s.key == v.key), "%s: overlay key %d %x, want %d %x",
               chip, s.keyed, s.key, !!(v.flags & W98RW_OVL_KEY), v.key);
        n++;
    }
    EXPECT(o->ovl_set(NULL), "%s: overlay not hidden", chip);
    struct seen s;
    memset(&s, 0, sizeof s);
    state(&s, 16);
    EXPECT(!s.on, "%s: overlay still shown", chip);
    printf("chiptest: %s: %d overlays\n", chip, n);
}

#define B1(i) regs[(i) - 0x100]         /* Mach64 block 1 */
static void mach64_ovl(struct seen *s, int bpp)
{
    int ecp = ((u8 *)regs)[0x492] >> 4 & 3;
    EXPECT(((u8 *)regs)[0x491] == 5 << 2, "Mach64: PLL register %d read", ((u8 *)regs)[0x491] >> 2);
    u32 mask = (1u << (bpp == 32 ? 24 : bpp)) - 1;
    s->on = B1(0x109) == 0xC0000001u;
    s->dx = (int)(B1(0x100) >> 16 & 0x7FF); s->dy = (int)(B1(0x100) & 0x7FF);
    s->dw = (int)(B1(0x101) >> 16 & 0x7FF) + 1 - s->dx; s->dh = (int)(B1(0x101) & 0x7FF) + 1 - s->dy;
    s->h = (B1(0x108) >> 16) >> ecp; s->v = B1(0x108) & 0xFFFF;
    s->sw = (int)(B1(0x10A) >> 16); s->sh = (int)(B1(0x10A) & 0xFFFF);
    s->off = B1(0x10D); s->pitch = B1(0x10F) * 2;
    s->fourcc = (B1(0x112) >> 16 & 15) == 0xC ? W98RW_FOURCC_UYVY : (B1(0x112) >> 16 & 15) == 0xB ? W98RW_FOURCC_YUY2 : 0;
    s->keyed = (B1(0x106) & 0x170) == 0x50;
    EXPECT(s->keyed || (B1(0x106) & 0x170) == 0x10, "Mach64: overlay key control %x", B1(0x106));
    EXPECT(B1(0x105) == mask, "Mach64: overlay key mask %x at %d bpp", B1(0x105), bpp);
    s->key = B1(0x104);
    if (s->on)
        EXPECT(B1(0x100) >> 31, "Mach64: overlay start not locked");
}

static void neo_ovl(struct seen *s, int bpp)
{
    s->on = grs[0xB0] == 0x03 && grs[0xBC] == 0x2E;
    EXPECT(grs[0xB0] == 0x03 || grs[0xB0] == 0x02, "NeoMagic: GRB0 %x", grs[0xB0]);
    EXPECT(srs[0x08] == 0xA0, "NeoMagic: SR08 %x", srs[0x08]);
    s->dx = grs[0xB2] | (grs[0xB1] & 0x0F) << 8;
    s->dw = (grs[0xB3] | (grs[0xB1] & 0xF0) << 4) + 1 - s->dx;
    s->dy = grs[0xB5] | (grs[0xB4] & 0x0F) << 8;
    s->dh = (grs[0xB6] | (grs[0xB4] & 0xF0) << 4) + 1 - s->dy;
    s->off = (u32)grs[0xB7] << 16 | (u32)grs[0xB8] << 8 | grs[0xB9];
    s->pitch = (u32)grs[0xBA] << 8 | grs[0xBB];
    s->h = (u32)grs[0xC0] << 8 | grs[0xC1];
    s->v = (u32)grs[0xC2] << 8 | grs[0xC3];
    s->sw = s->sh = -1;
    s->fourcc = W98RW_FOURCC_YUY2;
    s->keyed = 1;
    u32 r = grs[0xC5], g = grs[0xC6], b = grs[0xC7];
    s->key = bpp == 15 ? r << 10 | g << 5 | b : bpp == 16 ? r << 11 | g << 5 | b : r << 16 | g << 8 | b;
}

/* the panel's timing as the 65550 test sets it: the overlay's (0, 0) at
 * x 151, y 234 */
#define CT_SKX 151
#define CT_SKY 234
static int ct_edge(int lo) { return mrs[lo] | (mrs[lo + 1] & 7) << 8; }
static void ct_ovl(struct seen *s, int bpp)
{
    s->on = (mrs[0x3C] & 7) == 7 && (xrs[0xD0] & 0x10);
    EXPECT((mrs[0x3C] & 6) == 6 || !(mrs[0x3C] & 1), "C&T: MR3C %x", mrs[0x3C]);
    s->off = mrs[0x22] | (u32)mrs[0x23] << 8 | (u32)mrs[0x24] << 16;
    EXPECT(s->off == (mrs[0x25] | (u32)mrs[0x26] << 8 | (u32)mrs[0x27] << 16), "C&T: the two buffers differ");
    s->pitch = (mrs[0x28] + 1u) * 8;
    EXPECT(mrs[0x34] == mrs[0x28], "C&T: MR34 %x MR28 %x", mrs[0x34], mrs[0x28]);
    s->dx = ct_edge(0x2A) - CT_SKX; s->dw = ct_edge(0x2C) - CT_SKX + 1 - s->dx;
    s->dy = ct_edge(0x2E) - CT_SKY; s->dh = ct_edge(0x30) - CT_SKY + 1 - s->dy;
    s->sw = s->sh = -1;
    s->fourcc = (mrs[0x1F] & 0x0B) == 0 ? W98RW_FOURCC_YUY2 : 0;
    s->h = (mrs[0x1E] & 4) ? (u32)mrs[0x32] << 4 : 0x1000;
    s->v = (mrs[0x1E] & 8) ? (u32)mrs[0x33] << 4 : 0x1000;
    EXPECT(!!(mrs[0x1E] & 4) == !!(mrs[0x1F] & 0x20) && !!(mrs[0x1E] & 8) == !!(mrs[0x1F] & 0x80),
           "C&T: zoom %x interpolation %x", mrs[0x1E], mrs[0x1F]);
    s->tolh = 16;
    s->tolv = 64;
    s->keyed = 1;
    u32 r = mrs[0x3D], g = mrs[0x3E], b = mrs[0x3F];
    if (bpp == 15) {
        s->key = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        EXPECT(!s->on || (mrs[0x40] == 7 && mrs[0x41] == 7 && mrs[0x42] == 7), "C&T: key masks");
    } else if (bpp == 16) {
        s->key = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        EXPECT(!s->on || (mrs[0x40] == 7 && mrs[0x41] == 3 && mrs[0x42] == 7), "C&T: key masks");
    } else {
        s->key = r << 16 | g << 8 | b;
        EXPECT(!s->on || (!mrs[0x40] && !mrs[0x41] && !mrs[0x42]), "C&T: key masks");
    }
}

/* the Radeon M6 with its memory at E000_0000h, ECP divider 1 */
#define RAD(r) regs[(r) / 4]
static void radeon_ovl(struct seen *s, int bpp)
{
    s->on = (RAD(0x420) & 0xC0000000u) == 0x40000000u;
    EXPECT(!s->on || ((u8 *)regs)[0x08] == 0x08, "Radeon: PLL register %x read", ((u8 *)regs)[0x08]);
    EXPECT(!RAD(0x410), "Radeon: overlay registers left locked");
    u32 sc = RAD(0x420);
    if (s->on)
        EXPECT((sc & 0x01FFF0FFu) == 0x017F9000u, "Radeon: OV0_SCALE_CNTL %x", sc);
    s->fourcc = (sc >> 8 & 15) == 0xB ? W98RW_FOURCC_YUY2 : (sc >> 8 & 15) == 0xC ? W98RW_FOURCC_UYVY : 0;
    s->dx = (int)(RAD(0x400) & 0xFFF) - 8; s->dy = (int)(RAD(0x400) >> 16 & 0xFFF);
    s->dw = (int)(RAD(0x404) & 0xFFF) - 8 - s->dx; s->dh = (int)(RAD(0x404) >> 16 & 0xFFF) - s->dy;
    u32 left = RAD(0x494) >> 16 & 0xFFF;
    s->sw = (int)(RAD(0x494) & 0xFFF) + 1 - (int)left;
    s->sh = (int)(RAD(0x430) >> 16 & 0xFFF) + 1;
    u32 base = RAD(0x43C), fb = (RAD(0x148) & 0xFFFF) << 16;
    s->off = RAD(0x440) + base - fb + left * 2;
    EXPECT(!(RAD(0x440) & 15) && left < 8, "Radeon: overlay buffer %x, from pixel %u", RAD(0x440), left);
    for (int i = 1; i < 6; i++)
        EXPECT(RAD(0x440 + 4 * i) == RAD(0x440), "Radeon: overlay buffer %d %x, not %x", i, RAD(0x440 + 4 * i), RAD(0x440));
    s->pitch = RAD(0x460);
    EXPECT(RAD(0x464) == RAD(0x460), "Radeon: pitches %x %x", RAD(0x460), RAD(0x464));
    u32 luv = RAD(0x498) >> 16;
    EXPECT(luv == left / 2 && (RAD(0x498) & 0xFFF) + 1 - luv == ((u32)s->sw + 1) / 2 && RAD(0x49C) == RAD(0x498),
           "Radeon: chroma %x %x for %d pixels from %u", RAD(0x498), RAD(0x49C), s->sw, left);
    /* the step per screen pixel: H_INC from the ECP clock, times the pixels skipped */
    u32 step = RAD(0x484) & 7, hinc = RAD(0x480) & 0xFFFF;
    EXPECT(step >= 1 && RAD(0x484) >> 8 == step && hinc < 0x2000 && (RAD(0x480) >> 16) == hinc >> 1,
           "Radeon: OV0_STEP_BY %x OV0_H_INC %x", RAD(0x484), RAD(0x480));
    s->h = (hinc << (step - 1)) >> 1;
    s->v = RAD(0x424) >> 8;
    s->tolh = 1u << step;
    s->tolv = 1;
    u32 kc = RAD(0x4F4) & 0x133;
    s->keyed = kc == 0x20;
    EXPECT(s->keyed || kc == 0x10, "Radeon: OV0_KEY_CNTL %x", RAD(0x4F4));
    u32 lo = RAD(0x4EC), r = lo >> 16 & 255, g = lo >> 8 & 255, b = lo & 255;
    EXPECT(RAD(0x4F0) == (0xFF000000u | lo), "Radeon: key %x to %x", lo, RAD(0x4F0));
    if (bpp == 15) {
        s->key = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        EXPECT(!(lo & 0x070707), "Radeon: key %x at 15 bpp", lo);
    } else if (bpp == 16) {
        s->key = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        EXPECT(!(lo & 0x070307), "Radeon: key %x at 16 bpp", lo);
    } else
        s->key = lo;
}

static void run(const char *chip, struct accel_ops *o, const struct w98rw_accel *a, void (*exec)(void))
{
    u32 base = a->vram_size <= (1u << 20) ? 0 : 0x100000;
    int done[3] = { 0 };
    for (int bypp = 1; bypp <= 4; bypp++) {
        u32 bit = 1u << bypp, mask = bypp == 4 ? ~0u : (1u << (8 * bypp)) - 1;
        for (u32 i = 0; i < VRAM; i++)
            vram[i] = ref[i] = (u8)rnd(256);
        for (int op = 0; op < 3000; op++) {
            int maxw = 1400 / bypp, w = 1 + (int)rnd(rnd(3) ? 40 : (u32)maxw), h = 1 + (int)rnd(rnd(3) ? 8 : 200);
            int x = (int)rnd((u32)(maxw - w + 1)), y = 4 + (int)rnd((u32)(300 - h));
            /* the pitch varies too: the screen's, or a surface's of its own */
            u32 pitch = rnd(2) ? PITCH : (u32)((w * bypp + 63) & ~63) + 64 * rnd(4);
            if ((u32)((x + w) * bypp) > pitch)
                x = 0;
            u32 d = base + (u32)y * pitch + (u32)(x * bypp);
            int kind = (int)rnd(3);
            if (kind == 0) {
                u32 c = (u32)rnd(0x1000000) * 0x101u & mask;
                if (!(a->fill_bpp & bit) || !o->fill(d, pitch, bypp, w, h, c))
                    continue;
                exec();
                for (int j = 0; j < h; j++)
                    for (int i = 0; i < w; i++)
                        putpx(ref, d + (u32)j * pitch + (u32)(i * bypp), bypp, c);
                done[0]++;
            } else {
                int key = kind == 2 && (a->srckey_bpp & bit);
                int sx = x + (int)rnd(17) - 8, sy = y + (int)rnd(17) - 8;
                if (!rnd(3)) {
                    sx = (int)rnd((u32)(maxw - w + 1));
                    sy = 4 + (int)rnd((u32)(300 - h));
                }
                if (sx < 0 || sy < 0 || (u32)((sx + w) * bypp) > pitch)
                    continue;
                u32 s = base + (u32)sy * pitch + (u32)(sx * bypp);
                if (key && sx < x + w && x < sx + w && sy < y + h && y < sy + h)
                    continue;
                u32 k = getpx(ref, s, bypp);
                static u8 tmp[1 << 20];
                for (int j = 0; j < h; j++)
                    memcpy(tmp + j * w * bypp, ref + s + (u32)j * pitch, (size_t)(w * bypp));
                if (!(a->copy_bpp & bit) || !o->copy(d, pitch, s, pitch, bypp, w, h, key ? W98RW_ACCEL_SRCKEY : 0, k))
                    continue;
                exec();
                for (int j = 0; j < h; j++)
                    for (int i = 0; i < w; i++) {
                        u32 v = getpx(tmp, (u32)((j * w + i) * bypp), bypp);
                        if (!key || v != k)
                            putpx(ref, d + (u32)j * pitch + (u32)(i * bypp), bypp, v);
                    }
                done[key ? 2 : 1]++;
            }
            if (memcmp(vram, ref, VRAM)) {
                u32 i = 0;
                while (vram[i] == ref[i])
                    i++;
                EXPECT(0, "%s: %d bpp, operation %d (%s %dx%d, pitch %u): byte %x is %02x, want %02x", chip,
                       bypp * 8, op, kind == 0 ? "fill" : kind == 2 ? "keyed copy" : "copy", w, h, pitch, i,
                       vram[i], ref[i]);
                memcpy(vram, ref, VRAM);
            }
        }
    }
    printf("chiptest: %s: %d fills, %d copies, %d keyed copies\n", chip, done[0], done[1], done[2]);
    EXPECT(done[0] > 1000 && done[1] > 1000 && done[2] > 200, "%s: too few blits", chip);
}

int main(void)
{
    struct w98rw_accel a;
    struct accel_ops o;
    struct pci_dev p = { .vendor = 0x1002, .device = 0x4C4D, .bar = { 0xE0000008u, 0, 0xEFFFF000u } };
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    if (!mach64_probe(&p, &a, &o)) {
        printf("chiptest: mach64_probe failed\n");
        return 1;
    }
    regs[(0x400 + 0x310) / 4] = 0;   /* FIFO empty, engine idle */
    run(a.name, &o, &a, mach64_run);
    cursor(a.name, &o, mach64_px, mach64_where, mach64_state);
    ((u8 *)regs)[0x492] = 1 << 4;       /* PLL_VCLK_CNTL: ECP_DIV 1 */
    overlay(a.name, &a, &o, mach64_ovl);

    /* the 65550 of the Libretto 70CT, its BitBLT engine left at 16 bpp */
    struct pci_dev c = { .vendor = 0x102C, .device = 0x00E0, .bar = { 0xE0000000u } };
    memset(regs, 0, sizeof regs);
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    xrs[0x20] = 0x10;
    xrs[0x04] = 0x02;               /* not the first 65550s: zoom in 1/256 */
    if (!ct_probe(&c, &a, &o)) {
        printf("chiptest: ct_probe failed\n");
        return 1;
    }
    run(a.name, &o, &a, ct_run);
    cursor(a.name, &o, andxor_px, ct_where, ct_state);
    /* a flat panel (FR01 = 2) with timings that put the overlay's (0, 0)
     * at CT_SKX, CT_SKY; the overlay bits the driver must keep */
    frs[0x01] = 2; frs[0x20] = 0x4F; frs[0x23] = 0x5F;
    frs[0x31] = 0x20; frs[0x32] = 0x02; frs[0x33] = 0x0C; frs[0x35] = 0x10; frs[0x36] = 0x02;
    mrs[0x1E] = 0xE0; mrs[0x1F] = 0x14; mrs[0x2B] = mrs[0x2D] = mrs[0x2F] = mrs[0x31] = 0xA8;
    overlay(a.name, &a, &o, ct_ovl);
    EXPECT((mrs[0x1E] & 0xE0) == 0xE0 && (mrs[0x1F] & 0x14) == 0x14 && (mrs[0x2B] & 0xF8) == 0xA8 &&
           (mrs[0x31] & 0xF8) == 0xA8, "C&T: reserved overlay bits changed");

    /* The same engine on VLB, with a BIOS-provided 1 MiB framebuffer. */
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    xrs[0] = 0x2C; xrs[1] = 0x10; xrs[2] = 0xE4; xrs[3] = 0;
    xrs[5] = 0x80; xrs[6] = 0x04;
    xrs[8] = 0; xrs[0x0A] = 0x02; xr_index = 0x42;
    u32 before = map_count;
    EXPECT(!ct_vlb_probe(0x04800000u, &a, &o), "C&T VLB: wrong VRAM size accepted");
    vram_bytes = 1u << 20;
    EXPECT(!ct_vlb_probe(0x04000000u, &a, &o), "C&T VLB: wrong aperture accepted");
    xrs[8] = 1;
    EXPECT(!ct_vlb_probe(0x04800000u, &a, &o), "C&T VLB: PCI accepted");
    xrs[8] = 0; xrs[0x0A] = 0;
    u32 addr = ~0u;
    EXPECT(ct_vlb_identify(&addr) && addr == 0, "C&T VLB: banked chip not identified");
    EXPECT(!ct_vlb_probe(0x04800000u, &a, &o), "C&T VLB: banked mode accepted");
    xrs[0x0A] = 0x02; xrs[2] = 0xFF;
    EXPECT(!ct_vlb_probe(0x04800000u, &a, &o), "C&T VLB: unknown ID accepted");
    EXPECT(map_count == before && xr_index == 0x42, "C&T VLB: rejected probe mapped MMIO or changed index");
    xrs[2] = 0xE4;
    if (ct_vlb_probe(0x04800000u, &a, &o)) {
        EXPECT(last_phys == 0x04C00000u && xr_index == 0x42, "C&T VLB: MMIO address or index");
        EXPECT(a.vram_size == (1u << 20) && !o.cur_load && !o.ovl_set,
               "C&T VLB: must expose only BitBLT");
        u32 saved_seed = seed;
        run(a.name, &o, &a, ct_run);
        seed = saved_seed;
    } else {
        EXPECT(0, "C&T VLB: matching chip rejected");
    }
    vram_bytes = VRAM;

    /* The legacy Cirrus path must verify ID, bus, and linear decode
     * before unlocking/resetting the blitter permanently. */
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    vram_bytes = 1u << 20;
    crs[0x27] = 0x3A; srs[0x22] = 1; srs[0x07] = 0x41;
    cr_index = 0x18; sr_index = 0x02; srs[0x06] = 0x0F; grs[0x31] = 0x80;
    EXPECT(!cirrus_vlb_probe(0x02400000u, &a, &o), "Cirrus VLB: PCI accepted");
    srs[0x22] = 0;
    EXPECT(!cirrus_vlb_probe(0x02500000u, &a, &o), "Cirrus VLB: wrong aperture accepted");
    srs[0x07] = 1;
    EXPECT(cirrus_vlb_identify(&addr) && addr == 0, "Cirrus VLB: banked chip not identified");
    EXPECT(!cirrus_vlb_probe(0x02000000u, &a, &o), "Cirrus VLB: banked mode accepted");
    srs[0x07] = 0x41; crs[0x27] = 0xFF;
    EXPECT(!cirrus_vlb_probe(0x02400000u, &a, &o), "Cirrus VLB: unknown ID accepted");
    EXPECT(cr_index == 0x18 && sr_index == 0x02 && srs[0x06] == 0x0F && grs[0x31] == 0x80,
           "Cirrus VLB: rejected probe changed state");
    crs[0x27] = 0x3A;
    EXPECT(cirrus_vlb_probe(0x02400000u, &a, &o) && o.copy && !o.fill && !o.cur_load &&
           !o.set_start && a.vram_size == (1u << 20) && vram_bytes == (1u << 20),
           "Cirrus VLB: copy-only driver did not bind");
    /* text: bits in the video memory, 11 x 3 pixels of 16 bits; then only the ones, 8 bits */
    u8 saved_grs[sizeof grs];
    memcpy(saved_grs, grs, sizeof grs);
    grs[0x31] = 0;
    EXPECT(o.expand_bpp == 6 && o.expand(0x12345, 1280, 2, 11, 3, 0xFF000, 0xA5C3, 0x2211, 0) && grs[0x30] == 0x90 &&
           grs[0x01] == 0xC3 && grs[0x11] == 0xA5 && grs[0x00] == 0x11 && grs[0x10] == 0x22 && grs[0x20] == 21 &&
           grs[0x22] == 2 && grs[0x25] == 5 && grs[0x26] == 2 && grs[0x28] == 0x45 && grs[0x2A] == 1 &&
           grs[0x2D] == 0xF0 && grs[0x2E] == 0x0F && grs[0x32] == 0x0D && grs[0x31] == 2, "Cirrus: text registers");
    grs[0x31] = 0;
    EXPECT(o.expand(0, 640, 1, 8, 1, 0xFF000, 0x0F, 0, 1) && grs[0x30] == 0x88 && grs[0x01] == 0x0F &&
           grs[0x00] == 0xF0 && grs[0x34] == 0xF0 && grs[0x35] == 0xF0 && !grs[0x38] && !grs[0x39],
           "Cirrus: text without its background");
    memcpy(grs, saved_grs, sizeof grs);
    struct pci_dev cl = { .vendor = 0x1013, .device = 0x0038 };
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    EXPECT(cirrus_probe(&cl, &a, &o) && o.copy && o.fill && o.cur_load && o.set_start,
           "Cirrus PCI: full driver did not bind");
    vram_bytes = VRAM;

    /* the NM2200 of the VAIO PCG-C1X */
    struct pci_dev n = { .vendor = 0x10C8, .device = 0x0005, .bar = { 0xE0000000u, 0xE1000000u } };
    memset(regs, 0, sizeof regs);
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    if (!neomagic_probe(&n, &a, &o)) {
        printf("chiptest: neomagic_probe failed\n");
        return 1;
    }
    run(a.name, &o, &a, nothing);
    cursor(a.name, &o, neo_px, neo_where, neo_state);
    overlay(a.name, &a, &o, neo_ovl);
    grs[0x25] = 0xC6;               /* a stretched panel: GDI draws the cursor, no overlay */
    EXPECT(!o.cur_set(10, 10, 1) && !(NEO(0x1000) & 1), "NeoMagic: cursor shown on a stretched panel");
    struct w98rw_ovl nv = { 0, 1024, W98RW_FOURCC_YUY2, 64, 32, 10, 10, 64, 32, 0x10000, 0x10000, W98RW_OVL_KEY, 0, 16 };
    EXPECT(!o.ovl_set(&nv) && grs[0xB0] == 0x02, "NeoMagic: overlay shown on a stretched panel");
    grs[0x25] = 0;

    /* the M6 of the VAIO C1MW: the overlay only (QEMU runs its blitter
     * and cursor); the scaler set up once, the PLL read on each show */
    struct pci_dev rp = { .vendor = 0x1002, .device = 0x4C59, .bar = { 0xE0000008u, 0, 0xEFFFF000u } };
    memset(regs, 0, sizeof regs);
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    radeon = 1;
    RAD(0x0E40) = 0x40;             /* RBBM_STATUS: 64 FIFO entries free */
    RAD(0x0148) = 0xE3FFE000u;      /* MC_FB_LOCATION: 64 MiB at E000_0000h */
    RAD(0x000C) = 1 << 8;           /* the PLL's VCLK_ECP_CNTL: ECP_DIV 1 */
    if (!radeon_probe(&rp, &a, &o)) {
        printf("chiptest: radeon_probe failed\n");
        return 1;
    }
    overlay(a.name, &a, &o, radeon_ovl);
    EXPECT(RAD(0x0D20) == 0x12A20000u && RAD(0x0D54) == 0x01000100u, "Radeon: YUV matrix %x, gamma %x",
           RAD(0x0D20), RAD(0x0D54));
    /* a double-scanned mode: twice the rows */
    RAD(0x0050) = 1;
    struct w98rw_ovl rv = { 0x1000, 640, W98RW_FOURCC_YUY2, 320, 200, 0, 10, 320, 190, 0x10000, 0x10DE5, W98RW_OVL_KEY, 0, 16 };
    EXPECT(o.ovl_set(&rv) && (RAD(0x400) >> 16) == 20 && (RAD(0x404) >> 16) == 400 && RAD(0x424) == 0x10DE5u << 3,
           "Radeon: double scan %x %x %x", RAD(0x400), RAD(0x404), RAD(0x424));
    o.ovl_set(NULL);
    radeon = 0;
    if (fails)
        return 1;
    printf("chiptest: PASS\n");
    return 0;
}
