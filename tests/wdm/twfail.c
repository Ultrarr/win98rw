/* TWFAIL.SYS and TWDEP.SYS (-DTWDEP), which TESTWDM.SYS loads with
 * ZwLoadDriver: TWFAIL imports two functions of TWDEP, and TWDEP has only
 * one of them. Neither may stay loaded; no code of theirs runs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef TWDEP
__declspec(dllexport) int __cdecl TwThere(void) { return 1; }
long __stdcall DriverEntry(void *drv, void *path) { return 0; }
#else
__declspec(dllimport) int __cdecl TwThere(void);
__declspec(dllimport) int __cdecl TwMissing(void);
long __stdcall DriverEntry(void *drv, void *path) { return TwThere() + TwMissing(); }
#endif
