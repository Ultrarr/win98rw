/* Variation selection for style and wave parts, independent of COM.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
enum { DMUS_VARIATIONT_SEQUENTIAL, DMUS_VARIATIONT_RANDOM, DMUS_VARIATIONT_RANDOM_START,
       DMUS_VARIATIONT_NO_REPEAT, DMUS_VARIATIONT_RANDOM_ROW };
#include "../../w32/dm/variation.h"

static void check(u32 mask, u32 seed)
{
    u32 count = 0;
    for (u32 bits = mask; bits; bits &= bits - 1)
        count++;
    for (u32 mode = 0; mode <= DMUS_VARIATIONT_RANDOM_ROW; mode++) {
        u32 last = 0, row = 0;
        for (u32 i = 0; i < count * 5; i++) {
            u32 bit = variation_bit(mask, i, mode, seed);
            assert((bit & mask) && !(bit & (bit - 1)));
            if (mode == DMUS_VARIATIONT_NO_REPEAT && count > 1)
                assert(last != bit);
            if (mode == DMUS_VARIATIONT_SEQUENTIAL || mode == DMUS_VARIATIONT_RANDOM_START) {
                u32 next = mask & ~(last | (last - 1));
                if (last || mode == DMUS_VARIATIONT_SEQUENTIAL) {
                    if (!next)
                        next = mask;
                    assert(bit == (next & (0u - next)));
                }
            }
            row |= bit;
            if (i % count == count - 1) {
                if (mode == DMUS_VARIATIONT_RANDOM_ROW)
                    assert(row == mask);
                row = 0;
            }
            last = bit;
        }
        assert(variation_bit(0, 17, mode, seed) == 0);
        assert(variation_bit(mask, UINT32_MAX, mode, seed) & mask);
    }
}

int main(void)
{
    for (u32 i = 0; i < 64; i++) {
        check(0x80000000u, i);
        check(0xa, i);
        check(0x80000301u, i);
        check(0xffffffffu, i);
        check(0x80000003u, i);
    }
    puts("variationtest: PASS");
    return 0;
}
