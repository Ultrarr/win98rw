/* AC97WDM.SYS - a WDM audio driver for QEMU's AC'97 (Intel 82801AA), the
 * test of PortCls and kernel streaming in the WDM layer (docs/WDM.md). An
 * adapter driver as the Windows DDK describes one: PcInitializeAdapterDriver
 * and PcAddAdapterDevice, then a WaveCyclic port with this miniport in it,
 * registered as the subdevice "Wave". The miniport plays and records
 * 16-bit stereo at 48 kHz through cyclic buffers: the controller's PCM out
 * and PCM in engines each walk 32 buffer descriptors, one per notification
 * period, and interrupt at the end of each, where the miniport asks the
 * port's service group to copy the next data in (or out).
 *
 * Written from the Windows DDK documentation of the PortCls interfaces,
 * Intel's ICH data sheets and the AC'97 2.3 specification (the same as
 * w32/winmm/ac97.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#define PC_NO_IMPORTS
#include <ntddk.h>
#include <portcls.h>
#include <ksmedia.h>

extern "C" ULONG __cdecl DbgPrint(PCSTR, ...);
#define LOG(...) DbgPrint("AC97WDM: " __VA_ARGS__)

/* bus master registers (NABM): a box (PCM in at 0, PCM out at 10h)
 * and its registers, and global control */
#define PI_BOX 0x00
#define PO_BOX 0x10
#define X_BDBAR 0x0
#define X_CIV 0x4
#define X_LVI 0x5
#define X_SR 0x6
#define X_PICB 0x8
#define X_CR 0xB
#define GLOB_CNT 0x2C
#define GLOB_STA 0x30
#define SR_LVBCI 4
#define SR_BCIS 8
#define SR_FIFOE 16
#define CR_RUN 1
#define CR_RESET 2
#define CR_IOCE 16

#define RATE 48000
#define NDESC 32

void *operator new(size_t n)
{
    void *p = ExAllocatePoolWithTag(NonPagedPool, n, '79CA');
    if (p)
        RtlZeroMemory(p, n);
    return p;
}
void operator delete(void *p) { if (p) ExFreePool(p); }
void operator delete(void *p, size_t) { if (p) ExFreePool(p); }
extern "C" void __cxa_pure_virtual(void) { for (;;) ; }

/* ---------------------------------------------------- the filter */

static KSDATARANGE_AUDIO range = {
    { sizeof(KSDATARANGE_AUDIO), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
      STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) },
    2, 16, 16, RATE, RATE,
};
static PKSDATARANGE ranges[] = { PKSDATARANGE(&range) };

static KSDATARANGE bridge = {
    sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
    STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE),
};
static PKSDATARANGE bridges[] = { &bridge };

/* pin 0: the stream a program writes, pin 1: the analog output it goes
 * to; pin 2: the microphone, pin 3: the stream a program reads */
static PCPIN_DESCRIPTOR pins[4];
static PCCONNECTION_DESCRIPTOR connections[] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 },
                                                 { PCFILTER_NODE, 2, PCFILTER_NODE, 3 } };
static GUID categories[2];
static PCFILTER_DESCRIPTOR filter;

static void describe(void)
{
    KSPIN_DESCRIPTOR *k = &pins[0].KsPinDescriptor;
    pins[0].MaxGlobalInstanceCount = 1;
    pins[0].MaxFilterInstanceCount = 1;
    k->DataRangesCount = 1;
    k->DataRanges = ranges;
    k->DataFlow = KSPIN_DATAFLOW_IN;
    k->Communication = KSPIN_COMMUNICATION_SINK;
    k->Category = &KSCATEGORY_AUDIO;
    k = &pins[1].KsPinDescriptor;
    k->DataRangesCount = 1;
    k->DataRanges = bridges;
    k->DataFlow = KSPIN_DATAFLOW_OUT;
    k->Communication = KSPIN_COMMUNICATION_NONE;
    k->Category = &KSNODETYPE_SPEAKER;
    k = &pins[2].KsPinDescriptor;
    k->DataRangesCount = 1;
    k->DataRanges = bridges;
    k->DataFlow = KSPIN_DATAFLOW_IN;
    k->Communication = KSPIN_COMMUNICATION_NONE;
    k->Category = &KSNODETYPE_MICROPHONE;
    pins[3].MaxGlobalInstanceCount = 1;
    pins[3].MaxFilterInstanceCount = 1;
    k = &pins[3].KsPinDescriptor;
    k->DataRangesCount = 1;
    k->DataRanges = ranges;
    k->DataFlow = KSPIN_DATAFLOW_OUT;
    k->Communication = KSPIN_COMMUNICATION_SINK;
    k->Category = &KSCATEGORY_AUDIO;
    categories[0] = KSCATEGORY_AUDIO;
    categories[1] = KSCATEGORY_RENDER;
    filter.Version = 0;
    filter.PinSize = sizeof(PCPIN_DESCRIPTOR);
    filter.PinCount = 4;
    filter.Pins = pins;
    filter.ConnectionCount = 2;
    filter.Connections = connections;
    filter.CategoryCount = 2;
    filter.Categories = categories;
}

/* ---------------------------------------------------- the miniport */

class Stream;

class Miniport final : public IMiniportWaveCyclic {
public:
    LONG refs = 1;
    PPORTWAVECYCLIC port = NULL;
    PINTERRUPTSYNC isync = NULL;
    PSERVICEGROUP group = NULL;
    Stream *streams[2] = { NULL, NULL };    /* playing, recording */
    ULONG nam = 0, nabm = 0;

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out);
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release();
    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = &filter; return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG)
    {
        return STATUS_NOT_IMPLEMENTED;  /* the port's own intersection */
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN adapter, PRESOURCELIST res, PPORTWAVECYCLIC port_);
    STDMETHODIMP_(NTSTATUS) NewStream(PMINIPORTWAVECYCLICSTREAM *out, PUNKNOWN outer, POOL_TYPE pool, ULONG pin,
                                      BOOLEAN capture, PKSDATAFORMAT format, PDMACHANNEL *dma,
                                      PSERVICEGROUP *group_);

    UCHAR rb(ULONG r) { return READ_PORT_UCHAR(PUCHAR(nabm + r)); }
    USHORT rw(ULONG r) { return READ_PORT_USHORT(PUSHORT(nabm + r)); }
    void wb(ULONG r, UCHAR v) { WRITE_PORT_UCHAR(PUCHAR(nabm + r), v); }
    void ww(ULONG r, USHORT v) { WRITE_PORT_USHORT(PUSHORT(nabm + r), v); }
    void wl(ULONG r, ULONG v) { WRITE_PORT_ULONG(PULONG(nabm + r), v); }
    void codec(ULONG r, USHORT v) { WRITE_PORT_USHORT(PUSHORT(nam + r), v); }
};

class Stream final : public IMiniportWaveCyclicStream {
public:
    LONG refs = 1;
    Miniport *mp;
    BOOLEAN capture = FALSE;
    ULONG box = PO_BOX;
    PDMACHANNEL dma = NULL;
    ULONG *bdl = NULL;                  /* NDESC descriptors after the ring */
    ULONG chunk = 0, ring = 0;
    KSSTATE state = KSSTATE_STOP;

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniportWaveCyclicStream)) {
            *out = PVOID(PMINIPORTWAVECYCLICSTREAM(this));
            AddRef();
            return STATUS_SUCCESS;
        }
        *out = NULL;
        return STATUS_INVALID_PARAMETER;
    }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release()
    {
        LONG n = InterlockedDecrement(&refs);
        if (!n) {
            SetState(KSSTATE_STOP);
            mp->streams[capture] = NULL;
            if (dma) {
                dma->FreeBuffer();
                dma->Release();
            }
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) SetFormat(PKSDATAFORMAT f)
    {
        PWAVEFORMATEX w = &PKSDATAFORMAT_WAVEFORMATEX(f)->WaveFormatEx;
        return w->nChannels == 2 && w->wBitsPerSample == 16 && w->nSamplesPerSec == RATE ? STATUS_SUCCESS
                                                                                          : STATUS_INVALID_PARAMETER;
    }
    /* one descriptor per period; the ring is the 32 of them. The frame
     * the port is told is 8 periods: ReactOS's PortCls copies at most one
     * frame per service, and an emulator may finish several descriptors
     * between two interrupts (QEMU's audio timer runs every 10-40 ms) */
    STDMETHODIMP_(ULONG) SetNotificationFreq(ULONG ms, PULONG frame)
    {
        *frame = chunk * 8;
        return ms;
    }
    STDMETHODIMP_(NTSTATUS) SetState(KSSTATE s);
    STDMETHODIMP_(NTSTATUS) GetPosition(PULONG pos)
    {
        ULONG civ, picb;
        for (int i = 0; i < 3; i++) {
            civ = mp->rb(box + X_CIV) & 31;
            picb = mp->rw(box + X_PICB);
            if ((mp->rb(box + X_CIV) & 31) == civ)
                break;
        }
        ULONG left = picb * 2 > chunk ? chunk : picb * 2;
        *pos = state == KSSTATE_RUN ? civ * chunk + (chunk - left) : 0;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) NormalizePhysicalPosition(PLONGLONG p)
    {
        *p = *p * 10000000 / (RATE * 4);    /* bytes to 100 ns units */
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(void) Silence(PVOID b, ULONG n) { RtlZeroMemory(b, n); }
};

STDMETHODIMP Miniport::QueryInterface(REFIID iid, PVOID *out)
{
    if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniport) ||
        IsEqualGUIDAligned(iid, IID_IMiniportWaveCyclic)) {
        *out = PVOID(PMINIPORTWAVECYCLIC(this));
        AddRef();
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_INVALID_PARAMETER;
}

STDMETHODIMP_(ULONG) Miniport::Release()
{
    LONG n = InterlockedDecrement(&refs);
    if (!n) {
        if (isync) {
            isync->Disconnect();
            isync->Release();
        }
        if (group)
            group->Release();
        if (port)
            port->Release();
        delete this;
    }
    return n;
}

/* the end of a descriptor in either box: the next one stays valid, and
 * the port is told */
static NTSTATUS NTAPI isr(PINTERRUPTSYNC sync, PVOID ctx)
{
    Miniport *mp = (Miniport *)ctx;
    BOOLEAN ours = FALSE;
    for (ULONG box = 0; box <= PO_BOX; box += PO_BOX) {
        USHORT sr = mp->rw(box + X_SR);
        if (!(sr & (SR_LVBCI | SR_BCIS | SR_FIFOE)))
            continue;
        mp->ww(box + X_SR, sr & (SR_LVBCI | SR_BCIS | SR_FIFOE));
        mp->wb(box + X_LVI, UCHAR((mp->rb(box + X_CIV) - 1) & 31));
        ours = TRUE;
    }
    if (!ours)
        return STATUS_UNSUCCESSFUL;     /* not ours */
    if ((mp->streams[0] || mp->streams[1]) && mp->group)
        mp->port->Notify(mp->group);
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) Miniport::Init(PUNKNOWN adapter, PRESOURCELIST res, PPORTWAVECYCLIC port_)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR p0 = res->FindTranslatedPort(0), p1 = res->FindTranslatedPort(1);
    if (!p0 || !p1)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    nam = p0->u.Port.Start.LowPart;
    nabm = p1->u.Port.Start.LowPart;
    port = port_;
    port->AddRef();
    /* the AC-link out of cold reset, the primary codec ready */
    ULONG g = READ_PORT_ULONG(PULONG(nabm + GLOB_CNT));
    WRITE_PORT_ULONG(PULONG(nabm + GLOB_CNT), (g & ~0x00300009u) | 2);
    for (int i = 0; i < 600 && !(READ_PORT_ULONG(PULONG(nabm + GLOB_STA)) & 0x100); i++)
        KeStallExecutionProcessor(1000);
    codec(0x00, 0);                     /* codec reset */
    KeStallExecutionProcessor(2000);
    codec(0x26, 0);                     /* power up */
    codec(0x02, 0);                     /* master 0 dB */
    codec(0x18, 0x0808);                /* PCM out 0 dB */
    codec(0x1A, 0);                     /* record select: the microphone */
    codec(0x1C, 0x0808);                /* record gain +12 dB (QEMU: 0 is silence) */
    codec(0x0E, 0x0008);                /* microphone on, 0 dB */
    LOG("NAM %x, NABM %x, codec %04x%04x\n", nam, nabm, READ_PORT_USHORT(PUSHORT(nam + 0x7C)),
        READ_PORT_USHORT(PUSHORT(nam + 0x7E)));
    NTSTATUS s = PcNewServiceGroup(&group, NULL);
    if (NT_SUCCESS(s))
        s = PcNewInterruptSync(&isync, NULL, res, 0, InterruptSyncModeNormal);
    if (NT_SUCCESS(s))
        s = isync->RegisterServiceRoutine(isr, this, FALSE);
    if (NT_SUCCESS(s))
        s = isync->Connect();
    return s;
}

STDMETHODIMP_(NTSTATUS) Miniport::NewStream(PMINIPORTWAVECYCLICSTREAM *out, PUNKNOWN outer, POOL_TYPE pool, ULONG pin,
                                            BOOLEAN capture, PKSDATAFORMAT format, PDMACHANNEL *dma_,
                                            PSERVICEGROUP *group_)
{
    if ((capture ? pin != 3 : pin != 0) || streams[capture != 0])
        return STATUS_INVALID_DEVICE_REQUEST;
    Stream *st = new Stream;
    if (!st)
        return STATUS_INSUFFICIENT_RESOURCES;
    st->mp = this;
    st->capture = capture != 0;
    st->box = capture ? PI_BOX : PO_BOX;
    NTSTATUS s = st->SetFormat(format);
    st->chunk = RATE * 4 / 100;         /* 10 ms */
    st->ring = st->chunk * NDESC;
    if (NT_SUCCESS(s))
        s = port->NewMasterDmaChannel(&st->dma, NULL, NULL, st->ring + NDESC * 8, TRUE, FALSE, Width32Bits,
                                      MaximumDmaSpeed);
    if (NT_SUCCESS(s))
        s = st->dma->AllocateBuffer(st->ring + NDESC * 8, NULL);
    if (!NT_SUCCESS(s)) {
        if (st->dma)
            st->dma->Release();
        delete st;
        return s;
    }
    st->dma->SetBufferSize(st->ring);   /* the port sees the ring only */
    ULONG phys = st->dma->PhysicalAddress().LowPart;
    st->bdl = (ULONG *)((PUCHAR)st->dma->SystemAddress() + st->ring);
    for (ULONG i = 0; i < NDESC; i++) {
        st->bdl[i * 2] = phys + i * st->chunk;
        st->bdl[i * 2 + 1] = 0x80000000u | (st->chunk / 2);  /* interrupt on completion; samples */
    }
    RtlZeroMemory(st->dma->SystemAddress(), st->ring);
    streams[st->capture] = st;
    *out = st;
    *dma_ = st->dma;
    st->dma->AddRef();
    *group_ = group;
    group->AddRef();
    LOG("%s stream: %u bytes in %u descriptors\n", capture ? "recording" : "playing", st->ring, NDESC);
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) Stream::SetState(KSSTATE s)
{
    if (s == state)
        return STATUS_SUCCESS;
    if (state == KSSTATE_STOP) {        /* leaving STOP: the box gets the ring from its start */
        mp->wb(box + X_CR, 0);
        mp->wb(box + X_CR, CR_RESET);
        for (int i = 0; i < 1000 && (mp->rb(box + X_CR) & CR_RESET); i++)
            KeStallExecutionProcessor(1);
        mp->wl(box + X_BDBAR, dma->PhysicalAddress().LowPart + ring);
        mp->wb(box + X_LVI, UCHAR((mp->rb(box + X_CIV) - 1) & 31));
        mp->ww(box + X_SR, SR_LVBCI | SR_BCIS | SR_FIFOE);
    }
    if (s == KSSTATE_RUN)
        mp->wb(box + X_CR, CR_RUN | CR_IOCE);
    else if (state == KSSTATE_RUN)
        mp->wb(box + X_CR, 0);
    if (s == KSSTATE_STOP)
        mp->wb(box + X_CR, CR_RESET);
    state = s;
    return STATUS_SUCCESS;
}

/* ---------------------------------------------------- the adapter */

static NTSTATUS NTAPI start_device(PDEVICE_OBJECT dev, PIRP irp, PRESOURCELIST res)
{
    PPORT port = NULL;
    NTSTATUS s = PcNewPort(&port, CLSID_PortWaveCyclic);
    if (!NT_SUCCESS(s))
        return s;
    Miniport *mp = new Miniport;
    if (!mp) {
        port->Release();
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    s = port->Init(dev, irp, PUNKNOWN(PMINIPORTWAVECYCLIC(mp)), NULL, res);
    if (NT_SUCCESS(s))
        s = PcRegisterSubdevice(dev, (PWCHAR)L"Wave", port);
    LOG("start: %x\n", s);
    mp->Release();
    port->Release();
    return s;
}

static NTSTATUS NTAPI add_device(PDRIVER_OBJECT drv, PDEVICE_OBJECT pdo)
{
    return PcAddAdapterDevice(drv, pdo, start_device, 1, 0);
}

extern "C" NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    describe();
    LOG("DriverEntry\n");
    return PcInitializeAdapterDriver(drv, path, (PDRIVER_ADD_DEVICE)add_device);
}
