/* DOSCYCLE.EXE - a DOS window opened and closed again and again, for the
 * 8 MiB check before dev goes to main (COORDINATION.md, item 3):
 *   - the program writes C:\DOSCYCLE.COM, a DOS program that only exits
 *     (INT 21h AX=4C00h), and starts it once to warm up: a DOS program a
 *     GUI program starts runs in a DOS window next to the desktop, as in
 *     GUITEST;
 *   - then it starts it ten times, and once more as the relaunch; each
 *     run must end by itself with exit code 0 within a minute;
 *   - after the warm-up and after each close it logs the free physical
 *     memory (GlobalMemoryStatus), 200 ms after the close;
 *   - after the last close a window of its own must answer a message
 *     within two seconds (the desktop still responds);
 *   - memory still taken after the last close, against the warm-up, must
 *     stay under LIMIT_KB: a DOS window that keeps a little more each time
 *     shows as a fall that grows with the runs.
 * It writes to the debug console (port E9h); the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

#define RUNS 10
#define LIMIT_KB 64

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "DOSCYCLE: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

static void fail(int no, const char *what)
{
    note("FAIL %d: %s (error %lu)", no, what, GetLastError());
    ExitProcess((UINT)no);
}

static DWORD free_kb(void)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return (DWORD)(m.dwAvailPhys / 1024);
}

/* one DOS window: start the program, wait for it to end, check its code */
static void run_once(int no)
{
    static STARTUPINFOA si;             /* static: zero without memset */
    PROCESS_INFORMATION pi;
    char cmd[] = "C:\\DOSCYCLE.COM";
    DWORD code = 1;
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(10 + no, "CreateProcess of the DOS program");
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0)
        fail(30 + no, "the DOS window did not close");
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code)
        fail(50 + no, "the DOS program's exit code");
    Sleep(200);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_USER + 1)
        return 0x1234;
    return DefWindowProcA(h, m, w, l);
}

void __stdcall start(void)
{
    /* MOV AX,4C00h; INT 21h */
    static const BYTE nop[] = { 0xB8, 0x00, 0x4C, 0xCD, 0x21 };
    HANDLE f = CreateFileA("C:\\DOSCYCLE.COM", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD done = 0;
    if (f == INVALID_HANDLE_VALUE || !WriteFile(f, nop, sizeof nop, &done, NULL) || done != sizeof nop)
        fail(1, "writing C:\\DOSCYCLE.COM");
    CloseHandle(f);

    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    note("%lu KiB of memory, %lu KiB free at the start", (DWORD)(m.dwTotalPhys / 1024), free_kb());

    run_once(0);
    DWORD warm = free_kb(), first = 0, last = 0, low = warm;
    note("warm-up: %lu KiB free after the close", warm);
    for (int i = 1; i <= RUNS + 1; i++) {
        run_once(i);
        last = free_kb();
        if (i == 1)
            first = last;
        if (last < low)
            low = last;
        note("%s %d: %lu KiB free after the close (%ld KiB against the warm-up)",
             i > RUNS ? "relaunch" : "run", i > RUNS ? 1 : i, last, (long)last - (long)warm);
    }

    static WNDCLASSA wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "DosCycle";
    if (!RegisterClassA(&wc))
        fail(2, "RegisterClass");
    HWND w = CreateWindowA("DosCycle", "DOSCYCLE", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, wc.hInstance, NULL);
    DWORD_PTR r = 0;
    if (!w || !SendMessageTimeoutA(w, WM_USER + 1, 0, 0, SMTO_ABORTIFHUNG, 2000, &r) || r != 0x1234)
        fail(3, "a window did not answer after the DOS windows");
    DestroyWindow(w);

    long kept = (long)warm - (long)last;
    note("after %d runs and the relaunch: %ld KiB kept against the warm-up, %ld against run 1, lowest %lu KiB free",
         RUNS, kept, (long)first - (long)last, low);
    if (kept > LIMIT_KB) {
        SetLastError(0);
        fail(4, "memory kept after the DOS windows closed");
    }
    DeleteFileA("C:\\DOSCYCLE.COM");
    note("PASS");
    ExitProcess(0);
}
