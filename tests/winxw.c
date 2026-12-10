/* WINXW.EXE - the Win32 program WINXTEST.COM starts from a DOS window
 * (kernel/winexec.c). "exit N": ends with exit code N; otherwise writes
 * its arguments, "|" and its current folder to C:\WINXW.TXT.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void __stdcall _start(void)
{
    const char *c = GetCommandLineA();
    if (*c == '"') {
        for (c++; *c && *c != '"'; c++)
            ;
        if (*c)
            c++;
    } else {
        while (*c && *c != ' ')
            c++;
    }
    while (*c == ' ')
        c++;
    if (c[0] == 'e' && c[1] == 'x' && c[2] == 'i' && c[3] == 't' && c[4] == ' ') {
        UINT n = 0;
        for (c += 5; *c >= '0' && *c <= '9'; c++)
            n = n * 10 + (UINT)(*c - '0');
        ExitProcess(n);
    }
    char out[400];
    int n = lstrlenA(c);
    if (n > 200)
        n = 200;
    for (int i = 0; i < n; i++)
        out[i] = c[i];
    while (n && out[n - 1] == ' ')
        n--;
    out[n++] = '|';
    n += (int)GetCurrentDirectoryA(sizeof out - n, out + n);
    HANDLE f = CreateFileA("C:\\WINXW.TMP", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(f, out, (DWORD)n, &w, NULL);
        CloseHandle(f);
        MoveFileA("C:\\WINXW.TMP", "C:\\WINXW.TXT");   /* whole, or not there */
    }
    ExitProcess(0);
}
