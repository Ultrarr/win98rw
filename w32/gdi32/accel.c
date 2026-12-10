/* GDI32.DLL for win98rw: our own drivers for the 2D accelerators of the
 * display chips (stage DX-5, docs/directx/hal.md). GDI32 is the display
 * driver, so it owns the chip: it finds the card on the PCI bus once, and
 * both its own drawing (solid fills and screen to screen copies) and
 * DDRAW.DLL's chip driver (through W98RW_DispAccel, w32/lib/w98disp.h)
 * use the same blitter. GDI32's data is shared by every process, so one
 * lock serialises the users.
 *
 * A chip file (cirrus.c, radeon.c, mach64.c, ct.c, neomagic.c) only
 * programs registers; this file checks the rectangles against the card's
 * memory and what the chip can do, and keeps track of whether the blitter
 * may still be working (sync).
 * Not used while a Windows 98 display driver has the screen (drv.c), nor
 * when W98RW_ACCEL=0.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")        /* waits on port I/O: size matters, not speed */

int accel_on;                       /* GDI draws through the accelerator */
int screen_away;                    /* a DOS VM has the screen: the chip is its */
static int probed;
static struct w98rw_accel acc;
static struct accel_ops ops;
static volatile LONG lock_word;
static volatile int pending;        /* the blitter may still be drawing */

/* ------------------------------------------------------------- PCI */

static inline void outl_(u16 p, u32 v) { __asm__ volatile("outl %0, %w1" :: "a"(v), "Nd"(p)); }
static inline u32 inl_(u16 p) { u32 v; __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"(p)); return v; }

/* configuration mechanism 1 (ports CF8h/CFCh); the Win32 client runs with IOPL 3 */
u32 pci_read(int bus, int dev, int fn, int reg)
{
    outl_(0xCF8, 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (u32)(reg & 0xFC));
    return inl_(0xCFC);
}

void pci_write(int bus, int dev, int fn, int reg, u32 v)
{
    outl_(0xCF8, 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (u32)(reg & 0xFC));
    outl_(0xCFC, v);
}

/* the first display controller (class 03h) on buses 0 to 3 */
static int pci_display(struct pci_dev *p)
{
    outl_(0xCF8, 0x80000000u);
    if (inl_(0xCF8) != 0x80000000u)
        return 0;                   /* no mechanism 1 */
    for (int bus = 0; bus < 4; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF || !id)
                continue;
            u32 cls = pci_read(bus, dev, 0, 8);
            if (cls >> 24 != 3)
                continue;
            p->bus = bus; p->dev = dev; p->fn = 0;
            p->vendor = (u16)id; p->device = (u16)(id >> 16);
            p->rev = (u8)cls;
            for (int i = 0; i < 6; i++)
                p->bar[i] = pci_read(bus, dev, 0, 0x10 + i * 4);
            p->irq = (u8)pci_read(bus, dev, 0, 0x3C);
            return 1;
        }
    return 0;
}

/* device memory (a chip's registers) mapped by the kernel into the shared
 * arena, so every process sees it (vendor API 40Ch, kernel/kdrv.c);
 * cache: 0 uncached, 1 write combining */
void *kdrv_map(u32 phys, u32 size, u32 cache)
{
    u32 eax = 0x168A, edi = 0;
    u16 es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return NULL;
    struct { u32 off; u16 sel; } __attribute__((packed)) ep = { edi, es };
    u32 a = 0x40C, b = phys, c = size, d = cache;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d)
                     : [ep] "m"(ep) : "memory", "cc", "esi", "edi");
    return a ? NULL : (void *)b;
}

/* ------------------------------------------------------------- lock */

static void lock(void)
{
    while (__sync_lock_test_and_set(&lock_word, 1))
        Sleep(0);
}

static void unlock(void) { __sync_lock_release(&lock_word); }

/* ------------------------------------------------------- the table */

static int fits(DWORD off, DWORD pitch, int wbytes, int h)
{
    if (wbytes <= 0 || h <= 0 || (DWORD)wbytes > acc.max_wbytes || (DWORD)h > acc.max_h ||
        pitch > acc.max_pitch || pitch < (DWORD)wbytes)
        return 0;
    u64 end = (u64)off + (u64)(h - 1) * pitch + (u64)wbytes;
    return end <= acc.vram_size;
}

static int tested;                  /* selftest done */
static void selftest(void);

static BOOL WINAPI a_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    if (!tested) {
        lock();
        selftest();
        unlock();
    }
    if (bypp < 1 || bypp > 4 || !(acc.fill_bpp & (1u << bypp)) || !fits(off, pitch, w * bypp, h))
        return FALSE;
    lock();
    BOOL ok = ops.fill(off, pitch, bypp, w, h, color);
    if (ok)
        pending = 1;
    unlock();
    return ok;
}

static BOOL WINAPI a_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                          DWORD flags, DWORD key)
{
    if (!tested) {
        lock();
        selftest();
        unlock();
    }
    DWORD can = (flags & W98RW_ACCEL_SRCKEY) ? acc.srckey_bpp : acc.copy_bpp;
    if (bypp < 1 || bypp > 4 || !(can & (1u << bypp)) || !fits(doff, dpitch, w * bypp, h) ||
        !fits(soff, spitch, w * bypp, h))
        return FALSE;
    lock();
    BOOL ok = ops.copy(doff, dpitch, soff, spitch, bypp, w, h, flags, key);
    if (ok)
        pending = 1;
    unlock();
    return ok;
}

static BOOL WINAPI a_busy(void)
{
    if (!pending)
        return FALSE;
    lock();
    int b = ops.busy();
    if (!b)
        pending = 0;
    unlock();
    return b;
}

/* the overlay: the picture must be inside the memory DirectDraw has */
static BOOL WINAPI a_overlay(const struct w98rw_ovl *o)
{
    if (o) {
        if (o->sw <= 0 || o->sh <= 0 || o->dw <= 0 || o->dh <= 0 || o->dx < 0 || o->dy < 0 ||
            (DWORD)o->sw > acc.ovl_max_w || o->pitch < (DWORD)o->sw * 2 || (o->off & 1) ||
            (acc.ovl_align && ((o->off | o->pitch) & (acc.ovl_align - 1))) ||
            (!(o->flags & W98RW_OVL_KEY) && !acc.ovl_nokey))
            return FALSE;
        u64 end = (u64)o->off + (u64)(o->sh - 1) * o->pitch + (u64)o->sw * 2;
        u32 mem = vbe_vram_bytes() < VBE_MAP_MAX ? vbe_vram_bytes() : VBE_MAP_MAX;
        if (end > mem)
            return FALSE;
    }
    lock();
    BOOL ok = ops.ovl_set(o);
    unlock();
    return ok;
}

/* bounded: a chip that hangs must not hang the system (the CPU then
 * draws over whatever the blitter left) */
static void WINAPI a_sync(void)
{
    if (!pending)
        return;
    lock();
    for (int n = 0; n < 10000000 && ops.busy(); n++)
        ;
    pending = 0;
    unlock();
}

/* 0 if the blitter is still busy after about a second */
static int idle(void)
{
    for (int n = 0; n < 1000000; n++)
        if (!ops.busy())
            return 1;
    return 0;
}

static void hung(void)
{
    dbgout("gdi: %s never finishes a blit: not used\n", acc.name);
    acc.fill_bpp = acc.copy_bpp = acc.srckey_bpp = 0;
}

/* the chip on the last 4 KiB it reaches: a fill, a copy and a keyed copy
 * of 16-bit pixels with a pitch of 64 bytes, read back; what does not draw
 * what it should is not used. The chips we have no emulator for are
 * checked this way on every start, and QEMU's Radeon has no colour
 * compare. Done before the first blit, in the desktop's graphics mode
 * (some chips' blitters do nothing in text mode) and before DirectDraw
 * has put surfaces anywhere. */
static void selftest(void)
{
    if (tested || !screen.is_screen || screen.bits < acc.vram || screen.bits >= acc.vram + acc.vram_size)
        return;
    tested = 1;
    if (acc.vram_size < 65536)
        return;
    DWORD t = (acc.vram_size - 4096) & ~1023u;
    u16 *p = (u16 *)(acc.vram + t);
    for (int i = 0; i < 1024; i++)
        p[i] = 0x1111;
    int ok = (acc.fill_bpp & 4) && ops.fill(t, 64, 2, 8, 2, 0xA5C3);
    if (!idle())
        return hung();
    if (ok && !(p[0] == 0xA5C3 && p[7] == 0xA5C3 && p[32 + 7] == 0xA5C3 && p[8] == 0x1111 && p[64] == 0x1111)) {
        dbgout("gdi: %s: fills do not work\n", acc.name);
        acc.fill_bpp = 0;
    }
    /* row 4: 0 1 2 ... 15, copied to row 8 and, with key 5, to row 12 */
    for (int i = 0; i < 16; i++)
        p[128 + i] = (u16)i;
    ok = (acc.copy_bpp & 4) && ops.copy(t + 512, 64, t + 256, 64, 2, 16, 1, 0, 0);
    if (!idle())
        return hung();
    if (ok && !(p[256] == 0 && p[256 + 15] == 15 && p[256 + 16] == 0x1111 && p[255] == 0x1111)) {
        dbgout("gdi: %s: copies do not work\n", acc.name);
        acc.copy_bpp = acc.srckey_bpp = 0;
    }
    ok = (acc.srckey_bpp & 4) && ops.copy(t + 768, 64, t + 256, 64, 2, 16, 1, W98RW_ACCEL_SRCKEY, 5);
    if (!idle())
        return hung();
    if (ok && !(p[384 + 5] == 0x1111 && p[384 + 4] == 4 && p[384 + 6] == 6 && p[384 + 16] == 0x1111)) {
        dbgout("gdi: %s: no source colour key\n", acc.name);
        acc.srckey_bpp = 0;
    }
}

static void probe(void)
{
    if (probed)
        return;
    probed = 1;
    char v[8];
    if (GetEnvironmentVariableA("W98RW_ACCEL", v, sizeof v) && v[0] == '0')
        return;
    if (drv_on || GetEnvironmentVariableA("W98RW_DISPLAY", v, sizeof v))
        return;                     /* a Windows 98 display driver owns the chip */
    struct pci_dev p;
    if (!pci_display(&p))
        return;
    memset(&acc, 0, sizeof acc);
    acc.size = sizeof acc;
    acc.vendor = p.vendor;
    acc.device = p.device;
    if (!cirrus_probe(&p, &acc, &ops) && !radeon_probe(&p, &acc, &ops) && !mach64_probe(&p, &acc, &ops) &&
        !ct_probe(&p, &acc, &ops) && !neomagic_probe(&p, &acc, &ops))
        return;
    /* the whole memory, through the frame buffers' own mapping */
    struct w98rw_mode m = { 0 };
    m.phys = p.bar[0] & ~0xFu;
    m.pitch = 1; m.h = 1;
    acc.vram = vbe_map(&m);
    if (acc.vram_size > VBE_MAP_MAX)
        acc.vram_size = VBE_MAP_MAX;    /* what is mapped (QEMU's ATI card has 128 MiB) */
    if (!acc.vram || !acc.vram_size) {
        dbgout("gdi: %s: cannot map its memory\n", acc.name);
        return;
    }
    if (ops.ready)
        ops.ready(acc.vram);
    u32 mapped = vbe_vram_bytes() < VBE_MAP_MAX ? vbe_vram_bytes() : VBE_MAP_MAX;
    if (ops.cur_load && ((GetEnvironmentVariableA("W98RW_HWCURSOR", v, sizeof v) && v[0] == '0') ||
                         ops.cur_off < 65536 || ops.cur_off + 1024 > mapped))
        ops.cur_load = NULL;        /* not wanted, or not where we can write it */
    if (ops.cur_load) {
        if (acc.vram_size > ops.cur_off)
            acc.vram_size = ops.cur_off;
        if (vbe_vram_bytes() > ops.cur_off)
            vbe_set_vram_bytes(ops.cur_off);
        dbgout("gdi: hardware cursor at %u KiB\n", ops.cur_off >> 10);
    }
    acc.fill = a_fill;
    acc.copy = a_copy;
    acc.busy = a_busy;
    acc.sync = a_sync;
    if (ops.ovl_set && acc.ovl_nfourcc && acc.ovl_max_w &&
        !(GetEnvironmentVariableA("W98RW_OVERLAY", v, sizeof v) && v[0] == '0'))
        acc.overlay = a_overlay;
    accel_on = 1;
    dbgout("gdi: accelerator %s (%04x:%04x), %u KiB at %x\n", acc.name, p.vendor, p.device,
           acc.vram_size >> 10, m.phys);
}

void accel_init(void)
{
    vbe_scan();
    probe();
}

void accel_sync(void)
{
    if (pending)
        a_sync();
}

EXPORT const struct w98rw_accel *WINAPI W98RW_DispAccel(void)
{
    disp_init();
    accel_init();
    if (!accel_on || drv_on)
        return NULL;
    lock();
    selftest();
    unlock();
    return &acc;
}

int accel_set_start(DWORD off)
{
    if (!accel_on || !ops.set_start || off >= acc.vram_size)
        return 0;
    return ops.set_start(off);
}

/* ----------------------------------------------- the hardware cursor */

static int cur_loaded;              /* the image is in the card, shifted by cur_sx, cur_sy */
static int cur_sx, cur_sy;
static int cur_x, cur_y, cur_show, cur_ok;  /* what the chip was last told, its answer */

/* masks shifted left by sx and up by sy (a cursor partly off the top or
 * left edge: the chips take only positions >= 0) */
static void shifted(u8 *out, const u8 *m, int sx, int sy, u8 fill)
{
    for (int y = 0; y < 32; y++) {
        u32 r = 0xFFFFFFFFu * fill;
        if (y + sy < 32) {
            const u8 *q = m + (y + sy) * 4;
            u32 v = (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3];
            r = sx ? v << sx | (fill ? (1u << sx) - 1 : 0) : v;
        }
        out[y * 4] = (u8)(r >> 24); out[y * 4 + 1] = (u8)(r >> 16);
        out[y * 4 + 2] = (u8)(r >> 8); out[y * 4 + 3] = (u8)r;
    }
}

int accel_cursor(const u8 *andm, const u8 *xorm, int x, int y, int show)
{
    if (!accel_on || drv_on || !ops.cur_load || screen_away)
        return 0;
    if (cur_loaded && x == cur_x && y == cur_y && show == cur_show)
        return cur_ok;                  /* USER32 calls this often (SendMessage): no port I/O then */
    int sx = x < 0 ? -x : 0, sy = y < 0 ? -y : 0;
    if (sx > 31 || sy > 31)
        show = 0, sx = sy = 0;
    lock();
    if (!cur_loaded || sx != cur_sx || sy != cur_sy) {
        for (int n = 0; n < 10000000 && pending && ops.busy(); n++)
            ;                       /* the CPU writes the card's memory */
        pending = 0;
        u8 a[128], b[128];
        shifted(a, andm, sx, sy, 1);
        shifted(b, xorm, sx, sy, 0);
        ops.cur_load(acc.vram + ops.cur_off, a, b);
        cur_loaded = 1; cur_sx = sx; cur_sy = sy;
    }
    int ok = ops.cur_set(x + sx, y + sy, show);
    cur_x = x; cur_y = y; cur_show = show; cur_ok = ok;
    unlock();
    return ok;
}

void accel_cursor_lost(void) { cur_loaded = 0; }

/* A DOS VM takes the whole screen (USER32, before it lets the VM have
 * it): the frame buffer the CPU draws into is then a scratch page
 * (kernel/vm.c), but the accelerator would still draw into the card's
 * memory, over the DOS program's picture. Until W98RW_GdiRestoreMode GDI
 * draws with the CPU only, and the chip's cursor is off. */
EXPORT void WINAPI W98RW_GdiScreenAway(void)
{
    if (screen_away)
        return;
    accel_init();
    if (accel_on && !drv_on) {
        accel_sync();
        if (ops.cur_load && cur_loaded && cur_show) {
            lock();
            ops.cur_set(cur_x + cur_sx, cur_y + cur_sy, 0);
            cur_show = 0;
            unlock();
        }
    }
    screen_away = 1;
}

/* ------------------------------------------------- GDI's own drawing */

/* where screen pixel (x, y) is in the card's memory; 0 if the screen is
 * not there (DirectDraw has the display: GDI draws into a shadow) */
static int screen_off(int x, int y, DWORD *off)
{
    if (!accel_on || drv_on || dd_owned || screen_away || !screen.is_screen || screen.bits < acc.vram ||
        screen.bits >= acc.vram + acc.vram_size)
        return 0;
    *off = (DWORD)(screen.bits - acc.vram) + (DWORD)y * (DWORD)screen.pitch + (DWORD)x * (DWORD)((screen.bpp + 7) / 8);
    return 1;
}

int accel_fill(const RECT *r, u32 v)
{
    DWORD off;
    if (!screen_off(r->left, r->top, &off))
        return 0;
    return a_fill(off, (DWORD)screen.pitch, (screen.bpp + 7) / 8, r->right - r->left, r->bottom - r->top, v);
}

int accel_copy(int dx, int dy, int sx, int sy, int w, int h)
{
    DWORD d, s;
    if (!screen_off(dx, dy, &d) || !screen_off(sx, sy, &s))
        return 0;
    return a_copy(d, (DWORD)screen.pitch, s, (DWORD)screen.pitch, (screen.bpp + 7) / 8, w, h, 0, 0);
}
