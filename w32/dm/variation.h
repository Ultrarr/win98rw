/* DirectMusic variation selection shared by wave parts and style parts.
 * Recomputing a choice from the pass keeps split Play calls consistent.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_VARIATION_H
#define DM_VARIATION_H

static u32 variation_rank(u32 mask, u32 index)
{
    while (index--)
        mask &= mask - 1;
    return mask & (0u - mask);
}

static u32 variation_draw(u32 seed, u32 index)
{
    u32 n = seed + index * 2654435769u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    n *= 3266489917u;
    return n ^ (n >> 16);
}

static u32 variation_bit(u32 mask, u32 pass, u32 mode, u32 seed)
{
    if (!(mask & (mask - 1)))
        return mask;
    u32 count = 0;
    for (u32 bits = mask; bits; bits &= bits - 1)
        count++;

    switch (mode) {
    case DMUS_VARIATIONT_RANDOM:
        return variation_rank(mask, variation_draw(seed, pass) % count);
    case DMUS_VARIATIONT_NO_REPEAT:
        /* Even passes are independent. For an odd pass exclude both
         * neighbours, so seeking never has to replay earlier choices. */
        if (count == 2)
            return variation_rank(mask, (variation_draw(seed, 0) + pass) & 1);
        if (pass & 1) {
            u32 left = variation_rank(mask, variation_draw(seed, pass - 1) % count);
            u32 right = variation_rank(mask, variation_draw(seed, pass + 1) % count);
            mask &= ~(left | right);
            count -= left == right ? 1 : 2;
        }
        return variation_rank(mask, variation_draw(seed, pass) % count);
    case DMUS_VARIATIONT_RANDOM_ROW: {
        /* Draw without replacement within this row of at most 32 bits. */
        u32 first = pass - pass % count;
        for (u32 i = first; i < pass; i++) {
            mask &= ~variation_rank(mask, variation_draw(seed, i) % count);
            count--;
        }
        return variation_rank(mask, variation_draw(seed, pass) % count);
    }
    case DMUS_VARIATIONT_RANDOM_START:
        pass = pass % count + variation_draw(seed, 0) % count;
        break;
    }
    return variation_rank(mask, pass % count);
}
#endif
