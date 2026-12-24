/* GUIDs as text, after mini.h and windows.h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_GUIDSTR_H
#define W98RW_GUIDSTR_H

#define GUID_TEXT 39                    /* characters of "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" and the NUL */

/* in capitals */
static inline void guid_str(const GUID *g, char *s)
{
    const BYTE *d = g->Data4;
    snprintf_(s, GUID_TEXT, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2, g->Data3,
              d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
}

/* the 36 characters at s without the braces; 0: that is no GUID (*g is not touched) */
static inline int guid_from(const char *s, GUID *g)
{
    BYTE b[16];
    for (int i = 0; i < 16; i++, s += 2) {
        if ((i == 4 || i == 6 || i == 8 || i == 10) && *s++ != '-')
            return 0;
        int h = hexval(s[0]), l = h < 0 ? -1 : hexval(s[1]);
        if (l < 0)
            return 0;
        b[i] = (BYTE)(h << 4 | l);
    }
    g->Data1 = (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
    g->Data2 = (WORD)(b[4] << 8 | b[5]);
    g->Data3 = (WORD)(b[6] << 8 | b[7]);
    memcpy(g->Data4, b + 8, 8);
    return 1;
}
#endif
