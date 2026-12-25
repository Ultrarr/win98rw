/* The frame counter's arithmetic (w32/lib/framerate.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include "../../w32/lib/framerate.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("frtest: line %d: %s\n", __LINE__, #c); fails++; } } while (0)

#define PIT 1193182u

/* a step can be a tick of the clock too long */
static int near(unsigned rate, unsigned want) { return rate <= want + want / 100 && rate + want / 40 >= want; }

static int run(struct framerate *f, unsigned *t, unsigned step, int n)
{
    int fresh = 0;
    for (int i = 0; i < n; i++)
        fresh += fr_frame(f, *t += step);
    return fresh;
}

static void rates(unsigned freq, unsigned t)
{
    struct framerate f;
    fr_begin(&f, freq);
    CHECK(fr_average(&f) == 0);
    /* 20 frames a second; the clock may pass 2^32 on the way */
    CHECK(run(&f, &t, freq / 20, 1) == 0);
    int fresh = run(&f, &t, freq / 20 + 1, 200);
    CHECK(fresh >= 9 && fresh <= 10);
    CHECK(near(f.shown, 200) && near(f.lowest, 200) && near(f.highest, 200) && near(fr_average(&f), 200));
    /* a pause of 5 seconds spoils neither the lowest nor the average */
    t += freq * 5;
    CHECK(fr_frame(&f, t) == 0);
    CHECK(f.pauses == 1 && f.pause_ms >= 4990 && f.pause_ms <= 5010);
    run(&f, &t, freq / 10 + 1, 100);
    CHECK(near(f.shown, 100) && near(f.lowest, 100) && near(f.highest, 200));
    CHECK(fr_average(&f) > 145 && fr_average(&f) < 155);
    CHECK(f.nsamples >= 18 && f.nsamples <= 20);
    /* an unread report never overflows */
    run(&f, &t, freq / 10 + 1, 1000);
    CHECK(f.nsamples == FR_SAMPLES);
}

static int drawn(struct fr_updates *u, int l, int t, int r, int b, unsigned ms)
{
    struct fr_rect rc = { l, t, r, b };
    return fr_update(u, &rc, ms);
}

static void updates(void)
{
    /* the whole screen, then the pointer and a status bar over it */
    struct fr_updates u = { 0 };
    int n = 0;
    for (unsigned i = 0; i < 50; i++) {
        n += drawn(&u, 0, 0, 640, 480, i * 40);
        n += drawn(&u, 100, 100, 132, 132, i * 40 + 5);
        n += drawn(&u, 0, 400, 640, 480, i * 40 + 6);
    }
    CHECK(n == 50);
    /* in bands */
    u = (struct fr_updates){ 0 };
    n = 0;
    for (unsigned i = 0; i < 50; i++)
        for (int y = 0; y < 480; y += 48)
            n += drawn(&u, 0, y, 640, y + 48, i * 40 + (unsigned)y / 48);
    CHECK(n == 50);
    /* one thing that moves */
    u = (struct fr_updates){ 0 };
    n = 0;
    for (int i = 0; i < 50; i++)
        n += drawn(&u, i * 4, 50, i * 4 + 64, 114, (unsigned)i * 40);
    CHECK(n == 50);
    /* after a full screen only small things, now and then */
    n = drawn(&u, 0, 0, 640, 480, 10000);
    n += drawn(&u, 10, 10, 20, 20, 10200);
    n += drawn(&u, 300, 10, 320, 20, 10400);
    CHECK(n == 3);
}

int main(void)
{
    rates(PIT, 1000);
    rates(PIT, 0u - PIT * 3);
    rates(1000, 5);
    rates(10000000, 0);
    updates();
    if (!fails)
        printf("frtest: ok\n");
    return fails != 0;
}
