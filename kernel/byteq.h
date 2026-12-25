/* SPDX-License-Identifier: GPL-2.0-or-later
 * A ring of bytes: what came from, or goes to, a serial line or the
 * keyboard controller. The size is a power of two. */
#ifndef BYTEQ_H
#define BYTEQ_H
#include "types.h"

struct byteq { u8 *b; u32 size, r, n; };    /* n bytes from r on */
#define BYTEQ(name, len) static u8 name##_b[len] LAZY(queue); static struct byteq name = { name##_b, len, 0, 0 }

static inline u32 bq_room(const struct byteq *q) { return q->size - q->n; }

/* the oldest byte; there is one */
static inline u8 bq_get(struct byteq *q)
{
    u8 c = q->b[q->r];
    q->r = (q->r + 1) & (q->size - 1);
    q->n--;
    return c;
}

/* there is room */
static inline void bq_put(struct byteq *q, u8 c)
{
    q->b[(q->r + q->n++) & (q->size - 1)] = c;
}

/* up to n bytes into p: how many there were */
static inline u32 bq_read(struct byteq *q, u8 *p, u32 n)
{
    u32 k = 0;
    while (k < n && q->n)
        p[k++] = bq_get(q);
    return k;
}
#endif
