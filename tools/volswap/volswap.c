/* VOLSWAP.EXE [/T] [/W] [/N] [D:] - what Win32 programs see, and what reaches the
 * disks, when the medium of a drive for removable disks is changed or taken
 * out, on Windows 98 and win98rw (docs/cleanroom/fatfsd.md, "Removable
 * disks").
 *
 * The probe asks for a disk with a line "@DISK load A", "@DISK load B" or
 * "@DISK eject" on the emulator's debug console (port E9h); the host
 * (scripts/volswap.py) changes the
 * file behind the drive and compares both disks afterwards: nothing meant
 * for A may be on B. Both hold WHO.TXT and DATA.BIN, with other contents
 * and at other places. Without D: the first removable drive from D: on.
 * /N takes A out with two handles open and never puts it back.
 * /W waits 5 s before each change: Windows 98 writes a diskette late, and
 * asks for the first disk again when it is gone before that.
 * No CRT. SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../tests/lib/guest.h"

static char drv = 'D';
static BOOL slow, absent;
static char buf[65536];

static void __cdecl note(const char *f, ...)
{
    char b[600];
    va_list a;
    va_start(a, f);
    int n = wvsprintfA(b, f, a);
    va_end(a);
    lstrcpyA(b + n, "\r\n");
    debug_out("VOLSWAP: ");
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

static void disk(const char *what)
{
    if (slow)
        Sleep(5000);
    note("@DISK %s", what);
    Sleep(1500);                    /* the host does it */
}

static HANDLE op(const char *name, DWORD access, DWORD disp)
{
    SetLastError(0);
    HANDLE h = CreateFileA(P(name), access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, disp, 0, NULL);
    note("  open %s: %s, error %lu", name, h == INVALID_HANDLE_VALUE ? "fails" : "ok", h == INVALID_HANDLE_VALUE ? GetLastError() : 0);
    return h;
}

static void wr(const char *what, HANDLE h, char c, DWORD n)
{
    DWORD w = 0;
    if (h == INVALID_HANDLE_VALUE)
        return;
    for (DWORD i = 0; i < n; i++)
        buf[i] = c;
    SetLastError(0);
    BOOL k = WriteFile(h, buf, n, &w, NULL);
    note("  write %s: %d count %lu error %lu", what, k, w, k ? 0 : GetLastError());
}

static void rd(const char *what, HANDLE h, DWORD pos)
{
    DWORD r = 0;
    if (h == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(h, (LONG)pos, NULL, FILE_BEGIN);
    SetLastError(0);
    buf[0] = 0;
    BOOL k = ReadFile(h, buf, 16, &r, NULL);
    buf[r < 16 ? r : 16] = 0;
    note("  read %s at %lu: %d count %lu [%s] error %lu", what, pos, k, r, buf, k ? 0 : GetLastError());
}

static void shut(const char *what, HANDLE h)
{
    if (h == INVALID_HANDLE_VALUE)
        return;
    SetLastError(0);
    BOOL k = CloseHandle(h);
    note("  close %s: %d error %lu", what, k, k ? 0 : GetLastError());
}

static void look(const char *title)
{
    WIN32_FIND_DATAA fd;
    char lab[40] = "", fs[20] = "";
    DWORD ser = 0, s, b, f, t;
    note("%s", title);
    SetLastError(0);
    BOOL k = GetVolumeInformationA(P(""), lab, sizeof lab, &ser, NULL, NULL, fs, sizeof fs);
    note("  type %u volume %d [%s] %08lx [%s] error %lu", GetDriveTypeA(P("")), k, lab, ser, fs, k ? 0 : GetLastError());
    SetLastError(0);
    k = GetDiskFreeSpaceA(P(""), &s, &b, &f, &t);
    note("  space %d, %lu clusters of %lu, error %lu", k, k ? t : 0, k ? s : 0, k ? 0 : GetLastError());
    SetLastError(0);
    HANDLE h = FindFirstFileA(P("*.*"), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        note("  search fails, error %lu", GetLastError());
        return;
    }
    do
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN))
            note("  %s %lu", fd.cFileName, fd.nFileSizeLow);
    while (FindNextFileA(h, &fd));
    FindClose(h);
    h = op("WHO.TXT", GENERIC_READ, OPEN_EXISTING);
    rd("WHO.TXT", h, 0);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
}

static void put(const char *name, char c, DWORD n)
{
    HANDLE h = op(name, GENERIC_WRITE, CREATE_ALWAYS);
    wr(name, h, c, n);
    shut(name, h);
}

void __stdcall start(void)
{
    const char *c = GetCommandLineA();
    char d = 0;
    for (; *c && *c != ' '; c++)
        ;
    for (; *c; c++)
        if (*c == ':')
            d = (char)(c[-1] & 0xDF);
        else if (*c == '/' && (c[1] & 0xDF) == 'W')
            slow = TRUE;
        else if (*c == '/' && (c[1] & 0xDF) == 'N')
            absent = TRUE;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    if (d)
        drv = d;
    else
        while (drv < 'Z' && GetDriveTypeA(P("")) != DRIVE_REMOVABLE)
            drv++;
    note("drive %c:", drv);
    look("1 disk A");

    note("2 closed files, the disk changed at once");
    put("A-CLOSED.TXT", 'c', 3000);
    SetLastError(0);
    BOOL k = CreateDirectoryA(P("A-DIR"), NULL);
    note("  mkdir: %d error %lu", k, k ? 0 : GetLastError());
    k = DeleteFileA(P("OLD.TXT"));
    note("  delete: %d error %lu", k, k ? 0 : GetLastError());
    disk("load B");
    look("2 disk B");
    put("B-NEW.TXT", 'b', 5000);
    disk("load A");
    look("2 disk A again");

    note("3 a file left open, written to, disk B put in");
    HANDLE a = op("A-OPEN.TXT", GENERIC_READ | GENERIC_WRITE, CREATE_ALWAYS);
    wr("20000 to A's", a, 'o', 20000);
    HANDLE ar = op("DATA.BIN", GENERIC_READ, OPEN_EXISTING);
    rd("A's DATA.BIN", ar, 0);
    if (absent) {
        disk("eject");
        wr("after eject", a, 'x', 100);
        rd("after eject", ar, 100000);
        shut("A's DATA.BIN", ar);
        shut("A's", a);
        look("5 no disk");
        note("@DISK end");
        note("done");
        ExitProcess(0);
    }
    disk("load B");
    wr("20000 more to A's", a, 'p', 20000);
    rd("A's DATA.BIN", ar, 100000);
    look("3 disk B, A's files open");
    put("B-TWO.TXT", 'B', 40000);
    wr("100 more to A's", a, 'q', 100);
    Sleep(3000);
    disk("load A");
    look("3 disk A again");
    rd("A's DATA.BIN", ar, 200000);
    wr("100 to A's", a, 'r', 100);
    shut("A's DATA.BIN", ar);
    shut("A's", a);
    look("3 closed");

    note("4 a file closed while disk B is in");
    a = op("A-LATE.TXT", GENERIC_WRITE, CREATE_ALWAYS);
    wr("20000 to A's", a, 'l', 20000);
    disk("load B");
    shut("A's", a);
    look("4 disk B");
    disk("eject");
    look("5 no disk");
    put("NOWHERE.TXT", 'n', 100);
    disk("load A");
    look("6 disk A");
    note("@DISK end");
    note("done");
    ExitProcess(0);
}
