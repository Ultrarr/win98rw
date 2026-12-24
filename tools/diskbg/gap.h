/* How long something keeps the other programs from running: a busy peer
 * process notes the longest time between two of its turns, and a thread
 * with the highest priority how late it wakes from Sleep(10). For the
 * probes *GAP.EXE; GAP, the probe's name, comes first.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GAP_H
#define GAP_H
#include "../../tests/lib/guest.h"

struct shared { volatile DWORD ready, stop, active, seen, rounds, gap, last; };
static struct shared *s;
static volatile DWORD quit, ticks, late;
static HANDLE gap_peer, gap_tick;

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[240];
        wsprintfA(line, GAP " FAIL %s error=%lu\r\n", what, GetLastError());
        debug_out(line);
        ExitProcess(1);
    }
}

static DWORD since(DWORD now, DWORD last) { return (LONG)(now - last) > 0 ? now - last : 0; }

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = GetTickCount();
        if (!s->active)
            continue;
        DWORD gap = since(now, s->last);
        if (gap > s->gap)
            s->gap = gap;
        s->last = now;
        ++s->rounds;
        s->seen = 1;
    }
}

static DWORD WINAPI ticker(void *arg)
{
    (void)arg;
    while (!quit) {
        DWORD t = GetTickCount();
        Sleep(10);
        DWORD dt = since(GetTickCount(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

/* the last word of the command line */
static int option(const char *word)
{
    const char *cl = GetCommandLineA();
    int n = lstrlenA(cl), k = lstrlenA(word);
    return n > k && cl[n - k - 1] == ' ' && !lstrcmpiA(cl + n - k, word);
}

/* first of all: the peer process stays in here */
static void gap_init(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, GAP);
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    if (option("peer")) {
        peer();
        ExitProcess(0);
    }
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    UINT (WINAPI *period)(UINT) = mm ? (void *)GetProcAddress(mm, "timeBeginPeriod") : NULL;
    check(period != NULL, "WINMM");
    period(1);
}

/* the peer and the thread, and their end */
static void gap_start(void)
{
    char self[MAX_PATH], cmd[MAX_PATH + 8];
    PROCESS_INFORMATION pi;
    DWORD id;                           /* Windows 98 wants a place for it */
    GetModuleFileNameA(NULL, self, sizeof self);
    wsprintfA(cmd, "%s peer", self);
    check(spawn(self, cmd, NULL, &pi), "peer");
    gap_peer = pi.hProcess;
    while (!s->ready)
        Sleep(1);
    gap_tick = CreateThread(NULL, 0, ticker, NULL, 0, &id);
    check(gap_tick && SetThreadPriority(gap_tick, THREAD_PRIORITY_TIME_CRITICAL), "ticker");
}
static void gap_stop(void)
{
    s->stop = quit = 1;
    WaitForSingleObject(gap_peer, 5000);
    WaitForSingleObject(gap_tick, 5000);
}

/* a measurement: the time it starts */
static DWORD begin(void)
{
    s->seen = 0;
    s->last = GetTickCount();
    s->active = 1;
    while (!s->seen)
        Sleep(1);
    s->rounds = s->gap = 0;
    ticks = late = 0;
    return s->last = GetTickCount();
}

/* its end: "GAP label ms= gap_ms= late_ms= peer=", more text after the
 * label (NULL: none); returns the milliseconds */
static DWORD end_with(const char *label, const char *more, DWORD start)
{
    DWORD now = GetTickCount();
    s->active = 0;
    DWORD tail = since(now, s->last), gap = s->gap, count = s->rounds;
    Sleep(20);                  /* the ticker reports its last wake */
    char line[240];
    wsprintfA(line, GAP " %s%s ms=%lu gap_ms=%lu late_ms=%lu peer=%lu\r\n", label, more ? more : "", since(now, start),
              tail > gap ? tail : gap, late, count);
    debug_out(line);
    return since(now, start);
}
static inline DWORD end(const char *label, DWORD start) { return end_with(label, NULL, start); }

/* One operation of a list, which returns 0 when it fails: first by itself
 * (its time goes to *alone), then with the peer. */
static inline void gap_op(const char *name, int (*fn)(void), DWORD *alone, int with_peer)
{
    pump();
    Sleep(30);
    if (with_peer) {
        char t[40];
        DWORD start = begin();
        int ok = fn();
        wsprintfA(t, " alone_ms=%lu", *alone);
        end_with(name, t, start);
        check(ok, name);
    } else {
        DWORD start = GetTickCount();
        check(fn(), name);
        *alone = since(GetTickCount(), start);
    }
}

#endif
