/* FAILS(name, n, ret): an export of n arguments that sets
 * ERROR_CALL_NOT_IMPLEMENTED (120) and returns ret, as Windows 98 has many.
 * windows.h is not for the files that use it: its prototypes say nothing
 * here, only how many arguments a function takes off the stack counts.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef STUB98_H
#define STUB98_H

#define A0 void
#define A1 int a1
#define A2 A1, int a2
#define A3 A2, int a3
#define A4 A3, int a4
#define A5 A4, int a5
#define A6 A5, int a6
#define A7 A6, int a7
#define A8 A7, int a8
#define A9 A8, int a9
#define A10 A9, int a10
#define A12 A10, int a11, int a12
#define A14 A12, int a13, int a14
/* the name, how many arguments it takes, what it returns */
#define FAILS(name, n, ret) \
    __declspec(dllexport) int __stdcall name(A##n) { SetLastError(120); return ret; }

#endif
