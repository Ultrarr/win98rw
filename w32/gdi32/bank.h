/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copy rows from a linear shadow through VBE's 64 KiB window A.
 * The caller clips the rectangle and validates pitch and page size.
 * select_window takes a position in WinGranularity units. */
#ifndef W98RW_BANK_H
#define W98RW_BANK_H

static int bank_copy(const unsigned char *src, unsigned step, unsigned pitch,
                     unsigned start, unsigned width, unsigned rows,
                     unsigned char *(*select_window)(unsigned))
{
    if (width == pitch) {
        width *= rows;
        rows = 1;
    }
    unsigned current = ~0u;
    unsigned char *window = 0;
    for (; rows; rows--, start += pitch) {
        unsigned pos = start, left = width;
        while (left) {
            unsigned index = pos >> 16, off = pos & 0xFFFF;
            if (index != current) {
                window = select_window(index * step);
                if (!window)
                    return 0;
                current = index;
            }
            unsigned n = left < 65536 - off ? left : 65536 - off;
            memcpy(window + off, src + pos, n);
            left -= n;
            pos += n;
        }
    }
    return 1;
}
#endif
