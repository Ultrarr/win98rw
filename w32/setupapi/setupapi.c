/* SETUPAPI.DLL for win98rw: the device information calls programs use to
 * list devices. There are no device interface classes yet: a class list
 * comes back empty (SetupDiEnumDeviceInterfaces and
 * SetupDiEnumDeviceInfo answer ERROR_NO_MORE_ITEMS). INF installation is
 * DRVINST's job (docs/STRUCTURE.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _SETUPAPI_
#include "../lib/mini.h"
#include <setupapi.h>

#define LIST_MAGIC 0x53444931u        /* "SDI1" */

EXPORT HDEVINFO WINAPI SetupDiGetClassDevsA(const GUID *cls, PCSTR enumr, HWND parent, DWORD flags)
{
    DWORD *l = HeapAlloc(GetProcessHeap(), 0, sizeof *l);
    if (!l) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    *l = LIST_MAGIC;
    return (HDEVINFO)l;
}

static int is_list(HDEVINFO h)
{
    if (h == INVALID_HANDLE_VALUE || !h || *(DWORD *)h != LIST_MAGIC) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}

EXPORT BOOL WINAPI SetupDiDestroyDeviceInfoList(HDEVINFO h)
{
    if (!is_list(h))
        return FALSE;
    *(DWORD *)h = 0;
    HeapFree(GetProcessHeap(), 0, h);
    return TRUE;
}

EXPORT BOOL WINAPI SetupDiEnumDeviceInterfaces(HDEVINFO h, PSP_DEVINFO_DATA d, const GUID *g, DWORD i,
                                               PSP_DEVICE_INTERFACE_DATA out)
{
    if (!is_list(h))
        return FALSE;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}

EXPORT BOOL WINAPI SetupDiEnumDeviceInfo(HDEVINFO h, DWORD i, PSP_DEVINFO_DATA out)
{
    if (!is_list(h))
        return FALSE;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}

EXPORT BOOL WINAPI SetupDiGetDeviceInterfaceDetailA(HDEVINFO h, PSP_DEVICE_INTERFACE_DATA d,
                                                    PSP_DEVICE_INTERFACE_DETAIL_DATA_A out, DWORD size, PDWORD need,
                                                    PSP_DEVINFO_DATA info)
{
    if (!is_list(h))
        return FALSE;
    SetLastError(ERROR_INVALID_PARAMETER);       /* no interface was handed out */
    return FALSE;
}

EXPORT BOOL WINAPI SetupDiGetDeviceRegistryPropertyA(HDEVINFO h, PSP_DEVINFO_DATA d, DWORD prop, PDWORD type,
                                                     PBYTE buf, DWORD size, PDWORD need)
{
    if (!is_list(h))
        return FALSE;
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

EXPORT BOOL WINAPI DllMain(HINSTANCE hi, DWORD why, LPVOID r) { return TRUE; }
