/* W32TDLL.DLL and W32TDL2.DLL - the DLLs W32TEST loads to check the
 * loader. W32TDLL counts the calls of its export (a fresh copy starts at
 * 1 again) and refuses to load while the W32TDLL variable is set.
 * W32TDL2 (built with NEEDS_MISSING) imports from NOSUCH.DLL, which does
 * not exist, so its load must fail.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int calls;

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

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved)
{
    char v[8];
    (void)h; (void)reserved;
    if (why == DLL_PROCESS_ATTACH && GetEnvironmentVariableA("W32TDLL", v, sizeof v))
        return FALSE;
    return TRUE;
}
