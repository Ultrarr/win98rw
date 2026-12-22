/* WDM audio drivers (docs/WDM.md): the sound card is a kernel streaming
 * filter of a .SYS driver on PortCls, and WINMM plays and records through
 * one of its pins, the way a program does that opens the filter itself
 * (there is no KMixer or SysAudio). Written from the Windows DDK
 * documentation of kernel streaming: the KSPROPSETID_Pin properties that
 * describe a filter's pins, KSPIN_CONNECT, the connection states, and
 * IOCTL_KS_WRITE_STREAM / IOCTL_KS_READ_STREAM.
 *
 * The rest of WINMM sees a chip that plays card.ring over and over
 * (card.c). Here the ring is cut into pieces that go to the pin in
 * overlapped stream writes, a few at a time: KERNEL32 hands each piece's
 * data to the kernel when it is sent, so the ring may be written again
 * behind the pieces sent, and the "chip's position" is where the next
 * piece starts. Each position read collects the writes that finished
 * and sends the next pieces: NQ of them at the driver at most, and no
 * more than LEAD pieces ahead of what the hardware played (the pin's
 * KSPROPERTY_AUDIO_POSITION), which is the latency. ReactOS's PortCls as
 * we patch it (ntkern/reactos/patches) writes what it is given into its
 * cyclic buffer right ahead of the hardware. Closing waits until the
 * hardware played what was sent. Recording is the same with reads into
 * rec.ring: the position is the end of the last read that finished.
 *
 * The mixer's lines are the driver's topology filter (the one of the
 * same device, KSCATEGORY_TOPOLOGY): the path from each source pin
 * (wave: the pin the wave filter's analog output is physically connected
 * to; the synthesizer, CD and line in by their categories) to the
 * speakers, its volume and mute nodes before the first sum for the
 * line, after the last sum for the master. A level is a place in the
 * node's range of decibels, linear like the chips' own registers. What
 * the topology has no node for, the master and wave volumes and mutes,
 * scales the samples as they are sent.
 *
 * A filter is used when the kernel has a device interface of the class
 * KSCATEGORY_RENDER (or _CAPTURE) with a streaming sink pin for PCM. It
 * comes before the chips' own drivers (card.c): the chip is the driver's.
 * The handles belong to the process that opened the card, as card.owner.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <ks.h>
#include <ksmedia.h>

#define IOCTL_PROP 0x2F0003u            /* IOCTL_KS_PROPERTY: METHOD_NEITHER */
#define IOCTL_WRITE 0x2F8013u           /* IOCTL_KS_WRITE_STREAM */
#define IOCTL_READ 0x2F4017u            /* IOCTL_KS_READ_STREAM */

static const GUID cat_render = { 0x65E8773E, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID cat_capture = { 0x65E8773D, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID set_pin = { 0x8C134960, 0x51AD, 0x11CF, { 0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00 } };
static const GUID set_audio = { 0x45FFAAA0, 0x6E1B, 0x11D0, { 0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID set_conn = { 0x1D58C920, 0xAC9B, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID if_standard = { 0x1A8766A0, 0x62CE, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID med_standard = { 0x4747B320, 0x62CE, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID fmt_audio = { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID fmt_pcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID fmt_wave = { 0x05589F81, 0xC356, 0x11CE, { 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A } };
static const GUID fmt_wildcard = { 0x00000000, 0x0000, 0x0000, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };
static const GUID fmt_any = { 0xAA2D7B00, 0x5D14, 0x11CF, { 0xAB, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };

static const WCHAR pin_class[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}";    /* KSSTRING_Pin */

static int same(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof *a); }

/* One direction: the filter (found by the probe, kept as its name, since
 * WINMM's data is shared by the processes and handles are not), its pin
 * and what the pin takes. */
#define MAX_RANGES 8
#define NQ 4                            /* pieces at the driver at once */
#define PIECE_MS 20                     /* a piece: 20 ms of sound, at most an eighth of the ring */
#define LEAD 3                          /* pieces written ahead of the hardware */

struct side {
    char path[160];
    u32 pin_id;
    u32 nranges;
    struct { u32 ch, bmin, bmax, rmin, rmax; } r[MAX_RANGES];
    HANDLE filter, pin;
    u8 *ring;
    u32 size, piece;                    /* the ring and one piece, in bytes */
    u32 next;                           /* ring offset of the next piece to send */
    u32 done;                           /* reading: ring offset up to which the reads finished */
    u32 head, tail;                     /* pieces sent and finished */
    u32 sent;                           /* bytes sent since the open */
    u32 silence;                        /* bytes the hardware played past the last write */
    u32 off[NQ];                        /* where each piece in flight starts */
    KSSTREAM_HEADER hdr[NQ];
    OVERLAPPED ov[NQ];
};
static struct side out, in;
extern struct drv wdm_drv;

static HANDLE (WINAPI *create_rel)(HANDLE, const void *, DWORD);
static DWORD (WINAPI *iface)(const GUID *, DWORD, LPSTR, DWORD);

static int prop(HANDLE h, const GUID *set, u32 id, u32 flags, const void *extra, u32 nextra, void *buf,
                u32 n, DWORD *got)
{
    struct { KSPROPERTY p; u8 more[16]; } q;
    memset(&q, 0, sizeof q);
    q.p.Set = *set;
    q.p.Id = id;
    q.p.Flags = flags;
    if (nextra)
        memcpy(q.more, extra, nextra);
    DWORD dummy;
    return DeviceIoControl(h, IOCTL_PROP, &q, sizeof q.p + nextra, buf, n, got ? got : &dummy, NULL);
}

static int pin_prop(HANDLE f, u32 pin, u32 id, void *buf, u32 n, DWORD *got)
{
    u32 pp[2] = { pin, 0 };             /* KSP_PIN: PinId, Reserved */
    return prop(f, &set_pin, id, KSPROPERTY_TYPE_GET, pp, sizeof pp, buf, n, got);
}

/* The first pin of the filter that streams PCM into it (render) or out
 * of it (capture) and that a program connects to (a sink); its ranges. */
static int find_pin(HANDLE f, u32 flow, struct side *s)
{
    ULONG pins = 0;
    if (!prop(f, &set_pin, KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, NULL, 0, &pins, sizeof pins, NULL))
        return 0;
    static u8 buf[2048];
    for (u32 p = 0; p < pins && p < 32; p++) {
        ULONG df = 0, com = 0;
        if (!pin_prop(f, p, KSPROPERTY_PIN_DATAFLOW, &df, sizeof df, NULL) || df != flow)
            continue;
        if (!pin_prop(f, p, KSPROPERTY_PIN_COMMUNICATION, &com, sizeof com, NULL) ||
            (com != KSPIN_COMMUNICATION_SINK && com != KSPIN_COMMUNICATION_BOTH))
            continue;
        DWORD got = 0;
        if (!pin_prop(f, p, KSPROPERTY_PIN_DATARANGES, buf, sizeof buf, &got) || got < sizeof(KSMULTIPLE_ITEM))
            continue;
        const KSMULTIPLE_ITEM *mi = (const KSMULTIPLE_ITEM *)buf;
        const u8 *at = buf + sizeof *mi, *end = buf + (got < mi->Size ? got : mi->Size);
        s->nranges = 0;
        for (u32 i = 0; i < mi->Count && at + sizeof(KSDATARANGE) <= end; i++) {
            const KSDATARANGE_AUDIO *r = (const KSDATARANGE_AUDIO *)at;
            u32 sz = r->DataRange.FormatSize;
            if (sz < sizeof(KSDATARANGE) || at + sz > end)
                break;
            if (sz >= sizeof *r && same(&r->DataRange.MajorFormat, &fmt_audio) &&
                (same(&r->DataRange.SubFormat, &fmt_pcm) || same(&r->DataRange.SubFormat, &fmt_wildcard)) &&
                (same(&r->DataRange.Specifier, &fmt_wave) || same(&r->DataRange.Specifier, &fmt_any)) &&
                s->nranges < MAX_RANGES) {
                s->r[s->nranges].ch = r->MaximumChannels;
                s->r[s->nranges].bmin = r->MinimumBitsPerSample;
                s->r[s->nranges].bmax = r->MaximumBitsPerSample;
                s->r[s->nranges].rmin = r->MinimumSampleFrequency;
                s->r[s->nranges].rmax = r->MaximumSampleFrequency;
                s->nranges++;
            }
            at += (sz + 7) & ~7u;
        }
        if (s->nranges) {
            s->pin_id = p;
            return 1;
        }
    }
    return 0;
}

/* the filters of a class, until one has a pin for us */
static int find_filter(const GUID *cls, u32 flow, struct side *s)
{
    for (u32 i = 0; i < 8; i++) {
        if (!iface(cls, i, s->path, sizeof s->path))
            break;
        HANDLE f = CreateFileA(s->path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, NULL);
        if (f == INVALID_HANDLE_VALUE)
            continue;
        int ok = find_pin(f, flow, s);
        CloseHandle(f);
        if (ok)
            return 1;
    }
    s->path[0] = 0;
    return 0;
}

static void topo_probe(void);

static int wdm_probe(void)
{
    create_rel = (void *)kernel32("W98RW_DeviceCreateRelative");
    iface = (void *)kernel32("W98RW_DeviceInterface");
    if (!create_rel || !iface || !find_filter(&cat_render, KSPIN_DATAFLOW_IN, &out))
        return 0;
    if (!find_filter(&cat_capture, KSPIN_DATAFLOW_OUT, &in))
        wdm_drv.rec_start = NULL;       /* no recording (wavein.c asks for rec_start) */
    strncpy_(card.name, "WDM Audio", sizeof card.name);
    card.mid = MM_MICROSOFT;
    card.pid_wave = MM_MSFT_GENERIC_WAVEOUT;
    card.pid_mixer = MM_MSFT_WSS_OEM_MIXER;
    card.max_ch = 2;
    for (u32 i = 0; i < out.nranges; i++)
        if (out.r[i].ch < card.max_ch)
            card.max_ch = (u8)(out.r[i].ch ? out.r[i].ch : 1);
    /* the mixer: the topology's nodes, else the samples scaled as they are sent */
    card.mix_steps = 32;
    card.vol_master = card.vol_wave = card.vol_midi = card.vol_cd = card.vol_line = 0xFFFFFFFFu;
    card.mute = 0;
    topo_probe();
    dbgout("winmm: WDM filter %s, pin %u\n", out.path, out.pin_id);
    if (in.path[0])
        dbgout("winmm: WDM capture filter %s, pin %u\n", in.path, in.pin_id);
    return 1;
}

/* 16-bit PCM only (what every WDM audio driver takes), with as many
 * channels as the range has, up to two: WINMM converts the rest */
static int side_supports(const struct side *s, const struct pcm *f)
{
    if (f->bits != 16)
        return 0;
    for (u32 i = 0; i < s->nranges; i++) {
        u32 ch = s->r[i].ch > 2 ? 2 : s->r[i].ch;
        if (f->ch == ch && s->r[i].bmin <= 16 && s->r[i].bmax >= 16 && f->rate >= s->r[i].rmin &&
            f->rate <= s->r[i].rmax)
            return 1;
    }
    return 0;
}

static int wdm_supports(const struct pcm *f) { return side_supports(&out, f); }
static int wdm_rec_supports(const struct pcm *f) { return side_supports(&in, f); }

static int set_state(HANDLE pin, KSSTATE st)
{
    return prop(pin, &set_conn, KSPROPERTY_CONNECTION_STATE, KSPROPERTY_TYPE_SET, NULL, 0, &st, sizeof st, NULL);
}

static void side_close(struct side *s)
{
    if (s->pin) {
        set_state(s->pin, KSSTATE_PAUSE);
        set_state(s->pin, KSSTATE_STOP);
        CancelIo(s->pin);
        CloseHandle(s->pin);
    }
    if (s->filter)
        CloseHandle(s->filter);
    s->pin = s->filter = NULL;
}

static int side_open(struct side *s, const struct pcm *f, u8 *ring, u32 size)
{
    s->filter = CreateFileA(s->path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, NULL);
    if (s->filter == INVALID_HANDLE_VALUE) {
        s->filter = NULL;
        return MMSYSERR_NODRIVER;
    }
    /* the pin's name: its class, a backslash, then KSPIN_CONNECT and
     * KSDATAFORMAT_WAVEFORMATEX */
    static struct {
        WCHAR cls[38], sep;
        KSPIN_CONNECT c;
        KSDATAFORMAT_WAVEFORMATEX w;
    } __attribute__((packed)) q;
    memset(&q, 0, sizeof q);
    memcpy(q.cls, pin_class, sizeof q.cls);
    q.sep = L'\\';
    q.c.Interface.Set = if_standard;
    q.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    q.c.Medium.Set = med_standard;
    q.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    q.c.PinId = s->pin_id;
    q.c.Priority.PriorityClass = KSPRIORITY_NORMAL;
    q.c.Priority.PrioritySubClass = 1;
    u32 frame = pcm_frame(f);
    q.w.DataFormat.FormatSize = sizeof q.w;
    q.w.DataFormat.SampleSize = frame;
    q.w.DataFormat.MajorFormat = fmt_audio;
    q.w.DataFormat.SubFormat = fmt_pcm;
    q.w.DataFormat.Specifier = fmt_wave;
    q.w.WaveFormatEx.wFormatTag = WAVE_FORMAT_PCM;
    q.w.WaveFormatEx.nChannels = (WORD)f->ch;
    q.w.WaveFormatEx.nSamplesPerSec = f->rate;
    q.w.WaveFormatEx.nAvgBytesPerSec = f->rate * frame;
    q.w.WaveFormatEx.nBlockAlign = (WORD)frame;
    q.w.WaveFormatEx.wBitsPerSample = (WORD)f->bits;
    s->pin = create_rel(s->filter, &q, sizeof q);
    if (s->pin == INVALID_HANDLE_VALUE) {
        dbgout("winmm: the WDM pin did not open (%u Hz, %u channels): error %u\n", f->rate, f->ch,
               (unsigned)GetLastError());
        s->pin = NULL;
        side_close(s);
        return WAVERR_BADFORMAT;
    }
    if (!set_state(s->pin, KSSTATE_ACQUIRE) || !set_state(s->pin, KSSTATE_PAUSE)) {
        side_close(s);
        return MMSYSERR_ERROR;
    }
    s->ring = ring;
    s->size = size;
    s->piece = f->rate * frame / (1000 / PIECE_MS) / frame * frame;
    if (s->piece > size / 8 / frame * frame)
        s->piece = size / 8 / frame * frame;
    s->next = s->done = 0;
    s->head = s->tail = s->sent = s->silence = 0;
    return MMSYSERR_NOERROR;
}

#define NLINE 5                         /* master, wave, MIDI, CD, line: card.vol_* and the mute bits */
static struct {
    char path[160];                     /* the topology filter, "" without */
    int vol[NLINE], mute[NLINE];        /* node ids, -1: none */
    int min[NLINE], max[NLINE];         /* a volume node's range in 1/65536 dB */
    u32 set[NLINE];                     /* the levels the nodes have */
    u8 muted;                           /* and the mutes */
} topo;

/* master times wave, per side, 0-65536; 65536 when nothing changes (the
 * topology's nodes do what they have) */
static u32 gain(int right)
{
    if (((topo.mute[0] < 0 && (card.mute & 1)) || (topo.mute[1] < 0 && (card.mute & 2))))
        return 0;
    u32 m = topo.vol[0] >= 0 ? 0xFFFF : right ? card.vol_master >> 16 : card.vol_master & 0xFFFF;
    u32 w = topo.vol[1] >= 0 ? 0xFFFF : right ? card.vol_wave >> 16 : card.vol_wave & 0xFFFF;
    return m == 0xFFFF && w == 0xFFFF ? 65536 : m * w / 0xFFFF;
}

static short scratch[32768 / 8];       /* a piece with the volume applied (at most 1.5 eighths) */

static const void *scaled(const u8 *src, u32 n)
{
    u32 l = gain(0), r = card.hw.ch == 2 ? gain(1) : l;
    if ((l == 65536 && r == 65536) || n > sizeof scratch)
        return src;
    card_scale((u8 *)scratch, src, n, l, r);
    return scratch;
}

/* the next piece of the ring to the pin; KERNEL32 hands the data to the
 * kernel at once (docs/WDM.md), so a written piece may be a copy */
static int send_piece(struct side *s, DWORD code)
{
    u32 k = s->head % NQ, n = s->size - s->next < s->piece ? s->size - s->next : s->piece;
    if (s->size - s->next - n < s->piece / 2)
        n = s->size - s->next;          /* no small piece at the end of the ring */
    KSSTREAM_HEADER *h = &s->hdr[k];
    memset(h, 0, sizeof *h);
    h->Size = sizeof *h;
    h->FrameExtent = n;
    h->DataUsed = code == IOCTL_WRITE ? n : 0;
    h->Data = code == IOCTL_WRITE ? (void *)scaled(s->ring + s->next, n) : s->ring + s->next;
    memset(&s->ov[k], 0, sizeof s->ov[k]);
    DWORD got;
    if (!DeviceIoControl(s->pin, code, NULL, 0, h, sizeof *h, &got, &s->ov[k]) && GetLastError() != ERROR_IO_PENDING)
        return 0;
    s->off[k] = s->next;
    s->next = (s->next + n) % s->size;
    s->sent += n;
    s->head++;
    return 1;
}

/* Report how many submitted bytes the hardware played since the open. */
static int played(struct side *s, u32 *n)
{
    KSAUDIO_POSITION p;
    if (!prop(s->pin, &set_audio, KSPROPERTY_AUDIO_POSITION, KSPROPERTY_TYPE_GET, NULL, 0, &p, sizeof p, NULL))
        return 0;
    /* WaveCyclic plays silence on underrun. Count only submitted
     * bytes, or sent - played wraps and no more writes are queued. */
    *n = (u32)p.PlayOffset - s->silence;
    if ((int)(*n - s->sent) > 0) {
        s->silence += *n - s->sent;
        *n = s->sent;
    }
    return 1;
}

/* collects the pieces that finished, in order, and sends more: a writer
 * keeps LEAD pieces ahead of what the hardware played (the driver takes
 * writes at once into its cyclic buffer), a reader NQ reads queued */
static void service(struct side *s, DWORD code, DWORD owner)
{
    if (!s->pin || owner != me())
        return;
    while (s->tail != s->head) {
        u32 k = s->tail % NQ;
        DWORD got;
        if (!GetOverlappedResult(s->pin, &s->ov[k], &got, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE)
            break;
        s->done = (s->off[k] + s->hdr[k].FrameExtent) % s->size;
        s->tail++;
    }
    u32 hw = 0;
    int lead = code == IOCTL_WRITE && played(s, &hw);
    while (s->head - s->tail < NQ && (!lead || s->sent - hw < LEAD * s->piece) && send_piece(s, code))
        ;
}

static int wdm_start(const struct pcm *f)
{
    int r = side_open(&out, f, card.ring, card.ring_size);
    if (r)
        return r;
    service(&out, IOCTL_WRITE, card.owner);         /* the ring's silence first */
    if (!set_state(out.pin, KSSTATE_RUN)) {
        side_close(&out);
        return MMSYSERR_ERROR;
    }
    return MMSYSERR_NOERROR;
}

/* What WINMM wrote and sent is played to its end before the pin stops
 * (the driver holds what it was given ahead of the hardware): the
 * pin's KSPROPERTY_AUDIO_POSITION says how far the hardware played. */
static void wdm_stop(void)
{
    u32 end = (int)(card.written - out.sent) < 0 ? card.written : out.sent, t0 = now_ms();
    u32 hw;                             /* no Sleep: it would run the pump, which may close again */
    while (out.pin && !card.paused && now_ms() - t0 < 300 && played(&out, &hw) && (int)(hw - end) < 0)
        delay_ms(1);
    if (out.pin && !card.paused)
        delay_ms(2 * PIECE_MS);         /* what the controller fetched is still in its FIFO and the codec */
    side_close(&out);
}

static void wdm_pause(int on)
{
    if (out.pin)
        set_state(out.pin, on ? KSSTATE_PAUSE : KSSTATE_RUN);
}

/* what the driver was given and the hardware has not played */
static u32 wdm_ahead(void)
{
    u32 hw;
    if (!out.pin || !played(&out, &hw) || (int)(out.sent - hw) <= 0)
        return 0;
    return out.sent - hw < out.size ? out.sent - hw : 0;
}

/* the ring up to the next piece is the driver's */
static u32 wdm_pos(void)
{
    service(&out, IOCTL_WRITE, card.owner);
    return out.next;
}

static int wdm_rec_start(const struct pcm *f)
{
    int r = side_open(&in, f, rec.ring, rec.ring_size);
    if (r)
        return r;
    service(&in, IOCTL_READ, rec.owner);
    if (!set_state(in.pin, KSSTATE_RUN)) {
        side_close(&in);
        return MMSYSERR_ERROR;
    }
    return MMSYSERR_NOERROR;
}

static void wdm_rec_stop(void) { side_close(&in); }

/* the ring up to the end of the last read that finished holds data */
static u32 wdm_rec_pos(void)
{
    service(&in, IOCTL_READ, rec.owner);
    return in.done;
}

/* ------------------------------------------------------------ mixer */

static const GUID cat_topology = { 0xDDA54A40, 0x1E4C, 0x11D1, { 0xA0, 0x50, 0x40, 0x57, 0x05, 0xC1, 0x00, 0x00 } };
static const GUID set_topo = { 0x720D4AC0, 0x7533, 0x11D0, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID node_volume = { 0x3A5ACC00, 0xC557, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 } };
static const GUID node_mute = { 0x02B223C0, 0xC557, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 } };
static const GUID node_sum = { 0xDA441A60, 0xC556, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 } };
static const GUID node_mux = { 0x2CEAF780, 0xC556, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 } };
static const GUID cat_audio = { 0x6994AD04, 0x93EF, 0x11D0, { 0xA3, 0xCC, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };

/* the USB terminal types that name pins (KSNODETYPE_SPEAKER is 301h,
 * _SYNTHESIZER 713h, _CD_PLAYER 703h, _LINE_CONNECTOR 603h,
 * _LEGACY_AUDIO_CONNECTOR 604h); 0 for another GUID */
static u32 terminal(const GUID *g)
{
    static const u8 tail[8] = { 0xB9, 0x17, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 };
    u32 t = g->Data1 - 0xDFF219E0u;
    return g->Data2 == 0xF70F && g->Data3 == 0x11D0 && !memcmp(g->Data4, tail, 8) && t < 0x1000 ? t : 0;
}

/* a KSMULTIPLE_ITEM property: its items, at least *count of size n each */
static const void *items(HANDLE f, const GUID *set, u32 id, const void *x, u32 nx, u8 *buf, u32 size, u32 n,
                         u32 *count)
{
    DWORD got = 0;
    if (!prop(f, set, id, KSPROPERTY_TYPE_GET, x, nx, buf, size, &got) || got < sizeof(KSMULTIPLE_ITEM))
        return NULL;
    u32 c = ((const KSMULTIPLE_ITEM *)buf)->Count;
    if (c > (got - sizeof(KSMULTIPLE_ITEM)) / n)
        c = (got - sizeof(KSMULTIPLE_ITEM)) / n;
    *count = c;
    return buf + sizeof(KSMULTIPLE_ITEM);
}

static int node_prop(HANDLE f, u32 node, u32 id, u32 flags, int ch, void *val, u32 n)
{
    u32 x[4] = { node, 0, (u32)ch, 0 };     /* KSNODEPROPERTY_AUDIO_CHANNEL after the KSPROPERTY */
    return prop(f, &set_audio, id, flags | KSPROPERTY_TYPE_TOPOLOGY, x, sizeof x, val, n, NULL);
}

/* a path of nodes from a filter pin to another */
static const KSTOPOLOGY_CONNECTION *conns;
static u32 nconns, npath, path_nodes[24];

static int walk(u32 node, u32 pin, u32 dst, u32 depth)
{
    if (depth >= 24)
        return 0;
    for (u32 i = 0; i < nconns; i++) {
        const KSTOPOLOGY_CONNECTION *c = &conns[i];
        if (c->FromNode != node || (node == KSFILTER_NODE && c->FromNodePin != pin))
            continue;
        if (c->ToNode == KSFILTER_NODE) {
            if (c->ToNodePin == dst) {
                npath = depth;
                return 1;
            }
            continue;
        }
        path_nodes[depth] = c->ToNode;
        if (walk(c->ToNode, 0, dst, depth + 1))
            return 1;
    }
    return 0;
}

static int level_db(u32 line, u32 level)
{
    return topo.min[line] + (int)((s64)(topo.max[line] - topo.min[line]) * level / 0xFFFF);
}

static u32 db_level(u32 line, int db)
{
    if (topo.max[line] <= topo.min[line] || db <= topo.min[line])
        return 0;
    if (db >= topo.max[line])
        return 0xFFFF;
    return (u32)((s64)(db - topo.min[line]) * 0xFFFF / (topo.max[line] - topo.min[line]));
}

/* the line's nodes on the path: before the first sum (or mux), and the
 * master's after the last one */
static void take(HANDLE f, u32 line, const GUID *types, u32 ntypes, int master)
{
    u32 first = npath, last = 0;
    for (u32 i = 0; i < npath; i++)
        if (path_nodes[i] < ntypes && (same(&types[path_nodes[i]], &node_sum) || same(&types[path_nodes[i]], &node_mux))) {
            if (first == npath)
                first = i;
            last = i + 1;
        }
    for (int m = 0; m <= master; m++) {
        u32 l = m ? 0 : line, a = m ? last : 0, b = m ? npath : first;
        if (m && !last)
            break;
        for (u32 i = a; i < b; i++) {
            u32 n = path_nodes[i];
            if (n >= ntypes)
                continue;
            if (same(&types[n], &node_volume) && topo.vol[l] < 0) {
                struct {
                    KSPROPERTY_DESCRIPTION d;
                    KSPROPERTY_MEMBERSHEADER h;
                    KSPROPERTY_STEPPING_LONG s;
                } r;
                memset(&r, 0, sizeof r);
                if (!node_prop(f, n, KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_BASICSUPPORT, 0, &r, sizeof r) ||
                    r.d.MembersListCount < 1 || r.h.MembersCount < 1 ||
                    r.s.Bounds.SignedMaximum <= r.s.Bounds.SignedMinimum)
                    continue;
                topo.vol[l] = (int)n;
                topo.min[l] = r.s.Bounds.SignedMinimum;
                topo.max[l] = r.s.Bounds.SignedMaximum;
            } else if (same(&types[n], &node_mute) && topo.mute[l] < 0)
                topo.mute[l] = (int)n;
        }
    }
}

/* the topology filter of the render filter's device, its lines and what
 * they are set to now */
static void topo_probe(void)
{
    for (u32 l = 0; l < NLINE; l++)
        topo.vol[l] = topo.mute[l] = -1;
    topo.path[0] = 0;
    u32 dev = 0;                        /* the device's part of the name: up to "#{class}" */
    while (out.path[dev] && !(out.path[dev] == '#' && out.path[dev + 1] == '{'))
        dev++;
    if (!out.path[dev])
        return;
    /* the wave filter's analog output: where it is connected */
    int wave_pin = -1;
    HANDLE f = CreateFileA(out.path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        ULONG pins = 0;
        prop(f, &set_pin, KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, NULL, 0, &pins, sizeof pins, NULL);
        for (u32 p = 0; p < pins && p < 32 && wave_pin < 0; p++) {
            ULONG df = 0, com = 0;
            struct { ULONG size, pin; WCHAR name[128]; } pc;
            if (pin_prop(f, p, KSPROPERTY_PIN_DATAFLOW, &df, sizeof df, NULL) && df == KSPIN_DATAFLOW_OUT &&
                pin_prop(f, p, KSPROPERTY_PIN_COMMUNICATION, &com, sizeof com, NULL) && com == KSPIN_COMMUNICATION_NONE &&
                pin_prop(f, p, KSPROPERTY_PIN_PHYSICALCONNECTION, &pc, sizeof pc, NULL))
                wave_pin = (int)pc.pin;
        }
        CloseHandle(f);
    }
    char path[160];
    for (u32 i = 0; i < 8 && !topo.path[0]; i++) {
        if (!iface(&cat_topology, i, path, sizeof path))
            break;
        if (memcmp(path, out.path, dev + 1))
            continue;
        f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE)
            continue;
        static u8 nbuf[1024], cbuf[2048];
        u32 nn = 0, nc = 0;
        const GUID *types = items(f, &set_topo, KSPROPERTY_TOPOLOGY_NODES, NULL, 0, nbuf, sizeof nbuf, sizeof(GUID), &nn);
        conns = items(f, &set_topo, KSPROPERTY_TOPOLOGY_CONNECTIONS, NULL, 0, cbuf, sizeof cbuf,
                      sizeof(KSTOPOLOGY_CONNECTION), &nc);
        nconns = nc;
        ULONG pins = 0;
        prop(f, &set_pin, KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, NULL, 0, &pins, sizeof pins, NULL);
        int src[NLINE] = { -1, wave_pin, -1, -1, -1 }, dst = -1;
        for (u32 p = 0; types && conns && p < pins && p < 32; p++) {
            ULONG df = 0;
            GUID cat;
            if (!pin_prop(f, p, KSPROPERTY_PIN_DATAFLOW, &df, sizeof df, NULL) ||
                !pin_prop(f, p, KSPROPERTY_PIN_CATEGORY, &cat, sizeof cat, NULL))
                continue;
            u32 t = terminal(&cat);
            if (df == KSPIN_DATAFLOW_OUT && t >= 0x301 && t <= 0x3FF && dst < 0)
                dst = (int)p;
            else if (df == KSPIN_DATAFLOW_IN) {
                int l = t == 0x713 ? 2 : t == 0x703 ? 3 : t == 0x603 ? 4 :
                        (t == 0x604 || same(&cat, &cat_audio)) && src[1] < 0 ? 1 : -1;
                if (l > 0 && src[l] < 0)
                    src[l] = (int)p;
            }
        }
        if (dst >= 0 && src[1] >= 0) {
            strncpy_(topo.path, path, sizeof topo.path);
            for (u32 l = 1; l < NLINE; l++)
                if (src[l] >= 0 && walk(KSFILTER_NODE, (u32)src[l], (u32)dst, 0))
                    take(f, l, types, nn, l == 1);
            /* what the nodes are set to */
            for (u32 l = 0; l < NLINE; l++) {
                u32 *v = (u32 *[NLINE]){ &card.vol_master, &card.vol_wave, &card.vol_midi, &card.vol_cd,
                                          &card.vol_line }[l];
                LONG x[2] = { 0, 0 };
                if (topo.vol[l] >= 0 && node_prop(f, (u32)topo.vol[l], KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_GET, 0,
                                                  &x[0], sizeof x[0])) {
                    if (!node_prop(f, (u32)topo.vol[l], KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_GET, 1, &x[1],
                                   sizeof x[1]))
                        x[1] = x[0];
                    *v = db_level(l, x[0]) | db_level(l, x[1]) << 16;
                }
                topo.set[l] = *v;
                BOOL m = FALSE;
                if (topo.mute[l] >= 0 && node_prop(f, (u32)topo.mute[l], KSPROPERTY_AUDIO_MUTE, KSPROPERTY_TYPE_GET, 0, &m,
                                                   sizeof m) && m)
                    card.mute |= (u8)(1 << l);
            }
            topo.muted = card.mute;
            dbgout("winmm: WDM topology %s: volume nodes %d %d %d %d %d, mute nodes %d %d %d %d %d\n", path,
                   topo.vol[0], topo.vol[1], topo.vol[2], topo.vol[3], topo.vol[4], topo.mute[0], topo.mute[1],
                   topo.mute[2], topo.mute[3], topo.mute[4]);
        }
        CloseHandle(f);
    }
}

/* card.vol_* and the mute bits to the topology's nodes, what changed */
static void wdm_mixer(void)
{
    u32 v[NLINE] = { card.vol_master, card.vol_wave, card.vol_midi, card.vol_cd, card.vol_line };
    if (!topo.path[0] || (!memcmp(v, topo.set, sizeof v) && card.mute == topo.muted))
        return;
    HANDLE f = CreateFileA(topo.path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    for (u32 l = 0; l < NLINE; l++) {
        if (topo.vol[l] >= 0 && v[l] != topo.set[l]) {
            LONG x = level_db(l, v[l] & 0xFFFF);
            node_prop(f, (u32)topo.vol[l], KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_SET, 0, &x, sizeof x);
            x = level_db(l, v[l] >> 16);
            node_prop(f, (u32)topo.vol[l], KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_SET, 1, &x, sizeof x);
        }
        if (topo.mute[l] >= 0 && ((card.mute ^ topo.muted) >> l & 1)) {
            BOOL m = card.mute >> l & 1;
            node_prop(f, (u32)topo.mute[l], KSPROPERTY_AUDIO_MUTE, KSPROPERTY_TYPE_SET, 0, &m, sizeof m);
        }
    }
    memcpy(topo.set, v, sizeof v);
    topo.muted = card.mute;
    CloseHandle(f);
}

/* ------------------------------------------------------------- MIDI */

/* A MIDI pin: a sink of KSDATAFORMAT_TYPE_MUSIC / _SUBTYPE_MIDI in a
 * render filter (an FM synthesizer, or a MIDI port). Writes to it are
 * KSMUSICFORMAT events, sent at once (the time is WINMM's). The volume
 * is the filter's volume node, when it has one. */
static const GUID fmt_music = { 0xE725D360, 0x62CC, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID fmt_midi = { 0x1D262760, 0xE957, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID fmt_none = { 0x0F6417D6, 0xC318, 0x11D0, { 0xA4, 0x3F, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID tech_fm = { 0x252C5C80, 0x62E9, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID tech_sq = { 0x0ECF4380, 0x62E9, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID tech_wt = { 0x394EC7C0, 0x62E9, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 } };
static const GUID tech_sw = { 0x37407736, 0x3620, 0x11D1, { 0x85, 0xD3, 0x00, 0x00, 0xF8, 0x75, 0x43, 0x80 } };

static struct {
    u8 probed, have;
    char path[160];
    u32 pin, tech, notes;
    int vol, min, max;                  /* the volume node and its range, vol -1: none */
    u32 level;                          /* midiOutSetVolume's */
    DWORD pid;                          /* open in this process: */
    HANDLE f, p;
} wm;

int wdm_midi_probe(void)
{
    if (wm.probed)
        return wm.have;
    wm.probed = 1;
    wm.vol = -1;
    wm.level = 0xFFFFFFFFu;
    if (!card_probe() || card.drv != &wdm_drv)
        return 0;
    static u8 buf[1024];
    for (u32 i = 0; i < 8 && !wm.have; i++) {
        if (!iface(&cat_render, i, wm.path, sizeof wm.path))
            break;
        HANDLE f = CreateFileA(wm.path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE)
            continue;
        ULONG pins = 0;
        prop(f, &set_pin, KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, NULL, 0, &pins, sizeof pins, NULL);
        for (u32 p = 0; p < pins && p < 32 && !wm.have; p++) {
            ULONG df = 0, com = 0;
            DWORD got = 0;
            if (!pin_prop(f, p, KSPROPERTY_PIN_DATAFLOW, &df, sizeof df, NULL) || df != KSPIN_DATAFLOW_IN ||
                !pin_prop(f, p, KSPROPERTY_PIN_COMMUNICATION, &com, sizeof com, NULL) ||
                (com != KSPIN_COMMUNICATION_SINK && com != KSPIN_COMMUNICATION_BOTH) ||
                !pin_prop(f, p, KSPROPERTY_PIN_DATARANGES, buf, sizeof buf, &got) ||
                got < sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE))
                continue;
            const struct {
                KSDATARANGE r;
                GUID tech;
                ULONG channels, notes, mask;
            } *m = (const void *)(buf + sizeof(KSMULTIPLE_ITEM));
            if (!same(&m->r.MajorFormat, &fmt_music) || !same(&m->r.SubFormat, &fmt_midi))
                continue;
            int full = m->r.FormatSize >= sizeof *m && got >= sizeof(KSMULTIPLE_ITEM) + sizeof *m;
            wm.have = 1;
            wm.pin = p;
            wm.tech = !full ? MOD_MIDIPORT : same(&m->tech, &tech_fm) ? MOD_FMSYNTH : same(&m->tech, &tech_sq) ?
                      MOD_SQSYNTH : same(&m->tech, &tech_wt) ? MOD_WAVETABLE : same(&m->tech, &tech_sw) ? MOD_SWSYNTH :
                      MOD_MIDIPORT;
            wm.notes = full ? m->notes : 0;
        }
        if (wm.have) {
            /* the filter's volume node */
            static u8 nbuf[512];
            u32 nn = 0;
            const GUID *types = items(f, &set_topo, KSPROPERTY_TOPOLOGY_NODES, NULL, 0, nbuf, sizeof nbuf,
                                      sizeof(GUID), &nn);
            for (u32 n = 0; types && n < nn && wm.vol < 0; n++) {
                struct {
                    KSPROPERTY_DESCRIPTION d;
                    KSPROPERTY_MEMBERSHEADER h;
                    KSPROPERTY_STEPPING_LONG s;
                } r;
                memset(&r, 0, sizeof r);
                if (same(&types[n], &node_volume) &&
                    node_prop(f, n, KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_BASICSUPPORT, 0, &r, sizeof r) &&
                    r.d.MembersListCount >= 1 && r.h.MembersCount >= 1 &&
                    r.s.Bounds.SignedMaximum > r.s.Bounds.SignedMinimum) {
                    wm.vol = (int)n;
                    wm.min = r.s.Bounds.SignedMinimum;
                    wm.max = r.s.Bounds.SignedMaximum;
                }
            }
            dbgout("winmm: WDM MIDI %s, pin %u, technology %u, %u notes, volume node %d\n", wm.path, wm.pin,
                   wm.tech, wm.notes, wm.vol);
        }
        CloseHandle(f);
    }
    if (!wm.have)
        wm.path[0] = 0;
    return wm.have;
}

const char *wdm_midi_name(void) { return wm.tech == MOD_FMSYNTH ? "WDM FM Synth" : "WDM MIDI"; }
u32 wdm_midi_tech(void) { return wm.tech; }
u32 wdm_midi_voices(void) { return wm.notes; }
int wdm_midi_has_volume(void) { return wm.vol >= 0; }
u32 wdm_midi_get_volume(void) { return wm.level; }

static void midi_volume_now(void)
{
    if (wm.vol < 0 || !wm.f || wm.pid != me())
        return;
    for (int ch = 0; ch < 2; ch++) {
        u32 v = ch ? wm.level >> 16 : wm.level & 0xFFFF;
        LONG x = wm.min + (int)((s64)(wm.max - wm.min) * v / 0xFFFF);
        node_prop(wm.f, (u32)wm.vol, KSPROPERTY_AUDIO_VOLUMELEVEL, KSPROPERTY_TYPE_SET, ch, &x, sizeof x);
    }
}

void wdm_midi_set_volume(u32 v)
{
    wm.level = v;
    midi_volume_now();
}

void wdm_midi_close(void)
{
    if (wm.pid != me())
        return;
    if (wm.p) {
        set_state(wm.p, KSSTATE_PAUSE);
        set_state(wm.p, KSSTATE_STOP);
        CloseHandle(wm.p);
    }
    if (wm.f)
        CloseHandle(wm.f);
    wm.p = wm.f = NULL;
    wm.pid = 0;
}

int wdm_midi_open(void)
{
    if (!wdm_midi_probe())
        return MMSYSERR_NODRIVER;
    wm.f = CreateFileA(wm.path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (wm.f == INVALID_HANDLE_VALUE) {
        wm.f = NULL;
        return MMSYSERR_NODRIVER;
    }
    wm.pid = me();
    static struct {
        WCHAR cls[38], sep;
        KSPIN_CONNECT c;
        KSDATAFORMAT d;
    } __attribute__((packed)) q;
    memset(&q, 0, sizeof q);
    memcpy(q.cls, pin_class, sizeof q.cls);
    q.sep = L'\\';
    q.c.Interface.Set = if_standard;
    q.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    q.c.Medium.Set = med_standard;
    q.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    q.c.PinId = wm.pin;
    q.c.Priority.PriorityClass = KSPRIORITY_NORMAL;
    q.c.Priority.PrioritySubClass = 1;
    q.d.FormatSize = sizeof q.d;
    q.d.MajorFormat = fmt_music;
    q.d.SubFormat = fmt_midi;
    q.d.Specifier = fmt_none;
    wm.p = create_rel(wm.f, &q, sizeof q);
    if (wm.p == INVALID_HANDLE_VALUE) {
        dbgout("winmm: the WDM MIDI pin did not open: error %u\n", (unsigned)GetLastError());
        wm.p = NULL;
        wdm_midi_close();
        return MMSYSERR_ALLOCATED;
    }
    if (!set_state(wm.p, KSSTATE_ACQUIRE) || !set_state(wm.p, KSSTATE_PAUSE) || !set_state(wm.p, KSSTATE_RUN)) {
        wdm_midi_close();
        return MMSYSERR_ERROR;
    }
    midi_volume_now();
    return MMSYSERR_NOERROR;
}

/* a message (or a system exclusive) as one event, now */
void wdm_midi_send(const u8 *b, u32 n)
{
    if (!wm.p || wm.pid != me() || !n)
        return;
    static struct {
        ULONG delta, count;             /* KSMUSICFORMAT */
        u8 b[256];
    } ev;
    while (n) {
        u32 k = n < sizeof ev.b ? n : sizeof ev.b;
        ev.delta = 0;
        ev.count = k;
        memcpy(ev.b, b, k);
        KSSTREAM_HEADER h;
        memset(&h, 0, sizeof h);
        h.Size = sizeof h;
        h.FrameExtent = h.DataUsed = 8 + ((k + 3) & ~3u);
        h.Data = &ev;
        OVERLAPPED ov;
        memset(&ov, 0, sizeof ov);
        DWORD got;
        if (!DeviceIoControl(wm.p, IOCTL_WRITE, NULL, 0, &h, sizeof h, &got, &ov) && GetLastError() == ERROR_IO_PENDING)
            GetOverlappedResult(wm.p, &ov, &got, TRUE);
        b += k;
        n -= k;
    }
}

struct drv wdm_drv = {
    "wdm", wdm_probe, wdm_supports, wdm_start, wdm_stop, wdm_pause, wdm_pos, NULL, wdm_mixer,
    wdm_rec_supports, wdm_rec_start, wdm_rec_stop, wdm_rec_pos, NULL, 1, wdm_ahead, NULL,
};
