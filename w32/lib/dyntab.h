/* Tables that grow on demand: KERNEL32's processes, threads, handles,
 * sync objects and VirtualAlloc regions, USER32's windows, GDI32's
 * objects.
 *
 * Address space for the most entries a table may ever hold is reserved
 * once, in the shared arena (every process sees the same table), and its
 * pages are committed only as the table grows. Entries never move, so a
 * pointer to one stays good, and a table costs memory only for the pages
 * that hold entries. An index stays an index: a lookup is one load more
 * than a fixed array's (the base), with the same bounds check (cap).
 *
 * KERNEL32 grows its own tables with tab_grow (k32.c); USER32 and GDI32
 * call it through W98RW_TableGrow (dyntab_grow in w32/lib/mini.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DYNTAB_H
#define DYNTAB_H

struct dyntab {
    unsigned char *base;    /* the reservation (NULL until the first entry) */
    unsigned esize;         /* bytes per entry */
    unsigned cap;           /* entries usable now: committed and zeroed when first touched */
    unsigned max;           /* entries it may ever have (what the handle format allows) */
    unsigned committed;     /* bytes committed from base */
};
#define DYNTAB_INIT(type, n) { 0, sizeof(type), 0, (n), 0 }

#endif
