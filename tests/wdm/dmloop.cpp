/* DMLOOP: a DirectMusic miniport (IMiniportDMus) without hardware, the
 * subdevice "DMusLoop" of AC97WDM.SYS: the test of PortCls's DirectMusic
 * port (PortDMus) and its timestamped events (docs/WDM.md, F04). What a
 * program writes to its render pin (pin 0, KSDATAFORMAT_SUBTYPE_DIRECTMUSIC)
 * comes back on its capture pin (pin 3) as soon as the port hands it to
 * the miniport, stamped with the master clock's time then. The port
 * sequences: the render stream asks for no prefetch, so an event reaches
 * the miniport at its presentation time, and the difference shows in
 * what DMKSTEST reads back. Each event and state change is logged to the
 * debug port E9h with its time, so the same driver traces the port on
 * win98rw and on Windows 98 SE (whose PortCls is Microsoft's).
 *
 * Written from the Windows DDK documentation of IMiniportDMus, IMXF,
 * IAllocatorMXF, IMasterClock and DMUS_KERNEL_EVENT.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <dmusicks.h>

/* ---------------------------------------------------- the log */

static void e9(const char *s)
{
    while (*s)
        WRITE_PORT_UCHAR(PUCHAR(0xE9), UCHAR(*s++));
}

static char *put_u(char *p, ULONGLONG v)
{
    char b[24];
    int n = 0;
    do
        b[n++] = char('0' + v % 10);
    while (v /= 10);
    while (n)
        *p++ = b[--n];
    return p;
}

/* a time in 100 ns as signed milliseconds with one decimal */
static char *put_ms(char *p, LONGLONG t)
{
    if (t < 0) {
        *p++ = '-';
        t = -t;
    }
    p = put_u(p, ULONGLONG(t) / 10000);
    *p++ = '.';
    *p++ = char('0' + ULONGLONG(t) / 1000 % 10);
    return p;
}

static char *put_s(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static char *put_x2(char *p, UCHAR v)
{
    static const char hex[] = "0123456789abcdef";
    *p++ = hex[v >> 4];
    *p++ = hex[v & 15];
    return p;
}

/* ---------------------------------------------------- the filter */

static KSDATARANGE_MUSIC dm_range = {
    { sizeof(KSDATARANGE_MUSIC), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_MUSIC),
      STATICGUIDOF(KSDATAFORMAT_SUBTYPE_DIRECTMUSIC), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE) },
    STATICGUIDOF(KSMUSIC_TECHNOLOGY_PORT), 0, 0, 0xFFFF,
};
static PKSDATARANGE dm_ranges[] = { PKSDATARANGE(&dm_range) };
static KSDATARANGE dm_bus = {
    sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_MUSIC),
    STATICGUIDOF(KSDATAFORMAT_SUBTYPE_MIDI_BUS), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE),
};
static PKSDATARANGE dm_buses[] = { &dm_bus };

/* pin 0: the events a program writes, pin 1: the MIDI out they go to;
 * pin 2: the MIDI in, pin 3: the events a program reads */
static PCPIN_DESCRIPTOR dm_pins[4];
static PCCONNECTION_DESCRIPTOR dm_conns[] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 },
                                              { PCFILTER_NODE, 2, PCFILTER_NODE, 3 } };
static GUID dm_categories[3];
static PCFILTER_DESCRIPTOR dm_filter;

static void describe_dmloop(void)
{
    for (int i = 0; i < 4; i++) {
        KSPIN_DESCRIPTOR *k = &dm_pins[i].KsPinDescriptor;
        BOOLEAN sink = i == 0 || i == 3;
        if (sink)
            dm_pins[i].MaxGlobalInstanceCount = dm_pins[i].MaxFilterInstanceCount = 1;
        k->DataRangesCount = 1;
        k->DataRanges = sink ? dm_ranges : dm_buses;
        k->DataFlow = i == 0 || i == 2 ? KSPIN_DATAFLOW_IN : KSPIN_DATAFLOW_OUT;
        k->Communication = sink ? KSPIN_COMMUNICATION_SINK : KSPIN_COMMUNICATION_NONE;
        k->Category = &KSCATEGORY_AUDIO;
    }
    dm_categories[0] = KSCATEGORY_AUDIO;
    dm_categories[1] = KSCATEGORY_RENDER;
    dm_categories[2] = KSCATEGORY_CAPTURE;
    dm_filter.PinSize = sizeof(PCPIN_DESCRIPTOR);
    dm_filter.PinCount = 4;
    dm_filter.Pins = dm_pins;
    dm_filter.ConnectionCount = 2;
    dm_filter.Connections = dm_conns;
    dm_filter.CategoryCount = 3;
    dm_filter.Categories = dm_categories;
}

/* ---------------------------------------------------- the streams */

class LoopStream;
static KSPIN_LOCK loop_lock;
static LoopStream *loop_capture;        /* the open capture stream */
static LONGLONG loop_t0;
static PPORTDMUS loop_port;             /* told of captured events (Notify), as a miniport's interrupt does */
static PSERVICEGROUP loop_group;
static ULONG last_style;                /* DMKSTEST /D's choice */                /* the clock when the first stream opened: times are logged from it */

class LoopStream final : public IMXF {
public:
    LONG refs = 1;
    DMUS_STREAM_TYPE type;
    PAllocatorMXF alloc;
    PMASTERCLOCK clock;
    PMXF sink = NULL;
    KSSTATE state = KSSTATE_STOP;

    LoopStream(DMUS_STREAM_TYPE t, PAllocatorMXF a, PMASTERCLOCK c) : type(t), alloc(a), clock(c)
    {
        alloc->AddRef();
        clock->AddRef();
    }
    LONGLONG now()
    {
        REFERENCE_TIME t = 0;
        clock->GetTime(&t);
        return t;
    }
    void note(const char *what, LONGLONG extra = 0, BOOLEAN with_extra = FALSE)
    {
        char b[120], *p = put_s(b, "DMLOOP: ");
        p = put_s(p, type == DMUS_STREAM_MIDI_RENDER ? "render " : "capture ");
        p = put_s(p, what);
        if (with_extra) {
            *p++ = ' ';
            p = put_u(p, ULONGLONG(extra));
        }
        p = put_s(p, " at ");
        p = put_ms(p, now() - loop_t0);
        p = put_s(p, "\r\n");
        *p = 0;
        e9(b);
    }

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMXF)) {
            *out = PVOID(PMXF(this));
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
            note("closed");
            KIRQL irql;
            KeAcquireSpinLock(&loop_lock, &irql);
            if (loop_capture == this)
                loop_capture = NULL;
            KeReleaseSpinLock(&loop_lock, irql);
            if (sink)
                sink->Release();
            alloc->Release();
            clock->Release();
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) SetState(KSSTATE s)
    {
        state = s;
        note("state", s, TRUE);
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) ConnectOutput(PMXF s)
    {
        if (type != DMUS_STREAM_MIDI_CAPTURE || sink || !s)
            return STATUS_UNSUCCESSFUL;
        s->AddRef();
        sink = s;
        note("connected");
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) DisconnectOutput(PMXF s)
    {
        if (!sink || s != sink)
            return STATUS_UNSUCCESSFUL;
        sink->Release();
        sink = NULL;
        note("disconnected");
        return STATUS_SUCCESS;
    }
    /* render: each event comes back on the capture stream, stamped now */
    STDMETHODIMP_(NTSTATUS) PutMessage(PDMUS_KERNEL_EVENT events)
    {
        if (type != DMUS_STREAM_MIDI_RENDER) {
            alloc->PutMessage(events);
            return STATUS_SUCCESS;
        }
        LONGLONG t = now();
        PDMUS_KERNEL_EVENT copies = NULL, *tail = &copies;
        KIRQL irql;
        KeAcquireSpinLock(&loop_lock, &irql);
        LoopStream *cap = loop_capture;
        if (cap)
            cap->AddRef();
        KeReleaseSpinLock(&loop_lock, irql);
        for (PDMUS_KERNEL_EVENT e = events; e; e = e->pNextEvt) {
            const BYTE *d = SHORT_EVT(e) ? e->uData.abData : e->uData.pbData;
            char b[160], *p = put_s(b, "DMLOOP: event at ");
            p = put_ms(p, t - loop_t0);
            p = put_s(p, " for ");
            p = put_ms(p, e->ullPresTime100ns - loop_t0);
            p = put_s(p, " group ");
            p = put_u(p, e->usChannelGroup);
            p = put_s(p, " flags ");
            p = put_u(p, e->usFlags);
            p = put_s(p, " bytes ");
            p = put_u(p, e->cbEvent);
            for (int i = 0; i < e->cbEvent && i < 4 && !PACKAGE_EVT(e) && d; i++) {
                *p++ = ' ';
                p = put_x2(p, d[i]);
            }
            p = put_s(p, "\r\n");
            *p = 0;
            e9(b);
            /* groups 101 to 104 (DMKSTEST /D): other ways to hand back what
             * was captured, to learn which one Windows 98 SE's port takes */
            ULONG style = e->usChannelGroup > 100 ? e->usChannelGroup - 100u : 0;
            if (style)
                last_style = style;
            ULONG pieces = style == 3 ? e->cbEvent : 1;
            for (ULONG k = 0; k < pieces && cap && !PACKAGE_EVT(e); k++) {
                PDMUS_KERNEL_EVENT c = NULL;
                if (!NT_SUCCESS(cap->alloc->GetMessage(&c)))
                    break;
                /* from the capture stream's allocator, which frees it once read */
                c->cbStruct = sizeof(DMUS_KERNEL_EVENT);
                c->cbEvent = style == 3 ? 1 : e->cbEvent;
                c->usChannelGroup = style ? 1 : e->usChannelGroup;
                c->usFlags = style >= 3 ? DMUS_KEF_EVENT_INCOMPLETE : e->usFlags & DMUS_KEF_EVENT_INCOMPLETE;
                c->ullPresTime100ns = t;
                c->ullBytePosition = e->ullBytePosition;
                if (style == 3)
                    c->uData.abData[0] = d ? d[k] : 0;
                else if (SHORT_EVT(e))
                    RtlCopyMemory(c->uData.abData, e->uData.abData, sizeof c->uData.abData);
                else if (e->cbEvent <= cap->alloc->GetBufferSize() && NT_SUCCESS(cap->alloc->GetBuffer(&c->uData.pbData)))
                    RtlCopyMemory(c->uData.pbData, e->uData.pbData, e->cbEvent);
                else {
                    c->cbEvent = 0;
                    c->uData.pbData = NULL;
                }
                *tail = c;
                tail = &c->pNextEvt;
            }
        }
        alloc->PutMessage(events);
        if (cap) {
            if (copies && cap->sink && cap->state != KSSTATE_STOP) {
                NTSTATUS r = cap->sink->PutMessage(copies);
                if (!NT_SUCCESS(r) || last_style) {
                    char b[60], *q = put_s(b, "DMLOOP: capture sink ");
                    q = put_u(q, ULONG(r) >> 16);
                    *q++ = ':';
                    q = put_u(q, ULONG(r) & 0xFFFF);
                    q = put_s(q, "\r\n");
                    *q = 0;
                    e9(b);
                }
                /* Windows 98 SE's port reads the sink when it is notified */
                if (loop_port)
                    loop_port->Notify(last_style == 2 ? NULL : loop_group);
            } else if (copies)
                cap->alloc->PutMessage(copies);
            cap->Release();
        }
        return STATUS_SUCCESS;
    }
};

class DMLoop final : public IMiniportDMus {
public:
    LONG refs = 1;
    PSERVICEGROUP group = NULL;         /* Windows 98 SE's port wants one from Init and NewStream */

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniport) ||
            IsEqualGUIDAligned(iid, IID_IMiniportDMus)) {
            *out = PVOID(PMINIPORTDMUS(this));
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
            if (group)
                group->Release();
            loop_port = NULL;
            loop_group = NULL;
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = &dm_filter; return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG)
    {
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN, PRESOURCELIST, PPORTDMUS port, PSERVICEGROUP *group_out)
    {
        KeInitializeSpinLock(&loop_lock);
        NTSTATUS s = PcNewServiceGroup(&group, NULL);
        if (!NT_SUCCESS(s))
            return s;
        group->AddRef();
        *group_out = group;
        loop_port = port;                /* the port holds the miniport: no reference back */
        loop_group = group;
        e9("DMLOOP: init\r\n");
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(void) Service() {}
    STDMETHODIMP_(NTSTATUS) NewStream(PMXF *out, PUNKNOWN, POOL_TYPE, ULONG pin, DMUS_STREAM_TYPE type,
                                      PKSDATAFORMAT, PSERVICEGROUP *group_out, PAllocatorMXF alloc, PMASTERCLOCK clock,
                                      PULONGLONG prefetch)
    {
        if (type != DMUS_STREAM_MIDI_RENDER && type != DMUS_STREAM_MIDI_CAPTURE)
            return STATUS_INVALID_DEVICE_REQUEST;
        LoopStream *s = new LoopStream(type, alloc, clock);
        if (!s)
            return STATUS_INSUFFICIENT_RESOURCES;
        KIRQL irql;
        KeAcquireSpinLock(&loop_lock, &irql);
        if (type == DMUS_STREAM_MIDI_CAPTURE)
            loop_capture = s;
        KeReleaseSpinLock(&loop_lock, irql);
        if (!loop_t0)
            loop_t0 = s->now();
        *out = PMXF(s);
        if (group_out) {
            group->AddRef();
            *group_out = group;
        }
        if (prefetch)
            *prefetch = 0;
        s->note("opened on pin", pin, TRUE);
        return STATUS_SUCCESS;
    }
};
