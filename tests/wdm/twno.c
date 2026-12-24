/* TWNO.SYS: a driver whose DriverEntry fails (docs/WDM.md). It and
 * TWDEP.SYS, loaded for it, must go, so that a second load finds fresh
 * data. Under other service names it leaves something behind, and has to
 * stay until that is over:
 *   TWLEFT           a timer in its own memory;
 *   TWIOQ, TWIOR     a work item of a device it deletes (IoQueueWorkItem);
 *   TWEXQ, TWEXR     a work item of its own (ExQueueWorkItem).
 * With Q the item still waits when DriverEntry fails, with R its routine
 * already runs and waits for the next load.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>

__declspec(dllimport) int __cdecl TwThere(void);

static int ran;
static KTIMER timer;
static KDPC dpc;
static int work_left, held;             /* the routine has not returned; it waits for go */
static KEVENT started, go;
static WORK_QUEUE_ITEM item;
static PDEVICE_OBJECT device;

static VOID NTAPI late(PKDPC d, PVOID ctx, PVOID a, PVOID b) { DbgPrint("TWNO: the timer it left\n"); }

static VOID NTAPI work(PVOID ctx)
{
    DbgPrint("TWNO: work item entered\n");
    KeSetEvent(&started, IO_NO_INCREMENT, FALSE);
    if (held)
        KeWaitForSingleObject(&go, Executive, KernelMode, FALSE, NULL);
    /* TWDEP.SYS is there too, with the data of the first load */
    if (TwThere() > 1 && ctx == &item)
        work_left = 0;
    DbgPrint("TWNO: work item returns\n");
}

static VOID NTAPI io_work(PDEVICE_OBJECT d, PVOID ctx)
{
    /* the routine may free its item; what comes next in that memory must not matter */
    IoFreeWorkItem(*(PIO_WORKITEM *)d->DeviceExtension);
    PVOID p = ExAllocatePoolWithTag(NonPagedPool, 12, 'onwT');
    if (p)
        RtlFillMemory(p, 12, 0xFF);
    if (d == device && d->DriverObject->Type == 4 && d->DriverObject->DriverInit)
        work(ctx);
    if (p)
        ExFreePoolWithTag(p, 'onwT');
}

static int leave_work(PDRIVER_OBJECT drv, int io, int running)
{
    KeInitializeEvent(&started, NotificationEvent, FALSE);
    KeInitializeEvent(&go, NotificationEvent, FALSE);
    held = running;
    if (io) {
        if (!NT_SUCCESS(IoCreateDevice(drv, sizeof(PIO_WORKITEM), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device)))
            return 0;
        PIO_WORKITEM w = IoAllocateWorkItem(device);
        if (!w) {
            IoDeleteDevice(device);
            return 0;
        }
        *(PIO_WORKITEM *)device->DeviceExtension = w;
        IoQueueWorkItem(w, io_work, DelayedWorkQueue, &item);
        IoDeleteDevice(device);         /* the item keeps it */
    } else {
        ExInitializeWorkItem(&item, work, &item);
        ExQueueWorkItem(&item, DelayedWorkQueue);
    }
    work_left = 1;
    if (running) {
        LARGE_INTEGER t;
        t.QuadPart = -2000 * 10000;     /* 2 s */
        return KeWaitForSingleObject(&started, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS;
    }
    return 1;
}

/* STATUS_NO_SUCH_DEVICE from a fresh load, STATUS_DATA_ERROR from an old
 * one, STATUS_DEVICE_BUSY from an old one whose work item is not over */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    const WCHAR *end = path->Buffer + path->Length / 2;
    if (TwThere() != 1 || ran++) {
        if (!work_left)
            return STATUS_DATA_ERROR;
        KeSetEvent(&go, IO_NO_INCREMENT, FALSE);
        return STATUS_DEVICE_BUSY;
    }
    if (end[-1] == 'T') {
        LARGE_INTEGER due;
        due.QuadPart = -20 * 10000;             /* 20 ms */
        KeInitializeTimer(&timer);
        KeInitializeDpc(&dpc, late, NULL);
        KeSetTimer(&timer, due, &dpc);
    } else if ((end[-1] == 'Q' || end[-1] == 'R') && !leave_work(drv, end[-2] == 'O', end[-1] == 'R')) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_NO_SUCH_DEVICE;
}
