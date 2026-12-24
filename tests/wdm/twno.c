/* TWNO.SYS: a driver whose DriverEntry fails (docs/WDM.md). It and
 * TWDEP.SYS, loaded for it, must go, so that a second load finds fresh
 * data. As the service TWLEFT it leaves a timer in its own memory running,
 * and then it has to stay until the timer is over.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>

__declspec(dllimport) int __cdecl TwThere(void);

static int ran;
static KTIMER timer;
static KDPC dpc;

static VOID NTAPI late(PKDPC d, PVOID ctx, PVOID a, PVOID b) { DbgPrint("TWNO: the timer it left\n"); }

/* STATUS_NO_SUCH_DEVICE from a fresh load, STATUS_DATA_ERROR from an old one */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    int fresh = TwThere() == 1 && !ran++;
    if (fresh && path->Buffer[path->Length / 2 - 1] == 'T') {
        LARGE_INTEGER due;
        due.QuadPart = -20 * 10000;             /* 20 ms */
        KeInitializeTimer(&timer);
        KeInitializeDpc(&dpc, late, NULL);
        KeSetTimer(&timer, due, &dpc);
    }
    return fresh ? STATUS_NO_SUCH_DEVICE : STATUS_DATA_ERROR;
}
