/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b. Run once on a disposable C: drive. Only create new files. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../tests/lib/guest.h"

static HANDLE files[300];

static void check(BOOL ok, const char *where)
{
    if (!ok) {
        char line[96];
        wsprintfA(line, "NODECAP FAIL %s err=%lu\r\n", where, GetLastError());
        debug_out(line);
        ExitProcess(1);
    }
}

static HANDLE create(const char *path)
{
    return CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
}

void WINAPI start(void)
{
    char path[48], line[128];
    check(CreateDirectoryA("C:\\NODECAP", NULL), "directory");
    DWORD count = 0, error = 0;
    while (count < sizeof files / sizeof files[0]) {
        wsprintfA(path, "C:\\NODECAP\\N%lu.DAT", count);
        HANDLE h = create(path);
        if (h == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            break;
        }
        files[count++] = h;
    }
    if (count == sizeof files / sizeof files[0]) {
        while (count)
            check(CloseHandle(files[--count]), "close");
        debug_out("NODECAP limit not reached at 300\r\n");
        ExitProcess(2);
    }
    /* Release just one file. The next create has to reuse that slot. */
    check(count && CloseHandle(files[count - 1]), "release");
    DWORD exists = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
    HANDLE retry = create(path);
    DWORD retry_error = retry == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    wsprintfA(line, "NODECAP opened=%lu error=%lu exists=%lu retry=%u retry_error=%lu\r\n",
              count, error, exists, retry != INVALID_HANDLE_VALUE, retry_error);
    debug_out(line);
    while (--count)
        check(CloseHandle(files[count - 1]), "close");
    if (retry != INVALID_HANDLE_VALUE)
        check(CloseHandle(retry), "close retry");
    if (error != ERROR_TOO_MANY_OPEN_FILES || exists || retry == INVALID_HANDLE_VALUE) {
        debug_out("NODECAP FAIL create or retry\r\n");
        ExitProcess(1);
    }
    debug_out("NODECAP done\r\n");
    ExitProcess(0);
}
