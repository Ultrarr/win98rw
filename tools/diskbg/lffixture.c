/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private, shared and missing-import fixtures for LOADFAIL. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifdef PROVIDER
__declspec(dllexport) int __cdecl LfProof(void) { return 130; }
#else
static int calls;
#ifdef NEEDS_PROVIDER
__declspec(dllimport) int __cdecl LfProof(void);
#endif

__declspec(dllexport) int __cdecl LfCount(void)
{
#ifdef NEEDS_PROVIDER
    if (LfProof() != 130)
        return -1;
#endif
    return ++calls;
}

/* Do not keep a per-process handle in the shared section. The observer
 * owns the objects for the entire run, including the child's exit. */
static BOOL record(const char *name)
{
    HANDLE h = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE, FALSE, name);
    if (!h)
        return FALSE;
    BOOL ok = ReleaseSemaphore(h, 1, NULL);
    CloseHandle(h);
    return ok;
}

static int flag(const char *name)
{
    char v[4];
    return GetEnvironmentVariableA(name, v, sizeof v) == 1 && v[0] == '1';
}
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reserved;
#ifndef PROVIDER
    if (reason == DLL_PROCESS_ATTACH || reason == DLL_PROCESS_DETACH) {
        /* Optional win98rw-only callback stress, never wait for a loader user. */
        if (flag("LF_DELAY")) {
            Sleep(20);
            if (!record("LfWake"))
                return FALSE;
        }
        if (reason == DLL_PROCESS_DETACH)
            return record("LfDetach");
        if (flag("LF_REFUSE")) {
            record("LfReject");
            return FALSE;
        }
        return record("LfAttach");
    }
#endif
    return TRUE;
}
