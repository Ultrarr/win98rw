/* W16THAL.DLL - the 32-bit half of W16TEST.DRV's DirectDraw HAL, as a
 * Windows 98 display driver's HAL DLL is made (docs/cleanroom/ddhal.md):
 * DriverInit gets a 16:16 pointer to memory shared with the 16-bit
 * driver, converts it with KERNEL32's MapSL and writes the addresses of
 * its callbacks there. The callbacks count their calls for W16TEST.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static DWORD calls;

/* DDHAL_CREATESURFACEDATA: ddRVal at 16 */
static DWORD WINAPI create_surface(DWORD *d)
{
    calls++;
    d[4] = 0;
    return 1;                       /* DDHAL_DRIVER_HANDLED */
}

static DWORD WINAPI blt(DWORD *d)
{
    calls += 0x100;
    return 1;
}

__declspec(dllexport) DWORD WINAPI W16THAL_Calls(void) { return calls; }

__declspec(dllexport) DWORD WINAPI DriverInit(DWORD context)
{
    typedef void *(WINAPI *mapsl_fn)(DWORD);
    mapsl_fn map = (mapsl_fn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "MapSL");
    DWORD *shared = map ? map(context) : 0;
    if (!shared)
        return 0;
    shared[0] = (DWORD)create_surface;
    shared[1] = (DWORD)blt;
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
