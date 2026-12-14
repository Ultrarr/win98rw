/* SPDX-License-Identifier: GPL-2.0-or-later
 * LZ4 blocks (common/lz4.c), shared by the kernel and Win32 programs. */
#ifndef COMMON_LZ4_H
#define COMMON_LZ4_H
#include <stdint.h>

#define LZ4_WORK (4u + (4096u << 2))     /* bytes of lz4_pack's work area */

/* n <= 64 KiB of src into dst (cap bytes): the packed size, 0 if it does
 * not fit. work: LZ4_WORK bytes, zeroed before the first call. */
uint32_t lz4_pack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t cap, uint32_t *work);
/* exactly out bytes from n packed ones: 0, or -1 if damaged */
int lz4_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t out);
#endif
