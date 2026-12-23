/* APIPROBE, group drives: names on a drive that is not there. B: is one of
 * its own kind: with one floppy drive DOS takes B: for the same drive and
 * asks on the screen for the other diskette, so a call that reaches DOS
 * waits for a key.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static void bare(char d)
{
    char root[4] = { d, ':', '\\', 0 }, two[3] = { d, ':', 0 }, b[MAX_PATH], *part = 0;
    const char *e;
    DWORD r, a[4] = { 0, 0, 0, 0 };

    r = GetDriveTypeA(root);
    say("API drives %c GetDriveType: %lu", d, r);
    r = GetLogicalDrives() >> (d - 'A') & 1;
    say("API drives %c GetLogicalDrives: %lu", d, r);
    CLR;
    r = GetDiskFreeSpaceA(root, &a[0], &a[1], &a[2], &a[3]);
    e = err();
    say("API drives %c GetDiskFreeSpace: %lu %s", d, r, e);
    CLR;
    r = GetVolumeInformationA(root, b, sizeof b, 0, 0, 0, 0, 0);
    e = err();
    say("API drives %c GetVolumeInformation: %lu %s", d, r, e);
    CLR;
    r = SetCurrentDirectoryA(root);
    e = err();
    say("API drives %c SetCurrentDirectory: %lu %s", d, r, e);
    CLR;
    r = SetCurrentDirectoryA(two);
    e = err();
    say("API drives %c SetCurrentDirectory of the letter: %lu %s", d, r, e);
    wsprintfA(b, "%c:X.TXT", d);
    char full[MAX_PATH] = "";
    CLR;
    r = GetFullPathNameA(b, sizeof full, full, &part);
    e = err();
    say("API drives %c GetFullPathName: %lu %s [%s]", d, r, e, full);
}

/* each call that takes a file's name */
static void names(char d, const char *kind, const char *tail)
{
    char n[MAX_PATH], b[MAX_PATH] = "";
    const char *e;
    DWORD r;
    WIN32_FIND_DATAA fd;
    OFSTRUCT of;

    wsprintfA(n, "%c:%s", d, tail);
#define CASE(what, call) \
    do { \
        CLR; \
        r = (DWORD)(call); \
        e = err(); \
        say("API drives %c %s " what ": %ld %s", d, kind, r, e); \
    } while (0)
    CASE("CreateFile", CreateFileA(n, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0));
    CASE("CreateFile no access", CreateFileA(n, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, 0));
    CASE("CreateFile new", CreateFileA(n, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0));
    CASE("GetFileAttributes", GetFileAttributesA(n));
    CASE("SetFileAttributes", SetFileAttributesA(n, FILE_ATTRIBUTE_NORMAL));
    CASE("FindFirstFile", FindFirstFileA(n, &fd));
    CASE("DeleteFile", DeleteFileA(n));
    CASE("CreateDirectory", CreateDirectoryA(n, 0));
    CASE("RemoveDirectory", RemoveDirectoryA(n));
    CASE("MoveFile from", MoveFileA(n, "C:\\APIDRV.TMP"));
    CASE("CopyFile from", CopyFileA(n, "C:\\APIDRV.TMP", FALSE));
    CASE("OpenFile", OpenFile(n, &of, OF_READ));
    CASE("GetShortPathName", GetShortPathNameA(n, b, sizeof b));
    CASE("GetTempFileName", GetTempFileNameA(n, "ap", 0, b));
    CASE("LoadLibrary", LoadLibraryA(n));
    CASE("SearchPath", SearchPathA(0, n, 0, sizeof b, b, 0));
#undef CASE
    HANDLE h = CreateFileA("C:\\APIDRV2.TMP", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    CloseHandle(h);
    CLR;
    r = MoveFileA("C:\\APIDRV2.TMP", n);
    e = err();
    say("API drives %c %s MoveFile to: %lu %s", d, kind, r, e);
    CLR;
    r = CopyFileA("C:\\APIDRV2.TMP", n, FALSE);
    e = err();
    say("API drives %c %s CopyFile to: %lu %s", d, kind, r, e);
    DeleteFileA("C:\\APIDRV2.TMP");
}

void drives(void)
{
    CLR;
    HMODULE m = LoadLibraryA("C:\\NOTTHERE.DLL");
    const char *e = err();
    say("API drives LoadLibrary, a missing file: %d %s", m != 0, e);
    CLR;
    m = LoadLibraryA("NOTTHERE.DLL");
    e = err();
    say("API drives LoadLibrary, a missing name: %d %s", m != 0, e);
    UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    for (const char *d = "BQ"; *d; d++) {
        bare(*d);
        names(*d, "file", "\\X.TXT");
        names(*d, "in a directory", "/system32/x.txt");
        names(*d, "here", "X.TXT");
    }
    SetErrorMode(mode);
}
