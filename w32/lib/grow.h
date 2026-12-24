/* An array that grows: room for one more entry after the n it has.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GROW_H
#define GROW_H
/* array: the address of the pointer to it; cap: the entries it has room
 * for, doubled when they are used up (first to begin with). 0: no memory,
 * the array stays as it is. */
static inline int mem_room(void *array, u32 n, u32 *cap, u32 size, u32 first)
{
    void *old, *p;
    if (n < *cap)
        return 1;
    u32 more = *cap ? *cap * 2 : first;
    if (!(p = mem_alloc_raw(more * size)))
        return 0;
    memcpy(&old, array, sizeof old);
    if (n)
        memcpy(p, old, n * size);
    mem_free(old);
    memcpy(array, &p, sizeof p);
    *cap = more;
    return 1;
}
#endif
