/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long a swap file that grows holds the others up (docs/SWAP.md,
 * "Growing"): a busy peer and a thread that sleeps 10 ms at a time, as in
 * LOADGAP. Run through scripts/swapgap.sh on a disposable disk.
 *
 * SWAPGAP: a part of the memory is filled and more and more is committed on
 * top of it, past what the memory and the file held at first: in blocks of
 * 8 MiB, in blocks from the heap, as DIB sections and as views of a mapping.
 * The first page of each block is used. Then what was filled is compared.
 *
 * SWAPGAP race: two threads commit and a third one reads its memory back from
 * the file and writes a file all the time; a program that commits is ended
 * half way; the memory that was promised is used and compared. */
#include <windows.h>
#define GAP "SWAPGAP"
#include "gap.h"

#define MIB (1u << 20)
#define BLOCKS 256
static DWORD *kept, kept_size;
static DWORD *block[BLOCKS], nblocks;

static DWORD word(DWORD k, DWORD seed) { return k * 2654435761u + seed; }

static void put_words(DWORD *p, DWORD size, DWORD seed)
{
    for (DWORD k = 0; k < size / 4; k += 256)
        p[k] = word(k, seed);
}

static int same_words(const DWORD *p, DWORD size, DWORD seed)
{
    for (DWORD k = 0; k < size / 4; k += 256)
        if (p[k] != word(k, seed))
            return 0;
    return 1;
}

static DWORD phys(void)
{
    MEMORYSTATUS m = { .dwLength = sizeof m };
    GlobalMemoryStatus(&m);
    return (m.dwTotalPhys + MIB - 1) & ~(MIB - 1);
}

static HANDLE heap;
static HDC dc;

static void *take_virtual(DWORD size) { return VirtualAlloc(NULL, size, MEM_COMMIT, PAGE_READWRITE); }
static void *take_heap(DWORD size) { return HeapAlloc(heap, 0, size); }
static void *take_dib(DWORD size)
{
    BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof bi.bmiHeader, .biWidth = 1024, .biHeight = -(LONG)(size / 4096),
                                     .biPlanes = 1, .biBitCount = 32 } };
    void *bits = NULL;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) ? bits : NULL;
}
static void *take_view(DWORD size)
{
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, size, NULL);
    return h ? MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, size) : NULL;
}

/* total bytes, size at a time, all of them one measurement for each part */
static void grow(const char *label, void *(*take)(DWORD), DWORD total, DWORD part, DWORD size)
{
    for (DWORD at = 0; at < total; at += part) {
        DWORD t = begin();
        for (DWORD k = 0; k < part; k += size) {
            DWORD *p = take(size);
            check(p != NULL, label);
            *p = word(nblocks, 7);
            if (size >= MIB && nblocks < BLOCKS)
                block[nblocks++] = p;
        }
        end(label, t);
    }
}

static void compare(void)
{
    for (DWORD i = 0; i < nblocks; i++)
        check(*block[i] == word(i, 7), "a block's first page");
    check(same_words(kept, kept_size, 1), "memory kept");
}

#define MINE 8                      /* MiB of each committing thread */
static DWORD WINAPI committer(void *arg)
{
    DWORD **mine = arg;
    for (DWORD i = 0; i < MINE; i++) {
        mine[i] = VirtualAlloc(NULL, MIB, MEM_COMMIT, PAGE_READWRITE);
        if (!mine[i])
            return 1;
        put_words(mine[i], MIB, i);
    }
    return 0;
}

static volatile DWORD turns;
static DWORD WINAPI reader(void *arg)
{
    static BYTE part[32768];
    (void)arg;
    while (!quit) {
        /* a part at a time, all of it at the end (race) */
        DWORD at = turns % 8 * (kept_size / 8 / 4);
        for (DWORD k = at; k < at + kept_size / 8 / 4; k += 256)
            if (kept[k] != word(k, 1))
                return 1;
        char name[] = "C:\\SGRACE0.DAT";
        name[9] = (char)('0' + turns % 4);
        HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD got;
        if (h == INVALID_HANDLE_VALUE)
            return 2;
        for (int i = 0; i < 16; i++)
            if (!WriteFile(h, part, sizeof part, &got, NULL) || got != sizeof part)
                return 3;
        CloseHandle(h);
        turns++;
    }
    return 0;
}

static void race(void)
{
    static DWORD *mine[2][MINE];
    char self[MAX_PATH], cmd[MAX_PATH + 8];
    HANDLE t[2];
    DWORD id, code;
    HANDLE r = CreateThread(NULL, 0, reader, NULL, 0, &id);
    GetModuleFileNameA(NULL, self, sizeof self);
    wsprintfA(cmd, "%s eater", self);
    for (int round = 0; round < 6; round++) {
        /* a program that commits all the time ends at another place each time */
        PROCESS_INFORMATION pi;
        check(spawn(self, cmd, NULL, &pi), "eater");
        Sleep(300 + round * 70);
        check(TerminateProcess(pi.hProcess, 5) && WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0, "end eater");
        CloseHandle(pi.hProcess);
    }
    debug_out("SWAPGAP ended ok\r\n");
    for (int i = 0; i < 2; i++)
        t[i] = CreateThread(NULL, 0, committer, mine[i], 0, &id);
    for (int i = 0; i < 2; i++) {
        check(WaitForSingleObject(t[i], 240000) == WAIT_OBJECT_0 && GetExitCodeThread(t[i], &code) && !code, "committer");
        for (DWORD k = 0; k < MINE; k++)
            check(same_words(mine[i][k], MIB, k), "a committer's memory");
    }
    quit = 1;
    check(WaitForSingleObject(r, 120000) == WAIT_OBJECT_0 && GetExitCodeThread(r, &code), "reader's end");
    wsprintfA(cmd, "SWAPGAP race turns=%lu code=%lu\r\n", turns, code);
    debug_out(cmd);
    check(!code, "reader");
    check(same_words(kept, kept_size, 1), "memory kept");
}

void WINAPI start(void)
{
    if (option("eater"))
        for (DWORD i = 0;; i++) {
            DWORD *p = VirtualAlloc(NULL, MIB, MEM_COMMIT, PAGE_READWRITE);
            if (!p)
                Sleep(INFINITE);
            *p = i;
        }
    gap_init();
    debug_out("SWAPGAP start\r\n");
    kept_size = phys() / 2;
    if (option("race")) {
        kept = VirtualAlloc(NULL, kept_size, MEM_COMMIT, PAGE_READWRITE);
        check(kept != NULL, "VirtualAlloc");
        put_words(kept, kept_size, 1);
        race();
        debug_out("SWAPGAP done\r\n");
        ExitProcess(0);
    }
    gap_start();
    Sleep(3000);
    heap = HeapCreate(0, 0, 0);
    dc = CreateCompatibleDC(NULL);
    DWORD t = begin();
    kept = VirtualAlloc(NULL, kept_size, MEM_COMMIT, PAGE_READWRITE);
    check(kept != NULL, "VirtualAlloc");
    end("first", t);
    t = begin();
    put_words(kept, kept_size, 1);
    end("fill", t);
    Sleep(1500);
    grow("virtual", take_virtual, 72 * MIB, 8 * MIB, 8 * MIB);
    grow("heap", take_heap, 24 * MIB, 8 * MIB, 16384);
    Sleep(5000);                    /* the heap has pushed out what the other programs use: they bring it back */
    grow("dib", take_dib, 24 * MIB, 8 * MIB, 4 * MIB);
    grow("view", take_view, 24 * MIB, 8 * MIB, 4 * MIB);
    compare();
    gap_stop();
    debug_out("SWAPGAP done\r\n");
    ExitProcess(0);
}
