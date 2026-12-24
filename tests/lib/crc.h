/* The CRC-32 of ZIP, so that the host's tools give the same numbers.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CRC_H
#define CRC_H
/* goes on with the register c, which starts as ~0 and is inverted in the end */
static DWORD crc(DWORD c, const void *data, DWORD n)
{
    static DWORD tab[256];
    const BYTE *p = data;
    if (!tab[1])
        for (DWORD i = 0; i < 256; i++) {
            DWORD v = i;
            for (int k = 0; k < 8; k++)
                v = v & 1 ? 0xEDB88320 ^ v >> 1 : v >> 1;
            tab[i] = v;
        }
    while (n--)
        c = tab[(c ^ *p++) & 0xFF] ^ c >> 8;
    return c;
}
static inline DWORD crc32(const void *data, DWORD n) { return ~crc(~0u, data, n); }
#endif
