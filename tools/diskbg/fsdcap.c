/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b. Disposable FAT volumes, C: on KFS and D: through FATFSD. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE files[256];

static void emit(const char *s)
{
    while (*s)
        __asm__ volatile ("outb %0,$0xe9" :: "a"(*s++));
}

static void check(BOOL ok, const char *where)
{
    if (!ok) {
        char line[96];
        wsprintfA(line, "FSDCAP FAIL %s err=%lu\r\n", where, GetLastError());
        emit(line);
        ExitProcess(2);
    }
}

static HANDLE open_file(const char *path, DWORD action)
{
    return CreateFileA(path, GENERIC_WRITE, 0, NULL, action, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* Release one C: node only after the D: create. Test the name even
 * when the first call failed. A stray entry makes the retry fail too. */
static BOOL attempt(const char *path, DWORD count)
{
    char line[160];
    HANDLE h = open_file(path, CREATE_NEW);
    DWORD first = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (h != INVALID_HANDLE_VALUE)
        check(CloseHandle(h), "unexpected create");
    check(CloseHandle(files[count - 1]), "release");
    DWORD present = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
    h = open_file(path, CREATE_NEW);
    DWORD retry = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD n;
        check(WriteFile(h, "test", 4, &n, NULL) && n == 4, "write");
        check(FlushFileBuffers(h), "flush");
        check(CloseHandle(h), "retry");
    }
    wsprintfA(line, "FSDCAP %s count=%lu error=%lu present=%lu retry=%lu\r\n",
              path, count, first, present, retry);
    emit(line);
    return first == ERROR_TOO_MANY_OPEN_FILES && !present && h != INVALID_HANDLE_VALUE;
}

void WINAPI start(void)
{
    char path[48];
    DWORD count = 0;
    check(CreateDirectoryA("C:\\FILLS", NULL), "directory");
    while (count < sizeof files / sizeof files[0]) {
        wsprintfA(path, "C:\\FILLS\\T%lu.DAT", count);
        HANDLE h = open_file(path, CREATE_NEW);
        if (h == INVALID_HANDLE_VALUE) {
            check(GetLastError() == ERROR_TOO_MANY_OPEN_FILES, "fill");
            break;
        }
        files[count++] = h;
    }
    check(count && count < sizeof files / sizeof files[0], "node limit");
    BOOL short_ok = attempt("D:\\FSDA.DAT", count);
    wsprintfA(path, "C:\\FILLS\\T%lu.DAT", count - 1);
    files[count - 1] = open_file(path, OPEN_EXISTING);
    check(files[count - 1] != INVALID_HANDLE_VALUE, "refill");
    BOOL long_ok = attempt("D:\\Second file through IOS.dat", count);
    while (--count)
        check(CloseHandle(files[count - 1]), "close");
    if (!short_ok || !long_ok) {
        emit("FSDCAP FAIL create or retry\r\n");
        ExitProcess(1);
    }
    emit("FSDCAP done\r\n");
    ExitProcess(0);
}
