/* The kernel's vendor API, see vendor.h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vendor.h"

static struct { unsigned off; unsigned short sel; } __attribute__((packed)) entry;
static int state;                       /* 0 not looked, 1 have it, -1 none */

int vendor_have(void)
{
    if (!state) {
        unsigned eax = 0x168A, edi = 0;
        unsigned short es = 0;
        __asm__ volatile("push %%es\n\t"
                         "int $0x2f\n\t"
                         "movw %%es, %w1\n\t"
                         "pop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi)
                         : "S"("W98RW")
                         : "memory", "cc");
        state = (eax & 0xFF) || !es ? -1 : 1;
        entry.sel = es;
        entry.off = edi;
    }
    return state > 0;
}

unsigned vendor(unsigned fn, unsigned *ebx, unsigned *ecx, unsigned *edx, unsigned esi)
{
    if (!vendor_have())
        return 1;
    unsigned a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(entry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}
