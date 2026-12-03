/* KSUSER.DLL for win98rw: creating kernel streaming objects from a
 * program (docs/WDM.md). Each is a file opened relative to its parent
 * (a filter, or a pin for an allocator or a clock): the name is the
 * object's class GUID as a string, a backslash, and the creation
 * parameters as binary data, which KS.SYS reads back. KERNEL32's
 * W98RW_DeviceCreateRelative opens it. Written from the Windows DDK
 * documentation of these functions and of kernel streaming's object
 * creation; the KSPIN_CONNECT layout is the one in ks.h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

/* the classes' names (KSSTRING_Pin, _Allocator, _Clock, _TopologyNode) */
static const WCHAR pin_name[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}";
static const WCHAR alloc_name[] = L"{642F5D00-4791-11D0-A5D6-28DB04C10000}";
static const WCHAR clock_name[] = L"{53172480-4791-11D0-A5D6-28DB04C10000}";
static const WCHAR node_name[] = L"{0621061A-EE75-11D0-B915-00A0C9223196}";

static DWORD create(HANDLE parent, const WCHAR *cls, const void *params, DWORD size, PHANDLE out)
{
    static HANDLE (WINAPI *rel)(HANDLE, const void *, DWORD);
    if (!rel)
        rel = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DeviceCreateRelative");
    if (!rel || !out)
        return ERROR_INVALID_FUNCTION;
    DWORD n = (DWORD)lstrlenW(cls) * 2;
    BYTE *name = HeapAlloc(GetProcessHeap(), 0, n + 2 + size);
    if (!name)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(name, cls, n);
    name[n] = '\\';
    name[n + 1] = 0;
    CopyMemory(name + n + 2, params, size);
    HANDLE h = rel(parent, name, n + 2 + size);
    DWORD e = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    HeapFree(GetProcessHeap(), 0, name);
    *out = h == INVALID_HANDLE_VALUE ? NULL : h;
    return e;
}

/* KSPIN_CONNECT is 64 bytes (two KSPIN_MEDIUMs, the pin, the pin to
 * connect to, a KSPRIORITY); the data format (KSDATAFORMAT, its size
 * first) follows it */
EXPORT DWORD WINAPI KsCreatePin(HANDLE filter, const void *connect, ACCESS_MASK access, PHANDLE pin)
{
    (void)access;
    const DWORD *format = (const DWORD *)((const BYTE *)connect + 64);
    return create(filter, pin_name, connect, 64 + *format, pin);
}

/* KSALLOCATOR_FRAMING: 24 bytes */
EXPORT DWORD WINAPI KsCreateAllocator(HANDLE pin, const void *framing, PHANDLE alloc)
{
    return create(pin, alloc_name, framing, 24, alloc);
}

/* KSCLOCK_CREATE: its flags */
EXPORT DWORD WINAPI KsCreateClock(HANDLE pin, const void *clock, PHANDLE out)
{
    return create(pin, clock_name, clock, 4, out);
}

/* KSNODE_CREATE: flags and the node */
EXPORT DWORD WINAPI KsCreateTopologyNode(HANDLE parent, const void *node, ACCESS_MASK access, PHANDLE out)
{
    (void)access;
    return create(parent, node_name, node, 8, out);
}

EXPORT BOOL WINAPI DllMain(HINSTANCE hi, DWORD why, LPVOID r) { return TRUE; }
