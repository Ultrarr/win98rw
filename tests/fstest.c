/* FSTEST.EXE - Win32 files on the kernel's own disk (C:, kernel/kfs.c):
 * KERNEL32 opens, reads, writes and lists them through the kernel, DOS
 * programs reach the same files through DOS, and a DOS program that locks
 * the volume gets it to itself and gives it back.
 *   - create, write in odd pieces across many clusters, read back with
 *     seeks, a write past the end (the gap reads as zeros), cut the end,
 *   - a duplicated handle shares the position, file times stay as set,
 *   - read-only files refuse writing and deleting, attributes,
 *   - 90 files in one directory (more than a cluster of entries), listing
 *     with wildcards, rename, move to another directory, delete,
 *   - another thread runs while one ReadFile or WriteFile moves many
 *     32 KiB chunks (KERNEL32 lets it in between them),
 *   - GetDriveTypeA is DRIVE_FIXED, free space goes down as files grow,
 *   - DOS's COPY (COMMAND.COM) copies a file Win32 wrote, Win32 reads it,
 *   - FSLOCK.COM's volume lock is refused while a file is open, then works:
 *     DOS writes and deletes under it, the kernel sees that afterwards and
 *     its own allocations do not run over DOS's file.
 * Everything happens in C:\FSTMP, which is removed at the end; the test
 * run then checks the disk with fsck.fat (scripts/test-qemu.sh). Prints
 * "FSTEST: PASS"; the exit code is the number of the failed check. /T also
 * sends the result line to the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int testmode;
static char dir[MAX_PATH];          /* where FSLOCK.COM is: this program's directory */

static void dbgcon(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what, long got)
{
    char b[200];
    snprintf(b, sizeof b, "FSTEST: FAIL %d: %s (got %ld, error %lu)\r\n", n, what, got, GetLastError());
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}

#define CHECK(n, cond, what, got) do { if (!(cond)) fail(n, what, (long)(got)); } while (0)

static unsigned char pat(DWORD i) { return (unsigned char)(i * 7 + (i >> 9) * 13 + 1); }

static HANDLE open_rw(const char *p, DWORD disp)
{
    return CreateFileA(p, GENERIC_READ | GENERIC_WRITE, 0, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* a program, to its end: its exit code, or -1 */
static long run(const char *cmd)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    char line[300];
    snprintf(line, sizeof line, "%s", cmd);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (long)code;
}

static unsigned char buf[65536], buf2[65536];

/* a thread that only counts, in its own code: it runs while the main
 * thread is inside a long ReadFile only if KERNEL32 lets it */
static volatile LONG counted, stop_counting;
static DWORD WINAPI counter(LPVOID unused)
{
    (void)unused;
    while (!stop_counting)
        counted++;
    return 0;
}

#define BIG 300000u                 /* 147 clusters of 2 KiB */

static void big_file(void)
{
    HANDLE f = open_rw("C:\\FSTMP\\BIG.DAT", CREATE_NEW);
    CHECK(3, f != INVALID_HANDLE_VALUE, "CreateFileA CREATE_NEW", 0);
    CHECK(3, GetFileType(f) == FILE_TYPE_DISK, "GetFileType", GetFileType(f));
    DWORD at = 0, n;
    while (at < BIG) {                  /* pieces that never line up with a sector */
        DWORD k = BIG - at < 7777 ? BIG - at : 7777;
        for (DWORD i = 0; i < k; i++)
            buf[i] = pat(at + i);
        CHECK(4, WriteFile(f, buf, k, &n, NULL) && n == k, "WriteFile", n);
        at += k;
    }
    CHECK(4, GetFileSize(f, NULL) == BIG, "GetFileSize after writing", GetFileSize(f, NULL));
    /* read back from places all over it */
    static const DWORD at_list[] = { 0, 1, 511, 512, 2047, 2048, 4095, 65535, 131072 - 3, 299000, BIG - 1 };
    for (unsigned j = 0; j < sizeof at_list / sizeof at_list[0]; j++) {
        DWORD p = at_list[j], want = BIG - p < 3000 ? BIG - p : 3000;
        CHECK(5, SetFilePointer(f, (LONG)p, NULL, FILE_BEGIN) == p, "SetFilePointer", p);
        CHECK(5, ReadFile(f, buf, 3000, &n, NULL) && n == want, "ReadFile length", n);
        for (DWORD i = 0; i < n; i++)
            CHECK(5, buf[i] == pat(p + i), "ReadFile data", p + i);
    }
    CHECK(5, ReadFile(f, buf, 10, &n, NULL) && n == 0, "ReadFile at the end", n);
    /* the whole file in one call, as programs load files */
    static unsigned char whole[BIG];
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    CHECK(5, ReadFile(f, whole, BIG + 100, &n, NULL) && n == BIG, "ReadFile of all of it", n);
    for (DWORD i = 0; i < BIG; i++)
        CHECK(5, whole[i] == pat(i), "ReadFile of all of it: data", i);
    /* again with a thread that counts: it gets the CPU between the chunks */
    HANDLE th = CreateThread(NULL, 0, counter, NULL, 0, NULL);
    CHECK(22, th != NULL, "CreateThread", 0);
    while (!counted)
        Sleep(1);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    LONG before = counted;
    BOOL ok = ReadFile(f, whole, BIG, &n, NULL);
    LONG during = counted - before;
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    before = counted;
    DWORD took = GetTickCount();
    BOOL ok2 = WriteFile(f, whole, BIG, &n, NULL);
    took = GetTickCount() - took;
    LONG during_w = counted - before;
    stop_counting = 1;
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    CHECK(22, ok && ok2 && n == BIG, "ReadFile and WriteFile with another thread", n);
    CHECK(22, during > 0, "another thread runs during a long ReadFile", during);
    /* a write that only fills the cache takes less than a time slice, and
     * tests/host/writeyield.c checks when a longer one passes the CPU on */
    CHECK(22, during_w > 0 || took < 20, "another thread runs during a long WriteFile", took);
    /* a write past the end: the gap is zeros */
    CHECK(6, SetFilePointer(f, BIG + 5000, NULL, FILE_BEGIN) == BIG + 5000, "seek past the end", 0);
    CHECK(6, WriteFile(f, "END", 3, &n, NULL) && n == 3, "write past the end", n);
    CHECK(6, GetFileSize(f, NULL) == BIG + 5003, "size after the gap", GetFileSize(f, NULL));
    SetFilePointer(f, BIG, NULL, FILE_BEGIN);
    CHECK(6, ReadFile(f, buf, 5003, &n, NULL) && n == 5003, "read the gap", n);
    for (DWORD i = 0; i < 5000; i++)
        CHECK(6, !buf[i], "the gap reads as zeros", i);
    CHECK(6, !memcmp(buf + 5000, "END", 3), "the bytes after the gap", buf[5000]);
    /* cut it back */
    SetFilePointer(f, BIG, NULL, FILE_BEGIN);
    CHECK(7, SetEndOfFile(f), "SetEndOfFile", 0);
    CHECK(7, GetFileSize(f, NULL) == BIG, "size after SetEndOfFile", GetFileSize(f, NULL));
    CHECK(7, SetFilePointer(f, -10, NULL, FILE_END) == BIG - 10, "SetFilePointer from the end", 0);
    CHECK(7, SetFilePointer(f, -1, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER, "a seek before the start", 0);
    CHECK(7, WriteFile(f, buf, 0, &n, NULL) && n == 0 && GetFileSize(f, NULL) == BIG, "a write of nothing changes nothing", GetFileSize(f, NULL));
    /* an OVERLAPPED says where, on a file opened without FILE_FLAG_OVERLAPPED too */
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = 131072 - 3;
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    CHECK(23, ReadFile(f, buf, 10, &n, &ov) && n == 10 && buf[0] == pat(131072 - 3) && buf[9] == pat(131072 + 6),
          "ReadFile at an OVERLAPPED's offset", n);
    CHECK(23, ov.InternalHigh == 10 && !WaitForSingleObject(ov.hEvent, 0), "its result and event", ov.InternalHigh);
    CHECK(23, SetFilePointer(f, 0, NULL, FILE_CURRENT) == 131072 + 7, "the position after it", 0);
    ov.Offset = 40;
    CHECK(23, WriteFile(f, buf, 1, &n, &ov) && n == 1 && ReadFile(f, buf + 1, 1, NULL, &ov) && buf[1] == buf[0],
          "WriteFile at an OVERLAPPED's offset", n);
    buf[0] = pat(40);
    CHECK(23, WriteFile(f, buf, 1, &n, &ov), "the old byte back", n);
    ov.Offset = BIG;
    CHECK(23, !ReadFile(f, buf, 1, &n, &ov) && GetLastError() == ERROR_HANDLE_EOF && !n, "ReadFile at an offset past the end", GetLastError());
    CloseHandle(ov.hEvent);
    /* a duplicate shares the position */
    HANDLE d;
    CHECK(8, DuplicateHandle(GetCurrentProcess(), f, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS), "DuplicateHandle", 0);
    SetFilePointer(f, 100, NULL, FILE_BEGIN);
    CHECK(8, ReadFile(d, buf, 4, &n, NULL) && n == 4 && buf[0] == pat(100), "the duplicate reads at the original's position", buf[0]);
    CHECK(8, SetFilePointer(f, 0, NULL, FILE_CURRENT) == 104, "and moves it", SetFilePointer(f, 0, NULL, FILE_CURRENT));
    CloseHandle(f);
    CHECK(8, ReadFile(d, buf, 4, &n, NULL) && n == 4 && buf[0] == pat(104), "the duplicate outlives the original", buf[0]);
    /* the time stamp stays as set */
    SYSTEMTIME st = { 1999, 12, 5, 31, 23, 58, 0, 0 };
    FILETIME ft, got;
    SystemTimeToFileTime(&st, &ft);
    CHECK(9, SetFileTime(d, NULL, NULL, &ft), "SetFileTime", 0);
    CloseHandle(d);
    f = CreateFileA("C:\\FSTMP\\BIG.DAT", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(9, f != INVALID_HANDLE_VALUE, "open again", 0);
    CHECK(9, GetFileTime(f, NULL, NULL, &got) && !CompareFileTime(&ft, &got), "GetFileTime", got.dwLowDateTime);
    CHECK(9, GetFileSize(f, NULL) == BIG, "size when opened again", GetFileSize(f, NULL));
    CloseHandle(f);
}

static void attributes(void)
{
    HANDLE f = open_rw("C:\\FSTMP\\RO.TXT", CREATE_ALWAYS);
    DWORD n;
    CHECK(10, f != INVALID_HANDLE_VALUE && WriteFile(f, "read only", 9, &n, NULL), "make RO.TXT", 0);
    CloseHandle(f);
    CHECK(10, SetFileAttributesA("C:\\FSTMP\\RO.TXT", FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN), "SetFileAttributesA", 0);
    DWORD a = GetFileAttributesA("C:\\FSTMP\\RO.TXT");
    CHECK(10, a == (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_ARCHIVE) ||
              a == (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN), "GetFileAttributesA", a);
    CHECK(10, open_rw("C:\\FSTMP\\RO.TXT", OPEN_EXISTING) == INVALID_HANDLE_VALUE &&
              GetLastError() == ERROR_ACCESS_DENIED, "a read-only file refuses writing", 0);
    CHECK(10, !DeleteFileA("C:\\FSTMP\\RO.TXT") && GetLastError() == ERROR_ACCESS_DENIED,
          "a read-only file refuses deleting", 0);
    CHECK(10, SetFileAttributesA("C:\\FSTMP\\RO.TXT", FILE_ATTRIBUTE_NORMAL) && DeleteFileA("C:\\FSTMP\\RO.TXT"),
          "deleted once writable", 0);
    CHECK(10, GetFileAttributesA("C:\\FSTMP\\RO.TXT") == INVALID_FILE_ATTRIBUTES &&
              GetLastError() == ERROR_FILE_NOT_FOUND, "gone", GetLastError());
    CHECK(10, GetFileAttributesA("C:\\FSTMP") == FILE_ATTRIBUTE_DIRECTORY, "a directory's attributes",
          GetFileAttributesA("C:\\FSTMP"));
    CHECK(10, CreateFileA("C:\\FSTMP\\NO\\SUCH.TXT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) ==
              INVALID_HANDLE_VALUE && GetLastError() == ERROR_PATH_NOT_FOUND, "a missing directory", 0);
    CHECK(10, open_rw("C:\\FSTMP\\BIG.DAT", CREATE_NEW) == INVALID_HANDLE_VALUE &&
              GetLastError() == ERROR_FILE_EXISTS, "CREATE_NEW of a file that is there", 0);
    f = open_rw("C:\\FSTMP\\BIG.DAT", OPEN_ALWAYS);
    CHECK(10, f != INVALID_HANDLE_VALUE && GetLastError() == ERROR_ALREADY_EXISTS, "OPEN_ALWAYS of a file that is there", 0);
    CloseHandle(f);
}

static int count(const char *pattern)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int n = 0;
    do
        n++;
    while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

static void directories(void)
{
    char p[MAX_PATH];
    DWORD n;
    for (int i = 0; i < 90; i++) {
        snprintf(p, sizeof p, "C:\\FSTMP\\SUB\\F%02d.%s", i, i % 3 ? "TXT" : "LOG");
        HANDLE f = open_rw(p, CREATE_NEW);
        CHECK(11, f != INVALID_HANDLE_VALUE, "create one of 90 files", i);
        snprintf((char *)buf, 64, "file %d\r\n", i);
        WriteFile(f, buf, (DWORD)strlen((char *)buf), &n, NULL);
        CloseHandle(f);
    }
    CHECK(12, count("C:\\FSTMP\\SUB\\*.*") == 92, "files listed, with . and ..", count("C:\\FSTMP\\SUB\\*.*"));
    CHECK(12, count("C:\\FSTMP\\SUB\\*.LOG") == 30, "*.LOG", count("C:\\FSTMP\\SUB\\*.LOG"));
    CHECK(12, count("C:\\FSTMP\\SUB\\F8?.TXT") == 7, "F8?.TXT", count("C:\\FSTMP\\SUB\\F8?.TXT"));
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("C:\\FSTMP\\SUB\\F42.LOG", &fd);
    CHECK(12, h != INVALID_HANDLE_VALUE && !strcmp(fd.cFileName, "F42.LOG") && fd.nFileSizeLow == 9,
          "FindFirstFileA of one file", fd.nFileSizeLow);
    FindClose(h);
    CHECK(12, FindFirstFileA("C:\\FSTMP\\SUB\\*.XYZ", &fd) == INVALID_HANDLE_VALUE &&
              GetLastError() == ERROR_FILE_NOT_FOUND, "nothing found", 0);
    /* relative names, from the current directory */
    char was[MAX_PATH];
    GetCurrentDirectoryA(sizeof was, was);
    CHECK(13, SetCurrentDirectoryA("C:\\FSTMP\\SUB"), "SetCurrentDirectoryA", 0);
    CHECK(13, GetFileAttributesA("F07.TXT") != INVALID_FILE_ATTRIBUTES, "a relative name", 0);
    CHECK(13, GetFileAttributesA("..\\BIG.DAT") != INVALID_FILE_ATTRIBUTES, "..", 0);
    CHECK(13, GetFileAttributesA("\\FSTMP\\SUB\\F07.TXT") != INVALID_FILE_ATTRIBUTES, "from the root", 0);
    SetCurrentDirectoryA(was);
    /* rename and move */
    CHECK(14, MoveFileA("C:\\FSTMP\\SUB\\F01.TXT", "C:\\FSTMP\\SUB\\RENAMED.TXT"), "MoveFileA: rename", 0);
    CHECK(14, MoveFileA("C:\\FSTMP\\SUB\\F02.TXT", "C:\\FSTMP\\MOVED.TXT"), "MoveFileA: move", 0);
    CHECK(14, !MoveFileA("C:\\FSTMP\\SUB\\F04.TXT", "C:\\FSTMP\\SUB\\F05.TXT") &&
              GetLastError() == ERROR_ALREADY_EXISTS, "MoveFileA onto a file that is there", GetLastError());
    HANDLE f = CreateFileA("C:\\FSTMP\\MOVED.TXT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(14, f != INVALID_HANDLE_VALUE && ReadFile(f, buf, 100, &n, NULL) && n == 8 && !memcmp(buf, "file 2\r\n", 8),
          "the moved file", n);
    CloseHandle(f);
    CHECK(14, !RemoveDirectoryA("C:\\FSTMP\\SUB"), "a directory with files stays", 0);
    for (int i = 0; i < 90; i++) {
        snprintf(p, sizeof p, "C:\\FSTMP\\SUB\\F%02d.%s", i, i % 3 ? "TXT" : "LOG");
        CHECK(15, DeleteFileA(p) || i == 1 || i == 2, "DeleteFileA", i);
    }
    CHECK(15, DeleteFileA("C:\\FSTMP\\SUB\\RENAMED.TXT") && DeleteFileA("C:\\FSTMP\\MOVED.TXT"), "the moved ones", 0);
    CHECK(15, count("C:\\FSTMP\\SUB\\*.*") == 2, "only . and .. left", count("C:\\FSTMP\\SUB\\*.*"));
    CHECK(15, RemoveDirectoryA("C:\\FSTMP\\SUB"), "RemoveDirectoryA", 0);
}

static void dos_side(void)
{
    char cmd[MAX_PATH + 64], comspec[MAX_PATH];
    DWORD n;
    if (!GetEnvironmentVariableA("COMSPEC", comspec, sizeof comspec))
        strcpy(comspec, "COMMAND.COM");
    snprintf(cmd, sizeof cmd, "%s /C COPY C:\\FSTMP\\BIG.DAT C:\\FSTMP\\COPY.DAT", comspec);
    long r = run(cmd);
    CHECK(17, r == 0, "DOS COPY ran", r);
    HANDLE f = CreateFileA("C:\\FSTMP\\COPY.DAT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(17, f != INVALID_HANDLE_VALUE, "the copy DOS made", 0);
    CHECK(17, GetFileSize(f, NULL) == BIG, "its size", GetFileSize(f, NULL));
    DWORD at = 0;
    while (ReadFile(f, buf, sizeof buf, &n, NULL) && n) {
        for (DWORD i = 0; i < n; i++)
            CHECK(17, buf[i] == pat(at + i), "the copy's data", at + i);
        at += n;
    }
    CHECK(17, at == BIG, "all of the copy", at);

    /* a lock is refused while a file of the volume is open */
    snprintf(cmd, sizeof cmd, "%sFSLOCK.COM", dir);
    r = run(cmd);
    CHECK(18, r == 1, "FSLOCK while a file is open: refused", r);
    CloseHandle(f);
    CHECK(18, DeleteFileA("C:\\FSTMP\\COPY.DAT"), "delete the copy", 0);

    /* now it works: DOS writes DOS.TXT and deletes GONE.TXT */
    f = open_rw("C:\\FSTMP\\GONE.TXT", CREATE_NEW);
    CHECK(19, f != INVALID_HANDLE_VALUE && WriteFile(f, "bye", 3, &n, NULL), "GONE.TXT", 0);
    CloseHandle(f);
    r = run(cmd);
    CHECK(19, r == 0, "FSLOCK with nothing open", r);
    CHECK(19, GetFileAttributesA("C:\\FSTMP\\GONE.TXT") == INVALID_FILE_ATTRIBUTES, "DOS deleted GONE.TXT", 0);
    /* the kernel's next clusters must not be DOS.TXT's */
    f = open_rw("C:\\FSTMP\\AFTER.DAT", CREATE_NEW);
    CHECK(20, f != INVALID_HANDLE_VALUE, "a file after the lock", 0);
    memset(buf2, 0xA5, sizeof buf2);
    CHECK(20, WriteFile(f, buf2, sizeof buf2, &n, NULL) && n == sizeof buf2, "write after the lock", n);
    CloseHandle(f);
    f = CreateFileA("C:\\FSTMP\\DOS.TXT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(20, f != INVALID_HANDLE_VALUE, "the file DOS wrote under the lock", 0);
    CHECK(20, ReadFile(f, buf, sizeof buf, &n, NULL) && n == 200 * 29, "its size", n);
    for (DWORD i = 0; i < n; i += 29)
        CHECK(20, !memcmp(buf + i, "written by DOS under a lock\r\n", 29), "its lines", i);
    CloseHandle(f);
    CHECK(20, DeleteFileA("C:\\FSTMP\\DOS.TXT") && DeleteFileA("C:\\FSTMP\\AFTER.DAT"), "delete them", 0);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!_stricmp(argv[i], "/T"))
            testmode = 1;
    GetModuleFileNameA(NULL, dir, sizeof dir);
    char *slash = strrchr(dir, '\\');
    if (slash)
        slash[1] = 0;

    CHECK(1, GetDriveTypeA("C:\\") == DRIVE_FIXED, "GetDriveTypeA C:", GetDriveTypeA("C:\\"));
    DWORD spc, bps, free0, total, free1;
    CHECK(1, GetDiskFreeSpaceA("C:\\", &spc, &bps, &free0, &total) && bps == 512 && spc && free0 < total,
          "GetDiskFreeSpaceA", free0);
    CHECK(2, CreateDirectoryA("C:\\FSTMP", NULL), "CreateDirectoryA", 0);
    CHECK(2, !CreateDirectoryA("C:\\FSTMP", NULL), "CreateDirectoryA of one that is there", 0);
    CHECK(2, CreateDirectoryA("C:\\FSTMP\\SUB", NULL), "a directory in it", 0);
    big_file();
    GetDiskFreeSpaceA("C:\\", &spc, &bps, &free1, &total);
    CHECK(16, free0 - free1 >= (BIG + spc * bps - 1) / (spc * bps), "free space after BIG.DAT", free0 - free1);
    attributes();
    directories();
    dos_side();
    CHECK(21, DeleteFileA("C:\\FSTMP\\BIG.DAT") && RemoveDirectoryA("C:\\FSTMP"), "clean up", 0);
    GetDiskFreeSpaceA("C:\\", &spc, &bps, &free1, &total);
    CHECK(21, free1 == free0, "all the space back", (long)free0 - (long)free1);
    fputs("FSTEST: PASS\r\n", stdout);
    dbgcon("FSTEST: PASS\r\n");
    return 0;
}
