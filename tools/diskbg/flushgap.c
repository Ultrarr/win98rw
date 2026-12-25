/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b: how long writes and FlushFileBuffers hold the others up. A peer
 * process counts and a high-priority thread sleeps 10 ms at a time, as in
 * LOADGAP. Then what a flush does to its file when others write, close,
 * reopen or end the caller meanwhile. "FLUSHGAP verify" reads the files
 * after a restart. "FLUSHGAP small" only times 100 flushes of 32 KiB. Run
 * through scripts/flushgap.sh on a disposable disk. */
#include <windows.h>
#define GAP "FLUSHGAP"
#include "gap.h"

static BYTE data[1024 * 1024], back[65536];

static int alone;                   /* no peer: how long the calls take by themselves */

static DWORD start_timing(void) { return alone ? GetTickCount() : begin(); }

static DWORD timed(const char *label, DWORD start)
{
    if (!alone)
        return end(label, start);
    DWORD ms = since(GetTickCount(), start);
    char line[160];
    wsprintfA(line, "FLUSHGAP alone %s ms=%lu\r\n", label, ms);
    debug_out(line);
    return ms;
}

/* what byte i of the file with this seed is */
static BYTE at(DWORD seed, DWORD i) { return (BYTE)(i * 7 + (i >> 8) + (i >> 16) * 3 + seed); }

static HANDLE file(const char *name, DWORD how)
{
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    check(h != INVALID_HANDLE_VALUE, name);
    return h;
}

static void fill(DWORD seed)
{
    for (DWORD i = 0; i < sizeof data; i++)
        data[i] = at(seed, i);
}

static void put(HANDLE h, DWORD bytes, DWORD part)
{
    DWORD n;
    for (DWORD i = 0; i < bytes; i += part)
        check(WriteFile(h, data + i, part, &n, NULL) && n == part, "write");
}

static void same(const char *name, DWORD seed, DWORD bytes)
{
    HANDLE h = file(name, OPEN_EXISTING);
    DWORD n, wrong = 0;
    check(GetFileSize(h, NULL) == bytes, "size");
    for (DWORD i = 0; i < bytes; i += n) {
        check(ReadFile(h, back, sizeof back, &n, NULL) && n, "read");
        for (DWORD k = 0; k < n; k++)
            wrong += back[k] != at(seed, i + k);
    }
    CloseHandle(h);
    check(!wrong, name);
}

/* bytes in calls of part, then the flush */
static void pair(const char *name, const char *label, DWORD seed, DWORD bytes, DWORD part)
{
    char what[40];
    fill(seed);
    HANDLE h = file(name, CREATE_ALWAYS);
    wsprintfA(what, "%s-write", label);
    DWORD t = start_timing();
    put(h, bytes, part);
    DWORD a = timed(what, t);
    wsprintfA(what, "%s-flush", label);
    t = start_timing();
    check(FlushFileBuffers(h), "flush");
    DWORD b = timed(what, t);
    CloseHandle(h);
    wsprintfA(what, "FLUSHGAP %s%s-sum ms=%lu\r\n", alone ? "alone " : "", label, a + b);
    debug_out(what);
}

static void small(void)
{
    HANDLE h = file("C:\\FGSMALL.DAT", CREATE_ALWAYS);
    fill(9);
    DWORD t = start_timing();
    for (int i = 0; i < 20; i++) {
        put(h, 512, 512);
        check(FlushFileBuffers(h), "flush");
    }
    timed("small-commits", t);
    CloseHandle(h);
}

/* A small file written over and flushed again and again, each flush by
 * itself: the middle one, the longest and how many took more than 50 ms.
 * One flush is several requests to the disk, and a caller that comes back
 * late from each of them loses that much every time. */
#define COMMITS 100
static void commits(void)
{
    static DWORD ms[COMMITS];
    DWORD late50 = 0;
    char line[160];
    HANDLE h = file("C:\\FGAGAIN.DAT", CREATE_ALWAYS);
    fill(10);
    DWORD all = start_timing();
    for (int i = 0; i < COMMITS; i++) {
        SetFilePointer(h, 0, NULL, FILE_BEGIN);
        put(h, 32768, 32768);
        DWORD t = GetTickCount();
        check(FlushFileBuffers(h), "flush");
        DWORD one = since(GetTickCount(), t);
        late50 += one > 50;
        int k = i;
        for (; k && ms[k - 1] > one; k--)
            ms[k] = ms[k - 1];
        ms[k] = one;
    }
    timed("32k-flushes", all);
    CloseHandle(h);
    wsprintfA(line, "FLUSHGAP %s32k-flush median_ms=%lu p90_ms=%lu worst_ms=%lu over_50=%lu of=%lu\r\n",
              alone ? "alone " : "", ms[COMMITS / 2], ms[COMMITS * 9 / 10], ms[COMMITS - 1], late50, (DWORD)COMMITS);
    debug_out(line);
}

/* ------------------------------------------- others during a flush */

struct job { HANDLE h; volatile DWORD in, done, ok, err, calls, stop; };

static DWORD WINAPI flusher(void *p)
{
    struct job *j = p;
    j->in = 1;
    BOOL ok = FlushFileBuffers(j->h);
    j->err = ok ? 0 : GetLastError();
    j->ok = (DWORD)ok;
    j->done = 1;
    return 0;
}

static DWORD WINAPI writer(void *p)
{
    struct job *j = p;
    DWORD n = 0;
    j->ok = 1;
    for (DWORD i = 0; i < 1048576 && j->ok && !j->stop; i += 32768) {
        j->in = 1;                  /* in the call */
        j->ok = (DWORD)WriteFile(j->h, data + i, 32768, &n, NULL);
        j->err = j->ok ? 0 : GetLastError();
        j->in = 0;
        j->calls += n / 32768;
    }
    j->done = 1;
    return 0;
}

/* A flush goes on in a thread; 1 if it lets this one run before its end */
static HANDLE flushing(struct job *j, HANDLE h, DWORD *during)
{
    ZeroMemory(j, sizeof *j);
    j->h = h;
    HANDLE t = CreateThread(NULL, 0, flusher, j, 0, NULL);
    check(t != NULL, "thread");
    while (!j->in)
        Sleep(1);
    Sleep(20);
    *during = !j->done;
    return t;
}

static void told(const char *what, DWORD during, const struct job *j)
{
    char line[120];
    wsprintfA(line, "FLUSHGAP %s during=%lu ok=%lu error=%lu\r\n", what, during, j->ok, j->err);
    debug_out(line);
}

static void others(void)
{
    struct job j;
    DWORD during, n, code;
    /* closed and opened again: the flush keeps its result, the file its bytes */
    fill(1);
    HANDLE h = file("C:\\FGCLOSE.DAT", CREATE_ALWAYS);
    put(h, 262144, 32768);
    HANDLE t = flushing(&j, h, &during);
    CloseHandle(h);
    same("C:\\FGCLOSE.DAT", 1, 262144);
    HANDLE again = file("C:\\FGOTHER.DAT", CREATE_ALWAYS);      /* may get the same handle */
    fill(2);
    put(again, 4096, 4096);
    WaitForSingleObject(t, 30000);
    CloseHandle(t);
    told("close", during, &j);
    check(j.done && (j.ok || j.err == ERROR_INVALID_HANDLE), "close during a flush");
    CloseHandle(again);
    same("C:\\FGCLOSE.DAT", 1, 262144);
    same("C:\\FGOTHER.DAT", 2, 4096);

    /* a write that waits for room in the cache while its handle is closed
     * and another file gets the number: that file stays empty */
    DWORD hit = 0, size;
    for (int i = 0; i < 6; i++) {
        h = file("C:\\FGROOM.DAT", CREATE_ALWAYS);
        ZeroMemory(&j, sizeof j);
        j.h = h;
        t = CreateThread(NULL, 0, writer, &j, 0, NULL);
        check(t != NULL, "thread");
        /* it stays in one call while this thread sleeps: it waits there */
        do {
            n = j.calls;
            Sleep(3);
            during = j.in && j.calls == n;
        } while (!j.done && !(during && n >= 10));
        j.stop = 1;
        CloseHandle(h);
        again = file("C:\\FGROOM2.DAT", CREATE_ALWAYS);
        during &= !j.done;
        WaitForSingleObject(t, 30000);
        CloseHandle(t);
        size = GetFileSize(again, NULL);
        CloseHandle(again);
        if (during)
            hit += again == h;
        check(size == 0 && (j.ok || j.err == ERROR_INVALID_HANDLE), "write to a reused handle");
        h = file("C:\\FGROOM.DAT", OPEN_EXISTING);
        size = GetFileSize(h, NULL);
        CloseHandle(h);
        check(size == j.calls * 32768, "size after a close");
    }
    char line[100];
    wsprintfA(line, "FLUSHGAP reused=%lu of 6 ok=%lu error=%lu\r\n", hit, j.ok, j.err);
    debug_out(line);

    /* the file written on during the flush */
    fill(3);
    h = file("C:\\FGMORE.DAT", CREATE_ALWAYS);
    put(h, 262144, 32768);
    t = flushing(&j, h, &during);
    for (DWORD i = 262144; i < 524288; i += 4096)
        check(WriteFile(h, data + i, 4096, &n, NULL) && n == 4096, "write on");
    WaitForSingleObject(t, 30000);
    CloseHandle(t);
    told("more", during, &j);
    check(j.done && j.ok, "writes during a flush");
    CloseHandle(h);
    same("C:\\FGMORE.DAT", 3, 524288);

    /* the flushing thread ended, then the file flushed again; two at once */
    fill(4);
    h = file("C:\\FGEND.DAT", CREATE_ALWAYS);
    put(h, 262144, 32768);
    t = flushing(&j, h, &during);
    TerminateThread(t, 7);
    WaitForSingleObject(t, 30000);
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    told("end", during, &j);
    check(code == (j.done ? 0 : 7), "thread's end");
    SetFilePointer(h, 0, NULL, FILE_BEGIN);
    put(h, 262144, 32768);
    t = flushing(&j, h, &during);
    check(FlushFileBuffers(h), "second flush");
    WaitForSingleObject(t, 30000);
    CloseHandle(t);
    told("two", during, &j);
    check(j.done && j.ok, "two flushes");
    CloseHandle(h);
    same("C:\\FGEND.DAT", 4, 262144);
}

/* the last thing before the machine is stopped: what was flushed must be there */
static void last(void)
{
    fill(5);
    HANDLE h = file("C:\\FGLAST.DAT", CREATE_ALWAYS);
    put(h, 262144, 32768);
    check(FlushFileBuffers(h), "flush");
    debug_out("FLUSHGAP done\r\n");
}

static void verify(void)
{
    same("C:\\FGCLOSE.DAT", 1, 262144);
    same("C:\\FGOTHER.DAT", 2, 4096);
    same("C:\\FGMORE.DAT", 3, 524288);
    same("C:\\FGEND.DAT", 4, 262144);
    same("C:\\FGLAST.DAT", 5, 262144);
    same("C:\\FGPAST.DAT", 6, 1048576);
    debug_out("FLUSHGAP verify done\r\n");
}

static void timings(void)
{
    pair("C:\\FGHALF.DAT", "256k", 7, 262144, 32768);
    pair("C:\\FGLARGE.DAT", "1m", 8, 1048576, 32768);
    pair("C:\\FGPARTS.DAT", "128k-calls", 8, 1048576, 131072);
    pair("C:\\FGPAST.DAT", "one-call", 6, 1048576, 1048576);
    small();
}

void WINAPI start(void)
{
    gap_init();
    if (option("verify")) {
        verify();
        ExitProcess(0);
    }
    debug_out("FLUSHGAP start\r\n");
    fill(0);
    Sleep(3000);                /* the desktop has settled */
    int only = option("small");     /* the small files alone */
    alone = 1;
    if (only)
        commits();
    else
        timings();
    alone = 0;
    gap_start();
    if (only) {
        commits();
        gap_stop();
        debug_out("FLUSHGAP done\r\n");
        ExitProcess(0);
    }
    DWORD t = start_timing();
    Sleep(250);
    timed("idle", t);
    timings();
    gap_stop();
    others();
    last();
    ExitProcess(0);
}
