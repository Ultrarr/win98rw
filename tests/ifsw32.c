/* IFSW32.EXE - Win32 files on a drive that a file system driver serves
 * through IFSMgr (IFSTEST.VXD on build/ifs.img, kernel/ifsmgr.c):
 *   - the drive is found (D: to H:), GetDriveType and GetLogicalDrives
 *     know it, README.TXT reads back as written,
 *   - FindFirstFile lists the root with the long name and its 8.3 alias,
 *     and nothing else (the label stays out); a pattern narrows it,
 *   - a long name opens, SUB\INNER.TXT opens, a seek from the end works,
 *   - a write in place reads back; files that are not there, or a
 *     directory, refuse to open; GetFileAttributes; free space,
 *   - DuplicateHandle shares the position, GetFileInformationByHandle.
 * Prints "IFSW32: PASS"; the exit code is the number of the failed check.
 * /T also sends the result line to the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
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
    snprintf(b, sizeof b, "IFSW32: FAIL %d: %s (got %ld, error %lu)\r\n", n, what, got, GetLastError());
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}

#define CHECK(n, cond, what, got) do { if (!(cond)) fail(n, what, (long)(got)); } while (0)

static const char readme[] = "Hello from the IFSTEST file system driver.\r\n";
static const char longtxt[] = "A long name, served by an FSD.\r\n";
static const char inner[] = "Inside SUB: 0123456789\r\n";

static HANDLE open_r(const char *p, DWORD access)
{
    return CreateFileA(p, access, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void read_all(int n, const char *p, const char *want)
{
    char b[256];
    DWORD got = 0;
    HANDLE h = open_r(p, GENERIC_READ);
    CHECK(n, h != INVALID_HANDLE_VALUE, p, 0);
    CHECK(n, ReadFile(h, b, sizeof b, &got, NULL), "ReadFile", 0);
    CHECK(n, got == strlen(want) && !memcmp(b, want, got), p, got);
    CHECK(n, GetFileSize(h, NULL) == strlen(want), "GetFileSize", GetFileSize(h, NULL));
    CloseHandle(h);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
    char d = 0, p[MAX_PATH];
    for (char c = 'D'; c <= 'H' && !d; c++) {
        snprintf(p, sizeof p, "%c:\\README.TXT", c);
        HANDLE h = open_r(p, GENERIC_READ);
        if (h != INVALID_HANDLE_VALUE) {
            d = c;
            CloseHandle(h);
        }
    }
    CHECK(1, d, "no drive with README.TXT", 0);
    CHECK(2, GetLogicalDrives() >> (d - 'A') & 1, "GetLogicalDrives", GetLogicalDrives());
    snprintf(p, sizeof p, "%c:\\README.TXT", d);
    read_all(3, p, readme);

    /* the root: README.TXT, the long name, SUB; not the label */
    WIN32_FIND_DATAA fd;
    snprintf(p, sizeof p, "%c:\\*", d);
    HANDLE f = FindFirstFileA(p, &fd);
    CHECK(4, f != INVALID_HANDLE_VALUE, "FindFirstFile *", 0);
    int n = 0, seen = 0;
    do {
        n++;
        if (!strcmp(fd.cFileName, "README.TXT"))
            seen |= 1;
        if (!strcmp(fd.cFileName, "Long File Name.txt") && !strcmp(fd.cAlternateFileName, "LONGFI~1.TXT") &&
            fd.nFileSizeLow == strlen(longtxt))
            seen |= 2;
        if (!strcmp(fd.cFileName, "SUB") && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            seen |= 4;
    } while (FindNextFileA(f, &fd));
    CHECK(5, GetLastError() == ERROR_NO_MORE_FILES, "FindNextFile end", n);
    FindClose(f);
    CHECK(6, n == 3 && seen == 7, "the root's entries", n * 16 + seen);
    snprintf(p, sizeof p, "%c:\\*.txt", d);
    f = FindFirstFileA(p, &fd);
    CHECK(7, f != INVALID_HANDLE_VALUE, "FindFirstFile *.txt", 0);
    n = 1;
    while (FindNextFileA(f, &fd))
        n++;
    FindClose(f);
    CHECK(8, n == 2, "*.txt", n);
    snprintf(p, sizeof p, "%c:\\NOSUCH*", d);
    f = FindFirstFileA(p, &fd);
    CHECK(9, f == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "FindFirstFile NOSUCH*", 0);

    snprintf(p, sizeof p, "%c:\\Long File Name.txt", d);
    read_all(10, p, longtxt);
    snprintf(p, sizeof p, "%c:\\LONGFI~1.TXT", d);
    read_all(11, p, longtxt);
    snprintf(p, sizeof p, "%c:\\SUB\\INNER.TXT", d);
    read_all(12, p, inner);

    /* in place: write, seek from the end, read back; a duplicate shares the position */
    HANDLE h = open_r(p, GENERIC_READ | GENERIC_WRITE);
    CHECK(13, h != INVALID_HANDLE_VALUE, "open for writing", 0);
    DWORD put = 0, got = 0;
    CHECK(14, SetFilePointer(h, 12, NULL, FILE_BEGIN) == 12, "SetFilePointer", 0);
    CHECK(15, WriteFile(h, "ABCDEFGHIJ", 10, &put, NULL) && put == 10, "WriteFile", put);
    CHECK(16, SetFilePointer(h, -(LONG)(strlen(inner) - 12), NULL, FILE_END) == 12, "seek from the end", 0);
    HANDLE h2;
    CHECK(17, DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &h2, 0, FALSE, DUPLICATE_SAME_ACCESS),
          "DuplicateHandle", 0);
    char b[64];
    CHECK(18, ReadFile(h2, b, 10, &got, NULL) && got == 10 && !memcmp(b, "ABCDEFGHIJ", 10), "read back", got);
    CHECK(19, SetFilePointer(h, 0, NULL, FILE_CURRENT) == 22, "the shared position", SetFilePointer(h, 0, NULL, FILE_CURRENT));
    BY_HANDLE_FILE_INFORMATION bi;
    CHECK(20, GetFileInformationByHandle(h, &bi) && bi.nFileSizeLow == strlen(inner), "GetFileInformationByHandle",
          bi.nFileSizeLow);
    CloseHandle(h2);
    CloseHandle(h);

    snprintf(p, sizeof p, "%c:\\NOSUCH.TXT", d);
    h = open_r(p, GENERIC_READ);
    CHECK(21, h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "NOSUCH.TXT", GetLastError());
    snprintf(p, sizeof p, "%c:\\NODIR\\X.TXT", d);
    h = open_r(p, GENERIC_READ);
    CHECK(22, h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PATH_NOT_FOUND, "NODIR\\X.TXT", GetLastError());
    snprintf(p, sizeof p, "%c:\\SUB", d);
    DWORD a = GetFileAttributesA(p);
    CHECK(23, a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY), "GetFileAttributes SUB", a);
    snprintf(p, sizeof p, "%c:\\README.TXT", d);
    a = GetFileAttributesA(p);
    CHECK(24, a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY), "GetFileAttributes README", a);
    DWORD spc, bps, fr, tot;
    snprintf(p, sizeof p, "%c:\\", d);
    CHECK(25, GetDiskFreeSpaceA(p, &spc, &bps, &fr, &tot) && bps == 512 && tot > 0, "GetDiskFreeSpace", tot);
    CHECK(26, GetDriveTypeA(p) == DRIVE_FIXED || GetDriveTypeA(p) == DRIVE_REMOTE, "GetDriveType", GetDriveTypeA(p));

    const char *ok = "IFSW32: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
