/* SPDX-License-Identifier: GPL-2.0-or-later
 * SZDD expansion (see szdd.h and docs/cleanroom/szdd.md): a 14-byte
 * header, then LZSS over a 4096-byte window that starts filled with
 * spaces, the write position at 4096 - 16. Each flag byte covers the next
 * eight items, lowest bit first: 1 is one literal byte, 0 a two-byte
 * reference (position: low 8 bits in the first byte, high 4 bits in the
 * high nibble of the second; length: low nibble + 3). */
#include <stdlib.h>
#include <string.h>
#include "szdd.h"

static const unsigned char magic[8] = { 'S', 'Z', 'D', 'D', 0x88, 0xF0, 0x27, 0x33 };

int szdd_is(const unsigned char *in, unsigned long n)
{
    return n >= 14 && !memcmp(in, magic, 8) && in[8] == 'A';
}

char szdd_last_char(const unsigned char *in, unsigned long n)
{
    return szdd_is(in, n) ? (char)in[9] : 0;
}

int szdd_expand(const unsigned char *in, unsigned long n, unsigned char **out, unsigned long *outn)
{
    if (!szdd_is(in, n))
        return -1;
    unsigned long size = in[10] | (unsigned long)in[11] << 8 | (unsigned long)in[12] << 16 |
                         (unsigned long)in[13] << 24;
    if (size > 64ul << 20)
        return -1;
    unsigned char *o = malloc(size ? size : 1);
    if (!o)
        return -1;
    unsigned char win[4096];
    memset(win, ' ', sizeof win);
    unsigned pos = 4096 - 16;
    unsigned long i = 14, k = 0;
    while (k < size && i < n) {
        unsigned flags = in[i++];
        for (int b = 0; b < 8 && k < size && i < n; b++, flags >>= 1) {
            if (flags & 1) {
                o[k++] = win[pos] = in[i++];
                pos = (pos + 1) & 4095;
            } else {
                if (i + 1 >= n)
                    break;
                unsigned src = in[i] | (in[i + 1] & 0xF0u) << 4;
                unsigned len = (in[i + 1] & 0x0Fu) + 3;
                i += 2;
                for (unsigned j = 0; j < len && k < size; j++) {
                    unsigned char c = win[(src + j) & 4095];
                    o[k++] = win[pos] = c;
                    pos = (pos + 1) & 4095;
                }
            }
        }
    }
    if (k != size) {
        free(o);
        return -1;
    }
    *out = o;
    *outn = size;
    return 0;
}
