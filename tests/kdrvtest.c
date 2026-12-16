/* KDRVTEST.EXE - the kernel's services for ring-3 chip drivers (vendor
 * API 403h-405h, 40Ch-40Eh, kernel/kdrv.c):
 *   - device memory mapped uncached, write combining and as DPMI 0800h
 *     maps it (the display card's frame buffer, PCI BAR 0);
 *   - with QEMU's "edu" test device (PCI 1234:11E8, -device edu): its
 *     registers mapped uncached, an interrupt the kernel acknowledges
 *     through the memory-mapped registers (read the status at 24h, write
 *     it to the acknowledge register at 64h), and physically contiguous
 *     memory a bus master reads and writes (the device's DMA engine copies
 *     4 KiB into its own buffer and back, raising its interrupt each time).
 * Without the edu device (real hardware) that part is skipped.
 * "KDRVTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/drivers.h"

typedef unsigned int u32;

static int check_no;

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "KDRVTEST: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

/* the kernel's vendor entry ("W98RW", INT 2Fh AX=168Ah) */
static struct { u32 off; unsigned short sel; } __attribute__((packed)) ventry;

static int vendor_init(void)
{
    u32 eax = 0x168A, edi = 0;
    unsigned short es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return 0;
    ventry.sel = es;
    ventry.off = edi;
    return 1;
}

static u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 esi)
{
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

static inline void outl_(unsigned short p, u32 v) { __asm__ volatile("outl %0, %w1" :: "a"(v), "Nd"(p)); }
static inline u32 inl_(unsigned short p) { u32 v; __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"(p)); return v; }

static u32 pci_read(int dev, int reg)
{
    outl_(0xCF8, 0x80000000u | (u32)dev << 11 | (u32)reg);
    return inl_(0xCFC);
}

static void pci_write(int dev, int reg, u32 v)
{
    outl_(0xCF8, 0x80000000u | (u32)dev << 11 | (u32)reg);
    outl_(0xCFC, v);
}

/* a device on bus 0 by id, or by class (vendor 0: the first display controller) */
static int pci_find(u32 id)
{
    for (int dev = 0; dev < 32; dev++) {
        u32 v = pci_read(dev, 0);
        if (v == 0xFFFFFFFFu)
            continue;
        if (id ? v == id : pci_read(dev, 8) >> 24 == 3)
            return dev;
    }
    return -1;
}

static u32 map(u32 phys, u32 size, u32 type, u32 *got)
{
    u32 b = phys, c = size, d = type;
    u32 r = vendor(W98RW_MAP_PHYS, &b, &c, &d, 0);
    CHECK(r == 0, "40Ch failed: %x", r);
    *got = c;
    return b;
}

static void unmap(u32 lin)
{
    u32 b = lin;
    CHECK(vendor(W98RW_UNMAP_PHYS, &b, NULL, NULL, 0) == 0, "40Eh on %x failed", lin);
}

static void frame_buffer(void)
{
    int dev = pci_find(0);
    if (dev < 0) {
        note("no display controller on PCI bus 0: frame buffer mapping skipped");
        return;
    }
    u32 phys = pci_read(dev, 0x10) & ~0xFu;
    static const char *names[] = { "uncached", "write combining", "cached" };
    for (u32 t = 0; t < 3; t++) {
        u32 got;
        volatile u32 *p = (volatile u32 *)map(phys, 65536, t, &got);
        CHECK(got <= 2 && (t != 0 || got == 0) && (t != 2 || got == 2), "caching %u gave %u", t, got);
        /* the visible page: write a pattern far down (off screen in 640x480x8) and read it back */
        volatile u32 *q = p + 16384 - 256;
        u32 save[256];
        for (int i = 0; i < 256; i++)
            save[i] = q[i];
        for (int i = 0; i < 256; i++)
            q[i] = 0x01020304u * (u32)(i + 1) ^ t;
        for (int i = 0; i < 256; i++)
            CHECK(q[i] == (0x01020304u * (u32)(i + 1) ^ t), "frame buffer word %d with caching %u", i, t);
        for (int i = 0; i < 256; i++)
            q[i] = save[i];
        note("frame buffer %x mapped %s (asked %s)", phys, names[got], names[t]);
        unmap((u32)p);
    }
}

static u32 irq_count(u32 irq)
{
    u32 b = irq;
    CHECK(vendor(W98RW_IRQ_COUNT, &b, NULL, NULL, 0) == 0, "405h");
    return b;
}

static int wait_count(u32 irq, u32 want)
{
    DWORD t = GetTickCount();
    while (GetTickCount() - t < 3000) {
        if (irq_count(irq) >= want)
            return 1;
        Sleep(5);
    }
    return 0;
}

static void edu(void)
{
    int dev = pci_find(0x11E81234u);
    if (dev < 0) {
        note("no edu device: interrupt and DMA checks skipped");
        return;
    }
    u32 bar = pci_read(dev, 0x10) & ~0xFu;
    u32 irq = pci_read(dev, 0x3C) & 0xFF;
    pci_write(dev, 0x04, pci_read(dev, 0x04) | 0x6);       /* memory space, bus master */
    u32 got;
    volatile u32 *r = (volatile u32 *)map(bar, 4096, 0, &got);
    CHECK(r[0] == 0x010000EDu, "edu id %x", r[0]);
    r[1] = 0x12345678u;
    CHECK(r[1] == ~0x12345678u, "edu liveness %x", r[1]);

    /* the kernel takes the IRQ and acknowledges it with op 10: read the
     * status at 24h, write it to 64h */
    struct { unsigned char op, pad; unsigned short port; u32 val; } ops[1] = { { 10, 0, 0x24, 0x64 } };
    u32 b = irq, c = 1, d = bar;
    CHECK(irq >= 3 && irq <= 15 && irq != 8, "edu on IRQ %u", irq);
    u32 e = vendor(W98RW_IRQ_CLAIM, &b, &c, &d, (u32)ops);
    CHECK(e == 0, "403h for IRQ %u gave %u", irq, e);
    u32 n0 = irq_count(irq);
    r[0x60 / 4] = 0x1;                  /* raise */
    CHECK(wait_count(irq, n0 + 1), "no interrupt from edu on IRQ %u", irq);
    CHECK(r[0x24 / 4] == 0, "edu status %x after the kernel's acknowledge", r[0x24 / 4]);

    /* DMA: 4 KiB from our memory into the device and back */
    u32 lin = 0, phys = 0, limit = 1u << 28;    /* edu reaches 28 address bits */
    c = 4096;
    d = limit;
    e = vendor(W98RW_ALLOC_DMA, &lin, &c, &d, 0);
    phys = c;
    CHECK(e == 0 && lin && phys && phys + 4096 <= limit, "40Dh gave %u, %x at %x", e, lin, phys);
    u32 b2 = lin + 4095;
    CHECK(vendor(W98RW_LINEAR_TO_PHYS, &b2, NULL, NULL, 0) == 0 && b2 == phys + 4095, "402h on the DMA block gave %x", b2);
    volatile unsigned char *buf = (volatile unsigned char *)lin;
    for (int i = 0; i < 4096; i++)
        buf[i] = (unsigned char)(i * 7 + 3);
    r[0x80 / 4] = phys; r[0x84 / 4] = 0;
    r[0x88 / 4] = 0x40000; r[0x8C / 4] = 0;
    r[0x90 / 4] = 4096; r[0x94 / 4] = 0;
    r[0x98 / 4] = 1 | 4;                /* run, from memory to the device, interrupt */
    CHECK(wait_count(irq, n0 + 2), "no interrupt after DMA to edu");
    for (int i = 0; i < 4096; i++)
        buf[i] = 0;
    r[0x80 / 4] = 0x40000;
    r[0x88 / 4] = phys;
    r[0x98 / 4] = 1 | 2 | 4;            /* from the device to memory */
    CHECK(wait_count(irq, n0 + 3), "no interrupt after DMA from edu");
    for (int i = 0; i < 4096; i++)
        CHECK(buf[i] == (unsigned char)(i * 7 + 3), "DMA byte %d is %u", i, buf[i]);
    unmap(lin);
    b = irq;
    CHECK(vendor(W98RW_IRQ_RELEASE, &b, NULL, NULL, 0) == 0, "404h");
    unmap((u32)r);
    note("interrupt and DMA through edu on IRQ %u: %u interrupts, 4 KiB at %x", irq, irq_count(irq) - n0, phys);
}

void __stdcall start(void)
{
    CHECK(vendor_init(), "no W98RW vendor entry");
    u32 b = 0;
    CHECK(vendor(W98RW_KDRV_VERSION, &b, NULL, NULL, 0) == 0 && b >= 1, "400h");
    frame_buffer();
    edu();
    note("PASS");
    ExitProcess(0);
}
