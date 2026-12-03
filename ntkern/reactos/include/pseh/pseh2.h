/* SPDX-License-Identifier: GPL-2.0-or-later
 * ReactOS's PSEH2 macros for the ReactOS code of the WDM layer (KS, PortCls;
 * docs/WDM.md), without exception frames: the guarded block runs and the
 * handler never does. Our ProbeForRead and ProbeForWrite do not raise, and
 * a bad pointer from a program faults like any other kernel fault. */
#pragma once
#define _SEH2_TRY {
#define _SEH2_EXCEPT(x) } if (0) {
#define _SEH2_END }
#define _SEH2_GetExceptionCode() 0
#define _SEH2_GetExceptionInformation() ((void *)0)
#define _SEH2_YIELD(x) x
#define _SEH2_VOLATILE volatile
