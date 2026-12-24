/* TESTWDM.SYS - a WDM test driver for QEMU's "edu" PCI device (1234:11E8,
 * -device edu), installed by TESTWDM.INF the way Windows 98 installs WDM
 * drivers (DevLoader=*NTKERN, NTMPDriver). It checks what NTOSKRNL gives
 * a driver: DriverEntry with its registry key, AddDevice and the device
 * stack, START_DEVICE with the device's memory and interrupt, the ISR and
 * its DPC, a timer, a system thread, a work item, a DMA common buffer the
 * device reads and writes, and the requests of WDMTEST.EXE (buffered,
 * direct and neither I/O, reads and writes). It writes "TESTWDM: ..." to
 * the kernel log; WDMTEST asks for the results.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>
#include "testwdm.h"

int __cdecl _snwprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...);   /* NTOSKRNL's C library */

#define EDU_IDENT 0x00
#define EDU_LIVE 0x04
#define EDU_FACT 0x08
#define EDU_STATUS 0x20
#define EDU_ISR 0x24
#define EDU_RAISE 0x60
#define EDU_ACK 0x64
#define EDU_DMA_SRC 0x80
#define EDU_DMA_DST 0x88
#define EDU_DMA_CNT 0x90
#define EDU_DMA_CMD 0x98
#define EDU_BUF 0x40000

struct ext {
    DEVICE_OBJECT *self, *lower, *pdo;
    volatile ULONG *regs;
    PKINTERRUPT intr;
    KDPC dpc;
    KEVENT irq_event;
    ULONG last_status;
    PDMA_ADAPTER dma;
    PVOID common;
    PHYSICAL_ADDRESS common_pa;
    UCHAR stored[64];
    ULONG nstored;
    UNICODE_STRING iface;
};

static struct tw_results res;
static ULONG reg_value;

static void pass(ULONG bit, const char *what)
{
    res.passed |= bit;
    DbgPrint("TESTWDM: %s: ok\n", what);
}

static void fail(ULONG bit, const char *what)
{
    res.failed |= bit;
    DbgPrint("TESTWDM: %s: FAILED\n", what);
}

static ULONG rd(struct ext *e, ULONG off) { return READ_REGISTER_ULONG((PULONG)((PUCHAR)e->regs + off)); }
static void wr(struct ext *e, ULONG off, ULONG v) { WRITE_REGISTER_ULONG((PULONG)((PUCHAR)e->regs + off), v); }

static void sleep_ms(ULONG ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

static NTSTATUS wait_ms(PKEVENT e, ULONG ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)ms * 10000;
    return KeWaitForSingleObject(e, Executive, KernelMode, FALSE, &t);
}

/* ------------------------------------------------------- interrupt */

static BOOLEAN NTAPI isr(PKINTERRUPT i, PVOID ctx)
{
    struct ext *e = ctx;
    ULONG st = rd(e, EDU_ISR);
    if (!st)
        return FALSE;
    wr(e, EDU_ACK, st);
    e->last_status = st;
    res.interrupts++;
    KeInsertQueueDpc(&e->dpc, (PVOID)st, NULL);
    return TRUE;
}

static VOID NTAPI isr_dpc(PKDPC d, PVOID ctx, PVOID a, PVOID b)
{
    struct ext *e = ctx;
    if (KeGetCurrentIrql() == DISPATCH_LEVEL)
        KeSetEvent(&e->irq_event, IO_NO_INCREMENT, FALSE);
}

/* -------------------------------------- timer, thread, work item */

static KEVENT timer_event, thread_go, thread_done, work_event;
static KTIMER timer;
static KDPC timer_dpc;
static LONG thread_count;

static VOID NTAPI timer_fn(PKDPC d, PVOID ctx, PVOID a, PVOID b) { KeSetEvent(&timer_event, IO_NO_INCREMENT, FALSE); }

static VOID NTAPI thread_fn(PVOID ctx)
{
    if (NT_SUCCESS(KeWaitForSingleObject(&thread_go, Executive, KernelMode, FALSE, NULL)))
        InterlockedIncrement(&thread_count);
    sleep_ms(20);
    InterlockedIncrement(&thread_count);
    KeSetEvent(&thread_done, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID NTAPI work_fn(PDEVICE_OBJECT d, PVOID ctx)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL && d == ctx)
        KeSetEvent(&work_event, IO_NO_INCREMENT, FALSE);
}

static void test_kernel(struct ext *e)
{
    KeInitializeEvent(&timer_event, NotificationEvent, FALSE);
    KeInitializeTimer(&timer);
    KeInitializeDpc(&timer_dpc, timer_fn, NULL);
    LARGE_INTEGER due;
    due.QuadPart = -50 * 10000;
    LARGE_INTEGER t0, t1;
    KeQuerySystemTime(&t0);
    KeSetTimer(&timer, due, &timer_dpc);
    NTSTATUS s = wait_ms(&timer_event, 2000);
    KeQuerySystemTime(&t1);
    if (s == STATUS_SUCCESS && t1.QuadPart - t0.QuadPart >= 40 * 10000)
        pass(TW_TIMER, "timer");
    else
        fail(TW_TIMER, "timer");

    KeInitializeEvent(&thread_go, SynchronizationEvent, FALSE);
    KeInitializeEvent(&thread_done, NotificationEvent, FALSE);
    HANDLE th;
    s = PsCreateSystemThread(&th, THREAD_ALL_ACCESS, NULL, NULL, NULL, thread_fn, NULL);
    if (NT_SUCCESS(s)) {
        PVOID obj = NULL;
        ObReferenceObjectByHandle(th, SYNCHRONIZE, NULL, KernelMode, &obj, NULL);
        ZwClose(th);
        KeSetEvent(&thread_go, IO_NO_INCREMENT, FALSE);
        s = wait_ms(&thread_done, 2000);
        if (obj) {
            NTSTATUS s2 = KeWaitForSingleObject(obj, Executive, KernelMode, FALSE, NULL);  /* the thread ends */
            ObDereferenceObject(obj);
            if (s2 != STATUS_SUCCESS)
                s = s2;
        }
    }
    if (s == STATUS_SUCCESS && thread_count == 2)
        pass(TW_THREAD, "system thread");
    else
        fail(TW_THREAD, "system thread");

    KeInitializeEvent(&work_event, NotificationEvent, FALSE);
    PIO_WORKITEM w = IoAllocateWorkItem(e->self);
    if (w) {
        IoQueueWorkItem(w, work_fn, DelayedWorkQueue, e->self);
        s = wait_ms(&work_event, 2000);
        IoFreeWorkItem(w);
    }
    if (w && s == STATUS_SUCCESS)
        pass(TW_WORK, "work item");
    else
        fail(TW_WORK, "work item");
}

/* ------------------------------------------------------------ edu */

static ULONG factorial(struct ext *e, ULONG n)
{
    wr(e, EDU_FACT, n);
    for (int i = 0; i < 1000 && (rd(e, EDU_STATUS) & 1); i++)
        KeStallExecutionProcessor(10);
    return rd(e, EDU_FACT);
}

/* the device's DMA engine: from (or to) RAM at pa, 4 KiB, with an interrupt */
static int edu_dma(struct ext *e, ULONG pa, int to_ram)
{
    KeClearEvent(&e->irq_event);
    wr(e, EDU_DMA_SRC, to_ram ? EDU_BUF : pa);
    wr(e, EDU_DMA_SRC + 4, 0);
    wr(e, EDU_DMA_DST, to_ram ? pa : EDU_BUF);
    wr(e, EDU_DMA_DST + 4, 0);
    wr(e, EDU_DMA_CNT, 4096);
    wr(e, EDU_DMA_CNT + 4, 0);
    wr(e, EDU_DMA_CMD, 1 | (to_ram ? 2 : 0) | 4);
    if (wait_ms(&e->irq_event, 3000) != STATUS_SUCCESS) {
        DbgPrint("TESTWDM: DMA %s %x: no interrupt\n", to_ram ? "to" : "from", pa);
        return 0;
    }
    if (e->last_status != 0x100 || (rd(e, EDU_DMA_CMD) & 1)) {
        DbgPrint("TESTWDM: DMA %s %x: status %x, command %x\n", to_ram ? "to" : "from", pa, e->last_status,
                 rd(e, EDU_DMA_CMD));
        return 0;
    }
    return 1;
}

static int test_dma(struct ext *e)
{
    PUCHAR b = e->common;
    for (int i = 0; i < 4096; i++)
        b[i] = (UCHAR)(i * 7 + 3);
    if (!edu_dma(e, e->common_pa.LowPart, 0))
        return 0;
    RtlZeroMemory(b, 4096);
    if (!edu_dma(e, e->common_pa.LowPart, 1))
        return 0;
    for (int i = 0; i < 4096; i++)
        if (b[i] != (UCHAR)(i * 7 + 3)) {
            DbgPrint("TESTWDM: DMA byte %d is %x\n", i, b[i]);
            return 0;
        }
    return 1;
}

static NTSTATUS start(struct ext *e, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST tr)
{
    if (!tr || tr->Count != 1)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    PCM_PARTIAL_RESOURCE_LIST l = &tr->List[0].PartialResourceList;
    PHYSICAL_ADDRESS mem = { 0 };
    ULONG memlen = 0, vector = 0, affinity = 0, mode = 0;
    KIRQL irql = 0;
    for (ULONG i = 0; i < l->Count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &l->PartialDescriptors[i];
        if (d->Type == CmResourceTypeMemory && !memlen) {
            mem = d->u.Memory.Start;
            memlen = d->u.Memory.Length;
        } else if (d->Type == CmResourceTypeInterrupt) {
            vector = d->u.Interrupt.Vector;
            irql = (KIRQL)d->u.Interrupt.Level;
            affinity = (ULONG)d->u.Interrupt.Affinity;
            mode = d->Flags & CM_RESOURCE_INTERRUPT_LATCHED ? Latched : LevelSensitive;
        }
    }
    DbgPrint("TESTWDM: memory %x (%x bytes), vector %x, IRQL %u\n", mem.LowPart, memlen, vector, irql);
    if (!memlen || !vector)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    pass(TW_START, "resources");
    e->regs = MmMapIoSpace(mem, memlen < 0x100000 ? memlen : 0x100000, MmNonCached);
    if (!e->regs)
        return STATUS_INSUFFICIENT_RESOURCES;
    res.ident = rd(e, EDU_IDENT);
    wr(e, EDU_LIVE, 0x12345678);
    ULONG live = rd(e, EDU_LIVE);
    ULONG f = factorial(e, 6);
    if ((res.ident & 0xFF) == 0xED && live == ~0x12345678u && f == 720)
        pass(TW_REGS, "registers");
    else
        fail(TW_REGS, "registers");

    KeInitializeDpc(&e->dpc, isr_dpc, e);
    KeInitializeEvent(&e->irq_event, NotificationEvent, FALSE);
    NTSTATUS s = IoConnectInterrupt(&e->intr, isr, e, NULL, vector, irql, irql, (KINTERRUPT_MODE)mode, TRUE,
                                    affinity, FALSE);
    if (!NT_SUCCESS(s)) {
        fail(TW_IRQ, "IoConnectInterrupt");
        return s;
    }
    wr(e, EDU_RAISE, 0x55);
    if (wait_ms(&e->irq_event, 2000) == STATUS_SUCCESS && e->last_status == 0x55)
        pass(TW_IRQ, "interrupt and DPC");
    else
        fail(TW_IRQ, "interrupt and DPC");

    DEVICE_DESCRIPTION dd;
    RtlZeroMemory(&dd, sizeof dd);
    dd.Version = DEVICE_DESCRIPTION_VERSION;
    dd.Master = TRUE;
    dd.ScatterGather = FALSE;
    dd.Dma32BitAddresses = TRUE;
    dd.InterfaceType = PCIBus;
    dd.MaximumLength = 4096;
    ULONG nregs = 0;
    e->dma = IoGetDmaAdapter(e->pdo, &dd, &nregs);
    if (e->dma)
        e->common = e->dma->DmaOperations->AllocateCommonBuffer(e->dma, 4096, &e->common_pa, FALSE);
    if (e->common && e->common_pa.LowPart < 0x10000000 && test_dma(e))
        pass(TW_DMA, "DMA");
    else
        fail(TW_DMA, "DMA");
    if (!(res.passed & TW_DMA))
        DbgPrint("TESTWDM: adapter %p, %u map registers, common buffer %p at %x\n", e->dma, nregs, e->common,
                 e->common_pa.LowPart);
    test_kernel(e);
    return STATUS_SUCCESS;
}

/* ---------------------------------------------------------- PnP */

static NTSTATUS NTAPI sync_done(PDEVICE_OBJECT d, PIRP irp, PVOID ctx)
{
    KeSetEvent(ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS forward_wait(struct ext *e, PIRP irp)
{
    KEVENT ev;
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, sync_done, &ev, TRUE, TRUE, TRUE);
    NTSTATUS s = IoCallDriver(e->lower, irp);
    if (s == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
        s = irp->IoStatus.Status;
    }
    return s;
}

static NTSTATUS complete(PIRP irp, NTSTATUS s, ULONG_PTR info)
{
    irp->IoStatus.Status = s;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return s;
}

static NTSTATUS NTAPI dispatch_pnp(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (sp->MinorFunction == IRP_MN_START_DEVICE) {
        NTSTATUS s = forward_wait(e, irp);
        if (NT_SUCCESS(s))
            s = start(e, sp->Parameters.StartDevice.AllocatedResources,
                      sp->Parameters.StartDevice.AllocatedResourcesTranslated);
        if (NT_SUCCESS(s) && e->iface.Buffer)
            IoSetDeviceInterfaceState(&e->iface, TRUE);
        return complete(irp, s, 0);
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->lower, irp);
}

static NTSTATUS NTAPI dispatch_power(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->lower, irp);
}

static NTSTATUS NTAPI dispatch_pass(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->lower, irp);
}

/* --------------------------------------------- program requests */

static NTSTATUS NTAPI dispatch_create(PDEVICE_OBJECT d, PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (sp->MajorFunction == IRP_MJ_CREATE)
        res.creates++;
    else if (sp->MajorFunction == IRP_MJ_CLOSE)
        res.closes++;
    return complete(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS NTAPI dispatch_rw(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PUCHAR buf = irp->AssociatedIrp.SystemBuffer;
    ULONG n = sp->Parameters.Read.Length;
    if (sp->MajorFunction == IRP_MJ_WRITE) {
        if (n > sizeof e->stored)
            n = sizeof e->stored;
        RtlCopyMemory(e->stored, buf, n);
        e->nstored = n;
        return complete(irp, STATUS_SUCCESS, n);
    }
    if (n > e->nstored)
        n = e->nstored;
    for (ULONG i = 0; i < n; i++)
        buf[i] = (UCHAR)(e->stored[i] ^ 0xFF);      /* read back inverted */
    return complete(irp, STATUS_SUCCESS, n);
}

static NTSTATUS NTAPI dispatch_ioctl(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    ULONG nin = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG nout = sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID sys = irp->AssociatedIrp.SystemBuffer;
    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_TW_RESULTS:
        if (nout < sizeof res)
            return complete(irp, STATUS_BUFFER_TOO_SMALL, 0);
        RtlCopyMemory(sys, &res, sizeof res);
        return complete(irp, STATUS_SUCCESS, sizeof res);
    case IOCTL_TW_FACTORIAL:
        if (nin < 4 || nout < 4 || !e->regs)
            return complete(irp, STATUS_INVALID_PARAMETER, 0);
        *(PULONG)sys = factorial(e, *(PULONG)sys);
        return complete(irp, STATUS_SUCCESS, 4);
    case IOCTL_TW_PATTERN: {
        if (nin < 4 || !irp->MdlAddress)
            return complete(irp, STATUS_INVALID_PARAMETER, 0);
        ULONG seed = *(PULONG)sys;
        PUCHAR out = MmGetSystemAddressForMdlSafe(irp->MdlAddress, NormalPagePriority);
        if (!out || MmGetMdlByteCount(irp->MdlAddress) != nout)
            return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
        /* the pages the MDL lists must be the buffer's */
        PPFN_NUMBER pfn = MmGetMdlPfnArray(irp->MdlAddress);
        if (MmGetPhysicalAddress(out).QuadPart >> 12 != pfn[0])
            return complete(irp, STATUS_DATA_ERROR, 0);
        for (ULONG i = 0; i < nout; i++)
            out[i] = (UCHAR)(seed + i);
        return complete(irp, STATUS_SUCCESS, nout);
    }
    case IOCTL_TW_ECHO: {
        PUCHAR in = sp->Parameters.DeviceIoControl.Type3InputBuffer, out = irp->UserBuffer;
        ULONG n = nin < nout ? nin : nout;
        for (ULONG i = 0; i < n; i++)
            out[i] = in[i];
        return complete(irp, STATUS_SUCCESS, n);
    }
    case IOCTL_TW_DMA:
        return complete(irp, e->common && test_dma(e) ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR, 0);
    }
    return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

/* from kernel mode only: NTKTEST.VXD asks for the PDO, the rest goes down */
static NTSTATUS NTAPI dispatch_internal(PDEVICE_OBJECT d, PIRP irp)
{
    struct ext *e = d->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (sp->Parameters.DeviceIoControl.IoControlCode != IOCTL_TW_INTERNAL_PDO)
        return dispatch_pass(d, irp);
    if (sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(PVOID) || !irp->UserBuffer)
        return complete(irp, STATUS_BUFFER_TOO_SMALL, 0);
    *(PDEVICE_OBJECT *)irp->UserBuffer = e->pdo;
    return complete(irp, STATUS_SUCCESS, sizeof(PVOID));
}

/* ----------------------------------------------------- AddDevice */

static const GUID tw_guid = { 0x5f0c1a4e, 0x93b2, 0x4c71, { 0x8e, 0x2d, 0x1b, 0x6a, 0x40, 0x9c, 0x77, 0x13 } };

static NTSTATUS NTAPI add_device(PDRIVER_OBJECT drv, PDEVICE_OBJECT pdo)
{
    UNICODE_STRING name, link;
    RtlInitUnicodeString(&name, L"\\Device\\TestWdm0");
    RtlInitUnicodeString(&link, L"\\DosDevices\\TESTWDM");
    PDEVICE_OBJECT d;
    NTSTATUS s = IoCreateDevice(drv, sizeof(struct ext), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &d);
    if (!NT_SUCCESS(s))
        return s;
    struct ext *e = d->DeviceExtension;
    RtlZeroMemory(e, sizeof *e);
    e->self = d;
    e->pdo = pdo;
    e->lower = IoAttachDeviceToDeviceStack(d, pdo);
    d->Flags |= DO_BUFFERED_IO | DO_POWER_PAGABLE;
    s = IoCreateSymbolicLink(&link, &name);
    NTSTATUS si = IoRegisterDeviceInterface(pdo, &tw_guid, NULL, &e->iface);
    if (e->lower && NT_SUCCESS(s) && NT_SUCCESS(si) && d->StackSize == e->lower->StackSize + 1)
        pass(TW_ADDDEVICE, "AddDevice");
    else
        fail(TW_ADDDEVICE, "AddDevice");
    d->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT drv) { }

/* TWNO.SYS fails to start and leaves a work item (twno.c): it stays while
 * the item waits (held up here by one of ours) or runs, goes on the next
 * failure after the routine has returned, and is fresh again after that */
static KEVENT hold_in, hold_go;
static VOID NTAPI hold_worker(PVOID ctx)
{
    KeSetEvent(&hold_in, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(&hold_go, Executive, KernelMode, FALSE, NULL);
}

static void test_late_work(PUNICODE_STRING twno)
{
    static const WCHAR *const names[] = {
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWIOQ",
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWEXQ",
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWIOR",
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWEXR",
    };
    static WORK_QUEUE_ITEM hold;
    int good = 1;
    KeInitializeEvent(&hold_in, SynchronizationEvent, FALSE);
    KeInitializeEvent(&hold_go, SynchronizationEvent, FALSE);
    for (int i = 0; i < 4; i++) {
        int waiting = i < 2;
        UNICODE_STRING n;
        RtlInitUnicodeString(&n, names[i]);
        if (waiting) {
            ExInitializeWorkItem(&hold, hold_worker, NULL);
            ExQueueWorkItem(&hold, DelayedWorkQueue);
            good &= wait_ms(&hold_in, 2000) == STATUS_SUCCESS;
        }
        NTSTATUS r[4];
        r[0] = ZwLoadDriver(&n);
        r[1] = ZwLoadDriver(&n);        /* a routine that runs may go on now */
        if (waiting)
            KeSetEvent(&hold_go, IO_NO_INCREMENT, FALSE);
        sleep_ms(50);
        r[2] = ZwLoadDriver(&n);
        r[3] = ZwLoadDriver(twno);
        DbgPrint("TESTWDM: %ws: %x %x %x %x\n", names[i] + 52, r[0], r[1], r[2], r[3]);
        good &= r[0] == STATUS_NO_SUCH_DEVICE && r[1] == STATUS_DEVICE_BUSY && r[2] == STATUS_DATA_ERROR &&
                r[3] == STATUS_NO_SUCH_DEVICE;
    }
    if (good)
        pass(TW_LATEWORK, "work items of a driver that fails to start");
    else
        fail(TW_LATEWORK, "work items of a driver that fails to start");
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    DbgPrint("TESTWDM: DriverEntry, %wZ\n", path);
    /* the processor control region: no frames yet, the thread */
    ULONG ex, th;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(ex));
    __asm__ volatile("movl %%fs:0x124, %0" : "=r"(th));
    if (ex == 0xFFFFFFFF && th == (ULONG)KeGetCurrentThread())
        pass(TW_PCR, "KPCR");
    else {
        fail(TW_PCR, "KPCR");
        DbgPrint("TESTWDM: fs:0 %x, fs:124 %x, thread %p\n", ex, th, KeGetCurrentThread());
    }

    /* the value TESTWDM.INF put in the driver's key, pool and strings */
    RTL_QUERY_REGISTRY_TABLE q[2];
    RtlZeroMemory(q, sizeof q);
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED;
    q[0].Name = L"TestValue";
    q[0].EntryContext = &reg_value;
    NTSTATUS s = RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, path->Buffer, q, NULL, NULL);
    PWCHAR w = ExAllocatePoolWithTag(NonPagedPool, 64, 'tsT');
    UNICODE_STRING a, b;
    int strings = 0;
    if (w) {
        _snwprintf(w, 31, L"value %lu", reg_value);
        RtlInitUnicodeString(&a, w);
        RtlInitUnicodeString(&b, L"VALUE 1234");
        strings = RtlEqualUnicodeString(&a, &b, TRUE);
        ExFreePoolWithTag(w, 'tsT');
    }
    if (NT_SUCCESS(s) && reg_value == 1234 && strings)
        pass(TW_ENTRY, "DriverEntry");
    else
        fail(TW_ENTRY, "DriverEntry");

    /* TWFAIL.SYS imports TWDEP.SYS, which lacks one of the functions: both
     * go again (the log says so), so a second try loads both anew */
    RtlInitUnicodeString(&a, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWFAIL");
    s = ZwLoadDriver(&a);
    if (s == STATUS_DRIVER_UNABLE_TO_LOAD && ZwLoadDriver(&a) == s)
        pass(TW_FAILLOAD, "a driver without its import");
    else
        fail(TW_FAILLOAD, "a driver without its import");

    /* TWNO.SYS's DriverEntry fails: it goes, so the second load is fresh.
     * As TWLEFT it leaves a timer and stays, goes on the next failure once
     * the timer is over, and is fresh again after that */
    RtlInitUnicodeString(&a, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWNO");
    RtlInitUnicodeString(&b, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\TWLEFT");
    NTSTATUS r[5];
    r[0] = ZwLoadDriver(&a);
    r[1] = ZwLoadDriver(&a);
    r[2] = ZwLoadDriver(&b);
    LARGE_INTEGER wait;
    wait.QuadPart = -100 * 10000;       /* 100 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &wait);
    r[3] = ZwLoadDriver(&b);
    r[4] = ZwLoadDriver(&a);
    int good = 1;
    for (int i = 0; i < 5; i++)
        good &= r[i] == (i == 3 ? STATUS_DATA_ERROR : STATUS_NO_SUCH_DEVICE);
    if (good) {
        pass(TW_REFUSE, "a driver that fails to start");
    } else {
        fail(TW_REFUSE, "a driver that fails to start");
        DbgPrint("TESTWDM: %x %x %x %x %x\n", r[0], r[1], r[2], r[3], r[4]);
    }
    test_late_work(&a);

    for (int i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        drv->MajorFunction[i] = dispatch_pass;
    drv->MajorFunction[IRP_MJ_CREATE] = dispatch_create;
    drv->MajorFunction[IRP_MJ_CLOSE] = dispatch_create;
    drv->MajorFunction[IRP_MJ_CLEANUP] = dispatch_create;
    drv->MajorFunction[IRP_MJ_READ] = dispatch_rw;
    drv->MajorFunction[IRP_MJ_WRITE] = dispatch_rw;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatch_ioctl;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatch_internal;
    drv->MajorFunction[IRP_MJ_PNP] = dispatch_pnp;
    drv->MajorFunction[IRP_MJ_POWER] = dispatch_power;
    drv->DriverExtension->AddDevice = add_device;
    drv->DriverUnload = unload;
    return STATUS_SUCCESS;
}
