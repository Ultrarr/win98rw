/* FATW32 /T [R] -- FATDOS creates the first file. R only reads it
 * and the files from the first boot. No CRT required.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define DIR "D:\\Long Folder\\"
#define REPORT DIR "Shared report.txt"
#define SECOND DIR "Shared result.txt"
#define BIG DIR "Several clusters.bin"
#define SIZE 70000

static void log_line(const char *s)
{
    while (*s)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s++));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        log_line("FATW32: FAIL ");
        log_line(what);
        log_line("\r\n");
        ExitProcess(1);
    }
}

static void read_file(const char *path, const char *expected, DWORD size)
{
    static char buf[SIZE + 1];
    DWORD n;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, path);
    check(ReadFile(h, buf, sizeof buf, &n, NULL) && n == size, "read length");
    for (DWORD i = 0; i < n; i++)
        if (buf[i] != expected[i])
            check(0, path);
    check(CloseHandle(h), "close reader");
}

static void names(const char *path, const char *name, const char *alias)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path, &fd);
    check(h != INVALID_HANDLE_VALUE, path);
    check(!lstrcmpA(fd.cFileName, name), name);
    check(!lstrcmpA(fd.cAlternateFileName, alias), alias);
    check(FindClose(h), "close search");
}

void __stdcall start(void)
{
    static char big[SIZE];
    const char *p = GetCommandLineA();
    while (*p && *p != ' ')
        p++;
    while (*p == ' ')
        p++;
    int again = !lstrcmpA(p, "/T R");
    if (!again && lstrcmpA(p, "/T"))
        ExitProcess(2);
    for (DWORD i = 0; i < SIZE; i++)
        big[i] = (char)('A' + i % 23);
    if (!again) {
        DWORD n;
        read_file(REPORT, "DOS\r\n", 5);
        HANDLE h = CreateFileA(REPORT, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        check(h != INVALID_HANDLE_VALUE, "open DOS file");
        check(SetFilePointer(h, 0, NULL, FILE_END) == 5, "seek");
        check(WriteFile(h, "Win32\r\n", 7, &n, NULL) && n == 7, "append");
        check(CloseHandle(h), "close report");
        h = CreateFileA(BIG, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        check(h != INVALID_HANDLE_VALUE, BIG);
        check(WriteFile(h, big, 1000, &n, NULL) && n == 1000, "first write");
        check(WriteFile(h, big + 1000, SIZE - 1000, &n, NULL) && n == SIZE - 1000, "large write");
        check(CloseHandle(h), "close big");
        check(CopyFileA(REPORT, DIR "Temporary copy.txt", TRUE), "copy");
        check(MoveFileA(DIR "Temporary copy.txt", DIR "TEMPORARY COPY.TXT"), "change case");
        names(DIR "TEMPORARY COPY.TXT", "TEMPORARY COPY.TXT", "TEMPOR~1.TXT");
        check(MoveFileA(DIR "Temporary copy.txt", SECOND), "rename");
        check(GetFileAttributesA(DIR "Temporary copy.txt") == INVALID_FILE_ATTRIBUTES, "old name");
    }
    names(REPORT, "Shared report.txt", "SHARED~1.TXT");
    names(SECOND, "Shared result.txt", "SHARED~2.TXT");
    read_file("D:\\LONGFO~1\\SHARED~1.TXT", "DOS\r\nWin32\r\n", 12);
    read_file(SECOND, "DOS\r\nWin32\r\n", 12);
    read_file(BIG, big, SIZE);
    log_line(again ? "FATW32: REMOUNT PASS\r\n" : "FATW32: PASS\r\n");
    ExitProcess(0);
}
