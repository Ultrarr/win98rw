/* DSETUP.DLL for win98rw: DirectSetup, the library game installers call
 * to install DirectX. DirectX is part of win98rw, so DirectXSetup copies
 * nothing and succeeds; DirectXSetupGetVersion reports the version the
 * registry names (4.09.00.0904, DirectX 9.0c). Functions, flags and
 * return values as the DirectX SDK documents DirectSetup (dsetup.h).
 * Private DLL at 6E000000h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#define DSETUPERR_SUCCESS 0
#define DSETUPERR_BADWINDOWSVERSION (-1)
#define DSETUPERR_NOTSUPPORTED (-15)

/* the version DirectXSetupGetVersion reports: high word major, low word
 * minor; revision: high word 0, low word the build */
#define DX_VERSION 0x00040009
#define DX_REVISION 0x00000904

typedef DWORD (WINAPI *dsetup_cb)(DWORD reason, DWORD msgtype, LPSTR msg, LPSTR name, void *info);
static dsetup_cb callback;

EXPORT INT WINAPI DirectXSetupA(HWND w, LPSTR root, DWORD flags) { return DSETUPERR_SUCCESS; }
EXPORT INT WINAPI DirectXSetupW(HWND w, LPWSTR root, DWORD flags) { return DSETUPERR_SUCCESS; }

EXPORT INT WINAPI DirectXSetupGetVersion(DWORD *ver, DWORD *rev)
{
    if (ver)
        *ver = DX_VERSION;
    if (rev)
        *rev = DX_REVISION;
    return TRUE;
}

EXPORT INT WINAPI DirectXSetupSetCallback(dsetup_cb cb)
{
    callback = cb;
    return DSETUPERR_SUCCESS;
}

/* drivers come with win98rw, not with DirectX */
EXPORT INT WINAPI DirectXDeviceDriverSetupA(HWND w, LPSTR cls, LPSTR inf, LPSTR path, DWORD flags) { return DSETUPERR_SUCCESS; }
EXPORT INT WINAPI DirectXDeviceDriverSetupW(HWND w, LPWSTR cls, LPWSTR inf, LPWSTR path, DWORD flags) { return DSETUPERR_SUCCESS; }

/* DirectPlay lobby registration of a game: kept nowhere, as there are no
 * lobby clients (DPLAYX reports no lobbied applications) */
EXPORT INT WINAPI DirectXRegisterApplicationA(HWND w, void *desc) { return desc ? DSETUPERR_SUCCESS : DSETUPERR_NOTSUPPORTED; }
EXPORT INT WINAPI DirectXRegisterApplicationW(HWND w, void *desc) { return desc ? DSETUPERR_SUCCESS : DSETUPERR_NOTSUPPORTED; }
EXPORT INT WINAPI DirectXUnRegisterApplication(HWND w, LPGUID guid) { return DSETUPERR_SUCCESS; }

/* the end-user licence: there is none to show or accept */
EXPORT UINT WINAPI DirectXSetupGetEULAA(LPSTR buf, UINT n, WORD lang)
{
    if (buf && n)
        buf[0] = 0;
    return 0;
}
EXPORT UINT WINAPI DirectXSetupGetEULAW(LPWSTR buf, UINT n, WORD lang)
{
    if (buf && n)
        buf[0] = 0;
    return 0;
}
EXPORT INT WINAPI DirectXSetupShowEULA(HWND w) { return TRUE; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
