/* SPDX-License-Identifier: GPL-2.0-or-later
 * What x86 Windows puts in HAL.DLL (docs/WDM.md): port and register
 * access, the processor stall, PCI configuration by slot, bus address
 * translation and the older adapter calls. The code lives in NTOSKRNL;
 * HAL.DLL only forwards its exports here (hal.def). Written from the
 * Windows DDK documentation of these functions. */
#include "ntk.h"

UCHAR NTAPI READ_PORT_UCHAR(PUCHAR p) { UCHAR v; __asm__ volatile("inb %w1, %0" : "=a"(v) : "Nd"((USHORT)(ULONG)p)); return v; }
USHORT NTAPI READ_PORT_USHORT(PUSHORT p) { USHORT v; __asm__ volatile("inw %w1, %0" : "=a"(v) : "Nd"((USHORT)(ULONG)p)); return v; }
ULONG NTAPI READ_PORT_ULONG(PULONG p) { ULONG v; __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"((USHORT)(ULONG)p)); return v; }
VOID NTAPI WRITE_PORT_UCHAR(PUCHAR p, UCHAR v) { __asm__ volatile("outb %0, %w1" :: "a"(v), "Nd"((USHORT)(ULONG)p)); }
VOID NTAPI WRITE_PORT_USHORT(PUSHORT p, USHORT v) { __asm__ volatile("outw %0, %w1" :: "a"(v), "Nd"((USHORT)(ULONG)p)); }
VOID NTAPI WRITE_PORT_ULONG(PULONG p, ULONG v) { __asm__ volatile("outl %0, %w1" :: "a"(v), "Nd"((USHORT)(ULONG)p)); }

VOID NTAPI READ_PORT_BUFFER_UCHAR(PUCHAR p, PUCHAR b, ULONG n) { while (n--) *b++ = READ_PORT_UCHAR(p); }
VOID NTAPI READ_PORT_BUFFER_USHORT(PUSHORT p, PUSHORT b, ULONG n) { while (n--) *b++ = READ_PORT_USHORT(p); }
VOID NTAPI READ_PORT_BUFFER_ULONG(PULONG p, PULONG b, ULONG n) { while (n--) *b++ = READ_PORT_ULONG(p); }
VOID NTAPI WRITE_PORT_BUFFER_UCHAR(PUCHAR p, PUCHAR b, ULONG n) { while (n--) WRITE_PORT_UCHAR(p, *b++); }
VOID NTAPI WRITE_PORT_BUFFER_USHORT(PUSHORT p, PUSHORT b, ULONG n) { while (n--) WRITE_PORT_USHORT(p, *b++); }
VOID NTAPI WRITE_PORT_BUFFER_ULONG(PULONG p, PULONG b, ULONG n) { while (n--) WRITE_PORT_ULONG(p, *b++); }

UCHAR NTAPI READ_REGISTER_UCHARW98(volatile UCHAR *r) { return *r; }
USHORT NTAPI READ_REGISTER_USHORTW98(volatile USHORT *r) { return *r; }
ULONG NTAPI READ_REGISTER_ULONGW98(volatile ULONG *r) { return *r; }
VOID NTAPI WRITE_REGISTER_UCHARW98(volatile UCHAR *r, UCHAR v) { *r = v; __asm__ volatile("lock orl $0, (%%esp)" ::: "memory"); }
VOID NTAPI WRITE_REGISTER_USHORTW98(volatile USHORT *r, USHORT v) { *r = v; __asm__ volatile("lock orl $0, (%%esp)" ::: "memory"); }
VOID NTAPI WRITE_REGISTER_ULONGW98(volatile ULONG *r, ULONG v) { *r = v; __asm__ volatile("lock orl $0, (%%esp)" ::: "memory"); }
VOID NTAPI READ_REGISTER_BUFFER_UCHARW98(volatile UCHAR *r, PUCHAR b, ULONG n) { while (n--) *b++ = *r; }
VOID NTAPI READ_REGISTER_BUFFER_USHORTW98(volatile USHORT *r, PUSHORT b, ULONG n) { while (n--) *b++ = *r; }
VOID NTAPI READ_REGISTER_BUFFER_ULONGW98(volatile ULONG *r, PULONG b, ULONG n) { while (n--) *b++ = *r; }
VOID NTAPI WRITE_REGISTER_BUFFER_UCHARW98(volatile UCHAR *r, PUCHAR b, ULONG n) { while (n--) *r = *b++; }
VOID NTAPI WRITE_REGISTER_BUFFER_USHORTW98(volatile USHORT *r, PUSHORT b, ULONG n) { while (n--) *r = *b++; }
VOID NTAPI WRITE_REGISTER_BUFFER_ULONGW98(volatile ULONG *r, PULONG b, ULONG n) { while (n--) *r = *b++; }

/* a busy wait on the PIT: 1193182 counts a second */
VOID NTAPI KeStallExecutionProcessor(ULONG us)
{
    uint64_t end = kapi->counts() + (uint64_t)us * 1193 / 1000 + 1;
    while (kapi->counts() < end)
        __asm__ volatile("pause");
}

/* -------------------------------------------- PCI by slot number */

static ULONG bus_data(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buf, ULONG off, ULONG len, int write)
{
    if (type != PCIConfiguration || bus > 255)
        return 0;
    PCI_SLOT_NUMBER s;
    s.u.AsULONG = slot;
    ULONG dev = s.u.bits.DeviceNumber, fn = s.u.bits.FunctionNumber;
    if (kapi->pci_read(bus, dev, fn, 0) == 0xFFFFFFFFu) {
        if (!write && len >= 2 && off == 0)
            *(USHORT *)buf = PCI_INVALID_VENDORID;
        return write ? 0 : 2;
    }
    if (off >= 256)
        return 0;
    if (len > 256 - off)
        len = 256 - off;
    UCHAR *b = buf;
    for (ULONG i = 0; i < len; i++) {
        ULONG r = (off + i) & ~3u, sh = ((off + i) & 3) * 8;
        ULONG v = kapi->pci_read(bus, dev, fn, r);
        if (write) {
            v = (v & ~(0xFFu << sh)) | (ULONG)b[i] << sh;
            kapi->pci_write(bus, dev, fn, r, v);
        } else {
            b[i] = (UCHAR)(v >> sh);
        }
    }
    return len;
}

ULONG NTAPI HalGetBusDataByOffset(BUS_DATA_TYPE t, ULONG bus, ULONG slot, PVOID buf, ULONG off, ULONG len)
{
    return bus_data(t, bus, slot, buf, off, len, 0);
}

ULONG NTAPI HalGetBusData(BUS_DATA_TYPE t, ULONG bus, ULONG slot, PVOID buf, ULONG len)
{
    return bus_data(t, bus, slot, buf, 0, len, 0);
}

ULONG NTAPI HalSetBusDataByOffset(BUS_DATA_TYPE t, ULONG bus, ULONG slot, PVOID buf, ULONG off, ULONG len)
{
    return bus_data(t, bus, slot, buf, off, len, 1);
}

ULONG NTAPI HalSetBusData(BUS_DATA_TYPE t, ULONG bus, ULONG slot, PVOID buf, ULONG len)
{
    return bus_data(t, bus, slot, buf, 0, len, 1);
}

BOOLEAN NTAPI HalTranslateBusAddress(INTERFACE_TYPE it, ULONG bus, PHYSICAL_ADDRESS a, PULONG space, PPHYSICAL_ADDRESS out)
{
    (void)it; (void)bus; (void)space;
    *out = a;
    return TRUE;
}

/* the translated vector of an IRQ: the kernel's IDT entry, at the DIRQL
 * x86 Windows gives it */
ULONG NTAPI HalGetInterruptVector(INTERFACE_TYPE it, ULONG bus, ULONG level, ULONG vector, PKIRQL irql, PKAFFINITY aff)
{
    (void)it; (void)bus; (void)vector;
    if (level > 15)
        return 0;
    *irql = (KIRQL)(27 - level);
    *aff = 1;
    return 0x50 + level;
}

PDMA_ADAPTER NTAPI IoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION desc, PULONG nregs);

PADAPTER_OBJECT NTAPI HalGetAdapter(PDEVICE_DESCRIPTION desc, PULONG nregs)
{
    return (PADAPTER_OBJECT)IoGetDmaAdapter(NULL, desc, nregs);
}

PVOID NTAPI HalAllocateCommonBuffer(PADAPTER_OBJECT a, ULONG len, PPHYSICAL_ADDRESS pa, BOOLEAN cached)
{
    PDMA_ADAPTER d = (PDMA_ADAPTER)a;
    return d->DmaOperations->AllocateCommonBuffer(d, len, pa, cached);
}

VOID NTAPI HalFreeCommonBuffer(PADAPTER_OBJECT a, ULONG len, PHYSICAL_ADDRESS pa, PVOID va, BOOLEAN cached)
{
    PDMA_ADAPTER d = (PDMA_ADAPTER)a;
    d->DmaOperations->FreeCommonBuffer(d, len, pa, va, cached);
}

ULONG NTAPI HalReadDmaCounter(PADAPTER_OBJECT a) { (void)a; return 0; }

PHYSICAL_ADDRESS NTAPI IoMapTransfer(PADAPTER_OBJECT a, PMDL mdl, PVOID mrb, PVOID va, PULONG len, BOOLEAN w)
{
    PDMA_ADAPTER d = (PDMA_ADAPTER)a;
    return d->DmaOperations->MapTransfer(d, mdl, mrb, va, len, w);
}

BOOLEAN NTAPI IoFlushAdapterBuffers(PADAPTER_OBJECT a, PMDL mdl, PVOID mrb, PVOID va, ULONG len, BOOLEAN w)
{
    (void)a; (void)mdl; (void)mrb; (void)va; (void)len; (void)w;
    return TRUE;
}

VOID NTAPI IoFreeAdapterChannel(PADAPTER_OBJECT a) { (void)a; }
VOID NTAPI IoFreeMapRegisters(PADAPTER_OBJECT a, PVOID b, ULONG n) { (void)a; (void)b; (void)n; }

NTSTATUS NTAPI IoAllocateAdapterChannel(PADAPTER_OBJECT a, PDEVICE_OBJECT d, ULONG n, PDRIVER_CONTROL fn, PVOID ctx)
{
    PDMA_ADAPTER x = (PDMA_ADAPTER)a;
    return x->DmaOperations->AllocateAdapterChannel(x, d, n, fn, ctx);
}

NTSTATUS NTAPI HalAssignSlotResources(PUNICODE_STRING rp, PUNICODE_STRING cls, PDRIVER_OBJECT drv, PDEVICE_OBJECT dev,
                                      INTERFACE_TYPE it, ULONG bus, ULONG slot, PCM_RESOURCE_LIST *out)
{
    (void)rp; (void)cls; (void)drv; (void)dev; (void)it; (void)bus; (void)slot;
    *out = NULL;
    STUB();
    return STATUS_NOT_SUPPORTED;
}

BOOLEAN NTAPI HalMakeBeep(ULONG freq)
{
    UCHAR v = READ_PORT_UCHAR((PUCHAR)0x61);
    if (!freq) {
        WRITE_PORT_UCHAR((PUCHAR)0x61, v & ~3);
        return TRUE;
    }
    ULONG div = 1193182 / freq;
    WRITE_PORT_UCHAR((PUCHAR)0x43, 0xB6);
    WRITE_PORT_UCHAR((PUCHAR)0x42, (UCHAR)div);
    WRITE_PORT_UCHAR((PUCHAR)0x42, (UCHAR)(div >> 8));
    WRITE_PORT_UCHAR((PUCHAR)0x61, v | 3);
    return TRUE;
}

VOID NTAPI HalReturnToFirmware(ULONG how) { kapi->panic("ntoskrnl: a driver asked to restart (%u)\n", how); }
