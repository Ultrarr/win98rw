/* Does a file name match a mask with "*" and "?", as Windows 98 SE has it
 * (docs/cleanroom/lfn.md, "Wildcards")? For the long name and the 8.3 name each,
 * a file is found when either does. Shared by the kernel and KERNEL32.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

typedef unsigned short mask_u16;        /* UCS-2 */

/* "*" is any run of characters, "?" is one. "dot" lets the name go on with
 * a "." that it does not have. */
static inline int mask_run(const mask_u16 *p, int pn, const mask_u16 *s, int sn, int dot, mask_u16 (*up)(mask_u16))
{
    int pi = 0, si = 0, star = -1, from = 0, end = sn + dot;
    while (si < end) {
        mask_u16 c = si < sn ? s[si] : '.';
        if (pi < pn && p[pi] == '*') {
            star = pi++;
            from = si;
        } else if (pi < pn && (p[pi] == '?' || up(p[pi]) == up(c))) {
            pi++, si++;
        } else if (star >= 0) {
            pi = star + 1;
            si = ++from;
        } else
            return 0;
    }
    while (pi < pn && p[pi] == '*')
        pi++;
    return pi == pn;
}

static inline int mask_all(const mask_u16 *p, int pn)
{
    return (pn == 1 && p[0] == '*') || (pn == 3 && p[0] == '*' && p[1] == '.' && p[2] == '*');
}

static inline int mask_match(const mask_u16 *p, int pn, const mask_u16 *s, int sn, mask_u16 (*up)(mask_u16))
{
    int pdots = 0, sdots = 0;
    if (mask_all(p, pn))
        return 1;
    for (int i = 0; i < pn; i++)
        pdots += p[i] == '.';
    for (int i = 0; i < sn; i++)
        sdots += s[i] == '.';
    if (sn && sdots == sn && sn <= 2)
        sdots = -1;                     /* "." and "..": no extension, and no dot after them */
    if (pn > 1 && p[pn - 1] == '.' && pdots == 1) {
        if (sdots > 0)
            return 0;                   /* the only dot is the last character: names without an extension */
        pn--;
    }
    return mask_run(p, pn, s, sn, 0, up) || (!sdots && mask_run(p, pn, s, sn, 1, up));
}

/* The length of a mask without what does not count at its end: spaces, and
 * all but one of several dots. */
static inline int mask_trim(const mask_u16 *p, int n)
{
    while (n && p[n - 1] == ' ')
        n--;
    while (n > 1 && p[n - 1] == '.' && p[n - 2] == '.')
        n--;
    return n;
}
