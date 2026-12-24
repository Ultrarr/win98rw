/* Where surfaces go in a rectangular video memory heap (w32/ddraw/rectheap.c),
 * against Windows 98 SE with S3MM.DRV on a Trio64: the random sequences of
 * VMPROBE /R (tools/vmprobe) are repeated here, and a checksum of every
 * column, row and count of free bytes must be the one of SE's log. With a
 * log of VMPROBE /R as argument, replays that log line by line and prints
 * its checksums.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include "../../w32/ddraw/rectheap.c"

#define SLOTS 400
#define HEAPS 2

/* The driver's two heaps at 640x480 with 1 MiB for the desktop and the rest,
 * by depth: rows from the start of the primary, height. */
static const DWORD heaps[2][HEAPS][2] = {
    { { 564, 2712 }, { 498, 14 } },
    { { 538, 1100 }, { 497, 15 } },
};

static int bpp = 1;                     /* bytes per pixel */
static struct { int used, heap; DWORD x, y, w, h; } slot[SLOTS];
static DWORD sum;
static int fails;

static void fail(const char *what, long at)
{
    if (fails++ < 20)
        printf("recttest: %s (%ld)\n", what, at);
}

static void add(DWORD v)
{
    for (int i = 0; i < 4; i++)
        sum = (sum ^ (v >> 8 * i & 255)) * 16777619u;
}

static void start(void)
{
    rect_reset();
    for (int i = 0; i < HEAPS; i++)
        if (!rect_heap(i, 640 * (DWORD)bpp, heaps[bpp - 1][i][1]))
            fail("no heap", i);
    memset(slot, 0, sizeof slot);
    sum = 2166136261u;
}

static int make(int i, DWORD w, DWORD h)
{
    for (int k = 0; k < HEAPS; k++) {
        DWORD x, y;
        if (!rect_alloc(k, w * (DWORD)bpp, h, &x, &y))
            continue;
        if (x + w * (DWORD)bpp > 640 * (DWORD)bpp || y + h > heaps[bpp - 1][k][1])
            fail("outside the heap", i);
        for (int j = 0; j < SLOTS; j++)
            if (slot[j].used && slot[j].heap == k && x < slot[j].x + slot[j].w && slot[j].x < x + w * (DWORD)bpp &&
                y < slot[j].y + slot[j].h && slot[j].y < y + h)
                fail("two surfaces overlap", i);
        slot[i].used = 1;
        slot[i].heap = k;
        slot[i].x = x;
        slot[i].y = y;
        slot[i].w = w * (DWORD)bpp;
        slot[i].h = h;
        add(x);
        add(y + heaps[bpp - 1][k][0]);
        add(rect_free_bytes());
        return 1;
    }
    add(~0u);
    add(rect_free_bytes());
    return 0;
}

static void drop(int i)
{
    rect_free(slot[i].heap, slot[i].x, slot[i].y);
    slot[i].used = 0;
    add(rect_free_bytes());
}

/* everything released: one rectangle per heap again */
static void finish(void)
{
    for (int i = 0; i < SLOTS; i++)
        if (slot[i].used)
            drop(i);
    if (rect_free_bytes() != 640 * (DWORD)bpp * (heaps[bpp - 1][0][1] + heaps[bpp - 1][1][1]))
        fail("bytes lost", (long)rect_free_bytes());
}

static DWORD seed;
static DWORD rnd(DWORD n)
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % n;
}

static const struct { const char *name; int steps; DWORD wmax, hmax, keep; } kinds[5] = {
    { "large", 300, 320, 200, 40 },
    { "middle", 600, 200, 100, 120 },
    { "small", 800, 64, 64, 400 },
    { "wide", 300, 640, 60, 60 },
    { "low", 600, 300, 12, 200 },
};

/* of SE: VMPROBE /R, /R1 at 640x480x8, /R /D, /R2 /D at 640x480x16 */
static const struct { int bpp; DWORD run, sum[5]; } se[] = {
    { 1, 0, { 0xc6ff7266, 0xfe0c314f, 0xde9f82c3, 0x517086ba, 0x4504e52b } },
    { 1, 1, { 0x00264721, 0x0a4fc929, 0x87842fcf, 0x68532c2e, 0xef3844ba } },
    { 2, 0, { 0xb163f608, 0xbb1e7352, 0x3486d772, 0x49f2803b, 0xba8afebf } },
    { 2, 2, { 0x02ebabc8, 0xfb0fa002, 0x653a1d9b, 0xcbde2a32, 0xb33ae11e } },
};

static void random_heaps(void)
{
    for (unsigned r = 0; r < sizeof se / sizeof *se; r++)
        for (int k = 0; k < 5; k++) {
            bpp = se[r].bpp;
            start();
            seed = 10 * se[r].run + (DWORD)k + 1;
            for (int n = 0; n < kinds[k].steps; n++) {
                int i = (int)rnd(kinds[k].keep);
                if (slot[i].used)
                    drop(i);
                else {
                    DWORD h = 1 + rnd(kinds[k].hmax), w = 1 + rnd(kinds[k].wmax);
                    make(i, w, h);
                }
            }
            if (sum != se[r].sum[k]) {
                printf("recttest: %s, run %u at %d bytes per pixel: %08x, SE %08x\n", kinds[k].name, (unsigned)se[r].run,
                       bpp, (unsigned)sum, (unsigned)se[r].sum[k]);
                fails++;
            }
            finish();
        }
}

/* how many surfaces of one size fit, and the bytes left */
static void fills(void)
{
    static const struct { int bpp; DWORD w, h, n, free; } f[] = {
        { 1, 64, 64, 420, 24320 }, { 1, 320, 240, 22, 55040 }, { 1, 100, 30, 540, 59840 }, { 1, 33, 33, 1312, 12800 },
        { 2, 64, 64, 170, 34560 }, { 2, 320, 240, 8, 198400 }, { 2, 100, 30, 216, 131200 }, { 2, 33, 33, 561, 94264 },
    };
    for (unsigned i = 0; i < sizeof f / sizeof *f; i++) {
        DWORD n = 0, x, y;
        bpp = f[i].bpp;
        start();
        for (int k = 0; k < HEAPS; k++)
            while (rect_alloc(k, f[i].w * (DWORD)bpp, f[i].h, &x, &y))
                n++;
        if (n != f[i].n || rect_free_bytes() != f[i].free) {
            printf("recttest: %ux%u: %u fit, %u bytes left; SE %u, %u\n", (unsigned)f[i].w, (unsigned)f[i].h, (unsigned)n,
                   (unsigned)rect_free_bytes(), (unsigned)f[i].n, (unsigned)f[i].free);
            fails++;
        }
    }
}

static int replay(const char *name)
{
    char line[256], title[256] = "";
    FILE *f = fopen(name, "r");
    if (!f) {
        perror(name);
        return 1;
    }
    long at = 0, steps = 0;
    start();
    while (fgets(line, sizeof line, f)) {
        unsigned p, w, h, caps, x, y, left;
        int i;
        at++;
        if (sscanf(line, "pitch %u", &p) == 1)
            bpp = (int)p / 640;
        else if (!strncmp(line, "==", 2)) {
            if (*title)
                printf("%08x %s\n", (unsigned)sum, title);
            snprintf(title, sizeof title, "%d %.200s", bpp, line);
            title[strcspn(title, "\r\n")] = 0;
            start();
        } else if (sscanf(line, "c %d %u %u %x %u %u %u %u", &i, &w, &h, &caps, &x, &y, &p, &left) == 8) {
            steps++;
            if (!make(i, w, h) || slot[i].x != x || slot[i].y + heaps[bpp - 1][slot[i].heap][0] != y ||
                rect_free_bytes() != left)
                fail("placed elsewhere in this line of the log", at);
        } else if (sscanf(line, "c %d %u %u %x fail %x %u", &i, &w, &h, &caps, &x, &left) == 6) {
            steps++;
            if (w <= 640 && caps == 0x4040 && make(i, w, h))
                fail("fits, but not in this line of the log", at);
        } else if (sscanf(line, "r %d %u", &i, &left) == 2) {
            steps++;
            drop(i);
            if (rect_free_bytes() != left)
                fail("other free bytes than in this line of the log", at);
        }
    }
    fclose(f);
    printf("recttest: %ld steps\n", steps);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (replay(argv[1]))
            return 1;
    } else {
        random_heaps();
        fills();
    }
    printf("recttest: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
