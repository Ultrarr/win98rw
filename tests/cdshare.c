/* CDSHARE.EXE - a hard disk and a CD-ROM drive on one IDE channel, both at
 * work at once (kernel/ata.c, docs/cleanroom/disk.md; scripts/cdshare.sh
 * makes the disc and the disks):
 *   - one thread reads DATA.BIN on the CD at places all over it, one copies
 *     it to the disk from end to end, and what they get is compared,
 *   - two threads write files on the disk in pieces of odd sizes, flush,
 *     write over their middle, read them back and compare,
 *   - the main thread, above all others, sleeps for 5 ms at a time: the
 *     longest sleep is the pause that all this makes,
 *   - then every file on the disk is read again. They stay, and the script
 *     looks at them from outside, with fsck.fat.
 * usage: CDSHARE [seconds [drive of the files [A]]], default 12 C, or all in
 * C:\CDSHARE.ARG (WIN.INI's run= takes no arguments). Prints
 * "CDSHARE: PASS"; the exit code is the number of the failed check.
 * With A the CD is not read but plays its track 2, an audio track longer than
 * that (a mixed disc, on 86Box: QEMU plays none), while the writers work: the
 * play has to keep in step with the clock.
 * Byte i of a file is pat(seed, i): the script knows the same formula.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define __USE_MINGW_ANSI_STDIO 0    /* MinGW's own printf has CMOV in it: Windows 98 on a 486 stops there */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <string.h>
#define TEST "CDSHARE"
#include "lib/crt.h"

#define FILES 6                     /* of each writer */
#define MOST 700000                 /* bytes of a file */

static volatile LONG stop, cd_reads, writes, copies;
static char cd[] = "D:\\DATA.BIN", dir[] = "C:\\CDSHARE";
static DWORD cd_size;

static unsigned char pat(DWORD seed, DWORD i) { return (unsigned char)(i * 7 + (i >> 9) * 13 + (i >> 17) * 5 + seed * 31 + 1); }

static DWORD next(DWORD *s) { return (*s = *s * 1103515245 + 12345) >> 8; }

static void same(int n, const unsigned char *p, DWORD seed, DWORD at, DWORD len, const char *what)
{
    for (DWORD i = 0; i < len; i++)
        CHECK(n, p[i] == pat(seed, at + i), what, at + i);
}

static HANDLE open_file(const char *p, DWORD access, DWORD how)
{
    return CreateFileA(p, access, FILE_SHARE_READ, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void read_at(int n, HANDLE h, DWORD at, unsigned char *b, DWORD len, DWORD seed, const char *what)
{
    DWORD got = 0;
    CHECK(n, SetFilePointer(h, at, NULL, FILE_BEGIN) == at, what, at);
    CHECK(n, ReadFile(h, b, len, &got, NULL) && got == len, what, got);
    same(n, b, seed, at, len, what);
}

static DWORD WINAPI cd_reader(void *arg)
{
    static unsigned char b[100000];
    DWORD s = 17;
    HANDLE h = open_file(cd, GENERIC_READ, OPEN_EXISTING);
    (void)arg;
    CHECK(10, h != INVALID_HANDLE_VALUE, cd, 0);
    while (!stop) {
        DWORD len = 1 + next(&s) % sizeof b, at = next(&s) % (cd_size - len);
        read_at(11, h, at, b, len, 0, "a read from the CD");
        InterlockedIncrement((LONG *)&cd_reads);
    }
    CloseHandle(h);
    return 0;
}

static DWORD WINAPI cd_copier(void *arg)
{
    static unsigned char b[65536];
    char p[MAX_PATH];
    (void)arg;
    snprintf(p, sizeof p, "%s\\COPY.BIN", dir);
    do {
        HANDLE from = open_file(cd, GENERIC_READ, OPEN_EXISTING), to = open_file(p, GENERIC_WRITE, CREATE_ALWAYS);
        CHECK(20, from != INVALID_HANDLE_VALUE && to != INVALID_HANDLE_VALUE, "the copy's files", 0);
        for (DWORD at = 0, got, put; at < cd_size; at += got) {
            CHECK(21, ReadFile(from, b, sizeof b, &got, NULL) && got, "the copy's read", at);
            same(22, b, 0, at, got, "the copy's bytes");
            CHECK(23, WriteFile(to, b, got, &put, NULL) && put == got, "the copy's write", at);
        }
        CloseHandle(from);
        CloseHandle(to);
        InterlockedIncrement((LONG *)&copies);
    } while (!stop);
    return 0;
}

static struct file { DWORD seed, size, seed2, at2, len2; } made[2][FILES];

static void name_of(char *p, size_t n, int who, int k) { snprintf(p, n, "%s\\F%d%d.BIN", dir, who, k); }

static void fill(unsigned char *b, DWORD seed, DWORD at, DWORD len)
{
    for (DWORD i = 0; i < len; i++)
        b[i] = pat(seed, at + i);
}

static void check_file(int n, int who, int k, unsigned char *b, DWORD room)
{
    const struct file *f = &made[who][k];
    char p[MAX_PATH];
    if (!f->size)
        return;
    name_of(p, sizeof p, who, k);
    HANDLE h = open_file(p, GENERIC_READ, OPEN_EXISTING);
    CHECK(n, h != INVALID_HANDLE_VALUE && GetFileSize(h, NULL) == f->size, p, 0);
    for (DWORD at = 0; at < f->size;) {
        /* one of the two parts of its contents at a time */
        int in = at >= f->at2 && at < f->at2 + f->len2;
        DWORD end = in ? f->at2 + f->len2 : at < f->at2 ? f->at2 : f->size, len = end - at < room ? end - at : room;
        read_at(n, h, at, b, len, in ? f->seed2 : f->seed, p);
        at += len;
    }
    CloseHandle(h);
}

static DWORD WINAPI writer(void *arg)
{
    static unsigned char room[2][70000];
    int who = (int)(INT_PTR)arg;
    unsigned char *b = room[who];
    DWORD s = 100 + who, put;
    for (int k = 0; !stop; k = (k + 1) % FILES) {
        struct file f;
        char p[MAX_PATH];
        f.seed = next(&s) % 200 + 1;
        f.seed2 = next(&s) % 200 + 1;
        f.size = 1000 + next(&s) % (MOST - 1000);
        f.len2 = 1 + next(&s) % (f.size / 2 < sizeof *room ? f.size / 2 : sizeof *room);
        f.at2 = next(&s) % (f.size - f.len2);
        name_of(p, sizeof p, who, k);
        DeleteFileA(p);
        HANDLE h = open_file(p, GENERIC_READ | GENERIC_WRITE, CREATE_ALWAYS);
        CHECK(30, h != INVALID_HANDLE_VALUE, p, 0);
        for (DWORD at = 0, len; at < f.size; at += len) {
            len = 1 + next(&s) % sizeof *room;
            if (len > f.size - at)
                len = f.size - at;
            fill(b, f.seed, at, len);
            CHECK(31, WriteFile(h, b, len, &put, NULL) && put == len, p, at);
            InterlockedIncrement((LONG *)&writes);
        }
        if (k & 1)
            CHECK(32, FlushFileBuffers(h), "FlushFileBuffers", 0);
        fill(b, f.seed2, f.at2, f.len2);
        CHECK(33, SetFilePointer(h, f.at2, NULL, FILE_BEGIN) == f.at2 && WriteFile(h, b, f.len2, &put, NULL) &&
                  put == f.len2, "the write over the middle", f.at2);
        if (k & 2)
            CHECK(34, FlushFileBuffers(h), "FlushFileBuffers", 1);
        CloseHandle(h);
        made[who][k] = f;
        check_file(35, who, k, b, sizeof *room);
        check_file(36, who, next(&s) % FILES, b, sizeof *room);
    }
    return 0;
}

static long mci(const char *what)
{
    static MCIERROR (WINAPI *send)(const char *, char *, UINT, HWND);
    char got[100] = "";
    if (!send)
        send = (void *)GetProcAddress(LoadLibraryA("WINMM.DLL"), "mciSendStringA");
    MCIERROR e = send(what, got, sizeof got, NULL);
    CHECK(6, !e, what, e);
    return strcmp(got, "playing") ? atol(got) : -1;
}

int main(int argc, char **argv)
{
    DWORD secs = argc > 1 ? atoi(argv[1]) : 12, id;
    char line[300];
    int play = argc > 3 && argv[3][0] == 'A';
    testmode = 1;
    if (argc > 2)
        dir[0] = argv[2][0];
    FILE *arg = fopen("C:\\CDSHARE.ARG", "r");
    if (arg && fgets(line, sizeof line, arg)) {
        secs = atoi(line);
        if (strchr(line, ' '))
            dir[0] = strchr(line, ' ')[1];
        play = strchr(line, 'A') != NULL;
    }
    if (arg)
        fclose(arg);
    for (cd[0] = 'D'; cd[0] < 'I'; cd[0]++) {
        char root[] = { cd[0], ':', '\\', 0 };
        if (GetDriveTypeA(root) == DRIVE_CDROM)
            break;
    }
    CHECK(1, cd[0] < 'I', "no CD-ROM drive", 0);
    HANDLE h = open_file(cd, GENERIC_READ, OPEN_EXISTING);
    CHECK(2, h != INVALID_HANDLE_VALUE, cd, 0);
    cd_size = GetFileSize(h, NULL);
    CloseHandle(h);
    CreateDirectoryA(dir, NULL);
    long at = 0;
    if (play) {
        mci("open cdaudio alias c");
        mci("set c time format milliseconds");
        at = mci("status c position track 2");
        snprintf(line, sizeof line, "play c from %ld", at);
        mci(line);
    }
    HANDLE t[4] = {
        CreateThread(NULL, 0, writer, (void *)0, 0, &id), CreateThread(NULL, 0, writer, (void *)1, 0, &id),
    };
    if (!play) {
        t[2] = CreateThread(NULL, 0, cd_reader, NULL, 0, &id);
        t[3] = CreateThread(NULL, 0, cd_copier, NULL, 0, &id);
    }
    DWORD t0 = GetTickCount(), last = t0, longest = 0, over = 0;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    while (last - t0 < secs * 1000) {
        Sleep(5);
        DWORD now = GetTickCount();
        if (now - last > longest)
            longest = now - last;
        if (now - last > 50)
            over++;
        last = now;
    }
    if (play) {
        long played = mci("status c position") - at, took = GetTickCount() - t0;
        snprintf(line, sizeof line, TEST " play: %ld ms in %ld ms\r\n", played, took);
        dbgcon(line);
        CHECK(7, mci("status c mode") == -1, "the play goes on", 0);
        CHECK(8, played > took - 1000 && played < took + 1000, "the play keeps in step", played - took);
        mci("stop c");
    }
    stop = 1;
    CHECK(3, WaitForMultipleObjects(play ? 2 : 4, t, TRUE, 120000) == WAIT_OBJECT_0, "the threads end", 0);
    static unsigned char b[65536];
    for (int who = 0; who < 2; who++)
        for (int k = 0; k < FILES; k++) {
            const struct file *f = &made[who][k];
            check_file(4, who, k, b, sizeof b);
            if (f->size) {
                snprintf(line, sizeof line, TEST " file F%d%d.BIN %lu %lu %lu %lu %lu\r\n", who, k, f->size, f->seed,
                         f->seed2, f->at2, f->len2);
                dbgcon(line);
            }
        }
    CHECK(5, writes && (play || (cd_reads && copies)), "all of them worked", cd_reads);
    snprintf(line, sizeof line, TEST " pauses: longest %lu ms, over 50 ms %lu; CD reads %ld, copies %ld, writes %ld\r\n" TEST
             ": PASS\r\n", longest, over, cd_reads, copies, writes);
    fputs(line, stdout);
    dbgcon(line);
    return 0;
}
