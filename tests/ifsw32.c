/* IFSW32.EXE - Win32 files on a drive that a file system driver serves
 * through IFSMgr (IFSTEST.VXD on build/ifs.img, kernel/ifsmgr.c):
 *   - the drive is found (D: to H:), GetDriveType and GetLogicalDrives
 *     know it, README.TXT reads back as written,
 *   - FindFirstFile lists the root with the long name and its 8.3 alias,
 *     and nothing else (the label stays out); a pattern narrows it,
 *   - a long name opens, SUB\INNER.TXT opens, a seek from the end works,
 *   - a write in place reads back; files that are not there, or a
 *     directory, refuse to open; GetFileAttributes; free space,
 *   - DuplicateHandle shares the position, GetFileInformationByHandle,
 *   - DOS.TXT, which IFSDOS wrote, reads back and is deleted,
 *   - a long name is created (with its alias), written, read back, cut
 *     with SetEndOfFile; CREATE_NEW over it fails; deleting it while open
 *     fails; it is moved; a directory with a file in it refuses to go; a
 *     full file takes a short write, then ERROR_DISK_FULL; a read-only
 *     file refuses to open for writing,
 *   - share modes and LockFile through the FSD: another open is kept from
 *     the locked bytes, a transfer that meets them does nothing at all;
 *     a view of the file lacks the locked page only; a child's end gives
 *     its ranges back,
 *   - release: IFSSTAT.TXT (the FSD's open files and searches) reads
 *     F=00 S=00 at the start, after the writes and after a child process
 *     (IFSW32 /C) that ends with a file and a search open. This process
 *     too ends with a file and a search open: IFSDOS /Z then checks that
 *     KERNEL32's end released them.
 * Prints "IFSW32: PASS"; the exit code is the number of the failed check.
 * /T also sends the result line to the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <string.h>
#define TEST "IFSW32"
#include "lib/crt.h"

static const char readme[] = "Hello from the IFSTEST file system driver.\r\n";
static const char longtxt[] = "A long name, served by an FSD.\r\n";
static const char inner[] = "Inside SUB: 0123456789\r\n";

static char drv;

static const char *on(const char *rest)
{
    static char b[4][MAX_PATH];
    static int k;
    k = (k + 1) & 3;
    snprintf(b[k], sizeof b[k], "%c:\\%s", drv, rest);
    return b[k];
}

/* IFSSTAT.TXT: what the FSD has open */
static void stat_zero(int n)
{
    char b[32] = { 0 };
    DWORD got = 0;
    HANDLE h = CreateFileA(on("IFSSTAT.TXT"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(n, h != INVALID_HANDLE_VALUE, "open IFSSTAT.TXT", 0);
    ReadFile(h, b, sizeof b - 1, &got, NULL);
    CloseHandle(h);
    if (got != 11 || memcmp(b, "F=00 S=00\r\n", 11)) {
        b[got > 9 ? 9 : got] = 0;
        char m[64];
        snprintf(m, sizeof m, "IFSSTAT.TXT reads %s", b);
        fail(n, m, got);
    }
}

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

/* locked ranges, share modes and a view with locked bytes; Locks.dat stays
 * for the child, which locks and does not unlock */
static void locks(void)
{
    static char big[8000], back[8000];
    DWORD put = 0, got = 0;
    for (unsigned i = 0; i < sizeof big; i++)
        big[i] = (char)(i * 7 + 1);
    const DWORD rw = GENERIC_READ | GENERIC_WRITE, all = FILE_SHARE_READ | FILE_SHARE_WRITE;
    HANDLE a = CreateFileA(on("Locks.dat"), rw, all, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(60, a != INVALID_HANDLE_VALUE && WriteFile(a, big, sizeof big, &put, NULL) && put == sizeof big, "Locks.dat", put);
    HANDLE b = CreateFileA(on("Locks.dat"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(61, b == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "a writer denied", GetLastError());
    b = CreateFileA(on("Locks.dat"), rw, all, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(62, b != INVALID_HANDLE_VALUE, "a second open", GetLastError());
    CHECK(63, LockFile(a, 5000, 0, 100, 0), "LockFile", GetLastError());
    CHECK(64, !LockFile(b, 5099, 0, 1, 0) && GetLastError() == ERROR_LOCK_VIOLATION, "LockFile over it", GetLastError());
    SetFilePointer(a, 0, NULL, FILE_BEGIN);
    CHECK(65, ReadFile(a, back, sizeof back, &got, NULL) && got == sizeof back && !memcmp(back, big, got), "the owner reads", got);
    got = 1;
    CHECK(66, !ReadFile(b, back, sizeof back, &got, NULL) && GetLastError() == ERROR_LOCK_VIOLATION && !got,
          "another open reads", GetLastError());
    memset(back, 0x55, sizeof back);
    put = 1;
    CHECK(67, !WriteFile(b, back, 6000, &put, NULL) && GetLastError() == ERROR_LOCK_VIOLATION && !put,
          "another open writes", GetLastError());
    SetFilePointer(b, 100, NULL, FILE_BEGIN);
    CHECK(68, !SetEndOfFile(b) && GetLastError() == ERROR_LOCK_VIOLATION, "SetEndOfFile before it", GetLastError());
    SetFilePointer(b, 0, NULL, FILE_BEGIN);
    CHECK(69, ReadFile(b, back, 5000, &got, NULL) && got == 5000 && !memcmp(back, big, got), "the bytes before it", got);

    HANDLE m = CreateFileMappingA(b, NULL, PAGE_READONLY, 0, 0, NULL);
    const char *v = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : NULL;
    CHECK(70, v != NULL, "a view of a file with locked bytes", GetLastError());
    CHECK(71, !IsBadReadPtr(v, 4096) && !memcmp(v, big, 4096), "the page without them", 0);
    CHECK(72, IsBadReadPtr(v + 4096, 1), "the page with them", 0);
    CHECK(73, UnlockFile(a, 5000, 0, 100, 0), "UnlockFile", GetLastError());
    CHECK(74, !IsBadReadPtr(v + 4096, sizeof big - 4096) && !memcmp(v, big, sizeof big), "the page after UnlockFile", 0);
    UnmapViewOfFile(v);
    CloseHandle(m);
    CHECK(75, LockFile(a, 0, 0, 10, 0) && CloseHandle(a) && LockFile(b, 0, 0, 10, 0), "a close gives the range back", GetLastError());
    CloseHandle(b);
}

/* writes, errors and release (G02) */
static void writes(void)
{
    static char big[8192 + 512], back[4096];
    for (unsigned i = 0; i < sizeof big; i++)
        big[i] = (char)(i * 11 + 5);
    const char *lng = on("New Long Name.txt");
    HANDLE h = CreateFileA(lng, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(30, h != INVALID_HANDLE_VALUE, "CreateFile CREATE_NEW", 0);
    DWORD put = 0, got = 0;
    CHECK(31, WriteFile(h, big, 3000, &put, NULL) && put == 3000, "WriteFile 3000", put);
    CHECK(32, SetFilePointer(h, 0, NULL, FILE_BEGIN) == 0 && ReadFile(h, back, sizeof back, &got, NULL) &&
          got == 3000 && !memcmp(back, big, 3000), "read back", got);
    CHECK(33, SetFilePointer(h, 1000, NULL, FILE_BEGIN) == 1000 && SetEndOfFile(h), "SetEndOfFile", 0);
    CHECK(34, GetFileSize(h, NULL) == 1000, "the size after SetEndOfFile", GetFileSize(h, NULL));
    CHECK(35, !DeleteFileA(lng) && GetLastError() == ERROR_SHARING_VIOLATION, "DeleteFile while open", GetLastError());
    CloseHandle(h);
    WIN32_FIND_DATAA fd;
    HANDLE f = FindFirstFileA(on("New*"), &fd);
    CHECK(36, f != INVALID_HANDLE_VALUE && !strcmp(fd.cFileName, "New Long Name.txt") &&
          !strcmp(fd.cAlternateFileName, "NEWLON~1.TXT") && fd.nFileSizeLow == 1000, "the new long name", fd.nFileSizeLow);
    FindClose(f);
    h = CreateFileA(on("NEWLON~1.TXT"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(37, h != INVALID_HANDLE_VALUE && ReadFile(h, back, sizeof back, &got, NULL) && got == 1000 &&
          !memcmp(back, big, 1000), "read through the alias", got);
    CloseHandle(h);
    h = CreateFileA(lng, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(38, h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS, "CREATE_NEW over it", GetLastError());
    CHECK(39, MoveFileA(lng, on("Moved.txt")), "MoveFile", 0);
    CHECK(40, GetFileAttributesA(lng) == INVALID_FILE_ATTRIBUTES && GetFileAttributesA(on("Moved.txt")) != INVALID_FILE_ATTRIBUTES,
          "the moved file", 0);
    CHECK(41, DeleteFileA(on("Moved.txt")), "DeleteFile", 0);
    CHECK(42, !DeleteFileA(on("Moved.txt")) && GetLastError() == ERROR_FILE_NOT_FOUND, "DeleteFile again", GetLastError());

    CHECK(43, CreateDirectoryA(on("W32 Dir"), NULL), "CreateDirectory", 0);
    h = CreateFileA(on("W32 Dir\\In.txt"), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(44, h != INVALID_HANDLE_VALUE, "a file in the directory", 0);
    CloseHandle(h);
    CHECK(45, !RemoveDirectoryA(on("W32 Dir")), "RemoveDirectory, not empty", 0);
    CHECK(46, DeleteFileA(on("W32 Dir\\In.txt")) && RemoveDirectoryA(on("W32 Dir")), "RemoveDirectory", GetLastError());

    h = CreateFileA(on("Full.txt"), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(47, h != INVALID_HANDLE_VALUE, "Full.txt", 0);
    /* what fits is written, and the call fails, as on the kernel's own drives */
    CHECK(48, !WriteFile(h, big, sizeof big, &put, NULL) && put == 8192 && GetLastError() == ERROR_DISK_FULL,
          "the short write", put);
    CHECK(49, !WriteFile(h, big, 10, &put, NULL) && GetLastError() == ERROR_DISK_FULL, "a write past the room", GetLastError());
    CloseHandle(h);
    CHECK(50, DeleteFileA(on("Full.txt")), "delete Full.txt", 0);

    CHECK(51, SetFileAttributesA(on("README.TXT"), FILE_ATTRIBUTE_READONLY), "SetFileAttributes", 0);
    h = CreateFileA(on("README.TXT"), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(52, h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED, "a read-only file for writing", GetLastError());
    CHECK(53, !DeleteFileA(on("README.TXT")) && GetLastError() == ERROR_ACCESS_DENIED, "delete a read-only file", GetLastError());
    CHECK(54, SetFileAttributesA(on("README.TXT"), FILE_ATTRIBUTE_ARCHIVE), "SetFileAttributes back", 0);
    locks();
    stat_zero(55);

    /* a child process that ends with a file and a search open */
    char self[MAX_PATH], cmd[MAX_PATH + 8];
    GetModuleFileNameA(NULL, self, sizeof self);
    snprintf(cmd, sizeof cmd, "%s /C %c", self, drv);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    CHECK(56, CreateProcessA(self, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "CreateProcess /C", 0);
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CHECK(57, code == 0, "the child", code);
    stat_zero(58);
    HANDLE l = CreateFileA(on("Locks.dat"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    char c;
    CHECK(76, l != INVALID_HANDLE_VALUE && ReadFile(l, &c, 1, &got, NULL) && got == 1, "after the child's end", GetLastError());
    CloseHandle(l);
    CHECK(77, DeleteFileA(on("Locks.dat")), "delete Locks.dat", GetLastError());
}

/* /C: open README.TXT and search, lock bytes of Locks.dat, then end
 * without closing anything */
static int child(void)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = CreateFileA(on("Locks.dat"), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !LockFile(h, 0, 0, 100, 0))
        return 4;
    if (CreateFileA(on("README.TXT"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE)
        return 2;
    if (FindFirstFileA(on("*"), &fd) == INVALID_HANDLE_VALUE)
        return 3;
    ExitProcess(0);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
        if ((!strcmp(argv[i], "/C") || !strcmp(argv[i], "/c")) && i + 1 < argc) {
            drv = argv[i + 1][0];
            return child();
        }
    }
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
    drv = d;
    stat_zero(27);
    {
        /* DOS.TXT from IFSDOS: 500 bytes, byte i being i * 5 + 1 */
        char b[600];
        DWORD got = 0;
        HANDLE h = open_r(on("DOS.TXT"), GENERIC_READ);
        CHECK(28, h != INVALID_HANDLE_VALUE && ReadFile(h, b, sizeof b, &got, NULL) && got == 500, "DOS.TXT", got);
        CloseHandle(h);
        for (int i = 0; i < 500; i++)
            CHECK(28, (unsigned char)b[i] == (unsigned char)(i * 5 + 1), "DOS.TXT contents", i);
        CHECK(29, DeleteFileA(on("DOS.TXT")), "delete DOS.TXT", 0);
    }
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

    writes();

    /* ends with a file and a search open: KERNEL32's end closes them */
    open_r(on("README.TXT"), GENERIC_READ);
    FindFirstFileA(on("*"), &fd);

    const char *ok = "IFSW32: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
