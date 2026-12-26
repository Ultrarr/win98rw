/* The kernel's input queue as its readers see it (kernel/input.c, vendor
 * API 410h-412h): the last W98RW_INPUT_RING events, event n in the place n
 * modulo that. The ring is also the page behind the hint page (31Ch), read
 * only: a reader takes the events there without a call. The next event's
 * number (the hint page's too) goes up when an event is in its place, so a
 * copy is good if that number is not more than the ring's size ahead of the
 * event's own when the copy is made.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VENDOR_INPUT_H
#define VENDOR_INPUT_H

#define W98RW_INPUT_RING 256u
enum { W98RW_KEY_DOWN = 1, W98RW_KEY_UP = 2, W98RW_MOUSE = 3 };

struct w98rw_input_event {
    unsigned seq, ms;
    unsigned char type, code;           /* a key's DirectInput code; the mouse's buttons */
    short dx, dy, dz;                   /* the mouse: down and away from the user positive, 120 a notch */
};

#endif
