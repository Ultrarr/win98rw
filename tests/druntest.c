/* DRUNTEST.EXE - a DOS program that asks for DPMI gets the whole machine
 * (docs/DOSRUN.md): the desktop goes out of memory as an LZ4 image and
 * comes back when the program ends.
 *   - a window, a second thread and 3 MiB of memory (random, text,
 *     zeros) are what the desktop has;
 *   - DPMITEST.COM /T /D (a 32-bit DPMI client; /D: with the real-mode
 *     IRQ and callback checks a DOS VM has) runs through CreateProcess,
 *     with the image where the kernel chooses (W98RW_DOSRUN=AUTO), then on
 *     disk (DISK), then in memory (RAM);
 *   - each time: the program's exit code is 0, the handover happened,
 *     the memory, the window and the thread are as they were, the free
 *     memory is what it was;
 *   - before that a DOS window whose program never ends (DOSHANG.COM) is
 *     ended from outside: a DOS machine it left would keep the handover off;
 *   - a DOS program without DPMI (XMSTEST.COM) runs without a handover,
 *     and with W98RW_DOSRUN=OFF or unset (the default) DPMITEST runs next
 *     to the desktop, in a DOS machine with DPMI of its own.
 * The switch times are reported. "DRUNTEST /T" writes to the debug
 * console; the exit code is the failed check, 0 = pass. "DRUNTEST /M"
 * only measures the three handovers of the desktop as it is (no memory of
 * its own; scripts/dosrun-measure.sh starts it from the shell).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#define TEST "DRUNTEST"
#include "lib/test.h"

typedef unsigned int u32;

#define MEM (3u << 20)
static u32 *mem;
static volatile LONG ticks;

static int measure;

static u32 sum(void)
{
    u32 h = 2166136261u;
    if (!mem)
        return h;
    for (u32 i = 0; i < MEM / 4; i++)
        h = (h ^ mem[i]) * 16777619u;
    return h;
}

static DWORD WINAPI ticker(LPVOID arg)
{
    (void)arg;
    for (;;) {
        InterlockedIncrement((LONG *)&ticks);
        Sleep(1);
    }
    return 0;
}

static BOOL (WINAPI *info)(DWORD *);

static DWORD avail(void)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return (DWORD)m.dwAvailPhys;
}

/* runs line (a DOS program) and returns its exit code; *in: the info */
static DWORD run(const char *line, DWORD *in)
{
    static char cmd[128];
    lstrcpyA(cmd, line);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    for (u32 i = 0; i < sizeof si; i++)
        ((char *)&si)[i] = 0;
    si.cb = sizeof si;
    DWORD code = 0xFFFF;
    CHECK(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "CreateProcess %s", line);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    for (int i = 0; i < 8; i++)
        in[i] = 0;
    CHECK(info(in), "W98RW_DosRunInfo");
    return code;
}

static DWORD machines(void)
{
    DWORD ax = 0xD903, bx = 0;      /* INT 2Fh AX=D903h: BX = DOS machines, ours too */
    __asm__ volatile("int $0x2f" : "+a"(ax), "+b"(bx) : : "ecx", "edx", "memory", "cc");
    return bx & 0xFFFF;
}

/* a DOS window ended from outside: its machine goes too */
static void window_killed(void)
{
    static char cmd[] = "DOSPRMPT.EXE C:\\DOSHANG.COM S";
    static STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD vms = machines(), t0 = GetTickCount();
    si.cb = sizeof si;
    DeleteFileA("C:\\DOSHANG.DAT");
    CHECK(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "CreateProcess %s", cmd);
    while (GetFileAttributesA("C:\\DOSHANG.DAT") == INVALID_FILE_ATTRIBUTES && GetTickCount() - t0 < 30000)
        Sleep(20);
    CHECK(machines() == vms + 1, "DOSHANG does not run in a DOS machine");
    CHECK(TerminateProcess(pi.hProcess, 9), "TerminateProcess");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    for (t0 = GetTickCount(); machines() != vms && GetTickCount() - t0 < 5000;)
        Sleep(10);
    CHECK(machines() == vms, "the DOS machine of an ended window is still there");
    CHECK(DeleteFileA("C:\\DOSHANG.DAT"), "the file of an ended window's program is still open");
    note("a DOS window ended from outside took its machine along");
}

static void handover(const char *mode, int want_disk)
{
    SetEnvironmentVariableA("W98RW_DOSRUN", mode);
    /* The kernel reads the disk in the background into at most two buffers
     * of up to 64 KiB (kernel/kio.c) and keeps each for 500 ms after its
     * read. Those of what ran just before (this program's start, the last
     * DOS program) would be missing from the free memory here and be back
     * by the time of the second look: they have to go first. */
    Sleep(700);
    DWORD in[8], before = avail(), count0;
    CHECK(info(in), "W98RW_DosRunInfo");
    count0 = in[6];
    u32 h = sum();
    LONG t0 = ticks;
    DWORD ms = GetTickCount();
    DWORD code = run("DPMITEST.COM /T /D", in);
    ms = GetTickCount() - ms;
    CHECK(code == 0, "DPMITEST failed with %lu (%s)", code, mode ? mode : "default");
    CHECK((in[0] & 1) && in[6] == count0 + 1, "no handover (flags %lx, count %lu)", in[0], in[6]);
    CHECK(!(in[0] & 4), "the image file could not be written");
    if (want_disk >= 0)
        CHECK(!!(in[0] & 2) == want_disk, "image %s, wanted %s", (in[0] & 2) ? "on disk" : "in memory",
              want_disk ? "on disk" : "in memory");
    CHECK(sum() == h, "the desktop's memory changed");
    Sleep(20);
    CHECK(ticks != t0, "the second thread does not run");
    CHECK(IsWindow(FindWindowA("DRUNTEST", NULL)), "the window is gone");
    /* the disk cache may have grown (to 1/32 of the memory at most) */
    MEMORYSTATUS ms_;
    ms_.dwLength = sizeof ms_;
    GlobalMemoryStatus(&ms_);
    DWORD after = avail(), cache = (DWORD)ms_.dwTotalPhys / 32;
    if (cache > 2048 * 1024)
        cache = 2048 * 1024;
    CHECK(after + cache + 64 * 1024 >= before && before + 64 * 1024 >= after,
          "free memory %lu KiB before, %lu KiB after", before >> 10, after >> 10);
    note("%s: desktop out in %lu ms, back in %lu ms; %lu KiB as %lu KiB of LZ4 %s; %lu KiB free for the program; %lu ms in all",
         mode ? mode : "default", (in[1] + 500) / 1000, (in[2] + 500) / 1000, in[3], in[4],
         (in[0] & 2) ? "on disk" : "in memory", in[5], ms);
}

void __stdcall start(void)
{
    measure = has(GetCommandLineA(), 'm');
    info = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DosRunInfo");
    CHECK(info != NULL, "no W98RW_DosRunInfo");

    WNDCLASSA wc;
    for (u32 i = 0; i < sizeof wc; i++)
        ((char *)&wc)[i] = 0;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "DRUNTEST";
    RegisterClassA(&wc);
    HWND w = CreateWindowA("DRUNTEST", "DRUNTEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 300, 200,
                           NULL, NULL, wc.hInstance, NULL);
    CHECK(w != NULL, "CreateWindow");
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);

    DWORD tid;
    CHECK(CreateThread(NULL, 0, ticker, NULL, 0, &tid) != NULL, "CreateThread");
    if (measure) {
        Sleep(3000);                /* the rest of the shell's [Startup] gets ready */
        handover("AUTO", -1);
        handover("DISK", 1);
        handover("RAM", 0);
        note("measured");
        ExitProcess(0);
    }
    mem = VirtualAlloc(NULL, MEM, MEM_COMMIT, PAGE_READWRITE);
    CHECK(mem != NULL, "VirtualAlloc");
    u32 x = 12345;
    for (u32 i = 0; i < MEM / 4; i++) {
        if (i < (1u << 20) / 4) {
            x = x * 1103515245u + 12345u;
            mem[i] = x;                             /* does not compress */
        } else if (i < (2u << 20) / 4) {
            mem[i] = 0x20202020u | (i % 977);       /* compresses */
        } else {
            mem[i] = (i % 4096) ? 0 : i;            /* mostly zeros */
        }
    }

    DWORD in[8];
    CHECK(info(in), "W98RW_DosRunInfo");
    DWORD count0 = in[6];
    Sleep(700);                     /* as in handover: XMSTEST compares the free memory too */
    DWORD code = run("XMSTEST.COM", in);
    CHECK(code == 0, "XMSTEST failed with %lu", code);
    CHECK(in[6] == count0, "a handover for a program without DPMI");
    window_killed();

    handover("AUTO", -1);
    handover("DISK", 1);
    handover("RAM", 0);

    SetEnvironmentVariableA("W98RW_DOSRUN", "OFF");
    code = run("DPMITEST.COM /T /D", in);
    CHECK(code == 0, "DPMITEST failed with %lu with W98RW_DOSRUN=OFF", code);
    CHECK(in[6] == count0 + 3, "a handover with W98RW_DOSRUN=OFF");
    SetEnvironmentVariableA("W98RW_DOSRUN", NULL);  /* the default: off as well */
    code = run("DPMITEST.COM /T /D", in);
    CHECK(code == 0, "DPMITEST failed with %lu with W98RW_DOSRUN unset", code);
    CHECK(in[6] == count0 + 3, "a handover with W98RW_DOSRUN unset (the default is off)");

    DestroyWindow(w);
    note("PASS");
    ExitProcess(0);
}
