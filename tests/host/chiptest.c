/* chiptest: the chip files of our 2D accelerator drivers that no emulator
 * in CI has (w32/gdi32/mach64.c, ct.c,
 * neomagic.c), on the build machine, against a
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
 * the position, shown or not).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "chip/gdi.h"

int mach64_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int ct_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int neomagic_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);

#define VRAM (4u << 20)
static u8 vram[VRAM], ref[VRAM];
static u32 regs[2048];               /* the mapped registers */
static u32 vram_bytes = VRAM;

void *kdrv_map(u32 phys, u32 size, u32 cache)
{
    (void)phys; (void)size; (void)cache;
    return regs;
}
u32 vbe_vram_bytes(void) { return vram_bytes; }
void vbe_set_vram_bytes(u32 n) { vram_bytes = n; }

static int fails;
#define EXPECT(c, ...) do { if (!(c)) { printf("chiptest: " __VA_ARGS__); printf("\n"); if (++fails > 5) exit(1); } } while (0)

/* the extension registers of C&T (index 3D6h, data 3D7h), the VGA
 * graphics controller's (3CEh, 3CFh) */
static u8 xr_index, xrs[256], gr_index, grs[256];
static u8 dac_index, dac_n, dac_ext[256 * 3];   /* C&T: the DAC with XR80 bit 0 */
void outb_(u16 p, u8 v)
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
    else if (p == 0x3D6)
        xr_index = v;
    else if (p == 0x3D7)
        xrs[xr_index] = v;
    else
        printf("chiptest: out %x\n", p), exit(1);
}
u8 inb_(u16 p)
{
    if (p == 0x3D7)
        return xrs[xr_index];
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
static void run(const char *chip, struct accel_ops *o, const struct w98rw_accel *a, void (*exec)(void))
{
    u32 base = 0x100000;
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

    /* the 65550 of the Libretto 70CT, its BitBLT engine left at 16 bpp */
    struct pci_dev c = { .vendor = 0x102C, .device = 0x00E0, .bar = { 0xE0000000u } };
    memset(regs, 0, sizeof regs);
    memset(&a, 0, sizeof a);
    memset(&o, 0, sizeof o);
    xrs[0x20] = 0x10;
    if (!ct_probe(&c, &a, &o)) {
        printf("chiptest: ct_probe failed\n");
        return 1;
    }
    run(a.name, &o, &a, ct_run);
    cursor(a.name, &o, andxor_px, ct_where, ct_state);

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
    grs[0x25] = 0xC6;               /* a stretched panel: GDI draws the cursor */
    EXPECT(!o.cur_set(10, 10, 1) && !(NEO(0x1000) & 1), "NeoMagic: cursor shown on a stretched panel");
    grs[0x25] = 0;
    if (fails)
        return 1;
    printf("chiptest: PASS\n");
    return 0;
}
