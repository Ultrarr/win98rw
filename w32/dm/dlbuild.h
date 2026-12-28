/* Constructing DLS download blocks, also used by tests/host/dlbuildtest.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_DLBUILD_H
#define DM_DLBUILD_H

/* The first object has index zero. No valid index may indicate failure. */
#define NO_INDEX (~0u)

struct bld {
    u8 *mem;
    u32 size, cap, n;
    u32 off[1024];
};

static u32 add(struct bld *b, const void *d, u32 len)
{
    if (b->n >= 1024 || b->size > ~0u - 3)
        return NO_INDEX;
    u32 at = (b->size + 3) & ~3u;
    if (len > ~0u - at)
        return NO_INDEX;
    if (at + len > b->cap) {
        u32 cap = at + len;
        if (cap <= (~0u - 256) / 2)
            cap = cap * 2 + 256;
        u8 *m = mem_grow(b->mem, cap);
        if (!m)
            return NO_INDEX;
        b->mem = m;
        b->cap = cap;
    }
    if (d)
        memcpy(b->mem + at, d, len);
    else
        memset(b->mem + at, 0, len);
    b->off[b->n] = at;
    b->size = at + len;
    return b->n++;
}

/* DMUS_WAVEDATA is the byte count followed by the samples and
 * the zero frames requested by the synth. */
static int add_samples(struct bld *b, const void *data, u32 size, u32 append, u32 frame)
{
    if (!frame || size > ~0u - 4 || append > (~0u - 4 - size) / frame)
        return 0;
    u32 i = add(b, NULL, 4 + size + append * frame);
    if (i == NO_INDEX)
        return 0;
    u8 *dst = b->mem + b->off[i];
    memcpy(dst, &size, 4);
    memcpy(dst + 4, data, size);
    return 1;
}

#endif
