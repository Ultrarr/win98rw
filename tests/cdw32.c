/* CDW32.EXE - Win32 files on a CD-ROM that the kernel's own ATAPI driver
 * and ISO 9660 file system serve (kernel/ata.c, kernel/isofs.c; the disc
 * is build/cd.iso from scripts/mkiso.py, with Joliet names):
 *   - the drive is found (D: to H:) and is a CD-ROM drive to
 *     GetDriveType; CDTEST.TXT reads back as written,
 *   - FindFirstFile lists the root with the Joliet names and 8.3 aliases
 *     (a Cyrillic directory name too), a pattern narrows it,
 *   - files open by long name and by alias, BIG.BIN (100000 bytes over
 *     49 blocks) reads back whole and from the middle,
 *   - nothing opens for writing or is created; free space is none,
 *   - MCI's cdaudio device (w32/winmm/mcicda.c) opens by type ID and by
 *     command string, sees the disc (QEMU's table of contents: one data
 *     track, as long as the volume), converts its time formats, and a
 *     play of the data track is silent and over after its length.
 * Prints "CDW32: PASS"; the exit code is the number of the failed check.
 * The number in an alias is the file system's own: Windows 98's CDFS.VXD
 * names the long file LONGF~10.TXT, the kernel's ISO 9660 LONGFI~1.TXT.
 * /R compares CDTEST.TXT and BIG.BIN without assuming specific Joliet
 * aliases, a code page or MCI behaviour.
 * /T also sends the result line to the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int testmode;

static void dbgcon(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what, long got)
{
    char b[200];
    snprintf(b, sizeof b, "CDW32: FAIL %d: %s (got %ld, error %lu)\r\n", n, what, got, GetLastError());
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}

/* an 8.3 alias: head, more characters with a ~, tail */
static int alias(const char *a, const char *head, const char *tail)
{
    size_t n = strlen(a), h = strlen(head), t = strlen(tail);
    return n > h + t && n <= 12 && !strncmp(a, head, h) && !strcmp(a + n - t, tail) && strchr(a, '~');
}

#define CHECK(n, cond, what, got) do { if (!(cond)) fail(n, what, (long)(got)); } while (0)

static const char text[] = "Hello from the CD.\r\n";
static const char longtxt[] = "A long name on a CD.\r\n";
static const char inner[] = "Inside DIR: 0123456789\r\n";
#define BIG 100000

static HANDLE open_r(const char *p, DWORD access, DWORD how)
{
    return CreateFileA(p, access, FILE_SHARE_READ, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void read_all(int n, const char *p, const char *want)
{
    char b[256];
    DWORD got = 0;
    HANDLE h = open_r(p, GENERIC_READ, OPEN_EXISTING);
    CHECK(n, h != INVALID_HANDLE_VALUE, p, 0);
    CHECK(n, ReadFile(h, b, sizeof b, &got, NULL), "ReadFile", 0);
    CHECK(n, got == strlen(want) && !memcmp(b, want, got), p, got);
    CloseHandle(h);
}

static unsigned char big[BIG + 16];

static void read_big(char d)
{
    /* BIG.BIN: byte i is (i * 7 + 3) & 255 */
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%c:\\BIG.BIN", d);
    HANDLE h = open_r(p, GENERIC_READ, OPEN_EXISTING);
    CHECK(11, h != INVALID_HANDLE_VALUE, "BIG.BIN", 0);
    DWORD got = 0;
    CHECK(12, ReadFile(h, big, BIG + 16, &got, NULL) && got == BIG, "read BIG.BIN", got);
    for (int i = 0; i < BIG; i++)
        CHECK(13, big[i] == (unsigned char)(i * 7 + 3), "BIG.BIN's bytes", i);
    CHECK(14, SetFilePointer(h, 70001, NULL, FILE_BEGIN) == 70001, "SetFilePointer", 0);
    CHECK(15, ReadFile(h, big, 5000, &got, NULL) && got == 5000, "read in the middle", got);
    for (int i = 0; i < 5000; i++)
        CHECK(16, big[i] == (unsigned char)((70001 + i) * 7 + 3), "the middle's bytes", i);
    CloseHandle(h);
}

int main(int argc, char **argv)
{
    int reads_only = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
        if (!strcmp(argv[i], "/R") || !strcmp(argv[i], "/r"))
            reads_only = 1;
    }
    char d = 0, p[MAX_PATH], q[MAX_PATH];
    for (char c = 'D'; c <= 'H' && !d; c++) {
        snprintf(p, sizeof p, "%c:\\", c);
        if (GetDriveTypeA(p) != DRIVE_CDROM)
            continue;
        snprintf(p, sizeof p, "%c:\\CDTEST.TXT", c);
        HANDLE h = open_r(p, GENERIC_READ, OPEN_EXISTING);
        if (h != INVALID_HANDLE_VALUE) {
            d = c;
            CloseHandle(h);
        }
    }
    CHECK(1, d, "no CD-ROM drive with CDTEST.TXT", 0);
    snprintf(p, sizeof p, "%c:\\CDTEST.TXT", d);
    read_all(2, p, text);
    if (reads_only) {
        read_big(d);
        const char *ok = "CDW32: data reads: PASS\r\n";
        fputs(ok, stdout);
        dbgcon(ok);
        return 0;
    }

    /* the root: BIG.BIN, CDTEST.TXT, the long name, the directory */
    WIN32_FIND_DATAA fd;
    char dir[MAX_PATH] = "", dalt[14] = "";
    snprintf(p, sizeof p, "%c:\\*", d);
    HANDLE f = FindFirstFileA(p, &fd);
    CHECK(3, f != INVALID_HANDLE_VALUE, "FindFirstFile *", 0);
    int n = 0, seen = 0;
    do {
        n++;
        if (!strcmp(fd.cFileName, "BIG.BIN") && fd.nFileSizeLow == BIG)
            seen |= 1;
        if (!strcmp(fd.cFileName, "CDTEST.TXT") && fd.nFileSizeLow == strlen(text))
            seen |= 2;
        if (!strcmp(fd.cFileName, "Long File Name.txt") && alias(fd.cAlternateFileName, "LONGF", ".TXT") &&
            fd.nFileSizeLow == strlen(longtxt))
            seen |= 4;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.' &&
            strlen(fd.cFileName) == 5 && fd.cAlternateFileName[0]) {
            seen |= 8;
            strcpy(dir, fd.cFileName);
            strcpy(dalt, fd.cAlternateFileName);
        }
    } while (FindNextFileA(f, &fd));
    CHECK(4, GetLastError() == ERROR_NO_MORE_FILES, "FindNextFile end", n);
    FindClose(f);
    CHECK(5, n == 4 && seen == 15, "the root's entries", n * 16 + seen);
    snprintf(p, sizeof p, "%c:\\*.txt", d);
    f = FindFirstFileA(p, &fd);
    CHECK(6, f != INVALID_HANDLE_VALUE, "FindFirstFile *.txt", 0);
    n = 1;
    while (FindNextFileA(f, &fd))
        n++;
    FindClose(f);
    CHECK(7, n == 2, "*.txt", n);

    snprintf(p, sizeof p, "%c:\\Long File Name.txt", d);
    read_all(8, p, longtxt);
    snprintf(p, sizeof p, "%c:\\%s\\Inner File.txt", d, dir);
    read_all(9, p, inner);
    snprintf(p, sizeof p, "%c:\\%s\\*.txt", d, dalt);
    f = FindFirstFileA(p, &fd);
    CHECK(10, f != INVALID_HANDLE_VALUE && alias(fd.cAlternateFileName, "INNER", ".TXT"), "the inner file's alias", 0);
    FindClose(f);
    snprintf(p, sizeof p, "%c:\\%s\\%s", d, dalt, fd.cAlternateFileName);
    read_all(10, p, inner);

    read_big(d);
    snprintf(p, sizeof p, "%c:\\BIG.BIN", d);

    /* read only */
    HANDLE h = open_r(p, GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING);
    CHECK(17, h == INVALID_HANDLE_VALUE, "BIG.BIN opened for writing", 0);
    snprintf(q, sizeof q, "%c:\\NEW.TXT", d);
    h = open_r(q, GENERIC_READ | GENERIC_WRITE, CREATE_NEW);
    CHECK(18, h == INVALID_HANDLE_VALUE, "NEW.TXT created", 0);
    CHECK(19, !DeleteFileA(p), "BIG.BIN deleted", 0);
    snprintf(p, sizeof p, "%c:\\NOSUCH.TXT", d);
    h = open_r(p, GENERIC_READ, OPEN_EXISTING);
    CHECK(20, h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "NOSUCH.TXT", GetLastError());
    DWORD spc, bps, fr, tot;
    snprintf(p, sizeof p, "%c:\\", d);
    CHECK(21, GetDiskFreeSpaceA(p, &spc, &bps, &fr, &tot) && bps == 2048 && fr == 0 && tot > 0, "GetDiskFreeSpace",
          bps);

    /* MCI cdaudio, as games open it: by type ID */
    MCI_OPEN_PARMSA op = { 0, 0, (LPCSTR)(DWORD_PTR)MCI_DEVTYPE_CD_AUDIO, NULL, NULL };
    MCIERROR e = mciSendCommandA(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_TYPE_ID, (DWORD_PTR)&op);
    CHECK(22, !e && op.wDeviceID, "MCI_OPEN cdaudio", e);
    MCI_SET_PARMS setp = { 0, MCI_FORMAT_TMSF, 0 };
    e = mciSendCommandA(op.wDeviceID, MCI_SET, MCI_SET_TIME_FORMAT, (DWORD_PTR)&setp);
    MCI_STATUS_PARMS st = { 0, 0, MCI_STATUS_NUMBER_OF_TRACKS, 0 };
    if (!e)
        e = mciSendCommandA(op.wDeviceID, MCI_STATUS, MCI_STATUS_ITEM, (DWORD_PTR)&st);
    CHECK(23, !e && st.dwReturn == 1, "MCI_STATUS number of tracks", e ? (long)e : (long)st.dwReturn);
    MCI_PLAY_PARMS pl = { 0, MCI_MAKE_TMSF(2, 0, 0, 0), 0 };
    e = mciSendCommandA(op.wDeviceID, MCI_PLAY, MCI_FROM, (DWORD_PTR)&pl);
    CHECK(24, e == MCIERR_OUTOFRANGE, "MCI_PLAY from track 2", e);
    mciSendCommandA(op.wDeviceID, MCI_CLOSE, 0, 0);

    /* and by command string */
    char r[64];
    e = mciSendStringA("open cdaudio alias cd", r, sizeof r, NULL);
    CHECK(25, !e, "open cdaudio alias cd", e);
    e = mciSendStringA("status cd media present", r, sizeof r, NULL);
    CHECK(26, !e && !strcmp(r, "true"), "status cd media present", e);
    e = mciSendStringA("status cd type track 1", r, sizeof r, NULL);
    CHECK(27, !e && !strcmp(r, "other"), "status cd type track 1", e);
    e = mciSendStringA("set cd time format msf", NULL, 0, NULL);
    if (!e)
        e = mciSendStringA("status cd position track 1", r, sizeof r, NULL);
    CHECK(28, !e && !strcmp(r, "00:02:00"), "status cd position track 1", e);
    /* a frame less than the disc, whose size GetDiskFreeSpace gives in
     * whole 32 KiB clusters */
    unsigned min = 0, sec = 0, len = 0, frames = tot * (spc * bps / 2048);
    e = mciSendStringA("status cd length", r, sizeof r, NULL);
    sscanf(r, "%u:%u:%u", &min, &sec, &len);
    len += (min * 60 + sec) * 75 + 1;
    CHECK(29, !e && len >= frames && len < frames + 16, "status cd length = the volume", e);
    e = mciSendStringA("play cd from 00:02:00 to 00:02:30", NULL, 0, NULL);
    if (!e)
        e = mciSendStringA("status cd mode", r, sizeof r, NULL);
    CHECK(30, !e && !strcmp(r, "playing"), "a silent play is playing", e);
    Sleep(1000);
    e = mciSendStringA("status cd mode", r, sizeof r, NULL);
    CHECK(31, !e && !strcmp(r, "stopped"), "and over after its length", e);
    e = mciSendStringA("status cd position", r, sizeof r, NULL);
    CHECK(32, !e && !strcmp(r, "00:02:30"), "at its end", e);
    e = mciSendStringA("close cd", NULL, 0, NULL);
    CHECK(33, !e, "close cd", e);

    const char *ok = "CDW32: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
