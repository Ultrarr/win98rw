/* MPR.DLL for win98rw: the Multiple Provider Router, the WNet functions.
 * win98rw has no network client, so it answers as Windows 98 does with
 * no network provider installed: nothing can be connected, enumerated or
 * looked up, and the calls fail with ERROR_NO_NETWORK. Local drives are
 * not network connections (WNetGetConnection gives ERROR_NOT_CONNECTED
 * for a drive letter), which is what programs check before they expand a
 * path to a UNC name: Delphi's VCL (ExpandUNCFileName, the drive combo
 * box) imports MPR for that. Written from the Platform SDK documentation
 * of these functions.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"
#include <winnetwk.h>

#pragma GCC diagnostic ignored "-Wunused-parameter"

static DWORD fail(DWORD e)
{
    SetLastError(e);
    return e;
}

/* A drive letter ("C:", "c:\...") is local: not connected. Anything
 * else (a UNC name, a device) would need a network. */
static DWORD local_or_none(const char *dev)
{
    if (dev && ((dev[0] | 0x20) >= 'a' && (dev[0] | 0x20) <= 'z') && dev[1] == ':')
        return fail(ERROR_NOT_CONNECTED);
    return fail(ERROR_NO_NETWORK);
}

static DWORD local_or_none_w(const WCHAR *dev)
{
    if (dev && ((dev[0] | 0x20) >= 'a' && (dev[0] | 0x20) <= 'z') && dev[1] == ':')
        return fail(ERROR_NOT_CONNECTED);
    return fail(ERROR_NO_NETWORK);
}

EXPORT DWORD WINAPI WNetGetConnectionA(LPCSTR dev, LPSTR name, LPDWORD len) { return local_or_none(dev); }
EXPORT DWORD WINAPI WNetGetConnectionW(LPCWSTR dev, LPWSTR name, LPDWORD len) { return local_or_none_w(dev); }
EXPORT DWORD WINAPI WNetGetUniversalNameA(LPCSTR path, DWORD level, LPVOID buf, LPDWORD len) { return local_or_none(path); }
EXPORT DWORD WINAPI WNetGetUniversalNameW(LPCWSTR path, DWORD level, LPVOID buf, LPDWORD len) { return local_or_none_w(path); }

EXPORT DWORD WINAPI WNetOpenEnumA(DWORD scope, DWORD type, DWORD usage, LPNETRESOURCEA nr, LPHANDLE h)
{
    if (h)
        *h = NULL;
    return fail(ERROR_NO_NETWORK);
}
EXPORT DWORD WINAPI WNetOpenEnumW(DWORD scope, DWORD type, DWORD usage, LPNETRESOURCEW nr, LPHANDLE h)
{
    if (h)
        *h = NULL;
    return fail(ERROR_NO_NETWORK);
}
EXPORT DWORD WINAPI WNetEnumResourceA(HANDLE h, LPDWORD count, LPVOID buf, LPDWORD size) { return fail(ERROR_INVALID_HANDLE); }
EXPORT DWORD WINAPI WNetEnumResourceW(HANDLE h, LPDWORD count, LPVOID buf, LPDWORD size) { return fail(ERROR_INVALID_HANDLE); }
EXPORT DWORD WINAPI WNetCloseEnum(HANDLE h) { return fail(ERROR_INVALID_HANDLE); }

EXPORT DWORD WINAPI WNetAddConnectionA(LPCSTR remote, LPCSTR pw, LPCSTR local) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetAddConnection2A(LPNETRESOURCEA nr, LPCSTR pw, LPCSTR user, DWORD flags) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetAddConnection3A(HWND w, LPNETRESOURCEA nr, LPCSTR pw, LPCSTR user, DWORD flags) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetUseConnectionA(HWND w, LPNETRESOURCEA nr, LPCSTR pw, LPCSTR user, DWORD flags,
                                       LPSTR acc, LPDWORD len, LPDWORD res) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetCancelConnectionA(LPCSTR name, BOOL force) { return local_or_none(name); }
EXPORT DWORD WINAPI WNetCancelConnection2A(LPCSTR name, DWORD flags, BOOL force) { return local_or_none(name); }
EXPORT DWORD WINAPI WNetConnectionDialog(HWND w, DWORD type) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetDisconnectDialog(HWND w, DWORD type) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetConnectionDialog1A(LPCONNECTDLGSTRUCTA s) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetDisconnectDialog1A(LPDISCDLGSTRUCTA s) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetUserA(LPCSTR name, LPSTR user, LPDWORD len) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetUserW(LPCWSTR name, LPWSTR user, LPDWORD len) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetProviderNameA(DWORD type, LPSTR name, LPDWORD len) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetNetworkInformationA(LPCSTR prov, LPNETINFOSTRUCT ni) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetResourceInformationA(LPNETRESOURCEA nr, LPVOID buf, LPDWORD len, LPSTR *sys) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI WNetGetResourceParentA(LPNETRESOURCEA nr, LPVOID buf, LPDWORD len) { return fail(ERROR_NO_NETWORK); }
EXPORT DWORD WINAPI MultinetGetConnectionPerformanceA(LPNETRESOURCEA nr, LPNETCONNECTINFOSTRUCT ci) { return fail(ERROR_NO_NETWORK); }

/* No provider ever set an extended error. */
EXPORT DWORD WINAPI WNetGetLastErrorA(LPDWORD err, LPSTR desc, DWORD dn, LPSTR prov, DWORD pn)
{
    if (err)
        *err = 0;
    if (desc && dn)
        *desc = 0;
    if (prov && pn)
        *prov = 0;
    return NO_ERROR;
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
