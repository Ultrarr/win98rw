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
    void *fill, *copy, *busy, *sync, *overlay;
    DWORD ovl_fourcc[2], ovl_nfourcc;
    DWORD ovl_min_stretch, ovl_max_stretch;
    DWORD ovl_max_w;
    DWORD ovl_align;
    DWORD ovl_nokey;
};
#define W98RW_OVL_KEY 1
#define W98RW_FOURCC_YUY2 0x32595559u
#define W98RW_FOURCC_UYVY 0x59565955u
struct w98rw_ovl {
    DWORD off, pitch;
    DWORD fourcc;
    int sw, sh;
    int dx, dy, dw, dh;
    DWORD hscale, vscale;
    DWORD flags, key;
    int bpp;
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
    u32 expand_bpp;
    BOOL (*expand)(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD src, DWORD fg, DWORD bg, int clear);
    int (*busy)(void);
    void (*ready)(u8 *vram);
    u32 cur_off;
    void (*cur_load)(u8 *img, const u8 *andm, const u8 *xorm);
    int (*cur_set)(int x, int y, int show);
    int (*ovl_set)(const struct w98rw_ovl *o);
    int (*set_start)(DWORD off);
};
void *kdrv_map(u32 phys, u32 size, u32 cache);
u32 vbe_vram_bytes(void);
void vbe_set_vram_bytes(u32 n);
/* port I/O and the engine, modelled by chiptest: chip_written after each
 * register write of a chip file that starts several blits at a time */
#define CHIP_HOST
void outb(u16 p, u8 v);
u8 inb(u16 p);
void outw(u16 p, u16 v);
void chip_written(u32 r);
#define VBE_MAP_MAX (64u << 20)
static inline DWORD GetEnvironmentVariableA(const char *name, char *v, DWORD n)
{ (void)name; (void)v; (void)n; return 0; }
static inline int stricmp_(const char *a, const char *b) { return strcmp(a, b); }
static inline void Sleep(DWORD ms) { (void)ms; }
static inline char *strncpy_(char *d, const char *s, unsigned n) { strncpy(d, s, n - 1); d[n - 1] = 0; return d; }
#endif
