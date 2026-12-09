/* CRTDLL.DLL for win98rw: the C run-time library that Windows 95 and 98
 * ship for programs built with early Visual C++ (Diablo's STORM.DLL
 * imports it). Every export is a forwarder to our MSVCRT.DLL (crtdll.def):
 * the calls are the same, and one copy of the C library state serves
 * both names.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
