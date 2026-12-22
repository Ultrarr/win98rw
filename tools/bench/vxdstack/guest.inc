/* SPDX-License-Identifier: GPL-2.0-or-later
 * Same guest on both kernels. V14_SLOTS and V14_ROUNDS follow cost.inc. Only the cost kernel varies the stack.
 * Keep IRQs available between requests by timing each block in ring 3.
 */
#ifndef V14_SLOTS
#define V14_SLOTS 3
#define V14_ROUNDS 9
#endif

static int v14_reverse(HANDLE h)
{
    DWORD n = 0;
    char buf[16] = { 0 };
    return DeviceIoControl(h, 1, "abcdef", 6, buf, sizeof buf, &n, NULL)
        && n == 6 && same(buf, "fedcba", 6);
}

static int v14_bench(HANDLE h)
{
    LARGE_INTEGER freq, start, end;
    struct counts c;
    DWORD ticks[V14_ROUNDS][V14_SLOTS];
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart != 1193182 ||
        !QueryPerformanceCounter(&end))
        return 0;
    for (unsigned i = 0; i < V14_SLOTS; i++)
        if (!v14_reverse(h))
            return 0;
    for (unsigned round = 0; round < V14_ROUNDS; round++) {
        for (unsigned pos = 0; pos < V14_SLOTS; pos++) {
            if (!QueryPerformanceCounter(&start) || start.QuadPart < end.QuadPart)
                return 0;
            for (unsigned i = 0; i < 128; i++)
                if (!v14_reverse(h))
                    return 0;
            if (!QueryPerformanceCounter(&end) || end.QuadPart <= start.QuadPart ||
                end.QuadPart - start.QuadPart > 0xffffffffLL)
                return 0;
            ticks[round][(round + pos) % V14_SLOTS] = (DWORD)(end.QuadPart - start.QuadPart);
        }
    }
    if (!counts(h, &c) || c.inits != 1 || c.opens != 1 || c.closes != 0)
        return 0;
    note("V14 QPC=%lu block=128 warm=%lu calls=%lu", freq.LowPart, (DWORD)V14_SLOTS,
         (DWORD)(V14_SLOTS * V14_ROUNDS * 128));
    for (DWORD i = 0; i < V14_ROUNDS; i++) {
#if V14_SLOTS == 7
        const DWORD *t = ticks[i];
        note("V14 round=%lu A=%lu B=%lu C=%lu D=%lu E=%lu F=%lu G=%lu", i + 1,
             t[0], t[1], t[2], t[3], t[4], t[5], t[6]);
#else
        note("V14 round=%lu A=%lu B=%lu C=%lu", i + 1, ticks[i][0], ticks[i][1], ticks[i][2]);
#endif
    }
    return 1;
}
