/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b: how long writes and FlushFileBuffers hold the others up. A peer
 * process counts and a high-priority thread sleeps 10 ms at a time, as in
 * LOADGAP. Then what a flush does to its file when others write, close,
 * reopen or end the caller meanwhile. "FLUSHGAP verify" reads the files
 * after a restart. "FLUSHGAP small" only times 100 flushes of 32 KiB,
 * "FLUSHGAP dos" the flushes of FLUSHDOS.COM in a DOS window, "FLUSHGAP dirs"
 * calls that read directories (the script makes them on the disk). With "d:" before
 * the other word (or alone) the files are on D:. Run through
 * scripts/flushgap.sh on a disposable disk. */
#include <windows.h>
#define GAP "FLUSHGAP"
#include "gap.h"

static BYTE data[1024 * 1024], back[65536];

static int on_d;                    /* the files are on D: */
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

static const char *place(const char *name)
{
    static char path[MAX_PATH];
    lstrcpyA(path, name);
    if (on_d)
        path[0] = 'D';
    return path;
}

static HANDLE file(const char *name, DWORD how)
{
    HANDLE h = CreateFileA(place(name), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how,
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

/* 1 MiB and the close, which writes it out on a removable disk */
static void closed(void)
{
    fill(6);
    HANDLE h = file("C:\\FGPAST.DAT", CREATE_ALWAYS);
    put(h, 1048576, 65536);
    DWORD t = start_timing();
    CloseHandle(h);
    timed("1m-close", t);
    t = start_timing();
    check(CopyFileA(place("C:\\FGPAST.DAT"), on_d ? "D:\\FGCOPY.DAT" : "C:\\FGCOPY.DAT", FALSE), "copy");
    timed("1m-copy", t);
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

/* ------------------------------------------- a DOS program's flushes */

static void until_mark(int n)
{
    char name[] = "C:\\FGD0.MRK";
    name[6] = (char)('0' + n);
    DWORD t = GetTickCount();
    while (GetFileAttributesA(place(name)) == INVALID_FILE_ATTRIBUTES) {
        check(GetTickCount() - t < 60000, "the DOS program");
        Sleep(20);
    }
}

static void dos(void)
{
    static STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char cmd[] = "DOSPRMPT.EXE C:\\FLUSHDOS.COM";
    DWORD t, code = 1;
    si.cb = sizeof si;
    check(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, place("C:\\"), &si, &pi), "FLUSHDOS.COM");
    until_mark(0);
    t = start_timing();
    until_mark(1);
    timed("dos-256k-commits", t);
    t = start_timing();
    until_mark(2);
    timed("dos-small-commits", t);
    t = start_timing();
    until_mark(3);
    timed("dos-disk-reset", t);
    check(WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && !code,
          "the DOS program's end");
}

/* ------------------------------------------- directories not read before */

/* file k of the directory \\Tdir */
static const char *entry(int dir, int k)
{
    static char path[MAX_PATH];
    wsprintfA(path, "%c:\\T%X\\A file with a longer name %02d.txt", on_d ? 'D' : 'C', dir, k);
    return path;
}

#define ENTRIES 48                  /* of a directory (scripts/flushgap.sh) */

static int search(void)
{
    char all[] = "C:\\T0\\*.txt";
    WIN32_FIND_DATAA f;
    for (int d = 0; d < 2; d++) {
        all[4] = (char)('0' + d);
        HANDLE h = FindFirstFileA(place(all), &f);
        int n = 0;
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        do
            n++;
        while (FindNextFileA(h, &f));
        if (GetLastError() != ERROR_NO_MORE_FILES || !FindClose(h) || n != ENTRIES)
            return 0;
    }
    return 1;
}

static int attributes(void)
{
    for (int i = 0; i < 8; i++)
        if (GetFileAttributesA(entry(2 + i % 2, ENTRIES - 1 - i)) == INVALID_FILE_ATTRIBUTES)
            return 0;
    return GetFileAttributesA(entry(2, ENTRIES)) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

static int opened(void)
{
    for (int i = 0; i < 8; i++) {
        HANDLE h = CreateFileA(entry(4 + i % 2, ENTRIES - 1 - i), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE || !CloseHandle(h))
            return 0;
    }
    return 1;
}

static int created(void)
{
    for (int i = 0; i < 8; i++) {
        HANDLE h = CreateFileA(entry(6, ENTRIES + i), GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (h == INVALID_HANDLE_VALUE || !CloseHandle(h))
            return 0;
    }
    return 1;
}

static int renamed(void)
{
    char from[MAX_PATH];
    for (int i = 0; i < 4; i++) {
        lstrcpyA(from, entry(7, ENTRIES - 1 - i));
        if (!MoveFileA(from, entry(7, ENTRIES + i)) || !DeleteFileA(entry(7, i)))
            return 0;
    }
    return 1;
}

static void op(const char *name, int (*fn)(void))
{
    DWORD t = start_timing();
    int ok = fn();
    timed(name, t);
    check(ok, name);
}

static void dirs(void)
{
    static STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char cmd[] = "DOSPRMPT.EXE C:\\FLUSHDOS.COM dirs";
    DWORD t, code = 1;
    op("search", search);
    op("search-again", search);
    op("attributes", attributes);
    op("open", opened);
    op("create", created);
    op("rename-delete", renamed);
    si.cb = sizeof si;
    check(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, place("C:\\"), &si, &pi), "FLUSHDOS.COM");
    until_mark(0);
    t = start_timing();
    until_mark(1);
    timed("dos-search", t);
    t = start_timing();
    until_mark(2);
    timed("dos-open", t);
    check(WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && !code,
          "the DOS program's end");
}

static void dos_large(const char *name)
{
    HANDLE h = file(name, OPEN_EXISTING);
    DWORD n, wrong = 0;
    check(GetFileSize(h, NULL) == 1048576, "size");
    for (DWORD i = 0; i < 1048576; i += n) {
        check(ReadFile(h, back, 32768, &n, NULL) && n == 32768, "read");
        for (DWORD k = 0; k < n; k++)
            wrong += back[k] != (BYTE)(k * 7 + (k >> 8));
    }
    CloseHandle(h);
    check(!wrong, name);
}

static void dos_verify(void)
{
    dos_large("C:\\FGDOS.DAT");
    dos_large("C:\\FGDOSR.DAT");
    HANDLE h = file("C:\\FGDOSS.DAT", OPEN_EXISTING);
    check(GetFileSize(h, NULL) == 20 * 512, "size");
    CloseHandle(h);
    debug_out("FLUSHGAP verify done\r\n");
}

/* is this word on the command line, after the program's name? */
static int word(const char *w)
{
    char c[MAX_PATH];
    int k = lstrlenA(w);
    lstrcpynA(c, GetCommandLineA(), sizeof c);
    for (char *p = c; *p; p++)
        if (*p == ' ' && (p[k + 1] == ' ' || !p[k + 1])) {
            char old = p[k + 1];
            p[k + 1] = 0;
            int same = !lstrcmpiA(p + 1, w);
            p[k + 1] = old;
            if (same)
                return 1;
        }
    return 0;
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
    closed();
    small();
}

void WINAPI start(void)
{
    gap_init();
    on_d = word("d:");
    if (word("verify")) {
        if (word("dos"))
            dos_verify();
        else
            verify();
        ExitProcess(0);
    }
    debug_out("FLUSHGAP start\r\n");
    fill(0);
    Sleep(3000);                /* the desktop has settled */
    if (word("dos") || word("dirs")) {
        gap_start();
        DWORD t0 = start_timing();
        Sleep(250);
        timed("idle", t0);
        (word("dos") ? dos : dirs)();
        gap_stop();
        debug_out("FLUSHGAP done\r\n");
        ExitProcess(0);
    }
    int only = word("small");       /* the small files alone */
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
