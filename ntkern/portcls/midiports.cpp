/* PortCls's own MIDI miniports, which a driver gets from PcNewMiniport:
 * CLSID_MiniportDriverUart / _DMusUART, an MPU-401 in UART mode, and
 * CLSID_MiniportDriverFmSynth / _FmSynthWithVol, the OPL2/OPL3 FM
 * synthesizer at 388h. Ours, in place of the ones of ReactOS's PortCls
 * (its UART miniport is not ours to use, its FM synthesizer an empty
 * stub). Both are IMiniportMidi miniports for the MIDI port (PortMidi,
 * or PortDMus, which takes them too): a filter with one MIDI sink pin
 * that a program writes to, and an analog output.
 *
 * The UART miniport writes each byte to the data port when the status
 * port says the MPU-401 takes one (bit 6 clear); recording is not
 * there. The FM synthesizer is w32/winmm/fm.c, WINMM's own, built into
 * PORTCLS.SYS: our instruments, one voice per note. Its filter has a
 * volume node (KSPROPERTY_AUDIO_VOLUMELEVEL, -46.5 to 0 dB per side),
 * which WINMM's midiOutSetVolume sets.
 *
 * Written from the Windows DDK documentation of IMiniportMidi and
 * IMiniportMidiStream, the MPU-401 technical reference and Yamaha's
 * OPL data sheets (through fm.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "private.hpp"

extern "C" {
#include "fmkern.h"
u16 fm_base = 0x388;
void fmk_out(u16 port, u8 v) { WRITE_PORT_UCHAR(PUCHAR(ULONG_PTR(port)), v); }
u8 fmk_in(u16 port) { return READ_PORT_UCHAR(PUCHAR(ULONG_PTR(port))); }
void fmk_delay(u32 ms) { KeStallExecutionProcessor(ms * 1000); }
}

/* ---------------------------------------------------- the filter */

static KSDATARANGE_MUSIC midi_range[2] = {
    { { sizeof(KSDATARANGE_MUSIC), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_MUSIC), STATICGUIDOF(KSDATAFORMAT_SUBTYPE_MIDI),
        STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE) },
      STATICGUIDOF(KSMUSIC_TECHNOLOGY_PORT), 0, 0, 0xFFFF },
    { { sizeof(KSDATARANGE_MUSIC), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_MUSIC), STATICGUIDOF(KSDATAFORMAT_SUBTYPE_MIDI),
        STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE) },
      { 0x252C5C80, 0x62E9, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } },     /* _FMSYNTH */
      0, 18, 0xFFFF },
};
static PKSDATARANGE uart_ranges[] = { PKSDATARANGE(&midi_range[0]) };
static PKSDATARANGE fm_ranges[] = { PKSDATARANGE(&midi_range[1]) };
static KSDATARANGE analog = {
    sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO), STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG),
    STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE),
};
static PKSDATARANGE analogs[] = { &analog };

/* the FM synthesizer's volume: a level per side in 1/65536 dB */
#define STEP (3 * 32768)                /* 1.5 dB */
static LONG fm_db[2];

/* 16-bit linear level for an attenuation in dB: 10^(dB/20) by steps of 1.5 dB */
static ULONG linear(LONG db)
{
    ULONG v = 0xFFFF;
    for (LONG s = 0; s < -db / STEP && v; s++)
        v = v * 27571 / 32768;          /* 10^(-1.5/20) */
    return v;
}

static NTSTATUS NTAPI fm_volume(PPCPROPERTY_REQUEST r)
{
    if (r->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        struct D {
            KSPROPERTY_DESCRIPTION d;
            KSPROPERTY_MEMBERSHEADER h;
            KSPROPERTY_STEPPING_LONG s;
        } *d = (D *)r->Value;
        if (r->ValueSize >= sizeof(ULONG) && r->ValueSize < sizeof(KSPROPERTY_DESCRIPTION)) {
            *PULONG(r->Value) = KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
            r->ValueSize = sizeof(ULONG);
            return STATUS_SUCCESS;
        }
        if (r->ValueSize < sizeof(KSPROPERTY_DESCRIPTION))
            return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(d, r->ValueSize < sizeof(D) ? r->ValueSize : sizeof(D));
        d->d.AccessFlags = KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
        d->d.DescriptionSize = sizeof(D);
        d->d.PropTypeSet.Set = KSPROPTYPESETID_General;
        d->d.PropTypeSet.Id = VT_I4;
        d->d.MembersListCount = 1;
        ULONG room = r->ValueSize;
        r->ValueSize = sizeof(KSPROPERTY_DESCRIPTION);
        if (room >= sizeof(D)) {
            d->h.MembersFlags = KSPROPERTY_MEMBER_STEPPEDRANGES;
            d->h.MembersSize = sizeof(KSPROPERTY_STEPPING_LONG);
            d->h.MembersCount = 1;
            d->h.Flags = KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_MULTICHANNEL;
            d->s.SteppingDelta = STEP;
            d->s.Bounds.SignedMinimum = -31 * STEP;
            d->s.Bounds.SignedMaximum = 0;
            r->ValueSize = sizeof(D);
        }
        return STATUS_SUCCESS;
    }
    if (r->InstanceSize < sizeof(LONG) || r->ValueSize < sizeof(LONG))
        return STATUS_INVALID_PARAMETER;
    LONG ch = *PLONG(r->Instance);
    if (ch != 0 && ch != 1)
        return STATUS_INVALID_PARAMETER;
    if (r->Verb & KSPROPERTY_TYPE_GET) {
        *PLONG(r->Value) = fm_db[ch];
        r->ValueSize = sizeof(LONG);
        return STATUS_SUCCESS;
    }
    if (r->Verb & KSPROPERTY_TYPE_SET) {
        LONG db = *PLONG(r->Value);
        fm_db[ch] = db > 0 ? 0 : db < -31 * STEP ? -31 * STEP : db;
        fm_set_volume(linear(fm_db[0]) | linear(fm_db[1]) << 16);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}

static PCPROPERTY_ITEM fm_props[] = {
    { &KSPROPSETID_Audio, KSPROPERTY_AUDIO_VOLUMELEVEL,
      PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_SET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT, fm_volume },
};
DEFINE_PCAUTOMATION_TABLE_PROP(fm_auto, fm_props);

/* pin 0: the MIDI a program writes, pin 1: the sound (or the MIDI cable) */
static PCPIN_DESCRIPTOR uart_pins[2], fm_pins[2];
static PCNODE_DESCRIPTOR fm_nodes[2];
static PCCONNECTION_DESCRIPTOR uart_conns[] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 } };
static PCCONNECTION_DESCRIPTOR fm_conns[] = { { PCFILTER_NODE, 0, 0, 1 }, { 0, 0, 1, 1 }, { 1, 0, PCFILTER_NODE, 1 } };
static GUID categories[3];
static PCFILTER_DESCRIPTOR uart_filter, fm_filter;

static void describe(PCPIN_DESCRIPTOR *pins, PKSDATARANGE *ranges, PCFILTER_DESCRIPTOR *f)
{
    if (f->PinCount)
        return;
    categories[0] = KSCATEGORY_AUDIO;
    categories[1] = KSCATEGORY_RENDER;
    categories[2] = KSCATEGORY_SYNTHESIZER;
    pins[0].MaxGlobalInstanceCount = 1;
    pins[0].MaxFilterInstanceCount = 1;
    KSPIN_DESCRIPTOR *k = &pins[0].KsPinDescriptor;
    k->DataRangesCount = 1;
    k->DataRanges = ranges;
    k->DataFlow = KSPIN_DATAFLOW_IN;
    k->Communication = KSPIN_COMMUNICATION_SINK;
    k->Category = &KSCATEGORY_AUDIO;
    k = &pins[1].KsPinDescriptor;
    k->DataRangesCount = 1;
    k->DataRanges = analogs;
    k->DataFlow = KSPIN_DATAFLOW_OUT;
    k->Communication = KSPIN_COMMUNICATION_NONE;
    k->Category = &KSNODETYPE_SYNTHESIZER;
    f->PinSize = sizeof(PCPIN_DESCRIPTOR);
    f->PinCount = 2;
    f->Pins = pins;
    f->CategoryCount = 3;
    f->Categories = categories;
}

/* ---------------------------------------------------- the miniports */

class MidiStream;

class MidiMiniport final : public IMiniportMidi {
public:
    LONG refs = 1;
    BOOLEAN fm;
    PUCHAR base = NULL;                 /* the MPU-401's data port; status and command at +1 */
    MidiStream *stream = NULL;

    explicit MidiMiniport(BOOLEAN fm_) : fm(fm_) {}
    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniport) ||
            IsEqualGUIDAligned(iid, IID_IMiniportMidi)) {
            *out = PVOID(PMINIPORTMIDI(this));
            AddRef();
            return STATUS_SUCCESS;
        }
        *out = NULL;
        return STATUS_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release()
    {
        LONG n = InterlockedDecrement(&refs);
        if (!n)
            delete this;
        return n;
    }
    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR *d)
    {
        *d = fm ? &fm_filter : &uart_filter;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG)
    {
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN adapter, PRESOURCELIST res, PPORTMIDI port, PSERVICEGROUP *group);
    STDMETHODIMP_(void) Service() {}
    STDMETHODIMP_(NTSTATUS) NewStream(PMINIPORTMIDISTREAM *out, PUNKNOWN outer, POOL_TYPE pool, ULONG pin,
                                      BOOLEAN capture, PKSDATAFORMAT format, PSERVICEGROUP *group);

    /* the MPU-401 takes a byte: data read ready (bit 6) clear; what it sends is dropped */
    BOOLEAN ready()
    {
        for (ULONG i = 0; i < 10000; i++) {
            UCHAR s = READ_PORT_UCHAR(base + 1);
            if (!(s & 0x80))
                (void)READ_PORT_UCHAR(base);
            if (!(s & 0x40))
                return TRUE;
            KeStallExecutionProcessor(1);
        }
        return FALSE;
    }
    BOOLEAN command(UCHAR c)
    {
        if (!ready())
            return FALSE;
        WRITE_PORT_UCHAR(base + 1, c);
        for (ULONG i = 0; i < 10000; i++) {
            if (!(READ_PORT_UCHAR(base + 1) & 0x80) && READ_PORT_UCHAR(base) == 0xFE)
                return TRUE;
            KeStallExecutionProcessor(1);
        }
        return FALSE;
    }
};

class MidiStream final : public IMiniportMidiStream {
public:
    LONG refs = 1;
    MidiMiniport *mp;
    UCHAR msg[3], have = 0, need = 0, running = 0;
    BOOLEAN sysex = FALSE;

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniportMidiStream)) {
            *out = PVOID(PMINIPORTMIDISTREAM(this));
            AddRef();
            return STATUS_SUCCESS;
        }
        *out = NULL;
        return STATUS_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release()
    {
        LONG n = InterlockedDecrement(&refs);
        if (!n) {
            if (mp->fm)
                fm_all_off();
            mp->stream = NULL;
            mp->Release();
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) SetFormat(PKSDATAFORMAT) { return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) SetState(KSSTATE s)
    {
        if (s == KSSTATE_STOP && mp->fm)
            fm_all_off();
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) Read(PVOID, ULONG, PULONG n)
    {
        *n = 0;
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Write(PVOID buf, ULONG n, PULONG done);

    /* a byte of the MIDI stream into whole messages for the synthesizer */
    void fm_byte(UCHAR b)
    {
        if (b >= 0xF8)                  /* real time: nothing to the synthesizer */
            return;
        if (b & 0x80) {
            sysex = b == 0xF0;
            have = 0;
            if (b >= 0xF0) {            /* system common: no running status */
                running = 0;
                need = 0;
                return;
            }
            running = b;
            need = (b & 0xE0) == 0xC0 ? 1 : 2;
            return;
        }
        if (sysex || !running)
            return;
        msg[have++] = b;
        if (have == need) {
            fm_msg(running, msg[0], need == 2 ? msg[1] : 0);
            have = 0;
        }
    }
};

STDMETHODIMP_(NTSTATUS) MidiMiniport::Init(PUNKNOWN, PRESOURCELIST res, PPORTMIDI, PSERVICEGROUP *group)
{
    *group = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR p = res ? res->FindTranslatedPort(0) : NULL;
    if (fm) {
        fm_base = USHORT(p ? p->u.Port.Start.LowPart : 0x388);
        if (!fm_probe())
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        DbgPrint("PORTCLS: FM synthesizer at %x, %u voices\n", fm_base, fm_voices());
        return STATUS_SUCCESS;
    }
    if (!p)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    base = PUCHAR(ULONG_PTR(p->u.Port.Start.LowPart));
    if (!command(0xFF) && !command(0xFF))   /* reset; a port in UART mode ignores the first */
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    command(0x3F);                      /* UART mode */
    DbgPrint("PORTCLS: MPU-401 at %x\n", ULONG(ULONG_PTR(base)));
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) MidiMiniport::NewStream(PMINIPORTMIDISTREAM *out, PUNKNOWN, POOL_TYPE, ULONG pin,
                                                 BOOLEAN capture, PKSDATAFORMAT, PSERVICEGROUP *group)
{
    *out = NULL;
    *group = NULL;
    if (capture || pin != 0)
        return STATUS_INVALID_DEVICE_REQUEST;
    if (stream)
        return STATUS_DEVICE_BUSY;
    MidiStream *s = new(NonPagedPool, TAG_PORTCLASS) MidiStream;
    if (!s)
        return STATUS_INSUFFICIENT_RESOURCES;
    s->mp = this;
    AddRef();
    stream = s;
    if (fm)
        fm_reset();
    *out = s;
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) MidiStream::Write(PVOID buf, ULONG n, PULONG done)
{
    PUCHAR b = PUCHAR(buf);
    ULONG i = 0;
    for (; i < n; i++) {
        if (mp->fm)
            fm_byte(b[i]);
        else if (mp->ready())
            WRITE_PORT_UCHAR(mp->base, b[i]);
        else
            break;                      /* busy: the port tries again */
    }
    *done = i;
    return STATUS_SUCCESS;
}

static NTSTATUS new_midi(PMINIPORT *out, BOOLEAN fm)
{
    describe(uart_pins, uart_ranges, &uart_filter);
    if (fm && !fm_filter.PinCount) {
        describe(fm_pins, fm_ranges, &fm_filter);
        fm_nodes[0].Type = &KSNODETYPE_SYNTHESIZER;
        fm_nodes[1].Type = &KSNODETYPE_VOLUME;
        fm_nodes[1].AutomationTable = &fm_auto;
        fm_filter.NodeSize = sizeof(PCNODE_DESCRIPTOR);
        fm_filter.NodeCount = 2;
        fm_filter.Nodes = fm_nodes;
        fm_filter.ConnectionCount = 3;
        fm_filter.Connections = fm_conns;
    }
    if (!uart_filter.ConnectionCount) {
        uart_filter.ConnectionCount = 1;
        uart_filter.Connections = uart_conns;
    }
    MidiMiniport *m = new(NonPagedPool, TAG_PORTCLASS) MidiMiniport(fm);
    if (!m)
        return STATUS_INSUFFICIENT_RESOURCES;
    *out = PMINIPORT(PMINIPORTMIDI(m));
    return STATUS_SUCCESS;
}

NTSTATUS NewMiniportDMusUART(OUT PMINIPORT *out, IN REFCLSID) { return new_midi(out, FALSE); }
NTSTATUS NewMiniportFmSynth(OUT PMINIPORT *out, IN REFCLSID) { return new_midi(out, TRUE); }
