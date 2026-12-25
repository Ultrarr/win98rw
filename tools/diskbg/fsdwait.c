/* SPDX-License-Identifier: GPL-2.0-or-later
 * Callers that wait in ring 0 for one file system driver (docs/cleanroom/
 * ifsmgr.md, "A driver's calls on a stack of their own"): whose turn comes
 * first, what becomes of a call whose thread or program ends, what others can
 * do with the same volume meanwhile, and what is left of the memory. The
 * files are on D:, on a slow disk (scripts/flushgap.sh, PROBE=FSDWAIT). */
#include <windows.h>
#define GAP "FSDWAIT"
#include "gap.h"

#define KIB 1024
static BYTE data[512 * KIB], back[32 * KIB];
static char self[MAX_PATH];

static BYTE at(DWORD seed, DWORD i) { return (BYTE)(i * 5 + (i >> 9) + seed * 31); }

static HANDLE file(const char *name, DWORD how)
{
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    check(h != INVALID_HANDLE_VALUE, name);
    return h;
}

/* the first n bytes of the file, written with this seed */
static void put(HANDLE h, DWORD seed, DWORD n)
{
    BYTE buf[4 * KIB];
    DWORD got;
    for (DWORD i = 0; i < n; i += sizeof buf) {
        for (DWORD k = 0; k < sizeof buf; k++)
            buf[k] = at(seed, i + k);
        check(WriteFile(h, buf, sizeof buf, &got, NULL) && got == sizeof buf, "write");
    }
}

static void same(const char *name, DWORD seed, DWORD n)
{
    HANDLE h = file(name, OPEN_EXISTING);
    DWORD got, wrong = 0;
    check(GetFileSize(h, NULL) == n, name);
    for (DWORD i = 0; i < n; i += got) {
        check(ReadFile(h, back, sizeof back, &got, NULL) && got, "read");
        for (DWORD k = 0; k < got; k++)
            wrong += back[k] != at(seed, i + k);
    }
    CloseHandle(h);
    check(!wrong, name);
}

/* ------------------------------------------------------- whose turn it is */

#define CALLERS 6
static const int prio[CALLERS] = { THREAD_PRIORITY_BELOW_NORMAL, THREAD_PRIORITY_NORMAL, THREAD_PRIORITY_NORMAL,
                                   THREAD_PRIORITY_ABOVE_NORMAL, THREAD_PRIORITY_NORMAL, THREAD_PRIORITY_HIGHEST };
static HANDLE files[32];
static volatile LONG ended, in;
static volatile DWORD order[32], failed;

static DWORD WINAPI caller(void *arg)
{
    DWORD i = (DWORD)arg;
    InterlockedIncrement((LONG *)&in);
    if (!FlushFileBuffers(files[i]))
        failed++;
    order[InterlockedIncrement((LONG *)&ended) - 1] = i;
    return 0;
}

static HANDLE begin_thread(LPTHREAD_START_ROUTINE fn, DWORD arg)
{
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, fn, (void *)arg, CREATE_SUSPENDED, &id);
    check(t != NULL, "thread");
    return t;
}

/* caller 0 is at a long flush when the others come, one after another */
static void turns(void)
{
    HANDLE t[CALLERS];
    char name[] = "D:\\FWT0.DAT", line[120];
    int n;
    ended = in = 0;
    for (DWORD i = 0; i < CALLERS; i++) {
        name[6] = (char)('0' + i);
        files[i] = file(name, CREATE_ALWAYS);
        put(files[i], i, i ? 16 * KIB : 512 * KIB);
        t[i] = begin_thread(caller, i);
        SetThreadPriority(t[i], prio[i]);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (DWORD i = 0; i < CALLERS; i++) {
        ResumeThread(t[i]);
        while ((DWORD)in <= i)
            Sleep(1);
        Sleep(i ? 5 : 40);
    }
    n = wsprintfA(line, "FSDWAIT turns early=%ld order", ended);
    for (DWORD i = 0; i < CALLERS; i++)
        check(WaitForSingleObject(t[i], 30000) == WAIT_OBJECT_0, "a caller's end");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    for (DWORD i = 0; i < CALLERS; i++) {
        n += wsprintfA(line + n, " %lu", order[i]);
        CloseHandle(t[i]);
        CloseHandle(files[i]);
    }
    wsprintfA(line + n, " failed=%lu\r\n", failed);
    debug_out(line);
    check(!failed, "turns");
    for (DWORD i = 0; i < CALLERS; i++) {
        name[6] = (char)('0' + i);
        same(name, i, i ? 16 * KIB : 512 * KIB);
        check(DeleteFileA(name), "delete");
    }
}

/* ------------------------------------------- ends in the middle of a call */

static DWORD WINAPI writes_on(void *arg)
{
    char name[] = "D:\\FWE0.DAT";
    DWORD got, i = (DWORD)arg;
    name[6] = (char)((option("endless") ? 'A' : 'X') + i);
    HANDLE h = file(name, CREATE_ALWAYS);
    for (;;) {
        in = 1;
        SetFilePointer(h, 0, NULL, FILE_BEGIN);
        if (!WriteFile(h, data, i & 1 ? 32 * KIB : 512, &got, NULL) || !FlushFileBuffers(h))
            failed++;
    }
    return 0;
}

static DWORD memory(void)
{
    MEMORYSTATUS m = { .dwLength = sizeof m };
    GlobalMemoryStatus(&m);
    return m.dwAvailPhys / KIB;
}

/* a program that never stops writing and flushing in three threads */
static void endless(void)
{
    for (DWORD i = 1; i < 3; i++)
        ResumeThread(begin_thread(writes_on, i));
    writes_on(0);
}

static void ends(void)
{
    char line[120], name[] = "D:\\FWE0.DAT", cmd[MAX_PATH + 12];
    DWORD left = 0, deleted = 0;
    for (DWORD i = 0; i < 12; i++) {        /* a thread, at another moment each time */
        in = 0;
        HANDLE t = begin_thread(writes_on, i & 1);
        ResumeThread(t);
        while (!in)
            Sleep(1);
        Sleep(15 + i * 7);
        check(TerminateThread(t, 3), "TerminateThread");
        check(WaitForSingleObject(t, 10000) == WAIT_OBJECT_0, "a thread's end");
        CloseHandle(t);
        HANDLE h = file("D:\\FWNEXT.DAT", CREATE_ALWAYS);   /* the volume works */
        put(h, i, 4 * KIB);
        check(FlushFileBuffers(h), "flush after an end");
        CloseHandle(h);
        same("D:\\FWNEXT.DAT", i, 4 * KIB);
    }
    wsprintfA(line, "FSDWAIT threads ended=12 failed=%lu\r\n", failed);
    debug_out(line);
    for (DWORD i = 0; i < 6; i++) {         /* a program with three callers */
        PROCESS_INFORMATION pi;
        wsprintfA(cmd, "%s endless", self);
        check(spawn(self, cmd, NULL, &pi), "program");
        Sleep(400 + i * 30);
        check(TerminateProcess(pi.hProcess, 9), "TerminateProcess");
        check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "a program's end");
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        for (DWORD k = 0; k < 3; k++) {     /* its files are closed */
            name[6] = (char)('A' + k);
            if (DeleteFileA(name))
                deleted++;
            else if (GetLastError() != ERROR_FILE_NOT_FOUND)
                left++;
        }
    }
    wsprintfA(line, "FSDWAIT programs ended=6 deleted=%lu left=%lu\r\n", deleted, left);
    debug_out(line);
    check(deleted && !left && !failed, "ends");
}

/* ------------------------------------ DOS programs that write and commit */

static void windows(void)
{
    char line[120], cmd[] = "DOSPRMPT.EXE C:\\FLUSHDOS.COM", name[] = "D:\\FGD0.MRK";
    static const char *const files_of[] = { "D:\\FGDOS.DAT", "D:\\FGDOSS.DAT", "D:\\FGDOSR.DAT" };
    DWORD left = 0, t0;
    for (DWORD i = 0; i < 2; i++) {         /* its window closes in the middle of a call, the program goes on to its end */
        PROCESS_INFORMATION pi;
        check(spawn(NULL, cmd, "D:\\", &pi), "FLUSHDOS.COM");
        Sleep(2700 + i * 190);
        check(TerminateProcess(pi.hProcess, 9), "the window's end");
        check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "the window's end");
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        HANDLE h = file("D:\\FWNEXT.DAT", CREATE_ALWAYS);
        put(h, i, 4 * KIB);
        check(FlushFileBuffers(h), "flush next to a DOS program");
        CloseHandle(h);
        same("D:\\FWNEXT.DAT", i, 4 * KIB);
        name[6] = '3';                      /* the mark of its end */
        for (t0 = GetTickCount(); GetFileAttributesA(name) == ~0u; Sleep(50))
            check(GetTickCount() - t0 < 20000, "the DOS program's end");
        Sleep(500);
        for (name[6] = '0'; name[6] < '4'; name[6]++)
            left += !DeleteFileA(name);
        for (DWORD k = 0; k < 3; k++)
            left += !DeleteFileA(files_of[k]);
    }
    wsprintfA(line, "FSDWAIT windows ended=2 left=%lu\r\n", left);
    debug_out(line);
    check(!left, "windows");
}

/* ------------------------------------------------ the volume meanwhile */

static volatile DWORD stop, rounds;

static DWORD WINAPI busy(void *arg)
{
    HANDLE h = (HANDLE)arg;
    while (!stop) {
        SetFilePointer(h, 0, NULL, FILE_BEGIN);
        put(h, 7, 128 * KIB);
        if (!FlushFileBuffers(h))
            failed++;
        rounds++;
    }
    return 0;
}

static void meanwhile(void)
{
    char name[40], line[120];
    WIN32_FIND_DATAA f;
    DWORD n = 0, seen = 0, t0;
    HANDLE h = file("D:\\FWBUSY.DAT", CREATE_ALWAYS), t = begin_thread(busy, (DWORD)h), d;
    ResumeThread(t);
    gap_start();
    t0 = begin();
    check(CreateDirectoryA("D:\\FWDIR", NULL), "directory");
    for (DWORD i = 0; i < 12; i++) {
        wsprintfA(name, "D:\\FWDIR\\A longer name %lu.dat", i);
        d = file(name, CREATE_NEW);
        put(d, i, 4 * KIB);
        CloseHandle(d);
        n++;
    }
    d = FindFirstFileA("D:\\FWDIR\\*.dat", &f);
    check(d != INVALID_HANDLE_VALUE, "find");
    do
        seen++;
    while (FindNextFileA(d, &f));
    FindClose(d);
    for (DWORD i = 0; i < 12; i++) {
        wsprintfA(name, "D:\\FWDIR\\A longer name %lu.dat", i);
        same(name, i, 4 * KIB);
        check(DeleteFileA(name), "delete");
    }
    check(RemoveDirectoryA("D:\\FWDIR"), "remove");
    wsprintfA(line, " files=%lu seen=%lu busy_kib=%lu", n, seen, rounds * 128);
    end_with("meanwhile", line, t0);
    gap_stop();
    stop = 1;
    check(WaitForSingleObject(t, 20000) == WAIT_OBJECT_0 && !failed && seen == n, "meanwhile");
    CloseHandle(t);
    CloseHandle(h);
    same("D:\\FWBUSY.DAT", 7, 128 * KIB);
    DeleteFileA("D:\\FWBUSY.DAT");
}

/* ---------------------------------------------------- a crowd of callers */

#define CROWD 24
static DWORD WINAPI one_of(void *arg)
{
    DWORD i = (DWORD)arg;
    char name[] = "D:\\FWCA.DAT";
    name[6] = (char)('A' + i);
    HANDLE h = file(name, CREATE_ALWAYS);
    put(h, i, 32 * KIB);
    if (!FlushFileBuffers(h))
        failed++;
    CloseHandle(h);
    InterlockedIncrement((LONG *)&ended);
    return 0;
}

static void crowd(void)
{
    char line[120], name[] = "D:\\FWCA.DAT";
    HANDLE t[CROWD];
    DWORD low = ~0u, before = memory(), t0 = GetTickCount();
    ended = 0;
    for (DWORD i = 0; i < CROWD; i++)
        t[i] = begin_thread(one_of, i);
    for (DWORD i = 0; i < CROWD; i++)
        ResumeThread(t[i]);
    while (ended < CROWD) {
        DWORD now = memory();
        if (now < low)
            low = now;
        check(GetTickCount() - t0 < 60000, "the crowd's end");
        Sleep(5);
    }
    t0 = GetTickCount() - t0;
    for (DWORD i = 0; i < CROWD; i++) {
        WaitForSingleObject(t[i], 10000);
        CloseHandle(t[i]);
    }
    for (DWORD i = 0; i < CROWD; i++) {
        name[6] = (char)('A' + i);
        same(name, i, 32 * KIB);
        check(DeleteFileA(name), "delete");
    }
    Sleep(1500);
    wsprintfA(line, "FSDWAIT crowd callers=%u failed=%lu ms=%lu free_kib=%lu lowest=%lu after=%lu\r\n", CROWD, failed, t0,
              before, low, memory());
    debug_out(line);
    check(!failed, "crowd");
}

void WINAPI start(void)
{
    static char back_cmd[MAX_PATH + 12];
    PROCESS_INFORMATION pi;
    GetModuleFileNameA(NULL, self, sizeof self);
    if (option("endless")) {
        endless();
        ExitProcess(0);
    }
    if (option("restart")) {               /* the machine restarts while three threads flush */
        wsprintfA(back_cmd, "%s endless", self);
        check(spawn(self, back_cmd, NULL, &pi), "program");
        Sleep(6000);
        debug_out("FSDWAIT restarts\r\n");
        ExitWindowsEx(EWX_REBOOT | EWX_FORCE, 0);
        Sleep(20000);
        ExitProcess(0);
    }
    gap_init();
    debug_out("FSDWAIT start\r\n");
    Sleep(3000);                            /* the desktop has settled */
    turns();
    turns();
    crowd();
    crowd();
    meanwhile();
    ends();
    windows();
    Sleep(4000);                            /* what a driver writes behind is on the disk */
    debug_out("FSDWAIT done\r\n");
    ExitProcess(0);
}
