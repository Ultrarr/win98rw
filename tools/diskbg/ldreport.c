/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Run the same pair on SE and win98rw. No test DLL in this process. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void emit(const char *s)
{
    while (*s) __asm__ volatile ("outb %0,$0xe9"::"a"(*s++));
}

static DWORD child(char *cmd, const char *path)
{
    STARTUPINFOA si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    DWORD rc = 999, n;
    char buf[160];
    if (CreateProcessA("C:\\LDOWNER.EXE", cmd, NULL, NULL, FALSE, 0, NULL, "C:\\", &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, 50000) == WAIT_OBJECT_0)
            GetExitCodeProcess(pi.hProcess, &rc);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        while (ReadFile(h, buf, sizeof buf - 1, &n, NULL) && n) {
            buf[n] = 0;
            emit(buf);
        }
        CloseHandle(h);
    }
    wsprintfA(buf, "O9REPORT child=%lu\r\n", rc);
    emit(buf);
    return rc;
}

void WINAPI start(void)
{
    char f[] = "C:\\LDOWNER.EXE /F", c[] = "C:\\LDOWNER.EXE /C";
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    emit("O9REPORT forced\r\n");
    DWORD code = child(f, "C:\\O9STOP.LOG");
    if (!code) {
        emit("O9REPORT fresh\r\n");
        code = child(c, "C:\\O9CLEAN.LOG");
    }
    emit("O9REPORT done\r\n");
    ExitProcess(code);
}
