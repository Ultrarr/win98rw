/* W16RUN.EXE: the process of a 16-bit Windows program. KERNEL32's
 * CreateProcess starts it for an NE .EXE as W16RUN "path" tail; it hands
 * the program to W16HOST.DLL (W16_RunTask, w16/task16.c), which runs it
 * as a Win16 task until it ends the process. W16RUN /MSGSRV is the
 * message server instead (w16/msgsrv16.c), one for the whole desktop.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef int (WINAPI *run_fn)(const char *, const char *, int);
typedef int (WINAPI *init_fn)(int);
typedef int (WINAPI *serve_fn)(void);

/* the next word of the command line (quotes taken off) into w */
static const char *word(const char *p, char *w, int max)
{
    int n = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            if (n < max - 1)
                w[n++] = *p;
        if (*p)
            p++;
    } else {
        for (; *p && *p != ' ' && *p != '\t'; p++)
            if (n < max - 1)
                w[n++] = *p;
    }
    w[n] = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

void __stdcall start(void)
{
    static char self[MAX_PATH], path[MAX_PATH], tr[4];
    const char *tail = word(word(GetCommandLineA(), self, sizeof self), path, sizeof path);
    HMODULE h = path[0] ? LoadLibraryA("W16HOST.DLL") : NULL;
    init_fn init = h ? (init_fn)(void *)GetProcAddress(h, "W16_Init") : NULL;
    run_fn run = h ? (run_fn)(void *)GetProcAddress(h, "W16_RunTask") : NULL;
    if (!init || !run) {
        MessageBoxA(NULL, path[0] ? "W16HOST.DLL is missing." : "Usage: W16RUN program.exe [arguments]",
                    "W16RUN", MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }
    init(GetEnvironmentVariableA("W98RW_W16TRACE", tr, sizeof tr) == 1 && tr[0] == '1');
    if (!lstrcmpiA(path, "/MSGSRV")) {
        serve_fn serve = (serve_fn)(void *)GetProcAddress(h, "W16_MessageServer");
        ExitProcess(serve ? (UINT)serve() : 1);
    }
    STARTUPINFOA si;
    si.cb = sizeof si;
    GetStartupInfoA(&si);
    int code = run(path, tail, si.dwFlags & STARTF_USESHOWWINDOW ? si.wShowWindow : SW_SHOWNORMAL);
    if (code < 0) {
        char msg[MAX_PATH + 64];
        wsprintfA(msg, "%s could not be started as a 16-bit Windows program.", path);
        MessageBoxA(NULL, msg, "W16RUN", MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }
    ExitProcess((UINT)code);
}
