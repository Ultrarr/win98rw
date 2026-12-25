/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The kernel's clock as it last read it, in its hint page (vendor API
 * 31Ch). The kernel reads the PIT at least once in each of its periods (IRQ
 * 0), so with interrupts off a Win32 program (IOPL 3) finds the time of now
 * as the kernel does (kernel/vtd.c, clock_read): it looks how far the
 * counter went on from last. Only the kernel writes here. */
#ifndef W98RW_CLOCK_VENDOR_H
#define W98RW_CLOCK_VENDOR_H
struct w98rw_clock {
    unsigned frac;                  /* PIT counts * 1000 that are not yet in the page's ms */
    unsigned long long counts;      /* PIT counts since boot */
    unsigned last;                  /* how far the counter was into its period then */
    unsigned period;                /* what the PIT runs at; 0: ask the kernel (401h), the PC speaker plays samples */
} __attribute__((packed, aligned(4)));
#endif
