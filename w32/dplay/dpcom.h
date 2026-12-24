/* What DPLAYX.DLL and DPNET.DLL share: method stubs by the number of their
 * arguments (all 4 bytes, which a stdcall callee must pop).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DPCOM_H
#define DPCOM_H
#include "../lib/com.h"

#define A0 void *t
#define A1 A0, DWORD a
#define A2 A1, DWORD b
#define A3 A2, DWORD c
#define A4 A3, DWORD d
#define A5 A4, DWORD e
#define A6 A5, DWORD f
#define A7 A6, DWORD g
#define A9 A7, DWORD h, DWORD i
#define A10 A9, DWORD j
#define A11 A10, DWORD k

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
#endif
