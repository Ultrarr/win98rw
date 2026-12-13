/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_VIDMODE_H
#define W98RW_VIDMODE_H

/* Both VDD and GDI32 read W98RW_VIDEO. GDI32 also uses "640,480"
 * from the registry. Leave an omitted depth at the caller's default. */
static inline void parse_mode(const char *p, int *w, int *h, int *bpp)
{
    int v[3] = { 0, 0, 0 }, k = 0;
    while (*p && k < 3) {
        while (*p >= '0' && *p <= '9') {
            v[k] = v[k] * 10 + *p++ - '0';
            if (v[k] > 65535)
                return;
        }
        k++;
        if (*p != 'x' && *p != 'X' && *p != ',')
            break;
        p++;
    }
    if (v[0] < 320 || v[1] < 200)
        return;
    *w = v[0];
    *h = v[1];
    if (bpp && (v[2] == 8 || v[2] == 16 || v[2] == 24 || v[2] == 32))
        *bpp = v[2];
}

#endif
