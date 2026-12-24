/* The kernel's vendor API (w32/lib/vendor.h) in a test of one source file,
 * and a call with all six registers.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TEST_VENDOR_H
#define TEST_VENDOR_H
#include "../../w32/lib/vendor.c"

/* a: the function, then its result */
struct vr { unsigned a, b, c, d, s, di; };

static inline unsigned vcall(struct vr *r)
{
    __asm__ volatile("lcall *%[ep]" : "+a"(r->a), "+b"(r->b), "+c"(r->c), "+d"(r->d), "+S"(r->s), "+D"(r->di)
                     : [ep] "m"(entry) : "memory", "cc");
    return r->a;
}

#endif
