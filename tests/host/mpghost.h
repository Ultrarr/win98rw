/* What MPGFILE's decoders need from Windows, for building them on the
 * build machine (tests/host/mpgtest.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MPGHOST_H
#define MPGHOST_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t s16;
typedef uint64_t u64;
typedef int32_t LONG;
typedef uint32_t DWORD;
typedef FILE *HANDLE;
typedef int CRITICAL_SECTION;
static inline void *mem_alloc(unsigned n) { return calloc(1, n ? n : 1); }
static inline void *mem_alloc_raw(unsigned n) { return malloc(n ? n : 1); }
static inline void mem_free(void *p) { free(p); }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG cmp)
{
    LONG o = *p;
    if (o == cmp)
        *p = v;
    return o;
}
static inline void Sleep(DWORD ms) { (void)ms; }
#endif
