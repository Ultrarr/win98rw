/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drawing on a banked GD5429 without VFlatD's page faults.
 *
 * VFlatD makes the frame buffer linear with a page fault for every bank or
 * two that drawing comes to (kernel/vflat.h, docs/cleanroom/vdd.md). A line
 * down the screen goes through all of them, for few pixels in each. Here it
 * is drawn in parts through A0000h itself, with both 32 KiB windows side by
 * side; moving them takes two port writes, as the Win32 client has IOPL 3.
 *
 * VFlatD's pages must find the windows where it left them. No other thread
 * runs inside GDI32, so nobody uses them before bank_close puts them back.
 * Only an interrupt can take the chip away, for a full-screen DOS program:
 * each part is drawn with interrupts off, and after a look at the kernel's
 * word (base is 0 then) that the chip is still ours. */
#ifndef GDI32_BANKWIN_H
#define GDI32_BANKWIN_H

#define BANK_BOTH 0x10000u              /* the bytes that the two windows show */
#define BANK_NONE 0xFFFFFFFFu
#define BANK_FINE 0x100000u             /* so far steps of 4 KiB reach */

struct bankwin {
    const volatile struct w98rw_bankwin *k;
    u32 base, at;                       /* VFlatD's range; the windows show it from at on, or BANK_NONE: as VFlatD has them */
    u32 pitch, inverse;                 /* 2^32 / pitch, rounded up */
    u32 mode;                           /* GR0B while the windows are ours */
    int shift;                          /* they move in steps of 1 << shift bytes then */
    int irq;                            /* were interrupts on? */
    u8 index;                           /* the chip's index register before */
};

#ifndef BANK_HOST                       /* tests/host/banktest.c has its own */
#define BANK_SEEN ((u8 *)0xA0000)
static inline int irq_on(void)
{
    u32 f;
    __asm__ volatile("pushfl; popl %0" : "=r"(f));
    return (f & 0x200) != 0;
}
static inline void irq_off(void) { __asm__ volatile("cli" ::: "memory"); }
static inline void irq_back(int on)
{
    if (on)
        __asm__ volatile("sti" ::: "memory");
}
#endif

/* 0: bits is not VFlatD's, or it does not know yet how the chip is set */
static inline int bank_open(struct bankwin *b, const volatile struct w98rw_bankwin *k, const u8 *bits, int pitch)
{
    static u32 last, inverse;

    if (!k || !k->base || (u32)bits - k->base >= k->size || k->size < BANK_BOTH || pitch <= 0 || pitch > (int)BANK_BOTH / 4)
        return 0;
    b->shift = k->size > BANK_FINE ? 14 : 12;
    if (k->size & ((1u << b->shift) - 1))
        return 0;                       /* the last window would not end where it does */
    b->k = k;
    b->base = k->base;
    if (last != (u32)pitch) {
        last = (u32)pitch;
        inverse = 0xFFFFFFFFu / last + 1;
    }
    b->pitch = last;
    b->inverse = inverse;
    b->at = BANK_NONE;
    b->mode = (k->mode & ~0x20u) | (b->shift == 14 ? 0x20 : 0);
    b->irq = irq_on();
    return 1;
}

/* Do VFlatD's windows show all from lo to hi, one after the other? */
static inline int bank_shown(const struct bankwin *b, u32 lo, u32 hi)
{
    u32 a = b->k->at[0] - 1, c = b->k->at[1] - 1;
    if (b->k->base != b->base)
        return 0;
    if (c < a) {
        u32 t = a;
        a = c;
        c = t;
    }
    if (c == BANK_NONE)
        c = a;                          /* one window, or none: then a is out of reach too */
    return c != BANK_NONE && ((lo >= a && hi - a < BANK_BOTH / 2) || (lo >= c && hi - c < BANK_BOTH / 2) ||
                              (lo >= a && c - a == BANK_BOTH / 2 && hi - a < BANK_BOTH));
}

/* the rows in n < 65536 bytes: less than half the price of a division */
static inline int bank_rows(const struct bankwin *b, u32 n)
{
    return (int)((unsigned long long)n * b->inverse >> 32);
}

/* While they are ours the windows move in steps of 4 KiB, whatever VFlatD
 * found: they reach a few rows further then. GR9 and GR0A have 8 bits, so
 * with more than 1 MiB the steps are 16 KiB. */
static inline u32 bank_step(const struct bankwin *b) { return 1u << b->shift; }
static inline void bank_ports(u32 at0, u32 at1, int shift)
{
    outw(0x3CE, (u16)(0x09 | (at0 >> shift) << 8));
    outw(0x3CE, (u16)(0x0A | (at1 >> shift) << 8));
}

/* Interrupts are off. Where the frame buffer's first byte would be if the
 * windows, at at now, showed all of it; NULL: the chip is not ours */
static inline u8 *bank_move(struct bankwin *b, u32 at)
{
    if (b->k->base != b->base) {
        b->at = BANK_NONE;              /* the kernel begins anew, too */
        return NULL;
    }
    if (b->at != at) {
        if (b->at == BANK_NONE) {
            b->index = inb(0x3CE);
            if (b->k->mode != b->mode)
                outw(0x3CE, (u16)(0x0B | b->mode << 8));
        }
        bank_ports(at, at + BANK_BOTH / 2, b->shift);
        b->at = at;
    }
    return BANK_SEEN - at;
}

static inline void bank_close(struct bankwin *b)
{
    if (b->at == BANK_NONE)
        return;
    irq_off();
    if (b->k->base == b->base) {
        if (b->k->mode != b->mode)
            outw(0x3CE, (u16)(0x0B | b->k->mode << 8));
        bank_ports(b->k->at[0] ? b->k->at[0] - 1 : 0, b->k->at[1] ? b->k->at[1] - 1 : 0, b->k->mode & 0x20 ? 14 : 12);
        outb(0x3CE, b->index);
    }
    irq_back(b->irq);
    b->at = BANK_NONE;
}
#endif
