/* DLS download allocation and padding, without a sound device.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;
static int fail;
static void *mem_grow(void *p, u32 size)
{
    return fail ? NULL : realloc(p, size);
}

#include "../../w32/dm/dlbuild.h"

int main(void)
{
    struct bld b = { 0 };
    u8 data[512];
    memset(data, 0x51, sizeof data);
    fail = 1;
    assert(add(&b, "wave", 4) == NO_INDEX);
    assert(!b.mem && !b.size && !b.n);
    fail = 0;
    assert(add(&b, "wave", 4) == 0);
    fail = 1;
    assert(!add_samples(&b, data, sizeof data, 3, 2));
    assert(b.n == 1 && b.size == 4 && !memcmp(b.mem, "wave", 4));
    fail = 0;
    assert(!add_samples(&b, data, sizeof data, ~0u, 2));
    assert(!add_samples(&b, data, ~0u, 0, 1));
    assert(add(&b, NULL, ~0u) == NO_INDEX);
    assert(add_samples(&b, data, sizeof data, 3, 2));
    assert(b.n == 2 && b.off[1] == 4 && b.size == 8 + sizeof data + 6);
    u32 size;
    memcpy(&size, b.mem + 4, 4);
    assert(size == sizeof data && !memcmp(b.mem + 8, data, size));
    for (u32 i = 8 + size; i < b.size; i++)
        assert(!b.mem[i]);
    for (u32 i = 2; i < 1024; i++)
        assert(add(&b, NULL, 1) == i && !(b.off[i] & 3));
    assert(add(&b, NULL, 1) == NO_INDEX && b.n == 1024);
    free(b.mem);
    puts("dlbuildtest: PASS");
    return 0;
}
