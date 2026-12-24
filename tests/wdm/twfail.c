/* TWFAIL.SYS and TWDEP.SYS (-DTWDEP), which TESTWDM.SYS loads with
 * ZwLoadDriver: TWFAIL imports two functions of TWDEP, and TWDEP has only
 * one of them. Neither may stay loaded; no code of theirs runs. TWNO.SYS
 * (twno.c) imports only the function that is there.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef TWDEP
/* 1 on the first call after a fresh load */
static int inited, calls;
__declspec(dllexport) int __cdecl TwThere(void) { return inited + calls++; }
__declspec(dllexport) long __stdcall DllInitialize(void *path) { inited++; return 0; }
__declspec(dllexport) long __stdcall DllUnload(void) { return 0; }
long __stdcall DriverEntry(void *drv, void *path) { return 0; }
#else
__declspec(dllimport) int __cdecl TwThere(void);
__declspec(dllimport) int __cdecl TwMissing(void);
long __stdcall DriverEntry(void *drv, void *path) { return TwThere() + TwMissing(); }
#endif
