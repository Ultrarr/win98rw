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
#include <initguid.h>
#include <setupapi.h>
#include <devguid.h>
#include <stddef.h>

#define LIST_MAGIC 0x53444931u        /* "SDI1" */

struct list { DWORD magic, interfaces; GUID cls; };

static BOOL fail(DWORD e)
{
    SetLastError(e);
    return FALSE;
}

static DWORD iface_name(const GUID *g, DWORD i, LPSTR buf, DWORD size)
{
    static DWORD (WINAPI *get)(const GUID *, DWORD, LPSTR, DWORD);
    if (!get)
        get = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DeviceInterface");
    if (!get)
        return fail(ERROR_NO_MORE_ITEMS);
    return get(g, i, buf, size);
}

EXPORT HDEVINFO WINAPI SetupDiGetClassDevsA(const GUID *cls, PCSTR enumr, HWND parent, DWORD flags)
{
    struct list *l = mem_alloc(sizeof *l);
    if (!l) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    l->magic = LIST_MAGIC;
    if ((flags & DIGCF_DEVICEINTERFACE) && cls) {
        l->interfaces = 1;
        l->cls = *cls;
    }
    SetLastError(0);
    return (HDEVINFO)l;
}

/* The classes of that name: one of those Windows 98 comes with, or none,
 * which is not an error. */
EXPORT BOOL WINAPI SetupDiClassGuidsFromNameA(PCSTR name, LPGUID out, DWORD room, PDWORD need)
{
    static const struct { char name[12]; const GUID *id; } known[] = {
        { "CDROM", &GUID_DEVCLASS_CDROM }, { "DiskDrive", &GUID_DEVCLASS_DISKDRIVE },
        { "Display", &GUID_DEVCLASS_DISPLAY }, { "fdc", &GUID_DEVCLASS_FDC }, { "hdc", &GUID_DEVCLASS_HDC },
        { "HIDClass", &GUID_DEVCLASS_HIDCLASS }, { "Image", &GUID_DEVCLASS_IMAGE },
        { "Keyboard", &GUID_DEVCLASS_KEYBOARD }, { "MEDIA", &GUID_DEVCLASS_MEDIA },
        { "Modem", &GUID_DEVCLASS_MODEM }, { "Monitor", &GUID_DEVCLASS_MONITOR }, { "Mouse", &GUID_DEVCLASS_MOUSE },
        { "Net", &GUID_DEVCLASS_NET }, { "PCMCIA", &GUID_DEVCLASS_PCMCIA }, { "Ports", &GUID_DEVCLASS_PORTS },
        { "Printer", &GUID_DEVCLASS_PRINTER }, { "SCSIAdapter", &GUID_DEVCLASS_SCSIADAPTER },
        { "System", &GUID_DEVCLASS_SYSTEM }, { "USB", &GUID_DEVCLASS_USB },
    };
    if (!name || !need)
        return fail(ERROR_INVALID_PARAMETER);
    *need = 0;
    for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++)
        if (!lstrcmpiA(name, known[i].name)) {
            *need = 1;
            if (!room || !out)
                return fail(ERROR_INSUFFICIENT_BUFFER);
            *out = *known[i].id;
        }
    SetLastError(0);
    return TRUE;
}

static int is_list(HDEVINFO h)
{
    if (h == INVALID_HANDLE_VALUE || !h || *(DWORD *)h != LIST_MAGIC)
        return fail(ERROR_INVALID_HANDLE);
    return 1;
}

EXPORT BOOL WINAPI SetupDiDestroyDeviceInfoList(HDEVINFO h)
{
    if (!is_list(h))
        return FALSE;
    *(DWORD *)h = 0;
    mem_free(h);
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
    if (!out || out->cbSize != sizeof *out)
        return fail(ERROR_INVALID_USER_BUFFER);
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
    return fail(ERROR_NO_MORE_ITEMS);
}

EXPORT BOOL WINAPI SetupDiGetDeviceInterfaceDetailA(HDEVINFO h, PSP_DEVICE_INTERFACE_DATA d,
                                                    PSP_DEVICE_INTERFACE_DETAIL_DATA_A out, DWORD size, PDWORD need,
                                                    PSP_DEVINFO_DATA info)
{
    if (!is_list(h))
        return FALSE;
    if (!d || d->cbSize != sizeof *d)
        return fail(ERROR_INVALID_PARAMETER);
    DWORD n = iface_name(&d->InterfaceClassGuid, (DWORD)d->Reserved, NULL, 0);
    if (!n)
        return FALSE;
    DWORD want = (DWORD)offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_A, DevicePath) + n;
    if (need)
        *need = want;
    if (!out || size < want)
        return fail(ERROR_INSUFFICIENT_BUFFER);
    if (out->cbSize != sizeof *out)
        return fail(ERROR_INVALID_USER_BUFFER);
    return iface_name(&d->InterfaceClassGuid, (DWORD)d->Reserved, out->DevicePath, n) != 0;
}

EXPORT BOOL WINAPI SetupDiGetDeviceRegistryPropertyA(HDEVINFO h, PSP_DEVINFO_DATA d, DWORD prop, PDWORD type,
                                                     PBYTE buf, DWORD size, PDWORD need)
{
    if (!is_list(h))
        return FALSE;
    return fail(ERROR_INVALID_PARAMETER);
}

EXPORT BOOL WINAPI DllMain(HINSTANCE hi, DWORD why, LPVOID r) { return TRUE; }
