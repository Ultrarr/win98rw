/* FLOPPRB.EXE [/B] [D:] - long names, a full disk and a write-protected one on a
 * diskette, as Win32 programs see them, on Windows 98 and win98rw
 * (docs/cleanroom/disk.md, "Diskettes").
 *
 * scripts/volswap.py makes the disk (with files that Linux wrote with long
 * names), changes it when the probe asks (volswap.c), and checks it
 * afterwards. /B: only a damaged disk, with BAD.BIN, which has sectors that
 * cannot be read (86Box, an ImageDisk file). No CRT. SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../tests/lib/guest.h"

static char drv = 'A';
static char buf[32768];

static void __cdecl note(const char *f, ...)
{
    char b[900];
    va_list a;
    va_start(a, f);
    int n = wvsprintfA(b, f, a);
    va_end(a);
    lstrcpyA(b + n, "\r\n");
    debug_out("FLOPPRB: ");
    debug_out(b);
}

static char *P(const char *rest)
{
    static char p[4][300];
    static int k;
    char *q = p[k++ & 3];
    wsprintfA(q, "%c:\\%s", drv, rest);
    return q;
}

/* a call that returns a BOOL, with its error */
#define TRY(what, call) do { SetLastError(0); BOOL k_ = (call); \
    note("  %s: %d error %lu", what, k_ != 0, k_ ? 0 : GetLastError()); } while (0)

static HANDLE op(const char *name, DWORD access, DWORD disp)
{
    SetLastError(0);
    HANDLE h = CreateFileA(P(name), access, FILE_SHARE_READ, NULL, disp, 0, NULL);
    DWORD e = GetLastError();
    note("  open %s, %lu: %s, error %lu", name, disp, h == INVALID_HANDLE_VALUE ? "fails" : "ok", e);
    return h;
}

static void put(const char *name, char c, DWORD n)
{
    DWORD w = 0;
    HANDLE h = op(name, GENERIC_WRITE, CREATE_ALWAYS);
    if (h == INVALID_HANDLE_VALUE)
        return;
    for (DWORD i = 0; i < n; i++)
        buf[i] = c;
    TRY("write", WriteFile(h, buf, n, &w, NULL) && w == n);
    TRY("close", CloseHandle(h));
}

static void get(const char *name)
{
    DWORD r = 0;
    HANDLE h = op(name, GENERIC_READ, OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE)
        return;
    TRY("read", ReadFile(h, buf, 16, &r, NULL));
    buf[r] = 0;
    note("  [%s] of %lu", buf, GetFileSize(h, NULL));
    CloseHandle(h);
}

static void list(const char *mask)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(P(mask), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        note("  search %s fails, error %lu", mask, GetLastError());
        return;
    }
    do
        note("  %s [%s] %lu %02lx", fd.cFileName, fd.cAlternateFileName, fd.nFileSizeLow, fd.dwFileAttributes);
    while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void space(void)
{
    DWORD s, b, f, t;
    if (GetDiskFreeSpaceA(P(""), &s, &b, &f, &t))
        note("  free %lu of %lu", f, t);
}

static void disk(const char *what)
{
    Sleep(5000);                    /* Windows 98 writes a diskette late */
    note("@DISK %s", what);
    Sleep(1500);                    /* the host does it */
}

/* All that changes the disk, on a disk that cannot be */
static void changes(void)
{
    SYSTEMTIME st = { 1998, 6, 0, 25, 12, 0, 0, 0 };
    FILETIME ft;
    DWORD w = 0;
    HANDLE h;
    get("Written by another system.txt");
    list("*.*");
    put("New file on it.txt", 'n', 100);
    h = op("Written by another system.txt", GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING);
    if (h != INVALID_HANDLE_VALUE) {
        TRY("write", WriteFile(h, "over", 4, &w, NULL));
        TRY("flush", FlushFileBuffers(h));
        SystemTimeToFileTime(&st, &ft);
        TRY("time", SetFileTime(h, NULL, NULL, &ft));
        TRY("close", CloseHandle(h));
    }
    h = op("Written by another system.txt", GENERIC_WRITE, TRUNCATE_EXISTING);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    TRY("delete", DeleteFileA(P("Written by another system.txt")));
    TRY("rename", MoveFileA(P("Written by another system.txt"), P("Renamed.txt")));
    TRY("attributes", SetFileAttributesA(P("Written by another system.txt"), FILE_ATTRIBUTE_HIDDEN));
    TRY("mkdir", CreateDirectoryA(P("New directory"), NULL));
    TRY("rmdir", RemoveDirectoryA(P("Empty directory")));
    TRY("copy", CopyFileA(P("Written by another system.txt"), P("Copy of it.txt"), FALSE));
    get("Written by another system.txt");
    get("WHO.TXT");
}

static void damaged(void)
{
    DWORD r, e, t = GetTickCount(), from = 0, was = 0, n = 0;
    HANDLE h = op("BAD.BIN", GENERIC_READ, OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE)
        return;
    SetLastError(0);
    BOOL k = ReadFile(h, buf, sizeof buf, &r, NULL);
    note("  read 32 KB: %d count %lu error %lu", k, r, k ? 0 : GetLastError());
    note("  position %lu", SetFilePointer(h, 0, NULL, FILE_CURRENT));
    for (DWORD at = 0; ; at += 512) {   /* sector by sector */
        SetFilePointer(h, (LONG)at, NULL, FILE_BEGIN);
        SetLastError(0);
        k = ReadFile(h, buf, 512, &r, NULL);
        e = k ? 0 : GetLastError();
        if (at && (e != was || (k && !r))) {
            note("  %lu to %lu: error %lu", from, at, was);
            from = at;
        }
        was = e;
        if (k && !r)
            break;
        n += k;
    }
    note("  %lu sectors read", n);
    CloseHandle(h);
    debug_out("TICKS ");
    wsprintfA(buf, "%lu\r\n", GetTickCount() - t);
    debug_out(buf);
    TRY("copy", CopyFileA(P("BAD.BIN"), P("Copy of the bad one.bin"), FALSE));
    get("Copy of the bad one.bin");
    h = op("BAD.BIN", GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING);
    if (h != INVALID_HANDLE_VALUE) {
        memset(buf, 'w', sizeof buf);
        TRY("write over it", WriteFile(h, buf, sizeof buf, &r, NULL));
        TRY("flush", FlushFileBuffers(h));
        TRY("close", CloseHandle(h));
        get("BAD.BIN");
    }
    list("*.*");
}

void __stdcall start(void)
{
    char s[300];
    BOOL bad = FALSE;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (*c == ':' && c[1] != '\\')
            drv = (char)(c[-1] & 0xDF);
        else if (*c == '/' && (c[1] & 0xDF) == 'B')
            bad = TRUE;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    note("drive %c:", drv);

    if (bad) {
        damaged();
        note("@DISK end");
        note("done");
        ExitProcess(0);
    }
    note("1 names");
    space();
    list("*.*");
    get("Written by another system.txt");
    get("written BY another SYSTEM.TXT");
    list("Directory of another system\\*.*");
    put("A long name on a diskette.txt", 'a', 3000);
    put("A long name on a diskette, the second.txt", 'b', 700);
    put("MixedCase.Txt", 'm', 10);
    put("lower.txt", 'l', 10);
    put("two.dots.in it.text", 't', 10);
    put("bad*name.txt", 'x', 10);
    TRY("mkdir", CreateDirectoryA(P("Directory with a long name"), NULL));
    TRY("mkdir again", CreateDirectoryA(P("Directory with a long name"), NULL));
    put("Directory with a long name\\A file inside it.document", 'i', 5000);
    list("*.*");
    list("Directory with a long name\\*.*");
    note("  short %lu [%s]", GetShortPathNameA(P("Directory with a long name\\A file inside it.document"), s, sizeof s), s);
    TRY("rename", MoveFileA(P("A long name on a diskette.txt"), P("Renamed to another long name.txt")));
    TRY("move", MoveFileA(P("A long name on a diskette, the second.txt"), P("Directory with a long name\\Moved here.txt")));
    TRY("copy", CopyFileA(P("Renamed to another long name.txt"), P("Copied on the same diskette.txt"), TRUE));
    TRY("copy again", CopyFileA(P("Renamed to another long name.txt"), P("Copied on the same diskette.txt"), TRUE));
    TRY("delete", DeleteFileA(P("MixedCase.Txt")));
    TRY("delete by 8.3", DeleteFileA(P("TWODOT~1.TEX")));
    TRY("rmdir, not empty", RemoveDirectoryA(P("Directory with a long name")));
    TRY("attributes", SetFileAttributesA(P("lower.txt"), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ARCHIVE));
    TRY("delete it", DeleteFileA(P("lower.txt")));
    list("*.*");
    list("Directory with a long name\\*.*");
    space();

    note("2 a full disk");
    HANDLE h = op("Fills the diskette.bin", GENERIC_WRITE, CREATE_ALWAYS);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = sizeof buf, all = 0, e = 0;
        for (DWORD i = 0; i < 60 && w == sizeof buf; i++) {
            SetLastError(0);
            BOOL k = WriteFile(h, buf, sizeof buf, &w, NULL);
            e = k ? 0 : GetLastError();
            all += w;
            if (!k)
                break;
        }
        note("  wrote %lu, the last %lu, error %lu", all, w, e);
        TRY("close", CloseHandle(h));
    }
    space();
    put("No room for this one.txt", 'z', 600);
    list("*.*");
    TRY("delete", DeleteFileA(P("Fills the diskette.bin")));
    TRY("delete", DeleteFileA(P("No room for this one.txt")));
    space();

    disk("protect B");
    note("3 write protection");
    changes();
    space();
    disk("load A");
    note("4 the first disk");
    list("*.*");
    put("The last one.txt", 'e', 1234);
    disk("eject");
    note("5 no disk");
    changes();
    disk("load A");
    note("6 back");
    get("The last one.txt");
    note("@DISK end");
    note("done");
    ExitProcess(0);
}
