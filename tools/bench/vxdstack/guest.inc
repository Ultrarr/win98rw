/* SPDX-License-Identifier: GPL-2.0-or-later
 * Same guest on both kernels. Only the cost kernel varies the stack.
 * Keep IRQs available between requests by timing each block in ring 3.
 */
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
    DWORD ticks[9][3];
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart != 1193182 ||
        !QueryPerformanceCounter(&end))
        return 0;
    for (unsigned i = 0; i < 3; i++)
        if (!v14_reverse(h))
            return 0;
    for (unsigned round = 0; round < 9; round++) {
        for (unsigned pos = 0; pos < 3; pos++) {
            if (!QueryPerformanceCounter(&start) || start.QuadPart < end.QuadPart)
                return 0;
            for (unsigned i = 0; i < 128; i++)
                if (!v14_reverse(h))
                    return 0;
            if (!QueryPerformanceCounter(&end) || end.QuadPart <= start.QuadPart ||
                end.QuadPart - start.QuadPart > 0xffffffffLL)
                return 0;
            ticks[round][(round + pos) % 3] = (DWORD)(end.QuadPart - start.QuadPart);
        }
    }
    if (!counts(h, &c) || c.inits != 1 || c.opens != 1 || c.closes != 0)
        return 0;
    note("V14 QPC=%lu block=128 warm=3 calls=3456", freq.LowPart);
    for (DWORD i = 0; i < 9; i++)
        note("V14 round=%lu A=%lu B=%lu C=%lu", i + 1, ticks[i][0], ticks[i][1], ticks[i][2]);
    return 1;
}
