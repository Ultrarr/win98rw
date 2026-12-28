/* SysEx clone ownership under allocation failure.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef short s16;
typedef int MUSIC_TIME;

static int left, live;
static void *mem_alloc(u32 size)
{
    if (!left--)
        return NULL;
    live++;
    return malloc(size ? size : 1);
}
static void mem_free(void *p)
{
    live--;
    free(p);
}

#include "../../w32/dm/events.h"

int main(void)
{
    u8 bytes[] = { 1, 2, 3, 4 };
    struct sysx source[] = { { 1, 2, 2, bytes }, { 2, 3, 0, bytes }, { 4, 5, 2, bytes + 2 } };
    for (u32 i = 0; i <= 3; i++) {
        struct sysx events[3];
        memcpy(events, source, sizeof events);
        struct list copy = { events, 3 };
        left = i;
        assert(clone_sysex(&copy) == (i == 3));
        assert(copy.n == i);
        for (u32 j = 0; j < i; j++) {
            assert(events[j].data != source[j].data && events[j].len == source[j].len);
            assert(!memcmp(events[j].data, source[j].data, source[j].len));
            if (events[j].len)
                events[j].data[0] = 0;
        }
        free_sysex(copy.p, copy.n);
        assert(live == 0 && bytes[0] == 1 && bytes[2] == 3);
    }
    puts("sysextest: PASS");
    return 0;
}
