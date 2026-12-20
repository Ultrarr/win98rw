/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A private test image. Only the contention run delays process attach. */
#include <windows.h>

BOOL WINAPI entry(HINSTANCE module, DWORD why, LPVOID reserved)
{
    if (why == DLL_PROCESS_ATTACH) {
        char value[4];
        if (GetEnvironmentVariableA("WAIT_HOLD", value, sizeof value) == 1 && value[0] == '1') {
            HANDLE h = OpenEventA(EVENT_MODIFY_STATE, FALSE, "WaitAttach");
            if (!h)
                return FALSE;
            SetEvent(h);
            CloseHandle(h);
            Sleep(100);
        }
    }
    return TRUE;
}
