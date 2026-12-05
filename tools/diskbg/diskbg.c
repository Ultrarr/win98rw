/* SPDX-License-Identifier: GPL-2.0-or-later
 * DISKBG.EXE: what a program keeps of the CPU while the disk works.
 * Measures, on C: (scripts/diskbg.sh runs it in QEMU with a slow disk):
 *
 *   BASE  loop rounds a busy program gets per 100 ms with no disk work
 *   WRITE the time to write a 2 MiB file in 64 KiB calls (into the cache)
 *   BG    what the program gets in the 4 s after that, while the cache goes
 *         to the disk: per 250 ms and in total, in % of BASE
 *   FLUSH FlushFileBuffers once that is over
 *   READ  the time to read a 4 MiB file in 256 KiB calls (past the cache)
 *
 * The program's loop runs between kernel calls: what it loses is what the
 * kernel took (interrupts, write-back). Output to the QEMU debug console
 * (port 0E9h) and C:\DISKBG.TXT. */
#include <windows.h>

static HANDLE out;
static unsigned long long tpm;      /* TSC counts per ms */

static void emit(const char *s)
{
    DWORD n;
    if (out != INVALID_HANDLE_VALUE)
        WriteFile(out, s, lstrlenA(s), &n, NULL);
    for (; *s; s++)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static unsigned long long tsc(void)
{
    unsigned long lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | lo;
}

static unsigned long ms_since(unsigned long long t0) { return (unsigned long)((tsc() - t0) / tpm); }

/* rounds of a fixed loop until ms have passed */
static unsigned long spin(unsigned long ms)
{
    unsigned long long end = tsc() + ms * tpm;
    unsigned long rounds = 0;
    while (tsc() < end) {
        for (volatile int i = 0; i < 200; i++)
            ;
        rounds++;
    }
    return rounds;
}

static char buf[256 * 1024];

static int make_file(const char *name, unsigned long bytes, unsigned long chunk, int flush)
{
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    DWORD n;
    for (unsigned long done = 0; done < bytes; done += chunk) {
        for (unsigned long i = 0; i < chunk; i += 512)
            buf[i] = (char)(done >> 9);
        if (!WriteFile(h, buf, chunk, &n, NULL) || n != chunk) {
            CloseHandle(h);
            return -1;
        }
    }
    if (flush)
        FlushFileBuffers(h);
    CloseHandle(h);
    return 0;
}

void __stdcall start(void)
{
    char line[160];
    out = CreateFileA("C:\\DISKBG.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    /* the TSC against the system clock */
    DWORD t = GetTickCount();
    while (GetTickCount() == t)
        ;
    t = GetTickCount();
    unsigned long long c0 = tsc();
    while (GetTickCount() - t < 1000)
        ;
    tpm = (tsc() - c0) / (GetTickCount() - t);
    /* a file to read later, written out now */
    if (make_file("C:\\DISKBG.RD", 4u << 20, 256 * 1024, 1)) {
        emit("DISKBG FAIL create\r\n");
        ExitProcess(1);
    }
    Sleep(3000);                    /* anything left goes out */
    unsigned long base = spin(1000) / 10;
    wsprintfA(line, "DISKBG BASE rounds_per_100ms=%lu tsc_per_ms=%lu\r\n", base, (unsigned long)tpm);
    emit(line);

    unsigned long long t0 = tsc();
    if (make_file("C:\\DISKBG.WR", 2u << 20, 64 * 1024, 0)) {
        emit("DISKBG FAIL write\r\n");
        ExitProcess(1);
    }
    wsprintfA(line, "DISKBG WRITE ms=%lu\r\n", ms_since(t0));
    emit(line);
    unsigned long total = 0;
    emit("DISKBG BG");
    for (int i = 0; i < 16; i++) {
        unsigned long r = spin(250);
        total += r;
        wsprintfA(line, " %lu", base ? r * 100 / (base * 25 / 10) : 0);
        emit(line);
    }
    wsprintfA(line, " total_pct=%lu\r\n", base ? total * 100 / (base * 40) : 0);
    emit(line);

    t0 = tsc();
    HANDLE h = CreateFileA("C:\\DISKBG.WR", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
    wsprintfA(line, "DISKBG FLUSH ms=%lu\r\n", ms_since(t0));
    emit(line);

    t0 = tsc();
    h = CreateFileA("C:\\DISKBG.RD", GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n, got = 0;
    while (ReadFile(h, buf, sizeof buf, &n, NULL) && n)
        got += n;
    CloseHandle(h);
    unsigned long ms = ms_since(t0);
    wsprintfA(line, "DISKBG READ bytes=%lu ms=%lu kb_per_s=%lu\r\n", got, ms, ms ? got / ms * 1000 / 1024 : 0);
    emit(line);
    DeleteFileA("C:\\DISKBG.WR");
    DeleteFileA("C:\\DISKBG.RD");
    emit("DISKBG done\r\n");
    if (out != INVALID_HANDLE_VALUE)
        CloseHandle(out);
    ExitProcess(0);
}
