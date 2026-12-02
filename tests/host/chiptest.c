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
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "chip/gdi.h"

int mach64_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int ct_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int neomagic_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);

#define VRAM (4u << 20)
static u8 vram[VRAM], ref[VRAM];
static u32 regs[1024];               /* the mapped register page */
static u32 vram_bytes = VRAM;

void *kdrv_map(u32 phys, u32 size, u32 cache)
{
    (void)phys; (void)size; (void)cache;
    return regs;
}
u32 vbe_vram_bytes(void) { return vram_bytes; }
void vbe_set_vram_bytes(u32 n) { vram_bytes = n; }

/* the extension registers of C&T (index 3D6h, data 3D7h), the VGA
 * graphics controller's (3CEh, 3CFh) */
static u8 xr_index, xrs[256], gr_index, grs[256];
void outb_(u16 p, u8 v)
{
    if (p == 0x3CE)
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

static int fails;
#define EXPECT(c, ...) do { if (!(c)) { printf("chiptest: " __VA_ARGS__); printf("\n"); if (++fails > 5) exit(1); } } while (0)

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
    if (fails)
        return 1;
    printf("chiptest: PASS\n");
    return 0;
}
