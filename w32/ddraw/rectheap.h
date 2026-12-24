/* Rectangular video memory heaps (rectheap.c, tests/host/recttest.c)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_RECTHEAP_H
#define W98RW_RECTHEAP_H
#ifdef RECT_HOST                        /* tests/host/recttest.c */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t DWORD;
#define HeapAlloc(heap, flags, n) malloc(n)
#define HeapFree(heap, flags, p) free(p)
#else
#include "../lib/mini.h"
#endif

#define RECT_GRAIN 8                    /* bytes: widths and columns */
#define RECT_REST 4                     /* fewer rows than this left over stay with the surface */

void rect_reset(void);                  /* no heaps */
int rect_heap(int heap, DWORD width, DWORD height);     /* a new empty one, width in bytes; 0: no memory */
int rect_alloc(int heap, DWORD width, DWORD height, DWORD *x, DWORD *y);     /* 0: does not fit */
void rect_free(int heap, DWORD x, DWORD y);
DWORD rect_free_bytes(void);            /* in all heaps */

#endif
