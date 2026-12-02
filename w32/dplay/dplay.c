/* DPLAY.DLL for win98rw: the DirectPlay DLL of DirectX 1 and 2. Its
 * exports are forwarded to DPLAYX.DLL (dplay.def), as in later DirectX
 * releases. Private DLL at 6E200000h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { (void)h; (void)why; (void)r; return TRUE; }
