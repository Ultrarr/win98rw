/* SWAPTEST.EXE - paging to the swap file (kernel/swap.c, docs/SWAP.md):
 *   - DPMI 0500h reports a swap file (its pages at 20h, free ones at 24h)
 *     and more memory to allocate than is free;
 *   - the program commits the free memory and half of the swap file's
 *     room in 1 MiB blocks (more than the machine has), writes a pattern
 *     into every page and reads it all back, twice;
 *   - a file is written from memory that was paged out and read back into
 *     memory that was paged out (the kernel's disk transfers into a
 *     program's buffer: kfs.c disk_rw);
 *   - a second process (SWAPTEST /C) takes most of the memory while the
 *     first one waits: the first one's pages go out while its address
 *     space is not the running one, and are all there afterwards;
 *   - everything is freed: its slots in the file are free again, and the
 *     free memory is at least what it was.
 * "SWAPTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef unsigned int u32;

static int check_no, child;

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "SWAPTEST: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no + (child ? 50 : 0), __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no + (child ? 50 : 0)); } } while (0)

#define BLOCK (1u << 20)
#define MAX_BLOCKS 512

struct info { u32 largest, unlocked, locked, lin, total_unlocked, free, total, free_lin, swap, swap_free, r[2]; };

static void mem_info(struct info *i)
{
    for (u32 k = 0; k < sizeof *i / 4; k++)
        ((u32 *)i)[k] = 0xFFFFFFFFu;
    __asm__ volatile("int $0x31" :: "a"(0x0500), "D"(i) : "memory", "cc");
}

static u32 *blocks[MAX_BLOCKS];
static u32 nblocks;

/* every page gets a word made of its block, its page and the round */
static u32 word(u32 b, u32 p, u32 seed) { return (b * 2654435761u) ^ (p * 40503u) ^ seed; }

static void fill(u32 seed)
{
    for (u32 b = 0; b < nblocks; b++)
        for (u32 p = 0; p < BLOCK / 4096; p++) {
            u32 *q = blocks[b] + p * 1024;
            q[0] = word(b, p, seed);
            q[1023] = ~q[0];
            q[511] = b;
        }
}

static u32 verify(u32 seed)
{
    u32 bad = 0;
    for (u32 b = 0; b < nblocks; b++)
        for (u32 p = 0; p < BLOCK / 4096; p++) {
            u32 *q = blocks[b] + p * 1024;
            if (q[0] != word(b, p, seed) || q[1023] != ~q[0] || q[511] != b)
                bad++;
        }
    return bad;
}

/* commits up to n MiB in 1 MiB blocks: how many it got */
static u32 take(u32 n)
{
    while (nblocks < n && nblocks < MAX_BLOCKS) {
        u32 *p = VirtualAlloc(NULL, BLOCK, MEM_COMMIT, PAGE_READWRITE);
        if (!p)
            break;
        blocks[nblocks++] = p;
    }
    return nblocks;
}

static void give_back(void)
{
    while (nblocks)
        VirtualFree(blocks[--nblocks], 0, MEM_RELEASE);
}

static DWORD run_child(void)
{
    char exe[MAX_PATH], cmd[MAX_PATH + 8];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    wsprintfA(cmd, "%s /T /C", exe);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    for (u32 k = 0; k < sizeof si; k++)
        ((char *)&si)[k] = 0;
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0xFFFF;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0xFFFE;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

void __stdcall start(void)
{
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'c')
            child = 1;
    struct info i0;
    mem_info(&i0);
    if (child) {
        /* most of what is free now: the parent's pages make way */
        u32 want = (i0.largest >> 20) * 3 / 4;
        CHECK(take(want) == want, "child: %lu of %lu MiB", nblocks, want);
        fill(0x5EED0002);
        CHECK(verify(0x5EED0002) == 0, "child: pages lost");
        give_back();
        ExitProcess(0);
    }
    CHECK(i0.swap != 0xFFFFFFFFu && i0.swap >= 256, "no swap file: %lu pages", i0.swap);
    CHECK(i0.swap_free <= i0.swap, "swap: %lu free of %lu", i0.swap_free, i0.swap);
    u32 phys = i0.total * 4, freek = i0.free * 4;
    CHECK(i0.largest / 1024 > freek, "%lu KiB to allocate, %lu KiB free", i0.largest / 1024, freek);
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    CHECK(ms.dwTotalPageFile > ms.dwTotalPhys && ms.dwAvailPageFile > ms.dwAvailPhys,
          "page file %lu/%lu KiB", ms.dwAvailPageFile >> 10, ms.dwTotalPageFile >> 10);

    /* more than the machine has */
    u32 want = (freek + i0.swap_free * 2) / 1024;
    if (want > MAX_BLOCKS)
        want = MAX_BLOCKS;
    DWORD t0 = GetTickCount();
    take(want);
    CHECK(nblocks * 1024 > freek + 1024, "only %lu MiB committed (%lu KiB were free, %lu KiB memory)",
          nblocks, freek, phys);
    fill(0x5EED0000);
    u32 bad = verify(0x5EED0000);
    CHECK(bad == 0, "%lu pages lost in the first round", bad);
    fill(0x5EED0001);
    bad = verify(0x5EED0001);
    CHECK(bad == 0, "%lu pages lost in the second round", bad);
    struct info i1;
    mem_info(&i1);
    CHECK(i1.swap_free < i0.swap_free, "the swap file was not used (%lu free of %lu)", i1.swap_free, i1.swap);
    note("%lu MiB with %lu KiB of memory and %lu KiB free: %lu of %lu swap pages in use, %lu ms",
         nblocks, phys, freek, i1.swap - i1.swap_free, i1.swap, GetTickCount() - t0);

    /* a file from the first block (paged out by now) and back into the
     * second one (paged out too) */
    HANDLE f = CreateFileA("C:\\SWAPTEST.DAT", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE, "CreateFile");
    DWORD n = 0;
    CHECK(WriteFile(f, blocks[0], BLOCK, &n, NULL) && n == BLOCK, "WriteFile %lu", n);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(f, blocks[1], BLOCK, &n, NULL) && n == BLOCK, "ReadFile %lu", n);
    CloseHandle(f);
    DeleteFileA("C:\\SWAPTEST.DAT");
    bad = 0;
    for (u32 p = 0; p < BLOCK / 4; p++)
        if (blocks[1][p] != blocks[0][p])
            bad++;
    CHECK(bad == 0, "%lu words differ after the file", bad);
    for (u32 p = 0; p < BLOCK / 4096; p++)
        blocks[1][p * 1024 + 511] = 1;  /* block 1's own number back */
    bad = verify(0x5EED0001);
    CHECK(bad <= BLOCK / 4096, "%lu pages lost around the file", bad);
    fill(0x5EED0001);

    /* another process takes the memory while this one waits */
    DWORD code = run_child();
    CHECK(code == 0, "the second process failed: %lu", code);
    bad = verify(0x5EED0001);
    CHECK(bad == 0, "%lu pages lost while the other process ran", bad);

    give_back();
    struct info i2;
    mem_info(&i2);
    /* the program's pages left the file; the desktop's that went out stay
     * there until they are touched */
    CHECK(i2.swap_free > i1.swap_free, "%lu swap pages still in use", i2.swap - i2.swap_free);
    CHECK(i2.free * 4 + 2048 >= freek, "free memory %lu KiB, was %lu KiB", i2.free * 4, freek);
    note("PASS");
    ExitProcess(0);
}
