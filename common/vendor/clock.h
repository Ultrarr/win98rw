/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The kernel's clock as it last read it, in its hint page (vendor API
 * 31Ch). The kernel reads the PIT at least once in each of its periods (IRQ
 * 0), so with interrupts off a Win32 program (IOPL 3) finds the time of now
 * as the kernel does (kernel/vtd.c, clock_read): it looks how far the
 * counter went on from last. Only the kernel writes here.
 *
 * While the PC speaker plays samples (kernel/pcspk.c) the PIT interrupts
 * about 18600 times a second and most of these only count in sub: sub *
 * sample is how far the period is, to 54 us, without a look at the PIT. */
#ifndef W98RW_CLOCK_VENDOR_H
#define W98RW_CLOCK_VENDOR_H
struct w98rw_clock {
    unsigned frac;                  /* PIT counts * 1000 that are not yet in the page's ms */
    unsigned long long counts;      /* PIT counts since boot */
    unsigned last;                  /* how far the counter was into its period then */
    unsigned period;                /* what the PIT runs at; 0: sample is, not this */
    unsigned sample;                /* what the PIT runs at while the PC speaker plays samples, else 0 */
    unsigned sub;                   /* its interrupts since the kernel last took one for its timer (isr.asm) */
} __attribute__((packed, aligned(4)));
#endif
