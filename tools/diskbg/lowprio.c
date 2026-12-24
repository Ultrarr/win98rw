/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08e: what a thread of a lower priority gets next to a busy one, for
 * Windows 98 too. One or two busy threads compute and never wait. The
 * other thread, of a lower priority, computes as well (compute), waits for
 * an event that a busy one sets every so many ms (event) or sleeps (sleep),
 * and computes a while after each wait. For each pair of priorities a line
 * says how late it ran after its wait, its part of the CPU, how often it got
 * it, for how long, and how long it went without. At the end: how soon a new
 * thread begins. Run through PROBE=LOWPRIO scripts/wndgap.sh. */
#include <windows.h>

#define TEST_MS 1500
enum { COMPUTE, EVENT, SLEEP };
static const char *const kinds[] = { "compute", "event", "sleep" };

static volatile LONG kind, nap, burn, stop;
static volatile LONG second;            /* the two busy threads: 1 = take turns, waiting for each other */
static volatile LONGLONG sent;
static HANDLE ev, begin[2], turn[2];
static DWORD unit;                      /* loops of 0.1 ms */

/* what a thread did: loops of 0.1 ms, and the times when somebody else ran */
static struct meter { LONG work, runs, gap; LONGLONG last; } low, busy[2];
static volatile LONG wakes, late_sum, late_max;

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}
static void fail(const char *what)
{
    char line[120];
    wsprintfA(line, "LOWPRIO FAIL %s error=%lu\r\n", what, GetLastError());
    emit(line);
    ExitProcess(1);
}
static LONGLONG now(void) { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; }
/* tenths of a ms; the counter runs at the timer chip's 1193182 Hz */
static LONG tenths(LONGLONG d) { return (LONG)d * 10 / 1193; }
static void loops(DWORD n) { for (volatile DWORD i = n; i; i--) ; }

static LONGLONG step(struct meter *m)
{
    loops(unit);
    LONGLONG n = now();
    LONG d = tenths(n - m->last);
    m->last = n;
    m->work++;
    if (d >= 10) {                      /* somebody else ran in between */
        m->runs++;
        if (d > m->gap) m->gap = d;
    }
    return n;
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    while (WaitForSingleObject(begin[0], INFINITE) == WAIT_OBJECT_0) {
        low.last = now();
        while (!stop) {
            if (kind != COMPUTE) {
                LONGLONG due = now() + (LONGLONG)nap * 1193;
                if (kind == EVENT) {
                    if (WaitForSingleObject(ev, 3000) != WAIT_OBJECT_0)
                        continue;
                    due = sent;
                } else {
                    Sleep((DWORD)nap);
                }
                LONG d = tenths(now() - due);
                if (stop) break;
                wakes++;
                late_sum += d;
                if (d > late_max) late_max = d;
                for (LONG i = burn * 10; i && !stop; i--) step(&low);
            } else {
                step(&low);
            }
        }
    }
    return 1;
}
static DWORD WINAPI helper(void *arg)
{
    (void)arg;
    while (WaitForSingleObject(begin[1], INFINITE) == WAIT_OBJECT_0) {
        busy[1].last = now();
        while (!stop) {
            if (second) {               /* its turn, 2 ms */
                WaitForSingleObject(turn[1], INFINITE);
                for (int i = 0; i < 20; i++) step(&busy[1]);
                SetEvent(turn[0]);
            } else {
                step(&busy[1]);
            }
        }
    }
    return 1;
}

static HANDLE wthread, hthread;
static void one(LONG k, LONG ms, LONG b, int pbusy, int plow, int two)
{
    char line[300];
    static const struct meter zero;
    low = busy[0] = busy[1] = zero;
    wakes = late_sum = late_max = stop = 0;
    kind = k;
    nap = ms;
    burn = b;
    second = two == 2;
    ResetEvent(turn[0]);
    ResetEvent(turn[1]);
    ResetEvent(ev);
    SetThreadPriority(wthread, plow);
    SetThreadPriority(hthread, pbusy);
    SetEvent(begin[0]);
    Sleep(20);                          /* it waits already, or computes */
    SetThreadPriority(GetCurrentThread(), pbusy);
    if (two) SetEvent(begin[1]);
    LONG before = low.work;
    LONGLONG t = now(), sig = t, n;
    busy[0].last = t;
    do {
        n = step(&busy[0]);
        if (two == 2 && busy[0].work % 20 == 0) {
            SetEvent(turn[1]);
            WaitForSingleObject(turn[0], INFINITE);
        }
        if (k == EVENT && n - sig >= (LONGLONG)ms * 1193) {
            sig = n;
            sent = n;
            SetEvent(ev);
        }
    } while (n - t < (LONGLONG)TEST_MS * 1193);
    LONG d = tenths(n - t), got = low.work - before, w = wakes, l = late_sum;
    stop = 1;
    SetEvent(turn[1]);
    SetThreadPriority(GetCurrentThread(), 0);
    SetThreadPriority(wthread, 0);
    SetEvent(ev);
    Sleep(200);
    ResetEvent(ev);
    wsprintfA(line, "LOWPRIO %s every=%ld burn=%ld busy_prio=%d%s prio=%d wakes=%ld late=%ld late_max=%ld share=%ld busy=%ld runs=%ld run=%ld gap_max=%ld busy_gap=%ld\r\n",
              kinds[k], ms, b, pbusy, two == 2 ? "turns" : two ? "x2" : "", plow, w, w ? l / w : -1, late_max, got * 100 / d,
              (busy[0].work + busy[1].work) * 100 / d, busy[0].runs, busy[0].runs ? got / busy[0].runs : 0, low.gap, busy[0].gap);
    emit(line);
}

/* how soon a new thread begins, by its priority */
static volatile LONG began;
static volatile LONGLONG began_at;
static DWORD WINAPI beginner(void *arg) { (void)arg; began_at = now(); began = 1; return 0; }
static void create(int prio)
{
    char line[200];
    LONG sum = 0, most = 0, before = 0, lost = 0;
    for (int i = 0; i < 12; i++) {
        DWORD id;
        for (int k = 90 + i * 50 % 230; k; k--) loops(unit);    /* at any place in the quantum */
        began = 0;
        LONGLONG t = now();
        HANDLE h = CreateThread(NULL, 0, beginner, NULL, prio ? CREATE_SUSPENDED : 0, &id);
        if (!h) fail("thread");
        if (prio) {
            SetThreadPriority(h, prio);
            t = now();
            ResumeThread(h);
        }
        before += began;
        while (!began && now() - t < 1193182 / 2) loops(unit);
        if (began) {
            LONG d = tenths(began_at - t);
            sum += d;
            if (d > most) most = d;
        } else {
            lost++;
        }
        WaitForSingleObject(h, 3000);
        CloseHandle(h);
    }
    wsprintfA(line, "LOWPRIO CreateThread prio=%d avg=%ld max=%ld before=%ld lost=%ld\r\n", prio, lost < 12 ? sum / (12 - lost) : -1, most, before, lost);
    emit(line);
}

void WINAPI start(void)
{
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    DWORD id;
    ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    begin[0] = CreateEventA(NULL, FALSE, FALSE, NULL);
    begin[1] = CreateEventA(NULL, FALSE, FALSE, NULL);
    turn[0] = CreateEventA(NULL, FALSE, FALSE, NULL);
    turn[1] = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!period || !ev || !begin[0] || !begin[1] || !turn[0] || !turn[1])
        fail("objects");
    emit("LOWPRIO start\r\n");
    ((UINT (WINAPI *)(UINT))period)(1);
    MSG m;
    for (DWORD t = GetTickCount(); GetTickCount() - t < 2000; Sleep(10))
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) ;
    LONG d = 0;
    for (int i = 0; i < 3; i++) {       /* the fastest of three */
        LONGLONG t = now();
        loops(100000);
        LONG x = tenths(now() - t);
        if (!i || x < d) d = x;
    }
    unit = 100000 / (DWORD)d;
    wthread = CreateThread(NULL, 0, worker, NULL, 0, &id);
    hthread = CreateThread(NULL, 0, helper, NULL, 0, &id);
    if (!wthread || !hthread)
        fail("thread");

    static const struct { signed char busy, low; } pairs[] = { { 0, 0 }, { 0, -1 }, { 0, -2 }, { 0, -15 }, { 1, 0 }, { 2, 0 }, { 2, -2 }, { 15, 0 } };
    static const struct { signed char kind, ms, burn; } cases[] = {
        { COMPUTE, 0, 0 }, { EVENT, 30, 0 }, { EVENT, 30, 5 }, { EVENT, 30, 25 }, { EVENT, 100, 50 }, { SLEEP, 10, 0 }, { SLEEP, 10, 5 },
    };
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++)
        for (unsigned p = 0; p < sizeof pairs / sizeof *pairs; p++)
            one(cases[c].kind, cases[c].ms, cases[c].burn, pairs[p].busy, pairs[p].low, 0);
    for (int two = 1; two <= 2; two++) {
        one(COMPUTE, 0, 0, 0, -1, two);
        one(COMPUTE, 0, 0, 0, -2, two);
        one(EVENT, 30, 0, 0, -1, two);
        one(EVENT, 30, 5, 0, -1, two);
        one(SLEEP, 10, 0, 0, -1, two);
    }
    create(0);
    create(-1);
    create(1);
    emit("LOWPRIO done\r\n");
    ExitProcess(0);
}
