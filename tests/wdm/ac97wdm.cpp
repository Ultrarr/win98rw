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
 * A Topology port with a second miniport describes the codec's mixer
 * (the subdevice "Topology"): wave, CD and line in, each through a
 * volume and a mute node, into a sum, then the master volume and mute
 * to the speakers; the microphone through the record gain to the
 * recording. Physical connections tie its wave input to the wave
 * filter's analog output and its recording output to the wave filter's
 * microphone input. The nodes answer KSPROPERTY_AUDIO_VOLUMELEVEL and
 * KSPROPERTY_AUDIO_MUTE from the codec's registers.
 *
 * Like the ISA chips' WDM drivers, it also has the FM synthesizer at 388h
 * (QEMU's AdLib) as a MIDI subdevice "FMSynth": a MIDI port with PortCls's
 * own FM synthesizer miniport (PcNewMiniport), given the ports in a
 * resource list of its own. Without the chip the subdevice is left out.
 *
 * The subdevice "DMusLoop" is a DirectMusic port with a miniport of its
 * own that needs no hardware (dmloop.cpp): the test of PortCls's
 * IMiniportDMus path, its events and their times. "PciLoop" is its
 * counterpart for WavePci pins (pciloop.cpp).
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

#include "dmloop.cpp"
#include "pciloop.cpp"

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

static ULONG codec_base;                /* NAM: the topology miniport's codec registers */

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
    nam = codec_base = p0->u.Port.Start.LowPart;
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


/* ---------------------------------------------------- the topology */

/* filter pins */
enum { T_WAVE, T_CD, T_LINE, T_MIC, T_SPEAKER, T_REC, T_PINS };
/* nodes */
enum { N_WAVE_VOL, N_WAVE_MUTE, N_CD_VOL, N_CD_MUTE, N_LINE_VOL, N_LINE_MUTE, N_SUM, N_MASTER_VOL, N_MASTER_MUTE,
       N_REC_VOL, N_NODES };

/* each volume node: its codec register, the kind of field (attenuation
 * from 0 dB, gain around 0 dB, or record gain from 0 dB), in 1.5 dB steps */
enum { ATT, GAIN, RGAIN };
static const struct { USHORT reg; UCHAR kind; } vols[N_NODES] = {
    { 0x18, GAIN }, { 0x18, GAIN }, { 0x12, GAIN }, { 0x12, GAIN }, { 0x10, GAIN }, { 0x10, GAIN }, { 0, 0 },
    { 0x02, ATT }, { 0x02, ATT }, { 0x1C, RGAIN },
};
#define DB(x) LONG((x) * 65536)
#define STEP DB(1.5)

static LONG db_min(int k) { return k == ATT ? -31 * STEP : k == GAIN ? -23 * STEP : 0; }
static LONG db_max(int k) { return k == RGAIN ? 15 * STEP : 0; }

static USHORT codec_rd(ULONG r) { return READ_PORT_USHORT(PUSHORT(codec_base + r)); }
static void codec_wr(ULONG r, USHORT v)
{
    WRITE_PORT_USHORT(PUSHORT(codec_base + r), v);
    LOG("codec %02x = %04x\n", r, v);
}

/* a channel's field: 5 bits at 8 (left) or 0 (right), 4 bits for the record gain */
static LONG field_db(USHORT v, int k, ULONG ch)
{
    ULONG f = (v >> (ch ? 0 : 8)) & (k == RGAIN ? 15 : 31);
    return k == ATT ? -LONG(f) * STEP : k == GAIN ? (8 - LONG(f)) * STEP : LONG(f) * STEP;
}

static USHORT with_db(USHORT v, int k, ULONG ch, LONG db)
{
    if (db < db_min(k))
        db = db_min(k);
    if (db > db_max(k))
        db = db_max(k);
    LONG steps = (db >= 0 ? db + STEP / 2 : db - STEP / 2) / STEP;
    ULONG f = k == ATT ? -steps : k == GAIN ? 8 - steps : steps;
    ULONG sh = ch ? 0 : 8, m = (k == RGAIN ? 15u : 31u) << sh;
    return USHORT((v & ~m) | (f << sh));
}

static NTSTATUS NTAPI node_prop(PPCPROPERTY_REQUEST r)
{
    ULONG n = r->Node;
    if (n >= N_NODES || n == N_SUM)
        return STATUS_INVALID_PARAMETER;
    int vol = r->PropertyItem->Id == KSPROPERTY_AUDIO_VOLUMELEVEL;
    BOOL is_mute = n == N_WAVE_MUTE || n == N_CD_MUTE || n == N_LINE_MUTE || n == N_MASTER_MUTE;
    if (vol == is_mute)
        return STATUS_INVALID_PARAMETER;
    int k = vols[n].kind;
    if (r->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        if (r->ValueSize >= sizeof(ULONG) && r->ValueSize < sizeof(KSPROPERTY_DESCRIPTION)) {
            *PULONG(r->Value) = KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
            r->ValueSize = sizeof(ULONG);
            return STATUS_SUCCESS;
        }
        struct D {
            KSPROPERTY_DESCRIPTION d;
            KSPROPERTY_MEMBERSHEADER h;
            KSPROPERTY_STEPPING_LONG s;
        } *d = (D *)r->Value;
        ULONG full = vol ? sizeof(D) : sizeof(KSPROPERTY_DESCRIPTION);
        if (r->ValueSize < sizeof(KSPROPERTY_DESCRIPTION))
            return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(d, r->ValueSize < full ? r->ValueSize : full);
        d->d.AccessFlags = KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
        d->d.DescriptionSize = full;
        d->d.PropTypeSet.Set = KSPROPTYPESETID_General;
        d->d.PropTypeSet.Id = vol ? VT_I4 : VT_BOOL;
        d->d.MembersListCount = vol;
        if (vol && r->ValueSize >= full) {
            d->h.MembersFlags = KSPROPERTY_MEMBER_STEPPEDRANGES;
            d->h.MembersSize = sizeof(KSPROPERTY_STEPPING_LONG);
            d->h.MembersCount = 1;
            d->h.Flags = KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_MULTICHANNEL;
            d->s.SteppingDelta = STEP;
            d->s.Bounds.SignedMinimum = db_min(k);
            d->s.Bounds.SignedMaximum = db_max(k);
            r->ValueSize = full;
        } else
            r->ValueSize = sizeof(KSPROPERTY_DESCRIPTION);
        return STATUS_SUCCESS;
    }
    if (r->InstanceSize < sizeof(LONG) || r->ValueSize < sizeof(LONG))
        return STATUS_INVALID_PARAMETER;
    LONG ch = *PLONG(r->Instance);
    if (ch != 0 && ch != 1 && !(ch == -1 && !vol))
        return STATUS_INVALID_PARAMETER;
    USHORT v = codec_rd(vols[n].reg);
    if (r->Verb & KSPROPERTY_TYPE_GET) {
        *PLONG(r->Value) = vol ? field_db(v, k, ch) : (v & 0x8000) != 0;
        r->ValueSize = sizeof(LONG);
        return STATUS_SUCCESS;
    }
    if (r->Verb & KSPROPERTY_TYPE_SET) {
        LONG x = *PLONG(r->Value);
        codec_wr(vols[n].reg, vol ? with_db(v, k, ch, x) : USHORT(x ? v | 0x8000 : v & 0x7FFF));
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}

static PCPROPERTY_ITEM vol_props[] = {
    { &KSPROPSETID_Audio, KSPROPERTY_AUDIO_VOLUMELEVEL,
      PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_SET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT, node_prop },
};
static PCPROPERTY_ITEM mute_props[] = {
    { &KSPROPSETID_Audio, KSPROPERTY_AUDIO_MUTE,
      PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_SET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT, node_prop },
};
DEFINE_PCAUTOMATION_TABLE_PROP(vol_auto, vol_props);
DEFINE_PCAUTOMATION_TABLE_PROP(mute_auto, mute_props);

static PCPIN_DESCRIPTOR tpins[T_PINS];
static PCNODE_DESCRIPTOR tnodes[N_NODES];
#define C(fn, fp, tn, tp) { fn, fp, tn, tp }
#define F PCFILTER_NODE
static PCCONNECTION_DESCRIPTOR tconns[] = {
    C(F, T_WAVE, N_WAVE_VOL, 1), C(N_WAVE_VOL, 0, N_WAVE_MUTE, 1), C(N_WAVE_MUTE, 0, N_SUM, 1),
    C(F, T_CD, N_CD_VOL, 1), C(N_CD_VOL, 0, N_CD_MUTE, 1), C(N_CD_MUTE, 0, N_SUM, 1),
    C(F, T_LINE, N_LINE_VOL, 1), C(N_LINE_VOL, 0, N_LINE_MUTE, 1), C(N_LINE_MUTE, 0, N_SUM, 1),
    C(N_SUM, 0, N_MASTER_VOL, 1), C(N_MASTER_VOL, 0, N_MASTER_MUTE, 1), C(N_MASTER_MUTE, 0, F, T_SPEAKER),
    C(F, T_MIC, N_REC_VOL, 1), C(N_REC_VOL, 0, F, T_REC),
};
#undef C
#undef F
static GUID tcategories[2];
static PCFILTER_DESCRIPTOR tfilter;

static void describe_topology(void)
{
    static const GUID *cats[T_PINS] = { &KSCATEGORY_AUDIO, &KSNODETYPE_CD_PLAYER,
                                        &KSNODETYPE_LINE_CONNECTOR, &KSNODETYPE_MICROPHONE, &KSNODETYPE_SPEAKER,
                                        &KSCATEGORY_AUDIO };
    for (ULONG i = 0; i < T_PINS; i++) {
        KSPIN_DESCRIPTOR *k = &tpins[i].KsPinDescriptor;
        k->DataRangesCount = 1;
        k->DataRanges = bridges;
        k->DataFlow = i == T_SPEAKER || i == T_REC ? KSPIN_DATAFLOW_OUT : KSPIN_DATAFLOW_IN;
        k->Communication = KSPIN_COMMUNICATION_NONE;
        k->Category = cats[i];
    }
    for (ULONG i = 0; i < N_NODES; i++) {
        BOOL mute = i == N_WAVE_MUTE || i == N_CD_MUTE || i == N_LINE_MUTE || i == N_MASTER_MUTE;
        tnodes[i].Type = i == N_SUM ? &KSNODETYPE_SUM : mute ? &KSNODETYPE_MUTE : &KSNODETYPE_VOLUME;
        tnodes[i].AutomationTable = i == N_SUM ? NULL : mute ? &mute_auto : &vol_auto;
    }
    tcategories[0] = KSCATEGORY_AUDIO;
    tcategories[1] = KSCATEGORY_TOPOLOGY;
    tfilter.PinSize = sizeof(PCPIN_DESCRIPTOR);
    tfilter.PinCount = T_PINS;
    tfilter.Pins = tpins;
    tfilter.NodeSize = sizeof(PCNODE_DESCRIPTOR);
    tfilter.NodeCount = N_NODES;
    tfilter.Nodes = tnodes;
    tfilter.ConnectionCount = sizeof tconns / sizeof tconns[0];
    tfilter.Connections = tconns;
    tfilter.CategoryCount = 2;
    tfilter.Categories = tcategories;
}

class Topology final : public IMiniportTopology {
public:
    LONG refs = 1;
    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniport) ||
            IsEqualGUIDAligned(iid, IID_IMiniportTopology)) {
            *out = PVOID(PMINIPORTTOPOLOGY(this));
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
        if (!n)
            delete this;
        return n;
    }
    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = &tfilter; return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG)
    {
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN, PRESOURCELIST, PPORTTOPOLOGY) { return STATUS_SUCCESS; }
};

/* ---------------------------------------------------- the adapter */

static PDEVICE_OBJECT the_pdo;

static NTSTATUS NTAPI start_device(PDEVICE_OBJECT dev, PIRP irp, PRESOURCELIST res)
{
    PPORT port = NULL, tport = NULL;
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
    mp->Release();
    /* the codec's mixer, after the wave miniport took the codec out of reset */
    Topology *tp = NT_SUCCESS(s) ? new Topology : NULL;
    if (NT_SUCCESS(s))
        s = tp ? PcNewPort(&tport, CLSID_PortTopology) : STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(s))
        s = tport->Init(dev, irp, PUNKNOWN(PMINIPORTTOPOLOGY(tp)), NULL, res);
    if (NT_SUCCESS(s))
        s = PcRegisterSubdevice(dev, (PWCHAR)L"Topology", tport);
    if (NT_SUCCESS(s))
        s = PcRegisterPhysicalConnection(dev, port, 1, tport, T_WAVE);
    if (NT_SUCCESS(s))
        s = PcRegisterPhysicalConnection(dev, tport, T_REC, port, 2);
    /* the FM synthesizer, when there is one */
    PRESOURCELIST fres = NULL;
    PPORT mport = NULL;
    PMINIPORT fm = NULL;
    if (NT_SUCCESS(s) && NT_SUCCESS(PcNewResourceSublist(&fres, NULL, NonPagedPool, res, 1))) {
        CM_PARTIAL_RESOURCE_DESCRIPTOR d;
        RtlZeroMemory(&d, sizeof d);
        d.Type = CmResourceTypePort;
        d.ShareDisposition = CmResourceShareDeviceExclusive;
        d.Flags = CM_RESOURCE_PORT_IO;
        d.u.Port.Start.QuadPart = 0x388;
        d.u.Port.Length = 4;
        NTSTATUS f = fres->AddEntry(&d, &d);
        if (NT_SUCCESS(f))
            f = PcNewPort(&mport, CLSID_PortMidi);
        if (NT_SUCCESS(f))
            f = PcNewMiniport(&fm, CLSID_MiniportDriverFmSynthWithVol);
        if (NT_SUCCESS(f))
            f = mport->Init(dev, irp, fm, NULL, fres);
        if (NT_SUCCESS(f))
            f = PcRegisterSubdevice(dev, (PWCHAR)L"FMSynth", mport);
        LOG("FM synthesizer: %x\n", f);
    }
    /* the DirectMusic loop (dmloop.cpp), needing no hardware */
    PPORT dport = NULL;
    DMLoop *loop = NT_SUCCESS(s) ? new DMLoop : NULL;
    if (loop) {
        NTSTATUS d = PcNewPort(&dport, CLSID_PortDMus);
        if (NT_SUCCESS(d))
            d = dport->Init(dev, irp, PUNKNOWN(PMINIPORTDMUS(loop)), NULL, res);
        if (NT_SUCCESS(d))
            d = PcRegisterSubdevice(dev, (PWCHAR)L"DMusLoop", dport);
        LOG("DirectMusic loop: %x\n", d);
        if (dport)
            dport->Release();
        loop->Release();
    }
    /* the WavePci loop (pciloop.cpp), needing no hardware either */
    PPORT pport = NULL;
    PciLoop *ploop = NT_SUCCESS(s) ? new PciLoop : NULL;
    if (ploop) {
        NTSTATUS d = PcNewPort(&pport, CLSID_PortWavePci);
        if (NT_SUCCESS(d))
            d = pport->Init(dev, irp, PUNKNOWN(PMINIPORTWAVEPCI(ploop)), NULL, res);
        if (NT_SUCCESS(d))
            d = PcRegisterSubdevice(dev, (PWCHAR)L"PciLoop", pport);
        /* the port puts it into the render and capture classes as well:
         * leave it in KSCATEGORY_AUDIO alone, so that nothing takes it
         * for the sound card */
        UNICODE_STRING name, link;
        RtlInitUnicodeString(&name, L"PciLoop");
        const GUID *cls[] = { &KSCATEGORY_RENDER, &KSCATEGORY_CAPTURE };
        for (int i = 0; NT_SUCCESS(d) && i < 2; i++)
            if (NT_SUCCESS(IoRegisterDeviceInterface(the_pdo, cls[i], &name, &link))) {
                d = IoSetDeviceInterfaceState(&link, FALSE);
                RtlFreeUnicodeString(&link);
            }
        LOG("WavePci loop: %x\n", d);
        if (pport)
            pport->Release();
        ploop->Release();
    }
    if (fm)
        fm->Release();
    if (mport)
        mport->Release();
    if (fres)
        fres->Release();
    LOG("start: %x\n", s);
    if (tp)
        tp->Release();
    if (tport)
        tport->Release();
    port->Release();
    return s;
}

static NTSTATUS NTAPI add_device(PDRIVER_OBJECT drv, PDEVICE_OBJECT pdo)
{
    the_pdo = pdo;
    return PcAddAdapterDevice(drv, pdo, start_device, 5, 0);
}

extern "C" NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    describe();
    describe_topology();
    describe_dmloop();
    describe_pciloop();
    LOG("DriverEntry\n");
    return PcInitializeAdapterDriver(drv, path, (PDRIVER_ADD_DEVICE)add_device);
}
