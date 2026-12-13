/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <string.h>
#include "../../w32/gdi32/bank.h"

static unsigned char src[1280 * 480], dst[sizeof src], expected[sizeof src];
static unsigned calls, gran, fail_at;

static unsigned char *select_window(unsigned pos)
{
    unsigned base = pos * gran;
    assert(base < sizeof dst && !(base & 65535));
    return ++calls == fail_at ? NULL : dst + base;
}

int main(void)
{
    for (unsigned i = 0; i < sizeof src; ++i)
        src[i] = 1 + i % 251;
    /* GD5429, 640x480 at 8 and 16 bpp. Check the short final bank too. */
    gran = 4096;
    for (unsigned pitch = 640; pitch <= 1280; pitch *= 2) {
        calls = 0;
        assert(bank_copy(src, 16, pitch, 0, pitch, 480, select_window));
        assert(calls == pitch / 128);
        memcpy(expected, src, pitch * 480);
        assert(!memcmp(dst, expected, sizeof dst));
    }
    /* The first row straddles a bank. Respect the pitch and leave the
     * bytes outside the rectangle untouched, even in the same window. */
    memset(dst, 0, sizeof dst);
    memset(expected, 0, sizeof expected);
    gran = 16384;
    calls = 0;
    assert(bank_copy(src, 4, 1280, 65530, 12, 3, select_window));
    assert(calls == 2);
    for (unsigned i = 65530; i < 65530 + 3 * 1280; i += 1280)
        memcpy(expected + i, src + i, 12);
    assert(!memcmp(dst, expected, sizeof dst));
    /* A failed switch must not overwrite the previously selected bank. */
    memset(dst, 0, sizeof dst);
    calls = 0;
    fail_at = 2;
    assert(!bank_copy(src, 4, 640, 0, 640, 480, select_window));
    assert(calls == 2 && !memcmp(dst, src, 65536) && !dst[65536]);
    return 0;
}
