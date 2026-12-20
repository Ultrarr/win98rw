/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H03a. Same WAITDLL as WAITPROB. Build the unrelated DLL with H03_PEER. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifdef H03_PEER
static DWORD pid;
BOOL WINAPI entry(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        pid = GetCurrentProcessId();
    return TRUE;
}

__declspec(dllexport) DWORD __cdecl PeerPid(void) { return pid; }
#else
#define TARGET "C:\\WAITDLL.DLL"
#define OTHER  "C:\\LOADPEER.DLL"
#define LIMIT  12000
static HANDLE stage, busy, resume, armed;
static HMODULE first, second;
static int gate;

/* This is the known WAITDLL fixture: one KERNEL32 import descriptor and
 * five named imports. Check the actual slots, not just a non-NULL base. */
static int linked(HMODULE h)
{
    if (!h)
        return 0;
    BYTE *base = (BYTE *)h;
    IMAGE_NT_HEADERS32 *nt = (void *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *imp = (void *)(base +
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    if (!imp->OriginalFirstThunk || !imp->FirstThunk || !imp->Name || imp[1].Name ||
        lstrcmpiA((char *)base + imp->Name, "KERNEL32.DLL"))
        return 0;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    DWORD *names = (DWORD *)(base + imp->OriginalFirstThunk);
    DWORD *iat = (DWORD *)(base + imp->FirstThunk);
    for (int i = 0; i < 5; ++i) {
        if (!names[i] || (names[i] & IMAGE_ORDINAL_FLAG32) || !iat[i] ||
            iat[i] != (DWORD)(UINT_PTR)GetProcAddress(k, (char *)base + names[i] + 2))
            return 0;
    }
    return !names[5] && !iat[5];
}

static int signaled(HANDLE h) { return WaitForSingleObject(h, LIMIT) == WAIT_OBJECT_0; }

/* Do not signal resume on a failed load. The diagnostic hook must bound
 * its wait and fail the test. No loader lock is held in this process. */
static DWORD peer(void)
{
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, "H03Ready");
    HANDLE go = OpenEventA(SYNCHRONIZE, FALSE, "H03Busy");
    HANDLE done = OpenEventA(EVENT_MODIFY_STATE, FALSE, "H03Resume");
    if (!ready || !go || !done || !SetEvent(ready) || !signaled(go))
        return 21;
    if (GetModuleHandleA("LOADPEER.DLL"))
        return 22;
    HMODULE h = LoadLibraryA(OTHER);
    if (!h || GetModuleHandleA("LOADPEER.DLL") != h)
        return 23;
    DWORD (__cdecl *getpid)(void) = (void *)GetProcAddress(h, "PeerPid");
    if (!getpid || getpid() != GetCurrentProcessId())
        return 24;
    if (!FreeLibrary(h) || GetModuleHandleA("LOADPEER.DLL") || !SetEvent(done))
        return 25;
    return 0;
}

static DWORD WINAPI contender(void *unused)
{
    (void)unused;
    if (!SetEvent(armed) || !signaled(stage))
        return 31;
    /* In /G the owner has not published the module yet. In the portable
     * control it owns an ordinary, fully linked, first reference. */
    if (GetModuleHandleA("WAITDLL.DLL") != (gate ? NULL : first) ||
        WaitForSingleObject(resume, 0) != WAIT_TIMEOUT)
        return 32;
    second = LoadLibraryA(TARGET);
    if (!linked(second))
        return 33;
    if (gate ? WaitForSingleObject(resume, 0) != WAIT_OBJECT_0 : !SetEvent(busy))
        return 34;
    return 0;
}

static void finish(DWORD rc)
{
    char text[120];
    int n = wsprintfA(text, "LOADTEST %s %s code=%lu\r\n",
                      gate ? "gated" : "control", rc ? "FAIL" : "PASS", rc);
    HANDLE file = CreateFileA("C:\\LOADTEST.LOG", GENERIC_WRITE, FILE_SHARE_READ,
                              NULL, CREATE_ALWAYS, 0, NULL);
    DWORD written;
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, text, n, &written, NULL);
        CloseHandle(file);
    }
    if (gate)
        for (int i = 0; i < n; ++i)
            __asm__ volatile ("outb %0, $0xe9" :: "a"(text[i]));
    ExitProcess(rc);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd);
    while (n && (cmd[n-1] == ' ' || cmd[n-1] == '\t'))
        --n;
    int mode = n >= 2 && cmd[n-2] == '/' && (n == 2 || cmd[n-3] == ' ') ? (cmd[n-1] | 32) : 0;
    if (mode == 'p')
        ExitProcess(peer());
    gate = mode == 'g';
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, "H03Ready");
    stage = CreateEventA(NULL, TRUE, FALSE, "H03Stage");
    busy = CreateEventA(NULL, TRUE, FALSE, "H03Busy");
    resume = CreateEventA(NULL, TRUE, FALSE, "H03Resume");
    armed = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!ready || !stage || !busy || !resume || !armed ||
        !SetEnvironmentVariableA("WAIT_HOLD", "0") || !SetEnvironmentVariableA("H03_GATE", "0"))
        finish(1);
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char child[] = "LOADTEST.EXE /P";
    if (!CreateProcessA("C:\\LOADTEST.EXE", child, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)
        || !signaled(ready))
        finish(2);
    HANDLE thread = CreateThread(NULL, 0, contender, NULL, 0, NULL);
    if (!thread || !signaled(armed) || GetModuleHandleA("WAITDLL.DLL") ||
        (gate && !SetEnvironmentVariableA("H03_GATE", "1")))
        finish(3);
    first = LoadLibraryA(TARGET);
    DWORD code;
    if (gate && (WaitForSingleObject(stage, 0) != WAIT_OBJECT_0 ||
                 WaitForSingleObject(busy, 0) != WAIT_OBJECT_0 ||
                 WaitForSingleObject(resume, 0) != WAIT_OBJECT_0)) {
        if (GetExitCodeThread(thread, &code) && code && code != STILL_ACTIVE)
            finish(code);
        if (GetExitCodeProcess(pi.hProcess, &code) && code && code != STILL_ACTIVE)
            finish(code);
        finish(4);
    }
    if (!linked(first) || (!gate && !SetEvent(stage)))
        finish(5);
    if (!signaled(thread) || !GetExitCodeThread(thread, &code))
        finish(6);
    if (code)
        finish(code);
    if (!signaled(pi.hProcess) || !GetExitCodeProcess(pi.hProcess, &code))
        finish(7);
    if (code)
        finish(code);
    if (!SetEnvironmentVariableA("H03_GATE", "0") || first != second ||
        GetModuleHandleA("WAITDLL.DLL") != first)
        finish(8);
    if (!FreeLibrary(first) || GetModuleHandleA("WAITDLL.DLL") != second || !linked(second))
        finish(9);
    if (!FreeLibrary(second) || GetModuleHandleA("WAITDLL.DLL"))
        finish(10);
    HMODULE again = LoadLibraryA(TARGET);
    if (!linked(again) || !FreeLibrary(again) || GetModuleHandleA("WAITDLL.DLL"))
        finish(11);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(thread);
    CloseHandle(ready);
    CloseHandle(armed);
    CloseHandle(resume);
    CloseHandle(busy);
    CloseHandle(stage);
    finish(0);
}
#endif
