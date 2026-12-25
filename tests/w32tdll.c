/* W32TDLL.DLL and W32TDL2.DLL - the DLLs W32TEST loads to check the
 * loader. W32TDLL counts the calls of its export (a fresh copy starts at
 * 1 again; it starts at 1001 if DllMain's lpReserved was not NULL, which
 * only a program's static imports get) and refuses to load while the
 * W32TDLL variable is set.
 * W32TDLL frees the DLL given to TdllFreeLater while it is detached
 * itself, and leaves "1" in W32TDLLF if that one stayed callable.
 * W32TDL2 (built with NEEDS_MISSING) imports from NOSUCH.DLL, which does
 * not exist, so its load must fail.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int calls;
static HMODULE later;

#ifdef NEEDS_MISSING
__declspec(dllimport) int NoSuch(void);
#endif

__declspec(dllexport) int TdllCount(void)
{
#ifdef NEEDS_MISSING
    if (calls < 0)
        return NoSuch();
#endif
    return ++calls;
}

__declspec(dllexport) void TdllFreeLater(HMODULE m) { later = m; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved)
{
    char v[8];
    (void)h;
    if (why == DLL_PROCESS_ATTACH && GetEnvironmentVariableA("W32TDLL", v, sizeof v))
        return FALSE;
    if (why == DLL_PROCESS_ATTACH && reserved)
        calls = 1000;
    if (why == DLL_PROCESS_DETACH && later) {
        int kept = !FreeLibrary(later) && GetModuleHandleA("W32TMIX.DLL") == later && !FreeLibrary(later);
        SetEnvironmentVariableA("W32TDLLF", kept ? "1" : "0");
    }
    return TRUE;
}
