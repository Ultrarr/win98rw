/* SETUPAPI.DLL for win98rw: the device information calls programs use to
 * list devices. Device interfaces are those WDM drivers registered and
 * turned on (docs/WDM.md; KERNEL32's W98RW_DeviceInterface asks the WDM
 * layer); device information elements are not listed yet
 * (SetupDiEnumDeviceInfo answers ERROR_NO_MORE_ITEMS). INF installation
 * is DRVINST's job (docs/STRUCTURE.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _SETUPAPI_
#include "../lib/mini.h"
#include <setupapi.h>
#include <stddef.h>

#define LIST_MAGIC 0x53444931u        /* "SDI1" */

struct list { DWORD magic, interfaces; GUID cls; };

static DWORD iface_name(const GUID *g, DWORD i, LPSTR buf, DWORD size)
{
    static DWORD (WINAPI *get)(const GUID *, DWORD, LPSTR, DWORD);
    if (!get)
        get = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DeviceInterface");
    if (!get) {
        SetLastError(ERROR_NO_MORE_ITEMS);
        return 0;
    }
    return get(g, i, buf, size);
}

EXPORT HDEVINFO WINAPI SetupDiGetClassDevsA(const GUID *cls, PCSTR enumr, HWND parent, DWORD flags)
{
    struct list *l = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *l);
    if (!l) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    l->magic = LIST_MAGIC;
    if ((flags & DIGCF_DEVICEINTERFACE) && cls) {
        l->interfaces = 1;
        l->cls = *cls;
    }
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
    const struct list *l = (const struct list *)h;
    if (!g)
        g = &l->cls;
    if (!out || out->cbSize != sizeof *out) {
        SetLastError(ERROR_INVALID_USER_BUFFER);
        return FALSE;
    }
    if (!l->interfaces || !iface_name(g, i, NULL, 0))
        return FALSE;                   /* ERROR_NO_MORE_ITEMS */
    out->InterfaceClassGuid = *g;
    out->Flags = SPINT_ACTIVE;
    out->Reserved = i;
    return TRUE;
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
    if (!d || d->cbSize != sizeof *d) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD n = iface_name(&d->InterfaceClassGuid, (DWORD)d->Reserved, NULL, 0);
    if (!n)
        return FALSE;
    DWORD want = (DWORD)offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_A, DevicePath) + n;
    if (need)
        *need = want;
    if (!out || size < want) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    if (out->cbSize != sizeof *out) {
        SetLastError(ERROR_INVALID_USER_BUFFER);
        return FALSE;
    }
    return iface_name(&d->InterfaceClassGuid, (DWORD)d->Reserved, out->DevicePath, n) != 0;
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
