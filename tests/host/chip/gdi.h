/* chiptest's stand-in for w32/gdi32/gdi.h: what a chip file
 * (w32/gdi32/mach64.c, ...) uses, on the build machine.
 * Included first (-include), it stands in for the real one, whose guard
 * it defines.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GDI_H
#define GDI_H
#include <stdint.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint8_t BYTE;
typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define WINAPI
#define W98RW_ACCEL_SRCKEY 1
struct w98rw_accel {
    DWORD size;
    char name[40];
    WORD vendor, device;
    BYTE *vram;
    DWORD vram_size;
    DWORD fill_bpp, copy_bpp, srckey_bpp;
    DWORD max_wbytes, max_h, max_pitch;
};
struct pci_dev {
    int bus, dev, fn;
    u16 vendor, device;
    u8 rev, irq;
    u32 bar[6];
};
struct accel_ops {
    BOOL (*fill)(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color);
    BOOL (*copy)(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h, DWORD flags, DWORD key);
    int (*busy)(void);
    void (*ready)(u8 *vram);
    u32 cur_off;
    void (*cur_load)(u8 *img, const u8 *andm, const u8 *xorm);
    int (*cur_set)(int x, int y, int show);
};
void *kdrv_map(u32 phys, u32 size, u32 cache);
u32 vbe_vram_bytes(void);
void vbe_set_vram_bytes(u32 n);
/* port I/O and the engine, modelled by chiptest: chip_written after each
 * register write of a chip file that starts several blits at a time */
#define CHIP_HOST
void outb_(u16 p, u8 v);
u8 inb_(u16 p);
void chip_written(u32 r);
static inline char *strncpy_(char *d, const char *s, unsigned n) { strncpy(d, s, n - 1); d[n - 1] = 0; return d; }
#endif
