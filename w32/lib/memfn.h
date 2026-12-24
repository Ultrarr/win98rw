/* The memory functions of every system DLL, once: mini.c, KERNEL32's k32.c
 * and MSVCRT's crt.c include this and get their own copy. u8 and u32 are
 * defined before it, and MEMFN(type) where the functions are not plain
 * ones (MSVCRT exports them).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MEMFN
#define MEMFN(type) type
#endif

/* a dword at a time (REP MOVSD/STOSD), the last 0-3 bytes one by one:
 * four times fewer steps than bytes on every CPU from the 386 on */
MEMFN(void *) memcpy(void *d, const void *s, unsigned n)
{
    unsigned a, b, c;
    __asm__ volatile("rep movsl\n\t"
                     "movl %5, %%ecx\n\t"
                     "rep movsb"
                     : "=&D"(a), "=&S"(b), "=&c"(c)
                     : "0"(d), "1"(s), "r"(n & 3), "2"(n >> 2)
                     : "memory");
    return d;
}

MEMFN(void *) memset(void *d, int v, unsigned n)
{
    unsigned a, c;
    __asm__ volatile("rep stosl\n\t"
                     "movl %4, %%ecx\n\t"
                     "rep stosb"
                     : "=&D"(a), "=&c"(c)
                     : "0"(d), "1"(n >> 2), "r"(n & 3), "a"((u8)v * 0x01010101u)
                     : "memory");
    return d;
}

MEMFN(void *) memmove(void *d, const void *s, unsigned n)
{
    u8 *dp = d;
    const u8 *sp = s;
    if (dp <= sp || dp >= sp + n)
        return memcpy(d, s, n);
    /* from the end, a dword at a time: what a dword is written over has
     * been read already, also when d and s are less than four bytes apart */
    typedef unsigned __attribute__((may_alias, aligned(1))) dw;
    for (; n >= 4; n -= 4)
        *(dw *)(dp + n - 4) = *(const dw *)(sp + n - 4);
    while (n--)
        dp[n] = sp[n];
    return d;
}

/* as memcmp: the difference of the first two bytes that are not equal */
static inline int mem_diff(const void *a, const void *b, unsigned n)
{
    const u8 *x = a, *y = b;
    unsigned k = n >> 2;
    if (k) {                            /* dwords first: colour tables have 256 */
        __asm__ volatile("repe cmpsl" : "+S"(x), "+D"(y), "+c"(k) : : "cc", "memory");
        x -= 4, y -= 4;                 /* the last one compared, which may differ */
        n -= ((n >> 2) - k - 1) << 2;
    }
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

/* four characters at a time: an aligned word is never on two pages */
MEMFN(unsigned) strlen(const char *s)
{
    typedef u32 __attribute__((may_alias)) word;
    const char *p = s;
    for (; (u32)p & 3; p++)
        if (!*p)
            return (unsigned)(p - s);
    for (;; p += 4) {
        u32 v = *(const word *)p;
        if ((v - 0x01010101u) & ~v & 0x80808080u)
            break;
    }
    while (*p)
        p++;
    return (unsigned)(p - s);
}
