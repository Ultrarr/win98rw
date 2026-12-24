/* SPDX-License-Identifier: GPL-2.0-or-later
 * Two threads that want the CPU next to the checks: one computes and gives
 * its turn away (the diagnostic kernel that switches at every send would wait
 * a quantum of it each time), one wakes every millisecond. */
static volatile LONG spun, stop;

static DWORD WINAPI spinner(void *arg)
{
    (void)arg;
    while (!stop)
        if (!(++spun & 0xFFF))
            Sleep(0);
    return 0;
}
static DWORD WINAPI waker(void *arg)
{
    (void)arg;
    while (!stop)
        Sleep(1);
    return 0;
}
