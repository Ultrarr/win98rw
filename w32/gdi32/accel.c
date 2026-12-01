/* GDI32.DLL for win98rw: our own drivers for the 2D accelerators of the
 * display chips (stage DX-5, docs/directx/hal.md). GDI32 is the display
 * driver, so it owns the chip: it finds the card on the PCI bus once, and
 * both its own drawing (solid fills and screen to screen copies) and
 * DDRAW.DLL's chip driver (through W98RW_DispAccel, w32/lib/w98disp.h)
 * use the same blitter. GDI32's data is shared by every process, so one
 * lock serialises the users.
 *
 * A chip file (cirrus.c, ...) only programs registers; this file checks
 * the rectangles against the card's memory and what the chip can do, and
 * keeps track of whether the blitter may still be working (sync).
 * Not used while a Windows 98 display driver has the screen (drv.c), nor
 * when W98RW_ACCEL=0.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")        /* waits on port I/O: size matters, not speed */

int accel_on;                       /* GDI draws through the accelerator */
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

static BOOL WINAPI a_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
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
    if (!cirrus_probe(&p, &acc, &ops))
        return;
    /* the whole memory, through the frame buffers' own mapping */
    struct w98rw_mode m = { 0 };
    m.phys = p.bar[0] & ~0xFu;
    m.pitch = 1; m.h = 1;
    acc.vram = vbe_map(&m);
    if (!acc.vram || !acc.vram_size) {
        dbgout("gdi: %s: cannot map its memory\n", acc.name);
        return;
    }
    if (ops.ready)
        ops.ready(acc.vram);
    acc.fill = a_fill;
    acc.copy = a_copy;
    acc.busy = a_busy;
    acc.sync = a_sync;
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
    return accel_on && !drv_on ? &acc : NULL;
}

/* ------------------------------------------------- GDI's own drawing */

/* where screen pixel (x, y) is in the card's memory; 0 if the screen is
 * not there (DirectDraw has the display: GDI draws into a shadow) */
static int screen_off(int x, int y, DWORD *off)
{
    if (!accel_on || drv_on || dd_owned || !screen.is_screen || screen.bits < acc.vram ||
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
