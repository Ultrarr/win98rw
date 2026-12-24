/* SWAPTEST.EXE - paging to the swap file (kernel/swap.c, docs/SWAP.md):
 *   - DPMI 0500h reports a swap file (its pages at 20h, free ones at 24h)
 *     and more memory to allocate than is free;
 *   - the program commits the free memory and half of the swap file's
 *     room in 1 MiB blocks (more than the machine has), writes a pattern
 *     into every page and reads it all back, twice;
 *   - a file is written from memory that was paged out and read back into
 *     memory that was paged out (the kernel's disk transfers into a
 *     program's buffer: kfsvol.c disk_rw);
 *   - more than the swap file holds is committed: the file grows (the
 *     setting SWAPGROW, on by default) and every page is right, the new
 *     part of the file too;
 *   - a second process (SWAPTEST /C) takes most of the memory while the
 *     first one waits: the first one's pages go out while its address
 *     space is not the running one, and are all there afterwards;
 *   - everything is freed: its slots in the file are free again, and the
 *     free memory is at least what it was.
 * Pages of files (kernel/fmap.c, docs/SWAP.md "Pages of files"):
 *   - programs' pages were read from their files (DPMI 0500h offset 28h);
 *   - this program's file cannot be opened for writing while it runs
 *     (ERROR_SHARING_VIOLATION, as on Windows 98);
 *   - a read-only view of a 64-page file reads only the pages touched,
 *     with the right contents; a written page of a writable view reaches
 *     the file on FlushViewOfFile, the others stay as they were;
 *   - under the memory pressure above, unwritten pages of files are given
 *     up instead of written to the swap file (offset 2Ch), and come back
 *     from their files right (the read-only view, this program's code).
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

struct info { u32 largest, unlocked, locked, lin, total_unlocked, free, total, free_lin, swap, swap_free, file_read, file_dropped; };

static void mem_info(struct info *i)
{
    for (u32 k = 0; k < sizeof *i / 4; k++)
        ((u32 *)i)[k] = 0xFFFFFFFFu;
    __asm__ volatile("int $0x31" :: "a"(0x0500), "D"(i) : "memory", "cc");
}

/* the desktop may take or free a little meanwhile */
static int near_to(u32 a, u32 b) { return a - b + BLOCK / 2 <= BLOCK; }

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

/* ---------------------------------------------------- pages of files */

#define FPAGES 64
static const char fpath[] = "C:\\FPGTEST.DAT";
static u32 fword(u32 p, u32 k, u32 seed) { return (p * 0x01000193u) ^ (k * 0x9E3779B1u) ^ seed; }

static void file_make(u32 seed)
{
    static u32 page[1024];
    HANDLE f = CreateFileA(fpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE, "CreateFile %s: %lu", fpath, GetLastError());
    for (u32 p = 0; p < FPAGES; p++) {
        for (u32 k = 0; k < 1024; k++)
            page[k] = fword(p, k, seed);
        DWORD n = 0;
        CHECK(WriteFile(f, page, sizeof page, &n, NULL) && n == sizeof page, "WriteFile page %lu", p);
    }
    CloseHandle(f);
}

/* bad words in page p of a view */
static u32 view_bad(const u32 *v, u32 p, u32 seed)
{
    u32 bad = 0;
    for (u32 k = 0; k < 1024; k++)
        if (v[p * 1024 + k] != fword(p, k, seed))
            bad++;
    return bad;
}

static HANDLE ro_file, ro_map;
static const u32 *ro_view;

static void file_pages_before(void)
{
    struct info a, b;
    mem_info(&a);
    CHECK(a.file_read != 0xFFFFFFFFu && a.file_read > 0, "no page was read from a program's file (%lu)", a.file_read);

    /* this program's own file: not for writing while it runs */
    char exe[MAX_PATH];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    HANDLE w = CreateFileA(exe, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD e = GetLastError();
    if (w != INVALID_HANDLE_VALUE)
        CloseHandle(w);
    CHECK(w == INVALID_HANDLE_VALUE && e == ERROR_SHARING_VIOLATION, "%s opened for writing (error %lu)", exe, e);

    /* a read-only view: only what is touched is read */
    file_make(0xF11E0000);
    ro_file = CreateFileA(fpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(ro_file != INVALID_HANDLE_VALUE, "open %s", fpath);
    ro_map = CreateFileMappingA(ro_file, NULL, PAGE_READONLY, 0, 0, NULL);
    CHECK(ro_map != NULL, "CreateFileMapping: %lu", GetLastError());
    ro_view = MapViewOfFile(ro_map, FILE_MAP_READ, 0, 0, 0);
    CHECK(ro_view != NULL, "MapViewOfFile: %lu", GetLastError());
    mem_info(&a);
    static const u32 touch[] = { 0, 10, 37, 63 };
    for (u32 i = 0; i < sizeof touch / sizeof *touch; i++)
        CHECK(view_bad(ro_view, touch[i], 0xF11E0000) == 0, "page %lu of the view is wrong", touch[i]);
    mem_info(&b);
    u32 got = b.file_read - a.file_read;
    CHECK(got >= 4 && got < FPAGES / 2, "%lu pages read for 4 touched of %u", got, FPAGES);

    /* a writable view: the page written reaches the file, the others stay */
    HANDLE f = CreateFileA("C:\\FPGTEST2.DAT", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE, "CreateFile FPGTEST2");
    static u32 page[1024];
    for (u32 p = 0; p < 8; p++) {
        for (u32 k = 0; k < 1024; k++)
            page[k] = fword(p, k, 0xF11E0001);
        DWORD n = 0;
        WriteFile(f, page, sizeof page, &n, NULL);
    }
    HANDLE m = CreateFileMappingA(f, NULL, PAGE_READWRITE, 0, 0, NULL);
    CHECK(m != NULL, "CreateFileMapping RW: %lu", GetLastError());
    u32 *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    CHECK(v != NULL, "MapViewOfFile RW: %lu", GetLastError());
    CHECK(view_bad(v, 6, 0xF11E0001) == 0, "page 6 of the writable view is wrong");
    v[5 * 1024 + 7] = 0xC0FFEE;
    CHECK(FlushViewOfFile(v, 0), "FlushViewOfFile");
    UnmapViewOfFile(v);
    CloseHandle(m);
    SetFilePointer(f, 5 * 4096, NULL, FILE_BEGIN);
    DWORD n = 0;
    CHECK(ReadFile(f, page, sizeof page, &n, NULL) && n == sizeof page, "ReadFile page 5");
    CHECK(page[7] == 0xC0FFEE && page[8] == fword(5, 8, 0xF11E0001), "page 5 in the file: %lx %lx", page[7], page[8]);
    CHECK(ReadFile(f, page, sizeof page, &n, NULL) && n == sizeof page && page[0] == fword(6, 0, 0xF11E0001),
          "page 6 in the file changed");
    CHECK(GetFileSize(f, NULL) == 8 * 4096, "the file is %lu bytes", GetFileSize(f, NULL));
    CloseHandle(f);
    DeleteFileA("C:\\FPGTEST2.DAT");
    note("pages of files: %lu read since the start, %lu for 4 touched of a %u-page view", b.file_read, got, FPAGES);
}

static void file_pages_after(const struct info *i)
{
    CHECK(i->file_dropped > 0, "no unwritten page of a file was given up (%lu read)", i->file_read);
    u32 bad = 0;
    for (u32 p = 0; p < FPAGES; p++)
        bad += view_bad(ro_view, p, 0xF11E0000);
    CHECK(bad == 0, "%lu words of the read-only view wrong after the pressure", bad);
    note("pages of files: %lu given up instead of written to the swap file", i->file_dropped);
    UnmapViewOfFile(ro_view);
    CloseHandle(ro_map);
    CloseHandle(ro_file);
    CHECK(DeleteFileA(fpath), "DeleteFile %s: %lu", fpath, GetLastError());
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
    int usb = 0;
    for (const char *c = GetCommandLineA(); *c; c++) {
        if (c[0] == '/' && (c[1] | 0x20) == 'c')
            child = 1;
        if (c[0] == '/' && (c[1] | 0x20) == 'u')
            usb = 1;
    }
    struct info i0;
    mem_info(&i0);
    if (usb) {
        /* Isolated USB boot image. Force the first attempt to open swap.
         * The host checks both logs and the swap path after power-off. */
        CHECK(i0.total && i0.total <= 65536, "unexpected RAM size");
        CHECK(!VirtualAlloc(NULL, i0.total * 4096, MEM_COMMIT, PAGE_READWRITE),
              "committed all physical memory with USB swap");
        mem_info(&i0);
        CHECK(!i0.swap, "USB swap still advertised");
        note("USB swap refused: PASS");
        ExitProcess(0);
    }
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

    {
        /* as Windows 98 SE: what is committed goes off the page file and the
         * address space at once, a reservation off the address space only,
         * and the page file has the size it may grow to */
        MEMORYSTATUS m1, m2;
        char *r = VirtualAlloc(NULL, 8 * BLOCK, MEM_RESERVE, PAGE_READWRITE);
        GlobalMemoryStatus(&m1);
        CHECK(r && VirtualAlloc(r, 8 * BLOCK, MEM_COMMIT, PAGE_READWRITE), "8 MiB");
        GlobalMemoryStatus(&m2);
        CHECK(near_to(ms.dwAvailVirtual - m1.dwAvailVirtual, 8 * BLOCK) && near_to(m1.dwAvailVirtual, m2.dwAvailVirtual),
              "address space %lu, %lu, %lu KiB", ms.dwAvailVirtual >> 10, m1.dwAvailVirtual >> 10, m2.dwAvailVirtual >> 10);
        CHECK(near_to(ms.dwAvailPageFile, m1.dwAvailPageFile) && near_to(m1.dwAvailPageFile - m2.dwAvailPageFile, 8 * BLOCK),
              "page file %lu, %lu, %lu KiB", ms.dwAvailPageFile >> 10, m1.dwAvailPageFile >> 10, m2.dwAvailPageFile >> 10);
        CHECK(near_to(m1.dwAvailPhys, m2.dwAvailPhys), "untouched pages: %lu, %lu KiB free",
              m1.dwAvailPhys >> 10, m2.dwAvailPhys >> 10);
        VirtualFree(r, 0, MEM_RELEASE);
        DWORD sc, bs, fc, tc;
        CHECK(GetDiskFreeSpaceA("C:\\", &sc, &bs, &fc, &tc), "GetDiskFreeSpace");
        u32 half = sc * bs / 512 * fc / 4;      /* KiB: at least half of what is free */
        if (half > 1024 * 1024)
            half = 1024 * 1024;
        CHECK((ms.dwTotalPageFile - ms.dwTotalPhys) / 1024 + 1024 >= half, "page file %lu KiB, half of the drive's room %lu KiB",
              ms.dwTotalPageFile >> 10, half);
        note("page file %lu of %lu KiB, file now %lu KiB", ms.dwAvailPageFile >> 10, ms.dwTotalPageFile >> 10, i0.swap * 4);
    }

    file_pages_before();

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
    file_pages_after(&i1);

    /* past the file's room: it grows */
    u32 more = nblocks + i1.swap_free * 4 / 1024 + 8;
    if (more > MAX_BLOCKS)
        more = MAX_BLOCKS;
    u32 had = nblocks;
    take(more);
    struct info ig, iu;
    mem_info(&ig);
    fill(0x5EED0003);
    bad = verify(0x5EED0003);
    CHECK(bad == 0, "%lu pages lost with the grown swap file", bad);
    mem_info(&iu);
    /* it may have grown already (W32TEST takes all there is first) and be
     * at its limit now, half of the drive's room: then its grown part must
     * be in use */
    char sz[16];
    u32 set = 32 * 256;
    if (GetEnvironmentVariableA("W98RW_SWAPSIZE", sz, sizeof sz) && sz[0] >= '1' && sz[0] <= '9') {
        set = 0;
        for (char *q = sz; *q >= '0' && *q <= '9'; q++)
            set = set * 10 + (u32)(*q - '0');
        set *= 256;
    }
    CHECK((nblocks > had && ig.swap > i0.swap) || (ig.swap > set && iu.swap - iu.swap_free > set),
          "the swap file did not grow: %lu of %lu MiB, %lu pages (%lu at the start, %lu set, %lu in use)",
          nblocks, more, ig.swap, i0.swap, set, iu.swap - iu.swap_free);
    note("the swap file grew from %lu to %lu MiB (%lu set); %lu MiB more committed, %lu MiB of it in use",
         i0.swap / 256, ig.swap / 256, set / 256, nblocks - had, (iu.swap - iu.swap_free) / 256);
    while (nblocks > had)
        VirtualFree(blocks[--nblocks], 0, MEM_RELEASE);
    fill(0x5EED0001);
    mem_info(&i1);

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
