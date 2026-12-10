/* CRTDLL.DLL for win98rw: the C run-time library that Windows 95 and 98
 * ship for programs built with early Visual C++ (Diablo's STORM.DLL
 * imports it). Every export is a forwarder to our MSVCRT.DLL (crtdll.def):
 * the calls are the same, and one copy of the C library state serves
 * both names. A few variables are CRTDLL's own.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

/* the version of the Win32 base (none apart from Windows: 0), the CPU
 * mode (1: protected) and the OS mode (1: Win32) of the old run-time
 * (our choice of values; the SDK headers of the time define the names) */
__declspec(dllexport) unsigned int _basemajor_dll = 0;
__declspec(dllexport) unsigned int _baseminor_dll = 0;
__declspec(dllexport) unsigned int _cpumode_dll = 1;
__declspec(dllexport) unsigned int _osmode_dll = 1;

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
