/* AUTOTEST.EXE - what the desktop starts (docs/AUTOSTART.md): copies of it
 * and batch files that start it stand in WIN.INI, the registry and the
 * StartUp folder of a copy of the system disk (scripts/runs/system.sh). Each
 * says on the debug console who it is, its folder and how to show its window:
 *
 *   AUTOTEST: NAME [arguments] in FOLDER show N
 *
 * /L (the registry's RunOnce, before the desktop) makes the shortcuts, and
 * checks that CreateProcess refuses what is no program.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <shlobj.h>
#include "../lib/guest.h"

static void say(const char *f, ...)
{
    char line[1100];
    va_list a;
    va_start(a, f);
    wvsprintfA(line, f, a);
    va_end(a);
    /* The desktop starts several copies at once. Keep their byte-wise
     * writes to the debug port together, even across a timer tick. */
    HANDLE lock = CreateMutexA(NULL, FALSE, "AUTOTEST.Output");
    DWORD wait = lock ? WaitForSingleObject(lock, 5000) : WAIT_FAILED;
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        debug_out("AUTOTEST: FAIL output mutex\r\n");
        ExitProcess(1);
    }
    debug_out(line);
    ReleaseMutex(lock);
    CloseHandle(lock);
}

static void link_to(const char *file, const char *args, int show)
{
    IShellLinkA *l;
    IPersistFile *p;
    WCHAR w[MAX_PATH];
    HRESULT r = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&l);
    if (!r) {
        IShellLinkA_SetPath(l, "C:\\AUTO\\AUTOTEST.EXE");
        IShellLinkA_SetArguments(l, args);
        IShellLinkA_SetShowCmd(l, show);
        r = IShellLinkA_QueryInterface(l, &IID_IPersistFile, (void **)&p);
        if (!r) {
            MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH);
            r = IPersistFile_Save(p, w, TRUE);
            IPersistFile_Release(p);
        }
        IShellLinkA_Release(l);
    }
    if (r)
        say("AUTOTEST: FAIL shortcut %s: %lX\r\n", file, r);
}

static void refused(const char *file)
{
    PROCESS_INFORMATION pi;
    char line[MAX_PATH];
    lstrcpyA(line, file);
    if (spawn(NULL, line, NULL, &pi))
        say("AUTOTEST: FAIL %s started\r\n", file);
    else if (GetLastError() != ERROR_BAD_EXE_FORMAT)
        say("AUTOTEST: FAIL %s: error %lu\r\n", file, GetLastError());
    else
        say("AUTOTEST: refused %s\r\n", file);
}

void __stdcall start(void)
{
    char dir[MAX_PATH], path[MAX_PATH];
    STARTUPINFOA si;
    const char *args = GetCommandLineA();
    char end = ' ';
    int n = 0;
    if (*args == '"')
        end = *args++;
    while (*args && *args != end)
        path[n++] = *args++;            /* the long name, as the shell gave it */
    path[n] = 0;
    if (*args)
        args++;
    while (*args == ' ')
        args++;
    if (args[0] == '/' && args[1] == 'L') {
        CoInitialize(NULL);
        link_to("C:\\AUTO\\RUN.LNK", "run-link", SW_SHOWNORMAL);
        link_to("C:\\WINDOWS\\Start Menu\\Programs\\StartUp\\a link.lnk", "startup-link", SW_SHOWMINNOACTIVE);
        CoUninitialize();
        refused("C:\\AUTO\\RUN.LNK");
        refused("C:\\WINDOWS\\WIN.INI");
    }
    si.cb = sizeof si;
    GetStartupInfoA(&si);
    GetCurrentDirectoryA(sizeof dir, dir);
    say("AUTOTEST: %s%s%s in %s show %d\r\n", base_name(path), *args ? " " : "", args, dir,
        si.dwFlags & STARTF_USESHOWWINDOW ? si.wShowWindow : -1);
    ExitProcess(0);
}
