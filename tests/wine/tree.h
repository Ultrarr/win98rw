/* tree.h - included first in each test file of Wine's tree that
 * scripts/winetest.sh builds. With __WINESRC__, Wine's winbase.h makes
 * GetLastError, SetLastError, GetProcessHeap, GetCurrentProcessId and
 * GetCurrentThreadId read Windows NT's TEB and PEB, which Windows 98 lays
 * out differently: the system headers are read here without it, so those
 * stay calls into KERNEL32, and the rest of the build keeps it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#undef __WINESRC__
#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#define __WINESRC__
/* what winbase.h declares only with __WINESRC__ (winecrt0 calls it) */
BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved);
