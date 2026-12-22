/* PCILOOP: a WavePci miniport (IMiniportWavePci) without hardware, the
 * subdevice "PciLoop" of AC97WDM.SYS: the test of PortCls's WavePci port
 * (docs/WDM.md, "WavePci pins"), which drivers of scatter/gather chips
 * use. Its render pin "plays" what it is given by the clock, 48 kHz
 * 16-bit stereo: it takes mappings from the port as they come, up to
 * RING of them, releases each one when its last byte is due, and its
 * position is the byte due now. While it runs it looks every 5 ms.
 * KSPOS /L plays through it and checks the port; what the miniport saw is
 * logged to the debug port E9h at each stop: the bytes it took, breaks in
 * KSPOS's ramp (the left channel counts frames modulo 4000h) and the
 * mappings the port revoked. The adapter leaves it only in
 * KSCATEGORY_AUDIO, so nothing else takes it for a sound card.
 *
 * Written from the Windows DDK documentation of IMiniportWavePci,
 * IMiniportWavePciStream and IPortWavePciStream.
 * SPDX-License-Identifier: GPL-2.0-or-later */

#define PL_RATE (48000u * 4)            /* bytes a second */

static KSDATARANGE_AUDIO pl_range = {
    { sizeof(KSDATARANGE_AUDIO), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
      STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) },
    2, 16, 16, 48000, 48000,
};
static PKSDATARANGE pl_ranges[] = { PKSDATARANGE(&pl_range) };
static KSDATARANGE pl_bridge = {
    sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
    STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE),
};
static PKSDATARANGE pl_bridges[] = { &pl_bridge };
static PCPIN_DESCRIPTOR pl_pins[2];     /* the stream, the "speaker" */
static PCCONNECTION_DESCRIPTOR pl_conns[] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 } };
static GUID pl_categories[1];
static PCFILTER_DESCRIPTOR pl_filter;

static void describe_pciloop(void)
{
    for (int i = 0; i < 2; i++) {
        KSPIN_DESCRIPTOR *k = &pl_pins[i].KsPinDescriptor;
        if (!i)
            pl_pins[i].MaxGlobalInstanceCount = pl_pins[i].MaxFilterInstanceCount = 1;
        k->DataRangesCount = 1;
        k->DataRanges = i ? pl_bridges : pl_ranges;
        k->DataFlow = i ? KSPIN_DATAFLOW_OUT : KSPIN_DATAFLOW_IN;
        k->Communication = i ? KSPIN_COMMUNICATION_NONE : KSPIN_COMMUNICATION_SINK;
        k->Category = &KSCATEGORY_AUDIO;
    }
    pl_categories[0] = KSCATEGORY_AUDIO;
    pl_filter.PinSize = sizeof(PCPIN_DESCRIPTOR);
    pl_filter.PinCount = 2;
    pl_filter.Pins = pl_pins;
    pl_filter.ConnectionCount = 1;
    pl_filter.Connections = pl_conns;
    pl_filter.CategoryCount = 1;
    pl_filter.Categories = pl_categories;
}

class PciLoopStream;
static KDEFERRED_ROUTINE pciloop_tick;

class PciLoopStream final : public IMiniportWavePciStream {
public:
    enum { RING = 32 };
    LONG refs = 1;
    PPORTWAVEPCISTREAM port;            /* the pin holds this stream: no reference back */
    PPORTWAVEPCI owner;
    PSERVICEGROUP group;
    PDMACHANNEL dma;
    KSPIN_LOCK lock;
    KTIMER timer;
    KDPC dpc;
    KSSTATE state = KSSTATE_STOP;
    struct { ULONG_PTR tag; ULONG bytes; } ring[RING];
    ULONG first = 0, held = 0;          /* the mappings not released yet, oldest first */
    ULONG_PTR next_tag = 1;
    BOOLEAN getting = FALSE;
    ULONGLONG got = 0;                  /* bytes of all mappings taken */
    ULONGLONG released = 0;             /* bytes of those released */
    ULONGLONG base = 0;                 /* the position when the clock was last set */
    LONGLONG base_t = 0;
    ULONG breaks = 0, revoked = 0;
    USHORT ramp = 0;

    PciLoopStream(PPORTWAVEPCISTREAM p, PPORTWAVEPCI o, PSERVICEGROUP g, PDMACHANNEL d)
        : port(p), owner(o), group(g), dma(d)
    {
        group->AddRef();
        KeInitializeSpinLock(&lock);
        KeInitializeTimerEx(&timer, NotificationTimer);
        KeInitializeDpc(&dpc, pciloop_tick, this);
    }
    static LONGLONG clock()             /* 100 ns */
    {
        LARGE_INTEGER f, c = KeQueryPerformanceCounter(&f);
        return c.QuadPart / f.QuadPart * 10000000 + c.QuadPart % f.QuadPart * 10000000 / f.QuadPart;
    }
    /* the byte due now; the "device" waits at the end of what it was given */
    ULONGLONG position()
    {
        if (state != KSSTATE_RUN)
            return base;
        LONGLONG t = clock();
        ULONGLONG p = base + ULONGLONG(t - base_t) * PL_RATE / 10000000 / 4 * 4;
        if (p < got)
            return p;
        base = got;
        base_t = t;
        return got;
    }
    void take()
    {
        KIRQL irql;
        KeAcquireSpinLock(&lock, &irql);
        if (getting) {
            KeReleaseSpinLock(&lock, irql);
            return;
        }
        getting = TRUE;
        while (held < RING && state != KSSTATE_STOP) {
            PHYSICAL_ADDRESS pa;
            PVOID va = NULL;
            ULONG n = 0, flags = 0;
            ULONG_PTR tag = next_tag;
            KeReleaseSpinLock(&lock, irql);
            NTSTATUS s = port->GetMapping(PVOID(tag), &pa, &va, &n, &flags);
            KeAcquireSpinLock(&lock, &irql);
            if (!NT_SUCCESS(s))
                break;
            next_tag++;
            position();                 /* after an underrun the clock goes on from now */
            const USHORT *f = (const USHORT *)va;
            for (ULONG i = 0; i + 4 <= n; i += 4, f += 2) {
                if (*f != ramp)
                    breaks++;
                ramp = USHORT((*f + 1) & 0x3FFF);
            }
            ring[(first + held) % RING].tag = tag;
            ring[(first + held) % RING].bytes = n;
            held++;
            got += n;
        }
        getting = FALSE;
        KeReleaseSpinLock(&lock, irql);
    }

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniportWavePciStream)) {
            *out = PVOID(PMINIPORTWAVEPCISTREAM(this));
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
            KeCancelTimer(&timer);
            KeRemoveQueueDpc(&dpc);
            dma->Release();             /* the port never does (NewStream's documentation) */
            group->Release();
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) SetFormat(PKSDATAFORMAT) { return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) SetState(KSSTATE s)
    {
        KIRQL irql;
        KeAcquireSpinLock(&lock, &irql);
        if (s == KSSTATE_RUN && state != KSSTATE_RUN) {
            base_t = clock();
            state = s;
            LARGE_INTEGER due;
            due.QuadPart = -50000;
            KeSetTimerEx(&timer, due, 5, &dpc);
        } else if (s != KSSTATE_RUN && state == KSSTATE_RUN) {
            base = position();
            KeCancelTimer(&timer);
        }
        state = s;
        if (s == KSSTATE_STOP) {
            LOG("PciLoop: stopped: %u bytes taken, %u breaks, %u mappings held\n", ULONG(got), breaks, held);
            base = 0;
            if (!held)                  /* else when the port revoked them */
                got = released = 0;
        }
        KeReleaseSpinLock(&lock, irql);
        if (s == KSSTATE_RUN)
            take();
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) GetPosition(PULONGLONG p)
    {
        KIRQL irql;
        KeAcquireSpinLock(&lock, &irql);
        *p = position();
        KeReleaseSpinLock(&lock, irql);
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) NormalizePhysicalPosition(PLONGLONG p)
    {
        *p = *p * 10000000 / PL_RATE;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) GetAllocatorFraming(PKSALLOCATOR_FRAMING f)
    {
        RtlZeroMemory(f, sizeof *f);
        f->RequirementsFlags = KSALLOCATOR_REQUIREMENTF_SYSTEM_MEMORY | KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY;
        f->Frames = 4;
        f->FrameSize = PAGE_SIZE;
        f->FileAlignment = 3;
        f->PoolType = NonPagedPool;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) RevokeMappings(PVOID a, PVOID b, PULONG count)
    {
        KIRQL irql;
        KeAcquireSpinLock(&lock, &irql);
        ULONG n = 0, kept = 0;
        for (ULONG i = 0; i < held; i++) {
            ULONG k = (first + i) % RING;
            if (ring[k].tag >= ULONG_PTR(a) && ring[k].tag <= ULONG_PTR(b)) {
                n++;
                continue;
            }
            ring[(first + kept++) % RING] = ring[k];
        }
        held = kept;
        if (!held)
            got = released = 0;
        revoked += n;
        *count = n;
        LOG("PciLoop: %u mappings revoked\n", n);
        KeReleaseSpinLock(&lock, irql);
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(void) MappingAvailable() { take(); }
    STDMETHODIMP_(void) Service()
    {
        KIRQL irql;
        KeAcquireSpinLock(&lock, &irql);
        while (held && state == KSSTATE_RUN && released + ring[first].bytes <= position()) {
            ULONG_PTR tag = ring[first].tag;
            released += ring[first].bytes;
            first = (first + 1) % RING;
            held--;
            KeReleaseSpinLock(&lock, irql);
            port->ReleaseMapping(PVOID(tag));
            KeAcquireSpinLock(&lock, &irql);
        }
        KeReleaseSpinLock(&lock, irql);
        take();
    }
};

static void NTAPI pciloop_tick(PKDPC, PVOID ctx, PVOID, PVOID)
{
    PciLoopStream *s = (PciLoopStream *)ctx;
    s->owner->Notify(s->group);         /* as a miniport's interrupt does: the port calls Service */
}

class PciLoop final : public IMiniportWavePci {
public:
    LONG refs = 1;
    PPORTWAVEPCI port = NULL;           /* the port holds the miniport: no reference back */
    PSERVICEGROUP group = NULL;

    STDMETHODIMP QueryInterface(REFIID iid, PVOID *out)
    {
        if (IsEqualGUIDAligned(iid, IID_IUnknown) || IsEqualGUIDAligned(iid, IID_IMiniport) ||
            IsEqualGUIDAligned(iid, IID_IMiniportWavePci)) {
            *out = PVOID(PMINIPORTWAVEPCI(this));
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
            delete this;
        }
        return n;
    }
    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = &pl_filter; return STATUS_SUCCESS; }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG)
    {
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN, PRESOURCELIST, PPORTWAVEPCI p, PSERVICEGROUP *group_out)
    {
        port = p;
        NTSTATUS s = PcNewServiceGroup(&group, NULL);
        if (!NT_SUCCESS(s))
            return s;
        group->AddRef();
        *group_out = group;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(void) Service() {}
    STDMETHODIMP_(NTSTATUS) NewStream(PMINIPORTWAVEPCISTREAM *out, PUNKNOWN, POOL_TYPE, PPORTWAVEPCISTREAM ps, ULONG pin,
                                      BOOLEAN capture, PKSDATAFORMAT, PDMACHANNEL *dma, PSERVICEGROUP *group_out)
    {
        if (pin || capture)
            return STATUS_INVALID_DEVICE_REQUEST;
        /* the port wants a DMA channel for the mappings' addresses, which
         * this device never uses */
        NTSTATUS s = port->NewMasterDmaChannel(dma, NULL, NonPagedPool, NULL, TRUE, TRUE, FALSE, FALSE, Width32Bits,
                                               MaximumDmaSpeed, 0x10000, 0);
        if (!NT_SUCCESS(s)) {
            LOG("PciLoop: no DMA channel: %x\n", s);
            return s;
        }
        PciLoopStream *st = new PciLoopStream(ps, port, group, *dma);
        if (!st) {
            (*dma)->Release();
            *dma = NULL;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        *out = PMINIPORTWAVEPCISTREAM(st);
        group->AddRef();
        *group_out = group;
        return STATUS_SUCCESS;
    }
};
