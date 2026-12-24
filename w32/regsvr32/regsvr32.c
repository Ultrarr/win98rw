/* REGSVR32.EXE for win98rw: registers and unregisters self-registering
 * DLLs (and OCXs) by calling their DllRegisterServer, DllUnregisterServer
 * and DllInstall exports, as installers run it, often from RunOnce
 * (docs/REGSVR32.md):
 *
 *   regsvr32 [/u] [/s] [/n] [/i[:cmdline]] [/c] dllname...
 *
 * /u unregisters, /s shows no message boxes, /i calls DllInstall (with
 * /u: uninstall) and /n leaves DllRegisterServer out, /c is accepted and
 * ignored (console output). The exit code is 0 when every DLL succeeded,
 * else that of the last failure: 3 the DLL did not load, 4 it lacks the
 * entry point, 5 the entry point failed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int silent;

/* to the debugger and (without /s) in a message box */
static void say(UINT icon, const char *fmt, ...)
{
    static char msg[MAX_PATH * 2 + 400];
    va_list a;
    va_start(a, fmt);
    vsnprintf(msg, sizeof msg, fmt, a);
    va_end(a);
    OutputDebugStringA(msg);
    OutputDebugStringA("\n");
    if (!silent)
        MessageBoxA(NULL, msg, "RegSvr32", MB_OK | icon);
}

/* calls the entry point fn, with (on, cmd) for DllInstall: 0 or the exit
 * code of its failure */
static int call(HMODULE h, const char *dll, const char *fn, BOOL on, const WCHAR *cmd, int quiet)
{
    FARPROC f = GetProcAddress(h, fn);
    if (!f) {
        say(MB_ICONSTOP, "%s was loaded, but the %s entry point was not found.", dll, fn);
        return 4;
    }
    HRESULT hr = cmd ? ((HRESULT(WINAPI *)(BOOL, LPCWSTR))(void *)f)(on, cmd) : ((HRESULT(WINAPI *)(void))(void *)f)();
    if (FAILED(hr)) {
        say(MB_ICONSTOP, "%s in %s failed (return code 0x%08lx).", fn, dll, (unsigned long)hr);
        return 5;
    }
    if (!quiet)
        say(MB_ICONINFORMATION, "%s in %s succeeded.", fn, dll);
    return 0;
}

/* one DLL: 0 or the exit code of its failure */
static int one(const char *dll, int unreg, int install, int noreg, const WCHAR *cmd)
{
    HMODULE h = LoadLibraryExA(dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        say(MB_ICONSTOP, "LoadLibrary(\"%s\") failed (error %ld).", dll, (long)GetLastError());
        return 3;
    }
    int rc = noreg ? 0 : call(h, dll, unreg ? "DllUnregisterServer" : "DllRegisterServer", 0, NULL, install);
    if (!rc && install)
        rc = call(h, dll, "DllInstall", !unreg, cmd, 0);
    FreeLibrary(h);
    return rc;
}

/* the next argument of a command line, quotes removed */
static const char *next_arg(const char *p, char *out, int cap)
{
    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p)
        return NULL;
    int n = 0, q = 0;
    for (; *p && (q || (*p != ' ' && *p != '\t')); p++) {
        if (*p == '"')
            q = !q;
        else if (n < cap - 1)
            out[n++] = *p;
    }
    out[n] = 0;
    return p;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    int unreg = 0, install = 0, noreg = 0, ndll = 0, rc = 0;
    static WCHAR cmd[MAX_PATH];
    char a[MAX_PATH * 2];
    const char *p = cmdline;
    /* the switches first, wherever they are */
    while ((p = next_arg(p, a, sizeof a))) {
        if (a[0] != '/' && a[0] != '-')
            continue;
        switch (a[1] | 0x20) {
        case 'u': unreg = 1; break;
        case 's': silent = 1; break;
        case 'n': noreg = 1; break;
        case 'c': break;
        case 'i':
            install = 1;
            if (a[2] == ':')
                MultiByteToWideChar(CP_ACP, 0, a + 3, -1, cmd, MAX_PATH);
            break;
        }
    }
    if (noreg && !install) {
        say(MB_ICONSTOP, "/n needs /i.");
        return 1;
    }
    HRESULT ole = OleInitialize(NULL);
    for (p = cmdline; (p = next_arg(p, a, sizeof a));) {
        if (a[0] == '/' || a[0] == '-')
            continue;
        ndll++;
        int r = one(a, unreg, install, noreg, cmd);
        if (r)
            rc = r;
    }
    if (SUCCEEDED(ole))
        OleUninitialize();
    if (!ndll) {
        say(MB_ICONINFORMATION, "Usage: regsvr32 [/u] [/s] [/n] [/i[:cmdline]] dllname\n"
                 "/u - unregister\n/s - silent, no message boxes\n/i - call DllInstall, with the command line\n"
                 "/n - do not call DllRegisterServer (with /i)");
        return 1;
    }
    return rc;
}
